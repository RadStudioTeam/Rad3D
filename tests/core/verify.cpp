// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/solid.hpp>
#include "edit_tools.hpp"
#include <rad3d/document.hpp>
#include <rad3d/c_api.h>
#include <memory>
#include <chrono>
#include <set>
#include <filesystem>

#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>

using rad3d::Solid;
void verifyFiles();
void verifyTools();
void verifySketch();
void verifySketchObjects();
void verifySketchStyle();
void verifyConstraints();
void verifyRegions();
void verifyS3();
void verifyS4();
void verifyS5();
void verifyConstraintsR17();
void verifyConstraintsIO();
void verifyFeatures();
void verifyFeaturesIO();
void verifyFeaturesProjects();
void verifyAdvanced();
void verifyThreeMf();
void verifyAppearanceIO();
void verifyProjects();
void verifyRecovery();
void verifyPreviewJob();
#ifdef RAD3D_TEST_PLUGINS
void verifyPlugins();
#endif
void verifyI18n();
void verifySketchAPI();

void check(const Solid& shape, double tolerance, double relative_volume_error) {
    const auto [size, volume, count] = shape.metrics();
    std::cout << std::setprecision(12) << "solids=" << count << " size_mm="
              << size[0] << 'x' << size[1] << 'x' << size[2]
              << " volume_mm3=" << volume << '\n';
    constexpr auto pi = std::numbers::pi;
    constexpr double expected = 6 * (4000 - (4 - pi) * 9 - 25 * pi);
    if (!(count == 1 && std::abs(size[0] - 80) <= tolerance &&
          std::abs(size[1] - 50) <= tolerance && std::abs(size[2] - 6) <= tolerance &&
          std::abs(volume / expected - 1) <= relative_volume_error))
        throw std::runtime_error("Plate does not match the analytical reference");
}

