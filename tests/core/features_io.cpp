#include <rad3d/constraints.hpp>
#include <rad3d/c_api.h>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>
#include "archive.hpp"
#include "edit_tools.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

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
int countOf(const std::string& text,const std::string& part) {
    int count=0;
    for (size_t at=0;(at=text.find(part,at))!=std::string::npos;at+=part.size()) ++count;
    return count;
}
bool nearValue(double a,double b,double eps=1e-3) { return std::abs(a-b)<=eps; }
std::string narrow(const std::wstring& text) {
    auto bytes=files::Path(text).u8string();
    return {bytes.begin(),bytes.end()};
}
std::string readBytes(const files::Path& path) {
    std::ifstream in(path,std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read file");
    return {std::istreambuf_iterator<char>(in),{}};
}
void writeBytes(const files::Path& path,const std::string& bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
}
struct TempDir {
    files::Path path;
    TempDir() {
        auto base=std::filesystem::temp_directory_path();
        for (int attempt=0; attempt<100; ++attempt) {
            auto candidate=base/("rad3d-features-io-"+std::to_string(std::random_device{}()));
            std::error_code ec;
            if (std::filesystem::create_directories(candidate,ec) && !ec) {
                path=candidate;
                return;
            }
        }
        throw std::runtime_error("Cannot create temporary directory");
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path,ec);
    }
    TempDir(const TempDir&)=delete;
    TempDir& operator=(const TempDir&)=delete;
};
template<class F> bool rejects(F action,const std::string& needle={}) {
    try {
        action();
    } catch (const std::exception& error) {
        return needle.empty() || contains(error.what(),needle);
    }
    return false;
}

double closeTo(double actual,double expected,double eps=1e-5) {
    return std::abs(actual-expected)<=eps;
}
double totalVolume(const Document& doc) {
    double volume=0;
    for (const auto& body:doc.bodies()) volume+=body.solid.metrics().volume_mm3;
    return volume;
}
bool samePoint(Point a,Point b) {
    return a.x==b.x && a.y==b.y && a.z==b.z;
}
bool sameTool(const ToolParams& a,const ToolParams& b) {
    return a.kind==b.kind && samePoint(a.vector,b.vector) && a.axis==b.axis && a.value==b.value &&
           a.count==b.count && a.elements==b.elements && a.keep==b.keep;
}
bool sameEdgeRef(const EdgeReference& a,const EdgeReference& b) {
    return a.originalIndex==b.originalIndex && samePoint(a.midpoint,b.midpoint) && a.length==b.length &&
           samePoint(a.start,b.start) && samePoint(a.end,b.end) && a.straight==b.straight;
}
bool sameFeature(const Feature& a,const Feature& b) {
    if (a.id!=b.id || a.kind!=b.kind || a.name!=b.name || a.sketchId!=b.sketchId || a.form!=b.form ||
        a.operation!=b.operation || a.extent!=b.extent || a.reverse!=b.reverse || a.regions!=b.regions ||
        !sameTool(a.tool,b.tool) || a.edgeRefs.size()!=b.edgeRefs.size() ||
        a.targetBodyId!=b.targetBodyId || a.resultBodyId!=b.resultBodyId ||
        a.broken!=b.broken || a.error!=b.error)
        return false;
    for (size_t i=0;i<a.edgeRefs.size();++i)
        if (!sameEdgeRef(a.edgeRefs[i],b.edgeRefs[i])) return false;
    return true;
}
bool sameConstraint(const Constraint& expected,const Constraint& actual) {
    if (expected.id!=actual.id || expected.kind!=actual.kind) return false;
    if (expected.a.contour!=actual.a.contour || expected.a.vertex!=actual.a.vertex) return false;
    if (expected.b.contour!=actual.b.contour || expected.b.vertex!=actual.b.vertex) return false;
    if (expected.edge!=actual.edge || expected.edgeB!=actual.edgeB) return false;
    return std::abs(expected.value-actual.value)<=1e-12;
}

// ---- small JSON-text mutation helpers for the rejection matrix ----
// The manifest written by files.cpp is compact and deterministic, so the tests
// locate a key's value token and replace it with a deliberately bad token.
size_t valueEnd(const std::string& json,size_t start) {
    if (start>=json.size()) throw std::runtime_error("test mutation: value out of range");
    const char first=json[start];
    if (first=='"') {
        size_t i=start+1;
        while (i<json.size()) {
            if (json[i]=='\\') { i+=2; continue; }
            if (json[i]=='"') return i+1;
            ++i;
        }
        throw std::runtime_error("test mutation: unterminated string");
    }
    if (first=='{' || first=='[') {
        int depth=0;
        bool inString=false;
        size_t i=start;
        while (i<json.size()) {
            const char c=json[i];
            if (inString) {
                if (c=='\\') { i+=2; continue; }
                if (c=='"') inString=false;
            } else if (c=='"') {
                inString=true;
            } else if (c=='{' || c=='[') {
                ++depth;
            } else if (c=='}' || c==']') {
                --depth;
                if (depth==0) return i+1;
            }
            ++i;
        }
        throw std::runtime_error("test mutation: unterminated container");
    }
    size_t i=start;
    while (i<json.size() && json[i]!=',' && json[i]!='}' && json[i]!=']') ++i;
    return i;
}
size_t keyPosition(const std::string& json,const std::string& key,int occurrence) {
    const std::string needle="\""+key+"\":";
    size_t pos=0,at=std::string::npos;
    for (int i=0;i<=occurrence;++i) {
        at=json.find(needle,pos);
        if (at==std::string::npos) throw std::runtime_error("test mutation: key not found: "+key);
        pos=at+needle.size();
    }
    return pos; // start of the value token
}
std::string setKeyValue(std::string json,const std::string& key,int occurrence,const std::string& replacement) {
    const auto start=keyPosition(json,key,occurrence);
    const auto end=valueEnd(json,start);
    json.replace(start,end-start,replacement);
    return json;
}
std::string removeKeyValue(std::string json,const std::string& key,int occurrence) {
    const auto start=keyPosition(json,key,occurrence);
    const auto end=valueEnd(json,start);
    const auto keyStart=json.rfind("\""+key+"\":",start);
    size_t eraseBegin=keyStart, eraseEnd=end;
    if (eraseEnd<json.size() && json[eraseEnd]==',') ++eraseEnd;
    else if (eraseBegin>0 && json[eraseBegin-1]==',') --eraseBegin;
    json.erase(eraseBegin,eraseEnd-eraseBegin);
    return json;
}
std::string editFeaturesSection(std::string json,const std::function<std::string(std::string)>& edit) {
    const std::string marker="\"features\":[";
    const auto at=json.find(marker);
    if (at==std::string::npos) throw std::runtime_error("test mutation: features array not found");
    const auto start=at+marker.size()-1;
    const auto end=valueEnd(json,start);
    auto modified=edit(json.substr(start,end-start));
    json.replace(start,end-start,modified);
    return json;
}
std::string editNamedObject(std::string json,const std::string& key,const std::function<std::string(std::string)>& edit) {
    const std::string marker="\""+key+"\":{";
    const auto at=json.find(marker);
    if (at==std::string::npos) throw std::runtime_error("test mutation: object not found: "+key);
    const auto start=at+marker.size()-1;
    const auto end=valueEnd(json,start);
    auto modified=edit(json.substr(start,end-start));
    json.replace(start,end-start,modified);
    return json;
}

// ---- scenario: base box + extruded body + through-hole cut + fillet ----
struct Scenario {
    Document doc;
    int baseBody=0;
    int extrudedBody=0;
    int seedSketch=0;
    int extrudeSketch=0;
    int cutSketch=0;
    int filletEdge=0;
    double filletRadius=1.2345678901234567;
};

// Volume of the scenario model for an extruded height and circular hole radius.
double expectedTotal(double height,double filletRadius,double holeRadius=4.0) {
    constexpr double pi=std::numbers::pi;
    const double base=40.0*30.0*10.0 - pi*holeRadius*holeRadius*10.0;
    const double fillet=filletRadius*filletRadius*(1.0-pi/4.0)*height;
    return base + 20.0*12.0*height - fillet;
}

Scenario buildScenario() {
    Scenario s;
    s.baseBody=s.doc.add(L"底板",Solid::box(40,30,10));
    Sketch seed;
    seed.name=L"基准草图";
    seed.plane=Plane::base(0);
    seed.profiles.push_back(Profile::rectangle({0,0},{10,5}));
    seed.visible=false;
    s.seedSketch=s.doc.putSketch(seed);
    check(s.baseBody==1 && s.seedSketch==1,"scenario: base box is body 1 and the seed sketch is sketch 1");

    Plane top=Plane::base(0);
    top.origin={0,0,10};

    SketchFeatureRequest extrude;
    extrude.sketch={0,L"拉伸轮廓",top,{Profile::rectangle({10,9},{30,21})},{},false};
    extrude.operation=FeatureOp::NewBody;
    extrude.form=0;
    extrude.extent=8;
    extrude.reverse=true; // recorded for every SketchForm even when Extrude does not use it
    extrude.regions={0};
    extrude.name=L"拉伸凸台";
    s.extrudedBody=s.doc.applySketchFeature(extrude);
    check(s.extrudedBody==2 && s.doc.sketches().size()==2 && s.doc.sketches()[1].id==2,
          "scenario: extrude adds body 2 and sketch 2");

    SketchFeatureRequest hole;
    hole.sketch={0,L"切孔轮廓",top,{Profile::circle({20,15},4)},{},false};
    hole.operation=FeatureOp::ThroughCut;
    hole.form=0;
    hole.extent=0;
    hole.reverse=false; // cut along -normal, i.e. down through the base box
    hole.regions={0};
    hole.targetBodyId=s.baseBody;
    hole.name=L"切孔";
    const int cutResult=s.doc.applySketchFeature(hole);
    s.cutSketch=3;
    check(cutResult==s.baseBody && s.doc.sketches().size()==3 && s.doc.sketches()[2].id==3,
          "scenario: through cut modifies body 1 and adds sketch 3");

    const Solid& solid=s.doc.get(s.extrudedBody).solid;
    for (int i=1;i<=solid.edgeCount();++i) {
        const EdgeFingerprint fp=solid.edgeFingerprint(i);
        if (fp.straight && std::abs(fp.length-8.0)<1e-9 &&
            std::abs(fp.start.z-fp.end.z)>7.5 && std::abs(fp.start.z-fp.end.z)<8.5) {
            s.filletEdge=i;
            break;
        }
    }
    check(s.filletEdge>0,"scenario: the extruded body has a straight vertical edge to fillet");

    ToolParams fillet;
    fillet.kind=ToolKind::Fillet;
    fillet.vector={1.25,-2.5,3.75};
    fillet.axis=1;
    fillet.value=s.filletRadius;
    fillet.count=7;
    fillet.elements={s.filletEdge};
    fillet.keep=false;
    const int filletResult=s.doc.applyToolFeature(s.extrudedBody,fillet);
    check(filletResult==s.extrudedBody && s.doc.bodies().size()==2,
          "scenario: fillet modifies body 2 and records a ToolApply feature");

    const auto& history=s.doc.featureHistory();
    check(history.list.size()==3 && history.list[0].kind==FeatureKind::SketchForm &&
          history.list[1].kind==FeatureKind::SketchForm && history.list[2].kind==FeatureKind::ToolApply &&
          history.nextFeatureId==4,"scenario: three features are recorded with nextFeatureId 4");
    check(history.baseBodies.size()==1 && history.baseBodies[0].id==1 && history.baseSketches.size()==1 &&
          history.baseSketches[0].id==1 && history.baseNextId==2 && history.baseNextSketchId==2,
          "scenario: base snapshot is the pre-feature box, seed sketch, and next ids");
    check(closeTo(totalVolume(s.doc),expectedTotal(8,s.filletRadius)),
          "scenario: base minus hole plus filleted extrusion has the analytical volume");
    return s;
}

// ---- v5 fixtures: read-only migration to the current schema (v7) ----
void verifyV5Fixtures(const TempDir& temp) {
    const auto fixtures=files::Path(RAD3D_FIXTURES)/"v5";
    const auto samplePath=fixtures/"sample-a.rad3d";
    const auto constrainedPath=fixtures/"constrained.rad3d";
    const auto sampleBytes=readBytes(samplePath);
    const auto constrainedBytes=readBytes(constrainedPath);
    check(sampleBytes.size()==9000 && constrainedBytes.size()==1028,"v5 fixtures exist with 9000/1028 bytes");

    int version=0;
    auto sample=files::open(samplePath,&version);
    check(version==5,"v5 sample-a fixture opens and reports schema version 5");
    check(sample.documentId()=="002354cdac1c670c04ff084626969fc7" && sample.revision()==0,
          "v5 sample-a retains its documentId and revision");
    check(sample.bodies().size()==1 && sample.sketches().size()==2 &&
          sample.nextBodyId()==2 && sample.nextSketchId()==3,
          "v5 sample-a contains one body, two sketches, and its counters");
    check(sample.get(1).name==L"草图拉伸" && sample.get(1).visible,
          "v5 sample-a body keeps its name and visibility");
    check(closeTo(totalVolume(sample),23482.4071053,1e-6),
          "v5 sample-a body volume is 23482.4071053 mm3");
    const auto& rect=sample.sketch(1);
    check(rect.name==L"草图 1" && !rect.visible && rect.profiles.size()==1 &&
          rect.profiles[0].rectangleShape() && rect.constraints.empty() &&
          std::abs(rect.profiles[0].dimension(0)-80)<1e-9 &&
          std::abs(rect.profiles[0].dimension(1)-50)<1e-9,
          "v5 sample-a sketch 1 is a hidden 80x50 rectangle without constraints");
    const auto& circle=sample.sketch(2);
    check(circle.name==L"草图 2" && !circle.visible && circle.profiles.size()==1 &&
          circle.profiles[0].radius==5 && circle.profiles[0].start.u==40 &&
          circle.profiles[0].start.v==25 && circle.profiles[0].chain.empty() &&
          circle.constraints.empty(),
          "v5 sample-a sketch 2 is a hidden radius-5 circle at (40,25)");
    check(!sample.hasFeatureHistory() && sample.featureHistory().list.empty() &&
          sample.featureHistory().baseBodies.empty() && sample.featureHistory().baseSketches.empty(),
          "a v5 project has no feature history after opening");
    const auto sampleInfo=files::inspect(samplePath);
    check(sampleInfo.valid && sampleInfo.schemaVersion==5 && sampleInfo.documentId==sample.documentId() &&
          sampleInfo.revision==0 && sampleInfo.bytes==sampleBytes.size(),
          "inspect reports schema 5 for the v5 sample-a fixture");

    const auto sampleV7=temp.path/"fixture-sample-a-v7.rad3d";
    files::save(sample,sampleV7);
    const auto sampleV7Info=files::inspect(sampleV7);
    check(sampleV7Info.valid && sampleV7Info.schemaVersion==7 &&
          sampleV7Info.documentId==sample.documentId() && sampleV7Info.revision==0,
          "re-saving the opened v5 sample writes schema 7 with identity and revision retained");
    const auto sampleEntries=archive::unpack(readBytes(sampleV7));
    check(contains(sampleEntries.at("manifest.json"),"\"schemaVersion\":7") &&
          !contains(sampleEntries.at("manifest.json"),"\"featureHistory\""),
          "ordinary v7 sample-a manifest declares schemaVersion 7 and omits featureHistory");
    check(sampleEntries.size()==4,
          "ordinary v7 sample-a archive holds manifest + one body + two sketches only");
    auto sampleAgain=files::open(sampleV7,&version);
    check(version==7 && sampleAgain.documentId()==sample.documentId() && sampleAgain.revision()==0 &&
          sampleAgain.bodies().size()==1 && sampleAgain.sketches().size()==2 &&
          sampleAgain.get(1).color=="#4A90D9" && sampleAgain.get(1).material=="ABS",
          "migrated sample-a reopens as v7 with its identity, revision, content, and default appearance retained");
    check(closeTo(totalVolume(sampleAgain),23482.4071053,1e-6),
          "migrated sample-a keeps its body volume");
    check(sampleAgain.sketch(1).profiles.size()==1 && sampleAgain.sketch(1).profiles[0].rectangleShape() &&
          sampleAgain.sketch(2).profiles.size()==1 && sampleAgain.sketch(2).profiles[0].radius==5,
          "migrated sample-a keeps its rectangle and circle sketches");
    check(!sampleAgain.hasFeatureHistory() && sampleAgain.featureHistory().list.empty() &&
          sampleAgain.featureHistory().baseBodies.empty() && sampleAgain.featureHistory().baseSketches.empty(),
          "v5-origin sample re-saved as v7 opens with an empty feature history");

    projects::Library library(temp.path/"fixture-library");
    library.ensure();
    const auto sampleCopy=library.copy(samplePath,L"SampleCopy");
    const auto copyInfo=files::inspect(sampleCopy);
    check(copyInfo.valid && copyInfo.schemaVersion==7 && copyInfo.documentId!=sample.documentId() &&
          copyInfo.revision==0,"copying the v5 fixture writes a fresh v7 project");
    auto copied=files::open(sampleCopy,&version);
    check(version==7 && copied.documentId()==copyInfo.documentId &&
          closeTo(totalVolume(copied),23482.4071053,1e-6) && copied.sketches().size()==2 &&
          !copied.hasFeatureHistory() && copied.get(1).color=="#4A90D9" && copied.get(1).material=="ABS",
          "copied v5 content opens as v7 without a feature history and keeps default appearance");
    check(readBytes(samplePath)==sampleBytes,"copying the v5 fixture leaves the source byte-identical");

    auto constrained=files::open(constrainedPath,&version);
    check(version==5,"v5 constrained fixture opens and reports schema version 5");
    check(constrained.documentId()=="c90fb5750f6823d0e136f0c4779146d1" && constrained.revision()==0 &&
          constrained.bodies().empty() && constrained.sketches().size()==1,
          "v5 constrained retains its documentId, revision, and single sketch");
    const auto& cs=constrained.sketch(1);
    check(cs.name==L"约束矩形" && cs.visible && cs.profiles.size()==2 &&
          cs.profiles[0].chain.size()==4 && cs.profiles[0].rectangleShape() &&
          std::abs(cs.profiles[0].dimension(0)-80)<1e-9 &&
          std::abs(cs.profiles[0].dimension(1)-50)<1e-9,
          "v5 constrained profile 0 is an 80x50 rectangle");
    check(cs.profiles[1].radius==5 && cs.profiles[1].start.u==40 && cs.profiles[1].start.v==25 &&
          cs.profiles[1].chain.empty(),"v5 constrained profile 1 is a radius-5 circle at (40,25)");
    check(cs.constraints.size()==6,"v5 constrained retains six constraints");
    bool constraintsMatch=cs.constraints.size()==6;
    if (constraintsMatch) {
        const ConstraintKind kinds[6]={ConstraintKind::Horizontal,ConstraintKind::Horizontal,
            ConstraintKind::Vertical,ConstraintKind::Vertical,ConstraintKind::Length,ConstraintKind::Length};
        const int edges[6]={0,2,1,3,0,1};
        for (int i=0;i<6;++i) {
            const auto& c=cs.constraints[size_t(i)];
            constraintsMatch=constraintsMatch && c.id==i+1 && c.kind==kinds[i] &&
                c.a.contour==0 && c.edge==edges[i] && c.edgeB==0 && c.b.contour==0;
        }
        constraintsMatch=constraintsMatch && cs.constraints[4].value==80 && cs.constraints[5].value==50;
    }
    check(constraintsMatch,"v5 constrained constraints decode as H/H/V/V/Length(80)/Length(50)");
    check(constraints::check(cs).ok(),"v5 constrained sketch passes constraints::check after opening");
    check(!constrained.hasFeatureHistory() && constrained.featureHistory().list.empty(),
          "v5 constrained carries no feature history");
    const auto constrainedInfo=files::inspect(constrainedPath);
    check(constrainedInfo.valid && constrainedInfo.schemaVersion==5 &&
          constrainedInfo.documentId==constrained.documentId() && constrainedInfo.revision==0,
          "inspect reports schema 5 for the v5 constrained fixture");

    const auto constrainedV7=temp.path/"fixture-constrained-v7.rad3d";
    files::save(constrained,constrainedV7);
    const auto cInfo=files::inspect(constrainedV7);
    check(cInfo.valid && cInfo.schemaVersion==7 &&
          cInfo.documentId==constrained.documentId() && cInfo.revision==0,
          "re-saving the opened v5 constrained fixture writes schema 7 with identity and revision retained");
    auto constrainedAgain=files::open(constrainedV7,&version);
    check(version==7 && constrainedAgain.documentId()==constrained.documentId() &&
          constrainedAgain.revision()==0 && constrainedAgain.bodies().empty() &&
          constrainedAgain.sketches().size()==1,
          "migrated constrained fixture reopens as v7 with identity, revision, and counts retained");
    const auto& csAgain=constrainedAgain.sketch(1);
    check(csAgain.profiles.size()==2 && csAgain.profiles[0].rectangleShape() &&
          csAgain.profiles[0].dimension(0)==80 && csAgain.profiles[0].dimension(1)==50 &&
          csAgain.profiles[1].radius==5 && csAgain.profiles[1].start.u==40 && csAgain.profiles[1].start.v==25,
          "migrated constrained fixture keeps its rectangle and circle geometry");
    bool sameConstraints=csAgain.constraints.size()==cs.constraints.size();
    for (size_t i=0; sameConstraints && i<cs.constraints.size(); ++i)
        sameConstraints=sameConstraint(cs.constraints[i],csAgain.constraints[i]);
    check(sameConstraints,"migrated constrained fixture keeps all six constraints and values");
    check(constraints::check(csAgain).ok(),"migrated constrained sketch passes constraints::check");
    check(readBytes(samplePath)==sampleBytes && readBytes(constrainedPath)==constrainedBytes,
          "v5 fixture originals remain byte-identical after migration saves");
}

