#include <rad3d/c_api.h>
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include "../core/storage/archive.hpp"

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
        check(analysis.remainingDof==2 && !analysis.overConstrained && !analysis.analysisFailed &&
                  analysis.violated.empty(),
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
    check(contains(before,"\"remainingDof\":") && contains(before,"\"overConstrained\":false") &&
              contains(before,"\"analysisFailed\":false"),
          "sketch snapshot exposes derived definition-state diagnostics including analysisFailed");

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

    // Batch movePoints: updates requested vertices in one undo step, preserves
    // untouched profiles/construction, and rejects invalid batches atomically.
    {
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> empty(rad3d_session_create(),
                                                                              rad3d_session_destroy);
        const std::string put=R"({"action":"put","id":0,"name":"批量移动","visible":true,
            "plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},
            "profiles":[
              {"start":[0,0],"radius":0,"chain":[{"end":[20,0]},{"end":[20,20]}]},
              {"start":[50,0],"radius":0,"construction":true,"chain":[{"end":[60,0]}]}],
            "constraints":[]})";
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> base(
            rad3d_sketch_next(empty.get(),rad3d_revision(empty.get()),put.c_str()),
            rad3d_session_destroy);
        check(base!=nullptr,"movePoints base sketch created");
        const std::string snapshot=rad3d_sketches_json(base.get());
        const auto idPos=snapshot.find("\"id\":");
        check(idPos!=std::string::npos,"movePoints snapshot exposes sketch id");
        const int id=std::stoi(snapshot.substr(idPos+5));
        const std::string command="{\"action\":\"movePoints\",\"id\":"+std::to_string(id)+
            ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":25,\"v\":12},"
            "{\"contour\":0,\"vertex\":2,\"u\":21,\"v\":22}]}";
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> moved(
            rad3d_sketch_next(base.get(),rad3d_revision(base.get()),command.c_str()),
            rad3d_session_destroy);
        check(moved!=nullptr,"batch movePoints accepted through C ABI");
        if (moved) {
            const std::string movedJson=rad3d_sketches_json(moved.get());
            check(contains(movedJson,"\"end\":[25.0,12.0]") && contains(movedJson,"\"end\":[21.0,22.0]"),
                  "movePoints moved both requested vertices: "+movedJson);
            check(contains(movedJson,"\"construction\":true") &&
                  contains(movedJson,"\"start\":[50.0,0.0]") && contains(movedJson,"\"end\":[60.0,0.0]"),
                  "movePoints preserved untouched construction profile");
            const std::string baseJson=rad3d_sketches_json(base.get());
            check(contains(baseJson,"\"end\":[20.0,0.0]"),
                  "movePoints left source session unchanged");
            check(rad3d_undo(moved.get())==0,"single undo on movePoints succeeds");
            const std::string undoneJson=rad3d_sketches_json(moved.get());
            check(contains(undoneJson,"\"end\":[20.0,0.0]") && contains(undoneJson,"\"end\":[20.0,20.0]"),
                  "one undo reverts all points of a single movePoints call: "+undoneJson);
        }
        const std::string badCommand="{\"action\":\"movePoints\",\"id\":"+std::to_string(id)+
            ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":99,\"v\":99},"
            "{\"contour\":0,\"vertex\":99,\"u\":99,\"v\":99}]}";
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> bad(
            rad3d_sketch_next(base.get(),rad3d_revision(base.get()),badCommand.c_str()),
            rad3d_session_destroy);
        check(bad==nullptr,"movePoints with an invalid vertex is rejected atomically");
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

    // .rad3d v22: guideIsIncircle is std::optional<bool> (explicit false for a
    // circumcircle display must also persist). Any has_value() promotes schema 22
    // with sketch-guide-v1 first; spline-era fields are gated by schema on read.
    auto readFileBytes=[](const std::filesystem::path& p) {
        std::ifstream in(p,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
    };
    auto replaceOnce=[](std::string text,const std::string& from,const std::string& to) {
        const auto at=text.find(from);
        if (at==std::string::npos) throw std::runtime_error("test pattern missing: "+from);
        text.replace(at,from.size(),to);
        return text;
    };
    auto sketchEntryKey=[](const archive::Entries& entries) {
        for (const auto& item:entries) {
            const std::string& key=item.first;
            if (key.rfind("sketches/",0)==0 && key.size()>9 &&
                key.substr(key.size()-5)==".json")
                return key;
        }
        throw std::runtime_error("sketch entry missing");
    };
    const auto schemaStamp=std::chrono::steady_clock::now().time_since_epoch().count();
    int schemaSerial=0;
    auto nextTempPath=[&](const char* tag) {
        return std::filesystem::temp_directory_path()/
            ("rad3d-schema-"+std::string(tag)+"-"+std::to_string(schemaStamp)+"-"+
             std::to_string(++schemaSerial)+".rad3d");
    };
    auto expectSchemaGate=[&](const archive::Entries& entries,const std::string& reason) {
        const auto target=nextTempPath("reject");
        {
            std::ofstream out(target,std::ios::binary);
            out<<archive::pack(entries);
        }
        std::string error;
        try { Document ignored=files::open(target); (void)ignored; }
        catch (const std::exception& e) { error=e.what(); }
        std::filesystem::remove(target,ignored);
        check(error.find(reason)!=std::string::npos,
              "schema gate rejected with ["+reason+"] (actual: "+error+")");
    };

    {
        // guideIsIncircle=false alone must still write v22 with only sketch-guide-v1.
        Document guideDoc;
        Sketch sketch;
        sketch.name=L"外接圆参考";
        sketch.plane=Plane::base(0);
        Profile square=Profile::rectangle({0,0},{20,20});
        square.guideIsIncircle=false;
        sketch.profiles.push_back(square);
        std::string why;
        check(guideDoc.replaceSketch(sketch,false,why),"guide=false sketch accepted");
        const auto path=nextTempPath("guide-only");
        std::filesystem::remove(path,ignored);
        files::save(guideDoc,path);
        const auto info=files::inspect(path);
        const auto entries=archive::unpack(readFileBytes(path));
        const std::string& manifest=entries.at("manifest.json");
        check(info.valid && info.schemaVersion==22 &&
              contains(manifest,"\"requiredFeatures\":[\"sketch-guide-v1\"]"),
              "guideIsIncircle=false alone writes schema 22 with sketch-guide-v1 first");
        const Document reopened=files::open(path);
        check(reopened.sketches().size()==1 &&
              reopened.sketches()[0].profiles[0].guideIsIncircle.has_value() &&
              !*reopened.sketches()[0].profiles[0].guideIsIncircle,
              "explicit guideIsIncircle=false survives v22 round-trip");
        std::filesystem::remove(path,ignored);

        auto forged=entries;
        forged["manifest.json"]=replaceOnce(forged.at("manifest.json"),
            "\"schemaVersion\":22","\"schemaVersion\":21");
        forged["manifest.json"]=replaceOnce(forged["manifest.json"],
            "\"requiredFeatures\":[\"sketch-guide-v1\"]",
            "\"requiredFeatures\":[\"sketch-construction-v1\"]");
        expectSchemaGate(forged,"guideIsIncircle before schema 22");
    }

    {
        // Full ordered chain: guide -> construction -> ellipse -> spline -> modes -> control4.
        Document fullDoc;
        Sketch sketch;
        sketch.name=L"组合旗标";
        sketch.plane=Plane::base(0);
        Profile square=Profile::rectangle({0,0},{40,30});
        square.construction=true;
        square.guideIsIncircle=true;
        sketch.profiles.push_back(square);
        Profile oval;
        oval.start={60,10};
        oval.ellipse=Ellipse{8,4,0.2};
        sketch.profiles.push_back(oval);
        const std::vector<UV> full={{0,-20},{5,-16},{10,-14},{15,-19},{20,-13},{25,-14},{30,-19},{35,-20}};
        Profile curve;
        curve.start=full.front();
        Segment segment;
        segment.end=full.back();
        segment.spline.assign(full.begin()+1,full.end()-1);
        segment.splineKind=SplineKind::ControlBSpline;
        curve.chain={segment};
        sketch.profiles.push_back(curve);
        std::string why;
        check(fullDoc.replaceSketch(sketch,false,why),"combined guide/construction/ellipse/control4 accepted");
        const auto path=nextTempPath("combined");
        std::filesystem::remove(path,ignored);
        files::save(fullDoc,path);
        const auto info=files::inspect(path);
        const auto entries=archive::unpack(readFileBytes(path));
        check(info.valid && info.schemaVersion==22 &&
              contains(entries.at("manifest.json"),
                  "\"requiredFeatures\":[\"sketch-guide-v1\",\"sketch-construction-v1\","
                  "\"sketch-ellipse-v1\",\"sketch-spline-v1\",\"sketch-spline-modes-v1\",\"control-bspline-v1\"]"),
              "combined features write ordered schema 22 requiredFeatures");
        const Document reopened=files::open(path);
        check(reopened.sketches().size()==1 && reopened.sketches()[0].profiles.size()==3 &&
              reopened.sketches()[0].profiles[0].guideIsIncircle.value_or(false) &&
              reopened.sketches()[0].profiles[0].construction &&
              reopened.sketches()[0].profiles[1].ellipse.has_value() &&
              reopened.sketches()[0].profiles[2].chain[0].splineKind==SplineKind::ControlBSpline,
              "combined v22 feature chain round-trips");
        std::filesystem::remove(path,ignored);
    }

    {
        // Interpolating spline knots cannot be smuggled into a schema 14 file.
        Document splineDoc;
        Sketch sketch;
        sketch.name=L"插值样条";
        sketch.plane=Plane::base(0);
        Profile curve;
        curve.start={0,0};
        Segment segment;
        segment.end={20,0};
        segment.spline={{10,5}};
        curve.chain={segment};
        sketch.profiles.push_back(curve);
        std::string why;
        check(splineDoc.replaceSketch(sketch,false,why),"interpolating spline accepted");
        const auto path=nextTempPath("interp");
        std::filesystem::remove(path,ignored);
        files::save(splineDoc,path);
        auto entries=archive::unpack(readFileBytes(path));
        check(files::inspect(path).schemaVersion==15,"interpolating spline still writes schema 15");
        std::filesystem::remove(path,ignored);
        entries["manifest.json"]=replaceOnce(entries.at("manifest.json"),
            "\"schemaVersion\":15","\"schemaVersion\":14");
        entries["manifest.json"]=replaceOnce(entries["manifest.json"],
            "\"requiredFeatures\":[\"sketch-spline-v1\"]",
            "\"requiredFeatures\":[\"advanced-solid-edits-v1\"]");
        expectSchemaGate(entries,"spline knots before schema 15");
    }

    {
        // Fit mode and handles require schema 16, tested independently.
        Document fitDoc;
        Sketch sketch;
        sketch.name=L"拟合样条";
        sketch.plane=Plane::base(0);
        Profile curve;
        curve.start={0,0};
        Segment segment;
        segment.end={20,0};
        segment.spline={{10,8}};
        segment.splineKind=SplineKind::Fit;
        segment.splineHandles={{1,1},{3,5},{8,7},{12,7},{17,5},{19,1}};
        curve.chain={segment};
        sketch.profiles.push_back(curve);
        std::string why;
        check(fitDoc.replaceSketch(sketch,false,why),"fit spline accepted");
        const auto path=nextTempPath("fit");
        std::filesystem::remove(path,ignored);
        files::save(fitDoc,path);
        auto entries=archive::unpack(readFileBytes(path));
        check(files::inspect(path).schemaVersion==16,"fit spline writes schema 16");
        std::filesystem::remove(path,ignored);
        entries["manifest.json"]=replaceOnce(entries.at("manifest.json"),
            "\"schemaVersion\":16","\"schemaVersion\":15");
        entries["manifest.json"]=replaceOnce(entries["manifest.json"],
            "\"requiredFeatures\":[\"sketch-spline-v1\",\"sketch-spline-modes-v1\"]",
            "\"requiredFeatures\":[\"sketch-spline-v1\"]");
        expectSchemaGate(entries,"fit spline before schema 16");

        auto handlesOnly=entries;
        const std::string key=sketchEntryKey(handlesOnly);
        handlesOnly[key]=replaceOnce(handlesOnly.at(key),"\"splineKind\":\"fit\",","");
        expectSchemaGate(handlesOnly,"spline handles before schema 16");
    }

    {
        // control4 requires schema 17.
        Document bDoc;
        Sketch sketch;
        sketch.name=L"控制B样条";
        sketch.plane=Plane::base(0);
        const std::vector<UV> full={{0,0},{5,4},{10,6},{15,1},{20,7},{25,6},{30,1},{35,0}};
        Profile curve;
        curve.start=full.front();
        Segment segment;
        segment.end=full.back();
        segment.spline.assign(full.begin()+1,full.end()-1);
        segment.splineKind=SplineKind::ControlBSpline;
        curve.chain={segment};
        sketch.profiles.push_back(curve);
        std::string why;
        check(bDoc.replaceSketch(sketch,false,why),"control B-spline accepted");
        const auto path=nextTempPath("control4");
        std::filesystem::remove(path,ignored);
        files::save(bDoc,path);
        auto entries=archive::unpack(readFileBytes(path));
        check(files::inspect(path).schemaVersion==17,"control B-spline writes schema 17");
        std::filesystem::remove(path,ignored);
        entries["manifest.json"]=replaceOnce(entries.at("manifest.json"),
            "\"schemaVersion\":17","\"schemaVersion\":16");
        entries["manifest.json"]=replaceOnce(entries["manifest.json"],
            "\"requiredFeatures\":[\"sketch-spline-v1\",\"sketch-spline-modes-v1\",\"control-bspline-v1\"]",
            "\"requiredFeatures\":[\"sketch-spline-v1\",\"sketch-spline-modes-v1\"]");
        expectSchemaGate(entries,"control B-spline before schema 17");
    }

    {
        // rad3d_sketches_json memoizes constraints::analyze by the serialized
        // profiles+constraints slice: repeated reads and cross-session twins
        // share results, while constraint or geometry-only edits miss the old
        // entry and match a fresh constraints::analyze.
        struct Diag { int dof; bool over; bool failed; };
        auto diagOf=[](const std::string& json,int sketchId) -> Diag {
            const std::string marker="{\"id\":"+std::to_string(sketchId)+",\"name\":";
            const size_t start=json.find(marker);
            if (start==std::string::npos) throw std::runtime_error("sketch missing in json: "+json);
            auto valueAt=[&](const char* key) -> size_t {
                const size_t pos=json.find(key,start);
                if (pos==std::string::npos) throw std::runtime_error(std::string("field missing: ")+key);
                return pos+std::char_traits<char>::length(key);
            };
            const size_t dofPos=valueAt("\"remainingDof\":");
            const size_t overPos=valueAt("\"overConstrained\":");
            const size_t failedPos=valueAt("\"analysisFailed\":");
            return {std::stoi(json.substr(dofPos)),json.compare(overPos,4,"true")==0,
                    json.compare(failedPos,4,"true")==0};
        };
        auto matches=[](const Diag& d,const constraints::Analysis& a) {
            return d.dof==a.remainingDof && d.over==a.overConstrained && d.failed==a.analysisFailed;
        };
        auto rectSketch=[](std::vector<UV> ends,bool vertical) {
            Sketch sketch;
            Profile profile;
            profile.start={0,0};
            for (const UV& end:ends) { Segment s; s.end=end; profile.chain.push_back(s); }
            sketch.profiles.push_back(profile);
            Constraint h; h.id=1; h.kind=ConstraintKind::Horizontal; h.a.contour=0; h.edge=0;
            sketch.constraints.push_back(h);
            if (vertical) {
                Constraint v; v.id=2; v.kind=ConstraintKind::Vertical; v.a.contour=0; v.edge=1;
                sketch.constraints.push_back(v);
            }
            return sketch;
        };
        using SessionPtr=std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)>;
        auto next=[&](rad3d_session* base,const std::string& command,const std::string& label) {
            SessionPtr result(rad3d_sketch_next(base,rad3d_revision(base),command.c_str()),
                              rad3d_session_destroy);
            check(result!=nullptr,label);
            return result;
        };
        const std::string rectProfiles=R"([{"start":[0,0],"radius":0,"chain":[{"end":[40,0]},{"end":[40,30]},{"end":[0,30]},{"end":[0,0]}]}])";
        const std::string hConstraints=R"([{"id":1,"kind":"horizontal","contour":0,"vertex":0,"contourB":0,"vertexB":0,"edge":0,"edgeB":0,"value":0}])";
        const std::string hvConstraints=R"([{"id":1,"kind":"horizontal","contour":0,"vertex":0,"contourB":0,"vertexB":0,"edge":0,"edgeB":0,"value":0},{"id":2,"kind":"vertical","contour":0,"vertex":0,"contourB":0,"vertexB":0,"edge":1,"edgeB":0,"value":0}])";
        auto putCommand=[](const std::string& action,int id,const std::string& name,bool visible,
                          const std::string& origin,const std::string& profiles,const std::string& constraints) {
            return std::string("{\"action\":\"")+action+"\",\"id\":"+std::to_string(id)+",\"name\":\""+name+
                "\",\"visible\":"+(visible?"true":"false")+",\"plane\":{\"origin\":"+origin+
                ",\"normal\":[0,0,1],\"right\":[1,0,0]},\"profiles\":"+profiles+",\"constraints\":"+constraints+"}";
        };
        const std::string putA=putCommand("put",0,"缓存甲",true,"[0,0,0]",rectProfiles,hConstraints);
        SessionPtr base(rad3d_session_create(),rad3d_session_destroy);
        auto s1=next(base.get(),putA,"memo: initial rectangle sketch put succeeds");
        const std::string snap1=rad3d_sketches_json(s1.get());
        const std::string snap1Again=rad3d_sketches_json(s1.get());
        check(!snap1.empty() && snap1==snap1Again,"memo: repeated snapshots are byte-identical on cache hit");
        const size_t nameA=snap1.find("\"name\":\"缓存甲\"");
        const int idA=std::stoi(snap1.substr(snap1.rfind("{\"id\":",nameA)+6));
        const Diag diagA1=diagOf(snap1,idA);
        const auto expected1=constraints::analyze(rectSketch({{40,0},{40,30},{0,30},{0,0}},false));
        check(matches(diagA1,expected1) && !diagA1.failed,"memo: cold snapshot matches direct analyze");

        const std::string putB=putCommand("put",0,"缓存乙",false,"[10,20,30]",rectProfiles,hConstraints);
        auto s2=next(s1.get(),putB,"memo: second sketch with same geometry/constraints added");
        const std::string snap2=rad3d_sketches_json(s2.get());
        const size_t nameB=snap2.find("\"name\":\"缓存乙\"");
        const int idB=std::stoi(snap2.substr(snap2.rfind("{\"id\":",nameB)+6));
        check(idB!=idA && matches(diagOf(snap2,idB),expected1) &&
                  diagOf(snap2,idA).dof==diagA1.dof,
              "memo: identical profiles/constraints share results across name/visibility/plane");

        SessionPtr freshBase(rad3d_session_create(),rad3d_session_destroy);
        auto twin=next(freshBase.get(),putA,"memo: independent session with identical sketch created");
        check(matches(diagOf(rad3d_sketches_json(twin.get()),idA),expected1),
              "memo: cross-session cache hit returns fresh-equivalent diagnostics");

        const std::string addV="{\"action\":\"constraint\",\"id\":"+std::to_string(idA)+
            ",\"constraint\":{\"id\":2,\"kind\":\"vertical\",\"contour\":0,\"vertex\":0,"+
            "\"contourB\":0,\"vertexB\":0,\"edge\":1,\"edgeB\":0,\"value\":0}}";
        auto s3=next(s2.get(),addV,"memo: vertical constraint added to sketch A");
        const std::string snap3=rad3d_sketches_json(s3.get());
        const Diag diagA2=diagOf(snap3,idA);
        const auto expected2=constraints::analyze(rectSketch({{40,0},{40,30},{0,30},{0,0}},true));
        check(matches(diagA2,expected2) && diagA2.dof<diagA1.dof,
              "memo: constraint addition misses stale entry and updates remainingDof");
        check(matches(diagOf(snap3,idB),expected1),"memo: unmodified sketch B keeps its analysis after sketch A edit");

        const std::string tiltedProfiles=R"([{"start":[0,0],"radius":0,"chain":[{"end":[40,5]},{"end":[40,30]},{"end":[0,30]},{"end":[0,0]}]}])";
        const std::string putTilted=putCommand("put",idA,"缓存甲",true,"[0,0,0]",tiltedProfiles,hvConstraints);
        auto s4=next(s3.get(),putTilted,"memo: geometry-only tilt applied while keeping constraints JSON identical");
        const std::string snap4=rad3d_sketches_json(s4.get());
        const Diag diagA3=diagOf(snap4,idA);
        const auto expected3=constraints::analyze(rectSketch({{40,5},{40,30},{0,30},{0,0}},true));
        check(matches(diagA3,expected3) && diagA3.over && !diagA2.over,
              "memo: geometry-only edit recomputes violation flags instead of reusing stale entry");

        const std::string widerProfiles=R"([{"start":[0,0],"radius":0,"chain":[{"end":[50,0]},{"end":[50,30]},{"end":[0,30]},{"end":[0,0]}]}])";
        auto s5=next(s4.get(),putCommand("put",idA,"缓存甲",true,"[0,0,0]",widerProfiles,hvConstraints),
                     "memo: consistent wider rectangle restored for persistence round-trip");
        const auto expected4=constraints::analyze(rectSketch({{50,0},{50,30},{0,30},{0,0}},true));
        check(matches(diagOf(rad3d_sketches_json(s5.get()),idA),expected4) && !expected4.overConstrained,
              "memo: restored geometry again recomputes consistent diagnostics");

        const auto savedPath=nextTempPath("memo");
        std::filesystem::remove(savedPath,ignored);
        check(rad3d_save_project(s5.get(),savedPath.string().c_str(),1,0)==0,"memo: project with cached sketches saved");
        SessionPtr reopened(rad3d_open_project(savedPath.string().c_str()),rad3d_session_destroy);
        const char* lastError=rad3d_last_error();
        const std::string openError=reopened || !lastError ? std::string() : std::string(lastError);
        std::filesystem::remove(savedPath,ignored);
        check(reopened!=nullptr,"memo: saved project reopens ("+openError+")");
        const std::string reopenedJson=rad3d_sketches_json(reopened.get());
        check(matches(diagOf(reopenedJson,idA),expected4) && matches(diagOf(reopenedJson,idB),expected1),
              "memo: reopened session returns analysis matching fresh evaluate for every sketch");
    }

    std::cout<<"PASS sketchStyle checks="<<passed<<std::endl;
}
