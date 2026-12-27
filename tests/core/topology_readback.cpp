#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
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

    Sketch reordered = doc.sketch(1);
    std::swap(reordered.profiles[0], reordered.profiles[1]);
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
          "T3 similar-face insertion: rebuild fails at feature #3 with an explicit ambiguous face-reference diagnostic");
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
        int version = 0;
        Document opened = files::open(path, &version);
        check(version == fixture.version && readBytes(path) == before,
              std::string("T7 legacy fixture opens read-only at schema ") +
                  std::to_string(fixture.version) + ": " + fixture.relative);
        const files::FileInfo info = files::inspect(path);
        check(info.valid && info.schemaVersion == fixture.version,
              std::string("T7 legacy fixture inspect agrees with open: ") + fixture.relative);
        const files::Path copy = temp.path /
            ("resaved-v" + std::to_string(fixture.version) + "-" +
             files::Path(fixture.relative).stem().string() + ".rad3d");
        files::save(opened, copy);
        check(readBytes(path) == before,
              std::string("T7 legacy fixture source bytes unchanged after resave: ") + fixture.relative);
        int resavedVersion = 0;
        Document reopened = files::open(copy, &resavedVersion);
        check(resavedVersion >= fixture.version &&
              reopened.bodies().size() == opened.bodies().size() &&
              reopened.sketches().size() == opened.sketches().size(),
              std::string("T7 migrated copy retains body/sketch counts: ") + fixture.relative);
        double originalVolume = 0, copyVolume = 0;
        int originalTriangles = 0, copyTriangles = 0;
        for (const auto& body : opened.bodies()) {
            if (body.solid.isMesh()) originalTriangles += body.solid.triangles();
            else originalVolume += body.solid.metrics().volume_mm3;
        }
        for (const auto& body : reopened.bodies()) {
            if (body.solid.isMesh()) copyTriangles += body.solid.triangles();
            else copyVolume += body.solid.metrics().volume_mm3;
        }
        check(near(originalVolume, copyVolume, 1e-4) &&
              originalTriangles == copyTriangles,
              std::string("T7 migrated copy keeps exact volume / mesh triangle count: ") + fixture.relative);
    }

    // Unknown future schema must be refused without modifying the archive.
    const files::Path source = root / "v6/sample-a.rad3d";
    auto entries = archive::unpack(readBytes(source));
    std::string& manifest = entries.at("manifest.json");
    const std::string marker = "\"schemaVersion\":6";
    const std::size_t at = manifest.find(marker);
    check(at != std::string::npos, "T7 future-version fixture: v6 manifest has schemaVersion marker");
    manifest.replace(at, marker.size(), "\"schemaVersion\":23");
    const files::Path future = temp.path / "future-schema-23.rad3d";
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
          "T7 future schema 23 is rejected by open/inspect and its bytes stay unchanged");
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
    Feature repaired = doc.feature(2);
    repaired.tool.value = 2;
    std::string error;
    check(doc.updateFeature(2, repaired, error) && error.empty() &&
          !doc.feature(2).broken && doc.feature(2).error.empty() &&
          near(doc.get(1).solid.metrics().volume_mm3, 4000 - 10 * (4 - kPi), 0.05) &&
          readBytes(path) == before,
          "P1.1 broken diagnostic fixture: fixing the fillet parameter rebuilds cleanly without touching fixture bytes");
}

} // namespace

int main() {
    try {
        verifyHolePositionFixture();
        verifyProfileReorderFixture();
        verifySplitEdgeFixture();
        verifySimilarFaceInsertionFixture();
        verifySupportFaceFixture();
        verifyLegacyReadbackFixture();
        verifyBrokenDiagnosticFixture();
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
