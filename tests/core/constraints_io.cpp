#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>
#include "archive.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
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
            auto candidate=base/("rad3d-constraints-io-"+std::to_string(std::random_device{}()));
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

// A single satisfied sketch covering every R17 constraint kind.
// contour 0: rectangle (0,0)-(80,50)
// contour 1: rectangle (80,20)-(0,0) (edge 2 runs +u, edge 3 runs +v)
// contour 2: circle centre (40,5) radius 5   (tangent to contour 0 edge 0)
// contour 3: circle centre (40,5) radius 3   (concentric with contour 2)
// contour 4: circle centre (50,5) radius 5   (externally tangent to contour 2)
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
    coincident.a=PointRef{0,1}; // (80,0) on contour 0
    coincident.b=PointRef{1,3}; // (80,0) on contour 1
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

bool sameConstraint(const Constraint& expected,const Constraint& actual) {
    if (expected.id!=actual.id || expected.kind!=actual.kind) return false;
    if (expected.a.contour!=actual.a.contour || expected.a.vertex!=actual.a.vertex) return false;
    if (expected.b.contour!=actual.b.contour || expected.b.vertex!=actual.b.vertex) return false;
    if (expected.edge!=actual.edge || expected.edgeB!=actual.edgeB) return false;
    return std::abs(expected.value-actual.value)<=1e-12;
}

std::string rectangleAndTwoCirclesSketch(const std::string& profiles,const std::string& constraints) {
    return std::string("{\"origin\":[0,0,0],\"normal\":[0,0,1],\"right\":[1,0,0],\"profiles\":[")+
           profiles+"],\"constraints\":["+constraints+"]}";
}
std::string projectBytesFromSketch(int schema,const std::string& sketchJson,bool futureFeature=false) {
    std::string manifest="{\"schemaVersion\":"+std::to_string(schema)+
        ",\"requiredFeatures\":"+(futureFeature?"[\"future-geometry\"]":"[]")+
        ",\"documentId\":\"TestDoc01\",\"revision\":0,\"nextSketchId\":2,\"units\":\"mm\",\"nextId\":1,"
        "\"objects\":[],\"sketches\":[{\"id\":1,\"name\":\"S\",\"visible\":true}]}";
    return archive::pack({{"manifest.json",manifest},{"sketches/1.json",sketchJson}});
}
// Default handcrafted geometry: rectangle (0,0)-(80,50), circle at (40,25) r5, circle at (50,25) r5.
std::string projectBytes(int schema,const std::string& constraintJson,bool futureFeature=false) {
    const std::string profiles=
        "{\"start\":[0,0],\"radius\":0,\"segments\":[{\"end\":[80,0]},{\"end\":[80,50]},{\"end\":[0,50]},{\"end\":[0,0]}]},"
        "{\"start\":[40,25],\"radius\":5,\"segments\":[]},"
        "{\"start\":[50,25],\"radius\":5,\"segments\":[]}";
    return projectBytesFromSketch(schema,rectangleAndTwoCirclesSketch(profiles,constraintJson),futureFeature);
}

