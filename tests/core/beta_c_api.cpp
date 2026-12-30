// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Wave 1.5 C ABI and shared interaction convergence tests (IPAD-003/005/006/007/008/010/011).
// All verified behavior is exercised through the public C ABI in <rad3d/c_api.h>.

#include <rad3d/c_api.h>

#include <rapidjson/document.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr double kPi = std::numbers::pi;

// ---------------------------------------------------------------------------
// Lightweight test harness with per-category accounting
// ---------------------------------------------------------------------------
struct Category {
    const char* name;
    long long assertions = 0;
    long long failures = 0;
    long long cases = 0;
};

std::array<Category, 5> g_cats{{
    {"c_api_boundary", 0, 0, 0},
    {"sketch_commands", 0, 0, 0},
    {"undo_boolean", 0, 0, 0},
    {"files_reopen", 0, 0, 0},
    {"loft_sweep", 0, 0, 0},
}};
Category* g_current = nullptr;
long long g_assertions = 0;
long long g_failures = 0;
long long g_cases = 0;
int g_printedFailures = 0;

enum CatIndex { C_BOUNDARY = 0, C_SKETCH = 1, C_UNDO_BOOL = 2, C_FILES = 3, C_LOFT_SWEEP = 4 };

struct CaseScope {
    Category* prev;
    CaseScope(int catIndex, const char* caseName) {
        prev = g_current;
        g_current = &g_cats[catIndex];
        ++g_current->cases;
        ++g_cases;
        (void)caseName;
    }
    ~CaseScope() { g_current = prev; }
};

void checkImpl(bool ok, const std::string& expr, const std::string& detail, int line) {
    ++g_assertions;
    if (g_current) ++g_current->assertions;
    if (ok) return;
    ++g_failures;
    if (g_current) ++g_current->failures;
    if (g_printedFailures < 120) {
        ++g_printedFailures;
        const char* err = rad3d_last_error();
        std::fprintf(stderr, "FAIL [%s] line %d: %s%s%s | last_error=%s\n",
                     g_current ? g_current->name : "none", line, expr.c_str(),
                     detail.empty() ? "" : " -- ", detail.c_str(), err ? err : "(null)");
    }
}

#define CHECK(cond) checkImpl((cond), #cond, "", __LINE__)
#define CHECK_MSG(cond, msg) checkImpl((cond), #cond, (msg), __LINE__)

std::string lastError() {
    const char* e = rad3d_last_error();
    return e ? std::string(e) : std::string();
}

// ---------------------------------------------------------------------------
// RAII wrappers
// ---------------------------------------------------------------------------
struct SessionDeleter {
    void operator()(rad3d_session* p) const noexcept { rad3d_session_destroy(p); }
};
using Session = std::unique_ptr<rad3d_session, SessionDeleter>;

Session own(rad3d_session* p) { return Session(p); }

struct TempDir {
    std::filesystem::path path;
    TempDir() {
        static std::atomic<unsigned long long> seq{0};
        std::random_device rd;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const unsigned long long rnd = (static_cast<unsigned long long>(rd()) << 32) ^ rd() ^
                                       static_cast<unsigned long long>(stamp);
        std::ostringstream name;
        name << "rad3d-beta-capi-" << std::hex << rnd << "-" << seq.fetch_add(1);
        path = std::filesystem::temp_directory_path() / name.str();
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    std::string str(const std::string& leaf) const { return (path / leaf).string(); }
};

std::string readBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeBytes(const std::filesystem::path& p, const std::string& bytes) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string fmt(double v) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os.precision(17);
    os << v;
    return os.str();
}

int historySteps(const rad3d_session* s) {
    int steps = -1;
    if (!s || rad3d_history_stats(s, &steps, nullptr) != 0) return -1;
    return steps;
}

double volumeOf(const rad3d_session* s, bool* ok = nullptr) {
    double v = 0;
    const int rc = s ? rad3d_volume_mm3(s, &v) : 1;
    if (ok) *ok = (rc == 0);
    return rc == 0 ? v : -1.0;
}

std::string sketchJson(const rad3d_session* s) {
    if (!s) return {};
    const char* p = rad3d_sketches_json(s);
    return p ? std::string(p) : std::string();
}

struct SessionState {
    uint64_t rev = 0;
    int bodies = 0;
    int steps = -1;
    uint64_t bytes = 0;
    double volume = 0;
    bool volOk = false;
    int canUndo = 0, canRedo = 0, stage = 0;
    std::string sketches;
};

SessionState stateOf(const rad3d_session* s) {
    SessionState st;
    if (!s) return st;
    st.rev = rad3d_revision(s);
    st.bodies = rad3d_body_count(s);
    uint64_t bytes = 0;
    int steps = 0;
    if (rad3d_history_stats(s, &steps, &bytes) == 0) {
        st.steps = steps;
        st.bytes = bytes;
    }
    st.volume = volumeOf(s, &st.volOk);
    st.canUndo = rad3d_can_undo(s);
    st.canRedo = rad3d_can_redo(s);
    st.stage = rad3d_plate_stage(s);
    st.sketches = sketchJson(s);
    return st;
}

bool sameState(const SessionState& a, const SessionState& b) {
    return a.rev == b.rev && a.bodies == b.bodies && a.steps == b.steps &&
           a.bytes == b.bytes && a.volOk == b.volOk &&
           (a.volOk ? std::abs(a.volume - b.volume) <= 1e-6 : true) &&
           a.canUndo == b.canUndo && a.canRedo == b.canRedo && a.stage == b.stage &&
           a.sketches == b.sketches;
}

void checkStateUnchanged(const rad3d_session* s, const SessionState& before, const char* label) {
    const SessionState after = stateOf(s);
    CHECK_MSG(sameState(before, after), std::string("source session unchanged: ") + label);
    if (!sameState(before, after)) {
        CHECK_MSG(before.rev == after.rev, std::string("revision unchanged: ") + label);
        CHECK_MSG(before.sketches == after.sketches, std::string("sketches_json unchanged: ") + label);
        CHECK_MSG(before.steps == after.steps, std::string("history steps unchanged: ") + label);
    }
}

void expectSketchRejected(const rad3d_session* base, const std::string& cmd, const std::string& label) {
    const SessionState before = stateOf(base);
    Session r = own(rad3d_sketch_next(base, rad3d_revision(base), cmd.c_str()));
    CHECK_MSG(r == nullptr, "sketch command rejected: " + label);
    CHECK_MSG(!lastError().empty(), "failure error non-empty: " + label);
    checkStateUnchanged(base, before, label.c_str());
}

std::vector<int> hashIds(const std::string& text) {
    std::vector<int> out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '#') continue;
        size_t j = i + 1;
        while (j < text.size() && text[j] >= '0' && text[j] <= '9') ++j;
        if (j > i + 1) {
            try { out.push_back(std::stoi(text.substr(i + 1, j - i - 1))); } catch (...) {}
            i = j - 1;
        }
    }
    return out;
}

