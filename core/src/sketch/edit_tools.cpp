// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "edit_tools.hpp"
#include "../geometry/occt_display.hpp"
#include <rad3d/constraints.hpp>
#include <rad3d/regions.hpp>
#include <GC_MakeSegment2d.hxx>
#include <GC_MakeArcOfCircle2d.hxx>
#include <Bnd_Box2d.hxx>
#include <BndLib_Add2dCurve.hxx>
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
#include <map>
#include <limits>
#include <stdexcept>

namespace rad3d::sketch_tools {
namespace {
constexpr double eps=1e-7, kCloseOffsetEps=1e-6, tau=2*std::numbers::pi;
void require(bool ok,const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
gp_Pnt2d xy(UV p) { return {p.u,p.v}; }
UV uv(gp_Pnt2d p) { return {p.X(),p.Y()}; }
UV uv(gp_Pnt p) { return {p.X(),p.Y()}; }
using Curve=occ::handle<Geom2d_Curve>;
Curve curve(const Profile& p,int i) {
    require(!p.ellipse,"椭圆暂不支持该曲线编辑，请使用删除或重绘");
    require(!p.standalonePoint,"独立点不支持曲线编辑");
    if (p.radius>0) {
        require(i==0,"圆的索引无效");
        return new Geom2d_Circle(gp_Ax2d(xy(p.start),gp_Dir2d(1,0)),p.radius);
    }
    const auto& s=p.chain.at(i);
    if (s.through) return GC_MakeArcOfCircle2d(xy(p.from(i)),xy(*s.through),xy(s.end)).Value();
    return GC_MakeSegment2d(xy(p.from(i)),xy(s.end)).Value();
}

using Hits=std::map<int,std::vector<UV>>;

// Find every crossed interval against the same original geometry. A repeated
// pass through an interval still removes it just once.
std::vector<std::pair<double,double>> keepIntervals(const Sketch& source,int ci,int edge,
                                                     const std::vector<UV>& hits,bool stroke) {
    const auto& p=source.profiles.at(ci);
    const auto c=curve(p,edge);
    const bool circle=p.radius>0;
    const double lo=c->FirstParameter(),hi=c->LastParameter();
    std::vector<double> cuts;
    if (!circle) cuts={lo,hi};
    for (const auto& other:source.profiles) {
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
    if (stroke && circle && cuts.size()<2) return {};
    require(cuts.size()>=((circle || p.closed() || stroke)?2u:3u),"缺少有效交点，整段移除请使用删除");
    std::set<int> removed;
    for (auto hit:hits) {
        Geom2dAPI_ProjectPointOnCurve projection(xy(hit),c);
        require(projection.NbPoints()>0,"请点选要修剪的区间");
        const double t=projection.LowerDistanceParameter();
        for (double cut:cuts) require(c->Value(t).Distance(c->Value(cut))>eps,"请避开交点修剪");
        int index=int(std::upper_bound(cuts.begin(),cuts.end(),t)-cuts.begin())-1;
        if (index<0 && circle) index=int(cuts.size())-1;
        removed.insert(index);
    }
    if (circle) cuts.push_back(cuts.front()+tau);
    std::vector<std::pair<double,double>> keep;
    for (int i=0;i+1<int(cuts.size());++i) {
        if (removed.contains(i)) continue;
        if (!keep.empty() && keep.back().second==cuts[i]) keep.back().second=cuts[i+1];
        else keep.emplace_back(cuts[i],cuts[i+1]);
    }
    if (circle && keep.size()>1 && keep.front().first==cuts.front() && keep.back().second==cuts.back()) {
        keep.front().first=keep.back().first-tau;
        keep.pop_back();
    }
    return keep;
}

bool trim(Sketch& sketch,const Sketch& source,int ci,const Hits& hits,bool stroke) {
    const auto& p=source.profiles.at(ci);
    const bool circle=p.radius>0;
    require(!p.ellipse,"椭圆暂不支持修剪，请使用删除或重绘");
    require(!p.standalonePoint,"独立点请直接使用删除");
    require(std::none_of(p.chain.begin(),p.chain.end(),[](const Segment& s){return s.splineLike();}),
            "样条暂不支持修剪，请编辑控制点、删除或重绘");
    struct Piece { UV start; Segment segment; int old; };
    std::vector<Piece> pieces;
    const int n=circle ? 1 : int(p.chain.size());
    require(!hits.empty() && hits.begin()->first>=0 && hits.rbegin()->first<n,"无效的修剪目标");
    for (int edge=0;edge<n;++edge) {
        if (!hits.contains(edge)) { pieces.push_back({p.from(edge),p.chain[edge],edge}); continue; }
        auto c=curve(p,edge);
        for (auto [from,to]:keepIntervals(source,ci,edge,hits.at(edge),stroke)) {
            Segment part{uv(c->Value(to))};
            if (circle || p.chain[edge].through) part.through=uv(c->Value((from+to)/2));
            pieces.push_back({uv(c->Value(from)),part,-1});
        }
    }
    if (p.closed() && !pieces.empty()) {
        for (size_t i=0;i<pieces.size();++i) {
            if (xy(pieces[i].start).Distance(xy(pieces[(i+pieces.size()-1)%pieces.size()].segment.end))>eps) {
                std::rotate(pieces.begin(),pieces.begin()+i,pieces.end());
                break;
            }
        }
    }
    std::vector<Profile> runs;
    std::vector<std::pair<int,int>> mapping(p.chain.size(),{-1,-1});
    for (auto& piece:pieces) {
        if (runs.empty() || xy(runs.back().chain.back().end).Distance(xy(piece.start))>eps)
            runs.push_back(Profile{piece.start});
        if (piece.old>=0) mapping[piece.old]={runs.size()==1?ci:int(sketch.profiles.size()+runs.size()-2),
                                              int(runs.back().chain.size())};
        piece.segment.restart.reset();
        runs.back().chain.push_back(piece.segment);
    }
    for (const auto& pattern:sketch.patterns) {
        if (std::find(pattern.sources.begin(),pattern.sources.end(),ci)!=pattern.sources.end())
            require(runs.size()==1,"分割阵列原件前请先解除关联");
    }
    using K=ConstraintKind;
    std::vector<Constraint> kept;
    for (auto k:sketch.constraints) {
        if (k.kind==K::Coincident)
            require(k.a.contour!=ci && k.b.contour!=ci,"请先解除该轮廓的重合约束");
        if (k.a.contour==ci && (k.kind==K::Radius ||
            ((k.kind==K::Horizontal || k.kind==K::Vertical) && hits.contains(k.edge)))) continue;
        auto remap=[&](PointRef& ref,int& index) {
            if (ref.contour!=ci) return;
            require(!circle && !hits.contains(index),"请先解除被修剪元素的尺寸或关联约束");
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
    if (runs.empty()) return false;
    if (runs.size()==1) runs.front().elementId=p.elementId;
    else for (auto& run:runs) for (auto& edge:run.chain) edge.elementId=0;
    sketch.profiles[ci]=std::move(runs.front());
    for (size_t i=1;i<runs.size();++i) sketch.profiles.push_back(std::move(runs[i]));
    return true;
}

void trimStroke(Sketch& s,const std::vector<UV>& path) {
    require(path.size()>=2 && path.size()<=2048,"修剪笔迹长度无效");
    std::map<int,Hits> hits;
    std::vector<std::pair<Curve,Bnd_Box2d>> strokes;
    for (size_t i=1;i<path.size();++i) {
        if (xy(path[i-1]).Distance(xy(path[i]))<=eps) continue;
        Bnd_Box2d box;
        box.Add(xy(path[i-1])); box.Add(xy(path[i]));
        box.Enlarge(eps);
        strokes.emplace_back(GC_MakeSegment2d(xy(path[i-1]),xy(path[i])).Value(),box);
    }
    int crossings=0;
    for (int ci=0;ci<int(s.profiles.size());++ci) {
        const auto& p=s.profiles[ci];
        for (int e=0;e<(p.radius>0 ? 1 : int(p.chain.size()));++e) {
            const auto c=curve(p,e);
            Bnd_Box2d bounds;
            BndLib_Add2dCurve::Add(c,eps,bounds);
            for (auto& [stroke,box]:strokes) {
                if (bounds.IsOut(box)) continue;
                Geom2dAPI_InterCurveCurve inter(c,stroke,eps);
                require(!inter.NbSegments(),"请横跨待修剪区间，避免沿线重叠");
                for (int k=1;k<=inter.NbPoints();++k) {
                    require(++crossings<=4096,"一次划过的区间过多");
                    hits[ci][e].push_back(uv(inter.Point(k)));
                }
            }
        }
    }
    require(!hits.empty(),"请划过要修剪的区间");
    const Sketch source=s;
    std::vector<int> erased;
    for (auto& [ci,edges]:hits) if (!trim(s,source,ci,edges,true)) erased.push_back(ci);
    for (auto it=erased.rbegin();it!=erased.rend();++it) {
        const int ci=*it;
        for (auto& p:s.patterns) require(ci>=p.first+int(p.sources.size())*(p.count*p.count2-1),
                                         "移除轮廓会改变阵列引用，请先解除关联");
        s.profiles.erase(s.profiles.begin()+ci);
        for (auto& k:s.constraints) {
            if (k.a.contour>ci) --k.a.contour;
            if (k.b.contour>ci) --k.b.contour;
        }
    }
}


Profile offset(const Profile& p,double distance) {
    require(!p.ellipse,"椭圆暂不支持偏移");
    require(std::abs(distance)>eps,"偏移距离不能为零");
    require(std::none_of(p.chain.begin(),p.chain.end(),[](const Segment& s){return s.splineLike();}),
            "样条暂不支持偏移");
    if (p.radius>0) {
        require(p.radius+distance>kCloseOffsetEps,"圆偏移后半径必须大于零");
        return Profile::circle(p.start,p.radius+distance);
    }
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
int instanceSize(const SketchPattern& p) {
    require(p.count>=2 && p.count<=100 && p.count2>=1 && p.count2<=100 &&
            (!p.circular || p.count2==1) && !p.sources.empty() && p.sources.size()<=1000,"阵列数量无效");
    const int n=int(p.sources.size())*(p.count*p.count2-1);
    require(n<=1000,"阵列数量超限");
    return n;
}

template<class Transform> Profile transformed(Profile copy,Transform transform) {
    if (copy.ellipse) {
        auto& e=*copy.ellipse;
        auto x=transform({copy.start.u+std::cos(e.angle),copy.start.v+std::sin(e.angle)});
        auto center=transform(copy.start);
        e.angle=std::atan2(x.v-center.v,x.u-center.u);
    }
    copy.start=transform(copy.start);
    for (auto& s:copy.chain) {
        s.end=transform(s.end);
        if (s.through) s.through=transform(*s.through);
        if (s.restart) s.restart=transform(*s.restart);
        for (auto& p:s.spline) p=transform(p);
        for (auto& h:s.splineHandles) h=transform(h);
    }
    return copy;
}

bool sameProfile(const Profile& a,const Profile& b);

void assignCopyIds(Profile& copy,const Profile* previous=nullptr) {
    copy.elementId=previous ? previous->elementId : 0;
    for (size_t i=0;i<copy.chain.size();++i)
        copy.chain[i].elementId=previous && previous->chain.size()==copy.chain.size()
            ? previous->chain[i].elementId : 0;
}

std::vector<Profile> instances(const Sketch& sketch,const SketchPattern& p,int replacingCount=-1) {
    const int size=instanceSize(p);
    const int replacing=replacingCount<0?size:replacingCount;
    require(p.first>=0 && p.first<=int(sketch.profiles.size()) && p.first+size<=1000,"阵列范围无效");
    std::set<int> unique;
    for (int source:p.sources)
        require(source>=0 && source<p.first && unique.insert(source).second,"阵列原件无效");
    require(std::isfinite(p.angle) && std::isfinite(p.point.u) && std::isfinite(p.point.v) &&
            std::isfinite(p.second.u) && std::isfinite(p.second.v),"阵列参数无效");
    auto step=[](UV delta,int count,bool total) {
        const int divisor=total && count>1 ? count-1 : 1;
        return UV{delta.u/divisor,delta.v/divisor};
    };
    UV a=step(p.point,p.count,p.total), b=step(p.second,p.count2,p.total2);
    if (!p.circular) {
        require(std::hypot(a.u,a.v)>eps,"阵列间距不能为零");
        if (p.count2>1) require(std::hypot(b.u,b.v)>eps &&
            std::abs(a.u*b.v-a.v*b.u)>eps*std::hypot(a.u,a.v)*std::hypot(b.u,b.v),"两方向不可平行或为零");
    }
    if (p.circular && p.total) require(std::abs(p.angle)<=360,"总角度不能超过 360°");
    const bool full=std::abs(std::abs(p.angle)-360)<1e-9;
    const double angle=std::remainder(p.angle/(p.total ? (full?p.count:p.count-1) : 1),360.0)*std::numbers::pi/180;
    std::vector<Profile> result;
    result.reserve(size);
    for (int row=0;row<p.count2;++row) for (int col=0;col<p.count;++col) {
        if (row==0 && col==0) continue;
        const double t=angle*col;
        if (p.circular) require(std::abs(std::remainder(t,tau))>1e-9,"阵列位置重复");
        auto transform=[&](UV q)->UV {
            if (!p.circular) return {q.u+col*a.u+row*b.u,q.v+col*a.v+row*b.v};
            const double x=q.u-p.point.u,y=q.v-p.point.v;
            return {p.point.u+x*std::cos(t)-y*std::sin(t),p.point.v+x*std::sin(t)+y*std::cos(t)};
        };
        for (int source:p.sources) {
            const auto& item=sketch.profiles[source];
            auto copy=transformed(item,transform);
            bool overlap=false;
            for (size_t i=0;i<sketch.profiles.size()&&!overlap;++i) {
                const int index=static_cast<int>(i);
                if (index>=p.first && index<p.first+replacing) continue;
                if (sameProfile(copy,sketch.profiles[i])) overlap=true;
            }
            for (const auto& prior:result) {
                if (overlap) break;
                if (sameProfile(copy,prior)) overlap=true;
            }
            require(!overlap,"阵列副本与已有轮廓重合");
            const int slot=int(result.size());
            assignCopyIds(copy,slot<replacing ? &sketch.profiles.at(p.first+slot) : nullptr);
            result.push_back(std::move(copy));
        }
    }
    return result;
}

bool sameProfile(const Profile& a,const Profile& b) {
    auto same=[](UV x,UV y){return xy(x).Distance(xy(y))<=1e-8;};
    auto optional=[&](const auto& x,const auto& y){return (!x && !y) || (x && y && same(*x,*y));};
    if (a.ellipse.has_value()!=b.ellipse.has_value() || a.standalonePoint!=b.standalonePoint) return false;
    if (a.ellipse && (std::abs(a.ellipse->x-b.ellipse->x)>1e-8 || std::abs(a.ellipse->y-b.ellipse->y)>1e-8 ||
        std::abs(std::sin(a.ellipse->angle-b.ellipse->angle))>1e-8)) return false;
    if (std::abs(a.radius-b.radius)>1e-8 || !same(a.start,b.start) || a.chain.size()!=b.chain.size()) return false;
    for (size_t i=0;i<a.chain.size();++i) {
        auto& x=a.chain[i]; auto& y=b.chain[i];
        if (x.splineKind!=y.splineKind || !same(x.end,y.end) || !optional(x.through,y.through) ||
            !optional(x.restart,y.restart) ||
            x.spline.size()!=y.spline.size()) return false;
        for (size_t j=0;j<x.spline.size();++j) if (!same(x.spline[j],y.spline[j])) return false;
        if (x.splineHandles.size()!=y.splineHandles.size()) return false;
        for (size_t j=0;j<x.splineHandles.size();++j) if (!same(x.splineHandles[j],y.splineHandles[j])) return false;
    }
    return true;
}

void pattern(Sketch& s,const Request& r,const std::set<int>& indices) {
    SketchPattern p;
    p.circular=r.action=="circularPattern"; p.count=r.count; p.count2=r.count2;
    p.total=r.total; p.total2=r.total2; p.angle=r.value; p.point=r.point; p.second=r.second;
    p.sources.assign(indices.begin(),indices.end());
    p.first=int(s.profiles.size()); p.id=1;
    int old=0;
    for (const auto& item:s.patterns) {
        require(item.id<1000000000,"阵列编号超限");
        p.id=std::max(p.id,item.id+1);
        for (int src:indices) require(src<item.first || src>=item.first+instanceSize(item),"请选阵列原件，或先解除关联");
    }
    if (r.patternId) {
        auto it=std::find_if(s.patterns.begin(),s.patterns.end(),[&](auto& v){return v.id==r.patternId;});
        require(it!=s.patterns.end() && it->sources==p.sources && it->circular==p.circular,"阵列选择已失效");
        p.id=it->id; p.first=it->first; old=instanceSize(*it);
    }
    const int delta=instanceSize(p)-old;
    require(int(s.profiles.size())+delta<=1000,"阵列数量超限");
    auto items=instances(s,p,old);
    const int end=p.first+old;
    if (old) {
        auto shift=[&](int& i){ if (i>=end) i+=delta; };
        for (auto& c:s.constraints) {shift(c.a.contour); shift(c.b.contour);}
        for (auto& other:s.patterns) {
            if (other.id==p.id) { other=p; continue; }
            shift(other.first);
            for (int& src:other.sources) shift(src);
        }
        s.profiles.erase(s.profiles.begin()+p.first,s.profiles.begin()+end);
    } else if (r.linked) s.patterns.push_back(p);
    s.profiles.insert(s.profiles.begin()+p.first,std::make_move_iterator(items.begin()),std::make_move_iterator(items.end()));
}
}

bool sameProfileGeometry(const Profile& a,const Profile& b) {
    return sameProfile(a,b);
}

void unlink(Sketch& s,int id) {
    require(std::erase_if(s.patterns,[&](auto& p){return p.id==id;})==1,"阵列不存在");
}

// On file load compare against the stored materialization. On ordinary edits
// reject writes to instances and regenerate them from the edited source.
void syncPatterns(Sketch& s,const Sketch* previous) {
    if (previous) s.patterns=previous->patterns;
    if (s.patterns.empty()) return;
    std::set<int> ids,generated;
    for (auto& p:s.patterns) {
        require(p.id>0 && ids.insert(p.id).second,"重复的阵列编号");
        const int n=instanceSize(p);
        require(p.first>=0 && p.first<=int(s.profiles.size())-n,"请先解除阵列关联再删除轮廓");
        for (int i=0;i<n;++i) require(generated.insert(p.first+i).second,"阵列实例范围重叠");
    }
    for (auto& c:s.constraints)
        require(!generated.contains(c.a.contour) && !generated.contains(c.b.contour),"请对阵列原件添加约束");
    for (auto& p:s.patterns) {
        for (int i:p.sources) require(!generated.contains(i),"阵列不能嵌套");
        auto items=instances(s,p);
        for (int i=0;i<int(items.size());++i) {
            auto& current=s.profiles[p.first+i];
            require(sameProfile(current,previous ? previous->profiles.at(p.first+i) : items[i]),
                    previous ? "请编辑阵列原件或先解除关联" : "阵列实例与参数不一致");
            if (previous) current=std::move(items[i]);
        }
    }
}

void applyImpl(Sketch& sketch,const Request& req) {
    const bool rotate=req.action=="rotate";
    const bool single=req.action=="offsetEdge";
    require(rotate || single || req.action=="trim" || req.action=="mirror" || req.action=="offset" ||
            req.action=="linearPattern" || req.action=="circularPattern","未知草图工具");
    require(std::isfinite(req.point.u) && std::isfinite(req.point.v) && std::isfinite(req.value),"参数无效");
    if (req.action=="trim" && !req.path.empty()) {
        trimStroke(sketch,req.path);
        sketch.validate();
        require(constraints::check(sketch).ok(),"修剪与约束冲突");
        return;
    }
    require(!req.contours.empty(),"请选择轮廓");
    std::set<int> indices(req.contours.begin(),req.contours.end());
    require(*indices.begin()>=0 && *indices.rbegin()<int(sketch.profiles.size()),"轮廓选择已失效");
    if (req.action=="linearPattern" || req.action=="circularPattern") {
        pattern(sketch,req,indices);
    } else if (req.action=="trim") {
        require(indices.size()==1,"请选择单个待修剪元素");
        require(trim(sketch,sketch,*indices.begin(),{{req.edge,{req.point}}},false),"不能删除所有区间");
    } else {
        require(rotate || sketch.profiles.size()+indices.size()<=1000,"轮廓数量超限");
        require(!single || indices.size()==1,"单边偏移只接受一个草图元素");
        const double degrees=std::remainder(req.value,360.0);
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
        std::vector<Profile> mirroredCopies;
        auto transform=[&](UV q)->UV {
            const double angle=rotate ? a : 2*a;
            const double x=q.u-req.point.u, y=(q.v-req.point.v)*(rotate?1:-1);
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
            if (single || req.action=="offset") {
                copy=offset(copy,req.value);
                assignCopyIds(copy);
                sketch.profiles.push_back(std::move(copy));
            } else if (rotate) {
                auto transformedCopy=transformed(std::move(copy),transform);
                moved=moved || !sameProfile(transformedCopy,sketch.profiles[index]);
                sketch.profiles[index]=std::move(transformedCopy);
            } else {
                auto mirrored=transformed(std::move(copy),transform);
                // sameProfile is vertex-order sensitive (reflection reverses winding
                // and shifts the start vertex), so also reject boundary coincidence
                // or crossing with existing contours via shared region analysis.
                auto coincides=[&](const Profile& a,const Profile& b) {
                    if (sameProfile(a,b)) return true;
                    if (a.construction || b.construction || a.standalonePoint || b.standalonePoint ||
                        !a.closed() || !b.closed()) return false;
                    return !regions::analyze({a,b}).ok();
                };
                for (const auto& existing:sketch.profiles)
                    require(!coincides(mirrored,existing),"镜像副本与原轮廓重合");
                for (const auto& added:mirroredCopies)
                    require(!coincides(mirrored,added),"镜像副本相互重合");
                for (const auto& issue:regions::analyze({mirrored}).issues)
                    require(issue.kind!=regions::IssueKind::SelfIntersection,"镜像结果自相交，已取消镜像");
                assignCopyIds(mirrored);
                mirroredCopies.push_back(std::move(mirrored));
            }
        }
        for (auto& item:mirroredCopies) sketch.profiles.push_back(std::move(item));
        require(!rotate || moved,"旋转后轮廓未变化");
    }
    sketch.validate();
    require(constraints::check(sketch).ok(),"编辑与已有约束冲突");
}

void apply(Sketch& sketch,const Request& req) {
    // Stage every multi-step edit on a private copy so any mid-operation
    // rejection (pattern split, constraint conflict, invalid trim, ...) leaves
    // the caller's sketch 100% untouched.
    Sketch staged=sketch;
    applyImpl(staged,req);
    sketch=std::move(staged);
}

void extendLine(Sketch& sketch,int contour,int edge,bool extendEnd) {
    require(contour>=0 && contour<int(sketch.profiles.size()),"延伸目标轮廓不存在");
    const Profile& source=sketch.profiles[static_cast<size_t>(contour)];
    require(source.radius<=0 && !source.ellipse && !source.standalonePoint,"仅直线段支持延伸");
    require(edge>=0 && edge<int(source.chain.size()),"延伸边编号无效");
    const Segment& seg=source.chain[static_cast<size_t>(edge)];
    require(!seg.through && !seg.splineLike(),"圆弧或样条暂不支持延伸，请使用直线段");
    const UV a=source.from(static_cast<size_t>(edge)), b=seg.end;
    gp_Vec2d dir(xy(a),xy(b));
    require(dir.Magnitude()>1e-7,"退化直线段无法延伸");
    const double length=dir.Magnitude();
    dir.Normalize();
    if (!extendEnd) dir.Reverse();
    constexpr double kMaxReach=10000.0;
    const Curve ray=GC_MakeSegment2d(xy(a),gp_Pnt2d(xy(a).X()+dir.X()*(length+kMaxReach),
                                                   xy(a).Y()+dir.Y()*(length+kMaxReach))).Value();
    double bestT=-1.0;
    for (const auto& other:sketch.profiles) {
        if (other.standalonePoint || other.ellipse || other.radius>0) continue;
        for (size_t j=0;j<other.chain.size();++j) {
            const auto& target=other.chain[j];
            if (target.through || target.splineLike()) continue;
            // Never treat the segment itself as its own target.
            if (&other==&source && static_cast<int>(j)==edge) continue;
            const Curve tc=curve(other,static_cast<int>(j));
            Geom2dAPI_InterCurveCurve inter(ray,tc,1e-7);
            require(!inter.NbSegments(),"延伸方向存在共线重叠目标边，无法唯一确定交点");
            for (int k=1;k<=inter.NbPoints();++k) {
                const gp_Pnt2d hit=inter.Point(k);
                Geom2dAPI_ProjectPointOnCurve proj(hit,ray);
                if (!proj.NbPoints()) continue;
                const double t=proj.LowerDistanceParameter();
                const bool ahead=extendEnd ? (t>length+1e-6) : (t>1e-6 && t<length+kMaxReach);
                if (ahead && (bestT<0 || t<bestT)) bestT=t;
            }
        }
    }
    require(bestT>0,"延伸方向 10000 mm 内未找到相交直线目标");
    const UV next{xy(a).X()+dir.X()*bestT, xy(a).Y()+dir.Y()*bestT};
    Sketch staged=sketch;
    Profile& dst=staged.profiles[static_cast<size_t>(contour)];
    if (extendEnd) dst.chain[static_cast<size_t>(edge)].end=next;
    else dst.setVertex(dst.vertexFromPoint(static_cast<size_t>(edge),false),next);
    staged.validate();
    const auto checked=constraints::check(staged);
    require(checked.ok(),"延伸结果与已有约束冲突，已取消延伸");
    sketch=std::move(staged);
}
}
