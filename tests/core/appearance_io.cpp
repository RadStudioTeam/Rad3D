// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/recovery.hpp>
#include <rad3d/sketch.hpp>
#include "archive.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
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
size_t countOf(const std::string& text,const std::string& part) {
    size_t count=0;
    for (size_t pos=0; (pos=text.find(part,pos))!=std::string::npos; pos+=part.size()) ++count;
    return count;
}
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
            auto candidate=base/("rad3d-appearance-io-"+std::to_string(std::random_device{}()));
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

// ---- small JSON-text mutation helpers for the v23 rejection matrix ----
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
// Removes every "key":value member from a compact manifest (used to build a
// legitimate schema-6 manifest out of a v23 save).
std::string eraseKeyEverywhere(std::string json,const std::string& key) {
    const std::string needle="\""+key+"\":";
    size_t pos=0;
    while ((pos=json.find(needle,pos))!=std::string::npos) {
        const size_t valueStart=pos+needle.size();
        const size_t valueFinish=valueEnd(json,valueStart);
        size_t eraseBegin=pos, eraseEnd=valueFinish;
        if (eraseBegin>0 && json[eraseBegin-1]==',') --eraseBegin;
        else if (eraseEnd<json.size() && json[eraseEnd]==',') ++eraseEnd;
        json.erase(eraseBegin,eraseEnd-eraseBegin);
        pos=eraseBegin;
    }
    return json;
}

// ---- shared fixture: two base bodies with custom appearance + one extruded body ----
// Body 1 "基座" #13579B "POM 赛钢", body 2 "备用块" #2468AC "ABS+PC" are both in the
// captured base snapshot; the NewBody feature creates body 3 "拉伸凸台"
// #FEDCBA "尼龙 PA66". Total volume: 40*30*10 + 8*8*8 + 20*12*8 = 14432 mm3.
Document makeHistoryDocument() {
    Document doc;
    const int base=doc.add(L"基座",Solid::box(40,30,10));
    doc.setAppearance(base,"#13579B","POM 赛钢");
    const int spare=doc.add(L"备用块",Solid::box(8,8,8,{60,0,0}));
    doc.setAppearance(spare,"#2468AC","ABS+PC");
    Sketch seed;
    seed.name=L"基准草图";
    seed.plane=Plane::base(0);
    seed.profiles.push_back(Profile::rectangle({0,0},{10,5}));
    seed.visible=false;
    doc.putSketch(seed);
    Plane top=Plane::base(0);
    top.origin={0,0,10};
    SketchFeatureRequest extrude;
    extrude.sketch={0,L"拉伸轮廓",top,{Profile::rectangle({10,9},{30,21})},{},false};
    extrude.operation=FeatureOp::NewBody;
    extrude.form=0;
    extrude.extent=8;
    extrude.regions={0};
    extrude.name=L"拉伸凸台";
    const int created=doc.applySketchFeature(extrude);
    doc.setAppearance(created,"#FEDCBA","尼龙 PA66");
    return doc;
}

// ---- 1. Document::setAppearance contract ----
void verifyApiContract() {
    Document doc;
    const int a=doc.add(L"甲",Solid::box(10,10,10));
    const int b=doc.add(L"乙",Solid::box(10,10,10,{20,0,0}));
    const int c=doc.add(L"丙",Solid::box(10,10,10,{40,0,0}));
    check(a==1 && b==2 && c==3 && doc.revision()==3,"appearance API setup: three bodies at revision 3");
    check(doc.get(a).color=="#4A90D9" && doc.get(b).color=="#4A90D9" && doc.get(c).color=="#4A90D9" &&
          doc.get(a).material=="ABS" && doc.get(b).material=="ABS" && doc.get(c).material=="ABS",
          "new bodies default to color #4A90D9 and material ABS");

    auto rev=doc.revision();
    doc.setAppearance(a,"#FF0000","PLA 哑光");
    check(doc.revision()==rev+1 && doc.get(a).color=="#FF0000" && doc.get(a).material=="PLA 哑光" &&
          doc.get(b).color=="#4A90D9" && doc.get(b).material=="ABS",
          "setAppearance commits one revision and changes only the target body");

    rev=doc.revision();
    doc.setAppearance(b,"#00ff7f","  不锈钢 304  \t");
    check(doc.revision()==rev+1 && doc.get(b).color=="#00FF7F" && doc.get(b).material=="不锈钢 304",
          "setAppearance canonicalizes lowercase hex to uppercase and trims material whitespace");

    rev=doc.revision();
    doc.setAppearance(c,"#000000","黑色");
    check(doc.get(c).color=="#000000" && doc.get(c).material=="黑色" && doc.revision()==rev+1,
          "setAppearance accepts the #000000 boundary color");

    const std::string longAscii(64,'M');
    rev=doc.revision();
    doc.setAppearance(c,"#FFFFFF",longAscii);
    check(doc.get(c).color=="#FFFFFF" && doc.get(c).material==longAscii &&
          doc.get(c).material.size()==64 && doc.revision()==rev+1,
          "setAppearance accepts #FFFFFF and a material of exactly 64 ASCII bytes");

    const std::string unit="不锈钢"; // 9 UTF-8 bytes
    std::string utf8Material;
    for (int i=0;i<7;++i) utf8Material+=unit;
    utf8Material+="A";
    rev=doc.revision();
    doc.setAppearance(c,"#aBcDeF",utf8Material);
    check(doc.get(c).color=="#ABCDEF" && doc.get(c).material==utf8Material &&
          doc.get(c).material.size()==64 && doc.revision()==rev+1,
          "setAppearance canonicalizes mixed-case hex and accepts a material of exactly 64 UTF-8 bytes");

    doc.setAppearance(a,"#112233","Al 6061-T6 阳极氧化");
    check(doc.get(a).color=="#112233" && doc.get(a).material=="Al 6061-T6 阳极氧化",
          "setAppearance keeps internal spaces and mixed ASCII/UTF-8 material text");

    const std::string keepColor=doc.get(a).color;
    const std::string keepMaterial=doc.get(a).material;
    const auto keepRev=doc.revision();
    auto rejectsAppearance=[&](const std::string& color,const std::string& material,const std::string& what) {
        bool invalid=false;
        try { doc.setAppearance(a,color,material); }
        catch (const std::invalid_argument&) { invalid=true; }
        catch (...) {}
        check(invalid && doc.get(a).color==keepColor && doc.get(a).material==keepMaterial &&
              doc.revision()==keepRev,"setAppearance rejects "+what+" without changing the document");
    };
    int badColor=0;
    for (const std::string& bad : {std::string("FF0000"),std::string("#FF000"),std::string("#FF00000"),
                                   std::string("#GGGGGG"),std::string("#12 456"),std::string("#-12345"),
                                   std::string("#"),std::string(""),std::string("#12345g"),
                                   std::string("#0x1234"),std::string("#12345\n")})
        rejectsAppearance(bad,"ABS","bad color #"+std::to_string(++badColor)+" \""+bad+"\"");
    const std::string long65(65,'x');
    std::string utf8_66;
    for (int i=0;i<22;++i) utf8_66+=unit;
    int badMaterial=0;
    for (const std::string& bad : {std::string(""),std::string("   "),std::string("\t\r\n"),long65,
                                   utf8_66,std::string("A\tB"),std::string("A\nB"),std::string("A\rB"),
                                   std::string("A\x01" "B"),std::string("A\x1f" "B"),std::string("A\x7f" "B"),
                                   std::string("A\0B",3)})
        rejectsAppearance("#112233",bad,"bad material case #"+std::to_string(++badMaterial));

    bool unknown=false;
    try { doc.setAppearance(999,"#112233","ABS"); }
    catch (const std::invalid_argument&) { unknown=true; }
    catch (...) {}
    check(unknown && doc.revision()==keepRev && doc.get(a).color==keepColor,
          "setAppearance rejects an unknown body id without committing");

    rev=doc.revision();
    const auto steps=doc.historySteps();
    doc.setAppearance(b,"#00ff7f","  不锈钢 304  ");
    check(doc.revision()==rev && doc.historySteps()==steps && doc.get(b).color=="#00FF7F" &&
          doc.get(b).material=="不锈钢 304",
          "setAppearance with an equivalent canonical value is a no-op (no revision or history step)");

    doc.setAppearance(b,"#00FF7F","POM");
    check(doc.get(b).color=="#00FF7F" && doc.get(b).material=="POM" && doc.revision()==rev+1,
          "changing only the material commits a new revision");
    const auto revAfterChange=doc.revision();
    doc.undo();
    check(doc.revision()==revAfterChange+1 && doc.get(b).color=="#00FF7F" &&
          doc.get(b).material=="不锈钢 304",
          "undo restores the previous material and color");
    doc.redo();
    check(doc.revision()==revAfterChange+2 && doc.get(b).color=="#00FF7F" &&
          doc.get(b).material=="POM",
          "redo reapplies the material change");
}