// ---- v6 fixtures: read-only compatibility, then re-save as v7 ----
void verifyV6Fixtures(const TempDir& temp) {
    const auto fixtures=files::Path(RAD3D_FIXTURES)/"v6";
    const auto samplePath=fixtures/"sample-a.rad3d";
    const auto constrainedPath=fixtures/"constrained.rad3d";
    const auto sampleBytes=readBytes(samplePath);
    const auto constrainedBytes=readBytes(constrainedPath);
    check(sampleBytes.size()==10554 && constrainedBytes.size()==1028,
          "v6 fixtures exist with 10554/1028 bytes");

    int version=0;
    auto sample=files::open(samplePath,&version);
    check(version==6,"v6 sample-a fixture opens and reports schema version 6");
    check(sample.documentId()=="941783b3223f4f0ed082ee76cc22ae57" && sample.revision()==3 &&
          sample.bodies().size()==1 && sample.sketches().size()==2 && sample.nextBodyId()==2 &&
          sample.nextSketchId()==3,
          "v6 sample-a retains its identity, revision, counters, one body, and two sketches");
    check(sample.get(1).name==L"草图拉伸" && sample.get(1).visible &&
          sample.get(1).color=="#4A90D9" && sample.get(1).material=="ABS",
          "v6 sample-a body receives the default color #4A90D9 and material ABS");
    check(sample.hasFeatureHistory() && sample.featureHistory().list.size()==3 &&
          sample.featureHistory().nextFeatureId==4 && sample.featureHistory().baseBodies.empty() &&
          sample.featureHistory().baseSketches.empty() && sample.featureHistory().baseNextId==1 &&
          sample.featureHistory().baseNextSketchId==1,
          "v6 sample-a carries its three-feature history and empty base snapshot");
    check(sample.feature(1).kind==FeatureKind::SketchForm && sample.feature(1).operation==FeatureOp::NewBody &&
          sample.feature(1).extent==6.0 && sample.feature(1).resultBodyId==1 &&
          sample.feature(2).operation==FeatureOp::ThroughCut && sample.feature(2).targetBodyId==1 &&
          sample.feature(3).kind==FeatureKind::ToolApply && sample.feature(3).tool.kind==ToolKind::Fillet &&
          sample.feature(3).tool.value==3.0 && sample.feature(3).edgeRefs.size()==4,
          "v6 sample-a feature recipes decode (extrude, through cut, 4-edge fillet)");
    const double sampleVolume=totalVolume(sample);
    const auto sampleInfo=files::inspect(samplePath);
    check(sampleInfo.valid && sampleInfo.schemaVersion==6 && sampleInfo.revision==3 &&
          sampleInfo.documentId==sample.documentId() && sampleInfo.bytes==sampleBytes.size(),
          "inspect reports schema 6 for the v6 sample-a fixture");
    const auto sampleV7=temp.path/"fixture-sample-a-from-v6-v7.rad3d";
    files::save(sample,sampleV7);
    const auto sampleV7Info=files::inspect(sampleV7);
    check(sampleV7Info.valid && sampleV7Info.schemaVersion==7 &&
          sampleV7Info.documentId==sample.documentId() && sampleV7Info.revision==3,
          "re-saving the opened v6 sample writes schema 7 with identity and revision retained");
    const auto sampleEntries=archive::unpack(readBytes(sampleV7));
    const auto& sampleManifest=sampleEntries.at("manifest.json");
    check(contains(sampleManifest,"\"schemaVersion\":7") &&
          contains(sampleManifest,"{\"id\":1,\"name\":\""+narrow(L"草图拉伸")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#4A90D9\",\"material\":\"ABS\"}") &&
          contains(sampleManifest,"\"featureHistory\":{"),
          "v6-origin v7 manifest stores schemaVersion 7, default appearance, and the history");
    std::string rebuildError="stale";
    check(sample.rebuildFeatureHistory(rebuildError) && rebuildError.empty() &&
          closeTo(totalVolume(sample),sampleVolume,1e-6) && sample.bodies().size()==1 &&
          sample.get(1).color=="#4A90D9" && sample.get(1).material=="ABS",
          "v6 sample-a rebuilds from its recipes and keeps the default appearance");
    check(readBytes(samplePath)==sampleBytes,"opening, saving, and rebuilding v6 sample-a leaves the fixture byte-identical");
    auto sampleAgain=files::open(sampleV7,&version);
    check(version==7 && sampleAgain.documentId()==sample.documentId() && sampleAgain.revision()==3 &&
          sampleAgain.bodies().size()==1 && sampleAgain.sketches().size()==2 &&
          sampleAgain.get(1).color=="#4A90D9" && sampleAgain.get(1).material=="ABS" &&
          sampleAgain.featureHistory().list.size()==3 && sampleAgain.feature(3).edgeRefs.size()==4,
          "v6-origin sample reopens as v7 with its body, sketches, features, and default appearance");
    check(closeTo(totalVolume(sampleAgain),sampleVolume,1e-6),
          "v6-origin sample keeps its volume across the v6 to v7 migration");
    std::string againError="stale";
    check(sampleAgain.rebuildFeatureHistory(againError) && againError.empty() &&
          closeTo(totalVolume(sampleAgain),sampleVolume,1e-6) &&
          sampleAgain.get(1).color=="#4A90D9" && sampleAgain.get(1).material=="ABS",
          "the migrated v7 sample still rebuilds its history and keeps the default appearance");

    auto constrained=files::open(constrainedPath,&version);
    check(version==6,"v6 constrained fixture opens and reports schema version 6");
    check(constrained.documentId()=="0b88ed071821bf461d135ac86cb11f75" && constrained.revision()==1 &&
          constrained.bodies().empty() && constrained.sketches().size()==1 &&
          constrained.sketch(1).name==L"约束矩形" && constrained.sketch(1).constraints.size()==6 &&
          constraints::check(constrained.sketch(1)).ok() && !constrained.hasFeatureHistory(),
          "v6 constrained retains its identity, revision, sketch, and six constraints");
    const auto constrainedInfo=files::inspect(constrainedPath);
    check(constrainedInfo.valid && constrainedInfo.schemaVersion==6 && constrainedInfo.revision==1,
          "inspect reports schema 6 for the v6 constrained fixture");
    const auto constrainedV7=temp.path/"fixture-constrained-from-v6-v7.rad3d";
    files::save(constrained,constrainedV7);
    auto constrainedAgain=files::open(constrainedV7,&version);
    check(version==7 && files::inspect(constrainedV7).schemaVersion==7 &&
          constrainedAgain.documentId()==constrained.documentId() && constrainedAgain.revision()==1 &&
          constrainedAgain.bodies().empty() && constrainedAgain.sketches().size()==1 &&
          constrainedAgain.sketch(1).constraints.size()==6 &&
          constraints::check(constrainedAgain.sketch(1)).ok(),
          "v6 constrained re-saves and reopens as v7 with all constraints retained");
    check(readBytes(samplePath)==sampleBytes && readBytes(constrainedPath)==constrainedBytes,
          "v6 fixture originals remain byte-identical after v7 migration saves");
}

// ---- v5 project carrying R17 constraint kinds (built by downgrading an ordinary v7 save) ----
Constraint constrain(int id,ConstraintKind kind,int contour,int edge,int contourB,int edgeB,double value=0) {
    Constraint c;
    c.id=id;
    c.kind=kind;
    c.a=PointRef{contour,0};
    c.b=PointRef{contourB,0};
    c.edge=edge;
    c.edgeB=edgeB;
    c.value=value;
    return c;
}
Sketch allKindsSketch() {
    Sketch s;
    s.id=0;
    s.name=L"all-constraints";
    s.plane=Plane::base(0);
    s.visible=true;
    s.profiles.push_back(Profile::rectangle({0,0},{80,50}));
    s.profiles.push_back(Profile::rectangle({80,20},{0,0}));
    s.profiles.push_back(Profile::circle({40,5},5));
    s.profiles.push_back(Profile::circle({40,5},3));
    s.profiles.push_back(Profile::circle({50,5},5));
    Constraint coincident;
    coincident.id=1;
    coincident.kind=ConstraintKind::Coincident;
    coincident.a=PointRef{0,1};
    coincident.b=PointRef{1,3};
    s.constraints.push_back(coincident);
    int id=1;
    auto add=[&](ConstraintKind kind,int contour,int edge,int contourB,int edgeB,double value=0) {
        s.constraints.push_back(constrain(++id,kind,contour,edge,contourB,edgeB,value));
    };
    add(ConstraintKind::Horizontal,0,0,0,0);
    add(ConstraintKind::Vertical,0,1,0,0);
    add(ConstraintKind::Length,0,0,0,0,80.0);
    add(ConstraintKind::Parallel,0,0,1,2);
    add(ConstraintKind::Perpendicular,0,0,1,3);
    add(ConstraintKind::EqualLength,0,0,1,2);
    add(ConstraintKind::Concentric,2,0,3,0);
    add(ConstraintKind::Tangent,0,0,2,0);
    add(ConstraintKind::Angle,0,0,1,3,90.0);
    add(ConstraintKind::Radius,2,0,0,0,5.0);
    add(ConstraintKind::Tangent,2,0,4,0);
    return s;
}
void verifyV5NewConstraints(const TempDir& temp) {
    Document doc;
    doc.add(L"块",Solid::box(10,10,10));
    const auto all=allKindsSketch();
    const int sketchId=doc.putSketch(all);
    const auto current=temp.path/"new-constraints-current.rad3d";
    files::save(doc,current);
    auto entries=archive::unpack(readBytes(current));
    auto& manifest=entries.at("manifest.json");
    check(!contains(manifest,"\"featureHistory\""),"the ordinary document used for the v5 downgrade has no featureHistory");
    // A v5 manifest predates appearance metadata, so the downgrade drops the
    // v7 color/material fields before relabelling the schema.
    manifest=removeKeyValue(std::move(manifest),"material",0);
    manifest=removeKeyValue(std::move(manifest),"color",0);
    manifest=setKeyValue(std::move(manifest),"schemaVersion",0,"5");
    check(contains(manifest,"\"schemaVersion\":5"),"the downgraded manifest declares schemaVersion 5");
    const auto v5=temp.path/"new-constraints-v5.rad3d";
    writeBytes(v5,archive::pack(entries));

    int version=0;
    auto legacy=files::open(v5,&version);
    check(version==5 && legacy.sketches().size()==1 && legacy.sketch(sketchId).constraints.size()==all.constraints.size(),
          "a v5 project carrying R17 constraint kinds opens and reports schema version 5");
    bool same=legacy.sketch(sketchId).constraints.size()==all.constraints.size();
    for (size_t i=0; same && i<all.constraints.size(); ++i)
        same=sameConstraint(all.constraints[i],legacy.sketch(sketchId).constraints[i]);
    check(same,"v5 preserves all 12 R17 constraints of the 11 kinds");
    check(constraints::check(legacy.sketch(sketchId)).ok(),"the v5 R17 sketch passes constraints::check");
    check(!legacy.hasFeatureHistory(),"a v5 project carrying R17 constraints still has no feature history");

    const auto resaved=temp.path/"new-constraints-resaved.rad3d";
    files::save(legacy,resaved);
    check(files::inspect(resaved).schemaVersion==7,"re-saving the v5 R17 project writes schema 7");
    auto again=files::open(resaved,&version);
    check(version==7 && again.sketches().size()==1 && again.sketch(sketchId).constraints.size()==all.constraints.size(),
          "the v7 round trip keeps all R17 constraints");
    same=again.sketch(sketchId).constraints.size()==all.constraints.size();
    for (size_t i=0; same && i<all.constraints.size(); ++i)
        same=sameConstraint(all.constraints[i],again.sketch(sketchId).constraints[i]);
    check(same,"v7 round trip preserves every R17 constraint kind, reference, and value");
    check(constraints::check(again.sketch(sketchId)).ok(),"the reopened v7 R17 sketch passes constraints::check");
    check(closeTo(totalVolume(again),1000.0,1e-6),"the v7 R17 round trip keeps the body geometry");
}

// ---- v7 feature history round trip, rebuild, and extent update ----
void verifyHistoryRoundTrip(const TempDir& temp,const Scenario& scenario) {
    const Document& doc=scenario.doc;
    const double radius=scenario.filletRadius;
    const auto path=temp.path/"history.rad3d";
    const auto receipt=files::save(doc,path);
    check(receipt.revision==doc.revision() && receipt.documentId==doc.documentId() && !receipt.backupWritten,
          "saving a feature history document returns its identity and revision");
    const auto info=files::inspect(path);
    check(info.exists && info.valid && info.schemaVersion==7 && info.documentId==doc.documentId() &&
          info.revision==doc.revision() && info.bytes==readBytes(path).size(),
          "inspect reports schema 7 for a feature history project");

    const auto entries=archive::unpack(readBytes(path));
    const auto& manifest=entries.at("manifest.json");
    check(contains(manifest,"\"schemaVersion\":7") && contains(manifest,"\"featureHistory\":{"),
          "the v7 manifest stores schemaVersion 7 and a featureHistory object");
    const std::string baseMetadata=
        "\"base\":{\"nextId\":2,\"nextSketchId\":2,\"objects\":[{\"id\":1,\"name\":\""+narrow(L"底板")+
        "\",\"visible\":true,\"mesh\":false,\"color\":\"#4A90D9\",\"material\":\"ABS\"}],\"sketches\":[{\"id\":1,\"name\":\""+narrow(L"基准草图")+
        "\",\"visible\":false}]}";
    check(contains(manifest,baseMetadata),
          "featureHistory.base stores next ids and the base body/sketch metadata with default appearance");
    check(contains(manifest,"\"nextFeatureId\":4,\"detached\":false,\"needsRebuild\":false") &&
          !contains(manifest,"\"detachReason\""),
          "featureHistory header stores nextFeatureId and false flags without an empty detachReason");
    check(contains(manifest,"\"features\":[{\"id\":1,\"kind\":\"sketch_form\"") &&
          contains(manifest,"\"kind\":\"tool_apply\"") && contains(manifest,"\"operation\":\"new_body\"") &&
          contains(manifest,"\"operation\":\"through_cut\"") &&
          contains(manifest,"\"edgeRefs\":[{\"originalIndex\":") && contains(manifest,"\"straight\":true") &&
          !contains(manifest,"\"error\":\"\""),
          "the manifest always writes full feature objects (tool, edgeRefs, state) and omits empty error text");
    check(entries.count("bodies/1.brep")==1 && entries.count("bodies/2.brep")==1 &&
          entries.count("feature-base/bodies/1.brep")==1 && entries.count("feature-base/bodies/2.brep")==0 &&
          entries.count("feature-base/sketches/1.json")==1 && entries.count("feature-base/sketches/2.json")==0,
          "base geometry lives under feature-base/ without clobbering current bodies/sketches");
    check(entries.size()==8,
          "archive entry count equals manifest + 2 current bodies + 3 sketches + 1 base body + 1 base sketch");
    check(entries.at("feature-base/bodies/1.brep")!=entries.at("bodies/1.brep") &&
          entries.at("feature-base/sketches/1.json")==entries.at("sketches/1.json"),
          "the base body is the pre-feature box (different from the holed current body) and the base sketch matches sketch 1");

    int version=0;
    auto opened=files::open(path,&version);
    check(version==7,"opening a v7 feature history project reports version 7");
    check(opened.documentId()==doc.documentId() && opened.revision()==doc.revision() &&
          opened.nextBodyId()==doc.nextBodyId() && opened.nextSketchId()==doc.nextSketchId(),
          "v7 open preserves documentId, revision, nextBodyId, and nextSketchId");
    check(opened.bodies().size()==2 && opened.sketches().size()==3 &&
          !opened.canUndo() && !opened.canRedo(),
          "v7 open restores current bodies and sketches with a fresh undo stack");
    const auto& history=opened.featureHistory();
    check(opened.hasFeatureHistory() && history.list.size()==3,"v7 open restores the three-feature history");
    check(history.nextFeatureId==4 && history.baseNextId==2 && history.baseNextSketchId==2 &&
          !history.detached && !history.needsRebuild && history.detachReason.empty(),
          "feature history counters and flags round-trip (nextFeatureId/baseNextId/baseNextSketchId)");
    check(history.baseBodies.size()==1 && history.baseBodies[0].id==1 &&
          history.baseBodies[0].name==L"底板" && history.baseBodies[0].visible &&
          !history.baseBodies[0].solid.isMesh(),
          "base body id, name, visibility, and BREP kind round-trip");
    const auto baseMetrics=history.baseBodies[0].solid.metrics();
    check(closeTo(baseMetrics.volume_mm3,12000.0,1e-6) &&
          closeTo(baseMetrics.size_mm[0],40.0,1e-6) && closeTo(baseMetrics.size_mm[1],30.0,1e-6) &&
          closeTo(baseMetrics.size_mm[2],10.0,1e-6),
          "the base body BREP is the pre-feature 40x30x10 box");
    check(history.baseSketches.size()==1 && history.baseSketches[0].id==1 &&
          history.baseSketches[0].name==L"基准草图" && !history.baseSketches[0].visible &&
          history.baseSketches[0].profiles.size()==1 && history.baseSketches[0].profiles[0].rectangleShape() &&
          history.baseSketches[0].profiles[0].dimension(0)==10 && history.baseSketches[0].profiles[0].dimension(1)==5 &&
          constraints::check(history.baseSketches[0]).ok(),
          "base sketch metadata and JSON geometry round-trip like a regular sketch");

    bool everyFeature=history.list.size()==doc.featureHistory().list.size();
    for (size_t i=0; everyFeature && i<history.list.size(); ++i)
        everyFeature=sameFeature(doc.featureHistory().list[i],history.list[i]);
    check(everyFeature,
          "all three features round-trip every field (kind/name/sketchId/form/operation/extent/reverse/regions/tool/edgeRefs/target/result/broken)");
    const auto& openedFillet=opened.feature(3);
    const auto& savedFillet=doc.feature(3);
    check(openedFillet.kind==FeatureKind::ToolApply && openedFillet.name==L"圆角 #3" &&
          openedFillet.sketchId==0 && openedFillet.form==0 && openedFillet.operation==FeatureOp::NewBody &&
          openedFillet.extent==0 && !openedFillet.reverse && openedFillet.regions.empty(),
          "a ToolApply feature round-trips its default sketch-side fields");
    check(openedFillet.tool.kind==ToolKind::Fillet && openedFillet.tool.value==savedFillet.tool.value &&
          openedFillet.tool.value==radius && openedFillet.tool.vector.x==1.25 &&
          openedFillet.tool.vector.y==-2.5 && openedFillet.tool.vector.z==3.75 &&
          openedFillet.tool.axis==1 && openedFillet.tool.count==7 && openedFillet.tool.keep==false &&
          openedFillet.tool.elements==savedFillet.tool.elements,
          "Fillet ToolParams round-trip exactly (vector, axis, radians value, count, elements, keep)");
    check(openedFillet.edgeRefs.size()==1 && sameEdgeRef(savedFillet.edgeRefs[0],openedFillet.edgeRefs[0]) &&
          openedFillet.edgeRefs[0].straight && openedFillet.edgeRefs[0].originalIndex==scenario.filletEdge &&
          openedFillet.edgeRefs[0].length==8.0,
          "the stable edge reference round-trips originalIndex, midpoint, length, start, end, and straight");
    check(openedFillet.targetBodyId==2 && openedFillet.resultBodyId==2 && !openedFillet.broken &&
          openedFillet.error.empty(),"the Fillet feature round-trips targetBodyId/resultBodyId and healthy state");

    check(closeTo(totalVolume(opened),expectedTotal(8,radius)),
          "the reopened model has the analytical volume (base hole + filleted extrusion)");
    check(closeTo(opened.get(scenario.baseBody).solid.metrics().volume_mm3,
                  40.0*30.0*10.0-std::numbers::pi*16.0*10.0,1e-5),
          "the current base body is the box with its through-hole");
    check(closeTo(opened.get(scenario.extrudedBody).solid.metrics().volume_mm3,
                  20.0*12.0*8.0-radius*radius*(1.0-std::numbers::pi/4.0)*8.0,1e-5),
          "the current extruded body is the 8 mm box with its filleted vertical edge");
    check(opened.get(1).name==L"底板" && opened.get(2).name==L"拉伸凸台" &&
          opened.sketch(2).name==L"拉伸轮廓" && opened.sketch(3).name==L"切孔轮廓" &&
          opened.sketch(3).profiles.size()==1 && opened.sketch(3).profiles[0].radius==4,
          "current body and sketch metadata/geometry round-trip alongside the history");

    std::string error="stale";
    check(opened.rebuildFeatureHistory(error) && error.empty(),
          "the reopened history rebuilds from its base snapshot and edge references");
    check(closeTo(totalVolume(opened),expectedTotal(8,radius)) && opened.bodies().size()==2 &&
          opened.sketches().size()==3,
          "rebuilding the reopened history reproduces the same volume and object counts");
    check(!opened.feature(3).broken && opened.feature(3).error.empty() &&
          opened.featureHistory().nextFeatureId==4 && opened.featureHistory().baseBodies.size()==1,
          "a successful rebuild clears diagnostics and keeps the base snapshot and counters");

    Feature updated=opened.feature(1);
    updated.extent=12;
    check(opened.updateFeature(1,updated,error) && error.empty(),
          "updateFeature accepts a new extrude extent and rebuilds the reopened history");
    check(opened.feature(1).extent==12 && opened.featureHistory().list.size()==3 &&
          !opened.feature(1).broken && opened.feature(1).error.empty(),
          "the updated extent is stored and the healthy state is restored");
    check(closeTo(totalVolume(opened),expectedTotal(12,radius)),
          "changing the extrude extent from 8 to 12 changes the rebuilt volume to the analytical value");
    const auto tall=opened.get(scenario.extrudedBody).solid.metrics();
    check(closeTo(tall.size_mm[2],12.0,1e-6) &&
          closeTo(tall.volume_mm3,20.0*12.0*12.0-radius*radius*(1.0-std::numbers::pi/4.0)*12.0,1e-5),
          "the rebuilt extruded body is 12 mm tall and keeps its fillet");
    check(closeTo(opened.get(scenario.baseBody).solid.metrics().volume_mm3,
                  40.0*30.0*10.0-std::numbers::pi*16.0*10.0,1e-5) &&
          sameEdgeRef(opened.feature(3).edgeRefs[0],doc.feature(3).edgeRefs[0]) &&
          opened.feature(3).resultBodyId==2,
          "the upstream extent update keeps the through-hole and the stored edge reference");
    const auto updatedPath=temp.path/"history-updated.rad3d";
    files::save(opened,updatedPath);
    auto again=files::open(updatedPath,&version);
    check(version==7 && again.featureHistory().list.size()==3 && again.feature(1).extent==12 &&
          closeTo(totalVolume(again),expectedTotal(12,radius)),
          "the updated extent and rebuilt geometry survive another v7 save/open round trip");
    check(again.rebuildFeatureHistory(error) && error.empty() &&
          closeTo(totalVolume(again),expectedTotal(12,radius)),
          "the updated extent history still rebuilds after reopening");
}

// ---- broken state, detach, and needsRebuild round trips ----
void verifyBrokenAndFlags(const TempDir& temp,const Scenario& scenario) {
    const double radius=scenario.filletRadius;
    const auto startPath=temp.path/"broken-start.rad3d";
    files::save(scenario.doc,startPath);
    int version=0;
    auto doc=files::open(startPath,&version);
    const double goodVolume=totalVolume(doc);
    const double goodBodyVolume=doc.get(scenario.extrudedBody).solid.metrics().volume_mm3;
    const auto goodRefs=doc.feature(3).edgeRefs;
    const auto goodRevision=doc.revision();
    const auto goodTotal=expectedTotal(8,radius);
    check(version==7 && doc.featureHistory().list.size()==3 && closeTo(goodVolume,goodTotal),
          "broken-state setup reopens the saved v7 history");

    // T4: the diagnostic archive intentionally stores a failed recipe next
    // to the last valid shape. Reopening it must not authorize delivery.
    {
        Document diagnostic=doc;
        Feature oversized=diagnostic.feature(3);
        oversized.tool.value=1000;
        std::string reason;
        check(!diagnostic.updateFeature(3,oversized,reason) && diagnostic.feature(3).broken &&
              diagnostic.revision()==goodRevision && closeTo(totalVolume(diagnostic),goodVolume),
              "oversized fillet retains the previous solid and broken feature");
        const auto source=temp.path/"oversized.rad3d";
        files::save(diagnostic,source);
        const auto original=readBytes(source);
        std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)> session(
            rad3d_open_project(source.string().c_str()),rad3d_session_destroy);
        check(session!=nullptr,"diagnostic archive remains readable");
        for (int format:{1,2,0}) {
            const auto output=temp.path/(format==1?"guard.step":format==2?"guard.stl":"guard.rad3d");
            auto deliver=[&]{
                return format ? rad3d_export(session.get(),output.string().c_str(),format)
                              : rad3d_save_project(session.get(),output.string().c_str(),1,0);
            };
            check(deliver()!=0 && contains(rad3d_last_error(),"Broken feature #3") &&
                  !std::filesystem::exists(output),"broken history refuses fresh delivery");
            writeBytes(output,"existing");
            check(deliver()!=0 && contains(rad3d_last_error(),"Broken feature #3") &&
                  readBytes(output)=="existing","broken history preserves existing destination");
        }
        for (const auto* ext:{"direct.step","direct.stl","direct.3mf"}) {
            const auto destination=temp.path/ext;
            writeBytes(destination,"keep");
            bool refused=false;
            try {
                if (destination.extension()==".3mf") files::export3mf(diagnostic,destination);
                else files::exportFile(diagnostic,destination,scenario.extrudedBody);
            } catch (const std::runtime_error& e) {
                refused=contains(e.what(),"Broken feature #3");
            }
            check(refused && readBytes(destination)=="keep","direct export preserves target on failed fillet");
        }
        check(rad3d_revision(session.get())==goodRevision && readBytes(source)==original,
              "delivery refusal preserves diagnostic archive and revision");
        auto repaired=files::open(source);
        check(repaired.updateFeature(3,doc.feature(3),reason) && !repaired.feature(3).broken,
              "valid fillet repairs diagnostic archive");
        const auto restored=temp.path/"repaired-fillet.rad3d";
        files::save(repaired,restored);
        session.reset(rad3d_open_project(restored.string().c_str()));
        check(session && rad3d_export(session.get(),(temp.path/"guard.step").string().c_str(),1)==0 &&
              rad3d_export(session.get(),(temp.path/"guard.stl").string().c_str(),2)==0 &&
              rad3d_save_project(session.get(),(temp.path/"fixed.rad3d").string().c_str(),1,0)==0,
              "repaired history permits STEP STL and project save");
    }
    Feature bad=doc.feature(3);
    bad.edgeRefs[0].originalIndex=9999;
    bad.edgeRefs[0].midpoint={999,999,999};
    bad.edgeRefs[0].start={999,999,999};
    bad.edgeRefs[0].end={998,998,999};
    bad.edgeRefs[0].length=1.0;
    bad.edgeRefs[0].straight=false;
    std::string error;
    check(!doc.updateFeature(3,bad,error) && contains(error,"Edge reference"),
          "updateFeature with an invalid edge reference fails and reports the edge reference");
    const auto& failed=doc.feature(3);
    check(failed.broken && failed.error==error && !failed.error.empty(),
          "a failed update stores the broken marker and the error message on the feature");
    check(doc.revision()==goodRevision && closeTo(totalVolume(doc),goodVolume) &&
          closeTo(doc.get(scenario.extrudedBody).solid.metrics().volume_mm3,goodBodyVolume),
          "a failed update keeps the current model and revision unchanged");
    check(doc.featureHistory().list.size()==3 && !doc.feature(1).broken && !doc.feature(2).broken &&
          doc.featureHistory().baseBodies.size()==1 && doc.featureHistory().baseSketches.size()==1 &&
          doc.featureHistory().nextFeatureId==4,
          "a failed update keeps the other features, base snapshot, and feature counter");

    const auto brokenPath=temp.path/"history-broken.rad3d";
    files::save(doc,brokenPath);
    const auto brokenInfo=files::inspect(brokenPath);
    check(brokenInfo.valid && brokenInfo.schemaVersion==7,
          "a history containing a broken feature can still be saved as v7");
    auto reopened=files::open(brokenPath,&version);
    check(version==7 && reopened.featureHistory().list.size()==3,
          "v7 open restores a history containing a broken feature");
    const auto& reopenedBad=reopened.feature(3);
    check(reopenedBad.broken && reopenedBad.error==error && !reopenedBad.error.empty(),
          "the broken flag and error text survive the save/open round trip");
    check(reopenedBad.edgeRefs.size()==1 && sameEdgeRef(reopenedBad.edgeRefs[0],bad.edgeRefs[0]),
          "the broken feature's invalid edge references, including straight, round-trip unchanged");
    bool sameAll=reopened.featureHistory().list.size()==3;
    for (size_t i=0; sameAll && i<3; ++i)
        sameAll=sameFeature(doc.featureHistory().list[i],reopened.featureHistory().list[i]);
    check(sameAll,"all feature fields round-trip while the history is broken");
    check(closeTo(totalVolume(reopened),goodVolume) && reopened.revision()==goodRevision,
          "the reopened broken history still holds the last good model and revision");
    std::string retryError;
    check(!reopened.rebuildFeatureHistory(retryError) && contains(retryError,"Edge reference"),
          "rebuilding the reopened broken history fails for the same lost edge reference");
    check(reopened.feature(3).broken && !reopened.feature(3).error.empty() &&
          closeTo(totalVolume(reopened),goodVolume) && reopened.featureHistory().list.size()==3,
          "the failed rebuild keeps the broken marker, error, current model, and feature count");

    Feature fixed=reopened.feature(3);
    fixed.edgeRefs=goodRefs;
    std::string fixError;
    check(reopened.updateFeature(3,fixed,fixError) && fixError.empty(),
          "reselecting the original edge references repairs the reopened history");
    check(!reopened.feature(3).broken && reopened.feature(3).error.empty() &&
          sameEdgeRef(reopened.feature(3).edgeRefs[0],goodRefs[0]) &&
          closeTo(totalVolume(reopened),goodVolume),
          "the repaired history rebuilds the filleted model and clears the diagnostics");
    check(reopened.rebuildFeatureHistory(fixError) && fixError.empty() &&
          closeTo(totalVolume(reopened),goodVolume),
          "the repaired history rebuilds repeatedly from the persisted base and edge references");

    // detach on a direct edit, then persist and reopen
    Document detached=reopened;
    detached.add(L"直接新增",Solid::box(2,2,2,{100,0,0}));
    check(detached.featureHistory().detached && detached.featureHistory().detachReason=="Add body" &&
          detached.featureHistory().list.size()==3,
          "a direct edit marks the live history detached with a reason and keeps the feature list");
    check(detached.bodies().size()==3,"the directly added body is present in the detached document");
    const auto detachedPath=temp.path/"history-detached.rad3d";
    files::save(detached,detachedPath);
    auto detachedAgain=files::open(detachedPath,&version);
    const auto& detachedHistory=detachedAgain.featureHistory();
    check(version==7 && detachedHistory.detached && detachedHistory.detachReason=="Add body" &&
          detachedHistory.list.size()==3 && !detachedHistory.needsRebuild,
          "the detached flag and detachReason round-trip through v7");
    check(detachedAgain.bodies().size()==3 && closeTo(totalVolume(detachedAgain),goodVolume+8.0) &&
          detachedHistory.baseBodies.size()==1 && detachedHistory.nextFeatureId==4,
          "the detached document keeps its directly edited bodies, base snapshot, and counter");
    check(!detachedAgain.rebuildFeatureHistory(error) && contains(error,"detached") &&
          detachedAgain.featureHistory().detached && detachedAgain.featureHistory().list.size()==3,
          "a reopened detached history refuses to rebuild and stays detached");
    ToolParams moveTool;
    moveTool.kind=ToolKind::Move;
    moveTool.vector={1,0,0};
    check(rejects([&]{ detachedAgain.applyToolFeature(scenario.extrudedBody,moveTool); },"detached"),
          "a reopened detached history rejects newly applied features");

    // needsRebuild after editing a referenced sketch, then rebuild with the new radius
    Document edited=reopened;
    auto changed=edited.sketch(scenario.cutSketch);
    changed.profiles[0].radius=5.0;
    edited.putSketch(changed);
    check(edited.featureHistory().needsRebuild && !edited.featureHistory().detached &&
          edited.featureHistory().list.size()==3,
          "editing a referenced sketch flags needsRebuild without detaching");
    const auto needsPath=temp.path/"history-needs-rebuild.rad3d";
    files::save(edited,needsPath);
    auto needsAgain=files::open(needsPath,&version);
    check(version==7 && needsAgain.featureHistory().needsRebuild && !needsAgain.featureHistory().detached &&
          needsAgain.featureHistory().list.size()==3,
          "the needsRebuild flag round-trips through v7 without detaching");
    check(needsAgain.featureHistory().baseSketches.size()==1 &&
          needsAgain.sketch(scenario.cutSketch).profiles[0].radius==5,
          "the edited sketch geometry is saved alongside the original base sketch");
    check(closeTo(totalVolume(needsAgain),goodVolume),
          "before rebuilding, the reopened needsRebuild document still holds the old geometry");
    std::string rebuildError;
    check(needsAgain.rebuildFeatureHistory(rebuildError) && rebuildError.empty(),
          "the reopened needsRebuild history rebuilds with the edited sketch");
    check(!needsAgain.featureHistory().needsRebuild && !needsAgain.featureHistory().detached,
          "a successful rebuild clears needsRebuild");
    check(closeTo(totalVolume(needsAgain),expectedTotal(8,radius,5.0)),
          "the rebuild applies the edited radius-5 hole and keeps the extrusion and fillet");
    const double newBase=40.0*30.0*10.0-std::numbers::pi*25.0*10.0;
    check(closeTo(needsAgain.get(scenario.baseBody).solid.metrics().volume_mm3,newBase,1e-5),
          "the rebuilt base body uses the new radius-5 hole sketch");
    const auto rebuiltPath=temp.path/"history-rebuilt.rad3d";
    files::save(needsAgain,rebuiltPath);
    auto rebuiltAgain=files::open(rebuiltPath,&version);
    check(version==7 && !rebuiltAgain.featureHistory().needsRebuild &&
          closeTo(totalVolume(rebuiltAgain),expectedTotal(8,radius,5.0)),
          "the rebuilt state round-trips as a clean v7 history");
    check(rebuiltAgain.rebuildFeatureHistory(rebuildError) && rebuildError.empty() &&
          closeTo(totalVolume(rebuiltAgain),expectedTotal(8,radius,5.0)),
          "the saved rebuilt history rebuilds again to the same radius-5 volume");
}

