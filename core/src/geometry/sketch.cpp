// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "evolution.hpp"
#include "occt_display.hpp"
#include "ellipse.hpp"
#include "spline_curve.hpp"
#include <rad3d/regions.hpp>
#include <BRepAdaptor_Surface.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <BRep_Tool.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <algorithm>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <gp_Circ.hxx>
#include <gp.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_HArray1.hxx>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace rad3d {
namespace {
gp_Ax2 axes(const Plane& p) {
    return {{p.origin.x,p.origin.y,p.origin.z},{p.normal.x,p.normal.y,p.normal.z},
            {p.right.x,p.right.y,p.right.z}};
}
gp_Pnt point(const gp_Ax2& a,UV p) {
    if (!std::isfinite(p.u) || !std::isfinite(p.v)) throw std::invalid_argument("Nonfinite point");
    return a.Location().Translated(gp_Vec(a.XDirection())*p.u+gp_Vec(a.YDirection())*p.v);
}
} // namespace
namespace spline {
std::vector<UV> points(const UV& start,const std::vector<UV>& interior,const UV& end) {
    std::vector<UV> out;
    out.reserve(interior.size()+2);
    out.push_back(start);
    out.insert(out.end(),interior.begin(),interior.end());
    out.push_back(end);
    return out;
}
bool closed(const std::vector<UV>& pts) {
    return pts.size()>2 && std::hypot(pts.front().u-pts.back().u,pts.front().v-pts.back().v)<=1e-7;
}
std::vector<UV> samples(const std::vector<UV>& pts,int perSpan) {
    if (pts.size()<2) return pts;
    perSpan=std::clamp(perSpan,2,256);
    const bool periodic=closed(pts);
    try {
        const int count=int(pts.size())-(periodic?1:0);
        occ::handle<NCollection_HArray1<gp_Pnt>> array=new NCollection_HArray1<gp_Pnt>(1,count);
        for (int i=0;i<count;++i) array->SetValue(i+1,gp_Pnt(pts[size_t(i)].u,pts[size_t(i)].v,0.0));
        GeomAPI_Interpolate interp(array,periodic,1e-7);
        interp.Perform();
        if (!interp.IsDone() || interp.Curve().IsNull()) return pts;
        const auto curve=interp.Curve();
        const int spans=int(pts.size())-1;
        const int total=spans*perSpan;
        const double first=curve->FirstParameter(),last=curve->LastParameter();
        std::vector<UV> out;
        out.reserve(size_t(total+1));
        for (int i=0;i<=total;++i) {
            const gp_Pnt p=curve->Value(first+(last-first)*double(i)/double(total));
            out.push_back({p.X(),p.Y()});
        }
        if (periodic) { out.front()=pts.front(); out.back()=pts.front(); }
        return out;
    } catch (...) { return pts; }
}
double length(const std::vector<UV>& pts) {
    const auto path=samples(pts,24);
    double total=0;
    for (size_t i=1;i<path.size();++i)
        total+=std::hypot(path[i].u-path[i-1].u,path[i].v-path[i-1].v);
    return total;
}
double signedArea(const std::vector<UV>& pts,const UV& origin) {
    if (pts.size()<2) return 0;
    const auto path=samples(pts,16);
    double twice=0;
    for (size_t i=1;i<path.size();++i) {
        const double au=path[i-1].u-origin.u,av=path[i-1].v-origin.v;
        const double bu=path[i].u-origin.u,bv=path[i].v-origin.v;
        twice+=au*bv-bu*av;
    }
    return 0.5*twice;
}
TopoDS_Edge edge3d(const std::vector<UV>& pts,const gp_Ax2& axes) {
    if (pts.size()<3) throw std::invalid_argument("Invalid spline");
    const bool periodic=closed(pts);
    const int count=int(pts.size())-(periodic?1:0);
    occ::handle<NCollection_HArray1<gp_Pnt>> array=new NCollection_HArray1<gp_Pnt>(1,count);
    for (int i=0;i<count;++i) array->SetValue(i+1,point(axes,pts[size_t(i)]));
    GeomAPI_Interpolate interp(array,periodic,1e-7);
    interp.Perform();
    if (!interp.IsDone() || interp.Curve().IsNull()) throw std::invalid_argument("Invalid spline");
    occ::handle<Geom_Curve> curve=interp.Curve();
    BRepBuilderAPI_MakeEdge build(curve);
    if (!build.IsDone()) throw std::invalid_argument("Invalid spline edge");
    return build.Edge();
}
TopoDS_Edge edge2d(const std::vector<UV>& pts) {
    return edge3d(pts,gp_Ax2(gp::Origin(),gp::DZ(),gp::DX()));
}

Definition definition(const UV& start,const std::vector<UV>& interior,
                      const std::vector<UV>& handles,SplineKind kind,const UV& end) {
    Definition out;
    out.kind=kind;
    out.points.reserve(interior.size()+2);
    out.points.push_back(start);
    out.points.insert(out.points.end(),interior.begin(),interior.end());
    out.points.push_back(end);
    out.handles=handles;
    return out;
}
bool closed(const Definition& def) {
    return def.points.size()>2 &&
           std::hypot(def.points.front().u-def.points.back().u,
                      def.points.front().v-def.points.back().v)<=1e-7;
}
namespace {
// A fit spline is a cubic Hermite chain. Two-point control splines before the
// first extension use the same preliminary Hermite representation; once a
// third control point exists the whole curve is a single N-degree Bezier.
bool fitGeometry(const Definition& def) {
    return def.kind==SplineKind::Fit ||
           (def.kind==SplineKind::Control && !def.handles.empty());
}
std::vector<UV> fitPoles(const Definition& def) {
    if (def.points.size()<2 || def.handles.size()!=def.points.size()*2)
        throw std::invalid_argument("Invalid fit spline handles");
    std::vector<UV> poles;
    poles.reserve(def.points.size()*3-2);
    poles.push_back(def.points.front());
    for (size_t i=0;i+1<def.points.size();++i) {
        poles.push_back(def.handles[2*i+1]);
        poles.push_back(def.handles[2*(i+1)]);
        poles.push_back(def.points[i+1]);
    }
    return poles;
}
template<class Map>
occ::handle<Geom_BSplineCurve> fitCurve(const Definition& def,Map map) {
    const auto uvPoles=fitPoles(def);
    const int spans=int(def.points.size())-1;
    NCollection_Array1<gp_Pnt> poles(1,int(uvPoles.size()));
    for (int i=0;i<int(uvPoles.size());++i) poles.SetValue(i+1,map(uvPoles[size_t(i)]));
    NCollection_Array1<double> knots(1,spans+1);
    NCollection_Array1<int> mult(1,spans+1);
    for (int i=0;i<=spans;++i) {
        knots.SetValue(i+1,double(i));
        mult.SetValue(i+1,(i==0||i==spans)?4:3);
    }
    return new Geom_BSplineCurve(poles,knots,mult,3,false);
}
template<class Map>
occ::handle<Geom_BezierCurve> bezierCurve(const Definition& def,Map map) {
    if (def.points.size()<2 || def.points.size()>25)
        throw std::invalid_argument("Invalid Bezier spline");
    NCollection_Array1<gp_Pnt> poles(1,int(def.points.size()));
    for (size_t i=0;i<def.points.size();++i) poles.SetValue(int(i)+1,map(def.points[i]));
    return new Geom_BezierCurve(poles);
}
// Uniform open knot vector, clamped to both ends. The first five poles
// reproduce the degree 1..4 Bezier cases; further poles add local spans.
template<class Map>
occ::handle<Geom_BSplineCurve> controlCurve(const Definition& def, Map map) {
    const int n=int(def.points.size()), degree=std::min(n-1,4), spans=n-degree;
    if (n<2 || n>65 || !def.handles.empty()) throw std::invalid_argument("Invalid control B-spline");
    NCollection_Array1<gp_Pnt> poles(1,n);
    for (int i=0;i<n;++i) poles.SetValue(i+1,map(def.points[i]));
    NCollection_Array1<double> knots(1,spans+1);
    NCollection_Array1<int> mult(1,spans+1);
    for (int i=0;i<=spans;++i) {
        knots.SetValue(i+1,double(i)/spans);
        mult.SetValue(i+1,i==0 || i==spans ? degree+1 : 1);
    }
    return new Geom_BSplineCurve(poles,knots,mult,degree,false);
}
gp_Pnt identityPoint(UV p) { return gp_Pnt(p.u,p.v,0.0); }
} // namespace

std::vector<UV> samples(const Definition& def,int perSpan) {
    if (def.points.size()<2) return def.points;
    perSpan=std::clamp(perSpan,2,256);
    if (def.kind==SplineKind::Interpolating) return samples(def.points,perSpan);
    try {
        if (fitGeometry(def)) {
            const auto curve=fitCurve(def,identityPoint);
            const int spans=int(def.points.size())-1;
            const int total=spans*perSpan;
            std::vector<UV> out;
            out.reserve(size_t(total+1));
            for (int i=0;i<=total;++i) {
                const gp_Pnt p=curve->Value(double(i)/double(perSpan));
                out.push_back({p.X(),p.Y()});
            }
            return out;
        }
        if (def.kind==SplineKind::ControlBSpline) {
            const auto curve=controlCurve(def,identityPoint);
            const int total=std::max(perSpan,8*(int(def.points.size())-1));
            std::vector<UV> out;
            out.reserve(total+1);
            for (int i=0;i<=total;++i) {
                const auto p=curve->Value(double(i)/total);
                out.push_back({p.X(),p.Y()});
            }
            return out;
        }
        const auto curve=bezierCurve(def,identityPoint);
        const int degree=std::max(1,int(def.points.size())-1);
        const int total=std::max(perSpan,8*degree);
        std::vector<UV> out;
        out.reserve(size_t(total+1));
        for (int i=0;i<=total;++i) {
            const gp_Pnt p=curve->Value(double(i)/double(total));
            out.push_back({p.X(),p.Y()});
        }
        return out;
    } catch (...) { return def.points; }
}
double length(const Definition& def) {
    const auto path=samples(def,24);
    double total=0;
    for (size_t i=1;i<path.size();++i)
        total+=std::hypot(path[i].u-path[i-1].u,path[i].v-path[i-1].v);
    return total;
}
double signedArea(const Definition& def,const UV& origin) {
    const auto path=samples(def,16);
    double twice=0;
    for (size_t i=1;i<path.size();++i) {
        const double au=path[i-1].u-origin.u,av=path[i-1].v-origin.v;
        const double bu=path[i].u-origin.u,bv=path[i].v-origin.v;
        twice+=au*bv-bu*av;
    }
    return 0.5*twice;
}
TopoDS_Edge edge3d(const Definition& def,const gp_Ax2& axes) {
    if (def.kind==SplineKind::Interpolating) return edge3d(def.points,axes);
    occ::handle<Geom_Curve> curve;
    if (fitGeometry(def)) {
        const auto built=fitCurve(def,[&](UV p){ return point(axes,p); });
        curve=occ::handle<Geom_Curve>(built);
    } else if (def.kind==SplineKind::ControlBSpline) {
        const auto built=controlCurve(def,[&](UV p){ return point(axes,p); });
        curve=occ::handle<Geom_Curve>(built);
    } else {
        const auto built=bezierCurve(def,[&](UV p){ return point(axes,p); });
        curve=occ::handle<Geom_Curve>(built);
    }
    BRepBuilderAPI_MakeEdge build(curve);
    if (!build.IsDone()) throw std::invalid_argument("Invalid spline edge");
    return build.Edge();
}
TopoDS_Edge edge2d(const Definition& def) {
    return edge3d(def,gp_Ax2(gp::Origin(),gp::DZ(),gp::DX()));
}
} // namespace spline
namespace {
struct SourceEdge { TopoDS_Shape edge; std::uint64_t profile,segment; };
using WireOrigins=std::vector<SourceEdge>;
TopoDS_Wire wire(const gp_Ax2& a,const Profile& profile,WireOrigins* sources=nullptr) {
    auto last=point(a,profile.start);
    BRepBuilderAPI_MakeWire build;
    if (profile.ellipse) {
        build.Add(BRepBuilderAPI_MakeEdge(ellipseGeometry(a,profile)).Edge());
    } else if (profile.radius!=0) {
        if (!profile.chain.empty() || !std::isfinite(profile.radius) || profile.radius<=Precision::Confusion())
            throw std::invalid_argument("Invalid circle");
        auto center=a;
        center.SetLocation(last);
        build.Add(BRepBuilderAPI_MakeEdge(gp_Circ(center,profile.radius)).Edge());
    }
    if (sources && profile.chain.empty() && build.IsDone())
        sources->push_back({build.Edge(),profile.elementId,0});
    for (size_t i=0;i<profile.chain.size();++i) {
        const auto& segment=profile.chain[i];
        auto end=point(a,segment.end);
        if (segment.splineLike()) {
            if (segment.through) throw std::invalid_argument("Spline cannot have a through point");
            build.Add(spline::edge3d(spline::definition(
                profile.from(i),segment.spline,segment.splineHandles,segment.splineKind,segment.end),a));
        } else if (last.Distance(end)<=Precision::Confusion()) throw std::invalid_argument("Short edge");
        else if (segment.through) {
            GC_MakeArcOfCircle arc(last,point(a,*segment.through),end);
            if (!arc.IsDone()) throw std::invalid_argument("Invalid arc");
            build.Add(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
        } else build.Add(BRepBuilderAPI_MakeEdge(last,end).Edge());
        if (!build.IsDone()) throw std::invalid_argument("Disconnected wire");
        if (sources) sources->push_back({build.Edge(),profile.elementId,segment.elementId});
        last=end;
    }
    return build.Wire();
}

double signedArea(const Profile& profile) {
    constexpr double pi=std::numbers::pi;
    if (profile.ellipse) return pi*profile.ellipse->x*profile.ellipse->y;
    if (profile.radius>0) return pi*profile.radius*profile.radius;
    double area=0;
    for (size_t i=0;i<profile.chain.size();++i) {
        auto p0=profile.from(i),p1=profile.chain[i].end;
        if (profile.chain[i].splineLike()) {
            area+=spline::signedArea(spline::definition(
                p0,profile.chain[i].spline,profile.chain[i].splineHandles,profile.chain[i].splineKind,p1),{0,0});
        } else if (auto m=profile.chain[i].through) {
            auto cross=[](UV a,UV b){return a.u*b.v-a.v*b.u;};
            double d=2*(cross(p0,*m)+cross(*m,p1)+cross(p1,p0));
            if (std::abs(d)<=1e-18) throw std::invalid_argument("Collinear arc");
            auto sq=[](UV p){return p.u*p.u+p.v*p.v;};
            // The determinant follows start, through, end. Keep that
            // orientation for both Cramer numerators as well.
            double cx=(sq(p0)*(m->v-p1.v)+sq(p1)*(p0.v-m->v)+sq(*m)*(p1.v-p0.v))/d;
            double cy=(sq(p0)*(p1.u-m->u)+sq(p1)*(m->u-p0.u)+sq(*m)*(p0.u-p1.u))/d;
            double r=std::hypot(p0.u-cx,p0.v-cy);
            auto angle=[&](UV p){return std::atan2(p.v-cy,p.u-cx);};
            double a0=angle(p0),a1=angle(p1),am=angle(*m);
            auto turn=[](double x){x=std::fmod(x,2*pi); return x<0?x+2*pi:x;};
            double ccw=turn(a1-a0), through=turn(am-a0);
            double sweep=through<=ccw+1e-12 ? ccw : -(2*pi-ccw);
            area+=0.5*(r*cx*(std::sin(a1)-std::sin(a0))-r*cy*(std::cos(a1)-std::cos(a0))+r*r*sweep);
        } else area+=0.5*(p0.u*p1.v-p1.u*p0.v);
    }
    return area;
}

void orient(TopoDS_Wire& w,double area,bool outer) {
    if ((outer && area<0) || (!outer && area>0)) w.Reverse();
}

TopoDS_Face regionFace(const gp_Ax2& a,const std::vector<Profile>& profiles,
                       const regions::Region& region,WireOrigins* sources=nullptr) {
    auto outer=wire(a,profiles.at(size_t(region.outer)),sources);
    orient(outer,signedArea(profiles.at(size_t(region.outer))),true);
    BRepBuilderAPI_MakeFace make(gp_Pln(gp_Ax3(a)),outer,true);
    if (!make.IsDone()) throw std::invalid_argument("Invalid outer boundary");
    for (int index:region.holes) {
        auto hole=wire(a,profiles.at(size_t(index)),sources);
        orient(hole,signedArea(profiles.at(size_t(index))),false);
        make.Add(hole);
        if (!make.IsDone()) throw std::invalid_argument("Invalid inner boundary");
    }
    auto face=make.Face();
    if (!BRepCheck_Analyzer(face).IsValid()) throw std::invalid_argument("Invalid region face");
    return face;
}

std::vector<int> selectedRegions(const regions::Result& analysis,const std::vector<int>& selected) {
    if (!analysis.ok()) {
        const auto& issue=analysis.issues.front();
        throw std::invalid_argument(issue.diagnostic().empty()?"Invalid sketch region":issue.diagnostic());
    }
    std::vector<int> ids;
    if (selected.empty()) {
        ids.reserve(analysis.regions.size());
        for (int i=0;i<int(analysis.regions.size());++i) ids.push_back(i);
    } else {
        for (int id:selected) {
            if (id<0 || id>=int(analysis.regions.size()))
                throw std::invalid_argument("Unknown sketch region");
            if (std::ranges::find(ids,id)==ids.end()) ids.push_back(id);
        }
    }
    if (ids.empty()) throw std::invalid_argument("No sketch region selected");
    return ids;
}

TopoDS_Compound faces(const gp_Ax2& a,const std::vector<Profile>& profiles,
                      const regions::Result& analysis,const std::vector<int>& ids) {
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    for (int id:ids) builder.Add(group,regionFace(a,profiles,analysis.regions.at(size_t(id))));
    return group;
}

TopoDS_Shape prism(const gp_Ax2& a,const std::vector<Profile>& profiles,
                   const std::vector<int>& selected,double signedLength,double startOffset,Evolution& record) {
    auto analysis=regions::analyze(profiles);
    auto ids=selectedRegions(analysis,selected);
    WireOrigins sources;
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    std::vector<std::pair<TopoDS_Shape,std::uint64_t>> caps;
    for (int id:ids) {
        const auto& region=analysis.regions.at(id);
        auto cap=regionFace(a,profiles,region,&sources);
        builder.Add(group,cap);
        caps.emplace_back(cap,profiles.at(region.outer).elementId);
    }
    BRepPrimAPI_MakePrism maker(group,gp_Vec(a.Direction())*signedLength);
    auto shape=maker.Shape();
    BRepBuilderAPI_Transform transform(gp_Trsf{});
    if (startOffset!=0) {
        gp_Trsf tr;
        tr.SetTranslation(gp_Vec(a.Direction())*startOffset);
        transform=BRepBuilderAPI_Transform(shape,tr,false);
        shape=transform.Shape();
    }
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> result;
    TopExp::MapShapes(shape,TopAbs_FACE,result);
    using Role=Evolution::Role;
    auto birth=[&](const TopoDS_Shape& output,Role role,std::uint64_t profileId,std::uint64_t segment=0) {
            if (output.IsNull() || output.ShapeType()!=TopAbs_FACE) return;
            const int index=result.FindIndex(startOffset==0?output:transform.ModifiedShape(output));
            if (index) record.steps.push_back({Evolution::Kind::Face,0,0,1,index,
                                              Evolution::Change::Generated,role,profileId,segment});
    };
    for (const auto& [face,id]:caps) {
        birth(maker.FirstShape(face),Role::Start,id);
        birth(maker.LastShape(face),Role::End,id);
    }
    for (const auto& source:sources)
        for (const auto& side:maker.Generated(source.edge))
            birth(side,Role::Wall,source.profile,source.segment);
    return shape;
}
}

Plane Plane::base(int i) {
    if (i==0) return {};
    if (i==1) return {{},{0,-1,0},{1,0,0}};
    if (i==2) return {{},{1,0,0},{0,1,0}};
    throw std::invalid_argument("Unknown plane");
}

bool OcctDisplay::facePlane(const TopoDS_Face& f, Plane& out, Point* location) {
    if (f.IsNull()) return false;
    BRepAdaptor_Surface surface(f);
    gp_Pln plane;
    const auto type = surface.GetType();
    if (type == GeomAbs_Plane) {
        plane = surface.Plane();
    } else if (type == GeomAbs_BSplineSurface || type == GeomAbs_BezierSurface ||
               type == GeomAbs_SurfaceOfExtrusion || type == GeomAbs_OffsetSurface ||
               type == GeomAbs_OtherSurface) {
        try {
            // Affine transforms, lofts, sweeps, offsets and imported STEP faces
            // can encode an exact plane as a non-analytic surface.
            const auto geom = BRep_Tool::Surface(f);
            if (geom.IsNull()) return false;
            GeomLib_IsPlanarSurface test(geom, 1e-6);
            if (!test.IsPlanar()) return false;
            plane = test.Plan();
            const double uMid = 0.5 * (surface.FirstUParameter() + surface.LastUParameter());
            const double vMid = 0.5 * (surface.FirstVParameter() + surface.LastVParameter());
            if (std::isfinite(uMid) && std::isfinite(vMid)) {
                gp_Pnt point;
                gp_Vec du, dv;
                surface.D1(uMid, vMid, point, du, dv);
                const gp_Vec cross = du.Crossed(dv);
                if (cross.SquareMagnitude() > 1e-18 &&
                    cross.Dot(gp_Vec(plane.Axis().Direction())) < 0) {
                    plane.UReverse();
                }
            }
        } catch (...) {
            return false;
        }
    } else {
        return false;
    }
    auto n = plane.Axis().Direction();
    if (!plane.Direct()) n.Reverse();
    if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
    // Project the world origin and a stable world axis onto the support plane.
    auto o = n.XYZ() * plane.Location().XYZ().Dot(n.XYZ());
    gp_Dir x = std::abs(n.X()) < 0.99 ? gp::DX() : gp::DY();
    auto u = gp_Ax2(gp_Pnt(o), n, x).XDirection();
    out = {{o.X(), o.Y(), o.Z()}, {n.X(), n.Y(), n.Z()}, {u.X(), u.Y(), u.Z()}};
    if (location) {
        if (type == GeomAbs_Plane) {
            const auto loc = plane.Location();
            *location = {loc.X(), loc.Y(), loc.Z()};
        } else {
            Bnd_Box box;
            BRepBndLib::Add(f, box);
            if (!box.IsVoid()) {
                double xmin = 0, ymin = 0, zmin = 0, xmax = 0, ymax = 0, zmax = 0;
                box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
                const gp_XYZ c((xmin + xmax) * 0.5, (ymin + ymax) * 0.5, (zmin + zmax) * 0.5);
                const gp_XYZ projected = c - n.XYZ() * (c.Dot(n.XYZ()) - o.Dot(n.XYZ()));
                *location = {projected.X(), projected.Y(), projected.Z()};
            } else {
                const auto loc = plane.Location();
                *location = {loc.X(), loc.Y(), loc.Z()};
            }
        }
    }
    return true;
}

Plane Solid::facePlane(int face) const {
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
    TopExp::MapShapes(OcctDisplay::shape(*this),TopAbs_FACE,map);
    if (face<1 || face>map.Extent()) throw std::invalid_argument("Missing face");
    Plane out;
    if (!OcctDisplay::facePlane(TopoDS::Face(map(face)), out))
        throw std::invalid_argument("Select a flat face");
    return out;
}

std::vector<FaceFingerprint> Solid::planarFaceFingerprints() const {
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
    TopExp::MapShapes(OcctDisplay::shape(*this),TopAbs_FACE,map);
    std::vector<FaceFingerprint> result;
    result.reserve(map.Extent());
    auto dot=[](const Point& a,const Point& b) { return a.x*b.x+a.y*b.y+a.z*b.z; };
    auto cross=[](const Point& a,const Point& b) {
        return Point{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    };
    auto sub=[](const Point& a,const Point& b) { return Point{a.x-b.x,a.y-b.y,a.z-b.z}; };
    auto add=[](const Point& a,const Point& b) { return Point{a.x+b.x,a.y+b.y,a.z+b.z}; };
    auto scale=[](const Point& a,double s) { return Point{a.x*s,a.y*s,a.z*s}; };
    for (int i=1;i<=map.Extent();++i) {
        auto face=TopoDS::Face(map(i));
        Plane p;
        if (!OcctDisplay::facePlane(face, p)) continue;
        Bnd_Box box;
        BRepBndLib::Add(face,box);
        if (box.IsVoid()) continue;
        double xmin=0,ymin=0,zmin=0,xmax=0,ymax=0,zmax=0;
        box.Get(xmin,ymin,zmin,xmax,ymax,zmax);
        const Point center{(xmin+xmax)*0.5,(ymin+ymax)*0.5,(zmin+zmax)*0.5};
        const Point rel=sub(center,p.origin);
        const Point up=cross(p.normal,p.right);
        // Anchor lives on the supporting plane; moving the plane along its
        // normal leaves this tangential reference point unchanged.
        const Point anchor=add(p.origin,add(scale(p.right,dot(rel,p.right)),scale(up,dot(rel,up))));
        FaceFingerprint fp;
        fp.index=i;
        fp.normal=p.normal;
        fp.planeOrigin=p.origin;
        fp.right=p.right;
        fp.anchor=anchor;
        result.push_back(fp);
    }
    return result;
}

Profile Profile::rectangle(UV a,UV b) {
    return {a,{{{b.u,a.v},{}},{b,{}},{{a.u,b.v},{}},{a,{}}}};
}
Profile Profile::circle(UV center,double r) {
    if (!(r>Precision::Confusion()) || !std::isfinite(r)) throw std::invalid_argument("Bad radius");
    return {center,{},r};
}
bool Profile::closed() const {
    if (radius>0 || ellipse) return true;
    if (chain.empty()) return false;
    if (chain.size()<2 && !chain.front().splineLike()) return false;
    for (const auto& e:chain) if (e.restart) return false;
    auto end=chain.back().end;
    return std::hypot(start.u-end.u,start.v-end.v)<=Precision::Confusion();
}

size_t Profile::vertexCount() const {
    if (radius>0 || ellipse) return 1;
    if (chain.empty()) return standalonePoint ? 1 : 0;
    return closed() ? chain.size() : chain.size()+1;
}

UV Profile::vertex(size_t index) const {
    if (radius>0 || ellipse) {
        if (index) throw std::out_of_range("Vertex index");
        return start;
    }
    if (index>=vertexCount()) throw std::out_of_range("Vertex index");
    return index ? chain.at(index-1).end : start;
}

void Profile::setVertex(size_t index,UV position) {
    if (!std::isfinite(position.u) || !std::isfinite(position.v))
        throw std::invalid_argument("Nonfinite point");
    if (radius>0 || ellipse) {
        if (index) throw std::out_of_range("Vertex index");
        start=position;
        return;
    }
    if (index>=vertexCount()) throw std::out_of_range("Vertex index");
    const bool wasClosed=closed();
    if (!index) {
        start=position;
        if (wasClosed) chain.back().end=position;
    } else chain.at(index-1).end=position;
}

size_t Profile::vertexFromPoint(size_t edge,bool end) const {
    if (radius>0 || edge>=chain.size()) throw std::invalid_argument("Not an edge vertex");
    if (!closed()) return edge+(end?1:0);
    return end && edge+1==chain.size() ? 0 : edge+(end?1:0);
}

int Solid::winding(const Profile& profile) {
    const auto area=signedArea(profile);
    return area>0?1:area<0?-1:0;
}

TopoDS_Shape OcctDisplay::outline(const Plane& p,const Profile& profile) {
    if (std::ranges::any_of(profile.chain,[](auto& s){return s.restart.has_value();})) {
        BRep_Builder b;
        TopoDS_Compound compound;
        b.MakeCompound(compound);
        for (size_t i=0;i<profile.chain.size();++i) {
            auto s=profile.chain[i];
            s.restart.reset();
            b.Add(compound,wire(axes(p),Profile{profile.from(i),{s}}));
        }
        return compound;
    }
    return wire(axes(p),profile);
}

void Sketch::validate() const {
    auto valid=[](Point a) { return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z); };
    auto finite=[](UV p) { return std::isfinite(p.u)&&std::isfinite(p.v); };
    auto dot=[](Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;};
    auto n=plane.normal,u=plane.right;
    if (name.find_first_not_of(L" \t\r\n")==name.npos || !valid(plane.origin) || !valid(n) || !valid(u)
        || std::abs(dot(n,n)-1)>1e-8 || std::abs(dot(u,u)-1)>1e-8 || std::abs(dot(n,u))>1e-8)
        throw std::invalid_argument("Invalid sketch");
    if (profiles.size()>1000 || constraints.size()>10000)
        throw std::invalid_argument("Sketch is too large");
    for (const auto& profile:profiles) {
        if (!finite(profile.start) || !std::isfinite(profile.radius) || profile.chain.size()>10000)
            throw std::invalid_argument("Invalid profile");
        if (profile.ellipse && !validEllipse(profile)) throw std::invalid_argument("Invalid ellipse");
        if (profile.standalonePoint) {
            if (profile.radius!=0 || !profile.chain.empty()) throw std::invalid_argument("Invalid standalone point");
            continue;
        }
        if (profile.radius!=0) {
            if (!profile.chain.empty() || !(profile.radius>Precision::Confusion()))
                throw std::invalid_argument("Invalid circle");
        } else {
            if (!profile.ellipse && (profile.chain.empty() || profile.chain.front().restart))
                throw std::invalid_argument("Invalid profile");
            for (const auto& segment:profile.chain) {
                if (!finite(segment.end)) throw std::invalid_argument("Invalid point");
                if (segment.through && !finite(*segment.through)) throw std::invalid_argument("Invalid arc point");
                if (segment.restart && !finite(*segment.restart)) throw std::invalid_argument("Invalid restart");
                if (segment.splineKind<SplineKind::Interpolating || segment.splineKind>SplineKind::ControlBSpline)
                    throw std::invalid_argument("Invalid spline kind");
                if (segment.splineLike()) {
                    if (segment.through) throw std::invalid_argument("Invalid spline");
                    const UV start=profile.from(size_t(&segment-profile.chain.data()));
                    const auto def=spline::definition(
                        start,segment.spline,segment.splineHandles,segment.splineKind,segment.end);
                    if (def.points.size()<2 || def.points.size()>65)
                        throw std::invalid_argument("Invalid spline point count");
                    for (size_t k=0;k<def.points.size();++k) {
                        if (!finite(def.points[k])) throw std::invalid_argument("Invalid spline");
                        if (k && std::hypot(def.points[k].u-def.points[k-1].u,
                                            def.points[k].v-def.points[k-1].v)<=1e-9)
                            throw std::invalid_argument("Invalid spline knot");
                    }
                    if (def.kind==SplineKind::Fit ||
                        (def.kind==SplineKind::Control && !def.handles.empty())) {
                        if (def.handles.size()!=def.points.size()*2)
                            throw std::invalid_argument("Invalid spline handles");
                        for (const UV& handle:def.handles)
                            if (!finite(handle)) throw std::invalid_argument("Invalid spline handle");
                    } else {
                        if (!def.handles.empty())
                            throw std::invalid_argument("Unexpected spline handles");
                        if (def.kind==SplineKind::Control && def.points.size()>25)
                            throw std::invalid_argument("Too many Bezier control points");
                    }
                }
            }
        }
        try { OcctDisplay::outline(plane,profile); }
        catch (const std::invalid_argument&) { throw; }
        catch (const std::exception&) { throw std::invalid_argument("Invalid profile geometry"); }
    }
    std::vector<int> ids;
    for (const auto& constraint:constraints) {
        if (constraint.id<=0 || std::ranges::find(ids,constraint.id)!=ids.end())
            throw std::invalid_argument("Invalid constraint id");
        ids.push_back(constraint.id);
        auto ref=[&](PointRef p) {
            return p.contour>=0 && p.contour<int(profiles.size()) &&
                   p.vertex>=0 && size_t(p.vertex)<profiles[size_t(p.contour)].vertexCount();
        };
        if (!ref(constraint.a)) throw std::invalid_argument("Invalid constraint point");
        if (constraint.kind==ConstraintKind::Coincident) {
            if (!ref(constraint.b) ||
                (constraint.a.contour==constraint.b.contour && constraint.a.vertex==constraint.b.vertex))
                throw std::invalid_argument("Invalid coincidence");
            continue;
        }
        auto straight=[&](int contour,int edge) {
            if (contour<0 || contour>=int(profiles.size())) return false;
            const auto& p=profiles[size_t(contour)];
            return p.radius<=0 && edge>=0 && size_t(edge)<p.chain.size() &&
                   !p.chain[size_t(edge)].through && !p.chain[size_t(edge)].splineLike();
        };
        auto circle=[&](int contour) {
            return contour>=0 && contour<int(profiles.size()) && profiles[size_t(contour)].radius>0;
        };
        switch (constraint.kind) {
        case ConstraintKind::Midpoint:
            if (!straight(constraint.a.contour,constraint.edge) || !ref(constraint.b))
                throw std::invalid_argument("Midpoint requires line and point");
            break;
        case ConstraintKind::Coincident:
            break;
        case ConstraintKind::Horizontal:
        case ConstraintKind::Vertical:
            if (!straight(constraint.a.contour,constraint.edge))
                throw std::invalid_argument("Constraint requires a straight edge");
            break;
        case ConstraintKind::Length:
            if (!straight(constraint.a.contour,constraint.edge))
                throw std::invalid_argument("Constraint requires a straight edge");
            if (!std::isfinite(constraint.value) || !(constraint.value>Precision::Confusion()))
                throw std::invalid_argument("Invalid length constraint");
            break;
        case ConstraintKind::Parallel:
        case ConstraintKind::Perpendicular:
        case ConstraintKind::Symmetry:
        case ConstraintKind::EqualLength:
            if (!straight(constraint.a.contour,constraint.edge) ||
                !straight(constraint.b.contour,constraint.edgeB))
                throw std::invalid_argument("Constraint requires two straight edges");
            break;
        case ConstraintKind::Angle:
            if (!straight(constraint.a.contour,constraint.edge) ||
                !straight(constraint.b.contour,constraint.edgeB))
                throw std::invalid_argument("Angle requires two straight edges");
            if (!std::isfinite(constraint.value) || !(constraint.value>0 && constraint.value<180))
                throw std::invalid_argument("Invalid angle constraint");
            break;
        case ConstraintKind::Radius:
            if (!circle(constraint.a.contour))
                throw std::invalid_argument("Radius requires a circle");
            if (!std::isfinite(constraint.value) || !(constraint.value>Precision::Confusion()))
                throw std::invalid_argument("Invalid radius constraint");
            break;
        case ConstraintKind::Concentric:
            if (!circle(constraint.a.contour) || !circle(constraint.b.contour))
                throw std::invalid_argument("Concentric requires two circles");
            break;
        case ConstraintKind::Tangent:
            if (!((circle(constraint.a.contour) && circle(constraint.b.contour)) ||
                  (straight(constraint.a.contour,constraint.edge) && circle(constraint.b.contour))))
                throw std::invalid_argument("Tangent requires a line and a circle or two circles");
            break;
        }
    }
    const auto& sketchSupport=this->support;
    if (sketchSupport.bound()) {
        if (sketchSupport.datumBound()) {
            if (sketchSupport.datum>2 || sketchSupport.body!=0 || sketchSupport.face!=0)
                throw std::invalid_argument("Invalid datum support");
            const Plane base=Plane::base(sketchSupport.datum);
            auto samePoint=[](Point a,Point b) {
                return std::abs(a.x-b.x)<=1e-8 && std::abs(a.y-b.y)<=1e-8 && std::abs(a.z-b.z)<=1e-8;
            };
            if (!samePoint(plane.origin,base.origin) || !samePoint(plane.normal,base.normal) ||
                !samePoint(plane.right,base.right))
                throw std::invalid_argument("Datum support plane mismatch");
        } else {
            if (sketchSupport.datum!=-1 || sketchSupport.body<=0 || sketchSupport.face<=0)
                throw std::invalid_argument("Invalid face support");
            auto subtract=[](Point a,Point b){ return Point{a.x-b.x,a.y-b.y,a.z-b.z}; };
            auto length=[](Point a){ return std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z); };
            if (!valid(sketchSupport.origin) || !valid(sketchSupport.normal) || !valid(sketchSupport.anchor) ||
                std::abs(dot(sketchSupport.normal,sketchSupport.normal)-1.0)>1e-8)
                throw std::invalid_argument("Invalid support fingerprint");
            if (dot(plane.normal,sketchSupport.normal)<1.0-1e-8 ||
                length(subtract(plane.origin,sketchSupport.origin))>1e-6 ||
                std::abs(dot(subtract(sketchSupport.anchor,sketchSupport.origin),sketchSupport.normal))>1e-6)
                throw std::invalid_argument("Sketch plane does not match support face");
        }
    } else if (sketchSupport.datum!=-1 || sketchSupport.body!=0 || sketchSupport.face!=0) {
        throw std::invalid_argument("Invalid sketch support");
    }
}