// ---- 1b. Isolate / visibility changes keep appearance ----
void verifyIsolationKeepsAppearance(const TempDir& temp) {
    Document doc;
    const int a=doc.add(L"一",Solid::box(6,6,6));
    const int b=doc.add(L"二",Solid::box(6,6,6,{10,0,0}));
    const int c=doc.add(L"三",Solid::box(6,6,6,{20,0,0}));
    doc.setAppearance(a,"#102030","隔离材质一");
    doc.setAppearance(b,"#405060","隔离材质二");
    doc.setAppearance(c,"#708090","隔离材质三");
    const auto rev=doc.revision();
    doc.setVisibilities({b},{});
    check(doc.revision()==rev+1 && !doc.get(a).visible && doc.get(b).visible && !doc.get(c).visible &&
          doc.get(a).color=="#102030" && doc.get(a).material=="隔离材质一" &&
          doc.get(b).color=="#405060" && doc.get(b).material=="隔离材质二" &&
          doc.get(c).color=="#708090" && doc.get(c).material=="隔离材质三",
          "setVisibilities (isolate) hides the other bodies without touching their appearance");
    doc.undo();
    check(doc.get(a).visible && doc.get(b).visible && doc.get(c).visible &&
          doc.get(a).color=="#102030" && doc.get(b).material=="隔离材质二" &&
          doc.get(c).color=="#708090",
          "undoing an isolate restores all visibilities and keeps appearance");
    doc.redo();
    const auto path=temp.path/"isolate.rad3d";
    files::save(doc,path);
    int version=0;
    auto opened=files::open(path,&version);
    check(version==23 && opened.get(a).color=="#102030" && opened.get(a).material=="隔离材质一" &&
          opened.get(b).color=="#405060" && opened.get(b).material=="隔离材质二" &&
          opened.get(c).color=="#708090" && opened.get(c).material=="隔离材质三" &&
          !opened.get(a).visible && opened.get(b).visible && !opened.get(c).visible,
          "an isolated v23 project round-trips appearance and visibility for all bodies");
}

