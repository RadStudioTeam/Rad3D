// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "evolution.hpp"
#include "references.hpp"
#include <rad3d/c_api.h>
#include <rad3d/document.hpp>
#include <rad3d/constraints.hpp>
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/recovery.hpp>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif
#include <rapidjson/writer.h>
#include <rapidjson/stringbuffer.h>

#include <rapidjson/document.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace rad3d;

namespace {

int passed = 0;
constexpr double kPi = std::numbers::pi;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAIL: " + what);
    ++passed;
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double tolerance = 1e-5) {
    return std::abs(a - b) <= tolerance;
}

Sketch rectSketch(double z, UV a, UV b) {
    Sketch sketch;
    sketch.name = L"矩形";
    sketch.plane = Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
    sketch.profiles = {Profile::rectangle(a, b)};
    return sketch;
}

Sketch circleSketch(double z, UV center, double radius) {
    Sketch sketch;
    sketch.name = L"圆";
    sketch.plane = Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
    sketch.profiles = {Profile::circle(center, radius)};
    return sketch;
}

const DependencyNode* findNode(const DependencyGraph& graph, DependencyKind kind, int id) {
    for (const auto& node : graph.nodes)
        if (node.kind == kind && node.id == id) return &node;
    return nullptr;
}

int countEdges(const DependencyGraph& graph, DependencyKind from, int fromId,
               DependencyKind to, int toId, DependencyRelation relation) {
    int count = 0;
    for (const auto& edge : graph.edges)
        if (edge.from == from && edge.fromId == fromId && edge.to == to &&
            edge.toId == toId && edge.relation == relation) ++count;
    return count;
}

bool sameIds(const std::vector<int>& ids, const std::vector<int>& expected) {
    return ids == expected;
}

int verticalEdge(const Solid& solid, double x, double y, double length) {
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const EdgeFingerprint fp = solid.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - x) > 1e-3 || std::abs(fp.start.y - y) > 1e-3 ||
            std::abs(fp.end.x - x) > 1e-3 || std::abs(fp.end.y - y) > 1e-3) continue;
        if (near(std::abs(fp.end.z - fp.start.z), length, 1e-3)) return i;
    }
    return 0;
}

