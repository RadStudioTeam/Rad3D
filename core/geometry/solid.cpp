#include <rad3d/solid.hpp>
#include "occt_display.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <gp_GTrsf.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <algorithm>
#include <numbers>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepLib_ToolTriangulatedShape.hxx>
#include <StlAPI_Writer.hxx>
#include <RWStl.hxx>
#include <TopoDS_Compound.hxx>
#include <sstream>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <rad3d/sketch.hpp>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Precision.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopLoc_Location.hxx>
#include <Poly_Triangulation.hxx>

#include <cmath>
#include <stdexcept>
#include <utility>

namespace rad3d {
namespace {
template<class F>
auto kernel(F operation) {
    try {
        return operation();
    } catch (const Standard_Failure& error) {
        throw std::runtime_error(error.what());
    }
}
}

struct Solid::Impl {
    occ::handle<Poly_Triangulation> mesh;
    explicit Impl(const occ::handle<Poly_Triangulation>& m) : mesh(m) {}
    TopoDS_Shape shape;
    explicit Impl(const TopoDS_Shape& source) : shape(source) {
        if (shape.IsNull() || !TopExp_Explorer(shape, TopAbs_SOLID).More() ||
            !BRepCheck_Analyzer(shape).IsValid())
            throw std::runtime_error("Invalid or empty solid");
    }
};

Solid::Solid(std::shared_ptr<const Impl> data) : data_(std::move(data)) {}

Solid Solid::checked(const TopoDS_Shape& shape) {
    Solid result(std::make_shared<Impl>(shape));
    auto m=result.metrics();
    if (m.solid_count<1 || !(m.volume_mm3>0) || !std::isfinite(m.volume_mm3))
        throw std::runtime_error("Invalid feature");
    return result;
}

TopoDS_Shape OcctDisplay::shape(const Solid& solid) {
    if (solid.isMesh()) throw std::invalid_argument("Mesh is not a solid");
    return solid.data_->shape;
}

namespace {
gp_Pnt origin(Point p, std::initializer_list<double> sizes) {
    for (double coordinate : {p.x,p.y,p.z})
        if (!std::isfinite(coordinate)) throw std::invalid_argument("Invalid position");
    for (double length : sizes)
        if (!std::isfinite(length) || length <= Precision::Confusion())
            throw std::invalid_argument("Invalid dimension");
    return {p.x,p.y,p.z};
}
}

Solid Solid::box(double x, double y, double z, Point p) {
    return kernel([&] {
        return Solid(std::make_shared<Impl>(BRepPrimAPI_MakeBox(origin(p,{x,y,z}),x,y,z).Shape()));
    });
}

Solid Solid::cylinder(double radius, double height, Point p) {
    return kernel([&] {
        gp_Ax2 axis(origin(p,{radius,height}),gp::DZ());
        return Solid(std::make_shared<Impl>(BRepPrimAPI_MakeCylinder(axis,radius,height).Shape()));
    });
}

Solid Solid::sphere(double radius, Point p) {
    return kernel([&] {
        return Solid(std::make_shared<Impl>(BRepPrimAPI_MakeSphere(origin(p,{radius}),radius).Shape()));
    });
}

Solid Solid::combine(BooleanOp op, const Solid& tool) const {
    if (isMesh() || tool.isMesh()) throw std::invalid_argument("Mesh is not a solid");
    return kernel([&] {
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(data_->shape);
        tools.Append(tool.data_->shape);
        BRepAlgoAPI_BooleanOperation algorithm;
        algorithm.SetNonDestructive(true);
        algorithm.SetArguments(args);
        algorithm.SetTools(tools);
        switch (op) {
        case BooleanOp::Fuse: algorithm.SetOperation(BOPAlgo_FUSE); break;
        case BooleanOp::Cut: algorithm.SetOperation(BOPAlgo_CUT); break;
        case BooleanOp::Common: algorithm.SetOperation(BOPAlgo_COMMON); break;
        default: throw std::invalid_argument("Unknown operation");
        }
        algorithm.Build();
        if (!algorithm.IsDone() || algorithm.HasErrors()) throw std::runtime_error("Boolean failed");
        Solid result(std::make_shared<Impl>(algorithm.Shape()));
        const auto volume = result.metrics().volume_mm3;
        if (!std::isfinite(volume) || volume <= 0)
            throw std::runtime_error("Invalid volume");
        return result;
    });
}

Solid Solid::mounting_plate() {
    return kernel([] {
        const auto blank = box(80, 50, 6);
        const auto drill = BRepPrimAPI_MakeCylinder(
            gp_Ax2(gp_Pnt(40, 25, -1), gp_Dir(0, 0, 1)), 5, 8).Shape();
        BRepAlgoAPI_Cut cut(blank.data_->shape, drill);
        if (!cut.IsDone()) throw std::runtime_error("Through hole failed");

        BRepFilletAPI_MakeFillet rounded(cut.Shape());
        int corners = 0;
        // Each shared edge is visited twice by a face traversal.
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
        TopExp::MapShapes(cut.Shape(), TopAbs_EDGE, edges);
        for (int i = 1; i <= edges.Extent(); ++i) {
            const auto& edge = TopoDS::Edge(edges(i));
            Bnd_Box bounds;
            BRepBndLib::AddOptimal(edge, bounds, false, false);
            const auto p = bounds.CornerMin();
            const auto q = bounds.CornerMax();
            // Exclude the cylindrical seam at the centre of the plate.
            if (q.Z() - p.Z() > 5.99 && (p.X() < 0.01 || p.X() > 79.99)) {
                rounded.Add(3, edge);
                ++corners;
            }
        }
        if (corners != 4) throw std::runtime_error("Expected four outer edges");
        rounded.Build();
        if (!rounded.IsDone()) throw std::runtime_error("Corner fillet failed");
        return Solid(std::make_shared<Impl>(rounded.Shape()));
    });
}

Point Solid::center() const {
    Bnd_Box box;
    BRepBndLib::AddOptimal(OcctDisplay::shape(*this),box,false,false);
    auto p=(box.CornerMin().XYZ()+box.CornerMax().XYZ())*0.5;
    return {p.X(),p.Y(),p.Z()};
}

Solid Solid::placed(Point pivot,Point axis,double radians,Point destination) const {
    return kernel([&] {
        gp_Trsf turn,move;
        turn.SetRotation(gp_Ax1(origin(pivot,{}),gp_Dir(axis.x,axis.y,axis.z)),radians);
        move.SetTranslation(gp_Vec(origin(pivot,{}),origin(destination,{})));
        return checked(BRepBuilderAPI_Transform(data_->shape,move*turn,true).Shape());
    });
}

std::vector<Solid> Solid::evaluate(const ToolParams& p) const {
    return kernel([&] {
        const auto& s=data_->shape;
        if (isMesh() || p.axis<0 || p.axis>2 || !std::isfinite(p.value))
            throw std::invalid_argument("Invalid tool input");
        auto pivot=origin(p.vector,{});
        const gp_Dir dir(p.axis==0,p.axis==1,p.axis==2);
        std::vector<Solid> results;
        const bool array=p.kind==ToolKind::Linear || p.kind==ToolKind::Circular;
        if (array && (p.count<2 || p.count>100)) throw std::invalid_argument("Invalid count");
        if (p.kind==ToolKind::Linear && pivot.XYZ().Modulus()<=Precision::Confusion())
            throw std::invalid_argument("Zero spacing");
        for (int i=1;i<(array ? p.count : 2);++i) {
            gp_Trsf tr;
            switch (p.kind) {
            case ToolKind::Scale:
                if (p.vector.x || p.vector.y || p.vector.z) {
                    auto k=p.vector;
                    for (double f:{k.x,k.y,k.z})
                        if (!(f>=1e-5 && f<=1e5)) throw std::invalid_argument("各轴比例必须为正");
                    if (k.x==1 && k.y==1 && k.z==1) throw std::invalid_argument("请改变比例");
                    auto c=center();
                    gp_GTrsf affine(gp_Mat(k.x,0,0,0,k.y,0,0,0,k.z),
                                    gp_XYZ(c.x*(1-k.x),c.y*(1-k.y),c.z*(1-k.z)));
                    auto result=checked(BRepBuilderAPI_GTransform(s,affine,true).Shape());
                    auto expected=metrics().volume_mm3*k.x*k.y*k.z;
                    if (std::abs(result.metrics().volume_mm3-expected)>expected*1e-4)
                        throw std::invalid_argument("缩放体积校验失败");
                    return std::vector<Solid>{result};
                }
                if (p.value<1e-5 || p.value>1e5 || p.value==1)
                    throw std::invalid_argument("请设置有效的正缩放比例");
                tr.SetScale(origin(center(),{}),p.value);
                return std::vector<Solid>{checked(BRepBuilderAPI_Transform(s,tr,true).Shape())};
            case ToolKind::Split: {
                Bnd_Box bounds;
                BRepBndLib::AddOptimal(s,bounds,false,false);
                const auto low=bounds.CornerMin(), high=bounds.CornerMax();
                const gp_Dir normal=pivot.XYZ().Modulus()>1e-9 ? gp_Dir(pivot.XYZ()) : dir;
                const double span=low.Distance(high)+1;
                if (std::abs(p.value)>=span/2) throw std::invalid_argument("分割平面必须穿过实体");
                const auto at=origin(center(),{}).Translated(gp_Vec(normal)*p.value);
                double volume=0;
                for (bool upper:{false,true}) {
                    gp_Ax2 frame(at,upper ? normal : normal.Reversed());
                    frame.SetLocation(at.Translated((gp_Vec(frame.XDirection())+gp_Vec(frame.YDirection()))*(-span)));
                    NCollection_List<TopoDS_Shape> args,tools;
                    args.Append(s);
                    tools.Append(BRepPrimAPI_MakeBox(frame,2*span,2*span,span).Shape());
                    BRepAlgoAPI_BooleanOperation op;
                    op.SetNonDestructive(true);
                    op.SetArguments(args);
                    op.SetTools(tools);
                    op.SetOperation(BOPAlgo_COMMON);
                    op.Build();
                    if (!op.IsDone() || op.HasErrors()) throw std::runtime_error("分割失败");
                    results.push_back(checked(op.Shape()));
                    auto m=results.back().metrics();
                    if (m.solid_count!=1 || m.volume_mm3<=1e-9)
                        throw std::runtime_error("平面必须分出两个有效实体");
                    volume+=m.volume_mm3;
                }
                auto before=metrics();
                if (before.solid_count!=1 || std::abs(volume-before.volume_mm3)>volume*1e-6)
                    throw std::runtime_error("分割体积校验失败");
                return results;
            }
            case ToolKind::OffsetFaces: {
                if (p.elements.empty()) throw std::invalid_argument("请选择平面");
                const auto original=planarFaceFingerprints();
                if (std::ranges::any_of(p.elements,[&](int id){
                    return std::ranges::find(original,id,&FaceFingerprint::index)==original.end();
                })) {
                    if (std::abs(p.value)<1e-5) throw std::invalid_argument("请输入非零偏移量");
                    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> faces;
                    // Prism extrusion wraps even a single solid in a compound.
                    // Work on a private copy so OCCT cannot change preview inputs.
                    auto input=BRepBuilderAPI_Copy(s).Shape();
                    if (metrics().solid_count==1) {
                        TopExp_Explorer solid(input,TopAbs_SOLID);
                        input=solid.Current();
                    }
                    TopExp::MapShapes(input,TopAbs_FACE,faces);
                    BRepOffset_MakeOffset builder;
                    builder.Initialize(input,0,1e-6,BRepOffset_Skin,false,false,GeomAbs_Intersection);
                    for (int id:p.elements) {
                        if (id<1 || id>faces.Extent()) throw std::invalid_argument("面引用失效");
                        builder.SetOffsetOnFace(TopoDS::Face(faces(id)),p.value);
                    }
                    builder.MakeOffsetShape();
                    if (!builder.IsDone()) throw std::invalid_argument("曲面偏移失败，请减小距离");
                    if (!BRepCheck_Analyzer(builder.Shape()).IsValid())
                        throw std::invalid_argument("曲面偏移产生无效拓扑");
                    auto result=checked(builder.Shape());
                    auto before=metrics(),after=result.metrics();
                    if (after.solid_count!=before.solid_count || (after.volume_mm3-before.volume_mm3)*p.value<=0)
                        throw std::invalid_argument("曲面偏移结果无效");
                    return std::vector<Solid>{result};
                }
                Solid work=*this;
                for (int id:p.elements) {
                    auto it=std::ranges::find(original,id,&FaceFingerprint::index);
                    if (it==original.end()) throw std::invalid_argument("仅支持平面偏移");
                    auto same=[](Point a,Point b) {
                        return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z)<1e-7;
                    };
                    ToolParams push;
                    push.kind=ToolKind::PushPull;
                    push.value=p.value;
                    push.vector=it->normal;
                    for (auto& f:work.planarFaceFingerprints())
                        if (same(f.normal,it->normal) && same(f.planeOrigin,it->planeOrigin))
                            push.elements.push_back(f.index);
                    if (push.elements.size()!=1) throw std::invalid_argument("偏移平面缺失或不唯一");
                    work=work.evaluate(push).front();
                }
                return std::vector<Solid>{work};
            }
            case ToolKind::Move: case ToolKind::Copy: case ToolKind::Linear:
                tr.SetTranslation(gp_Vec(pivot.XYZ()*i));
                break;
            case ToolKind::RotateEdge: {
                if (p.elements.size()!=1 || std::abs(std::remainder(p.value,2*std::numbers::pi))<1e-9)
                    throw std::invalid_argument("请选择一条直边并输入非整圈角度");
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> edges;
                TopExp::MapShapes(s,TopAbs_EDGE,edges);
                const int index=p.elements.front();
                if (index<1 || index>edges.Extent()) throw std::invalid_argument("旋转轴已失效");
                BRepAdaptor_Curve curve(TopoDS::Edge(edges(index)));
                if (curve.GetType()!=GeomAbs_Line) throw std::invalid_argument("旋转轴必须是直边");
                auto axis=curve.Line().Position();
                // Canonical direction independent of edge winding after reload.
                const auto d=axis.Direction();
                const double sign=std::abs(d.X())>1e-8 ? d.X() : (std::abs(d.Y())>1e-8 ? d.Y() : d.Z());
                if (sign<0) axis.Reverse();
                tr.SetRotation(axis,p.value);
                break;
            }
            case ToolKind::Rotate: case ToolKind::Circular:
                if (array && std::abs(std::remainder(i*p.value,2*std::numbers::pi))<1e-9)
                    throw std::invalid_argument("Duplicate circular instance");
                tr.SetRotation(gp_Ax1(pivot,dir),i*p.value);
                break;
            case ToolKind::Mirror:
                tr.SetMirror(gp_Ax2(pivot,dir));
                break;
            case ToolKind::PushPull: {
                if (p.elements.size()!=1 || std::abs(p.value)<1e-5)
                    throw std::invalid_argument("请选择一个平面并输入非零距离");
                const int index=p.elements.front();
                const auto n=facePlane(index).normal;
                if (gp_Vec(n.x-p.vector.x,n.y-p.vector.y,n.z-p.vector.z).Magnitude()>1e-6)
                    throw std::invalid_argument("面方向已改变，请重新选择");
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
                TopExp::MapShapes(s,TopAbs_FACE,map);
                // Sweep the exact trimmed face, including every inner wire.
                BRepPrimAPI_MakePrism prism(map(index),gp_Vec(n.x,n.y,n.z)*p.value,true);
                if (!prism.IsDone()) throw std::runtime_error("无法生成推拉轮廓");
                NCollection_List<TopoDS_Shape> args,tools;
                args.Append(s);
                tools.Append(prism.Shape());
                BRepAlgoAPI_BooleanOperation op;
                op.SetNonDestructive(true);
                op.SetArguments(args);
                op.SetTools(tools);
                op.SetOperation(p.value>0 ? BOPAlgo_FUSE : BOPAlgo_CUT);
                op.Build();
                if (!op.IsDone() || op.HasErrors()) throw std::runtime_error("推拉失败，请缩短距离");
                op.SimplifyResult(true,true);
                if (!TopExp_Explorer(op.Shape(),TopAbs_SOLID).More())
                    throw std::runtime_error("切除将清空实体，请缩短距离");
                Solid result=checked(op.Shape());
                auto before=metrics(), after=result.metrics();
                if (before.solid_count!=after.solid_count ||
                    (after.volume_mm3-before.volume_mm3)*std::copysign(1.,p.value)<=1e-9)
                    throw std::runtime_error("推拉会分割实体或未改变体积");
                return std::vector<Solid>{std::move(result)};
            }
            case ToolKind::Fillet: case ToolKind::Chamfer: case ToolKind::Shell: {
                bool shell=p.kind==ToolKind::Shell;
                if (p.value<=Precision::Confusion() || p.elements.empty())
                    throw std::invalid_argument("Missing size or selection");
                // Work on a private copy, including the mapping of picked subshapes.
                BRepBuilderAPI_Copy copy(s,true,false);
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
                TopExp::MapShapes(s,shell ? TopAbs_FACE : TopAbs_EDGE,map);
                NCollection_List<TopoDS_Shape> selected;
                for (int index:p.elements) {
                    if (index<1 || index>map.Extent()) throw std::invalid_argument("Stale selection");
                    selected.Append(copy.ModifiedShape(map(index)));
                }
                TopoDS_Shape out;
                if (shell) {
                    BRepOffsetAPI_MakeThickSolid mk;
                    mk.MakeThickSolidByJoin(copy.Shape(),selected,-p.value,1e-5);
                    if (mk.IsDone()) out=mk.Shape();
                } else if (p.kind==ToolKind::Fillet) {
                    BRepFilletAPI_MakeFillet mk(copy.Shape());
                    for (const auto& e:selected) mk.Add(p.value,TopoDS::Edge(e));
                    mk.Build();
                    if (mk.IsDone()) out=mk.Shape();
                } else {
                    BRepFilletAPI_MakeChamfer mk(copy.Shape());
                    for (const auto& e:selected) mk.Add(p.value,TopoDS::Edge(e));
                    mk.Build();
                    if (mk.IsDone()) out=mk.Shape();
                }
                Solid result(std::make_shared<Impl>(out));
                auto m=result.metrics(), before=metrics();
                if (!(m.volume_mm3>0) || !std::isfinite(m.volume_mm3) ||
                    m.solid_count!=before.solid_count || (shell && m.volume_mm3>=before.volume_mm3))
                    throw std::runtime_error("Invalid modified solid");
                results.push_back(std::move(result));
                return results;
            }
            default: throw std::invalid_argument("Unknown tool");
            }
            auto transformed=BRepBuilderAPI_Transform(s,tr,false).Shape();
            results.push_back(Solid(std::make_shared<Impl>(transformed)));
        }
        return results;
    });
}

