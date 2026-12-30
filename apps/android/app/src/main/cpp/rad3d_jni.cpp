// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <jni.h>

#include <rad3d/c_api.h>
#include <rad3d/interaction.h>
#include <rad3d/motion.h>
#include <rad3d/recognition.h>
#include <rad3d/selection.h>
#include <rad3d/sketch_edit.h>
#include <rad3d/slot.h>
#include <rad3d/solid_interaction.h>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// Android M2 bridge. The JNI layer owns one C API document and one
// rad_drag handle at a time. Geometry stays in the shared core; the Java
// canvas only consumes preview points and commits through the C ABI.
namespace {

constexpr const char* kSketchName = "M2 Android";
constexpr double kClosedTolerance = 1e-7;

struct ProfileState {
    rad_uv start{};
    std::vector<rad_uv> ends;
    int coreContour = 0;
};

struct Engine {
    rad3d_session* doc = nullptr;
    int sketchId = 0;
    std::string sketchName = kSketchName;
    bool sketchVisible = true;
    bool readOnly = false;
    std::string readOnlyReason;
    std::array<double, 3> planeOrigin{{0, 0, 0}};
    std::array<double, 3> planeNormal{{0, 0, 1}};
    std::array<double, 3> planeRight{{1, 0, 0}};
    std::vector<ProfileState> profiles;
    std::vector<rad_uv> points;
    std::vector<rad_edge> edges;
    std::vector<uint32_t> offsets;
    std::vector<bool> closed;
    int selected = 0;
    bool snap = true;
    rad_drag* drag = nullptr;
    uint64_t dragRevision = 0;
    uint64_t dragPointer = 0;
    uint64_t dragTime = 0;
    double dragLastX = 0;
    double dragLastY = 0;
    int undoDepth = 0;
    std::string error;

    ~Engine() {
        discardDrag();
        if (doc) rad3d_session_destroy(doc);
    }

    void discardDrag() {
        if (drag) {
            rad_drag_destroy_v1(drag);
            drag = nullptr;
        }
    }
};

Engine* fromHandle(jlong handle) {
    return reinterpret_cast<Engine*>(static_cast<intptr_t>(handle));
}

void throwJava(JNIEnv* env, const std::string& message) {
    if (!env) return;
    jclass type = env->FindClass("java/lang/IllegalStateException");
    if (type) env->ThrowNew(type, message.c_str());
}

std::string number(double value) {
    if (value == 0) return "0";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << value;
    return out.str();
}

double readDouble(const rapidjson::Value& value, const char* what) {
    if (!value.IsNumber() || !std::isfinite(value.GetDouble()))
        throw std::runtime_error(std::string("Invalid ") + what);
    return value.GetDouble();
}

rad_uv readUV(const rapidjson::Value& value) {
    if (!value.IsArray() || value.Size() != 2)
        throw std::runtime_error("Invalid sketch point");
    return {readDouble(value[0], "u"), readDouble(value[1], "v")};
}

std::array<double, 3> readVector(const rapidjson::Value& value) {
    if (!value.IsArray() || value.Size() != 3)
        throw std::runtime_error("Invalid sketch plane");
    return {readDouble(value[0], "plane x"), readDouble(value[1], "plane y"),
            readDouble(value[2], "plane z")};
}

const std::string kInitialSketch =
    R"({"action":"put","id":0,"name":"M2 Android","visible":true,)"
    R"("plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},)"
    R"("profiles":[)"
    R"({"start":[0,0],"radius":0,"chain":[)"
    R"({"end":[20,0],"through":null,"restart":null},)"
    R"({"end":[20,20],"through":null,"restart":null}]},)"
    R"({"start":[25,12],"radius":0,"chain":[)"
    R"({"end":[32,14],"through":null,"restart":null}]})"
    R"(],"constraints":[]})";

struct SketchView {
    int sketchId = 0;
    std::string sketchName;
    bool sketchVisible = true;
    bool readOnly = false;
    std::string readOnlyReason;
    std::array<double, 3> planeOrigin{{0, 0, 0}};
    std::array<double, 3> planeNormal{{0, 0, 1}};
    std::array<double, 3> planeRight{{1, 0, 0}};
    std::vector<ProfileState> profiles;
    std::vector<rad_uv> points;
    std::vector<rad_edge> edges;
    std::vector<uint32_t> offsets;
    std::vector<bool> closed;
    int selected = 0;
};

void buildFlatGeometry(SketchView& v) {
    v.points.clear();
    v.edges.clear();
    v.offsets.clear();
    v.closed.clear();
    v.offsets.push_back(0);
    for (const auto& profile : v.profiles) {
        const bool isClosed =
            profile.ends.size() >= 2 &&
            std::hypot(profile.start.u - profile.ends.back().u,
                       profile.start.v - profile.ends.back().v) <= kClosedTolerance;
        v.closed.push_back(isClosed);
        const uint32_t base = static_cast<uint32_t>(v.points.size());
        v.points.push_back(profile.start);
        for (size_t i = 0; i < profile.ends.size(); ++i) {
            if (isClosed && i + 1 == profile.ends.size()) break;
            v.points.push_back(profile.ends[i]);
        }
        const uint32_t count = static_cast<uint32_t>(v.points.size()) - base;
        v.offsets.push_back(static_cast<uint32_t>(v.points.size()));
        if (isClosed) {
            for (uint32_t i = 0; i < count; ++i)
                v.edges.push_back({base + i, base + (i + 1) % count, 0});
        } else {
            for (uint32_t i = 0; i + 1 < count; ++i)
                v.edges.push_back({base + i, base + i + 1, 0});
        }
    }
    if (v.points.size() < 2 || v.edges.empty())
        throw std::runtime_error("Sketch has no drawable straight edge");
    if (v.selected >= static_cast<int>(v.edges.size())) v.selected = 0;
}

// Strict whitelist: a sketch is shown at all only when every profile is a pure
// straight-line chain. Ellipses report radius==0 and an empty chain in snapshots,
// so checking radius alone would misclassify them as points and drop them on save.
bool pureStraightProfiles(const rapidjson::Value& item, std::vector<ProfileState>& out) {
    out.clear();
    if (!item.HasMember("profiles") || !item["profiles"].IsArray() ||
        item["profiles"].Empty())
        return false;
    try {
        size_t index = 0;
        for (const auto& raw : item["profiles"].GetArray()) {
            if (!raw.IsObject() || !raw.HasMember("start") || !raw.HasMember("chain") ||
                !raw["chain"].IsArray() || raw["chain"].Empty())
                return false;
            if (raw.HasMember("radius") &&
                (!raw["radius"].IsNumber() || raw["radius"].GetDouble() != 0))
                return false;
            if (raw.HasMember("construction") &&
                (!raw["construction"].IsBool() || raw["construction"].GetBool()))
                return false;
            if (raw.HasMember("standalonePoint") &&
                (!raw["standalonePoint"].IsBool() || raw["standalonePoint"].GetBool()))
                return false;
            if (raw.HasMember("ellipse") && !raw["ellipse"].IsNull()) return false;
            if (raw.HasMember("guideIsIncircle")) return false;
            ProfileState profile;
            profile.coreContour = static_cast<int>(index++);
            profile.start = readUV(raw["start"]);
            for (const auto& segment : raw["chain"].GetArray()) {
                if (!segment.IsObject() || !segment.HasMember("end")) return false;
                if ((segment.HasMember("through") && !segment["through"].IsNull()) ||
                    (segment.HasMember("restart") && !segment["restart"].IsNull()))
                    return false;
                if (segment.HasMember("spline") || segment.HasMember("splineKind") ||
                    segment.HasMember("splineHandles"))
                    return false;
                profile.ends.push_back(readUV(segment["end"]));
            }
            out.push_back(std::move(profile));
        }
    } catch (...) {
        out.clear();
        return false;
    }
    return true;
}