void verifyAllKindsRoundTrip(const TempDir& temp) {
    Document doc;
    doc.add(L"块",Solid::box(10,10,10));
    auto all=allKindsSketch();
    const int sketchId=doc.putSketch(all);
    const auto idBefore=doc.documentId();
    const auto revBefore=doc.revision();
    check(!idBefore.empty() && revBefore>0,"R17 test document has identity and revision before saving");
    const auto path=temp.path/"all-kinds.rad3d";
    const auto receipt=files::save(doc,path);
    check(receipt.documentId==idBefore && receipt.revision==revBefore,
          "saving the R17 sketch returns the document identity and revision");
    const auto info=files::inspect(path);
    check(info.exists && info.valid && info.schemaVersion==7 && info.documentId==idBefore &&
          info.revision==revBefore && info.bytes==readBytes(path).size(),
          "inspect reports schema 7 and preserves documentId, revision, and byte size");
    const auto entries=archive::unpack(readBytes(path));
    const auto& manifest=entries.at("manifest.json");
    check(contains(manifest,"\"schemaVersion\":7"),"manifest.json stores schemaVersion 7");
    const auto& raw=entries.at("sketches/"+std::to_string(sketchId)+".json");
    check(contains(raw,"\"kind\":\"coincident\",\"a\":[0,1],\"b\":[1,3]") &&
          contains(raw,"\"kind\":\"horizontal\",\"contour\":0,\"edge\":0") &&
          contains(raw,"\"kind\":\"vertical\",\"contour\":0,\"edge\":1") &&
          contains(raw,"\"kind\":\"length\",\"contour\":0,\"edge\":0,\"value\":80"),
          "v5 sketch JSON serializes the legacy constraint kinds compactly");
    check(contains(raw,"\"kind\":\"parallel\",\"contour\":0,\"edge\":0,\"contourB\":1,\"edgeB\":2}") &&
          contains(raw,"\"kind\":\"perpendicular\",\"contour\":0,\"edge\":0,\"contourB\":1,\"edgeB\":3}") &&
          contains(raw,"\"kind\":\"equal_length\",\"contour\":0,\"edge\":0,\"contourB\":1,\"edgeB\":2}") &&
          contains(raw,"\"kind\":\"angle\",\"contour\":0,\"edge\":0,\"contourB\":1,\"edgeB\":3,\"value\":90"),
          "v5 sketch JSON serializes parallel/perpendicular/equal_length/angle with contourB, edgeB, and value");
    check(contains(raw,"\"kind\":\"concentric\",\"contour\":2,\"edge\":0,\"contourB\":3,\"edgeB\":0}") &&
          contains(raw,"\"kind\":\"tangent\",\"contour\":0,\"edge\":0,\"contourB\":2}") &&
          contains(raw,"\"kind\":\"tangent\",\"contour\":2,\"edge\":0,\"contourB\":4}") &&
          contains(raw,"\"kind\":\"radius\",\"contour\":2,\"edge\":0,\"value\":5"),
          "v5 sketch JSON serializes concentric, line/circle tangents, circle/circle tangent, and radius without tangent values");

    int version=0;
    auto opened=files::open(path,&version);
    check(version==7,"opening a new project reports schema version 7");
    check(opened.documentId()==idBefore && opened.revision()==revBefore,
          "v7 open preserves documentId and revision");
    check(opened.bodies().size()==1 && opened.sketches().size()==1,"v7 open restores bodies and sketches");
    const auto& round=opened.sketch(sketchId);
    check(round.constraints.size()==all.constraints.size(),"all 12 constraints of the 11 kinds survive the round trip");
    bool same=round.constraints.size()==all.constraints.size();
    for (size_t i=0; same && i<all.constraints.size(); ++i)
        same=sameConstraint(all.constraints[i],round.constraints[i]);
    check(same,"every constraint kind, ref, edgeB, and value round-trips exactly");
    check(constraints::check(round).ok(),"the reopened all-kinds sketch passes constraints::check");
    bool kinds[11]{};
    for (const auto& c:round.constraints) kinds[static_cast<int>(c.kind)]=true;
    bool everyKind=true;
    for (bool seen:kinds) everyKind=everyKind&&seen;
    check(everyKind,"the round trip covers all 11 ConstraintKind values");
}