Metrics Solid::metrics() const {
    if (isMesh()) throw std::invalid_argument("Mesh has no exact properties");
    return kernel([&] {
        const auto& shape = data_->shape;
        Bnd_Box bounds;
        BRepBndLib::AddOptimal(shape, bounds, false, false);
        const auto size = bounds.CornerMax().XYZ() - bounds.CornerMin().XYZ();
        GProp_GProps properties;
        BRepGProp::VolumeProperties(shape, properties);
        int count = 0;
        for (TopExp_Explorer it(shape, TopAbs_SOLID); it.More(); it.Next()) ++count;
        return Metrics{{size.X(), size.Y(), size.Z()}, properties.Mass(), count};
    });
}

std::size_t Solid::estimatedBytes() const {
    if (isMesh()) return 256+std::size_t(triangles())*48;
    std::size_t faces=0,edges=0,vertices=0;
    for (TopExp_Explorer e(data_->shape,TopAbs_FACE);e.More();e.Next()) ++faces;
    for (TopExp_Explorer e(data_->shape,TopAbs_EDGE);e.More();e.Next()) ++edges;
    for (TopExp_Explorer e(data_->shape,TopAbs_VERTEX);e.More();e.Next()) ++vertices;
    return 256+faces*512+edges*256+vertices*128;
}