// Computes a complete replacement view without mutating Engine. On exception the
// caller's current view, document and undo depth remain untouched.
SketchView computeSketchView(rad3d_session* doc, int wantedId = 0) {
    const char* json = rad3d_sketches_json(doc);
    if (!json) throw std::runtime_error(rad3d_last_error());
    rapidjson::Document snapshot;
    snapshot.Parse(json);
    if (snapshot.HasParseError() || !snapshot.IsArray())
        throw std::runtime_error("Invalid sketch snapshot from core");

    auto readPlane = [](const rapidjson::Value& item, SketchView& view) {
        if (!item.HasMember("plane") || !item["plane"].IsObject()) return;
        const auto& plane = item["plane"];
        if (!plane.HasMember("origin") || !plane.HasMember("normal") ||
            !plane.HasMember("right"))
            throw std::runtime_error("Sketch plane is incomplete");
        view.planeOrigin = readVector(plane["origin"]);
        view.planeNormal = readVector(plane["normal"]);
        view.planeRight = readVector(plane["right"]);
    };

    bool candidateReady = false;
    bool sawWanted = false;
    SketchView candidate;
    std::string fallbackName = "非直线草图（只读保留）";
    for (const auto& item : snapshot.GetArray()) {
        if (!item.IsObject() || !item.HasMember("id") || !item["id"].IsInt() ||
            !item.HasMember("name") || !item["name"].IsString())
            continue;
        const int id = item["id"].GetInt();
        if (fallbackName == "非直线草图（只读保留）")
            fallbackName = std::string(item["name"].GetString(), item["name"].GetStringLength());
        if (wantedId != 0 && id != wantedId) continue;
        sawWanted = true;
        std::vector<ProfileState> profiles;
        if (!pureStraightProfiles(item, profiles)) {
            if (wantedId != 0)
                throw std::runtime_error(
                    "目标草图含圆弧/椭圆/构造线/样条等非纯直线轮廓，Android 首版不展示以免误改，已保留原草图");
            continue;
        }
        const bool visible = !(item.HasMember("visible") && item["visible"].IsBool()) ||
                             item["visible"].GetBool();
        if (!visible) {
            if (wantedId != 0)
                throw std::runtime_error("指定草图当前为隐藏状态，未切换");
            continue;
        }
        const bool referenced = item.HasMember("feature") && item["feature"].IsInt() &&
                                item["feature"].GetInt() != 0;
        const bool constrained = item.HasMember("constraints") &&
                                 item["constraints"].IsArray() && !item["constraints"].Empty();
        const bool patterned = item.HasMember("patterns") && item["patterns"].IsArray() &&
                               !item["patterns"].Empty();
        SketchView view;
        view.sketchId = id;
        view.sketchName = std::string(item["name"].GetString(), item["name"].GetStringLength());
        view.sketchVisible = visible;
        view.profiles = std::move(profiles);
        readPlane(item, view);
        buildFlatGeometry(view);
        if (referenced || constrained || patterned) {
            view.readOnly = true;
            view.readOnlyReason = patterned
                ? "只读快照：草图含阵列，Android 首版仅展示，不写入"
                : "只读快照：草图为只读（被特征引用或含约束），Android 首版仅展示，不写入";
            if (wantedId != 0) return view;
            if (!candidateReady) {
                candidateReady = true;
                candidate = std::move(view);
            }
            continue;
        }
        return view;
    }
    if (wantedId != 0) {
        if (!sawWanted) throw std::runtime_error("找不到指定的草图 ID");
        throw std::runtime_error("无法展示指定的草图");
    }
    if (candidateReady) return candidate;

    // A project without any pure-straight sketch (circles, ellipses, splines,
    // construction-only, ...) still opens so bodies can be viewed and saved;
    // sketches stay untouched in core because read-only views never write.
    SketchView empty;
    empty.sketchId = 0;
    empty.sketchName = std::move(fallbackName);
    empty.sketchVisible = false;
    empty.readOnly = true;
    empty.readOnlyReason =
        "Android 首版仅编辑纯直线草图；当前工程含圆弧/椭圆/构造线/样条等草图，已原样保留不修改";
    return empty;
}

void applySketchView(Engine& e, SketchView&& view) noexcept {
    e.sketchId = view.sketchId;
    e.sketchName = std::move(view.sketchName);
    e.sketchVisible = view.sketchVisible;
    e.readOnly = view.readOnly;
    e.readOnlyReason = std::move(view.readOnlyReason);
    e.planeOrigin = view.planeOrigin;
    e.planeNormal = view.planeNormal;
    e.planeRight = view.planeRight;
    e.profiles = std::move(view.profiles);
    e.points = std::move(view.points);
    e.edges = std::move(view.edges);
    e.offsets = std::move(view.offsets);
    e.closed = std::move(view.closed);
    e.selected = view.selected;
}

void reloadSketch(Engine& e, int wantedId = 0) {
    auto view=computeSketchView(e.doc, wantedId);
    // A diagnostic project is read-only as a whole, even after switching to
    // an unrelated editable sketch. The kernel remains the save authority.
    const char* json=rad3d_dependencies_json(e.doc);
    if (!json) throw std::runtime_error(rad3d_last_error());
    rapidjson::Document graph;
    graph.Parse(json);
    if (!graph.IsObject() || !graph.HasMember("needsRebuild") || !graph["needsRebuild"].IsBool() ||
        !graph.HasMember("nodes") || !graph["nodes"].IsArray())
        throw std::runtime_error("Invalid dependency snapshot");
    if (graph["needsRebuild"].GetBool()) {
        view.readOnly=true;
        view.readOnlyReason="只读工程：请先在支持重建的客户端重建特征";
    }
    for (const auto& node:graph["nodes"].GetArray()) {
        if (!node.IsObject() || !node.HasMember("broken") || !node["broken"].IsBool() ||
            !node.HasMember("id") || !node["id"].IsInt())
            throw std::runtime_error("Invalid dependency node");
        if (!node["broken"].GetBool()) continue;
        view.readOnly=true;
        // Optional detail must never unlock a project when diagnosis is unavailable.
        bool canReselect=false;
        if (const char* text=rad3d_reference_diagnosis_json(e.doc)) {
            rapidjson::Document report;
            report.Parse(text);
            if (report.IsObject() && report.HasMember("version") && report["version"]==1 &&
                report.HasMember("inputs") && report["inputs"].IsArray()) {
                for (const auto& input:report["inputs"].GetArray()) {
                    if (!input.IsObject() || !input.HasMember("feature") || input["feature"]!=node["id"] ||
                        !input.HasMember("options") || !input["options"].IsArray()) continue;
                    for (const auto& option:input["options"].GetArray())
                        if (option.IsObject() && option.HasMember("exclusion") && option["exclusion"]=="")
                            canReselect=true;
                }
            }
        }
        view.readOnlyReason=canReselect ? "只读工程：请在支持修复的客户端重新选择特征 #"+
                            std::to_string(node["id"].GetInt())+" 的输入或调整参数" :
                            "只读工程：请先修复特征 #"+std::to_string(node["id"].GetInt())+" 的上游输入";
        break;
    }
    applySketchView(e,std::move(view));
}

// Emits only moved vertices of the displayed sketch as one movePoints command.
// Untouched profiles, support, constraints and non-target sketches are preserved
// by the C ABI. Returns an empty string when nothing moved (no undo entry).
std::string buildMovePointsJson(const Engine& e, const std::vector<rad_uv>& nextPoints) {
    if (nextPoints.size() != e.points.size())
        throw std::runtime_error("Drag point count does not match sketch geometry");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "{\"action\":\"movePoints\",\"id\":" << e.sketchId << ",\"points\":[";
    bool any = false;
    for (size_t i = 0; i < e.profiles.size(); ++i) {
        const uint32_t base = e.offsets[i];
        const uint32_t count = e.offsets[i + 1] - base;
        const int coreContour = e.profiles[i].coreContour;
        for (uint32_t j = 0; j < count; ++j) {
            const rad_uv before = e.points[base + j];
            const rad_uv after = nextPoints[base + j];
            if (std::hypot(after.u - before.u, after.v - before.v) <= 1e-9) continue;
            if (any) out << ",";
            any = true;
            out << "{\"contour\":" << coreContour << ",\"vertex\":" << j
                << ",\"u\":" << number(after.u) << ",\"v\":" << number(after.v) << "}";
        }
    }
    if (!any) return {};
    out << "]}";
    return out.str();
}

std::unique_ptr<Engine> createEngine() {
    auto e = std::make_unique<Engine>();
    e->doc = rad3d_session_create();
    if (!e->doc) throw std::runtime_error("Unable to create core session");
    rad3d_session* next =
        rad3d_sketch_next(e->doc, rad3d_revision(e->doc), kInitialSketch.c_str());
    if (!next) throw std::runtime_error(rad3d_last_error());
    rad3d_session_destroy(e->doc);
    e->doc = next;

    // Saving through the shared C ABI requires a solid body. Create an
    // independent rectangle body; the replay sketch stays unconstrained and
    // is not referenced by its feature history.
    rad3d_edit extrude{};
    extrude.operation = R3_NEW;
    extrude.plane = 0;
    extrude.profile = 0;
    extrude.amount = 6;
    const double rectangle[4] = {0, 0, 80, 50};
    next = rad3d_edit_next(e->doc, rad3d_revision(e->doc), extrude, rectangle, 4);
    if (!next) throw std::runtime_error(rad3d_last_error());
    rad3d_session_destroy(e->doc);
    e->doc = next;
    // Keep the derived rectangle sketch visible so the minimal Android
    // workspace can demonstrate switching between an editable sketch and a
    // referenced read-only sketch via the shared C ABI.
    next = rad3d_sketch_next(
        e->doc, rad3d_revision(e->doc),
        R"json({"action":"visibility","id":2,"visible":true})json");
    if (!next) throw std::runtime_error(rad3d_last_error());
    rad3d_session_destroy(e->doc);
    e->doc = next;
    reloadSketch(*e);
    e->undoDepth = 0;
    return e;
}

std::unique_ptr<Engine> openEngine(const std::string& path) {
    rad3d_session* session = rad3d_open_project(path.c_str());
    if (!session) throw std::runtime_error(rad3d_last_error());
    auto e = std::make_unique<Engine>();
    e->doc = session;
    reloadSketch(*e);
    return e;
}

