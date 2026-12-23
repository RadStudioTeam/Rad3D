#include "edit_tools.hpp"
#include "../geometry/occt_display.hpp"
#include <rad3d/constraints.hpp>
#include <rad3d/regions.hpp>
#include <GC_MakeSegment2d.hxx>
#include <GC_MakeArcOfCircle2d.hxx>
#include <Geom2d_Circle.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <Geom2dAPI_InterCurveCurve.hxx>
#include <Geom2dAPI_ProjectPointOnCurve.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <stdexcept>

namespace rad3d::sketch_tools {
namespace {
constexpr double eps=1e-7, tau=2*std::numbers::pi;
void require(bool ok,const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
gp_Pnt2d xy(UV p) { return {p.u,p.v}; }
UV uv(gp_Pnt2d p) { return {p.X(),p.Y()}; }
UV uv(gp_Pnt p) { return {p.X(),p.Y()}; }
using Curve=occ::handle<Geom2d_Curve>;
Curve curve(const Profile& p,int i) {
    if (p.radius>0) {
        require(i==0,"圆的索引无效");
        return new Geom2d_Circle(gp_Ax2d(xy(p.start),gp_Dir2d(1,0)),p.radius);
    }
    const auto& s=p.chain.at(i);
    if (s.through) return GC_MakeArcOfCircle2d(xy(p.from(i)),xy(*s.through),xy(s.end)).Value();
    return GC_MakeSegment2d(xy(p.from(i)),xy(s.end)).Value();
}

void trim(Sketch& sketch,int ci,int edge,UV hit) {
    auto& p=sketch.profiles.at(ci);
    const auto c=curve(p,edge);
    const bool circle=p.radius>0, arc=circle || p.chain[edge].through.has_value();
    const double lo=c->FirstParameter(), hi=c->LastParameter();
    Geom2dAPI_ProjectPointOnCurve projection(xy(hit),c);
    require(projection.NbPoints()>0,"请点选要修剪的区间");
    const double t=projection.LowerDistanceParameter();
    std::vector<double> cuts;
    if (!circle) cuts={lo,hi};
    for (const auto& other:sketch.profiles) {
        const int n=other.radius>0 ? 1 : int(other.chain.size());
        for (int j=0;j<n;++j) {
            if (&other==&p && j==edge) continue;
            Geom2dAPI_InterCurveCurve inter(c,curve(other,j),eps);
            require(!inter.NbSegments(),"重叠区间无法唯一修剪");
            for (int k=1;k<=inter.NbPoints();++k) {
                const auto pt=inter.Point(k);
                Geom2dAPI_ProjectPointOnCurve q(pt,c);
                if (!q.NbPoints()) continue;
                double u=q.LowerDistanceParameter();
                if (pt.Distance(c->Value(lo))<eps) u=lo;
                if (circle || (u>lo+eps && u<hi-eps)) cuts.push_back(u);
            }
        }
    }
    std::sort(cuts.begin(),cuts.end());
    cuts.erase(std::unique(cuts.begin(),cuts.end(),[](double a,double b){return b-a<eps;}),cuts.end());
    require(cuts.size()>=((circle || p.closed())?2u:3u),"缺少有效交点，整段移除请使用删除");
    for (double cut:cuts) require(c->Value(t).Distance(c->Value(cut))>eps,"请点在两个交点之间");
    auto next=std::upper_bound(cuts.begin(),cuts.end(),t);
    double a=next==cuts.begin()?cuts.back()-tau:*std::prev(next);
    double b=next==cuts.end()?cuts.front()+tau:*next;
    auto piece=[&](double from,double to) {
        Segment s{uv(c->Value(to))};
        if (arc) s.through=uv(c->Value((from+to)/2));
        return s;
    };
    // Rebuild connected runs. Only untouched edges have a unique index mapping.
    std::vector<Profile> runs;
    std::vector<std::pair<int,int>> mapping(p.chain.size(),{-1,-1});
    auto append=[&](UV start,Segment s,int old=-1) {
        if (runs.empty() || xy(runs.back().chain.back().end).Distance(xy(start))>eps)
            runs.push_back(Profile{start});
        if (old>=0) mapping[old]={runs.size()==1?ci:int(sketch.profiles.size()+runs.size()-2),
                                  int(runs.back().chain.size())};
        s.restart.reset();
        runs.back().chain.push_back(s);
    };
    auto untouched=[&](int i){append(p.from(i),p.chain[i],i);};
    if (circle) append(uv(c->Value(b)),piece(b,a+tau));
    else if (p.closed()) {
        if (b<hi-eps) append(uv(c->Value(b)),piece(b,hi));
        for (int j=1;j<int(p.chain.size());++j) untouched((edge+j)%p.chain.size());
        if (a>lo+eps) append(p.from(edge),piece(lo,a));
    } else {
        for (int j=0;j<edge;++j) untouched(j);
        if (a>lo+eps) append(p.from(edge),piece(lo,a));
        if (b<hi-eps) append(uv(c->Value(b)),piece(b,hi));
        for (int j=edge+1;j<int(p.chain.size());++j) untouched(j);
    }
    using K=ConstraintKind;
    std::vector<Constraint> kept;
    for (auto k:sketch.constraints) {
        if (k.kind==K::Coincident)
            require(k.a.contour!=ci && k.b.contour!=ci,"请先解除该轮廓的重合约束");
        if (k.a.contour==ci && (k.kind==K::Radius ||
            ((k.kind==K::Horizontal || k.kind==K::Vertical) && k.edge==edge))) continue;
        auto remap=[&](PointRef& ref,int& index) {
            if (ref.contour!=ci) return;
            require(!circle && index!=edge,"请先解除被修剪元素的尺寸或关联约束");
            auto [contour,newEdge]=mapping.at(index);
            ref={contour,0};
            index=newEdge;
        };
        remap(k.a,k.edge);
        if (k.kind==K::Parallel || k.kind==K::Perpendicular || k.kind==K::EqualLength ||
            k.kind==K::Angle || k.kind==K::Concentric || k.kind==K::Tangent) remap(k.b,k.edgeB);
        kept.push_back(k);
    }
    sketch.constraints=std::move(kept);
    p=std::move(runs.at(0));
    for (size_t i=1;i<runs.size();++i) sketch.profiles.push_back(std::move(runs[i]));
}

Profile offset(const Profile& p,double distance) {
    require(std::abs(distance)>eps,"偏移距离不能为零");
    if (p.radius>0) return Profile::circle(p.start,p.radius+distance);
    require(std::none_of(p.chain.begin(),p.chain.end(),[](auto& s){return bool(s.restart);}),
            "请先连接断开的轮廓");
    if (p.chain.size()==1) {
        const auto& s=p.chain.front();
        if (!s.through) {
            gp_Vec2d v(xy(p.start),xy(s.end));
            v.Normalize();
            gp_Vec2d shift(-v.Y()*distance,v.X()*distance);
            return {uv(xy(p.start).Translated(shift)),{{uv(xy(s.end).Translated(shift))}}};
        }
        auto arc=curve(p,0);
        auto shifted=[&](double t) {
            gp_Pnt2d point; gp_Vec2d tangent;
            arc->D1(t,point,tangent);
            tangent.Normalize();
            return uv(point.Translated(gp_Vec2d(-tangent.Y()*distance,tangent.X()*distance)));
        };
        const auto first=arc->FirstParameter(),last=arc->LastParameter();
        auto start=shifted(first),end=shifted(last);
        require(gp_Vec2d(xy(start),xy(end)).Dot(gp_Vec2d(xy(p.start),xy(s.end)))>0,"偏移越过圆心");
        return {start,{{end,shifted((first+last)/2)}}};
    }
    if (p.closed()) require(regions::analyze({p}).ok(),"原轮廓自交或退化");
    auto wire=TopoDS::Wire(OcctDisplay::outline(Plane::base(0),p));
    BRepOffsetAPI_MakeOffset make(wire,GeomAbs_Intersection,!p.closed());
    make.Perform(distance);
    require(make.IsDone(),"偏移失败，请减小距离");
    TopExp_Explorer it(make.Shape(),TopAbs_WIRE);
    require(it.More(),"偏移后轮廓消失");
    Profile result;
    for (BRepTools_WireExplorer e(TopoDS::Wire(it.Current()));e.More();e.Next()) {
        BRepAdaptor_Curve line(e.Current());
        double a=line.FirstParameter(),b=line.LastParameter();
        if (e.Current().Orientation()==TopAbs_REVERSED) std::swap(a,b);
        if (result.chain.empty()) result.start=uv(line.Value(a));
        Segment s{uv(line.Value(b))};
        if (line.GetType()==GeomAbs_Circle) s.through=uv(line.Value((a+b)/2));
        else require(line.GetType()==GeomAbs_Line,"偏移产生不支持的曲线");
        result.chain.push_back(s);
    }
    it.Next();
    require(!it.More() && !result.chain.empty() && p.closed()==result.closed(),"偏移导致分裂或退化");
    if (p.closed()) require(regions::analyze({p,result}).ok(),"偏移轮廓交叉或退化");
    return result;
}
}

void apply(Sketch& sketch,const Request& req) {
    const bool rotate=req.action=="rotate";
    const bool single=req.action=="offsetEdge";
    require(rotate || single || req.action=="trim" || req.action=="mirror" || req.action=="offset" ||
            req.action=="linearPattern" || req.action=="circularPattern","未知草图工具");
    require(std::isfinite(req.point.u) && std::isfinite(req.point.v) && std::isfinite(req.value),"参数无效");
    require(!req.contours.empty(),"请选择轮廓");
    std::set<int> indices(req.contours.begin(),req.contours.end());
    require(*indices.begin()>=0 && *indices.rbegin()<int(sketch.profiles.size()),"轮廓选择已失效");
    if (req.action=="trim") {
        require(indices.size()==1,"请选择单个待修剪元素");
        trim(sketch,*indices.begin(),req.edge,req.point);
    } else {
        bool linear=req.action=="linearPattern", circular=req.action=="circularPattern";
        int count=linear || circular ? req.count : 2;
        require(rotate || (count>=2 && count<=100 && sketch.profiles.size()+indices.size()*(count-1)<=1000),"阵列数量超限");
        require(!single || indices.size()==1,"单边偏移只接受一个草图元素");
        require(!req.total || linear || circular,"仅阵列支持总量");
        // An open span includes both endpoints. A full turn must not
        // duplicate the source at the final station.
        const bool full=circular && req.total && std::abs(std::abs(req.value)-360.0)<1e-9;
        const int intervals=req.total ? (full ? count : count-1) : 1;
        const UV step{req.point.u/intervals,req.point.v/intervals};
        if (linear) require(std::hypot(step.u,step.v)>eps,"阵列间距不能为零");
        if (circular && req.total) require(std::abs(req.value)<=360,"总角度不能超过 360°");
        const double degrees=std::remainder(req.value/intervals,360.0);
        const double a=degrees*std::numbers::pi/180;
        if (rotate) {
            require(std::abs(a)>1e-9,"请输入非整圈的旋转角度");
            using K=ConstraintKind;
            for (auto& k:sketch.constraints) {
                if (!indices.contains(k.a.contour) || (k.kind!=K::Vertical && k.kind!=K::Horizontal)) continue;
                require(std::abs(std::remainder(degrees,90.0))<1e-9,"请先解除水平或竖直约束，或旋转 90° 的整数倍");
                if (std::abs(std::abs(degrees)-90.0)<1e-9)
                    k.kind=k.kind==K::Vertical ? K::Horizontal : K::Vertical;
            }
        }
        bool moved=false;
        for (int i=1;i<count;++i) {
            if (circular) require(std::abs(std::remainder(i*a,tau))>1e-9,"阵列位置重复");
            auto transform=[&](UV q)->UV {
                if (linear) return {q.u+i*step.u,q.v+i*step.v};
                const double angle=(rotate || circular) ? i*a : 2*a;
                const double x=q.u-req.point.u, y=(q.v-req.point.v)*((rotate || circular)?1:-1);
                return {req.point.u+x*std::cos(angle)-y*std::sin(angle),
                        req.point.v+x*std::sin(angle)+y*std::cos(angle)};
            };
            for (int index:indices) {
                auto copy=sketch.profiles[index];
                if (single) {
                    if (copy.radius>0) require(req.edge==0,"圆的边编号无效");
                    else {
                        require(req.edge>=0 && req.edge<int(copy.chain.size()),"偏移边选择已失效");
                        auto segment=copy.chain[req.edge];
                        segment.restart.reset();
                        copy=Profile{copy.from(req.edge),{segment}};
                    }
                }
                if (single || req.action=="offset") copy=offset(copy,req.value);
                else {
                    auto start=transform(copy.start);
                    const bool shifted=xy(start).Distance(xy(copy.start))>eps;
                    if (!rotate && copy.radius>0) require(shifted,"副本与原圆重合");
                    moved=moved || shifted || !copy.chain.empty();
                    copy.start=start;
                    for (auto& s:copy.chain) {
                        s.end=transform(s.end);
                        if (s.through) s.through=transform(*s.through);
                        if (s.restart) s.restart=transform(*s.restart);
                    }
                }
                if (rotate) sketch.profiles[index]=std::move(copy);
                else sketch.profiles.push_back(std::move(copy));
            }
        }
        require(!rotate || moved,"旋转后轮廓未变化");
    }
    sketch.validate();
    require(constraints::check(sketch).ok(),"编辑与已有约束冲突");
}
}
