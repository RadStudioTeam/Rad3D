// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "references.hpp"
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/regions.hpp>
#include "archive.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace rad3d;

namespace {

constexpr double kPi = std::numbers::pi;
int passed = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAIL: " + what);
    ++passed;
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double tolerance = 1e-5) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tolerance;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::string readBytes(const files::Path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeBytes(const files::Path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string number(double value, int precision = 3) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(precision);
    out << value;
    return out.str();
}

struct TempDir {
    files::Path path;
    TempDir() {
        path = std::filesystem::temp_directory_path() /
            ("rad3d-topology-" + std::to_string(
                static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

Sketch rectSketch(int id, std::wstring name, const Plane& plane, UV a, UV b) {
    Sketch s;
    s.id = id;
    s.name = std::move(name);
    s.plane = plane;
    s.profiles.push_back(Profile::rectangle(a, b));
    return s;
}

Document makePlateWithHole(double holeX, double thickness) {
    Document doc;
    SketchFeatureRequest plate;
    plate.sketch = rectSketch(0, L"底板", Plane::base(0), {0, 0}, {80, 50});
    plate.sketch.support.datum = 0;
    plate.operation = FeatureOp::NewBody;
    plate.form = 0;
    plate.extent = thickness;
    plate.name = L"底板";
    plate.keepSketchVisible = true;
    const int body = doc.applySketchFeature(plate);

    Sketch hole;
    hole.name = L"通孔";
    hole.plane = Plane{{0, 0, thickness}, {0, 0, 1}, {1, 0, 0}};
    hole.profiles.push_back(Profile::circle({holeX, 15}, 5));
    SketchFeatureRequest cut;
    cut.sketch = hole;
    cut.operation = FeatureOp::ThroughCut;
    cut.name = L"通孔";
    cut.targetBodyId = body;
    doc.applySketchFeature(cut);
    return doc;
}

struct CircularEdge {
    double x = 0, y = 0, z = 0, diameter = 0;
};

std::vector<CircularEdge> circularEdges(const Solid& solid) {
    std::vector<CircularEdge> edges;
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const EdgeFingerprint fp = solid.edgeFingerprint(i);
        if (fp.straight || !(fp.length > 1e-6)) continue;
        edges.push_back({fp.midpoint.x, fp.midpoint.y, fp.midpoint.z, fp.length / kPi});
    }
    return edges;
}

struct MeasuredHole {
    double x = 0, y = 0, diameter = 0;
    std::vector<double> zs;
};

std::vector<MeasuredHole> measuredThroughHoles(const Solid& solid) {
    std::vector<MeasuredHole> holes;
    for (const CircularEdge& edge : circularEdges(solid)) {
        bool merged = false;
        for (MeasuredHole& hole : holes) {
            if (near(hole.x, edge.x, 1e-3) && near(hole.y, edge.y, 1e-3) &&
                near(hole.diameter, edge.diameter, 1e-3)) {
                hole.zs.push_back(edge.z);
                merged = true;
                break;
            }
        }
        if (!merged) holes.push_back({edge.x, edge.y, edge.diameter, {edge.z}});
    }
    for (MeasuredHole& hole : holes) std::sort(hole.zs.begin(), hole.zs.end());
    std::sort(holes.begin(), holes.end(), [](const MeasuredHole& a, const MeasuredHole& b) {
        if (!near(a.x, b.x, 1e-6)) return a.x < b.x;
        return a.y < b.y;
    });
    return holes;
}

struct HoleSpec {
    double x = 0, y = 0, diameter = 0;
};

// Minimal diagnostic used only by this fixture: checks measured through-hole
// axis position and diameter independently of volume or bounding box.
std::string holeSpecMismatch(const Solid& solid, const std::vector<HoleSpec>& expected,
                             double tolerance = 0.01) {
    const auto holes = measuredThroughHoles(solid);
    if (holes.size() != expected.size()) {
        return "expected " + std::to_string(expected.size()) + " holes, measured " +
            std::to_string(holes.size());
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        bool found = false;
        for (const MeasuredHole& hole : holes) {
            if (std::hypot(hole.x - expected[i].x, hole.y - expected[i].y) <= tolerance &&
                std::abs(hole.diameter - expected[i].diameter) <= tolerance) {
                found = true;
                break;
            }
        }
        if (found) continue;
        std::string message = "hole " + std::to_string(i) + ": expected (" +
            number(expected[i].x) + "," + number(expected[i].y) + ") d=" +
            number(expected[i].diameter) + "; measured";
        for (const MeasuredHole& hole : holes)
            message += " (" + number(hole.x) + "," + number(hole.y) + ") d=" + number(hole.diameter);
        return message;
    }
    return {};
}

int findVerticalCornerEdge(const Solid& solid, double x, double y, double expectedLength,
                           double tolerance = 1e-3) {
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const EdgeFingerprint fp = solid.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - x) > tolerance || std::abs(fp.start.y - y) > tolerance ||
            std::abs(fp.end.x - x) > tolerance || std::abs(fp.end.y - y) > tolerance) continue;
        if (std::abs(std::abs(fp.end.z - fp.start.z) - expectedLength) <= tolerance) return i;
    }
    return 0;
}

std::vector<std::pair<double, double>> splitCornerSegments(const Solid& solid, double x, double y) {
    std::vector<std::pair<double, double>> segments;
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const EdgeFingerprint fp = solid.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - x) > 1e-3 || std::abs(fp.start.y - y) > 1e-3 ||
            std::abs(fp.end.x - x) > 1e-3 || std::abs(fp.end.y - y) > 1e-3) continue;
        segments.push_back({std::min(fp.start.z, fp.end.z), std::max(fp.start.z, fp.end.z)});
    }
    std::sort(segments.begin(), segments.end());
    return segments;
}

template<class T> FaceFingerprint topPlanarFace(const T& doc, int bodyId) {
    for (const auto& face : doc.get(bodyId).solid.planarFaceFingerprints())
        if (face.normal.z > 0.999 && face.planeOrigin.z > 1e-6) return face;
    throw std::runtime_error("top planar face missing");
}

void verifyHolePositionFixture() {
    Document reference = makePlateWithHole(20, 6);
    const int body = 1;
    const double baseArea = 80.0 * 50.0 - 25.0 * kPi;
    check(near(reference.get(body).solid.metrics().volume_mm3, 6.0 * baseArea, 0.01),
          "T1 control: 80x50x6 plate with d10 hole at (20,15) has analytic volume");
    check(holeSpecMismatch(reference.get(body).solid, {{20, 15, 10}}).empty(),
          "T1 control: measured through-hole centre (20,15) and diameter 10 match the reference");
    {
        const auto holes = measuredThroughHoles(reference.get(body).solid);
        check(holes.size() == 1 && holes[0].zs.size() == 2 &&
              near(holes[0].zs.front(), 0, 1e-3) && near(holes[0].zs.back(), 6, 1e-3),
              "T1 control: circular hole edges measure bottom and top planes z=0 and z=6");
    }

    Feature thick = reference.feature(1);
    thick.extent = 8;
    std::string error;
    check(reference.updateFeature(1, thick, error) && error.empty(),
          "T1 control: thickness edit 6 -> 8 rebuilds successfully");
    check(near(reference.get(body).solid.metrics().volume_mm3, 8.0 * baseArea, 0.01) &&
          near(reference.get(body).solid.metrics().size_mm[0], 80, 1e-3) &&
          near(reference.get(body).solid.metrics().size_mm[1], 50, 1e-3) &&
          near(reference.get(body).solid.metrics().size_mm[2], 8, 1e-3),
          "T1 control: thickness 8 keeps XY outline and matches 8*(4000-25*pi) volume");
    check(holeSpecMismatch(reference.get(body).solid, {{20, 15, 10}}).empty(),
          "T1 control: thickness edit preserves hole centre and diameter");
    {
        const auto holes = measuredThroughHoles(reference.get(body).solid);
        check(holes.size() == 1 && holes[0].zs.size() == 2 &&
              near(holes[0].zs.front(), 0, 1e-3) && near(holes[0].zs.back(), 8, 1e-3),
              "T1 control: thickness edit moves only the top hole edge to z=8");
    }

    auto fresh=makePlateWithHole(20,8);
    check(reference.bodies().size()==1 && reference.get(body).solid.metrics().solid_count==1 &&
          near(fresh.get(body).solid.metrics().volume_mm3,reference.get(body).solid.metrics().volume_mm3) &&
          holeSpecMismatch(fresh.get(body).solid,{{20,15,10}}).empty(),
          "B: fresh plate and replay have the same measured bore and volume");
    for (bool reverse:{false,true}) {
        auto pair=makePlateWithHole(reverse?60:20,6);
        SketchFeatureRequest drill;
        drill.sketch=pair.sketch(2);
        drill.sketch.id=0;
        drill.sketch.profiles={Profile::circle({reverse?20.:60.,15},5)};
        drill.operation=FeatureOp::ThroughCut;
        drill.name=L"Second";
        drill.targetBodyId=1;
        pair.applySketchFeature(drill);
        ToolParams bevel;
        bevel.kind=ToolKind::Chamfer;
        bevel.value=.5;
        const auto& solid=pair.get(1).solid;
        for (int i=1;i<=solid.edgeCount();++i) {
            auto edge=solid.edgeFingerprint(i);
            if (!edge.straight && near(edge.midpoint.x,20) && near(edge.midpoint.z,6))
                bevel.elements.push_back(i);
        }
        pair.applyToolFeature(1,bevel);
        auto taller=pair.feature(1);
        taller.extent=8;
        if (!pair.updateFeature(1,taller,error)) throw std::runtime_error("B: "+error);
        auto rims=circularEdges(pair.get(1).solid);
        for (double x:{20.,60.})
            check(std::ranges::count_if(rims,[&](auto e){
                return near(e.x,x) && near(e.y,15) && near(e.z,8) && near(e.diameter,x==20?11:10);
            })==1,"B: chamfer follows the specified bore in both creation orders");
        auto thin=pair;
        auto tooThin=thin.feature(1);
        tooThin.extent=.2;
        auto before=thin.revision();
        check(!thin.updateFeature(1,tooThin,error) && thin.feature(4).broken &&
              thin.revision()==before && near(thin.feature(1).extent,8) &&
              near(thin.feature(4).edgeRefs.front().midpoint.z,8),
              "B: failed chamfer never publishes speculative rim height");
        auto bore=pair.sketch(reverse?3:2);
        bore.profiles.front().resizeElement(0,6);
        if (!pair.replaceSketch(bore,true,error)) throw std::runtime_error("B bore resize: "+error);
        check(std::ranges::any_of(circularEdges(pair.get(1).solid),[](auto e){
            return near(e.x,20) && near(e.diameter,13) && near(e.z,8);
        }),"B: resizing a bore preserves the chamfer on its own rim");
        pair.undo();
        auto lost=pair.sketch(reverse?3:2);
        lost.profiles={Profile::circle({40,15},5)};
        auto rev=pair.revision();
        check(!pair.replaceSketch(lost,true,error) && pair.revision()==rev &&
              contains(error,"Feature #4"),"B: missing bore cannot transfer chamfer to equal neighbour");
    }
    Document mirrored = makePlateWithHole(60, 8);
    check(near(mirrored.get(body).solid.metrics().volume_mm3,
               reference.get(body).solid.metrics().volume_mm3, 1e-4) &&
          near(mirrored.get(body).solid.metrics().size_mm[0], 80, 1e-3) &&
          near(mirrored.get(body).solid.metrics().size_mm[1], 50, 1e-3) &&
          near(mirrored.get(body).solid.metrics().size_mm[2], 8, 1e-3),
          "T2 counterexample: mirrored hole (60,15) keeps identical volume and bounding box");
    const std::string mismatch = holeSpecMismatch(mirrored.get(body).solid, {{20, 15, 10}});
    check(!mismatch.empty() && contains(mismatch, "(60.000,15.000)") &&
          contains(mismatch, "(20.000,15.000)") && contains(mismatch, "d=10.000"),
          "T2 counterexample: hole position check rejects (60,15) against expected (20,15) d=10 even though volume matches");
    check(holeSpecMismatch(mirrored.get(body).solid, {{60, 15, 10}}).empty(),
          "T2 control: the mirror only passes when the expected position itself is changed to (60,15)");
}