UV Profile::from(size_t i) const {
    return chain.at(i).restart.value_or(i?chain[i-1].end:start);
}

void Profile::erase(size_t i) {
    const UV after=chain.at(i).end;
    if (closed()) {
        std::rotate(chain.begin(),chain.begin()+i+1,chain.end());
        chain.pop_back();
        start=after;
    } else {
        chain.erase(chain.begin()+i);
        if (!chain.empty() && !i) {
            start=chain.front().restart.value_or(after);
            chain.front().restart.reset();
        } else if (i<chain.size() && !chain[i].restart) chain[i].restart=after;
    }
}

void Profile::movePoint(size_t vertex,UV pos) {
    bool seam=closed() && !ellipse && !radius && (vertex==0 || vertex==chain.size());
    if (vertex==0 || seam) start=pos;
    if (seam) chain.back().end=pos;
    else if (vertex) chain.at(vertex-1).end=pos;
}

bool Profile::rectangleShape() const {
    if (chain.size()!=4 || !closed()) return false;
    for (auto& e:chain) if (e.through || e.splineLike() || e.restart) return false;
    auto same=[](double a,double b){return std::abs(a-b)<=Precision::Confusion();};
    return same(start.v,chain[0].end.v) && same(chain[0].end.u,chain[1].end.u) &&
           same(chain[1].end.v,chain[2].end.v) && same(chain[2].end.u,start.u);
}