// ---- 2. Plain v23 save/open round trip ----
void verifyPlainRoundTrip(const TempDir& temp) {
    Document doc;
    const int first=doc.add(L"底板",Solid::box(20,20,4));
    const int second=doc.add(L"立柱",Solid::box(4,4,12,{0,0,4}));
    const int third=doc.add(L"顶盖",Solid::box(18,18,2,{0,0,16}));
    const int removed=doc.add(L"临时",Solid::box(1,1,1,{50,0,0}));
    doc.setAppearance(first,"#112233","PLA 哑光");
    doc.setAppearance(second,"#AABBCC","不锈钢 304");
    doc.setAppearance(third,"#000000","ABS 阻燃");
    doc.toggle(second);
    doc.rename(third,L"上盖");
    doc.remove(removed);
    check(doc.bodies().size()==3 && doc.bodies()[0].id==1 && doc.bodies()[1].id==2 &&
          doc.bodies()[2].id==3 && doc.nextBodyId()==5,
          "plain round-trip setup: bodies 1..3 survive after removing body 4, nextBodyId stays 5");

    const auto path=temp.path/"plain.rad3d";
    files::save(doc,path);
    const auto before=readBytes(path);
    const auto info=files::inspect(path);
    check(info.exists && info.valid && info.schemaVersion==23 && info.documentId==doc.documentId() &&
          info.revision==doc.revision() && info.bytes==before.size(),
          "inspect reports schema 23 for a newly saved project");
    const auto entries=archive::unpack(before);
    const auto& manifest=entries.at("manifest.json");
    check(contains(manifest,"\"schemaVersion\":23") && !contains(manifest,"\"featureHistory\""),
          "plain v23 manifest declares schemaVersion 23 and omits featureHistory");
    check(contains(manifest,"{\"id\":1,\"name\":\""+narrow(L"底板")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#112233\",\"material\":\"PLA 哑光\"}") &&
          contains(manifest,"{\"id\":2,\"name\":\""+narrow(L"立柱")+
                   "\",\"visible\":false,\"mesh\":false,\"color\":\"#AABBCC\",\"material\":\"不锈钢 304\"}") &&
          contains(manifest,"{\"id\":3,\"name\":\""+narrow(L"上盖")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#000000\",\"material\":\"ABS 阻燃\"}"),
          "v23 writes color and material on every top-level object alongside visibility and name");
    check(countOf(manifest,"\"color\":")==3 && countOf(manifest,"\"material\":")==3 && entries.size()==4,
          "plain v23 archive stores exactly one color/material per body and only manifest + three bodies");

    int version=0;
    auto opened=files::open(path,&version);
    check(version==23 && opened.documentId()==doc.documentId() && opened.revision()==doc.revision() &&
          opened.nextBodyId()==5 && opened.sketches().empty() && !opened.hasFeatureHistory() &&
          !opened.canUndo() && !opened.canRedo(),
          "v23 open preserves identity, revision, nextBodyId, empty sketches/history, and a fresh undo stack");
    check(opened.bodies().size()==3 && opened.bodies()[0].id==1 && opened.bodies()[1].id==2 &&
          opened.bodies()[2].id==3,
          "v23 open preserves body count and id order");
    check(opened.get(1).color=="#112233" && opened.get(1).material=="PLA 哑光" &&
          opened.get(1).visible && opened.get(1).name==L"底板",
          "body 1 round-trips its custom color, UTF-8 material, name, and visibility");
    check(opened.get(2).color=="#AABBCC" && opened.get(2).material=="不锈钢 304" &&
          !opened.get(2).visible && opened.get(2).name==L"立柱",
          "hidden body 2 round-trips its color, material, and hidden state");
    check(opened.get(3).color=="#000000" && opened.get(3).material=="ABS 阻燃" &&
          opened.get(3).visible && opened.get(3).name==L"上盖",
          "renamed body 3 round-trips its #000000 color, material, and name");
    check(closeTo(opened.get(1).solid.metrics().volume_mm3,1600.0,1e-6) &&
          closeTo(opened.get(2).solid.metrics().volume_mm3,192.0,1e-6) &&
          closeTo(opened.get(3).solid.metrics().volume_mm3,648.0,1e-6) &&
          closeTo(totalVolume(opened),2440.0,1e-6),
          "v23 open keeps the geometry of every body");

    const auto resaved=temp.path/"plain-resaved.rad3d";
    files::save(opened,resaved);
    const auto after=files::inspect(resaved);
    check(after.valid && after.saveId!=info.saveId && after.documentId==info.documentId &&
          after.revision==info.revision && readBytes(path)==before,
          "each save has a distinct save ID while source, identity and revision are stable");

    const auto editedRev=opened.revision();
    opened.setAppearance(1,"#445566","TPU 95A");
    const auto editedPath=temp.path/"plain-edited.rad3d";
    files::save(opened,editedPath);
    auto editedAgain=files::open(editedPath,&version);
    check(version==23 && editedAgain.revision()==editedRev+1 && editedAgain.get(1).color=="#445566" &&
          editedAgain.get(1).material=="TPU 95A" && editedAgain.get(2).color=="#AABBCC" &&
          editedAgain.get(2).material=="不锈钢 304" && editedAgain.get(3).color=="#000000",
          "an appearance edit survives a v23 save/open round trip without touching other bodies");
    check(readBytes(path)==before,"saving an edited document elsewhere leaves the earlier v23 file byte-identical");

    auto crafted=Document::restore(Document::Bodies{{1,L"规范",Solid::box(2,2,2),true,"#abcdef","  PLA  "}},2,{});
    const auto craftedPath=temp.path/"plain-canonical.rad3d";
    files::save(crafted,craftedPath);
    const auto craftedEntries=archive::unpack(readBytes(craftedPath));
    check(contains(craftedEntries.at("manifest.json"),"\"color\":\"#ABCDEF\",\"material\":\"PLA\""),
          "v23 writer canonicalizes lowercase color to uppercase and trims material whitespace");
    auto craftedOpened=files::open(craftedPath,&version);
    check(version==23 && craftedOpened.get(1).color=="#ABCDEF" && craftedOpened.get(1).material=="PLA",
          "a document restored with non-canonical appearance is persisted and reopened in canonical form");

    auto escaped=Document::restore(
        Document::Bodies{{1,L"引号",Solid::box(2,2,2),true,"#00FF00","A \"Q\" \\ mat"}},2,{});
    const auto escapedPath=temp.path/"plain-escaped.rad3d";
    files::save(escaped,escapedPath);
    auto escapedOpened=files::open(escapedPath,&version);
    check(version==23 && escapedOpened.get(1).material=="A \"Q\" \\ mat" &&
          escapedOpened.get(1).color=="#00FF00",
          "a material containing quote and backslash characters round-trips through JSON escaping");

    auto withInvalid=[&](const std::string& color,const std::string& material) {
        return Document::restore(Document::Bodies{{1,L"坏",Solid::box(2,2,2),true,color,material}},2,{});
    };
    const auto badSavePath=temp.path/"plain-invalid.rad3d";
    auto rejectsSave=[&](const Document& bad,const std::string& what) {
        const bool threw=rejects([&]{ files::save(bad,badSavePath); });
        check(threw && !std::filesystem::exists(badSavePath),"save rejects "+what+" and creates no file");
    };
    int invalidColor=0;
    for (const std::string& color : {std::string("red"),std::string("#12345"),std::string("#GGGGGG"),
                                     std::string("#abcdef0"),std::string("#123456 ")})
        rejectsSave(withInvalid(color,"ABS"),"invalid color \""+color+"\" (#"+std::to_string(++invalidColor)+")");
    int invalidMaterial=0;
    for (const std::string& material : {std::string(""),std::string("   "),std::string(65,'x'),
                                        std::string("A\tB"),std::string("A\x7f" "B"),std::string("\xFF",1)})
        rejectsSave(withInvalid("#112233",material),"invalid material case #"+std::to_string(++invalidMaterial));

    const auto validBytes=readBytes(path);
    const auto invalidForExisting=withInvalid("red","ABS");
    check(rejects([&]{ files::save(invalidForExisting,path); }) && readBytes(path)==validBytes,
          "a failed appearance save leaves an existing v23 project byte-identical");
}

// ---- 3. Feature history + appearance ----
void verifyHistoryAppearance(const TempDir& temp) {
    auto doc=makeHistoryDocument();
    check(doc.bodies().size()==3 && doc.featureHistory().list.size()==1 &&
          doc.featureHistory().baseBodies.size()==2 && doc.featureHistory().baseSketches.size()==1 &&
          doc.featureHistory().baseNextId==3 && doc.featureHistory().baseNextSketchId==2 &&
          doc.featureHistory().nextFeatureId==2 && !doc.featureHistory().detached,
          "history setup: one NewBody feature, two base bodies, one base sketch, attached history");
    check(doc.featureHistory().baseBodies[0].color=="#13579B" &&
          doc.featureHistory().baseBodies[0].material=="POM 赛钢" &&
          doc.featureHistory().baseBodies[1].color=="#2468AC" &&
          doc.featureHistory().baseBodies[1].material=="ABS+PC",
          "the base snapshot captures pre-feature base body appearance");
    check(closeTo(totalVolume(doc),14432.0,1e-6),
          "history setup volume is 40*30*10 + 8*8*8 + 20*12*8 = 14432 mm3");

    const auto path=temp.path/"history.rad3d";
    files::save(doc,path);
    const auto entries=archive::unpack(readBytes(path));
    const auto& manifest=entries.at("manifest.json");
    check(contains(manifest,"\"schemaVersion\":23") && contains(manifest,"\"featureHistory\":{") &&
          countOf(manifest,"\"color\":")==5 && countOf(manifest,"\"material\":")==5,
          "v23 history manifest stores appearance on 3 top-level objects and 2 base objects");
    check(contains(manifest,"{\"id\":1,\"name\":\""+narrow(L"基座")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#13579B\",\"material\":\"POM 赛钢\"}") &&
          contains(manifest,"{\"id\":2,\"name\":\""+narrow(L"备用块")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#2468AC\",\"material\":\"ABS+PC\"}") &&
          contains(manifest,"{\"id\":3,\"name\":\""+narrow(L"拉伸凸台")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#FEDCBA\",\"material\":\"尼龙 PA66\"}"),
          "v23 writes current body color/material for base, spare, and feature-created bodies");
    check(countOf(manifest,"{\"id\":1,\"name\":\""+narrow(L"基座")+
                  "\",\"visible\":true,\"mesh\":false,\"color\":\"#13579B\",\"material\":\"POM 赛钢\"}")==2 &&
          contains(manifest,"{\"id\":2,\"name\":\""+narrow(L"备用块")+
                   "\",\"visible\":true,\"mesh\":false,\"color\":\"#2468AC\",\"material\":\"ABS+PC\"}"),
          "featureHistory.base.objects also stores the base bodies' color and material");
    const auto info=files::inspect(path);
    check(info.valid && info.schemaVersion==23 && info.documentId==doc.documentId() &&
          info.revision==doc.revision(),
          "inspect reports schema 23 for a feature history project with appearance");

    int version=0;
    auto opened=files::open(path,&version);
    check(version==23 && opened.bodies().size()==3 && opened.get(1).color=="#13579B" &&
          opened.get(1).material=="POM 赛钢" && opened.get(2).color=="#2468AC" &&
          opened.get(2).material=="ABS+PC" && opened.get(3).color=="#FEDCBA" &&
          opened.get(3).material=="尼龙 PA66",
          "v23 open restores current color/material for base, spare, and feature-created bodies");
    const auto& base=opened.featureHistory().baseBodies;
    check(base.size()==2 && base[0].id==1 && base[0].color=="#13579B" &&
          base[0].material=="POM 赛钢" && base[1].id==2 && base[1].color=="#2468AC" &&
          base[1].material=="ABS+PC",
          "v23 open restores featureHistory.base body color/material and ids");
    check(opened.featureHistory().list.size()==1 && opened.feature(1).extent==8.0 &&
          opened.feature(1).resultBodyId==3 && closeTo(totalVolume(opened),14432.0,1e-6),
          "v23 open restores the feature recipe and geometry alongside appearance");

    std::string error="stale";
    check(opened.rebuildFeatureHistory(error) && error.empty() &&
          closeTo(totalVolume(opened),14432.0,1e-6) && opened.get(1).color=="#13579B" &&
          opened.get(2).color=="#2468AC" && opened.get(3).color=="#FEDCBA" &&
          opened.get(3).material=="尼龙 PA66" &&
          opened.featureHistory().baseBodies[0].color=="#13579B" &&
          opened.featureHistory().baseBodies[1].material=="ABS+PC",
          "rebuilding the reopened history keeps current and base colors/materials");

    Feature updated=opened.feature(1);
    updated.extent=12;
    check(opened.updateFeature(1,updated,error) && error.empty() &&
          closeTo(totalVolume(opened),15392.0,1e-6),
          "updating the extrude extent to 12 rebuilds to the analytical 15392 mm3 volume");
    check(opened.get(1).color=="#13579B" && opened.get(1).material=="POM 赛钢" &&
          opened.get(2).color=="#2468AC" && opened.get(2).material=="ABS+PC" &&
          opened.get(3).color=="#FEDCBA" && opened.get(3).material=="尼龙 PA66" &&
          opened.featureHistory().baseBodies[0].color=="#13579B" &&
          opened.featureHistory().baseBodies[1].material=="ABS+PC",
          "updateFeature rebuild preserves current and base appearance metadata");
    const auto updatedPath=temp.path/"history-updated.rad3d";
    files::save(opened,updatedPath);
    auto updatedAgain=files::open(updatedPath,&version);
    check(version==23 && updatedAgain.feature(1).extent==12 &&
          closeTo(totalVolume(updatedAgain),15392.0,1e-6) &&
          updatedAgain.get(1).color=="#13579B" && updatedAgain.get(3).color=="#FEDCBA" &&
          updatedAgain.get(3).material=="尼龙 PA66" &&
          updatedAgain.featureHistory().baseBodies[0].material=="POM 赛钢",
          "the rebuilt appearance and history survive another v23 save/open round trip");
    error="stale";
    check(updatedAgain.rebuildFeatureHistory(error) && error.empty() &&
          closeTo(totalVolume(updatedAgain),15392.0,1e-6) &&
          updatedAgain.get(1).color=="#13579B" && updatedAgain.get(3).material=="尼龙 PA66" &&
          updatedAgain.featureHistory().baseBodies[1].color=="#2468AC",
          "the migrated rebuilt history rebuilds again with appearance intact");

    // Direct appearance edits are non-geometric: they commit and undo/redo
    // normally, never detach history, and rebuilds keep the live appearance.
    Document live=makeHistoryDocument();
    const auto liveRev=live.revision();
    live.setAppearance(1,"#654321","TPE 软胶");
    check(live.revision()==liveRev+1 && live.get(1).color=="#654321" &&
          live.get(1).material=="TPE 软胶" && !live.featureHistory().detached &&
          !live.featureHistory().needsRebuild && live.featureHistory().list.size()==1,
          "setAppearance on a parametric document commits without detaching or dirtying the feature history");
    check(live.featureHistory().baseBodies[0].color=="#13579B" &&
          live.featureHistory().baseBodies[0].material=="POM 赛钢",
          "the captured base snapshot keeps its original color/material after a later direct edit");
    live.undo();
    check(live.get(1).color=="#13579B" && live.get(1).material=="POM 赛钢" &&
          live.featureHistory().list.size()==1 && !live.featureHistory().detached,
          "undo of an appearance edit restores the previous appearance and keeps the feature history");
    live.redo();
    check(live.get(1).color=="#654321" && live.get(1).material=="TPE 软胶" &&
          live.featureHistory().list.size()==1 && !live.featureHistory().detached,
          "redo of an appearance edit reapplies it and keeps the feature history");
    error="stale";
    check(live.rebuildFeatureHistory(error) && error.empty() &&
          closeTo(totalVolume(live),14432.0,1e-6) && live.get(1).color=="#654321" &&
          live.get(1).material=="TPE 软胶" && live.get(3).color=="#FEDCBA" &&
          live.featureHistory().baseBodies[0].color=="#13579B",
          "rebuilding after an appearance edit keeps the live appearance while the base snapshot stays original");

    const auto livePath=temp.path/"history-live-appearance.rad3d";
    files::save(live,livePath);
    auto liveAgain=files::open(livePath,&version);
    check(version==23 && liveAgain.get(1).color=="#654321" &&
          liveAgain.get(1).material=="TPE 软胶" &&
          liveAgain.featureHistory().baseBodies[0].color=="#13579B" &&
          liveAgain.featureHistory().baseBodies[0].material=="POM 赛钢",
          "v23 persists a post-base appearance edit separately from the original base appearance");
    error="stale";
    check(liveAgain.rebuildFeatureHistory(error) && error.empty() &&
          liveAgain.get(1).color=="#654321" && liveAgain.get(1).material=="TPE 软胶" &&
          liveAgain.get(3).color=="#FEDCBA" && liveAgain.get(3).material=="尼龙 PA66" &&
          liveAgain.featureHistory().baseBodies[0].color=="#13579B",
          "reopening and rebuilding keeps the live appearance and the original base snapshot");
}

// ---- 5. v23 strict validation / rejection matrix ----
void verifyRejections(const TempDir& temp) {
    const auto baselineDoc=makeHistoryDocument();
    const auto baselinePath=temp.path/"rejections-baseline.rad3d";
    files::save(baselineDoc,baselinePath);
    const auto baselineBytes=readBytes(baselinePath);
    const auto baselineEntries=archive::unpack(baselineBytes);
    const auto baselineManifest=baselineEntries.at("manifest.json");
    check(baselineEntries.size()==9 && contains(baselineManifest,"\"schemaVersion\":23") &&
          countOf(baselineManifest,"\"color\":")==5 && countOf(baselineManifest,"\"material\":")==5,
          "the rejection baseline is a v23 archive with 3 top-level + 2 base appearance records");

    auto mutate=[&](const std::string& name,const std::function<std::string(std::string)>& edit,
                    const std::function<void(archive::Entries&)>& editEntries={}) {
        auto entries=archive::unpack(baselineBytes);
        entries["manifest.json"]=edit(entries.at("manifest.json"));
        if (editEntries) editEntries(entries);
        auto path=temp.path/name;
        writeBytes(path,archive::pack(entries));
        return path;
    };
    auto expectOpenRejected=[&](const files::Path& path,const std::string& what,bool inspectInvalid=false) {
        const auto before=readBytes(path);
        const bool inspectOk=!inspectInvalid || !files::inspect(path).valid;
        check(inspectOk && rejects([&]{ files::open(path); }) && readBytes(path)==before,
              what+" is rejected by open"+(inspectInvalid?" and inspect":"")+
              " and leaves the file byte-identical");
    };
    auto openMutated=[&](const std::string& name,const std::function<std::string(std::string)>& edit,
                         int* versionOut) {
        auto entries=archive::unpack(baselineBytes);
        entries["manifest.json"]=edit(entries.at("manifest.json"));
        auto path=temp.path/name;
        writeBytes(path,archive::pack(entries));
        return files::open(path,versionOut);
    };
    int version=0;

    // schema gating
    auto schema8=mutate("reject-schema-8.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"8");
    });
    const auto schema8Info=files::inspect(schema8);
    check(!schema8Info.valid && schema8Info.schemaVersion==0 && !schema8Info.error.empty(),
          "inspect reports a schema-8 project as invalid");
    expectOpenRejected(schema8,"schema 8",true);

    // required appearance keys on every top-level object and base object
    for (int occ=0;occ<3;++occ)
        expectOpenRejected(mutate("reject-missing-color-top-"+std::to_string(occ)+".rad3d",
            [occ](std::string m){ return removeKeyValue(std::move(m),"color",occ); }),
            "a v23 top-level object missing color (object "+std::to_string(occ+1)+")",true);
    for (int occ=0;occ<3;++occ)
        expectOpenRejected(mutate("reject-missing-material-top-"+std::to_string(occ)+".rad3d",
            [occ](std::string m){ return removeKeyValue(std::move(m),"material",occ); }),
            "a v23 top-level object missing material (object "+std::to_string(occ+1)+")",true);
    for (int occ=3;occ<5;++occ)
        expectOpenRejected(mutate("reject-missing-color-base-"+std::to_string(occ)+".rad3d",
            [occ](std::string m){ return removeKeyValue(std::move(m),"color",occ); }),
            "a featureHistory.base object missing color (base body "+std::to_string(occ-2)+")",true);
    for (int occ=3;occ<5;++occ)
        expectOpenRejected(mutate("reject-missing-material-base-"+std::to_string(occ)+".rad3d",
            [occ](std::string m){ return removeKeyValue(std::move(m),"material",occ); }),
            "a featureHistory.base object missing material (base body "+std::to_string(occ-2)+")",true);
    expectOpenRejected(mutate("reject-missing-both-base.rad3d",[](std::string m){
        m=removeKeyValue(std::move(m),"material",3);
        return removeKeyValue(std::move(m),"color",3);
    }),"a featureHistory.base object missing both color and material",true);

    // bad color tokens (occurrence 0 is top-level body 1)
    const std::vector<std::pair<std::string,std::string>> badColors={
        {"number","123"},{"null","null"},{"boolean","true"},{"array","[]"},{"object","{}"},
        {"short","\"#12345\""},{"long","\"#1234567\""},{"no-hash","\"FF0000\""},
        {"non-hex","\"#GGGGGG\""},{"lowercase","\"#abcdef\""},{"mixed-case","\"#AbCdEf\""},
        {"three-digits","\"#ABC\""},{"trailing-space","\"#12345 \""},{"eight-digits","\"#AABBCCDD\""},
        {"vague-hex","\"#12345g\""},{"prefix","\"0x123456\""}};
    int colorCase=0;
    for (const auto& [label,token]:badColors)
        expectOpenRejected(mutate("reject-color-"+std::to_string(++colorCase)+".rad3d",
            [token](std::string m){ return setKeyValue(std::move(m),"color",0,token); }),
            "a v23 object with "+label+" color",true);
    expectOpenRejected(mutate("reject-color-second-object.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",1,"\"#GGGGGG\"");
    }),"an invalid color on the second top-level object",true);
    expectOpenRejected(mutate("reject-color-base-lowercase.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",3,"\"#ff0000\"");
    }),"a lowercase color on a featureHistory.base object",true);
    expectOpenRejected(mutate("reject-color-base-nohash.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",3,"\"13579B\"");
    }),"a featureHistory.base color without a leading hash",true);
    expectOpenRejected(mutate("reject-color-base-second-bad.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",4,"\"#12G456\"");
    }),"a non-hex color on the second featureHistory.base object",true);

    // bad material tokens (occurrence 0 is top-level body 1)
    const std::string x65(65,'x');
    const std::string unit="不锈钢";
    std::string utf8_66;
    for (int i=0;i<22;++i) utf8_66+=unit;
    const std::vector<std::pair<std::string,std::string>> badMaterials={
        {"number","42"},{"null","null"},{"boolean","true"},{"array","[]"},{"object","{}"},
        {"empty","\"\""},{"blank","\"   \""},{"whitespace-only","\"\\t\\r\\n \""},
        {"65-ASCII-bytes","\""+x65+"\""},{"66-UTF8-bytes","\""+utf8_66+"\""},
        {"internal-tab","\"A\\tB\""},{"internal-newline","\"A\\nB\""},{"internal-CR","\"A\\rB\""},
        {"C0-0x01","\"A\\u0001B\""},{"C0-0x1F","\"A\\u001fB\""},{"DEL-0x7F","\"A\\u007fB\""},
        {"NUL","\"A\\u0000B\""}};
    int materialCase=0;
    for (const auto& [label,token]:badMaterials)
        expectOpenRejected(mutate("reject-material-"+std::to_string(++materialCase)+".rad3d",
            [token](std::string m){ return setKeyValue(std::move(m),"material",0,token); }),
            "a v23 object with "+label+" material",true);
    expectOpenRejected(mutate("reject-material-second-object.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",1,"\"\"");
    }),"an empty material on the second top-level object",true);
    expectOpenRejected(mutate("reject-material-third-object.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",2,"\""+std::string(65,'y')+"\"");
    }),"an over-long material on the third top-level object",true);
    expectOpenRejected(mutate("reject-material-base-empty.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",3,"\"   \"");
    }),"a blank material on a featureHistory.base object",true);
    expectOpenRejected(mutate("reject-material-base-long.rad3d",[x65](std::string m){
        return setKeyValue(std::move(m),"material",3,"\""+x65+"\"");
    }),"a 65-byte material on a featureHistory.base object",true);
    expectOpenRejected(mutate("reject-material-base-control.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",3,"\"A\\u0007B\"");
    }),"a control character in a featureHistory.base material",true);
    expectOpenRejected(mutate("reject-material-base-second-empty.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",4,"\"\"");
    }),"an empty material on the second featureHistory.base object",true);

    // object / archive entry count mismatches
    expectOpenRejected(mutate("reject-objects-emptied.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"objects",0,"[]");
    }),"v23 with the top-level objects array emptied");
    expectOpenRejected(mutate("reject-objects-missing.rad3d",[](std::string m){
        return removeKeyValue(std::move(m),"objects",0);
    }),"v23 without a top-level objects array");
    expectOpenRejected(mutate("reject-missing-body-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("bodies/3.brep"); }),
        "v23 missing a current body archive entry");
    expectOpenRejected(mutate("reject-extra-body-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.emplace("bodies/99.brep","extra"); }),
        "v23 with an extra unreferenced body archive entry");
    expectOpenRejected(mutate("reject-missing-base-body-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("feature-base/bodies/1.brep"); }),
        "v23 missing a featureHistory.base body archive entry");
    expectOpenRejected(mutate("reject-missing-base-sketch-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("feature-base/sketches/1.json"); }),
        "v23 missing a featureHistory.base sketch archive entry");
    expectOpenRejected(mutate("reject-extra-base-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.emplace("feature-base/bodies/99.brep","extra"); }),
        "v23 with an extra unreferenced base archive entry");
    expectOpenRejected(mutate("reject-extra-sketch-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.emplace("sketches/99.json","{}"); }),
        "v23 with an extra unreferenced sketch archive entry");
    expectOpenRejected(mutate("reject-missing-sketch-entry.rad3d",[](std::string m){ return m; },
        [](archive::Entries& e){ e.erase("sketches/2.json"); }),
        "v23 missing a current sketch archive entry");

    // legacy manifests (<7) must not carry appearance fields
    expectOpenRejected(mutate("reject-v6-with-appearance.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"6");
    }),"a schema-6 manifest that still carries v23 appearance fields",true);
    auto legacyInspect=mutate("reject-v6-appearance-inspect.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"6");
    });
    const auto legacyInspectInfo=files::inspect(legacyInspect);
    check(!legacyInspectInfo.valid && legacyInspectInfo.schemaVersion==0 &&
          !legacyInspectInfo.error.empty(),
          "inspect also rejects a legacy manifest that carries appearance fields");
    expectOpenRejected(mutate("reject-v5-with-appearance.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"schemaVersion",0,"5");
    }),"a schema-5 manifest that carries v23 appearance fields",true);
    expectOpenRejected(mutate("reject-v6-base-appearance-only.rad3d",[](std::string m){
        for (int i=0;i<3;++i) {
            m=removeKeyValue(std::move(m),"material",2-i);
            m=removeKeyValue(std::move(m),"color",2-i);
        }
        return setKeyValue(std::move(m),"schemaVersion",0,"6");
    }),"a schema-6 manifest whose top-level objects have no appearance but whose base objects do",true);

    // corrupt archives keep failing
    auto corruptPath=temp.path/"reject-corrupt.rad3d";
    auto corruptBytes=baselineBytes;
    corruptBytes[corruptBytes.size()/2]=static_cast<char>(corruptBytes[corruptBytes.size()/2]^0x5a);
    writeBytes(corruptPath,corruptBytes);
    check(!files::inspect(corruptPath).valid,"inspect reports a corrupt v23 archive as invalid");
    expectOpenRejected(corruptPath,"a corrupt v23 archive");
    auto truncatedPath=temp.path/"reject-truncated.rad3d";
    writeBytes(truncatedPath,baselineBytes.substr(0,baselineBytes.size()/2));
    check(!files::inspect(truncatedPath).valid,"inspect reports a truncated v23 archive as invalid");
    expectOpenRejected(truncatedPath,"a truncated v23 archive");
    auto tinyPath=temp.path/"reject-tiny.rad3d";
    writeBytes(tinyPath,baselineBytes.substr(0,12));
    expectOpenRejected(tinyPath,"a v23 archive truncated inside its local header");
    auto trailingPath=temp.path/"reject-trailing.rad3d";
    writeBytes(trailingPath,baselineBytes+"trailing");
    expectOpenRejected(trailingPath,"a v23 archive with trailing bytes");
    check(readBytes(baselinePath)==baselineBytes,"the rejection baseline file is never modified");

    // positive boundary cases: canonical colors, 64-byte materials, trimming, escapes
    auto black=openMutated("positive-black-color.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",0,"\"#000000\"");
    },&version);
    check(version==23 && black.get(1).color=="#000000" && black.get(1).material=="POM 赛钢" &&
          black.get(2).color=="#2468AC",
          "a v23 manifest with #000000 on body 1 opens and keeps the other bodies' appearance");
    version=0;
    auto white=openMutated("positive-white-color.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",1,"\"#FFFFFF\"");
    },&version);
    check(version==23 && white.get(2).color=="#FFFFFF" && white.get(1).color=="#13579B",
          "a v23 manifest with #FFFFFF on body 2 opens");
    version=0;
    const std::string x64(64,'M');
    auto longAscii=openMutated("positive-material-64.rad3d",[x64](std::string m){
        return setKeyValue(std::move(m),"material",0,"\""+x64+"\"");
    },&version);
    check(version==23 && longAscii.get(1).material==x64 && longAscii.get(1).material.size()==64 &&
          longAscii.get(1).color=="#13579B",
          "a v23 material of exactly 64 ASCII bytes is accepted and round-trips");
    version=0;
    std::string utf8_64;
    for (int i=0;i<7;++i) utf8_64+=unit;
    utf8_64+="A";
    auto longUtf8=openMutated("positive-material-utf8-64.rad3d",[utf8_64](std::string m){
        return setKeyValue(std::move(m),"material",0,"\""+utf8_64+"\"");
    },&version);
    check(version==23 && longUtf8.get(1).material==utf8_64 && longUtf8.get(1).material.size()==64,
          "a v23 material of exactly 64 UTF-8 bytes is accepted and round-trips");
    version=0;
    auto padded=openMutated("positive-material-padded.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",0,"\"  PLA 哑光  \"");
    },&version);
    check(version==23 && padded.get(1).material=="PLA 哑光" && padded.get(1).color=="#13579B",
          "the v23 reader trims surrounding material whitespace like setAppearance");
    version=0;
    auto escaped=openMutated("positive-material-escaped.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"material",0,"\"A \\\"Q\\\" \\\\ mat\"");
    },&version);
    check(version==23 && escaped.get(1).material=="A \"Q\" \\ mat",
          "a v23 material with JSON-escaped quotes and backslash round-trips");
    version=0;
    auto baseLong=openMutated("positive-base-material-64.rad3d",[x64](std::string m){
        return setKeyValue(std::move(m),"material",3,"\""+x64+"\"");
    },&version);
    check(version==23 && baseLong.featureHistory().baseBodies.size()==2 &&
          baseLong.featureHistory().baseBodies[0].material==x64 &&
          baseLong.featureHistory().baseBodies[0].color=="#13579B" &&
          baseLong.featureHistory().baseBodies[1].material=="ABS+PC",
          "a featureHistory.base object accepts a 64-byte material and keeps its color");
    version=0;
    auto baseBlack=openMutated("positive-base-black.rad3d",[](std::string m){
        return setKeyValue(std::move(m),"color",3,"\"#000000\"");
    },&version);
    check(version==23 && baseBlack.featureHistory().baseBodies[0].color=="#000000" &&
          baseBlack.get(1).color=="#13579B",
          "featureHistory.base color is read independently from the current top-level body color");
}