bool hasConstraintId(const std::string& text, int id) {
    const auto ids = hashIds(text);
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// ---------------------------------------------------------------------------
// JSON inspection helpers (RapidJSON)
// ---------------------------------------------------------------------------
bool parseJson(rapidjson::Document& doc, const std::string& text) {
    doc.Parse(text.c_str(), text.size());
    return !doc.HasParseError();
}

std::vector<int> sketchIds(const rad3d_session* s) {
    std::vector<int> ids;
    rapidjson::Document doc;
    if (!parseJson(doc, sketchJson(s)) || !doc.IsArray()) return ids;
    for (const auto& item : doc.GetArray()) {
        if (item.IsObject() && item.HasMember("id") && item["id"].IsInt()) ids.push_back(item["id"].GetInt());
    }
    return ids;
}

int firstSketchId(const rad3d_session* s) {
    const auto ids = sketchIds(s);
    return ids.empty() ? -1 : ids.front();
}

const rapidjson::Value* findSketch(const rapidjson::Document& arr, int sid) {
    if (!arr.IsArray()) return nullptr;
    for (const auto& item : arr.GetArray()) {
        if (item.IsObject() && item.HasMember("id") && item["id"].IsInt() && item["id"].GetInt() == sid)
            return &item;
    }
    return nullptr;
}

bool readUV(const rapidjson::Value& v, double& u, double& w) {
    if (!v.IsArray() || v.Size() != 2 || !v[0].IsNumber() || !v[1].IsNumber()) return false;
    u = v[0].GetDouble();
    w = v[1].GetDouble();
    return true;
}

struct Pt2 { double u = 0, v = 0; };

bool segEndUV(const rapidjson::Value& prof, int edge, Pt2& out) {
    if (!prof.IsObject() || !prof.HasMember("chain") || !prof["chain"].IsArray()) return false;
    const auto& ch = prof["chain"];
    if (edge < 0 || edge >= static_cast<int>(ch.Size()) || !ch[edge].HasMember("end")) return false;
    double u, v;
    if (!readUV(ch[edge]["end"], u, v)) return false;
    out = {u, v};
    return true;
}

bool segThroughUV(const rapidjson::Value& prof, int edge, Pt2& out) {
    if (!prof.IsObject() || !prof.HasMember("chain") || !prof["chain"].IsArray()) return false;
    const auto& ch = prof["chain"];
    if (edge < 0 || edge >= static_cast<int>(ch.Size()) || !ch[edge].HasMember("through")) return false;
    double u, v;
    if (!readUV(ch[edge]["through"], u, v)) return false;
    out = {u, v};
    return true;
}

bool profileStartUV(const rapidjson::Value& prof, Pt2& out) {
    if (!prof.IsObject() || !prof.HasMember("start")) return false;
    double u, v;
    if (!readUV(prof["start"], u, v)) return false;
    out = {u, v};
    return true;
}

bool near(double a, double b, double tol = 1e-5) { return std::isfinite(a) && std::abs(a - b) <= tol; }
bool nearPt(Pt2 p, double u, double v, double tol = 1e-4) { return near(p.u, u, tol) && near(p.v, v, tol); }

bool arcMetrics(Pt2 a, Pt2 m, Pt2 b, double& cx, double& cy, double& r, double& sweepRad) {
    const double d = 2.0 * (a.u * (m.v - b.v) + m.u * (b.v - a.v) + b.u * (a.v - m.v));
    if (std::abs(d) < 1e-12) return false;
    const double a2 = a.u * a.u + a.v * a.v;
    const double m2 = m.u * m.u + m.v * m.v;
    const double b2 = b.u * b.u + b.v * b.v;
    cx = (a2 * (m.v - b.v) + m2 * (b.v - a.v) + b2 * (a.v - m.v)) / d;
    cy = (a2 * (b.u - m.u) + m2 * (a.u - b.u) + b2 * (m.u - a.u)) / d;
    r = std::hypot(a.u - cx, a.v - cy);
    const double a0 = std::atan2(a.v - cy, a.u - cx);
    const double am = std::atan2(m.v - cy, m.u - cx);
    const double a1 = std::atan2(b.v - cy, b.u - cx);
    auto normPos = [](double x) {
        x = std::fmod(x, 2.0 * kPi);
        return x < 0 ? x + 2.0 * kPi : x;
    };
    const double ccw = normPos(a1 - a0);
    const double ccwM = normPos(am - a0);
    sweepRad = (ccwM <= ccw + 1e-7) ? ccw : -(2.0 * kPi - ccw);
    return std::isfinite(r) && r > 0;
}

std::string planeStr(double ox, double oy, double oz,
                     double nx = 0, double ny = 0, double nz = 1,
                     double rx = 1, double ry = 0, double rz = 0) {
    return "{\"origin\":[" + fmt(ox) + "," + fmt(oy) + "," + fmt(oz) + "],\"normal\":[" +
           fmt(nx) + "," + fmt(ny) + "," + fmt(nz) + "],\"right\":[" +
           fmt(rx) + "," + fmt(ry) + "," + fmt(rz) + "]}";
}

std::string putCmd(int id, const std::string& name, const std::string& plane,
                   const std::string& profiles, const std::string& constraints) {
    return "{\"action\":\"put\",\"id\":" + std::to_string(id) + ",\"name\":\"" + name +
           "\",\"visible\":true,\"plane\":" + plane + ",\"profiles\":" + profiles +
           ",\"constraints\":" + constraints + "}";
}

Session putNew(const rad3d_session* base, const std::string& name, const std::string& plane,
               const std::string& profiles, const std::string& constraints, int* outId = nullptr) {
    Session s = own(rad3d_sketch_next(base, rad3d_revision(base),
                                      putCmd(0, name, plane, profiles, constraints).c_str()));
    if (s && outId) *outId = firstSketchId(s.get());
    return s;
}

std::string rectProfiles(double w, double h) {
    return "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[" + fmt(w) + ",0]},{\"end\":[" +
           fmt(w) + "," + fmt(h) + "]},{\"end\":[0," + fmt(h) + "]},{\"end\":[0,0]}]}]";
}

// ---------------------------------------------------------------------------
// Body / feature / scene C ABI callbacks
// ---------------------------------------------------------------------------
struct FeatureRow { int id, body, op; double amount; };
struct ItemsData {
    std::vector<std::pair<int, bool>> bodies;
    std::vector<FeatureRow> features;
};

void itemSink(void* ctx, int id, int body, int op, double amount) {
    auto& d = *static_cast<ItemsData*>(ctx);
    if (op == -1 && id == 0) d.bodies.push_back({body, amount != 0.0});
    else d.features.push_back({id, body, op, amount});
}

ItemsData itemsOf(const rad3d_session* s) {
    ItemsData d;
    if (s) rad3d_items(s, &itemSink, &d);
    return d;
}

int firstFeatureId(const rad3d_session* s, int opFilter = -1) {
    const auto d = itemsOf(s);
    for (const auto& f : d.features) if (opFilter == -1 || f.op == opFilter) return f.id;
    return -1;
}

bool bodyVisible(const rad3d_session* s, int bodyId, bool& found) {
    const auto d = itemsOf(s);
    found = false;
    for (const auto& [id, vis] : d.bodies) {
        if (id == bodyId) { found = true; return vis; }
    }
    return false;
}

struct BBoxData { double lo[3]{1e300, 1e300, 1e300}, hi[3]{-1e300, -1e300, -1e300}; size_t count = 0; };

void bboxAddPoint(BBoxData& b, float x, float y, float z) {
    const double p[3]{x, y, z};
    for (int k = 0; k < 3; ++k) { b.lo[k] = std::min(b.lo[k], p[k]); b.hi[k] = std::max(b.hi[k], p[k]); }
}

void sceneSink(void* ctx, const float* xyz, const rad3d_ref*, size_t triangles,
               const float*, const rad3d_ref*, size_t) {
    auto& b = *static_cast<BBoxData*>(ctx);
    for (size_t i = 0; i < triangles * 9; i += 3) bboxAddPoint(b, xyz[i], xyz[i + 1], xyz[i + 2]);
    b.count += triangles;
}

bool bboxSizeOf(const rad3d_session* s, double outSize[3]) {
    BBoxData b;
    if (!s || rad3d_scene(s, &sceneSink, &b) != 0 || b.count == 0) return false;
    for (int k = 0; k < 3; ++k) outSize[k] = b.hi[k] - b.lo[k];
    return true;
}

struct MeshCount { size_t tris = 0; };
void meshSink(void* ctx, const float*, size_t count) {
    static_cast<MeshCount*>(ctx)->tris += count;
}

int findFace(const rad3d_session* s, int bodyId, int axis, double sign, double planeCoord, double tol = 1e-3) {
    struct Q { int bodyId, axis; double sign, planeCoord, tol; int found = 0; } q{bodyId, axis, sign, planeCoord, tol, 0};
    auto cb = [](void* ctx, int kind, rad3d_ref ref, const rad3d_metric* m) {
        auto& q = *static_cast<Q*>(ctx);
        if (kind != RAD3D_FACE || static_cast<int>(ref.body) != q.bodyId || q.found) return;
        if (m->normal[q.axis] * q.sign > 0.99 && std::abs(m->position[q.axis] - q.planeCoord) <= q.tol)
            q.found = static_cast<int>(ref.element);
    };
    if (!s || rad3d_metrics(s, cb, &q) != 0) return 0;
    return q.found;
}

Session makeBox(const rad3d_session* src, double x, double y, double w, double h, double depth) {
    rad3d_edit e{};
    e.operation = R3_NEW;
    e.profile = 0;
    e.plane = 0;
    e.amount = depth;
    const double data[4]{x, y, w, h};
    return own(rad3d_edit_next(src, rad3d_revision(src), e, data, 4));
}

Session boolNext(const rad3d_session* src, int op, int targetBody, int toolBody, int keep = 0) {
    rad3d_edit e{};
    e.operation = op;
    e.body = targetBody;
    e.face = toolBody;
    e.copies = keep;
    return own(rad3d_edit_next(src, rad3d_revision(src), e, nullptr, 0));
}

Session editUndoRedo(const rad3d_session* src, int op) {
    rad3d_edit e{};
    e.operation = op;
    return own(rad3d_edit_next(src, rad3d_revision(src), e, nullptr, 0));
}

void expectBoolRejected(const rad3d_session* src, int op, int target, int tool, const char* label) {
    const SessionState before = stateOf(src);
    Session r = boolNext(src, op, target, tool, 0);
    CHECK_MSG(r == nullptr, std::string("boolean rejected: ") + label);
    CHECK_MSG(!lastError().empty(), std::string("boolean error non-empty: ") + label);
    checkStateUnchanged(src, before, label);
}

// ===========================================================================
// 1. Category c_api_boundary
// ===========================================================================
void runBoundary() {
    {
        CaseScope cs(C_BOUNDARY, "session_null_getters");
        Session s = own(rad3d_session_create());
        CHECK(s != nullptr);
        CHECK(rad3d_revision(s.get()) == 0);
        CHECK(rad3d_body_count(s.get()) == 0);
        CHECK(rad3d_can_undo(s.get()) == 0);
        CHECK(rad3d_can_redo(s.get()) == 0);
        CHECK(rad3d_plate_stage(s.get()) == 0);
        double pv[7]{};
        CHECK(rad3d_plate_values(s.get(), pv) == 0);
        CHECK(rad3d_plate_values(nullptr, pv) == 0);

        CHECK(rad3d_volume_mm3(nullptr, &pv[0]) != 0 && !lastError().empty());
        CHECK(rad3d_volume_mm3(s.get(), nullptr) != 0 && !lastError().empty());
        int st = 0; uint64_t bytes = 0;
        CHECK(rad3d_history_stats(nullptr, &st, &bytes) != 0 && !lastError().empty());
        CHECK(rad3d_history_stats(s.get(), nullptr, nullptr) == 0);
        CHECK(rad3d_revision(nullptr) == 0);
        CHECK(rad3d_body_count(nullptr) == 0);
        CHECK(rad3d_can_undo(nullptr) == 0);
        CHECK(rad3d_can_redo(nullptr) == 0);
        CHECK(rad3d_plate_stage(nullptr) == 0);
        CHECK(rad3d_undo(nullptr) != 0 && !lastError().empty());
        CHECK(rad3d_redo(nullptr) != 0 && !lastError().empty());
        rad3d_session_destroy(nullptr);
        CHECK(rad3d_sketches_json(nullptr) == nullptr && !lastError().empty());
        MeshCount mc{};
        CHECK(rad3d_mesh(nullptr, &meshSink, &mc) != 0 && !lastError().empty());
        CHECK(rad3d_mesh(s.get(), nullptr, nullptr) != 0 && !lastError().empty());
        BBoxData bb;
        CHECK(rad3d_scene(nullptr, &sceneSink, &bb) != 0 && !lastError().empty());
        CHECK(rad3d_shaded_scene(nullptr, nullptr, nullptr) != 0 && !lastError().empty());
        CHECK(rad3d_items(nullptr, &itemSink, nullptr) != 0 && !lastError().empty());
        CHECK(rad3d_create_mounting_plate(nullptr) != 0 && !lastError().empty());
    }

    Session baseSession = own(rad3d_session_create());
    Session base = putNew(baseSession.get(), "基础矩形", planeStr(0, 0, 0), rectProfiles(40, 30), "[]");
    const int sid = firstSketchId(base.get());
    CHECK(base != nullptr && sid > 0);
    if (!base) return;

    {
        CaseScope cs(C_BOUNDARY, "stale_error_cleared_and_sketch_json_lifetime");
        Session bad = own(rad3d_sketch_next(base.get(), rad3d_revision(base.get()), "not-json"));
        CHECK(bad == nullptr && !lastError().empty());
        const char* j1 = rad3d_sketches_json(base.get());
        CHECK(j1 != nullptr);
        CHECK_MSG(lastError().empty(), "rad3d_sketches_json success clears stale rad3d_last_error");
        std::string copy1 = j1 ? j1 : "";
        const char* j2 = rad3d_sketches_json(base.get());
        CHECK(j2 != nullptr && std::string(j2) == copy1);
        CHECK(!copy1.empty() && copy1.front() == '[');

        rad3d_sketch_next(base.get(), rad3d_revision(base.get()), "bad");
        CHECK(!lastError().empty());
        const double uv[6]{0, 0, 10, 5, 20, 0};
        double outUv[64]{};
        CHECK(rad3d_spline_samples_v1(uv, 3, 0, 4, outUv, 32) > 0);
        CHECK(lastError().empty());
        double arms[32]{};
        unsigned char pinned[8]{};
        CHECK(rad3d_spline_fit_v1(uv, 3, arms, pinned, 0) == 1);
        CHECK(rad3d_spline_fit_v1(uv, 1, arms, pinned, 0) == 0);
        const double nanUv[6]{0, 0, NAN, 5, 20, 0};
        CHECK(rad3d_spline_fit_v1(nanUv, 3, arms, pinned, 0) == 0);
        CHECK(rad3d_spline_samples_v1(nullptr, 3, 0, 4, outUv, 32) == 0);
        CHECK(rad3d_spline_samples_v2(uv, 3, nullptr, 0, 0, 4, outUv, 32) > 0);
    }

    {
        CaseScope cs(C_BOUNDARY, "sketch_next_null_empty_malformed_json");
        const char invalidUtf8Cmd[] = {'{', '"', 'a', '"', ':', '"', static_cast<char>(0xff),
                                       static_cast<char>(0xfe), '"', '}', 0};
        const std::vector<std::string> badInputs{
            "", "{", "[]", "123", "null", "true", "\"abc\"", "{\"action\":123}",
            "{\"action\":\"noSuchAction\",\"id\":1}", "{\"id\":1}", "NaN", "Infinity", "{}{}"
        };
        for (const auto& s : badInputs) expectSketchRejected(base.get(), s, "malformed JSON payload");
        expectSketchRejected(base.get(), std::string(invalidUtf8Cmd, sizeof(invalidUtf8Cmd) - 1),
                             "invalid UTF-8 bytes inside JSON");
        const SessionState before = stateOf(base.get());
        Session r1 = own(rad3d_sketch_next(base.get(), rad3d_revision(base.get()), nullptr));
        CHECK(r1 == nullptr && !lastError().empty());
        checkStateUnchanged(base.get(), before, "null json");
        Session r2 = own(rad3d_sketch_next(nullptr, rad3d_revision(base.get()),
                                           "{\"action\":\"delete\",\"id\":1}"));
        CHECK(r2 == nullptr && !lastError().empty());
        Session r3 = own(rad3d_sketch_next(base.get(), rad3d_revision(base.get()) + 1,
                                           "{\"action\":\"delete\",\"id\":1}"));
        CHECK(r3 == nullptr && !lastError().empty());
        Session r4 = own(rad3d_sketch_next(base.get(), 0, "{\"action\":\"delete\",\"id\":1}"));
        CHECK(r4 == nullptr && !lastError().empty());
        checkStateUnchanged(base.get(), before, "null source / stale revision");
    }

    {
        CaseScope cs(C_BOUNDARY, "json_nonfinite_overflow_literals_matrix");
        const std::vector<std::string> badLiterals{"1e999", "-1e999", "1e400", "-1e400", "NaN", "Infinity", "-Infinity"};
        for (const auto& lit : badLiterals) {
            expectSketchRejected(base.get(), "{\"action\":\"move\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"vertex\":1,\"u\":" + lit + ",\"v\":0}", "move u literal " + lit);
            expectSketchRejected(base.get(),
                "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"p\",\"visible\":true,\"plane\":{\"origin\":[" + lit +
                ",0,0],\"normal\":[0,0,1],\"right\":[1,0,0]},\"profiles\":" + rectProfiles(40, 30) + ",\"constraints\":[]}",
                "origin literal " + lit);
            expectSketchRejected(base.get(), "{\"action\":\"dimension\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"edge\":0,\"value\":" + lit + "}", "dimension literal " + lit);
            expectSketchRejected(base.get(), "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"c\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
                ",\"profiles\":[{\"start\":[0,0],\"radius\":" + lit + ",\"chain\":[]}],\"constraints\":[]}",
                "radius literal " + lit);
        }
    }

    {
        CaseScope cs(C_BOUNDARY, "json_1e300_and_range_matrix");
        const std::vector<std::string> outOfRange{"1e300", "-1e300", "1000001", "-1000001"};
        for (const auto& v : outOfRange) {
            expectSketchRejected(base.get(), "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"p\",\"visible\":true,\"plane\":{\"origin\":[" + v +
                ",0,0],\"normal\":[0,0,1],\"right\":[1,0,0]},\"profiles\":" + rectProfiles(40, 30) +
                ",\"constraints\":[]}", "plane.origin 1e300 family " + v);
            expectSketchRejected(base.get(), "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"p\",\"visible\":true,\"plane\":{\"origin\":[0,0,0],\"normal\":[" + v +
                ",0,1],\"right\":[1,0,0]},\"profiles\":" + rectProfiles(40, 30) +
                ",\"constraints\":[]}", "plane.normal huge " + v);
            expectSketchRejected(base.get(), "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"c\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
                ",\"profiles\":[{\"start\":[0,0],\"radius\":" + v + ",\"chain\":[]}],\"constraints\":[]}",
                "radius huge " + v);
            expectSketchRejected(base.get(), "{\"action\":\"offsetEdge\",\"id\":" + std::to_string(sid) +
                ",\"contours\":[0],\"edge\":0,\"value\":" + v + "}", "offsetEdge value " + v);
            expectSketchRejected(base.get(), "{\"action\":\"dimension\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"edge\":0,\"value\":" + v + "}", "dimension value " + v);
            expectSketchRejected(base.get(), "{\"action\":\"move\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"vertex\":1,\"u\":" + v + ",\"v\":0}", "move u " + v);
            expectSketchRejected(base.get(), "{\"action\":\"movePoints\",\"id\":" + std::to_string(sid) +
                ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":10,\"v\":" + v + "}]}", "movePoints v " + v);
            expectSketchRejected(base.get(), "{\"action\":\"constraint\",\"id\":" + std::to_string(sid) +
                ",\"constraint\":{\"id\":0,\"kind\":\"length\",\"contour\":0,\"vertex\":0,\"edge\":0,"
                "\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":" + v + "}}", "constraint value " + v);
            expectSketchRejected(base.get(), "{\"action\":\"rotate\",\"id\":" + std::to_string(sid) +
                ",\"contours\":[0],\"u\":" + v + ",\"v\":0,\"value\":10}", "rotate pivot u " + v);
        }
        // Boundary |v| == 1e6 must be accepted (not rejected by range guard) on an unconstrained point.
        Session pt = putNew(base.get(), "独立点", planeStr(0, 0, 0),
                            "[{\"start\":[0,0],\"radius\":0,\"standalonePoint\":true,\"chain\":[]}]", "[]");
        CHECK(pt != nullptr);
        if (pt) {
            const int ptId = firstSketchId(pt.get());
            Session moved = own(rad3d_sketch_next(pt.get(), rad3d_revision(pt.get()),
                ("{\"action\":\"move\",\"id\":" + std::to_string(ptId) +
                 ",\"contour\":0,\"vertex\":0,\"u\":1000000,\"v\":-1000000}").c_str()));
            CHECK_MSG(moved != nullptr, "boundary |v| == 1e6 accepted on standalone point move");
            if (moved) {
                rapidjson::Document d;
                CHECK(parseJson(d, sketchJson(moved.get())) && d.IsArray() && !d.Empty());
                Pt2 s{};
                const auto* sk = findSketch(d, ptId);
                CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) && nearPt(s, 1e6, -1e6, 1e-6));
            }
        }
    }

    {
        CaseScope cs(C_BOUNDARY, "c_double_nonfinite_and_overflow_params");
        const double badVals[]{NAN, INFINITY, -INFINITY, 1e9};
        for (double bv : badVals) {
            rad3d_edit e{};
            e.operation = R3_NEW;
            e.profile = 0;
            e.plane = 0;
            e.amount = bv;
            Session r = own(rad3d_edit_next(base.get(), rad3d_revision(base.get()), e, nullptr, 0));
            CHECK_MSG(r == nullptr && !lastError().empty(), "edit_next e.amount nonfinite/1e9 rejected");

            e.amount = 10;
            const double dataBad[4]{0, 0, 10, bv};
            Session r2 = own(rad3d_edit_next(base.get(), rad3d_revision(base.get()), e, dataBad, 4));
            CHECK_MSG(r2 == nullptr && !lastError().empty(), "edit_next data array nonfinite/1e9 rejected");

            Session plate = own(rad3d_session_create());
            Session p = own(rad3d_plate_next(plate.get(), rad3d_revision(plate.get()), RAD3D_BLANK, bv, 50, 6));
            CHECK(p == nullptr && !lastError().empty());
            CHECK(rad3d_body_count(plate.get()) == 0 && rad3d_revision(plate.get()) == 0);

            const SessionState before = stateOf(base.get());
            Session f = own(rad3d_sketch_form_region(base.get(), rad3d_revision(base.get()), sid, 0, 0, bv, 0, 0, -1));
            CHECK(f == nullptr && !lastError().empty());
            checkStateUnchanged(base.get(), before, "sketch_form_region nonfinite amount");
        }
        const double zeroData[4]{0, 0, 10, 10};
        rad3d_edit e{};
        e.operation = R3_NEW; e.profile = 0; e.amount = 10;
        Session nullData = own(rad3d_edit_next(base.get(), rad3d_revision(base.get()), e, nullptr, 4));
        CHECK(nullData == nullptr && !lastError().empty());
        Session hugeCount = own(rad3d_edit_next(base.get(), rad3d_revision(base.get()), e, zeroData, 20000));
        CHECK(hugeCount == nullptr && !lastError().empty());
        Session zeroAmt = own(rad3d_sketch_form_region(base.get(), rad3d_revision(base.get()), sid, 0, 0, 0.0, 0, 0, -1));
        CHECK(zeroAmt == nullptr && !lastError().empty());
    }

    {
        CaseScope cs(C_BOUNDARY, "null_and_stale_entry_points_matrix");
        rad3d_edit e{}; e.operation = R3_HIDE; e.body = 1;
        CHECK(rad3d_edit_next(nullptr, 0, e, nullptr, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_edit_next(base.get(), rad3d_revision(base.get()) + 9, e, nullptr, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_sketch_form_region(nullptr, 0, sid, 0, 0, 10, 0, 0, -1) == nullptr && !lastError().empty());
        CHECK(rad3d_sketch_form_region(base.get(), rad3d_revision(base.get()) + 9, sid, 0, 0, 10, 0, 0, -1) == nullptr && !lastError().empty());
        CHECK(rad3d_sketch_form(nullptr, 0, sid, 0, 0, 10, 0, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_loft_next(nullptr, 0, sid, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_loft_next(base.get(), rad3d_revision(base.get()) + 9, sid, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_loft_next(base.get(), rad3d_revision(base.get()), 999, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_sweep_next(nullptr, 0, sid, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_sweep_next(base.get(), rad3d_revision(base.get()) + 9, sid, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_sweep_next(base.get(), rad3d_revision(base.get()), 999, 0, sid, 0) == nullptr && !lastError().empty());
        CHECK(rad3d_plate_next(nullptr, 0, RAD3D_BLANK, 80, 60, 6) == nullptr && !lastError().empty());
        CHECK(rad3d_plate_next(base.get(), rad3d_revision(base.get()) + 9, RAD3D_BLANK, 80, 60, 6) == nullptr && !lastError().empty());

        TempDir td;
        const std::string p1 = td.str("save-test.rad3d");
        Session empty = own(rad3d_session_create());
        CHECK(rad3d_save_project(nullptr, p1.c_str(), 1, 0) != 0 && !lastError().empty());
        CHECK(rad3d_save_project(empty.get(), p1.c_str(), 1, 0) != 0 && !lastError().empty());
        CHECK(rad3d_save_project(base.get(), nullptr, 1, 0) != 0 && !lastError().empty());
        CHECK(rad3d_save_project(base.get(), "", 1, 0) != 0 && !lastError().empty());
        CHECK(rad3d_open_project(nullptr) == nullptr && !lastError().empty());
        CHECK(rad3d_open_project("") == nullptr && !lastError().empty());
        CHECK(rad3d_open_project(td.str("missing.rad3d").c_str()) == nullptr && !lastError().empty());
        CHECK(rad3d_export(nullptr, p1.c_str(), 1) != 0 && !lastError().empty());
        CHECK(rad3d_export(empty.get(), p1.c_str(), 1) != 0 && !lastError().empty());
        CHECK(rad3d_import_step(nullptr, 0, "x.step") == nullptr && !lastError().empty());
        CHECK(rad3d_import_step(base.get(), rad3d_revision(base.get()), nullptr) == nullptr && !lastError().empty());
        CHECK(rad3d_import_step(base.get(), rad3d_revision(base.get()) + 5, RAD3D_STEP_FIXTURE) == nullptr && !lastError().empty());
        CHECK(rad3d_import_step(base.get(), rad3d_revision(base.get()), "x.txt") == nullptr && !lastError().empty());
        CHECK(rad3d_import_stl(nullptr, 0, "x.stl") == nullptr && !lastError().empty());
        CHECK(rad3d_import_stl(base.get(), rad3d_revision(base.get()), nullptr) == nullptr && !lastError().empty());
        CHECK(rad3d_import_stl(base.get(), rad3d_revision(base.get()) + 5, "x.stl") == nullptr && !lastError().empty());
        CHECK(rad3d_import_stl(base.get(), rad3d_revision(base.get()), "x.step") == nullptr && !lastError().empty());
    }

    {
        CaseScope cs(C_BOUNDARY, "path_utf8_case_and_scope");
        TempDir td;
        const std::string upperPath = td.str("UPPER.RAD3D");
        CHECK(rad3d_save_project(base.get(), upperPath.c_str(), 1, rad3d_revision(base.get())) == 0);
        Session reopenedUpper = own(rad3d_open_project(upperPath.c_str()));
        CHECK_MSG(reopenedUpper != nullptr, ".RAD3D uppercase extension reopens: " + lastError());
        CHECK(reopenedUpper && sketchJson(reopenedUpper.get()) == sketchJson(base.get()));

        std::string longName = "工程 项目 ";
        for (int i = 0; i < 30; ++i) longName += "草图";
        const std::string longPath = td.str(longName + ".rad3d");
        CHECK(rad3d_save_project(base.get(), longPath.c_str(), 1, rad3d_revision(base.get())) == 0);
        Session reopenedLong = own(rad3d_open_project(longPath.c_str()));
        CHECK_MSG(reopenedLong != nullptr, "long Chinese path with spaces reopens: " + lastError());

        for (const std::string badSuffix : {".txt", ".rad3d.tmp", ".RAD3D.bak", ".step"}) {
            const std::string p = td.str("bad" + badSuffix);
            CHECK(rad3d_save_project(base.get(), p.c_str(), 1, 0) != 0 && !lastError().empty());
            CHECK(rad3d_open_project(p.c_str()) == nullptr && !lastError().empty());
            CHECK(!std::filesystem::exists(p));
        }

        const char badRaw1[] = {'/', static_cast<char>(0xff), static_cast<char>(0xfe), 0};
        CHECK(rad3d_open_project(badRaw1) == nullptr && !lastError().empty());
        const char badRaw2[] = {'/', static_cast<char>(0xff), '.', 'r', 'a', 'd', '3', 'd', 0};
        CHECK(rad3d_save_project(base.get(), badRaw2, 1, 0) != 0 && !lastError().empty());
        const std::string overlong = td.str(std::string("a\xc0\xaf", 3)) + ".rad3d";
        CHECK(rad3d_save_project(base.get(), overlong.c_str(), 1, 0) != 0 && !lastError().empty());
        const std::string surrogate = td.str(std::string("b\xed\xa0\x80", 4)) + ".rad3d";
        CHECK(rad3d_open_project(surrogate.c_str()) == nullptr && !lastError().empty());

        Session body = makeBox(base.get(), 0, 0, 10, 10, 10);
        CHECK(body != nullptr);
        if (body) {
            CHECK(rad3d_export(body.get(), td.str("x.stl").c_str(), 1) != 0 && !lastError().empty());
            CHECK(rad3d_export(body.get(), td.str("x.step").c_str(), 2) != 0 && !lastError().empty());
            CHECK(rad3d_export(body.get(), td.str("x.step").c_str(), 99) != 0 && !lastError().empty());
            CHECK(rad3d_export(body.get(), nullptr, 1) != 0 && !lastError().empty());
        }
    }
}

// ===========================================================================
// 2. Category sketch_commands
// ===========================================================================
void runSketchCommands() {
    TempDir td;
    Session empty = own(rad3d_session_create());

    {
        CaseScope cs(C_SKETCH, "movePoints_chain_atomic_repro");
        const std::string profs =
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[10,0]}]},"
            "{\"start\":[10,0],\"radius\":0,\"chain\":[{\"end\":[10,10]}]}]";
        Session put = putNew(empty.get(), "chain", planeStr(0, 0, 0), profs, "[]");
        CHECK(put != nullptr);
        if (!put) return;
        const int sid = firstSketchId(put.get());
        Session linked = own(rad3d_sketch_next(put.get(), rad3d_revision(put.get()),
            ("{\"action\":\"constraint\",\"id\":" + std::to_string(sid) +
             ",\"constraint\":{\"id\":0,\"kind\":\"coincident\",\"contour\":0,\"vertex\":1,\"contourB\":1,\"vertexB\":0,"
             "\"edge\":0,\"edgeB\":0,\"value\":0}}").c_str()));
        CHECK_MSG(linked != nullptr, "coincident constraint added: " + lastError());
        if (!linked) return;
        const std::string beforeJson = sketchJson(linked.get());
        const int stepsBefore = historySteps(linked.get());
        const uint64_t revBefore = rad3d_revision(linked.get());

        Session moved = own(rad3d_sketch_next(linked.get(), revBefore,
            ("{\"action\":\"movePoints\",\"id\":" + std::to_string(sid) +
             ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":0,\"v\":10},"
             "{\"contour\":1,\"vertex\":1,\"u\":-10,\"v\":0}]}").c_str()));
        CHECK_MSG(moved != nullptr, "movePoints chain atomic command returns candidate: " + lastError());
        if (moved) {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(moved.get())) && !d.Empty());
            const auto* sk = findSketch(d, sid);
            CHECK(sk != nullptr);
            if (sk) {
                const auto& p = (*sk)["profiles"];
                Pt2 b{}, cStart{}, dEnd{};
                segEndUV(p[0], 0, b);
                profileStartUV(p[1], cStart);
                segEndUV(p[1], 0, dEnd);
                CHECK_MSG(nearPt(b, 0, 10, 1e-4), "moved point B hit (0,10) exactly");
                CHECK_MSG(nearPt(cStart, 0, 10, 1e-4), "coincident point C follows to (0,10)");
                CHECK_MSG(nearPt(dEnd, -10, 0, 1e-4), "second target D hit (-10,0) atomically without pulling B back");
                CHECK(sk->HasMember("constraints") && (*sk)["constraints"].IsArray() &&
                      (*sk)["constraints"].Size() == 1);
                CHECK(sk->HasMember("overConstrained") && (*sk)["overConstrained"].IsBool() &&
                      !(*sk)["overConstrained"].GetBool());
                CHECK(sk->HasMember("violated") && (*sk)["violated"].IsArray() && (*sk)["violated"].Empty());
            }
            CHECK(historySteps(moved.get()) == stepsBefore + 1);
            CHECK(rad3d_revision(moved.get()) == revBefore + 1);
            const std::string movedJson = sketchJson(moved.get());
            CHECK(rad3d_undo(moved.get()) == 0);
            CHECK_MSG(sketchJson(moved.get()) == beforeJson, "one undo restores exact pre-movePoints sketch");
            CHECK(rad3d_redo(moved.get()) == 0);
            CHECK(sketchJson(moved.get()) == movedJson);
        }
        CHECK(sketchJson(linked.get()) == beforeJson && historySteps(linked.get()) == stepsBefore);

        // Rigid H + Length=30 translation
        Session hbase = putNew(empty.get(), "rigid", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[30,0]}]}]",
            "[{\"id\":1,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]");
        CHECK(hbase != nullptr);
        if (hbase) {
            const int hid = firstSketchId(hbase.get());
            Session hdim = own(rad3d_sketch_next(hbase.get(), rad3d_revision(hbase.get()),
                ("{\"action\":\"dimension\",\"id\":" + std::to_string(hid) +
                 ",\"contour\":0,\"edge\":0,\"value\":30}").c_str()));
            CHECK(hdim != nullptr);
            if (hdim) {
                Session m = own(rad3d_sketch_next(hdim.get(), rad3d_revision(hdim.get()),
                    ("{\"action\":\"movePoints\",\"id\":" + std::to_string(hid) +
                     ",\"points\":[{\"contour\":0,\"vertex\":0,\"u\":12,\"v\":8},"
                     "{\"contour\":0,\"vertex\":1,\"u\":42,\"v\":8}]}").c_str()));
                CHECK(m != nullptr);
                if (m) {
                    rapidjson::Document d;
                    CHECK(parseJson(d, sketchJson(m.get())));
                    const auto* sk = findSketch(d, hid);
                    Pt2 s{}, e{};
                    CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) &&
                          segEndUV((*sk)["profiles"][0], 0, e) && nearPt(s, 12, 8) && nearPt(e, 42, 8));
                    CHECK(sk->HasMember("violated") && (*sk)["violated"].Empty());
                }
                expectSketchRejected(hdim.get(), "{\"action\":\"movePoints\",\"id\":" + std::to_string(hid) + ",\"points\":[]}",
                                     "movePoints empty points");
                expectSketchRejected(hdim.get(), "{\"action\":\"movePoints\",\"id\":" + std::to_string(hid) +
                    ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":12,\"v\":8},{\"contour\":0,\"vertex\":99,\"u\":9,\"v\":9}]}",
                    "movePoints invalid vertex 99 atomic reject");
                expectSketchRejected(hdim.get(), "{\"action\":\"movePoints\",\"id\":" + std::to_string(hid) +
                    ",\"points\":[123]}", "movePoints non-object item");
                std::string bigPoints = "{\"action\":\"movePoints\",\"id\":" + std::to_string(hid) + ",\"points\":[";
                for (int i = 0; i < 10001; ++i) {
                    if (i) bigPoints += ",";
                    bigPoints += "{\"contour\":0,\"vertex\":0,\"u\":1,\"v\":2}";
                }
                bigPoints += "]}";
                expectSketchRejected(hdim.get(), bigPoints, "movePoints >10000 points rejected");
            }
        }
    }

    {
        CaseScope cs(C_SKETCH, "arcDimension_radius_sweep_arcLength");
        const double mid = 5.0 * std::sqrt(0.5);
        const std::string prof = "[{\"start\":[5,0],\"radius\":0,\"chain\":[{\"end\":[0,5],\"through\":[" +
                                 fmt(mid) + "," + fmt(mid) + "]}]}]";
        Session arcBase = putNew(empty.get(), "arc", planeStr(0, 0, 0), prof, "[]");
        CHECK(arcBase != nullptr);
        if (!arcBase) return;
        const int sid = firstSketchId(arcBase.get());
        auto readArc = [&](const rad3d_session* s, double& r, double& sweepDeg, Pt2& startOut, double& cx, double& cy) -> bool {
            rapidjson::Document d;
            if (!parseJson(d, sketchJson(s))) return false;
            const auto* sk = findSketch(d, sid);
            if (!sk) return false;
            const auto& p = (*sk)["profiles"][0];
            Pt2 a{}, m{}, b{};
            if (!profileStartUV(p, a) || !segThroughUV(p, 0, m) || !segEndUV(p, 0, b)) return false;
            startOut = a;
            double sweepRad = 0;
            if (!arcMetrics(a, m, b, cx, cy, r, sweepRad)) return false;
            sweepDeg = sweepRad * 180.0 / kPi;
            return true;
        };
        double r0, sw0, cx0, cy0; Pt2 st0{};
        CHECK(readArc(arcBase.get(), r0, sw0, st0, cx0, cy0) && near(r0, 5, 1e-5) && near(sw0, 90, 1e-4));

        const std::string baseArg = ",\"contour\":0,\"edge\":0,\"field\":\"";
        Session c1 = own(rad3d_sketch_next(arcBase.get(), rad3d_revision(arcBase.get()),
            ("{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) + baseArg + "radius\",\"value\":8}").c_str()));
        CHECK_MSG(c1 != nullptr, "arcDimension radius candidate: " + lastError());
        if (c1) {
            double r, sw, cx, cy; Pt2 st{};
            CHECK(readArc(c1.get(), r, sw, st, cx, cy));
            CHECK_MSG(near(r, 8, 1e-4), "radius becomes 8");
            CHECK_MSG(near(std::abs(sw), 90, 1e-3), "radius edit keeps sweep 90 deg");
            CHECK_MSG(near(cx, 0, 1e-4) && near(cy, 0, 1e-4), "radius edit fixes center (0,0)");
            CHECK(historySteps(c1.get()) == historySteps(arcBase.get()) + 1);

            Session c2 = own(rad3d_sketch_next(c1.get(), rad3d_revision(c1.get()),
                ("{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) + baseArg + "sweep\",\"value\":60}").c_str()));
            CHECK_MSG(c2 != nullptr, "arcDimension sweep candidate: " + lastError());
            if (c2) {
                double r2, sw2, cx2, cy2; Pt2 st2{};
                CHECK(readArc(c2.get(), r2, sw2, st2, cx2, cy2));
                CHECK_MSG(near(std::abs(sw2), 60, 1e-3), "sweep becomes 60 deg");
                CHECK_MSG(near(r2, 8, 1e-4), "sweep edit keeps radius 8");
                CHECK_MSG(nearPt(st2, st.u, st.v, 1e-4), "sweep edit keeps start point fixed");

                Session c3 = own(rad3d_sketch_next(c2.get(), rad3d_revision(c2.get()),
                    ("{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) + baseArg +
                     "arcLength\",\"value\":" + fmt(4.0 * kPi) + "}").c_str()));
                CHECK_MSG(c3 != nullptr, "arcDimension arcLength candidate: " + lastError());
                if (c3) {
                    double r3, sw3, cx3, cy3; Pt2 st3{};
                    CHECK(readArc(c3.get(), r3, sw3, st3, cx3, cy3));
                    CHECK_MSG(near(r3 * std::abs(sw3) * kPi / 180.0, 4.0 * kPi, 1e-4), "arcLength becomes 4*pi mm");
                    CHECK_MSG(near(r3, 8, 1e-4), "arcLength edit keeps radius 8");
                    CHECK_MSG(nearPt(st3, st.u, st.v, 1e-4), "arcLength edit keeps start fixed");
                }
            }
            CHECK(rad3d_undo(c1.get()) == 0 && sketchJson(c1.get()) == sketchJson(arcBase.get()));
        }

        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":0,\"edge\":0,\"field\":\"diameter\",\"value\":10}", "invalid arc field diameter");
        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":0,\"edge\":0,\"field\":\"RADIUS\",\"value\":10}", "uppercase RADIUS rejected by exact lowercase contract");
        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":0,\"edge\":0,\"field\":123,\"value\":10}", "non-string field rejected");
        for (double badSweep : {0.0, -20.0, 360.0, 400.0}) {
            expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"edge\":0,\"field\":\"sweep\",\"value\":" + fmt(badSweep) + "}", "invalid sweep range");
        }
        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":0,\"edge\":0,\"field\":\"arcLength\",\"value\":0}", "zero arcLength rejected");
        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":99,\"edge\":0,\"field\":\"radius\",\"value\":8}", "arcDimension contour oob");
        expectSketchRejected(arcBase.get(), "{\"action\":\"arcDimension\",\"id\":" + std::to_string(sid) +
            ",\"contour\":0,\"edge\":99,\"field\":\"radius\",\"value\":8}", "arcDimension edge oob");

        Session lbase = putNew(empty.get(), "line", planeStr(0, 0, 0),
                               "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[10,0]}]}]", "[]");
        CHECK(lbase != nullptr);
        if (lbase) {
            const int lid = firstSketchId(lbase.get());
            Session rot90 = own(rad3d_sketch_next(lbase.get(), rad3d_revision(lbase.get()),
                ("{\"action\":\"lineDirection\",\"id\":" + std::to_string(lid) +
                 ",\"contour\":0,\"edge\":0,\"value\":90}").c_str()));
            CHECK_MSG(rot90 != nullptr, "lineDirection 90 candidate: " + lastError());
            if (rot90) {
                rapidjson::Document d;
                CHECK(parseJson(d, sketchJson(rot90.get())));
                const auto* sk = findSketch(d, lid);
                Pt2 s{}, e{};
                CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) && segEndUV((*sk)["profiles"][0], 0, e));
                CHECK_MSG(nearPt(s, 0, 0, 1e-5), "lineDirection fixes start");
                CHECK_MSG(nearPt(e, 0, 10, 1e-4), "lineDirection 90 rotates end to (0,10)");
                CHECK(near(std::hypot(e.u - s.u, e.v - s.v), 10.0, 1e-4));
                CHECK(historySteps(rot90.get()) == historySteps(lbase.get()) + 1);
                CHECK(rad3d_undo(rot90.get()) == 0 && sketchJson(rot90.get()) == sketchJson(lbase.get()));
            }
            Session rotNeg = own(rad3d_sketch_next(lbase.get(), rad3d_revision(lbase.get()),
                ("{\"action\":\"lineDirection\",\"id\":" + std::to_string(lid) +
                 ",\"contour\":0,\"edge\":0,\"value\":-45}").c_str()));
            CHECK(rotNeg != nullptr);
            if (rotNeg) {
                rapidjson::Document d;
                CHECK(parseJson(d, sketchJson(rotNeg.get())));
                const auto* sk = findSketch(d, lid);
                Pt2 e{};
                CHECK(sk != nullptr && segEndUV((*sk)["profiles"][0], 0, e));
                CHECK_MSG(nearPt(e, 10 * std::cos(-kPi / 4), 10 * std::sin(-kPi / 4), 1e-4), "lineDirection -45 correct");
            }
            expectSketchRejected(lbase.get(), "{\"action\":\"lineDirection\",\"id\":" + std::to_string(lid) +
                ",\"contour\":0,\"edge\":99,\"value\":45}", "lineDirection edge oob");
            expectSketchRejected(arcBase.get(), "{\"action\":\"lineDirection\",\"id\":" + std::to_string(sid) +
                ",\"contour\":0,\"edge\":0,\"value\":45}", "lineDirection on arc rejected");
        }
    }

    {
        CaseScope cs(C_SKETCH, "extend_line_actions_and_constraints");
        const std::string profs =
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[30,0]}]},"
            "{\"start\":[60,-10],\"radius\":0,\"chain\":[{\"end\":[60,10]}]}]";
        Session extBase = putNew(empty.get(), "ext", planeStr(0, 0, 0), profs, "[]");
        CHECK(extBase != nullptr);
        if (!extBase) return;
        const int sid = firstSketchId(extBase.get());

        Session endExt = own(rad3d_sketch_next(extBase.get(), rad3d_revision(extBase.get()),
            ("{\"action\":\"extend\",\"id\":" + std::to_string(sid) + ",\"contours\":[0],\"vertex\":1}").c_str()));
        CHECK_MSG(endExt != nullptr, "extend via contours+vertex end candidate: " + lastError());
        if (endExt) {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(endExt.get())));
            const auto* sk = findSketch(d, sid);
            Pt2 s{}, e{};
            CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) && segEndUV((*sk)["profiles"][0], 0, e));
            CHECK_MSG(nearPt(e, 60, 0, 1e-5) && nearPt(s, 0, 0, 1e-5), "end extended to (60,0), start fixed");
            CHECK(historySteps(endExt.get()) == historySteps(extBase.get()) + 1);
            const std::string p = td.str("extend-saved.rad3d");
            CHECK(rad3d_save_project(endExt.get(), p.c_str(), 1, rad3d_revision(endExt.get())) == 0);
            Session reopened = own(rad3d_open_project(p.c_str()));
            CHECK(reopened != nullptr);
            if (reopened) {
                rapidjson::Document rd;
                CHECK(parseJson(rd, sketchJson(reopened.get())));
                const auto* rsk = findSketch(rd, sid);
                Pt2 re{};
                CHECK(rsk != nullptr && segEndUV((*rsk)["profiles"][0], 0, re) && nearPt(re, 60, 0, 1e-5));
            }
            CHECK(rad3d_undo(endExt.get()) == 0 && sketchJson(endExt.get()) == sketchJson(extBase.get()));
        }

        // Start extension via vertex:0 on (30,0)->(50,0) with target line at x=10.
        Session s2 = putNew(empty.get(), "ext-start", planeStr(0, 0, 0),
            "[{\"start\":[30,0],\"radius\":0,\"chain\":[{\"end\":[50,0]}]},"
            "{\"start\":[10,-10],\"radius\":0,\"chain\":[{\"end\":[10,10]}]}]", "[]");
        CHECK(s2 != nullptr);
        if (s2) {
            const int s2id = firstSketchId(s2.get());
            Session stExt2 = own(rad3d_sketch_next(s2.get(), rad3d_revision(s2.get()),
                ("{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                 ",\"contour\":0,\"vertex\":0}").c_str()));
            CHECK_MSG(stExt2 != nullptr, "extend start via contour+vertex 0: " + lastError());
            if (stExt2) {
                rapidjson::Document d;
                CHECK(parseJson(d, sketchJson(stExt2.get())));
                const auto* sk = findSketch(d, s2id);
                Pt2 s{}, e{};
                CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) && segEndUV((*sk)["profiles"][0], 0, e));
                CHECK_MSG(nearPt(s, 10, 0, 1e-5) && nearPt(e, 50, 0, 1e-5), "start extended to (10,0), end fixed");
            }
            // Direct edge + extendEnd parameter form.
            Session eForm = own(rad3d_sketch_next(extBase.get(), rad3d_revision(extBase.get()),
                ("{\"action\":\"extend\",\"id\":" + std::to_string(sid) +
                 ",\"contour\":0,\"edge\":0,\"extendEnd\":true}").c_str()));
            CHECK_MSG(eForm != nullptr, "extend via edge+extendEnd form: " + lastError());
            if (eForm) {
                rapidjson::Document d;
                CHECK(parseJson(d, sketchJson(eForm.get())));
                Pt2 e{};
                const auto* sk = findSketch(d, sid);
                CHECK(sk != nullptr && segEndUV((*sk)["profiles"][0], 0, e) && nearPt(e, 60, 0, 1e-5));
            }

            // Horizontal constraint on the extended line is preserved (extension along own direction).
            Session hCon = own(rad3d_sketch_next(s2.get(), rad3d_revision(s2.get()),
                ("{\"action\":\"constraint\",\"id\":" + std::to_string(s2id) +
                 ",\"constraint\":{\"id\":0,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,"
                 "\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}}").c_str()));
            CHECK(hCon != nullptr);
            if (hCon) {
                Session hExt = own(rad3d_sketch_next(hCon.get(), rad3d_revision(hCon.get()),
                    ("{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                     ",\"contour\":0,\"vertex\":0}").c_str()));
                CHECK_MSG(hExt != nullptr, "extend horizontal line keeps H constraint satisfied: " + lastError());
                if (hExt) {
                    rapidjson::Document d;
                    CHECK(parseJson(d, sketchJson(hExt.get())));
                    const auto* sk = findSketch(d, s2id);
                    Pt2 s{}, e{};
                    CHECK(sk != nullptr && profileStartUV((*sk)["profiles"][0], s) &&
                          segEndUV((*sk)["profiles"][0], 0, e) && nearPt(s, 10, 0) && nearPt(e, 50, 0));
                    CHECK(sk->HasMember("constraints") && (*sk)["constraints"].Size() == 1);
                    CHECK(sk->HasMember("violated") && (*sk)["violated"].Empty());
                }
            }

            // Length=20 driving constraint blocks extension (length would change to 40).
            Session lenCon = own(rad3d_sketch_next(s2.get(), rad3d_revision(s2.get()),
                ("{\"action\":\"dimension\",\"id\":" + std::to_string(s2id) +
                 ",\"contour\":0,\"edge\":0,\"value\":20}").c_str()));
            CHECK(lenCon != nullptr);
            if (lenCon) {
                expectSketchRejected(lenCon.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                    ",\"contour\":0,\"vertex\":0}", "Length constraint blocks extend atomically");
            }

            // Invalid extend parameter combinations
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contour\":0,\"vertex\":1}", "interior vertex 1 on 2-vertex chain rejected");
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contour\":0}", "extend missing vertex and edge rejected");
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contours\":[],\"vertex\":0}", "extend empty contours rejected");
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contours\":\"bad\",\"vertex\":0}", "extend non-array contours rejected");
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contour\":99,\"vertex\":0}", "extend contour oob rejected");
            expectSketchRejected(s2.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(s2id) +
                ",\"contour\":0,\"edge\":99,\"extendEnd\":true}", "extend edge oob rejected");
            expectSketchRejected(extBase.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(sid) +
                ",\"contour\":1,\"vertex\":1}", "extend line without intersection rejected");

            // Closed contour vertex form rejected.
            Session closedB = putNew(empty.get(), "closed", planeStr(0, 0, 0), rectProfiles(20, 10), "[]");
            if (closedB) {
                const int cid = firstSketchId(closedB.get());
                expectSketchRejected(closedB.get(), "{\"action\":\"extend\",\"id\":" + std::to_string(cid) +
                    ",\"contour\":0,\"vertex\":0}", "closed contour vertex extend rejected");
            }
        }
    }

    {
        CaseScope cs(C_SKETCH, "erase_validation_and_single_undo");
        Session eBase = putNew(empty.get(), "erase-target", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[20,0]},{\"end\":[20,20]},{\"end\":[0,20]},{\"end\":[0,0]}]},"
            "{\"start\":[50,0],\"radius\":5,\"chain\":[]},"
            "{\"start\":[70,70],\"radius\":0,\"standalonePoint\":true,\"chain\":[]}]", "[]");
        CHECK(eBase != nullptr);
        if (!eBase) return;
        const int sid = firstSketchId(eBase.get());
        const std::string idS = std::to_string(sid);

        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"picks\":[]}", "erase empty picks");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"picks\":5}", "erase numeric picks");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"contour\":999,\"edge\":99}", "erase oob contour 999");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"contour\":-1,\"edge\":0}", "erase negative contour");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"contour\":0,\"edge\":99}", "erase oob edge 99");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS + ",\"contour\":0}", "erase missing edge on line");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS +
            ",\"picks\":[{\"kind\":\"edge\",\"contour\":0,\"index\":99}]}", "picks edge index oob");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS +
            ",\"picks\":[{\"kind\":\"circle\",\"contour\":0,\"index\":0}]}", "circle pick on line contour rejected");
        expectSketchRejected(eBase.get(), "{\"action\":\"erase\",\"id\":" + idS +
            ",\"picks\":[{\"kind\":\"edge\",\"contour\":1,\"index\":0}]}", "edge pick on circle contour rejected");
        {
            Session v = own(rad3d_sketch_next(eBase.get(), rad3d_revision(eBase.get()),
                ("{\"action\":\"erase\",\"id\":" + idS + ",\"picks\":[{\"kind\":\"vertex\",\"contour\":0,\"index\":0}]}").c_str()));
            CHECK(v == nullptr && lastError().find("请选择独立点、边或圆") != std::string::npos);
        }

        // Valid circle erase via picks, one undo restores exact JSON.
        Session cErase = own(rad3d_sketch_next(eBase.get(), rad3d_revision(eBase.get()),
            ("{\"action\":\"erase\",\"id\":" + idS + ",\"picks\":[{\"kind\":\"circle\",\"contour\":1,\"index\":0}]}").c_str()));
        CHECK(cErase != nullptr);
        if (cErase) {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(cErase.get())));
            const auto* sk = findSketch(d, sid);
            CHECK(sk != nullptr && (*sk)["profiles"].Size() == 2);
            CHECK(historySteps(cErase.get()) == historySteps(eBase.get()) + 1);
            CHECK(rad3d_undo(cErase.get()) == 0 && sketchJson(cErase.get()) == sketchJson(eBase.get()));
        }

        // Valid standalone point erase via picks.
        Session pErase = own(rad3d_sketch_next(eBase.get(), rad3d_revision(eBase.get()),
            ("{\"action\":\"erase\",\"id\":" + idS + ",\"picks\":[{\"kind\":\"vertex\",\"contour\":2,\"index\":0}]}").c_str()));
        CHECK(pErase != nullptr);
        if (pErase) {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(pErase.get())));
            const auto* sk = findSketch(d, sid);
            CHECK(sk != nullptr && (*sk)["profiles"].Size() == 2);
            CHECK(rad3d_undo(pErase.get()) == 0 && sketchJson(pErase.get()) == sketchJson(eBase.get()));
        }

        // Legacy contour/edge erase and batch picks both commit once.
        Session leg = own(rad3d_sketch_next(eBase.get(), rad3d_revision(eBase.get()),
            ("{\"action\":\"erase\",\"id\":" + idS + ",\"contour\":0,\"edge\":0}").c_str()));
        CHECK(leg != nullptr && sketchJson(leg.get()) != sketchJson(eBase.get()));
        if (leg) CHECK(rad3d_undo(leg.get()) == 0 && sketchJson(leg.get()) == sketchJson(eBase.get()));

        Session batch = own(rad3d_sketch_next(eBase.get(), rad3d_revision(eBase.get()),
            ("{\"action\":\"erase\",\"id\":" + idS +
             ",\"picks\":[{\"kind\":\"circle\",\"contour\":1,\"index\":0},{\"kind\":\"vertex\",\"contour\":2,\"index\":0}]}").c_str()));
        CHECK(batch != nullptr && historySteps(batch.get()) == historySteps(eBase.get()) + 1);
        if (batch) CHECK(rad3d_undo(batch.get()) == 0 && sketchJson(batch.get()) == sketchJson(eBase.get()));
    }

    {
        CaseScope cs(C_SKETCH, "no_change_guard_and_put_staging_contract");
        Session rBase = putNew(empty.get(), "原名", planeStr(0, 0, 0), rectProfiles(40, 30), "[]");
        CHECK(rBase != nullptr);
        if (!rBase) return;
        const int sid = firstSketchId(rBase.get());
        const std::string baseJson = sketchJson(rBase.get());
        const uint64_t rev0 = rad3d_revision(rBase.get());
        const int steps0 = historySteps(rBase.get());

        // move to identical coordinates: returns non-null uncommitted candidate, no revision/history bump.
        Session noopMove = own(rad3d_sketch_next(rBase.get(), rev0,
            ("{\"action\":\"move\",\"id\":" + std::to_string(sid) +
             ",\"contour\":0,\"vertex\":0,\"u\":0,\"v\":0}").c_str()));
        CHECK_MSG(noopMove != nullptr, "no-op move returns candidate session");
        if (noopMove) {
            CHECK(rad3d_revision(noopMove.get()) == rev0);
            CHECK(historySteps(noopMove.get()) == steps0);
            CHECK(sketchJson(noopMove.get()) == baseJson);
            CHECK(rad3d_can_undo(noopMove.get()) == rad3d_can_undo(rBase.get()));
        }
        // rename to same name / visibility to same value also no-op.
        Session noopRename = own(rad3d_sketch_next(rBase.get(), rev0,
            ("{\"action\":\"rename\",\"id\":" + std::to_string(sid) + ",\"name\":\"原名\"}").c_str()));
        CHECK(noopRename != nullptr && rad3d_revision(noopRename.get()) == rev0 &&
              historySteps(noopRename.get()) == steps0);
        Session noopVis = own(rad3d_sketch_next(rBase.get(), rev0,
            ("{\"action\":\"visibility\",\"id\":" + std::to_string(sid) + ",\"visible\":true}").c_str()));
        CHECK(noopVis != nullptr && rad3d_revision(noopVis.get()) == rev0 &&
              historySteps(noopVis.get()) == steps0);

        // Real move commits once (+1 rev, +1 steps) and one undo restores.
        Session realMove = own(rad3d_sketch_next(rBase.get(), rev0,
            ("{\"action\":\"move\",\"id\":" + std::to_string(sid) +
             ",\"contour\":0,\"vertex\":1,\"u\":50,\"v\":0}").c_str()));
        CHECK(realMove != nullptr && rad3d_revision(realMove.get()) == rev0 + 1 &&
              historySteps(realMove.get()) == steps0 + 1 && sketchJson(realMove.get()) != baseJson);
        if (realMove) CHECK(rad3d_undo(realMove.get()) == 0 && sketchJson(realMove.get()) == baseJson);
        // Source rBase untouched throughout.
        CHECK(sketchJson(rBase.get()) == baseJson && rad3d_revision(rBase.get()) == rev0);

        // put staging semantics MUST remain: tilted geometry + Horizontal constraint accepted by put,
        // overConstrained=true and violated lists constraint id 1.
        const std::string tiltPut = "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
            ",\"name\":\"原名\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
            ",\"profiles\":[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[40,5]},{\"end\":[40,30]},{\"end\":[0,30]},{\"end\":[0,0]}]}],"
            "\"constraints\":[{\"id\":1,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]}";
        Session staged = own(rad3d_sketch_next(rBase.get(), rev0, tiltPut.c_str()));
        CHECK_MSG(staged != nullptr, "put stages unsatisfied constraint residual without rejecting: " + lastError());
        if (staged) {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(staged.get())));
            const auto* sk = findSketch(d, sid);
            CHECK(sk != nullptr && (*sk)["overConstrained"].IsBool() && (*sk)["overConstrained"].GetBool());
            CHECK(sk && (*sk)["violated"].IsArray() && !(*sk)["violated"].Empty());
        }
    }

    {
        CaseScope cs(C_SKETCH, "conflict_constraint_ids_and_remove_recovery");
        Session rBase = putNew(empty.get(), "hrect", planeStr(0, 0, 0), rectProfiles(40, 30),
            "[{\"id\":1,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]");
        CHECK(rBase != nullptr);
        if (!rBase) return;
        const int sid = firstSketchId(rBase.get());
        // Read assigned constraint id from snapshot.
        int hId = -1;
        {
            rapidjson::Document d;
            if (parseJson(d, sketchJson(rBase.get())) && !d.Empty()) {
                const auto* sk = findSketch(d, sid);
                if (sk && (*sk)["constraints"].IsArray() && !(*sk)["constraints"].Empty() &&
                    (*sk)["constraints"][0].HasMember("id"))
                    hId = (*sk)["constraints"][0]["id"].GetInt();
            }
        }
        CHECK(hId > 0);

        // 1) editPoint (move) Conflict with involved constraint ids: collapse an arc endpoint onto start
        // in a sketch that also carries a Horizontal constraint id (proven Conflict fixture).
        Session arcC = putNew(empty.get(), "arcConstrained", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[10,0],\"through\":[5,3]}]},"
            "{\"start\":[20,0],\"radius\":0,\"chain\":[{\"end\":[30,0]}]}]",
            "[{\"id\":7,\"kind\":\"horizontal\",\"contour\":1,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]");
        CHECK(arcC != nullptr);
        if (arcC) {
            const int arcSid = firstSketchId(arcC.get());
            const SessionState beforeMove = stateOf(arcC.get());
            Session badMove = own(rad3d_sketch_next(arcC.get(), rad3d_revision(arcC.get()),
                ("{\"action\":\"move\",\"id\":" + std::to_string(arcSid) +
                 ",\"contour\":0,\"vertex\":1,\"u\":0,\"v\":0}").c_str()));
            CHECK(badMove == nullptr);
            CHECK_MSG(!hashIds(lastError()).empty(), "editPoint Conflict message contains #id tokens: " + lastError());
            CHECK_MSG(hasConstraintId(lastError(), 7), "editPoint Conflict message includes involved constraint #7: " + lastError());
            checkStateUnchanged(arcC.get(), beforeMove, "conflicting move (arc collapse)");
        }

        // Full IPAD-010 recovery loop on non-degenerate Angle-vs-Horizontal conflict:
        // extract conflicting #id from C ABI error, removeConstraint by that id, retry original add -> succeeds.
        Session twoH = putNew(empty.get(), "twoH", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[20,0]}]},"
            "{\"start\":[0,10],\"radius\":0,\"chain\":[{\"end\":[20,10]}]}]",
            "[{\"id\":1,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0},"
            "{\"id\":2,\"kind\":\"horizontal\",\"contour\":1,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]");
        CHECK(twoH != nullptr);
        if (twoH) {
            const int twoHId = firstSketchId(twoH.get());
            const std::string angleCmd = "{\"action\":\"constraint\",\"id\":" + std::to_string(twoHId) +
                ",\"constraint\":{\"id\":0,\"kind\":\"angle\",\"contour\":0,\"vertex\":0,\"edge\":0,"
                "\"contourB\":1,\"vertexB\":0,\"edgeB\":0,\"value\":30}}";
            Session badAngle = own(rad3d_sketch_next(twoH.get(), rad3d_revision(twoH.get()), angleCmd.c_str()));
            CHECK(badAngle == nullptr && !lastError().empty());
            const auto reportedIds = hashIds(lastError());
            int pickId = -1;
            for (int rid : reportedIds) if (rid == 1 || rid == 2) { pickId = rid; break; }
            CHECK_MSG(pickId > 0, "conflict error reports existing constraint #id (#1 or #2)");
            if (pickId > 0) {
                Session afterRemove = own(rad3d_sketch_next(twoH.get(), rad3d_revision(twoH.get()),
                    ("{\"action\":\"removeConstraint\",\"id\":" + std::to_string(twoHId) +
                     ",\"constraintId\":" + std::to_string(pickId) + "}").c_str()));
                CHECK(afterRemove != nullptr);
                if (afterRemove) {
                    Session retryAngle = own(rad3d_sketch_next(afterRemove.get(), rad3d_revision(afterRemove.get()), angleCmd.c_str()));
                    CHECK_MSG(retryAngle != nullptr, "original Angle command succeeds after removing reported conflicting constraint: " + lastError());
                }
            }
        }

        // removeConstraint for reshape recovery below.
        Session removed = own(rad3d_sketch_next(rBase.get(), rad3d_revision(rBase.get()),
            ("{\"action\":\"removeConstraint\",\"id\":" + std::to_string(sid) +
             ",\"constraintId\":" + std::to_string(hId) + "}").c_str()));
        CHECK(removed != nullptr && historySteps(removed.get()) == historySteps(rBase.get()) + 1);

        // 3) reshape conflict error includes Chinese 约束/冲突 and #hId, source untouched, recoverable.
        const std::string tiltProfiles = "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[40,5]},{\"end\":[40,30]},{\"end\":[0,30]},{\"end\":[0,0]}]}]";
        std::string hConsJson = "[{\"id\":" + std::to_string(hId) +
            ",\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]";
        const SessionState beforeReshape = stateOf(rBase.get());
        const std::string reshapeJson = "{\"action\":\"reshape\",\"id\":" + std::to_string(sid) +
            ",\"name\":\"hrect\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
            ",\"profiles\":" + tiltProfiles + ",\"constraints\":" + hConsJson + "}";
        Session badReshape = own(rad3d_sketch_next(rBase.get(), rad3d_revision(rBase.get()), reshapeJson.c_str()));
        CHECK(badReshape == nullptr);
        const std::string rErr = lastError();
        CHECK_MSG(rErr.find("约束") != std::string::npos, "reshape error contains Chinese 约束");
        CHECK_MSG(rErr.find("冲突") != std::string::npos, "reshape error contains Chinese 冲突");
        CHECK_MSG(hasConstraintId(rErr, hId), "reshape error includes #id of conflicting constraint: " + rErr);
        checkStateUnchanged(rBase.get(), beforeReshape, "failed reshape");

        if (removed) {
            const std::string reshapeNoH = "{\"action\":\"reshape\",\"id\":" + std::to_string(sid) +
                ",\"name\":\"hrect\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
                ",\"profiles\":" + tiltProfiles + ",\"constraints\":[]}";
            Session okReshape = own(rad3d_sketch_next(removed.get(), rad3d_revision(removed.get()), reshapeNoH.c_str()));
            CHECK_MSG(okReshape != nullptr, "reshape succeeds after conflicting constraint removed: " + lastError());
        }
    }
}