double Profile::dimension(size_t i) const {
    if (ellipse) throw std::invalid_argument("Use ellipse axes");
    if (radius) return radius;
    auto a=from(i),b=chain.at(i).end;
    if (chain[i].splineLike()) return spline::length(spline::definition(
        a,chain[i].spline,chain[i].splineHandles,chain[i].splineKind,b));
    if (auto m=chain[i].through) {
        auto length=[](UV p,UV q){return std::hypot(p.u-q.u,p.v-q.v);};
        double cross=(b.u-a.u)*(m->v-a.v)-(b.v-a.v)*(m->u-a.u);
        if (!cross) throw std::invalid_argument("Collinear arc");
        return length(a,b)*length(a,*m)*length(*m,b)/(2*std::abs(cross));
    }
    return std::hypot(b.u-a.u,b.v-a.v);
}

void Profile::resizeElement(size_t i,double size) {
    if (!(size>Precision::Confusion()) || !std::isfinite(size)) throw std::invalid_argument("Invalid size");
    if (radius) { radius=size; return; }
    if (chain.at(i).splineLike()) throw std::invalid_argument("样条不支持尺寸调整，请拖动插值点或手柄");
    auto a=from(i),b=chain.at(i).end;
    double x=b.u-a.u,y=b.v-a.v,len=std::hypot(x,y);
    if (auto m=chain[i].through) {
        if (size<len/2) throw std::invalid_argument("Radius below half chord");
        double offset=(x*(m->v-a.v)-y*(m->u-a.u))/len;
        double h=std::sqrt((size-len/2)*(size+len/2));
        bool major=(m->u-a.u)*(m->u-b.u)+(m->v-a.v)*(m->v-b.v)>0;
        double sag=std::copysign(major ? size+h : (len*len/4)/(size+h),offset);
        chain[i].through=UV{(a.u+b.u)/2-y*sag/len,(a.v+b.v)/2+x*sag/len};
    } else if (rectangleShape()) {
        auto opposite=chain[1].end;
        if (i%2==0) opposite.u=start.u+std::copysign(size,opposite.u-start.u);
        else opposite.v=start.v+std::copysign(size,opposite.v-start.v);
        // Resizing keeps each side and its identity, including construction edges.
        const auto resized=rectangle(start,opposite);
        for (size_t edge=0;edge<chain.size();++edge) chain[edge].end=resized.chain[edge].end;
    } else movePoint(i+1,{a.u+x*size/len,a.v+y*size/len});
}