int main(int argc, char** argv) try {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    // Never overwrite an archive left by a different format or a parallel run.
    struct Sandbox {
        std::filesystem::path old=std::filesystem::current_path(),dir;
        explicit Sandbox(std::string_view suite) {
            dir=old/("verify-"+std::string(suite)+"-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            if (!std::filesystem::create_directory(dir)) throw std::runtime_error("Test directory collision");
            std::filesystem::current_path(dir);
        }
        ~Sandbox() {
            std::error_code ec;
            std::filesystem::current_path(old,ec);
            std::filesystem::remove_all(dir,ec);
        }
    };
    std::unique_ptr<Sandbox> sandbox;
    if (mode=="files" || mode=="tools" || mode=="sketch" || mode=="features" ||
        mode=="sketch_objects" || mode=="s3") sandbox=std::make_unique<Sandbox>(mode);
#ifdef RAD3D_TEST_PLUGINS
    if (mode == "plugins") {
        verifyPlugins();
        return 0;
    }
#endif
    if (mode == "mobile") {
        using Session = std::unique_ptr<rad3d_session, decltype(&rad3d_session_destroy)>;
        Session plate(rad3d_session_create(),rad3d_session_destroy);
        auto edit=[](const Session& from,rad3d_edit e,std::vector<double> data={}) {
            Session out(rad3d_edit_next(from.get(),rad3d_revision(from.get()),e,data.data(),data.size()),rad3d_session_destroy);
            if (!out) throw std::runtime_error(std::to_string(e.operation)+": "+rad3d_last_error());
            return out;
        };
        auto expect=[](const Session& s,double expected) {
            double v=0;
            if (rad3d_volume_mm3(s.get(),&v) || !(std::abs(v-expected)<1e-5))
                throw std::runtime_error("Free model volume "+std::to_string(v)+" expected "+std::to_string(expected));
        };
        auto base=edit(plate,{.operation=R3_NEW,.amount=5},{0,0,10,10});
        expect(base,500);
        auto push=[](const Session& s,int axis,int sign,double distance) {
            struct Query { int axis,sign,id; } q{axis,sign,0};
            if (rad3d_metrics(s.get(),[](void* ctx,int kind,rad3d_ref id,const rad3d_metric* m){
                auto& query=*static_cast<Query*>(ctx);
                if (kind==RAD3D_FACE && m->normal[query.axis]*query.sign>.999)
                    query.id=int(id.element);
            },&q) || !q.id) throw std::runtime_error("Missing planar face");
            return rad3d_edit{.operation=R3_PUSH_PULL,.body=1,.face=q.id,.amount=distance};
        };
        for (int axis=0;axis<3;axis++) for (int sign:{-1,1}) {
            double area=axis==2 ? 100 : 50;
            auto pulled=edit(base,push(base,axis,sign,2));
            expect(pulled,500+area*2);
            expect(edit(pulled,push(pulled,axis,sign,-3)),500-area);
            expect(edit(pulled,{.operation=R3_UPDATE,.face=2,.amount=-1}),500-area);
            auto undoPull=edit(pulled,{.operation=R3_UNDO});
            expect(undoPull,500);
            expect(edit(undoPull,{.operation=R3_REDO}),500+area*2);
        }
        for (double d:{0.,-5.,-9.}) {
            Session rejected(rad3d_edit_next(base.get(),rad3d_revision(base.get()),push(base,2,1,d),nullptr,0),
                             rad3d_session_destroy);
            if (rejected) throw std::runtime_error("Invalid push accepted");
        }
        auto bored=edit(base,{.operation=R3_THROUGH,.body=1,.profile=1,.amount=-1},{5,5,2});
        auto extended=edit(bored,push(bored,2,1,3));
        expect(extended,8*(100-std::numbers::pi));
        expect(edit(extended,push(extended,2,1,-2)),6*(100-std::numbers::pi));
        auto wide=edit(base,{.operation=R3_WIDTH,.face=1,.amount=20});
        expect(wide,1000);
        expect(edit(wide,{.operation=R3_UNDO}),500);
        expect(edit(wide,{.operation=R3_HEIGHT,.face=1,.amount=15}),1500);
        auto pair=edit(base,{.operation=R3_COPY,.body=1,.x=5});
        expect(pair,1000);
        expect(edit(pair,{.operation=R3_SUBTRACT,.body=1,.face=2}),250);
        expect(edit(pair,{.operation=R3_INTERSECT,.body=1,.face=2}),250);
        auto fused=edit(pair,{.operation=R3_UNION,.body=1,.face=2});
        expect(fused,750);
        expect(edit(fused,{.operation=R3_THROUGH,.body=1,.profile=1,.amount=-1},{5,5,2}),750-5*std::numbers::pi);
        expect(edit(fused,{.operation=R3_UNDO}),1000);
        auto swung=edit(base,{.operation=R3_ROTATE_EDGE,.body=1,.amount=90},{1});
        expect(swung,500);
        expect(edit(swung,{.operation=R3_UNDO}),500);
        auto ring=edit(base,{.operation=R3_CIRCULAR,.body=1,.axis=2,.copies=4,.amount=90,.x=-10});
        expect(ring,2000);
        if (rad3d_body_count(ring.get())!=4) throw std::runtime_error("Circular count");
        auto undoneRing=edit(ring,{.operation=R3_UNDO});
        expect(undoneRing,500);
        expect(edit(undoneRing,{.operation=R3_REDO}),2000);
        expect(edit(base,{.operation=R3_MIRROR_COPY,.body=1,.axis=0,.x=-5}),1000);
        expect(edit(base,{.operation=R3_MIRROR,.body=1,.axis=0,.x=-5}),500);
        bool rejected=false;
        try { edit(base,{.operation=R3_CIRCULAR,.body=1,.axis=2,.copies=5,.amount=90}); }
        catch (const std::runtime_error&) { rejected=true; }
        if (!rejected) throw std::runtime_error("Repeated circular position");
        expect(base,500);
        expect(edit(base,{.operation=R3_ARRAY,.body=1,.copies=3,.x=15}),1500);
        expect(edit(base,{.operation=R3_MOVE,.body=1,.y=5}),500);
        expect(edit(base,{.operation=R3_ROTATE,.body=1,.axis=2,.amount=90}),500);
        expect(edit(plate,{.operation=R3_NEW,.plane=2,.profile=2,.amount=3},{0,0,10,0,5,10}),150);
        expect(edit(plate,{.operation=R3_NEW,.plane=1,.profile=3,.amount=2},{0,0,5,5,10,0}),25*std::numbers::pi);
        expect(edit(plate,{.operation=R3_REVOLVE,.amount=360},{0,2,10,1}),50*std::numbers::pi);
        expect(base,500);
        auto step=[&](int op, double a=0,double b=0,double c=0) {
            return Session(rad3d_plate_next(plate.get(),rad3d_revision(plate.get()),op,a,b,c),
                           rad3d_session_destroy);
        };
        auto commit=[&](Session next, int stage, double expected) {
            double volume=0;
            if (!next || rad3d_plate_stage(next.get())!=stage ||
                rad3d_revision(next.get())!=rad3d_revision(plate.get())+1 ||
                rad3d_volume_mm3(next.get(),&volume) || !(std::abs(volume-expected)<1e-5))
                throw std::runtime_error(std::string("Plate command failed: ")+rad3d_last_error());
            plate=std::move(next);
        };
        const double bore=24000-150*std::numbers::pi;
        const double rounded=bore-54*(4-std::numbers::pi);
        if (step(RAD3D_UNDO) || step(RAD3D_BLANK,0,50,6) || !step(RAD3D_BLANK,80,50,6) ||
            rad3d_revision(plate.get())!=0) throw std::runtime_error("Preview changed document");
        commit(step(RAD3D_BLANK,80,50,6),1,24000);
        const auto folder=std::filesystem::temp_directory_path()/rad3d::Document().documentId();
        if (!std::filesystem::create_directory(folder)) throw std::runtime_error("Cannot stage test");
        auto path=[&](const char* ext) {
            const std::string name=std::string("安装板")+ext;
            auto u8=(folder/std::filesystem::path(std::u8string_view(
                reinterpret_cast<const char8_t*>(name.data()),name.size()))).u8string();
            return std::string(u8.begin(),u8.end());
        };
        auto project=path(".rad3d");
        if (rad3d_save_project(plate.get(),project.c_str(),1,0) ||
            !rad3d_save_project(plate.get(),project.c_str(),1,0))
            throw std::runtime_error("Project creation guard failed");
        plate.reset(rad3d_open_project(project.c_str()));
        if (!plate || rad3d_can_undo(plate.get())) throw std::runtime_error("Blank reload failed");
        if (step(RAD3D_BORE,1,25,10) || step(RAD3D_ROUND,3) ||
            rad3d_plate_next(plate.get(),0,RAD3D_BORE,40,25,10))
            throw std::runtime_error("Invalid or stale cut accepted");
        commit(step(RAD3D_BORE,40,25,10),2,bore);
        if (step(RAD3D_ROUND,25) || step(RAD3D_BORE,40,25,10))
            throw std::runtime_error("Invalid radius or duplicate cut accepted");
        commit(step(RAD3D_ROUND,3),3,rounded);
        if (rad3d_save_project(plate.get(),project.c_str(),0,1) ||
            !rad3d_save_project(plate.get(),project.c_str(),0,1))
            throw std::runtime_error("Project update guard failed");
        Session loaded(rad3d_open_project(project.c_str()),rad3d_session_destroy);
        if (!loaded || rad3d_plate_stage(loaded.get())!=3 ||
            rad3d_export(loaded.get(),path(".step").c_str(),1) ||
            rad3d_export(loaded.get(),path(".stl").c_str(),2))
            throw std::runtime_error(rad3d_last_error());
        std::filesystem::remove_all(folder);
        commit(step(RAD3D_UNDO),2,bore);
        if (step(RAD3D_ROUND,100) || !rad3d_can_redo(plate.get()))
            throw std::runtime_error("Failure changed redo branch");
        commit(step(RAD3D_REDO),3,rounded);
        commit(step(RAD3D_UNDO),2,bore);
        commit(step(RAD3D_UNDO),1,24000);
        if (rad3d_can_undo(plate.get())) throw std::runtime_error("Undo crossed open boundary");
        plate.reset(rad3d_session_create());
        commit(step(RAD3D_BLANK,80,50,6),1,24000);
        commit(step(RAD3D_UNDO),0,0);
        commit(step(RAD3D_BLANK,60,40,5),1,12000);
        if (step(RAD3D_REDO)) throw std::runtime_error("Redo not cleared");
        commit(step(RAD3D_BORE,3,3,4),2,12000-20*std::numbers::pi);
        if (step(RAD3D_ROUND,12)) throw std::runtime_error("Fillet intersects hole");
        for (int i=0; i<10; ++i) {
            std::unique_ptr<rad3d_session, decltype(&rad3d_session_destroy)>
                s(rad3d_session_create(), rad3d_session_destroy);
            double volume = 0;
            size_t triangles = 0;
            auto checkScene = [](void*, const float*, const rad3d_ref* faces, size_t n,
                                 const float*, const rad3d_ref* edges, size_t m) {
                std::set<unsigned> f,e;
                for (size_t j=0;j<n;++j) if (faces[j].body==1) f.insert(faces[j].element);
                for (size_t j=0;j<m;++j) if (edges[j].body==1) e.insert(edges[j].element);
                // Two planar caps, eight outside faces, hole wall. Omit the bore seam.
                if (f.size()!=11 || e.size()!=26 || f.count(0) || e.count(0) || m<=26)
                    throw std::runtime_error("Invalid plate topology");
            };
            auto checkShading = [](void*, const float* xyz, const rad3d_ref*, size_t count,
                                   const float*, const rad3d_ref*, size_t, const float* normals) {
                size_t bore=0;
                for (size_t i=0;i<count*9;i+=3) {
                    const double x=xyz[i]-40, y=xyz[i+1]-25;
                    const double u=normals[i], v=normals[i+1], w=normals[i+2];
                    if (!(std::abs(u*u+v*v+w*w-1)<1e-5)) throw std::runtime_error("Invalid normal");
                    if (std::abs(std::hypot(x,y)-5)<1e-4 && std::abs(w)<0.01) {
                        if (!(x*u+y*v < -4.99999)) throw std::runtime_error("Inverted bore normal");
                        ++bore;
                    }
                }
                if (bore<6*180) throw std::runtime_error("Coarse bore");
            };
            auto checkMesh = [](void* context, const float* xyz, size_t count) {
                for (size_t n = 0; n < count*9; ++n)
                    if (!std::isfinite(xyz[n])) throw std::runtime_error("Invalid mesh");
                *static_cast<size_t*>(context) = count;
            };
            constexpr double expected = 6 * (4000 - (4 - std::numbers::pi)*9 - 25*std::numbers::pi);
            if (!s || rad3d_body_count(s.get()) != 0 || rad3d_create_mounting_plate(s.get()) ||
                rad3d_body_count(s.get()) != 1 || rad3d_volume_mm3(s.get(), &volume) ||
                !(std::abs(volume - expected) < 1e-5) ||
                rad3d_mesh(s.get(), checkMesh, &triangles) || triangles < 12 ||
                rad3d_scene(s.get(), checkScene, nullptr) ||
                rad3d_shaded_scene(s.get(), checkShading, nullptr) ||
                rad3d_undo(s.get()) || rad3d_body_count(s.get()) != 0 ||
                rad3d_mesh(s.get(), checkMesh, &triangles) || triangles != 0 ||
                rad3d_redo(s.get()) || rad3d_body_count(s.get()) != 1)
                throw std::runtime_error("Mobile session regression");
        }
    } else if (mode == "sketch_api") {
        verifySketchAPI();
    } else if (mode == "i18n") {
        verifyI18n();
    } else if (mode == "advanced") {
        verifyAdvanced();
    } else if (mode == "threemf") {
        verifyThreeMf();
    } else if (mode == "appearance_io") {
        verifyAppearanceIO();
    } else if (mode == "features_projects") {
        verifyFeaturesProjects();
    } else if (mode == "features_io") {
        verifyFeaturesIO();
    } else if (mode == "features") {
        verifyFeatures();
    } else if (mode == "constraints_io") {
        verifyConstraintsIO();
    } else if (mode == "constraints_r17") {
        verifyConstraintsR17();
    } else if (mode == "s5") {
        verifyS5();
    } else if (mode == "preview") {
        verifyPreviewJob();
    } else if (mode == "s4") {
        verifyS4();
    } else if (mode == "projects") {
        verifyProjects();
    } else if (mode == "recovery") {
        verifyRecovery();
    } else if (mode == "constraints") {
        verifyConstraints();
    } else if (mode == "regions") {
        verifyRegions();
    } else if (mode == "s3") {
        verifyS3();
    } else if (mode == "sketch_objects") {
        verifySketchObjects();
    } else if (mode == "sketch_style") {
        verifySketchStyle();
    } else if (mode == "sketch") {
        verifySketch();
    } else if (mode == "tools") {
        verifyTools();
    } else if (mode == "files") {
        verifyFiles();
    } else if (mode == "plate") {
        check(Solid::mounting_plate(), 1e-6, 1e-8);
    } else if (mode == "step") {
        constexpr auto file = "mounting-plate.step";
        Solid::mounting_plate().write_step(file);
        check(Solid::read_step(file), 0.01, 0.001);
    } else if (mode == "modeling") {
        using namespace rad3d;
        auto checkVolume = [](const Solid& s,double expected) {
            if (!(std::abs(s.metrics().volume_mm3-expected)<1e-6))
                throw std::runtime_error("Unexpected solid volume");
        };
        checkVolume(Solid::sphere(3),36*std::numbers::pi);
        checkVolume(Solid::cylinder(2,10),40*std::numbers::pi);
        Document doc;
        auto a=doc.add(L"A",Solid::box(10,10,10));
        auto b=doc.add(L"B",Solid::box(10,10,10,{5,0,0}));
        doc.combine(a,b,BooleanOp::Fuse,false);
        checkVolume(doc.get(a).solid,1500);
        if (doc.bodies().size()!=1) throw std::runtime_error("Tool not consumed");
        doc.undo();
        checkVolume(doc.get(b).solid,1000);
        auto c=doc.add(L"C",Solid::sphere(2,{50,0,0}));
        if (doc.canRedo()) throw std::runtime_error("Stale redo branch");
        for(auto op : {BooleanOp::Cut,BooleanOp::Common}) {
            try { doc.combine(a,c,op,false); }
            catch(const std::runtime_error&) { continue; }
            throw std::runtime_error("No-op accepted");
        }
        if (doc.bodies().size()!=3) throw std::runtime_error("Lost operand");
        doc.undo();
        if (doc.bodies().size()!=2) throw std::runtime_error("Failed operation changed history");
    } else if (mode == "invalid") {
        for (double value : {0., -1., std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN()}) {
            try { Solid::box(80, value, 6); }
            catch (const std::invalid_argument&) { continue; }
            throw std::runtime_error("Invalid box accepted");
        }
    } else {
        throw std::invalid_argument("Expected plate, step, modeling, tools, files, sketch or invalid");
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

static void verifySketchTools() {
    using namespace rad3d;
    using namespace rad3d::sketch_tools;
    auto check=[](bool ok,const char* what){ if (!ok) throw std::runtime_error(what); };
    auto rejects=[&](Sketch s,Request r){
        try { apply(s,r); } catch (const std::exception&) { return true; }
        return false;
    };
    Sketch s;
    s.name=L"T3";
    s.profiles={Profile{{-10,0},{{{10,0}}}},Profile::circle({0,0},5)};
    auto sweep=s;
    sweep.profiles={Profile{{-10,0},{{{10,0}}}},Profile{{-10,3},{{{10,3}}}},
                    Profile{{-3,-4},{{{-3,8}}}},Profile{{3,-4},{{{3,8}}}}};
    Request stroke{"trim"};
    stroke.path={{0,-1},{0,5},{0,-1}};
    apply(sweep,stroke);
    check(sweep.profiles.size()==6 && sweep.profiles[0].chain[0].end.u==-3 &&
          sweep.profiles[5].start.u==3,"continuous trim two edges once");
    auto sweptCircle=s;
    stroke.path={{0,2},{0,7}};
    apply(sweptCircle,stroke);
    check(sweptCircle.profiles[1].chain[0].through->v < -4.99,"sweep circle arc");
    auto grid=s;
    Request array{"linearPattern",{1},0,3,{10,0}};
    array.linked=true; array.second={4,30}; array.count2=3; array.total2=true;
    apply(grid,array);
    check(grid.patterns.size()==1 && grid.profiles.size()==10 && grid.profiles[5].start.v==15 &&
          grid.profiles.back().start.u==24,"oblique two-axis grid");
    auto changed=grid;
    changed.profiles[1].radius=6;
    syncPatterns(changed,&grid);
    check(changed.profiles.back().radius==6,"linked circle update");
    array.second={20,0};
    check(rejects(s,array),"parallel grid axes");
    array.second={0,20}; array.patternId=1; array.count=2; array.count2=1;
    grid.profiles.push_back(Profile::circle({12,14},1));
    grid.constraints.push_back({1,ConstraintKind::Radius,{10},{},0,0,1});
    apply(grid,array);
    check(grid.profiles.size()==4 && grid.constraints.back().a.contour==3,"resize references");
    Request polar{"circularPattern",{1},0,4,{10,0},360,true};
    polar.linked=true;
    auto linked=s;
    apply(linked,polar);
    auto edited=linked;
    edited.profiles[1].start.u=2;
    syncPatterns(edited,&linked);
    check(std::abs(edited.profiles[2].start.v+8)<1e-6,"circular source propagation");
    polar.patternId=linked.patterns[0].id;
    polar.count=3;
    polar.value=-180;
    apply(edited,polar);
    check(edited.profiles.size()==4 && std::abs(edited.profiles[3].start.u-18)<1e-6,"circular parameter edit");
    linked.patterns[0].first=500;
    bool badRange=false;
    try { syncPatterns(linked,nullptr); } catch (const std::invalid_argument&) { badRange=true; }
    check(badRange,"malformed pattern references");
    auto spun=s;
    spun.constraints={{1,ConstraintKind::Horizontal,{0}}};
    check(rejects(spun,{"rotate",{0},0,2,{},45}),"rotation conflicts with horizontal");
    check(rejects(spun,{"rotate",{0},0,2,{},360}),"reject full turn");
    check(rejects(spun,{"rotate",{1},0,2,{},90}),"reject unchanged circle");
    apply(spun,{"rotate",{0,1},0,2,{2,0},-90});
    check(spun.profiles.size()==2 && std::abs(spun.profiles[0].start.v-12)<1e-7 &&
          std::abs(spun.profiles[1].start.v-2)<1e-7 && spun.profiles[1].radius==5 &&
          spun.constraints.at(0).kind==ConstraintKind::Vertical,"rotate profiles in place");
    auto line=s;
    apply(line,{"trim",{0},0,2,{0,0}});
    check(line.profiles.size()==3 && std::abs(line.profiles[0].chain.back().end.u+5)<1e-6 &&
          std::abs(line.profiles[2].start.u-5)<1e-6,"trim line between circle intersections");
    auto circle=s;
    apply(circle,{"trim",{1},0,2,{0,5}});
    check(circle.profiles[1].chain.size()==1 && circle.profiles[1].chain[0].through->v < -4.99,
          "trim circle preserves complement");
    auto rotatedArc=circle;
    apply(rotatedArc,{"rotate",{1},0,2,{},45});
    const auto midpoint=rotatedArc.profiles[1].chain.at(0).through.value();
    check(std::abs(midpoint.u-5/std::sqrt(2.0))<1e-6 &&
          std::abs(midpoint.v+5/std::sqrt(2.0))<1e-6,"rotate arc through point");
    auto arc=circle;
    arc.profiles[0]={{0,-9},{{{0,9}}}};
    apply(arc,{"trim",{1},0,2,{3,-4}});
    check(arc.profiles[1].chain[0].through->u<0,"trim arc");
    check(rejects(s,{"trim",{1},0,2,{5,0}}),"reject ambiguous trim");
    auto box=s;
    box.profiles={Profile::rectangle({0,0},{20,10})};
    auto single=box;
    apply(single,{"offsetEdge",{0},1,2,{},3});
    check(single.profiles[0].closed() && single.profiles[1].chain.size()==1 &&
          single.profiles[1].start.u==17 && single.profiles[1].chain[0].end.v==10,"offset only right edge");
    check(rejects(single,{"offsetEdge",{0,1},0,2,{},3}) &&
          rejects(single,{"offsetEdge",{0},4,2,{},3}),"invalid single edge selection");
    auto partial=circle;
    partial.profiles[1].chain.push_back({{10,0}});
    apply(partial,{"offsetEdge",{1},0,2,{},1});
    check(partial.profiles.back().chain.size()==1 &&
          std::abs(partial.profiles.back().chain[0].through->v+4)<1e-6,"single arc offset");
    auto span=s;
    apply(span,{"linearPattern",{1},0,4,{30,-9},0,true});
    check(span.profiles[2].start.u==10 && span.profiles.back().start.v==-9,"linear total span");
    apply(span,{"circularPattern",{2},0,4,{0,0},-180,true});
    check(std::abs(span.profiles.back().start.u+10)<1e-6,"signed total angle");
    auto ring=s;
    apply(ring,{"circularPattern",{1},0,4,{5,0},360,true});
    check(ring.profiles.size()==5 && std::abs(ring.profiles.back().start.v-5)<1e-6,"full turn unique stations");
    check(rejects(s,{"circularPattern",{1},0,4,{5,0},361,true}),"excessive angular span");
    auto locked=box;
    locked.constraints={{1,ConstraintKind::Length,{0},{},0,0,20}};
    check(rejects(locked,{"trim",{0},0,2,{10,0}}),"protect trimmed dimension");
    locked.constraints[0].edge=2;
    apply(locked,{"trim",{0},0,2,{10,0}});
    check(locked.constraints.at(0).edge==1,"remap surviving length dimension");
    auto cross=s;
    cross.profiles[1]={{0,-5},{{{0,5}}}};
    apply(cross,{"trim",{0},0,2,{-4,0}});
    check(std::abs(cross.profiles[0].start.u)<1e-6,"trim crossing");
    auto open=box;
    apply(open,{"trim",{0},0,2,{10,0}});
    check(open.profiles[0].chain.size()==3 && !open.profiles[0].closed(),"open closed contour");
    apply(open,{"offset",{0},0,2,{},1});
    check(!open.profiles.at(1).closed() && open.profiles[1].chain.size()==3,"offset open chain");
    check(std::abs(open.profiles[1].chain.front().end.u-21)<1e-6,"open chain positive offset to right");
    auto clockwise=box;
    clockwise.profiles[0]={{0,0},{{{0,10}},{{20,10}},{{20,0}},{{0,0}}}};
    apply(clockwise,{"offset",{0},0,2,{},1});
    double extent=0;
    for (const auto& seg:clockwise.profiles[1].chain) extent=std::max(extent,seg.end.u);
    check(std::abs(extent-21)<1e-6,"clockwise closed offset outward");
    auto curved=circle;
    apply(curved,{"offset",{1},0,2,{},1});
    check(curved.profiles.back().chain[0].through &&
          std::abs(curved.profiles.back().chain[0].through->v+4)<1e-6,"offset semicircle");
    auto inner=box;
    apply(inner,{"offset",{0},0,2,{},-2});
    check(inner.profiles[1].closed(),"inward offset");
    auto tangent=s;
    tangent.profiles[1].start.v=5;
    check(rejects(tangent,{"trim",{1},0,2,{0,10}}),"one tangent cannot split circle");
    apply(box,{"offset",{0},0,2,{},2});
    check(box.profiles.size()==2 && box.profiles[1].closed(),"closed offset");
    double maxU=-100;
    for (const auto& seg:box.profiles[1].chain) maxU=std::max(maxU,seg.end.u);
    check(std::abs(maxU-22)<1e-6,"outward offset direction");
    apply(s,{"offset",{0,1},0,2,{},2});
    check(s.profiles[2].start.v==2 && s.profiles[3].radius==7,"line and circle offsets");
    check(rejects(s,{"offset",{1},0,2,{},-5}),"collapsed circle");
    apply(s,{"linearPattern",{0,1},0,3,{12,3}});
    check(s.profiles.size()==8 && s.profiles.back().start.u==24,"linear pattern");
    apply(s,{"circularPattern",{7},0,4,{0,0},90});
    check(s.profiles.size()==11 && std::abs(s.profiles.back().start.v+24)<1e-6,"circular pattern");
    check(rejects(s,{"circularPattern",{7},0,5,{},90}),"reject duplicate angle");
    apply(arc,{"mirror",{1},0,2,{},90});
    check(arc.profiles.back().chain.front().through->u>0,"mirror arc midpoint");

    auto ellipseSketch=s;
    Profile ellipseProfile;
    ellipseProfile.start={0,0};
    ellipseProfile.ellipse=Ellipse{10,4,0.3};
    ellipseSketch.profiles={ellipseProfile};
    check(rejects(ellipseSketch,{"circularPattern",{0},0,2,{0,0},360,true}),
          "P2-10 reject ellipse 180-degree pattern about its own centre");
    auto ellipseRing=ellipseSketch;
    apply(ellipseRing,{"circularPattern",{0},0,4,{20,0},360,true});
    check(ellipseRing.profiles.size()==4,"ellipse pattern about external centre succeeds");

    Profile axisEllipse;
    axisEllipse.start={5,5};
    axisEllipse.ellipse=Ellipse{10,4,0};
    Sketch ellipseMirror=s;
    ellipseMirror.profiles={axisEllipse};
    check(rejects(ellipseMirror,{"mirror",{0},0,2,{5,5},0,false}),
          "P2-10 reject mirror of ellipse across symmetry axis through its centre");
    apply(ellipseMirror,{"mirror",{0},0,2,{0,0},0,false});
    check(ellipseMirror.profiles.size()==2 &&
          std::abs(ellipseMirror.profiles.back().start.v+5)<1e-6 &&
          ellipseMirror.profiles.back().ellipse.has_value(),
          "non-overlapping ellipse mirror succeeds");

    Profile axisPoint;
    axisPoint.start={3,4};
    axisPoint.standalonePoint=true;
    Sketch pointMirror=s;
    pointMirror.profiles={axisPoint};
    check(rejects(pointMirror,{"mirror",{0},0,2,{0,4},0,false}),
          "P2-10 reject mirror of standalone point lying on mirror axis");
    Sketch pointPattern=s;
    pointPattern.profiles={axisPoint};
    check(rejects(pointPattern,{"circularPattern",{0},0,4,{3,4},360,true}),
          "P2-10 reject standalone point circular pattern about itself");
    apply(pointPattern,{"circularPattern",{0},0,4,{0,0},360,true});
    check(pointPattern.profiles.size()==4,"standalone point circular pattern about external pivot succeeds");

    Sketch ellipseRotate=s;
    ellipseRotate.profiles={axisEllipse};
    check(rejects(ellipseRotate,{"rotate",{0},0,2,{5,5},180}),
          "P2-10 reject 180-degree in-place rotation that leaves ellipse profile identical");
}

void verifySketchAPI() {
    verifySketchTools();
    using Session = std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)>;
    auto send = [](const Session& base,const std::string& json) {
        Session out(rad3d_sketch_next(base.get(),rad3d_revision(base.get()),json.c_str()),
                    rad3d_session_destroy);
        if (!out) throw std::runtime_error("sketch command failed: "+
            std::string(rad3d_last_error()?rad3d_last_error():"unknown"));
        return out;
    };
    auto sketches = [](const Session& session) {
        const char* json=rad3d_sketches_json(session.get());
        if (!json) throw std::runtime_error(rad3d_last_error());
        return std::string(json);
    };
    auto volume = [](const Session& session) {
        double value=0;
        if (rad3d_volume_mm3(session.get(),&value)) throw std::runtime_error(rad3d_last_error());
        return value;
    };
    const std::string rectangle=R"({"action":"put","id":0,"name":"草图 01","visible":true,
        "plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},
        "profiles":[{"start":[0,0],"radius":0,"chain":[
            {"end":[80,0]},{"end":[80,50]},{"end":[0,50]},{"end":[0,0]}]},
          {"start":[40,25],"radius":5,"chain":[]}],"constraints":[]})";
    Session s(rad3d_session_create(),rad3d_session_destroy);
    {
        auto pair=[&](std::string a,std::string b) {
            auto json=rectangle.substr(0,rectangle.find("[{\"start\""));
            return send(s,json+"["+a+","+b+"],\"constraints\":[]}");
        };
        auto form=[&](const Session& base,int contour,double height,double expected) {
            Session out(rad3d_sketch_form_region(base.get(),rad3d_revision(base.get()),1,0,0,height,0,0,contour),
                        rad3d_session_destroy);
            if (!out) throw std::runtime_error(rad3d_last_error());
            if (std::abs(volume(out)-expected)>1e-5) throw std::runtime_error("selected cell volume");
            return out;
        };
        const std::string small=R"({"start":[0,0],"radius":0,"chain":[{"end":[10,0]},{"end":[10,10]},{"end":[0,10]},{"end":[0,0]}]})";
        const std::string big=R"({"start":[20,0],"radius":0,"chain":[{"end":[40,0]},{"end":[40,10]},{"end":[20,10]},{"end":[20,0]}]})";
        auto rects=pair(small,big);
        form(rects,-1,5,1500);
        auto block=form(rects,1,5,1000);
        const double tau=2*std::numbers::pi;
        Session revolved(rad3d_sketch_form_region(rects.get(),rad3d_revision(rects.get()),1,0,1,360,0,0,1),
                         rad3d_session_destroy);
        if (!revolved || std::abs(volume(revolved)-1000*tau)>1e-5) throw std::runtime_error("region revolve");
        auto top=send(block,R"({"action":"put","id":0,"name":"top","visible":true,
            "plane":{"origin":[0,0,5],"normal":[0,0,1],"right":[1,0,0]},
            "profiles":[{"start":[24,5],"radius":1,"chain":[]},{"start":[34,5],"radius":2,"chain":[]}],
            "constraints":[]})");
        for (int op:{1,2,3}) {
            Session edited(rad3d_sketch_form_region(top.get(),rad3d_revision(top.get()),2,op,0,2,0,1,1),
                           rad3d_session_destroy);
            const auto delta=(op==1 ? 2 : op==2 ? -2 : -5)*4*std::numbers::pi;
            if (!edited) throw std::runtime_error(rad3d_last_error());
            if (std::abs(volume(edited)-1000-delta)>1e-5) throw std::runtime_error("selected join/cut/through");
        }
        form(rects,0,5,500);
        form(pair(big,small),0,5,1000);
        const std::string inner=R"({"start":[0,0],"radius":5,"chain":[]})";
        const std::string outer=R"({"start":[0,0],"radius":10,"chain":[]})";
        auto nested=pair(inner,outer);
        const double pi=std::numbers::pi;
        form(nested,1,10,750*pi);
        form(pair(outer,inner),1,10,250*pi);
        auto disk=form(nested,0,10,250*pi);
        const auto step=std::filesystem::temp_directory_path()/"rad3d-cell-test.step";
        std::filesystem::remove(step);
        if (rad3d_export(disk.get(),step.string().c_str(),1))
            throw std::runtime_error(std::string("region STEP export: ")+rad3d_last_error());
        std::filesystem::remove(step);
        if (rad3d_sketch_form_region(nested.get(),rad3d_revision(nested.get()),1,0,0,10,0,0,2))
            throw std::runtime_error("accepted stale region");
        const auto file=std::filesystem::temp_directory_path()/"rad3d-cell-test.rad3d";
        std::filesystem::remove(file);
        if (rad3d_save_project(disk.get(),file.string().c_str(),1,0)) throw std::runtime_error(rad3d_last_error());
        Session loaded(rad3d_open_project(file.string().c_str()),rad3d_session_destroy);
        std::filesystem::remove(file);
        if (!loaded) throw std::runtime_error(rad3d_last_error());
        auto changed=send(loaded,R"({"action":"dimension","id":1,"contour":0,"edge":0,"value":6})");
        if (std::abs(volume(changed)-360*pi)>1e-5 || rad3d_undo(changed.get()) ||
            std::abs(volume(changed)-250*pi)>1e-5) throw std::runtime_error("cell rebuild undo");
        if (rad3d_sketch_next(loaded.get(),rad3d_revision(loaded.get()),
            R"({"action":"dimension","id":1,"contour":0,"edge":0,"value":11})"))
            throw std::runtime_error("changed containment accepted");
    }
    s=send(s,rectangle);
    {
        const auto before=sketches(s);
        auto oneEdge=send(s,R"({"action":"offsetEdge","id":1,"contours":[0],"edge":0,"value":2})");
        if (sketches(oneEdge)==before || rad3d_undo(oneEdge.get()) || sketches(oneEdge)!=before)
            throw std::runtime_error("single offset undo");
        auto totalRing=send(s,R"({"action":"circularPattern","id":1,"contours":[1],"count":4,"value":360,"total":true})");
        if (rad3d_undo(totalRing.get()) || sketches(totalRing)!=before) throw std::runtime_error("total angle undo");
        auto rotated=send(s,R"({"action":"rotate","id":1,"contours":[0,1],"u":0,"v":0,"value":45})");
        if (sketches(rotated)==before || sketches(s)!=before || rad3d_undo(rotated.get()) ||
            sketches(rotated)!=before) throw std::runtime_error("rotation snapshot and undo");
        auto bad=rad3d_sketch_next(s.get(),rad3d_revision(s.get()),
            R"({"action":"offset","id":1,"contours":[0,1],"value":-6})");
        if (bad || sketches(s)!=before) throw std::runtime_error("partial offset committed");
        auto nested=send(s,R"({"action":"offset","id":1,"contours":[0,1],"value":1})");
        if (rad3d_undo(nested.get()) || sketches(nested)!=before) throw std::runtime_error("nested offset undo");
        auto array=send(s,R"({"action":"linearPattern","id":1,"contours":[1],"count":3,"u":15,"v":0})");
        if (rad3d_revision(array.get())!=rad3d_revision(s.get())+1 || rad3d_undo(array.get()) ||
            sketches(array)!=sketches(s)) throw std::runtime_error("T3 single undo");
    }
    {
        auto grid=send(s,R"({"action":"linearPattern","id":1,"contours":[1],"count":3,"u":20,"count2":2,"v2":25,"linked":true})");
        auto changed=send(grid,R"({"action":"dimension","id":1,"contour":1,"edge":0,"value":7})");
        const auto file=std::filesystem::temp_directory_path()/"rad3d-pattern-test.rad3d";
        std::filesystem::remove(file);
        if (rad3d_save_project(changed.get(),file.string().c_str(),1,0)) throw std::runtime_error(rad3d_last_error());
        Session loaded(rad3d_open_project(file.string().c_str()),rad3d_session_destroy);
        std::filesystem::remove(file);
        if (!loaded || sketches(loaded)!=sketches(changed) || sketches(loaded).find("\"patterns\"")==std::string::npos)
            throw std::runtime_error("pattern roundtrip");
        auto editedSource=send(loaded,R"({"action":"dimension","id":1,"contour":1,"edge":0,"value":8})");
        const auto instances=sketches(editedSource);
        size_t matches=0;
        for (size_t pos=0;(pos=instances.find("\"radius\":8",pos))!=std::string::npos;++pos) ++matches;
        if (matches!=6) throw std::runtime_error("source edit after pattern reload");
        auto resized=send(loaded,R"({"action":"linearPattern","id":1,"contours":[1],"count":2,"u":10,"patternId":1})");
        if (rad3d_undo(resized.get()) || sketches(resized)!=sketches(loaded)) throw std::runtime_error("resize undo");
        auto detached=send(loaded,R"({"action":"unlinkPattern","id":1,"patternId":1})");
        if (sketches(detached).find("\"patterns\"")!=std::string::npos) throw std::runtime_error("unlink");
        Session blocked(rad3d_sketch_next(loaded.get(),rad3d_revision(loaded.get()),
            R"({"action":"dimension","id":1,"contour":2,"edge":0,"value":9})"),rad3d_session_destroy);
        if (blocked) throw std::runtime_error("instance write accepted");
        auto sweep=send(s,R"({"action":"trim","id":1,"path":[[5,-1],[5,51]]})");
        if (rad3d_undo(sweep.get()) || sketches(sweep)!=sketches(s)) throw std::runtime_error("sweep undo");
    }
    auto json=sketches(s);
    if (json.find(R"("id":1)")==std::string::npos || json.find("草图 01")==std::string::npos ||
        json.find("\"visible\":true")==std::string::npos || json.find("\"feature\":0")==std::string::npos)
        throw std::runtime_error("sketch snapshot did not round trip");

    s=send(s,R"({"action":"constraint","id":1,"constraint":{
        "id":0,"kind":"horizontal","contour":0,"vertex":0,"edge":0,
        "contourB":0,"vertexB":0,"edgeB":0,"value":0}})");
    s=send(s,R"({"action":"dimension","id":1,"contour":0,"edge":0,"value":100})");
    s=send(s,R"({"action":"dimension","id":1,"contour":1,"edge":0,"value":6})");
    json=sketches(s);
    if (json.find("\"kind\":\"horizontal\"")==std::string::npos ||
        json.find("\"kind\":\"length\"")==std::string::npos ||
        json.find("\"kind\":\"radius\"")==std::string::npos)
        throw std::runtime_error("constraints or dimensions were not stored");

    Session body(rad3d_sketch_form(s.get(),rad3d_revision(s.get()),1,0,0,8,0,0),
                 rad3d_session_destroy);
    if (!body) throw std::runtime_error("sketch form failed: "+std::string(rad3d_last_error()));
    const double before=(100*50-std::numbers::pi*36)*8;
    if (rad3d_body_count(body.get())!=1 || std::abs(volume(body)-before)>1e-4)
        throw std::runtime_error("existing sketch did not form the expected solid: bodies="+
            std::to_string(rad3d_body_count(body.get()))+" volume="+std::to_string(volume(body))+
            " expected="+std::to_string(before)+" sketches="+sketches(s));
    json=sketches(body);
    if (json.find("\"visible\":true")==std::string::npos || json.find("\"feature\":1")==std::string::npos)
        throw std::runtime_error("formed sketch was hidden or detached from its object");
    if (rad3d_sketch_form(s.get(),rad3d_revision(s.get()),99,0,0,8,0,0)!=nullptr ||
        std::string(rad3d_last_error()).empty())
        throw std::runtime_error("missing sketch should be rejected");

    auto resized=send(body,R"({"action":"dimension","id":1,"contour":0,"edge":0,"value":120})");
    const double after=(120*50-std::numbers::pi*36)*8;
    if (std::abs(volume(resized)-after)>1e-4)
        throw std::runtime_error("editing a referenced dimension did not rebuild the body");
    if (rad3d_undo(resized.get()) || std::abs(volume(resized)-before)>1e-4)
        throw std::runtime_error("dimension rebuild was not one undo step");
    if (sketches(resized).find("\"value\":100")==std::string::npos)
        throw std::runtime_error("undo did not restore the previous sketch dimension");
    if (rad3d_redo(resized.get()) || std::abs(volume(resized)-after)>1e-4)
        throw std::runtime_error("redo did not restore the rebuilt body");

    auto copied=send(resized,R"({"action":"copy","id":1})");
    json=sketches(copied);
    if (json.find("\"id\":2")==std::string::npos || json.find("(copy)")==std::string::npos)
        throw std::runtime_error("sketch copy did not get an independent id");
    copied=send(copied,R"({"action":"rename","id":2,"name":"辅助草图"})");
    copied=send(copied,R"({"action":"visibility","id":2,"visible":false})");
    json=sketches(copied);
    if (json.find("辅助草图")==std::string::npos || json.find("\"visible\":false")==std::string::npos)
        throw std::runtime_error("sketch metadata edits failed");
    copied=send(copied,R"({"action":"delete","id":2})");
    if (sketches(copied).find("辅助草图")!=std::string::npos)
        throw std::runtime_error("unreferenced sketch could not be deleted");

    Session rejected(rad3d_sketch_next(copied.get(),rad3d_revision(copied.get()),
        R"({"action":"delete","id":1})"),rad3d_session_destroy);
    if (rejected || std::string(rad3d_last_error()).empty())
        throw std::runtime_error("referenced sketch must not be deleted independently");
    Session conflict(rad3d_sketch_next(copied.get(),rad3d_revision(copied.get()),
        R"({"action":"constraint","id":1,"constraint":{
            "id":0,"kind":"vertical","contour":0,"vertex":0,"edge":0,
            "contourB":0,"vertexB":0,"edgeB":0,"value":0}})"),rad3d_session_destroy);
    if (conflict || std::string(rad3d_last_error()).empty())
        throw std::runtime_error("conflicting constraint must be rejected without changing the sketch");

    const auto project=std::filesystem::temp_directory_path()/"rad3d-sketch-api.rad3d";
    std::filesystem::remove(project);
    if (rad3d_save_project(copied.get(),project.string().c_str(),1,0))
        throw std::runtime_error(rad3d_last_error());
    Session reopened(rad3d_open_project(project.string().c_str()),rad3d_session_destroy);
    if (!reopened || rad3d_body_count(reopened.get())!=1 ||
        std::abs(volume(reopened)-after)>1e-4 ||
        sketches(reopened).find("\"kind\":\"length\"")==std::string::npos)
        throw std::runtime_error("sketch objects did not survive save and reopen");
    std::filesystem::remove(project);
    std::cout<<"PASS sketch api: objects, constraints, dimensions, rebuild and reopen\n";
}