struct TempDir {
    files::Path path;
    TempDir() {
        path = std::filesystem::temp_directory_path() /
            ("rad3d-dependencies-" + std::to_string(
                static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void verifyIdentityBranch() {
    Document doc;
    SketchFeatureRequest extrude;
    extrude.sketch=rectSketch(0,{0,0},{10,10});
    extrude.name=L"Base";
    extrude.extent=4;
    const int base=doc.applySketchFeature(extrude);
    extrude.sketch=rectSketch(0,{20,0},{30,10});
    const int discarded=doc.applySketchFeature(extrude);
    const auto old=doc.featureHistory().list.back();
    doc.undo();
    doc.redo();
    check(doc.featureHistory().list.back().id==old.id,"redo restores published identity");
    doc.undo();
    TempDir temp;
    const auto saved=temp.path/"undone.rad3d";
    files::save(doc,saved);
    Document reopened=files::open(saved);
    check(doc.documentId()==reopened.documentId() && doc.revision()==reopened.revision() &&
          doc.scope()!=reopened.scope() && doc.scope()!=Document(doc).scope(),
          "reopen and in-memory forks cannot reuse a session token");
    const int branch=doc.applySketchFeature(extrude);
    auto now=doc.featureHistory().list.back();
    check(now.id>old.id && branch>discarded && now.sketchId>old.sketchId && !doc.canRedo(),
          "branch does not recycle feature, sketch or body IDs");
    std::string error;
    check(doc.rebuildFeatureHistory(error) && doc.get(branch).id==branch && doc.get(base).id==base,
          "replay respects holes in the allocation sequence");
    check(reopened.applySketchFeature(extrude)==branch &&
          reopened.featureHistory().list.back().id==now.id &&
          reopened.sketch(now.sketchId).profiles[0].elementId==doc.sketch(now.sketchId).profiles[0].elementId,
          "saving an undone state retains the allocation floors");
    projects::Library library(temp.path/"projects");
    const auto original=library.create(L"Original",reopened);
    const auto clone=library.copy(original,L"Independent");
    auto copied=files::open(clone);
    check(copied.documentId()!=files::open(original).documentId() &&
          copied.feature(now.id).outputBodies==now.outputBodies && copied.rebuildFeatureHistory(error),
          "independent project has a new namespace and the same internal bindings");

    const auto stable=doc.scope();
    auto forward=doc.featureHistory();
    forward.list.front().sketchId=now.sketchId;
    forward.list.front().createdSketch=false;
    bool invalid=false;
    try { doc.setFeatureHistory(forward); } catch (const std::invalid_argument&) { invalid=true; }
    check(invalid && doc.scope()==stable,"restored recipe rejects a sketch created later");
    auto bad=doc.feature(1);
    bad.sketchId=now.sketchId;
    check(!doc.updateFeature(1,bad,error) && doc.scope()==stable && doc.feature(1).sketchId==1,
          "parameter edits cannot introduce a forward sketch reference");
    auto edit=doc.sketch(now.sketchId);
    const auto before=edit.profiles.front();
    edit.profiles.front().resizeElement(0,12);
    check(doc.replaceSketch(edit,true,error) &&
          doc.sketch(edit.id).profiles[0].elementId==before.elementId &&
          doc.sketch(edit.id).profiles[0].chain[2].elementId==before.chain[2].elementId,
          "rectangle and sides retain identity through parametric resize");
    auto independent=doc.putSketch(rectSketch(20,{0,0},{4,5}),true);
    extrude.sketch=doc.sketch(independent);
    doc.applySketchFeature(extrude);
    const auto first=doc.featureHistory().list.back().id;
    extrude.extent=9;
    doc.applySketchFeature(extrude);
    const auto second=doc.featureHistory().list.back().id;
    auto graph=doc.dependencyGraph();
    check(graph.scope==doc.scope() &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature,first),{first}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Sketch,independent),{first,second}),
          "using one independently created sketch does not make a sibling its descendant");
    auto duplicate=doc.sketch(independent);
    auto duplicateProfile=duplicate.profiles.front();
    duplicate.profiles.insert(duplicate.profiles.begin(),duplicateProfile);
    bool rejected=false;
    try {doc.putSketch(duplicate,true);} catch (const std::invalid_argument&) {rejected=true;}
    check(rejected && doc.scope()==graph.scope,"duplicate sketch identity rejected before commit");
    auto exhausted=Document::restore({},1,{},1,{},UINT64_MAX);
    bool overflow=false;
    try { exhausted.putSketch(rectSketch(0,{0,0},{1,1})); }
    catch (const std::overflow_error&) { overflow=true; }
    check(overflow && !exhausted.canUndo() && exhausted.sketches().empty(),"revision exhaustion never wraps");
}

void verifyDrivenRectangle() {
    Document d;
    const int id=d.putSketch(rectSketch(0,{0,0},{100,50}),true);
    auto source=d.sketch(id);
    Constraint length;
    length.kind=ConstraintKind::Length;
    length.value=100;
    length.a.contour=0;
    length.edge=0;
    check(constraints::add(source,length).ok(),"prepare driving dimension");
    SketchFeatureRequest req;
    req.sketch=source;
    req.name=L"Plate";
    req.extent=6;
    int body=d.applySketchFeature(req);
    const int other=d.putSketch(circleSketch(0,{30,25},8),true);
    const auto otherProfile=d.sketch(other).profiles.front();
    d.removeSketch(d.copySketch(other,true),true);
    auto edit=d.sketch(id);
    const auto before=edit.profiles.front();
    check(constraints::editDimension(edit,0,0,120).ok(),"edit dimension to 120");
    std::string reason;
    const bool ok=d.replaceSketch(edit,true,reason);
    check(ok && near(d.get(body).solid.metrics().volume_mm3,36000) &&
          d.sketch(id).profiles[0].elementId==before.elementId &&
          d.sketch(id).profiles[0].chain[0].elementId==before.chain[0].elementId &&
          d.sketch(other).profiles[0].elementId==otherProfile.elementId,
          "driving dimension preserves plate, side and independent circle IDs: "+reason);
}

Document assembly(int count,double offset,double shift) {
    Document d;
    int datum=d.add(L"Datum",Solid::box(20,20,20,{200,0,0}));
    int follower=d.add(L"Follower",Solid::box(2,2,2,{230,0,0}));
    SketchFeatureRequest base;
    base.name=L"Plate";
    base.sketch=rectSketch(0,{0,0},{120,60});
    base.extent=8;
    int plate=d.applySketchFeature(base);
    auto planes=d.get(plate).solid.planarFaceFingerprints();
    auto top=std::ranges::find_if(planes,[](auto& p){return near(p.normal.z,1);});
    if (top==planes.end()) throw std::runtime_error("No plate cap");
    SketchFeatureRequest hole;
    hole.name=L"Through";
    hole.sketch=circleSketch(8,{20,30},4);
    hole.sketch.support.datum=-1;
    hole.sketch.support.body=plate;
    hole.sketch.support.face=top->index;
    hole.targetBodyId=plate;
    hole.operation=FeatureOp::ThroughCut;
    d.applySketchFeature(hole);
    ToolParams bevel;
    bevel.kind=ToolKind::Chamfer;
    bevel.value=.5;
    for (int i=1;i<=d.get(plate).solid.edgeCount();++i) {
        auto e=d.get(plate).solid.edgeFingerprint(i);
        if (!e.straight && near(e.midpoint.z,8)) bevel.elements.push_back(i);
    }
    if (bevel.elements.size()!=1) throw std::runtime_error("Missing bore rim");
    d.applyToolFeature(plate,bevel);
    ToolParams array;
    array.kind=ToolKind::Linear;
    array.count=count;
    array.vector={0,80,0};
    d.applyToolFeature(plate,array);
    ToolParams split;
    split.kind=ToolKind::Split;
    split.axis=0;
    split.value=offset;
    d.applyToolFeature(plate,split);
    ToolParams move;
    move.kind=ToolKind::Move;
    move.vector={shift,0,0};
    d.applyToolFeature(datum,move);
    ToolParams align;
    align.kind=ToolKind::Align;
    align.axis=0;
    align.elements={datum};
    d.applyToolFeature(follower,align);
    return d;
}

void compareAssembly(const Document& d,int count,double offset,double shift) {
    auto fresh=assembly(count,offset,shift);
    check(d.bodies().size()==size_t(count+3) && fresh.bodies().size()==d.bodies().size(),
          "C: all slots, split halves and independent pair");
    std::vector<int> rims(count);
    for (const auto& b:d.bodies()) {
        auto m=b.solid.metrics();
        auto p=b.solid.center();
        check(m.solid_count==1 && std::ranges::count_if(fresh.bodies(),[&](const auto& other){
            auto q=other.solid.center();
            if (!near(p.x,q.x)||!near(p.y,q.y)||!near(p.z,q.z)) return false;
            auto n=other.solid.metrics();
            return near(m.volume_mm3,n.volume_mm3) &&
                   std::ranges::equal(m.size_mm,n.size_mm,[](double a,double b){return near(a,b);});
        })==1,"C: unique exact solid matches fresh construction");
        if (p.x>150) continue;
        if (near(p.y,30))
            check(near(m.size_mm[0],p.x<60?60+offset:60-offset),"C: split width");
        for (int i=1;i<=b.solid.edgeCount();++i) {
            auto e=b.solid.edgeFingerprint(i);
            if (e.straight) continue;
            int slot=std::lround((e.midpoint.y-30)/80);
            check(slot>=0 && slot<count && near(e.midpoint.y,30+80*slot) && near(e.midpoint.x,20) &&
                  near(e.start.z,e.midpoint.z) && near(e.length,(near(e.midpoint.z,8)?9:8)*kPi),
                  "C: bore section, radius and axis");
            rims[slot]|=near(e.midpoint.z,8)?4:near(e.midpoint.z,7.5)?2:near(e.midpoint.z,0)?1:8;
        }
    }
    check(std::ranges::all_of(rims,[](int mask){return mask==7;}),"C: all three bore sections per plate");
}

#if defined(__APPLE__) || defined(__linux__)
// Unlike the mixed fixture below, every step depends on its predecessor.
void faceBenchmark(int count) {
    if (count!=32) throw std::invalid_argument("Use 32 dependent steps");
    Document d;
    SketchFeatureRequest base;
    base.name=L"Plate";
    base.sketch=rectSketch(0,{0,0},{20,14});
    base.extent=4;
    int plate=d.applySketchFeature(base);
    for (int i=1;i<count;++i) {
        ToolParams push;
        push.kind=ToolKind::PushPull;
        push.value=.1;
        push.vector={0,0,1};
        for (auto face:d.get(plate).solid.planarFaceFingerprints())
            if (near(face.normal.z,1)) push.elements.push_back(face.index);
        d.applyToolFeature(plate,push);
        check(d.feature(i+1).selection.size()==1,"missing semantic cap selection");
    }
    for (int round=1;round<=3;++round) {
        std::array<double,20> samples{};
        double resolve=0,geometry=0;
        for (int i=0;i<20;++i) {
            auto edit=d.feature(1);
            edit.extent=i%2?4:5;
            refs::Replay probe;
            std::string reason;
            auto start=std::chrono::steady_clock::now();
            if (!probe.update(d,edit,reason)) throw std::runtime_error(reason);
            samples[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            resolve+=probe.resolveMs;
            geometry+=probe.geometryMs;
            check(probe.affected.size()==size_t(count) &&
                  near(d.get(plate).solid.metrics().volume_mm3,280*(edit.extent+.1*(count-1))),
                  "dependent face rebuild");
        }
        std::ranges::sort(samples);
        std::cout<<"faces="<<count<<" round="<<round<<" n=20 p50="<<samples[9]
                 <<" p95="<<samples[18]<<" max="<<samples.back()
                 <<" meanResolve="<<resolve/20<<" meanGeometry="<<geometry/20<<std::endl;
    }
}

void historyBenchmark(int count) {
    if (count!=32 && count!=128) throw std::invalid_argument("Use 32 or 128 features");
    using Clock=std::chrono::steady_clock;
    auto elapsed=[](Clock::time_point start){
        return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    };
    TempDir temp;
    Document d;
    int cube=d.add(L"Datum",Solid::box(2,2,2,{100,0,0}));
    SketchFeatureRequest base;
    base.name=L"Plate";
    base.sketch=rectSketch(0,{0,0},{20,14});
    base.extent=4;
    int plate=d.applySketchFeature(base);
    ToolParams push;
    push.kind=ToolKind::PushPull;
    push.value=.3;
    push.vector={0,0,1};
    for (auto face:d.get(plate).solid.planarFaceFingerprints())
        if (near(face.normal.z,1)) push.elements.push_back(face.index);
    d.applyToolFeature(plate,push);
    ToolParams move;
    move.kind=ToolKind::Move;
    for (int i=2;i<count;++i) {
        move.vector.x=i%2?-1:1;
        d.applyToolFeature(cube,move);
    }
    if (d.feature(2).selection.size()!=1 || d.featureHistory().list.size()!=size_t(count))
        throw std::runtime_error("Missing end-cap reference or history");
    constexpr std::array names{"resolve","graph","geometry","full","checkpoint","rssMiB"};
    const std::array<double,6> limits=count==32 ? std::array<double,6>{20,10,300,750,250,512}
                                              : std::array<double,6>{50,25,1200,2500,500,768};
    bool passedBudget=true;
    for (int round=1;round<=3;++round) {
        std::array<std::array<double,20>,6> samples{};
        std::array<double,20> sequence{};
        double total=0;
        for (int i=0;i<20;++i) {
            auto cycle=Clock::now();
            auto edit=d.feature(1);
            edit.extent=i%2?4:5;
            refs::Replay probe;
            std::string reason;
            auto start=Clock::now();
            if (!probe.update(d,edit,reason)) throw std::runtime_error(reason);
            samples[3][i]=elapsed(start);
            samples[0][i]=probe.resolveMs;
            samples[1][i]=probe.graphMs;
            samples[2][i]=probe.geometryMs;
            auto path=temp.path/(std::to_string(round*20+i)+".rad3d");
            start=Clock::now();
            recovery::saveCheckpoint(d,path);
            samples[4][i]=elapsed(start);
            auto restored=recovery::openCheckpoint(path);
            if (restored.revision()!=d.revision() || restored.documentId()!=d.documentId() ||
                restored.featureHistory().list.size()!=size_t(count) ||
                !sameIds(probe.affected,{1,2}) || !near(restored.get(cube).solid.center().x,101) ||
                !near(restored.get(plate).solid.metrics().volume_mm3,280*(edit.extent+.3)))
                throw std::runtime_error("History or checkpoint mismatch");
            rusage usage{};
            if (getrusage(RUSAGE_SELF,&usage)) throw std::runtime_error("No RSS measurement");
            sequence[i]=elapsed(cycle);
            total+=sequence[i];
            samples[5][i]=usage.ru_maxrss/1024.;
#ifdef __APPLE__
            samples[5][i]/=1024.;
#endif
        }
        std::ranges::sort(sequence);
        std::cout<<"features="<<count<<" round="<<round<<" sequence n=20 p50="<<sequence[9]
                 <<" p95="<<sequence[18]<<" max="<<sequence.back()<<" opsPerSecond="<<20000/total<<std::endl;
        for (size_t j=0;j<names.size();++j) {
            auto& values=samples[j];
            std::ranges::sort(values);
            std::cout<<"features="<<count<<" round="<<round<<" "<<names[j]<<" n=20 p50="<<values[9]
                     <<" p95="<<values[18]<<" max="<<values.back()<<std::endl;
            if (!(values[j==5?19:18]<=limits[j])) passedBudget=false;
        }
    }
    if (!passedBudget) throw std::runtime_error("History budget exceeded");
}
#endif

void verifyReplay() {
    for (auto kind:{ToolKind::Chamfer,ToolKind::Fillet,ToolKind::RotateEdge}) {
        Document base;
        int id=base.add(L"Block",Solid::box(10,10,10));
        ToolParams tool;
        tool.kind=kind;
        tool.value=.5;
        tool.elements={1};
        base.applyToolFeature(id,tool);
        auto edit=base.feature(1);
        edit.edgeRefs.clear();
        edit.tool.value=.6;
        auto scope=base.scope();
        refs::Replay plan;
        std::string error;
        check(!plan.update(base,edit,error) && !base.updateFeature(1,edit,error) &&
              base.scope()==scope && !base.feature(1).broken && !base.feature(1).edgeRefs.empty(),
              "C: local edge number alone cannot authorize replay");
    }
    auto d=assembly(3,0,1);
    const auto slots=d.feature(4).outputBodies;
    const auto halves=d.feature(5).outputBodies;
    auto change=d.feature(4);
    change.tool.count=4;
    std::string error;
    refs::Replay trial;
    auto baseline=d.revision();
    auto steps=d.historySteps();
    int calls=0;
    trial.cancelled=[&]{return ++calls==5;};
    check(!trial.update(d,change,error) && error=="Replay cancelled","C: cancel after private prefix");
    trial.cancelled={};
    trial.byteLimit=1;
    check(!trial.update(d,change,error) && error=="Replay memory budget exhausted" &&
          d.revision()==baseline && d.historySteps()==steps && !d.featureHistory().needsRebuild &&
          d.feature(4).outputBodies==slots,"C: budget and cancellation leave no partial state");
    trial.byteLimit=SIZE_MAX;
    auto apply=[&](const Feature& edit,std::vector<int> expected){
        auto rev=d.revision();
        if (!trial.update(d,edit,error)) throw std::runtime_error("C replay: "+error);
        check(d.revision()==rev+1 && sameIds(trial.affected,expected),"C: one revision and exact closure");
    };
    apply(change,{4});
    check(d.feature(5).outputBodies==halves && d.feature(4).outputBodies.size()==3 &&
          std::equal(slots.begin(),slots.end(),d.feature(4).outputBodies.begin()),"C: retained output IDs");
    compareAssembly(d,4,0,1);
    auto reduced=d;
    auto smaller=d.feature(4);
    smaller.tool.count=3;
    int retired=d.feature(4).resultBodyId;
    check(trial.update(reduced,smaller,error) && reduced.feature(4).outputBodies==slots &&
          trial.update(reduced,change,error) && reduced.feature(4).resultBodyId>retired,
          "C: shrink and regrow never resurrects retired slots");
    d.undo();
    apply(change,{4});
    check(retired!=d.feature(4).resultBodyId,"C: discarded branch never reused");
    change=d.feature(5);
    change.tool.value=10;
    apply(change,{5});
    compareAssembly(d,4,10,1);
    TempDir temp;
    auto path=temp.path/"assembly.rad3d";
    files::save(d,path);
    d=files::open(path);
    change=d.feature(6);
    change.tool.vector.x=6;
    apply(change,{6,7});
    compareAssembly(d,4,10,6);
    baseline=d.revision();
    calls=0;
    trial.cancelled=[&]{if (++calls==5) d.rename(1,L"Concurrent"); return false;};
    check(!trial.update(d,change,error) && error=="Stale replay baseline" &&
          d.revision()==baseline+1 && d.get(1).name==L"Concurrent","C: concurrent change wins");
}

void verifyGraphRejections() {
    Document doc;
    int seed=doc.add(L"Base",Solid::box(2,2,2));
    ToolParams array;
    array.kind=ToolKind::Linear;
    array.count=4;
    array.vector={4,0,0};
    const int last=doc.applyToolFeature(seed,array);
    ToolParams move;
    move.kind=ToolKind::Move;
    move.vector={0,0,1};
    doc.applyToolFeature(last,move);
    const auto graph=doc.dependencyGraph();
    check(graph.inputs==std::vector<BodyUse>{{seed,0,1},{last,1,2}},
          "each read identifies its last upstream writer");
    const auto revision=doc.revision();
    refs::Replay shrink;
    auto smaller=doc.feature(1);
    smaller.tool.count=3;
    const auto oldSteps=doc.historySteps();
    std::string reason;
    check(!shrink.update(doc,smaller,reason) && shrink.failed==2 && doc.revision()==revision &&
          !doc.feature(2).broken && doc.feature(1).resultBodyId==last && doc.historySteps()==oldSteps,
          "C: removing a consumed slot rejects its dependent move without publishing");
    auto reject=[&](auto mutate,const char* label){
        auto history=doc.featureHistory();
        mutate(history.list);
        bool refused=false;
        try {doc.setFeatureHistory(history);} catch (const std::invalid_argument&) {refused=true;}
        check(refused && doc.scope()==graph.scope && doc.dependencyGraph().inputs==graph.inputs,label);
    };
    reject([](auto& fs){fs[1].id=fs[0].id;},"duplicate feature id");
    reject([](auto& fs){fs[1].targetBodyId=999;},"dangling target");
    reject([](auto& fs){std::swap(fs[0],fs[1]);},"forward reference");
    reject([&](auto& fs){fs[0].targetBodyId=last;},"self cycle");
    reject([](auto& fs){std::swap(fs[0].outputBodies[0],fs[0].outputBodies[1]);},"permuted array slots");
    reject([](auto& fs){fs[0].outputBodies.pop_back();},"missing array slot");
    TempDir t;
    files::save(doc,t.path/"slots.rad3d");
    auto saved=files::open(t.path/"slots.rad3d");
    check(saved.feature(1).outputBodies==std::vector<int>({2,3,4}) && saved.dependencyGraph().inputs==graph.inputs,
          "array slots and writer versions round-trip");

}

void verifyFeatureGraph() {
    Document doc;
    SketchFeatureRequest extrude;
    extrude.sketch = rectSketch(0, {0, 0}, {20, 20});
    extrude.operation = FeatureOp::NewBody;
    extrude.form = 0;
    extrude.extent = 10;
    extrude.name = L"方块";
    const int body = doc.applySketchFeature(extrude);

    ToolParams fillet;
    fillet.kind = ToolKind::Fillet;
    fillet.value = 2;
    fillet.count = 2;
    fillet.axis = 2;
    const int edge = verticalEdge(doc.get(body).solid, 0, 0, 10);
    check(edge > 0, "dependency fixture: vertical edge available for fillet");
    {
        Document block=doc;
        fillet.elements={edge,verticalEdge(doc.get(body).solid,20,20,10)};
        block.applyToolFeature(body,fillet);
        auto invalid=block.feature(2);
        invalid.tool.value=1000;
        std::string reason;
        check(!block.updateFeature(2,invalid,reason),"repair: multi-edge diagnostic");
        auto inputs=block.repairInputs();
        check(inputs.size()==2 && &inputs[0].snapshot->upstream()==&inputs[1].snapshot->upstream(),
              "repair: all input slots share one upstream document");
        for (size_t i=0;i<2;++i) {
            auto& opts=inputs[i].options;
            check(std::ranges::count(opts,"duplicate_input",&Document::RepairOption::exclusion)==1 &&
                  std::ranges::find(opts,fillet.elements[1-i],&Document::RepairOption::index)->exclusion=="duplicate_input",
                  "repair: each slot excludes the occupied edge");
        }
    }
    fillet.elements = {edge};
    doc.applyToolFeature(body, fillet);

    SketchFeatureRequest cut;
    cut.sketch = circleSketch(10, {10, 10}, 3);
    cut.operation = FeatureOp::ThroughCut;
    cut.targetBodyId = body;
    cut.name = L"通孔";
    doc.applySketchFeature(cut);

    Sketch independent;
    independent.name = L"独立草图";
    independent.plane = Plane::base(0);
    independent.profiles = {Profile::circle({40, 10}, 2)};
    const int extraSketch = doc.putSketch(independent, true);

    const DependencyGraph graph = doc.dependencyGraph();
    check(graph.revision == doc.revision() &&
          graph.hasFeatureHistory && !graph.detached && !graph.needsRebuild &&
          graph.detachReason.empty(),
          "dependency graph: revision and clean history flags are reported");
    check(graph.nodes.size() == 7 && graph.edges.size() == 7,
          "dependency graph: 3 sketches + 1 body + 3 features and 7 unique edges");

    const DependencyNode* bodyNode = findNode(graph, DependencyKind::Body, body);
    check(bodyNode && bodyNode->producedByFeature == 1 && bodyNode->featureOrder == -1,
          "dependency graph: body node records first producing feature");
    const DependencyNode* sketch1 = findNode(graph, DependencyKind::Sketch, 1);
    const DependencyNode* sketch2 = findNode(graph, DependencyKind::Sketch, 2);
    const DependencyNode* extra = findNode(graph, DependencyKind::Sketch, extraSketch);
    check(sketch1 && sketch1->producedByFeature == 1 &&
          sketch2 && sketch2->producedByFeature == 3 &&
          extra && extra->producedByFeature == 0,
          "dependency graph: feature-created sketches record their producer; independent sketch keeps zero");
    const DependencyNode* feature1 = findNode(graph, DependencyKind::Feature, 1);
    const DependencyNode* feature2 = findNode(graph, DependencyKind::Feature, 2);
    const DependencyNode* feature3 = findNode(graph, DependencyKind::Feature, 3);
    check(feature1 && feature1->featureOrder == 0 && !feature1->broken &&
          feature2 && feature2->featureOrder == 1 && !feature2->broken &&
          feature3 && feature3->featureOrder == 2 && !feature3->broken,
          "dependency graph: feature nodes keep replay order and clean diagnostics");
    check(countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, 1,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 2, DependencyKind::Body, body,
                     DependencyRelation::TargetsBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 2, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Sketch, 2,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Body, body,
                     DependencyRelation::TargetsBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1,
          "dependency graph: uses-sketch, target-body and produced-body edges match the recipe");
    check(sameIds(graph.affectedFeatures(DependencyKind::Sketch, 1), {1, 2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Sketch, 2), {3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Sketch, extraSketch), {}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Body, body), {2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature, 2), {2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature, 3), {3}),
          "dependency graph: transitive affected-feature query covers sketch, body and feature starts");

    TempDir temp;
    const files::Path file = temp.path / "dependencies.rad3d";
    files::save(doc, file);
    Document reopened = files::open(file);
    const DependencyGraph reopenedGraph = reopened.dependencyGraph();
    check(reopenedGraph.nodes.size() == graph.nodes.size() &&
          reopenedGraph.edges.size() == graph.edges.size() &&
          findNode(reopenedGraph, DependencyKind::Body, body) &&
          findNode(reopenedGraph, DependencyKind::Body, body)->producedByFeature == 1 &&
          countEdges(reopenedGraph, DependencyKind::Feature, 3, DependencyKind::Sketch, 2,
                     DependencyRelation::UsesSketch) == 1,
          "dependency graph: saved project reopens with the same nodes, order and edges");

    // Pending edit and failed rebuild are visible diagnostics without mutating
    // the graph query itself.
    Sketch edited = doc.sketch(1);
    edited.profiles[0] = Profile::rectangle({0, 0}, {30, 20});
    doc.putSketch(edited);
    const DependencyGraph pending = doc.dependencyGraph();
    check(pending.revision == doc.revision() &&
          pending.needsRebuild && !pending.detached &&
          pending.nodes.size() == graph.nodes.size(),
          "dependency graph: pending sketch edit sets needsRebuild without dropping edges");

    auto verifyRefusal=[&](const Document& source,const char* label) {
        const auto archive=temp.path/(std::string(label)+".rad3d");
        const auto target=temp.path/"denied.rad3d";
        files::saveDiagnosticCopy(source,archive);
        const auto bytes=[&]() {
            std::ifstream stream(archive,std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream),{});
        };
        const auto before=bytes();
        auto* live=rad3d_open_project(archive.string().c_str());
        check(live && !rad3d_save_independent_project(live,target.string().c_str()) &&
              std::string(rad3d_last_error()).find(source.featureHistory().needsRebuild ?
                  "待重建" : "Broken feature #2")!=std::string::npos &&
              !before.empty() && before==bytes() &&
              !std::filesystem::exists(target) && source.documentId()!=rad3d_document_id(live) &&
              source.revision()==rad3d_revision(live),label);
        rad3d_session_destroy(live);
    };
    verifyRefusal(doc,"pending copy blocked without creating target");
    Feature badFillet = doc.feature(2);
    badFillet.tool.value = 1000;
    std::string error;
    check(!doc.updateFeature(2, badFillet, error) && !error.empty(),
          "dependency fixture: oversized fillet rebuild fails and stores broken feature");
    verifyRefusal(doc,"failed rebuild copy blocked without creating target");
    Document diagnostic=doc;
    auto history=diagnostic.featureHistory();
    history.needsRebuild=false;
    diagnostic.setFeatureHistory(history);
    verifyRefusal(diagnostic,"broken feature alone blocks copy without touching either path");
    const DependencyGraph broken = doc.dependencyGraph();
    const DependencyNode* brokenNode = findNode(broken, DependencyKind::Feature, 2);
    const DependencyNode* stillFeature3 = findNode(broken, DependencyKind::Feature, 3);
    check(brokenNode && brokenNode->broken && brokenNode->error == doc.feature(2).error &&
          !brokenNode->error.empty() &&
          stillFeature3 && !stillFeature3->broken &&
          findNode(broken, DependencyKind::Feature, 1) &&
          !findNode(broken, DependencyKind::Feature, 1)->broken &&
          broken.needsRebuild,
          "dependency graph: broken feature exposes its id, UTF-8 error and leaves later feature unflagged");
}