// ===========================================================================
// 3. Category undo_boolean
// ===========================================================================
void runUndoBoolean() {
    TempDir td;

    {
        CaseScope cs(C_UNDO_BOOL, "undo_redo_two_entrypoints_free_modeling");
        Session seed = own(rad3d_session_create());
        // Fresh empty-session undo/redo contract parity.
        {
            const uint64_t revE = rad3d_revision(seed.get());
            const int stepsE = historySteps(seed.get());
            CHECK(rad3d_undo(seed.get()) == 0);
            CHECK(rad3d_last_error() != nullptr && lastError().empty());
            CHECK(rad3d_revision(seed.get()) == revE && historySteps(seed.get()) == stepsE);
            Session u1 = editUndoRedo(seed.get(), R3_UNDO);
            CHECK_MSG(u1 != nullptr, "R3_UNDO empty stack returns unchanged candidate (no nullptr error)");
            if (u1) {
                CHECK(rad3d_revision(u1.get()) == revE && historySteps(u1.get()) == stepsE);
                CHECK(volumeOf(u1.get()) == 0.0);
            }
            Session r1 = editUndoRedo(seed.get(), R3_REDO);
            CHECK(r1 != nullptr && rad3d_revision(r1.get()) == revE && historySteps(r1.get()) == stepsE);
            CHECK(rad3d_redo(seed.get()) == 0 && rad3d_revision(seed.get()) == revE);
        }

        // Build identical 3-commit models on two independent sessions.
        auto buildModel = [](Session& out) {
            Session e = own(rad3d_session_create());
            Session s1 = makeBox(e.get(), 0, 0, 20, 10, 10); // commit 1: vol 2000, 1 body
            if (!s1) return;
            const auto bList = itemsOf(s1.get()).bodies;
            if (bList.empty()) return;
            const int b1 = bList.front().first;
            rad3d_edit ce{};
            ce.operation = R3_COPY; ce.body = b1; ce.x = 40;
            Session s2 = own(rad3d_edit_next(s1.get(), rad3d_revision(s1.get()), ce, nullptr, 0)); // commit 2: 2 bodies
            if (!s2) return;
            const int faceZ = findFace(s2.get(), b1, 2, 1.0, 10.0);
            if (!faceZ) return;
            rad3d_edit pe{};
            pe.operation = R3_PUSH_PULL; pe.body = b1; pe.face = faceZ; pe.amount = 5;
            Session s3 = own(rad3d_edit_next(s2.get(), rad3d_revision(s2.get()), pe, nullptr, 0)); // commit 3
            out = std::move(s3);
        };

        Session mA, mB;
        buildModel(mA);
        buildModel(mB);
        CHECK_MSG(mA != nullptr && mB != nullptr, "both 3-step free models built for undo parity");
        if (!mA || !mB) return;
        CHECK(rad3d_body_count(mA.get()) == 2);
        CHECK(near(volumeOf(mA.get()), 5000, 1e-3));
        CHECK(rad3d_plate_stage(mA.get()) == 0);
        const std::string finalSketches = sketchJson(mA.get());
        const double finalVol = volumeOf(mA.get());

        // Undo 3 steps then 1 extra empty no-op, comparing both entrypoints at every step.
        for (int i = 0; i < 4; ++i) {
            CHECK(rad3d_undo(mA.get()) == 0);
            Session uB = editUndoRedo(mB.get(), R3_UNDO);
            CHECK(uB != nullptr);
            if (!uB) return;
            mB = std::move(uB);
            CHECK(rad3d_revision(mA.get()) == rad3d_revision(mB.get()));
            CHECK(historySteps(mA.get()) == historySteps(mB.get()));
            CHECK(rad3d_body_count(mA.get()) == rad3d_body_count(mB.get()));
            CHECK(near(volumeOf(mA.get()), volumeOf(mB.get()), 1e-4));
            CHECK(sketchJson(mA.get()) == sketchJson(mB.get()));
            CHECK(rad3d_can_undo(mA.get()) == rad3d_can_undo(mB.get()));
            CHECK(rad3d_can_redo(mA.get()) == rad3d_can_redo(mB.get()));
            CHECK(rad3d_plate_stage(mA.get()) == 0 && rad3d_plate_stage(mB.get()) == 0);
            if (i == 2) {
                CHECK(rad3d_body_count(mA.get()) == 0 && volumeOf(mA.get()) < 1e-6);
            }
            if (i == 3) {
                // Empty undo produced no revision change.
                CHECK(rad3d_revision(mA.get()) == rad3d_revision(mB.get()));
            }
        }
        const uint64_t revAtInitial = rad3d_revision(mA.get());
        CHECK(rad3d_undo(mA.get()) == 0 && rad3d_revision(mA.get()) == revAtInitial); // still empty no-op

        // Redo 3 steps + 1 empty redo back to full model via both paths.
        for (int i = 0; i < 4; ++i) {
            const uint64_t revBeforeStep = rad3d_revision(mA.get());
            CHECK(rad3d_redo(mA.get()) == 0);
            Session rB = editUndoRedo(mB.get(), R3_REDO);
            CHECK(rB != nullptr);
            if (!rB) return;
            mB = std::move(rB);
            CHECK(rad3d_revision(mA.get()) == rad3d_revision(mB.get()));
            CHECK(historySteps(mA.get()) == historySteps(mB.get()));
            CHECK(near(volumeOf(mA.get()), volumeOf(mB.get()), 1e-4));
            CHECK(sketchJson(mA.get()) == sketchJson(mB.get()));
            CHECK(rad3d_plate_stage(mA.get()) == 0 && rad3d_plate_stage(mB.get()) == 0);
            if (i == 3) CHECK(rad3d_revision(mA.get()) == revBeforeStep);
        }
        CHECK(near(volumeOf(mA.get()), finalVol, 1e-4) && sketchJson(mA.get()) == finalSketches);

        // Candidate R3_UNDO does not mutate its source session.
        const SessionState beforeCand = stateOf(mA.get());
        Session candU = editUndoRedo(mA.get(), R3_UNDO);
        CHECK(candU != nullptr && volumeOf(candU.get()) != volumeOf(mA.get()));
        checkStateUnchanged(mA.get(), beforeCand, "candidate R3_UNDO leaves source unchanged");
    }

    {
        CaseScope cs(C_UNDO_BOOL, "boolean_s_f_u_r_and_keep_matrix");
        Session seed = own(rad3d_session_create());
        Session b1s = makeBox(seed.get(), 0, 0, 10, 10, 10);
        CHECK(b1s != nullptr);
        if (!b1s) return;
        const int b1 = itemsOf(b1s.get()).bodies.front().first;
        Session base = makeBox(b1s.get(), 5, 0, 10, 10, 10); // offset +5 along X: overlap 5*10*10 = 500
        CHECK(base != nullptr);
        if (!base) return;
        const auto bList = itemsOf(base.get()).bodies;
        CHECK(bList.size() == 2);
        if (bList.size() != 2) return;
        int b2 = -1;
        for (const auto& [id, vis] : bList) if (id != b1) b2 = id;
        CHECK(b2 > 0);
        CHECK(near(volumeOf(base.get()), 2000, 1e-4));

        struct BoolCase { int op, target, tool; double expectedVol; const char* name; };
        const BoolCase cases[]{
            {R3_UNION, b1, b2, 1500.0, "Fuse b1+b2"},
            {R3_SUBTRACT, b1, b2, 500.0, "Cut b1-b2"},
            {R3_SUBTRACT, b2, b1, 500.0, "Cut b2-b1"},
            {R3_INTERSECT, b1, b2, 500.0, "Common b1&b2"},
        };
        bool reportedDelta = false;
        for (const auto& bc : cases) {
            const SessionState beforeSrc = stateOf(base.get());
            Session r = boolNext(base.get(), bc.op, bc.target, bc.tool, 0);
            CHECK_MSG(r != nullptr, std::string("boolean candidate succeeds: ") + bc.name);
            if (!r) continue;
            const int stepsBefore = historySteps(base.get());
            const int stepsAfter = historySteps(r.get());
            if (!reportedDelta) {
                std::cout << "INFO boolean historySteps delta=" << (stepsAfter - stepsBefore)
                          << " (combine commit + setFeatureHistory({}))\n";
                reportedDelta = true;
            }
            CHECK_MSG(stepsAfter - stepsBefore == 1, "boolean commits exactly one history step (+1)");
            CHECK(rad3d_revision(r.get()) == rad3d_revision(base.get()) + 1);
            CHECK(rad3d_body_count(r.get()) == 1);
            CHECK_MSG(near(volumeOf(r.get()), bc.expectedVol, 0.05), std::string(bc.name) + " expected volume");
            CHECK(rad3d_can_undo(r.get()) == 1);
            checkStateUnchanged(base.get(), beforeSrc, bc.name);

            // U/R via R3_UNDO / R3_REDO candidates on a fresh post-boolean session.
            Session r2 = boolNext(base.get(), bc.op, bc.target, bc.tool, 0);
            CHECK(r2 != nullptr);
            if (r2) {
                Session u = editUndoRedo(r2.get(), R3_UNDO);
                CHECK_MSG(u != nullptr && rad3d_body_count(u.get()) == 2 && near(volumeOf(u.get()), 2000, 1e-3),
                          std::string(bc.name) + " R3_UNDO restores 2 bodies and 2000 volume");
                if (u) {
                    Session rr = editUndoRedo(u.get(), R3_REDO);
                    CHECK_MSG(rr != nullptr && rad3d_body_count(rr.get()) == 1 &&
                                  near(volumeOf(rr.get()), bc.expectedVol, 0.05),
                              std::string(bc.name) + " R3_REDO restores boolean result after setFeatureHistory({})");
                }
            }

            // In-place rad3d_undo / rad3d_redo on candidate session also restore exact volumes.
            const uint64_t revBool = rad3d_revision(r.get());
            CHECK(rad3d_undo(r.get()) == 0);
            CHECK(rad3d_revision(r.get()) > revBool);
            CHECK(rad3d_body_count(r.get()) == 2 && near(volumeOf(r.get()), 2000, 1e-3));
            bool f1 = false, f2 = false;
            CHECK(bodyVisible(r.get(), b1, f1) && f1);
            CHECK(bodyVisible(r.get(), b2, f2) && f2);
            CHECK(rad3d_redo(r.get()) == 0);
            CHECK(rad3d_body_count(r.get()) == 1 && near(volumeOf(r.get()), bc.expectedVol, 0.05));

            // Save + reopen boolean result (detached/empty feature history project).
            const std::string path = td.str("bool-" + std::to_string(bc.op) + "-" +
                                           std::to_string(bc.target) + ".rad3d");
            CHECK(rad3d_save_project(r.get(), path.c_str(), 1, rad3d_revision(r.get())) == 0);
            Session reopened = own(rad3d_open_project(path.c_str()));
            CHECK_MSG(reopened != nullptr, std::string(bc.name) + " boolean project reopens: " + lastError());
            if (reopened) {
                CHECK(rad3d_body_count(reopened.get()) == 1);
                CHECK(near(volumeOf(reopened.get()), bc.expectedVol, 0.05));
                CHECK(historySteps(reopened.get()) == 0 && rad3d_can_undo(reopened.get()) == 0);
            }
        }

        // keep tool body (copies != 0): tool hidden and retained, visible target updated.
        {
            Session ku = boolNext(base.get(), R3_UNION, b1, b2, 1);
            CHECK_MSG(ku != nullptr, "keep-tool union candidate");
            if (ku) {
                CHECK(rad3d_body_count(ku.get()) == 2);
                bool f1 = false, f2 = false;
                CHECK(bodyVisible(ku.get(), b1, f1) && f1);
                CHECK(!bodyVisible(ku.get(), b2, f2) && f2); // tool body hidden, still retained
                // rad3d_volume_mm3 sums all bodies in document (visible target 1500 + retained hidden tool 1000).
                CHECK(near(volumeOf(ku.get()), 2500.0, 0.05));
                MeshCount mc{};
                CHECK(rad3d_mesh(ku.get(), &meshSink, &mc) == 0 && mc.tris > 0);
                CHECK(rad3d_undo(ku.get()) == 0);
                CHECK(bodyVisible(ku.get(), b2, f2) && f2 && near(volumeOf(ku.get()), 2000, 1e-3));
            }
            // R3_HIDE and undo restores visibility.
            rad3d_edit he{}; he.operation = R3_HIDE; he.body = b2;
            Session hid = own(rad3d_edit_next(base.get(), rad3d_revision(base.get()), he, nullptr, 0));
            CHECK(hid != nullptr);
            if (hid) {
                bool found = false;
                CHECK(!bodyVisible(hid.get(), b2, found) && found);
                Session un = editUndoRedo(hid.get(), R3_UNDO);
                CHECK(un != nullptr);
                if (un) { bool f = false; CHECK(bodyVisible(un.get(), b2, f) && f); }

                // Boolean F matrix on hidden tool / hidden target.
                expectBoolRejected(hid.get(), R3_UNION, b1, b2, "union with hidden tool rejected");
                expectBoolRejected(hid.get(), R3_SUBTRACT, b2, b1, "subtract with hidden target rejected");
            }

            // Same body, nonexistent body, disjoint Cut/Common rejections.
            expectBoolRejected(base.get(), R3_UNION, b1, b1, "boolean same body==tool rejected");
            expectBoolRejected(base.get(), R3_SUBTRACT, b1, b1, "cut same body==tool rejected");
            expectBoolRejected(base.get(), R3_UNION, b1, 999, "boolean nonexistent tool 999 rejected");
            expectBoolRejected(base.get(), R3_INTERSECT, 999, b1, "boolean nonexistent target 999 rejected");

            Session d1 = makeBox(seed.get(), 0, 0, 10, 10, 10);
            Session disjoint = d1 ? makeBox(d1.get(), 50, 0, 10, 10, 10) : Session{};
            if (disjoint) {
                const auto dl = itemsOf(disjoint.get()).bodies;
                CHECK(dl.size() == 2);
                if (dl.size() == 2) {
                    const int db1 = dl[0].first, db2 = dl[1].first;
                    expectBoolRejected(disjoint.get(), R3_SUBTRACT, db1, db2, "disjoint Cut removes nothing");
                    expectBoolRejected(disjoint.get(), R3_INTERSECT, db1, db2, "disjoint Common empty intersection");
                }
            }
        }
    }

    {
        CaseScope cs(C_UNDO_BOOL, "R3_UPDATE_extrude_revolve_and_through_reject");
        Session seed = own(rad3d_session_create());
        Session ex = makeBox(seed.get(), 0, 0, 20, 10, 10); // 20x10x10 = 2000
        CHECK(ex != nullptr);
        if (!ex) return;
        const int exFid = firstFeatureId(ex.get(), R3_NEW);
        CHECK(exFid > 0);
        if (exFid > 0) {
            rad3d_edit ue{}; ue.operation = R3_UPDATE; ue.face = exFid; ue.amount = 20;
            Session up = own(rad3d_edit_next(ex.get(), rad3d_revision(ex.get()), ue, nullptr, 0));
            CHECK_MSG(up != nullptr, "R3_UPDATE extrude candidate: " + lastError());
            if (up) {
                CHECK(near(volumeOf(up.get()), 4000.0, 1e-3));
                CHECK(historySteps(up.get()) == historySteps(ex.get()) + 1);
                CHECK(rad3d_undo(up.get()) == 0 && near(volumeOf(up.get()), 2000.0, 1e-3));
                CHECK(rad3d_redo(up.get()) == 0 && near(volumeOf(up.get()), 4000.0, 1e-3));
            }
            rad3d_edit badU = ue; badU.amount = 0; // zero extent invalid for extrude
            Session bad = own(rad3d_edit_next(ex.get(), rad3d_revision(ex.get()), badU, nullptr, 0));
            CHECK(bad == nullptr && !lastError().empty());
            CHECK(near(volumeOf(ex.get()), 2000.0, 1e-4));
        }

        // Revolve form=1 (RevolveU around X) rectangle x in [2,6], y in [1,5].
        const std::string revProf =
            "[{\"start\":[2,1],\"radius\":0,\"chain\":[{\"end\":[6,1]},{\"end\":[6,5]},{\"end\":[2,5]},{\"end\":[2,1]}]}]";
        Session rs = putNew(seed.get(), "revolveSec", planeStr(0, 0, 0), revProf, "[]");
        CHECK(rs != nullptr);
        if (!rs) return;
        const int rsId = firstSketchId(rs.get());
        Session rv = own(rad3d_sketch_form_region(rs.get(), rad3d_revision(rs.get()), rsId, 0, 1, 180.0, 0, 0, -1));
        CHECK_MSG(rv != nullptr, "revolve form=1 180 deg created: " + lastError());
        if (rv) {
            const double full180 = 48.0 * kPi;
            CHECK_MSG(near(volumeOf(rv.get()), full180, 0.05), "revolve 180 volume matches Pappus 48*pi");
            const int rvFid = firstFeatureId(rv.get(), R3_REVOLVE);
            CHECK(rvFid > 0);
            if (rvFid > 0) {
                rad3d_edit ue{}; ue.operation = R3_UPDATE; ue.face = rvFid; ue.amount = 90.0;
                Session up = own(rad3d_edit_next(rv.get(), rad3d_revision(rv.get()), ue, nullptr, 0));
                CHECK_MSG(up != nullptr, "R3_UPDATE revolve form=1 extent 180->90 allowed: " + lastError());
                if (up) {
                    CHECK(near(volumeOf(up.get()), 24.0 * kPi, 0.05));
                    CHECK(historySteps(up.get()) == historySteps(rv.get()) + 1);
                    CHECK(rad3d_undo(up.get()) == 0 && near(volumeOf(up.get()), full180, 0.05));
                    CHECK(rad3d_redo(up.get()) == 0 && near(volumeOf(up.get()), 24.0 * kPi, 0.05));

                    // Save + reopen updated revolve keeps updated parameter volume and feature.
                    const std::string rp = td.str("revolve-updated.rad3d");
                    CHECK(rad3d_save_project(up.get(), rp.c_str(), 1, rad3d_revision(up.get())) == 0);
                    Session re = own(rad3d_open_project(rp.c_str()));
                    CHECK(re != nullptr);
                    if (re) {
                        CHECK(near(volumeOf(re.get()), 24.0 * kPi, 0.05));
                        CHECK(firstFeatureId(re.get(), R3_REVOLVE) > 0);
                    }

                    // Invalid revolve updates fail without increasing history or changing source geometry.
                    for (double badAngle : {0.0, 400.0, -400.0}) {
                        const SessionState bSt = stateOf(up.get());
                        rad3d_edit bu = ue; bu.amount = badAngle;
                        Session bad = own(rad3d_edit_next(up.get(), rad3d_revision(up.get()), bu, nullptr, 0));
                        CHECK(bad == nullptr && !lastError().empty());
                        checkStateUnchanged(up.get(), bSt, "invalid revolve R3_UPDATE rejected without history");
                    }
                }
            }
        }

        // Revolve form=2 (RevolveV around Y) uses same rectangle (x in [2,6] away from Y axis).
        Session rv2 = own(rad3d_sketch_form_region(rs.get(), rad3d_revision(rs.get()), rsId, 0, 2, 180.0, 0, 0, -1));
        if (rv2) {
            const double v180 = volumeOf(rv2.get());
            const int f2 = firstFeatureId(rv2.get(), R3_REVOLVE);
            CHECK(f2 > 0 && v180 > 0);
            if (f2 > 0) {
                rad3d_edit ue{}; ue.operation = R3_UPDATE; ue.face = f2; ue.amount = 60.0;
                Session up60 = own(rad3d_edit_next(rv2.get(), rad3d_revision(rv2.get()), ue, nullptr, 0));
                CHECK_MSG(up60 != nullptr, "R3_UPDATE revolve form=2 extent update: " + lastError());
                if (up60) CHECK(near(volumeOf(up60.get()), v180 / 3.0, std::max(0.05, v180 * 0.001)));
            }
        } else {
            CHECK_MSG(false, "revolve form=2 180 deg created");
        }

        // ThroughCut feature extent must NOT be editable via R3_UPDATE.
        Session baseB = makeBox(seed.get(), 0, 0, 30, 30, 20);
        Session holeS = baseB ? putNew(baseB.get(), "hole", planeStr(0, 0, 20),
            "[{\"start\":[10,10],\"radius\":3,\"chain\":[]}]", "[]") : Session{};
        if (baseB && holeS) {
            const auto prevIds = sketchIds(baseB.get());
            int holeId = -1;
            for (int id : sketchIds(holeS.get())) {
                if (std::find(prevIds.begin(), prevIds.end(), id) == prevIds.end()) holeId = id;
            }
            const auto bList = itemsOf(baseB.get()).bodies;
            const int boxBodyId = bList.empty() ? -1 : bList.front().first;
            CHECK(holeId > 0 && boxBodyId > 0);
            Session tc = own(rad3d_sketch_form_region(holeS.get(), rad3d_revision(holeS.get()), holeId, 3, 0,
                                                      10.0, 0, boxBodyId, -1));
            if (tc) {
                const int tcFid = firstFeatureId(tc.get(), R3_THROUGH);
                CHECK_MSG(tcFid > 0, "ThroughCut feature row located by R3_THROUGH op");
                if (tcFid > 0) {
                    rad3d_edit ue{}; ue.operation = R3_UPDATE; ue.face = tcFid; ue.amount = 25.0;
                    const SessionState beforeTc = stateOf(tc.get());
                    Session bad = own(rad3d_edit_next(tc.get(), rad3d_revision(tc.get()), ue, nullptr, 0));
                    CHECK(bad == nullptr && !lastError().empty());
                    checkStateUnchanged(tc.get(), beforeTc, "ThroughCut R3_UPDATE rejected cleanly");
                }
            } else {
                CHECK_MSG(false, "ThroughCut hole feature created");
            }
        }
    }
}

