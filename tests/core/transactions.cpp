// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "archive.hpp"
#include "evolution.hpp"
#include "references.hpp"
#include "transaction.hpp"
#include <rad3d/files.hpp>
#include <rad3d/c_api.h>
#include <chrono>
#include <thread>
#include <future>
#include <rad3d/execution.hpp>
#include <fstream>
#include <iomanip>
#include <cmath>
#include <array>
#include <iostream>
#include <numbers>
#include <sstream>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif

namespace {
using namespace rad3d;
namespace fs = std::filesystem;
constexpr double pi=std::numbers::pi;

void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
bool close(double a,double b) { return std::abs(a-b)<=1e-5; }

struct Scratch {
    fs::path path=fs::temp_directory_path()/("rad3d-tx-"+Document{}.documentId());
    Scratch() { require(fs::create_directory(path),"scratch"); }
    ~Scratch() { std::error_code ec; fs::remove_all(path,ec); }
};

// The archive covers shape payloads, base state, recipes and constraints.
// Evolution and graph state additionally matter before a save/reload.
std::string model(const Document& d) {
    std::ostringstream s;
    s<<files::comparisonImage(d);
    auto graph=d.dependencyGraph();
    s<<graph.hasFeatureHistory<<graph.detached<<graph.needsRebuild<<std::quoted(graph.detachReason);
    for (auto& n:graph.nodes)
        s<<" n "<<int(n.kind)<<' '<<n.id<<' '<<n.featureOrder<<' '<<n.producedByFeature<<' '<<n.broken<<std::quoted(n.error);
    for (auto& e:graph.edges)
        s<<" e "<<int(e.from)<<' '<<e.fromId<<' '<<int(e.to)<<' '<<e.toId<<' '<<int(e.relation);
    for (auto& i:graph.inputs) s<<" i "<<i.body<<' '<<i.writer<<' '<<i.consumer;
    auto evolution=[&](const Evolution* v) {
        s<<" evolution ";
        if (!v) return;
        s<<int(v->operation)<<' '<<v->recordedSteps;
        for (auto& t:v->steps)
            s<<" s "<<int(t.kind)<<' '<<t.operand<<' '<<t.source<<' '<<t.slot<<' '<<t.output<<' '
             <<int(t.change)<<' '<<int(t.role)<<' '<<t.element<<' '<<t.segment;
        for (auto& c:v->splitCorners) {
            s<<" corner";
            for (int i:c) s<<' '<<i;
        }
        for (auto& i:v->inputs) {
            s<<" input "<<int(i.kind)<<' '<<i.source;
            for (int f:i.faces) s<<' '<<f;
        }
    };
    for (auto& f:d.featureHistory().list) evolution(f.evolution.get());
    for (auto& b:d.bodies()) evolution(Evolution::of(b.solid));
    return s.str();
}

struct State {
    ModelScope scope;
    std::optional<files::Baseline> saved;
    std::vector<std::uint64_t> counters;
    std::string current;
    std::vector<std::string> past,future;
    std::map<fs::path,std::string> disk;
    bool operator==(const State&) const = default;
    State(const Document& d,const fs::path& root): scope(d.scope()),saved(files::baseline(d)),
        counters{d.diagnosisGeneration(),unsigned(d.nextBodyId()),unsigned(d.nextSketchId()),
                 unsigned(d.featureFloor()),d.elementFloor(),d.historySteps(),d.historyBytes(),
                 d.historyStepLimit(),d.historyByteLimit(),!saved || saved->revision!=d.revision()},
        current(model(d)) {
        for (Document a=d;a.canUndo();) { a.undo(); past.push_back(model(a)); }
        for (Document b=d;b.canRedo();) { b.redo(); future.push_back(model(b)); }
        for (auto& item:fs::recursive_directory_iterator(root)) {
            auto name=item.path().lexically_relative(root);
            if (item.is_directory()) { disk[name/""]=""; continue; }
            std::ifstream stream(item.path(),std::ios::binary);
            require(bool(stream),"read observed file");
            disk[name]=std::string(std::istreambuf_iterator<char>(stream),{});
        }
    }
};

int rectangle(Document& d) {
    Sketch s;
    s.name=L"Rectangle";
    s.plane=Plane::base(0);
    s.profiles={Profile::rectangle({0,0},{80,50})};
    return d.putSketch(s,true);
}
SketchFeatureRequest plate(const Document& d,int sketch,double height=6) {
    SketchFeatureRequest r;
    r.name=L"Plate";
    r.sketch=d.sketch(sketch);
    r.regions={0};
    r.extent=height;
    return r;
}
SketchFeatureRequest through(const Document& d,int body,double x=20) {
    SketchFeatureRequest r;
    r.name=L"Through";
    r.sketch.name=L"Circle";
    auto planes=d.get(body).solid.planarFaceFingerprints();
    auto top=std::ranges::find_if(planes,[](auto& p){return close(p.normal.z,1);});
    require(top!=planes.end(),"top cap");
    r.sketch.plane={{0,0,6},{0,0,1},{1,0,0}};
    r.sketch.support.datum=-1;
    r.sketch.support.body=body;
    r.sketch.support.face=top->index;
    r.sketch.profiles={Profile::circle({x,15},5)};
    r.targetBodyId=body;
    r.operation=FeatureOp::ThroughCut;
    r.regions={0};
    return r;
}
bool shape(const Solid& solid,bool hole,double height=6) {
    auto m=solid.metrics();
    if (m.solid_count!=1 || !close(m.volume_mm3,std::abs(height)*(4000-(hole?25*pi:0)))) return false;
    int bottom=0,top=0,lower=0,upper=0;
    for (auto& p:solid.planarFaceFingerprints()) {
        if (close(p.normal.z,-1) && close(p.planeOrigin.z,std::min(0.,height))) ++bottom;
        if (close(p.normal.z,1) && close(p.planeOrigin.z,std::max(0.,height))) ++top;
    }
    for (int i=1;i<=solid.edgeCount();++i) {
        auto e=solid.edgeFingerprint(i);
        if (e.straight) continue;
        if (!hole || !close(e.midpoint.x,20) || !close(e.midpoint.y,15) || !close(e.length,10*pi)) return false;
        if (close(e.midpoint.z,0)) ++lower;
        else if (close(e.midpoint.z,height)) ++upper;
        else return false;
    }
    return bottom==1 && top==1 && lower==int(hole) && upper==int(hole);
}
void controls() {
    Scratch scratch;
    Document d;
    int sketch=rectangle(d);
    int body=d.applySketchFeature(plate(d,sketch));
    require(shape(d.get(body).solid,false),"TX01");
    files::save(d,scratch.path/"plate.rad3d");
    auto a=d,b=d;
    a.rename(body,L"A"); b.rename(body,L"B");
    a.undo(); b.undo();
    State left(a,scratch.path),right(b,scratch.path);
    require(left.current==right.current && left.counters==right.counters && left.past==right.past &&
            left.future!=right.future,"redo corruption control");
    State before(a,scratch.path);
    require(before==State(a,scratch.path),"unstable");
    auto old=archive::unpack(files::comparisonImage(a));
    auto good=a,bad=a,twice=a;
    good.applySketchFeature(through(good,body));
    bad.applySketchFeature(through(bad,body,60));
    require(shape(good.get(body).solid,true) && !shape(bad.get(body).solid,true) &&
            close(good.get(body).solid.metrics().volume_mm3,bad.get(body).solid.metrics().volume_mm3),"TX04 mirror");
    auto hole=through(twice,body);
    std::string error;
    require(twice.bindSketchSupport(hole.sketch,error),"bind circle");
    hole.sketch=twice.sketch(twice.putSketch(hole.sketch,true));
    twice.applySketchFeature(hole);
    require(twice.revision()==a.revision()+2 && good.revision()==a.revision()+1,"double publication");
    twice.undo(); good.undo();
    require(twice.sketches().size()==2 && good.sketches().size()==1,"orphan control");
    require(before==State(a,scratch.path),"before failed cut");
    auto fail=a;
    bool rejected=false;
    try { fail.applySketchFeature(through(fail,body,200)); } catch (const std::exception&) { rejected=true; }
    require(rejected,"invalid hole accepted");
    State after(a,scratch.path);
    // Legacy copying shares OCCT payloads. A failed non-intersecting boolean
    // can change the compound Free flag even in the source and its redo.
    auto now=archive::unpack(files::comparisonImage(a));
    if (old!=now) {
        auto& bytes=old.at("bodies/1.brep");
        auto flag=bytes.rfind("1100000");
        require(flag!=std::string::npos,"missing compound flags");
        bytes[flag]='0';
        require(old==now,"unexpected legacy mutation");
        std::cout<<"legacy failed cut changed shared BRep Free flag\n";
    }
    require(before.scope==after.scope && before.saved==after.saved && before.counters==after.counters &&
            before.disk==after.disk && shape(a.get(body).solid,false),"failed cut state");
    a.redo();
    require(a.get(body).name==L"A","redo usable");
}

tx::Plan extrusion(const tx::Offer& q,uint64_t id=1) {
    return {id,q.ticket,{{tx::Op::Extrude,"plate",tx::Extrude{6}}}};
}
tx::Plan drill(const tx::Offer& q,uint64_t id=1) {
    return {id,q.ticket,{{tx::Op::Circle,"holeSketch",tx::Circle{20,15,10}},
                         {tx::Op::Through,"hole",tx::Through{id,"holeSketch",q.owner,-1}}}};
}
void plans() {
    using namespace tx;
    Scratch scratch;
    Document d;
    int sketch=rectangle(d);
    int body=d.applySketchFeature(plate(d,sketch));
    d.rename(body,L"redo"); d.undo();
    State before(d,scratch.path);
    Grant grant{17,sketch,body,true,true};
    auto q=query(d,grant,Op::Extrude);
    auto h=query(d,grant,Op::Circle);
    require(q.ticket && h.ticket && !validate(d,grant,q,extrusion(q)) &&
            !validate(d,grant,h,drill(h)),"valid plans");
    auto deny=grant;
    deny.editBody=false;
    require(query(d,deny,Op::Circle).error.code==Code::Denied &&
            query(d,grant,Op(99)).error.code==Code::Unknown,"query boundary");
    auto reject=[&](auto change,bool batch=false) {
        auto p=batch?drill(h):extrusion(q);
        change(p);
        auto error=validate(d,grant,batch?h:q,p);
        require(error.code!=Code::Ok && !error.slot.empty(),"TX06 accepted");
    };
    reject([](auto& p){p.unit=Unit::None;});
    reject([](auto& p){p.steps.clear();});
    reject([](auto& p){p.protocol=2;});
    reject([](auto& p){p.steps[0].version=2;});
    reject([](auto& p){p.steps[0].op=Op(99);});
    reject([](auto& p){p.steps[0].args=Extrude{NAN};});
    reject([](auto& p){p.steps[0].args=Extrude{0};});
    reject([](auto& p){p.steps[0].args=Extrude{1e7};});
    reject([](auto& p){p.steps[0].args=Circle{0,0,1e-8};},true);
    reject([](auto& p){p.steps[0].args=Circle{};});
    reject([](auto& p){p.steps[0].name.resize(65536,'x');});
    reject([&](auto& p){p.ticket=h.ticket;});
    reject([](auto& p){p.steps.push_back(p.steps.front());},true);
    reject([](auto& p){p.steps[1].name="holeSketch";},true);
    reject([](auto& p){std::get<Through>(p.steps[1].args).input="hole";},true);
    reject([](auto& p){std::get<Through>(p.steps[1].args).plan++;},true);
    reject([](auto& p){std::get<Through>(p.steps[1].args).target++;},true);
    reject([](auto& p){std::swap(p.steps[0],p.steps[1]);},true);
    require(validate(d,deny,h,drill(h)).code==Code::Denied,"revoked");
    auto forged=h;
    forged.ticket=Proof(std::make_shared<int>(1),h.ticket.get());
    require(validate(d,grant,forged,drill(forged)).code==Code::Denied &&
            resolve(d,grant,forged.ticket).error.code==Code::Denied,"aliased proof");
    forged=h;
    forged.owner++;
    require(validate(d,grant,forged,drill(forged)).code==Code::Denied,"forged snapshot");
    require(query(d,grant,Op::Through).error.code==Code::Unavailable,"no standalone cut");
    require(validate(Document(d),grant,q,extrusion(q)).code==Code::Stale,"other session");
    auto bounded=extrusion(q);
    bounded.steps.front().name.append(maxPlanBytes-planBytes(bounded),'x');
    require(!validate(d,grant,q,bounded),"exact byte limit");
    bounded.steps.front().name+='x';
    require(validate(d,grant,q,bounded).code==Code::Limit,"byte overflow");
    require(commands().size()==3 && resolve(d,grant,q.ticket).index==0 &&
            !resolve(d,grant,h.ticket).error,"typed sources");
    require(resolve(Document(d),grant,q.ticket).error.code==Code::Stale &&
            resolve(d,deny,h.ticket).error.code==Code::Denied,"guarded resolution");
    Scratch project;
    auto path=project.path/"saved.rad3d";
    Document original=d;
    auto prior=query(original,grant,Op::Circle);
    files::save(original,path);
    require(resolve(original,grant,prior.ticket).error.code==Code::Stale,"save invalidation");
    auto reopened=files::open(path);
    State saved(reopened,project.path);
    require(!reopened.feature(1).evolution &&
            query(reopened,grant,Op::Circle).error.code==Code::Unavailable &&
            saved==State(reopened,project.path),"no implicit replay in read-only query");
    grant.caller++;
    require(validate(d,grant,q,extrusion(q)).code==Code::Denied,"forged caller");
    require(before==State(d,scratch.path),"query side effects");
}
void previews() {
    using namespace tx;
    Scratch scratch;
    Document d;
    int cube=d.add(L"Other",Solid::box(2,2,2,{100,0,0}));
    int sketch=rectangle(d);
    d.rename(cube,L"redo"); d.undo();
    State before(d,scratch.path);
    Grant g{3,sketch,0,true,false};
    Engine engine(d,g);
    auto q=engine.offer(Op::Extrude);
    auto p=extrusion(q);
    auto first=engine.preview(q,p);
    require(first.diff && !first.error && close(first.diff->volume,24000) &&
            first.diff->dimensions==std::array<double,3>{80,50,6} &&
            close(first.diff->start.z,0) && close(first.diff->end.z,6) &&
            first.diff->reads==sketch && first.diff->addsBody,"positive preview");
    require(before==State(d,scratch.path),"live state during preview");
    require(engine.preview(q,p).diff==first.diff && engine.active(),"same request");
    p.steps[0].args=Extrude{-6};
    require(engine.preview(q,p).error.code==Code::Conflict && !engine.active(),"changed request");
    p.request=2;
    auto negative=engine.preview(q,p);
    require(negative.diff && close(negative.diff->end.z,-6) && close(negative.diff->volume,24000),"negative preview");
    auto manual=d;
    int direct=manual.applySketchFeature(plate(manual,sketch,-6));
    require(shape(manual.get(direct).solid,false,-6) &&
            manual.get(direct).solid.metrics().size_mm==negative.diff->dimensions,"negative control");
    engine.cancel(first.diff);
    require(engine.active(),"stale cancel");
    engine.cancel(negative.diff);
    engine.cancel(negative.diff);
    require(!engine.active() && before==State(d,scratch.path),"cancel isolation");
    p.request=3;
    require(engine.preview(q,p).diff!=nullptr,"new preview");
    p.request=4;
    p.steps[0].args=Extrude{0};
    require(engine.preview(q,p).error.code==Code::Invalid && !engine.active(),"invalid edit clears");
    p.request=5;
    p.steps[0].args=Extrude{6};
    require(engine.preview(q,p,Fault::AfterModel).error.code==Code::Geometry &&
            !engine.active() && before==State(d,scratch.path),"postcondition failure");
    require(engine.preview(q,p).error.code==Code::Stale,"consumed request");
    Document guided;
    auto drawing=d.sketch(sketch);
    drawing.id=0;
    auto guide=Profile::rectangle({-10,-10},{90,60});
    guide.construction=true;
    drawing.profiles.insert(drawing.profiles.begin(),guide);
    Grant forGuide{4,guided.putSketch(drawing,true),0,true,false};
    State unmoved(guided,scratch.path);
    Engine second(guided,forGuide);
    auto area=second.offer(Op::Extrude);
    require(area.ticket && resolve(guided,forGuide,query(guided,forGuide,Op::Extrude).ticket).index==1,"outer after guide");
    auto result=second.preview(area,extrusion(area));
    require(result.diff && close(result.diff->volume,24000),"region after guide");
    second.cancel(result.diff);
    require(!second.active() && unmoved==State(guided,scratch.path),"guide cancellation");
    auto reversed=d.sketch(sketch);
    reversed.profiles[0]=Profile::rectangle({80,0},{0,50});
    d.putSketch(reversed,true);
    p.request=6;
    require(engine.preview(q,p).error.code==Code::Stale && !engine.active(),"changed loop");
}
void publication() {
    using namespace tx;
    Scratch scratch;
    Document d;
    int body=d.add(L"Other",Solid::box(2,2,2,{100,0,0}));
    int sketch=rectangle(d);
    d.rename(body,L"redo"); d.undo();
    files::save(d,scratch.path/"plate.rad3d");
    State before(d,scratch.path);
    Grant g{12,sketch,0,true,false};
    Engine engine(d,g);
    auto q=engine.offer(Op::Extrude);
    Id id=0;
    for (auto fault:{Fault::History,Fault::BeforePublish}) {
        auto h=engine.preview(q,extrusion(q,++id)).diff;
        require(h && engine.confirm(h,fault).error.code==Code::Allocation &&
                !engine.active() && before==State(d,scratch.path) && !engine.notifications(),"atomic failure");
    }
    auto h=engine.preview(q,extrusion(q,++id)).diff;
    require(h && engine.confirm(std::make_shared<const Diff>(*h)).error.code==Code::Stale &&
            before==State(d,scratch.path),"forged handle");
    Handle alias(Handle{},h.get());
    engine.cancel(alias);
    require(engine.active() && engine.confirm(alias).error.code==Code::Stale &&
            engine.active() && before==State(d,scratch.path),"unowned alias");
    auto answer=engine.confirm(h);
    require(engine.confirm(alias).error.code==Code::Stale,"unowned receipt");
    require(answer.receipt && answer.receipt->before==before.scope.revision &&
            answer.receipt->after==d.revision() && d.revision()==before.scope.revision+1 &&
            d.scope().session==before.scope.session && d.documentId()==before.scope.document &&
            files::baseline(d)==before.saved && d.historySteps()==before.past.size()+1 &&
            !d.canRedo() && engine.notifications()==1 && !engine.active(),"single publication");
    State after(d,scratch.path);
    int result=answer.receipt->body;
    engine.cancel(h);
    require(engine.confirm(h).receipt==answer.receipt && after==State(d,scratch.path) &&
            engine.notifications()==1 && shape(d.get(result).solid,false),"idempotent receipt");
    d.undo();
    require(d.bodies().size()==1 && d.get(body).name==L"Other" && d.canRedo() &&
            d.nextBodyId()>result && d.featureHistory().list.empty(),"undo restores before");
    auto undone=State(d,scratch.path);
    engine.confirm(h);
    require(undone==State(d,scratch.path),"old confirmation after undo");
    d.redo();
    require(shape(d.get(result).solid,false) && d.feature(1).resultBodyId==result,"redo mapping");
    auto fresh=engine.offer(Op::Extrude);
    auto stale=engine.preview(fresh,extrusion(fresh,++id)).diff;
    d.rename(body,L"winner");
    State winner(d,scratch.path);
    require(stale && engine.confirm(stale).error.code==Code::Stale &&
            winner==State(d,scratch.path) && engine.notifications()==1,"preserve winning edit");
    for (bool full:{false,true}) {
        Document limited;
        int sid=rectangle(limited);
        size_t bytes=Access::bytes(limited);
        limited.setHistoryBudget(1,full?bytes:bytes-1);
        State initial(limited,scratch.path);
        Engine e(limited,{1,sid,0,true,false});
        auto o=e.offer(Op::Extrude);
        auto handle=e.preview(o,extrusion(o)).diff;
        auto response=e.confirm(handle);
        if (full) {
            require(response.receipt && limited.historySteps()==1,"exact budget and eviction");
            limited.undo();
            require(limited.bodies().empty() && !limited.canUndo(),"evicted oldest");
        } else require(response.error.code==Code::History && initial==State(limited,scratch.path),"history overflow");
    }
}
void invalidBases() {
    using namespace tx;
    Scratch temp;
    auto path=temp.path/"damaged.rad3d";
    fs::copy_file(fs::path(RAD3D_FIXTURES)/"arch-p1.1-broken.rad3d",path);
    auto broken=files::open(path);
    Document d;
    int sid=rectangle(d);
    int body=d.applySketchFeature(plate(d,sid));
    Grant g{1,sid,body,true,true};
    auto pending=d;
    auto changed=d.sketch(sid);
    changed.profiles[0]=Profile::rectangle({0,0},{100,50});
    pending.putSketch(changed,true);
    Document conflict;
    auto drawing=d.sketch(sid);
    drawing.id=0;
    Constraint length;
    length.id=1;
    length.kind=ConstraintKind::Length;
    length.value=70;
    drawing.constraints.push_back(length);
    conflict.putSketch(drawing,true);
    for (auto* bad:{&broken,&pending,&conflict}) {
        State before(*bad,temp.path);
        Engine e(*bad,g);
        require(e.offer(Op::Extrude).error.code==Code::Unavailable &&
                e.offer(Op::Circle).error.code==Code::Unavailable && !e.active(),"TX05 invalid base");
        require(before==State(*bad,temp.path),"invalid base mutation");
    }
    std::string reason;
    require(pending.rebuildFeatureHistory(reason) && query(pending,g,Op::Circle).ticket,"rebuilt source");
}
void batches(const fs::path& out) {
    using namespace tx;
    Scratch scratch;
    Document d;
    int cube=d.add(L"Other",Solid::box(2,2,2,{100,0,0}));
    int rectangleId=rectangle(d);
    int body=d.applySketchFeature(plate(d,rectangleId));
    d.rename(cube,L"redo"); d.undo();
    auto oldOther=d.get(cube).solid.center();
    State before(d,scratch.path);
    Grant g{9,0,body,false,true};
    Engine engine(d,g);
    auto q=engine.offer(Op::Circle);
    Id id=0;
    for (auto fault:{Fault::Prefix,Fault::DuringCut,Fault::AfterModel}) {
        auto result=engine.preview(q,drill(q,++id),fault);
        require(result.error && !engine.active() && before==State(d,scratch.path),"TX07 failed prefix");
    }
    for (auto fault:{Fault::History,Fault::BeforePublish}) {
        auto ok=engine.preview(q,drill(q,++id));
        require(ok.diff && engine.confirm(ok.diff,fault).error.code==Code::Allocation &&
                before==State(d,scratch.path),"batch publication failure");
    }
    auto miss=drill(q,++id);
    std::get<Circle>(miss.steps.front().args).u=200;
    auto failed=engine.preview(q,miss);
    require(failed.error && failed.error.step==1 && !engine.active() && before==State(d,scratch.path),"failed boolean isolation");
    auto cancel=engine.preview(q,drill(q,++id));
    require(cancel.diff && before==State(d,scratch.path),"pending hole");
    engine.cancel(cancel.diff);
    require(!engine.active() && before==State(d,scratch.path),"cancel hole");
    auto proposal=engine.preview(q,drill(q,++id));
    auto done=engine.confirm(proposal.diff);
    require(done.receipt && done.receipt->body==body && done.receipt->sketchName=="holeSketch" &&
            d.revision()==before.scope.revision+1 && d.historySteps()==before.past.size()+1 &&
            !d.canRedo() && shape(d.get(body).solid,true),"TX02 batch");
    auto sid=done.receipt->sketch;
    auto verify=[&](const Document& part,double height) {
        require(part.sketch(sid).support.body==body && part.feature(2).sketchId==sid &&
                part.feature(2).targetBodyId==body && !part.feature(2).reverse &&
                close(part.sketch(sid).plane.origin.z,height) && shape(part.get(body).solid,true,height) &&
                close(part.get(cube).solid.center().x,oldOther.x),"hole references");
    };
    d.undo();
    require(shape(d.get(body).solid,false) && d.sketches().size()==1 &&
            d.featureHistory().list.size()==1,"batch undo");
    d.redo();
    verify(d,6);
    auto path=scratch.path/"project.rad3d";
    files::save(d,path);
    auto reopened=files::open(path);
    require(reopened.historySteps()==0,"transient history");
    verify(reopened,6);
    fs::create_directories(out);
    auto deliver=[&](int thickness) {
        auto file=out/("tx-hole-"+std::to_string(thickness));
        files::exportFile(reopened,file.string()+".step",body,true);
        files::exportFile(reopened,file.string()+".stl",body,true);
    };
    deliver(6);
    auto updated=reopened.feature(1);
    updated.extent=8;
    std::string reason;
    if (!reopened.updateFeature(1,updated,reason)) throw std::runtime_error(reason);
    verify(reopened,8);
    deliver(8);
}
void rollbackAndDelivery() {
    using namespace tx;
    Scratch scratch;
    Document d;
    int sid=rectangle(d);
    int body=d.applySketchFeature(plate(d,sid));
    auto path=scratch.path/"formal.rad3d";
    auto backup=scratch.path/"formal.rad3d.bak";
    auto baseline=files::save(d,path);
    Grant grant{8,0,body,false,true};
    Engine off(d,grant);
    State initial(d,scratch.path);
    auto q=off.offer(Op::Circle);
    auto handle=off.preview(q,drill(q)).diff;
    off.close();
    require(handle && off.confirm(handle).error && initial==State(d,scratch.path),"disable pending batch");
    auto legacy=files::open(path);
    legacy.applySketchFeature(through(legacy,body));
    require(shape(legacy.get(body).solid,true),"legacy fallback after close");
    Engine active(d,grant);
    auto offer=active.offer(Op::Circle);
    auto accepted=active.preview(offer,drill(offer)).diff;
    auto receipt=active.confirm(accepted).receipt;
    require(receipt && d.revision()==baseline.revision+1,"delivery commit");
    auto reject=[&](const fs::path& destination) {
        bool failed=false;
        try { files::save(d,destination); } catch (const std::exception&) { failed=true; }
        require(failed && files::baseline(d)->revision==baseline.revision &&
                d.revision()==receipt->after && shape(d.get(body).solid,true),"dirty on failed save");
    };
    reject(scratch.path/"missing"/"bad.rad3d");
    auto rival=files::open(path);
    auto winner=files::save(rival,path);
    reject(path);
    require(files::inspect(path).saveId==winner.saveId && files::inspect(backup).saveId==baseline.saveId,
            "conflict preserved winner and backup");
    std::ofstream(path,std::ios::binary|std::ios::trunc)<<"corrupt";
    reject(path);
    require(fs::file_size(path)==7,"corrupt target unchanged");
    auto restored=files::open(backup);
    require(shape(restored.get(body).solid,false),"original backup");
    auto copy=d.independentCopy();
    auto independent=files::save(copy,scratch.path/"independent.rad3d");
    require(independent.documentId!=baseline.documentId && active.notifications()==1,"independent save");
    auto retry=scratch.path/"retry.rad3d";
    files::save(d,retry);
    require(active.confirm(accepted).receipt==receipt && active.notifications()==1,"delivery retry");
    active.close();
    auto reopened=files::open(retry);
    Engine fresh(reopened,grant);
    require(fresh.confirm(accepted).error && reopened.historySteps()==0 &&
            reopened.feature(2).targetBodyId==body && shape(reopened.get(body).solid,true),"no old receipt");
    auto edit=reopened.feature(1);
    edit.extent=8;
    std::string reason;
    require(reopened.updateFeature(1,edit,reason) && shape(reopened.get(body).solid,true,8),"legacy rebuild");
    std::cout<<"PASS TX11 rollback and delivery"<<std::endl;
}
void budgets() {
    using namespace tx;
    Scratch scratch;
    Document base;
    int sid=rectangle(base);
    Grant g{11,sid,0,true,false};
    State before(base,scratch.path);
    Engine sample(base,g);
    auto offer=sample.offer(Op::Extrude);
    auto reference=sample.preview(offer,extrusion(offer)).diff;
    auto peak=sample.usage().peak;
    require(peak && reference,"memory sample");
    sample.cancel(reference);
    for (auto limit:{peak-1,peak,peak+1}) {
        Engine e(base,g,{limit});
        auto q=e.offer(Op::Extrude);
        auto r=e.preview(q,extrusion(q));
        require(limit<peak?r.error.code==Code::Limit:bool(r.diff),"inclusive memory limit");
        e.invalidate();
    }
    Engine slow(base,g,{peak,std::chrono::milliseconds(20)});
    auto q=slow.offer(Op::Extrude);
    auto timed=slow.preview(q,extrusion(q),Fault::Slow);
    require(timed.error.code==Code::Timeout && slow.usage().overrun.count()>0 && !slow.active(),"kernel timeout");
    require(sample.preview(offer,extrusion(offer,2),Fault::Allocate).error.code==Code::Allocation,"allocation fault");
    auto work=sample.start(offer,extrusion(offer,3));
    require(work.task && sample.start(offer,extrusion(offer,3)).result.error.code==Code::Busy,"single execution");
    PreviewJob job;
    for (auto alias:{std::shared_ptr<Task>(std::shared_ptr<Task>{},work.task.get()),
                     std::shared_ptr<Task>(std::make_shared<int>(1),work.task.get())}) {
        bool rejected=false;
        try { dispatch(job,alias,base.revision()); }
        catch (const std::invalid_argument&) { rejected=true; }
        require(rejected && !job.busy(),"reject alias task");
    }
    auto seq=dispatch(job,work.task,base.revision());
    job.wait();
    PreviewOutcome out;
    require(job.poll(out) && out.sequence==seq && !out.result.document &&
            sample.collect(work.task).diff && sample.active(),"scheduled preview");
    for (Id i=4;i<=6;++i) {
        std::promise<void> entered,resume;
        if (i==4) {
            job.submit(base.revision(),[&](std::stop_token) {
                entered.set_value();
                resume.get_future().wait();
                return PreviewResult{};
            });
            entered.get_future().wait();
        }
        auto cancel=sample.start(offer,extrusion(offer,i),i==5?Fault::Pause:Fault::None);
        require(bool(cancel.task),"cancel launch");
        dispatch(job,cancel.task,base.revision());
        if (i==5) {
            auto start=Time::now();
            while (!cancel.task->paused() && Time::now()-start<std::chrono::seconds(2))
                std::this_thread::yield();
            require(cancel.task->paused(),"running dispatch");
        }
        if (i==6) {
            job.wait();
            require(sample.collect(cancel.task).error.code==Code::Busy,"no collection before poll");
        }
        job.cancel();
        if (i==4) resume.set_value();
        job.wait();
        require(!job.poll(out) && sample.collect(cancel.task).error.code==Code::Cancelled &&
                !sample.active() && !sample.notifications(),"job cancellation window");
    }
    sample.invalidate();
    auto edited=sample.offer(Op::Extrude);
    auto late=sample.start(edited,extrusion(edited,7));
    require(bool(late.task),"late launch");
    sample.close();
    late.task->run();
    require(sample.collect(late.task).error && !sample.active() &&
            before==State(base,scratch.path),"closed completion");
    Engine replacement(base,g);
    require(!replacement.preview(edited,extrusion(edited,5)).diff,"old plan in new engine");
    Handle oldest;
    for (Id i=1;i<=65;++i) {
        auto current=replacement.offer(Op::Extrude);
        auto handle=replacement.preview(current,extrusion(current,i)).diff;
        require(bool(replacement.confirm(handle).receipt),"receipt cycle");
        base.undo();
        if (i==1) oldest=handle;
    }
    auto last=base.scope();
    require(replacement.confirm(oldest).error && replacement.notifications()==65 &&
            base.scope()==last && base.canRedo(),"receipt eviction");
    std::cout<<"peakBytes="<<peak<<" timeoutOverrunNs="<<slow.usage().overrun.count()<<'\n';
}

void schedules() {
    using namespace tx;
    Scratch temp;
    Document base;
    int sid=rectangle(base);
    Grant grant{1,sid,0,true,false};
    auto path=temp.path/"base.rad3d";
    files::save(base,path);
    auto plateDoc=base;
    int target=plateDoc.applySketchFeature(plate(plateDoc,sid));
    for (int i=0;i<100;++i) {
        auto diagnostic=plateDoc;
        Engine checker(diagnostic,{7,0,target,false,true});
        auto hole=checker.offer(Op::Circle);
        auto staged=checker.preview(hole,drill(hole)).diff;
        auto bad=diagnostic.feature(1);
        bad.extent=0;
        std::string error;
        auto version=diagnostic.scope();
        require(staged && !diagnostic.updateFeature(1,bad,error) && diagnostic.scope()==version &&
                diagnostic.diagnosisGeneration()!=hole.base.diagnostics &&
                checker.confirm(staged).error && diagnostic.feature(1).broken,"diagnostic race");
        auto d=files::open(path);
        Engine e(d,grant);
        auto q=e.offer(Op::Extrude);
        auto first=e.preview(q,extrusion(q)).diff;
        auto other=files::open(path);
        Engine window(other,grant);
        require(window.confirm(first).error && !window.preview(q,extrusion(q)).diff,"same file different window");
        Document different;
        rectangle(different);
        Engine unrelated(different,grant);
        require(different.revision()==d.revision() && !unrelated.preview(q,extrusion(q)).diff,"different projects");
        e.invalidate();
        e.invalidate();
        require(e.confirm(first).error && !e.preview(q,extrusion(q,2)).diff,"switch away and back");
        q=e.offer(Op::Extrude);
        auto current=e.preview(q,extrusion(q,3)).diff;
        auto changed=grant;
        changed.createBody=false;
        e.authorize(changed);
        require(current && e.confirm(current).error && !e.offer(Op::Extrude).ticket,"revoke");
        e.authorize(grant);
        q=e.offer(Op::Extrude);
        auto old=e.preview(q,extrusion(q,4)).diff;
        files::save(d,temp.path/("round"+std::to_string(i)+".rad3d"));
        require(old && e.confirm(old).error && d.bodies().empty(),"save race");
        q=e.offer(Op::Extrude);
        auto stale=e.preview(q,extrusion(q,5)).diff;
        d.add(L"branch",Solid::box(1,1,1));
        d.undo();
        d.add(L"winner",Solid::box(2,2,2));
        require(stale && e.confirm(stale).error && d.bodies().size()==1,"undo and branch");
        q=e.offer(Op::Extrude);
        auto paused=e.start(q,extrusion(q,6),Fault::Pause);
        require(bool(paused.task),"pause launch");
        std::thread interrupted([&]{ paused.task->run(); });
        auto waitStart=Time::now();
        while (!paused.task->paused() && Time::now()-waitStart<std::chrono::seconds(2))
            std::this_thread::yield();
        bool reached=paused.task->paused();
        auto cancelled=Time::now();
        e.invalidate();
        interrupted.join();
        require(reached && Time::now()-cancelled<=std::chrono::milliseconds(300) &&
                e.collect(paused.task).error && !e.active(),"running cancellation");
        q=e.offer(Op::Extrude);
        auto late=e.start(q,extrusion(q,7));
        require(bool(late.task),"start work");
        std::promise<void> finished,release;
        auto done=finished.get_future(),resume=release.get_future();
        std::thread worker([&]{ late.task->run(); finished.set_value(); resume.wait(); });
        done.wait();
        auto latest=e.preview(q,extrusion(q,8)).diff;
        release.set_value();
        worker.join();
        require(latest && e.collect(late.task).error && e.active(),"late result");
        e.cancel(latest);
        require(e.confirm(latest).error && !e.notifications(),"cancel before commit");
        auto handle=e.preview(q,extrusion(q,9)).diff;
        Confirmation a,b;
        std::thread one([&]{a=e.confirm(handle);}),two([&]{b=e.confirm(handle);});
        one.join(); two.join();
        e.cancel(handle);
        require(a.receipt && a.receipt==b.receipt && e.notifications()==1 &&
                d.bodies().size()==2,"concurrent confirm");
        e.close();
        require(e.confirm(handle).error && !e.offer(Op::Extrude).ticket,"closed session");
    }
    Engine engine(base,grant);
    auto q=engine.offer(Op::Extrude);
    std::vector<double> cancels;
    for (Id i=1;i<=1000;++i) {
        auto result=engine.preview(q,extrusion(q,i));
        require(bool(result.diff),"cancel cycle");
        auto start=std::chrono::steady_clock::now();
        engine.cancel(result.diff);
        cancels.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
        require(!engine.active(),"retained candidate");
    }
    std::ranges::sort(cancels);
    std::cout<<"cancel n=1000 p95="<<cancels[949]<<" max="<<cancels.back()<<'\n';
    require(cancels[949]<=50 && cancels.back()<=300,"release budget");
}
void adapters(const fs::path& exportDir={}) {
    using Session=std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)>;
    Scratch scratch;
    Document base;
    int sid=rectangle(base);
    auto file=[&](const char* name) { return (scratch.path/name).string(); };
    auto original=file("source.rad3d");
    files::save(base,original);
    Session source(rad3d_open_project(original.c_str()),rad3d_session_destroy);
    require(bool(source),"adapter source");
    auto rev=rad3d_revision(source.get());
    int seq=0;
    for (bool cell:{false,true}) for (double length:{6.,-6.}) {
        auto manual=files::open(original);
        auto r=plate(manual,sid,length);
        r.regions.clear();
        if (cell) r.cell={0};
        r.keepSketchVisible=true;
        r.name=L"实体 1";
        manual.applySketchFeature(r);
        auto out=scratch.path/std::to_string(++seq);
        auto actual=out.string()+"-adapter.rad3d";
        auto reference=out.string()+"-legacy.rad3d";
        files::save(manual,reference);
        Session result(cell?rad3d_sketch_form_region(source.get(),rev,sid,0,0,length,0,0,0):
                            rad3d_sketch_form(source.get(),rev,sid,0,0,length,0,0),rad3d_session_destroy);
        require(tx::lastFormTransaction()==tx::Code::Ok,"shared adapter reached");
        require(result && rad3d_body_count(result.get())==1 && rad3d_revision(result.get())==rev+1 &&
                rad3d_revision(source.get())==rev && rad3d_body_count(source.get())==0,"adapter ownership");
        require(!rad3d_save_project(result.get(),actual.c_str(),1,0) &&
                model(files::open(actual))==model(files::open(reference)),"adapter equivalence");
        if (!exportDir.empty() && length>0) {
            fs::create_directories(exportDir);
            fs::copy_file(actual,exportDir/(cell?"cell.rad3d":"whole.rad3d"),fs::copy_options::overwrite_existing);
        }
        require(!rad3d_undo(result.get()) && rad3d_body_count(result.get())==0 &&
                !rad3d_redo(result.get()) && rad3d_body_count(result.get())==1,"adapter history");
    }
    Document datum=base;
    auto attached=datum.sketch(sid);
    attached.support.datum=0;
    datum.putSketch(attached,true);
    auto attachedFile=file("datum.rad3d");
    files::save(datum,attachedFile);
    Session xy(rad3d_open_project(attachedFile.c_str()),rad3d_session_destroy);
    require(bool(xy),"datum source");
    Session result(rad3d_sketch_form_region(xy.get(),rad3d_revision(xy.get()),sid,0,0,6,0,0,0),
                   rad3d_session_destroy);
    auto delivered=file("datum-result.rad3d");
    require(result && tx::lastFormTransaction()==tx::Code::Ok &&
            !rad3d_save_project(result.get(),delivered.c_str(),1,0) &&
            files::open(delivered).sketch(sid).support.datum==0,"datum preserved");
    Session large(rad3d_sketch_form(source.get(),rev,sid,0,0,98765.4321,0,0),rad3d_session_destroy);
    require(large && !tx::lastFormTransaction(),"legacy large extent");
    require(!rad3d_sketch_form(source.get(),rev+1,sid,0,0,6,0,0) && *rad3d_last_error() &&
            !rad3d_sketch_form(source.get(),rev,sid,0,0,0,0,0) && *rad3d_last_error() &&
            rad3d_revision(source.get())==rev,"adapter failure");
}
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
double rss() {
#if defined(__APPLE__) || defined(__linux__)
    rusage usage{};
    require(getrusage(RUSAGE_SELF,&usage)==0,"peak RSS");
#ifdef __APPLE__
    return usage.ru_maxrss/1048576.;
#else
    return usage.ru_maxrss/1024.;
#endif
#else
    return -1;
#endif
}