// ---- 6. Library copy/recycle/restore/backup fallback and recovery autosave ----
void verifyLibraryAndRecovery(const TempDir& temp) {
    const auto source=makeHistoryDocument();
    auto sameAppearance=[](const Document& doc) {
        return doc.bodies().size()==3 &&
            doc.get(1).color=="#13579B" && doc.get(1).material=="POM 赛钢" &&
            doc.get(2).color=="#2468AC" && doc.get(2).material=="ABS+PC" &&
            doc.get(3).color=="#FEDCBA" && doc.get(3).material=="尼龙 PA66";
    };
    auto sameBase=[](const Document& doc) {
        const auto& base=doc.featureHistory().baseBodies;
        return base.size()==2 && base[0].color=="#13579B" && base[0].material=="POM 赛钢" &&
               base[1].color=="#2468AC" && base[1].material=="ABS+PC";
    };

    projects::Library lib(temp.path/"library");
    lib.ensure();
    const auto created=lib.create(L"彩色工程",source);
    const auto createdInfo=files::inspect(created);
    check(createdInfo.valid && createdInfo.schemaVersion==23 && createdInfo.revision==0 &&
          createdInfo.documentId!=source.documentId(),
          "Library::create writes a fresh schema-23 project with a new identity");
    int version=0;
    bool usedBackup=true;
    auto createdDoc=lib.open(created,&version,&usedBackup);
    check(version==23 && !usedBackup && sameAppearance(createdDoc) && sameBase(createdDoc) &&
          createdDoc.featureHistory().list.size()==1 && closeTo(totalVolume(createdDoc),14432.0,1e-6),
          "Library::open restores current and base colors/materials and the feature history");

    const auto createdBytes=readBytes(created);
    const auto copied=lib.copy(created,L"彩色副本");
    const auto copiedInfo=files::inspect(copied);
    check(copiedInfo.valid && copiedInfo.schemaVersion==23 && copiedInfo.revision==0 &&
          copiedInfo.documentId!=createdInfo.documentId && readBytes(created)==createdBytes,
          "Library::copy writes an independent schema-23 copy and leaves the source byte-identical");
    usedBackup=true;
    auto copiedDoc=lib.open(copied,&version,&usedBackup);
    check(version==23 && !usedBackup && sameAppearance(copiedDoc) && sameBase(copiedDoc) &&
          copiedDoc.featureHistory().list.size()==1 &&
          copiedDoc.documentId()==copiedInfo.documentId,
          "the copied project keeps current and base colors/materials and the feature history");
    auto entry=lib.recycle(copied);
    int trashVersion=0;
    auto trashed=files::open(entry.path,&trashVersion);
    check(trashVersion==23 && sameAppearance(trashed) && sameBase(trashed) &&
          trashed.featureHistory().list.size()==1 && closeTo(totalVolume(trashed),14432.0,1e-6),
          "a recycled project still opens with its appearance, history, and geometry intact");
    const auto restored=lib.restore(entry.path,L"恢复副本");
    usedBackup=true;
    auto restoredDoc=lib.open(restored,&version,&usedBackup);
    check(version==23 && !usedBackup && sameAppearance(restoredDoc) && sameBase(restoredDoc) &&
          restoredDoc.featureHistory().list.size()==1 &&
          restoredDoc.documentId()==copiedInfo.documentId,
          "Library::restore keeps the appearance, base snapshot, history, and identity");

    auto editable=lib.open(created,&version,&usedBackup);
    editable.setAppearance(1,"#0F0F0F","碳纤维");
    editable.setAppearance(3,"#101010","PC+ABS");
    files::save(editable,created);
    usedBackup=true;
    auto current=lib.open(created,&version,&usedBackup);
    check(version==23 && !usedBackup && current.get(1).color=="#0F0F0F" &&
          current.get(1).material=="碳纤维" && current.get(3).color=="#101010" &&
          current.get(3).material=="PC+ABS" && current.get(2).color=="#2468AC",
          "edited appearance is saved to the library project at a new revision");
    const auto backup=projects::backupFor(created);
    check(files::inspect(backup).valid && files::inspect(backup).schemaVersion==23,
          "the library backup written before the appearance edit is a valid v23 project");
    auto corrupt=readBytes(created);
    corrupt[corrupt.size()/2]=static_cast<char>(corrupt[corrupt.size()/2]^0x5a);
    writeBytes(created,corrupt);
    usedBackup=false;
    check(rejects([&]{lib.open(created);}),"no automatic backup restore");
    auto recovered=files::open(backup,&version).independentCopy();
    check(!usedBackup && version==23 && recovered.get(1).color=="#13579B" &&
          recovered.get(1).material=="POM 赛钢" && recovered.get(3).color=="#FEDCBA" &&
          recovered.get(3).material=="尼龙 PA66" && sameBase(recovered) &&
          closeTo(totalVolume(recovered),14432.0,1e-6),
          "Library::open backup fallback restores the previous v23 appearance and base colors");

    recovery::Store store(temp.path/"recovery");
    const auto original=makeHistoryDocument();
    const auto saved=store.save(original,L"D:\\作品\\彩色工程.rad3d",L"外观恢复");
    const auto snapshotInfo=files::inspect(saved.snapshotPath);
    check(saved.valid && snapshotInfo.valid && snapshotInfo.schemaVersion==23 &&
          snapshotInfo.revision==original.revision() && snapshotInfo.documentId==original.documentId(),
          "recovery save writes a valid schema-23 snapshot at the document revision");
    const auto listed=store.list();
    check(listed.size()==1 && listed[0].documentId==original.documentId() && listed[0].valid,
          "recovery list exposes the appearance snapshot as a valid candidate");
    auto loaded=store.load(saved);
    check(sameAppearance(loaded) && sameBase(loaded) && loaded.featureHistory().list.size()==1 &&
          loaded.documentId()==original.documentId() && loaded.revision()==original.revision(),
          "recovery load restores current and base colors/materials, history, and identity");
    loaded.setAppearance(2,"#ABCDEF","TPU 85A");
    const auto edited=store.save(loaded,L"D:\\作品\\彩色工程.rad3d",L"外观恢复");
    check(edited.revision==saved.revision+1 && edited.backupAvailable &&
          files::inspect(edited.snapshotPath).schemaVersion==23,
          "the edited appearance is autosaved as a new schema-23 revision with a backup");
    auto latest=store.load(edited);
    check(latest.get(2).color=="#ABCDEF" && latest.get(2).material=="TPU 85A" &&
          latest.get(1).color=="#13579B" && sameBase(latest),
          "recovery load returns the latest saved appearance");
    auto corruptSnapshot=readBytes(edited.snapshotPath);
    corruptSnapshot[corruptSnapshot.size()/2]=
        static_cast<char>(corruptSnapshot[corruptSnapshot.size()/2]^0x5a);
    writeBytes(edited.snapshotPath,corruptSnapshot);
    check(rejects([&]{store.load(edited);}),"torn snapshot rejected");
    auto fallback=recovery::openCheckpoint(projects::backupFor(edited.snapshotPath),{},true);
    check(fallback.revision()==saved.revision && fallback.get(2).color=="#2468AC" &&
          fallback.get(2).material=="ABS+PC" && fallback.get(1).color=="#13579B" &&
          sameBase(fallback),
          "recovery load falls back to the backup snapshot with its earlier appearance");

    recovery::Store fixtureStore(temp.path/"recovery-v23");
    const auto fixturePath=files::Path(RAD3D_FIXTURES)/"v23"/"sample-a.rad3d";
    int fixtureVersion=0;
    auto fixtureSample=files::open(fixturePath,&fixtureVersion);
    const double fixtureVolume=totalVolume(fixtureSample);
    const auto fixtureSaved=fixtureStore.save(fixtureSample,L"D:\\旧版\\样件.rad3d",L"v23 恢复");
    check(fixtureVersion==23 && fixtureSaved.valid &&
          files::inspect(fixtureSaved.snapshotPath).schemaVersion==23,
          "a v23 fixture autosaved through recovery is written as the current schema 23");
    auto fixtureLoaded=fixtureStore.load(fixtureSaved);
    std::string error="stale";
    check(fixtureLoaded.get(1).color=="#4A90D9" && fixtureLoaded.get(1).material=="ABS" &&
          fixtureLoaded.featureHistory().list.size()==3 &&
          fixtureLoaded.rebuildFeatureHistory(error) && error.empty() &&
          closeTo(totalVolume(fixtureLoaded),fixtureVolume,1e-6) &&
          fixtureLoaded.get(1).color=="#4A90D9" && fixtureLoaded.get(1).material=="ABS",
          "the recovered v23 fixture snapshot keeps its history and default appearance through rebuild");
}
} // namespace

void verifyAppearanceIO() {
    files::Path tempPath;
    {
        TempDir temp;
        tempPath=temp.path;
        verifyApiContract();
        verifyIsolationKeepsAppearance(temp);
        verifyPlainRoundTrip(temp);
        verifyHistoryAppearance(temp);
        verifyRejections(temp);
        verifyLibraryAndRecovery(temp);
    }
    check(!std::filesystem::exists(tempPath),"temporary appearance IO directory is removed");
    std::cout<<"Appearance IO checks: PASS ("<<passed<<")"<<std::endl;
}