// ===========================================================================
// 4. Category files_reopen
// ===========================================================================
void runFilesReopen() {
    TempDir td;
    Session seed = own(rad3d_session_create());

    {
        CaseScope cs(C_FILES, "mesh_stl_save_open_and_reexport");
        Session box = makeBox(seed.get(), 0, 0, 20, 30, 10); // 20 x 30 x 10 = 6000 mm^3
        CHECK(box != nullptr);
        if (!box) return;
        const std::string srcStl = td.str("origin-box.stl");
        CHECK(rad3d_export(box.get(), srcStl.c_str(), 2) == 0);
        CHECK(std::filesystem::exists(srcStl) && std::filesystem::file_size(srcStl) > 0);

        Session base = own(rad3d_session_create());
        Session meshS = own(rad3d_import_stl(base.get(), rad3d_revision(base.get()), srcStl.c_str()));
        CHECK_MSG(meshS != nullptr, "STL import creates mesh body session: " + lastError());
        if (!meshS) return;
        CHECK(rad3d_body_count(meshS.get()) == 1);
        CHECK(rad3d_body_count(base.get()) == 0); // source session unchanged
        CHECK(near(volumeOf(meshS.get()), 6000.0, 1.0));
        double sz[3]{};
        CHECK(bboxSizeOf(meshS.get(), sz) && near(sz[0], 20, 0.05) && near(sz[1], 30, 0.05) && near(sz[2], 10, 0.05));

        const std::string meshProj = td.str("mesh-project.rad3d");
        CHECK_MSG(rad3d_save_project(meshS.get(), meshProj.c_str(), 1, rad3d_revision(meshS.get())) == 0,
                  "mesh project saves via C ABI");
        Session re = own(rad3d_open_project(meshProj.c_str()));
        CHECK_MSG(re != nullptr, "mesh project reopens via rad3d_open_project: " + lastError());
        if (!re) return;
        CHECK(rad3d_body_count(re.get()) == 1);
        CHECK_MSG(near(volumeOf(re.get()), 6000.0, 1.0), "reopened mesh body volume via C ABI matches 6000");
        double sz2[3]{};
        CHECK(bboxSizeOf(re.get(), sz2) && near(sz2[0], 20, 0.05) && near(sz2[1], 30, 0.05) && near(sz2[2], 10, 0.05));
        CHECK(rad3d_plate_stage(re.get()) == 0 && historySteps(re.get()) == 0 && rad3d_can_undo(re.get()) == 0);

        // Reopened mesh session can export STL (and exported STL re-imports with matching volume).
        const std::string stlOut = td.str("reopened-export.stl");
        CHECK_MSG(rad3d_export(re.get(), stlOut.c_str(), 2) == 0, "reopened mesh exports STL via rad3d_export: " + lastError());
        Session reimport = own(rad3d_import_stl(seed.get(), rad3d_revision(seed.get()), stlOut.c_str()));
        CHECK(reimport != nullptr);
        if (reimport) CHECK(near(volumeOf(reimport.get()), 6000.0, 1.0));

        // Pure mesh STEP export is rejected cleanly with non-empty error and writes NO partial file.
        const std::string meshStep = td.str("mesh-only.step");
        CHECK(rad3d_export(re.get(), meshStep.c_str(), 1) != 0 && !lastError().empty());
        CHECK(!std::filesystem::exists(meshStep));

        // Mixed session (mesh body + new exact extruded body) saves and reopens preserving 2 bodies.
        Session mixed = makeBox(re.get(), 50, 0, 10, 10, 10);
        if (mixed) {
            CHECK(rad3d_body_count(mixed.get()) == 2);
            const std::string mixPath = td.str("mixed-mesh-exact.rad3d");
            CHECK(rad3d_save_project(mixed.get(), mixPath.c_str(), 1, rad3d_revision(mixed.get())) == 0);
            Session mixRe = own(rad3d_open_project(mixPath.c_str()));
            CHECK(mixRe != nullptr);
            if (mixRe) {
                CHECK(rad3d_body_count(mixRe.get()) == 2);
                CHECK(near(volumeOf(mixRe.get()), 7000.0, 1.0));
                CHECK(rad3d_export(mixRe.get(), td.str("mixed.stl").c_str(), 2) == 0);
            }
        } else {
            CHECK_MSG(false, "adding exact body alongside imported mesh body succeeds");
        }
    }

    {
        CaseScope cs(C_FILES, "multi_body_free_model_and_detached_reopen");
        Session f1 = makeBox(seed.get(), 0, 0, 20, 20, 15); // 6000
        Session f2 = f1 ? makeBox(f1.get(), 50, 0, 10, 10, 20) : Session{}; // +2000 -> 8000, 2 bodies
        Session freeFull = f2 ? putNew(f2.get(), "独立草图", planeStr(0, 0, 0),
            "[{\"start\":[100,0],\"radius\":4,\"chain\":[]}]", "[]") : Session{};
        CHECK(freeFull != nullptr);
        if (!freeFull) return;
        CHECK(rad3d_body_count(freeFull.get()) == 2);
        const double v0 = volumeOf(freeFull.get());
        CHECK(near(v0, 8000.0, 0.01));
        const std::string skBefore = sketchJson(freeFull.get());

        const std::string path = td.str("multi-body-free.rad3d");
        CHECK(rad3d_save_project(freeFull.get(), path.c_str(), 1, rad3d_revision(freeFull.get())) == 0);
        Session re = own(rad3d_open_project(path.c_str()));
        CHECK_MSG(re != nullptr, "multi-body free modeling project reopens: " + lastError());
        if (!re) return;
        CHECK(rad3d_body_count(re.get()) == 2);
        CHECK(near(volumeOf(re.get()), v0, 0.01));
        CHECK(sketchJson(re.get()) == skBefore);
        CHECK(historySteps(re.get()) == 0 && rad3d_can_undo(re.get()) == 0 && rad3d_can_redo(re.get()) == 0);
        CHECK(rad3d_plate_stage(re.get()) == 0);

        // Reopened general project supports further modeling + undo/redo.
        const auto bodies = itemsOf(re.get()).bodies;
        CHECK(bodies.size() == 2);
        if (!bodies.empty()) {
            const int bodyA = bodies.front().first;
            const int topFace = findFace(re.get(), bodyA, 2, 1.0, 15.0);
            CHECK(topFace > 0);
            if (topFace > 0) {
                rad3d_edit pe{}; pe.operation = R3_PUSH_PULL; pe.body = bodyA; pe.face = topFace; pe.amount = 3.0;
                Session pushed = own(rad3d_edit_next(re.get(), rad3d_revision(re.get()), pe, nullptr, 0));
                CHECK(pushed != nullptr);
                if (pushed) {
                    CHECK(volumeOf(pushed.get()) > v0 + 100.0);
                    CHECK(rad3d_undo(pushed.get()) == 0 && near(volumeOf(pushed.get()), v0, 0.01));
                    CHECK(rad3d_redo(pushed.get()) == 0 && volumeOf(pushed.get()) > v0 + 100.0);
                }
            }
        }
    }

    {
        CaseScope cs(C_FILES, "save_precheck_conflict_symmetry");
        // Build clean rectangle with Horizontal constraint.
        Session clean = putNew(seed.get(), "可保存矩形", planeStr(0, 0, 0), rectProfiles(40, 30),
            "[{\"id\":1,\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]");
        CHECK(clean != nullptr);
        if (!clean) return;
        const int sid = firstSketchId(clean.get());
        int cId = -1;
        {
            rapidjson::Document d;
            if (parseJson(d, sketchJson(clean.get()))) {
                const auto* sk = findSketch(d, sid);
                if (sk && (*sk)["constraints"].IsArray() && !(*sk)["constraints"].Empty())
                    cId = (*sk)["constraints"][0]["id"].GetInt();
            }
        }
        CHECK(cId > 0);

        const std::string goodPath = td.str("good-existing.rad3d");
        CHECK(rad3d_save_project(clean.get(), goodPath.c_str(), 1, rad3d_revision(clean.get())) == 0);
        const std::string goodBytes = readBytes(goodPath);
        CHECK(!goodBytes.empty());

        // Stage tilted residual via put (must succeed).
        Session tilted = own(rad3d_sketch_next(clean.get(), rad3d_revision(clean.get()),
            ("{\"action\":\"put\",\"id\":" + std::to_string(sid) + ",\"name\":\"可保存矩形\",\"visible\":true,\"plane\":" +
             planeStr(0, 0, 0) +
             ",\"profiles\":[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[40,5]},{\"end\":[40,30]},{\"end\":[0,30]},{\"end\":[0,0]}]}],"
             "\"constraints\":[{\"id\":" + std::to_string(cId) +
             ",\"kind\":\"horizontal\",\"contour\":0,\"vertex\":0,\"edge\":0,\"contourB\":0,\"vertexB\":0,\"edgeB\":0,\"value\":0}]}").c_str()));
        CHECK_MSG(tilted != nullptr, "tilted residual put stages successfully");
        if (!tilted) return;
        {
            rapidjson::Document d;
            CHECK(parseJson(d, sketchJson(tilted.get())));
            const auto* sk = findSketch(d, sid);
            CHECK(sk && (*sk)["overConstrained"].GetBool());
            CHECK(sk && (*sk)["violated"].IsArray() && !(*sk)["violated"].Empty());
        }

        // Save update over an existing valid file MUST fail precheck and leave existing bytes byte-identical.
        const int saveUpdateRc = rad3d_save_project(tilted.get(), goodPath.c_str(), 0, rad3d_revision(tilted.get()));
        const std::string saveErr = lastError();
        CHECK_MSG(saveUpdateRc != 0, "rad3d_save_project refuses unsatisfied residual sketch");
        CHECK_MSG(!saveErr.empty() && saveErr.find("约束") != std::string::npos,
                  "save precheck error is non-empty Chinese mentioning constraints: " + saveErr);
        CHECK_MSG(hasConstraintId(saveErr, cId), "save precheck error lists conflicting constraint #id: " + saveErr);
        CHECK_MSG(readBytes(goodPath) == goodBytes, "failed precheck leaves existing file bytes byte-identical");
        Session stillGood = own(rad3d_open_project(goodPath.c_str()));
        CHECK(stillGood != nullptr);
        if (stillGood) CHECK(sketchJson(stillGood.get()) == sketchJson(clean.get()));

        // create=1 to a new path also fails and creates NO file on disk.
        const std::string newBad = td.str("never-written-conflict.rad3d");
        CHECK(rad3d_save_project(tilted.get(), newBad.c_str(), 1, 0) != 0 && !lastError().empty());
        CHECK(!std::filesystem::exists(newBad));

        // Removing the conflicting constraint makes save+open succeed again.
        Session fixed = own(rad3d_sketch_next(tilted.get(), rad3d_revision(tilted.get()),
            ("{\"action\":\"removeConstraint\",\"id\":" + std::to_string(sid) +
             ",\"constraintId\":" + std::to_string(cId) + "}").c_str()));
        CHECK(fixed != nullptr);
        if (fixed) {
            CHECK(rad3d_save_project(fixed.get(), newBad.c_str(), 1, rad3d_revision(fixed.get())) == 0);
            Session re = own(rad3d_open_project(newBad.c_str()));
            CHECK(re != nullptr && sketchJson(re.get()) == sketchJson(fixed.get()));
        }
    }

    {
        CaseScope cs(C_FILES, "corrupted_files_and_plate_template_branch");
        Session box = makeBox(seed.get(), 0, 0, 15, 15, 10);
        CHECK(box != nullptr);
        if (!box) return;
        const std::string validPath = td.str("valid.rad3d");
        CHECK(rad3d_save_project(box.get(), validPath.c_str(), 1, 0) == 0);
        const std::string bytes = readBytes(validPath);
        CHECK(bytes.size() > 64);

        // 1. Truncated half
        const std::string truncP = td.str("truncated.rad3d");
        writeBytes(truncP, bytes.substr(0, bytes.size() / 2));
        CHECK(rad3d_open_project(truncP.c_str()) == nullptr && !lastError().empty());

        // 2. Garbage file
        const std::string garbageP = td.str("garbage.rad3d");
        writeBytes(garbageP, "this is not a rad3d zip archive at all\n");
        CHECK(rad3d_open_project(garbageP.c_str()) == nullptr && !lastError().empty());

        // 3. Corrupted header magic byte
        std::string badMagic = bytes; badMagic[0] = 'X';
        const std::string badMagicP = td.str("badmagic.rad3d");
        writeBytes(badMagicP, badMagic);
        CHECK(rad3d_open_project(badMagicP.c_str()) == nullptr && !lastError().empty());

        // 4. Corrupted end-of-central-directory record byte
        std::string badEnd = bytes; badEnd[badEnd.size() - 22] = 'X';
        const std::string badEndP = td.str("badend.rad3d");
        writeBytes(badEndP, badEnd);
        CHECK(rad3d_open_project(badEndP.c_str()) == nullptr && !lastError().empty());

        // 5. Valid content with wrong extension rejected by C ABI
        const std::string wrongExt = td.str("project.dat");
        writeBytes(wrongExt, bytes);
        CHECK(rad3d_open_project(wrongExt.c_str()) == nullptr && !lastError().empty());

        // 6. Mounting plate wizard template project retains stage/parameters round-trip.
        Session p0 = own(rad3d_session_create());
        Session p1 = own(rad3d_plate_next(p0.get(), rad3d_revision(p0.get()), RAD3D_BLANK, 80, 60, 6));
        CHECK(p1 != nullptr);
        if (p1) {
            Session p2 = own(rad3d_plate_next(p1.get(), rad3d_revision(p1.get()), RAD3D_BORE, 30, 25, 12));
            CHECK(p2 != nullptr);
            if (p2) {
                const std::string plateP = td.str("plate-wizard.rad3d");
                CHECK(rad3d_save_project(p2.get(), plateP.c_str(), 1, rad3d_revision(p2.get())) == 0);
                Session reP = own(rad3d_open_project(plateP.c_str()));
                CHECK_MSG(reP != nullptr, "plate template project reopens via template branch: " + lastError());
                if (reP) {
                    CHECK(rad3d_plate_stage(reP.get()) == 2);
                    CHECK(near(volumeOf(reP.get()), volumeOf(p2.get()), 1e-3));
                    double pv[7]{};
                    CHECK(rad3d_plate_values(reP.get(), pv) == 6);
                    CHECK(near(pv[0], 80, 1e-6) && near(pv[1], 60, 1e-6) && near(pv[2], 6, 1e-6));
                    // Plate session still follows plate wizard staging (stage > 0) and rejects edit_next free path.
                    rad3d_edit ue{}; ue.operation = R3_NEW;
                    CHECK(rad3d_edit_next(reP.get(), rad3d_revision(reP.get()), ue, nullptr, 0) == nullptr);
                }
            }
        }
    }

    {
        CaseScope cs(C_FILES, "multi_solid_and_hidden_visible_export");
        Session seed = own(rad3d_session_create());
        // Two disjoint contours in one sketch -> one Body holding two solids.
        const std::string twoRects =
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[10,0]},{\"end\":[10,10]},{\"end\":[0,10]},{\"end\":[0,0]}]},"
            "{\"start\":[20,0],\"radius\":0,\"chain\":[{\"end\":[40,0]},{\"end\":[40,10]},{\"end\":[20,10]},{\"end\":[20,0]}]}]";
        Session two = putNew(seed.get(), "双区域", planeStr(0, 0, 0), twoRects, "[]");
        CHECK(two != nullptr);
        if (!two) return;
        const int sid = firstSketchId(two.get());
        CHECK(sid > 0);
        Session multi = own(rad3d_sketch_form_region(two.get(), rad3d_revision(two.get()), sid,
                                                     0, 0, 5.0, 0, 0, -1));
        CHECK_MSG(multi != nullptr, "two-region form creates a multi-solid body: " + lastError());
        if (!multi) return;
        CHECK(rad3d_body_count(multi.get()) == 1);
        CHECK(near(volumeOf(multi.get()), 1500.0, 0.01)); // 10*10*5 + 20*10*5

        // Before IPAD-007 this legal single-body/multi-solid STEP export was
        // rejected after overwriting the destination ("STEP 实体数不一致").
        const std::string msStep = td.str("multi-solid.step");
        CHECK_MSG(rad3d_export(multi.get(), msStep.c_str(), 1) == 0,
                  "single body with two solids exports STEP: " + lastError());
        CHECK(std::filesystem::exists(msStep) && std::filesystem::file_size(msStep) > 0);
        Session readStep = own(rad3d_import_step(seed.get(), 0, msStep.c_str()));
        CHECK_MSG(readStep != nullptr, "multi-solid STEP re-imports independently: " + lastError());
        if (readStep) {
            CHECK(rad3d_body_count(readStep.get()) == 2);
            CHECK(near(volumeOf(readStep.get()), 1500.0, 0.1));
            double size[3]{};
            CHECK(bboxSizeOf(readStep.get(), size) && near(size[0], 40.0, 0.05) &&
                  near(size[1], 10.0, 0.05) && near(size[2], 5.0, 0.05));
        }
        // The same multi-solid body's STL must stay closed and keep both solids.
        const std::string msStl = td.str("multi-solid.stl");
        CHECK_MSG(rad3d_export(multi.get(), msStl.c_str(), 2) == 0,
                  "multi-solid STL export succeeds: " + lastError());
        Session readStl = own(rad3d_import_stl(seed.get(), 0, msStl.c_str()));
        CHECK_MSG(readStl != nullptr, "multi-solid STL re-imports: " + lastError());
        if (readStl) {
            CHECK(rad3d_body_count(readStl.get()) == 1);
            CHECK(near(volumeOf(readStl.get()), 1500.0, 1.0));
            double size[3]{};
            CHECK(bboxSizeOf(readStl.get(), size) && near(size[0], 40.0, 0.1) &&
                  near(size[1], 10.0, 0.1) && near(size[2], 5.0, 0.1));
        }

        // Hidden original: only the visible target is exported and validated.
        Session origin = makeBox(seed.get(), 0, 0, 20, 20, 20); // body 1, 8000 mm^3
        CHECK(origin != nullptr);
        Session withTarget = origin ? makeBox(origin.get(), 50, 0, 10, 10, 10) : Session{}; // body 2, 1000 mm^3
        CHECK(withTarget != nullptr);
        if (!withTarget) return;
        rad3d_edit hide{};
        hide.operation = R3_HIDE;
        hide.body = 1;
        Session onlyTarget = own(rad3d_edit_next(withTarget.get(), rad3d_revision(withTarget.get()), hide, nullptr, 0));
        CHECK(onlyTarget != nullptr && rad3d_body_count(onlyTarget.get()) == 2);
        if (!onlyTarget) return;
        bool hiddenFound = false;
        CHECK(!bodyVisible(onlyTarget.get(), 1, hiddenFound) && hiddenFound);
        const std::string hiddenStep = td.str("hidden-original.step");
        CHECK_MSG(rad3d_export(onlyTarget.get(), hiddenStep.c_str(), 1) == 0,
                  "hidden original + visible target exports STEP with validation: " + lastError());
        Session hiddenBack = own(rad3d_import_step(seed.get(), 0, hiddenStep.c_str()));
        CHECK_MSG(hiddenBack != nullptr, "hidden-original STEP re-imports: " + lastError());
        if (hiddenBack) {
            CHECK(rad3d_body_count(hiddenBack.get()) == 1);
            CHECK(near(volumeOf(hiddenBack.get()), 1000.0, 0.1));
            double size[3]{};
            CHECK(bboxSizeOf(hiddenBack.get(), size) && near(size[0], 10.0, 0.05) &&
                  near(size[1], 10.0, 0.05) && near(size[2], 10.0, 0.05));
        }
        const std::string hiddenStl = td.str("hidden-original.stl");
        CHECK_MSG(rad3d_export(onlyTarget.get(), hiddenStl.c_str(), 2) == 0,
                  "hidden original + visible target exports STL with validation: " + lastError());
        Session hiddenStlBack = own(rad3d_import_stl(seed.get(), 0, hiddenStl.c_str()));
        CHECK_MSG(hiddenStlBack != nullptr, "hidden-original STL re-imports: " + lastError());
        if (hiddenStlBack) {
            CHECK(rad3d_body_count(hiddenStlBack.get()) == 1);
            CHECK(near(volumeOf(hiddenStlBack.get()), 1000.0, 1.0));
        }
    }

    {
        CaseScope cs(C_FILES, "export_failure_leaves_existing_target_untouched");
        Session seed = own(rad3d_session_create());
        Session box = makeBox(seed.get(), 0, 0, 10, 10, 10);
        CHECK(box != nullptr);
        if (!box) return;
        const std::string existingStep = td.str("existing-target.step");
        const std::string sentinel = "EXISTING-STEP-TARGET-SENTINEL-BYTES";
        writeBytes(existingStep, sentinel);

        // Rejections must happen before any destination byte is touched.
        CHECK(rad3d_export(box.get(), existingStep.c_str(), 2) != 0 && !lastError().empty());
        CHECK_MSG(readBytes(existingStep) == sentinel, "format/extension mismatch leaves old target untouched");
        CHECK(rad3d_export(box.get(), existingStep.c_str(), 99) != 0 && !lastError().empty());
        CHECK_MSG(readBytes(existingStep) == sentinel, "unsupported format leaves old target untouched");

        // Mesh-only STEP rejection: the staged-readback path must never replace
        // an existing .step target when the visible set is not exact geometry.
        const std::string srcStl = td.str("mesh-source.stl");
        CHECK(rad3d_export(box.get(), srcStl.c_str(), 2) == 0);
        Session mesh = own(rad3d_import_stl(seed.get(), 0, srcStl.c_str()));
        CHECK(mesh != nullptr);
        if (mesh) {
            const int meshRc = rad3d_export(mesh.get(), existingStep.c_str(), 1);
            CHECK_MSG(meshRc != 0 && !lastError().empty(), "mesh-only STEP export is rejected");
            CHECK_MSG(readBytes(existingStep) == sentinel, "mesh-only STEP rejection leaves old target byte-identical");
        }

        // Failed export leaves no staging files behind beside the target.
        int leftovers = 0;
        std::error_code ec;
        if (std::filesystem::is_directory(td.path, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(td.path, ec)) {
                const std::string name = entry.path().filename().string();
                if (name.rfind("rad3d-export-", 0) == 0 || name.rfind("rad3d-tmp-", 0) == 0) ++leftovers;
            }
        }
        CHECK_MSG(leftovers == 0, "no export staging files remain after failures");

        // Success replaces the old target and still leaves no staging file.
        CHECK_MSG(rad3d_export(box.get(), existingStep.c_str(), 1) == 0,
                  "successful STEP export overwrites an existing target: " + lastError());
        CHECK(readBytes(existingStep) != sentinel);
        leftovers = 0;
        for (const auto& entry : std::filesystem::directory_iterator(td.path, ec)) {
            const std::string name = entry.path().filename().string();
            if (name.rfind("rad3d-export-", 0) == 0 || name.rfind("rad3d-tmp-", 0) == 0) ++leftovers;
        }
        CHECK_MSG(leftovers == 0, "successful export leaves no staging files behind");
    }

    {
        CaseScope cs(C_FILES, "plate_template_save_symmetry");
        Session p0 = own(rad3d_session_create());
        Session blank = own(rad3d_plate_next(p0.get(), rad3d_revision(p0.get()), RAD3D_BLANK, 80, 60, 6));
        CHECK(blank != nullptr);
        if (!blank) return;
        // A still-pure stage-1 template keeps its 3-value recipe.
        const std::string t3 = td.str("plate-blank-3.rad3d");
        CHECK(rad3d_save_project(blank.get(), t3.c_str(), 1, rad3d_revision(blank.get())) == 0);
        Session r3 = own(rad3d_open_project(t3.c_str()));
        CHECK_MSG(r3 != nullptr, "pure stage-1 plate template reopens via template branch: " + lastError());
        if (r3) {
            CHECK(rad3d_plate_stage(r3.get()) == 1);
            double pv[7]{};
            CHECK(rad3d_plate_values(r3.get(), pv) == 3);
            CHECK(near(pv[0], 80, 1e-6) && near(pv[1], 60, 1e-6) && near(pv[2], 6, 1e-6));
        }
        // BLANK then put a sketch: no longer a pure template, so save must fall
        // back to a general project and reopen instead of rejecting itself.
        Session withSketch = putNew(blank.get(), "板面草图", planeStr(0, 0, 0, 0, 0, 1),
                                    rectProfiles(20, 15), "[]");
        CHECK_MSG(withSketch != nullptr, "put sketch on a BLANK plate session: " + lastError());
        if (!withSketch) return;
        const std::string tSketch = td.str("plate-with-sketch.rad3d");
        CHECK(rad3d_save_project(withSketch.get(), tSketch.c_str(), 1, rad3d_revision(withSketch.get())) == 0);
        Session reSketch = own(rad3d_open_project(tSketch.c_str()));
        CHECK_MSG(reSketch != nullptr, "plate session with a sketch reopens as a general project: " + lastError());
        if (reSketch) {
            CHECK(rad3d_body_count(reSketch.get()) == 1);
            CHECK(rad3d_plate_stage(reSketch.get()) == 0);
            double pv[7]{};
            CHECK(rad3d_plate_values(reSketch.get(), pv) == 0);
            CHECK(sketchJson(reSketch.get()) == sketchJson(withSketch.get()));
        }
        // Forming a second body on top of the plate session also saves and
        // reopens as a general project preserving both bodies + history.
        const int sketchId = firstSketchId(withSketch.get());
        CHECK(sketchId > 0);
        Session twoBodies = own(rad3d_sketch_form_region(withSketch.get(), rad3d_revision(withSketch.get()),
                                                          sketchId, 0, 0, 4.0, 0, 0, -1));
        CHECK_MSG(twoBodies != nullptr, "forming a second body on a plate session: " + lastError());
        if (!twoBodies) return;
        CHECK(rad3d_body_count(twoBodies.get()) == 2);
        CHECK(near(volumeOf(twoBodies.get()), 80.0 * 60.0 * 6.0 + 20.0 * 15.0 * 4.0, 0.01));
        const std::string tTwo = td.str("plate-with-second-body.rad3d");
        CHECK(rad3d_save_project(twoBodies.get(), tTwo.c_str(), 1, rad3d_revision(twoBodies.get())) == 0);
        Session reTwo = own(rad3d_open_project(tTwo.c_str()));
        CHECK_MSG(reTwo != nullptr, "plate session with a second body reopens as a general project: " + lastError());
        if (reTwo) {
            CHECK(rad3d_body_count(reTwo.get()) == 2);
            CHECK(near(volumeOf(reTwo.get()), volumeOf(twoBodies.get()), 0.01));
            CHECK(rad3d_plate_stage(reTwo.get()) == 0);
            CHECK(historySteps(reTwo.get()) == 0 && rad3d_can_undo(reTwo.get()) == 0);
        }
    }

    {
        CaseScope cs(C_FILES, "save_rejects_pending_rebuild_and_recovers");
        Session seed = own(rad3d_session_create());
        Session ext = makeBox(seed.get(), 0, 0, 40, 30, 10);
        CHECK(ext != nullptr);
        if (!ext) return;
        const int sid = firstSketchId(ext.get());
        CHECK(sid > 0);
        const std::string target = td.str("pending-rebuild.rad3d");
        CHECK(rad3d_save_project(ext.get(), target.c_str(), 1, rad3d_revision(ext.get())) == 0);
        const std::string savedBytes = readBytes(target);
        CHECK(!savedBytes.empty());
        const uint64_t diskRevision = rad3d_revision(ext.get());

        // put replaces the referenced sketch (40x30 -> 60x30) but leaves the old
        // 40x30 body and sets needsRebuild until action:"rebuild".
        const std::string changedSketch =
            "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
            ",\"name\":\"矩形\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
            ",\"profiles\":[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[60,0]},{\"end\":[60,30]},{\"end\":[0,30]},{\"end\":[0,0]}]}],"
            "\"constraints\":[]}";
        Session pending = own(rad3d_sketch_next(ext.get(), rad3d_revision(ext.get()), changedSketch.c_str()));
        CHECK_MSG(pending != nullptr, "put modifies a referenced sketch: " + lastError());
        if (!pending) return;
        CHECK(near(volumeOf(pending.get()), 12000.0, 0.01)); // body still stale
        // Pass the on-disk revision so only the pending-rebuild guard can
        // reject this update; the old target must stay byte-identical.
        const int rc = rad3d_save_project(pending.get(), target.c_str(), 0, diskRevision);
        const std::string err = lastError();
        CHECK_MSG(rc != 0, "save rejects a pending-rebuild project");
        CHECK_MSG(err.find("重建") != std::string::npos || err.find("rebuild") != std::string::npos,
                  "pending-rebuild error explains rebuild: " + err);
        CHECK_MSG(readBytes(target) == savedBytes, "pending-rebuild save leaves old target byte-identical");
        Session stillOld = own(rad3d_open_project(target.c_str()));
        CHECK_MSG(stillOld != nullptr, "old target still opens after rejected save: " + lastError());
        if (stillOld) CHECK(near(volumeOf(stillOld.get()), 12000.0, 0.01));
        // create=1 to a new path also fails and creates no file.
        const std::string never = td.str("pending-rebuild-new.rad3d");
        CHECK(rad3d_save_project(pending.get(), never.c_str(), 1, 0) != 0 && !lastError().empty());
        CHECK(!std::filesystem::exists(never));

        // Explicit rebuild replays the modified sketch; save then succeeds.
        Session rebuilt = own(rad3d_sketch_next(pending.get(), rad3d_revision(pending.get()),
                                                ("{\"action\":\"rebuild\",\"id\":" + std::to_string(sid) + "}").c_str()));
        CHECK_MSG(rebuilt != nullptr, "explicit rebuild after sketch put succeeds: " + lastError());
        if (!rebuilt) return;
        CHECK(near(volumeOf(rebuilt.get()), 18000.0, 0.01));
        CHECK(rad3d_save_project(rebuilt.get(), target.c_str(), 0, diskRevision) == 0);
        Session reopened = own(rad3d_open_project(target.c_str()));
        CHECK_MSG(reopened != nullptr, "rebuilt project reopens: " + lastError());
        if (reopened) {
            CHECK(near(volumeOf(reopened.get()), 18000.0, 0.01));
            CHECK(firstFeatureId(reopened.get(), R3_NEW) > 0);
        }
    }

    {
        CaseScope cs(C_FILES, "pending_rebuild_blocks_exports_until_rebuilt");
        Session seed2 = own(rad3d_session_create());
        Session box = makeBox(seed2.get(), 0, 0, 40, 30, 10); // 40 x 30 x 10 = 12000 mm^3
        CHECK(box != nullptr);
        if (!box) return;
        const int sid = firstSketchId(box.get());
        CHECK(sid > 0);
        if (sid <= 0) return;
        const auto dir = td.path / "pending-export";
        std::error_code mkdirEc;
        std::filesystem::create_directories(dir, mkdirEc);
        CHECK_MSG(!mkdirEc && std::filesystem::is_directory(dir), "pending-export fixture directory created");
        const std::string stepTarget = (dir / "target.step").string();
        const std::string stlTarget = (dir / "target.stl").string();

        // Committed control: both formats export and read back at 12000 mm^3.
        CHECK_MSG(rad3d_export(box.get(), stepTarget.c_str(), 1) == 0,
                  "committed STEP export succeeds: " + lastError());
        CHECK_MSG(rad3d_export(box.get(), stlTarget.c_str(), 2) == 0,
                  "committed STL export succeeds: " + lastError());
        const std::string committedStepBytes = readBytes(stepTarget);
        const std::string committedStlBytes = readBytes(stlTarget);
        CHECK(!committedStepBytes.empty() && !committedStlBytes.empty());
        Session committedStepRead = own(rad3d_import_step(seed2.get(), rad3d_revision(seed2.get()), stepTarget.c_str()));
        Session committedStlRead = own(rad3d_import_stl(seed2.get(), rad3d_revision(seed2.get()), stlTarget.c_str()));
        CHECK_MSG(committedStepRead != nullptr && near(volumeOf(committedStepRead.get()), 12000.0, 0.01),
                  "committed STEP readback is 12000 mm^3");
        CHECK_MSG(committedStlRead != nullptr && near(volumeOf(committedStlRead.get()), 12000.0, 1.0),
                  "committed STL readback is 12000 mm^3");

        // Stage the referenced sketch edit through action:"put": the 60x30 sketch
        // is stored, but the old 40x30 body remains until action:"rebuild".
        const std::string changedSketch =
            "{\"action\":\"put\",\"id\":" + std::to_string(sid) +
            ",\"name\":\"矩形\",\"visible\":true,\"plane\":" + planeStr(0, 0, 0) +
            ",\"profiles\":[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[60,0]},{\"end\":[60,30]},{\"end\":[0,30]},{\"end\":[0,0]}]}],"
            "\"constraints\":[]}";
        Session pending = own(rad3d_sketch_next(box.get(), rad3d_revision(box.get()), changedSketch.c_str()));
        CHECK_MSG(pending != nullptr, "put stages referenced sketch edit: " + lastError());
        if (!pending) return;
        CHECK_MSG(near(volumeOf(pending.get()), 12000.0, 0.01),
                  "pending-rebuild session still holds the committed 40x30 body");

        // Existing targets: STEP and STL must both refuse before any write.
        for (int format : {1, 2}) {
            const bool isStep = format == 1;
            const std::string& target = isStep ? stepTarget : stlTarget;
            const std::string& bytes = isStep ? committedStepBytes : committedStlBytes;
            const std::string label = isStep ? "STEP" : "STL";
            const SessionState before = stateOf(pending.get());
            const int rc = rad3d_export(pending.get(), target.c_str(), format);
            const std::string err = lastError();
            CHECK_MSG(rc != 0, "pending-rebuild " + label + " export is refused");
            CHECK_MSG(err.find("重建") != std::string::npos || err.find("rebuild") != std::string::npos,
                      "pending-rebuild " + label + " error names the rebuild requirement: " + err);
            CHECK_MSG(readBytes(target) == bytes,
                      "pending-rebuild " + label + " refusal leaves the existing target byte-identical");
            checkStateUnchanged(pending.get(), before, ("pending-rebuild " + label + " refusal").c_str());
        }

        // Fresh targets: refusal must not create either file.
        const std::string newStep = (dir / "fresh.step").string();
        const std::string newStl = (dir / "fresh.stl").string();
        for (int format : {1, 2}) {
            const bool isStep = format == 1;
            const std::string& target = isStep ? newStep : newStl;
            const std::string label = isStep ? "STEP" : "STL";
            const SessionState before = stateOf(pending.get());
            const int rc = rad3d_export(pending.get(), target.c_str(), format);
            CHECK_MSG(rc != 0, "pending-rebuild " + label + " export to a fresh path is refused");
            CHECK(!lastError().empty());
            CHECK_MSG(!std::filesystem::exists(target),
                      "pending-rebuild " + label + " refusal creates no fresh target");
            checkStateUnchanged(pending.get(), before, ("pending-rebuild fresh " + label + " refusal").c_str());
        }
        {
            int staging = 0;
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                const std::string name = entry.path().filename().string();
                if (name.rfind("rad3d-export-", 0) == 0 || name.rfind("rad3d-tmp-", 0) == 0) ++staging;
            }
            CHECK_MSG(staging == 0, "refused pending-rebuild exports leave no staging files");
        }

        // Explicit rebuild applies the edited 60x30 sketch (18000 mm^3) in one
        // undo step; the pending source session is not mutated.
        const int pendingSteps = historySteps(pending.get());
        Session rebuilt = own(rad3d_sketch_next(pending.get(), rad3d_revision(pending.get()),
                                                ("{\"action\":\"rebuild\",\"id\":" + std::to_string(sid) + "}").c_str()));
        CHECK_MSG(rebuilt != nullptr, "explicit rebuild after pending sketch edit succeeds: " + lastError());
        if (!rebuilt) return;
        CHECK_MSG(near(volumeOf(rebuilt.get()), 18000.0, 0.01),
                  "rebuild applies the edited 60x30 sketch as 18000 mm^3");
        CHECK_MSG(historySteps(rebuilt.get()) == pendingSteps + 1,
                  "successful rebuild records exactly one additional history step");
        CHECK_MSG(near(volumeOf(pending.get()), 12000.0, 0.01),
                  "rebuild candidate leaves the pending source session unchanged");

        // Rebuilt control: overwrite old targets and export to fresh targets;
        // both read back with the new 18000 mm^3 geometry.
        CHECK_MSG(rad3d_export(rebuilt.get(), stepTarget.c_str(), 1) == 0,
                  "rebuilt STEP export overwrites the old target: " + lastError());
        CHECK_MSG(rad3d_export(rebuilt.get(), stlTarget.c_str(), 2) == 0,
                  "rebuilt STL export overwrites the old target: " + lastError());
        CHECK(readBytes(stepTarget) != committedStepBytes);
        CHECK(readBytes(stlTarget) != committedStlBytes);
        Session rebuiltStepRead = own(rad3d_import_step(seed2.get(), rad3d_revision(seed2.get()), stepTarget.c_str()));
        Session rebuiltStlRead = own(rad3d_import_stl(seed2.get(), rad3d_revision(seed2.get()), stlTarget.c_str()));
        CHECK_MSG(rebuiltStepRead != nullptr && near(volumeOf(rebuiltStepRead.get()), 18000.0, 0.01),
                  "rebuilt STEP readback is 18000 mm^3");
        CHECK_MSG(rebuiltStlRead != nullptr && near(volumeOf(rebuiltStlRead.get()), 18000.0, 1.0),
                  "rebuilt STL readback is 18000 mm^3");
        CHECK_MSG(rad3d_export(rebuilt.get(), newStep.c_str(), 1) == 0,
                  "rebuilt STEP export to fresh path succeeds: " + lastError());
        CHECK_MSG(rad3d_export(rebuilt.get(), newStl.c_str(), 2) == 0,
                  "rebuilt STL export to fresh path succeeds: " + lastError());
        CHECK(std::filesystem::exists(newStep) && std::filesystem::exists(newStl));
        int staging = 0;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            const std::string name = entry.path().filename().string();
            if (name.rfind("rad3d-export-", 0) == 0 || name.rfind("rad3d-tmp-", 0) == 0) ++staging;
        }
        CHECK_MSG(staging == 0, "successful rebuilt exports leave no staging files");
    }
}

