#include <rad3d/files.hpp>
#include "../core/storage/archive.hpp"
#include <fstream>
#include <iostream>
#include <cmath>
#include <stdexcept>

using namespace rad3d;
namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout<<"PASS "<<what<<std::endl;
}
std::string bytes(const files::Path& f) {
    std::ifstream in(f,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
void bad(const archive::Entries& data,const char* reason) {
    std::ofstream("invalid-s2.rad3d",std::ios::binary)<<archive::pack(data);
    try { files::open("invalid-s2.rad3d"); }
    catch (const std::exception&) { check(true,reason); return; }
    throw std::runtime_error(reason);
}
}

void verifySketchObjects() {
    auto old=files::Path(RAD3D_FIXTURES)/"v1";
    std::ofstream("empty-v1.rad3d",std::ios::binary)<<archive::pack({
        {"manifest.json",R"({"schemaVersion":1,"units":"mm","nextId":1,"objects":[]})"}});
    for (auto f : {files::Path("empty-v1.rad3d"),old/"mesh.rad3d",old/"cut.rad3d"}) {
        auto before=bytes(f);
        int ver=0;
        auto legacy=files::open(f,&ver);
        check(ver==1 && legacy.sketches().empty(),"v1 read");
        files::Path dest="v7-"+f.filename().string();
        files::save(legacy,dest);
        auto upgraded=files::open(dest,&ver);
        check(ver==7 && bytes(f)==before && upgraded.bodies().size()==legacy.bodies().size(),"v1 migration to v7");
        for (auto& b:legacy.bodies()) {
            auto& other=upgraded.get(b.id);
            check(b.name==other.name && b.visible==other.visible &&
                (b.solid.isMesh()?b.solid.triangles()==other.solid.triangles():
                std::abs(b.solid.metrics().volume_mm3-other.solid.metrics().volume_mm3)<1e-6),"geometry retained");
        }
    }
    auto v2=files::Path(RAD3D_FIXTURES)/"v2";
    for (auto f : {v2/"sketches.rad3d",v2/"sketch-cut.rad3d"}) {
        auto before=bytes(f);
        int ver=0;
        auto legacy=files::open(f,&ver);
        check(ver==2,"v2 read");
        files::Path dest="v7-"+f.filename().string();
        files::save(legacy,dest);
        auto upgraded=files::open(dest,&ver);
        check(ver==7 && bytes(f)==before,"v2 migration to v7");
        check(upgraded.sketches().size()==legacy.sketches().size() &&
              upgraded.bodies().size()==legacy.bodies().size(),"v2 profiles and bodies retained");
        for (auto& b:legacy.bodies())
            check(std::abs(b.solid.metrics().volume_mm3-upgraded.get(b.id).solid.metrics().volume_mm3)<1e-6,
                  "v2 body geometry retained");
    }
    {
        auto legacy=files::open(v2/"sketches.rad3d");
        check(legacy.sketch(1).profiles[0].radius==1 && legacy.sketch(2).profiles[0].radius==4 &&
              legacy.sketch(3).profiles.empty() && legacy.sketch(4).profiles[0].chain[1].restart &&
              std::abs(legacy.sketch(5).profiles[0].dimension(0)-8)<1e-6,"v2 sketch profiles decoded");
    }
    auto v3=files::Path(RAD3D_FIXTURES)/"v3";
    for (auto f : {v3/"sample-a.rad3d",v3/"constrained.rad3d"}) {
        auto before=bytes(f);
        int ver=0;
        auto legacy=files::open(f,&ver);
        check(ver==3 && !legacy.documentId().empty(),"v3 read");
        files::Path dest="v7-"+f.filename().string();
        files::save(legacy,dest);
        auto upgraded=files::open(dest,&ver);
        check(ver==7 && bytes(f)==before && upgraded.bodies().size()==legacy.bodies().size() &&
              upgraded.sketches().size()==legacy.sketches().size(),"v3 migration to v7");
        for (auto& b:legacy.bodies())
            check(std::abs(b.solid.metrics().volume_mm3-upgraded.get(b.id).solid.metrics().volume_mm3)<1e-6,
                  "v3 body geometry retained");
    }
    Document doc;
    int host=doc.add(L"host",Solid::box(10,10,10));
    auto plane=doc.get(host).solid.facePlane(1);
    int id=doc.putSketch({0,L"圆",plane,{Profile::circle({2,3},1)},{},true});
    doc.remove(host);
    check(doc.bodies().empty() && doc.sketch(id).plane.normal.x==plane.normal.x,"detached plane");
    auto duplicate=doc.copySketch(id);
    auto changed=doc.sketch(duplicate);
    changed.name=L"副本"; changed.visible=false;
    changed.profiles[0].resizeElement(0,4);
    doc.putSketch(changed);
    check(doc.sketch(id).profiles[0].radius==1 && doc.sketch(duplicate).profiles[0].radius==4,"copy isolation");
    doc.undo();
    check(doc.sketch(duplicate).visible && doc.sketch(duplicate).profiles[0].radius==1,"edit undo");
    doc.redo();
    doc.removeSketch(id); doc.undo();
    int empty=doc.putSketch({0,L"empty",{},{},{},true});
    check(!doc.canRedo() && empty>duplicate && doc.nextBodyId()==host+1,"independent ids and branch");
    auto rect=Profile::rectangle({0,0},{4,5});
    rect.resizeElement(0,9);
    check(rect.rectangleShape() && rect.chain[1].end.u==9,"rectangle resize");
    rect.movePoint(0,{-1,0});
    check(rect.closed() && rect.chain.back().end.u==-1,"seam move");
    rect.erase(1);
    check(!rect.closed() && rect.chain.size()==3,"delete rectangle edge");
    auto from=rect.from(2);
    rect.erase(1);
    check(rect.chain.size()==2 && rect.chain[1].restart && rect.from(1).u==from.u,"no implicit bridge");
    int broken=doc.putSketch({0,L"open",{},{rect},{},true});
    Profile arc{{0,0},{{{10,0},UV{5,5}},{{0,0},{}}}};
    arc.resizeElement(0,8);
    int arcId=doc.putSketch({0,L"arc",Plane::base(1),{arc},{},true});
    files::save(doc,"s2.rad3d");
    auto next=files::open("s2.rad3d");
    check(!next.canUndo() && next.sketch(empty).profiles.empty() && !next.sketch(duplicate).visible &&
          next.sketch(duplicate).name==L"副本" && next.sketch(broken).profiles[0].chain[1].restart &&
          std::abs(next.sketch(arcId).profiles[0].dimension(0)-8)<1e-6,"v3 round trip");
    auto data=archive::unpack(bytes("s2.rad3d"));
    auto corrupt=data;
    corrupt.erase("sketches/1.json");
    bad(corrupt,"missing sketch");
    corrupt=data;
    corrupt["sketches/1.json"]="{}";
    bad(corrupt,"malformed sketch");
    auto& m=data.at("manifest.json");
    m.insert(m.find("[]")+1,"\"future-curves\"");
    bad(data,"unknown required feature");
}