void verifyOptionalFields(const TempDir& temp) {
    // Same-centre circles at y=5: tangent to edge 0 (y=0), concentric with each other.
    const std::string profiles=
        "{\"start\":[0,0],\"radius\":0,\"segments\":[{\"end\":[80,0]},{\"end\":[80,50]},{\"end\":[0,50]},{\"end\":[0,0]}]},"
        "{\"start\":[40,5],\"radius\":5,\"segments\":[]},"
        "{\"start\":[40,5],\"radius\":5,\"segments\":[]}";
    const std::string constraints=
        "{\"id\":1,\"kind\":\"length\",\"contour\":0,\"value\":80},"
        "{\"id\":2,\"kind\":\"radius\",\"contour\":1,\"value\":5},"
        "{\"id\":3,\"kind\":\"concentric\",\"contour\":1,\"contourB\":2},"
        "{\"id\":4,\"kind\":\"tangent\",\"contour\":0,\"contourB\":1}";
    const auto path=temp.path/"optional-fields.rad3d";
    writeBytes(path,projectBytesFromSketch(5,rectangleAndTwoCirclesSketch(profiles,constraints)));
    int version=0;
    auto doc=files::open(path,&version);
    const auto& s=doc.sketch(1);
    check(version==5 && s.constraints.size()==4,"v5 accepts omitted optional edge/edgeB fields");
    bool ok=s.constraints.size()==4;
    if (ok) {
        const auto& length=s.constraints[0];
        const auto& radius=s.constraints[1];
        const auto& concentric=s.constraints[2];
        const auto& tangent=s.constraints[3];
        ok=length.kind==ConstraintKind::Length && length.edge==0 && length.edgeB==0 && length.value==80 &&
           radius.kind==ConstraintKind::Radius && radius.edge==0 && radius.edgeB==0 && radius.value==5 &&
           concentric.kind==ConstraintKind::Concentric && concentric.a.contour==1 && concentric.b.contour==2 &&
           concentric.edge==0 && concentric.edgeB==0 &&
           tangent.kind==ConstraintKind::Tangent && tangent.a.contour==0 && tangent.b.contour==1 &&
           tangent.edge==0 && tangent.edgeB==0;
    }
    check(ok,"omitted edge/edgeB default to 0 for length, radius, concentric, and tangent");
    check(constraints::check(s).ok(),"the defaulted optional-field sketch passes constraints::check");
}

void verifySchemaGating(const TempDir& temp) {
    const std::string profiles=
        "{\"start\":[0,0],\"radius\":0,\"segments\":[{\"end\":[80,0]},{\"end\":[80,50]},{\"end\":[0,50]},{\"end\":[0,0]}]},"
        "{\"start\":[40,25],\"radius\":5,\"segments\":[]},"
        "{\"start\":[50,25],\"radius\":5,\"segments\":[]}";
    const std::vector<std::pair<std::string,std::string>> newKinds={
        {"parallel",R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0,"edgeB":1})"},
        {"perpendicular",R"({"id":1,"kind":"perpendicular","contour":0,"edge":0,"contourB":0,"edgeB":1})"},
        {"equal_length",R"({"id":1,"kind":"equal_length","contour":0,"edge":0,"contourB":0,"edgeB":2})"},
        {"concentric",R"({"id":1,"kind":"concentric","contour":1,"contourB":2})"},
        {"tangent",R"({"id":1,"kind":"tangent","contour":0,"edge":0,"contourB":1})"},
        {"angle",R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":1,"value":90})"},
        {"radius",R"({"id":1,"kind":"radius","contour":1,"edge":0,"value":5})"},
    };
    const auto v4Bad=temp.path/"v4-new-kind.rad3d";
    for (const auto& [kind,constraint] : newKinds) {
        writeBytes(v4Bad,projectBytesFromSketch(4,rectangleAndTwoCirclesSketch(profiles,constraint)));
        const auto before=readBytes(v4Bad);
        check(rejects([&]{ files::open(v4Bad); },"Unknown constraint") && readBytes(v4Bad)==before,
              "v4 schema rejects new constraint kind "+kind+" as Unknown constraint");
    }
    const auto v4Unknown=temp.path/"v4-unknown-kind.rad3d";
    writeBytes(v4Unknown,projectBytesFromSketch(4,rectangleAndTwoCirclesSketch(profiles,R"({"id":1,"kind":"helix","contour":0,"edge":0})")));
    check(rejects([&]{ files::open(v4Unknown); },"Unknown constraint"),"v4 schema rejects an unknown constraint kind");
    const auto v5Unknown=temp.path/"v5-unknown-kind.rad3d";
    writeBytes(v5Unknown,projectBytesFromSketch(5,rectangleAndTwoCirclesSketch(profiles,R"({"id":1,"kind":"helix","contour":0,"edge":0})")));
    check(rejects([&]{ files::open(v5Unknown); },"Unknown constraint"),"v5 schema rejects an unknown constraint kind");
    const auto v5EmptyKind=temp.path/"v5-empty-kind.rad3d";
    writeBytes(v5EmptyKind,projectBytesFromSketch(5,rectangleAndTwoCirclesSketch(profiles,R"({"id":1,"kind":"","contour":0,"edge":0})")));
    check(rejects([&]{ files::open(v5EmptyKind); },"Unknown constraint"),"v5 schema rejects an empty constraint kind");
}