// ===========================================================================
// 5. Category loft_sweep
// ===========================================================================
void runLoftSweep() {
    TempDir td;
    Session empty = own(rad3d_session_create());

    {
        CaseScope cs(C_LOFT_SWEEP, "loft_next_direct_s_f_u_r");
        int idA = -1;
        Session sa = putNew(empty.get(), "SecA", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":5,\"chain\":[]}]", "[]", &idA);
        CHECK(sa != nullptr && idA > 0);
        if (!sa) return;
        Session sab = putNew(sa.get(), "SecB", planeStr(0, 0, 10),
            "[{\"start\":[0,0],\"radius\":5,\"chain\":[]}]", "[]");
        CHECK(sab != nullptr);
        if (!sab) return;
        int idB = -1;
        for (int id : sketchIds(sab.get())) if (id != idA) idB = id;
        CHECK(idB > 0);

        const double expectedCyl = 250.0 * kPi;
        const SessionState beforeSab = stateOf(sab.get());
        Session loft = own(rad3d_loft_next(sab.get(), rad3d_revision(sab.get()), idA, 0, idB, 0));
        CHECK_MSG(loft != nullptr, "rad3d_loft_next cylinder candidate: " + lastError());
        if (!loft) return;
        CHECK(rad3d_body_count(loft.get()) == 1);
        CHECK_MSG(near(volumeOf(loft.get()), expectedCyl, expectedCyl * 0.001), "loft cylinder volume within 0.1% of 250*pi");
        checkStateUnchanged(sab.get(), beforeSab, "loft_next source unchanged");
        CHECK(firstFeatureId(loft.get(), R3_LOFT) > 0);

        // U/R via R3_UNDO / R3_REDO candidates.
        Session u = editUndoRedo(loft.get(), R3_UNDO);
        CHECK(u != nullptr && rad3d_body_count(u.get()) == 0 && volumeOf(u.get()) < 1e-6);
        if (u) {
            Session rr = editUndoRedo(u.get(), R3_REDO);
            CHECK(rr != nullptr && rad3d_body_count(rr.get()) == 1 && near(volumeOf(rr.get()), expectedCyl, expectedCyl * 0.001));
        }
        // U/R via in-place rad3d_undo / rad3d_redo on candidate session.
        CHECK(rad3d_undo(loft.get()) == 0 && rad3d_body_count(loft.get()) == 0);
        CHECK(rad3d_redo(loft.get()) == 0 && rad3d_body_count(loft.get()) == 1 &&
              near(volumeOf(loft.get()), expectedCyl, expectedCyl * 0.001));

        // Save + reopen loft project (with parametric Loft feature history).
        const std::string lp = td.str("loft-project.rad3d");
        CHECK(rad3d_save_project(loft.get(), lp.c_str(), 1, rad3d_revision(loft.get())) == 0);
        Session reL = own(rad3d_open_project(lp.c_str()));
        CHECK_MSG(reL != nullptr, "loft project reopens: " + lastError());
        if (reL) {
            CHECK(rad3d_body_count(reL.get()) == 1 && near(volumeOf(reL.get()), expectedCyl, expectedCyl * 0.001));
            CHECK(firstFeatureId(reL.get(), R3_LOFT) > 0);
        }

        // Two different radii -> frustum volume check (pi*h/3*(r1^2+r1*r2+r2^2) = pi*10/3*76).
        Session fa = putNew(empty.get(), "FrustumA", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":4,\"chain\":[]}]", "[]");
        int faId = fa ? firstSketchId(fa.get()) : -1;
        Session fb = fa ? putNew(fa.get(), "FrustumB", planeStr(0, 0, 10),
            "[{\"start\":[0,0],\"radius\":6,\"chain\":[]}]", "[]") : Session{};
        int fbId = -1;
        if (fb) for (int id : sketchIds(fb.get())) if (id != faId) fbId = id;
        if (fb && faId > 0 && fbId > 0) {
            Session fl = own(rad3d_loft_next(fb.get(), rad3d_revision(fb.get()), faId, 0, fbId, 0));
            CHECK(fl != nullptr);
            if (fl) {
                const double frustumVol = (10.0 * kPi / 3.0) * (16.0 + 24.0 + 36.0);
                CHECK(near(volumeOf(fl.get()), frustumVol, frustumVol * 0.01));
            }
        } else CHECK(false);

        // Loft F cases: all return nullptr + non-empty error, source unchanged.
        auto expectLoftFail = [&](const rad3d_session* src, int sA, int pA, int sB, int pB, uint64_t rev,
                                  const char* label) {
            const SessionState bSt = stateOf(src);
            Session r = own(rad3d_loft_next(src, rev, sA, pA, sB, pB));
            CHECK_MSG(r == nullptr, std::string("loft rejected: ") + label);
            CHECK_MSG(!lastError().empty(), std::string("loft error non-empty: ") + label);
            checkStateUnchanged(src, bSt, label);
        };
        expectLoftFail(sab.get(), idA, 99, idB, 0, rad3d_revision(sab.get()), "profileA=99 out of range");
        expectLoftFail(sab.get(), 999, 0, idB, 0, rad3d_revision(sab.get()), "sketchA=999 missing");
        expectLoftFail(sab.get(), idA, 0, idA, 0, rad3d_revision(sab.get()), "same sketch coplanar degenerate loft sections");
        expectLoftFail(sab.get(), idA, 0, idB, 0, rad3d_revision(sab.get()) + 1, "stale/wrong revision loft");

        // Incompatible sections (circle vs rectangle) rejected.
        Session sRect = putNew(sab.get(), "RectSec", planeStr(0, 0, 10), rectProfiles(8, 8), "[]");
        CHECK(sRect != nullptr);
        if (sRect) {
            int rectId = -1;
            for (int id : sketchIds(sRect.get())) if (id != idA && id != idB) rectId = id;
            CHECK(rectId > 0);
            if (rectId > 0)
                expectLoftFail(sRect.get(), idA, 0, rectId, 0, rad3d_revision(sRect.get()), "circle vs rect incompatible loft");
        }
    }

    {
        CaseScope cs(C_LOFT_SWEEP, "sweep_next_direct_s_f_u_r");
        Session secS = putNew(empty.get(), "SweepSec", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":2,\"chain\":[]}]", "[]");
        CHECK(secS != nullptr);
        if (!secS) return;
        const int secId = firstSketchId(secS.get());
        // XZ vertical path plane: normal (0,-1,0), right (1,0,0) -> local +v maps to world +Z.
        Session sp = putNew(secS.get(), "SweepPath", planeStr(0, 0, 0, 0, -1, 0, 1, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[0,30]}]}]", "[]");
        CHECK(sp != nullptr);
        if (!sp) return;
        int pathId = -1;
        for (int id : sketchIds(sp.get())) if (id != secId) pathId = id;
        CHECK(pathId > 0);

        const double sweepVol = 120.0 * kPi;
        const SessionState beforeSp = stateOf(sp.get());
        Session sw = own(rad3d_sweep_next(sp.get(), rad3d_revision(sp.get()), secId, 0, pathId, 0));
        CHECK_MSG(sw != nullptr, "rad3d_sweep_next straight path candidate: " + lastError());
        if (!sw) return;
        CHECK(rad3d_body_count(sw.get()) == 1);
        CHECK_MSG(near(volumeOf(sw.get()), sweepVol, sweepVol * 0.01), "sweep volume within 1% of 120*pi");
        checkStateUnchanged(sp.get(), beforeSp, "sweep_next source unchanged");
        CHECK(firstFeatureId(sw.get(), R3_SWEEP) > 0);

        // U/R via candidates and via in-place undo/redo.
        Session u = editUndoRedo(sw.get(), R3_UNDO);
        CHECK(u != nullptr && rad3d_body_count(u.get()) == 0 && volumeOf(u.get()) < 1e-6);
        if (u) {
            Session rr = editUndoRedo(u.get(), R3_REDO);
            CHECK(rr != nullptr && rad3d_body_count(rr.get()) == 1 && near(volumeOf(rr.get()), sweepVol, sweepVol * 0.01));
        }
        CHECK(rad3d_undo(sw.get()) == 0 && rad3d_body_count(sw.get()) == 0);
        CHECK(rad3d_redo(sw.get()) == 0 && rad3d_body_count(sw.get()) == 1 &&
              near(volumeOf(sw.get()), sweepVol, sweepVol * 0.01));

        const std::string spPath = td.str("sweep-project.rad3d");
        CHECK(rad3d_save_project(sw.get(), spPath.c_str(), 1, rad3d_revision(sw.get())) == 0);
        Session reS = own(rad3d_open_project(spPath.c_str()));
        CHECK_MSG(reS != nullptr, "sweep project reopens: " + lastError());
        if (reS) {
            CHECK(rad3d_body_count(reS.get()) == 1 && near(volumeOf(reS.get()), sweepVol, sweepVol * 0.01));
            CHECK(firstFeatureId(reS.get(), R3_SWEEP) > 0);
        }

        // Sweep F matrix via C ABI.
        auto expectSweepFail = [&](const rad3d_session* src, int sec, int c, int p, int ch, uint64_t rev,
                                   const char* label) {
            const SessionState bSt = stateOf(src);
            Session r = own(rad3d_sweep_next(src, rev, sec, c, p, ch));
            CHECK_MSG(r == nullptr, std::string("sweep rejected: ") + label);
            CHECK_MSG(!lastError().empty(), std::string("sweep error non-empty: ") + label);
            checkStateUnchanged(src, bSt, label);
        };
        expectSweepFail(sp.get(), secId, 0, pathId, 99, rad3d_revision(sp.get()), "sweep chain index 99 invalid");
        expectSweepFail(sp.get(), 999, 0, pathId, 0, rad3d_revision(sp.get()), "sweep section sketch 999 missing");
        expectSweepFail(sp.get(), secId, 0, 999, 0, rad3d_revision(sp.get()), "sweep path sketch 999 missing");
        expectSweepFail(sp.get(), secId, 0, pathId, 0, rad3d_revision(sp.get()) + 1, "sweep stale revision");

        // Discontinuous path (restart jump) rejected.
        Session spBad = putNew(sp.get(), "BadPath", planeStr(0, 0, 0, 0, -1, 0, 1, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[10,0]},{\"end\":[20,0],\"restart\":[15,0]}]}]", "[]");
        CHECK(spBad != nullptr);
        if (spBad) {
            int badPathId = -1;
            for (int id : sketchIds(spBad.get())) if (id != secId && id != pathId) badPathId = id;
            CHECK(badPathId > 0);
            if (badPathId > 0)
                expectSweepFail(spBad.get(), secId, 0, badPathId, 0, rad3d_revision(spBad.get()), "discontinuous path rejected");
        }

        // Open non-closed section rejected.
        Session openSec = putNew(sp.get(), "OpenSec", planeStr(0, 0, 0),
            "[{\"start\":[0,0],\"radius\":0,\"chain\":[{\"end\":[5,0]}]}]", "[]");
        CHECK(openSec != nullptr);
        if (openSec) {
            int openSecId = -1;
            for (int id : sketchIds(openSec.get())) if (id != secId && id != pathId) openSecId = id;
            if (openSecId > 0)
                expectSweepFail(openSec.get(), openSecId, 0, pathId, 0, rad3d_revision(openSec.get()), "open non-closed sweep section rejected");
        }

        // R3_LOFT and R3_SWEEP through rad3d_edit_next are explicitly rejected with guidance.
        for (int op : {R3_LOFT, R3_SWEEP}) {
            const SessionState bSt = stateOf(sp.get());
            rad3d_edit e{}; e.operation = op;
            Session r = own(rad3d_edit_next(sp.get(), rad3d_revision(sp.get()), e, nullptr, 0));
            CHECK(r == nullptr && !lastError().empty());
            checkStateUnchanged(sp.get(), bSt, "edit_next R3_LOFT/R3_SWEEP explicitly rejected");
        }
    }
}