void verifyBodyInputs() {
    Document doc;
    const int datum=doc.add(L"Datum",Solid::box(20,20,4));
    const int moving=doc.add(L"Moving",Solid::box(2,2,2,{30,0,0}));
    ToolParams align;
    align.kind=ToolKind::Align;
    align.axis=0;
    align.elements={datum};
    doc.applyToolFeature(moving,align);
    ToolParams move;
    move.kind=ToolKind::Move;
    move.vector={1,0,0};
    doc.applyToolFeature(moving,move);
    const auto revision=doc.revision();
    auto graph=doc.dependencyGraph();
    check(sameIds(graph.affectedFeatures(DependencyKind::Body,datum),{1,2}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature,2),{2}),
          "alignment consumes the reference body and propagates only downstream");
    const auto* original=findNode(graph,DependencyKind::Body,moving);
    check(original && original->producedByFeature==0 && doc.revision()==revision,
          "the first in-place edit did not create the base body");

    SketchFeatureRequest raised;
    raised.name=L"Supported boss";
    raised.sketch=rectSketch(4,{2,2},{6,6});
    for (const auto& face:doc.get(datum).solid.planarFaceFingerprints()) {
        if (face.normal.z<0.99) continue;
        raised.sketch.plane={face.planeOrigin,face.normal,face.right};
        raised.sketch.support.body=datum;
        raised.sketch.support.face=face.index;
    }
    raised.extent=3;
    const int boss=doc.applySketchFeature(raised);
    doc.applyToolFeature(boss,move);
    TempDir temp;
    const auto file=temp.path/"body-inputs.rad3d";
    files::save(doc,file);
    for (const auto& snapshot:{doc.dependencyGraph(),files::open(file).dependencyGraph()}) {
        check(sameIds(snapshot.affectedFeatures(DependencyKind::Body,datum),{1,2,3,4}) &&
              sameIds(snapshot.affectedFeatures(DependencyKind::Body,moving),{1,2}) &&
              sameIds(snapshot.affectedFeatures(DependencyKind::Body,boss),{4}),
              "support body drives the separate extrusion, without coupling sibling branches");
    }
}