void verifyFieldValidation(const TempDir& temp) {
    const auto path=temp.path/"invalid-fields.rad3d";
    auto bad=[&](int schema,const std::string& constraint,const std::string& what) {
        writeBytes(path,projectBytes(schema,constraint));
        const auto before=readBytes(path);
        check(rejects([&]{ files::open(path); }) && readBytes(path)==before,what);
    };
    bad(5,R"({"id":1,"kind":"radius","contour":1,"value":"5"})","string radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1,"value":null})","null radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1,"value":true})","boolean radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1})","missing radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","value":5})","missing radius contour is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0,"value":"80"})","string length value is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0})","missing length value is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0,"value":1e400})","nonfinite length value is rejected");
    bad(5,R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":1,"value":"90"})","string angle value is rejected");
    bad(5,R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":1})","missing angle value is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0,"edgeB":"1"})","string edgeB is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0,"edgeB":1.5})","fractional edgeB is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0})","missing edgeB on parallel is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"edgeB":1})","missing contourB on parallel is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":"0","edgeB":1})","string contourB is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0,"edgeB":7})","out-of-range edgeB is rejected");
    bad(5,R"({"id":1,"kind":"perpendicular","contour":0,"edge":0,"contourB":0,"edgeB":7})","out-of-range perpendicular edgeB is rejected");
    bad(5,R"({"id":1,"kind":"equal_length","contour":0,"edge":0,"contourB":0,"edgeB":7})","out-of-range equal_length edgeB is rejected");
    bad(5,R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":7,"value":90})","out-of-range angle edgeB is rejected");
    bad(5,R"({"id":1,"kind":"tangent","contour":0,"edge":0})","missing contourB on tangent is rejected");
    bad(5,R"({"id":1,"kind":"tangent","contour":0,"edge":"0","contourB":1})","string edge on tangent is rejected");
    bad(5,R"({"id":1,"kind":"tangent","contour":0,"edge":0,"contourB":9})","out-of-range contourB on tangent is rejected");
    bad(5,R"({"id":1,"kind":"concentric","contour":1})","missing contourB on concentric is rejected");
    bad(5,R"({"id":1,"kind":"concentric","contour":1,"contourB":"2"})","string contourB on concentric is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0,"edge":1.0,"value":50})","fractional edge is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1,"edge":false,"value":5})","boolean edge is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1,"value":0})","zero radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":1,"value":-5})","negative radius value is rejected");
    bad(5,R"({"id":1,"kind":"radius","contour":0,"value":5})","radius on a line contour is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0,"value":0})","zero length value is rejected");
    bad(5,R"({"id":1,"kind":"length","contour":0,"value":-5})","negative length value is rejected");
    bad(5,R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":1,"value":0})","zero angle is rejected");
    bad(5,R"({"id":1,"kind":"angle","contour":0,"edge":0,"contourB":0,"edgeB":1,"value":180})","180 degree angle is rejected");
    bad(5,R"({"id":1,"kind":"parallel","contour":0,"edge":0,"contourB":0,"edgeB":1})","unsatisfied parallel is rejected on open");
    bad(5,R"({"id":1,"kind":"concentric","contour":1,"contourB":2})","unsatisfied concentric is rejected on open");
    bad(5,R"({"id":1,"kind":"tangent","contour":0,"edge":0,"contourB":1})","unsatisfied tangent is rejected on open");
}