// ===========================================================================
// 6. Planar face sketch entry across all face types (standard, scaled BSpline,
//    mirrored left-handed, tilted chamfer, and curved-face rejection)
// ===========================================================================
void runPlanarFaceSketchSupport() {
    struct FaceMetric {
        uint32_t body, element;
        double pos[3], normal[3];
    };
    auto collectFaces = [](const rad3d_session* s) {
        std::vector<FaceMetric> out;
        auto cb = [](void* ctx, int kind, rad3d_ref ref, const rad3d_metric* m) {
            if (kind != RAD3D_FACE) return;
            auto& v = *static_cast<std::vector<FaceMetric>*>(ctx);
            FaceMetric fm{ref.body, ref.element,
                          {m->position[0], m->position[1], m->position[2]},
                          {m->normal[0], m->normal[1], m->normal[2]}};
            v.push_back(fm);
        };
        CHECK(rad3d_metrics(s, cb, &out) == 0);
        return out;
    };
    auto makeFacePlaneJSON = [](const FaceMetric& f) {
        const double nx = f.normal[0], ny = f.normal[1], nz = f.normal[2];
        const double elev = nx * f.pos[0] + ny * f.pos[1] + nz * f.pos[2];
        const double ox = nx * elev, oy = ny * elev, oz = nz * elev;
        const double rx = std::abs(nx) < 0.99 ? 1.0 : 0.0;
        const double ry = std::abs(nx) < 0.99 ? 0.0 : 1.0;
        const double rz = 0.0;
        double upx = ny * rz - nz * ry;
        double upy = nz * rx - nx * rz;
        double upz = nx * ry - ny * rx;
        const double upLen = std::sqrt(upx * upx + upy * upy + upz * upz);
        upx /= upLen; upy /= upLen; upz /= upLen;
        double ux = upy * nz - upz * ny;
        double uy = upz * nx - upx * nz;
        double uz = upx * ny - upy * nx;
        const double uLen = std::sqrt(ux * ux + uy * uy + uz * uz);
        ux /= uLen; uy /= uLen; uz /= uLen;
        return planeStr(ox, oy, oz, nx, ny, nz, ux, uy, uz);
    };
    auto bindSketchOnFace = [&](const rad3d_session* s, const FaceMetric& f, const char* label) {
        std::ostringstream os;
        os << "{\"action\":\"put\",\"id\":0,\"name\":\"face-" << f.body << "-" << f.element
           << "\",\"visible\":true,\"plane\":" << makeFacePlaneJSON(f)
           << ",\"support\":{\"kind\":\"face\",\"body\":" << f.body
           << ",\"face\":" << f.element
           << "},\"profiles\":" << rectProfiles(10, 6) << ",\"constraints\":[]}";
        Session next = own(rad3d_sketch_next(s, rad3d_revision(s), os.str().c_str()));
        CHECK_MSG(next != nullptr, std::string(label) + ": " + lastError());
        return next;
    };

    // 1. Standard box: all 6 faces have unit normals in rad3d_metrics and accept face sketches.
    {
        CaseScope cs(C_SKETCH, "all_six_box_planar_faces");
        Session empty = own(rad3d_session_create());
        Session box = makeBox(empty.get(), 0, 0, 80, 50, 20);
        CHECK(box != nullptr);
        if (box) {
            const auto faces = collectFaces(box.get());
            CHECK(faces.size() == 6);
            for (const auto& f : faces) {
                const double n2 = f.normal[0]*f.normal[0] + f.normal[1]*f.normal[1] + f.normal[2]*f.normal[2];
                CHECK_MSG(n2 > 0.99, "box face has unit normal");
                bindSketchOnFace(box.get(), f, "box face sketch");
            }
        }
    }

    // 2. Non-uniformly scaled box (BSpline-encoded planar faces): rad3d_metrics and bindSketchSupport accept all 6 faces.
    {
        CaseScope cs(C_SKETCH, "scaled_bspline_planar_faces");
        Session empty = own(rad3d_session_create());
        Session box = makeBox(empty.get(), 0, 0, 40, 30, 15);
        CHECK(box != nullptr);
        if (box) {
            rad3d_edit sc{};
            sc.operation = R3_SCALE;
            sc.body = 1;
            sc.x = 1.5; sc.y = 0.8; sc.z = 2.0;
            Session scaled = own(rad3d_edit_next(box.get(), rad3d_revision(box.get()), sc, nullptr, 0));
            CHECK_MSG(scaled != nullptr, "non-uniform scale succeeded: " + lastError());
            if (scaled) {
                const auto faces = collectFaces(scaled.get());
                CHECK(faces.size() == 6);
                for (const auto& f : faces) {
                    const double n2 = f.normal[0]*f.normal[0] + f.normal[1]*f.normal[1] + f.normal[2]*f.normal[2];
                    CHECK_MSG(n2 > 0.99, "scaled BSpline face has unit normal in rad3d_metrics");
                    bindSketchOnFace(scaled.get(), f, "scaled BSpline face sketch");
                }
            }
        }
    }

    // 3. Mirrored box (!plane.Direct() left-handed planes): rad3d_metrics matches Solid::facePlane outward normal.
    {
        CaseScope cs(C_SKETCH, "mirrored_planar_faces");
        Session empty = own(rad3d_session_create());
        Session box = makeBox(empty.get(), 10, 5, 40, 30, 15);
        CHECK(box != nullptr);
        if (box) {
            rad3d_edit mr{};
            mr.operation = R3_MIRROR;
            mr.body = 1;
            mr.plane = 0; // mirror across XY (z = 0)
            Session mirrored = own(rad3d_edit_next(box.get(), rad3d_revision(box.get()), mr, nullptr, 0));
            CHECK_MSG(mirrored != nullptr, "mirror succeeded: " + lastError());
            if (mirrored) {
                const auto faces = collectFaces(mirrored.get());
                CHECK(faces.size() == 6);
                for (const auto& f : faces) {
                    const double n2 = f.normal[0]*f.normal[0] + f.normal[1]*f.normal[1] + f.normal[2]*f.normal[2];
                    CHECK_MSG(n2 > 0.99, "mirrored face has unit normal");
                    bindSketchOnFace(mirrored.get(), f, "mirrored face sketch");
                }
            }
        }
    }

    // 4. Tilted chamfered face + curved face rejection on mounting plate.
    {
        CaseScope cs(C_SKETCH, "tilted_chamfer_and_curved_face_rejection");
        Session empty = own(rad3d_session_create());
        Session box = makeBox(empty.get(), 0, 0, 60, 40, 20);
        CHECK(box != nullptr);
        if (box) {
            double edgeId = 1.0;
            rad3d_edit ch{};
            ch.operation = R3_CHAMFER;
            ch.body = 1;
            ch.amount = 3.0;
            Session chamfered = own(rad3d_edit_next(box.get(), rad3d_revision(box.get()), ch, &edgeId, 1));
            CHECK_MSG(chamfered != nullptr, "chamfer succeeded: " + lastError());
            if (chamfered) {
                const auto faces = collectFaces(chamfered.get());
                int tiltedCount = 0;
                for (const auto& f : faces) {
                    const double n2 = f.normal[0]*f.normal[0] + f.normal[1]*f.normal[1] + f.normal[2]*f.normal[2];
                    CHECK(n2 > 0.99);
                    const double maxAxis = std::max({std::abs(f.normal[0]), std::abs(f.normal[1]), std::abs(f.normal[2])});
                    if (maxAxis < 0.9) {
                        ++tiltedCount;
                        bindSketchOnFace(chamfered.get(), f, "tilted chamfer face sketch");
                    }
                }
                CHECK_MSG(tiltedCount >= 1, "at least one tilted chamfer planar face found");
            }
        }

        Session plate = own(rad3d_session_create());
        CHECK(rad3d_create_mounting_plate(plate.get()) == 0);
        const auto plateFaces = collectFaces(plate.get());
        int planarCount = 0, curvedCount = 0;
        for (const auto& f : plateFaces) {
            const double n2 = f.normal[0]*f.normal[0] + f.normal[1]*f.normal[1] + f.normal[2]*f.normal[2];
            if (n2 > 0.99) {
                ++planarCount;
            } else {
                ++curvedCount;
                CHECK_MSG(n2 < 1e-6, "curved face reports zero normal");
                // Curved face must still be rejected by bindSketchSupport.
                std::ostringstream os;
                os << "{\"action\":\"put\",\"id\":0,\"name\":\"bad-curved\",\"visible\":true,\"plane\":"
                   << planeStr(0, 0, 0) << ",\"support\":{\"kind\":\"face\",\"body\":" << f.body
                   << ",\"face\":" << f.element << "},\"profiles\":" << rectProfiles(5, 5) << ",\"constraints\":[]}";
                Session bad = own(rad3d_sketch_next(plate.get(), rad3d_revision(plate.get()), os.str().c_str()));
                CHECK_MSG(bad == nullptr && !lastError().empty(), "curved face sketch support rejected");
            }
        }
        CHECK_MSG(planarCount >= 6 && curvedCount >= 5, "mounting plate has both planar and curved faces");
    }
}

} // namespace