void verifyMultipleOutputs() {
    for (auto kind : {ToolKind::Linear,ToolKind::Circular,ToolKind::Split}) {
        Document doc;
        const int seed=doc.add(L"Seed",Solid::box(10,10,10,{20,0,0}));
        ToolParams op;
        op.kind=kind;
        op.count=4;
        if (kind==ToolKind::Linear) op.vector={20,0,0};
        if (kind==ToolKind::Circular) op.value=1;
        if (kind==ToolKind::Split) op.value=1;
        const int last=doc.applyToolFeature(seed,op);
        const int first=kind==ToolKind::Split ? seed : seed+1;
        ToolParams move;
        move.kind=ToolKind::Move;
        move.vector={0,0,1};
        doc.applyToolFeature(first,move);
        doc.applyToolFeature(last,move);
        const auto graph=doc.dependencyGraph();
        check(sameIds(graph.affectedFeatures(DependencyKind::Feature,1),{1,2,3}),
              "both ends of the output set propagate changes to their own consumers");
        for (const auto& body:doc.bodies()) {
            const auto* node=findNode(graph,DependencyKind::Body,body.id);
            check(node && node->producedByFeature==(body.id==seed ? 0 : 1) &&
                  countEdges(graph,DependencyKind::Feature,1,DependencyKind::Body,body.id,
                             DependencyRelation::ProducesBody)==(body.id>=first ? 1 : 0),
                  "split rewrites the source, arrays produce only copies, original identity stays intact");
        }
    }
}