int Solid::edgeCount() const {
    if (isMesh()) return 0;
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(data_->shape,TopAbs_EDGE,edges);
    return edges.Extent();
}

EdgeFingerprint Solid::edgeFingerprint(int oneBasedIndex) const {
    if (isMesh()) throw std::invalid_argument("Mesh has no exact edges");
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(data_->shape,TopAbs_EDGE,edges);
    if (oneBasedIndex<1 || oneBasedIndex>edges.Extent())
        throw std::out_of_range("Edge index out of range");
    auto edge=TopoDS::Edge(edges(oneBasedIndex));
    GProp_GProps props;
    BRepGProp::LinearProperties(edge,props);
    auto center=props.CentreOfMass();
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> vertices;
    TopExp::MapShapes(edge,TopAbs_VERTEX,vertices);
    Point start{center.X(),center.Y(),center.Z()},end=start;
    if (vertices.Extent()>0) {
        auto a=BRep_Tool::Pnt(TopoDS::Vertex(vertices(1)));
        start={a.X(),a.Y(),a.Z()};
        auto b=BRep_Tool::Pnt(TopoDS::Vertex(vertices(vertices.Extent())));
        end={b.X(),b.Y(),b.Z()};
    }
    auto span=std::hypot(start.x-end.x,std::hypot(start.y-end.y,start.z-end.z));
    bool straight=props.Mass()>1e-9 && std::abs(span-props.Mass())<1e-6;
    return {{center.X(),center.Y(),center.Z()},props.Mass(),start,end,straight};
}