int commitDragPoints(Engine& e, const std::vector<rad_uv>& proposed, uint64_t revision) {
    if (!e.doc || e.readOnly || e.points.empty()) return RAD_ABORT;
    const std::string json = buildMovePointsJson(e, proposed);
    if (json.empty()) return RAD_UNCHANGED;
    rad3d_session* next = rad3d_sketch_next(e.doc, revision, json.c_str());
    if (!next) {
        e.error = rad3d_last_error();
        return RAD_ABORT;
    }
    SketchView view;
    try {
        view = computeSketchView(next, e.sketchId);
    } catch (const std::exception& ex) {
        rad3d_session_destroy(next);
        e.error = ex.what();
        return RAD_ABORT;
    } catch (...) {
        rad3d_session_destroy(next);
        throw;
    }
    rad3d_session_destroy(e.doc);
    e.doc = next;
    applySketchView(e, std::move(view));
    ++e.undoDepth;
    e.error.clear();
    return RAD_COMMIT;
}

bool undoEngine(Engine& e) {
    if (!e.doc || e.readOnly || e.undoDepth <= 0) return false;
    e.discardDrag();
    const bool hadRedo = rad3d_can_redo(e.doc) != 0;
    if (rad3d_undo(e.doc) != 0) return false;
    try {
        SketchView view = computeSketchView(e.doc, e.sketchId);
        applySketchView(e, std::move(view));
    } catch (...) {
        if (!hadRedo) rad3d_redo(e.doc);
        throw;
    }
    --e.undoDepth;
    e.error.clear();
    return true;
}

jdoubleArray toDoubleArray(JNIEnv* env, const std::vector<double>& values) {
    jdoubleArray array = env->NewDoubleArray(static_cast<jsize>(values.size()));
    if (array && !values.empty())
        env->SetDoubleArrayRegion(array, 0, static_cast<jsize>(values.size()), values.data());
    return array;
}

jintArray toIntArray(JNIEnv* env, const std::vector<jint>& values) {
    jintArray array = env->NewIntArray(static_cast<jsize>(values.size()));
    if (array && !values.empty())
        env->SetIntArrayRegion(array, 0, static_cast<jsize>(values.size()), values.data());
    return array;
}

jdoubleArray frameArray(JNIEnv* env, uint32_t status, const rad_drag_frame& frame,
                        const rad_uv* points, uint32_t count) {
    std::vector<double> values = {
        static_cast<double>(status), static_cast<double>(frame.intent),
        static_cast<double>(frame.snapped), frame.source.u, frame.source.v,
        frame.target.u, frame.target.v};
    if (points && count > 0) {
        values.reserve(values.size() + count * 2);
        for (uint32_t i = 0; i < count; ++i) {
            values.push_back(points[i].u);
            values.push_back(points[i].v);
        }
    }
    return toDoubleArray(env, values);
}

// M3 read-only hit/selection/measure smoke probe. It runs the same shared C
// ABI that the iPad adapter uses, on the Android arm64 build, without
// altering the M2 document bridge. UI selection on Android remains future work.
bool selectionProbe() {
    const rad_segment_view segments[] = {
        {{20, 0}, {0, 0}, {0, 0}, 0, 0},
        {{20, 20}, {0, 0}, {0, 0}, 0, 0},
        {{0, 0}, {0, 0}, {0, 0}, 0, 0},
        {{70, 0}, {0, 0}, {0, 0}, 0, 0},
        {{90, 0}, {80, 10}, {0, 0}, RAD_SEGMENT_ARC, 0},
        {{100, 0}, {0, 0}, {0, 0}, 0, 0},
        {{10, 30}, {0, 0}, {0, 0}, 0, 0},
        {{40, 40}, {0, 0}, {30, 30}, RAD_SEGMENT_RESTART, 0},
    };
    const rad_profile_view profiles[] = {
        {{0, 0}, 0, 0, 3, 0, 0, 0},
        {{50, 10}, 5, 3, 0, 0, 0, 0},
        {{60, 0}, 0, 3, 3, 0, 0, 0},
        {{0, 30}, 0, 6, 2, 0, 0, 0},
    };
    rad_hit_config config{};
    config.size = sizeof(config);
    config.include_vertices = 1;
    config.origin_x = 100;
    config.origin_y = 300;
    config.scale = 5;
    config.rotation = 0;
    config.tolerance = 14;
    config.vertex_priority = 7;
    auto view = [](rad_uv world) { return rad_uv{100 + world.u * 5, 300 - world.v * 5}; };
    auto hit = [&](rad_uv world, uint32_t kind, uint32_t contour, uint32_t index) {
        const rad_uv point = view(world);
        rad_hit out{};
        return rad_pick_v1(&config, profiles, 4, segments, 8, point.u, point.v, &out) == 1 &&
               out.pick.kind == kind && out.pick.contour == contour && out.pick.index == index;
    };
    if (!hit({20.5, 0.3}, RAD_HIT_VERTEX, 0, 1)) return false;
    if (!hit({10, 0.8}, RAD_HIT_EDGE, 0, 0)) return false;
    if (!hit({55, 10}, RAD_HIT_CIRCLE, 1, 0)) return false;
    if (!hit({80, 10}, RAD_HIT_EDGE, 2, 1)) return false;
    if (!hit({30, 30}, RAD_HIT_EDGE, 3, 1)) return false;
    const rad_uv blank = view({200, 200});
    rad_hit out{};
    if (rad_pick_v1(&config, profiles, 4, segments, 8, blank.u, blank.v, &out) != 0)
        return false;
    rad_pick items[2]{};
    uint32_t count = 0;
    rad_hit first{{RAD_HIT_VERTEX, 0, 1}, 0};
    rad_hit second{{RAD_HIT_CIRCLE, 1, 0}, 0};
    if (rad_selection_toggle_v1(items, &count, 2, &first) != 1 || count != 1) return false;
    if (rad_selection_toggle_v1(items, &count, 2, &second) != 1 || count != 2) return false;
    if (rad_selection_toggle_v1(items, &count, 2, &first) != 1 || count != 1 ||
        items[0].kind != RAD_HIT_CIRCLE)
        return false;
    rad_hit_config bad = config;
    bad.size = 0;
    if (rad_pick_v1(&bad, profiles, 4, segments, 8, 100, 300, &out) != -1) return false;
    rad_measure measure{};
    if (rad_measure_v1(profiles, 4, segments, 8, {RAD_HIT_EDGE, 2, 1}, &measure) != 1 ||
        measure.kind != RAD_MEASURE_ARC)
        return false;
    double value = 0;
    rad_uv anchor{};
    if (rad_measure_value_v1(&measure, RAD_MEASURE_RADIUS, 0, &value) != 1 ||
        std::abs(value - 10) > 1e-9 ||
        rad_measure_point_v1(&measure, RAD_MEASURE_MIDDLE, &anchor) != 1 ||
        std::abs(anchor.u - 80) > 1e-9 || std::abs(anchor.v - 10) > 1e-9)
        return false;
    return true;
}

bool motionProbe() {
    const rad_segment_view segments[] = {
        {{20, 0}, {0, 0}, {0, 0}, 0, 0},
        {{40, 0}, {30, 20}, {0, 0}, RAD_SEGMENT_ARC, 0},
        {{28, 15}, {0, 0}, {0, 0}, 0, 0},
        {{20, -15}, {0, 0}, {0, 0}, 0, 0},
    };
    const rad_profile_view profiles[] = {
        {{0, 0}, 0, 0, 2, 0, 0, 0},
        {{25, 12}, 0, 2, 1, 0, 0, 0},
        {{20, 0}, 0, 3, 1, 0, 0, 0},
    };
    const rad_motion_constraint coincident{RAD_MOTION_COINCIDENT, 0, 1, 2, 0, 0, 0};
    auto run = [&](const rad_motion_config& cfg, const std::vector<rad_pick>& selection,
                   rad_profile_view outProfiles[3], rad_segment_view outSegments[4],
                   rad_motion_frame& frame) {
        return rad_motion_update_v1(&cfg, profiles, 3, segments, 4, selection.data(),
                                    static_cast<uint32_t>(selection.size()), &coincident, 1,
                                    outProfiles, outSegments, &frame) == 1;
    };
    rad_motion_config config{};
    config.size = sizeof(config);
    config.has_handle = 1;
    config.handle = {RAD_HIT_EDGE, 0, 0};
    config.handle_end = 1;
    config.snap = 1;
    config.origin = {20, 0};
    config.tip = {25.6, 11.8};
    config.tolerance = 1;
    rad_profile_view endpointProfiles[3]{};
    rad_segment_view endpointSegments[4]{};
    rad_motion_frame frame{};
    if (!run(config, {}, endpointProfiles, endpointSegments, frame)) return false;
    if (frame.snapped != 1 || frame.target.u != 25 || frame.target.v != 12) return false;
    if (endpointProfiles[0].start.u != 0 || endpointProfiles[0].start.v != 0) return false;
    if (endpointSegments[0].end.u != 25 || endpointSegments[0].end.v != 12) return false;
    if (endpointSegments[1].end.u != 40 || endpointSegments[1].end.v != 0) return false;
    if (endpointProfiles[2].start.u != 25 || endpointProfiles[2].start.v != 12) return false;
    rad_measure original{};
    rad_measure moved{};
    if (rad_measure_v1(profiles, 3, segments, 4, {RAD_HIT_EDGE, 0, 1}, &original) != 1 ||
        rad_measure_v1(endpointProfiles, 3, endpointSegments, 4, {RAD_HIT_EDGE, 0, 1},
                       &moved) != 1 ||
        std::abs(original.sweep - moved.sweep) > 1e-9)
        return false;
    config.has_handle = 0;
    config.tip = {25.6, 11.8};
    rad_profile_view groupProfiles[3]{};
    rad_segment_view groupSegments[4]{};
    if (!run(config, {{RAD_HIT_EDGE, 0, 0}, {RAD_HIT_EDGE, 0, 1}}, groupProfiles,
             groupSegments, frame))
        return false;
    if (frame.snapped != 1 || groupProfiles[0].start.u != 5 ||
        groupProfiles[0].start.v != 12 || groupSegments[0].end.u != 25 ||
        groupSegments[1].end.u != 45 || groupSegments[1].end.v != 12 ||
        groupSegments[1].through.u != 35 || groupSegments[1].through.v != 32 ||
        groupProfiles[2].start.u != 25 || groupProfiles[2].start.v != 12)
        return false;
    return true;
}