int main() {
    const auto start = std::chrono::steady_clock::now();
    try {
        runBoundary();
        runSketchCommands();
        runUndoBoolean();
        runFilesReopen();
        runLoftSweep();
        runPlanarFaceSketchSupport();
    } catch (const std::exception& e) {
        ++g_failures;
        std::fprintf(stderr, "UNEXPECTED EXCEPTION in beta_c_api_test: %s\n", e.what() ? e.what() : "(null what)");
    } catch (...) {
        ++g_failures;
        std::fprintf(stderr, "UNEXPECTED UNKNOWN EXCEPTION in beta_c_api_test\n");
    }
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    for (const auto& c : g_cats)
        std::cout << "CATEGORY " << c.name << " assertions=" << c.assertions
                  << " failures=" << c.failures << " cases=" << c.cases << "\n";
    if (g_printedFailures < g_failures)
        std::fprintf(stderr, "... (%lld total failures, first %d detailed above)\n", g_failures, g_printedFailures);
    if (g_failures > 0) {
        std::cout << "FAIL betaCApi assertions=" << g_assertions << " failures=" << g_failures
                  << " cases=" << g_cases << " elapsedMs=" << elapsedMs << "\n";
        return 1;
    }
    std::cout << "PASS betaCApi assertions=" << g_assertions
              << " cases=" << g_cases << " elapsedMs=" << elapsedMs << "\n";
    return 0;
}
