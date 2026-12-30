// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/regions.hpp>
#include <charconv>
#include <rad3d/c_api.h>
#include "../execution/transaction.hpp"
#include "../sketch/edit_tools.hpp"
#include "../sketch/pattern_json.hpp"
#include <rad3d/document.hpp>
#include <rad3d/constraints.hpp>
#include <rad3d/files.hpp>
#include <rad3d/recovery.hpp>
#include <rad3d/solid.hpp>
#include "../geometry/occt_display.hpp"
#include "../geometry/spline_curve.hpp"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Standard_Failure.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <NCollection_IndexedMap.hxx>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <memory>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <array>
#include <atomic>
#include <random>
#include <sstream>
#include <mutex>
#include <numbers>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct rad3d_session {
    rad3d::Document document;
    int stage = 0;
    double length{}, width{}, height{}, x{}, y{}, holeRadius{}, fillet{};
    mutable std::shared_ptr<const std::vector<rad3d::Document::RepairInput>> inputs{};
    mutable uint64_t attempt=0;
    uint64_t ticket=0;
    mutable uint64_t firstOption=0;
    rad3d_session forkModel() const {
        if (document.isRepairPreview()) throw std::invalid_argument("Unconfirmed repair preview");
        return {document,stage,length,width,height,x,y,holeRadius,fillet};
    }
    std::shared_ptr<rad3d::refs::Repair> repair{};
    rad3d::ModelScope displayScope{};
};
static thread_local std::string error;
static std::string safeWhat(const std::exception& e, const char* fallback) {
    const char* w = e.what();
    return (w && *w) ? std::string(w) : std::string(fallback);
}
static std::string wideToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const auto value = std::filesystem::path(text).u8string();
    return {value.begin(), value.end()};
}
// Divergence-theorem volume for reference/imported mesh bodies (Solid::metrics
// intentionally rejects meshes). Uses absolute per-body volume.
static double meshVolumeMm3(const rad3d::Solid& solid) {
    double v6 = 0;
    for (const auto& tri : solid.meshTriangles(false)) {
        const auto& a = tri[0];
        const auto& b = tri[1];
        const auto& c = tri[2];
        v6 += a.x * (b.y * c.z - b.z * c.y) +
              a.y * (b.z * c.x - b.x * c.z) +
              a.z * (b.x * c.y - b.y * c.x);
    }
    return std::abs(v6) / 6.0;
}
template<class F> static int guard(F&& fn) {
    try { error.clear(); fn(); return 0; }
    catch (const Standard_Failure& f) {
        try {
            const char* w = f.what();
            error = (w && *w) ? (std::string("几何内核异常：") + w)
                              : std::string("几何内核操作失败（OCCT Standard_Failure）");
        } catch (...) { error = "几何内核操作失败"; }
        return 1;
    }
    catch (const std::exception& e) {
        try { error = safeWhat(e, "几何操作失败"); } catch (...) {}
        return 1;
    }
    catch (...) {
        try { error = "未知几何操作错误"; } catch (...) {}
        return 1;
    }
}