void verifyHeaderAndFuture(const TempDir& temp) {
    const auto future=temp.path/"future.rad3d";
    const auto constraint=R"({"id":1,"kind":"horizontal","contour":0,"edge":0})";
    // v8 is supported, but this legacy manifest lacks its required flags.
    writeBytes(future,projectBytes(8,constraint));
    check(rejects([&]{ files::open(future); }),"reject malformed v8 manifest");
    const auto futureBytes=projectBytes(999,constraint);
    writeBytes(future,futureBytes);
    const auto futureInfo=files::inspect(future);
    check(!futureInfo.valid && futureInfo.schemaVersion==0 && contains(futureInfo.error,"schemaVersion range"),
          "inspect rejects unknown schema before parsing feature flags");
    check(rejects([&]{ files::open(future); }),"open rejects future schema version 999");
    check(readBytes(future)==futureBytes,"rejected future-version open leaves the file untouched");

    const auto feature=temp.path/"feature.rad3d";
    writeBytes(feature,projectBytes(5,R"({"id":1,"kind":"horizontal","contour":0,"edge":0})",true));
    check(rejects([&]{ files::open(feature); }),"v5 project with unknown requiredFeatures is rejected");

    const auto noId=temp.path/"no-id.rad3d";
    writeBytes(noId,archive::pack({{"manifest.json",
        R"({"schemaVersion":5,"requiredFeatures":[],"revision":0,"nextSketchId":1,"units":"mm","nextId":1,"objects":[],"sketches":[]})"}}));
    check(rejects([&]{ files::open(noId); }),"v5 manifest without documentId is rejected");
    const auto noRev=temp.path/"no-rev.rad3d";
    writeBytes(noRev,archive::pack({{"manifest.json",
        R"({"schemaVersion":5,"requiredFeatures":[],"documentId":"TestDoc01","nextSketchId":1,"units":"mm","nextId":1,"objects":[],"sketches":[]})"}}));
    check(rejects([&]{ files::open(noRev); }),"v5 manifest without revision is rejected");
}