bool editProbe() {
    const rad_segment_view segments[] = {
        {{10, 0}, {5, 5}, {0, 0}, RAD_SEGMENT_ARC, 0},
    };
    const rad_profile_view profiles[] = {
        {{0, 0}, 0, 0, 1, 0, 0, 0},
    };
    rad_profile_view outProfiles[1]{};
    rad_segment_view outSegments[1]{};
    rad_edit_result result{};
    if (rad_measure_edit_v1(profiles, 1, segments, 1, {RAD_HIT_EDGE, 0, 0},
                            RAD_MEASURE_RADIUS, 0, 8, outProfiles, outSegments,
                            &result) != 1 ||
        result.kind != RAD_EDIT_RESHAPE)
        return false;
    rad_measure measure{};
    if (rad_measure_v1(outProfiles, 1, outSegments, 1, {RAD_HIT_EDGE, 0, 0}, &measure) != 1 ||
        std::abs(measure.radius - 8) > 1e-9)
        return false;
    rad_uv middle{};
    if (rad_measure_point_v1(&measure, RAD_MEASURE_MIDDLE, &middle) != 1 ||
        std::abs(middle.u - 5) > 1e-9 || std::abs(middle.v - 8) > 1e-9)
        return false;
    if (rad_measure_edit_v1(profiles, 1, segments, 1, {RAD_HIT_EDGE, 0, 0},
                            RAD_MEASURE_RADIUS, 0, 0, outProfiles, outSegments,
                            &result) != 0)
        return false;
    const rad_segment_view lineSegments[] = {{{15, 6}, {0, 0}, {0, 0}, 0, 0}};
    const rad_profile_view lineProfiles[] = {{{1, 2}, 0, 0, 1, 0, 0, 0}};
    if (rad_measure_edit_v1(lineProfiles, 1, lineSegments, 1, {RAD_HIT_EDGE, 0, 0},
                            RAD_MEASURE_LENGTH, 0, 25, outProfiles, outSegments,
                            &result) != 1 ||
        result.kind != RAD_EDIT_DIMENSION || result.value != 25)
        return false;
    return true;
}

bool recognitionProbe() {
    const double pi = std::acos(-1.0);
    std::array<rad_uv, 81> arc{};
    for (int i = 0; i <= 80; ++i) {
        const double angle = 1.2 * i / 80;
        arc[i] = {40 * std::cos(angle), 40 * std::sin(angle)};
    }
    rad_stroke stroke{};
    if (rad_recognize_stroke_v1(arc.data(), 81, &stroke) != 1 ||
        stroke.kind != RAD_STROKE_ARC || std::abs(stroke.radius - 40) > 0.2 ||
        std::abs(stroke.sweep - 1.2) > 0.02)
        return false;
    rad_arc_tracker* tracker = rad_arc_tracker_create_v1();
    if (!tracker) return false;
    bool arcSeen = false;
    std::array<rad_uv, 41> path{};
    for (int i = 0; i <= 40; ++i) {
        const double angle = pi * i / 40;
        path[i] = {90 * std::cos(angle), 90 * std::sin(angle)};
        rad_stroke live{};
        if (rad_arc_tracker_update_v1(tracker, path.data(), static_cast<uint32_t>(i + 1),
                                      path[0], path[i], &live) != 1) {
            rad_arc_tracker_destroy_v1(tracker);
            return false;
        }
        if (live.kind == RAD_STROKE_ARC && std::abs(live.radius - 90) < 1.5 &&
            std::abs(live.sweep - angle) < 0.03)
            arcSeen = true;
    }
    rad_arc_tracker_destroy_v1(tracker);
    return arcSeen;
}

bool slotProbe() {
    rad_profile_view profile{};
    rad_segment_view segments[4]{};
    rad_slot_config config{{0, 0}, {40, 0}, 10};
    if (rad_slot_profile_v1(&config, &profile, segments) != 1 ||
        profile.segment_count != 4)
        return false;
    rad_profile_view profiles[1]{profile};
    rad_measure measure{};
    if (rad_measure_v1(profiles, 1, segments, 4, {RAD_HIT_EDGE, 0, 1}, &measure) != 1 ||
        std::abs(measure.radius - 5) > 1e-9)
        return false;
    rad_hit_config hitConfig{sizeof(rad_hit_config), 1, 100, 300, 5, 0, 14, 7};
    rad_hit hit{};
    if (rad_pick_v1(&hitConfig, profiles, 1, segments, 4, 200, 275, &hit) != 1 ||
        hit.pick.kind != RAD_HIT_EDGE || hit.pick.index != 0)
        return false;
    std::vector<rad_pick> selection{
        {RAD_HIT_EDGE, 0, 0}, {RAD_HIT_EDGE, 0, 1},
        {RAD_HIT_EDGE, 0, 2}, {RAD_HIT_EDGE, 0, 3}};
    rad_motion_config motion{};
    motion.size = sizeof(motion);
    motion.snap = 1;
    motion.origin = {0, 5};
    motion.tip = {6, 2};
    motion.tolerance = 0;
    rad_profile_view outProfiles[1]{};
    rad_segment_view outSegments[4]{};
    rad_motion_frame frame{};
    if (rad_motion_update_v1(&motion, profiles, 1, segments, 4, selection.data(), 4,
                             nullptr, 0, outProfiles, outSegments, &frame) != 1)
        return false;
    if (outProfiles[0].start.u != 6 || outProfiles[0].start.v != 2 ||
        outSegments[1].through.u != 51 || outSegments[1].through.v != -3 ||
        outSegments[3].end.u != 6 || outSegments[3].end.v != 2)
        return false;
    return true;
}

int m3ToolsProbe() {
    int bits = 0;
    try {
        if (motionProbe()) bits |= 1;
        if (editProbe()) bits |= 2;
        if (recognitionProbe()) bits |= 4;
        if (slotProbe()) bits |= 8;
    } catch (...) {
        return 0;
    }
    return bits;
}

bool solidProbe() {
    rad_ref3d items[4]{};
    uint32_t count = 0;
    count = rad_selection3d_tap_v1(items, count, 4, 1, 2, 1);
    if (count != 1 || items[0].body != 1 || items[0].element != 2) return false;
    count = rad_selection3d_tap_v1(items, count, 4, 3, 4, 1);
    count = rad_selection3d_tap_v1(items, count, 4, 1, 2, 1);
    if (count != 1 || items[0].body != 3) return false;
    count = rad_selection3d_tap_v1(items, count, 4, 0, 0, 1);
    if (count != 0) return false;

    constexpr uint32_t side = 5, radius = 2;
    uint32_t samples[side * side * 2]{};
    auto put = [&](uint32_t x, uint32_t y, uint32_t body, uint32_t element) {
        const uint32_t i = y * side + x;
        samples[i * 2] = body;
        samples[i * 2 + 1] = element;
    };
    put(0, 0, 9, 9);
    put(2, 2, 1, 10);
    put(3, 2, 2, 20);
    rad_ref3d picked{};
    if (rad_pick3d_nearest_v1(samples, side, radius, &picked) != 1 ||
        picked.body != 1 || picked.element != 10)
        return false;

    rad_face_drag drag{};
    if (rad_face_drag_init_v1(&drag, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 100, 100, 10) != 1 ||
        drag.front_facing != 1 || drag.points_per_mm < 4.149 || drag.points_per_mm > 4.151)
        return false;
    const double unit = 0.415 * 100.0 / 10.0;
    if (std::abs(rad_face_drag_distance_v1(drag, 0, -unit * 5) - 5) > 1e-9 ||
        std::abs(rad_face_drag_distance_v1(drag, 0, unit * 5) + 5) > 1e-9)
        return false;
    if (rad_face_drag_init_v1(&drag, 1, 2, 0, 0, -1, 0, 0, 0, 0, 1.5, 100, 100, 10) != 1 ||
        drag.front_facing != 0 || drag.axis_x != -1 || drag.axis_y != 0)
        return false;
    const double sideUnit = 0.415 * 100.0 / 10.0 * 1.5;
    return std::abs(rad_face_drag_distance_v1(drag, -sideUnit * 4, 0) - 4) < 1e-9;
}

struct SessionDeleter {
    void operator()(rad3d_session* session) const {
        if (session) rad3d_session_destroy(session);
    }
};
using SessionPtr = std::unique_ptr<rad3d_session, SessionDeleter>;