void verifyProfileReorderFixture() {
    Document doc;
    Sketch sketch;
    sketch.name = L"双矩形";
    sketch.plane = Plane::base(0);
    sketch.profiles = {Profile::rectangle({0, 0}, {10, 10}),
                       Profile::rectangle({20, 0}, {30, 10})};
    SketchFeatureRequest request;
    request.sketch = sketch;
    request.operation = FeatureOp::NewBody;
    request.form = 0;
    request.extent = 5;
    request.name = L"左块";
    request.cell = {0};
    const int body = doc.applySketchFeature(request);
    check(body == 1 && doc.feature(1).cell == std::vector<int>{0} &&
          near(doc.get(body).solid.metrics().volume_mm3, 500, 1e-3) &&
          near(doc.get(body).solid.center().x, 5, 1e-6),
          "T3 profile-reorder setup: cell {0} extrudes only the left 10x10 rectangle at x=5");

    auto rotated=doc;
    auto cycle=doc.sketch(1);
    auto& loop=cycle.profiles.front();
    loop.start=loop.chain.front().end;
    std::rotate(loop.chain.begin(),loop.chain.begin()+1,loop.chain.end());
    std::string reason;
    check(rotated.replaceSketch(cycle,true,reason) && near(rotated.get(body).solid.metrics().volume_mm3,500),
          "A: a cyclic starting-point change preserves directed cell identity");
    loop.chain.front().elementId=0;
    check(!rotated.replaceSketch(cycle,true,reason) && contains(reason,"ambiguous"),
          "A: identical geometry cannot hide a missing segment identity");
    Sketch reordered = doc.sketch(1);
    std::swap(reordered.profiles[0], reordered.profiles[1]);
    auto both=reordered;
    both.profiles[0].resizeElement(0,14);
    both.profiles[1].resizeElement(0,13);
    std::string swappedError;
    check(!doc.replaceSketch(both,true,swappedError) && contains(swappedError,"ambiguous"),
          "A: swapping and resizing both contours cannot steal selected slot");
    const std::uint64_t revBefore = doc.revision();
    const std::size_t stepsBefore = doc.historySteps();
    bool reorderRejected = false;
    std::string error;
    try {
        doc.putSketch(reordered);
    } catch (const std::exception& failure) {
        reorderRejected = true;
        error = failure.what();
    }
    check(reorderRejected && contains(error, "Feature #1") && contains(error, "ambiguous") &&
          doc.revision() == revBefore && doc.historySteps() == stepsBefore &&
          near(doc.sketch(1).profiles[0].start.u, 0) &&
          !doc.featureHistory().needsRebuild &&
          near(doc.get(body).solid.center().x, 5, 1e-6) &&
          near(doc.get(body).solid.metrics().volume_mm3, 500, 1e-3),
          "T3 profile-reorder: ambiguous region reference is rejected before commit and keeps sketch, body, revision and undo");

    // Control: a non-ambiguous same-index geometry edit is still accepted,
    // rebuilds once, and both undo steps restore the original model.
    Sketch resized = doc.sketch(1);
    resized.profiles[0] = Profile::rectangle({0, 0}, {15, 10});
    check(doc.putSketch(resized) == 1 && doc.featureHistory().needsRebuild &&
          near(doc.get(body).solid.center().x, 5, 1e-6) &&
          near(doc.get(body).solid.metrics().volume_mm3, 500, 1e-3),
          "T3 profile-reorder control: same-index resize is staged while the old body stays at x=5");
    error.clear();
    check(doc.rebuildFeatureHistory(error) && error.empty() &&
          near(doc.sketch(1).profiles[0].dimension(0), 15) &&
          near(doc.get(body).solid.metrics().volume_mm3, 750, 1e-3) &&
          near(doc.get(body).solid.center().x, 7.5, 1e-6) &&
          !doc.featureHistory().needsRebuild && !doc.feature(1).broken,
          "T3 profile-reorder control: same-index 15x10 edit rebuilds to 750 mm^3 at x=7.5");
    doc.undo();
    check(doc.featureHistory().needsRebuild &&
          near(doc.sketch(1).profiles[0].dimension(0), 15) &&
          near(doc.get(body).solid.metrics().volume_mm3, 500, 1e-3),
          "T3 profile-reorder control: first undo returns to the edited-sketch pending state");
    doc.undo();
    check(!doc.featureHistory().needsRebuild && !doc.feature(1).broken &&
          near(doc.sketch(1).profiles[0].start.u, 0) &&
          near(doc.sketch(1).profiles[0].dimension(0), 10) &&
          near(doc.get(body).solid.center().x, 5, 1e-6) &&
          doc.canRedo(),
          "T3 profile-reorder control: second undo restores the original contour and clean state");

    // Legacy Feature.regions selects by region index instead of explicit cell
    // indices; it must not silently follow a reordered region either.
    {
        Document legacy;
        SketchFeatureRequest legacyRequest = request;
        legacyRequest.sketch = Sketch();
        legacyRequest.sketch.name = L"双矩形";
        legacyRequest.sketch.plane = Plane::base(0);
        legacyRequest.sketch.profiles = {Profile::rectangle({0, 0}, {10, 10}),
                                        Profile::rectangle({20, 0}, {30, 10})};
        legacyRequest.regions = {0};
        legacyRequest.cell.clear();
        const int legacyBody = legacy.applySketchFeature(legacyRequest);
        check(legacyBody == 1 &&
              near(legacy.get(legacyBody).solid.metrics().volume_mm3, 500, 1e-3) &&
              near(legacy.get(legacyBody).solid.center().x, 5, 1e-6),
              "T3 regions-reference setup: region index 0 extrudes the left rectangle at x=5");
        Sketch swapped = legacy.sketch(1);
        std::swap(swapped.profiles[0], swapped.profiles[1]);
        bool rejected = false;
        std::string legacyError;
        try {
            legacy.putSketch(swapped);
        } catch (const std::exception& failure) {
            rejected = true;
            legacyError = failure.what();
        }
        check(rejected && contains(legacyError, "Feature #1") &&
              contains(legacyError, "ambiguous") &&
              near(legacy.get(legacyBody).solid.center().x, 5, 1e-6),
              "T3 regions-reference reorder: ambiguous region index is rejected before commit");
        const auto snapshot=legacy.revision();
        const auto undoCount=legacy.historySteps();
        for (bool construction : {true,false}) {
            Sketch changed=legacy.sketch(1);
            if (construction) changed.profiles[0].construction=true;
            else changed.profiles[1]=Profile::circle({5,5},2);
            legacyError.clear();
            const bool accepted=legacy.replaceSketch(changed,true,legacyError);
            check(!accepted && contains(legacyError,"Feature #1") &&
                  legacy.revision()==snapshot && legacy.historySteps()==undoCount &&
                  !legacy.featureHistory().needsRebuild &&
                  near(legacy.get(legacyBody).solid.center().x,5) &&
                  near(legacy.get(legacyBody).solid.metrics().volume_mm3,500),
                  construction ? "T3 legacy region 0 must not jump to the other block when its outer becomes construction"
                               : "T3 legacy region 0 cannot silently acquire a hole from a different contour");
        }
        Sketch resizedRegion = legacy.sketch(1);
        resizedRegion.profiles[0] = Profile::rectangle({0, 0}, {15, 10});
        check(legacy.putSketch(resizedRegion) == 1 &&
              legacy.featureHistory().needsRebuild,
              "T3 regions-reference control: same-index region resize is accepted");
        legacyError.clear();
        check(legacy.rebuildFeatureHistory(legacyError) && legacyError.empty() &&
              near(legacy.get(legacyBody).solid.metrics().volume_mm3, 750, 1e-3) &&
              near(legacy.get(legacyBody).solid.center().x, 7.5, 1e-6),
              "T3 regions-reference control: same-index region resize rebuilds to 750 mm^3 at x=7.5");
    }

    // Control: a change that really alters the selected region boundary is
    // rejected explicitly, preserves the last body and can be undone.
    Document boundary;
    Sketch two;
    two.name = L"双矩形";
    two.plane = Plane::base(0);
    two.profiles = {Profile::rectangle({0, 0}, {10, 10}),
                    Profile::rectangle({20, 0}, {30, 10})};
    SketchFeatureRequest boundaryRequest = request;
    boundaryRequest.sketch = two;
    const int boundaryBody = boundary.applySketchFeature(boundaryRequest);
    Sketch overlap = boundary.sketch(1);
    overlap.profiles[1] = Profile::rectangle({5, 0}, {15, 10});
    boundary.putSketch(overlap);
    const std::uint64_t boundaryRev = boundary.revision();
    const std::size_t boundarySteps = boundary.historySteps();
    error.clear();
    const bool boundaryRebuilt = boundary.rebuildFeatureHistory(error);
    check(!boundaryRebuilt && !error.empty() &&
          (contains(error, "选区") || contains(error, "区域") || contains(error, "轮廓")),
          "T3 boundary-change control: overlapping contours fail rebuild with a region diagnostic");
    check(near(boundary.get(boundaryBody).solid.center().x, 5, 1e-6) &&
          near(boundary.get(boundaryBody).solid.metrics().volume_mm3, 500, 1e-3) &&
          boundary.revision() == boundaryRev && boundary.historySteps() == boundarySteps &&
          boundary.feature(1).broken && boundary.featureHistory().needsRebuild,
          "T3 boundary-change control: failure keeps the last valid body, revision and undo steps");
    boundary.undo();
    check(!boundary.feature(1).broken && !boundary.featureHistory().needsRebuild &&
          near(boundary.get(boundaryBody).solid.center().x, 5, 1e-6) &&
          near(boundary.sketch(1).profiles[1].start.u, 20),
          "T3 boundary-change control: undo restores the pre-edit sketch and clears the broken feature");

    // Sweep path/section contours have the same index-only reference risk.
    {
        Document sweep;
        Sketch section;
        section.name = L"截面";
        section.plane = Plane::base(0);
        section.profiles = {Profile::circle({0, 0}, 2)};
        Sketch path;
        path.name = L"路径";
        path.plane = Plane::base(1);
        path.profiles = {Profile{{0, 20}, {{{7, 20}}}}, Profile{{0, 0}, {{{10, 0}}}}};
        const int sectionId = sweep.putSketch(section, true);
        const int pathId = sweep.putSketch(path, true);
        const int swept = sweep.applySweepFeature(sectionId, 0, pathId, 1);
        check(swept > 0 && sweep.feature(1).kind == FeatureKind::Sweep &&
              near(sweep.get(swept).solid.metrics().volume_mm3, 40 * kPi, 1e-4),
              "T3 sweep-reference setup: path profile 1 sweeps 10 mm at 40*pi mm^3");
        const std::uint64_t sweepRev = sweep.revision();
        const std::size_t sweepSteps = sweep.historySteps();
        Sketch swapped = sweep.sketch(pathId);
        std::swap(swapped.profiles[0], swapped.profiles[1]);
        bool sweepRejected = false;
        std::string sweepError;
        try {
            sweep.putSketch(swapped);
        } catch (const std::exception& failure) {
            sweepRejected = true;
            sweepError = failure.what();
        }
        check(sweepRejected && contains(sweepError, "Sweep #1") &&
              contains(sweepError, "ambiguous") &&
              sweep.revision() == sweepRev && sweep.historySteps() == sweepSteps &&
              near(sweep.sketch(pathId).profiles[0].start.v, 20, 1e-6) &&
              !sweep.featureHistory().needsRebuild &&
              near(sweep.get(swept).solid.metrics().volume_mm3, 40 * kPi, 1e-4),
              "T3 sweep-reference reorder: ambiguous section/path index is rejected before commit");
        Sketch longer = sweep.sketch(pathId);
        longer.profiles[1] = Profile{{0, 0}, {{{12, 0}}}};
        check(sweep.putSketch(longer) == pathId && sweep.featureHistory().needsRebuild,
              "T3 sweep-reference control: same-index path length edit is still accepted");
        sweepError.clear();
        check(sweep.rebuildFeatureHistory(sweepError) && sweepError.empty() &&
              near(sweep.get(swept).solid.metrics().volume_mm3, 48 * kPi, 1e-4) &&
              !sweep.featureHistory().needsRebuild,
              "T3 sweep-reference control: same-index path edit rebuilds to 48*pi mm^3");
    }
}