using Sample=std::array<double,10>;
Sample control(const Document& base,int owner,bool hole) {
    using namespace refs;
    auto start=Clock::now();
    auto target=hole?Target::Plane:Target::Region;
    auto role=hole?Role::End:Role::Profile;
    Snapshot view(base);
    auto ref=view.capture(base,{target,role,Quantity::Single,1},view.hits(target,owner,role));
    auto work=std::make_unique<Document>(base);
    require(Snapshot(*work).resolve(*work,ref).verdict==Verdict::Unique,"source proof");
    work->requireDeliverableHistory();
    auto request=hole?through(*work,owner):plate(*work,owner);
    auto prepared=Clock::now();
    if (hole) {
        std::string error;
        require(work->bindSketchSupport(request.sketch,error),"support");
        request.sketch=work->sketch(work->putSketch(request.sketch,true));
    }
    int result=work->applySketchFeature(request);
    auto& solid=work->get(result).solid;
    require(shape(solid,hole),"benchmark geometry");
    work->requireDeliverableHistory();
    require(!work->dependencyGraph().needsRebuild,"benchmark graph");
    Snapshot output(*work);
    auto preview=elapsed(start);
    auto validate=Clock::now();
    require(Snapshot(base).resolve(base,ref).verdict==Verdict::Unique,"adoption proof");
    auto publish=elapsed(validate);
    auto notify=Clock::now();
    auto scope=work->scope();
    require(scope.revision==base.revision()+(hole?2:1),"control revision");
    auto notification=elapsed(notify);
    auto full=elapsed(start);
    auto estimate=work->historyBytes();
    for (auto& b:work->bodies()) estimate+=b.solid.estimatedBytes();
    auto cancel=Clock::now();
    work.reset();
    double released=elapsed(cancel);
    auto tick=Clock::now();
    double overhead=elapsed(tick);
    return {std::chrono::duration<double,std::milli>(prepared-start).count(),preview,publish,
            notification,full,released,double(estimate),rss(),overhead};
}
Sample transaction(const Document& base,int owner,bool hole) {
    using namespace tx;
    Document live=base;
    auto start=Clock::now();
    Engine engine(live,{1,hole?0:owner,hole?owner:0,!hole,hole});
    auto q=engine.offer(hole?Op::Circle:Op::Extrude);
    auto plan=hole?drill(q):extrusion(q);
    auto launch=engine.start(q,plan);
    require(bool(launch.task),"benchmark launch");
    auto prepare=elapsed(start);
    launch.task->run();
    auto h=engine.collect(launch.task).diff;
    require(bool(h),"benchmark preview");
    auto preview=elapsed(start);
    auto begin=Clock::now();
    auto receipt=engine.confirm(h).receipt;
    auto confirm=elapsed(begin);
    auto notify=Clock::now();
    require(receipt && engine.notifications()==1 && live.revision()==base.revision()+1,"publication");
    auto notification=elapsed(notify);
    auto full=elapsed(start);
    require(shape(live.get(receipt->body).solid,hole),"committed geometry");
    auto peak=engine.usage().peak;
    Document cancelled=base;
    Engine other(cancelled,{1,hole?0:owner,hole?owner:0,!hole,hole});
    auto offer=other.offer(hole?Op::Circle:Op::Extrude);
    auto diff=other.preview(offer,hole?drill(offer):extrusion(offer)).diff;
    require(bool(diff),"release setup");
    auto cancel=Clock::now();
    other.cancel(diff);
    double released=elapsed(cancel);
    require(!other.active(),"release");
    auto tick=Clock::now();
    double overhead=elapsed(tick);
    return {prepare,preview,confirm,notification,full,released,double(peak),rss(),overhead,
            std::chrono::duration<double,std::milli>(engine.usage().history).count()};
}
void benchmark(int count,bool hole,bool measure) {
    auto run=measure?transaction:control;
    require(count==32 || count==128,"history length");
    Document d;
    int cube=d.add(L"Datum",Solid::box(2,2,2,{100,0,0}));
    int owner=rectangle(d);
    ToolParams move;
    move.kind=ToolKind::Move;
    for (int i=0;i<count-int(hole);++i) {
        move.vector.x=i%2?-1:1;
        d.applyToolFeature(cube,move);
    }
    if (hole) owner=d.applySketchFeature(plate(d,owner));
    require(d.featureHistory().list.size()==size_t(count),"history fixture");
    std::cout<<"cold "<<run(d,owner,hole)[4]<<'\n';
    constexpr std::array names{"prepare","preview","proof","notification","full","release","payload","rss","clock","history"};
    for (int round=1;round<=3;++round) {
        std::array<Sample,20> data;
        for (auto& sample:data) sample=run(d,owner,hole);
        for (size_t i=0;i<names.size();++i) {
            if (!measure && i+1==names.size()) break; // No separate reserve on the control path.
            std::array<double,20> v;
            for (size_t j=0;j<v.size();++j) v[j]=data[j][i];
            std::ranges::sort(v);
            std::cout<<round<<' '<<names[i]<<' '<<v[9]<<' '<<v[18]<<' '<<v.back()<<'\n';
        }
    }
}
}
int main(int argc,char** argv) {
    try {
        if (argc==3 && std::string_view(argv[1])=="--tx-export") adapters(argv[2]);
        else if (argc==3 && std::string_view(argv[1])=="--tx-reopen") {
            for (bool cell:{false,true}) {
                auto d=files::open(fs::path(argv[2])/(cell?"cell-return.rad3d":"whole-return.rad3d"));
                auto edit=d.feature(1);
                require(edit.cell==(cell?std::vector<int>{0}:std::vector<int>{}) && d.sketch(1).visible &&
                        shape(d.get(1).solid,false),"returned extrusion");
                edit.extent=8;
                std::string error;
                require(d.updateFeature(1,edit,error) && shape(d.get(1).solid,false,8),"returned edit");
            }
            std::cout<<"PASS TX12 whole and cell rebuilt at 8 mm"<<std::endl;
        }
        else if (argc==3 || (argc==4 && std::string_view(argv[3])=="--transaction")) benchmark(std::stoi(argv[1]),std::stoi(argv[2])==2,argc==4);
        else { controls(); plans(); previews(); publication(); invalidBases(); adapters(); rollbackAndDelivery(); budgets(); schedules(); batches("transaction-output"); std::cout<<"PASS transaction controls\n"; }
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