std::string interopSummary(const char* verb, rad3d_session* session) {
    double volume = 0;
    if (rad3d_volume_mm3(session, &volume) != 0) throw std::runtime_error(rad3d_last_error());
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(6) << volume;
    return std::string("PASS ") + verb + " stage=" + std::to_string(rad3d_plate_stage(session)) +
           " body=" + std::to_string(rad3d_body_count(session)) + " volume=" + out.str() +
           " revision=" + std::to_string(rad3d_revision(session));
}

std::string runInterop(int action, const std::string& input, const std::string& output) {
    auto open = [](const std::string& path) {
        SessionPtr session(rad3d_open_project(path.c_str()));
        if (!session) throw std::runtime_error(rad3d_last_error());
        return session;
    };
    if (action == 0) {
        if (output.empty()) throw std::runtime_error("Missing interop output path");
        SessionPtr base(rad3d_session_create());
        if (!base) throw std::runtime_error("Failed to create session");
        SessionPtr next(rad3d_plate_next(base.get(), rad3d_revision(base.get()), RAD3D_BLANK,
                                         80, 50, 6));
        if (!next) throw std::runtime_error(rad3d_last_error());
        if (rad3d_save_project(next.get(), output.c_str(), 1, 0) != 0)
            throw std::runtime_error(rad3d_last_error());
        return interopSummary("android create", next.get());
    }
    if (action == 1) {
        if (output.empty()) throw std::runtime_error("Missing interop output path");
        SessionPtr opened = open(input);
        const int stage = rad3d_plate_stage(opened.get());
        int plateAction = 0;
        double a = 0, b = 0, c = 0;
        if (stage == 1) {
            plateAction = RAD3D_BORE; a = 40; b = 25; c = 10;
        } else if (stage == 2) {
            plateAction = RAD3D_ROUND; a = 3;
        } else {
            throw std::runtime_error("No next plate stage in input project");
        }
        SessionPtr next(rad3d_plate_next(opened.get(), rad3d_revision(opened.get()), plateAction,
                                         a, b, c));
        if (!next) throw std::runtime_error(rad3d_last_error());
        if (rad3d_save_project(next.get(), output.c_str(), 1, 0) != 0)
            throw std::runtime_error(rad3d_last_error());
        return interopSummary("android edit", next.get());
    }
    if (action == 2) {
        SessionPtr opened = open(input);
        return interopSummary("android verify", opened.get());
    }
    if (action == 3) {
        if (output.empty()) throw std::runtime_error("Missing interop output path");
        SessionPtr opened = open(input);
        if (rad3d_save_project(opened.get(), output.c_str(), 1, 0) != 0)
            throw std::runtime_error(rad3d_last_error());
        return interopSummary("android resave", opened.get());
    }
    throw std::runtime_error("Unknown interop action");
}