// ---- synthetic histories: every enum spelling, broken records, empty base, base-only ----
EdgeReference syntheticRef(int original,double x,bool straight) {
    EdgeReference r;
    r.originalIndex=original;
    r.midpoint={x,x+1.5,-x};
    r.length=straight ? 12.5 : 3.25;
    r.start={x,x,0};
    r.end={x,x,straight ? 12.5 : 3.25};
    r.straight=straight;
    return r;
}
void verifySyntheticHistories(const TempDir& temp,const Scenario& scenario) {
    FeatureHistory h=scenario.doc.featureHistory();
    h.list.clear();
    h.detached=true;
    h.detachReason=narrow(L"直接编辑");
    h.needsRebuild=true;
    h.nextFeatureId=1;
    h.baseNextId=5;
    h.baseNextSketchId=7;
    auto addSketch=[&](FeatureOp op,int form,std::wstring name,double extent,bool reverse,
                       std::vector<int> regions,int target) {
        Feature f;
        f.id=h.nextFeatureId++;
        f.kind=FeatureKind::SketchForm;
        f.name=std::move(name);
        f.sketchId=1;
        f.form=form;
        f.operation=op;
        f.extent=extent;
        f.reverse=reverse;
        f.regions=std::move(regions);
        // A non-default tool on a SketchForm proves the common feature object is
        // always fully written and read, even for fields the core leaves default.
        f.tool.kind=ToolKind::Move;
        f.tool.vector={0.5,-0.25,1.5};
        f.tool.axis=0;
        f.tool.value=0.125;
        f.tool.count=3;
        f.tool.keep=true;
        f.targetBodyId=target;
        f.resultBodyId=1;
        h.list.push_back(std::move(f));
    };
    addSketch(FeatureOp::NewBody,0,L"new-body-extrude",1.5,false,{0,1},0);
    addSketch(FeatureOp::Merge,1,L"merge-revolve-u",90.0,false,{2},1);
    addSketch(FeatureOp::CutDepth,2,L"cut-revolve-v",-2.25,false,{},1);
    addSketch(FeatureOp::ThroughCut,0,L"through-cut",0.0,true,{0},1);

    const ToolKind kinds[9]={ToolKind::Move,ToolKind::Rotate,ToolKind::Copy,ToolKind::Mirror,
        ToolKind::Linear,ToolKind::Circular,ToolKind::Fillet,ToolKind::Chamfer,ToolKind::Shell};
    const wchar_t* kindNames[9]={L"move",L"rotate",L"copy",L"mirror",L"linear",L"circular",
        L"fillet",L"chamfer",L"shell"};
    for (int i=0;i<9;++i) {
        Feature f;
        f.id=h.nextFeatureId++;
        f.kind=FeatureKind::ToolApply;
        f.name=std::wstring(L"tool-")+kindNames[i];
        f.sketchId=99;        // non-default values in fields unused by ToolApply
        f.form=2;
        f.operation=FeatureOp::CutDepth;
        f.extent=-4.5;
        f.reverse=true;
        f.regions={3,4};
        f.tool.kind=kinds[i];
        f.tool.vector={1.0+i,-2.0-i,0.25*i};
        f.tool.axis=i%3;
        f.tool.value=0.5+i*0.25;
        const bool arrayTool=kinds[i]==ToolKind::Linear || kinds[i]==ToolKind::Circular;
        f.tool.count=arrayTool ? 2+i%3 : (i==0 ? 0 : 7);
        f.tool.keep=(i%2)==0;
        if (kinds[i]==ToolKind::Fillet || kinds[i]==ToolKind::Chamfer) {
            f.tool.elements={1+i,2+i};
            f.edgeRefs.push_back(syntheticRef(10+i,0.5+i,true));
            f.edgeRefs.push_back(syntheticRef(20+i,1.5+i,false));
        } else if (kinds[i]==ToolKind::Shell) {
            f.tool.elements={1,2};       // face indices; Shell keeps edgeRefs empty
        }
        f.targetBodyId=1;
        f.resultBodyId=2;
        h.list.push_back(std::move(f));
    }
    Feature broken=[] {
        Feature f;
        f.kind=FeatureKind::ToolApply;
        f.name=L"";
        f.tool.kind=ToolKind::Fillet;
        f.tool.value=2.0;
        f.tool.elements={1};
        f.edgeRefs.push_back(syntheticRef(1,0.0,true));
        f.targetBodyId=1;
        f.resultBodyId=0; // a failed recipe stored before it produced a result body
        f.broken=true;
        return f;
    }();
    broken.id=h.nextFeatureId++;
    const int brokenEmptyIndex=int(h.list.size());
    h.list.push_back(broken);
    Feature withError=broken;
    withError.id=h.nextFeatureId++;
    withError.name=L"失败特征";
    withError.error=narrow(L"Feature #8 '失败特征': Edge reference lost (référence perdue)");
    const int brokenErrorIndex=int(h.list.size());
    h.list.push_back(withError);
    Feature healthyEmptyName;
    healthyEmptyName.id=h.nextFeatureId++;
    healthyEmptyName.kind=FeatureKind::SketchForm;
    healthyEmptyName.sketchId=1;
    healthyEmptyName.name=L"";
    healthyEmptyName.operation=FeatureOp::NewBody;
    healthyEmptyName.extent=2.0;
    healthyEmptyName.targetBodyId=0;
    healthyEmptyName.resultBodyId=1;
    const int emptyNameIndex=int(h.list.size());
    h.list.push_back(healthyEmptyName);

    Document doc=scenario.doc;
    doc.setFeatureHistory(h);
    const auto path=temp.path/"synthetic-history.rad3d";
    files::save(doc,path);
    int version=0;
    auto opened=files::open(path,&version);
    check(version==7 && opened.featureHistory().list.size()==h.list.size(),
          "a synthetic history covering every enum kind and broken record saves and opens as v7");
    const auto& got=opened.featureHistory();
    check(got.nextFeatureId==h.nextFeatureId && got.baseNextId==5 && got.baseNextSketchId==7 &&
          got.detached && got.detachReason==h.detachReason && got.needsRebuild,
          "the synthetic history header, detached/needsRebuild flags, UTF-8 reason, and counters round-trip");
    check(got.baseBodies.size()==1 && got.baseSketches.size()==1 &&
          got.baseBodies[0].id==1 && got.baseSketches[0].id==1,
          "the synthetic history keeps the scenario base snapshot and base ids");
    bool every=sameFeature(h.list.front(),got.list.front());
    for (size_t i=0; every && i<h.list.size(); ++i) every=sameFeature(h.list[i],got.list[i]);
    check(every,
          "every synthetic feature round-trips every field (all 9 tools, 4 operations, 3 forms, ToolApply sketch-side defaults)");
    const auto& gotBroken=got.list[size_t(brokenEmptyIndex)];
    check(gotBroken.broken && gotBroken.resultBodyId==0 && gotBroken.name.empty() && gotBroken.error.empty() &&
          gotBroken.edgeRefs.size()==1 && gotBroken.edgeRefs[0].straight,
          "a broken feature may store resultBodyId 0, an empty name, and an absent error (defaults to empty)");
    const auto& gotError=got.list[size_t(brokenErrorIndex)];
    check(gotError.broken && gotError.resultBodyId==0 && gotError.error==withError.error &&
          gotError.error.find("référence perdue")!=std::string::npos,
          "a broken feature's UTF-8 error string round-trips exactly");
    check(!got.list[size_t(emptyNameIndex)].broken && got.list[size_t(emptyNameIndex)].name.empty() &&
          got.list[size_t(emptyNameIndex)].error.empty(),
          "a healthy feature with an empty name round-trips");
    check(opened.hasFeatureHistory(),"the synthetic history with features reports hasFeatureHistory");

    const auto entries=archive::unpack(readBytes(path));
    const auto& manifest=entries.at("manifest.json");
    check(contains(manifest,"\"name\":\"\"") && !contains(manifest,"\"error\":\"\""),
          "empty feature names are written as empty strings while empty error strings are omitted");
    check(contains(manifest,"\"kind\":\"sketch_form\"") && contains(manifest,"\"kind\":\"tool_apply\"") &&
          contains(manifest,"\"operation\":\"new_body\"") && contains(manifest,"\"operation\":\"merge\"") &&
          contains(manifest,"\"operation\":\"cut_depth\"") && contains(manifest,"\"operation\":\"through_cut\"") &&
          contains(manifest,"\"form\":1") && contains(manifest,"\"form\":2") && contains(manifest,"\"reverse\":true"),
          "the manifest spells all FeatureKind, FeatureOp, and form values explicitly");
    for (const char* spelling : {"\"kind\":\"move\"","\"kind\":\"rotate\"","\"kind\":\"copy\"","\"kind\":\"mirror\"",
                                 "\"kind\":\"linear\"","\"kind\":\"circular\"","\"kind\":\"fillet\"",
                                 "\"kind\":\"chamfer\"","\"kind\":\"shell\""})
        check(contains(manifest,spelling),std::string("the manifest spells tool kind ")+spelling);
    check(contains(manifest,"\"keep\":true") && contains(manifest,"\"keep\":false") &&
          contains(manifest,"\"count\":0") && contains(manifest,"\"elements\":[]"),
          "tool fields cover keep true/false, zero count, and empty element lists");

    // Defensive: features recorded without a captured base snapshot.
    FeatureHistory headless=h;
    headless.baseBodies.clear();
    headless.baseSketches.clear();
    headless.baseNextId=1;
    headless.baseNextSketchId=1;
    headless.detached=false;
    headless.detachReason.clear();
    headless.needsRebuild=false;
    Document headDoc=scenario.doc;
    headDoc.setFeatureHistory(headless);
    const auto headPath=temp.path/"history-no-base.rad3d";
    files::save(headDoc,headPath);
    const auto headEntries=archive::unpack(readBytes(headPath));
    check(headEntries.size()==1+2+3,
          "a history with features but no base snapshot writes no feature-base entries");
    auto headOpened=files::open(headPath,&version);
    check(version==7 && headOpened.featureHistory().list.size()==h.list.size() &&
          headOpened.featureHistory().baseBodies.empty() && headOpened.featureHistory().baseSketches.empty() &&
          headOpened.featureHistory().nextFeatureId==h.nextFeatureId &&
          headOpened.featureHistory().list[size_t(brokenEmptyIndex)].broken,
          "a history with features and an empty base snapshot round-trips defensively");

    // Defensive: a base snapshot with no features still round-trips.
    FeatureHistory baseOnly=h;
    baseOnly.list.clear();
    baseOnly.detached=false;
    baseOnly.detachReason.clear();
    baseOnly.needsRebuild=false;
    baseOnly.nextFeatureId=9;
    Document baseDoc=scenario.doc;
    baseDoc.setFeatureHistory(baseOnly);
    const auto baseOnlyPath=temp.path/"history-base-only.rad3d";
    files::save(baseDoc,baseOnlyPath);
    check(archive::unpack(readBytes(baseOnlyPath)).size()==1+2+3+2,
          "a base-only history still stores its base body and sketch entries");
    auto baseOpened=files::open(baseOnlyPath,&version);
    check(version==7 && !baseOpened.hasFeatureHistory() && baseOpened.featureHistory().list.empty() &&
          baseOpened.featureHistory().baseBodies.size()==1 && baseOpened.featureHistory().baseSketches.size()==1 &&
          baseOpened.featureHistory().nextFeatureId==9 && !baseOpened.featureHistory().detached,
          "a history with an empty feature list but a base snapshot round-trips");

    // A non-default nextFeatureId alone keeps the counter (the shape left behind
    // when a feature list is cleared) without inventing a feature history.
    FeatureHistory counterOnly;
    counterOnly.nextFeatureId=6;
    Document counterDoc;
    counterDoc.add(L"X",Solid::box(2,2,2));
    counterDoc.setFeatureHistory(counterOnly);
    const auto counterPath=temp.path/"history-counter-only.rad3d";
    files::save(counterDoc,counterPath);
    auto counterOpened=files::open(counterPath,&version);
    check(version==7 && counterOpened.featureHistory().list.empty() &&
          counterOpened.featureHistory().baseBodies.empty() && counterOpened.featureHistory().nextFeatureId==6,
          "a non-default nextFeatureId alone round-trips without creating a base snapshot");
    check(!counterOpened.hasFeatureHistory(),"an empty feature list still reports hasFeatureHistory false");
}