std::vector<std::array<Point,3>> Solid::meshTriangles(bool fine, MeshTopology* topology, bool shaded) const {
    if (topology) *topology = {};
    // Only the display mesh uses the tighter chord and angle budgets.
    const double deflection=shaded ? 0.005 : (fine ? 0.03 : 0.1);
    if (isMesh()) {
        std::vector<std::array<Point,3>> out;
        const auto& mesh=*data_->mesh;
        out.reserve(size_t(mesh.NbTriangles()));
        for (int i=1;i<=mesh.NbTriangles();++i) {
            const auto& triangle=mesh.Triangle(i);
            const auto& a=mesh.Node(triangle.Value(1));
            const auto& b=mesh.Node(triangle.Value(2));
            const auto& c=mesh.Node(triangle.Value(3));
            Point pa{a.X(),a.Y(),a.Z()},pb{b.X(),b.Y(),b.Z()},pc{c.X(),c.Y(),c.Z()};
            auto ab=std::hypot(pb.x-pa.x,std::hypot(pb.y-pa.y,pb.z-pa.z));
            auto ac=std::hypot(pc.x-pa.x,std::hypot(pc.y-pa.y,pc.z-pa.z));
            if (!(ab*ac>1e-18)) continue;
            out.push_back({pa,pb,pc});
        }
        if (topology) topology->faces.resize(out.size(),0);
        return out;
    }
    TopoDS_Shape shape=data_->shape;
    try {
        BRepBuilderAPI_Copy copy(shape);
        NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> faces,edges;
        if (topology) {
            TopExp::MapShapes(shape,TopAbs_FACE,faces);
            TopExp::MapShapes(shape,TopAbs_EDGE,edges);
        }
        shape=copy.Shape();
        BRepMesh_IncrementalMesh mesher(shape,deflection,false,shaded ? 0.05 : 0.5,true);
        if (topology) {
            for (int i=1; i<=edges.Extent(); ++i) {
                auto edge=TopoDS::Edge(copy.ModifiedShape(edges(i)));
                occ::handle<Poly_PolygonOnTriangulation> line;
                occ::handle<Poly_Triangulation> mesh;
                TopLoc_Location loc;
                BRep_Tool::PolygonOnTriangulation(edge,line,mesh,loc);
                if (line.IsNull() || mesh.IsNull() || BRep_Tool::IsClosed(edge,mesh,loc)) continue;
                auto point=[&](int n) {
                    auto p=mesh->Node(line->Node(n)).Transformed(loc.Transformation());
                    return Point{p.X(),p.Y(),p.Z()};
                };
                for (int n=2; n<=line->NbNodes(); ++n)
                    topology->segments.push_back({point(n-1),point(n),i});
            }
        }
        std::vector<std::array<Point,3>> out;
        NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> copiedFaces;
        for (int i=1; i<=faces.Extent(); ++i) copiedFaces.Add(copy.ModifiedShape(faces(i)));
        for (TopExp_Explorer e(shape,TopAbs_FACE);e.More();e.Next()) {
            const TopoDS_Face face=TopoDS::Face(e.Current());
            TopLoc_Location location;
            auto triangulation=BRep_Tool::Triangulation(face,location);
            if (triangulation.IsNull()) continue;
            const auto transform=location.Transformation();
            const bool reversed=face.Orientation()==TopAbs_REVERSED;
            const int faceIndex=copiedFaces.FindIndex(face);
            if (shaded && topology)
                BRepLib_ToolTriangulatedShape::ComputeNormals(face,triangulation);
            for (int i=1;i<=triangulation->NbTriangles();++i) {
                const auto& triangle=triangulation->Triangle(i);
                int n1=triangle.Value(1),n2=triangle.Value(2),n3=triangle.Value(3);
                if (reversed) std::swap(n2,n3);
                const auto& a=triangulation->Node(n1).Transformed(transform);
                const auto& b=triangulation->Node(n2).Transformed(transform);
                const auto& c=triangulation->Node(n3).Transformed(transform);
                Point pa{a.X(),a.Y(),a.Z()},pb{b.X(),b.Y(),b.Z()},pc{c.X(),c.Y(),c.Z()};
                auto area2=std::hypot(pb.x-pa.x,std::hypot(pb.y-pa.y,pb.z-pa.z))*
                           std::hypot(pc.x-pa.x,std::hypot(pc.y-pa.y,pc.z-pa.z));
                if (!(area2>1e-18)) continue;
                out.push_back({pa,pb,pc});
                if (topology) topology->faces.push_back(faceIndex);
                if (shaded && topology) {
                    // Keep normals face-local so sharp rims stay sharp.
                    for (int node : {n1,n2,n3}) {
                        auto normal=triangulation->Normal(node).Transformed(transform);
                        if (reversed) normal.Reverse();
                        topology->normals.insert(topology->normals.end(),
                            {float(normal.X()),float(normal.Y()),float(normal.Z())});
                    }
                }
            }
        }
        return out;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("Mesh triangulation failed: ")+error.what());
    }
}