Solid Solid::form(const Plane& p,const Profile& profile,Form mode,double amount) {
    return form(p,std::vector<Profile>{profile},mode,amount);
}

Solid Solid::form(const Plane& p,const std::vector<Profile>& profiles,Form mode,double amount,
                  const std::vector<int>& selected) {
    if (!std::isfinite(amount) || std::abs(amount)<1e-7)
        throw std::invalid_argument("Zero or nonfinite extent");
    auto a=axes(p);
    auto analysis=regions::analyze(profiles);
    auto ids=selectedRegions(analysis,selected);
    if (mode==Form::Extrude) {
        auto history=std::make_shared<Evolution>(Evolution::Operation::Extrusion);
        auto result=checked(prism(a,profiles,selected,amount,0,*history));
        Evolution::attach(result,history);
        return result;
    }
    if (std::abs(amount)>360) throw std::invalid_argument("Angle exceeds one turn");
    if (ids.size()!=1) throw std::invalid_argument("Revolve supports one region");
    // Test the full curve bounds, including arc extrema, in sketch coordinates.
    Bnd_Box bounds;
    auto& outline=profiles.at(size_t(analysis.regions.at(size_t(ids.front())).outer));
    BRepBndLib::AddOptimal(wire(gp::XOY(),outline),bounds,false,false);
    int transverse=mode==Form::RevolveU ? 2:1;
    if (bounds.CornerMin().Coord(transverse)<-1e-7 && bounds.CornerMax().Coord(transverse)>1e-7)
        throw std::invalid_argument("Profile crosses rotation axis");
    auto group=faces(a,profiles,analysis,ids);
    gp_Ax1 axis(a.Location(),mode==Form::RevolveU?a.XDirection():a.YDirection());
    return checked(BRepPrimAPI_MakeRevol(group,axis,amount*std::numbers::pi/180.).Shape());
}