void verifyLoftEdgesAndEmptyGraph() {
    Document empty;
    const DependencyGraph none = empty.dependencyGraph();
    check(!none.hasFeatureHistory && none.nodes.empty() && none.edges.empty(),
          "dependency graph: empty document returns an empty read-only graph");

    Document doc;
    Sketch a = circleSketch(0, {0, 0}, 5);
    a.name = L"截面 A";
    Sketch b = circleSketch(10, {0, 0}, 5);
    b.name = L"截面 B";
    const int idA = doc.putSketch(a, true);
    const int idB = doc.putSketch(b, true);
    const int body = doc.applyLoftFeature(idA, 0, idB, 0);
    const DependencyGraph graph = doc.dependencyGraph();
    const DependencyNode* loft = findNode(graph, DependencyKind::Feature, 1);
    check(loft && loft->featureOrder == 0 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, idA,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, idB,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          near(doc.get(body).solid.metrics().volume_mm3, 250 * kPi, 0.1),
          "dependency graph: loft has two sketch inputs and one produced-body edge");
}

void verifyDependencyCAbi() {
    rad3d_session* base = rad3d_session_create();
    check(base != nullptr, "dependency C ABI: session created");
    rad3d_edit edit{};
    edit.operation = R3_NEW;
    edit.profile = 0;
    edit.plane = 0;
    edit.amount = 10;
    const double data[4] = {0, 0, 20, 10};
    rad3d_session* session = rad3d_edit_next(base, rad3d_revision(base), edit, data, 4);
    check(session != nullptr, "dependency C ABI: extrusion session created");
    if (!session) {
        rad3d_session_destroy(base);
        return;
    }
    rapidjson::Document snapshot;
    snapshot.Parse(rad3d_sketches_json(session));
    auto& input=snapshot[0];
    const std::string side=input["profiles"][0]["chain"][0]["elementId"].GetString();
    input.AddMember("action","reshape",snapshot.GetAllocator());
    rapidjson::StringBuffer payload;
    rapidjson::Writer<rapidjson::StringBuffer> writer(payload);
    input.Accept(writer);
    auto* updated=rad3d_sketch_next(session,rad3d_revision(session),payload.GetString());
    rapidjson::Document result;
    if (updated) result.Parse(rad3d_sketches_json(updated));
    check(updated && result[0]["profiles"][0]["chain"][0]["elementId"].GetString()==side,
          "C ABI preserves element IDs through the sketch command payload");
    rad3d_session_destroy(updated);
    const char* text = rad3d_dependencies_json(session);
    rapidjson::Document json;
    if (text) json.Parse(text);
    check(text && !json.HasParseError() && json.IsObject() &&
          json.HasMember("revision") && json["revision"].IsUint64() &&
          json["revision"].GetUint64() == rad3d_revision(session) &&
          json.HasMember("hasFeatureHistory") && json["hasFeatureHistory"].IsBool() &&
          json["hasFeatureHistory"].GetBool() &&
          json.HasMember("detached") && !json["detached"].GetBool() &&
          json.HasMember("needsRebuild") && json["needsRebuild"].IsBool() &&
          json.HasMember("nodes") && json["nodes"].IsArray() &&
          json["nodes"].Size() == 3 &&
          json.HasMember("edges") && json["edges"].IsArray() &&
          json["edges"].Size() == 2,
          "dependency C ABI: JSON reports one sketch/body/feature node and two edges");
    if (json.IsObject() && json.HasMember("nodes") && json["nodes"].IsArray() &&
        json["nodes"].Size() == 3) {
        bool foundFeature = false, foundBody = false, foundSketch = false;
        for (const auto& node : json["nodes"].GetArray()) {
            if (!node.IsObject() || !node.HasMember("kind") || !node["kind"].IsString()) continue;
            const std::string kind = node["kind"].GetString();
            if (kind == "feature")
                foundFeature = node["id"].GetInt() == 1 &&
                    node["featureOrder"].GetInt() == 0 &&
                    !node["broken"].GetBool() && std::string(node["error"].GetString()).empty();
            else if (kind == "body")
                foundBody = node["id"].GetInt() == 1 &&
                    node["producedByFeature"].GetInt() == 1;
            else if (kind == "sketch")
                foundSketch = node["id"].GetInt() == 1 &&
                    node["producedByFeature"].GetInt() == 1;
        }
        check(foundFeature && foundBody && foundSketch,
              "dependency C ABI: node kinds/ids/order/producer/diagnostics are encoded");
    } else {
        check(false, "dependency C ABI: node shape parseable");
    }
    if (json.IsObject() && json.HasMember("edges") && json["edges"].IsArray()) {
        bool uses = false, produces = false;
        for (const auto& edge : json["edges"].GetArray()) {
            if (!edge.IsObject()) continue;
            const std::string relation = edge["relation"].GetString();
            if (relation == "uses_sketch" && edge["fromId"].GetInt() == 1 &&
                edge["toId"].GetInt() == 1) uses = true;
            if (relation == "produces_body" && edge["fromId"].GetInt() == 1 &&
                edge["toId"].GetInt() == 1) produces = true;
        }
        check(uses && produces,
              "dependency C ABI: uses_sketch and produces_body edges are encoded");
    }
    check(rad3d_dependencies_json(nullptr) == nullptr &&
          std::string(rad3d_last_error()).find("依赖图") != std::string::npos,
          "dependency C ABI: null session is rejected with an error");
    const char* again = rad3d_dependencies_json(session);
    check(again != nullptr && std::string(rad3d_last_error()).empty(),
          "dependency C ABI: successful call clears the previous error");
    const char* fromSketch = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_SKETCH, 1);
    const std::string sketchAffected = fromSketch ? fromSketch : "";
    const char* fromFeature = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_FEATURE, 1);
    const std::string featureAffected = fromFeature ? fromFeature : "";
    const char* fromBody = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_BODY, 1);
    const std::string bodyAffected = fromBody ? fromBody : "";
    check(sketchAffected == "[1]" && featureAffected == "[1]" && bodyAffected == "[]",
          "dependency C ABI: affected-feature query returns replay-ordered ids for sketch/feature and empty for produced-only body");
    check(rad3d_affected_features_json(session, 99, 1) == nullptr &&
          !std::string(rad3d_last_error()).empty(),
          "dependency C ABI: invalid dependency kind is rejected");
    check(rad3d_affected_features_json(nullptr, RAD3D_DEPENDENCY_SKETCH, 1) == nullptr &&
          !std::string(rad3d_last_error()).empty(),
          "dependency C ABI: null session is rejected by affected-feature query");
    const char* finalSketch = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_SKETCH, 1);
    check(finalSketch != nullptr && std::string(rad3d_last_error()).empty(),
          "dependency C ABI: affected-feature success clears the previous error");
    TempDir temp;
    const std::string originalID=rad3d_document_id(session);
    const auto path=(temp.path/"fork.rad3d").string();
    auto* fork=rad3d_save_independent_project(session,path.c_str());
    check(fork && rad3d_document_id(fork)!=originalID &&
          rad3d_revision(fork)==rad3d_revision(session) && rad3d_can_undo(fork),
          "independent copy preserves history and revision under a fresh ID");
    const std::string forkID=rad3d_document_id(fork);
    check(!rad3d_save_independent_project(session,path.c_str()) &&
          !rad3d_save_independent_project(nullptr,path.c_str()) && !rad3d_document_id(nullptr) &&
          files::open(path).documentId()==forkID && rad3d_document_id(session)==originalID,
          "null and colliding copies never mutate either project");
    rad3d_undo(fork);
    check(rad3d_body_count(fork)==0 && rad3d_body_count(session)==1 &&
          rad3d_save_project(session,path.c_str(),0,rad3d_revision(session))!=0,
          "copy undo and stale save are isolated");
    rad3d_session_destroy(fork);
    rad3d_session_destroy(session);
    rad3d_session_destroy(base);
}