Solid Solid::fromShape(const TopoDS_Shape& shape) {
    return checked(shape);
}

void Solid::write_step(const std::string& path) const {
    if (isMesh()) throw std::invalid_argument("Cannot export mesh to STEP");
    kernel([&] {
        STEPControl_Writer writer;
        if (writer.Transfer(data_->shape, STEPControl_AsIs) != IFSelect_RetDone ||
            writer.Write(path.c_str()) != IFSelect_RetDone)
            throw std::runtime_error("STEP export failed");
    });
}

Solid Solid::read_step(const std::string& path) {
    return kernel([&] {
        STEPControl_Reader reader;
        if (reader.ReadFile(path.c_str()) != IFSelect_RetDone || reader.TransferRoots() == 0)
            throw std::runtime_error("STEP import failed");
        return Solid(std::make_shared<Impl>(reader.OneShape()));
    });
}
occ::handle<Poly_Triangulation> OcctDisplay::mesh(const Solid& s) { return s.data_->mesh; }
bool Solid::isMesh() const { return !data_->mesh.IsNull(); }
int Solid::triangles() const { return isMesh() ? data_->mesh->NbTriangles() : 0; }

Solid Solid::readMesh(std::istream& in,double scale) {
    auto mesh=RWStl::ReadStream(in);
    if (mesh.IsNull() || mesh->NbTriangles()<1 || !(scale>0))
        throw std::runtime_error("Invalid STL");
    for (int i=1;i<=mesh->NbNodes();++i) {
        auto xyz=mesh->Node(i).XYZ()*scale;
        if (!std::isfinite(xyz.SquareModulus())) throw std::runtime_error("Invalid vertex");
        mesh->SetNode(i,gp_Pnt(xyz));
    }
    return Solid(std::make_shared<Impl>(mesh));
}