bool readScopeProbe(const std::string& dir) {
    auto join = [&](const char* name) { return dir + "/" + name; };
    const std::string first = "两线样件";
    const std::string second = "另一草图";
    SessionPtr doc(rad3d_session_create());
    if (!doc) throw std::runtime_error("read-scope: cannot create session");
    rad3d_edit extrude{};
    extrude.operation = R3_NEW;
    extrude.plane = 0;
    extrude.profile = 0;
    extrude.amount = 6;
    const double rectangle[4] = {0, 0, 80, 50};
    rad3d_session* next =
        rad3d_edit_next(doc.get(), rad3d_revision(doc.get()), extrude, rectangle, 4);
    if (!next) throw std::runtime_error(std::string("read-scope body: ") + rad3d_last_error());
    doc.reset(next);
    auto putSketch = [&](const char* payload) {
        rad3d_session* updated =
            rad3d_sketch_next(doc.get(), rad3d_revision(doc.get()), payload);
        if (!updated) throw std::runtime_error(std::string("read-scope sketch: ") + rad3d_last_error());
        doc.reset(updated);
    };
    putSketch(R"json({"action":"put","id":0,"name":"两线样件","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[20,0],"through":null,"restart":null},{"end":[20,20],"through":null,"restart":null}]}],"constraints":[]})json");
    putSketch(R"json({"action":"put","id":0,"name":"另一草图","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[5,5],"radius":0,"chain":[{"end":[15,5],"through":null,"restart":null}]}],"constraints":[]})json");

    auto verifyOther = [&](const char* contents) {
        rapidjson::Document parsed;
        parsed.Parse(contents);
        if (parsed.HasParseError() || !parsed.IsArray())
            throw std::runtime_error("read-scope: invalid sketches snapshot");
        bool found = false;
        for (const auto& item : parsed.GetArray()) {
            if (!item.IsObject() || !item.HasMember("name") || !item["name"].IsString())
                continue;
            const std::string name(item["name"].GetString(), item["name"].GetStringLength());
            if (name != second) continue;
            if (!item.HasMember("profiles") || !item["profiles"].IsArray() ||
                item["profiles"].Empty())
                throw std::runtime_error("read-scope: other sketch lost profiles");
            const auto& profile = item["profiles"][0];
            if (profile["start"][0].GetDouble() != 5 || profile["start"][1].GetDouble() != 5)
                throw std::runtime_error("read-scope: other sketch start changed");
            if (profile["chain"][0]["end"][0].GetDouble() != 15 ||
                profile["chain"][0]["end"][1].GetDouble() != 5)
                throw std::runtime_error("read-scope: other sketch end changed");
            found = true;
        }
        if (!found) throw std::runtime_error("read-scope: other sketch missing");
    };

    const std::string inPath = join("read-scope-in.rad3d");
    const std::string outPath = join("read-scope-out.rad3d");
    std::remove(inPath.c_str());
    std::remove(outPath.c_str());
    if (rad3d_save_project(doc.get(), inPath.c_str(), 1, 0) != 0)
        throw std::runtime_error(std::string("read-scope save: ") + rad3d_last_error());

    auto e = openEngine(inPath);
    if (!e || e->sketchName != first || e->points.size() != 3)
        throw std::runtime_error("read-scope: arbitrary-name sketch was not selected");
    if (std::abs(e->points[0].u) > 1e-9 || std::abs(e->points[1].u - 20) > 1e-9 ||
        std::abs(e->points[2].v - 20) > 1e-9)
        throw std::runtime_error("read-scope: two adjacent lines geometry mismatch");
    const char* before = rad3d_sketches_json(e->doc);
    if (!before) throw std::runtime_error("read-scope: sketches JSON missing");
    verifyOther(before);
    const int firstId = e->sketchId;
    int secondId = 0;
    {
        rapidjson::Document parsed;
        parsed.Parse(before);
        if (!parsed.HasParseError() && parsed.IsArray()) {
            for (const auto& item : parsed.GetArray()) {
                if (item.IsObject() && item.HasMember("id") && item["id"].IsInt() &&
                    item.HasMember("name") && item["name"].IsString() &&
                    std::string(item["name"].GetString(), item["name"].GetStringLength()) == second)
                    secondId = item["id"].GetInt();
            }
        }
    }
    if (secondId == 0) throw std::runtime_error("read-scope: second sketch id missing");
    reloadSketch(*e, secondId);
    if (e->sketchName != second || e->points.size() != 2)
        throw std::runtime_error("read-scope: selecting second sketch by id failed");
    reloadSketch(*e, firstId);
    if (e->sketchName != first || e->points.size() != 3)
        throw std::runtime_error("read-scope: selecting first sketch by id failed");

    std::vector<rad_uv> moved = e->points;
    moved[1] = rad_uv{25.0, 12.0};
    if (!buildMovePointsJson(*e, e->points).empty())
        throw std::runtime_error("read-scope: unchanged drag produced a move command");
    const uint64_t beforeCommitRevision = rad3d_revision(e->doc);
    if (commitDragPoints(*e, moved, beforeCommitRevision) != RAD_COMMIT)
        throw std::runtime_error(std::string("read-scope movePoints: ") + rad3d_last_error());
    if (e->sketchName != first || e->points.size() != 3 ||
        std::abs(e->points[1].u - 25) > 1e-9 || std::abs(e->points[1].v - 12) > 1e-9)
        throw std::runtime_error("read-scope: movePoints did not preserve name/points");
    // Unchanged commit must neither advance revision nor add an undo step.
    const uint64_t committedRevision = rad3d_revision(e->doc);
    const uint64_t committedUndoDepth = static_cast<uint64_t>(e->undoDepth);
    if (commitDragPoints(*e, e->points, committedRevision) != RAD_UNCHANGED ||
        rad3d_revision(e->doc) != committedRevision ||
        static_cast<uint64_t>(e->undoDepth) != committedUndoDepth)
        throw std::runtime_error("read-scope: no-op drag changed document or undo depth");
    const char* after = rad3d_sketches_json(e->doc);
    if (!after) throw std::runtime_error("read-scope: sketches JSON missing after reshape");
    verifyOther(after);
    if (rad3d_save_project(e->doc, outPath.c_str(), 1, 0) != 0)
        throw std::runtime_error(std::string("read-scope resave: ") + rad3d_last_error());

    auto reopened = openEngine(outPath);
    if (!reopened || reopened->sketchName != first || reopened->points.size() != 3 ||
        std::abs(reopened->points[1].u - 25) > 1e-9 || std::abs(reopened->points[1].v - 12) > 1e-9)
        throw std::runtime_error("read-scope: reopened edited arbitrary-name sketch mismatch");
    const char* reopenedJson = rad3d_sketches_json(reopened->doc);
    if (!reopenedJson) throw std::runtime_error("read-scope: reopened sketches JSON missing");
    verifyOther(reopenedJson);

    // A pure circle/ellipse project is outside the straight-line edit scope: it
    // must still open read-only, refuse undo/writes and survive save/reopen intact.
    SessionPtr refuseDoc(rad3d_session_create());
    if (!refuseDoc) throw std::runtime_error("read-scope: cannot create refuse session");
    rad3d_session* refuseNext =
        rad3d_edit_next(refuseDoc.get(), rad3d_revision(refuseDoc.get()), extrude, rectangle, 4);
    if (!refuseNext) throw std::runtime_error(std::string("read-scope refuse body: ") + rad3d_last_error());
    refuseDoc.reset(refuseNext);
    const char* circleSketch = R"json({"action":"put","id":0,"name":"圆草图","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[40,25],"radius":5,"chain":[]}],"constraints":[]})json";
    refuseNext = rad3d_sketch_next(refuseDoc.get(), rad3d_revision(refuseDoc.get()), circleSketch);
    if (!refuseNext) throw std::runtime_error(std::string("read-scope refuse sketch: ") + rad3d_last_error());
    refuseDoc.reset(refuseNext);
    const std::string refusePath = join("read-scope-arc.rad3d");
    const std::string refuseOut = join("read-scope-arc-out.rad3d");
    std::remove(refusePath.c_str());
    std::remove(refuseOut.c_str());
    if (rad3d_save_project(refuseDoc.get(), refusePath.c_str(), 1, 0) != 0)
        throw std::runtime_error(std::string("read-scope refuse save: ") + rad3d_last_error());
    {
        auto circleEngine = openEngine(refusePath);
        if (!circleEngine || !circleEngine->readOnly || !circleEngine->points.empty() ||
            !circleEngine->edges.empty() || circleEngine->readOnlyReason.empty() ||
            rad3d_body_count(circleEngine->doc) != 1)
            throw std::runtime_error("read-scope: circle project did not open as read-only view");
        if (undoEngine(*circleEngine) || commitDragPoints(*circleEngine, {}, rad3d_revision(circleEngine->doc)) != RAD_ABORT)
            throw std::runtime_error("read-scope: read-only circle engine accepted a write/undo");
        if (rad3d_save_project(circleEngine->doc, refuseOut.c_str(), 1, 0) != 0)
            throw std::runtime_error(std::string("read-scope circle resave: ") + rad3d_last_error());
        SessionPtr reread(rad3d_open_project(refuseOut.c_str()));
        if (!reread) throw std::runtime_error(std::string("read-scope circle reopen: ") + rad3d_last_error());
        rapidjson::Document snap;
        snap.Parse(rad3d_sketches_json(reread.get()));
        bool foundCircle = false;
        for (const auto& item : snap.GetArray()) {
            if (item["name"].IsString() && std::string(item["name"].GetString()) == "圆草图") {
                const auto& p = item["profiles"][0];
                if (p["radius"].GetDouble() != 5.0 || p["start"][0].GetDouble() != 40.0 ||
                    p["chain"].Size() != 0)
                    throw std::runtime_error("read-scope: circle profile was modified on resave");
                foundCircle = true;
            }
        }
        if (!foundCircle) throw std::runtime_error("read-scope: circle sketch lost after resave");
    }

    // Mixed project: an editable pure-straight sketch plus an ellipse sketch and
    // a construction sketch. Moving/undoing the straight sketch must never alter
    // ellipse axes or construction geometry, even on reopen.
    {
        SessionPtr mixDoc(rad3d_session_create());
        if (!mixDoc) throw std::runtime_error("read-scope: cannot create mixed session");
        rad3d_session* mixNext =
            rad3d_edit_next(mixDoc.get(), rad3d_revision(mixDoc.get()), extrude, rectangle, 4);
        if (!mixNext) throw std::runtime_error(std::string("read-scope mix body: ") + rad3d_last_error());
        mixDoc.reset(mixNext);
        auto putMix = [&](const char* payload) {
            mixNext = rad3d_sketch_next(mixDoc.get(), rad3d_revision(mixDoc.get()), payload);
            if (!mixNext) throw std::runtime_error(std::string("read-scope mix put: ") + rad3d_last_error());
            mixDoc.reset(mixNext);
        };
        putMix(R"json({"action":"put","id":0,"name":"可编辑直线","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[20,0]},{"end":[20,20]}]}],"constraints":[]})json");
        putMix(R"json({"action":"put","id":0,"name":"椭圆保留","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[60,10],"radius":0,"ellipse":{"x":8,"y":4,"angle":0.3},"chain":[]}],"constraints":[]})json");
        putMix(R"json({"action":"put","id":0,"name":"构造保留","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,60],"radius":0,"construction":true,"chain":[{"end":[30,60]}]}],"constraints":[]})json");
        const std::string mixPath = join("read-scope-mixed.rad3d");
        std::remove(mixPath.c_str());
        if (rad3d_save_project(mixDoc.get(), mixPath.c_str(), 1, 0) != 0)
            throw std::runtime_error(std::string("read-scope mix save: ") + rad3d_last_error());
        auto mixEngine = openEngine(mixPath);
        if (!mixEngine || mixEngine->readOnly || mixEngine->sketchName != "可编辑直线")
            throw std::runtime_error("read-scope: mixed project did not select editable straight sketch");
        auto profileJsonOf = [&](const rad3d_session* session, const char* wanted) {
            rapidjson::Document snap;
            snap.Parse(rad3d_sketches_json(session));
            for (const auto& item : snap.GetArray()) {
                if (item["name"].IsString() && std::string(item["name"].GetString()) == wanted) {
                    rapidjson::StringBuffer buffer;
                    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
                    item["profiles"].Accept(writer);
                    return std::string(buffer.GetString(), buffer.GetSize());
                }
            }
            return std::string{};
        };
        const std::string ellipseBefore = profileJsonOf(mixEngine->doc, "椭圆保留");
        const std::string constrBefore = profileJsonOf(mixEngine->doc, "构造保留");
        std::vector<rad_uv> mixMoved = mixEngine->points;
        mixMoved[1] = rad_uv{27.0, 5.0};
        if (commitDragPoints(*mixEngine, mixMoved, rad3d_revision(mixEngine->doc)) != RAD_COMMIT)
            throw std::runtime_error("read-scope: mixed straight commit failed");
        if (profileJsonOf(mixEngine->doc, "椭圆保留") != ellipseBefore ||
            profileJsonOf(mixEngine->doc, "构造保留") != constrBefore ||
            std::abs(mixEngine->points[1].u - 27.0) > 1e-9)
            throw std::runtime_error("read-scope: moving straight sketch altered ellipse/construction");
        if (!undoEngine(*mixEngine) || std::abs(mixEngine->points[1].u - 20.0) > 1e-9 ||
            profileJsonOf(mixEngine->doc, "椭圆保留") != ellipseBefore ||
            profileJsonOf(mixEngine->doc, "构造保留") != constrBefore)
            throw std::runtime_error("read-scope: mixed undo did not restore cleanly");
        // Switching explicitly to an ellipse sketch must refuse without clobbering current view.
        int ellipseId = 0;
        {
            rapidjson::Document snap;
            snap.Parse(rad3d_sketches_json(mixEngine->doc));
            for (const auto& item : snap.GetArray()) {
                if (item["name"].IsString() && std::string(item["name"].GetString()) == "椭圆保留")
                    ellipseId = item["id"].GetInt();
            }
        }
        bool refusedSwitch = false;
        try {
            reloadSketch(*mixEngine, ellipseId);
        } catch (const std::exception&) {
            refusedSwitch = true;
        }
        if (!refusedSwitch || mixEngine->sketchName != "可编辑直线" || mixEngine->points.size() != 3)
            throw std::runtime_error("read-scope: refused switch modified the current view");
    }

    // Pure ellipse project also opens read-only without throwing.
    {
        SessionPtr ellDoc(rad3d_session_create());
        rad3d_session* ellNext =
            rad3d_edit_next(ellDoc.get(), rad3d_revision(ellDoc.get()), extrude, rectangle, 4);
        if (!ellNext) throw std::runtime_error("read-scope ellipse body failed");
        ellDoc.reset(ellNext);
        ellNext = rad3d_sketch_next(ellDoc.get(), rad3d_revision(ellDoc.get()),
            R"json({"action":"put","id":0,"name":"纯椭圆","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[50,30],"radius":0,"ellipse":{"x":12,"y":6,"angle":0.5},"chain":[]}],"constraints":[]})json");
        if (!ellNext) throw std::runtime_error("read-scope ellipse put failed");
        ellDoc.reset(ellNext);
        const std::string ellPath = join("read-scope-ellipse.rad3d");
        std::remove(ellPath.c_str());
        if (rad3d_save_project(ellDoc.get(), ellPath.c_str(), 1, 0) != 0)
            throw std::runtime_error("read-scope ellipse save failed");
        auto ellEngine = openEngine(ellPath);
        bool ellipseKept = false;
        if (ellEngine && ellEngine->readOnly && ellEngine->points.empty() &&
            rad3d_body_count(ellEngine->doc) == 1) {
            rapidjson::Document snap;
            snap.Parse(rad3d_sketches_json(ellEngine->doc));
            for (const auto& item : snap.GetArray()) {
                if (item["name"].IsString() && std::string(item["name"].GetString()) == "纯椭圆" &&
                    item["profiles"][0].HasMember("ellipse") &&
                    item["profiles"][0]["ellipse"]["x"].GetDouble() == 12.0 &&
                    item["profiles"][0]["ellipse"]["y"].GetDouble() == 6.0)
                    ellipseKept = true;
            }
        }
        if (!ellipseKept)
            throw std::runtime_error("read-scope: pure ellipse project was not preserved read-only");
    }

    // Referenced/constrained straight sketch: displayable as a read-only
    // snapshot; editing entry points must refuse writes.
    SessionPtr refDoc(rad3d_session_create());
    if (!refDoc) throw std::runtime_error("read-scope: cannot create referenced session");
    rad3d_session* refNext =
        rad3d_edit_next(refDoc.get(), rad3d_revision(refDoc.get()), extrude, rectangle, 4);
    if (!refNext) throw std::runtime_error(std::string("read-scope ref body: ") + rad3d_last_error());
    refDoc.reset(refNext);
    const char* refSketch = R"json({"action":"put","id":0,"name":"引用矩形","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[80,0],"through":null,"restart":null},{"end":[80,50],"through":null,"restart":null},{"end":[0,50],"through":null,"restart":null},{"end":[0,0],"through":null,"restart":null}]}],"constraints":[]})json";
    refNext = rad3d_sketch_next(refDoc.get(), rad3d_revision(refDoc.get()), refSketch);
    if (!refNext) throw std::runtime_error(std::string("read-scope ref sketch: ") + rad3d_last_error());
    refDoc.reset(refNext);
    int refSketchId = 0;
    {
        const char* snaps = rad3d_sketches_json(refDoc.get());
        rapidjson::Document parsed;
        parsed.Parse(snaps ? snaps : "");
        if (!parsed.HasParseError() && parsed.IsArray()) {
            for (const auto& item : parsed.GetArray()) {
                if (item.IsObject() && item.HasMember("id") && item["id"].IsInt() &&
                    item.HasMember("name") && item["name"].IsString() &&
                    std::string(item["name"].GetString(), item["name"].GetStringLength()) == "引用矩形") {
                    refSketchId = item["id"].GetInt();
                }
            }
        }
    }
    if (refSketchId == 0) throw std::runtime_error("read-scope: referenced sketch id missing");
    rad3d_session* formed = rad3d_sketch_form(refDoc.get(), rad3d_revision(refDoc.get()),
                                               refSketchId, 0, 0, 6.0, 0, 0);
    if (!formed) throw std::runtime_error(std::string("read-scope ref form: ") + rad3d_last_error());
    refDoc.reset(formed);
    const std::string refPath = join("read-scope-referenced.rad3d");
    std::remove(refPath.c_str());
    if (rad3d_save_project(refDoc.get(), refPath.c_str(), 1, 0) != 0)
        throw std::runtime_error(std::string("read-scope ref save: ") + rad3d_last_error());
    auto readOnly = openEngine(refPath);
    if (!readOnly || !readOnly->readOnly || readOnly->sketchName != "引用矩形" ||
        readOnly->points.size() < 4)
        throw std::runtime_error("read-scope: referenced sketch was not displayed read-only");

    // A constrained straight sketch is also displayable read-only, not editable.
    SessionPtr consDoc(rad3d_session_create());
    if (!consDoc) throw std::runtime_error("read-scope: cannot create constrained session");
    rad3d_session* consNext =
        rad3d_edit_next(consDoc.get(), rad3d_revision(consDoc.get()), extrude, rectangle, 4);
    if (!consNext) throw std::runtime_error(std::string("read-scope cons body: ") + rad3d_last_error());
    consDoc.reset(consNext);
    const char* consSketch = R"json({"action":"put","id":0,"name":"约束矩形","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[80,0],"through":null,"restart":null},{"end":[80,50],"through":null,"restart":null},{"end":[0,50],"through":null,"restart":null},{"end":[0,0],"through":null,"restart":null}]}],"constraints":[]})json";
    consNext = rad3d_sketch_next(consDoc.get(), rad3d_revision(consDoc.get()), consSketch);
    if (!consNext) throw std::runtime_error(std::string("read-scope cons sketch: ") + rad3d_last_error());
    consDoc.reset(consNext);
    int consSketchId = 0;
    {
        const char* snaps = rad3d_sketches_json(consDoc.get());
        rapidjson::Document parsed;
        parsed.Parse(snaps ? snaps : "");
        if (!parsed.HasParseError() && parsed.IsArray()) {
            for (const auto& item : parsed.GetArray()) {
                if (item.IsObject() && item.HasMember("id") && item["id"].IsInt() &&
                    item.HasMember("name") && item["name"].IsString() &&
                    std::string(item["name"].GetString(), item["name"].GetStringLength()) == "约束矩形")
                    consSketchId = item["id"].GetInt();
            }
        }
    }
    if (consSketchId == 0) throw std::runtime_error("read-scope: constrained sketch id missing");
    std::string constraint = std::string(R"json({"action":"constraint","id":)json") +
        std::to_string(consSketchId) +
        R"json(,"constraint":{"id":0,"kind":"horizontal","contour":0,"vertex":0,"edge":0,"contourB":0,"vertexB":0,"edgeB":0,"value":0}})json";
    consNext = rad3d_sketch_next(consDoc.get(), rad3d_revision(consDoc.get()), constraint.c_str());
    if (!consNext) throw std::runtime_error(std::string("read-scope cons apply: ") + rad3d_last_error());
    consDoc.reset(consNext);
    const std::string consPath = join("read-scope-constrained.rad3d");
    std::remove(consPath.c_str());
    if (rad3d_save_project(consDoc.get(), consPath.c_str(), 1, 0) != 0)
        throw std::runtime_error(std::string("read-scope cons save: ") + rad3d_last_error());
    auto consReadOnly = openEngine(consPath);
    if (!consReadOnly || !consReadOnly->readOnly || consReadOnly->sketchName != "约束矩形" ||
        consReadOnly->points.size() < 4)
        throw std::runtime_error("read-scope: constrained sketch was not displayed read-only");
    return true;
}