void verifyEvolution() {
    using Kind=Evolution::Kind;
    using Role=Evolution::Role;
    using Change=Evolution::Change;
    auto outer=Profile::rectangle({0,0},{80,50});
    outer.elementId=41;
    auto bore=Profile::circle({20,25},4);
    bore.elementId=42;
    const auto plate=Solid::form(Plane{},outer,Form::Extrude,6);
    auto history=[](const Solid& shape)->const Evolution& {
        const auto* value=Evolution::of(shape);
        if (!value) throw std::runtime_error("Missing operation history");
        return *value;
    };
    auto role=[](const Evolution& record,Role r,std::uint64_t element) {
        std::vector<int> ids;
        for (const auto& step:record.steps)
            if (step.output && step.role==r && step.element==element) ids.push_back(step.output);
        return ids;
    };
    Document model;
    SketchFeatureRequest base;
    base.name=L"Trace";
    base.sketch=rectSketch(0,{0,0},{80,50});
    base.extent=6;
    int id=model.applySketchFeature(base);
    const auto& extrusion=model.featureHistory().list.back();
    check(role(history(model.get(id).solid),Role::End,
               model.sketch(extrusion.sketchId).profiles.front().elementId).size()==1,
          "evolution: committed extrusion uses document-assigned profile identity");
    SketchFeatureRequest hole;
    hole.name=L"Drill";
    hole.sketch=circleSketch(6,{20,25},4);
    hole.targetBodyId=id;
    hole.operation=FeatureOp::ThroughCut;
    model.applySketchFeature(hole);
    const auto sketchId=model.featureHistory().list.back().sketchId;
    const auto profile=model.sketch(sketchId).profiles.front().elementId;
    auto traced=[&] { return role(history(model.get(id).solid),Role::Wall,profile).size()==1; };
    check(traced(),"evolution: committed hole wall uses drill source");
    std::string error;
    check(model.rebuildFeatureHistory(error) && traced(),"evolution: replay preserves drill source");
    const auto priorScope=model.scope();
    const auto floor=model.elementFloor();
    auto replacement=model.sketch(sketchId);
    replacement.profiles[0]=Profile::circle({120,25},4);
    check(!model.replaceSketch(replacement,true,error) && priorScope==model.scope() &&
          model.elementFloor()==floor && traced(),"evolution: failed replacement leaves source and allocator intact");
    replacement.profiles[0]=Profile::circle({25,25},3);
    check(model.replaceSketch(replacement,true,error),"evolution: replace hole profile");
    auto newId=model.sketch(sketchId).profiles.at(0).elementId;
    check(newId>=floor && newId!=profile &&
          role(history(model.get(id).solid),Role::Wall,newId).size()==1,
          "evolution: replacement bore source matches published identity");
    replacement=model.sketch(sketchId);
    replacement.profiles[0]=Profile::rectangle({10,10},{15,15});
    check(model.replaceSketch(replacement,true,error),"evolution: replace circular cutter with rectangle");
    const auto& rectangle=model.sketch(sketchId).profiles.front();
    check(rectangle.elementId>newId && role(history(model.get(id).solid),Role::Wall,rectangle.elementId).size()==4 &&
          std::ranges::all_of(rectangle.chain,[&](const Segment& edge){return edge.elementId>rectangle.elementId;}),
          "evolution: new profile and segments assigned before replay");
    const auto& features=model.featureHistory().list;
    check(features.front().evolution && features.back().evolution &&
          features.front().evolution->operation==Evolution::Operation::Extrusion &&
          features.back().evolution->operation==Evolution::Operation::Cut,
          "evolution: intermediate operations remain available after downstream edits");
    Document preexisting;
    base.sketch.id=preexisting.putSketch(base.sketch,true);
    base.sketch=preexisting.sketch(base.sketch.id);
    int baseBody=preexisting.applySketchFeature(base);
    base.sketch.profiles[0]=Profile::rectangle({0,0},{90,50});
    check(preexisting.replaceSketch(base.sketch,true,error),"evolution: replace pre-existing base sketch");
    const auto stable=preexisting.sketch(base.sketch.id).profiles[0].elementId;
    const auto high=preexisting.elementFloor();
    check(preexisting.rebuildFeatureHistory(error) && preexisting.elementFloor()==high &&
          preexisting.sketch(base.sketch.id).profiles[0].elementId==stable &&
          role(history(preexisting.get(baseBody).solid),Role::End,stable).size()==1,
          "evolution: second replay keeps edited base sketch identity and allocation floor");
    const auto& prism=history(plate);
    const int cap=role(prism,Role::End,41).at(0);
    check(near(plate.facePlane(cap).origin.z,6) && role(prism,Role::Wall,41).size()==4 &&
          near(plate.facePlane(role(prism,Role::Start,41).at(0)).origin.z,0),
          "evolution: extrusion births bounded by source and role");
    for (bool reverse:{false,true}) {
        std::vector<Profile> profiles{outer,bore};
        if (reverse) std::reverse(profiles.begin(),profiles.end());
        auto annulus=Solid::form(Plane{},profiles,Form::Extrude,6);
        check(role(history(annulus),Role::Wall,42).size()==1 &&
              role(history(annulus),Role::Wall,41).size()==4,
              "evolution: inner boundary has independent source in either construction order");
    }
    Plane top;
    top.origin.z=6;
    auto cutter=Solid::formThrough(top,{bore},-1,plate);
    auto cut=plate.combine(BooleanOp::Cut,cutter);
    const auto& drill=history(cut);
    const auto retained=drill.trace(Kind::Face,1,cap);
    check(retained.complete && retained.descendants.size()==1 &&
          near(cut.facePlane(retained.descendants.begin()->second).origin.z,6) &&
          role(drill,Role::Wall,42).size()==1 &&
          near(cut.metrics().volume_mm3,24000-96*kPi),
          "evolution: through cut follows translated tool wall and trimmed top");
    check(std::ranges::any_of(drill.steps,[](const auto& step){
              return step.operand==2 && step.kind==Kind::Face && step.change==Change::Deleted;
          }),"evolution: discarded tool cap explicitly deleted");
    check(std::ranges::any_of(drill.steps,[](const auto& step){
              return step.operand==1 && step.kind==Kind::Edge && step.change==Change::Kept;
          }),"evolution: unchanged edge retained");
    auto groove=plate.combine(BooleanOp::Cut,Solid::box(2,60,3,{39,-5,4}));
    Evolution partial=history(groove);
    check(partial.trace(Kind::Face,1,cap).split(),"evolution: one slot contains two distinct successors");
    auto removed=std::ranges::find_if(partial.steps,[&](const auto& step) {
        return step.kind==Kind::Face && step.operand==1 && step.source==cap && step.output;
    });
    partial.steps.erase(removed);
    check(!partial.trace(Kind::Face,1,cap).complete,"evolution: a partial slot cannot resolve as unique");
    Evolution birthOnly{Evolution::Operation::Cut,{{Kind::Face,1,1,1,2,Change::Generated}},1};
    auto born=birthOnly.trace(Kind::Face,1,1);
    check(!born.complete && !born.deleted() && born.descendants.empty(),
          "evolution: birth without survival evidence never succeeds");
    ToolParams split;
    split.kind=ToolKind::Split;
    split.axis=0;
    auto halves=plate.evaluate(split);
    const auto& separate=history(halves.at(0));
    const auto splitCap=separate.trace(Kind::Face,1,cap);
    check(&separate==&history(halves.at(1)) && splitCap.complete && splitCap.split() &&
          splitCap.descendants.size()==2 && role(separate,Role::SplitPlane,0).size()==2,
          "evolution: split maps top to both slots and records new cut faces");
    for (const auto& [slot,index]:splitCap.descendants)
        check(near(halves.at(slot-1).facePlane(index).origin.z,6),"evolution: exact split cap location");
    Evolution reversed=separate;
    std::reverse(reversed.steps.begin(),reversed.steps.end());
    check(reversed.trace(Kind::Face,1,cap).descendants==splitCap.descendants,
          "evolution: evidence traversal independent");
    std::erase_if(reversed.steps,[&](const auto& step){
        return step.slot==2 && step.kind==Kind::Face && step.source==cap;
    });
    auto unknown=reversed.trace(Kind::Face,1,cap);
    check(!unknown.complete && !unknown.deleted() && unknown.descendants.empty(),
          "evolution: missing split evidence never implies survival or deletion");
    for (double distance:{2.,-2.}) {
        ToolParams push;
        push.kind=ToolKind::PushPull;
        push.elements={cap};
        push.vector={0,0,1};
        push.value=distance;
        auto raised=plate.evaluate(push).at(0);
        const auto& trace=history(raised);
        auto moved=trace.trace(Kind::Face,1,cap);
        check(moved.complete && moved.descendants.size()==1 &&
              near(raised.facePlane(moved.descendants.begin()->second).origin.z,6+distance),
              "evolution: push cap survives prism, boolean and simplification");
        if (distance>0)
            check(std::ranges::any_of(trace.steps,[&](const auto& step){
                return step.kind==Kind::Face && step.operand==1 &&
                       trace.trace(Kind::Face,1,step.source).merged;
            }),"evolution: same-domain merge retains both source faces");
    }
    ToolParams offset;
    offset.kind=ToolKind::OffsetFaces;
    offset.elements={cap,role(prism,Role::Start,41).at(0)};
    offset.value=1;
    check(!Evolution::of(plate.evaluate(offset).front()),
          "evolution: unsupported compound offset does not expose only its last push");
    check(!Evolution::of(Solid::box(1,1,1)),"evolution: no history on unrelated base shape");
}

