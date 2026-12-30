// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "transaction.hpp"
#include <rad3d/constraints.hpp>
#include <rad3d/regions.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace rad3d::tx {
namespace {
double dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Point shift(Point p,Point axis,double offset) {
    return {p.x+axis.x*offset,p.y+axis.y*offset,p.z+axis.z*offset};
}
bool near(Point p,Point q) {
    return std::hypot(p.x-q.x,p.y-q.y,p.z-q.z)<=1e-5;
}
Error drill(Candidate& c,int selection,Fault fault,Meter& meter) {
    auto& d=c.work;
    const int body=c.offer.owner;
    const auto& input=d.get(body).solid;
    auto startCount=d.sketches().size(),bodyCount=d.bodies().size();
    const auto fail=[](std::string_view slot,size_t step=1) {
        return Error{Code::Geometry,slot,step,Phase::Preview};
    };
    // A plain constant-thickness plate. Reject a dependent support rather
    // than silently rewriting another sketch during support refresh.
    for (const auto& s:d.sketches())
        if (s.support.faceBound() && s.support.body==body) return {Code::Denied,"dependent",0,Phase::Preview};
    auto source=input.facePlane(selection);
    auto n=source.normal,r=source.right;
    Point up{n.y*r.z-n.z*r.y,n.z*r.x-n.x*r.z,n.x*r.y-n.y*r.x};
    const auto& args=std::get<Circle>(c.plan.steps.front().args);
    auto center=shift(shift(source.origin,r,args.u),up,args.v);
    double depth=0;
    int opposite=0;
    for (const auto& f:input.planarFaceFingerprints()) {
        if (dot(f.normal,n)<-1+1e-6) {
            ++opposite;
            depth=dot(n,source.origin)-dot(n,f.planeOrigin);
        }
    }
    if (opposite!=1 || !(depth>0)) return fail("support",0);
    auto exit=shift(center,n,-depth);
    auto initial=input.metrics();
    if (initial.solid_count!=1) return fail("target",0);
    Sketch s;
    s.name=L"Hole";
    s.plane=source;
    s.support.datum=-1;
    s.support.body=body;
    s.support.face=selection;
    s.profiles={Profile::circle({args.u,args.v},args.diameter/2)};
    std::string reason;
    if (!d.bindSketchSupport(s,reason)) return fail("support",0);
    c.sketch=d.putSketch(s,true);
    if (auto error=meter.check(c,0)) return error;
    if (fault==Fault::Prefix) return fail("prefix",0);
    SketchFeatureRequest request;
    request.name=L"Through";
    request.sketch=d.sketch(c.sketch);
    request.operation=FeatureOp::ThroughCut;
    request.targetBodyId=body;
    request.regions={0};
    try {
        if (auto error=meter.check(c,1)) return error;
        if (fault==Fault::DuringCut) throw std::runtime_error("cut");
        c.body=d.applySketchFeature(request);
    } catch (const std::bad_alloc&) { throw; }
      catch (const std::exception&) { return fail("through"); }
    if (auto error=meter.check(c,c.plan.steps.size()-1)) return error;
    if (fault==Fault::AfterModel) return fail("postcondition");
    d.requireDeliverableHistory();
    auto graph=d.dependencyGraph();
    const auto& f=d.featureHistory().list.back();
    c.feature=f.id;
    if (c.body!=body || d.bodies().size()!=bodyCount || d.sketches().size()!=startCount+1 ||
        d.sketch(c.sketch).support.body!=body || f.sketchId!=c.sketch || f.targetBodyId!=body ||
        f.reverse || graph.detached || graph.needsRebuild ||
        graph.affectedFeatures(DependencyKind::Sketch,c.sketch)!=std::vector<int>{f.id} ||
        !std::ranges::any_of(graph.inputs,[&](const BodyUse& use) {
            return use.body==body && use.consumer==f.id && use.writer>0;
        })) return fail("dependency");
    auto& result=d.get(body).solid;
    auto m=result.metrics();
    double expected=initial.volume_mm3-depth*std::numbers::pi*args.diameter*args.diameter/4;
    if (m.solid_count!=1 || !(std::abs(m.volume_mm3-expected)<=1e-5)) return fail("volume");
    int top=0,bottom=0;
    for (int i=1;i<=result.edgeCount();++i) {
        auto e=result.edgeFingerprint(i);
        if (e.straight) continue;
        if (!(std::abs(e.length-std::numbers::pi*args.diameter)<=1e-5)) return fail("rim");
        if (near(e.midpoint,center)) ++top;
        else if (near(e.midpoint,exit)) ++bottom;
        else return fail("axis");
    }
    if (top!=1 || bottom!=1 || !verifyCaps(d,body)) return fail("rim");
    c.diff=std::make_shared<const Diff>(Diff{c.plan.request,body,false,m.volume_mm3,
        m.size_mm,center,exit,meter.usage.peak,d.get(body).visible,
        Unit::Millimetres,1,initial.volume_mm3,args.diameter,true});
    return {};
}
}
Error execute(Candidate& c,int selection,Fault fault,Meter& meter) {
    if (c.plan.steps.front().op==Op::Circle) return drill(c,selection,fault,meter);
    auto& d=c.work;
    auto fail=[](std::string_view slot) { return Error{Code::Geometry,slot,0,Phase::Preview}; };
    const auto& sketch=d.sketch(c.offer.owner);
    if (!sketch.constraints.empty()) {
        auto check=constraints::analyze(sketch);
        if (check.analysisFailed || !check.violated.empty() || check.overConstrained) return fail("constraints");
    }
    auto regions=regions::analyze(sketch.profiles);
    if (!regions.ok() || regions.regions.size()!=1 || regions.regions.front().outer!=selection)
        return fail("region");
    auto origin=sketch.plane.origin,normal=sketch.plane.normal;
    const double length=std::get<Extrude>(c.plan.steps.front().args).length;
    Point end{origin.x+length*normal.x,origin.y+length*normal.y,origin.z+length*normal.z};
    auto bodies=d.bodies().size(),drawings=d.sketches().size(),features=d.featureHistory().list.size();
    SketchFeatureRequest request;
    request.name=L"Extrusion";
    request.sketch=sketch;
    request.keepSketchVisible=sketch.visible;
    request.extent=length;
    // P2 names the outer contour. Form takes a region ordinal. The sole
    // validated region is ordinal zero even when guides precede its outer.
    auto encoding=std::get<Extrude>(c.plan.steps.front().args).encoding;
    if (encoding==Encoding::Region) request.regions={0};
    else {
        request.name=L"实体 "+std::to_wstring(d.nextBodyId());
        if (encoding==Encoding::Cell) request.cell=regions.cell(selection);
    }
    c.body=d.applySketchFeature(request);
    if (auto error=meter.check(c,c.plan.steps.size()-1)) return error;
    if (fault==Fault::AfterModel) return fail("injected");
    d.requireDeliverableHistory();
    if (d.bodies().size()!=bodies+1 || d.sketches().size()!=drawings ||
        d.featureHistory().list.size()!=features+1 || !verifyCaps(d,c.body)) return fail("output");
    const auto& f=d.featureHistory().list.back();
    c.feature=f.id;
    auto graph=d.dependencyGraph();
    auto link=[&](DependencyRelation relation,int id) {
        return std::ranges::any_of(graph.edges,[&](const DependencyEdge& edge) {
            return edge.from==DependencyKind::Feature && edge.fromId==c.feature &&
                   edge.relation==relation && edge.toId==id;
        });
    };
    if (f.sketchId!=c.offer.owner || f.resultBodyId!=c.body || graph.detached || graph.needsRebuild ||
        !link(DependencyRelation::UsesSketch,f.sketchId) ||
        !link(DependencyRelation::ProducesBody,c.body)) return fail("dependency");
    auto m=d.get(c.body).solid.metrics();
    double expected=regions.regions.front().area*std::abs(length);
    if (m.solid_count!=1 || !(m.volume_mm3>0) || !(std::abs(m.volume_mm3-expected)<=1e-5))
        return fail("volume");
    c.diff=std::make_shared<const Diff>(Diff{c.plan.request,f.sketchId,true,m.volume_mm3,
        m.size_mm,origin,end,meter.usage.peak,d.get(c.body).visible});
    return {};
}
}
