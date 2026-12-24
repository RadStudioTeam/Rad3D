#include <rad3d/regions.hpp>
#include <rad3d/c_api.h>
#include "../sketch/edit_tools.hpp"
#include "../sketch/pattern_json.hpp"
#include <rad3d/document.hpp>
#include <rad3d/constraints.hpp>
#include <rad3d/files.hpp>
#include <rad3d/solid.hpp>
#include "../geometry/occt_display.hpp"
#include "../geometry/spline_curve.hpp"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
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
#include <numbers>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <vector>

struct rad3d_session {
    rad3d::Document document;
    int stage = 0;
    double length{}, width{}, height{}, x{}, y{}, holeRadius{}, fillet{};
};
static thread_local std::string error;
template<class F> static int guard(F&& fn) {
    try { error.clear(); fn(); return 0; }
    catch (const std::exception& e) { error = e.what(); return 1; }
    catch (...) { error = "Unknown Rad3D error"; return 1; }
}

extern "C" rad3d_session* rad3d_session_create() {
    try { return new rad3d_session; } catch (...) { error = "Unable to create session"; return nullptr; }
}
extern "C" void rad3d_session_destroy(rad3d_session* s) { delete s; }
extern "C" const char* rad3d_last_error() { return error.c_str(); }
extern "C" uint64_t rad3d_revision(const rad3d_session* s) { return s ? s->document.revision() : 0; }
extern "C" int rad3d_body_count(const rad3d_session* s) { return s ? static_cast<int>(s->document.bodies().size()) : 0; }
extern "C" int rad3d_volume_mm3(const rad3d_session* s, double* result) {
    return guard([&] {
        if (!s || !result) throw std::invalid_argument("Session and output are required");
        double volume = 0;
        for (const auto& body : s->document.bodies())
            volume += body.solid.metrics().volume_mm3;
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
                        BRepAdaptor_Surface surface(face);
                        if (surface.GetType()==GeomAbs_Plane) {
                            auto plane=surface.Plane();
                            plane.Location().Coord(metric.position[0],metric.position[1],metric.position[2]);
                            auto normal=plane.Axis().Direction();
                            if (face.Orientation()==TopAbs_REVERSED) normal.Reverse();
                            normal.Coord(metric.normal[0],metric.normal[1],metric.normal[2]);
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
    if (!s) { error = "Null session"; return 1; }
    return guard([&] {
        if (s->length>0) throw std::invalid_argument("Plate editing in progress");
        s->document.add(L"Mounting plate", rad3d::Solid::mounting_plate());
    });
}
extern "C" int rad3d_undo(rad3d_session* s) {
    if (!s) { error = "Null session"; return 1; }
    return guard([&] {
        if (!s->document.canUndo()) return;
        s->document.undo();
        if (s->stage > 0) --s->stage;
    });
}
extern "C" int rad3d_redo(rad3d_session* s) {
    if (!s) { error = "Null session"; return 1; }
    return guard([&] {
        if (!s->document.canRedo()) return;
        s->document.redo();
        if (s->length > 0) ++s->stage;
    });
}
extern "C" int rad3d_plate_stage(const rad3d_session* s) { return s ? s->stage : 0; }
extern "C" int rad3d_can_redo(const rad3d_session* s) { return s && s->document.canRedo(); }

extern "C" rad3d_session* rad3d_plate_next(const rad3d_session* source, uint64_t base,
                                           int action, double a, double b, double c) {
    std::unique_ptr<rad3d_session> next;
    int failed = guard([&] {
        if (!source || source->document.revision()!=base)
            throw std::invalid_argument("工程已更新，请重新确认");
        next = std::make_unique<rad3d_session>(*source);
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
extern "C" int rad3d_can_undo(const rad3d_session* s) { return s && s->document.canUndo(); }
extern "C" int rad3d_plate_values(const rad3d_session* s, double values[7]) {
    if (!s || !values || !s->stage) return 0;
    double p[]={s->length,s->width,s->height,s->x,s->y,2*s->holeRadius,s->fillet};
    int n=s->stage==1 ? 3 : (s->stage==2 ? 6 : 7);
    std::copy_n(p,n,values);
    return n;
}

namespace {
constexpr rad3d::ToolKind editorTools[] = {
    rad3d::ToolKind::Fillet,rad3d::ToolKind::Chamfer,rad3d::ToolKind::Shell,
    rad3d::ToolKind::Move,rad3d::ToolKind::Copy,rad3d::ToolKind::Rotate,
    rad3d::ToolKind::Mirror,rad3d::ToolKind::Linear};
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
        next=std::make_unique<rad3d_session>(*source);
        auto& doc=next->document;
        const int op=e.operation;
        if (op==R3_UNDO || op==R3_REDO) {
            if (op==R3_UNDO && doc.canUndo()) doc.undo();
            else if (op==R3_REDO && doc.canRedo()) doc.redo();
            else throw std::invalid_argument("没有可恢复的操作");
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
            if (f.kind==FeatureKind::SketchForm && !f.form && f.operation!=FeatureOp::ThroughCut)
                f.extent=f.operation==FeatureOp::CutDepth ? -std::abs(e.amount) : e.amount;
            else if (f.kind==FeatureKind::ToolApply &&
                    (f.tool.kind==ToolKind::Fillet || f.tool.kind==ToolKind::Chamfer ||
                     f.tool.kind==ToolKind::PushPull)) f.tool.value=e.amount;
            else throw std::invalid_argument("此特征不支持数值修改");
            std::string reason;
            if (!doc.updateFeature(f.id,f,reason)) throw std::runtime_error(reason);
        } else if (op==R3_HIDE) doc.toggle(e.body);
        else if (op>=R3_UNION && op<=R3_INTERSECT) {
            doc.combine(e.body,e.face,BooleanOp(op-R3_UNION),e.copies!=0);
            // A boolean becomes the next recipe's base. Undo restores the previous recipe.
            doc.setFeatureHistory({});
        } else throw std::invalid_argument("未知操作");
    });
    return failed ? nullptr : next.release();
}

static auto projectPath(const char* path) {
    if (!path || !*path) throw std::invalid_argument("Missing project path");
    auto p=std::filesystem::u8path(path);
    if (p.extension()!=".rad3d") throw std::invalid_argument("Expected .rad3d project");
    return p;
}

extern "C" int rad3d_save_project(const rad3d_session* s,const char* path,int create,uint64_t revision) {
    return guard([&] {
        double values[7];
        int n=rad3d_plate_values(s,values);
        if (!s || (s->document.bodies().empty() && s->document.sketches().empty())) throw std::invalid_argument("请先创建实体或草图");
        rad3d::files::SaveOptions options;
        options.plate.assign(values,values+n);
        options.mustNotExist=create!=0;
        if (!create) {
            options.expectedDocumentId=s->document.documentId();
            options.expectedRevision=revision;
        }
        rad3d::files::save(s->document,projectPath(path),options);
    });
}

extern "C" rad3d_session* rad3d_open_project(const char* path) {
    std::unique_ptr<rad3d_session> result;
    int failed=guard([&] {
        std::vector<double> p;
        int schema=0;
        auto doc=rad3d::files::open(projectPath(path),&schema,&p);
        // files::open already validates the upper schema bound and required features.
        if (schema>=7 && p.empty() &&
            (!doc.bodies().empty() || !doc.sketches().empty()) &&
            std::ranges::none_of(doc.bodies(), [](const auto& b){ return b.solid.isMesh(); })) {
            result=std::make_unique<rad3d_session>();
            result->document=std::move(doc);
            return;
        }
        if (schema!=7 || p.empty() || doc.bodies().size()!=1 || !doc.bodies()[0].visible ||
            doc.bodies()[0].solid.isMesh() || !doc.sketches().empty() || doc.hasFeatureHistory())
            throw std::invalid_argument("仅支持本地安装板模板工程");
        auto m=doc.bodies()[0].solid.metrics();
        const int stage=p.size()==3 ? 1 : (p.size()==6 ? 2 : 3);
        p.resize(7);
        const auto r=p[5]/2, f=p[6];
        const double area=p[0]*p[1]-std::numbers::pi*r*r-(4-std::numbers::pi)*f*f;
        if (m.solid_count!=1 || !(area>0) || !(std::abs(m.volume_mm3/(area*p[2])-1)<1e-6) ||
            (stage>=2 && std::min({p[3],p[4],p[0]-p[3],p[1]-p[4]})<=r) ||
            2*f>=std::min(p[0],p[1]))
            throw std::runtime_error("安装板参数与实体不一致");
        for (int i=0;i<3;++i)
            if (!(std::abs(m.size_mm[i]-p[i])<1e-5)) throw std::runtime_error("工程尺寸不一致");
        result=std::make_unique<rad3d_session>(rad3d_session{
            std::move(doc),stage,p[0],p[1],p[2],p[3],p[4],r,f});
    });
    return failed ? nullptr : result.release();
}

extern "C" rad3d_session* rad3d_import_step(const rad3d_session* source,
                                            uint64_t revision, const char* path) {
    std::unique_ptr<rad3d_session> result;
    int failed=guard([&] {
        if (!source || !path || !*path) throw std::invalid_argument("Session and STEP path are required");
        if (source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        auto input=std::filesystem::u8path(path);
        std::string ext=input.extension().string();
        std::ranges::transform(ext,ext.begin(),[](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (ext!=".step" && ext!=".stp") throw std::invalid_argument("请选择 .step 或 .stp 文件");
        result=std::make_unique<rad3d_session>(*source);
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
        auto input=std::filesystem::u8path(path);
        std::string ext=input.extension().string();
        std::ranges::transform(ext,ext.begin(),[](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        if (ext!=".stl") throw std::invalid_argument("请选择 .stl 文件");
        result=std::make_unique<rad3d_session>(*source);
        rad3d::files::importFile(result->document,input,1);
    });
    return failed ? nullptr : result.release();
}

extern "C" int rad3d_export(rad3d_session* s, const char* path, int format) {
    if (!s || !path) { error = "Session and path are required"; return 1; }
    return guard([&] {
        if (format != 1 && format != 2) throw std::invalid_argument("Unsupported export format");
        auto target=std::filesystem::u8path(path);
        if (target.extension()!=(format==1 ? ".step" : ".stl"))
            throw std::invalid_argument("Export extension does not match format");
        rad3d::files::exportFile(s->document, target, 0, true);
        if (s->document.bodies().size()!=1) return;
        auto original=s->document.bodies().front().solid.metrics();
        std::ifstream input(target,std::ios::binary);
        if (format==1) {
            auto parts=rad3d::Solid::importStep(input);
            if (parts.size()!=1) throw std::runtime_error("STEP 实体数不一致");
            auto m=parts.front().metrics();
            if (!(std::abs(m.volume_mm3/original.volume_mm3-1)<=0.001))
                throw std::runtime_error("STEP 体积校验失败");
            for (int i=0;i<3;++i)
                if (!(std::abs(m.size_mm[i]-original.size_mm[i])<=0.01))
                    throw std::runtime_error("STEP 尺寸校验失败");
        } else {
            using Vertex=std::array<double,3>;
            std::map<std::pair<Vertex,Vertex>,int> directed;
            auto triangles=rad3d::Solid::readMesh(input).meshTriangles();
            Vertex low{},high{};
            bool first=true;
            for (const auto& tri : triangles) {
                for (int i=0;i<3;++i) {
                    auto p=tri[i],q=tri[(i+1)%3];
                    Vertex a{p.x,p.y,p.z},b{q.x,q.y,q.z};
                    if (a==b || ++directed[{a,b}]!=1) throw std::runtime_error("STL 面方向或边无效");
                    if (first) { low=high=a; first=false; }
                    for (int k=0;k<3;++k) {
                        low[k]=std::min(low[k],a[k]);
                        high[k]=std::max(high[k],a[k]);
                    }
                }
            }
            if (first) throw std::runtime_error("STL 没有三角面");
            for (const auto& [edge,count] : directed)
                if (!directed.contains({edge.second,edge.first})) throw std::runtime_error("STL 网格未闭合");
            for (int i=0;i<3;++i)
                if (!(std::abs(high[i]-low[i]-original.size_mm[i])<=0.1))
                    throw std::runtime_error("STL 尺寸校验失败");
        }
    });
}

namespace {
thread_local std::string sketchJsonBuffer;

std::string sketchUtf8(const std::wstring& text) {
    const auto value=std::filesystem::path(text).u8string();
    return {value.begin(),value.end()};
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
double jsonDouble(const rapidjson::Value& object,const char* key,double fallback=0) {
    if (!object.IsObject() || !object.HasMember(key) || object[key].IsNull()) return fallback;
    const auto& value=object[key];
    if (!value.IsNumber() || !std::isfinite(value.GetDouble()))
        throw std::invalid_argument(std::string("Expected finite numeric field: ")+key);
    return value.GetDouble();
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
        throw std::invalid_argument("Expected a two-number sketch coordinate");
    const double u=value[0].GetDouble(), v=value[1].GetDouble();
    if (!std::isfinite(u) || !std::isfinite(v)) throw std::invalid_argument("Nonfinite sketch coordinate");
    return {u,v};
}
rad3d::Point jsonPoint(const rapidjson::Value& value) {
    if (!value.IsArray() || value.Size()!=3 || !value[0].IsNumber() || !value[1].IsNumber() ||
        !value[2].IsNumber()) throw std::invalid_argument("Expected a three-number vector");
    const double x=value[0].GetDouble(), y=value[1].GetDouble(), z=value[2].GetDouble();
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        throw std::invalid_argument("Nonfinite vector");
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
}

extern "C" int rad3d_spline_samples_v2(const double* uv,int count,const double* handles,int handleCount,
                                       int kind,int perSpan,double* out,int capacity) {
    using namespace rad3d;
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

extern "C" const char* rad3d_sketches_json(const rad3d_session* s) {
    sketchJsonBuffer.clear();
    if (!s) { error="Null session"; return nullptr; }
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
            w.Key("profiles"); w.StartArray();
            for (const auto& profile:sketch.profiles) {
                w.StartObject();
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
            w.Key("constraints"); w.StartArray();
            for (const auto& constraint:sketch.constraints) writeConstraint(w,constraint);
            w.EndArray();
            if (sketch.profiles.size()>1) {
                auto hierarchy=rad3d::regions::analyze(sketch.profiles);
                if (hierarchy.ok()) {
                    w.Key("parents"); w.StartArray();
                    for (int parent:hierarchy.parents) w.Int(parent);
                    w.EndArray();
                }
            }
            rad3d::sketch_tools::writePatterns(w,sketch);
            {
                // Editor state cues. These are derived read-only diagnostics,
                // not document fields: the core analyzer stays authoritative.
                const auto analysis=rad3d::constraints::analyze(sketch);
                w.Key("remainingDof"); w.Int(analysis.remainingDof);
                w.Key("overConstrained"); w.Bool(analysis.overConstrained);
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
    } catch (const std::exception& e) {
        error=e.what();
        return nullptr;
    } catch (...) {
        error="Unable to serialize sketches";
        return nullptr;
    }
}

extern "C" rad3d_session* rad3d_sketch_next(const rad3d_session* source,uint64_t revision,const char* json) {
    using namespace rad3d;
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        if (!json || !*json) throw std::invalid_argument("Missing sketch command");
        rapidjson::Document command;
        command.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag|
                      rapidjson::kParseFullPrecisionFlag>(json);
        if (command.HasParseError() || !command.IsObject() || !command.HasMember("action") ||
            !command["action"].IsString()) throw std::invalid_argument("无效的草图操作");
        const std::string action(command["action"].GetString(),command["action"].GetStringLength());
        next=std::make_unique<rad3d_session>(*source);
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
                if (!constraints::check(sketch).ok())
                    throw std::invalid_argument("与已有约束冲突，请修改数值或解除约束");
            }
            std::string reason;
            if (!doc.replaceSketch(sketch,action=="reshape" || !sketch.patterns.empty(),reason)) throw std::runtime_error(reason);
        } else {
            const int id=jsonInt(command,"id");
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
                Sketch sketch=doc.sketch(id);
                if (action=="rename") {
                    if (!command.HasMember("name") || !command["name"].IsString())
                        throw std::invalid_argument("Missing sketch name");
                    sketch.name=sketchWide(command["name"]);
                } else if (action=="visibility") {
                    sketch.visible=jsonBool(command,"visible",true);
                } else if (action=="constraint") {
                    const auto& record=jsonObject(command,"constraint");
                    Constraint constraint=readConstraintJSON(record);
                    const auto result=constraints::add(sketch,constraint);
                    if (!result.ok()) throw std::runtime_error(result.message);
                } else if (action=="removeConstraint") {
                    if (!command.HasMember("constraintId") || !command["constraintId"].IsInt())
                        throw std::invalid_argument("Missing constraint id");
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
                        // the dimension as a driving constraint.  Adding the
                        // constraint before resizing would let the solver move
                        // only one edge and turn an unconstrained rectangle
                        // into a trapezoid.
                        const auto resized=constraints::editDimension(
                            sketch,contour,targetEdge,value);
                        if (!resized.ok()) throw std::runtime_error(resized.message);
                        Constraint constraint;
                        constraint.kind=kind;
                        constraint.a.contour=contour;
                        constraint.edge=targetEdge;
                        constraint.value=value;
                        const auto result=constraints::add(sketch,constraint);
                        if (!result.ok()) throw std::runtime_error(result.message);
                    } else {
                        const auto result=constraints::editDimension(sketch,contour,targetEdge,value);
                        if (!result.ok()) throw std::runtime_error(result.message);
                    }
                } else if (action=="move") {
                    const auto result=constraints::editPoint(sketch,jsonInt(command,"contour"),
                        jsonInt(command,"vertex"),UV{jsonDouble(command,"u"),jsonDouble(command,"v")});
                    if (!result.ok()) throw std::runtime_error(result.message);
                } else if (action=="trim" || action=="rotate" || action=="offset" || action=="mirror" ||
                           action=="linearPattern" || action=="circularPattern" || action=="offsetEdge") {
                    if (action=="trim" && !command.HasMember("path") && (!command.HasMember("u") || !command["u"].IsNumber() ||
                                            !command.HasMember("v") || !command["v"].IsNumber()))
                        throw std::invalid_argument("缺少修剪位置");
                    sketch_tools::Request req{action};
                    if (action=="trim" && command.HasMember("path")) {
                        auto& path=jsonArray(command,"path");
                        if (path.Size()<2 || path.Size()>2048) throw std::invalid_argument("修剪笔迹长度无效");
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
                } else if (action=="unlinkPattern") {
                    sketch_tools::unlink(sketch,jsonInt(command,"patternId"));
                } else if (action=="erase") {
                    if (command.HasMember("picks") && !command["picks"].IsNull()) {
                        std::vector<std::pair<int,int>> elements;
                        for (const auto& item:jsonArray(command,"picks").GetArray()) {
                            if (!item.IsObject()) throw std::invalid_argument("无效的删除选择");
                            const std::string kind=jsonString(item,"kind");
                            const int contour=jsonInt(item,"contour");
                            const int index=jsonInt(item,"index",-1);
                            if (kind=="circle") elements.push_back({contour,0});
                            else if (kind=="edge") elements.push_back({contour,index});
                            else if (kind=="vertex" && index==0 && contour>=0 && contour<int(sketch.profiles.size()) &&
                                     sketch.profiles[contour].standalonePoint) elements.push_back({contour,0});
                            else throw std::invalid_argument("请选择独立点、边或圆");
                        }
                        constraints::eraseSelection(sketch,elements);
                    } else {
                        constraints::eraseElement(sketch,jsonInt(command,"contour"),jsonInt(command,"edge"));
                    }
                } else if (action=="rebuild") {
                    std::string reason;
                    if (!doc.rebuildFeatureHistory(reason)) throw std::runtime_error(reason);
                    return;
                } else throw std::invalid_argument("未知草图操作: "+action);
                std::string reason;
                if (action!="linearPattern" && action!="circularPattern" && action!="unlinkPattern") {
                    sketch_tools::syncPatterns(sketch,&doc.sketch(id));
                    if (!sketch.patterns.empty() && !constraints::check(sketch).ok())
                        throw std::invalid_argument("阵列与约束冲突");
                }
                if (!doc.replaceSketch(sketch,true,reason)) throw std::runtime_error(reason);
            }
        }
    });
    return failed ? nullptr : next.release();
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
    std::unique_ptr<rad3d_session> next;
    const int failed=guard([&] {
        if (!source || source->document.revision()!=revision)
            throw std::invalid_argument("工程已更新，请重新确认");
        if (operation<0 || operation>3) throw std::invalid_argument("未知草图成型操作");
        if (form<0 || form>2) throw std::invalid_argument("未知成型方式");
        if (!std::isfinite(amount) || std::abs(amount)>100000 || std::abs(amount)<1e-7)
            throw std::invalid_argument("请输入有效的成型距离");
        next=std::make_unique<rad3d_session>(*source);
        auto& doc=next->document;
        SketchFeatureRequest request;
        request.sketch=doc.sketch(sketchId);
        if (contour != -1) {
            const auto analysis=regions::analyze(request.sketch.profiles);
            request.cell=analysis.cell(contour);
            if (request.cell.empty()) throw std::invalid_argument("无法识别封闭选区，请检查轮廓并重新选择");
        }
        request.sketch.visible=true;
        request.keepSketchVisible=true;
        request.operation=FeatureOp(operation);
        request.form=form;
        request.extent=operation==2 ? -std::abs(amount) : amount;
        request.reverse=reverse!=0;
        request.targetBodyId=targetBody;
        request.name=L"实体 "+std::to_wstring(doc.nextBodyId());
        doc.applySketchFeature(request);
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
        next=std::make_unique<rad3d_session>(*source);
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
        next=std::make_unique<rad3d_session>(*source);
        next->document.applySweepFeature(sketchA,profileA,sketchB,profileB);
    });
    return failed ? nullptr : next.release();
}