extern "C" rad3d_session* rad3d_session_create() {
    try { error.clear(); return new rad3d_session; }
    catch (const std::exception& e) { try { error = safeWhat(e, "无法创建会话"); } catch (...) {} return nullptr; }
    catch (...) { try { error = "无法创建会话"; } catch (...) {} return nullptr; }
}
extern "C" void rad3d_session_destroy(rad3d_session* s) {
    try { delete s; } catch (...) {}
}
extern "C" const char* rad3d_last_error() { return error.c_str(); }
extern "C" uint64_t rad3d_revision(const rad3d_session* s) {
    try { return s ? s->document.revision() : 0; } catch (...) { return 0; }
}
extern "C" int rad3d_body_count(const rad3d_session* s) {
    try { return s ? static_cast<int>(s->document.bodies().size()) : 0; } catch (...) { return 0; }
}
extern "C" int rad3d_volume_mm3(const rad3d_session* s, double* result) {
    return guard([&] {
        if (!s || !result) throw std::invalid_argument("会话或体积输出指针为空");
        double volume = 0;
        for (const auto& body : s->document.bodies())
            volume += body.solid.isMesh() ? meshVolumeMm3(body.solid) : body.solid.metrics().volume_mm3;
        *result = volume;
    });
}
extern "C" int rad3d_history_stats(const rad3d_session* s, int* steps, uint64_t* bytes) {
    return guard([&] {
        if (!s) throw std::invalid_argument("Session is required");
        if (steps) *steps = static_cast<int>(s->document.historySteps());
        if (bytes) *bytes = s->document.historyBytes();
    });
}
extern "C" int rad3d_mesh(const rad3d_session* s, rad3d_mesh_sink sink, void* context) {
    return guard([&] {
        if (!s || !sink) throw std::invalid_argument("Session and mesh callback required");
        std::vector<float> xyz;
        for (const auto& body : s->document.bodies()) {
            if (!body.visible) continue;
            for (const auto& tri : body.solid.meshTriangles(true)) {
                for (auto p : tri) {
                    xyz.push_back(static_cast<float>(p.x));
                    xyz.push_back(static_cast<float>(p.y));
                    xyz.push_back(static_cast<float>(p.z));
                }
            }
        }
        sink(context, xyz.data(), xyz.size()/9);
    });
}
extern "C" int rad3d_metrics(const rad3d_session* s, rad3d_metric_sink sink, void* context) {
    return guard([&] {
        if (!s || !sink) throw std::invalid_argument("Session and measurement callback required");
        for (const auto& body : s->document.bodies()) {
            if (!body.visible || body.solid.isMesh()) continue;
            const auto shape = rad3d::OcctDisplay::shape(body.solid);
            for (auto type : {TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
                TopExp::MapShapes(shape,type,map);
                for (int i=1;i<=map.Extent();++i) {
                    rad3d_metric metric{};
                    GProp_GProps props;
                    int kind;
                    if (type==TopAbs_FACE) {
                        kind=RAD3D_FACE;
                        auto face=TopoDS::Face(map(i));
                        BRepGProp::SurfaceProperties(face,props);
                        metric.size=props.Mass();
                        rad3d::Plane facePlane{};
                        rad3d::Point location{};
                        if (rad3d::OcctDisplay::facePlane(face, facePlane, &location)) {
                            metric.position[0]=location.x;
                            metric.position[1]=location.y;
                            metric.position[2]=location.z;
                            metric.normal[0]=facePlane.normal.x;
                            metric.normal[1]=facePlane.normal.y;
                            metric.normal[2]=facePlane.normal.z;
                        }
                    } else if (type==TopAbs_EDGE) {
                        kind=RAD3D_EDGE;
                        auto edge=TopoDS::Edge(map(i));
                        if (BRep_Tool::Degenerated(edge)) continue;
                        BRepGProp::LinearProperties(edge,props);
                        metric.size=props.Mass();
                        BRepAdaptor_Curve curve(edge);
                        if (curve.GetType()==GeomAbs_Circle && curve.IsClosed())
                            metric.diameter=2*curve.Circle().Radius();
                    } else {
                        kind=RAD3D_VERTEX;
                        BRep_Tool::Pnt(TopoDS::Vertex(map(i))).Coord(
                            metric.position[0],metric.position[1],metric.position[2]);
                    }
                    sink(context,kind,{uint32_t(body.id),uint32_t(i)},&metric);
                }
            }
        }
    });
}
static int buildScene(const rad3d_session* s, rad3d_scene_sink sink,
                      rad3d_shaded_sink shaded, void* context) {
    return guard([&] {
        if (!s || (!sink && !shaded)) throw std::invalid_argument("Session and scene callback required");
        std::vector<float> xyz, endpoints, normals;
        std::vector<rad3d_ref> faces, edges;
        auto append=[](auto& buffer, rad3d::Point p) {
            buffer.insert(buffer.end(), {float(p.x),float(p.y),float(p.z)});
        };
        for (const auto& body : s->document.bodies()) {
            if (!body.visible) continue;
            rad3d::MeshTopology topology;
            for (const auto& tri : body.solid.meshTriangles(true,&topology,shaded!=nullptr))
                for (auto p : tri) append(xyz,p);
            if (shaded) {
                if (body.solid.isMesh()) normals.resize(xyz.size(),0);
                else normals.insert(normals.end(),topology.normals.begin(),topology.normals.end());
            }
            for (int face : topology.faces) faces.push_back({uint32_t(body.id),uint32_t(face)});
            for (auto segment : topology.segments) {
                append(endpoints,segment.a);
                append(endpoints,segment.b);
                edges.push_back({uint32_t(body.id),uint32_t(segment.edge)});
            }
        }
        if (shaded) {
            if (normals.size()!=xyz.size()) throw std::runtime_error("Invalid scene normals");
            shaded(context,xyz.data(),faces.data(),faces.size(),endpoints.data(),edges.data(),edges.size(),normals.data());
        } else sink(context,xyz.data(),faces.data(),faces.size(),endpoints.data(),edges.data(),edges.size());
    });
}
extern "C" int rad3d_scene(const rad3d_session* s, rad3d_scene_sink sink, void* context) {
    return buildScene(s,sink,nullptr,context);
}
extern "C" int rad3d_shaded_scene(const rad3d_session* s, rad3d_shaded_sink sink, void* context) {
    return buildScene(s,nullptr,sink,context);
}
extern "C" int rad3d_create_mounting_plate(rad3d_session* s) {
    if (!s) { error = "会话为空，无法创建安装板"; return 1; }
    return guard([&] {
        if (s->length>0) throw std::invalid_argument("Plate editing in progress");
        s->document.add(L"Mounting plate", rad3d::Solid::mounting_plate());
    });
}
extern "C" int rad3d_undo(rad3d_session* s) {
    if (!s) { error = "会话为空，无法撤销"; return 1; }
    return guard([&] {
        if (!s->document.canUndo()) return;
        s->document.undo();
        if (s->stage > 0) --s->stage;
    });
}
extern "C" int rad3d_redo(rad3d_session* s) {
    if (!s) { error = "会话为空，无法重做"; return 1; }
    return guard([&] {
        if (!s->document.canRedo()) return;
        s->document.redo();
        if (s->length > 0) ++s->stage;
    });
}
extern "C" int rad3d_plate_stage(const rad3d_session* s) {
    try { return s ? s->stage : 0; } catch (...) { return 0; }
}
extern "C" int rad3d_can_redo(const rad3d_session* s) {
    try { return s && s->document.canRedo(); } catch (...) { return 0; }
}

extern "C" rad3d_session* rad3d_plate_next(const rad3d_session* source, uint64_t base,
                                           int action, double a, double b, double c) {
    std::unique_ptr<rad3d_session> next;
    int failed = guard([&] {
        if (!source || source->document.revision()!=base)
            throw std::invalid_argument("工程已更新，请重新确认");
        next = std::make_unique<rad3d_session>(source->forkModel());
        auto& s = *next;
        auto& doc = s.document;
        if (action == RAD3D_UNDO || action == RAD3D_REDO) {
            if (action == RAD3D_UNDO && s.stage > 0 && doc.canUndo()) {
                doc.undo();
                --s.stage;
            } else if (action == RAD3D_REDO && s.length > 0 && doc.canRedo()) {
                doc.redo();
                ++s.stage;
            } else throw std::invalid_argument("没有可恢复的步骤");
            return;
        }
        if (action < RAD3D_BLANK || action > RAD3D_ROUND || action != s.stage+1 ||
            doc.bodies().size() != (s.stage ? 1u : 0u))
            throw std::invalid_argument("请按板坯、切孔、圆角的顺序操作");
        auto valid=[](double v) { return v>=0.001 && v<=100000; };
        if (!valid(a) || (action!=RAD3D_ROUND && (!valid(b) || !valid(c))))
            throw std::invalid_argument("请输入 0.001 至 100000 mm 的有限数值");
        if (action==RAD3D_BLANK) {
            doc.add(L"传感器安装板",rad3d::Solid::box(a,b,c));
            s.length=a; s.width=b; s.height=c;
        } else if (action==RAD3D_BORE) {
            double r=c/2;
            if (std::min({a,b,s.length-a,s.width-b}) <= r+1e-7)
                throw std::invalid_argument("孔必须完全位于板内，请调整孔心或直径");
            doc.cutProfile(doc.bodies().front().id,rad3d::Solid::cylinder(r,s.height+2,{a,b,-1}));
            s.x=a; s.y=b; s.holeRadius=r;
        } else {
            if (2*a >= std::min(s.length,s.width))
                throw std::invalid_argument("圆角半径须小于短边的一半");
            double dx=std::min(s.x,s.length-s.x), dy=std::min(s.y,s.width-s.y);
            if (dx<a && dy<a && std::hypot(a-dx,a-dy)+s.holeRadius>=a-1e-7)
                throw std::invalid_argument("圆角与孔相交，请减小半径");
            const auto& body=doc.bodies().front();
            rad3d::ToolParams tool;
            tool.kind=rad3d::ToolKind::Fillet;
            tool.value=a;
            const int count=body.solid.edgeCount();
            for (int i=1; i<=count; ++i) {
                auto e=body.solid.edgeFingerprint(i);
                auto atEnd=[](double p,double size) { return std::min(std::abs(p),std::abs(p-size))<1e-7; };
                if (e.straight && std::abs(std::abs(e.end.z-e.start.z)-s.height)<1e-7 &&
                    atEnd(e.midpoint.x,s.length) && atEnd(e.midpoint.y,s.width))
                    tool.elements.push_back(i);
            }
            if (tool.elements.size()!=4) throw std::runtime_error("未找到四条外竖边");
            doc.apply(body.id,tool);
            s.fillet=a;
        }
        if (doc.bodies().front().solid.metrics().solid_count!=1)
            throw std::runtime_error("操作未生成单一实体");
        s.stage=action;
    });
    return failed ? nullptr : next.release();
}
extern "C" int rad3d_can_undo(const rad3d_session* s) {
    try { return s && s->document.canUndo(); } catch (...) { return 0; }
}
extern "C" int rad3d_plate_values(const rad3d_session* s, double values[7]) {
    try {
        if (!s || !values || !s->stage) return 0;
        double p[]={s->length,s->width,s->height,s->x,s->y,2*s->holeRadius,s->fillet};
        int n=s->stage==1 ? 3 : (s->stage==2 ? 6 : 7);
        std::copy_n(p,n,values);
        return n;
    } catch (...) { return 0; }
}

namespace {
constexpr rad3d::ToolKind editorTools[] = {
    rad3d::ToolKind::Fillet,rad3d::ToolKind::Chamfer,rad3d::ToolKind::Shell,
    rad3d::ToolKind::Move,rad3d::ToolKind::Copy,rad3d::ToolKind::Rotate,
    rad3d::ToolKind::Mirror,rad3d::ToolKind::Linear};
}

extern "C" int rad3d_extrusion_sketch(const rad3d_session* s,int id) {
    try {
        if (!s || s->document.featureHistory().detached) return 0;
        const auto& f=s->document.feature(id);
        return f.kind==rad3d::FeatureKind::SketchForm && !f.broken && f.form==0 &&
            (f.operation==rad3d::FeatureOp::NewBody || f.operation==rad3d::FeatureOp::Merge)
            ? f.sketchId : 0;
    } catch (...) { return 0; }
}

extern "C" int rad3d_items(const rad3d_session* s, rad3d_item_sink sink, void* context) {
    return guard([&] {
        if (!s || !sink) throw std::invalid_argument("Missing item sink");
        for (auto& b:s->document.bodies()) sink(context,0,b.id,-1,b.visible);
        for (auto& f:s->document.featureHistory().list) {
            int op=f.form ? R3_REVOLVE : int(f.operation);
            double amount=f.extent;
            if (f.kind==rad3d::FeatureKind::ToolApply) {
                op=f.tool.kind==rad3d::ToolKind::PushPull ? R3_PUSH_PULL : -2;
                for (int i=R3_FILLET;i<=R3_ARRAY;++i)
                    if (editorTools[i-R3_FILLET]==f.tool.kind) op=i;
                if (f.tool.kind==rad3d::ToolKind::Circular) op=R3_CIRCULAR;
                if (f.tool.kind==rad3d::ToolKind::Split) op=R3_SPLIT;
                if (f.tool.kind==rad3d::ToolKind::OffsetFaces) op=R3_OFFSET_FACES;
                if (f.tool.kind==rad3d::ToolKind::Scale) op=R3_SCALE;
                if (f.tool.kind==rad3d::ToolKind::Align) op=R3_ALIGN;
                if (op==R3_MIRROR && f.tool.keep) op=R3_MIRROR_COPY;
                if (f.tool.kind==rad3d::ToolKind::RotateEdge) op=R3_ROTATE_EDGE;
                amount=(op==R3_CIRCULAR || op==R3_ROTATE_EDGE) ? f.tool.value*180/std::numbers::pi : f.tool.value;
            }
            if (f.kind==rad3d::FeatureKind::Sweep) { op=R3_SWEEP; amount=0; }
            else if (f.kind==rad3d::FeatureKind::Loft) { op=R3_LOFT; amount=0; }
            sink(context,f.id,f.resultBodyId,op,amount);
            if (f.kind==rad3d::FeatureKind::SketchForm && !s->document.featureHistory().detached) {
                auto& sk=s->document.sketch(f.sketchId);
                if (sk.profiles.size()!=1 || !sk.constraints.empty()) continue;
                auto& p=sk.profiles.front();
                if (p.radius>0) sink(context,f.id,f.resultBodyId,R3_DIAMETER,2*p.radius);
                else if (p.rectangleShape()) {
                    sink(context,f.id,f.resultBodyId,R3_WIDTH,p.dimension(0));
                    sink(context,f.id,f.resultBodyId,R3_HEIGHT,p.dimension(1));
                }
            }
        }
    });
}

extern "C" const char* rad3d_reference_diagnosis_json(const rad3d_session* s) {
    static thread_local std::string buffer;
    if (guard([&] {
        if (!s) throw std::invalid_argument("Missing source");
        const auto scope=s->document.scope();
        const auto generation=s->document.diagnosisGeneration();
        auto inputs=std::make_shared<std::vector<rad3d::Document::RepairInput>>(s->document.repairInputs());
        static std::atomic<uint64_t> options{1};
        const auto first=options.fetch_add(4097);
        auto serial=first;
        rapidjson::StringBuffer out;
        rapidjson::Writer<rapidjson::StringBuffer> w(out);
        auto field=[&](const char* key,const std::string& text) {
            if (text.size()>UINT32_MAX) throw std::length_error("Diagnosis too long");
            w.Key(key); w.String(text.data(),static_cast<rapidjson::SizeType>(text.size()));
        };
        w.StartObject();
        w.Key("version"); w.Int(1);
        w.Key("inputs"); w.StartArray();
        for (const auto& input:*inputs) {
            w.StartObject();
            w.Key("feature"); w.Int(input.feature);
            w.Key("body"); w.Int(input.body);
            w.Key("slot"); w.Uint64(input.slot);
            field("target",input.target); field("reason",input.reason);
            field("recovery",input.recovery); field("detail",input.detail);
            w.Key("blocked"); w.StartArray();
            for (auto id:input.blocked) w.Int(id);
            w.EndArray();
            w.Key("options"); w.StartArray();
            for (const auto& o:input.options) {
                w.StartObject();
                field("exclusion",o.exclusion);
                w.Key("producer"); w.Int(o.producer);
                w.Key("output"); w.Int(o.output);
                w.Key("element"); w.Uint64(o.element);
                w.Key("anchor"); w.StartArray();
                for (double x:{o.anchor.x,o.anchor.y,o.anchor.z})
                    if (!w.Double(x)) throw std::runtime_error("Invalid repair anchor");
                w.EndArray();
                w.Key("selection"); w.StartObject();
                w.Key("version"); w.Int(1);
                field("document",scope.document);
                w.Key("session"); w.Uint64(scope.session);
                w.Key("revision"); w.Uint64(scope.revision);
                w.Key("generation"); w.Uint64(generation);
                w.Key("feature"); w.Int(input.feature);
                w.Key("body"); w.Int(input.body);
                w.Key("slot"); w.Uint64(input.slot);
                w.Key("index"); w.Int(o.index);
                w.Key("option"); w.Uint64(serial++);
                w.Key("rebind"); w.Bool(true);
                w.EndObject(); w.EndObject();
            }
            w.EndArray(); w.EndObject();
        }
        w.EndArray(); w.EndObject();
        buffer.assign(out.GetString(),out.GetSize());
        s->firstOption=first;
        s->inputs=std::move(inputs);
    })) return nullptr;
    return buffer.c_str();
}

extern "C" rad3d_session* rad3d_rebind_preview(const rad3d_session* s,uint64_t revision,const char* json) {
    std::unique_ptr<rad3d_session> result;
    if (guard([&] {
        if (!s || s->document.isRepairPreview()) throw std::invalid_argument("Missing repair source");
        ++s->attempt;
        if (!s->inputs || !json || std::strlen(json)>4096)
            throw std::invalid_argument("Missing diagnosis or invalid selection length");
        rapidjson::Document v;
        v.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag|
                rapidjson::kParseFullPrecisionFlag>(json);
        if (!v.IsObject()) throw std::invalid_argument("Expected selection object");
        std::set<std::string_view> keys;
        for (auto& m:v.GetObject()) {
            std::string_view k(m.name.GetString(),m.name.GetStringLength());
            if (!keys.insert(k).second) throw std::invalid_argument("Duplicate selection field");
        }
        for (auto k:{"version","document","session","revision","generation","feature","body","slot","index","option","rebind"})
            if (!keys.erase(k)) throw std::invalid_argument("Incomplete selection");
        std::optional<double> value;
        if (keys.erase("value")) {
            if (!v["value"].IsNumber() || !std::isfinite(v["value"].GetDouble()))
                throw std::invalid_argument("Invalid repair value");
            value=v["value"].GetDouble();
        }
        const auto scope=s->document.scope();
        auto matches=[&](const char* key,uint64_t n) {return v[key].IsUint64() && v[key].GetUint64()==n;};
        if (!keys.empty() || !matches("version",1) || !v["document"].IsString() ||
            std::string_view(v["document"].GetString(),v["document"].GetStringLength())!=scope.document ||
            revision!=scope.revision || !matches("revision",revision) || !matches("session",scope.session) ||
            !matches("generation",s->document.diagnosisGeneration()) || !v["slot"].IsUint() ||
            v["slot"].GetUint()>=s->inputs->size() || !v["feature"].IsInt() || !v["body"].IsInt() ||
            !v["index"].IsInt() || !v["rebind"].IsBool())
            throw std::invalid_argument("Invalid or stale repair selection");
        const auto slot=v["slot"].GetUint();
        auto expected=s->firstOption;
        for (size_t i=0;i<slot;++i) expected+=s->inputs->at(i).options.size();
        const auto& choices=s->inputs->at(slot).options;
        auto choice=std::ranges::find(choices,v["index"].GetInt(),&rad3d::Document::RepairOption::index);
        if (choice==choices.end() || !matches("option",expected+(choice-choices.begin())))
            throw std::invalid_argument("Wrong option or expired diagnosis");
        result=std::make_unique<rad3d_session>();
        result->repair=s->document.previewRepair(s->inputs->at(slot),v["feature"].GetInt(),
            v["body"].GetInt(),slot,v["index"].GetInt(),value,v["rebind"].GetBool(),result->document);
        result->ticket=s->attempt;
        result->displayScope=result->document.scope();
    })) return nullptr;
    return result.release();
}

extern "C" int rad3d_apply_rebind(rad3d_session* s,rad3d_session* preview) {
    return guard([&] {
        if (!s || !preview || !preview->repair || s->attempt!=preview->ticket ||
            preview->displayScope!=preview->document.scope() || !s->document.adoptRepair(*preview->repair))
            throw std::invalid_argument("Stale or already consumed repair");
        preview->repair.reset();
        s->inputs.reset();
    })==0;
}

thread_local std::string dependencyJsonBuffer;
thread_local std::string affectedFeaturesJsonBuffer;
extern "C" const char* rad3d_dependencies_json(const rad3d_session* s) {
    dependencyJsonBuffer.clear();
    error.clear();
    if (!s) { error="会话为空，无法读取依赖图 JSON"; return nullptr; }
    try {
        const auto graph=s->document.dependencyGraph();
        auto kindName=[](rad3d::DependencyKind kind) {
            switch (kind) {
            case rad3d::DependencyKind::Sketch: return "sketch";
            case rad3d::DependencyKind::Body: return "body";
            case rad3d::DependencyKind::Feature: return "feature";
            }
            return "unknown";
        };
        auto relationName=[](rad3d::DependencyRelation relation) {
            switch (relation) {
            case rad3d::DependencyRelation::UsesSketch: return "uses_sketch";
            case rad3d::DependencyRelation::TargetsBody: return "targets_body";
            case rad3d::DependencyRelation::ProducesBody: return "produces_body";
            }
            return "unknown";
        };
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> w(buffer);
        w.StartObject();
        w.Key("revision"); w.Uint64(graph.revision);
        w.Key("hasFeatureHistory"); w.Bool(graph.hasFeatureHistory);
        w.Key("detached"); w.Bool(graph.detached);
        w.Key("needsRebuild"); w.Bool(graph.needsRebuild);
        w.Key("detachReason"); w.String(graph.detachReason.c_str());
        w.Key("nodes"); w.StartArray();
        for (const auto& node:graph.nodes) {
            w.StartObject();
            w.Key("kind"); w.String(kindName(node.kind));
            w.Key("id"); w.Int(node.id);
            w.Key("featureOrder"); w.Int(node.featureOrder);
            w.Key("producedByFeature"); w.Int(node.producedByFeature);
            w.Key("broken"); w.Bool(node.broken);
            w.Key("error"); w.String(node.error.c_str());
            w.EndObject();
        }
        w.EndArray();
        w.Key("edges"); w.StartArray();
        for (const auto& edge:graph.edges) {
            w.StartObject();
            w.Key("from"); w.String(kindName(edge.from));
            w.Key("fromId"); w.Int(edge.fromId);
            w.Key("to"); w.String(kindName(edge.to));
            w.Key("toId"); w.Int(edge.toId);
            w.Key("relation"); w.String(relationName(edge.relation));
            w.EndObject();
        }
        w.EndArray();
        w.EndObject();
        dependencyJsonBuffer.assign(buffer.GetString(),buffer.GetSize());
        return dependencyJsonBuffer.c_str();
    } catch (const std::exception& e) {
        try { error=std::string("依赖图 JSON 序列化失败：")+safeWhat(e,"未知错误"); } catch (...) {}
        return nullptr;
    } catch (...) {
        error="依赖图 JSON 序列化失败：未知错误";
        return nullptr;
    }
}

extern "C" const char* rad3d_affected_features_json(const rad3d_session* s,int kind,int id) {
    affectedFeaturesJsonBuffer.clear();
    error.clear();
    if (!s) { error="会话为空，无法读取受影响特征"; return nullptr; }
    if (kind<0 || kind>2) {
        error="依赖对象类型无效（0=草图, 1=实体, 2=特征）";
        return nullptr;
    }
    try {
        const auto graph=s->document.dependencyGraph();
        const auto ids=graph.affectedFeatures(static_cast<rad3d::DependencyKind>(kind),id);
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> w(buffer);
        w.StartArray();
        for (int feature:ids) w.Int(feature);
        w.EndArray();
        affectedFeaturesJsonBuffer.assign(buffer.GetString(),buffer.GetSize());
        return affectedFeaturesJsonBuffer.c_str();
    } catch (const std::exception& e) {
        try { error=std::string("受影响特征 JSON 序列化失败：")+safeWhat(e,"未知错误"); } catch (...) {}
        return nullptr;
    } catch (...) {
        error="受影响特征 JSON 序列化失败：未知错误";
        return nullptr;
    }
}

extern "C" rad3d_session* rad3d_edit_next(const rad3d_session* source,uint64_t revision,
                                          rad3d_edit e,const double* data,size_t count) {
    using namespace rad3d;
    std::unique_ptr<rad3d_session> next;
    int failed=guard([&] {
        if (!source || source->document.revision()!=revision || source->length>0)
            throw std::invalid_argument("请使用当前自由建模工程");
        if ((count && !data) || count>16384) throw std::invalid_argument("无效的轮廓");
        auto check=[](double v) {
            if (!std::isfinite(v) || std::abs(v)>100000) throw std::invalid_argument("数值超出范围");
        };
        for (double v:{e.amount,e.x,e.y,e.z}) check(v);
        for (size_t i=0;i<count;++i) check(data[i]);
        next=std::make_unique<rad3d_session>(source->forkModel());
        auto& doc=next->document;
        const int op=e.operation;
        if (op==R3_UNDO || op==R3_REDO) {
            // 与 rad3d_undo/rad3d_redo 空栈 no-op 契约一致：空栈返回未变化候选，
            // 不报错、不提交、不改变 revision 与历史步数。
            if (op==R3_UNDO && doc.canUndo()) doc.undo();
            else if (op==R3_REDO && doc.canRedo()) doc.redo();
        } else if (op>=R3_NEW && op<=R3_REVOLVE) {
            SketchFeatureRequest req;
            req.name=L"实体 "+std::to_wstring(doc.nextBodyId());
            req.sketch.name=L"草图 "+std::to_wstring(doc.nextSketchId());
            req.sketch.plane=e.plane==3 ? doc.get(e.body).solid.facePlane(e.face) : Plane::base(e.plane);
            Profile p;
            if (e.profile==0 && count==4 && data[2]>0 && data[3]>0)
                p=Profile::rectangle({data[0],data[1]},{data[0]+data[2],data[1]+data[3]});
            else if (e.profile==1 && count==3)
                p=Profile::circle({data[0],data[1]},data[2]/2);
            else if (e.profile==2 && count>=6 && count%2==0) {
                p.start={data[0],data[1]};
                for (size_t i=2;i<count;i+=2) p.chain.push_back({{data[i],data[i+1]}});
                p.chain.push_back({p.start});
            } else if (e.profile==3 && count==6) {
                p.start={data[0],data[1]};
                p.chain.push_back({{data[4],data[5]},UV{data[2],data[3]}});
                p.chain.push_back({p.start});
            } else if (e.profile==4 && count>=12 && (count-2)%5==0) {
                p.start={data[0],data[1]};
                for (size_t i=2;i<count;i+=5) {
                    Segment segment{{data[i+3],data[i+4]}};
                    if (data[i]==1) segment.through=UV{data[i+1],data[i+2]};
                    else if (data[i]!=0) throw std::invalid_argument("未知草图线段");
                    p.chain.push_back(segment);
                }
                if (!p.closed()) throw std::invalid_argument("请连接首尾端点");
            } else throw std::invalid_argument("请绘制有效闭合轮廓");
            req.sketch.profiles.push_back(std::move(p));
            req.operation=op==R3_REVOLVE ? FeatureOp::NewBody : FeatureOp(op);
            req.form=op==R3_REVOLVE ? 1 : 0;
            req.targetBodyId=e.body;
            req.extent=op==R3_CUT ? -std::abs(e.amount) : e.amount;
            req.reverse=e.amount<0;
            doc.applySketchFeature(req);
        } else if (op==R3_PUSH_PULL) {
            ToolParams t;
            t.kind=ToolKind::PushPull;
            t.elements={e.face};
            t.vector=doc.get(e.body).solid.facePlane(e.face).normal;
            t.value=e.amount;
            doc.applyToolFeature(e.body,t);
        } else if ((op>=R3_FILLET && op<=R3_ARRAY) || op==R3_CIRCULAR || op==R3_MIRROR_COPY || op==R3_ROTATE_EDGE || (op>=R3_SPLIT && op<=R3_ALIGN)) {
            ToolParams t;
            if (op==R3_SPLIT) t.kind=ToolKind::Split;
            else if (op==R3_OFFSET_FACES) t.kind=ToolKind::OffsetFaces;
            else if (op==R3_SCALE) t.kind=ToolKind::Scale;
            else if (op==R3_ALIGN) t.kind=ToolKind::Align;
            else if (op==R3_CIRCULAR) t.kind=ToolKind::Circular;
            else if (op==R3_ROTATE_EDGE) t.kind=ToolKind::RotateEdge;
            else if (op==R3_MIRROR_COPY) { t.kind=ToolKind::Mirror; t.keep=true; }
            else t.kind=editorTools[op-R3_FILLET];
            t.value=(op==R3_ROTATE || op==R3_CIRCULAR || op==R3_ROTATE_EDGE) ? e.amount*std::numbers::pi/180 : e.amount;
            t.vector={e.x,e.y,e.z};
            t.axis=e.axis;
            t.count=e.copies;
            for (size_t i=0;i<count;++i) {
                if (data[i]<1 || data[i]!=std::floor(data[i])) throw std::invalid_argument("选择已失效");
                t.elements.push_back(int(data[i]));
            }
            if (doc.featureHistory().detached) doc.apply(e.body,t);
            else doc.applyToolFeature(e.body,t);
        } else if (op>=R3_WIDTH && op<=R3_DIAMETER) {
            auto sk=doc.sketch(doc.feature(e.face).sketchId);
            if (!sk.constraints.empty() || sk.profiles.size()!=1)
                throw std::invalid_argument("此草图不支持直接调整");
            auto& p=sk.profiles.front();
            if (op==R3_DIAMETER ? p.radius<=0 : !p.rectangleShape())
                throw std::invalid_argument("轮廓类型不符");
            p.resizeElement(op==R3_HEIGHT ? 1 : 0,op==R3_DIAMETER ? e.amount/2 : e.amount);
            std::string reason;
            if (!doc.updateFeatureSketch(sk,reason)) throw std::runtime_error(reason);
        } else if (op==R3_UPDATE) {
            auto f=doc.feature(e.face);
            if (f.kind==FeatureKind::SketchForm && f.form>=0 && f.form<=2 && f.operation!=FeatureOp::ThroughCut)
                f.extent=f.operation==FeatureOp::CutDepth ? -std::abs(e.amount) : e.amount;
            else if (f.kind==FeatureKind::ToolApply &&
                    (f.tool.kind==ToolKind::Fillet || f.tool.kind==ToolKind::Chamfer ||
                     f.tool.kind==ToolKind::PushPull)) f.tool.value=e.amount;
            else throw std::invalid_argument("此特征不支持数值修改");
            std::string reason;
            if (!doc.updateFeature(f.id,f,reason))
                throw std::runtime_error(reason.empty() ? "特征数值更新失败（与现有约束或几何冲突）" : reason);
        } else if (op==R3_HIDE) doc.toggle(e.body);
        else if (op>=R3_UNION && op<=R3_INTERSECT) {
            doc.combine(e.body,e.face,BooleanOp(op-R3_UNION),e.copies!=0);
            // A boolean becomes the next recipe's base. Undo restores the previous recipe.
            // setFeatureHistory does not commit: combine() already recorded one undo step
            // with the pre-combine recipe, so undo/redo restore exact bodies and history.
            doc.setFeatureHistory({});
        } else throw std::invalid_argument("未知操作（放样/扫掠请使用 rad3d_loft_next / rad3d_sweep_next）");
    });
    return failed ? nullptr : next.release();
}

static bool validUtf8Bytes(std::string_view text) {
    const auto* s=reinterpret_cast<const unsigned char*>(text.data());
    const size_t n=text.size();
    for (size_t i=0;i<n;) {
        const unsigned char c=s[i];
        if (c==0) return false;
        if (c<0x80) { ++i; continue; }
        size_t extra=0;
        unsigned int cp=0, minCp=0;
        if ((c&0xE0)==0xC0) { extra=1; cp=c&0x1F; minCp=0x80; }
        else if ((c&0xF0)==0xE0) { extra=2; cp=c&0x0F; minCp=0x800; }
        else if ((c&0xF8)==0xF0) { extra=3; cp=c&0x07; minCp=0x10000; }
        else return false;
        if (i+extra>=n) return false;
        for (size_t k=1;k<=extra;++k) {
            if ((s[i+k]&0xC0)!=0x80) return false;
            cp=(cp<<6)|(s[i+k]&0x3F);
        }
        if (cp<minCp || cp>0x10FFFF || (cp>=0xD800 && cp<=0xDFFF)) return false;
        i+=extra+1;
    }
    return true;
}

static std::filesystem::path utf8Path(const char* text) {
    if (!text || !*text) throw std::invalid_argument("路径为空");
    const size_t len=std::strlen(text);
    if (len>4096) throw std::invalid_argument("路径长度超过限制");
    const std::string_view view(text,len);
    if (!validUtf8Bytes(view)) throw std::invalid_argument("路径包含无效的 UTF-8 编码字节");
    const auto* first=reinterpret_cast<const char8_t*>(view.data());
    return std::filesystem::path(std::u8string_view(first,view.size()));
}

static std::string lowerExt(const std::filesystem::path& p) {
    const auto u8=p.extension().u8string();
    std::string ext(u8.begin(),u8.end());
    std::ranges::transform(ext,ext.begin(),[](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    return ext;
}

static auto projectPath(const char* path) {
    auto p=utf8Path(path);
    if (lowerExt(p)!=".rad3d" || p.stem().empty() || p.filename()=="." || p.filename()=="..")
        throw std::invalid_argument("工程文件扩展名必须为 .rad3d");
    return p;
}

namespace {
struct PlateTemplateCheck {
    bool valid=false;
    bool structural=true;
    int stage=0;
    std::string error;
};

// Single source of truth for the mountingPlateMM marker. rad3d_save_project may
// write the marker only when rad3d_open_project's template branch would accept
// the exact document; otherwise the project is saved as a general model (no
// marker) so reopening never rejects a project that was just saved.
PlateTemplateCheck checkPlateTemplate(const rad3d::Document& doc,const std::vector<double>& p,int schema) {
    PlateTemplateCheck out;
    if (p.size()!=3 && p.size()!=6 && p.size()!=7) {
        out.error="安装板参数数量无效（须为 3、6 或 7 个）";
        return out;
    }
    if (schema!=23 || doc.bodies().size()!=1 || !doc.bodies()[0].visible ||
        doc.bodies()[0].solid.isMesh() || !doc.sketches().empty() || doc.hasFeatureHistory()) {
        out.error="仅支持结构完整的本地安装板模板工程（或不含 mountingPlateMM 参数的通用工程）";
        return out;
    }
    out.structural=false;
    out.stage=p.size()==3 ? 1 : (p.size()==6 ? 2 : 3);
    // Shorter templates omit the bore/fillet fields; stage gates their use.
    std::array<double,7> v{};
    for (std::size_t i=0;i<p.size();++i) v[i]=p[i];
    const auto m=doc.bodies()[0].solid.metrics();
    const auto r=v[5]/2, f=v[6];
    const double area=v[0]*v[1]-std::numbers::pi*r*r-(4-std::numbers::pi)*f*f;
    if (m.solid_count!=1 || !(area>0) || !(std::abs(m.volume_mm3/(area*v[2])-1)<1e-6) ||
        (out.stage>=2 && std::min({v[3],v[4],v[0]-v[3],v[1]-v[4]})<=r) ||
        2*f>=std::min(v[0],v[1])) {
        out.error="安装板参数与实体不一致";
        return out;
    }
    for (int i=0;i<3;++i)
        if (!(std::abs(m.size_mm[i]-v[i])<1e-5)) {
            out.error="工程尺寸不一致";
            return out;
        }
    out.valid=true;
    return out;
}
}

extern "C" int rad3d_save_project(const rad3d_session* s,const char* path,int create,uint64_t revision) {
    return guard([&] {
        if (!s) throw std::invalid_argument("会话为空，无法保存工程");
        s->document.requireDeliverableHistory();
        double values[7]{};
        int n=rad3d_plate_values(s,values);
        if (s->document.bodies().empty() && s->document.sketches().empty()) throw std::invalid_argument("请先创建实体或草图");
        // 对称性预检：files::open 会拒绝约束残差未满足或引用无效的草图，
        // 因此保存前先行拦截并列出冲突草图与约束 #id，绝不写出自己打不开的工程，
        // 也不改动目标路径上已有的正式文件字节。
        auto ensureOpenableSketch=[](const rad3d::Sketch& sk) {
            const auto st=rad3d::constraints::check(sk);
            if (st.ok()) return;
            std::string ids;
            for (int cid:st.involved) { if (!ids.empty()) ids+=", "; ids+="#"+std::to_string(cid); }
            std::string name;
            try { name=wideToUtf8(sk.name); } catch (...) {}
            std::string msg="草图 #"+std::to_string(sk.id)+(name.empty()?"":"（"+name+"）")+
                "存在未满足或无效的约束（冲突约束 id: "+(ids.empty()?"未知":ids)+
                "），请先删除或修正冲突约束后再保存，以免文件无法重新打开";
            if (!st.message.empty()) msg+="："+st.message;
            throw std::invalid_argument(msg);
        };
        for (const auto& sk:s->document.sketches()) ensureOpenableSketch(sk);
        for (const auto& sk:s->document.featureHistory().baseSketches) ensureOpenableSketch(sk);
        rad3d::files::SaveOptions options;
        // Only keep the wizard marker for a still-pure template that open can
        // validate; sketches, extra bodies or feature history fall back to a
        // general project without mountingPlateMM.
        const std::vector<double> plate(values,values+n);
        if (checkPlateTemplate(s->document,plate,23).valid) options.plate=plate;
        options.mustNotExist=create!=0;
        if (!create) {
            options.expectedDocumentId=s->document.documentId();
            options.expectedRevision=revision;
        }
        rad3d::files::save(s->document,projectPath(path),options);
    });
}

extern "C" const char* rad3d_document_id(const rad3d_session* s) {
    const char* result=nullptr;
    guard([&] {
        if (!s) throw std::invalid_argument("Missing session");
        result=s->document.documentId().c_str();
    });
    return result;
}

extern "C" rad3d_session* rad3d_save_independent_project(const rad3d_session* s,const char* path) {
    std::unique_ptr<rad3d_session> copy;
    if (guard([&] {
        if (!s) throw std::invalid_argument("Missing session");
        copy=std::make_unique<rad3d_session>(rad3d_session{
            s->document.independentCopy(),s->stage,s->length,s->width,s->height,
            s->x,s->y,s->holeRadius,s->fillet});
    })) return nullptr;
    if (rad3d_save_project(copy.get(),path,1,0)) return nullptr;
    return copy.release();
}

extern "C" int rad3d_save_checkpoint(const rad3d_session* s,const char* path) {
    return guard([&] {
        if (!s) throw std::invalid_argument("Missing session");
        double values[7]{};
        int n=rad3d_plate_values(s,values);
        std::vector<double> plate(values,values+n);
        if (!checkPlateTemplate(s->document,plate,23).valid) plate.clear();
        rad3d::recovery::saveCheckpoint(s->document,projectPath(path),plate);
    });
}

extern "C" int rad3d_save_diagnostic_copy(const rad3d_session* s,const char* path) {
    return guard([&] {
        if (!s) throw std::invalid_argument("Missing session");
        rad3d::files::saveDiagnosticCopy(s->document,projectPath(path));
    });
}

static rad3d_session* openSession(const char* path,bool checkpoint,const char* original,int independent) {
    std::unique_ptr<rad3d_session> result;
    int failed=guard([&] {
        std::vector<double> p;
        if (independent!=0 && independent!=1) throw std::invalid_argument("Invalid restore mode");
        int schema=23;
        auto doc=checkpoint ? rad3d::recovery::openCheckpoint(projectPath(path),
            original?projectPath(original):rad3d::files::Path{},independent!=0,&p)
            : rad3d::files::open(projectPath(path),&schema,&p);
        // 安装板向导模板分支：保留原有 schema 与参数尺寸一致性校验。
        if (!p.empty()) {
            const auto plateCheck=checkPlateTemplate(doc,p,schema);
            if (!plateCheck.valid) {
                if (plateCheck.structural) throw std::invalid_argument(plateCheck.error);
                throw std::runtime_error(plateCheck.error);
            }
            const int stage=plateCheck.stage;
            p.resize(7);
            const auto r=p[5]/2, f=p[6];
            result=std::make_unique<rad3d_session>(rad3d_session{
                std::move(doc),stage,p[0],p[1],p[2],p[3],p[4],r,f});
            return;
        }
        // 通用工程分支：files::open 已完成 ZIP/CRC、schema、实体 BRep/mesh、草图几何与约束校验。
        // 完整恢复 Document（实体、可见性、独立草图、featureHistory、detached 标志、documentId/revision），
        // 会话保持自由建模状态（stage=0，plate 参数为 0），支持多实体、网格体、放样扫掠与布尔脱离配方工程。
        result=std::make_unique<rad3d_session>();
        result->document=std::move(doc);
    });
    return failed ? nullptr : result.release();
}

extern "C" rad3d_session* rad3d_open_project(const char* path) {
    return openSession(path,false,nullptr,0);
}

extern "C" rad3d_session* rad3d_open_checkpoint(const char* path,const char* original,int independent) {
    return openSession(path,true,original,independent);
}

extern "C" rad3d_session* rad3d_import_step(const rad3d_session* source,
                                            uint64_t revision, const char* path) {
    std::unique_ptr<rad3d_session> result;
    int failed=guard([&] {
        if (!source || !path || !*path) throw std::invalid_argument("Session and STEP path are required");
        if (source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        auto input=utf8Path(path);
        std::string ext=input.extension().string();
        std::ranges::transform(ext,ext.begin(),[](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (ext!=".step" && ext!=".stp") throw std::invalid_argument("请选择 .step 或 .stp 文件");
        result=std::make_unique<rad3d_session>(source->forkModel());
        rad3d::files::importFile(result->document,input,1);
    });
    return failed ? nullptr : result.release();
}
extern "C" rad3d_session* rad3d_import_stl(const rad3d_session* source,
                                            uint64_t revision, const char* path) {
    std::unique_ptr<rad3d_session> result;
    int failed=guard([&] {
        if (!source || !path || !*path) throw std::invalid_argument("Session and STL path are required");
        if (source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        auto input=utf8Path(path);
        std::string ext=input.extension().string();
        std::ranges::transform(ext,ext.begin(),[](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (ext!=".stl") throw std::invalid_argument("请选择 .stl 文件");
        result=std::make_unique<rad3d_session>(source->forkModel());
        rad3d::files::importFile(result->document,input,1);
    });
    return failed ? nullptr : result.release();
}

namespace {
struct ExportBodyStats {
    std::array<double,3> lo{1e300,1e300,1e300};
    std::array<double,3> hi{-1e300,-1e300,-1e300};
    double volume=0;
    int solids=0;
};

// Measures one body the way exportFile(id=0) sees it. Exact bodies contribute
// their topology solid count, exact volume and world bounding box; mesh bodies
// contribute their triangulation volume and bounding box.
ExportBodyStats exportStatsFor(const rad3d::Solid& solid) {
    ExportBodyStats st;
    if (solid.isMesh()) {
        const auto triangles=solid.meshTriangles(false);
        if (triangles.empty()) throw std::runtime_error("待导出网格没有三角面");
        double v6=0;
        for (const auto& tri : triangles) {
            const double pts[3][3]={{tri[0].x,tri[0].y,tri[0].z},
                                    {tri[1].x,tri[1].y,tri[1].z},
                                    {tri[2].x,tri[2].y,tri[2].z}};
            for (const auto& p : pts)
                for (int k=0;k<3;++k) {
                    st.lo[k]=std::min(st.lo[k],p[k]);
                    st.hi[k]=std::max(st.hi[k],p[k]);
                }
            v6+=pts[0][0]*(pts[1][1]*pts[2][2]-pts[1][2]*pts[2][1])+
                pts[0][1]*(pts[1][2]*pts[2][0]-pts[1][0]*pts[2][2])+
                pts[0][2]*(pts[1][0]*pts[2][1]-pts[1][1]*pts[2][0]);
        }
        st.volume=std::abs(v6)/6.0;
        st.solids=1;
        return st;
    }
    const auto m=solid.metrics();
    if (m.solid_count<1 || !std::isfinite(m.volume_mm3) || !(m.volume_mm3>0))
        throw std::runtime_error("待导出实体几何无效");
    const auto c=solid.center();
    const double center[3]={c.x,c.y,c.z};
    for (int k=0;k<3;++k) {
        if (!std::isfinite(center[k]) || !std::isfinite(m.size_mm[k]) || m.size_mm[k]<0)
            throw std::runtime_error("待导出实体尺寸无效");
        st.lo[k]=center[k]-m.size_mm[k]*0.5;
        st.hi[k]=center[k]+m.size_mm[k]*0.5;
    }
    st.volume=m.volume_mm3;
    st.solids=m.solid_count;
    return st;
}
}

extern "C" int rad3d_export(rad3d_session* s, const char* path, int format) {
    if (!s || !path) { error = "导出会话或目标路径为空"; return 1; }
    return guard([&] {
        if (format != 1 && format != 2) throw std::invalid_argument("不支持的导出格式（1=STEP, 2=STL）");
        s->document.requireDeliverableHistory();
        auto target=utf8Path(path);
        const auto wantedExt=format==1 ? ".step" : ".stl";
        if (lowerExt(target)!=wantedExt)
            throw std::invalid_argument("导出文件扩展名与格式不匹配");

        // Measure exactly the bodies exportFile(id=0) will write: visible ones.
        // Hidden originals and multi-solid bodies are both handled here.
        std::vector<const rad3d::Body*> visible;
        for (const auto& b:s->document.bodies()) if (b.visible) visible.push_back(&b);
        if (visible.empty()) throw std::invalid_argument("没有可导出的可见实体");
        ExportBodyStats expected;
        bool allExact=true;
        for (const auto* body:visible) {
            if (body->solid.isMesh()) {
                allExact=false;
                if (format==1)
                    throw std::invalid_argument("STEP 仅支持精确实体，网格体请导出 STL");
            }
            const auto st=exportStatsFor(body->solid);
            expected.volume+=st.volume;
            expected.solids+=st.solids;
            for (int k=0;k<3;++k) {
                expected.lo[k]=std::min(expected.lo[k],st.lo[k]);
                expected.hi[k]=std::max(expected.hi[k],st.hi[k]);
            }
        }
        if (!std::isfinite(expected.volume) || !(expected.volume>0))
            throw std::runtime_error("待导出实体总体积无效");

        auto parent=target.parent_path();
        if (parent.empty()) parent=rad3d::files::Path(".");
        std::error_code dirEc;
        if (!std::filesystem::is_directory(parent,dirEc) || dirEc)
            throw std::runtime_error("导出目标目录不存在");
        if (std::filesystem::is_directory(target,dirEc) && !dirEc)
            throw std::runtime_error("导出目标路径是目录");
        // Stage into a unique sibling file in the destination directory; the
        // existing destination is never touched until the staged bytes have
        // been read back and validated.
        static std::atomic<unsigned long long> sequence{0};
        rad3d::files::Path staged;
        for (int attempt=0;attempt<64;++attempt) {
            std::ostringstream name;
            name << "rad3d-export-" << std::hex << std::random_device{}() << "-"
                 << sequence.fetch_add(1,std::memory_order_relaxed) << wantedExt;
            auto candidate=parent/rad3d::files::Path(name.str());
            if (!std::filesystem::exists(candidate,dirEc) && !dirEc) {
                staged=std::move(candidate);
                break;
            }
        }
        if (staged.empty()) throw std::runtime_error("无法分配唯一的导出临时文件");
        struct StagedCleanup {
            rad3d::files::Path path;
            ~StagedCleanup() {
                if (!path.empty()) {
                    std::error_code ec;
                    std::filesystem::remove(path,ec);
                }
            }
        } cleanup{staged};

        rad3d::files::exportFile(s->document,staged,0,true);

        {
            std::ifstream input(staged,std::ios::binary);
            if (!input) throw std::runtime_error("无法读取导出临时文件以校验");
            if (format==1) {
                auto parts=rad3d::Solid::importStep(input);
                if (parts.size()!=static_cast<std::size_t>(expected.solids))
                    throw std::runtime_error("STEP 校验失败：实体数量不一致（期望 "+
                        std::to_string(expected.solids)+"，实际 "+std::to_string(parts.size())+"）");
                double volume=0;
                std::array<double,3> lo{1e300,1e300,1e300}, hi{-1e300,-1e300,-1e300};
                for (const auto& part : parts) {
                    const auto m=part.metrics();
                    if (!std::isfinite(m.volume_mm3) || !(m.volume_mm3>0))
                        throw std::runtime_error("STEP 校验失败：回读实体体积无效");
                    volume+=m.volume_mm3;
                    const auto c=part.center();
                    const double center[3]={c.x,c.y,c.z};
                    for (int k=0;k<3;++k) {
                        lo[k]=std::min(lo[k],center[k]-m.size_mm[k]*0.5);
                        hi[k]=std::max(hi[k],center[k]+m.size_mm[k]*0.5);
                    }
                }
                if (std::abs(volume-expected.volume)>std::max(expected.volume*0.001,1e-6))
                    throw std::runtime_error("STEP 校验失败：总体积不一致（期望 "+
                        std::to_string(expected.volume)+"，实际 "+std::to_string(volume)+"）");
                for (int k=0;k<3;++k)
                    if (std::abs(lo[k]-expected.lo[k])>0.05 || std::abs(hi[k]-expected.hi[k])>0.05)
                        throw std::runtime_error("STEP 校验失败：总体尺寸不一致");
            } else {
                using Vertex=std::array<double,3>;
                std::map<std::pair<Vertex,Vertex>,int> directed;
                auto triangles=rad3d::Solid::readMesh(input).meshTriangles();
                if (triangles.empty()) throw std::runtime_error("STL 校验失败：没有三角面");
                std::array<double,3> lo{1e300,1e300,1e300}, hi{-1e300,-1e300,-1e300};
                double v6=0;
                for (const auto& tri : triangles) {
                    const double pts[3][3]={{tri[0].x,tri[0].y,tri[0].z},
                                            {tri[1].x,tri[1].y,tri[1].z},
                                            {tri[2].x,tri[2].y,tri[2].z}};
                    // Count directed edges instead of rejecting duplicates: a
                    // compound of touching solids may legitimately repeat an edge,
                    // but each direction must still be matched exactly.
                    for (int i=0;i<3;++i) {
                        Vertex a{pts[i][0],pts[i][1],pts[i][2]};
                        Vertex b{pts[(i+1)%3][0],pts[(i+1)%3][1],pts[(i+1)%3][2]};
                        if (a==b) throw std::runtime_error("STL 校验失败：存在退化边");
                        ++directed[{a,b}];
                    }
                    for (const auto& p : pts)
                        for (int k=0;k<3;++k) {
                            lo[k]=std::min(lo[k],p[k]);
                            hi[k]=std::max(hi[k],p[k]);
                        }
                    v6+=pts[0][0]*(pts[1][1]*pts[2][2]-pts[1][2]*pts[2][1])+
                        pts[0][1]*(pts[1][2]*pts[2][0]-pts[1][0]*pts[2][2])+
                        pts[0][2]*(pts[1][0]*pts[2][1]-pts[1][1]*pts[2][0]);
                }
                for (const auto& [edge,count] : directed) {
                    const auto reverse=directed.find({edge.second,edge.first});
                    if (reverse==directed.end() || reverse->second!=count)
                        throw std::runtime_error("STL 校验失败：网格未闭合或面方向不一致");
                }
                for (int k=0;k<3;++k)
                    if (std::abs(lo[k]-expected.lo[k])>0.1 || std::abs(hi[k]-expected.hi[k])>0.1)
                        throw std::runtime_error("STL 校验失败：总体尺寸不一致");
                // Exact bodies tessellate into a consistently oriented shell, so
                // their signed volume must stay close to the exact total. Mesh
                // bodies keep their source winding, which may be inverted, so the
                // volume guard is limited to all-exact exports.
                if (allExact) {
                    const double volume=std::abs(v6)/6.0;
                    if (std::abs(volume-expected.volume)>std::max(expected.volume*0.02,1e-6))
                        throw std::runtime_error("STL 校验失败：总体积偏差过大");
                }
            }
        }

        // Commit the validated same-directory staging file directly with fsync
        // and atomic rename—zero extra memory copy and no 256 MiB cap.
        rad3d::files::commitStagedFile(staged,target);
        cleanup.path.clear();
    });
}

namespace {
thread_local std::string sketchJsonBuffer;

std::string sketchUtf8(const std::wstring& text) {
    return wideToUtf8(text);
}
std::wstring sketchWide(const rapidjson::Value& value) {
    if (!value.IsString()) throw std::invalid_argument("Expected a string");
    const std::string text(value.GetString(),value.GetStringLength());
    return std::filesystem::path(std::u8string(text.begin(),text.end())).wstring();
}
const char* constraintKindText(rad3d::ConstraintKind kind) {
    using rad3d::ConstraintKind;
    switch (kind) {
    case ConstraintKind::Midpoint: return "midpoint";
    case ConstraintKind::Symmetry: return "symmetry";
    case ConstraintKind::Coincident: return "coincident";
    case ConstraintKind::Horizontal: return "horizontal";
    case ConstraintKind::Vertical: return "vertical";
    case ConstraintKind::Length: return "length";
    case ConstraintKind::Parallel: return "parallel";
    case ConstraintKind::Perpendicular: return "perpendicular";
    case ConstraintKind::EqualLength: return "equal_length";
    case ConstraintKind::Concentric: return "concentric";
    case ConstraintKind::Tangent: return "tangent";
    case ConstraintKind::Angle: return "angle";
    case ConstraintKind::Radius: return "radius";
    }
    throw std::invalid_argument("Unknown constraint kind");
}
rad3d::ConstraintKind parseConstraintKind(const rapidjson::Value& value) {
    using rad3d::ConstraintKind;
    if (!value.IsString()) throw std::invalid_argument("Constraint kind must be a string");
    const std::string text(value.GetString(),value.GetStringLength());
    if (text=="midpoint") return ConstraintKind::Midpoint;
    if (text=="symmetry") return ConstraintKind::Symmetry;
    if (text=="coincident") return ConstraintKind::Coincident;
    if (text=="horizontal") return ConstraintKind::Horizontal;
    if (text=="vertical") return ConstraintKind::Vertical;
    if (text=="length") return ConstraintKind::Length;
    if (text=="parallel") return ConstraintKind::Parallel;
    if (text=="perpendicular") return ConstraintKind::Perpendicular;
    if (text=="equal_length") return ConstraintKind::EqualLength;
    if (text=="concentric") return ConstraintKind::Concentric;
    if (text=="tangent") return ConstraintKind::Tangent;
    if (text=="angle") return ConstraintKind::Angle;
    if (text=="radius") return ConstraintKind::Radius;
    throw std::invalid_argument("Unknown constraint kind: "+text);
}
int jsonInt(const rapidjson::Value& object,const char* key,int fallback=0) {
    if (!object.IsObject() || !object.HasMember(key) || object[key].IsNull()) return fallback;
    const auto& value=object[key];
    if (!value.IsInt()) throw std::invalid_argument(std::string("Expected integer field: ")+key);
    return value.GetInt();
}
constexpr double kMaxJsonNumber=1e6;
double checkedJsonNumber(double v,const std::string& label) {
    if (!std::isfinite(v)) throw std::invalid_argument("数值必须为有限值（不允许 NaN/Inf/溢出）："+label);
    if (std::abs(v)>kMaxJsonNumber) throw std::invalid_argument("数值超出允许范围（|v| <= 1000000）："+label);
    return v;
}
double jsonDouble(const rapidjson::Value& object,const char* key,double fallback=0) {
    if (!object.IsObject() || !object.HasMember(key) || object[key].IsNull()) return fallback;
    const auto& value=object[key];
    if (!value.IsNumber())
        throw std::invalid_argument(std::string("数值字段必须为数字：")+key);
    return checkedJsonNumber(value.GetDouble(),key);
}
bool jsonBool(const rapidjson::Value& object,const char* key,bool fallback=false) {
    if (!object.IsObject() || !object.HasMember(key) || object[key].IsNull()) return fallback;
    if (!object[key].IsBool()) throw std::invalid_argument(std::string("Expected boolean field: ")+key);
    return object[key].GetBool();
}
std::string jsonString(const rapidjson::Value& object,const char* key) {
    if (!object.IsObject() || !object.HasMember(key) || !object[key].IsString())
        throw std::invalid_argument(std::string("Expected string field: ")+key);
    return {object[key].GetString(),object[key].GetStringLength()};
}
const rapidjson::Value& jsonObject(const rapidjson::Value& object,const char* key) {
    if (!object.IsObject() || !object.HasMember(key) || !object[key].IsObject())
        throw std::invalid_argument(std::string("Expected object field: ")+key);
    return object[key];
}
const rapidjson::Value& jsonArray(const rapidjson::Value& object,const char* key) {
    if (!object.IsObject() || !object.HasMember(key) || !object[key].IsArray())
        throw std::invalid_argument(std::string("Expected array field: ")+key);
    return object[key];
}
rad3d::UV jsonUV(const rapidjson::Value& value) {
    if (!value.IsArray() || value.Size()!=2 || !value[0].IsNumber() || !value[1].IsNumber())
        throw std::invalid_argument("草图坐标须为两个数值的数组");
    const double u=checkedJsonNumber(value[0].GetDouble(),"u"), v=checkedJsonNumber(value[1].GetDouble(),"v");
    return {u,v};
}
rad3d::Point jsonPoint(const rapidjson::Value& value) {
    if (!value.IsArray() || value.Size()!=3 || !value[0].IsNumber() || !value[1].IsNumber() ||
        !value[2].IsNumber()) throw std::invalid_argument("三维向量须为三个数值的数组");
    const double x=checkedJsonNumber(value[0].GetDouble(),"x"),
                 y=checkedJsonNumber(value[1].GetDouble(),"y"),
                 z=checkedJsonNumber(value[2].GetDouble(),"z");
    return {x,y,z};
}
void writeUV(rapidjson::Writer<rapidjson::StringBuffer>& w,rad3d::UV point) {
    w.StartArray(); w.Double(point.u); w.Double(point.v); w.EndArray();
}
void writePoint(rapidjson::Writer<rapidjson::StringBuffer>& w,rad3d::Point point) {
    w.StartArray(); w.Double(point.x); w.Double(point.y); w.Double(point.z); w.EndArray();
}
rad3d::Constraint readConstraintJSON(const rapidjson::Value& record) {
    using namespace rad3d;
    if (!record.IsObject()) throw std::invalid_argument("Constraint must be an object");
    if (!record.HasMember("kind")) throw std::invalid_argument("Constraint kind is missing");
    Constraint c;
    c.id=jsonInt(record,"id");
    c.kind=parseConstraintKind(record["kind"]);
    c.a.contour=jsonInt(record,"contour");
    c.a.vertex=jsonInt(record,"vertex");
    c.b.contour=jsonInt(record,"contourB");
    c.b.vertex=jsonInt(record,"vertexB");
    c.edge=jsonInt(record,"edge");
    c.edgeB=jsonInt(record,"edgeB");
    c.value=jsonDouble(record,"value");
    return c;
}
static std::uint64_t sketchElementId(const rapidjson::Value& item) {
    if (!item.HasMember("elementId")) return 0;
    const auto& value=item["elementId"];
    if (!value.IsString() || !value.GetStringLength() || value.GetStringLength()>20)
        throw std::invalid_argument("Invalid elementId");
    const auto first=value.GetString(),end=first+value.GetStringLength();
    std::uint64_t id=0;
    const auto result=std::from_chars(first,end,id);
    if (*first=='0' || result.ec!=std::errc{} || result.ptr!=end)
        throw std::invalid_argument("Invalid elementId");
    return id;
}

rad3d::Sketch readSketchJSON(const rapidjson::Value& record) {
    using namespace rad3d;
    if (!record.IsObject()) throw std::invalid_argument("Sketch payload must be an object");
    Sketch s;
    s.id=jsonInt(record,"id");
    if (!record.HasMember("name") || !record["name"].IsString())
        throw std::invalid_argument("Sketch name is missing");
    s.name=sketchWide(record["name"]);
    s.visible=jsonBool(record,"visible",true);
    const auto& plane=jsonObject(record,"plane");
    if (!plane.HasMember("origin") || !plane.HasMember("normal") || !plane.HasMember("right"))
        throw std::invalid_argument("Sketch plane is incomplete");
    s.plane.origin=jsonPoint(plane["origin"]);
    s.plane.normal=jsonPoint(plane["normal"]);
    s.plane.right=jsonPoint(plane["right"]);
    for (const auto& item:jsonArray(record,"profiles").GetArray()) {
        if (!item.IsObject() || !item.HasMember("start") || !item.HasMember("chain"))
            throw std::invalid_argument("Invalid sketch profile");
        Profile p;
        p.elementId=sketchElementId(item);
        p.start=jsonUV(item["start"]);
        p.radius=jsonDouble(item,"radius");
        if (item.HasMember("guideIsIncircle")) p.guideIsIncircle=jsonBool(item,"guideIsIncircle");
        p.construction=jsonBool(item,"construction");
        p.standalonePoint=jsonBool(item,"standalonePoint");
        if (item.HasMember("ellipse")) {
            const auto& e=item["ellipse"];
            if (!e.IsObject()) throw std::invalid_argument("Invalid ellipse");
            p.ellipse=rad3d::Ellipse{jsonDouble(e,"x"),jsonDouble(e,"y"),jsonDouble(e,"angle")};
        }
        if (!item["chain"].IsArray()) throw std::invalid_argument("Invalid sketch chain");
        for (const auto& raw:item["chain"].GetArray()) {
            if (!raw.IsObject() || !raw.HasMember("end")) throw std::invalid_argument("Invalid segment");
            Segment segment;
            segment.elementId=sketchElementId(raw);
            segment.end=jsonUV(raw["end"]);
            if (raw.HasMember("through") && !raw["through"].IsNull()) segment.through=jsonUV(raw["through"]);
            if (raw.HasMember("restart") && !raw["restart"].IsNull()) segment.restart=jsonUV(raw["restart"]);
            if (raw.HasMember("spline") && !raw["spline"].IsNull()) {
                for (const auto& knot:jsonArray(raw,"spline").GetArray())
                    segment.spline.push_back(jsonUV(knot));
            }
            if (raw.HasMember("splineKind") && !raw["splineKind"].IsNull()) {
                const std::string kind=jsonString(raw,"splineKind");
                if (kind=="fit") segment.splineKind=SplineKind::Fit;
                else if (kind=="control") segment.splineKind=SplineKind::Control;
                else if (kind=="control4") segment.splineKind=SplineKind::ControlBSpline;
                else throw std::invalid_argument("Invalid spline kind");
            }
            if (raw.HasMember("splineHandles") && !raw["splineHandles"].IsNull()) {
                for (const auto& handle:jsonArray(raw,"splineHandles").GetArray())
                    segment.splineHandles.push_back(jsonUV(handle));
            }
            p.chain.push_back(segment);
        }
        s.profiles.push_back(std::move(p));
    }
    if (record.HasMember("constraints")) {
        for (const auto& item:jsonArray(record,"constraints").GetArray())
            s.constraints.push_back(readConstraintJSON(item));
    }
    s.validate();
    return s;
}
void readSketchSupport(const rapidjson::Value& record,rad3d::Sketch& sketch) {
    using namespace rad3d;
    if (!record.HasMember("support")) return;
    const auto& value=record["support"];
    if (!value.IsObject() || !value.HasMember("kind") || !value["kind"].IsString())
        throw std::invalid_argument("Invalid sketch support");
    const std::string kind(value["kind"].GetString(),value["kind"].GetStringLength());
    SketchSupport support;
    if (kind=="datum") {
        support.datum=jsonInt(value,"plane",-1);
        if (support.datum<0 || support.datum>2)
            throw std::invalid_argument("Invalid datum plane");
    } else if (kind=="face") {
        support.datum=-1;
        support.body=jsonInt(value,"body");
        support.face=jsonInt(value,"face");
        if (support.body<=0 || support.face<=0)
            throw std::invalid_argument("Invalid support face");
    } else throw std::invalid_argument("Unknown sketch support kind");
    sketch.support=support;
}
void writeConstraint(rapidjson::Writer<rapidjson::StringBuffer>& w,const rad3d::Constraint& c) {
    using namespace rad3d;
    w.StartObject();
    w.Key("id"); w.Int(c.id);
    w.Key("kind"); w.String(constraintKindText(c.kind));
    w.Key("contour"); w.Int(c.a.contour);
    w.Key("vertex"); w.Int(c.a.vertex);
    w.Key("edge"); w.Int(c.edge);
    w.Key("contourB"); w.Int(c.b.contour);
    w.Key("vertexB"); w.Int(c.b.vertex);
    w.Key("edgeB"); w.Int(c.edgeB);
    w.Key("value"); w.Double(c.value);
    w.EndObject();
}
}

extern "C" int rad3d_spline_samples_v1(const double* uv,int count,int closed,int perSpan,double* out,int capacity) {
    using namespace rad3d;
    error.clear();
    if (!uv || !out || count<3 || count>100 || perSpan<2 || perSpan>64) return 0;
    try {
        std::vector<UV> pts;
        pts.reserve(size_t(count));
        for (int i=0;i<count;++i) {
            const double u=uv[2*i],v=uv[2*i+1];
            if (!std::isfinite(u) || !std::isfinite(v)) return 0;
            pts.push_back({u,v});
        }
        const auto same=[](const UV& a,const UV& b){
            return std::hypot(a.u-b.u,a.v-b.v)<=1e-7;
        };
        if (closed) {
            if (!same(pts.front(),pts.back())) pts.back()=pts.front();
        } else if (same(pts.front(),pts.back())) return 0;
        const int needed=(count-1)*perSpan+1;
        if (capacity<needed) return 0;
        const auto path=spline::samples(pts,perSpan);
        if (int(path.size())!=needed) return 0;
        for (int i=0;i<needed;++i) {
            out[2*i]=path[size_t(i)].u;
            out[2*i+1]=path[size_t(i)].v;
        }
        return needed;
    } catch (...) { return 0; }
}

// In the centripetal parameter, each unpinned row equates the two
// second derivatives. End rows impose zero curvature. Recover overrides
// from the stored cubic poles, so existing files need no extra pin flags.
extern "C" int rad3d_spline_fit_v1(const double* uv,int n,double* arms,
                                    unsigned char* pinned,int classify) {
    error.clear();
    try {
    if (!uv || !arms || !pinned || n<2 || n>65) return 0;
    double h[66]{}, result[260]{};
    unsigned char constraints[65]{};
    for (int i=0;i<n;++i) {
        if (!std::isfinite(uv[2*i]) || !std::isfinite(uv[2*i+1])) return 0;
        if (i) {
            h[i]=std::sqrt(std::hypot(uv[2*i]-uv[2*i-2],uv[2*i+1]-uv[2*i-1]));
            if (!std::isfinite(h[i]) || h[i]<1e-5) return 0;
        }
    }
    for (int axis=0;axis<2;++axis) {
        auto p=[&](int i){return uv[2*i+axis];};
        auto arm=[&](int i,int side){return arms[4*i+2*side+axis];};
        double l[65]{},d[65]{},r[65]{},b[65]{},in[65]{},out[65]{};
        for (int i=0;i<n;++i) {
            if (classify || pinned[i]) {
                if (!std::isfinite(arm(i,0)) || !std::isfinite(arm(i,1))) return 0;
                if (i) in[i]=3*(p(i)-arm(i,0))/h[i];
                if (i+1<n) out[i]=3*(arm(i,1)-p(i))/h[i+1];
            }
            if (i) { l[i]=1/h[i]; b[i]+=3*(p(i)-p(i-1))*l[i]*l[i]; }
            if (i+1<n) { r[i]=1/h[i+1]; b[i]+=3*(p(i+1)-p(i))*r[i]*r[i]; }
            d[i]=2*(l[i]+r[i]);
        }
        for (int i=0;i<n;++i) {
            if (classify) {
                double residual=-b[i];
                if (i) residual+=l[i]*(out[i-1]+2*in[i]);
                if (i+1<n) residual+=r[i]*(2*out[i]+in[i+1]);
                if (std::abs(residual)>1e-6 || (i && i+1<n && std::abs(in[i]-out[i])>1e-6))
                    constraints[i]=1;
                continue;
            }
            if (pinned[i]) { l[i]=r[i]=b[i]=0; d[i]=1; continue; }
            if (i && pinned[i-1]) { b[i]-=l[i]*out[i-1]; l[i]=0; }
            if (i+1<n && pinned[i+1]) { b[i]-=r[i]*in[i+1]; r[i]=0; }
            if (i) {
                const double f=l[i]/d[i-1];
                d[i]-=f*r[i-1]; b[i]-=f*b[i-1];
            }
        }
        if (classify) continue;
        double derivative=0;
        for (int i=n-1;i>=0;--i) {
            derivative=(b[i]-r[i]*derivative)/d[i];
            result[4*i+axis]=pinned[i]?arm(i,0):p(i)-derivative*h[i]/3;
            result[4*i+2+axis]=pinned[i]?arm(i,1):p(i)+derivative*h[i+1]/3;
            if (!std::isfinite(result[4*i+axis]) || !std::isfinite(result[4*i+2+axis])) return 0;
        }
    }
    if (classify) std::copy_n(constraints,n,pinned);
    else std::copy_n(result,4*n,arms);
    return 1;
    } catch (...) { error="样条拟合计算失败"; return 0; }
}

extern "C" int rad3d_spline_samples_v2(const double* uv,int count,const double* handles,int handleCount,
                                       int kind,int perSpan,double* out,int capacity) {
    using namespace rad3d;
    error.clear();
    if (!uv || !out || count<2 || count>65 || perSpan<2 || perSpan>256) return 0;
    if (kind<0 || kind>3 || (kind==3 && handleCount!=0) || handleCount<0 || handleCount>130) return 0;
    if (handleCount>0 && !handles) return 0;
    try {
        std::vector<UV> pts;
        pts.reserve(size_t(count));
        for (int i=0;i<count;++i) {
            const double u=uv[2*i],v=uv[2*i+1];
            if (!std::isfinite(u) || !std::isfinite(v)) return 0;
            pts.push_back({u,v});
        }
        std::vector<UV> h;
        h.reserve(size_t(handleCount));
        for (int i=0;i<handleCount;++i) {
            const double u=handles[2*i],v=handles[2*i+1];
            if (!std::isfinite(u) || !std::isfinite(v)) return 0;
            h.push_back({u,v});
        }
        const std::vector<UV> interior(pts.begin()+1,pts.end()-1);
        const auto def=spline::definition(pts.front(),interior,h,SplineKind(kind),pts.back());
        const auto path=spline::samples(def,perSpan);
        if (path.size()<2 || int(path.size())>capacity) return 0;
        for (size_t i=0;i<path.size();++i) {
            out[2*i]=path[i].u;
            out[2*i+1]=path[i].v;
        }
        return int(path.size());
    } catch (...) { return 0; }
}

namespace {
struct SketchAnalysisMemo {
    std::mutex mutex;
    std::map<std::string, rad3d::constraints::Analysis> entries;
};
struct SketchRegionsMemo {
    std::mutex mutex;
    std::map<std::string, std::optional<std::vector<int>>> entries;
};
}  // namespace

// regions::analyze(profiles) is a pure function of sketch.profiles. Keying by
// the serialized profiles JSON slice skips repeated OCCT region analysis on
// every 3D solid preview/edit when multi-contour sketches are unchanged.
static std::optional<std::vector<int>> memoizedSketchRegions(
    const std::string& profilesFingerprint,
    const decltype(rad3d::Sketch::profiles)& profiles) {
    static SketchRegionsMemo memo;
    {
        std::lock_guard<std::mutex> lock(memo.mutex);
        const auto it=memo.entries.find(profilesFingerprint);
        if (it!=memo.entries.end()) return it->second;
    }
    auto hierarchy=rad3d::regions::analyze(profiles);
    std::optional<std::vector<int>> parents;
    if (hierarchy.ok()) parents=std::move(hierarchy.parents);
    {
        std::lock_guard<std::mutex> lock(memo.mutex);
        if (memo.entries.size()>=256) memo.entries.clear();
        memo.entries.emplace(profilesFingerprint,parents);
    }
    return parents;
}

// analyze(sketch) is a pure function of sketch.profiles and sketch.constraints.
// Callers pass the exact serialized JSON slice of those two fields as the key,
// so a hit guarantees identical solver inputs regardless of session or plane
// metadata; the bounded map keeps cross-session memo growth fixed.
static rad3d::constraints::Analysis memoizedSketchAnalysis(const std::string& fingerprint,
                                                           const rad3d::Sketch& sketch) {
    static SketchAnalysisMemo memo;
    {
        std::lock_guard<std::mutex> lock(memo.mutex);
        const auto it=memo.entries.find(fingerprint);
        if (it!=memo.entries.end()) return it->second;
    }
    auto analysis=rad3d::constraints::analyze(sketch);
    {
        std::lock_guard<std::mutex> lock(memo.mutex);
        if (memo.entries.size()>=256) memo.entries.clear();
        memo.entries.emplace(fingerprint,analysis);
    }
    return analysis;
}

extern "C" const char* rad3d_sketches_json(const rad3d_session* s) {
    sketchJsonBuffer.clear();
    error.clear();
    if (!s) { error="会话为空，无法读取草图 JSON"; return nullptr; }
    try {
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> w(buffer);
        w.StartArray();
        for (const auto& sketch:s->document.sketches()) {
            w.StartObject();
            w.Key("id"); w.Int(sketch.id);
            w.Key("name"); w.String(sketchUtf8(sketch.name).c_str());
            w.Key("visible"); w.Bool(sketch.visible);
            int featureId=0;
            for (const auto& feature:s->document.featureHistory().list)
                if (feature.kind==rad3d::FeatureKind::SketchForm && feature.sketchId==sketch.id)
                    featureId=feature.id;
            w.Key("feature"); w.Int(featureId);
            w.Key("plane"); w.StartObject();
            w.Key("origin"); writePoint(w,sketch.plane.origin);
            w.Key("normal"); writePoint(w,sketch.plane.normal);
            w.Key("right"); writePoint(w,sketch.plane.right);
            w.EndObject();
            const size_t analysisSliceStart=buffer.GetSize();
            w.Key("profiles"); w.StartArray();
            for (const auto& profile:sketch.profiles) {
                w.StartObject();
                w.Key("elementId"); w.String(std::to_string(profile.elementId).c_str());
                w.Key("start"); writeUV(w,profile.start);
                w.Key("radius"); w.Double(profile.radius);
                if (profile.guideIsIncircle) { w.Key("guideIsIncircle"); w.Bool(*profile.guideIsIncircle); }
                if (profile.construction) { w.Key("construction"); w.Bool(true); }
                if (profile.ellipse) {
                    w.Key("ellipse"); w.StartObject();
                    w.Key("x"); w.Double(profile.ellipse->x);
                    w.Key("y"); w.Double(profile.ellipse->y);
                    w.Key("angle"); w.Double(profile.ellipse->angle);
                    w.EndObject();
                }
                if (profile.standalonePoint) { w.Key("standalonePoint"); w.Bool(true); }
                w.Key("chain"); w.StartArray();
                for (const auto& segment:profile.chain) {
                    w.StartObject();
                    w.Key("elementId"); w.String(std::to_string(segment.elementId).c_str());
                    w.Key("end"); writeUV(w,segment.end);
                    if (segment.through) { w.Key("through"); writeUV(w,*segment.through); }
                    if (segment.restart) { w.Key("restart"); writeUV(w,*segment.restart); }
                    if (!segment.spline.empty()) {
                        w.Key("spline"); w.StartArray();
                        for (const auto& p:segment.spline) writeUV(w,p);
                        w.EndArray();
                    }
                    if (segment.splineKind != rad3d::SplineKind::Interpolating) {
                        w.Key("splineKind");
                        w.String(segment.splineKind == rad3d::SplineKind::Fit ? "fit" : segment.splineKind == rad3d::SplineKind::ControlBSpline ? "control4" : "control");
                    }
                    if (!segment.splineHandles.empty()) {
                        w.Key("splineHandles"); w.StartArray();
                        for (const auto& p:segment.splineHandles) writeUV(w,p);
                        w.EndArray();
                    }
                    w.EndObject();
                }
                w.EndArray();
                w.EndObject();
            }
            w.EndArray();
            const size_t profilesSliceEnd=buffer.GetSize();
            w.Key("constraints"); w.StartArray();
            for (const auto& constraint:sketch.constraints) writeConstraint(w,constraint);
            w.EndArray();
            const std::string analysisFingerprint(
                buffer.GetString()+analysisSliceStart,buffer.GetSize()-analysisSliceStart);
            if (sketch.profiles.size()>1) {
                const std::string profilesFingerprint(
                    buffer.GetString()+analysisSliceStart,profilesSliceEnd-analysisSliceStart);
                if (const auto parents=memoizedSketchRegions(profilesFingerprint,sketch.profiles)) {
                    w.Key("parents"); w.StartArray();
                    for (int parent:*parents) w.Int(parent);
                    w.EndArray();
                }
            }
            rad3d::sketch_tools::writePatterns(w,sketch);
            {
                // Editor state cues. These are derived read-only diagnostics,
                // not document fields: the core analyzer stays authoritative.
                const auto analysis=memoizedSketchAnalysis(analysisFingerprint,sketch);
                w.Key("remainingDof"); w.Int(analysis.remainingDof);
                w.Key("overConstrained"); w.Bool(analysis.overConstrained);
                w.Key("violated"); w.StartArray();
                for (int cid:analysis.violated) w.Int(cid);
                w.EndArray();
                w.Key("analysisFailed"); w.Bool(analysis.analysisFailed);
            }
            if (sketch.support.bound()) {
                w.Key("support"); w.StartObject();
                if (sketch.support.datumBound()) {
                    w.Key("kind"); w.String("datum");
                    w.Key("plane"); w.Int(sketch.support.datum);
                } else {
                    w.Key("kind"); w.String("face");
                    w.Key("body"); w.Int(sketch.support.body);
                    w.Key("face"); w.Int(sketch.support.face);
                    w.Key("origin"); writePoint(w,sketch.support.origin);
                    w.Key("normal"); writePoint(w,sketch.support.normal);
                    w.Key("anchor"); writePoint(w,sketch.support.anchor);
                }
                w.EndObject();
            }
            w.EndObject();
        }
        w.EndArray();
        sketchJsonBuffer.assign(buffer.GetString(),buffer.GetSize());
        return sketchJsonBuffer.c_str();
    } catch (const Standard_Failure& f) {
        try {
            const char* w=f.what();
            error=(w && *w)?std::string("草图分析几何内核异常：")+w:std::string("草图分析几何内核失败");
        } catch (...) {}
        return nullptr;
    } catch (const std::exception& e) {
        try { error=std::string("草图 JSON 序列化失败：")+safeWhat(e,"未知错误"); } catch (...) {}
        return nullptr;
    } catch (...) {
        try { error="草图 JSON 序列化失败（未知异常）"; } catch (...) {}
        return nullptr;
    }
}

namespace {
bool sketchNumNear(double a,double b) { return std::abs(a-b)<=1e-9; }
bool sketchUVNear(rad3d::UV a,rad3d::UV b) { return sketchNumNear(a.u,b.u) && sketchNumNear(a.v,b.v); }
bool sketchPointNear(rad3d::Point a,rad3d::Point b) {
    return sketchNumNear(a.x,b.x) && sketchNumNear(a.y,b.y) && sketchNumNear(a.z,b.z);
}
bool sketchOptUVNear(const std::optional<rad3d::UV>& a,const std::optional<rad3d::UV>& b) {
    if (a.has_value()!=b.has_value()) return false;
    return !a || sketchUVNear(*a,*b);
}
bool sketchUVListNear(const std::vector<rad3d::UV>& a,const std::vector<rad3d::UV>& b) {
    if (a.size()!=b.size()) return false;
    for (size_t i=0;i<a.size();++i) if (!sketchUVNear(a[i],b[i])) return false;
    return true;
}
// Used only to skip empty/no-op commits on non-put sketch actions. A 1e-9 mm
// tolerance ignores pure solver round-off while catching every real edit.
bool sameSketchEquivalent(const rad3d::Sketch& a,const rad3d::Sketch& b) {
    if (a.id!=b.id || a.name!=b.name || a.visible!=b.visible) return false;
    if (!sketchPointNear(a.plane.origin,b.plane.origin) || !sketchPointNear(a.plane.normal,b.plane.normal) ||
        !sketchPointNear(a.plane.right,b.plane.right)) return false;
    if (a.support.datum!=b.support.datum || a.support.body!=b.support.body || a.support.face!=b.support.face ||
        !sketchPointNear(a.support.origin,b.support.origin) || !sketchPointNear(a.support.normal,b.support.normal) ||
        !sketchPointNear(a.support.anchor,b.support.anchor)) return false;
    if (a.profiles.size()!=b.profiles.size()) return false;
    for (size_t i=0;i<a.profiles.size();++i) {
        const auto& x=a.profiles[i]; const auto& y=b.profiles[i];
        if (!sketchUVNear(x.start,y.start) || !sketchNumNear(x.radius,y.radius) ||
            x.standalonePoint!=y.standalonePoint || x.construction!=y.construction ||
            x.guideIsIncircle!=y.guideIsIncircle) return false;
        if (x.ellipse.has_value()!=y.ellipse.has_value()) return false;
        if (x.ellipse && (!sketchNumNear(x.ellipse->x,y.ellipse->x) || !sketchNumNear(x.ellipse->y,y.ellipse->y) ||
                          !sketchNumNear(x.ellipse->angle,y.ellipse->angle))) return false;
        if (x.chain.size()!=y.chain.size()) return false;
        for (size_t j=0;j<x.chain.size();++j) {
            const auto& s=x.chain[j]; const auto& t=y.chain[j];
            if (!sketchUVNear(s.end,t.end) || !sketchOptUVNear(s.through,t.through) ||
                !sketchOptUVNear(s.restart,t.restart) || s.splineKind!=t.splineKind ||
                !sketchUVListNear(s.spline,t.spline) || !sketchUVListNear(s.splineHandles,t.splineHandles))
                return false;
        }
    }
    if (a.constraints.size()!=b.constraints.size()) return false;
    for (size_t i=0;i<a.constraints.size();++i) {
        const auto& c=a.constraints[i]; const auto& d=b.constraints[i];
        if (c.id!=d.id || c.kind!=d.kind || c.a.contour!=d.a.contour || c.a.vertex!=d.a.vertex ||
            c.b.contour!=d.b.contour || c.b.vertex!=d.b.vertex || c.edge!=d.edge || c.edgeB!=d.edgeB ||
            !sketchNumNear(c.value,d.value)) return false;
    }
    if (a.patterns.size()!=b.patterns.size()) return false;
    for (size_t i=0;i<a.patterns.size();++i) {
        const auto& p=a.patterns[i]; const auto& q=b.patterns[i];
        if (p.id!=q.id || p.first!=q.first || p.sources!=q.sources || p.circular!=q.circular ||
            p.total!=q.total || p.total2!=q.total2 || p.count!=q.count || p.count2!=q.count2 ||
            !sketchUVNear(p.point,q.point) || !sketchUVNear(p.second,q.second) ||
            !sketchNumNear(p.angle,q.angle)) return false;
    }
    return true;
}
std::string constraintIdsText(const std::vector<int>& ids) {
    std::string out;
    for (int id:ids) { if (!out.empty()) out+=", "; out+="#"+std::to_string(id); }
    return out;
}
void requireConstraintOk(const rad3d::constraints::Result& r,const char* fallback) {
    if (r.ok()) return;
    std::string msg = r.message.empty() ? fallback : r.message;
    if (!r.involved.empty() &&
        msg.find("#" + std::to_string(r.involved.front())) == std::string::npos)
        msg += "（冲突/相关约束 id: " + constraintIdsText(r.involved) + "）";
    throw std::runtime_error(msg);
}
} // namespace

extern "C" rad3d_session* rad3d_sketch_next(const rad3d_session* source,uint64_t revision,const char* json) {
    using namespace rad3d;
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        if (!json || !*json) throw std::invalid_argument("草图命令 JSON 为空");
        rapidjson::Document command;
        command.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag|
                      rapidjson::kParseFullPrecisionFlag>(json);
        if (command.HasParseError() || !command.IsObject() || !command.HasMember("action") ||
            !command["action"].IsString()) throw std::invalid_argument("无效的草图操作（JSON 解析失败或非对象/action 非字符串）");
        const std::string action(command["action"].GetString(),command["action"].GetStringLength());
        next=std::make_unique<rad3d_session>(source->forkModel());
        auto& doc=next->document;
        if (action=="put" || action=="reshape") {
            auto sketch=readSketchJSON(command);
            readSketchSupport(command,sketch);
            std::string supportReason;
            if (!doc.bindSketchSupport(sketch,supportReason))
                throw std::invalid_argument(supportReason);
            if (sketch.id) sketch_tools::syncPatterns(sketch,&doc.sketch(sketch.id));
            if (action=="reshape") {
                sketch.visible=doc.sketch(sketch.id).visible;
                const auto checked=constraints::check(sketch);
                if (!checked.ok()) {
                    std::string msg="与已有约束冲突（约束校验失败";
                    if (!checked.involved.empty()) msg+="，冲突约束 id: "+constraintIdsText(checked.involved);
                    msg+="）";
                    if (!checked.message.empty()) msg+="："+checked.message;
                    throw std::invalid_argument(msg);
                }
            }
            std::string reason;
            if (!doc.replaceSketch(sketch,action=="reshape" || !sketch.patterns.empty(),reason))
                throw std::runtime_error(reason.empty()?"草图替换失败":reason);
        } else {
            const int id=jsonInt(command,"id",-1);
            if (action=="delete") {
                const bool referenced=std::ranges::any_of(doc.featureHistory().list,[&](const Feature& f) {
                    return (f.kind==FeatureKind::SketchForm && f.sketchId==id) ||
                        ((f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) && (f.sketchId==id || f.sketchIdB==id));
                });
                if (referenced) throw std::invalid_argument("草图已用于建模，不能单独删除");
                doc.removeSketch(id,true);
            } else if (action=="copy") {
                doc.copySketch(id,true);
            } else {
                const Sketch originalSketch=doc.sketch(id);
                Sketch sketch=originalSketch;
                if (action=="rename") {
                    if (!command.HasMember("name") || !command["name"].IsString())
                        throw std::invalid_argument("缺少草图名称 name");
                    sketch.name=sketchWide(command["name"]);
                } else if (action=="visibility") {
                    sketch.visible=jsonBool(command,"visible",true);
                } else if (action=="constraint") {
                    const auto& record=jsonObject(command,"constraint");
                    Constraint constraint=readConstraintJSON(record);
                    requireConstraintOk(constraints::add(sketch,constraint),"添加约束失败：与现有约束冲突");
                } else if (action=="removeConstraint") {
                    if (!command.HasMember("constraintId") || !command["constraintId"].IsInt())
                        throw std::invalid_argument("缺少整数约束编号 constraintId");
                    const int constraintId=command["constraintId"].GetInt();
                    if (!std::erase_if(sketch.constraints,[&](const Constraint& c){ return c.id==constraintId; }))
                        throw std::invalid_argument("约束不存在");
                } else if (action=="dimension") {
                    const int contour=jsonInt(command,"contour");
                    const int edge=jsonInt(command,"edge");
                    const double value=jsonDouble(command,"value");
                    if (contour<0 || contour>=int(sketch.profiles.size()))
                        throw std::invalid_argument("草图轮廓不存在");
                    const Profile& profile=sketch.profiles[size_t(contour)];
                    const ConstraintKind kind=profile.radius>0 ? ConstraintKind::Radius : ConstraintKind::Length;
                    const int targetEdge=profile.radius>0 ? 0 : edge;
                    const auto existing=std::find_if(sketch.constraints.begin(),sketch.constraints.end(),
                        [&](const Constraint& c) {
                            return c.kind==kind && c.a.contour==contour &&
                                   (kind==ConstraintKind::Radius || c.edge==targetEdge);
                        });
                    if (existing==sketch.constraints.end()) {
                        // First apply the profile-aware resize (a rectangle stays
                        // a rectangle, an arc keeps its endpoints), then record
                        // the dimension as a driving constraint.
                        requireConstraintOk(constraints::editDimension(sketch,contour,targetEdge,value),
                                            "尺寸修改与现有约束冲突");
                        Constraint constraint;
                        constraint.kind=kind;
                        constraint.a.contour=contour;
                        constraint.edge=targetEdge;
                        constraint.value=value;
                        requireConstraintOk(constraints::add(sketch,constraint),"添加驱动尺寸约束失败");
                    } else {
                        requireConstraintOk(constraints::editDimension(sketch,contour,targetEdge,value),
                                            "尺寸修改与现有约束冲突");
                    }
                } else if (action=="move") {
                    requireConstraintOk(constraints::editPoint(sketch,jsonInt(command,"contour"),
                        jsonInt(command,"vertex"),UV{jsonDouble(command,"u"),jsonDouble(command,"v")}),
                        "移动点与现有约束冲突，已保持原几何不变");
                } else if (action=="movePoints") {
                    const auto& points=jsonArray(command,"points");
                    if (points.Empty() || points.Size()>10000)
                        throw std::invalid_argument("移动点列表为空或过大");
                    std::vector<constraints::PointMove> moves;
                    moves.reserve(points.Size());
                    for (const auto& item:points.GetArray()) {
                        if (!item.IsObject()) throw std::invalid_argument("无效的点移动记录（须为对象）");
                        constraints::PointMove m;
                        m.contour=jsonInt(item,"contour");
                        m.vertex=jsonInt(item,"vertex");
                        m.position={jsonDouble(item,"u"),jsonDouble(item,"v")};
                        moves.push_back(m);
                    }
                    // 单次同步多点求解：失败不改 sketch，成功一次提交一次撤销。
                    requireConstraintOk(constraints::movePoints(sketch,moves),"多点移动失败，已保持原几何不变");
                } else if (action=="trim" || action=="rotate" || action=="offset" || action=="mirror" ||
                           action=="linearPattern" || action=="circularPattern" || action=="offsetEdge") {
                    if (action=="trim" && !command.HasMember("path") && (!command.HasMember("u") || !command["u"].IsNumber() ||
                                            !command.HasMember("v") || !command["v"].IsNumber()))
                        throw std::invalid_argument("缺少修剪位置");
                    sketch_tools::Request req{action};
                    if (action=="trim" && command.HasMember("path")) {
                        auto& path=jsonArray(command,"path");
                        if (!path.IsArray() || path.Size()<2 || path.Size()>2048) throw std::invalid_argument("修剪笔迹长度无效");
                        for (auto& point:path.GetArray()) req.path.push_back(jsonUV(point));
                    } else for (const auto& item:jsonArray(command,"contours").GetArray()) {
                        if (!item.IsInt()) throw std::invalid_argument("无效轮廓编号");
                        req.contours.push_back(item.GetInt());
                    }
                    req.edge=jsonInt(command,"edge",-1);
                    req.count=jsonInt(command,"count");
                    req.total=jsonBool(command,"total");
                    req.total2=jsonBool(command,"total2");
                    req.count2=jsonInt(command,"count2",1);
                    req.second={jsonDouble(command,"u2"),jsonDouble(command,"v2")};
                    req.linked=jsonBool(command,"linked");
                    req.patternId=jsonInt(command,"patternId");
                    req.point={jsonDouble(command,"u"),jsonDouble(command,"v")};
                    req.value=jsonDouble(command,"value");
                    sketch_tools::apply(sketch,req);
                } else if (action=="extend") {
                    int ci=-1;
                    if (command.HasMember("contours") && !command["contours"].IsNull()) {
                        const auto& cs=command["contours"];
                        if (!cs.IsArray() || cs.Empty() || !cs[0].IsInt())
                            throw std::invalid_argument("延伸 contours 必须为非空整数数组");
                        ci=cs[0].GetInt();
                    } else ci=jsonInt(command,"contour",-1);
                    if (ci<0 || ci>=int(sketch.profiles.size()))
                        throw std::invalid_argument("延伸目标轮廓不存在或超出范围");
                    int edge=0;
                    bool extendEnd=true;
                    if (command.HasMember("vertex") && !command["vertex"].IsNull()) {
                        if (!command["vertex"].IsInt()) throw std::invalid_argument("延伸 vertex 必须为整数");
                        const Profile& p=sketch.profiles[size_t(ci)];
                        if (p.closed()) throw std::invalid_argument("仅开放轮廓支持按端点延伸");
                        if (p.chain.empty()) throw std::invalid_argument("开放轮廓没有可延伸的线段");
                        const int v=command["vertex"].GetInt();
                        if (v==0) { edge=0; extendEnd=false; }
                        else if (v==int(p.chain.size())) { edge=int(p.chain.size())-1; extendEnd=true; }
                        else throw std::invalid_argument("延伸 vertex 仅支持开放轮廓首端点 0 或末端点 "+
                            std::to_string(p.chain.size()));
                    } else if (command.HasMember("edge") && !command["edge"].IsNull()) {
                        edge=jsonInt(command,"edge");
                        extendEnd=jsonBool(command,"extendEnd",true);
                    } else throw std::invalid_argument("缺少延伸目标参数（请提供 vertex 或 edge）");
                    sketch_tools::extendLine(sketch,ci,edge,extendEnd);
                    const auto extCheck=constraints::check(sketch);
                    if (!extCheck.ok())
                        throw std::invalid_argument("延伸结果与已有约束冲突（冲突约束 id: "+
                            constraintIdsText(extCheck.involved)+"）："+extCheck.message);
                } else if (action=="arcDimension") {
                    const int contour=jsonInt(command,"contour",-1);
                    const int edge=jsonInt(command,"edge",-1);
                    const double value=jsonDouble(command,"value");
                    if (!command.HasMember("field") || !command["field"].IsString())
                        throw std::invalid_argument("arcDimension 缺少字符串 field（radius / sweep / arcLength）");
                    const std::string field(command["field"].GetString(),command["field"].GetStringLength());
                    constraints::ArcDimension mode;
                    if (field=="radius") mode=constraints::ArcDimension::Radius;
                    else if (field=="sweep") mode=constraints::ArcDimension::Sweep;
                    else if (field=="arcLength") mode=constraints::ArcDimension::ArcLength;
                    else throw std::invalid_argument("未知圆弧尺寸 field（须为 radius、sweep 或 arcLength）: "+field);
                    requireConstraintOk(constraints::editArcDimension(sketch,contour,edge,mode,value),
                                        "圆弧尺寸修改与现有约束冲突");
                } else if (action=="lineDirection") {
                    const int contour=jsonInt(command,"contour",-1);
                    const int edge=jsonInt(command,"edge",-1);
                    const double value=jsonDouble(command,"value");
                    requireConstraintOk(constraints::editLineDirection(sketch,contour,edge,value),
                                        "直线方向角修改与现有约束冲突");
                } else if (action=="unlinkPattern") {
                    sketch_tools::unlink(sketch,jsonInt(command,"patternId"));
                } else if (action=="erase") {
                    auto requireContour=[&](int contour) -> const Profile& {
                        if (contour<0 || contour>=int(sketch.profiles.size()))
                            throw std::invalid_argument("删除目标轮廓超出范围");
                        return sketch.profiles[size_t(contour)];
                    };
                    if (command.HasMember("picks") && !command["picks"].IsNull()) {
                        const auto& picks=command["picks"];
                        if (!picks.IsArray()) throw std::invalid_argument("删除选择 picks 必须为数组");
                        if (picks.Empty()) throw std::invalid_argument("请选择要删除的图元（picks 不能为空）");
                        if (picks.Size()>10000) throw std::invalid_argument("删除选择数量过大");
                        std::vector<std::pair<int,int>> elements;
                        elements.reserve(picks.Size());
                        for (const auto& item:picks.GetArray()) {
                            if (!item.IsObject()) throw std::invalid_argument("无效的删除选择（须为对象）");
                            const std::string kind=jsonString(item,"kind");
                            const int contour=jsonInt(item,"contour",-1);
                            const int index=jsonInt(item,"index",-1);
                            const Profile& p=requireContour(contour);
                            if (kind=="circle") {
                                if (!(p.radius>0)) throw std::invalid_argument("删除目标轮廓不是圆");
                                elements.push_back({contour,0});
                            } else if (kind=="edge") {
                                if (p.standalonePoint || p.radius>0 || p.ellipse ||
                                    index<0 || index>=int(p.chain.size()))
                                    throw std::invalid_argument("删除目标边编号超出范围或不是线段");
                                elements.push_back({contour,index});
                            } else if (kind=="vertex" && index==0 && p.standalonePoint) {
                                elements.push_back({contour,0});
                            } else throw std::invalid_argument("请选择独立点、边或圆");
                        }
                        constraints::eraseSelection(sketch,elements);
                    } else {
                        const int contour=jsonInt(command,"contour",-1);
                        const Profile& p=requireContour(contour);
                        const bool whole=p.radius>0 || p.ellipse.has_value() || p.standalonePoint;
                        const int edge=jsonInt(command,"edge",whole?0:-1);
                        if (whole) {
                            if (edge!=0) throw std::invalid_argument("圆或独立点删除的 edge 编号须为 0");
                        } else if (edge<0 || edge>=int(p.chain.size())) {
                            throw std::invalid_argument("删除目标边不存在或超出范围");
                        }
                        constraints::eraseElement(sketch,contour,edge);
                    }
                } else if (action=="rebuild") {
                    std::string reason;
                    if (!doc.rebuildFeatureHistory(reason))
                        throw std::runtime_error(reason.empty()?"特征历史重建失败":reason);
                    return;
                } else throw std::invalid_argument("未知草图操作: "+action);
                std::string reason;
                if (action!="linearPattern" && action!="circularPattern" && action!="unlinkPattern") {
                    sketch_tools::syncPatterns(sketch,&doc.sketch(id));
                    if (!sketch.patterns.empty() && !constraints::check(sketch).ok())
                        throw std::invalid_argument("阵列与约束冲突，已取消本次草图修改");
                }
                // 通用防无变化提交保护：无差异时返回未提交的候选 session（revision/撤销栈不变）。
                if (sameSketchEquivalent(sketch,originalSketch)) return;
                if (!doc.replaceSketch(sketch,true,reason))
                    throw std::runtime_error(reason.empty()?"草图更新失败":reason);
            }
        }
    });
    return failed ? nullptr : next.release();
}

static thread_local std::optional<rad3d::tx::Code> formOutcome;
std::optional<rad3d::tx::Code> rad3d::tx::lastFormTransaction() { return formOutcome; }

namespace {
// Route only the proven legacy subset. Never retry a rejected transaction
// through the general legacy path.
bool simpleExtrusion(const rad3d::Document& d,const rad3d::SketchFeatureRequest& request) {
    const auto& s=request.sketch;
    if (request.operation!=rad3d::FeatureOp::NewBody || request.form || request.reverse ||
        request.targetBodyId || !d.bodies().empty() || d.hasFeatureHistory() || d.sketches().size()!=1 ||
        !d.sketch(s.id).visible || s.support.faceBound() || !s.constraints.empty() ||
        !s.patterns.empty() || s.profiles.size()!=1 || s.plane.normal.z!=1 ||
        s.plane.right.x!=1 || s.plane.origin.z!=0) return false;
    auto& p=s.profiles.front();
    if (p.chain.size()!=4 || !p.closed() || p.construction || p.ellipse || p.radius ||
        p.standalonePoint || p.guideIsIncircle) return false;
    for (auto& e:p.chain) if (e.through || e.restart || e.splineLike()) return false;
    auto a=p.start,b=p.chain[0].end,c=p.chain[1].end,d4=p.chain[2].end;
    // Retain legacy handling outside the numerical range of the fixed
    // absolute volume check, especially for translated or very large shapes.
    double span=std::max({std::abs(a.u),std::abs(a.v),std::abs(c.u),std::abs(c.v),
                          std::abs(s.plane.origin.x),std::abs(s.plane.origin.y),std::abs(request.extent)});
    if (span*span*span*128*std::numeric_limits<double>::epsilon()>1e-5) return false;
    return a.u<b.u && a.v==b.v && b.u==c.u && b.v<c.v && c.v==d4.v && d4.u==a.u &&
           p.chain[3].end.u==a.u && p.chain[3].end.v==a.v;
}
void formIndependent(rad3d::Document& fork,const rad3d::SketchFeatureRequest& r) {
    using namespace rad3d::tx;
    Engine engine(fork,{1,r.sketch.id,0,true,false});
    auto q=engine.offer(Op::Extrude);
    auto encoding=r.cell.empty()?Encoding::WholeSketch:Encoding::Cell;
    Plan plan{1,q.ticket,{{Op::Extrude,"body",Extrude{r.extent,encoding}}}};
    auto fail=[](Error e) {
        formOutcome=e.code;
        if (e.code==Code::Stale) throw std::invalid_argument("工程已更新，请重新确认");
        if (e.code==Code::Allocation || e.code==Code::History || e.code==Code::Limit || e.code==Code::Timeout)
            throw std::runtime_error("拉伸超出资源限制，未更改工程");
        throw std::invalid_argument("无法拉伸，请检查草图和距离");
    };
    if (q.error) fail(q.error);
    auto proposal=engine.preview(q,plan);
    if (proposal.error) fail(proposal.error);
    auto result=engine.confirm(proposal.diff);
    if (result.error) fail(result.error);
    formOutcome=Code::Ok;
}
}

extern "C" rad3d_session* rad3d_sketch_form(const rad3d_session* source,uint64_t revision,
                                              int sketchId,int operation,int form,double amount,
                                              int reverse,int targetBody) {
    return rad3d_sketch_form_region(source,revision,sketchId,operation,form,amount,reverse,targetBody,-1);
}

extern "C" rad3d_session* rad3d_sketch_form_region(const rad3d_session* source,uint64_t revision,
                                              int sketchId,int operation,int form,double amount,
                                              int reverse,int targetBody,int contour) {
    using namespace rad3d;
    formOutcome.reset();
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        if (operation<0 || operation>3) throw std::invalid_argument("未知草图成型操作");
        if (form<0 || form>2) throw std::invalid_argument("未知成型方式");
        if (!std::isfinite(amount) || std::abs(amount)>100000 || std::abs(amount)<1e-7)
            throw std::invalid_argument("请输入有效的成型距离");
        next=std::make_unique<rad3d_session>(source->forkModel());
        auto& doc=next->document;
        SketchFeatureRequest request;
        request.sketch=doc.sketch(sketchId);
        if (contour != -1) {
            const auto analysis=regions::analyze(request.sketch.profiles);
            request.cell=analysis.cell(contour);
            if (request.cell.empty()) {
                const auto selection=regions::selectCell(analysis,contour);
                throw std::invalid_argument(selection.reason.empty()
                    ? "无法识别封闭选区，请检查轮廓并重新选择" : selection.reason);
            }
        }
        request.sketch.visible=true;
        request.keepSketchVisible=true;
        request.operation=FeatureOp(operation);
        request.form=form;
        request.extent=operation==2 ? -std::abs(amount) : amount;
        request.reverse=reverse!=0;
        request.targetBodyId=targetBody;
        request.name=L"实体 "+std::to_wstring(doc.nextBodyId());
        if (simpleExtrusion(doc,request)) formIndependent(doc,request);
        else doc.applySketchFeature(request);
    });
    return failed ? nullptr : next.release();
}

extern "C" rad3d_session* rad3d_loft_next(const rad3d_session* source,uint64_t revision,
    int sketchA,int profileA,int sketchB,int profileB) {
    using namespace rad3d;
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        next=std::make_unique<rad3d_session>(source->forkModel());
        next->document.applyLoftFeature(sketchA,profileA,sketchB,profileB);
    });
    return failed ? nullptr : next.release();
}

extern "C" rad3d_session* rad3d_sweep_next(const rad3d_session* source,uint64_t revision,
    int sketchA,int profileA,int sketchB,int profileB) {
    using namespace rad3d;
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        next=std::make_unique<rad3d_session>(source->forkModel());
        next->document.applySweepFeature(sketchA,profileA,sketchB,profileB);
    });
    return failed ? nullptr : next.release();
}
