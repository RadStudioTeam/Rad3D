#include <rad3d/solid.hpp>
#include <rad3d/document.hpp>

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
void verifyPlugins();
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
    if (mode == "plugins") {
        verifyPlugins();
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