void verifyPersistentContract() {
    using namespace rad3d::refs;
    Document doc;
    auto profiles=rectSketch(0,{0,0},{3,4});
    profiles.profiles.push_back(Profile::circle({10,10},2));
    int sketch=doc.putSketch(profiles);
    SketchFeatureRequest request;
    request.sketch=rectSketch(0,{0,0},{100,50});
    request.name=L"Reference plate";
    request.extent=6;
    const int body=doc.applySketchFeature(request);
    TempDir tmp;
    const auto file=tmp.path/"refs.rad3d";
    files::save(doc,file);
    auto bytes=[&]() {
        std::ifstream f(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f),{});
    };
    const auto original=bytes();
    const auto scope=doc.scope();
    Snapshot snapshot(doc), cache(doc,true);
    const Intent end{Target::Plane,Role::End,Quantity::Single,1};
    const auto picked=snapshot.hits(end.target,body,end.role);
    const auto cap=snapshot.capture(doc,end,picked);
    const auto result=cache.inspect(doc,cap);
    check(result.verdict==Verdict::Unique && result.sources.size()==1 &&
          result.sources.front().producer==doc.featureHistory().list.front().id &&
          near(doc.get(body).solid.facePlane(result.indices.at(0)).origin.z,6),
          "reference: cap verified on exact solid after rebuilding reversed cache");
    auto rejects=[&](auto& view,Intent intent,const auto& hits) {
        try { (void)view.capture(doc,intent,hits); } catch (const std::invalid_argument&) { return true; }
        return false;
    };
    check(rejects(cache,end,picked),"reference: expired pick cache at same revision");
    check(rejects(snapshot,end,snapshot.hits(Target::Plane,body,Role::Start)),
          "reference: opposite role cannot satisfy intent");
    auto invalid=[&](auto change) {
        auto copy=cap;
        change(copy);
        const auto failure=cache.resolve(doc,copy);
        return failure.verdict!=Verdict::Unique && !failure.reason.empty() && failure.indices.empty();
    };
    check(invalid([](auto& r){++r.version;}),"reference: future version");
    check(invalid([](auto& r){r.instancePath={1};}),"reference: unsupported instance");
    check(invalid([](auto& r){r.target=Target::Region;}),"reference: wrong target type");
    check(invalid([](auto& r){r.members[0].origin.role=Role::Start;}),"reference: role substitution");
    check(invalid([](auto& r){++r.members[0].origin.slot;}),"reference: missing output slot");
    check(invalid([](auto& r){++r.members[0].evidence.toleranceVersion;}),"reference: unknown tolerance");
    check(invalid([](auto& r){r.members[0].evidence.direction=-1;}),"reference: wrong direction");
    check(invalid([](auto& r){r.members[0].evidence.frame.origin.x+=1;}),"reference: shifted datum");
    auto restored=doc;
    Snapshot beforeRestore(restored);
    restored.setFeatureHistory(restored.featureHistory());
    check(beforeRestore.resolve(restored,cap).verdict==Verdict::Stale &&
          restored.revision()==doc.revision(),"reference: history install invalidates cached picks");
    auto other=doc.independentCopy();
    auto reopened=files::open(file);
    check(Snapshot(other).resolve(other,cap).verdict==Verdict::Stale,
          "reference: foreign project rejected despite identical geometry");
    check(snapshot.resolve(reopened,cap).verdict==Verdict::Stale &&
          Snapshot(reopened).resolve(reopened,cap).verdict==Verdict::Unique,
          "reference: only a fresh session snapshot can resolve after reopen");
    Intent pair{Target::Region,Role::Profile,Quantity::OrderedSet,2};
    auto hits=snapshot.hits(pair.target,sketch,pair.role);
    const auto ordered=snapshot.capture(doc,pair,hits);
    hits[1]=hits[0];
    check(rejects(snapshot,pair,hits),"reference: duplicate member rejected");
    hits.pop_back();
    check(rejects(snapshot,pair,hits),"reference: incomplete pick rejected");
    auto truncated=ordered;
    truncated.members.pop_back();
    check(snapshot.resolve(doc,truncated).verdict==Verdict::Invalid,
          "reference: incomplete stored set rejected");
    check(scope==doc.scope() && doc.featureHistory().list.size()==1 && original==bytes() &&
          !original.empty(),"reference: capture, inspect and resolution are read only");
    auto feature=doc.featureHistory().list.front();
    check(result.affected==std::vector<int>{feature.id},"reference: inspect reports exact affected branch");
    std::string error;
    feature.extent=9;
    check(doc.updateFeature(feature.id,feature,error),"reference: upstream extent edit");
    const auto moved=Snapshot(doc).resolve(doc,cap);
    check(moved.verdict==Verdict::Unique &&
          near(doc.get(body).solid.facePlane(moved.indices.at(0)).origin.z,9),
          "reference: cap follows recomputed extent");
    Document diagnostic=doc;
    Snapshot prior(diagnostic);
    const auto oldHits=prior.hits(end.target,body,end.role);
    const auto oldScope=diagnostic.scope();
    feature.extent=0;
    check(!diagnostic.updateFeature(feature.id,feature,error) &&
          diagnostic.scope()==oldScope && prior.resolve(diagnostic,cap).verdict==Verdict::Stale &&
          prior.inspect(diagnostic,cap).verdict==Verdict::Stale,
          "reference: diagnostic state invalidates earlier snapshot even at equal revision");
    bool refused=false;
    try { (void)prior.capture(diagnostic,end,oldHits); }
    catch (const std::invalid_argument&) { refused=true; }
    check(refused,"reference: failed feature prevents new capture");
    auto edited=doc.sketch(sketch);
    std::reverse(edited.profiles.begin(),edited.profiles.end());
    edited.profiles.push_back(Profile::circle({20,20},1));
    doc.putSketch(edited,true);
    check(rejects(snapshot,end,picked) && snapshot.resolve(doc,cap).verdict==Verdict::Stale,
          "reference: old revision rejected");
    check(Snapshot(doc,true).resolve(doc,ordered).indices==std::vector<int>{1,0},
          "reference: stable ordered set after reorder without absorbing new contour");
    edited=doc.sketch(sketch);
    edited.profiles.erase(edited.profiles.begin());
    doc.putSketch(edited,true);
    const auto missing=Snapshot(doc).resolve(doc,ordered);
    check(missing.verdict==Verdict::Missing && missing.indices.empty(),
          "reference: one missing member rejects whole set");
}

} // namespace