void verifyV4Fixtures(const TempDir& temp) {
    const auto fixtures=files::Path(RAD3D_FIXTURES)/"v4";
    const auto samplePath=fixtures/"sample-a.rad3d";
    const auto constrainedPath=fixtures/"constrained.rad3d";
    const auto sampleBytes=readBytes(samplePath);
    const auto constrainedBytes=readBytes(constrainedPath);
    check(sampleBytes.size()==9000 && constrainedBytes.size()==1028,"v4 fixtures exist with 9000/1028 bytes");

    int version=0;
    auto sample=files::open(samplePath,&version);
    check(version==4,"v4 sample-a fixture opens and reports schema version 4");
    check(sample.documentId()=="00511c1630318ee20481fd82799019c0" && sample.revision()==0,
          "v4 sample-a retains its documentId and revision");
    check(sample.bodies().size()==1 && sample.sketches().size()==2,
          "v4 sample-a contains one body and two sketches");
    double sampleVolume=0;
    for (const auto& body:sample.bodies()) sampleVolume+=body.solid.metrics().volume_mm3;
    check(std::abs(sampleVolume-23482.4071053)<=1e-6,
          "v4 sample-a body volume is 23482.4071053 mm3");
    const auto& rect=sample.sketch(1);
    check(rect.profiles.size()==1 && rect.profiles[0].rectangleShape() && rect.constraints.empty() &&
          std::abs(rect.profiles[0].dimension(0)-80)<1e-9 && std::abs(rect.profiles[0].dimension(1)-50)<1e-9 &&
          !rect.visible,
          "v4 sample-a sketch 1 is a hidden 80x50 rectangle without constraints");
    const auto& circle=sample.sketch(2);
    check(circle.profiles.size()==1 && circle.profiles[0].radius==5 &&
          circle.profiles[0].start.u==40 && circle.profiles[0].start.v==25 &&
          circle.profiles[0].chain.empty() && circle.constraints.empty() && !circle.visible,
          "v4 sample-a sketch 2 is a hidden radius-5 circle at (40,25)");

    auto constrained=files::open(constrainedPath,&version);
    check(version==4,"v4 constrained fixture opens and reports schema version 4");
    check(constrained.documentId()=="93dacc1cad530e6095f80569de02a998" && constrained.revision()==0 &&
          constrained.bodies().empty() && constrained.sketches().size()==1,
          "v4 constrained retains its documentId, revision, and single sketch");
    const auto& cs=constrained.sketch(1);
    check(cs.visible && cs.profiles.size()==2 && cs.profiles[0].chain.size()==4 &&
          cs.profiles[0].rectangleShape() && std::abs(cs.profiles[0].dimension(0)-80)<1e-9 &&
          std::abs(cs.profiles[0].dimension(1)-50)<1e-9,
          "v4 constrained profile 0 is an 80x50 rectangle");
    check(cs.profiles[1].radius==5 && cs.profiles[1].start.u==40 && cs.profiles[1].start.v==25 &&
          cs.profiles[1].chain.empty(),"v4 constrained profile 1 is a radius-5 circle at (40,25)");
    check(cs.constraints.size()==6,"v4 constrained retains six constraints");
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
    check(constraintsMatch,"v4 constrained constraints decode as H/H/V/V/Length(80)/Length(50)");
    check(constraints::check(cs).ok(),"v4 constrained sketch passes constraints::check after opening");
    check(readBytes(samplePath)==sampleBytes && readBytes(constrainedPath)==constrainedBytes,
          "opening both v4 fixtures leaves their original bytes unchanged");

    const auto sampleV7Path=temp.path/"sample-a-v7.rad3d";
    files::save(sample,sampleV7Path);
    auto sampleInfo=files::inspect(sampleV7Path);
    check(sampleInfo.valid && sampleInfo.schemaVersion==7 && sampleInfo.documentId==sample.documentId() &&
          sampleInfo.revision==0,"re-saving the opened v4 sample writes schema 7 with identity and revision retained");
    const auto sampleEntries=archive::unpack(readBytes(sampleV7Path));
    check(contains(sampleEntries.at("manifest.json"),"\"schemaVersion\":7"),
          "migrated sample-a manifest declares schemaVersion 7");
    auto sampleAgain=files::open(sampleV7Path,&version);
    check(version==7 && sampleAgain.documentId()==sample.documentId() && sampleAgain.revision()==0 &&
          sampleAgain.bodies().size()==1 && sampleAgain.sketches().size()==2,
          "migrated sample-a reopens as v7 with its identity, revision, and content retained");
    double sampleAgainVolume=0;
    for (const auto& body:sampleAgain.bodies()) sampleAgainVolume+=body.solid.metrics().volume_mm3;
    check(std::abs(sampleAgainVolume-23482.4071053)<=1e-6,"migrated sample-a keeps its body volume");
    check(sampleAgain.sketch(1).profiles.size()==1 && sampleAgain.sketch(1).profiles[0].rectangleShape() &&
          sampleAgain.sketch(2).profiles.size()==1 && sampleAgain.sketch(2).profiles[0].radius==5,
          "migrated sample-a keeps its rectangle and circle sketches");
    check(sampleAgain.get(1).color=="#4A90D9" && sampleAgain.get(1).material=="ABS",
          "migrated v4 sample-a body receives the default appearance");

    const auto constrainedV7Path=temp.path/"constrained-v7.rad3d";
    files::save(constrained,constrainedV7Path);
    auto constrainedInfo=files::inspect(constrainedV7Path);
    check(constrainedInfo.valid && constrainedInfo.schemaVersion==7 &&
          constrainedInfo.documentId==constrained.documentId() && constrainedInfo.revision==0,
          "re-saving the opened v4 constrained fixture writes schema 7 with identity and revision retained");
    const auto constrainedEntries=archive::unpack(readBytes(constrainedV7Path));
    const auto& migratedSketch=constrainedEntries.at("sketches/1.json");
    check(!contains(migratedSketch,"\"edgeB\"") && !contains(migratedSketch,"\"contourB\"") &&
          contains(migratedSketch,"\"kind\":\"length\"") && contains(migratedSketch,"\"value\":80"),
          "legacy v4 constraints keep the compact encoding without edgeB or contourB");
    auto constrainedAgain=files::open(constrainedV7Path,&version);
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
          "v4 fixture originals remain byte-identical after migration saves");
}

void verifyLegacyFixturesReadable() {
    int version=0;
    const auto fixtures=files::Path(RAD3D_FIXTURES);
    auto v1=files::open(fixtures/"v1"/"mesh.rad3d",&version);
    check(version==1 && !v1.bodies().empty(),"v1 fixture remains readable as version 1");
    auto v2=files::open(fixtures/"v2"/"sketches.rad3d",&version);
    check(version==2 && !v2.sketches().empty(),"v2 fixture remains readable as version 2");
    auto v3=files::open(fixtures/"v3"/"constrained.rad3d",&version);
    check(version==3 && v3.sketches().size()==1 && v3.sketches()[0].constraints.size()==6,
          "v3 fixture remains readable as version 3");
}
} // namespace