Solid Solid::formThrough(const Plane& p,const std::vector<Profile>& profiles,int direction,
                        const Solid& target,const std::vector<int>& selected) {
    if (target.isMesh()) throw std::invalid_argument("Through cut requires an exact target");
    if (direction!=1 && direction!=-1) throw std::invalid_argument("Direction must be +1 or -1");
    auto analysis=regions::analyze(profiles);
    selectedRegions(analysis,selected);
    auto a=axes(p);
    Bnd_Box box;
    BRepBndLib::AddOptimal(OcctDisplay::shape(target),box,false,false);
    auto lo=box.CornerMin(),hi=box.CornerMax();
    double tmin=std::numeric_limits<double>::infinity(),tmax=-std::numeric_limits<double>::infinity();
    for (int i=0;i<8;++i) {
        gp_Pnt corner((i&1)?hi.X():lo.X(),(i&2)?hi.Y():lo.Y(),(i&4)?hi.Z():lo.Z());
        double t=gp_Vec(a.Location(),corner).Dot(gp_Vec(a.Direction()));
        tmin=std::min(tmin,t); tmax=std::max(tmax,t);
    }
    if (!std::isfinite(tmin) || !std::isfinite(tmax)) throw std::runtime_error("Invalid target bounds");
    constexpr double tol=1e-7;
    if (direction>0 && tmax<=tol)
        throw std::invalid_argument("Through direction does not pass through the target; reverse it");
    if (direction<0 && tmin>=-tol)
        throw std::invalid_argument("Through direction does not pass through the target; reverse it");
    double margin=std::max(0.1,(tmax-tmin)*1e-3);
    const bool straddles=tmin<-tol && tmax>tol;
    double start{},signedLength{};
    if (straddles) {
        start=tmin-margin;
        signedLength=tmax-tmin+2*margin;
    } else if (direction>0) {
        start=-margin;
        signedLength=tmax+2*margin;
    } else {
        start=margin;
        signedLength=-(-tmin+2*margin);
    }
    auto history=std::make_shared<Evolution>(Evolution::Operation::Extrusion);
    auto result=checked(prism(a,profiles,selected,signedLength,start,*history));
    Evolution::attach(result,history);
    return result;
}
}