// ---- rejection matrix: malformed v7 manifests, missing base entries, future versions ----
void verifyRejections(const TempDir& temp,const Scenario& scenario) {
    const auto validPath=temp.path/"rejections-valid.rad3d";
    files::save(scenario.doc,validPath);
    const auto validBytes=readBytes(validPath);
    const auto validEntries=archive::unpack(validBytes);
    check(validEntries.size()==8,
          "the rejection baseline is a v7 archive with manifest, 2 bodies, 3 sketches, and 2 base entries");

    auto mutate=[&](const std::string& name,const std::function<std::string(std::string)>& edit,
                    const std::function<void(archive::Entries&)>& editEntries={}) {
        auto entries=archive::unpack(validBytes);
        entries["manifest.json"]=edit(entries.at("manifest.json"));
        if (editEntries) editEntries(entries);
        auto path=temp.path/name;
        writeBytes(path,archive::pack(entries));
        return path;
    };
    auto expectOpenRejected=[&](const files::Path& path,const std::string& what) {
        const auto before=readBytes(path);
        check(rejects([&]{ files::open(path); }),what);
        check(readBytes(path)==before,what+" leaves the original bytes unchanged");
    };
    auto editFeatures=[&](const std::function<std::string(std::string)>& edit) {
        return [edit](std::string manifest) { return editFeaturesSection(std::move(manifest),edit); };
    };
    auto editBase=[&](const std::function<std::string(std::string)>& edit) {
        return [edit](std::string manifest) {
            return editNamedObject(std::move(manifest),"base",edit);
        };
    };
    auto withoutHistory=[&](std::string manifest) {
        const auto at=manifest.find(",\"featureHistory\":");
        if (at==std::string::npos) throw std::runtime_error("test mutation: featureHistory key not found");
        manifest.resize(at);
        manifest.push_back('}');
        return manifest;
    };
    int version=0;

    // schema / future-version gating
    auto schema8=mutate("reject-schema-8.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"8");
    });
    const auto schema8Info=files::inspect(schema8);
    check(!schema8Info.valid && schema8Info.schemaVersion==0 && !schema8Info.error.empty(),
          "inspect reports a schema-8 feature history project as invalid");
    expectOpenRejected(schema8,"schema 8 is rejected by open");
    auto futureFeature=mutate("reject-future-feature.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"requiredFeatures",0,"[\"future-geometry\"]");
    });
    expectOpenRejected(futureFeature,"v7 with an unknown required feature is rejected");
    auto v5History=mutate("reject-v5-feature-history.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"5");
    });
    check(!files::inspect(v5History).valid,
          "inspect rejects a v5 manifest that carries featureHistory");
    expectOpenRejected(v5History,"a v5 manifest carrying featureHistory is rejected instead of silently dropping it");
    auto noHistoryKey=mutate("reject-history-key-removed.rad3d",withoutHistory);
    expectOpenRejected(noHistoryKey,"v7 base entries without a featureHistory key are rejected by the entry count");

    // featureHistory / base / features container shape
    expectOpenRejected(mutate("reject-fh-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"featureHistory",0,"42");
    }),"a non-object featureHistory is rejected");
    expectOpenRejected(mutate("reject-fh-array.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"featureHistory",0,"[]");
    }),"an array featureHistory is rejected");
    expectOpenRejected(mutate("reject-fh-missing-base.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"base",0);
    }),"featureHistory without base is rejected");
    expectOpenRejected(mutate("reject-fh-null-base.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"base",0,"null");
    }),"a null featureHistory.base is rejected");
    expectOpenRejected(mutate("reject-fh-missing-features.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"features",0);
    }),"featureHistory without features is rejected");
    expectOpenRejected(mutate("reject-fh-features-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"features",0,"7");
    }),"a non-array features list is rejected");
    expectOpenRejected(mutate("reject-fh-missing-next.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"nextFeatureId",0);
    }),"featureHistory without nextFeatureId is rejected");
    expectOpenRejected(mutate("reject-fh-next-zero.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"nextFeatureId",0,"0");
    }),"nextFeatureId 0 is rejected");
    expectOpenRejected(mutate("reject-fh-next-string.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"nextFeatureId",0,"\"4\"");
    }),"a string nextFeatureId is rejected");
    expectOpenRejected(mutate("reject-fh-detached-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"detached",0,"0");
    }),"a non-boolean detached flag is rejected");
    expectOpenRejected(mutate("reject-fh-needsrebuild-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"needsRebuild",0,"0");
    }),"a non-boolean needsRebuild flag is rejected");
    expectOpenRejected(mutate("reject-fh-missing-detached.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"detached",0);
    }),"featureHistory without detached is rejected");
    expectOpenRejected(mutate("reject-fh-missing-needsrebuild.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"needsRebuild",0);
    }),"featureHistory without needsRebuild is rejected");
    expectOpenRejected(mutate("reject-fh-detachreason-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"needsRebuild",0,"false,\"detachReason\":7");
    }),"a non-string detachReason is rejected");
    auto detachedReason=mutate("positive-detach-reason.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"detached",0,"true,\"detachReason\":\""+narrow(L"手动分离")+"\"");
    });
    auto detachedOpened=files::open(detachedReason,&version);
    check(version==7 && detachedOpened.featureHistory().detached &&
          detachedOpened.featureHistory().detachReason==narrow(L"手动分离") &&
          detachedOpened.featureHistory().list.size()==3,
          "an explicit detachReason string round-trips through the optional field");

    // feature object fields
    expectOpenRejected(mutate("reject-feature-number.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"features",0,"[42]");
    }),"a non-object feature entry is rejected");
    expectOpenRejected(mutate("reject-feature-kind-bad.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"kind",0,"\"bogus\"");
    })),"an unknown feature kind is rejected");
    expectOpenRejected(mutate("reject-feature-kind-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"kind",0);
    })),"a feature without kind is rejected");
    expectOpenRejected(mutate("reject-feature-kind-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"kind",0,"0");
    })),"a numeric feature kind is rejected");
    expectOpenRejected(mutate("reject-feature-op-bad.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"operation",1,"\"bogus\"");
    })),"an unknown feature operation is rejected");
    expectOpenRejected(mutate("reject-feature-op-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"operation",0);
    })),"a feature without operation is rejected");
    expectOpenRejected(mutate("reject-feature-id-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"id",0,"-1");
    })),"a negative feature id is rejected");
    expectOpenRejected(mutate("reject-feature-id-zero.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"id",0,"0");
    })),"feature id 0 is rejected");
    expectOpenRejected(mutate("reject-feature-id-duplicate.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"id",1,"1");
    })),"duplicate feature ids are rejected");
    expectOpenRejected(mutate("reject-feature-id-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"id",0,"\"1\"");
    })),"a string feature id is rejected");
    expectOpenRejected(mutate("reject-feature-name-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"name",0,"42");
    })),"a non-string feature name is rejected");
    expectOpenRejected(mutate("reject-feature-name-long.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"name",0,"\""+std::string(4097,'x')+"\"");
    })),"a feature name longer than 4096 bytes is rejected");
    expectOpenRejected(mutate("reject-feature-sketch-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"sketchId",0,"-1");
    })),"a negative sketchId is rejected");
    expectOpenRejected(mutate("reject-feature-form-high.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"form",0,"3");
    })),"form outside 0..2 is rejected");
    expectOpenRejected(mutate("reject-feature-form-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"form",0,"-1");
    })),"a negative form is rejected");
    expectOpenRejected(mutate("reject-feature-extent-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"extent",0,"\"8\"");
    })),"a string extent is rejected");
    expectOpenRejected(mutate("reject-feature-extent-huge.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"extent",0,"1e400");
    })),"a non-finite/overflowing extent is rejected");
    expectOpenRejected(mutate("reject-feature-reverse-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"reverse",0,"1");
    })),"a non-boolean reverse flag is rejected");
    expectOpenRejected(mutate("reject-feature-regions-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"regions",0,"[-1]");
    })),"a negative region index is rejected");
    expectOpenRejected(mutate("reject-feature-regions-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"regions",0,"[\"0\"]");
    })),"a string region index is rejected");
    expectOpenRejected(mutate("reject-feature-regions-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"regions",0);
    })),"a feature without regions is rejected");
    expectOpenRejected(mutate("reject-feature-target-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"targetBodyId",0,"-1");
    })),"a negative targetBodyId is rejected");
    expectOpenRejected(mutate("reject-feature-result-zero.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"resultBodyId",0,"0");
    })),"a healthy feature with resultBodyId 0 is rejected");
    expectOpenRejected(mutate("reject-feature-result-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"resultBodyId",2,"-3");
    })),"a negative resultBodyId is rejected even for a broken feature");
    expectOpenRejected(mutate("reject-feature-broken-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"broken",0,"\"false\"");
    })),"a non-boolean broken flag is rejected");
    expectOpenRejected(mutate("reject-feature-broken-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"broken",0);
    })),"a feature without broken is rejected");
    expectOpenRejected(mutate("reject-feature-error-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"broken",0,"false,\"error\":42");
    })),"a non-string feature error is rejected");
    auto errorNote=mutate("positive-feature-error-note.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"broken",0,"false,\"error\":\"note\"");
    }));
    auto noteOpened=files::open(errorNote,&version);
    check(version==7 && !noteOpened.feature(1).broken && noteOpened.feature(1).error=="note",
          "an optional error string on a healthy feature round-trips");
    auto brokenNoResult=mutate("positive-broken-no-result.rad3d",editFeatures([](std::string f){
        f=setKeyValue(std::move(f),"resultBodyId",0,"0");
        return setKeyValue(std::move(f),"broken",0,"true");
    }));
    auto brokenOpened=files::open(brokenNoResult,&version);
    check(version==7 && brokenOpened.feature(1).broken && brokenOpened.feature(1).resultBodyId==0 &&
          brokenOpened.feature(1).error.empty(),
          "a broken feature may store resultBodyId 0 and its missing error defaults to empty");

    // tool fields (within the features section occurrences are per feature)
    expectOpenRejected(mutate("reject-tool-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"tool",0);
    })),"a feature without tool is rejected");
    expectOpenRejected(mutate("reject-tool-kind-bad.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"kind",5,"\"bogus\"");
    })),"an unknown tool kind is rejected");
    expectOpenRejected(mutate("reject-tool-kind-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"kind",5);
    })),"a tool without kind is rejected");
    expectOpenRejected(mutate("reject-tool-vector-short.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"vector",2,"[1,2]");
    })),"a tool vector with two coordinates is rejected");
    expectOpenRejected(mutate("reject-tool-vector-long.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"vector",2,"[1,2,3,4]");
    })),"a tool vector with four coordinates is rejected");
    expectOpenRejected(mutate("reject-tool-vector-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"vector",2,"[\"1\",2,3]");
    })),"a string tool vector coordinate is rejected");
    expectOpenRejected(mutate("reject-tool-vector-huge.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"vector",2,"[1,2,1e400]");
    })),"a non-finite tool vector coordinate is rejected");
    expectOpenRejected(mutate("reject-tool-axis-high.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"axis",2,"7");
    })),"a tool axis outside 0..2 is rejected");
    expectOpenRejected(mutate("reject-tool-axis-fraction.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"axis",2,"1.5");
    })),"a fractional tool axis is rejected");
    expectOpenRejected(mutate("reject-tool-value-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"value",2,"\"1\"");
    })),"a string tool value is rejected");
    expectOpenRejected(mutate("reject-tool-value-huge.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"value",2,"1e400");
    })),"a non-finite tool value is rejected");
    expectOpenRejected(mutate("reject-tool-count-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"count",2,"-1");
    })),"a negative tool count is rejected");
    expectOpenRejected(mutate("reject-tool-count-large.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"count",2,"1000");
    })),"a tool count over 100 is rejected");
    expectOpenRejected(mutate("reject-tool-count-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"count",2,"\"7\"");
    })),"a string tool count is rejected");
    expectOpenRejected(mutate("reject-tool-elements-zero.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"elements",2,"[0]");
    })),"a zero tool element index is rejected");
    expectOpenRejected(mutate("reject-tool-elements-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"elements",2,"[-2]");
    })),"a negative tool element index is rejected");
    expectOpenRejected(mutate("reject-tool-elements-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"elements",2);
    })),"a tool without elements is rejected");
    expectOpenRejected(mutate("reject-tool-keep-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"keep",2,"\"false\"");
    })),"a non-boolean tool keep flag is rejected");
    expectOpenRejected(mutate("reject-tool-keep-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"keep",2);
    })),"a tool without keep is rejected");

    // stable edge references
    expectOpenRejected(mutate("reject-edgerefs-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"edgeRefs",0);
    })),"a feature without edgeRefs is rejected");
    expectOpenRejected(mutate("reject-edgerefs-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"edgeRefs",2,"7");
    })),"a non-array edgeRefs is rejected");
    expectOpenRejected(mutate("reject-edgeref-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"edgeRefs",2,"[7]");
    })),"a non-object edge reference entry is rejected");
    expectOpenRejected(mutate("reject-edgeref-index-zero.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"originalIndex",0,"0");
    })),"edge reference originalIndex 0 is rejected");
    expectOpenRejected(mutate("reject-edgeref-index-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"originalIndex",0);
    })),"an edge reference without originalIndex is rejected");
    expectOpenRejected(mutate("reject-edgeref-midpoint-short.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"midpoint",0,"[1,2]");
    })),"an edge reference midpoint with two coordinates is rejected");
    expectOpenRejected(mutate("reject-edgeref-midpoint-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"midpoint",0,"[1,\"2\",3]");
    })),"a string edge reference midpoint coordinate is rejected");
    expectOpenRejected(mutate("reject-edgeref-start-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"start",0,"\"p\"");
    })),"a string edge reference start is rejected");
    expectOpenRejected(mutate("reject-edgeref-end-huge.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"end",0,"[1,2,1e400]");
    })),"a non-finite edge reference end is rejected");
    expectOpenRejected(mutate("reject-edgeref-length-negative.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"length",0,"-0.5");
    })),"a negative edge reference length is rejected");
    expectOpenRejected(mutate("reject-edgeref-length-string.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"length",0,"\"8\"");
    })),"a string edge reference length is rejected");
    expectOpenRejected(mutate("reject-edgeref-straight-number.rad3d",editFeatures([](std::string f){
        return setKeyValue(std::move(f),"straight",0,"1");
    })),"a non-boolean edge reference straight flag is rejected");
    expectOpenRejected(mutate("reject-edgeref-straight-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"straight",0);
    })),"an edge reference without straight is rejected");
    expectOpenRejected(mutate("reject-edgeref-length-missing.rad3d",editFeatures([](std::string f){
        return removeKeyValue(std::move(f),"length",0);
    })),"an edge reference without length is rejected");

    // base metadata
    expectOpenRejected(mutate("reject-base-missing-next.rad3d",editBase([](std::string b){
        return removeKeyValue(std::move(b),"nextId",0);
    })),"base without nextId is rejected");
    expectOpenRejected(mutate("reject-base-next-zero.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"nextId",0,"0");
    })),"base nextId 0 is rejected");
    expectOpenRejected(mutate("reject-base-next-sketch-zero.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"nextSketchId",0,"0");
    })),"base nextSketchId 0 is rejected");
    expectOpenRejected(mutate("reject-base-objects-missing.rad3d",editBase([](std::string b){
        return removeKeyValue(std::move(b),"objects",0);
    })),"base without objects is rejected");
    expectOpenRejected(mutate("reject-base-sketches-missing.rad3d",editBase([](std::string b){
        return removeKeyValue(std::move(b),"sketches",0);
    })),"base without sketches is rejected");
    expectOpenRejected(mutate("reject-base-objects-count.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"objects",0,"[]");
    })),"base metadata listing fewer objects than archive entries is rejected");
    expectOpenRejected(mutate("reject-base-sketches-count.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"sketches",0,"[]");
    })),"base metadata listing fewer sketches than archive entries is rejected");
    expectOpenRejected(mutate("reject-base-object-id-negative.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"id",0,"-1");
    })),"a negative base body id is rejected");
    expectOpenRejected(mutate("reject-base-sketch-id-zero.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"id",1,"0");
    })),"a base sketch id 0 is rejected");
    expectOpenRejected(mutate("reject-base-object-name-number.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"name",0,"7");
    })),"a non-string base object name is rejected");
    expectOpenRejected(mutate("reject-base-object-name-empty.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"name",0,"\"\"");
    })),"an empty base object name is rejected");
    expectOpenRejected(mutate("reject-base-sketch-name-empty.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"name",1,"\"\"");
    })),"an empty base sketch name is rejected");
    expectOpenRejected(mutate("reject-base-mesh-number.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"mesh",0,"0");
    })),"a non-boolean base object mesh flag is rejected");
    expectOpenRejected(mutate("reject-base-visible-number.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"visible",0,"1");
    })),"a non-boolean base object visible flag is rejected");
    expectOpenRejected(mutate("reject-base-missing-stl.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"mesh",0,"true");
    })),"a base body whose mesh flag points at a missing STL entry is rejected");
    auto fakeStl=mutate("reject-base-stl-junk.rad3d",editBase([](std::string b){
        return setKeyValue(std::move(b),"mesh",0,"true");
    }),[&](archive::Entries& e) {
        e.emplace("feature-base/bodies/1.stl",std::string("junk"));
        // swap the real BREP for a same-named junk STL: counts still match, data is corrupt
        e.erase("feature-base/bodies/1.brep");
    });
    expectOpenRejected(fakeStl,"corrupt base body data is rejected");
    expectOpenRejected(mutate("reject-base-sketch-json.rad3d",[](std::string m){ return m; },[&](archive::Entries& e) {
        e["feature-base/sketches/1.json"]="{}";
    }),"a malformed base sketch JSON entry is rejected");

    // archive entry counts
    expectOpenRejected(mutate("reject-archive-missing-base-body.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("feature-base/bodies/1.brep"); }),
        "a missing base body archive entry is rejected");
    expectOpenRejected(mutate("reject-archive-missing-base-sketch.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("feature-base/sketches/1.json"); }),
        "a missing base sketch archive entry is rejected");
    expectOpenRejected(mutate("reject-archive-extra-base-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.emplace("feature-base/bodies/99.brep","extra"); }),
        "an extra unreferenced base entry is rejected by the entry count");
    expectOpenRejected(mutate("reject-archive-extra-sketch.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.emplace("sketches/99.json","{}"); }),
        "an extra top-level sketch entry is rejected by the entry count");
    expectOpenRejected(mutate("reject-archive-missing-current-body.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("bodies/2.brep"); }),
        "a missing current body entry is rejected");

    // unknown extra fields are ignored for forward compatibility
    auto extraFields=mutate("positive-unknown-fields.rad3d",[](std::string m){
        m=setKeyValue(std::move(m),"units",0,"\"mm\",\"unknownMetadata\":{\"a\":[1,2]}");
        return editFeaturesSection(std::move(m),[](std::string f){
            return setKeyValue(std::move(f),"broken",0,"false,\"futureField\":[1,2,3]");
        });
    });
    auto extraOpened=files::open(extraFields,&version);
    check(version==7 && extraOpened.featureHistory().list.size()==3 && !extraOpened.feature(1).broken,
          "unknown extra manifest and feature fields are ignored for forward compatibility");

    // damaged archives keep failing like before
    auto corrupt=temp.path/"reject-archive-corrupt.rad3d";
    auto corruptBytes=validBytes;
    corruptBytes[corruptBytes.size()/2]=static_cast<char>(corruptBytes[corruptBytes.size()/2]^0x5a);
    writeBytes(corrupt,corruptBytes);
    check(!files::inspect(corrupt).valid,"a corrupt v7 history archive is reported invalid by inspect");
    expectOpenRejected(corrupt,"a corrupt v7 history archive cannot be opened");
    auto truncated=temp.path/"reject-archive-truncated.rad3d";
    writeBytes(truncated,validBytes.substr(0,validBytes.size()/2));
    check(!files::inspect(truncated).valid,"a truncated v7 history archive is reported invalid by inspect");
    expectOpenRejected(truncated,"a truncated v7 history archive cannot be opened");
    check(readBytes(validPath)==validBytes,"the rejection baseline file is never modified");
}
void verifySketchSupports() {
    constexpr double pi=std::numbers::pi;
    auto volumeOf=[](const Document& current) {
        double total=0;
        for (const auto& body:current.bodies()) total+=body.solid.metrics().volume_mm3;
        return total;
    };
    auto near=[](double a,double b,double eps=1e-4) { return std::abs(a-b)<=eps; };
    auto topFace=[](const Document& current,int bodyId) {
        FaceFingerprint found;
        for (const auto& face:current.get(bodyId).solid.planarFaceFingerprints())
            if (face.normal.z>0.999 && face.planeOrigin.z>1e-6) { found=face; break; }
        return found;
    };

    Document doc;
    SketchFeatureRequest base;
    base.sketch.name=L"底座";
    base.sketch.plane=Plane::base(0);
    base.sketch.support.datum=0;
    base.sketch.profiles={Profile::rectangle({0,0},{40,30})};
    base.name=L"底座拉伸";
    base.operation=FeatureOp::NewBody;
    base.form=0;
    base.extent=10;
    base.keepSketchVisible=true;
    const int bodyId=doc.applySketchFeature(base);
    check(bodyId==1 && doc.sketches().size()==1 && doc.sketch(1).support.datumBound() &&
          doc.sketch(1).support.datum==0 && near(volumeOf(doc),12000),
          "datum-supported base extrusion has analytic volume");

    const FaceFingerprint top=topFace(doc,bodyId);
    check(top.index>0 && near(top.planeOrigin.z,10) && near(top.anchor.x,20) && near(top.anchor.y,15),
          "bind captures the planar face plane and bounds centre");
    Sketch hole;
    hole.name=L"顶面切槽";
    hole.plane=Plane{top.planeOrigin,top.normal,top.right};
    hole.profiles={Profile::circle({20,15},5)};
    hole.support.datum=-1;
    hole.support.body=bodyId;
    hole.support.face=top.index;
    SketchFeatureRequest pocket;
    pocket.sketch=hole;
    pocket.name=L"顶面切槽";
    pocket.operation=FeatureOp::CutDepth;
    pocket.targetBodyId=bodyId;
    pocket.extent=-4.0;
    const int cutResult=doc.applySketchFeature(pocket);
    const double initial=12000-25*pi*4;
    check(cutResult==bodyId && near(volumeOf(doc),initial) &&
          doc.sketch(2).support.faceBound() && doc.sketch(2).support.body==bodyId &&
          near(doc.sketch(2).plane.origin.z,10) && near(doc.sketch(2).support.anchor.x,20),
          "face-supported pocket binds its support and has analytic volume");

    Feature extended=doc.feature(1);
    extended.extent=20;
    std::string error;
    check(doc.updateFeature(1,extended,error) && error.empty(), "height update rebuilds");
    const double moved=40.0*30.0*20.0-25*pi*4;
    check(near(volumeOf(doc),moved), "downstream cut follows the moved support face");
    check(near(doc.sketch(2).plane.origin.z,20) && near(doc.sketch(2).support.origin.z,20) &&
          near(doc.sketch(2).support.anchor.x,20) && near(doc.sketch(2).support.anchor.y,15),
          "face sketch relocates with the moved face");
    const int movedFace=doc.sketch(2).support.face;
    check(near(doc.get(bodyId).solid.facePlane(movedFace).origin.z,20),
          "relocated sketch references the current top face");
    doc.undo();
    check(near(volumeOf(doc),initial) && near(doc.sketch(2).plane.origin.z,10) &&
          near(doc.sketch(2).support.origin.z,10),
          "undo restores geometry and support plane together");
    doc.redo();
    check(near(volumeOf(doc),moved) && near(doc.sketch(2).plane.origin.z,20),
          "redo restores the rebuilt support plane");

    TempDir temp;
    const auto path=temp.path/"support.rad3d";
    files::save(doc,path);
    int version=0;
    auto reopened=files::open(path,&version);
    check(version==10 && reopened.sketch(1).support.datum==0 &&
          reopened.sketch(2).support.faceBound() && reopened.sketch(2).support.body==bodyId &&
          near(reopened.sketch(2).plane.origin.z,20) && near(reopened.sketch(2).support.anchor.y,15),
          "schema 10 persists datum and face support fingerprints");
    Feature again=reopened.feature(1);
    again.extent=30;
    check(reopened.updateFeature(1,again,error) && error.empty() &&
          near(volumeOf(reopened),40.0*30.0*30.0-25*pi*4) &&
          near(reopened.sketch(2).plane.origin.z,30),
          "reopened project rebuilds with support binding");

    Document guarded=reopened;
    const double guardedVolume=volumeOf(guarded);
    const uint64_t guardedRevision=guarded.revision();
    const size_t guardedHistory=guarded.historySteps();
    const size_t guardedFeatures=guarded.featureHistory().list.size();
    const auto oldPlane=guarded.sketch(2).plane;
    Sketch changed=guarded.sketch(1);
    changed.profiles[0]=Profile::rectangle({0,0},{50,30});
    std::string failure;
    const bool rebuilt=guarded.updateFeatureSketch(changed,failure);
    check(!rebuilt && contains(failure,"support face") &&
          guarded.revision()==guardedRevision && near(volumeOf(guarded),guardedVolume) &&
          guarded.historySteps()==guardedHistory &&
          guarded.featureHistory().list.size()==guardedFeatures &&
          guarded.sketch(2).plane.origin.z==oldPlane.origin.z,
          "lost face mapping rejects the rebuild without modifying document or undo stack");
    files::save(guarded,temp.path/"guarded.rad3d");
    auto reopenedGuarded=files::open(temp.path/"guarded.rad3d");
    check(near(volumeOf(reopenedGuarded),guardedVolume),
          "failed rebuild leaves a saveable document");

    Document empty;
    Sketch stale;
    stale.name=L"失联";
    stale.plane=Plane::base(0);
    stale.profiles={Profile::rectangle({0,0},{10,10})};
    stale.support.datum=-1;
    stale.support.body=7;
    stale.support.face=1;
    check(!empty.bindSketchSupport(stale,error) && contains(error,"support body"),
          "missing support body is rejected on bind");
    Sketch wrongDatum=stale;
    wrongDatum.support=SketchSupport{};
    wrongDatum.support.datum=1;
    check(!empty.bindSketchSupport(wrongDatum,error) && contains(error,"datum support"),
          "datum support with a mismatched plane is rejected");
    Sketch datumOk;
    datumOk.name=L"基准";
    datumOk.plane=Plane::base(2);
    datumOk.profiles={Profile::rectangle({0,0},{10,10})};
    datumOk.support.datum=2;
    check(empty.bindSketchSupport(datumOk,error) && datumOk.support.datum==2,
          "datum support binds the canonical base plane");

    Solid stacked=Solid::box(10,10,5).combine(BooleanOp::Fuse,Solid::box(10,10,5,{0,0,10}));
    Document ambiguous;
    const int stackedId=ambiguous.add(L"叠块",stacked);
    Sketch ambiguousSketch;
    ambiguousSketch.name=L"歧义";
    ambiguousSketch.plane={Point{0,0,8},Point{0,0,1},Point{1,0,0}};
    ambiguousSketch.profiles={Profile::rectangle({0,0},{10,10})};
    ambiguousSketch.support.datum=-1;
    ambiguousSketch.support.body=stackedId;
    ambiguousSketch.support.face=1;
    ambiguousSketch.support.origin={0,0,8};
    ambiguousSketch.support.normal={0,0,1};
    ambiguousSketch.support.anchor={5,5,8};
    check(!ambiguous.resolveSketchSupport(ambiguousSketch,error) && contains(error,"ambiguous"),
          "two candidate faces with the same normal and anchor are reported ambiguous");
    ambiguousSketch.support.origin={0,0,5};
    ambiguousSketch.plane.origin={0,0,5};
    ambiguousSketch.support.anchor={5,5,5};
    check(ambiguous.resolveSketchSupport(ambiguousSketch,error) && error.empty() &&
          near(ambiguousSketch.plane.origin.z,5),
          "an exact same-plane candidate resolves without ambiguity");

    // iPad general-modeling chain: datum extrusion, face sketch, signed
    // previews, through cut, rigid edge rotation, four-edge fillet and
    // top-face push-pull. Rigid transforms carry the face sketch along.
    {
        Document chain;
        SketchFeatureRequest first;
        first.name=L"底座";
        first.sketch.name=L"草图 01";
        first.sketch.plane=Plane::base(0);
        first.sketch.support.datum=0;
        first.sketch.profiles={Profile::rectangle({0,0},{80,50})};
        first.operation=FeatureOp::NewBody;
        first.form=0;
        first.extent=6;
        first.keepSketchVisible=true;
        const int body=chain.applySketchFeature(first);
        const FaceFingerprint top=topFace(chain,body);
        check(top.index>0 && near(top.anchor.x,40) && near(top.anchor.y,25),
              "general chain starts from the top support face");

        SketchFeatureRequest hole;
        hole.name=L"顶面孔";
        hole.sketch.name=L"草图 02";
        hole.sketch.plane=Plane{top.planeOrigin,top.normal,top.right};
        hole.sketch.profiles={Profile::circle({40,25},5)};
        hole.sketch.support.datum=-1;
        hole.sketch.support.body=body;
        hole.sketch.support.face=top.index;
        hole.keepSketchVisible=true;
        check(chain.bindSketchSupport(hole.sketch,error) && error.empty(),
              "general chain face sketch binds");
        chain.putSketch(hole.sketch,true);

        for (double distance : {2.0,-2.0}) {
            Document preview=chain;
            SketchFeatureRequest extra;
            extra.name=L"预览";
            extra.sketch=preview.sketch(2);
            extra.operation=distance>0 ? FeatureOp::Merge : FeatureOp::CutDepth;
            extra.extent=distance>0 ? distance : -std::abs(distance);
            extra.targetBodyId=body;
            extra.keepSketchVisible=true;
            preview.applySketchFeature(extra);
            check(near(volumeOf(preview),24000+25*pi*distance) &&
                  near(preview.sketch(2).plane.origin.z,6),
                  "signed preview on a face sketch keeps the support face");
        }

        Document fresh=chain;
        SketchFeatureRequest through;
        through.name=L"通孔";
        through.sketch=fresh.sketch(2);
        through.operation=FeatureOp::ThroughCut;
        through.extent=1;
        through.targetBodyId=body;
        through.keepSketchVisible=true;
        fresh.applySketchFeature(through);
        const double holed=6*(4000-25*pi);
        check(near(volumeOf(fresh),holed) && near(fresh.sketch(2).plane.origin.z,6),
              "through cut keeps the bound top face");

        std::vector<int> edges;
        for (int i=1;i<=fresh.get(body).solid.edgeCount();++i) {
            const auto fp=fresh.get(body).solid.edgeFingerprint(i);
            if (!fp.straight || std::abs(fp.length-6)>0.1) continue;
            if (std::abs(fp.start.x-fp.end.x)<1e-4 && std::abs(fp.start.y-fp.end.y)<1e-4 &&
                (std::abs(fp.start.x)<1e-4 || std::abs(fp.start.x-80)<1e-4))
                edges.push_back(i);
        }
        check(edges.size()==4,"general chain finds four outer vertical edges");

        Document rotated=fresh;
        ToolParams turn;
        turn.kind=ToolKind::RotateEdge;
        turn.elements={edges.front()};
        turn.value=pi/2;
        rotated.applyToolFeature(body,turn);
        const FaceFingerprint rotatedTop=topFace(rotated,body);
        check(near(volumeOf(rotated),holed) && rotated.sketch(2).support.faceBound() &&
              near(rotated.sketch(2).plane.origin.z,6) &&
              near(rotated.sketch(2).support.anchor.x,rotatedTop.anchor.x) &&
              near(rotated.sketch(2).support.anchor.y,rotatedTop.anchor.y),
              "rigid edge rotation carries the face support");
        rotated.undo();
        check(near(rotated.sketch(2).support.anchor.x,40) &&
              near(rotated.sketch(2).support.anchor.y,25),
              "undo restores the rotated support anchor");

        ToolParams fillet;
        fillet.kind=ToolKind::Fillet;
        fillet.value=3;
        fillet.elements=edges;
        fresh.applyToolFeature(body,fillet);
        const double rounded=6*(4000-(4-pi)*9-25*pi);
        check(near(volumeOf(fresh),rounded) && near(fresh.sketch(2).plane.origin.z,6),
              "four-edge fillet keeps the face support");
        const FaceFingerprint ptop=topFace(fresh,body);
        ToolParams push;
        push.kind=ToolKind::PushPull;
        push.elements={ptop.index};
        push.vector=ptop.normal;
        push.value=1;
        fresh.applyToolFeature(body,push);
        check(near(volumeOf(fresh),rounded*7/6) && near(fresh.sketch(2).plane.origin.z,7),
              "top-face push-pull slides the bound sketch");
    }
}

void verifyAdvancedSolids() {
    Document d;
    int a=d.add(L"Block",Solid::box(10,10,10));
    int target=d.add(L"Target",Solid::box(10,10,10,{30,0,0}));
    SketchFeatureRequest round;
    round.sketch.name=L"Circle";
    round.sketch.plane=Plane::base(0);
    round.sketch.profiles={Profile::circle({40,25},5)};
    round.name=L"Cylinder";
    round.operation=FeatureOp::NewBody;
    round.form=0;
    round.extent=10;
    int cylinder=d.applySketchFeature(round);
    ToolParams split;
    split.kind=ToolKind::Split;
    const double angle=std::numbers::pi/180;
    split.vector={std::cos(35*angle)*std::sin(60*angle),std::sin(35*angle)*std::sin(60*angle),std::cos(60*angle)};
    auto reject=[&](int id,ToolParams invalid) {
        const auto count=d.featureHistory().list.size();
        const auto volume=d.get(id).solid.metrics().volume_mm3;
        try { d.applyToolFeature(id,invalid); }
        catch (const std::exception&) {
            return d.featureHistory().list.size()==count &&
                   std::abs(d.get(id).solid.metrics().volume_mm3-volume)<1e-6;
        }
        return false;
    };
    split.value=20;
    check(reject(a,split),"reject outside oblique cut");
    split.value=0;
    int b=d.applyToolFeature(a,split);
    for (int id:{a,b}) check(std::abs(d.get(id).solid.metrics().volume_mm3-500)<1e-5,"oblique halves");
    ToolParams scale;
    scale.kind=ToolKind::Scale;
    scale.vector={2,0,0.5};
    check(reject(b,scale),"reject collapsed axis");
    scale.vector={2,3,0.5};
    d.applyToolFeature(b,scale);
    check(std::abs(d.get(b).solid.metrics().volume_mm3-1500)<1e-4,"affine volume");
    check(!d.get(b).solid.planarFaceFingerprints().empty(),"scaled planes remain selectable");
    ToolParams mate;
    mate.kind=ToolKind::Align;
    mate.elements={target};
    for (auto f:d.get(a).solid.planarFaceFingerprints())
        if (f.normal.z < -0.99) mate.elements.push_back(f.index);
    for (auto f:d.get(target).solid.planarFaceFingerprints())
        if (f.normal.x < -0.99) mate.elements.push_back(f.index);
    check(mate.elements.size()==3,"mate refs");
    auto invalid=mate;
    invalid.elements[0]=a;
    check(reject(a,invalid),"reject self mate");
    d.applyToolFeature(a,mate);
    auto matches=[&](const Document& doc){
        for (auto f:doc.get(a).solid.planarFaceFingerprints())
            if (f.normal.x>0.99 && std::abs(f.anchor.x-30)<1e-6) return true;
        return false;
    };
    check(matches(d) && std::abs(d.get(target).solid.center().x-35)<1e-6,"face contact");
    d.undo();
    check(!matches(d),"undo mate");
    d.redo();
    check(matches(d),"redo mate");
    ToolParams offset;
    offset.kind=ToolKind::OffsetFaces;
    offset.elements={1};
    offset.value=1;
    auto missing=offset;
    missing.elements.push_back(999);
    check(reject(cylinder,missing),"invalid second face rejects curved offset");
    d.applyToolFeature(cylinder,offset);
    auto radius=[&](const Document& doc,double r){
        return std::abs(doc.get(cylinder).solid.metrics().volume_mm3-10*r*r*std::numbers::pi)<1e-4;
    };
    check(radius(d,6),"offset cylinder");
    {
        Document plate;
        auto request=round;
        request.sketch.profiles={Profile::rectangle({0,0},{80,50}),
                                 Profile::circle({20,15},5),Profile::circle({60,15},5)};
        const int part=plate.applySketchFeature(request);
        const auto planes=plate.get(part).solid.planarFaceFingerprints();
        auto bore=offset;
        for (int id=1;id<=8;++id) {
            if (std::none_of(planes.begin(),planes.end(),[&](const auto& p){return p.index==id;})) {
                bore.elements={id};
                break;
            }
        }
        plate.applyToolFeature(part,bore);
        auto moved=plate.sketch(plate.feature(1).sketchId);
        std::swap(moved.profiles[1],moved.profiles[2]);
        Document reordered=plate;
        std::string remapError;
        check(reordered.replaceSketch(moved,true,remapError),"offset survives reordered holes");
        const auto& original=plate.get(part).solid;
        const auto& result=reordered.get(part).solid;
        const auto overlap=original.combine(BooleanOp::Common,result);
        check(std::abs(overlap.metrics().volume_mm3-original.metrics().volume_mm3)<1e-5 &&
              std::abs(result.metrics().volume_mm3-original.metrics().volume_mm3)<1e-5,
              "reordered offset retains the same physical bore, not just total volume");
        moved.profiles[1].start.v+=2;
        moved.profiles[2].start.v+=2;
        const auto revision=plate.revision();
        const auto steps=plate.historySteps();
        std::string why;
        check(!plate.replaceSketch(moved,true,why) && contains(why,"Feature #2") &&
              plate.revision()==revision && plate.historySteps()==steps,
              "offset rejects a different hole wall at a still valid face index");
    }
    auto sphere=Solid::sphere(5);
    offset.value=-1;
    auto inner=sphere.evaluate(offset).front();
    check(std::abs(inner.metrics().volume_mm3-256*std::numbers::pi/3)<1e-4,"inward sphere");
    d.undo();
    check(radius(d,5),"undo cylinder");
    d.redo();
    TempDir temp;
    auto path=temp.path/"advanced.rad3d";
    files::save(d,path);
    int schema=0;
    auto opened=files::open(path,&schema);
    std::string error;
    check(schema==14 && opened.rebuildFeatureHistory(error) && matches(opened) && radius(opened,6),"advanced replay");
}

void verifyDirectEdits() {
    Document doc;
    int a=doc.add(L"Block",Solid::box(10,10,10));
    ToolParams cut;
    cut.kind=ToolKind::Split;
    cut.value=1;
    auto tangent=cut;
    tangent.value=5;
    bool missed=false;
    try { doc.applyToolFeature(a,tangent); } catch (const std::exception&) { missed=true; }
    check(missed && doc.bodies().size()==1 && doc.featureHistory().list.empty(),"reject tangent split");
    int b=doc.applyToolFeature(a,cut);
    auto volume=[](const Document& d,int id,double v) {
        return std::abs(d.get(id).solid.metrics().volume_mm3-v)<1e-5;
    };
    check(a!=b && volume(doc,a,600) && volume(doc,b,400),"split volume");
    doc.undo();
    check(doc.bodies().size()==1 && volume(doc,a,1000),"undo split");
    doc.redo();
    ToolParams offset;
    offset.kind=ToolKind::OffsetFaces;
    offset.value=1;
    for (auto f:doc.get(a).solid.planarFaceFingerprints())
        if (f.normal.x>0.9 || f.normal.y>0.9) offset.elements.push_back(f.index);
    auto invalid=offset;
    invalid.elements.push_back(999);
    bool failed=false;
    try { doc.applyToolFeature(a,invalid); } catch (const std::exception&) { failed=true; }
    check(failed && volume(doc,a,600) && doc.featureHistory().list.size()==1,"offset rollback");
    auto inward=offset;
    inward.value=-1;
    doc.applyToolFeature(a,inward);
    check(volume(doc,a,486),"inward offset");
    doc.undo();
    check(volume(doc,a,600) && volume(doc,b,400),"one undo restores both faces");
    doc.applyToolFeature(a,offset);
    check(volume(doc,a,726),"adjacent face offset");
    ToolParams scale;
    scale.kind=ToolKind::Scale;
    scale.value=2;
    doc.applyToolFeature(b,scale);
    ToolParams align;
    align.kind=ToolKind::Align;
    align.elements={a};
    align.axis=0;
    doc.applyToolFeature(b,align);
    TempDir temp;
    auto path=temp.path/"direct.rad3d";
    files::save(doc,path);
    int schema=0;
    auto opened=files::open(path,&schema);
    std::string error;
    check(schema==13 && opened.rebuildFeatureHistory(error) && volume(opened,a,726) &&
          volume(opened,b,3200) && std::abs(opened.get(b).solid.center().x-5.5)<1e-6,"split replay");
}

void verifySweepFeature() {
    constexpr double pi=std::numbers::pi;
    Document doc;
    Sketch section, path;
    section.name=L"截面";
    section.plane=Plane::base(0);
    section.profiles={Profile::circle({0,0},2)};
    path.name=L"路径";
    path.plane=Plane::base(1);
    path.profiles={Profile{{0,20},{{{7,20}}}},Profile{{0,0},{{{10,0}}}}};
    const int a=doc.putSketch(section,true), b=doc.putSketch(path,true);
    const int body=doc.applySweepFeature(a,0,b,1);
    auto near=[&](const Document& d,double v) {
        return std::abs(d.get(body).solid.metrics().volume_mm3-v)<1e-4;
    };
    check(near(doc,40*pi) && doc.feature(1).kind==FeatureKind::Sweep,"sweep uses selected path only");
    doc.undo();
    check(doc.bodies().empty(),"one undo removes sweep");
    doc.redo();
    TempDir temp;
    auto file=temp.path/"sweep.rad3d";
    files::save(doc,file);
    int schema=0;
    auto opened=files::open(file,&schema);
    check(schema==12 && opened.feature(1).profileB==1 && near(opened,40*pi),"schema 12 sweep roundtrip");
    auto curve=opened.sketch(b);
    curve.profiles[1]=Profile{{0,0},{{{20,0},UV{10,10}}}};
    std::string error;
    check(opened.replaceSketch(curve,false,error) && near(opened,40*pi*pi),"sweep follows semicircle");
    const auto step=temp.path/"sweep.step";
    files::exportFile(opened,step,body);
    Document imported;
    const int roundtrip=files::importFile(imported,step);
    check(std::abs(imported.get(roundtrip).solid.metrics().volume_mm3-40*pi*pi)<1e-4,
          "STEP preserves semicircular sweep volume");
    auto resized=opened.sketch(a);
    resized.profiles[0].radius=1;
    check(opened.replaceSketch(resized,false,error) && near(opened,10*pi*pi),"sweep follows section radius");
    const auto rev=opened.revision();
    auto swapped=curve;
    std::swap(swapped.profiles[0],swapped.profiles[1]);
    bool refused=false;
    try { refused=!opened.replaceSketch(swapped,false,error); }
    catch (const std::invalid_argument&) { refused=true; }
    check(refused && opened.revision()==rev,"reordered path cannot steal a sweep reference");
    curve.profiles[1].chain.push_back({{30,0},{},UV{24,0}});
    check(!opened.replaceSketch(curve,false,error) && contains(error,"第 2") &&
          opened.revision()==rev && near(opened,10*pi*pi),"sweep rejects break at edge 2 atomically");
    opened.undo();
    check(near(opened,40*pi*pi),"failed sweep leaves undo intact");
}

void verifyLoftFeature() {
    constexpr double pi=std::numbers::pi;
    auto volumeOf=[](const Document& current) {
        double total=0;
        for (const auto& body:current.bodies()) total+=body.solid.metrics().volume_mm3;
        return total;
    };
    auto near=[](double a,double b,double eps=1e-4) { return std::abs(a-b)<=eps; };
    auto planeAt=[](double z) { return Plane{Point{0,0,z},Point{0,0,1},Point{1,0,0}}; };

    Document doc;
    Sketch a;
    a.name=L"截面 A";
    a.plane=Plane::base(0);
    a.support.datum=0;
    a.profiles={Profile::rectangle({0,0},{10,10})};
    const int aid=doc.putSketch(a,true);
    Sketch b;
    b.name=L"截面 B";
    b.plane=planeAt(10);
    b.profiles={Profile::rectangle({0,0},{10,10})};
    const int bid=doc.putSketch(b,true);
    const int body=doc.applyLoftFeature(aid,0,bid,0);
    check(body==1 && near(volumeOf(doc),1000),"two aligned 10x10 squares loft to 1000 mm3");
    check(doc.feature(1).kind==FeatureKind::Loft && doc.feature(1).sketchId==aid &&
          doc.feature(1).sketchIdB==bid && doc.feature(1).profileA==0 &&
          doc.feature(1).profileB==0 && doc.feature(1).resultBodyId==body,
          "loft feature records both sections and the result body");
    const auto metrics=doc.get(body).solid.metrics();
    check(near(metrics.size_mm[0],10) && near(metrics.size_mm[1],10) &&
          near(metrics.size_mm[2],10),"loft spans both section planes");

    // T3: exchanging two disjoint contours leaves both array indices valid.
    // A valid loft on the other island would be a silent change of intent.
    {
        Document pair;
        auto first=a,second=b;
        first.profiles.push_back(Profile::rectangle({30,0},{40,10}));
        second.profiles=first.profiles;
        const int lo=pair.putSketch(first,true),hi=pair.putSketch(second,true);
        pair.applyLoftFeature(lo,1,hi,1);
        const auto rev=pair.revision();
        const auto steps=pair.historySteps();
        for (int id:{lo,hi}) {
            auto altered=pair.sketch(id);
            std::swap(altered.profiles[0],altered.profiles[1]);
            std::string why;
            check(!pair.updateFeatureSketch(altered,why) && !why.empty(),
                  "loft refuses swapped contours in either section");
            check(!pair.replaceSketch(altered,false,why) && !why.empty(),
                  "loft refuses replacement with swapped contours");
            bool rejected=false;
            try { pair.putSketch(altered,true); }
            catch (const std::invalid_argument&) { rejected=true; }
            check(rejected && pair.revision()==rev && pair.historySteps()==steps &&
                  !pair.featureHistory().needsRebuild && pair.sketch(id).profiles[1].start.u==30 &&
                  near(volumeOf(pair),1000),"rejected loft reorder preserves geometry and history");
        }
        TempDir splitDir;
        const auto splitPath=splitDir.path/"before-split.rad3d";
        files::save(pair,splitPath);
        auto restored=files::open(splitPath);
        const auto restoredRev=restored.revision();
        const auto restoredSteps=restored.historySteps();
        auto split=restored.sketch(hi);
        split.profiles[1]=Profile::rectangle({30,0},{34,10});
        split.profiles.push_back(Profile::rectangle({36,0},{40,10}));
        std::string splitError;
        check(!restored.replaceSketch(split,true,splitError) && contains(splitError,"Loft #1") &&
              restored.revision()==restoredRev && restored.historySteps()==restoredSteps &&
              restored.sketch(hi).profiles.size()==2 && near(volumeOf(restored),1000),
              "reopened loft rejects a split section without adopting either fragment");
        check(restored.rebuildFeatureHistory(splitError) && near(volumeOf(restored),1000),
              "original loft recipe still rebuilds after rejecting the split");
        auto resized=pair.sketch(hi);
        resized.profiles[1]=Profile::rectangle({30,0},{45,10});
        std::string why;
        check(pair.replaceSketch(resized,true,why) && near(volumeOf(pair),1250),
              "same-index loft section resize remains editable");
        pair.undo();
        check(near(volumeOf(pair),1000),"loft resize undoes in one step");
    }

    Sketch wider=doc.sketch(aid);
    wider.profiles[0]=Profile::rectangle({0,0},{20,10});
    std::string error;
    check(doc.updateFeatureSketch(wider,error) && error.empty() && near(volumeOf(doc),1500),
          "editing loft section A rebuilds the tapered solid");
    Sketch taller=doc.sketch(bid);
    taller.plane=planeAt(20);
    check(doc.updateFeatureSketch(taller,error) && error.empty() && near(volumeOf(doc),3000),
          "moving loft section B rebuilds over the new distance");
    doc.undo();
    check(near(volumeOf(doc),1500),"loft section edit is one undo step");
    doc.redo();
    check(near(volumeOf(doc),3000),"loft section edit redo restores the rebuilt solid");

    TempDir temp;
    const auto path=temp.path/"loft.rad3d";
    files::save(doc,path);
    int version=0;
    auto reopened=files::open(path,&version);
    check(version==11 && reopened.feature(1).kind==FeatureKind::Loft &&
          reopened.feature(1).sketchId==aid && reopened.feature(1).sketchIdB==bid &&
          near(volumeOf(reopened),3000),
          "schema 11 persists the parametric loft feature");
    Sketch back=reopened.sketch(bid);
    back.plane=planeAt(10);
    check(reopened.updateFeatureSketch(back,error) && error.empty() && near(volumeOf(reopened),1500),
          "reopened loft rebuilds after its section plane is edited");
    Sketch holed=reopened.sketch(aid);
    holed.profiles.push_back(Profile::circle({5,5},2));
    const double guardedVolume=volumeOf(reopened);
    const uint64_t guardedRevision=reopened.revision();
    const size_t guardedFeatures=reopened.featureHistory().list.size();
    const bool rebuilt=reopened.updateFeatureSketch(holed,error);
    check(!rebuilt && contains(error,"without holes") &&
          near(volumeOf(reopened),guardedVolume) && reopened.revision()==guardedRevision &&
          reopened.featureHistory().list.size()==guardedFeatures,
          "a hole added to a loft section is rejected without modifying the document");

    Document bad;
    Sketch square;
    square.name=L"方形";
    square.plane=Plane::base(0);
    square.profiles={Profile::rectangle({0,0},{10,10})};
    const int sid=bad.putSketch(square,true);
    Sketch circle;
    circle.name=L"圆形";
    circle.plane=planeAt(10);
    circle.profiles={Profile::circle({5,5},4)};
    const int cid=bad.putSketch(circle,true);
    Sketch holedSection;
    holedSection.name=L"带孔";
    holedSection.plane=planeAt(10);
    holedSection.profiles={Profile::rectangle({0,0},{10,10}),Profile::circle({5,5},2)};
    const int hid=bad.putSketch(holedSection,true);
    Sketch triangle;
    triangle.name=L"三角";
    triangle.plane=planeAt(10);
    triangle.profiles={Profile{{0,0},{{{10,0}},{{0,10}},{{0,0}}}}};
    const int tid=bad.putSketch(triangle,true);
    Sketch samePlane;
    samePlane.name=L"同面";
    samePlane.plane=Plane::base(0);
    samePlane.profiles={Profile::rectangle({0,0},{8,8})};
    const int qid=bad.putSketch(samePlane,true);
    auto rejectsLoft=[&](int sa,int pa,int sb,int pb,const char* needle,const char* what) {
        const uint64_t before=bad.revision();
        try {
            bad.applyLoftFeature(sa,pa,sb,pb);
            check(false,what);
        } catch (const std::exception& e) {
            check(contains(e.what(),needle) && bad.revision()==before &&
                  bad.featureHistory().list.empty() && bad.bodies().empty(),what);
        }
    };
    rejectsLoft(sid,0,cid,0,"incompatible section kinds","mixed circle and chain sections are rejected");
    rejectsLoft(sid,0,hid,0,"without holes","loft rejects a section with an inner hole");
    rejectsLoft(sid,0,tid,0,"edge count","loft rejects sections with different edge counts");
    rejectsLoft(sid,0,qid,0,"same plane","loft rejects coplanar sections");
    rejectsLoft(sid,0,cid,7,"out of range","loft rejects an out-of-range section contour");
    check(near(volumeOf(bad),0),"failed loft attempts leave the document empty");
}

Profile splineLoop() {
    constexpr double pi=std::numbers::pi;
    Profile p;
    p.start={10,0};
    std::vector<UV> interior;
    for (int i=1;i<8;++i) {
        const double angle=i*pi/4;
        interior.push_back({10*std::cos(angle),10*std::sin(angle)});
    }
    p.chain.push_back(Segment{p.start,std::nullopt,std::nullopt,interior});
    return p;
}

void verifySplineFeature() {
    constexpr double pi=std::numbers::pi;
    auto volumeOf=[](const Document& current) {
        double total=0;
        for (const auto& body:current.bodies()) total+=body.solid.metrics().volume_mm3;
        return total;
    };
    Profile loop=splineLoop();
    check(loop.closed() && loop.chain.size()==1 && loop.vertexCount()==1 &&
          loop.chain[0].spline.size()==7,"spline loop is one closed vertex-less-edge chain");
    check(nearValue(loop.dimension(0),2*pi*10,1.0),"spline dimension follows its arc length");
    check(nearValue(loop.chain[0].end.u,loop.start.u) &&
          nearValue(loop.chain[0].end.v,loop.start.v),
          "closed spline stores start as its endpoint");

    const auto analysis=regions::analyze({loop});
    check(analysis.ok() && analysis.regions.size()==1 && !analysis.regions[0].holes.size(),
          "closed spline is a valid single region");
    const double area=analysis.regions[0].area;
    std::cout<<"INFO spline area "<<area<<" length "<<loop.dimension(0)<<std::endl;
    check(area>295 && area<330,"closed spline area approximates the drawn circle");
    {
        std::vector<double> input;
        auto add=[&](const UV& point) {
            input.push_back(point.u);
            input.push_back(point.v);
        };
        add(loop.start);
        for (const UV& point : loop.chain[0].spline) add(point);
        add(loop.start);
        const int perSpan=8;
        const int capacity=(int(input.size())/2-1)*perSpan+1;
        std::vector<double> out(size_t(capacity)*2,0);
        const int wrote=rad3d_spline_samples_v1(input.data(),int(input.size()/2),1,perSpan,
                                                out.data(),capacity);
        bool onCircle=true;
        for (int i=0;i<wrote;++i)
            if (!nearValue(std::hypot(out[2*i],out[2*i+1]),10,0.4)) onCircle=false;
        check(wrote==capacity && nearValue(out[0],10) && nearValue(out[1],0) &&
              onCircle && nearValue(out[2*(wrote-1)],10),
              "C ABI spline samples span the closed loop and stay on the drawn circle");
    }
    Solid solid=Solid::form(Plane::base(0),loop,Form::Extrude,10);
    const double volume=solid.metrics().volume_mm3;
    std::cout<<"INFO spline volume "<<volume<<std::endl;
    check(nearValue(volume,area*10,area*0.08) && volume>2950 && volume<3300,
          "a closed spline extrudes to a valid solid");

    {
        Sketch bad;
        bad.plane=Plane::base(0);
        Profile k=loop;
        k.chain[0].through=UV{0,0};
        bad.profiles={k};
        bool rejected=false;
        try { bad.validate(); } catch (const std::exception&) { rejected=true; }
        check(rejected,"spline with an arc through point is rejected");
        bad.profiles={loop};
        bad.profiles[0].chain[0].spline[2]=bad.profiles[0].chain[0].spline[1];
        rejected=false;
        try { bad.validate(); } catch (const std::exception&) { rejected=true; }
        check(rejected,"spline with a repeated knot is rejected");
        bad.profiles={loop};
        Constraint c;
        c.kind=ConstraintKind::Horizontal;
        c.a.contour=0; c.a.vertex=0; c.edge=0;
        check(!constraints::add(bad,c).ok() &&
              constraints::editDimension(bad,0,0,5).code==constraints::Code::InvalidReference,
              "splines reject straight-line constraints and numeric dimensions");
    }

    Document doc;
    SketchFeatureRequest request;
    request.sketch.plane=Plane::base(0);
    request.sketch.name=L"样条轮廓";
    request.sketch.visible=true;
    request.sketch.profiles={loop};
    request.operation=FeatureOp::NewBody;
    request.form=0;
    request.extent=10;
    request.name=L"样条实体";
    request.keepSketchVisible=true;
    const int body=doc.applySketchFeature(request);
    const double initial=doc.get(body).solid.metrics().volume_mm3;
    check(body>0 && doc.sketches().size()==1 && nearValue(initial,volume,1e-6),
          "document forms a solid from the spline sketch");

    TempDir temp;
    const auto path=temp.path/"spline.rad3d";
    files::save(doc,path);
    const auto bytes=readBytes(path);
    check(contains(bytes,"\"schemaVersion\":15") && contains(bytes,"\"sketch-spline-v1\"") &&
          contains(bytes,"\"spline\""),"spline saves as schema 15 with the sketch-spline feature");
    int schema=0;
    auto opened=files::open(path,&schema);
    check(schema==15 && opened.sketches().size()==1 &&
          opened.sketches()[0].profiles.size()==1 &&
          opened.sketches()[0].profiles[0].closed() &&
          opened.sketches()[0].profiles[0].chain[0].spline.size()==7,
          "schema 15 reopens the spline with all interior knots");
    std::string reason;
    check(opened.rebuildFeatureHistory(reason) && nearValue(volumeOf(opened),initial,1e-3),
          "spline extrusion rebuilds from persisted geometry");

    // Transforms (rotate/mirror/pattern instances) must carry the spline knots.
    Sketch rotated=opened.sketch(opened.sketches()[0].id);
    auto rotate=sketch_tools::Request{"rotate"};
    rotate.contours={0};
    rotate.value=90;
    sketch_tools::apply(rotated,rotate);
    check(rotated.profiles.size()==1 && rotated.profiles[0].chain[0].spline.size()==7 &&
          nearValue(rotated.profiles[0].chain[0].spline[0].u,-7.0710678,1e-2) &&
          nearValue(rotated.profiles[0].chain[0].spline[0].v,7.0710678,1e-2) &&
          nearValue(rotated.profiles[0].chain[0].spline[1].u,-10,1e-2) &&
          nearValue(rotated.profiles[0].chain[0].spline[1].v,0,1e-2),
          "rotate transforms interior spline knots with the curve");
    Sketch patterned=opened.sketch(opened.sketches()[0].id);
    auto pattern=sketch_tools::Request{"linearPattern"};
    pattern.contours={0};
    pattern.count=2;
    pattern.point={30,0};
    sketch_tools::apply(patterned,pattern);
    check(patterned.profiles.size()==2 && patterned.profiles[1].chain[0].spline.size()==7 &&
          nearValue(patterned.profiles[1].start.u,40,1e-5) &&
          nearValue(patterned.profiles[1].chain[0].spline[0].u,37.0710678,1e-2),
          "linear pattern copies the spline knots shifted with its instance");
    Sketch trimmed=opened.sketch(opened.sketches()[0].id);
    auto trim=sketch_tools::Request{"trim"};
    trim.contours={0};
    trim.edge=0;
    trim.point={10,0};
    bool trimRejected=false;
    try { sketch_tools::apply(trimmed,trim); } catch (const std::exception& e) {
        trimRejected=std::string(e.what()).find("样条暂不支持修剪")!=std::string::npos;
    }
    check(trimRejected,"trim rejects spline edges with a clear message");
    bool offsetRejected=false;
    auto offset=sketch_tools::Request{"offset"};
    offset.contours={0};
    offset.value=1;
    try { sketch_tools::apply(trimmed,offset); } catch (const std::exception& e) {
        offsetRejected=std::string(e.what()).find("样条暂不支持偏移")!=std::string::npos;
    }
    check(offsetRejected,"offset rejects spline edges with a clear message");
}

Profile splineChain() {
    Profile p;
    p.start={0,20};
    p.chain.push_back(Segment{{20,20}});
    p.chain.push_back(Segment{{30,35},std::nullopt,std::nullopt,{{23,31},{27,34}}});
    p.chain.push_back(Segment{{0,20}});
    return p;
}

void verifyEraseSelection() {
    Sketch s;
    s.plane=Plane::base(0);
    s.name=L"删除测试";
    s.profiles={Profile::rectangle({0,0},{20,10}),Profile::circle({50,0},5),splineChain()};
    Constraint c;
    c.kind=ConstraintKind::Horizontal; c.a.contour=0; c.a.vertex=0; c.edge=0; c.id=1;
    check(constraints::add(s,c).ok(),"erase fixture: horizontal constraint accepted");
    c=Constraint{}; c.kind=ConstraintKind::Radius; c.a.contour=1; c.a.vertex=0; c.id=2; c.value=5;
    check(constraints::add(s,c).ok(),"erase fixture: radius constraint accepted");
    c=Constraint{}; c.kind=ConstraintKind::Horizontal; c.a.contour=2; c.a.vertex=0; c.edge=0; c.id=3;
    check(constraints::add(s,c).ok(),"erase fixture: spline-chain horizontal constraint accepted");
    check(constraints::check(s).ok(),"erase fixture: initial sketch checks clean");

    Sketch batch=s;
    constraints::eraseSelection(batch,{{0,0},{1,0}});
    check(batch.profiles.size()==2 && batch.profiles[0].chain.size()==3 && !batch.profiles[0].closed(),
          "batch erase drops the selected edge and circle and keeps the spline chain");
    check(batch.profiles[1].chain.size()==3 && batch.profiles[1].chain[1].spline.size()==2,
          "batch erase leaves an untouched spline chain and its knots intact");
    check(batch.constraints.size()==1 && batch.constraints[0].id==3 &&
          batch.constraints[0].a.contour==1,
          "batch erase prunes edited contours and shifts higher constraint references");
    batch.validate();
    check(constraints::check(batch).ok(),"batch-erased sketch remains valid");

    Sketch rect;
    rect.plane=Plane::base(0);
    rect.name=L"矩形";
    rect.profiles={Profile::rectangle({0,0},{20,10})};
    constraints::eraseSelection(rect,{{0,0},{0,2}});
    check(rect.profiles.size()==1 && rect.profiles[0].chain.size()==2 &&
          !rect.profiles[0].closed() &&
          nearValue(rect.profiles[0].start.u,20) && nearValue(rect.profiles[0].start.v,0) &&
          nearValue(rect.profiles[0].chain[0].end.u,20) && nearValue(rect.profiles[0].chain[0].end.v,10) &&
          rect.profiles[0].chain[1].restart.has_value() &&
          nearValue(rect.profiles[0].chain[1].restart->u,0) &&
          nearValue(rect.profiles[0].chain[1].restart->v,10) &&
          nearValue(rect.profiles[0].chain[1].end.u,0) && nearValue(rect.profiles[0].chain[1].end.v,0),
          "two non-adjacent edges of one closed chain leave two marked runs");
    rect.validate();
    constraints::eraseSelection(rect,{{0,0}});
    check(rect.profiles.empty(),
          "erasing one of two remaining edges removes the whole profile");

    // C ABI: one batch command is one undo step; legacy single erase still works.
    Document doc;
    std::string error;
    check(doc.replaceSketch(s,false,error),"sketch-only document created for C ABI erase");
    TempDir temp;
    const auto path=temp.path/"erase.rad3d";
    files::save(doc,path);
    rad3d_session* raw=rad3d_open_project(path.string().c_str());
    check(raw!=nullptr,"schema 15 sketch-only project opens through the C API");
    struct Closer { rad3d_session* p; ~Closer(){ if(p) rad3d_session_destroy(p); } } closer{raw};
    const std::string before=rad3d_sketches_json(raw);
    const char* picks=R"({"action":"erase","id":1,"picks":[{"kind":"edge","contour":0,"index":0},{"kind":"circle","contour":1,"index":0}]})";
    rad3d_session* erased=rad3d_sketch_next(raw,rad3d_revision(raw),picks);
    check(erased!=nullptr,"C ABI erases a batch of sketch elements");
    if (erased) {
        const std::string after=rad3d_sketches_json(erased);
        check(countOf(after,"\"radius\":")==2 && contains(after,"\"spline\"") &&
              !contains(after,"\"kind\":\"radius\"") && contains(after,"\"contour\":1"),
              "C ABI batch erase returns the edited sketch in one snapshot");
        check(rad3d_undo(erased)==0 && rad3d_sketches_json(erased)==before,
              "one undo restores every element removed by the batch");
        check(rad3d_can_redo(erased)==1 &&
              rad3d_redo(erased)==0 && rad3d_sketches_json(erased)==after,
              "batch erase is a single redo step");
        rad3d_session_destroy(erased);
    }
    rad3d_session* legacy=rad3d_sketch_next(raw,rad3d_revision(raw),
        R"({"action":"erase","id":1,"contour":0,"edge":0})");
    check(legacy!=nullptr && countOf(rad3d_sketches_json(legacy),"\"radius\":")==3,
          "legacy single-element erase C ABI remains supported");
    if (legacy) {
        check(rad3d_undo(legacy)==0 && rad3d_sketches_json(legacy)==before,
              "legacy erase still has a single undo step");
        rad3d_session_destroy(legacy);
    }
    rad3d_session* vertex=rad3d_sketch_next(raw,rad3d_revision(raw),
        R"({"action":"erase","id":1,"picks":[{"kind":"vertex","contour":0,"index":0}]})");
    check(vertex==nullptr &&
          std::string(rad3d_last_error()).find("请选择独立点、边或圆")!=std::string::npos,
          "vertex-only delete is rejected without changing the source");
    if (vertex) rad3d_session_destroy(vertex);
    rad3d_session_destroy(raw);
    closer.p=nullptr;
}

void verifyHandledSplines() {
    auto makeFit=[](const std::vector<UV>& full,const std::vector<UV>& handles) {
        Profile p;
        p.start=full.front();
        Segment s;
        s.end=full.back();
        s.splineKind=SplineKind::Fit;
        s.spline.assign(full.begin()+1,full.end()-1);
        s.splineHandles=handles;
        p.chain={s};
        return p;
    };
    auto makeControl=[](const std::vector<UV>& control) {
        Profile p;
        p.start=control.front();
        Segment s;
        s.end=control.back();
        s.splineKind=SplineKind::Control;
        s.spline.assign(control.begin()+1,control.end()-1);
        p.chain={s};
        return p;
    };
    auto profileSamples=[](const Profile& profile,int perSpan) {
        const Segment& segment=profile.chain[0];
        std::vector<double> uv,handles;
        auto add=[&](const UV& point){ uv.push_back(point.u); uv.push_back(point.v); };
        add(profile.start);
        for (const UV& knot:segment.spline) add(knot);
        add(segment.end);
        for (const UV& handle:segment.splineHandles) { handles.push_back(handle.u); handles.push_back(handle.v); }
        const int count=int(uv.size()/2);
        const int spans=std::max(1,count-1);
        const int effective=segment.splineKind==SplineKind::Control
            ? std::max(perSpan,8*spans) : spans*perSpan;
        const int capacity=effective+1;
        std::vector<double> out(size_t(capacity)*2,0);
        const int wrote=rad3d_spline_samples_v2(uv.data(),count,
            handles.empty()?nullptr:handles.data(),int(handles.size()/2),
            int(segment.splineKind),perSpan,out.data(),capacity);
        std::vector<UV> points;
        for (int i=0;i<wrote;++i) points.push_back({out[2*i],out[2*i+1]});
        return points;
    };
    {
        double points[]={0,0, 3,4, 12,-2, 20,3};
        double arms[16]{};
        unsigned char pins[4]{};
        check(rad3d_spline_fit_v1(points,4,arms,pins,0)==1,"centripetal natural fit");
        for (int i=1;i<3;++i) {
            auto chord=[&](int j){return std::hypot(points[2*j]-points[2*j-2],points[2*j+1]-points[2*j-1]);};
            for (int axis=0;axis<2;++axis) {
                const int k=4*i+axis;
                const double p=points[2*i+axis];
                check(nearValue((p-arms[k])/std::sqrt(chord(i)),(arms[k+2]-p)/std::sqrt(chord(i+1)),1e-8),
                      "first derivatives match");
                check(nearValue((p-2*arms[k]+arms[k-2])/chord(i),(p-2*arms[k+2]+arms[k+4])/chord(i+1),1e-8),
                      "second derivatives match");
            }
        }
        pins[1]=1;
        arms[4]=2; arms[5]=4; arms[6]=5; arms[7]=4;
        check(rad3d_spline_fit_v1(points,4,arms,pins,0) && arms[4]==2 && arms[6]==5 &&
              rad3d_spline_fit_v1(points,4,arms,pins,1) && !pins[0] && pins[1] && !pins[2] && !pins[3],
              "manual tangent is preserved and recovered");
        points[2]=points[3]=0;
        check(!rad3d_spline_fit_v1(points,4,arms,pins,0),"reject coincident fit points");
    }
    {
        auto local=makeControl({{0,0},{5,4},{10,6},{15,1},{20,7},{25,6},{30,1},{35,0}});
        local.chain[0].splineKind=SplineKind::ControlBSpline;
        const auto before=profileSamples(local,80);
        local.chain[0].spline[0].v+=5;
        const auto after=profileSamples(local,80);
        check(before.size()==81 && after.size()==81 && !nearValue(before[10].v,after[10].v) &&
              nearValue(before[60].v,after[60].v,1e-9),"bounded control spline has local support");
        Sketch sketch;
        sketch.name=L"控制曲线";
        sketch.plane=Plane::base(0);
        sketch.profiles={local};
        Document doc;
        std::string why;
        check(doc.replaceSketch(sketch,false,why),"control B-spline accepted");
        TempDir dir;
        const auto file=dir.path/"control4.rad3d";
        files::save(doc,file);
        int schema=0;
        auto opened=files::open(file,&schema);
        check(schema==17 && opened.sketches().at(0).profiles.at(0).chain.at(0).splineKind==SplineKind::ControlBSpline,
              "control B-spline schema 17 roundtrip");
    }
    const std::vector<UV> fitKnots={{0,0},{10,10},{20,0}};
    const std::vector<UV> fitHandles={{0,0},{4,0},{6,10},{14,10},{16,0},{20,0}};
    Profile fit=makeFit(fitKnots,fitHandles);
    check(!fit.closed() && fit.chain.size()==1 && !fit.chain[0].spline.empty(),
          "fit spline stores on-curve knots and tangent handles");
    check(fit.dimension(0)>20,"fit spline dimension follows the Hermite curve");
    {
        Sketch sk;
        sk.name=L"拟合样条";
        sk.plane=Plane::base(0);
        sk.profiles={fit};
        sk.validate();
        const auto samples=profileSamples(sk.profiles[0],8);
        check(samples.size()==(fitKnots.size()-1)*8+1 &&
              nearValue(samples.front().u,0) && nearValue(samples.back().u,20),
              "fit cubic Hermite chain samples both spans");
        check(nearValue(samples[4].u,5,0.2) && samples[4].v>2.0,
              "fit spline passes through its interior knot neighborhood");
        Profile closed;
        closed.start=fit.start;
        closed.chain=fit.chain;
        closed.chain.push_back(Segment{closed.start});
        const auto analysis=regions::analyze({closed});
        check(analysis.ok() && analysis.regions.size()==1 && analysis.regions[0].area>40,
              "fit spline plus closing line forms a valid region");
        Solid solid=Solid::form(Plane::base(0),closed,Form::Extrude,10);
        check(nearValue(solid.metrics().volume_mm3,analysis.regions[0].area*10,analysis.regions[0].area*0.2),
              "fit spline region extrudes through the shared OCCT curve");
    }
    // Quadratic and cubic Bezier control polygons: A,C are on-curve endpoints,
    // B (and C) are external control points; the whole curve is one Bezier.
    Profile quad=makeControl({{0,0},{10,12},{20,0}});
    {
        Sketch sk;
        sk.name=L"控制样条";
        sk.plane=Plane::base(0);
        sk.profiles={quad};
        sk.validate();
        const auto samples=profileSamples(quad,16);
        check(samples.size()==17 && nearValue(samples[8].u,10,1e-6) && nearValue(samples[8].v,6,1e-6),
              "quadratic Bezier A-B-C has its midpoint at (A+2B+C)/4");
        Profile closed;
        closed.start=quad.start;
        closed.chain=quad.chain;
        closed.chain.push_back(Segment{closed.start});
        const auto analysis=regions::analyze({closed});
        check(analysis.ok() && analysis.regions.size()==1 && analysis.regions[0].area>50,
              "quadratic Bezier plus closing line forms a valid region");
        Solid solid=Solid::form(Plane::base(0),closed,Form::Extrude,10);
        check(nearValue(solid.metrics().volume_mm3,analysis.regions[0].area*10,analysis.regions[0].area*0.2),
              "quadratic Bezier region extrudes through the shared OCCT curve");
    }
    Profile cubic=makeControl({{0,0},{8,15},{14,-5},{24,6}});
    {
        Sketch sk;
        sk.name=L"三次控制样条";
        sk.plane=Plane::base(0);
        sk.profiles={cubic};
        sk.validate();
        const auto samples=profileSamples(cubic,16);
        const size_t mid=samples.size()/2;
        const double ex=(0+3*8+3*14+24)/8.0, ey=(0+3*15+3*(-5)+6)/8.0;
        check(samples.size()%2==1 && nearValue(samples[mid].u,ex,1e-6) && nearValue(samples[mid].v,ey,1e-6),
              "cubic Bezier A-B-C-D has its midpoint at (A+3B+3C+D)/8");
    }
    Profile quartic=makeControl({{0,0},{4,8},{10,-4},{16,10},{24,0}});
    {
        Sketch sk;
        sk.name=L"四次控制样条";
        sk.plane=Plane::base(0);
        sk.profiles={quartic};
        sk.validate();
        const auto samples=profileSamples(quartic,16);
        check(samples.size()>=33 && quartic.chain[0].spline.size()==3,
              "five control points form a quartic Bezier (N-degree continuation)");
    }
    {
        Sketch bad;
        bad.name=L"坏手柄";
        bad.plane=Plane::base(0);
        Profile broken=fit;
        broken.chain[0].splineHandles.pop_back();
        bad.profiles={broken};
        bool rejected=false;
        try { bad.validate(); } catch (const std::exception&) { rejected=true; }
        check(rejected,"fit spline rejects a mismatched handle list");
        bad.profiles={quad};
        bad.profiles[0].chain[0].splineHandles={{0,0},{1,1},{2,2},{3,3},{4,4}};
        rejected=false;
        try { bad.validate(); } catch (const std::exception&) { rejected=true; }
        check(rejected,"control spline rejects a mismatched handle list");
    }
    // Mode-aware samples and schema 16 round trip.
    {
        std::vector<double> full={0,0,10,10,20,0};
        std::vector<double> handles={0,0,4,0,6,10,14,10,16,0,20,0};
        std::vector<double> out(17*2,0);
        const int wrote=rad3d_spline_samples_v2(full.data(),3,handles.data(),6,1,8,out.data(),17);
        check(wrote==17 && nearValue(out[0],0) && nearValue(out[32],20),
              "C ABI v2 samples a fit Hermite chain");
        std::vector<double> control={0,0,10,12,20,0};
        const int quadWrote=rad3d_spline_samples_v2(control.data(),3,nullptr,0,2,16,out.data(),17);
        check(quadWrote==17 && nearValue(out[16],10,1e-6) && nearValue(out[17],6,1e-6),
              "C ABI v2 samples a quadratic Bezier control polygon");
    }
    {
        Document doc;
        Sketch sk;
        sk.name=L"两种样条模式";
        sk.plane=Plane::base(0);
        sk.profiles={fit,quad,cubic,quartic};
        std::string error;
        check(doc.replaceSketch(sk,false,error),"mode spline document created");
        TempDir temp;
        const auto path=temp.path/"modes.rad3d";
        files::save(doc,path);
        const auto bytes=readBytes(path);
        check(contains(bytes,"\"schemaVersion\":16") && contains(bytes,"\"sketch-spline-modes-v1\"") &&
              contains(bytes,"\"splineKind\":\"fit\"") && contains(bytes,"\"splineKind\":\"control\"") &&
              contains(bytes,"\"splineHandles\""),
              "fit/control splines persist as schema 16 with the mode feature flag");
        int schema=0;
        auto opened=files::open(path,&schema);
        check(schema==16 && opened.sketches().size()==1 &&
              opened.sketches()[0].profiles.size()==4 &&
              opened.sketches()[0].profiles[0].chain[0].splineKind==SplineKind::Fit &&
              opened.sketches()[0].profiles[0].chain[0].splineHandles.size()==6 &&
              opened.sketches()[0].profiles[1].chain[0].splineKind==SplineKind::Control &&
              opened.sketches()[0].profiles[3].chain[0].spline.size()==3,
              "schema 16 reopens fit knots, handles and N-degree Bezier control polygons");
        rad3d_session* raw=rad3d_open_project(path.string().c_str());
        check(raw!=nullptr,"schema 16 project opens through the C API");
        if (raw) rad3d_session_destroy(raw);
        auto rotated=opened.sketch(opened.sketches()[0].id);
        auto rotate=sketch_tools::Request{"rotate"};
        rotate.contours={0,1};
        rotate.value=90;
        sketch_tools::apply(rotated,rotate);
        check(rotated.profiles[0].chain[0].splineKind==SplineKind::Fit &&
              rotated.profiles[0].chain[0].splineHandles.size()==6 &&
              nearValue(rotated.profiles[0].chain[0].splineHandles[1].u,0,1e-2) &&
              nearValue(rotated.profiles[0].chain[0].splineHandles[1].v,4,1e-2) &&
              rotated.profiles[1].chain[0].splineKind==SplineKind::Control &&
              nearValue(rotated.profiles[1].chain[0].spline[0].u,-12,1e-2),
              "rotate transforms fit handles and control points with their mode");
        auto trim=sketch_tools::Request{"trim"};
        trim.contours={0}; trim.edge=0; trim.point={0,0};
        bool trimRejected=false;
        try { sketch_tools::apply(rotated,trim); } catch (const std::exception& e) {
            trimRejected=std::string(e.what()).find("样条暂不支持修剪")!=std::string::npos;
        }
        check(trimRejected,"trim rejects fit splines with a clear message");
    }
}
} // namespace

void verifyFeaturesIO() {
    files::Path tempPath;
    {
        TempDir temp;
        tempPath=temp.path;
        Document rotor;
        const int id=rotor.add(L"绕边",Solid::box(20,10,5));
        ToolParams turn;
        turn.kind=ToolKind::RotateEdge;
        turn.elements={1};
        turn.value=std::numbers::pi/2;
        auto axis=rotor.get(id).solid.edgeFingerprint(1);
        rotor.applyToolFeature(id,turn);
        const auto path=temp.path/"axis.rad3d";
        files::save(rotor,path);
        auto reopened=files::open(path);
        check(reopened.feature(1).tool.kind==ToolKind::RotateEdge &&
              reopened.feature(1).edgeRefs.size()==1,"edge rotation persists reference");
        auto changed=reopened.feature(1);
        changed.tool.value=-std::numbers::pi/2;
        std::string reason;
        check(reopened.updateFeature(1,changed,reason),"edge rotation rebuilds");
        const auto fixed=reopened.get(id).solid.edgeFingerprint(1);
        check(std::hypot(fixed.midpoint.x-axis.midpoint.x,fixed.midpoint.y-axis.midpoint.y,
                         fixed.midpoint.z-axis.midpoint.z)<1e-6,"rotation preserves axis midpoint");
        auto scenario=buildScenario();
        verifyV5Fixtures(temp);
        verifyV6Fixtures(temp);
        verifyV5NewConstraints(temp);
        verifyHistoryRoundTrip(temp,scenario);
        verifyBrokenAndFlags(temp,scenario);
        verifySyntheticHistories(temp,scenario);
        verifyRejections(temp,scenario);
        verifySketchSupports();
        verifySplineFeature();
        verifyEraseSelection();
        verifyHandledSplines();
        verifyAdvancedSolids();
        verifyDirectEdits();
        verifySweepFeature();
        verifyLoftFeature();
    }
    check(!std::filesystem::exists(tempPath),"temporary features IO directory is removed");
    std::cout<<"Features IO checks: PASS ("<<passed<<")"<<std::endl;
}
