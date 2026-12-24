#include <rad3d/c_api.h>
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>

using namespace rad3d;

namespace {
int passed=0;
void check(bool ok,const std::string& what) {
    if (!ok) throw std::runtime_error(what);
    ++passed;
    std::cout<<"PASS "<<what<<std::endl;
}
bool contains(const std::string& text,const std::string& part) {
    return text.find(part)!=std::string::npos;
}
}

void verifySketchStyle() {
    // Construction geometry is reference-only: it keeps its profile index for
    // constraints and citations, but never bounds a region or creates a hole.
    {
        Sketch sketch;
        sketch.profiles.push_back(Profile::rectangle({0,0},{40,30}));
        sketch.profiles[0].construction=true;
        sketch.profiles.push_back(Profile::circle({20,15},5));
        const auto analysis=regions::analyze(sketch.profiles);
        check(analysis.ok() && analysis.regions.size()==1 && analysis.regions[0].outer==1,
              "construction contour is excluded from region and hole analysis");
        check(analysis.parents.size()==2 && analysis.parents[0]==-3,
              "construction contour keeps its index with a reference-only parent");
        check(analysis.cell(0).empty(),"a construction contour cannot be selected as a region");
    }

    // The state cue used by the canvas: the solver's irreducible 2 translation
    // DOF are the whole-shape translation. Fully dimensioned means DOF 2.
    {
        Sketch sketch;
        sketch.id=1;
        sketch.name=L"style";
        sketch.plane=Plane::base(0);
        sketch.profiles.push_back(Profile::rectangle({0,0},{40,30}));
        for (int edge=0;edge<4;++edge) {
            Constraint constraint;
            constraint.kind=edge%2==0 ? ConstraintKind::Horizontal : ConstraintKind::Vertical;
            constraint.a.contour=0;
            constraint.edge=edge;
            const auto result=constraints::add(sketch,constraint);
            check(result.ok(),"add rectangle relation for state analysis");
        }
        for (const auto& [edge,value] : {std::pair{0,40.0},std::pair{1,30.0}}) {
            Constraint constraint;
            constraint.kind=ConstraintKind::Length;
            constraint.a.contour=0;
            constraint.edge=edge;
            constraint.value=value;
            const auto result=constraints::add(sketch,constraint);
            check(result.ok(),"add driving length for state analysis");
        }
        const auto analysis=constraints::analyze(sketch);
        check(analysis.remainingDof==2 && !analysis.overConstrained && analysis.violated.empty(),
              "fully dimensioned rectangle keeps only its 2 translation DOF");
    }

    // C ABI: construction data survives the sketch snapshot and cannot form a
    // solid; the derived analysis is exposed for the canvas state colours.
    const std::string command=R"({"action":"put","id":0,"name":"构造样式","visible":true,
        "plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},
        "profiles":[
          {"start":[0,0],"radius":0,"construction":true,"chain":[
            {"end":[80,0]},{"end":[80,50]},{"end":[0,50]},{"end":[0,0]}]},
          {"start":[10,10],"radius":4,"chain":[]}],
        "constraints":[]})";
    rad3d_session* created=nullptr;
    {
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> base(rad3d_session_create(),
                                                                             rad3d_session_destroy);
        created=rad3d_sketch_next(base.get(),rad3d_revision(base.get()),command.c_str());
        check(created!=nullptr,"put accepts a construction profile through the C ABI");
    }
    std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> session(created,rad3d_session_destroy);
    const std::string before=rad3d_sketches_json(session.get());
    check(contains(before,"\"construction\":true"),"sketch snapshot preserves the construction flag");
    check(contains(before,"\"remainingDof\":") && contains(before,"\"overConstrained\":false"),
          "sketch snapshot exposes derived definition-state diagnostics");

    const uint64_t revision=rad3d_revision(session.get());
    std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> refused(
        rad3d_sketch_form_region(session.get(),revision,1,0,0,5,0,0,0),rad3d_session_destroy);
    check(refused==nullptr,"a construction contour cannot be extruded");
    std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> formed(
        rad3d_sketch_form_region(session.get(),revision,1,0,0,5,0,0,1),rad3d_session_destroy);
    check(formed!=nullptr,"the ordinary circle next to construction geometry still extrudes");
    if (formed) {
        double volume=0;
        check(rad3d_volume_mm3(formed.get(),&volume)==0 &&
              std::abs(volume-16*std::numbers::pi*5)<1e-5,
              "construction geometry does not alter the solid's volume");
        check(contains(rad3d_sketches_json(formed.get()),"\"construction\":true"),
              "the stored sketch keeps construction after forming");
    }

    // .rad3d v21 round-trip: schema feature flag, in-memory round-trip and
    // continued exclusion from region analysis after reopening.
    Document document;
    Sketch original;
    original.name=L"构造往返";
    original.plane=Plane::base(0);
    original.profiles.push_back(Profile::rectangle({0,0},{40,30}));
    original.profiles[0].construction=true;
    original.profiles.push_back(Profile::circle({20,15},5));
    std::string reason;
    check(document.replaceSketch(original,false,reason),"document accepts a construction sketch");
    const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path=std::filesystem::temp_directory_path()/("rad3d-sketch-style-"+std::to_string(stamp)+".rad3d");
    std::error_code ignored;
    std::filesystem::remove(path,ignored);
    const auto receipt=files::save(document,path);
    const auto info=files::inspect(path);
    check(receipt.revision==document.revision() && info.valid && info.schemaVersion==21,
          "a construction sketch writes .rad3d schema v21");
    std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> mobile(
        rad3d_open_project(path.string().c_str()),rad3d_session_destroy);
    check(mobile && rad3d_body_count(mobile.get())==0 &&
          contains(rad3d_sketches_json(mobile.get()),"\"construction\":true"),
          "mobile opens a v21 sketch without bodies");
    Document reopened=files::open(path);
    check(reopened.sketches().size()==1 && reopened.sketches()[0].profiles.size()==2 &&
          reopened.sketches()[0].profiles[0].construction &&
          !reopened.sketches()[0].profiles[1].construction,
          "construction flag survives save and reopen");
    check(regions::analyze(reopened.sketches()[0].profiles).regions.size()==1,
          "reopened construction geometry is still excluded from regions");
    std::filesystem::remove(path,ignored);

    // Schema 21 combines the new construction flag with the older ellipse and
    // point flags; exercise that ordered requiredFeatures path explicitly.
    {
        Document mixed;
        Sketch sketch;
        sketch.name=L"构造与椭圆";
        sketch.plane=Plane::base(0);
        sketch.profiles.push_back(Profile::rectangle({0,0},{20,10}));
        sketch.profiles[0].construction=true;
        Profile oval;
        oval.start={60,10};
        oval.ellipse=Ellipse{8,4,0};
        sketch.profiles.push_back(oval);
        sketch.profiles.push_back(Profile::circle({120,10},3));
        std::string why;
        check(mixed.replaceSketch(sketch,false,why),"mixed construction/ellipse sketch is accepted");
        const auto mixedPath=std::filesystem::temp_directory_path()/
            ("rad3d-sketch-style-mixed-"+std::to_string(stamp)+".rad3d");
        std::filesystem::remove(mixedPath,ignored);
        files::save(mixed,mixedPath);
        const auto mixedInfo=files::inspect(mixedPath);
        check(mixedInfo.valid && mixedInfo.schemaVersion==21,
              "construction plus ellipse writes schema 21 with ordered feature flags");
        const Document loaded=files::open(mixedPath);
        check(loaded.sketches().size()==1 && loaded.sketches()[0].profiles.size()==3 &&
              loaded.sketches()[0].profiles[0].construction &&
              loaded.sketches()[0].profiles[1].ellipse.has_value() &&
              !loaded.sketches()[0].profiles[2].construction,
              "schema 21 construction plus ellipse round-trips together");
        std::filesystem::remove(mixedPath,ignored);
    }

    std::cout<<"PASS sketchStyle checks="<<passed<<std::endl;
}