void verifyRebindABI() {
    TempDir temp;
    auto path=(files::Path(RAD3D_FIXTURES)/"arch-p1.1-broken.rad3d").string();
    using Session=std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)>;
    Session source(rad3d_open_project(path.c_str()),rad3d_session_destroy);
    Session foreign(rad3d_open_project(path.c_str()),rad3d_session_destroy);
    auto s=source.get();
    const auto rev=rad3d_revision(s);
    const auto diagnostic=(temp.path/"diagnostic.rad3d").string();
    check(s && !rad3d_save_diagnostic_copy(s,diagnostic.c_str()) &&
          rad3d_save_diagnostic_copy(s,diagnostic.c_str()) &&
          rad3d_save_checkpoint(s,(temp.path/"invalid.rad3d").string().c_str()),
          "ABI: diagnostic must be new and cannot checkpoint");
    Session detached(rad3d_open_project(diagnostic.c_str()),rad3d_session_destroy);
    check(detached && std::string(rad3d_document_id(detached.get()))!=rad3d_document_id(s) &&
          rad3d_reference_diagnosis_json(detached.get()),"ABI: independent diagnostic retains root cause");
    const auto* json=rad3d_reference_diagnosis_json(s);
    check(s && foreign && json,"ABI: open diagnostic");
    rapidjson::Document d;
    d.Parse(json);
    check(d.IsObject() && d["version"]==1 && d["inputs"].Size()==1 &&
          d["inputs"][0]["feature"]==2 && d["inputs"][0]["options"].Size()==12,
          "ABI: all upstream block edges");
    auto& option=d["inputs"][0]["options"][5];
    check(option["anchor"].Size()==3 && option["exclusion"]=="","ABI: explicit anchor");
    auto& sel=option["selection"];
    sel.AddMember("value",0.5,d.GetAllocator());
    rapidjson::StringBuffer out;
    rapidjson::Writer<rapidjson::StringBuffer> writer(out);
    sel.Accept(writer);
    const std::string valid=out.GetString();
    auto preview=[&](const std::string& text) {
        return Session(rad3d_rebind_preview(s,rev,text.c_str()),rad3d_session_destroy);
    };
    for (auto field:{"\"bogus\":1","\"slot\":0","\"value\":NaN","\"version\":2","\"index\":3"}) {
        check(!preview("{"+std::string(field)+","+valid.substr(1)) && *rad3d_last_error(),
              "ABI: reject unknown, duplicate and malformed fields");
    }
    check(!rad3d_rebind_preview(s,rev+1,valid.c_str()) && !rad3d_reference_diagnosis_json(nullptr),
          "ABI: stale revision and null diagnosis");
    sel["index"].SetInt(d["inputs"][0]["options"][6]["selection"]["index"].GetInt());
    out.Clear();
    writer.Reset(out);
    sel.Accept(writer);
    check(!preview(out.GetString()),"ABI: substituted index cannot inherit an option token");
    auto old=preview(valid);
    check(old && !preview("{}") && !rad3d_apply_rebind(s,old.get()),"ABI: failed retry expires previous preview");
    check(!rad3d_rebind_preview(old.get(),rev,"{}") && !rad3d_apply_rebind(s,old.get()),
          "ABI: cannot revive a superseded preview by using it as source");
    auto changed=preview(valid);
    check(changed && !rad3d_undo(changed.get()) && !rad3d_apply_rebind(s,changed.get()),
          "ABI: modified preview refused");
    auto next=preview(valid);
    auto file=(temp.path/"model.rad3d").string(),step=(temp.path/"model.step").string();
    check(next && rad3d_save_project(next.get(),file.c_str(),1,0) &&
          rad3d_export(next.get(),step.c_str(),1) && !std::filesystem::exists(file) &&
          !std::filesystem::exists(step),"ABI: unpublished preview");
    auto other=rad3d_reference_diagnosis_json(foreign.get());
    check(other && !rad3d_rebind_preview(foreign.get(),rev,valid.c_str()) &&
          !rad3d_apply_rebind(foreign.get(),next.get()) && rad3d_revision(s)==rev,
          "ABI: reject foreign preview and confirm");
    check(rad3d_apply_rebind(s,next.get())==1 && !rad3d_apply_rebind(s,next.get()) &&
          rad3d_revision(s)==rev+1 && !rad3d_reference_diagnosis_json(s),"ABI: single commit");
    check(!rad3d_undo(s) && rad3d_reference_diagnosis_json(s) && !preview(valid) &&
          !rad3d_redo(s) && !rad3d_save_project(s,file.c_str(),1,0) &&
          !rad3d_export(s,step.c_str(),1),"ABI: undo, stale selection, redo, deliver");
    auto cp=(temp.path/"checkpoint.rad3d").string();
    auto side=temp.path/"checkpoint.json";
    auto disk=rad3d_revision(s);
    check(!rad3d_save_checkpoint(s,cp.c_str()) && rad3d_save_checkpoint(s,cp.c_str()) &&
          rad3d_save_diagnostic_copy(s,(temp.path/"healthy.rad3d").string().c_str()),"ABI: immutable checkpoint");
    Session restored(rad3d_open_checkpoint(cp.c_str(),file.c_str(),0),rad3d_session_destroy);
    check(restored && rad3d_revision(restored.get())==disk &&
          std::string(rad3d_document_id(restored.get()))==rad3d_document_id(s),
          "ABI: baseline-verified recovery");
    Session unbound(rad3d_open_checkpoint(cp.c_str(),nullptr,0),rad3d_session_destroy);
    auto original=files::inspect(file);
    check(unbound && rad3d_save_project(unbound.get(),file.c_str(),0,disk) &&
          files::inspect(file).saveId==original.saveId,"ABI: unbound checkpoint has no overwrite authority");
    auto missing=(temp.path/"removed.rad3d").string();
    check(rad3d_save_project(s,missing.c_str(),0,disk) && !std::filesystem::exists(missing),
          "ABI: an update cannot recreate a removed target");
    check(!rad3d_save_project(s,file.c_str(),0,disk) &&
          !rad3d_open_checkpoint(cp.c_str(),file.c_str(),0) &&
          rad3d_save_project(restored.get(),file.c_str(),0,disk) &&
          rad3d_revision(s)==disk,"ABI: new saveId invalidates same-revision branch");
    auto wrong=(temp.path/"other.rad3d").string();
    check(!rad3d_save_checkpoint(s,wrong.c_str()),"ABI: checkpoint of new baseline");
    auto swapped=temp.path/"other.json";
    std::filesystem::copy_file(swapped,side,std::filesystem::copy_options::overwrite_existing);
    check(!rad3d_open_checkpoint(cp.c_str(),file.c_str(),0) &&
          !rad3d_open_checkpoint(cp.c_str(),nullptr,0),"ABI: same-revision swapped sidecar rejected");
    std::filesystem::remove(side);
    Session fork(rad3d_open_checkpoint(cp.c_str(),nullptr,1),rad3d_session_destroy);
    check(!rad3d_open_checkpoint(cp.c_str(),nullptr,0) && fork &&
          std::string(rad3d_document_id(fork.get()))!=rad3d_document_id(s) &&
          !rad3d_undo(s) && !rad3d_redo(s),"ABI: missing sidecar only permits independent recovery");

}

// Generate current fixtures from modeling commands, never by rewriting a legacy archive.
void generateCurrentFixtures(const files::Path& root) {
    std::filesystem::create_directories(root/"v23");
    files::SaveOptions create;
    create.mustNotExist=true;
    for (bool broken:{false,true}) {
        Document doc;
        SketchFeatureRequest base;
        base.sketch=rectSketch(0,{0,0},broken?UV{20,20}:UV{80,50});
        base.name=broken?L"方块":L"草图拉伸";
        base.operation=FeatureOp::NewBody;
        base.extent=broken?10:6;
        base.regions={0};
        int id=doc.applySketchFeature(base);
        ToolParams round;
        round.kind=ToolKind::Fillet;
        round.value=broken?2:3;
        if (broken) round.elements={verticalEdge(doc.get(id).solid,0,0,10)};
        else {
            SketchFeatureRequest cut;
            cut.sketch=circleSketch(6,{40,25},5);
            cut.regions={0};
            cut.operation=FeatureOp::ThroughCut;
            cut.targetBodyId=id;
            cut.name=L"贯穿切除";
            doc.applySketchFeature(cut);
            for (double x:{0.,80.}) for (double y:{0.,50.})
                round.elements.push_back(verticalEdge(doc.get(id).solid,x,y,6));
        }
        doc.applyToolFeature(id,round);
        if (broken) {
            auto bad=doc.feature(2);
            bad.tool.value=1000;
            std::string error;
            check(!doc.updateFeature(2,bad,error) && doc.feature(2).broken,"failed fillet fixture");
            files::saveDiagnosticCopy(doc,root/"arch-p1.1-broken.rad3d");
        } else files::save(doc,root/"v23/sample-a.rad3d",create);
    }
    auto s=rectSketch(0,{0,0},{80,50});
    s.name=L"约束矩形";
    s.profiles.push_back(Profile::circle({40,25},5));
    for (int i=0;i<6;++i) {
        Constraint c;
        c.id=i+1;
        c.kind=i<4?(i%2?ConstraintKind::Vertical:ConstraintKind::Horizontal):ConstraintKind::Length;
        c.edge=i%4;
        if (i>=4) c.value=i==4?80:50;
        s.constraints.push_back(c);
    }
    Document doc;
    doc.putSketch(s);
    files::save(doc,root/"v23/constrained.rad3d",create);
}

int main(int argc,char** argv) {
    try {
#if defined(__APPLE__) || defined(__linux__)
        if (argc==3 && std::string_view(argv[1])=="--faces-benchmark") {
            faceBenchmark(std::stoi(argv[2]));
            return 0;
        }
        if (argc==3 && std::string_view(argv[1])=="--history-benchmark") {
            historyBenchmark(std::stoi(argv[2]));
            return 0;
        }
#endif
        if (argc==3 && std::string_view(argv[1])=="--generate-fixtures") {
            generateCurrentFixtures(argv[2]);
            return 0;
        }
        verifyReplay();
        verifyRebindABI();
        verifyEvolution();
        verifyPersistentContract();
        verifyIdentityBranch();
        verifyDrivenRectangle();
        verifyGraphRejections();
        verifyFeatureGraph();
        verifyBodyInputs();
        verifyMultipleOutputs();
        verifyLoftEdgesAndEmptyGraph();
        verifyDependencyCAbi();
        std::cout << "PASS dependencyGraph featureNodes=3 edges=7 pending=1 broken=1 "
                     "loftInputs=2 saved=1 empty=1 cAbi=1 affected=1" << std::endl;
        std::cout << "dependencyGraph assertions=" << passed << std::endl;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