Document blockWithExtrude(int& bodyId) {
    Document doc;
    SketchFeatureRequest base;
    base.sketch = rectSketch(0, L"方块", Plane::base(0), {0, 0}, {20, 20});
    base.operation = FeatureOp::NewBody;
    base.form = 0;
    base.extent = 10;
    base.name = L"方块";
    bodyId = doc.applySketchFeature(base);
    return doc;
}

Document splitCornerDocument(const Feature& filletFeature) {
    int body = 0;
    Document doc = blockWithExtrude(body);
    Sketch notch;
    notch.name = L"切边缺口";
    notch.plane = Plane::base(1);
    notch.profiles.push_back(Profile::circle({0, 5}, 2));
    SketchFeatureRequest cut;
    cut.sketch = notch;
    cut.operation = FeatureOp::ThroughCut;
    cut.name = L"切边缺口";
    cut.targetBodyId = body;
    doc.applySketchFeature(cut);

    FeatureHistory history = doc.featureHistory();
    Feature stored = filletFeature;
    stored.id = 3;
    stored.targetBodyId = body;
    stored.resultBodyId = body;
    stored.name = L"角圆角";
    history.list.push_back(stored);
    history.nextFeatureId = 4;
    history.needsRebuild = true;
    doc.setFeatureHistory(history);
    return doc;
}

Feature filletFullCorner(double radius) {
    int body = 0;
    Document pristine = blockWithExtrude(body);
    const int edge = findVerticalCornerEdge(pristine.get(body).solid, 0, 0, 10);
    if (!edge) throw std::runtime_error("probe corner edge missing");
    ToolParams fillet;
    fillet.kind = ToolKind::Fillet;
    fillet.value = radius;
    fillet.count = 2;
    fillet.axis = 2;
    fillet.elements = {edge};
    pristine.applyToolFeature(body, fillet);
    const Feature feature = pristine.feature(2);
    if (feature.edgeRefs.size() != 1 || !feature.edgeRefs[0].straight ||
        !near(feature.edgeRefs[0].length, 10, 1e-3) ||
        !near(feature.edgeRefs[0].start.z, 0, 1e-3) ||
        !near(feature.edgeRefs[0].end.z, 10, 1e-3))
        throw std::runtime_error("probe full-edge reference missing");
    return feature;
}

void verifySplitEdgeFixture() {
    const double notchedVolume = 4000.0 - 40.0 * kPi;
    const double singleFilletRemoved = (4.0 - kPi) * 0.25 * 3.0 / 4.0;

    // Guard case: a radius that cannot survive on the shortened edge fails at
    // feature #3. The fixture records what diagnostics currently say.
    Document split = splitCornerDocument(filletFullCorner(2));
    check(near(split.get(1).solid.metrics().volume_mm3, notchedVolume, 0.05) &&
          split.get(1).solid.metrics().solid_count == 1,
          "T3 split-edge setup: upstream XZ through-cut splits the corner edge and removes 40*pi mm^3");
    {
        const auto segments = splitCornerSegments(split.get(1).solid, 0, 0);
        check(segments.size() == 2 &&
              near(segments[0].first, 0, 1e-3) && near(segments[0].second, 3, 1e-3) &&
              near(segments[1].first, 7, 1e-3) && near(segments[1].second, 10, 1e-3),
              "T3 split-edge setup: original z=0..10 corner edge is now two z=0..3 and z=7..10 edges");
    }
    const std::uint64_t splitRev = split.revision();
    const std::size_t splitSteps = split.historySteps();
    std::string error;
    const bool splitRebuilt = split.rebuildFeatureHistory(error);
    check(!splitRebuilt && contains(error, "Feature #3") && contains(error, "Edge reference lost") &&
          contains(error, "edgeRef[0]"),
          "T3 split-edge guard: full-length reference fails at feature #3 with an indexed edge-reference diagnostic");
    check(near(split.get(1).solid.metrics().volume_mm3, notchedVolume, 0.05) &&
          split.revision() == splitRev && split.historySteps() == splitSteps &&
          !split.feature(1).broken && !split.feature(2).broken && split.feature(3).broken &&
          split.featureHistory().needsRebuild,
          "T3 split-edge guard: failure keeps the last valid notched body, revision and undo steps");
    // Reselect one real short segment, reduce the radius, and recover with one
    // undoable step.
    const int shortEdge = findVerticalCornerEdge(split.get(1).solid, 0, 0, 3);
    check(shortEdge > 0, "T3 split-edge recovery: a real 3 mm fragment edge is available to reselect");
    Feature fixed = split.feature(3);
    fixed.tool.value = 0.5;
    fixed.tool.elements = {shortEdge};
    fixed.edgeRefs = split.captureEdgeReferences(1, {shortEdge});
    error.clear();
    const bool recovered = split.updateFeature(3, fixed, error);
    check(recovered && error.empty() && !split.feature(3).broken &&
          !split.featureHistory().needsRebuild &&
          near(split.get(1).solid.metrics().volume_mm3, notchedVolume - singleFilletRemoved, 0.05) &&
          split.revision() == splitRev + 1 && split.historySteps() == splitSteps + 1,
          "T3 split-edge recovery: reselecting a fragment and radius 0.5 rebuilds exactly one undo step");
    split.undo();
    check(near(split.get(1).solid.metrics().volume_mm3, notchedVolume, 0.05) &&
          split.feature(3).broken && split.featureHistory().needsRebuild,
          "T3 split-edge recovery undo: restores the notched model and pending broken state");
    split.redo();
    check(near(split.get(1).solid.metrics().volume_mm3, notchedVolume - singleFilletRemoved, 0.05) &&
          !split.feature(3).broken && !split.featureHistory().needsRebuild,
          "T3 split-edge recovery redo: restores the filleted fragment result");

    // The same split with radius 0.5 at feature creation must also refuse the
    // old full-edge reference instead of quietly selecting one fragment.
    Document silent = splitCornerDocument(filletFullCorner(0.5));
    const std::uint64_t silentRev = silent.revision();
    const std::size_t silentSteps = silent.historySteps();
    error.clear();
    const bool silentRebuilt = silent.rebuildFeatureHistory(error);
    check(!silentRebuilt && contains(error, "Feature #3") &&
          contains(error, "Edge reference lost") && contains(error, "edgeRef[0]") &&
          silent.feature(3).broken && silent.featureHistory().needsRebuild &&
          near(silent.get(1).solid.metrics().volume_mm3, notchedVolume, 0.05) &&
          silent.revision() == silentRev && silent.historySteps() == silentSteps,
          "T3 split-edge guard: radius 0.5 full-edge reference is also rejected and keeps the notched body unchanged");
}