int m4SolidProbe() { return solidProbe() ? 1 : 0; }

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_org_rad3d_android_NativeEngine_nativeCreate(JNIEnv* env, jclass) {
    try {
        return reinterpret_cast<jlong>(createEngine().release());
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return 0;
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeSelectionProbe(JNIEnv*, jclass) {
    try {
        return selectionProbe() ? JNI_TRUE : JNI_FALSE;
    } catch (...) {
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rad3d_android_NativeEngine_nativeM3Probe(JNIEnv*, jclass) {
    return m3ToolsProbe();
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rad3d_android_NativeEngine_nativeM4Probe(JNIEnv*, jclass) {
    return m4SolidProbe();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeReadScopeProbe(JNIEnv* env, jclass, jstring dir) {
    try {
        if (!dir) throw std::runtime_error("Missing read-scope probe directory");
        const char* chars = env->GetStringUTFChars(dir, nullptr);
        if (!chars) throw std::runtime_error("Missing read-scope probe directory");
        std::string copy(chars);
        env->ReleaseStringUTFChars(dir, chars);
        return readScopeProbe(copy) ? JNI_TRUE : JNI_FALSE;
    } catch (const std::exception& error) {
        throwJava(env, error.what());
        return JNI_FALSE;
    } catch (...) {
        throwJava(env, "unknown read-scope probe error");
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeInterop(
    JNIEnv* env, jclass, jint action, jstring input, jstring output) {
    auto stringOf = [env](jstring value) {
        if (!value) return std::string();
        const char* chars = env->GetStringUTFChars(value, nullptr);
        if (!chars) return std::string();
        std::string copy(chars);
        env->ReleaseStringUTFChars(value, chars);
        return copy;
    };
    try {
        const std::string report = runInterop(action, stringOf(input), stringOf(output));
        return env->NewStringUTF(report.c_str());
    } catch (const std::exception& error) {
        return env->NewStringUTF((std::string("FAIL ") + error.what()).c_str());
    } catch (...) {
        return env->NewStringUTF("FAIL unknown interop error");
    }
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_rad3d_android_NativeEngine_nativeOpen(JNIEnv* env, jclass, jstring path) {
    try {
        if (!path) throw std::runtime_error("Missing project path");
        const char* chars = env->GetStringUTFChars(path, nullptr);
        if (!chars) throw std::runtime_error("Missing project path");
        std::string copy(chars);
        env->ReleaseStringUTFChars(path, chars);
        return reinterpret_cast<jlong>(openEngine(copy).release());
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return 0;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_rad3d_android_NativeEngine_nativeDestroy(JNIEnv*, jclass, jlong handle) {
    delete fromHandle(handle);
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_rad3d_android_NativeEngine_nativeRevision(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return e && e->doc ? static_cast<jlong>(rad3d_revision(e->doc)) : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rad3d_android_NativeEngine_nativeBodyCount(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return e && e->doc ? static_cast<jint>(rad3d_body_count(e->doc)) : 0;
}

extern "C" JNIEXPORT jdoubleArray JNICALL
Java_org_rad3d_android_NativeEngine_nativePoints(JNIEnv* env, jclass, jlong handle) {
    try {
        Engine* e = fromHandle(handle);
        if (!e) throw std::runtime_error("Invalid native engine handle");
        std::vector<double> values;
        values.reserve(e->points.size() * 2);
        for (const auto& point : e->points) {
            values.push_back(point.u);
            values.push_back(point.v);
        }
        return toDoubleArray(env, values);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jintArray JNICALL
Java_org_rad3d_android_NativeEngine_nativeEdges(JNIEnv* env, jclass, jlong handle) {
    try {
        Engine* e = fromHandle(handle);
        if (!e) throw std::runtime_error("Invalid native engine handle");
        std::vector<jint> values;
        values.reserve(e->edges.size() * 2);
        for (const auto& edge : e->edges) {
            if (edge.link == 3) continue;
            values.push_back(static_cast<jint>(edge.a));
            values.push_back(static_cast<jint>(edge.b));
        }
        return toIntArray(env, values);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rad3d_android_NativeEngine_nativeSelectedEdge(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return e ? e->selected : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_rad3d_android_NativeEngine_nativeSketchId(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return e ? static_cast<jint>(e->sketchId) : 0;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeLastError(JNIEnv* env, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return env->NewStringUTF(e ? e->error.c_str() : "Invalid native engine handle");
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeReadOnly(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return e && e->readOnly ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeReadOnlyReason(JNIEnv* env, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    return env->NewStringUTF(e ? e->readOnlyReason.c_str() : "");
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeSelectSketch(JNIEnv*, jclass, jlong handle, jint id) {
    Engine* e = fromHandle(handle);
    if (!e || !e->doc) return JNI_FALSE;
    try {
        e->error.clear();
        e->discardDrag();
        reloadSketch(*e, static_cast<int>(id));
        return JNI_TRUE;
    } catch (const std::exception& ex) {
        e->error = ex.what();
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeSketchJson(JNIEnv* env, jclass, jlong handle) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        const char* json = rad3d_sketches_json(e->doc);
        if (!json) throw std::runtime_error(rad3d_last_error());
        return env->NewStringUTF(json);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeDependencyJson(JNIEnv* env, jclass, jlong handle) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        const char* json = rad3d_dependencies_json(e->doc);
        if (!json) throw std::runtime_error(rad3d_last_error());
        return env->NewStringUTF(json);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rad3d_android_NativeEngine_nativeAffectedFeaturesJson(
    JNIEnv* env, jclass, jlong handle, jint kind, jint id) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        const char* json = rad3d_affected_features_json(e->doc, kind, id);
        if (!json) throw std::runtime_error(rad3d_last_error());
        return env->NewStringUTF(json);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeBeginDrag(
    JNIEnv* env, jclass, jlong handle, jdouble x, jdouble y, jlong timeUs, jlong pointerId,
    jdouble originX, jdouble originY, jdouble scale, jdouble rotation) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        e->error.clear();
        e->discardDrag();
        if (e->readOnly) {
            e->error = e->readOnlyReason;
            return JNI_FALSE;
        }
        rad_drag_config config{};
        config.size = sizeof(config);
        config.selected = static_cast<uint32_t>(e->selected);
        config.snap = e->snap ? 1 : 0;
        config.revision = rad3d_revision(e->doc);
        config.origin_x = originX;
        config.origin_y = originY;
        config.scale = scale;
        config.rotation = rotation;
        const rad_input down{static_cast<uint64_t>(timeUs), static_cast<uint64_t>(pointerId),
                             RAD_PEN, RAD_DOWN, x, y};
        rad_drag* drag = rad_drag_begin_v1(
            &config, e->points.data(), static_cast<uint32_t>(e->points.size()),
            e->edges.data(), static_cast<uint32_t>(e->edges.size()), &down);
        if (!drag) return JNI_FALSE;
        e->drag = drag;
        e->dragRevision = config.revision;
        e->dragPointer = static_cast<uint64_t>(pointerId);
        e->dragTime = static_cast<uint64_t>(timeUs);
        e->dragLastX = x;
        e->dragLastY = y;
        return JNI_TRUE;
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT jdoubleArray JNICALL
Java_org_rad3d_android_NativeEngine_nativeFeedDrag(
    JNIEnv* env, jclass, jlong handle, jlong revision, jint phase, jlong pointerId,
    jlongArray times, jdoubleArray xs, jdoubleArray ys) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        if (!e->drag) throw std::runtime_error("No active drag handle");
        if (!times || !xs || !ys) throw std::runtime_error("Missing input sample batch");
        const jsize count = env->GetArrayLength(times);
        if (count <= 0 || env->GetArrayLength(xs) != count || env->GetArrayLength(ys) != count)
            throw std::runtime_error("Mismatched input sample batch");
        std::vector<jlong> sampleTimes(static_cast<size_t>(count));
        std::vector<jdouble> sampleX(static_cast<size_t>(count));
        std::vector<jdouble> sampleY(static_cast<size_t>(count));
        env->GetLongArrayRegion(times, 0, count, sampleTimes.data());
        env->GetDoubleArrayRegion(xs, 0, count, sampleX.data());
        env->GetDoubleArrayRegion(ys, 0, count, sampleY.data());
        if (env->ExceptionCheck()) return nullptr;
        std::vector<rad_input> events;
        events.reserve(static_cast<size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            events.push_back({static_cast<uint64_t>(sampleTimes[i]),
                              static_cast<uint64_t>(pointerId), RAD_PEN,
                              static_cast<uint32_t>(phase), sampleX[i], sampleY[i]});
        }
        rad_drag_frame frame{};
        if (!rad_drag_feed_v1(e->drag, static_cast<uint64_t>(revision), events.data(),
                              static_cast<uint32_t>(count), &frame)) {
            e->discardDrag();
            throw std::runtime_error("Interaction layer rejected the input batch");
        }
        e->dragPointer = static_cast<uint64_t>(pointerId);
        e->dragTime = static_cast<uint64_t>(sampleTimes.back());
        e->dragLastX = sampleX.back();
        e->dragLastY = sampleY.back();

        if (frame.status == RAD_COMMIT) {
            try {
                if (!frame.points || e->points.empty())
                    throw std::runtime_error("Commit frame has no geometry");
                std::vector<rad_uv> proposed(frame.points, frame.points + e->points.size());
                e->discardDrag();
                const int status = commitDragPoints(*e, proposed, static_cast<uint64_t>(revision));
                if (status != RAD_COMMIT)
                    return frameArray(env, static_cast<uint32_t>(status), frame, nullptr, 0);
                return frameArray(env, RAD_COMMIT, frame, e->points.data(),
                                  static_cast<uint32_t>(e->points.size()));
            } catch (const std::exception& ex) {
                e->error = ex.what();
                e->discardDrag();
                return frameArray(env, RAD_ABORT, frame, nullptr, 0);
            }
        }
        if (frame.status == RAD_PREVIEW)
            return frameArray(env, frame.status, frame, frame.points,
                              static_cast<uint32_t>(e->points.size()));
        if (frame.status == RAD_ABORT || frame.status == RAD_TAP ||
            frame.status == RAD_UNCHANGED)
            e->discardDrag();
        return frameArray(env, frame.status, frame, nullptr, 0);
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_rad3d_android_NativeEngine_nativeCancelDrag(JNIEnv*, jclass, jlong handle) {
    Engine* e = fromHandle(handle);
    if (!e || !e->drag) return;
    rad_input cancel{e->dragTime, e->dragPointer, RAD_PEN, RAD_CANCEL, e->dragLastX, e->dragLastY};
    rad_drag_frame frame{};
    rad_drag_feed_v1(e->drag, e->dragRevision, &cancel, 1, &frame);
    e->discardDrag();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeUndo(JNIEnv* env, jclass, jlong handle) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        if (e->readOnly) {
            e->error = e->readOnlyReason;
            return JNI_FALSE;
        }
        if (!undoEngine(*e)) return JNI_FALSE;
        return JNI_TRUE;
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return JNI_FALSE;
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rad3d_android_NativeEngine_nativeSave(JNIEnv* env, jclass, jlong handle, jstring path) {
    try {
        Engine* e = fromHandle(handle);
        if (!e || !e->doc) throw std::runtime_error("Invalid native engine handle");
        if (!path) throw std::runtime_error("Missing project path");
        const char* chars = env->GetStringUTFChars(path, nullptr);
        if (!chars) throw std::runtime_error("Missing project path");
        std::string copy(chars);
        env->ReleaseStringUTFChars(path, chars);
        e->error.clear();
        if (rad3d_save_project(e->doc, copy.c_str(), 1, 0) != 0) {
            e->error = rad3d_last_error();
            return JNI_FALSE;
        }
        return JNI_TRUE;
    } catch (const std::exception& ex) {
        throwJava(env, ex.what());
        return JNI_FALSE;
    }
}