Solid Solid::readBrep(std::istream& in) {
    TopoDS_Shape shape;
    BRepTools::Read(shape,in,BRep_Builder{});
    if (in.fail()) throw std::runtime_error("Invalid BREP");
    return Solid(std::make_shared<Impl>(shape));
}

void Solid::writeBrep(std::ostream& out) const {
    BRepTools::Write(OcctDisplay::shape(*this),out,false,false,TopTools_FormatVersion_CURRENT);
}

std::vector<Solid> Solid::importStep(std::istream& in) {
    STEPControl_Reader reader;
    if (reader.ReadStream("model.step",in)!=IFSelect_RetDone || !reader.TransferRoots())
        throw std::runtime_error("STEP import failed");
    std::vector<Solid> parts;
    auto shape=reader.OneShape();
    for (TopExp_Explorer it(shape,TopAbs_SOLID);it.More();it.Next())
        parts.push_back(Solid(std::make_shared<Impl>(it.Current())));
    if (parts.empty()) throw std::runtime_error("STEP contains no solids");
    return parts;
}

void Solid::exportStep(std::ostream& out,const std::vector<Solid>& parts) {
    STEPControl_Writer writer;
    for (auto& part : parts)
        if (writer.Transfer(OcctDisplay::shape(part),STEPControl_AsIs)!=IFSelect_RetDone)
            throw std::runtime_error("STEP transfer failed");
    if (parts.empty() || writer.WriteStream(out)!=IFSelect_RetDone)
        throw std::runtime_error("STEP write failed");
}

void Solid::exportStl(std::ostream& out,const std::vector<Solid>& parts,bool fine) {
    if (parts.empty()) throw std::runtime_error("Empty STL");
    if (parts.size()==1 && parts.front().isMesh()) {
        if (!RWStl::WriteBinary(parts.front().data_->mesh,out)) throw std::runtime_error("STL write failed");
        return;
    }
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    for (const auto& part : parts) {
        if (part.isMesh()) {
            TopoDS_Face face;
            builder.MakeFace(face,part.data_->mesh);
            builder.Add(group,face);
        } else {
            // Export tessellation must not change the displayed or undoable shape.
            auto copy=BRepBuilderAPI_Copy(part.data_->shape,true,false).Shape();
            BRepMesh_IncrementalMesh mesh(copy,fine ? 0.03 : 0.1,false,fine ? 0.2 : 0.5);
            if (!mesh.IsDone()) throw std::runtime_error("Tessellation failed");
            builder.Add(group,copy);
        }
    }
    StlAPI_Writer writer;
    writer.ASCIIMode()=false;
    if (!writer.Write(group,out)) throw std::runtime_error("STL write failed");
}
} // namespace rad3d