void verifySimilarFaceInsertionFixture() {
    // Static similar-face control for support resolution: two +Z faces share
    // the same XY anchor, so a fingerprint away from both planes is ambiguous.
    {
        Document stacked;
        Solid two = Solid::box(10, 10, 5).combine(BooleanOp::Fuse, Solid::box(10, 10, 5, {0, 0, 10}));
        const int body = stacked.add(L"叠块", std::move(two));
        Sketch support;
        support.name = L"歧义支撑";
        support.plane = Plane{{0, 0, 8}, {0, 0, 1}, {1, 0, 0}};
        support.profiles = {Profile::rectangle({0, 0}, {10, 10})};
        support.support.datum = -1;
        support.support.body = body;
        support.support.face = 1;
        support.support.origin = {0, 0, 8};
        support.support.normal = {0, 0, 1};
        support.support.anchor = {5, 5, 8};
        std::string error;
        check(!stacked.resolveSketchSupport(support, error) && contains(error, "ambiguous"),
              "T3 similar-face control: two same-anchor +Z faces make an intermediate sketch support ambiguous");
        support.plane.origin = {0, 0, 5};
        support.support.origin = {0, 0, 5};
        support.support.anchor = {5, 5, 5};
        error.clear();
        check(stacked.resolveSketchSupport(support, error) && error.empty(),
              "T3 similar-face control: exact same-plane candidate resolves uniquely");
    }

    // Face-index tool path: insert a similar coplanar-normal face upstream by
    // changing the through-cut into two slices. Rebuild must fail at feature
    // #3 and keep the last valid body; currently diagnostics are indirect.
    Document doc;
    int body = 0;
    {
        SketchFeatureRequest base;
        base.sketch = rectSketch(0, L"方块", Plane::base(0), {0, 0}, {10, 10});
        base.operation = FeatureOp::NewBody;
        base.form = 0;
        base.extent = 10;
        base.name = L"方块";
        body = doc.applySketchFeature(base);
    }
    {
        Sketch slice;
        slice.name = L"中切";
        slice.plane = Plane::base(1);
        slice.profiles = {Profile::rectangle({-1, 4}, {11, 6})};
        SketchFeatureRequest cut;
        cut.sketch = slice;
        cut.operation = FeatureOp::ThroughCut;
        cut.name = L"中切";
        cut.targetBodyId = body;
        doc.applySketchFeature(cut);
    }
    check(near(doc.get(body).solid.metrics().volume_mm3, 800, 1e-3) &&
          doc.get(body).solid.metrics().solid_count == 2,
          "T3 similar-face setup: horizontal through-cut leaves two 10x10x4 solids in body #1");
    int lowerTop = 0;
    for (const auto& face : doc.get(body).solid.planarFaceFingerprints())
        if (face.normal.z > 0.99 && near(face.planeOrigin.z, 4, 1e-3) &&
            near(face.anchor.x, 5, 1e-3) && near(face.anchor.y, 5, 1e-3))
            lowerTop = face.index;
    check(lowerTop > 0, "T3 similar-face setup: lower +Z top face anchor (5,5) found");
    {
        ToolParams push;
        push.kind = ToolKind::PushPull;
        push.value = 1;
        push.vector = {0, 0, 1};
        push.elements = {lowerTop};
        doc.applyToolFeature(body, push);
    }
    check(near(doc.get(body).solid.metrics().volume_mm3, 900, 1e-3) &&
          doc.feature(3).tool.kind == ToolKind::PushPull,
          "T3 similar-face setup: PushPull +1 on the lower top face makes a populated 900 mm^3 body");

    Sketch extra = doc.sketch(2);
    extra.profiles = {Profile::rectangle({-1, 3}, {11, 4}),
                      Profile::rectangle({-1, 6}, {11, 7})};
    const std::uint64_t beforeEditRevision = doc.revision();
    const std::size_t beforeEditSteps = doc.historySteps();
    std::string error;
    const bool updated = doc.updateFeatureSketch(extra, error);
    check(!updated && contains(error, "Feature #3") && contains(error, "ambiguous") &&
          contains(error, "Face reference") && !contains(error, "PushPull Invalid modified solid"),
          "T3 similar-face insertion: rebuild fails at feature #3 with an explicit ambiguous face-reference diagnostic " + error);
    check(near(doc.get(body).solid.metrics().volume_mm3, 900, 1e-3) &&
          doc.revision() == beforeEditRevision && doc.historySteps() == beforeEditSteps &&
          !doc.feature(1).broken && !doc.feature(2).broken && !doc.feature(3).broken &&
          !doc.featureHistory().needsRebuild && doc.sketch(2).profiles.size() == 1,
          "T3 similar-face insertion: failed replacement leaves the body, sketch, revision, history and flags untouched");
}

void verifySupportFaceFixture() {
    const double oldVolume = 40.0 * 30.0 * 10.0 - 25.0 * kPi * 4.0;
    const double newVolume = 30.0 * 30.0 * 10.0 - 25.0 * kPi * 4.0;

    Document doc;
    SketchFeatureRequest base;
    base.sketch = rectSketch(0, L"底座", Plane::base(0), {0, 0}, {40, 30});
    base.sketch.support.datum = 0;
    base.operation = FeatureOp::NewBody;
    base.form = 0;
    base.extent = 10;
    base.name = L"底座拉伸";
    base.keepSketchVisible = true;
    const int body = doc.applySketchFeature(base);
    const FaceFingerprint top = topPlanarFace(doc, body);
    {
        Sketch pocket;
        pocket.name = L"顶面盲孔";
        pocket.plane = Plane{top.planeOrigin, top.normal, top.right};
        pocket.profiles = {Profile::circle({20, 15}, 5)};
        pocket.support.datum = -1;
        pocket.support.body = body;
        pocket.support.face = top.index;
        SketchFeatureRequest cut;
        cut.sketch = pocket;
        cut.operation = FeatureOp::CutDepth;
        cut.extent = -4;
        cut.name = L"顶面盲孔";
        cut.targetBodyId = body;
        doc.applySketchFeature(cut);
    }
    check(near(doc.get(body).solid.metrics().volume_mm3, oldVolume, 0.05) &&
          doc.sketch(2).support.faceBound() && doc.sketch(2).support.body == body &&
          near(doc.sketch(2).support.anchor.x, 20, 1e-3) &&
          near(doc.sketch(2).support.anchor.y, 15, 1e-3),
          "T3 support-face setup: 40x30x10 block with a face-supported blind pocket at the top centre");

    // Control: moving the support face along its normal relocates the sketch
    // and rebuilds the pocket without losing the reference.
    {
        Document taller = doc;
        Feature extent = taller.feature(1);
        extent.extent = 20;
        std::string error;
        check(taller.updateFeature(1, extent, error) && error.empty() &&
              near(taller.get(body).solid.metrics().volume_mm3,
                   40.0 * 30.0 * 20.0 - 25.0 * kPi * 4.0, 0.05) &&
              near(taller.sketch(2).plane.origin.z, 20) &&
              taller.sketch(2).support.faceBound(),
              "T3 support-face control: height edit slides the top face and keeps the pocket reference");
    }

    // Upstream shape edit changes the top face anchor; rebuild must fail at
    // the face-supported feature #2 and keep the old model.
    Sketch changed = doc.sketch(1);
    changed.profiles[0] = Profile::rectangle({0, 0}, {30, 30});
    doc.putSketch(changed);
    const std::uint64_t revAfterPut = doc.revision();
    const std::size_t stepsAfterPut = doc.historySteps();
    std::string error;
    const bool rebuilt = doc.rebuildFeatureHistory(error);
    check(!rebuilt && contains(error, "Feature #2") && contains(error, "support face"),
          "T3 support-face loss: changed top-face anchor fails at feature #2 with a support-face diagnostic");
    check(near(doc.get(body).solid.metrics().volume_mm3, oldVolume, 0.05) &&
          doc.revision() == revAfterPut && doc.historySteps() == stepsAfterPut &&
          !doc.feature(1).broken && doc.feature(2).broken &&
          doc.featureHistory().needsRebuild,
          "T3 support-face loss: last valid 40x30 body, revision and undo steps stay untouched");

    // Recovery: bind the pocket sketch to the new top face (as a face
    // reselection would) and reapply only that sketch replacement.
    Document preview;
    SketchFeatureRequest newBase = base;
    newBase.sketch = rectSketch(0, L"底座", Plane::base(0), {0, 0}, {30, 30});
    newBase.sketch.support.datum = 0;
    newBase.name = L"底座";
    newBase.keepSketchVisible = true;
    const int previewBody = preview.applySketchFeature(newBase);
    const FaceFingerprint newTop = topPlanarFace(preview, previewBody);
    Sketch rebound = doc.sketch(2);
    rebound.plane = Plane{newTop.planeOrigin, newTop.normal, newTop.right};
    rebound.support.datum = -1;
    rebound.support.body = previewBody;
    rebound.support.face = newTop.index;
    error.clear();
    check(preview.bindSketchSupport(rebound, error) && error.empty(),
          "T3 support-face recovery: rebinding the pocket sketch to the new top face succeeds");
    rebound.support.body = body;
    error.clear();
    const bool recovered = doc.updateFeatureSketch(rebound, error);
    check(recovered && error.empty() && !doc.feature(2).broken &&
          !doc.featureHistory().needsRebuild &&
          near(doc.get(body).solid.metrics().volume_mm3, newVolume, 0.05) &&
          doc.revision() == revAfterPut + 1 && doc.historySteps() == stepsAfterPut + 1 &&
          near(doc.sketch(2).support.anchor.x, 15, 1e-3) &&
          near(doc.sketch(2).support.anchor.y, 15, 1e-3),
          "T3 support-face recovery: reselected support rebuilds the 30x30 pocket in one undo step");
    doc.undo();
    check(near(doc.get(body).solid.metrics().volume_mm3, oldVolume, 0.05) &&
          doc.feature(2).broken && doc.featureHistory().needsRebuild,
          "T3 support-face recovery undo: restores the old body and pending broken state");
    doc.redo();
    check(near(doc.get(body).solid.metrics().volume_mm3, newVolume, 0.05) &&
          !doc.feature(2).broken && !doc.featureHistory().needsRebuild,
          "T3 support-face recovery redo: restores the rebuilt pocket");
}