void verifyConstraintsIO() {
    files::Path tempPath;
    {
        TempDir temp;
        tempPath=temp.path;
        verifyAllKindsRoundTrip(temp);
        {
            Document doc;
            Sketch s;
            s.name=L"rail-relations";
            s.plane=Plane::base(0);
            s.profiles={Profile::rectangle({0,0},{10,10}),Profile::rectangle({5,-5},{8,0})};
            s.constraints={constrain(1,ConstraintKind::Midpoint,0,0,1,0),
                           constrain(2,ConstraintKind::Symmetry,0,0,1,3)};
            s.constraints[0].b.vertex=3;
            doc.putSketch(s);
            const auto path=temp.path/"relations.rad3d";
            files::save(doc,path);
            int version=0;
            auto reopened=files::open(path,&version);
            const auto& restored=reopened.sketches().at(0).constraints;
            check(version==18 && restored.size()==2 && sameConstraint(s.constraints[0],restored[0]) &&
                  sameConstraint(s.constraints[1],restored[1]),"roundtrip midpoint and symmetry");
        }
        {
            Document doc;
            Sketch s;
            s.name=L"points";
            s.plane=Plane::base(0);
            s.profiles={Profile{{3,7},{},0,true},Profile::circle({10,3},2)};
            doc.putSketch(s);
            const auto path=temp.path/"points.rad3d";
            files::save(doc,path);
            int version=0;
            auto restored=files::open(path,&version).sketches().at(0);
            check(version==19 && restored.profiles[0].standalonePoint &&
                  restored.profiles[0].vertex(0).v==7,"roundtrip standalone point");
            auto regions=rad3d::regions::analyze(restored.profiles);
            check(regions.ok() && regions.cell(0).empty() && regions.cell(1)==std::vector<int>{1},
                  "standalone point does not break region selection");
            constraints::eraseSelection(restored,{{0,0}});
            check(restored.profiles.size()==1 && restored.profiles[0].radius==2,"erase only standalone point");
        }
        {
            Document doc;
            Sketch sketch;
            sketch.name=L"ellipse";
            sketch.plane=Plane::base(2);
            Profile oval{{4,5}};
            oval.ellipse=Ellipse{3,7,0.4};
            sketch.profiles={oval,Profile::circle({4,5},1)};
            doc.putSketch(sketch);
            const auto path=temp.path/"ellipse.rad3d";
            files::save(doc,path);
            int version=0;
            auto saved=files::open(path,&version).sketches().at(0);
            const auto& profile=saved.profiles[0];
            check(version==20 && profile.ellipse && profile.chain.empty() && profile.ellipse->angle==0.4 &&
                  profile.ellipse->x==3 && profile.ellipse->y==7,"analytic ellipse roundtrip");
            const auto analysis=regions::analyze(saved.profiles);
            check(analysis.cell(0)==std::vector<int>{0,1} && std::abs(analysis.regions[0].area-20*std::acos(-1.0))<1e-8,
                  "rotated ellipse with circular hole");
            const auto prism=Solid::form(saved.plane,profile,Form::Extrude,5);
            check(std::abs(prism.metrics().volume_mm3-105*std::acos(-1.0))<1e-5,"ellipse extrusion volume");
        }
        {
            Document doc;
            Sketch s;
            s.name=L"polygon guides";
            s.plane=Plane::base(0);
            Profile triangle{{0,0},{{{2,0}},{{1,std::sqrt(3.)}},{{0,0}}}};
            triangle.guideIsIncircle=false;
            s.profiles.push_back(triangle);
            triangle.guideIsIncircle=true;
            s.profiles.push_back(triangle);
            doc.putSketch(s);
            const auto path=temp.path/"polygon-guides.rad3d";
            files::save(doc,path);
            const auto saved=files::open(path).sketches().at(0);
            check(saved.profiles.size()==2 && saved.profiles[0].guideIsIncircle==false &&
                  saved.profiles[1].guideIsIncircle==true && saved.profiles[1].chain.size()==3,
                  "polygon guides roundtrip without additional geometry");
        }
        verifyOptionalFields(temp);
        verifySchemaGating(temp);
        verifyFieldValidation(temp);
        verifyHeaderAndFuture(temp);
        verifyV4Fixtures(temp);
        verifyLegacyFixturesReadable();
    }
    check(!std::filesystem::exists(tempPath),"temporary constraints IO directory is removed");
    std::cout<<"Constraints IO checks: PASS ("<<passed<<")"<<std::endl;
}
