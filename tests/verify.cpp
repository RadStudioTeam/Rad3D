#include <rad3d/solid.hpp>
#include <rad3d/document.hpp>
#include <rad3d/c_api.h>
#include <memory>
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
            auto u8=(folder/std::filesystem::u8path(std::string("安装板")+ext)).u8string();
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
                rad3d_undo(s.get()) || rad3d_body_count(s.get()) != 0 ||
                rad3d_mesh(s.get(), checkMesh, &triangles) || triangles != 0 ||
                rad3d_redo(s.get()) || rad3d_body_count(s.get()) != 1)
                throw std::runtime_error("Mobile session regression");
        }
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