void verifyResizedCap() {
    Document doc;
    SketchFeatureRequest base;
    base.sketch=rectSketch(0,L"soak-param-rect",Plane::base(0),{300,300},{320,314});
    base.name=L"Parametric plate";
    base.sketch.support.datum=0;
    base.operation=FeatureOp::NewBody;
    base.extent=4;
    const int body=doc.applySketchFeature(base);
    ToolParams push;
    push.kind=ToolKind::PushPull;
    push.elements={topPlanarFace(doc,body).index};
    push.vector={0,0,1};
    push.value=0.3;
    doc.applyToolFeature(body,push);
    auto edited=doc.sketch(1);
    edited.profiles[0].resizeElement(0,22);
    const auto steps=doc.historySteps();
    std::string error;
    const bool ok=doc.replaceSketch(edited,true,error);
    check(ok,"T3 resize extrusion with downstream cap push: "+error);
    auto wide=base;
    wide.sketch.profiles={Profile::rectangle({300,300},{322,314})};
    wide.extent=4.3;
    Document fresh;
    int freshBody=fresh.applySketchFeature(wide);
    check(doc.bodies().size()==1 && doc.get(body).solid.metrics().solid_count==1 &&
          near(fresh.get(freshBody).solid.metrics().volume_mm3,doc.get(body).solid.metrics().volume_mm3,1e-5) &&
          doc.feature(2).selection.size()==1 &&
          doc.feature(2).selection.front().origin.role==rad3d::refs::Role::End,
          "A: fresh 4.3 mm box agrees with pushed extrusion, binding is the end cap");
    check(near(doc.get(body).solid.metrics().volume_mm3,22*14*4.3,1e-5) &&
          doc.historySteps()==steps+1,"T3 cap follows the width change with one undo entry");
    doc.undo();
    check(near(doc.get(body).solid.metrics().volume_mm3,20*14*4.3) &&
          near(doc.sketch(1).profiles[0].dimension(0),20),"T3 undo restores the old sketch and pushed cap");
    doc.redo();
    check(near(doc.get(body).solid.center().x,311) &&
          near(topPlanarFace(doc,body).planeOrigin.z,4.3),"T3 redo restores the shifted centre and cap plane");

    TempDir temp;
    const auto source=temp.path/"cap.rad3d";
    files::save(doc,source);
    const auto bytes=readBytes(source);
    Document reopened=files::open(source);
    push.elements={topPlanarFace(reopened,body).index};
    push.value=-0.3;
    reopened.applyToolFeature(body,push);
    edited=reopened.sketch(1);
    edited.profiles[0].resizeElement(0,18);
    check(reopened.replaceSketch(edited,true,error) &&
          near(reopened.get(body).solid.metrics().volume_mm3,18*14*4) &&
          near(reopened.get(body).solid.center().x,309) && readBytes(source)==bytes,
          "T3 reloaded cap survives consecutive opposite pushes and a second dimension edit");
    Document reference;
    base.sketch.profiles=edited.profiles;
    reference.applySketchFeature(base);
    const auto expected=reference.get(body).solid.planarFaceFingerprints();
    const auto actual=reopened.get(body).solid.planarFaceFingerprints();
    check(actual.size()==6 && std::ranges::all_of(expected,[&](const auto& a) {
        return std::ranges::count_if(actual,[&](const auto& b) {
            return near(a.normal.x,b.normal.x) && near(a.normal.y,b.normal.y) && near(a.normal.z,b.normal.z) &&
                   near(a.anchor.x,b.anchor.x) && near(a.anchor.y,b.anchor.y) && near(a.anchor.z,b.anchor.z);
        })==1;
    }),"T3 every face agrees with a fresh full extrusion, independent of face numbering");
    const auto revision=reopened.revision();
    const auto history=reopened.historySteps();
    edited.profiles={Profile::rectangle({330,300},{348,314})};
    check(!reopened.replaceSketch(edited,true,error) && contains(error,"Feature #2") &&
          reopened.revision()==revision && reopened.historySteps()==history &&
          near(reopened.get(body).solid.center().x,309) && readBytes(source)==bytes,
          "T3 a translated contour cannot borrow the cap of a dimension edit");
}

void verifyLegacyReadbackFixture() {
    struct Fixture { int version; const char* relative; };
    const std::vector<Fixture> fixtures = {
        {1, "v1/cut.rad3d"}, {1, "v1/mesh.rad3d"},
        {2, "v2/sketches.rad3d"}, {2, "v2/sketch-cut.rad3d"},
        {3, "v3/sample-a.rad3d"}, {3, "v3/constrained.rad3d"},
        {4, "v4/sample-a.rad3d"}, {4, "v4/constrained.rad3d"},
        {5, "v5/sample-a.rad3d"}, {5, "v5/constrained.rad3d"},
        {6, "v6/sample-a.rad3d"}, {6, "v6/constrained.rad3d"},
    };
    TempDir temp;
    const files::Path root(RAD3D_FIXTURES);
    for (const Fixture& fixture : fixtures) {
        const files::Path path = root / fixture.relative;
        const std::string before = readBytes(path);
        check(before.size() > 100, std::string("T7 legacy fixture exists: ") + fixture.relative);
        bool rejected=false;
        try { files::open(path); } catch (const files::UnsupportedVersion&) { rejected=true; }
        auto info=files::inspect(path);
        check(rejected && info.unsupported && !info.valid && readBytes(path)==before,
              std::string("T7 reject without changing ")+fixture.relative);
    }

    // Recompute the ZIP CRC on malformed records to exercise semantic validation.
    const files::Path source = root / "v23/sample-a.rad3d";
    auto entries = archive::unpack(readBytes(source));
    std::string& manifest = entries.at("manifest.json");
    auto corrupt=[&](const char* label,const char* entry,auto mutate) {
        auto altered=entries;
        mutate(altered.at(entry));
        const auto file=temp.path/(std::string(label)+".rad3d");
        auto bytes=archive::pack(altered);
        writeBytes(file,bytes);
        bool invalid=false;
        try { files::open(file); } catch (const std::exception&) { invalid=true; }
        check(invalid && !files::inspect(file).valid && readBytes(file)==bytes,
              std::string("T7 preserve invalid ")+label);
    };
    for (auto name:{"manifest.json","sketches/1.json"})
        corrupt(name[0]=='m'?"manifest-nul":"sketch-nul",name,[](auto& bytes) {
            bytes+=char(0); bytes+="trailing";
        });
    auto alter=[&](const char* label,std::string before,std::string after) {
        corrupt(label,"manifest.json",[&](auto& bytes){
            auto pos=bytes.find(before);
            check(pos!=std::string::npos,std::string("fixture contains ")+before);
            bytes.replace(pos,before.size(),after);
        });
    };
    alter("reference-version",R"("referenceVersion":1)",R"("referenceVersion":2)");
    alter("local-shape",R"("shapes":[[)",R"("shapes":[[-1,)");
    alter("shape-owner",R"("entry":"bodies/1.brep")",R"("entry":"bodies/2.brep")");
    alter("duplicate-id",R"("revision":)",R"("revision":"1","revision":)");
    alter("bad-slot",R"("slot":0)",R"("slot":5)");
    alter("selection-source",R"("source":{"producer":1,)",R"("source":{"producer":2000,)");
    alter("element-identity",R"("element":"1",)",R"("element":"2",)");
    alter("selection-role",R"("role":4,)",R"("role":0,)");
    alter("selection-geometry",R"("geometry":7,)",R"("geometry":4,)");
    alter("selection-adjacency",R"("adjacent":["2",)",R"("adjacent":["99999999",)");
    corrupt("repeated-binding","manifest.json",[](auto& bytes) {
        const std::string marker=R"({"source":{"producer":)";
        auto first=bytes.find(marker),second=bytes.find(marker,first+1),third=bytes.find(marker,second+1);
        check(third!=std::string::npos,"multiple independent bindings in fixture");
        bytes.replace(second,third-second,bytes.substr(first,second-first));
    });
    corrupt("adjacency","manifest.json",[](auto& bytes) {
        auto start=bytes.find(R"("shapes":[[)");
        auto child=bytes.find("],[",start);
        check(child!=std::string::npos,"shape adjacency exists");
        bytes.insert(child+3,"999999,");
    });
    const std::string marker = "\"schemaVersion\":23";
    const std::size_t at = manifest.find(marker);
    check(at != std::string::npos, "T7 future-version fixture: current manifest has schemaVersion marker");
    manifest.replace(at, marker.size(), "\"schemaVersion\":24");
    const files::Path future = temp.path / "future-schema-24.rad3d";
    writeBytes(future, archive::pack(entries));
    const std::string futureBefore = readBytes(future);
    bool rejected = false;
    try {
        int version = 0;
        (void)files::open(future, &version);
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected && !files::inspect(future).valid && readBytes(future) == futureBefore,
          "T7 future schema 24 is rejected by open/inspect and its bytes stay unchanged");
}

