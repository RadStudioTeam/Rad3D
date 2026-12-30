// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "evolution.hpp"
#include <rad3d/solid.hpp>
#include "occt_display.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <gp_GTrsf.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ShapeSet.hxx>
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
#include <BRepAdaptor_Surface.hxx>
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
#include <set>
#include <stdexcept>
#include <utility>

namespace rad3d {
namespace {
std::string occtFailureText(const Standard_Failure& error) {
    const char* text=nullptr;
    try { text=error.what(); } catch (...) {}
    if (!text || !*text) return {};
    try { return std::string(text); } catch (...) { return {}; }
}

template<class F>
auto kernel(F operation) {
    try {
        return operation();
    } catch (const Standard_Failure& error) {
        // Standard_Failure also derives from std::exception, so it must be caught first.
        const std::string detail=occtFailureText(error);
        if (detail.empty())
            throw std::runtime_error("几何内核运算失败 (Kernel failure)");
        throw std::runtime_error("几何内核运算失败 (Kernel failure): "+detail);
    } catch (const std::exception&) {
        throw;
    } catch (...) {
        throw std::runtime_error("几何内核运算失败 (Kernel failure)");
    }
}

bool validSolidShape(const TopoDS_Shape& shape) {
    try {
        return !shape.IsNull() && TopExp_Explorer(shape,TopAbs_SOLID).More() &&
               BRepCheck_Analyzer(shape).IsValid();
    } catch (...) {
        return false;
    }
}

double bboxDiagonal(const TopoDS_Shape& shape) {
    Bnd_Box bounds;
    BRepBndLib::AddOptimal(shape,bounds,false,false);
    const double diag=bounds.CornerMin().Distance(bounds.CornerMax());
    if (!std::isfinite(diag) || diag<=0)
        throw std::invalid_argument("实体包围盒无效 (Invalid bounds)");
    return diag;
}
}

struct Solid::Impl {
    occ::handle<Poly_Triangulation> mesh;
    explicit Impl(const occ::handle<Poly_Triangulation>& m) : mesh(m) {}
    TopoDS_Shape shape;
    explicit Impl(const TopoDS_Shape& source) : shape(source) {
        if (!validSolidShape(shape))
            throw std::runtime_error("几何结果无效或不是闭合实体 (Invalid or empty solid)");
    }
};

Solid::Solid(std::shared_ptr<const Impl> data) : data_(std::move(data)) {}

Solid Solid::isolatedOperand() const {
    if (isMesh()) throw std::invalid_argument("Mesh operand");
    return kernel([&] {
        BRepBuilderAPI_Copy copy(data_->shape,true,false);
        // A copied operand retains P2's transient evolution only when every
        // indexed subshape is proven to be the corresponding clone.
        for (auto kind:{TopAbs_FACE,TopAbs_EDGE,TopAbs_VERTEX}) {
            NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> oldMap,newMap;
            TopExp::MapShapes(data_->shape,kind,oldMap);
            TopExp::MapShapes(copy.Shape(),kind,newMap);
            if (oldMap.Extent()!=newMap.Extent()) throw std::runtime_error("Copy topology changed");
            for (int i=1;i<=oldMap.Extent();++i)
                if (!newMap(i).IsSame(copy.ModifiedShape(oldMap(i))) || newMap(i).IsPartner(oldMap(i)))
                    throw std::runtime_error("Unproven operand copy");
        }
        Solid isolated=checked(copy.Shape());
        isolated.evolution_=evolution_;
        return isolated;
    });
}

Solid Solid::checked(const TopoDS_Shape& shape) {
    Solid result(std::make_shared<Impl>(shape));
    auto m=result.metrics();
    if (m.solid_count<1 || !(m.volume_mm3>0) || !std::isfinite(m.volume_mm3))
        throw std::runtime_error("几何特征结果无效 (Invalid feature)");
    return result;
}

TopoDS_Shape OcctDisplay::shape(const Solid& solid) {
    if (solid.isMesh()) throw std::invalid_argument("网格不是精确实体 (Mesh is not a solid)");
    return solid.data_->shape;
}

namespace {
gp_Pnt origin(Point p, std::initializer_list<double> sizes) {
    for (double coordinate : {p.x,p.y,p.z})
        if (!std::isfinite(coordinate)) throw std::invalid_argument("坐标必须为有限数值 (Invalid position)");
    for (double length : sizes)
        if (!std::isfinite(length) || length <= Precision::Confusion())
            throw std::invalid_argument("尺寸必须为正的有限数值 (Invalid dimension)");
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

namespace {
using ShapeMap=NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher>;
using Kind=Evolution::Kind;
using Change=Evolution::Change;
using Role=Evolution::Role;
using Operation=Evolution::Operation;

// Query after SimplifyResult: its internal history includes same-domain unification.
// Ignore intermediate images not present in the final TopExp map.
void collect(Evolution& record,BRepAlgoAPI_BooleanOperation& op,const TopoDS_Shape& input,
             int operand,int slot,const Evolution* tool=nullptr,
             const TopoDS_Shape& moved={},int pushed=0) {
    for (auto type:{TopAbs_FACE,TopAbs_EDGE,TopAbs_VERTEX}) {
        const Kind kind=type==TopAbs_FACE?Kind::Face:type==TopAbs_EDGE?Kind::Edge:Kind::Vertex;
        ShapeMap in,out;
        TopExp::MapShapes(input,type,in);
        TopExp::MapShapes(op.Shape(),type,out);
        if (operand==1 && slot==1 && kind!=Kind::Face) {
            ShapeMap faces;
            TopExp::MapShapes(input,TopAbs_FACE,faces);
            std::vector<std::vector<int>> incident(in.Extent()+1);
            for (int face=1;face<=faces.Extent();++face)
                for (TopExp_Explorer child(faces(face),type);child.More();child.Next()) {
                    auto& ids=incident[in.FindIndex(child.Current())];
                    if (ids.empty() || ids.back()!=face) ids.push_back(face);
                }
            for (int i=1;i<=in.Extent();++i)
                record.inputs.push_back({kind,i,std::move(incident[i])});
        }
        for (int i=1;i<=in.Extent();++i) {
            const auto& old=in(i);
            const bool isCap=kind==Kind::Face && i==pushed;
            const auto& from=isCap?moved:old;
            Role role=isCap?Role::MovedCap:Role::None;
            std::uint64_t element=0,segment=0;
            if (tool && kind==Kind::Face && tool->operation==Operation::Extrusion) {
                for (const auto& birth:tool->steps) if (birth.kind==kind && birth.output==i) {
                    role=birth.role;
                    element=birth.element;
                    segment=birth.segment;
                    break;
                }
            }
            const auto offset=record.steps.size();
            auto emit=[&](const TopoDS_Shape& next,Change change) {
                if (next.ShapeType()!=type) return;
                const int id=out.FindIndex(next);
                if (!id) return;
                for (auto j=offset;j<record.steps.size();++j) if (record.steps[j].output==id) return;
                record.steps.push_back({kind,operand,i,slot,id,isCap && change!=Change::Generated?Change::Modified:change,role,element,segment});
            };
            emit(from,Change::Kept);
            for (const auto& next:op.Modified(from)) emit(next,Change::Modified);
            if (offset==record.steps.size()) {
                auto state=!isCap && op.IsDeleted(old)?Change::Deleted:Change::Unknown;
                record.steps.push_back({kind,operand,i,slot,0,state});
            }
            for (const auto& next:op.Generated(from)) emit(next,Change::Generated);
        }
    }
}
}

Solid Solid::combine(BooleanOp op, const Solid& tool) const {
    if (isMesh() || tool.isMesh()) throw std::invalid_argument("网格不能参与精确布尔运算 (Mesh is not a solid)");
    if (op!=BooleanOp::Fuse && op!=BooleanOp::Cut && op!=BooleanOp::Common)
        throw std::invalid_argument("未知布尔运算类型 (Unknown operation)");
    return kernel([&] {
        const double beforeVolume=op==BooleanOp::Cut ? metrics().volume_mm3 : 0.0;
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
        default: throw std::invalid_argument("未知布尔运算类型 (Unknown operation)");
        }
        algorithm.Build();
        if (!algorithm.IsDone() || algorithm.HasErrors())
            throw std::runtime_error("布尔运算内核失败 (Boolean failed)");
        const TopoDS_Shape resultShape=algorithm.Shape();
        if (resultShape.IsNull() || !TopExp_Explorer(resultShape,TopAbs_SOLID).More()) {
            if (op==BooleanOp::Cut)
                throw std::runtime_error("差集切除了全部材料，结果为空 (Empty solid after cut)");
            if (op==BooleanOp::Common)
                throw std::runtime_error("布尔交集为空：两实体无公共实体体积 (Common empty / No intersection)");
            throw std::runtime_error("布尔并集结果为空 (Boolean fuse empty)");
        }
        Solid result(std::make_shared<Impl>(resultShape));
        const auto m=result.metrics();
        const double volume=m.volume_mm3;
        if (!std::isfinite(volume) || volume<=1e-9 || m.solid_count<1)
            throw std::runtime_error("布尔结果体积无效 (Invalid volume)");
        if (op==BooleanOp::Cut && !(volume<beforeVolume-1e-9))
            throw std::runtime_error("差集未切除任何材料：与目标无交集 (Nothing removed)");
        if (op==BooleanOp::Cut) {
            auto history=std::make_shared<Evolution>(Operation::Cut);
            collect(*history,algorithm,data_->shape,1,1);
            collect(*history,algorithm,tool.data_->shape,2,1,Evolution::of(tool));
            Evolution::attach(result,history);
        }
        // Multi-solid results (e.g. disjoint Fuse or a Cut splitting into pieces) stay valid.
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
    if (!std::isfinite(radians) || !std::isfinite(axis.x) || !std::isfinite(axis.y) || !std::isfinite(axis.z) ||
        std::hypot(axis.x,std::hypot(axis.y,axis.z))<1e-9)
        throw std::invalid_argument("旋转轴必须非零且角度有限 (Invalid rotation axis)");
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
        auto badScalar=[](double v) { return !std::isfinite(v) || std::abs(v)>1e6; };
        if (isMesh()) throw std::invalid_argument("网格不能执行实体工具 (Mesh is not a solid)");
        if (p.axis<0 || p.axis>2)
            throw std::invalid_argument("工具轴必须在 0 到 2 之间 (Invalid axis)");
        if (badScalar(p.value) || badScalar(p.vector.x) || badScalar(p.vector.y) || badScalar(p.vector.z))
            throw std::invalid_argument("工具参数非有限或超出 1e6 mm 范围 (Invalid tool input)");
        auto pivot=origin(p.vector,{});
        const gp_Dir dir(p.axis==0,p.axis==1,p.axis==2);
        std::vector<Solid> results;
        const bool array=p.kind==ToolKind::Linear || p.kind==ToolKind::Circular;
        if (array && (p.count<2 || p.count>100))
            throw std::invalid_argument("阵列数量必须在 2 到 100 之间 (Invalid count)");
        if (p.kind==ToolKind::Linear && pivot.XYZ().Modulus()<=Precision::Confusion())
            throw std::invalid_argument("线性阵列间距不能为零 (Zero spacing)");
        if (p.kind==ToolKind::Move && pivot.XYZ().Modulus()<=Precision::Confusion())
            throw std::invalid_argument("移动位移不能为零 (Zero displacement)");
        if (p.kind==ToolKind::Rotate && std::abs(std::remainder(p.value,2*std::numbers::pi))<1e-9)
            throw std::invalid_argument("旋转角度不能为零或整圈 (Invalid rotation angle)");
        for (int i=1;i<(array ? p.count : 2);++i) {
            gp_Trsf tr;
            switch (p.kind) {
            case ToolKind::Scale:
                if (p.vector.x || p.vector.y || p.vector.z) {
                    auto k=p.vector;
                    for (double f:{k.x,k.y,k.z})
                        if (!(f>=1e-5 && f<=1e5)) throw std::invalid_argument("各轴比例必须在 1e-5 到 1e5 之间 (Invalid scale)");
                    if (k.x==1 && k.y==1 && k.z==1) throw std::invalid_argument("请改变比例 (Scale unchanged)");
                    auto c=center();
                    gp_GTrsf affine(gp_Mat(k.x,0,0,0,k.y,0,0,0,k.z),
                                    gp_XYZ(c.x*(1-k.x),c.y*(1-k.y),c.z*(1-k.z)));
                    auto result=checked(BRepBuilderAPI_GTransform(s,affine,true).Shape());
                    auto expected=metrics().volume_mm3*k.x*k.y*k.z;
                    if (std::abs(result.metrics().volume_mm3-expected)>expected*1e-4)
                        throw std::invalid_argument("缩放体积校验失败 (Scale volume mismatch)");
                    return std::vector<Solid>{result};
                }
                if (p.value<1e-5 || p.value>1e5 || p.value==1)
                    throw std::invalid_argument("请设置有效的正缩放比例 (Invalid uniform scale)");
                tr.SetScale(origin(center(),{}),p.value);
                return std::vector<Solid>{checked(BRepBuilderAPI_Transform(s,tr,true).Shape())};
            case ToolKind::Split: {
                Bnd_Box bounds;
                BRepBndLib::AddOptimal(s,bounds,false,false);
                const auto low=bounds.CornerMin(), high=bounds.CornerMax();
                const gp_Dir normal=pivot.XYZ().Modulus()>1e-9 ? gp_Dir(pivot.XYZ()) : dir;
                const double span=low.Distance(high)+1;
                if (std::abs(p.value)>=span/2) throw std::invalid_argument("分割平面必须穿过实体 (Split plane outside)");
                const auto at=origin(center(),{}).Translated(gp_Vec(normal)*p.value);
                double volume=0;
                auto history=std::make_shared<Evolution>(Operation::Split);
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
                    if (!op.IsDone() || op.HasErrors()) throw std::runtime_error("分割布尔运算失败 (Split failed)");
                    if (!TopExp_Explorer(op.Shape(),TopAbs_SOLID).More())
                        throw std::runtime_error("分割平面切空实体，未分出有效部分 (Split empty half)");
                    results.push_back(checked(op.Shape()));
                    const int slot=upper?2:1;
                    collect(*history,op,s,1,slot);
                    Evolution cutter{Operation::Split};
                    collect(cutter,op,tools.First(),2,slot);
                    for (const auto& step:cutter.steps)
                        if (step.kind==Kind::Face && step.output)
                            history->steps.push_back({Kind::Face,0,0,slot,step.output,
                                                      Change::Generated,Role::SplitPlane});
                    auto m=results.back().metrics();
                    if (m.solid_count!=1 || m.volume_mm3<=1e-9)
                        throw std::runtime_error("平面必须分出两个有效实体 (Split must yield two solids)");
                    volume+=m.volume_mm3;
                }
                // A cut through a corner can duplicate the same original
                // vertex even when each half has different adjacent walls.
                ShapeMap inputFaces,inputVertices;
                TopExp::MapShapes(s,TopAbs_FACE,inputFaces);
                TopExp::MapShapes(s,TopAbs_VERTEX,inputVertices);
                std::vector<std::set<int>> incident(inputVertices.Extent()+1);
                std::vector<int> slots(inputVertices.Extent()+1);
                for (int i=1;i<=inputFaces.Extent();++i)
                    for (TopExp_Explorer v(inputFaces(i),TopAbs_VERTEX);v.More();v.Next())
                        incident[inputVertices.FindIndex(v.Current())].insert(i);
                for (const auto& step:history->steps)
                    if (step.kind==Kind::Vertex && step.operand==1 &&
                        (step.change==Change::Modified || step.change==Change::Kept))
                        slots[step.source]|=step.slot;
                for (int i=1;i<=inputVertices.Extent();++i)
                    if (slots[i]==3 && incident[i].size()>=3)
                        history->splitCorners.emplace_back(incident[i].begin(),incident[i].end());
                for (auto& half:results) Evolution::attach(half,history);
                auto before=metrics();
                if (before.solid_count!=1 || std::abs(volume-before.volume_mm3)>volume*1e-6)
                    throw std::runtime_error("分割体积校验失败 (Split volume mismatch)");
                return results;
            }
            case ToolKind::OffsetFaces: {
                if (p.elements.empty()) throw std::invalid_argument("请选择要偏移的面 (OffsetFaces empty selection)");
                if (std::abs(p.value)<1e-5) throw std::invalid_argument("偏移距离不能为零 (OffsetFaces zero distance)");
                if (std::abs(p.value)>bboxDiagonal(s)*4.0)
                    throw std::invalid_argument("偏移距离过大，超出实体允许范围 (OffsetFaces distance too large)");
                std::vector<int> uniqueIds;
                for (int id:p.elements)
                    if (std::ranges::find(uniqueIds,id)==uniqueIds.end()) uniqueIds.push_back(id);
                const auto original=planarFaceFingerprints();
                if (std::ranges::any_of(uniqueIds,[&](int id){
                    return std::ranges::find(original,id,&FaceFingerprint::index)==original.end();
                })) {
                    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> faces;
                    try {
                        // Prism extrusion wraps even a single solid in a compound.
                        // Work on a private copy so OCCT cannot change preview inputs.
                        auto input=BRepBuilderAPI_Copy(s).Shape();
                        if (metrics().solid_count==1) {
                            TopExp_Explorer solid(input,TopAbs_SOLID);
                            input=solid.Current();
                        }
                        TopExp::MapShapes(input,TopAbs_FACE,faces);
                        for (int id:uniqueIds) {
                            if (id<1 || id>faces.Extent())
                                throw std::invalid_argument("面引用已失效，请重新指定 (OffsetFaces Stale selection)");
                        }
                        BRepOffset_MakeOffset builder;
                        builder.Initialize(input,0,1e-6,BRepOffset_Skin,false,false,GeomAbs_Intersection);
                        for (int id:uniqueIds)
                            builder.SetOffsetOnFace(TopoDS::Face(faces(id)),p.value);
                        builder.MakeOffsetShape();
                        if (!builder.IsDone())
                            throw std::invalid_argument("曲面偏移失败，请减小距离 (OffsetFaces MakeOffset failed)");
                        if (!BRepCheck_Analyzer(builder.Shape()).IsValid())
                            throw std::invalid_argument("曲面偏移产生无效拓扑 (OffsetFaces invalid topology)");
                        auto result=checked(builder.Shape());
                        auto before=metrics(),after=result.metrics();
                        if (after.solid_count!=before.solid_count || (after.volume_mm3-before.volume_mm3)*p.value<=0)
                            throw std::invalid_argument("曲面偏移结果无效 (OffsetFaces invalid result)");
                        return std::vector<Solid>{result};
                    } catch (const std::invalid_argument&) {
                        throw;
                    } catch (const Standard_Failure& error) {
                        const std::string detail=occtFailureText(error);
                        throw std::runtime_error("曲面偏移内核失败，请减小偏移距离 (OffsetFaces kernel failure)"+
                            (detail.empty() ? std::string() : ": "+detail));
                    } catch (const std::exception& error) {
                        throw std::runtime_error(std::string("曲面偏移失败 (OffsetFaces): ")+(error.what()?error.what():""));
                    } catch (...) {
                        throw std::runtime_error("曲面偏移失败 (OffsetFaces kernel failure)");
                    }
                }
                Solid work=*this;
                for (int id:uniqueIds) {
                    auto it=std::ranges::find(original,id,&FaceFingerprint::index);
                    if (it==original.end()) throw std::invalid_argument("仅支持平面偏移 (OffsetFaces non-planar)");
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
                    if (push.elements.size()!=1) throw std::invalid_argument("偏移平面缺失或不唯一 (OffsetFaces ambiguous plane)");
                    work=work.evaluate(push).front();
                }
                // The last sub-operation cannot represent the full offset sequence.
                work.evolution_.reset();
                return std::vector<Solid>{work};
            }
            case ToolKind::Move: case ToolKind::Copy: case ToolKind::Linear:
                tr.SetTranslation(gp_Vec(pivot.XYZ()*i));
                break;
            case ToolKind::RotateEdge: {
                if (p.elements.size()!=1 || std::abs(std::remainder(p.value,2*std::numbers::pi))<1e-9)
                    throw std::invalid_argument("请选择一条直边并输入非零非整圈角度 (Invalid RotateEdge input)");
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> edges;
                TopExp::MapShapes(s,TopAbs_EDGE,edges);
                const int index=p.elements.front();
                if (index<1 || index>edges.Extent())
                    throw std::invalid_argument("旋转轴引用已失效，请重新指定 (RotateEdge Stale selection)");
                BRepAdaptor_Curve curve(TopoDS::Edge(edges(index)));
                if (curve.GetType()!=GeomAbs_Line) throw std::invalid_argument("旋转轴必须是直边 (RotateEdge axis must be straight)");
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
                    throw std::invalid_argument("环形阵列实例角度重复 (Duplicate circular instance)");
                tr.SetRotation(gp_Ax1(pivot,dir),i*p.value);
                break;
            case ToolKind::Mirror:
                tr.SetMirror(gp_Ax2(pivot,dir));
                break;
            case ToolKind::PushPull: {
                if (p.elements.size()!=1)
                    throw std::invalid_argument("请选择单个推拉平面 (PushPull requires one face)");
                if (std::abs(p.value)<1e-5)
                    throw std::invalid_argument("推拉距离不能为零或过短 (PushPull zero distance)");
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
                TopExp::MapShapes(s,TopAbs_FACE,map);
                const int index=p.elements.front();
                if (index<1 || index>map.Extent())
                    throw std::invalid_argument("面引用已失效，请重新指定 (PushPull Stale selection / Missing face)");
                Point n{};
                try { n=facePlane(index).normal; }
                catch (const std::exception&) {
                    throw std::invalid_argument("推拉面必须是平面 (PushPull face is not planar)");
                }
                if (gp_Vec(n.x-p.vector.x,n.y-p.vector.y,n.z-p.vector.z).Magnitude()>1e-6) {
                    if (gp_Vec(p.vector.x,p.vector.y,p.vector.z).Magnitude()<1e-6)
                        throw std::invalid_argument("推拉需指定面外法向指纹 (PushPull outward normal required)");
                    throw std::invalid_argument("面引用方向已改变，请重新指定 (面方向已改变，请重新选择)");
                }
                // Sweep the exact trimmed face, including every inner wire.
                BRepPrimAPI_MakePrism prism(map(index),gp_Vec(n.x,n.y,n.z)*p.value,true);
                if (!prism.IsDone()) throw std::runtime_error("无法生成推拉轮廓 (PushPull prism failed)");
                NCollection_List<TopoDS_Shape> args,tools;
                args.Append(s);
                tools.Append(prism.Shape());
                BRepAlgoAPI_BooleanOperation op;
                op.SetNonDestructive(true);
                op.SetArguments(args);
                op.SetTools(tools);
                op.SetOperation(p.value>0 ? BOPAlgo_FUSE : BOPAlgo_CUT);
                op.Build();
                if (!op.IsDone() || op.HasErrors()) throw std::runtime_error("推拉失败，请缩短距离 (PushPull boolean failed)");
                op.SimplifyResult(true,true);
                if (!TopExp_Explorer(op.Shape(),TopAbs_SOLID).More())
                    throw std::runtime_error("切除将清空实体，请缩短距离 (PushPull empties solid)");
                Solid result=checked(op.Shape());
                auto history=std::make_shared<Evolution>(Operation::Push);
                collect(*history,op,s,1,1,nullptr,prism.LastShape(),index);
                Evolution swept{Operation::Push};
                collect(swept,op,prism.Shape(),2,1);
                ShapeMap prismFaces;
                TopExp::MapShapes(prism.Shape(),TopAbs_FACE,prismFaces);
                for (auto step:swept.steps) {
                    if (step.kind!=Kind::Face || !step.output ||
                        prismFaces(step.source).IsSame(prism.FirstShape()) ||
                        prismFaces(step.source).IsSame(prism.LastShape())) continue;
                    step.role=Role::Wall;
                    history->steps.push_back(step);
                }
                Evolution::attach(result,history);
                auto before=metrics(), after=result.metrics();
                if (before.solid_count!=after.solid_count ||
                    (after.volume_mm3-before.volume_mm3)*std::copysign(1.,p.value)<=1e-9)
                    throw std::runtime_error("推拉会分割实体或未改变体积 (PushPull Invalid modified solid)");
                return std::vector<Solid>{std::move(result)};
            }
            case ToolKind::Fillet: case ToolKind::Chamfer: case ToolKind::Shell: {
                const bool shell=p.kind==ToolKind::Shell;
                const bool fillet=p.kind==ToolKind::Fillet;
                const std::string tag=shell ? "Shell" : (fillet ? "Fillet" : "Chamfer");
                const std::string label=shell ? "抽壳" : (fillet ? "圆角" : "倒角");
                if (p.elements.empty())
                    throw std::invalid_argument(label+"未选择边或面 ("+tag+" Missing size or selection)");
                if (!std::isfinite(p.value) || p.value<=Precision::Confusion())
                    throw std::invalid_argument(label+"尺寸或壁厚必须为正的有限数值 ("+tag+" Missing size or selection)");
                if (p.value>bboxDiagonal(s)*2.0)
                    throw std::invalid_argument(label+"参数过大，超出实体包围盒允许范围 ("+tag+" parameter too large)");
                NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
                TopExp::MapShapes(s,shell ? TopAbs_FACE : TopAbs_EDGE,map);
                std::vector<int> uniqueIds;
                for (int index:p.elements) {
                    if (index<1 || index>map.Extent())
                        throw std::invalid_argument("选择已失效，请重新指定 ("+tag+" Stale selection)");
                    if (std::ranges::find(uniqueIds,index)==uniqueIds.end()) uniqueIds.push_back(index);
                }
                // Work on a private copy, including the mapping of picked subshapes.
                BRepBuilderAPI_Copy copy(s,true,false);
                NCollection_List<TopoDS_Shape> selected;
                for (int index:uniqueIds) selected.Append(copy.ModifiedShape(map(index)));
                try {
                    // Sketch extrusions can wrap a single solid in a compound; OCCT
                    // offset/fillet builders expect the solid shape itself.
                    TopoDS_Shape baseShape=copy.Shape();
                    if (metrics().solid_count==1) {
                        TopExp_Explorer solidIt(baseShape,TopAbs_SOLID);
                        if (solidIt.More()) baseShape=solidIt.Current();
                    }
                    TopoDS_Shape out;
                    if (shell) {
                        BRepOffsetAPI_MakeThickSolid mk;
                        mk.MakeThickSolidByJoin(baseShape,selected,-p.value,1e-5);
                        if (mk.IsDone()) out=mk.Shape();
                    } else if (fillet) {
                        BRepFilletAPI_MakeFillet mk(baseShape);
                        for (const auto& e:selected) mk.Add(p.value,TopoDS::Edge(e));
                        mk.Build();
                        if (mk.IsDone()) out=mk.Shape();
                    } else {
                        BRepFilletAPI_MakeChamfer mk(baseShape);
                        for (const auto& e:selected) mk.Add(p.value,TopoDS::Edge(e));
                        mk.Build();
                        if (mk.IsDone()) out=mk.Shape();
                    }
                    if (out.IsNull() || !TopExp_Explorer(out,TopAbs_SOLID).More())
                        throw std::runtime_error(label+"未生成闭合实体，参数过大或不兼容 ("+tag+" Invalid or empty solid)");
                    Solid result(std::make_shared<Impl>(out));
                    auto m=result.metrics(), before=metrics();
                    if (!(m.volume_mm3>0) || !std::isfinite(m.volume_mm3) ||
                        m.solid_count!=before.solid_count || (shell && m.volume_mm3>=before.volume_mm3))
                        throw std::runtime_error(label+"结果无效，参数过大或不兼容 ("+tag+" Invalid modified solid)");
                    results.push_back(std::move(result));
                    return results;
                } catch (const std::invalid_argument& error) {
                    throw std::invalid_argument(label+"参数不兼容 ("+tag+"): "+(error.what()?error.what():""));
                } catch (const Standard_Failure& error) {
                    const std::string detail=occtFailureText(error);
                    throw std::runtime_error(label+"失败：参数过大、壁厚过厚或选择不兼容 ("+tag+
                        (detail.empty() ? std::string(")") : "): "+detail));
                } catch (const std::exception& error) {
                    const std::string what=error.what()?error.what():"";
                    throw std::runtime_error(label+"失败：参数过大、壁厚过厚或选择不兼容 ("+tag+
                        (what.empty() ? std::string(")") : "): "+what));
                } catch (...) {
                    throw std::runtime_error(label+"失败：未知几何内核异常 ("+tag+")");
                }
            }
            default: throw std::invalid_argument("未知工具类型 (Unknown tool)");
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

std::size_t Solid::traceBytes(const std::shared_ptr<const Evolution>& trace) {
    if (!trace) return 0;
    auto bytes=sizeof(Evolution)+sizeof(Evolution::Step)*trace->steps.capacity();
    for (const auto& input:trace->inputs) bytes+=sizeof(input)+sizeof(int)*input.faces.capacity();
    for (const auto& corner:trace->splitCorners) bytes+=sizeof(corner)+sizeof(int)*corner.capacity();
    return bytes;
}

std::size_t Solid::estimatedBytes() const {
    if (isMesh()) return 256+std::size_t(triangles())*48;
    std::size_t faces=0,edges=0,vertices=0;
    for (TopExp_Explorer e(data_->shape,TopAbs_FACE);e.More();e.Next()) ++faces;
    for (TopExp_Explorer e(data_->shape,TopAbs_EDGE);e.More();e.Next()) ++edges;
    for (TopExp_Explorer e(data_->shape,TopAbs_VERTEX);e.More();e.Next()) ++vertices;
    return 256+faces*512+edges*256+vertices*128+
        traceBytes(evolution_);
}

int Solid::edgeCount() const {
    if (isMesh()) return 0;
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(data_->shape,TopAbs_EDGE,edges);
    return edges.Extent();
}

int Solid::matchCurvedFace(const Solid& previous,int previousIndex) const {
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> oldFaces,faces;
    TopExp::MapShapes(previous.data_->shape,TopAbs_FACE,oldFaces);
    if (previousIndex<1 || previousIndex>oldFaces.Extent()) return 0;
    const auto old=TopoDS::Face(oldFaces(previousIndex));
    const auto type=BRepAdaptor_Surface(old).GetType();
    if (type==GeomAbs_Plane) return 0;
    auto bounds=[](const TopoDS_Face& face) {
        Bnd_Box box;
        BRepBndLib::AddOptimal(face,box,false,false);
        std::array<double,6> b{};
        box.Get(b[0],b[1],b[2],b[3],b[4],b[5]);
        return b;
    };
    const auto expected=bounds(old);
    GProp_GProps original;
    BRepGProp::SurfaceProperties(old,original);
    TopExp::MapShapes(data_->shape,TopAbs_FACE,faces);
    int match=0;
    for (int i=1;i<=faces.Extent();++i) {
        const auto face=TopoDS::Face(faces(i));
        if (face.Orientation()!=old.Orientation() || BRepAdaptor_Surface(face).GetType()!=type) continue;
        // Conservative world-space identity check. A resized or split wall
        // requires reselection until persistent surface provenance is available.
        constexpr double tol=1e-6;
        if (!std::ranges::equal(expected,bounds(face),[](double a,double b){ return std::abs(a-b)<=tol; }))
            continue;
        GProp_GProps props;
        BRepGProp::SurfaceProperties(face,props);
        if (props.CentreOfMass().Distance(original.CentreOfMass())>tol ||
            std::abs(props.Mass()-original.Mass())>tol*std::max(1.0,original.Mass())) continue;
        if (match) return 0;
        match=i;
    }
    return match;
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
    if (!std::isfinite(scale) || !(scale>0)) throw std::invalid_argument("网格缩放比例无效 (Invalid STL scale)");
    return kernel([&] {
        auto mesh=RWStl::ReadStream(in);
        if (mesh.IsNull() || mesh->NbTriangles()<1)
            throw std::runtime_error("STL 文件无效 (Invalid STL)");
        for (int i=1;i<=mesh->NbNodes();++i) {
            auto xyz=mesh->Node(i).XYZ()*scale;
            if (!std::isfinite(xyz.SquareModulus())) throw std::runtime_error("网格顶点非有限 (Invalid vertex)");
            mesh->SetNode(i,gp_Pnt(xyz));
        }
        return Solid(std::make_shared<Impl>(mesh));
    });
}

namespace {
void recordSubshapes(const TopoDS_Shape& root,const BRepTools_ShapeSet& set,
                     std::vector<Solid::ArchiveShape>& records) {
    using Map=NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher>;
    Map groups[3];
    const TopAbs_ShapeEnum kinds[]={TopAbs_FACE,TopAbs_EDGE,TopAbs_VERTEX};
    records.clear();
    for (int k=0;k<3;++k) TopExp::MapShapes(root,kinds[k],groups[k]);
    for (int k=0;k<3;++k) {
        for (int n=1;n<=groups[k].Extent();++n) {
            const auto& shape=groups[k](n);
            Solid::ArchiveShape r{};
            r.kind=k;
            r.local=n;
            r.shape=set.Index(shape.Located(TopLoc_Location()));
            if (r.shape<=0 || records.size()>=200000) throw std::runtime_error("Invalid topology table");
            r.orientation=int(shape.Orientation());
            auto tr=shape.Location().Transformation();
            for (int i=1;i<=3;++i) for (int j=1;j<=4;++j) r.geometry.push_back(tr.Value(i,j));
            if (k<2) {
                GProp_GProps props;
                if (k==0) {
                    auto f=TopoDS::Face(shape);
                    r.geometryType=int(BRepAdaptor_Surface(f).GetType());
                    BRepGProp::SurfaceProperties(f,props);
                } else {
                    auto e=TopoDS::Edge(shape);
                    r.geometryType=BRep_Tool::Degenerated(e)?-1:int(BRepAdaptor_Curve(e).GetType());
                    BRepGProp::LinearProperties(e,props);
                }
                const auto p=props.CentreOfMass();
                r.geometry.insert(r.geometry.end(),{props.Mass(),p.X(),p.Y(),p.Z()});
                for (TopExp_Explorer it(shape,kinds[k+1]);it.More();it.Next()) {
                    const auto& child=it.Current();
                    int id=groups[k+1].FindIndex(child);
                    if (!id) throw std::runtime_error("Missing topology child");
                    r.children.push_back({id,int(child.Orientation())});
                }
                std::sort(r.children.begin(),r.children.end());
            } else {
                const auto p=BRep_Tool::Pnt(TopoDS::Vertex(shape));
                r.geometry.insert(r.geometry.end(),{p.X(),p.Y(),p.Z()});
            }
            records.push_back(std::move(r));
        }
    }
}
}

Solid Solid::readBrep(std::istream& in,std::vector<ArchiveShape>* mapping) {
    return kernel([&] {
        TopoDS_Shape shape;
        BRepTools_ShapeSet set{BRep_Builder{}};
        set.Read(in);
        if (in.fail() || !set.NbShapes()) throw std::runtime_error("Invalid BREP");
        set.Read(shape,in);
        if (in.fail() || shape.IsNull()) throw std::runtime_error("BREP 数据无效 (Invalid BREP)");
        Solid result(std::make_shared<Impl>(shape));
        if (mapping) recordSubshapes(shape,set,*mapping);
        return result;
    });
}

void Solid::writeBrep(std::ostream& out,std::vector<ArchiveShape>* mapping) const {
    const auto shape=OcctDisplay::shape(*this);
    BRepTools_ShapeSet set(false,false);
    set.SetFormatNb(TopTools_FormatVersion_CURRENT);
    set.Add(shape);
    if (mapping) recordSubshapes(shape,set,*mapping);
    set.Write(out);
    set.Write(shape,out);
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
            // Two opposite chords contribute to a measured diameter. Keep the
            // fine STL chord error within half the 0.01 mm slicer check.
            BRepMesh_IncrementalMesh mesh(copy,fine ? 0.005 : 0.1,false,fine ? 0.1 : 0.5);
            if (!mesh.IsDone()) throw std::runtime_error("Tessellation failed");
            builder.Add(group,copy);
        }
    }
    StlAPI_Writer writer;
    writer.ASCIIMode()=false;
    if (!writer.Write(group,out)) throw std::runtime_error("STL write failed");
}
} // namespace rad3d
