// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/files.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace rad3d;
namespace fs=std::filesystem;

namespace {
constexpr double pi=std::numbers::pi;

void require(bool ok,const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

int form(Document& doc,Profile profile,double amount,int target=0,double z=0,bool revolve=false) {
    SketchFeatureRequest request;
    request.name=L"Production";
    request.sketch.name=L"Profile";
    request.sketch.profiles={profile};
    request.sketch.plane.origin.z=z;
    if (revolve) request.sketch.plane={{0,0,0},{0,-1,0},{1,0,0}};
    request.form=revolve?2:0;
    request.extent=amount;
    request.targetBodyId=target;
    request.operation=target?FeatureOp::CutDepth:FeatureOp::NewBody;
    return doc.applySketchFeature(request);
}

double volume(const Document& doc,size_t count) {
    require(doc.bodies().size()==count,"body count");
    double sum=0;
    for (const auto& body:doc.bodies()) {
        auto m=body.solid.metrics();
        require(m.solid_count==1 && m.volume_mm3>0,"one solid per body");
        sum+=m.volume_mm3;
    }
    return sum;
}

void deliver(const fs::path& root,const std::string& name,Document& doc,
             double expected,double newExtent,double edited,size_t count=1,int section=0) {
    std::cout<<"CASE "<<name<<std::endl;
    auto check=[&](const Document& d,double want) {
        d.requireDeliverableHistory();
        require(std::abs(volume(d,count)-want)<0.001,name+" volume");
    };
    check(doc,expected);
    auto file=root/(name+".rad3d");
    files::save(doc,file);
    auto copy=files::open(file);
    check(copy,expected);
    require(copy.documentId()==doc.documentId() && copy.revision()==doc.revision(),name+" identity");
    std::string error;
    auto resize=[&](double extent) {
        if (section) {
            auto sketch=copy.sketch(section);
            sketch.profiles.at(0).radius=extent;
            return copy.updateFeatureSketch(sketch,error);
        }
        auto upstream=copy.feature(1);
        upstream.extent=extent;
        return copy.updateFeature(1,upstream,error);
    };
    // Recovery undo deliberately restores a broken diagnosis. Exercise it
    // separately from a clean upstream edit followed by export.
    const auto revision=copy.revision();
    const auto history=copy.historySteps();
    bool rejected=false;
    try {
        rejected=!resize(0);
    } catch (const std::invalid_argument&) {
        rejected=true;
    } catch (const std::runtime_error&) {
        rejected=true;
    }
    require(rejected && copy.revision()==revision && copy.historySteps()==history &&
            std::abs(volume(copy,count)-expected)<0.001,name+" zero upstream edit was not atomic");
    error.clear();
    bool ok=resize(newExtent);
    require(ok,name+" rebuild: "+error);
    check(copy,edited);
    copy.undo();
    require(std::abs(volume(copy,count)-expected)<0.001,name+" recovery undo geometry");
    copy.redo();
    check(copy,edited);
    copy=files::open(file);
    error.clear();
    require(resize(newExtent),name+" clean upstream edit");
    check(copy,edited);
    copy.undo();
    check(copy,expected);
    copy.redo();
    check(copy,edited);
    copy.undo();
    check(copy,expected);
    files::save(copy,file);
    auto final=files::open(file);
    check(final,expected);
    files::exportFile(final,root/(name+".step"));
    files::exportFile(final,root/(name+".stl"));
    if (name=="sleeve") {
        std::ifstream stl(root/"sleeve.stl",std::ios::binary);
        auto triangles=Solid::readMesh(stl).meshTriangles();
        double xmin=9,xmax=-9,ymin=9,ymax=-9;
        for (const auto& triangle:triangles) for (const auto& point:triangle) {
            xmin=std::min(xmin,point.x); xmax=std::max(xmax,point.x);
            ymin=std::min(ymin,point.y); ymax=std::max(ymax,point.y);
        }
        require(std::abs(xmax-xmin-18)<=0.01 && std::abs(ymax-ymin-18)<=0.01,
                "sleeve STL diameter outside 0.01 mm");
    }
    std::cout<<"PASS "<<name<<" bodies="<<count<<" volume="<<volume(final,count)<<std::endl;
}

void rejection() {
    Document doc;
    int base=form(doc,Profile::rectangle({0,0},{30,20}),6);
    form(doc,Profile::circle({5,5},2),8,base);
    doc.undo();
    const auto revision=doc.revision();
    const auto history=doc.historySteps();
    const auto sketches=doc.sketches().size();
    auto reject=[&](auto action) {
        bool failed=false;
        try { action(); } catch (const std::exception&) { failed=true; }
        require(failed && doc.canRedo() && doc.revision()==revision && doc.historySteps()==history &&
                doc.sketches().size()==sketches && doc.featureHistory().list.size()==1 &&
                std::abs(volume(doc,1)-3600)<0.001,"failed cut changed live model or redo");
        doc.requireDeliverableHistory();
    };
    reject([&]{ form(doc,Profile::rectangle({0,0},{30,20}),6,base); });
    reject([&]{ form(doc,Profile::rectangle({0,0},{30,20}),0); });
    doc.redo();
    require(std::abs(volume(doc,1)-(3600-24*pi))<0.001,"redo after rejection");
    std::cout<<"PASS zero thickness and full material removal rejected"<<std::endl;
}

void suite(const fs::path& dir) {
    rejection();
    {
        Document doc;
        int base=form(doc,Profile::rectangle({0,0},{60,30}),8);
        form(doc,Profile::circle({15,15},3),12,base);
        form(doc,Profile::circle({15,15},5),3,base);
        deliver(dir,"counterbore",doc,14400-120*pi,9,16200-129*pi);
    }
    {
        Document doc;
        int base=form(doc,Profile::rectangle({0,0},{40,30}),16);
        form(doc,Profile::rectangle({1,1},{39,29}),20,base,1);
        deliver(dir,"enclosure",doc,19200-38*28*15,18,21600-38*28*17);
    }
    {
        Document doc;
        form(doc,Profile::rectangle({5,0},{9,24}),360,0,0,true);
        deliver(dir,"sleeve",doc,1344*pi,270,1008*pi);
    }
    {
        Document doc;
        int base=form(doc,Profile::rectangle({0,0},{60,40}),5);
        for (double x:{10,30,50}) for (double y:{10,30})
            form(doc,Profile::circle({x,y},2),10,base);
        deliver(dir,"grid",doc,12000-120*pi,6,14400-144*pi);
    }
    {
        Document doc;
        form(doc,Profile::rectangle({0,0},{20,10}),5);
        form(doc,Profile::circle({35,5},4),10);
        deliver(dir,"pair",doc,1000+160*pi,6,1200+160*pi,2);
    }
    {
        Document doc;
        Sketch section,path;
        section.name=L"Section";
        section.profiles={Profile::circle({0,0},5)};
        path.name=L"Path";
        path.plane={{0,0,0},{0,-1,0},{1,0,0}};
        path.profiles={Profile{{0,0},{{{0,30},{},{}}}}};
        int s=doc.putSketch(section,true);
        int p=doc.putSketch(path,true);
        auto tube=doc.applySweepFeature(s,0,p,0);
        form(doc,Profile::circle({0,0},3),32,tube);
        deliver(dir,"pipe",doc,480*pi,6,810*pi,1,s);
    }
}
}

int main(int argc,char** argv) {
    try {
        require(argc<=2,"usage: rad3d_beta_delivery_test [new-directory]");
        auto dir=argc==2?fs::path(argv[1]):fs::temp_directory_path()/("rad3d-"+Document{}.documentId());
        require(fs::create_directory(dir),"output must be a new directory");
        std::cout<<"OUTPUT "<<dir.string()<<std::endl;
        suite(dir);
        if (argc==1) fs::remove_all(dir);
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"FAIL "<<e.what()<<std::endl;
        return 1;
    }
}