void verifyBrokenDiagnosticFixture() {
    const files::Path path = files::Path(RAD3D_FIXTURES) / "arch-p1.1-broken.rad3d";
    const std::string before = readBytes(path);
    int version = 0;
    Document doc = files::open(path, &version);
    check(doc.featureHistory().list.size() == 2 &&
          doc.feature(2).broken && !doc.feature(1).broken &&
          contains(doc.feature(2).error, "Fillet parameter too large") &&
          !doc.featureHistory().needsRebuild &&
          near(doc.get(1).solid.metrics().volume_mm3, 4000 - 10 * (4 - kPi), 0.05),
          "P1.1 broken diagnostic fixture: valid fillet body plus failed feature #2 error");
    TempDir temp;
    projects::Library library(temp.path / "new-projects");
    for (bool copy : {false,true}) {
        std::string reason;
        try {
            if (copy) library.copy(path,L"Copy");
            else library.create(L"Created",doc);
        } catch (const std::runtime_error& e) { reason=e.what(); }
        check(contains(reason,"Broken feature #2") && !std::filesystem::exists(library.root()) &&
              readBytes(path)==before,"P1.1 refuse broken history before creating the library or sidecars");
    }
    Feature repaired = doc.feature(2);
    repaired.tool.value = 2;
    std::string error;
    check(doc.updateFeature(2, repaired, error) && error.empty() &&
          !doc.feature(2).broken && doc.feature(2).error.empty() &&
          near(doc.get(1).solid.metrics().volume_mm3, 4000 - 10 * (4 - kPi), 0.05) &&
          readBytes(path) == before,
          "P1.1 broken diagnostic fixture: fixing the fillet parameter rebuilds cleanly without touching fixture bytes");
}

void verifyRepairProtocol() {
    using namespace rad3d::refs;
    Document source=splitCornerDocument(filletFullCorner(2));
    std::string error;
    check(!source.rebuildFeatureHistory(error) && source.feature(3).broken,
          "repair: split corner fails before presenting options");
    const auto scope=source.scope();
    const auto history=source.historySteps();
    const auto before=source.get(1).solid.metrics().volume_mm3;
    auto unchanged=[&] {
        return source.scope()==scope && source.historySteps()==history &&
            source.feature(3).broken && near(source.get(1).solid.metrics().volume_mm3,before);
    };
    auto select=[](const Repair& repair,int index) {
        const auto& d=repair.diagnosis();
        auto option=std::ranges::find(d.options,index,&Option::index);
        if (option==d.options.end()) throw std::runtime_error("Missing explicit repair target");
        return Selection{d.feature,d.body,d.slot,index,option->binding.origin,option->token,0.5,
                         d.recovery==Recovery::Reselect};
    };
    {
        int body=0;
        auto block=blockWithExtrude(body);
        ToolParams push;
        push.kind=ToolKind::PushPull;
        push.vector={0,0,1};
        push.elements={topPlanarFace(block,body).index};
        push.value=2;
        block.applyToolFeature(body,push);
        auto invalid=block.feature(2);
        invalid.tool.value=0;
        std::string detail;
        check(!block.updateFeature(2,invalid,detail) && block.feature(2).broken,
              "repair: invalid push preserves prior solid");
        Repair plane(block);
        const auto steps=block.historySteps();
        const auto target=select(plane,topPlanarFace(plane.upstream(),body).index);
        const auto& preview=plane.preview(block,target);
        check(plane.diagnosis().target==Target::Plane &&
              near(topPlanarFace(preview,body).planeOrigin.z,10.5) &&
              near(topPlanarFace(block,body).planeOrigin.z,12) && block.historySteps()==steps,
              "repair: preview uses upstream plane while original stays unchanged");
        check(plane.confirm(block) && block.historySteps()==steps+1 &&
              near(topPlanarFace(block,body).planeOrigin.z,10.5) && !block.feature(2).broken,
              "repair: explicit plane rebind commits once");
    }
    Repair repair(source);
    const auto& d=repair.diagnosis();
    check(d.scope==scope && d.feature==3 && d.slot==0 && d.target==Target::Edge &&
          d.reason==Verdict::Missing && d.recovery==Recovery::Reselect &&
          !d.detail.empty() && !d.options.empty() && unchanged(),
          "repair: root feature, slot, target, cause and current candidates");
    const int edge=findVerticalCornerEdge(repair.upstream().get(1).solid,0,0,3);
    auto choice=select(repair,edge);
    auto rejects=[](auto fn) {
        try { fn(); } catch (const std::exception&) { return true; }
        return false;
    };
    Document other=source;
    check(rejects([&]{repair.preview(other,choice);}) && unchanged(),
          "repair: cross-session preview rejected");
    Repair foreign(other);
    check(rejects([&]{foreign.preview(other,choice);}),"repair: foreign option token rejected");
    auto implicit=choice;
    implicit.explicitRebind=false;
    check(rejects([&]{repair.preview(source,implicit);}) && unchanged(),
          "repair: missing source requires explicit rebind");
    auto missing=choice;
    missing.index=100000;
    check(rejects([&]{repair.preview(source,missing);}) && unchanged(),
          "repair: vanished candidate rejected");
    Repair canceled(source);
    check(rejects([&]{canceled.preview(source,choice);}),"repair: option from a different preview rejected");
    const auto& preview=canceled.preview(source,select(canceled,edge));
    check(rejects([&]{preview.requireDeliverableHistory();}) &&
          rejects([&]{preview.independentCopy();}) &&
          rejects([&]{canceled.upstream().requireDeliverableHistory();}),
          "repair: preview and prefix cannot be published");
    TempDir guarded;
    auto existing=guarded.path/"diagnostic.rad3d";
    auto fresh=guarded.path/"preview.rad3d";
    files::saveDiagnosticCopy(source,existing);
    const auto oldBytes=readBytes(existing);
    check(rejects([&]{files::save(preview,existing);}) && readBytes(existing)==oldBytes &&
          rejects([&]{files::save(preview,fresh);}) && !std::filesystem::exists(fresh) &&
          rejects([&]{files::save(canceled.upstream(),fresh);}) && !std::filesystem::exists(fresh),
          "repair: storage rejects preview before creating or replacing any file");
    const double after=preview.get(1).solid.metrics().volume_mm3;
    check(unchanged() && after<before,"repair: successful preview never publishes");
    canceled.cancel();
    check(!canceled.confirm(source) && unchanged(),"repair: cancellation releases preview");
    repair.preview(source,choice);
    auto bad=choice;
    bad.value=1000;
    check(rejects([&]{repair.preview(source,bad);}) && !repair.confirm(source) && unchanged(),
          "repair: second failed replay invalidates the first preview");
    Repair stale(source);
    stale.preview(source,select(stale,edge));
    check(!source.rebuildFeatureHistory(error) && !stale.confirm(source) && unchanged(),
          "repair: replaced same-revision diagnosis invalidates confirmation");
    Repair current(source);
    check(rejects([&]{current.preview(source,choice);}),"repair: prior diagnostic token cannot be reused");
    for (bool useFace:{false,true}) {
        auto dependent=source;
        auto recipe=dependent.featureHistory();
        auto next=recipe.list.back();
        next.id=recipe.nextFeatureId++;
        next.broken=false;
        next.error.clear();
        next.tool.value=0.25;
        if (useFace) {
            next.tool.kind=ToolKind::PushPull;
            next.tool.vector={0,0,1};
            next.tool.elements={1};
            next.edgeRefs.clear();
        } else {
            const auto fragment=dependent.captureEdgeReferences(1,{edge}).front();
            next.tool.elements={edge,edge};
            next.edgeRefs={fragment,fragment};
        }
        recipe.list.push_back(next);
        dependent.setFeatureHistory(recipe);
        const auto original=dependent.scope();
        Repair attempt(dependent);
        std::string reason;
        try { attempt.preview(dependent,select(attempt,edge)); }
        catch (const std::runtime_error& ex) { reason=ex.what(); }
        check(contains(reason,useFace?"Face evidence unavailable":"edge input") &&
              !attempt.confirm(dependent) && dependent.scope()==original && dependent.feature(3).broken,
              "repair: no unverified downstream "+std::string(useFace?"face":"edge")+" replay "+reason);
        const auto root=dependent.feature(3);
        auto update=root;
        update.tool.elements={edge};
        update.edgeRefs=dependent.captureEdgeReferences(1,{edge});
        update.tool.value=0.5;
        check(!dependent.updateFeature(3,update,error) && dependent.scope()==original &&
              contains(error,useFace?"Face evidence unavailable":"edge input"),
              "repair: direct parameter update enforces downstream evidence");
        for (int retry=0;retry<2;++retry) {
            check(dependent.feature(3).broken && dependent.feature(3).error==root.error &&
                  dependent.feature(3).tool.value==root.tool.value &&
                  dependent.feature(3).tool.elements==root.tool.elements && !dependent.feature(4).broken &&
                  !dependent.updateFeature(3,update,error) && dependent.scope()==original &&
                  contains(error,useFace?"Face evidence unavailable":"edge input"),
                  "repair: retries retain the original diagnostic and never certify stale inputs");
        }
    }
    current.preview(source,select(current,edge));
    check(!current.confirm(other) && unchanged(),"repair: cross-session confirm rejected");
    check(current.confirm(source) && !current.confirm(source) && source.historySteps()==history+1 &&
          source.revision()==scope.revision+1 && source.scope().session==scope.session &&
          near(source.get(1).solid.metrics().volume_mm3,after) && !source.feature(3).broken,
          "repair: confirmation adopts exactly one step and cannot repeat");
    source.undo();
    check(source.feature(3).broken && near(source.get(1).solid.metrics().volume_mm3,before) &&
          rejects([&]{source.requireDeliverableHistory();}),
          "repair: undo restores diagnostic context and delivery guard");
    source.redo();
    source.requireDeliverableHistory();
    TempDir tmp;
    auto path=tmp.path/"repaired.rad3d";
    files::save(source,path);
    auto opened=files::open(path);
    opened.requireDeliverableHistory();
    std::ostringstream step;
    Solid::exportStep(step,{opened.get(1).solid});
    check(!step.str().empty() && near(opened.get(1).solid.metrics().volume_mm3,after),
          "repair: redo, save, reopen and STEP export");
    auto twins=makePlateWithHole(20,6);
    SketchFeatureRequest second;
    second.sketch=twins.sketch(2);
    second.sketch.id=0;
    second.sketch.profiles.front()=Profile::circle({60,15},5);
    second.name=L"Another bore";
    second.operation=FeatureOp::ThroughCut;
    second.targetBodyId=1;
    twins.applySketchFeature(second);
    const auto& twinSolid=twins.get(1).solid;
    std::vector<int> rims;
    for (int i=1;i<=twinSolid.edgeCount();++i) {
        auto e=twinSolid.edgeFingerprint(i);
        if (!e.straight && near(e.midpoint.z,6) && near(e.length,10*kPi)) rims.push_back(i);
    }
    check(rims.size()==2,"repair: equal-diameter bore fixture");
    ToolParams chamfer;
    chamfer.kind=ToolKind::Chamfer;
    chamfer.elements={rims.front()};
    chamfer.value=0.5;
    twins.applyToolFeature(1,chamfer);
    ToolParams move;
    move.kind=ToolKind::Move;
    move.vector={0,0,1};
    twins.applyToolFeature(1,move);
    auto invalid=twins.feature(4);
    invalid.tool.value=1000;
    check(!twins.updateFeature(4,invalid,error),"repair: oversize chamfer fails");
    Repair fix(twins);
    check(fix.diagnosis().blocked==std::vector<int>{5} &&
          fix.diagnosis().recovery==Recovery::AdjustParameter,
          "repair: downstream movement blocked by failed modifier");
    auto correct=select(fix,rims.front());
    auto wrong=correct;
    wrong.index=rims.back();
    check(rejects([&]{fix.preview(twins,wrong);}) && !fix.confirm(twins),
          "repair: unchanged diameter cannot authorize another hole");
    auto otherBore=select(fix,rims.back());
    check(rejects([&]{fix.preview(twins,otherBore);}) && !fix.confirm(twins),
          "repair: parameter-only intent rejects a fully valid different bore");
    otherBore.explicitRebind=true;
    check(fix.preview(twins,otherBore).feature(4).tool.elements.front()==rims.back(),
          "repair: explicit rebind can preview the second bore");
    fix.preview(twins,correct);
    twins.undo();
    check(!fix.confirm(twins),"repair: undo invalidates pending repair");
}

void verifySemanticResolution() {
    using namespace rad3d::refs;
    auto model=makePlateWithHole(20,6);
    Snapshot original(model);
    auto pick=[&](Target kind,Role role,int owner,int expected) {
        const auto hits=original.hits(kind,owner,role);
        check(int(hits.size())==expected,"semantic: selectable target count "+std::to_string(int(kind))+
              " actual="+std::to_string(hits.size()));
        std::vector<Reference> out;
        for (const auto& hit:hits)
            out.push_back(original.capture(model,{kind,role,Quantity::Single,1},{&hit,1}));
        return out;
    };
    auto regions=pick(Target::Region,Role::Profile,1,1);
    auto planes=pick(Target::Plane,Role::End,1,1);
    auto cylinders=pick(Target::Surface,Role::Wall,1,1);
    auto edges=pick(Target::Edge,Role::Boundary,1,14);
    auto corners=pick(Target::Vertex,Role::Intersection,1,8);
    auto verify=[&](const Document& doc,double width,double radius) {
        Snapshot state(doc,true);
        for (auto* group:{&regions,&planes,&cylinders,&edges,&corners}) {
            std::set<int> indices;
            for (auto& ref:*group) {
                auto result=state.resolve(doc,ref);
                check(result.verdict==Verdict::Unique && result.indices.size()==1 &&
                      indices.insert(result.indices.front()).second,
                      "semantic: unique "+std::to_string(int(ref.target))+" "+result.reason);
            }
        }
        const auto& solid=doc.get(1).solid;
        const auto top=state.resolve(doc,planes[0]).indices.front();
        check(near(solid.facePlane(top).origin.z,6) && near(solid.metrics().size_mm[0],width),
              "semantic: exact top plane and width");
        int rims=0;
        for (const auto& ref:edges) {
            auto edge=solid.edgeFingerprint(state.resolve(doc,ref).indices.front());
            if (!edge.straight && near(edge.length,2*kPi*radius)) ++rims;
        }
        check(rims==2,"semantic: both full circular rims without seam edge");
    };
    verify(model,80,5);
    std::string error;
    auto outline=model.sketch(1);
    outline.profiles[0].resizeElement(0,100);
    check(model.replaceSketch(outline,true,error),"semantic: legal width update "+error);
    verify(model,100,5);
    auto hole=model.sketch(2);
    hole.profiles[0].radius=4;
    check(model.replaceSketch(hole,true,error),"semantic: legal radius update "+error);
    verify(model,100,4);
    model.undo();
    verify(model,100,5);
    model.redo();
    verify(model,100,4);
    TempDir temp;
    auto file=temp.path/"semantic.rad3d";
    files::save(model,file);
    const auto bytes=readBytes(file);
    const auto opened=files::open(file);
    verify(opened,100,4);
    check(readBytes(file)==bytes,"semantic: reopened resolution read only");
    for (auto* group:{&regions,&planes,&cylinders,&edges,&corners}) {
        auto missing=group->front();
        missing.members.front().origin.element+=1000000;
        check(Snapshot(model).resolve(model,missing).verdict==Verdict::Missing,
              "semantic: no fallback on missing source");
    }
    auto diagonal=model;
    ToolParams diagonalSplit;
    diagonalSplit.kind=ToolKind::Split;
    diagonalSplit.vector={1,-2,0};
    diagonal.applyToolFeature(1,diagonalSplit);
    Snapshot cornerCut(diagonal);
    check(std::ranges::count_if(corners,[&](const auto& ref){
        return cornerCut.resolve(diagonal,ref).verdict==Verdict::Ambiguous;
    })==4,"semantic: diagonal split duplicates four original corner vertices");
    auto twin=model;
    SketchFeatureRequest second;
    second.name=L"Second bore";
    second.sketch=hole;
    second.sketch.id=0;
    second.sketch.profiles[0]=Profile::circle({70,15},4);
    second.operation=FeatureOp::ThroughCut;
    second.targetBodyId=1;
    twin.applySketchFeature(second);
    Snapshot two(twin);
    auto walls=two.hits(Target::Surface,1,Role::Wall);
    check(walls.size()==2,"semantic: two equal cylinders available");
    const auto first=two.resolve(twin,cylinders[0]);
    check(first.verdict==Verdict::Unique &&
          first.sources[0].element==hole.profiles[0].elementId,
          "semantic: second equal bore cannot steal first wall");
    const auto& solid=twin.get(1).solid;
    const auto prior=Snapshot(model).resolve(model,cylinders.front());
    check(solid.matchCurvedFace(model.get(1).solid,prior.indices.at(0))==first.indices.at(0) &&
          holeSpecMismatch(solid,{{20,15,8},{70,15,8}}).empty(),
          "semantic: exact curved face and independent circular rims match the original bore");
    MeshTopology display;
    auto triangles=solid.meshTriangles(true,&display);
    bool low=false,high=false,aligned=true;
    for (size_t i=0;i<triangles.size();++i) if (display.faces.at(i)==first.indices.at(0)) {
        for (const auto& v:triangles[i]) {
            low|=near(v.z,0);
            high|=near(v.z,6);
            aligned&=near(std::hypot(v.x-20,v.y-15),4,1e-6);
        }
    }
    check(low && high && aligned,"semantic: resolved face index at both ends of the first hole axis");
    check(two.inspect(twin,cylinders[0]).affected==std::vector<int>{2,3},
          "semantic: inspect follows wall writer and next cut only");
    auto alternate=model;
    auto otherHole=alternate.sketch(2);
    otherHole.profiles[0]=Profile::circle({55,15},4);
    check(alternate.replaceSketch(otherHole,true,error) &&
          Snapshot(alternate).resolve(alternate,planes[0]).verdict==Verdict::Invalid,
          "semantic: same number of loops with substituted hole is not the original cap domain");
    auto clipped=model;
    second.sketch.profiles[0]=Profile::rectangle({90,-2},{105,8});
    clipped.applySketchFeature(second);
    const auto& uncut=model.get(1).solid;
    Snapshot fresh(model);
    bool shortened=false;
    for (const auto& edge:edges) {
        auto before=uncut.edgeFingerprint(fresh.resolve(model,edge).indices.front());
        if (!near(before.length,100) || !near(before.midpoint.y,0) || !near(before.midpoint.z,6)) continue;
        auto verdict=Snapshot(clipped).resolve(clipped,edge).verdict;
        shortened=verdict==Verdict::Invalid || verdict==Verdict::Missing;
    }
    check(shortened,"semantic: clipping a corner cannot silently shorten the selected horizontal edge");
    auto wrong=cylinders.front();
    wrong.members.front().evidence.direction*=-1;
    check(two.resolve(twin,wrong).verdict==Verdict::Invalid,"semantic: reversed cylinder sense");
    auto datum=planes.front();
    datum.members.front().evidence.frame.origin.x+=0.99e-7;
    check(Snapshot(model).resolve(model,datum).verdict==Verdict::Unique,
          "semantic: inside fixed linear datum tolerance");
    datum.members.front().evidence.frame.origin.x+=0.02e-7;
    check(Snapshot(model).resolve(model,datum).verdict==Verdict::Invalid,
          "semantic: outside fixed linear datum tolerance");
    auto arc=cylinders.front();
    arc.members[0].evidence.last-=1.01e-8;
    check(Snapshot(model).resolve(model,arc).verdict==Verdict::Invalid,
          "semantic: angular span beyond tolerance rejected");
    arc.members[0].evidence.last+=0.02e-8;
    check(Snapshot(model).resolve(model,arc).verdict==Verdict::Unique,
          "semantic: angular span within tolerance");
    for (bool innerLoop:{false,true}) {
        Document part;
        auto drawing=rectSketch(0,L"Two edges",Plane{}, {0,0},{50,40});
        if (!innerLoop) drawing.profiles.clear();
        Profile half;
        half.start={10,10};
        Segment arc;
        arc.end={20,10};
        arc.through=UV{15,15};
        Segment line;
        line.end=half.start;
        half.chain={arc,line};
        drawing.profiles.push_back(half);
        drawing=part.sketch(part.putSketch(drawing));
        Snapshot before(part);
        auto area=before.capture(part,{Target::Region,Role::Profile,Quantity::Single,1},
            before.hits(Target::Region,drawing.id,Role::Profile));
        auto formed=part;
        SketchFeatureRequest request;
        request.sketch=drawing;
        request.name=L"Directed cell";
        request.extent=4;
        request.regions={0};
        const int directed=formed.applySketchFeature(request);
        const double halfArea=12.5*kPi;
        check(near(formed.get(directed).solid.metrics().volume_mm3,4*(innerLoop?2000-halfArea:halfArea),1e-5),
              "A: translated semicircle preserves analytic signed area as outer loop or hole");
        auto scopeBefore=formed.scope();
        auto& reversed=drawing.profiles.back();
        std::swap(reversed.chain[0],reversed.chain[1]);
        std::swap(reversed.chain[0].end,reversed.chain[1].end);
        std::string directionError;
        check(!formed.updateFeatureSketch(drawing,directionError) && formed.scope()==scopeBefore &&
              contains(directionError,"ambiguous"),"A: reversing semicircle outer or inner loop blocks solid replay");
        part.putSketch(drawing);
        check(Snapshot(part).resolve(part,area).verdict==Verdict::Invalid,
              "semantic: reversing two-edge loop changes winding even after cyclic normalization");
    }
    Document sketchDoc;
    auto sketch=rectSketch(0,L"Loops",Plane{}, {0,0},{50,40});
    sketch.profiles.push_back(Profile::circle({10,15},3));
    auto id=sketchDoc.putSketch(sketch);
    Snapshot view(sketchDoc);
    auto area=view.capture(sketchDoc,{Target::Region,Role::Profile,Quantity::Single,1},
                           view.hits(Target::Region,id,Role::Profile));
    sketch=sketchDoc.sketch(id);
    auto& loop=sketch.profiles[0];
    loop.start=loop.chain[0].end;
    std::rotate(loop.chain.begin(),loop.chain.begin()+1,loop.chain.end());
    sketchDoc.putSketch(sketch);
    check(Snapshot(sketchDoc).resolve(sketchDoc,area).verdict==Verdict::Unique,
          "semantic: cyclic loop start change preserves oriented boundary");
    sketch.profiles[1].start.u=60;
    sketchDoc.putSketch(sketch);
    check(Snapshot(sketchDoc).resolve(sketchDoc,area).verdict==Verdict::Invalid,
          "semantic: hole removed from cell changes intent");
    sketch.profiles[1].start.u=50;
    sketchDoc.putSketch(sketch);
    check(Snapshot(sketchDoc).resolve(sketchDoc,area).verdict==Verdict::Ambiguous,
          "semantic: overlapping contours cannot choose a cell");
    sketch.profiles[0].construction=true;
    sketchDoc.putSketch(sketch);
    check(Snapshot(sketchDoc).resolve(sketchDoc,area).verdict==Verdict::Missing,
          "semantic: construction contour is no longer a region");
    auto changedHole=sketchDoc.sketch(id);
    changedHole.profiles[0].construction=false;
    changedHole.profiles[1]=Profile::rectangle({10,10},{20,20});
    sketchDoc.putSketch(changedHole);
    Snapshot withHole(sketchDoc);
    auto cell=withHole.capture(sketchDoc,{Target::Region,Role::Profile,Quantity::Single,1},
                               withHole.hits(Target::Region,id,Role::Profile));
    changedHole=sketchDoc.sketch(id);
    auto& inner=changedHole.profiles[1];
    auto segment=inner.chain.front();
    segment.elementId=0;
    segment.end={15,10};
    inner.chain.insert(inner.chain.begin(),segment);
    sketchDoc.putSketch(changedHole);
    check(Snapshot(sketchDoc).resolve(sketchDoc,cell).verdict==Verdict::Invalid,
          "semantic: inner loop edge split changes cell proof even with identical profile ID");
    ToolParams split;
    split.kind=ToolKind::Split;
    split.axis=0;
    split.value=-30;
    const int otherBody=model.applyToolFeature(1,split);
    Snapshot severed(model);
    for (auto* group:{&planes,&cylinders,&edges}) {
        check(std::ranges::any_of(*group,[&](const Reference& ref) {
            return severed.resolve(model,ref).verdict==Verdict::Ambiguous;
        }),"semantic: actual split produces multiple descendants "+std::to_string(int(group->front().target)));
    }
    auto singlePush=model;
    ToolParams push;
    push.kind=ToolKind::PushPull;
    push.vector={0,0,1};
    push.value=1;
    for (const auto& face:singlePush.get(otherBody).solid.planarFaceFingerprints())
        if (face.normal.z>0.99999) push.elements.push_back(face.index);
    singlePush.applyToolFeature(otherBody,push);
    auto shiftedSplit=singlePush.feature(model.featureHistory().list.back().id);
    shiftedSplit.tool.value+=1;
    const auto splitScope=singlePush.scope();
    Replay replay;
    std::string reason;
    check(!replay.update(singlePush,shiftedSplit,reason) &&
          replay.failed==singlePush.featureHistory().list.back().id && contains(reason,"ambiguous") &&
          splitScope==singlePush.scope() && !singlePush.featureHistory().list.back().broken,
          "C: split without proven branch cannot reuse last local face index");
    check(Snapshot(singlePush).resolve(singlePush,planes.front()).verdict==Verdict::Ambiguous,
          "semantic: moving one half cannot discard the other cap");
    ToolParams move;
    move.kind=ToolKind::Move;
    move.vector={0,1,0};
    model.applyToolFeature(otherBody,move);
    check(Snapshot(model).resolve(model,planes.front()).verdict==Verdict::Unsupported,
          "semantic: unavailable second branch cannot prove unique first branch");
}

} // namespace

int main() {
    try {
        verifyRepairProtocol();
        verifySemanticResolution();
        verifyHolePositionFixture();
        verifyProfileReorderFixture();
        verifySplitEdgeFixture();
        verifySimilarFaceInsertionFixture();
        verifySupportFaceFixture();
        verifyLegacyReadbackFixture();
        verifyBrokenDiagnosticFixture();
        verifyResizedCap();
        std::cout << "PASS topologyReadback t1=1 t2=1 t3ReorderGuard=1 t3ReorderResize=1 "
                     "t3RegionsGuard=1 t3RegionsResize=1 t3SweepGuard=1 t3SweepResize=1 "
                     "t3BoundaryControl=1 t3SplitGuard=1 "
                     "t3SplitSmallGuard=1 t3SplitRecovery=1 "
                     "t3SimilarFaceGuard=1 "
                     "t3SupportGuard=1 t3SupportRecovery=1 legacyFixtures=12 futureRejected=1"
                  << std::endl;
        std::cout << "topologyReadback assertions=" << passed << std::endl;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
