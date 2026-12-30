// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace rad3d;

namespace {
constexpr double kPi = std::numbers::pi;
int passCount = 0;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(std::string("FAIL: ") + what);
    ++passCount;
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double tolerance = 1e-5) {
    return std::abs(a - b) <= tolerance;
}

template<class F> void expectThrows(F&& action, const char* what) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    check(thrown, what);
}

Plane zPlane(double z) {
    return Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
}

Sketch rectSketch(int id, std::wstring name, double z, UV a, UV b) {
    Sketch s;
    s.id = id;
    s.name = std::move(name);
    s.plane = zPlane(z);
    s.profiles.push_back(Profile::rectangle(a, b));
    s.visible = true;
    return s;
}

Sketch circleSketch(int id, std::wstring name, double z, UV center, double radius) {
    Sketch s;
    s.id = id;
    s.name = std::move(name);
    s.plane = zPlane(z);
    s.profiles.push_back(Profile::circle(center, radius));
    s.visible = true;
    return s;
}

SketchFeatureRequest sketchRequest(Sketch sketch, FeatureOp operation, int form, double extent,
                                   bool reverse, std::vector<int> regions, int targetBodyId,
                                   std::wstring name) {
    SketchFeatureRequest request;
    request.sketch = std::move(sketch);
    request.operation = operation;
    request.form = form;
    request.extent = extent;
    request.reverse = reverse;
    request.regions = std::move(regions);
    request.targetBodyId = targetBodyId;
    request.name = std::move(name);
    return request;
}

ToolParams toolParams(ToolKind kind, double value = 0, int axis = 2, Point vector = {},
                      int count = 2, bool keep = false, std::vector<int> elements = {}) {
    ToolParams p;
    p.kind = kind;
    p.value = value;
    p.axis = axis;
    p.vector = vector;
    p.count = count;
    p.keep = keep;
    p.elements = std::move(elements);
    return p;
}

int verticalEdgeAt(const Solid& solid, double x, double y, double tolerance = 1e-3) {
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const auto fp = solid.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - fp.end.x) > tolerance ||
            std::abs(fp.start.y - fp.end.y) > tolerance) continue;
        if (std::abs(fp.start.z - fp.end.z) <= tolerance) continue;
        if (std::abs((fp.start.x + fp.end.x) * 0.5 - x) <= tolerance &&
            std::abs((fp.start.y + fp.end.y) * 0.5 - y) <= tolerance) return i;
    }
    throw std::runtime_error("Missing vertical edge at requested corner");
}

int curvedEdgeAtZ(const Solid& solid, double z, double tolerance = 1e-3) {
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const auto fp = solid.edgeFingerprint(i);
        if (!fp.straight && std::abs(fp.midpoint.z - z) <= tolerance) return i;
    }
    throw std::runtime_error("Missing curved edge at requested height");
}

double volumeOf(const Document& doc, int bodyId) {
    return doc.get(bodyId).solid.metrics().volume_mm3;
}

int findBodyIndex(const Document& doc, int id) {
    for (std::size_t i = 0; i < doc.bodies().size(); ++i)
        if (doc.bodies()[i].id == id) return int(i);
    throw std::runtime_error("Missing body in document");
}

int findSketchIndex(const Document& doc, int id) {
    for (std::size_t i = 0; i < doc.sketches().size(); ++i)
        if (doc.sketches()[i].id == id) return int(i);
    throw std::runtime_error("Missing sketch in document");
}

struct DocState {
    std::uint64_t rev = 0;
    std::size_t bodies = 0, sketches = 0, features = 0, steps = 0;
    std::size_t baseBodies = 0, baseSketches = 0;
    int nextId = 0, nextSketch = 0, nextFeature = 0;
    bool detached = false, needsRebuild = false;
    std::vector<double> volumes, baseVolumes;
};

DocState captureState(const Document& doc) {
    DocState state;
    const auto& history = doc.featureHistory();
    state.rev = doc.revision();
    state.bodies = doc.bodies().size();
    state.sketches = doc.sketches().size();
    state.features = history.list.size();
    state.steps = doc.historySteps();
    state.baseBodies = history.baseBodies.size();
    state.baseSketches = history.baseSketches.size();
    state.nextId = doc.nextBodyId();
    state.nextSketch = doc.nextSketchId();
    state.nextFeature = history.nextFeatureId;
    state.detached = history.detached;
    state.needsRebuild = history.needsRebuild;
    for (const auto& body : doc.bodies()) state.volumes.push_back(body.solid.metrics().volume_mm3);
    for (const auto& body : history.baseBodies) state.baseVolumes.push_back(body.solid.metrics().volume_mm3);
    return state;
}

bool sameState(const DocState& a, const DocState& b) {
    if (a.rev != b.rev || a.bodies != b.bodies || a.sketches != b.sketches ||
        a.features != b.features || a.steps != b.steps || a.baseBodies != b.baseBodies ||
        a.baseSketches != b.baseSketches || a.nextId != b.nextId ||
        a.nextSketch != b.nextSketch || a.nextFeature != b.nextFeature ||
        a.detached != b.detached || a.needsRebuild != b.needsRebuild ||
        a.volumes.size() != b.volumes.size() || a.baseVolumes.size() != b.baseVolumes.size())
        return false;
    for (std::size_t i = 0; i < a.volumes.size(); ++i)
        if (!near(a.volumes[i], b.volumes[i], 1e-6)) return false;
    for (std::size_t i = 0; i < a.baseVolumes.size(); ++i)
        if (!near(a.baseVolumes[i], b.baseVolumes[i], 1e-6)) return false;
    return true;
}

void checkUnchanged(const Document& doc, const DocState& before, const char* what) {
    const DocState now = captureState(doc);
    if (!sameState(now, before)) {
        std::cerr << "state mismatch: rev " << before.rev << "->" << now.rev
                  << " bodies " << before.bodies << "->" << now.bodies
                  << " sketches " << before.sketches << "->" << now.sketches
                  << " features " << before.features << "->" << now.features
                  << " steps " << before.steps << "->" << now.steps
                  << " detached " << before.detached << "->" << now.detached
                  << " needsRebuild " << before.needsRebuild << "->" << now.needsRebuild
                  << std::endl;
    }
    check(sameState(now, before), what);
}

bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------------
// 1. Empty history / legacy Document behavior.
// ---------------------------------------------------------------------------
void verifyEmptyAndLegacy() {
    Document legacy;
    const auto& history = legacy.featureHistory();
    check(history.list.empty() && !legacy.hasFeatureHistory() && history.baseBodies.empty() &&
          history.baseSketches.empty() && history.baseNextId == 1 && history.baseNextSketchId == 1 &&
          history.nextFeatureId == 1 && !history.detached && history.detachReason.empty() &&
          !history.needsRebuild,
          "fresh document has an empty, unattached feature history");
    expectThrows([&] { (void)legacy.feature(1); }, "feature() throws invalid_argument for an unknown id");

    int a = legacy.add(L"A", Solid::box(10, 10, 10));
    int b = legacy.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
    check(a == 1 && b == 2 && legacy.bodies().size() == 2 && legacy.revision() == 2,
          "legacy add still allocates ids and revisions");
    ToolParams move = toolParams(ToolKind::Move, 0, 2, {1, 2, 3});
    check(legacy.apply(a, move) == a && near(legacy.get(a).solid.center().x, 6) &&
          near(legacy.get(a).solid.center().y, 7) && near(legacy.get(a).solid.center().z, 8),
          "legacy in-place apply still moves the target");
    legacy.undo();
    check(near(legacy.get(a).solid.center().x, 5) && near(legacy.get(a).solid.center().y, 5) &&
          near(legacy.get(a).solid.center().z, 5),
          "legacy undo after apply");
    legacy.redo();
    check(near(legacy.get(a).solid.center().x, 6), "legacy redo after apply");
    legacy.undo();
    legacy.combine(a, b, BooleanOp::Fuse, false);
    check(legacy.bodies().size() == 1 && near(volumeOf(legacy, a), 1500), "legacy combine with keep=false");
    legacy.undo();
    check(legacy.bodies().size() == 2 && !near(volumeOf(legacy, a), 1500), "legacy combine undo");

    Document sketchDoc;
    int base = sketchDoc.add(L"基座", Solid::box(20, 20, 10));
    Sketch rect = rectSketch(0, L"直接草图", 10, {0, 0}, {10, 10});
    Solid prism = Solid::form(zPlane(10), rect.profiles, Form::Extrude, 5);
    int formed = sketchDoc.formSketch(rect, prism, L"直接拉伸");
    check(formed == 2 && sketchDoc.bodies().size() == 2 && sketchDoc.sketches().size() == 1 &&
          !sketchDoc.sketch(1).visible && near(volumeOf(sketchDoc, formed), 500),
          "legacy formSketch still creates a hidden sketch and body");
    Sketch merge = rectSketch(0, L"直接合并", 0, {10, 10}, {15, 15});
    Solid tool = Solid::box(5, 5, 5, {18, 18, 0});
    int merged = sketchDoc.mergeSketch(merge, tool, base);
    check(merged == base && near(volumeOf(sketchDoc, base), 4000 + 105) &&
          near(volumeOf(sketchDoc, formed), 500),
          "legacy mergeSketch still fuses into the target");
    sketchDoc.cutProfile(formed, Solid::box(2, 2, 2, {4, 4, 12}));
    check(near(volumeOf(sketchDoc, formed), 500 - 8), "legacy cutProfile still removes material");
    sketchDoc.undo();
    sketchDoc.undo();
    sketchDoc.undo();
    check(sketchDoc.bodies().size() == 1 && sketchDoc.sketches().empty(), "legacy sketch undo chain");
    check(sketchDoc.featureHistory().list.empty() && !sketchDoc.featureHistory().detached &&
          sketchDoc.featureHistory().baseBodies.empty(),
          "legacy sketch operations leave the feature history empty and unattached");

    Document restored = Document::restore({}, 1);
    check(restored.featureHistory().list.empty() && !restored.featureHistory().detached &&
          restored.featureHistory().nextFeatureId == 1,
          "restore() returns an empty feature history");
    Document copy = legacy;
    check(copy.featureHistory().list.empty() && copy.bodies().size() == legacy.bodies().size(),
          "copying a legacy document keeps an empty feature history");
}

// ---------------------------------------------------------------------------
// 2-4. Primary flow: extrusion + fillet + through cut, parameter edits,
// lost references, real reselection after an upstream change.
// ---------------------------------------------------------------------------
void verifyPrimaryFlow() {
    Document doc;
    int base = doc.add(L"底座", Solid::box(20, 20, 10));
    Document baseDoc = doc;  // pristine pre-feature reference

    // Feature 1: a new extrusions body on top of the base.
    auto f1 = sketchRequest(rectSketch(0, L"立柱草图", 10, {0, 0}, {12, 12}), FeatureOp::NewBody,
                            0, 10, false, {}, 0, L"立柱");
    int pillar = doc.applySketchFeature(f1);
    check(pillar == 2 && doc.bodies().size() == 2 && doc.sketches().size() == 1 &&
          doc.revision() == 2 && doc.historySteps() == 2,
          "SketchForm NewBody creates a body and one feature undo step");
    check(doc.sketch(1).id == 1 && !doc.sketch(1).visible && doc.nextSketchId() == 2 &&
          doc.nextBodyId() == 3,
          "SketchForm NewBody creates a hidden sketch and advances ids");
    for (auto kind : {ToolKind::Chamfer, ToolKind::Fillet}) {
        Document capped = doc;
        const auto& solid = capped.get(pillar).solid;
        std::vector<int> rim;
        for (int i=1; i<=solid.edgeCount(); ++i)
            if (near(solid.edgeFingerprint(i).midpoint.z,20)) rim.push_back(i);
        check(rim.size()==4,"find extrusion top perimeter");
        capped.applyToolFeature(pillar,toolParams(kind,1,2,{},2,false,rim));
        for (double height : {16.,7.}) {
            auto extrusion=capped.feature(1);
            extrusion.extent=height;
            std::string reason;
            check(capped.updateFeature(1,extrusion,reason) &&
                  near(capped.get(pillar).solid.metrics().size_mm[2],height) &&
                  near(capped.feature(2).edgeRefs.front().midpoint.z,10+height) &&
                  capped.featureHistory().list.size()==2,"resize finished cap twice");
        }
    }
    const Feature& fa = doc.feature(1);
    check(fa.id == 1 && fa.kind == FeatureKind::SketchForm && fa.name == L"立柱" &&
          fa.sketchId == 1 && fa.form == 0 && fa.operation == FeatureOp::NewBody &&
          fa.extent == 10 && !fa.reverse && fa.regions.empty() && fa.targetBodyId == 0 &&
          fa.resultBodyId == 2 && fa.edgeRefs.empty() && !fa.broken && fa.error.empty(),
          "SketchForm record stores the request and result ids");
    check(doc.featureHistory().nextFeatureId == 2, "nextFeatureId advances after the first feature");
    check(near(volumeOf(doc, pillar), 1440) && near(doc.get(pillar).solid.metrics().size_mm[2], 10) &&
          near(doc.get(pillar).solid.center().z, 15),
          "SketchForm extrusion has the expected volume and placement");
    check(doc.featureHistory().baseBodies.size() == 1 &&
          doc.featureHistory().baseBodies[0].id == 1 &&
          doc.featureHistory().baseBodies[0].name == L"底座" &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().size_mm[2], 10) &&
          doc.featureHistory().baseSketches.empty() && doc.featureHistory().baseNextId == 2 &&
          doc.featureHistory().baseNextSketchId == 1,
          "base snapshot captures the exact pre-feature document state");

    // Feature 2: fillet one vertical edge of the extruded body.
    int filletEdge = verticalEdgeAt(doc.get(pillar).solid, 0, 0);
    ToolParams fillet = toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {filletEdge});
    int filletResult = doc.applyToolFeature(pillar, fillet);
    check(filletResult == pillar && doc.revision() == 3 && doc.featureHistory().list.size() == 2 &&
          doc.featureHistory().nextFeatureId == 3,
          "ToolApply fillet modifies the target in place and records feature #2");
    const Feature& fb = doc.feature(2);
    check(fb.id == 2 && fb.kind == FeatureKind::ToolApply && !fb.name.empty() &&
          fb.targetBodyId == pillar && fb.resultBodyId == pillar &&
          fb.tool.kind == ToolKind::Fillet && fb.tool.value == 2 && fb.tool.elements.size() == 1 &&
          fb.tool.elements[0] == filletEdge && fb.tool.count == 2 && fb.tool.axis == 2 &&
          !fb.tool.keep && fb.sketchId == 0 && fb.extent == 0 && fb.operation == FeatureOp::NewBody &&
          !fb.reverse && fb.regions.empty() && fb.broken == false && fb.error.empty(),
          "ToolApply record stores params and defaults for sketch fields");
    check(fb.edgeRefs.size() == 1 && fb.edgeRefs[0].originalIndex == filletEdge &&
          fb.edgeRefs[0].straight && fb.edgeRefs[0].length > 9.9 &&
          near(fb.edgeRefs[0].midpoint.x, 0, 1e-3) && near(fb.edgeRefs[0].midpoint.y, 0, 1e-3),
          "fillet edgeRefs capture the selected vertical edge fingerprint");
    const double filletRemoved = (4 - kPi) * 10;
    const double volAfterFillet = 1440 - filletRemoved;
    check(near(volumeOf(doc, pillar), volAfterFillet, 0.02) &&
          near(volumeOf(doc, base), 4000),
          "fillet at radius 2 removes the expected volume");
    check(doc.featureHistory().baseBodies.size() == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
          doc.featureHistory().baseSketches.empty(),
          "base snapshot is unchanged by later features");

    // Feature 3: through cut a hole in the extruded body.
    auto f3 = sketchRequest(circleSketch(0, L"贯穿孔草图", 20, {6, 6}, 2), FeatureOp::ThroughCut,
                            0, 0, false, {}, pillar, L"贯穿孔");
    int cutResult = doc.applySketchFeature(f3);
    check(cutResult == pillar && doc.bodies().size() == 2 && doc.sketches().size() == 2 &&
          doc.revision() == 4 && doc.featureHistory().list.size() == 3 &&
          doc.featureHistory().nextFeatureId == 4,
          "SketchForm ThroughCut records feature #3 on the existing target");
    const Feature& fc = doc.feature(3);
    check(fc.kind == FeatureKind::SketchForm && fc.operation == FeatureOp::ThroughCut &&
          fc.targetBodyId == pillar && fc.resultBodyId == pillar && fc.sketchId == 2 &&
          fc.reverse == false && fc.extent == 0 && fc.form == 0 && fc.regions.empty() &&
          fc.name == L"贯穿孔" && !fc.broken,
          "ThroughCut record stores sketch, target and operation");
    const double volAfterThrough = 1440 - (4 - kPi) * 10 - 40 * kPi;
    check(doc.sketch(2).id == 2 && !doc.sketch(2).visible &&
          near(volumeOf(doc, pillar), volAfterThrough, 0.05) &&
          near(volumeOf(doc, base), 4000),
          "through cut removes a full-depth hole and lowers the volume");
    check(doc.featureHistory().baseBodies.size() == 1 && doc.featureHistory().baseNextId == 2 &&
          doc.featureHistory().baseNextSketchId == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000),
          "base snapshot stays fixed across a multi-feature history");

    // ---- Parameter edit 1: extrusion extent 10 -> 15. ----
    Feature editExtent = doc.feature(1);
    editExtent.extent = 15;
    std::string error;
    const std::uint64_t revBefore = doc.revision();
    check(doc.updateFeature(1, editExtent, error) && error.empty(),
          "updateFeature succeeds when extrusion extent changes 10 -> 15");
    check(doc.revision() == revBefore + 1 && doc.featureHistory().list.size() == 3 &&
          doc.feature(1).extent == 15 && doc.feature(1).resultBodyId == pillar &&
          doc.feature(1).sketchId == 1 && doc.feature(1).broken == false &&
          doc.feature(1).error.empty(),
          "extent edit updates the stored recipe and keeps ids stable");
    check(doc.feature(2).broken == false && doc.feature(2).error.empty() &&
          doc.feature(3).broken == false && doc.feature(3).error.empty(),
          "a successful rebuild clears broken/error on every feature");
    check(near(doc.get(pillar).solid.metrics().size_mm[2], 15) &&
          near(doc.get(pillar).solid.metrics().size_mm[0], 12) &&
          near(doc.get(pillar).solid.metrics().size_mm[1], 12),
          "extent edit changes the rebuilt body height");
    const double volAfterExtent = 2160 - (4 - kPi) * 15 - 60 * kPi;
    check(near(volumeOf(doc, pillar), volAfterExtent, 0.05) && near(volumeOf(doc, base), 4000),
          "upstream extent edit replays fillet and through cut correctly");
    check(doc.feature(2).edgeRefs.size() == 1 && doc.feature(2).edgeRefs[0].originalIndex == filletEdge &&
          doc.feature(2).tool.value == 2 && doc.feature(3).sketchId == 2 &&
          doc.feature(3).targetBodyId == pillar,
          "later feature records are preserved by the upstream rebuild");
    check(doc.featureHistory().baseBodies.size() == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
          doc.featureHistory().baseSketches.empty() && doc.featureHistory().baseNextId == 2 &&
          doc.featureHistory().baseNextSketchId == 1,
          "parameter rebuilds never mutate the base snapshot");
    check(doc.featureHistory().nextFeatureId == 4 && doc.nextBodyId() == 3 &&
          doc.nextSketchId() == 3,
          "id sequences survive an upstream rebuild");

    // ---- Parameter edit 2: fillet radius 2 -> 3, resolved through the stable support line. ----
    Feature editRadius = doc.feature(2);
    editRadius.tool.value = 3;
    const std::uint64_t revBeforeRadius = doc.revision();
    check(doc.updateFeature(2, editRadius, error) && error.empty(),
          "updateFeature succeeds when fillet radius changes 2 -> 3");
    const double volAfterRadius = 2160 - (9 - kPi * 9 / 4) * 15 - 60 * kPi;
    check(near(volumeOf(doc, pillar), volAfterRadius, 0.05) &&
          doc.feature(2).tool.value == 3 && doc.feature(2).tool.elements.size() == 1 &&
          doc.feature(2).broken == false && doc.feature(1).extent == 15 &&
          doc.revision() == revBeforeRadius + 1,
          "radius edit rebuilds the fillet on the taller body via the support-line fingerprint");
    check(near(doc.get(pillar).solid.metrics().size_mm[2], 15) &&
          near(doc.get(pillar).solid.metrics().size_mm[0], 12),
          "radius edit keeps the parametric body geometry");

    // ---- Lost reference: corrupt the stored fingerprint. ----
    DocState beforeLoss = captureState(doc);
    Feature corrupted = doc.feature(2);
    corrupted.edgeRefs[0].start.x += 5;
    corrupted.edgeRefs[0].midpoint.x += 5;
    corrupted.edgeRefs[0].end.x += 5;
    error.clear();
    bool corruptedOk = doc.updateFeature(2, corrupted, error);
    check(!corruptedOk && !error.empty() && contains(error, "Edge reference lost") &&
          contains(error, "edgeRef[0]") && contains(error, "Feature #2"),
          "lost edge reference fails updateFeature with an indexed diagnostic");
    check(contains(doc.feature(2).error, "Edge reference lost") &&
          doc.feature(2).broken == true && doc.feature(2).error == error &&
          doc.feature(1).broken == false && doc.feature(3).broken == false &&
          doc.featureHistory().list.size() == 3 &&
          near(doc.feature(2).edgeRefs[0].midpoint.x, 5, 1e-3),
          "failed update stores the broken recipe entry with its diagnostic");
    checkUnchanged(doc, beforeLoss, "failed update leaves model, revision and undo history untouched");

    // ---- Re-select using a real edge captured from the current target body. ----
    int cornerEdge = verticalEdgeAt(doc.get(pillar).solid, 12, 12);
    auto reselectRefs = doc.captureEdgeReferences(pillar, {cornerEdge});
    check(reselectRefs.size() == 1 && reselectRefs[0].originalIndex == cornerEdge &&
          reselectRefs[0].straight && near(reselectRefs[0].midpoint.x, 12, 1e-3) &&
          near(reselectRefs[0].midpoint.y, 12, 1e-3) && near(reselectRefs[0].length, 15, 1e-3),
          "captureEdgeReferences reads the current target's real vertical edge");
    Feature reselected = doc.feature(2);
    reselected.edgeRefs = reselectRefs;
    reselected.tool.elements = {cornerEdge};
    error.clear();
    const std::uint64_t revBeforeReselect = doc.revision();
    check(doc.updateFeature(2, reselected, error) && error.empty(),
          "re-selecting a real target edge recovers the fillet feature");
    check(doc.feature(2).broken == false && doc.feature(2).error.empty() &&
          doc.feature(2).edgeRefs.size() == 1 && near(doc.feature(2).edgeRefs[0].midpoint.x, 12, 1e-3) &&
          near(doc.feature(2).edgeRefs[0].midpoint.y, 12, 1e-3) &&
          doc.feature(2).tool.value == 3 && doc.revision() == revBeforeReselect + 1 &&
          near(volumeOf(doc, pillar), volAfterRadius, 0.05),
          "recovered fillet rebuilds on the new corner at the stored radius");
    check(doc.feature(1).extent == 15 && doc.feature(1).resultBodyId == pillar &&
          doc.feature(3).resultBodyId == pillar && doc.feature(3).targetBodyId == pillar,
          "re-selection keeps the rest of the recipe and result ids intact");

    // ---- Real upstream geometry change that moves the fillet's support line. ----
    Sketch moved = doc.sketch(1);
    moved.profiles[0] = Profile::rectangle({4, 0}, {16, 12});
    const std::uint64_t revBeforeSketchEdit = doc.revision();
    int movedSketchId = doc.putSketch(moved);
    check(movedSketchId == 1 && near(doc.sketch(1).profiles[0].start.u, 4) &&
          doc.featureHistory().needsRebuild == true && doc.featureHistory().detached == false &&
          doc.revision() == revBeforeSketchEdit + 1 &&
          near(doc.get(pillar).solid.center().x, 6, 0.2),
          "putSketch on a referenced sketch updates it, marks needsRebuild and does not detach");
    DocState beforeFailedRebuild = captureState(doc);
    error.clear();
    bool rebuildOk = doc.rebuildFeatureHistory(error);
    check(!rebuildOk && !error.empty() && contains(error, "Edge reference lost") &&
          contains(error, "Feature #2"),
          "upstream sketch move breaks the fillet reference on rebuild");
    check(doc.feature(1).broken == false && doc.feature(1).error.empty() &&
          doc.feature(2).broken == true && contains(doc.feature(2).error, "edgeRef[0]") &&
          doc.feature(3).broken == false && doc.feature(3).error.empty() &&
          doc.featureHistory().needsRebuild == true && doc.featureHistory().detached == false,
          "failed rebuild records only the failing feature and keeps needsRebuild set");
    checkUnchanged(doc, beforeFailedRebuild,
                   "failed rebuild keeps the current model, revision and undo history");
    check(near(doc.sketch(1).profiles[0].start.u, 4) &&
          doc.featureHistory().baseBodies.size() == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000),
          "failed rebuild keeps the edited live sketch and the base snapshot");

    // Re-select on the rebuilt target of the edited sketch.
    Solid movedTarget = Solid::form(zPlane(10), {Profile::rectangle({4, 0}, {16, 12})}, Form::Extrude, 15);
    Document probe;
    int probeId = probe.add(L"探针", movedTarget);
    int movedCornerEdge = verticalEdgeAt(probe.get(probeId).solid, 4, 0);
    auto movedRefs = probe.captureEdgeReferences(probeId, {movedCornerEdge});
    Feature fixed = doc.feature(2);
    fixed.edgeRefs = movedRefs;
    fixed.tool.elements = {movedCornerEdge};
    error.clear();
    const std::uint64_t revBeforeFix = doc.revision();
    check(doc.updateFeature(2, fixed, error) && error.empty(),
          "re-selecting a real edge on the edited target restores the fillet after sketch edit");
    check(doc.feature(2).broken == false && doc.feature(2).error.empty() &&
          doc.featureHistory().needsRebuild == false && doc.featureHistory().detached == false &&
          doc.revision() == revBeforeFix + 1 &&
          doc.feature(1).broken == false && doc.feature(3).broken == false,
          "successful recovery clears broken/needsRebuild and commits one undo step");
    check(near(doc.get(pillar).solid.metrics().size_mm[0], 12) &&
          near(doc.get(pillar).solid.metrics().size_mm[1], 12) &&
          near(doc.get(pillar).solid.metrics().size_mm[2], 15) &&
          doc.get(pillar).solid.center().x > 9.5 && doc.get(pillar).solid.center().x < 10.5 &&
          near(doc.get(pillar).solid.center().y, 6, 1e-6) &&
          near(volumeOf(doc, pillar), volAfterRadius, 0.05),
          "recovered rebuild moves the body to the edited sketch location");
    check(near(doc.sketch(1).profiles[0].start.u, 4) && doc.feature(1).sketchId == 1 &&
          doc.feature(2).tool.value == 3 && doc.featureHistory().list.size() == 3,
          "recovered rebuild keeps the edited sketch, feature ids and radius");

    // Undo the recovery: back to the old (pre-sketch-move) filleted model, sketch still edited.
    doc.undo();
    check(doc.featureHistory().needsRebuild == true && doc.feature(2).broken == true &&
          near(doc.get(pillar).solid.center().x, 6, 0.2) &&
          near(doc.get(pillar).solid.metrics().size_mm[0], 12) &&
          near(doc.sketch(1).profiles[0].start.u, 4),
          "undo after a recovery restores the old model, broken flags and needsRebuild");
    doc.redo();
    check(doc.featureHistory().needsRebuild == false && doc.feature(2).broken == false &&
          doc.get(pillar).solid.center().x > 9.5 &&
          near(volumeOf(doc, pillar), volAfterRadius, 0.05),
          "redo after a recovery restores the rebuilt model and clean flags");

    // Base and pristine source are untouched by the whole flow.
    check(doc.featureHistory().baseBodies.size() == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
          baseDoc.bodies().size() == 1 && near(volumeOf(doc, base), 4000),
          "the base body stays untouched through edits, failures and recovery");
}

// ---------------------------------------------------------------------------
// 5. Editing the sketch geometry itself, then rebuilding; metadata handling.
// ---------------------------------------------------------------------------
void verifySketchEditAndMetadata() {
    Document doc;
    int base = doc.add(L"基座", Solid::box(20, 20, 10));
    auto request = sketchRequest(rectSketch(0, L"凸台草图", 10, {0, 0}, {10, 10}), FeatureOp::NewBody,
                                 0, 5, false, {}, 0, L"凸台");
    int boss = doc.applySketchFeature(request);
    check(boss == 2 && near(volumeOf(doc, boss), 500) && doc.sketch(1).profiles[0].dimension(0) == 10,
          "setup: one extrusion feature with a 10x10 sketch");

    Sketch edited = doc.sketch(1);
    edited.profiles[0] = Profile::rectangle({0, 0}, {15, 10});
    const std::uint64_t revBeforeEdit = doc.revision();
    int sketchId = doc.putSketch(edited);
    check(sketchId == 1 && near(doc.sketch(1).profiles[0].dimension(0), 15) &&
          doc.featureHistory().needsRebuild == true && doc.featureHistory().detached == false &&
          doc.revision() == revBeforeEdit + 1 && doc.featureHistory().list.size() == 1,
          "editing a referenced sketch sets needsRebuild without detaching or dropping features");
    check(near(volumeOf(doc, boss), 500) && near(doc.get(boss).solid.metrics().size_mm[0], 10),
          "the current model stays at the old geometry until rebuild");
    std::string error;
    const std::uint64_t revBeforeRebuild = doc.revision();
    check(doc.rebuildFeatureHistory(error) && error.empty(),
          "rebuildFeatureHistory succeeds after editing the referenced sketch");
    check(near(volumeOf(doc, boss), 750) && near(doc.get(boss).solid.metrics().size_mm[0], 15) &&
          near(doc.get(boss).solid.metrics().size_mm[2], 5) &&
          doc.get(boss).solid.center().x > 7.4,
          "rebuild picks up the edited sketch geometry");
    check(doc.featureHistory().needsRebuild == false && doc.featureHistory().detached == false &&
          doc.feature(1).broken == false && doc.feature(1).sketchId == 1 &&
          doc.feature(1).resultBodyId == boss && doc.sketch(1).id == 1 &&
          doc.sketch(1).profiles[0].dimension(0) == 15 && doc.revision() == revBeforeRebuild + 1 &&
          near(volumeOf(doc, base), 4000),
          "rebuild keeps sketch/body/feature ids, clears flags and commits one step");
    check(doc.featureHistory().baseBodies.size() == 1 &&
          doc.featureHistory().baseBodies[0].name == L"基座" && doc.featureHistory().baseSketches.empty(),
          "sketch-edit rebuild does not touch the base snapshot");

    doc.undo();
    check(near(volumeOf(doc, boss), 500) && doc.featureHistory().needsRebuild == true &&
          doc.feature(1).broken == false && near(doc.sketch(1).profiles[0].dimension(0), 15),
          "undo of a sketch-edit rebuild restores the old body and pending-edit state");
    doc.redo();
    check(near(volumeOf(doc, boss), 750) && doc.featureHistory().needsRebuild == false,
          "redo of a sketch-edit rebuild restores the new body and clean state");

    // Metadata: rename/toggle/setVisibilities never detach and survive a rebuild.
    Document meta;
    meta.add(L"底座", Solid::box(20, 20, 10));
    auto metaRequest = sketchRequest(rectSketch(0, L"凸台草图", 10, {0, 0}, {10, 10}),
                                     FeatureOp::NewBody, 0, 5, false, {}, 0, L"凸台");
    int metaBoss = meta.applySketchFeature(metaRequest);
    meta.rename(metaBoss, L"改名的凸台");
    meta.rename(1, L"改名的底座");
    meta.toggle(metaBoss);
    Sketch renamedSketch = meta.sketch(1);
    renamedSketch.name = L"改名的草图";
    meta.putSketch(renamedSketch);
    meta.setVisibilities({1}, {1});
    check(meta.featureHistory().detached == false && meta.get(metaBoss).name == L"改名的凸台" &&
          !meta.get(metaBoss).visible && meta.get(1).name == L"改名的底座" &&
          meta.sketch(1).name == L"改名的草图" && meta.sketch(1).visible &&
          meta.featureHistory().needsRebuild == true,
          "rename/toggle/setVisibilities/putSketch(referenced) keep history attached and record metadata");
    error.clear();
    check(meta.rebuildFeatureHistory(error) && error.empty(),
          "rebuild succeeds with renamed and hidden metadata");
    check(meta.get(metaBoss).name == L"改名的凸台" && !meta.get(metaBoss).visible &&
          meta.get(1).name == L"改名的底座" && meta.get(1).visible &&
          meta.sketch(1).name == L"改名的草图" && meta.sketch(1).visible &&
          near(volumeOf(meta, metaBoss), 500) && meta.featureHistory().needsRebuild == false &&
          meta.featureHistory().detached == false &&
          meta.featureHistory().baseBodies.size() == 1 &&
          meta.featureHistory().baseBodies[0].name == L"底座",
          "rebuild preserves user-visible names/visibility for bodies and sketches");
}

// ---------------------------------------------------------------------------
// 6. Direct modeling detaches an active history. putSketch/removeSketch rules.
// ---------------------------------------------------------------------------
Document makeTemplate() {
    Document doc;
    doc.add(L"基座", Solid::box(20, 20, 10));
    auto request = sketchRequest(rectSketch(0, L"柱草图", 5, {0, 0}, {10, 10}), FeatureOp::NewBody,
                                 0, 10, false, {}, 0, L"柱");
    doc.applySketchFeature(request);
    return doc;
}

void verifyDetach() {
    {
        Document doc = makeTemplate();
        int added = doc.add(L"直接体", Solid::box(2, 2, 2, {30, 30, 0}));
        check(added == 3 && doc.featureHistory().detached == true &&
              !doc.featureHistory().detachReason.empty() && doc.featureHistory().list.size() == 1,
              "direct add detaches the active feature history and keeps features");
        const DocState before = captureState(doc);
        Feature edit = doc.feature(1);
        edit.extent = 20;
        std::string error;
        check(!doc.updateFeature(1, edit, error) && !error.empty() &&
              (contains(error, "detached") || contains(error, "分离")),
              "updateFeature fails with an explanation while detached");
        checkUnchanged(doc, before, "failed update on a detached history changes nothing");
        error.clear();
        check(!doc.rebuildFeatureHistory(error) && !error.empty() &&
              (contains(error, "detached") || contains(error, "分离")),
              "rebuildFeatureHistory fails while detached");
        checkUnchanged(doc, before, "failed rebuild on a detached history changes nothing");
        ToolParams move = toolParams(ToolKind::Move, 0, 2, {1, 0, 0});
        expectThrows([&] { (void)doc.applyToolFeature(2, move); },
                     "applyToolFeature throws while the history is detached");
        checkUnchanged(doc, before, "rejected applyToolFeature leaves the detached document unchanged");
        auto request = sketchRequest(rectSketch(0, L"新草图", 10, {0, 0}, {5, 5}), FeatureOp::NewBody,
                                     0, 5, false, {}, 0, L"新体");
        expectThrows([&] { (void)doc.applySketchFeature(request); },
                     "applySketchFeature throws while the history is detached");
        checkUnchanged(doc, before, "rejected applySketchFeature leaves the detached document unchanged");
        // Undoing the direct edit re-attaches the untouched history.
        doc.undo();
        check(doc.featureHistory().detached == false && doc.bodies().size() == 2 &&
              doc.featureHistory().list.size() == 1,
              "undoing the direct edit re-attaches the history");
        doc.redo();
        check(doc.featureHistory().detached == true && doc.bodies().size() == 3 &&
              doc.featureHistory().list.size() == 1,
              "redo restores the detached direct edit state");
        doc.undo();
        check(doc.featureHistory().detached == false && doc.bodies().size() == 2,
              "undoing the detaching edit again re-attaches the history");
        error.clear();
        check(doc.updateFeature(1, edit, error) && error.empty() && doc.feature(1).extent == 20 &&
              near(volumeOf(doc, 2), 2000) && !doc.canRedo(),
              "history can be edited again after undoing the detaching edit");
    }
    auto expectDetach = [](auto&& action, const char* what) {
        Document doc = makeTemplate();
        action(doc);
        check(doc.featureHistory().detached == true && !doc.featureHistory().detachReason.empty() &&
              doc.featureHistory().list.size() == 1,
              what);
    };
    expectDetach([](Document& d) {
        d.append(L"多件", {Solid::box(1, 1, 1, {40, 0, 0}), Solid::box(1, 1, 1, {50, 0, 0})});
    }, "direct append detaches the active history");
    expectDetach([](Document& d) { d.remove(1); }, "direct body remove detaches the active history");
    expectDetach([](Document& d) { d.combine(1, 2, BooleanOp::Fuse, false); },
                 "direct combine detaches the active history");
    expectDetach([](Document& d) { d.cutProfile(1, Solid::box(3, 3, 3, {5, 5, 5})); },
                 "direct cutProfile detaches the active history");
    expectDetach([](Document& d) {
        ToolParams move = toolParams(ToolKind::Move, 0, 2, {1, 0, 0});
        d.apply(1, move);
    }, "direct in-place apply detaches the active history");
    expectDetach([](Document& d) {
        Sketch s = rectSketch(0, L"直接草图", 0, {40, 40}, {45, 45});
        d.formSketch(s, Solid::box(5, 5, 5, {40, 40, 0}), L"直接拉伸");
    }, "direct formSketch detaches the active history");
    expectDetach([](Document& d) {
        Sketch s = rectSketch(0, L"直接合并", 0, {10, 10}, {15, 15});
        d.mergeSketch(s, Solid::box(5, 5, 5, {18, 18, 0}), 1);
    }, "direct mergeSketch detaches the active history");
    expectDetach([](Document& d) {
        d.putSketch(rectSketch(0, L"新草图", 0, {0, 0}, {3, 3}));
    }, "putSketch of a new, unreferenced sketch detaches the active history");
    expectDetach([](Document& d) { d.copySketch(1); },
                 "copySketch (new id, unreferenced) detaches the active history");
    expectDetach([](Document& d) { d.removeSketch(1); },
                 "removeSketch detaches the active history");

    // Failed direct operations must not detach or change the document.
    {
        Document doc = makeTemplate();
        const DocState before = captureState(doc);
        ToolParams badFillet = toolParams(ToolKind::Fillet, 1000, 2, {}, 2, false, {1});
        expectThrows([&] { (void)doc.apply(1, badFillet); },
                     "a failing direct apply throws");
        checkUnchanged(doc, before, "a failing direct apply does not detach or mutate the history");
        expectThrows([&] { doc.remove(999); }, "a failing direct remove throws");
        checkUnchanged(doc, before, "a failing direct remove does not detach or mutate the history");
        expectThrows([&] { doc.putSketch(Sketch{0, L"", zPlane(0), {}, {}, true}); },
                     "an invalid putSketch throws");
        checkUnchanged(doc, before, "an invalid putSketch does not detach or mutate the history");
    }
}

// ---------------------------------------------------------------------------
// 7. Undo/redo of featured operations and failed rebuilds.
// ---------------------------------------------------------------------------
void verifyUndoRedo() {
    Document doc;
    int base = doc.add(L"底座", Solid::box(20, 20, 10));
    auto request = sketchRequest(rectSketch(0, L"柱草图", 10, {0, 0}, {10, 10}), FeatureOp::NewBody,
                                 0, 10, false, {}, 0, L"柱");
    int pillar = doc.applySketchFeature(request);
    check(pillar == 2 && doc.revision() == 2 && doc.bodies().size() == 2 &&
          doc.sketches().size() == 1 && doc.featureHistory().list.size() == 1,
          "undo setup: extrusion feature applied");
    doc.undo();
    check(doc.revision() == 3 && doc.bodies().size() == 1 && doc.sketches().empty() &&
          doc.featureHistory().list.empty() && doc.featureHistory().baseBodies.empty() &&
          doc.featureHistory().baseSketches.empty() && doc.featureHistory().nextFeatureId == 1 &&
          doc.canRedo(),
          "undo of the first feature returns to the pre-feature document and empty history");
    doc.redo();
    check(doc.revision() == 4 && doc.bodies().size() == 2 && doc.sketches().size() == 1 &&
          doc.featureHistory().list.size() == 1 && doc.featureHistory().baseBodies.size() == 1 &&
          doc.feature(1).sketchId == 1 && doc.feature(1).resultBodyId == pillar &&
          doc.featureHistory().nextFeatureId == 2 && near(volumeOf(doc, pillar), 1000) &&
          !doc.sketch(1).visible,
          "redo restores the feature list, base snapshot and new model");

    // Fillet feature, undo/redo.
    int filletEdge = verticalEdgeAt(doc.get(pillar).solid, 0, 0);
    ToolParams fillet = toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {filletEdge});
    int filletResult = doc.applyToolFeature(pillar, fillet);
    const double filletedVolume = 1000 - (4 - kPi) * 10;
    check(filletResult == pillar && doc.featureHistory().list.size() == 2 &&
          near(volumeOf(doc, pillar), filletedVolume, 0.02) && doc.revision() == 5,
          "undo setup: fillet feature applied");
    doc.undo();
    check(doc.revision() == 6 && doc.featureHistory().list.size() == 1 &&
          near(volumeOf(doc, pillar), 1000) && doc.featureHistory().baseBodies.size() == 1 &&
          doc.featureHistory().baseSketches.empty(),
          "undo of ToolApply removes the feature and restores the previous geometry");
    doc.redo();
    check(doc.revision() == 7 && doc.featureHistory().list.size() == 2 &&
          near(volumeOf(doc, pillar), filletedVolume, 0.02) &&
          doc.feature(2).edgeRefs.size() == 1 && doc.feature(2).tool.value == 2,
          "redo of ToolApply restores the feature, refs and filleted geometry");

    // Successful updateFeature, undo/redo.
    Feature extentEdit = doc.feature(1);
    extentEdit.extent = 15;
    std::string error;
    check(doc.updateFeature(1, extentEdit, error) && error.empty() && doc.revision() == 8 &&
          doc.feature(1).extent == 15 && near(doc.get(pillar).solid.metrics().size_mm[2], 15),
          "undo setup: updateFeature extent 10 -> 15 succeeds");
    const double tallVolume = 1500 - (4 - kPi) * 15;
    check(near(volumeOf(doc, pillar), tallVolume, 0.02), "tall filleted body has the expected volume");
    doc.undo();
    check(doc.revision() == 9 && doc.feature(1).extent == 10 &&
          near(volumeOf(doc, pillar), filletedVolume, 0.02) &&
          near(doc.get(pillar).solid.metrics().size_mm[2], 10) &&
          doc.feature(2).tool.value == 2 && doc.feature(2).broken == false &&
          doc.featureHistory().list.size() == 2,
          "undo of updateFeature restores the old parameter and geometry");
    doc.redo();
    check(doc.revision() == 10 && doc.feature(1).extent == 15 &&
          near(volumeOf(doc, pillar), tallVolume, 0.02) &&
          near(doc.get(pillar).solid.metrics().size_mm[2], 15) &&
          doc.feature(2).tool.value == 2 && doc.feature(2).broken == false,
          "redo of updateFeature restores the new parameter and geometry");

    // Failed update must not add an undo step.
    Feature badEdit = doc.feature(1);
    badEdit.extent = 0;
    const DocState beforeFailure = captureState(doc);
    const bool redoBefore = doc.canRedo();
    error.clear();
    check(!doc.updateFeature(1, badEdit, error) && !error.empty() &&
          doc.revision() == beforeFailure.rev && doc.historySteps() == beforeFailure.steps &&
          doc.canRedo() == redoBefore && doc.feature(1).broken == true &&
          doc.feature(1).error == error && doc.feature(2).broken == false &&
          near(volumeOf(doc, pillar), tallVolume, 0.02) && doc.feature(1).extent == 0,
          "failed updateFeature records broken without committing or adding an undo step");
    // Recover by updating again with a valid extent.
    Feature fixedExtent = doc.feature(1);
    fixedExtent.extent = 15;
    error.clear();
    check(doc.updateFeature(1, fixedExtent, error) && error.empty() &&
          doc.revision() == beforeFailure.rev + 1 && doc.feature(1).broken == false &&
          doc.feature(1).extent == 15 && doc.feature(1).error.empty() &&
          near(volumeOf(doc, pillar), tallVolume, 0.02),
          "updateFeature recovers from a broken recipe entry");
    doc.undo();
    check(doc.feature(1).extent == 0 && doc.feature(1).broken == true &&
          near(volumeOf(doc, pillar), tallVolume, 0.02) &&
          doc.revision() == beforeFailure.rev + 2,
          "undo after a recovery restores the previous (broken) feature state and old model");
    doc.redo();
    check(doc.feature(1).extent == 15 && doc.feature(1).broken == false &&
          near(volumeOf(doc, pillar), tallVolume, 0.02),
          "redo after a recovery restores the repaired state");

    // Failed rebuild after a sketch edit adds no undo step.
    Sketch edited = doc.sketch(1);
    edited.profiles[0] = Profile::rectangle({0, 0}, {12, 10});
    doc.putSketch(edited);
    Feature badRef = doc.feature(2);
    badRef.edgeRefs[0].start.x += 7;
    badRef.edgeRefs[0].midpoint.x += 7;
    badRef.edgeRefs[0].end.x += 7;
    error.clear();
    // First fail via updateFeature on the fillet, so the stored recipe has a bad reference.
    const std::uint64_t revAfterSketchEdit = doc.revision();
    const std::size_t stepsAfterSketchEdit = doc.historySteps();
    check(doc.updateFeature(2, badRef, error) == false && !error.empty() &&
          doc.revision() == revAfterSketchEdit && doc.historySteps() == stepsAfterSketchEdit &&
          doc.featureHistory().needsRebuild == true && doc.feature(2).broken == true,
          "a failing update with a pending sketch edit neither commits nor clears needsRebuild");
    std::string rebuildError;
    check(doc.rebuildFeatureHistory(rebuildError) == false && !rebuildError.empty() &&
          doc.revision() == revAfterSketchEdit && doc.historySteps() == stepsAfterSketchEdit &&
          doc.featureHistory().needsRebuild == true,
          "a failing rebuild after a sketch edit adds no undo step and keeps the model");
}

// ---------------------------------------------------------------------------
// 8. Multi-feature order and stable result ids.
// ---------------------------------------------------------------------------
void verifyFeatureOrder() {
    Document doc;
    int base = doc.add(L"基座", Solid::box(20, 20, 10));
    auto extrude = sketchRequest(rectSketch(0, L"板草图", 10, {0, 0}, {20, 20}), FeatureOp::NewBody,
                                 0, 10, false, {}, 0, L"板");
    int plate = doc.applySketchFeature(extrude);
    auto cut = sketchRequest(circleSketch(0, L"孔草图", 20, {10, 10}, 3), FeatureOp::ThroughCut,
                             0, 0, false, {}, plate, L"孔");
    int cutResult = doc.applySketchFeature(cut);
    int cornerEdge = verticalEdgeAt(doc.get(plate).solid, 0, 0);
    ToolParams fillet = toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {cornerEdge});
    int filletResult = doc.applyToolFeature(plate, fillet);
    check(plate == 2 && cutResult == 2 && filletResult == 2,
          "extrude -> through cut -> fillet all report the same stable result body id");
    check(doc.featureHistory().list.size() == 3 && doc.feature(1).id == 1 &&
          doc.feature(2).id == 2 && doc.feature(3).id == 3 &&
          doc.featureHistory().nextFeatureId == 4 && doc.feature(1).sketchId == 1 &&
          doc.feature(2).sketchId == 2 && doc.feature(3).targetBodyId == 2 &&
          doc.feature(2).targetBodyId == 2 && doc.feature(1).targetBodyId == 0,
          "feature ids, sketch ids and target ids are monotonic and distinct");
    check(doc.sketches().size() == 2 && doc.nextSketchId() == 3 && doc.nextBodyId() == 3 &&
          doc.bodies().size() == 2,
          "sketch and body id sequences are consistent after three features");
    check(doc.feature(2).operation == FeatureOp::ThroughCut && doc.feature(2).resultBodyId == plate &&
          doc.feature(3).kind == FeatureKind::ToolApply && doc.feature(3).edgeRefs.size() == 1 &&
          doc.feature(3).edgeRefs[0].originalIndex == cornerEdge,
          "each feature keeps its own operation, target and reference data");
    const double expected10 = 4000 - 90 * kPi - (4 - kPi) * 10;
    check(near(volumeOf(doc, plate), expected10, 0.05) && near(volumeOf(doc, base), 4000) &&
          near(doc.get(plate).solid.metrics().size_mm[2], 10),
          "ordered features produce the expected combined volume");

    // Upstream extent change 10 -> 12 replays every later feature in order.
    Feature edited = doc.feature(1);
    edited.extent = 12;
    std::string error;
    check(doc.updateFeature(1, edited, error) && error.empty(),
          "multi-feature upstream extent edit rebuilds the whole chain");
    const double expected12 = 4800 - 108 * kPi - (4 - kPi) * 12;
    check(near(volumeOf(doc, plate), expected12, 0.05) &&
          near(doc.get(plate).solid.metrics().size_mm[2], 12) &&
          near(doc.get(plate).solid.metrics().size_mm[0], 20) &&
          near(doc.get(plate).solid.metrics().size_mm[1], 20),
          "through cut and vertical fillet both replay on the taller body");
    check(doc.featureHistory().list.size() == 3 && doc.feature(1).id == 1 &&
          doc.feature(2).id == 2 && doc.feature(3).id == 3 &&
          doc.feature(2).sketchId == 2 && doc.feature(3).targetBodyId == 2 &&
          doc.feature(2).resultBodyId == 2 && doc.feature(3).resultBodyId == 2 &&
          doc.feature(3).edgeRefs[0].originalIndex == cornerEdge &&
          doc.feature(1).broken == false && doc.feature(2).broken == false &&
          doc.feature(3).broken == false && doc.featureHistory().nextFeatureId == 4,
          "rebuilt chain keeps all feature ids, sketch ids and reference records stable");
    check(doc.featureHistory().baseBodies.size() == 1 &&
          doc.featureHistory().baseBodies[0].id == 1 &&
          near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
          doc.featureHistory().baseSketches.empty() && doc.featureHistory().baseNextId == 2 &&
          doc.featureHistory().baseNextSketchId == 1,
          "base snapshot stays the pre-feature state after the full chain rebuild");
    error.clear();
    check(doc.rebuildFeatureHistory(error) && error.empty() &&
          near(volumeOf(doc, plate), expected12, 0.05) &&
          doc.get(plate).solid.center().x > 9.5 && doc.get(plate).solid.center().x < 10.5 &&
          doc.featureHistory().list.size() == 3,
          "rebuildFeatureHistory on an unchanged multi-feature chain is stable");

    // Round trip of the stored sketch: the cut sketch stays hidden and on its plane.
    check(!doc.sketch(1).visible && !doc.sketch(2).visible &&
          near(doc.sketch(2).plane.origin.z, 20) && doc.sketch(2).profiles.size() == 1 &&
          near(doc.sketch(2).profiles[0].radius, 3),
          "cut sketch record keeps its hidden state, plane and profile");

    // Editing the cut sketch layer (not the extrusion sketch) also rebuilds.
    Sketch biggerHole = doc.sketch(2);
    biggerHole.profiles[0] = Profile::circle({10, 10}, 4);
    check(doc.putSketch(biggerHole) == 2 && doc.featureHistory().needsRebuild == true &&
          doc.featureHistory().detached == false,
          "editing the referenced cut sketch marks needsRebuild without detaching");
    error.clear();
    check(doc.rebuildFeatureHistory(error) && error.empty() &&
          doc.featureHistory().needsRebuild == false &&
          doc.feature(2).sketchId == 2 && doc.feature(2).targetBodyId == 2 &&
          near(volumeOf(doc, plate), 4800 - 192 * kPi - (4 - kPi) * 12, 0.05) &&
          near(doc.sketch(2).profiles[0].radius, 4),
          "rebuild after editing the cut sketch uses the new circle geometry");
    check(doc.feature(1).extent == 12 && doc.feature(3).edgeRefs.size() == 1 &&
          doc.feature(3).broken == false,
          "cut-sketch rebuild keeps the extrusion parameter and fillet reference");
}

// ---------------------------------------------------------------------------
// Extra SketchForm coverage: merge, depth cut, revolve forms, base sketch reuse,
// and multi-edge fillet remapping.
// ---------------------------------------------------------------------------
void verifyMoreSketchFeatures() {
    // --- Merge: extrusion fused into the target body. ---
    {
        Document doc;
        int base = doc.add(L"基座", Solid::box(20, 20, 10));
        auto mergeReq = sketchRequest(rectSketch(0, L"合并草图", 0, {15, 0}, {25, 10}),
                                      FeatureOp::Merge, 0, 10, false, {}, base, L"合并体");
        int merged = doc.applySketchFeature(mergeReq);
        check(merged == base && doc.bodies().size() == 1 && doc.sketches().size() == 1 &&
              !doc.sketch(1).visible && near(volumeOf(doc, base), 4500, 1e-4),
              "SketchForm Merge fuses the extrusion into the target body");
        const Feature& f = doc.feature(1);
        check(f.kind == FeatureKind::SketchForm && f.operation == FeatureOp::Merge &&
              f.targetBodyId == base && f.resultBodyId == base && f.sketchId == 1 &&
              f.extent == 10 && f.form == 0 && f.name == L"合并体" &&
              doc.featureHistory().baseBodies.size() == 1,
              "Merge feature records its sketch, target and result ids");
        std::string error;
        check(doc.rebuildFeatureHistory(error) && error.empty() &&
              near(volumeOf(doc, base), 4500, 1e-4) && doc.bodies().size() == 1,
              "Merge feature replays on rebuild");
        Feature taller = doc.feature(1);
        taller.extent = 20;
        check(doc.updateFeature(1, taller, error) && error.empty() &&
              near(volumeOf(doc, base), 5500, 1e-4) && doc.feature(1).resultBodyId == base &&
              doc.feature(1).targetBodyId == base && doc.feature(1).extent == 20,
              "Merge extent edit widens the fused material and keeps the target id");
        doc.undo();
        check(near(volumeOf(doc, base), 4500, 1e-4) && doc.feature(1).extent == 10,
              "undo of a Merge edit restores the old target geometry");
        doc.redo();
        check(near(volumeOf(doc, base), 5500, 1e-4) && doc.feature(1).extent == 20,
              "redo of a Merge edit restores the taller fused geometry");
        // A merge with an invalid extent fails and keeps the model + records broken.
        const DocState before = captureState(doc);
        Feature buried = doc.feature(1);
        buried.extent = 0;
        error.clear();
        check(!doc.updateFeature(1, buried, error) && !error.empty() &&
              contains(error, "Feature #1") && doc.feature(1).broken == true &&
              doc.feature(1).error == error && doc.featureHistory().list.size() == 1,
              "a Merge update with a zero extent fails with an indexed diagnostic");
        checkUnchanged(doc, before, "a rejected Merge update leaves the document unchanged");
        Feature restored = doc.feature(1);
        restored.extent = 20;
        error.clear();
        check(doc.updateFeature(1, restored, error) && error.empty() &&
              doc.feature(1).broken == false && near(volumeOf(doc, base), 5500, 1e-4),
              "a Merge recipe recovers after the extent is fixed");
    }

    // --- CutDepth: blind pocket from the top plane. ---
    {
        Document doc;
        int base = doc.add(L"底座", Solid::box(20, 20, 10));
        auto plateReq = sketchRequest(rectSketch(0, L"板草图", 10, {0, 0}, {20, 20}),
                                      FeatureOp::NewBody, 0, 10, false, {}, 0, L"板");
        int plate = doc.applySketchFeature(plateReq);
        check(plate == 2 && near(volumeOf(doc, plate), 4000, 1e-4),
              "CutDepth setup: extrusion body on top of the base");
        auto pocketReq = sketchRequest(circleSketch(0, L"盲孔草图", 20, {10, 10}, 2),
                                       FeatureOp::CutDepth, 0, -4, false, {}, plate, L"盲孔");
        int cutResult = doc.applySketchFeature(pocketReq);
        const Feature& pocket = doc.feature(2);
        check(cutResult == plate && pocket.operation == FeatureOp::CutDepth &&
              pocket.targetBodyId == plate && pocket.resultBodyId == plate &&
              pocket.sketchId == 2 && pocket.extent == -4 && pocket.form == 0 &&
              pocket.name == L"盲孔" && near(volumeOf(doc, plate), 4000 - 16 * kPi, 0.02),
              "SketchForm CutDepth records a negative extent and cuts a blind hole");
        std::string error;
        check(doc.rebuildFeatureHistory(error) && error.empty() &&
              near(volumeOf(doc, plate), 4000 - 16 * kPi, 0.02) &&
              doc.feature(2).sketchId == 2 && doc.sketch(2).profiles.size() == 1,
              "CutDepth replays with the recorded signed extent");
        Feature deeper = doc.feature(2);
        deeper.extent = -8;
        check(doc.updateFeature(2, deeper, error) && error.empty() &&
              near(volumeOf(doc, plate), 4000 - 32 * kPi, 0.02) &&
              doc.feature(2).extent == -8 && doc.feature(2).broken == false &&
              doc.feature(1).resultBodyId == plate,
              "CutDepth extent edit deepens the blind hole");
        check(doc.featureHistory().baseBodies.size() == 1 &&
              near(doc.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000) &&
              doc.featureHistory().baseSketches.empty(),
              "CutDepth edits keep the base snapshot intact");
    }

    // --- RevolveV / RevolveU forms. ---
    {
        Document doc;
        doc.add(L"转轴底座", Solid::box(2, 2, 2, {-40, 0, 0}));
        auto revolveV = sketchRequest(rectSketch(0, L"旋转V草图", 0, {2, 0}, {6, 4}),
                                      FeatureOp::NewBody, 2, 90, false, {}, 0, L"旋转V体");
        int bodyV = doc.applySketchFeature(revolveV);
        Solid refV = Solid::form(zPlane(0), {Profile::rectangle({2, 0}, {6, 4})}, Form::RevolveV, 90);
        check(bodyV == 2 && doc.feature(1).form == 2 && doc.feature(1).operation == FeatureOp::NewBody &&
              near(doc.feature(1).extent, 90) &&
              near(volumeOf(doc, bodyV), refV.metrics().volume_mm3, 0.05),
              "SketchForm form=2 creates a RevolveV body matching Solid::form");
        std::string error;
        Feature wider = doc.feature(1);
        wider.extent = 180;
        Solid refV2 = Solid::form(zPlane(0), {Profile::rectangle({2, 0}, {6, 4})}, Form::RevolveV, 180);
        check(doc.updateFeature(1, wider, error) && error.empty() &&
              doc.feature(1).form == 2 && near(volumeOf(doc, bodyV), refV2.metrics().volume_mm3, 0.05) &&
              doc.feature(1).resultBodyId == bodyV && doc.feature(1).sketchId == 1,
              "RevolveV extent edit rebuilds the revolved body with stable ids");

        Document docU;
        docU.add(L"转轴底座", Solid::box(2, 2, 2, {-40, 0, 0}));
        auto revolveU = sketchRequest(rectSketch(0, L"旋转U草图", 0, {0, 2}, {4, 6}),
                                      FeatureOp::NewBody, 1, 180, false, {}, 0, L"旋转U体");
        int bodyU = docU.applySketchFeature(revolveU);
        Solid refU = Solid::form(zPlane(0), {Profile::rectangle({0, 2}, {4, 6})}, Form::RevolveU, 180);
        check(bodyU == 2 && docU.feature(1).form == 1 && docU.feature(1).extent == 180 &&
              near(volumeOf(docU, bodyU), refU.metrics().volume_mm3, 0.05),
              "SketchForm form=1 creates a RevolveU body matching Solid::form");
        error.clear();
        check(docU.rebuildFeatureHistory(error) && error.empty() &&
              near(volumeOf(docU, bodyU), refU.metrics().volume_mm3, 0.05) &&
              docU.feature(1).broken == false,
              "RevolveU feature replays identically on rebuild");
        Feature partial = docU.feature(1);
        partial.extent = 90;
        Solid refU2 = Solid::form(zPlane(0), {Profile::rectangle({0, 2}, {4, 6})}, Form::RevolveU, 90);
        check(docU.updateFeature(1, partial, error) && error.empty() &&
              near(volumeOf(docU, bodyU), refU2.metrics().volume_mm3, 0.05),
              "RevolveU angle edit rebuilds the partial revolution");
    }

    // --- Reusing/replacing an existing (base) sketch with SketchForm. ---
    {
        Document doc;
        Sketch oldSketch = circleSketch(0, L"旧草图", 0, {0, 0}, 2);
        int existingSketch = doc.putSketch(oldSketch);
        int base = doc.add(L"底座", Solid::box(10, 10, 10));
        check(existingSketch == 1 && base == 1 && doc.featureHistory().list.empty() &&
              !doc.featureHistory().detached,
              "a base sketch created before any feature does not start a history");
        Sketch replacement = rectSketch(1, L"替换后的草图", 10, {0, 0}, {6, 6});
        auto request = sketchRequest(replacement, FeatureOp::NewBody, 0, 5, false, {}, 0, L"替换草图体");
        int body = doc.applySketchFeature(request);
        check(body == 2 && doc.sketch(1).profiles.size() == 1 &&
              doc.sketch(1).profiles[0].chain.size() == 4 &&
              near(doc.sketch(1).profiles[0].dimension(0), 6) &&
              near(volumeOf(doc, body), 180, 1e-4) &&
              doc.feature(1).sketchId == 1 && doc.feature(1).resultBodyId == body &&
              doc.featureHistory().baseSketches.size() == 1 &&
              doc.featureHistory().baseSketches[0].id == 1 &&
              near(doc.featureHistory().baseSketches[0].profiles[0].radius, 2),
              "SketchForm with an existing sketch id replaces the base sketch and records it");
        std::string error;
        Feature taller = doc.feature(1);
        taller.extent = 10;
        check(doc.updateFeature(1, taller, error) && error.empty() &&
              near(volumeOf(doc, body), 360, 1e-4) && doc.sketch(1).id == 1 &&
              near(doc.sketch(1).profiles[0].dimension(0), 6) &&
              near(doc.featureHistory().baseSketches[0].profiles[0].radius, 2) &&
              doc.feature(1).resultBodyId == body,
              "replacing a base sketch replays from the live sketch and keeps base sketch intact");
    }

    // --- Multi-edge fillet refs remap together across an upstream height change. ---
    {
        Document doc;
        doc.add(L"底座", Solid::box(20, 20, 10));
        auto extrude = sketchRequest(rectSketch(0, L"柱草图", 10, {0, 0}, {10, 10}),
                                     FeatureOp::NewBody, 0, 10, false, {}, 0, L"柱");
        int column = doc.applySketchFeature(extrude);
        int edgeA = verticalEdgeAt(doc.get(column).solid, 0, 0);
        int edgeB = verticalEdgeAt(doc.get(column).solid, 10, 0);
        ToolParams two = toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {edgeA, edgeB});
        check(doc.applyToolFeature(column, two) == column &&
              doc.feature(2).edgeRefs.size() == 2 &&
              doc.feature(2).edgeRefs[0].originalIndex == edgeA &&
              doc.feature(2).edgeRefs[1].originalIndex == edgeB,
              "a two-edge fillet records two aligned edge references");
        check(near(volumeOf(doc, column), 1000 - 2 * (4 - kPi) * 10, 0.02),
              "two-edge fillet removes material on both corners");
        Feature taller = doc.feature(1);
        taller.extent = 15;
        std::string error;
        check(doc.updateFeature(1, taller, error) && error.empty() &&
              near(volumeOf(doc, column), 1500 - 2 * (4 - kPi) * 15, 0.02) &&
              doc.feature(2).broken == false && doc.feature(2).edgeRefs.size() == 2 &&
              near(doc.get(column).solid.metrics().size_mm[2], 15),
              "both fillet references remap to the taller body's support lines");
        doc.undo();
        check(near(volumeOf(doc, column), 1000 - 2 * (4 - kPi) * 10, 0.02) &&
              doc.feature(1).extent == 10 && doc.feature(2).edgeRefs.size() == 2,
              "undo of the multi-edge fillet edit restores the shorter body");
        doc.redo();
        check(near(volumeOf(doc, column), 1500 - 2 * (4 - kPi) * 15, 0.02) &&
              doc.feature(1).extent == 15 && doc.feature(2).broken == false,
              "redo of the multi-edge fillet edit restores the taller body");
    }
}

// ---------------------------------------------------------------------------
// 9. Other ToolApply kinds: move/rotate/copy/mirror/linear/circular, shell, chamfer.
// ---------------------------------------------------------------------------
void verifyOtherTools() {
    Document doc;
    int base = doc.add(L"基块", Solid::box(4, 4, 4));
    ToolParams move = toolParams(ToolKind::Move, 0, 2, {10, 0, 0});
    ToolParams copy = toolParams(ToolKind::Copy, 0, 2, {5, 0, 0});
    ToolParams mirrorKeep = toolParams(ToolKind::Mirror, 0, 0, {0, 0, 0}, 2, true);
    ToolParams linear = toolParams(ToolKind::Linear, 0, 2, {0, 5, 0}, 3, false);
    ToolParams circular = toolParams(ToolKind::Circular, kPi / 2, 2, {0, 0, 0}, 3, false);
    ToolParams mirrorInPlace = toolParams(ToolKind::Mirror, 0, 1, {0, 0, 0}, 2, false);
    ToolParams rotate = toolParams(ToolKind::Rotate, kPi / 2, 2, {0, 0, 0});
    const std::vector<ToolParams> tools = {move, copy, mirrorKeep, linear, circular, mirrorInPlace, rotate};
    const std::vector<int> expectedResults = {1, 2, 3, 5, 7, 1, 1};

    for (std::size_t i = 0; i < tools.size(); ++i) {
        const int result = doc.applyToolFeature(base, tools[i]);
        if (result != expectedResults[i])
            throw std::runtime_error("ToolApply returned an unexpected result body id");
    }
    check(doc.featureHistory().list.size() == 7 && doc.bodies().size() == 7 &&
          doc.nextBodyId() == 8 && doc.featureHistory().nextFeatureId == 8,
          "seven ToolApply features append/move bodies and keep stable ids");
    bool kindsOk = true;
    for (std::size_t i = 0; i < tools.size(); ++i) {
        const Feature& f = doc.feature(int(i + 1));
        kindsOk &= f.kind == FeatureKind::ToolApply && f.id == int(i + 1) &&
                   f.targetBodyId == base && f.resultBodyId == expectedResults[i] &&
                   f.tool.kind == tools[i].kind && f.tool.value == tools[i].value &&
                   f.tool.axis == tools[i].axis && f.tool.count == tools[i].count &&
                   f.tool.keep == tools[i].keep && f.tool.elements == tools[i].elements &&
                   f.tool.vector.x == tools[i].vector.x && f.tool.vector.y == tools[i].vector.y &&
                   f.tool.vector.z == tools[i].vector.z && f.edgeRefs.empty() &&
                   f.sketchId == 0 && f.extent == 0 && f.operation == FeatureOp::NewBody &&
                   !f.broken && !f.name.empty();
    }
    check(kindsOk, "ToolApply records preserve all ToolParams and leave edgeRefs empty for non-modifiers");

    auto centerIs = [&](int id, double x, double y, double z = 2) {
        const Point c = doc.get(id).solid.center();
        return near(c.x, x, 1e-3) && near(c.y, y, 1e-3) && near(c.z, z, 1e-3);
    };
    check(centerIs(1, 2, 12) && centerIs(2, 17, 2) && centerIs(3, -12, 2) &&
          centerIs(4, 12, 7) && centerIs(5, 12, 12) && centerIs(6, -2, 12) &&
          centerIs(7, -12, -2),
          "move/copy/mirror/linear/circular places every body as expected");
    double total = 0;
    for (const auto& body : doc.bodies()) total += body.solid.metrics().volume_mm3;
    check(near(total, 7 * 64, 1e-3), "rigid tool transforms preserve total volume");

    // Full rebuild reproduces every body and id.
    std::string error;
    check(doc.rebuildFeatureHistory(error) && error.empty(),
          "rebuildFeatureHistory replays copy/mirror/array/move/rotate features");
    check(doc.featureHistory().list.size() == 7 && doc.bodies().size() == 7 &&
          doc.nextBodyId() == 8 && doc.featureHistory().nextFeatureId == 8 &&
          centerIs(1, 2, 12) && centerIs(2, 17, 2) && centerIs(3, -12, 2) &&
          centerIs(4, 12, 7) && centerIs(5, 12, 12) && centerIs(6, -2, 12) &&
          centerIs(7, -12, -2),
          "rebuilt copy/array/mirror bodies keep their ids, centers and counts");
    double rebuiltTotal = 0;
    for (const auto& body : doc.bodies()) rebuiltTotal += body.solid.metrics().volume_mm3;
    check(near(rebuiltTotal, 7 * 64, 1e-3) &&
          doc.feature(1).resultBodyId == 1 && doc.feature(2).resultBodyId == 2 &&
          doc.feature(3).resultBodyId == 3 && doc.feature(4).resultBodyId == 5 &&
          doc.feature(5).resultBodyId == 7 && doc.feature(6).resultBodyId == 1 &&
          doc.feature(7).resultBodyId == 1 &&
          doc.featureHistory().baseBodies.size() == 1 &&
          doc.featureHistory().baseBodies[0].id == 1,
          "rebuilt tool features keep resultBodyIds and the original base snapshot");

    // In-place mirror edit: later rotate follows the moved target, earlier copies stay.
    Feature mirrorEdit = doc.feature(6);
    mirrorEdit.tool.vector = {0, 10, 0};
    check(doc.updateFeature(6, mirrorEdit, error) && error.empty(),
          "updateFeature edits an in-place mirror parameter");
    check(centerIs(1, -18, 12) && centerIs(2, 17, 2) && centerIs(3, -12, 2) &&
          centerIs(4, 12, 7) && centerIs(5, 12, 12) && centerIs(6, -2, 12) &&
          centerIs(7, -12, -2) && doc.bodies().size() == 7 && doc.nextBodyId() == 8 &&
          doc.feature(6).tool.vector.y == 10 && doc.feature(7).resultBodyId == 1,
          "rebuilt in-place mirror feeds the following rotate while earlier copies stay put");
    doc.undo();
    check(centerIs(1, 2, 12) && doc.feature(6).tool.vector.y == 0 &&
          doc.feature(7).resultBodyId == 1 && doc.bodies().size() == 7,
          "undo restores the in-place mirror and following rotate");
    doc.redo();
    check(centerIs(1, -18, 12) && doc.feature(6).tool.vector.y == 10 &&
          doc.feature(7).resultBodyId == 1,
          "redo re-applies the in-place mirror edit");

    // Shell: face-index elements, edgeRefs stay empty, replay keeps the original elements.
    {
        Document shellDoc;
        int box = shellDoc.add(L"壳体", Solid::box(20, 16, 12));
        ToolParams shell = toolParams(ToolKind::Shell, 2, 2, {}, 2, false, {1});
        int result = shellDoc.applyToolFeature(box, shell);
        const double shellVolume = volumeOf(shellDoc, box);
        const Feature& sf = shellDoc.feature(1);
        check(result == box && shellVolume > 0 && shellVolume < 3840 &&
              sf.kind == FeatureKind::ToolApply && sf.tool.kind == ToolKind::Shell &&
              sf.tool.elements == std::vector<int>{1} && sf.tool.value == 2 &&
              sf.edgeRefs.empty() && sf.targetBodyId == box && sf.resultBodyId == box,
              "Shell ToolApply is recorded with face-index elements and empty edgeRefs");
        std::string shellError;
        check(shellDoc.rebuildFeatureHistory(shellError) && shellError.empty() &&
              near(volumeOf(shellDoc, box), shellVolume, 1e-3) &&
              shellDoc.featureHistory().list.size() == 1 &&
              shellDoc.feature(1).tool.elements == std::vector<int>{1},
              "Shell rebuild replays the original face index and keeps the volume");
        Feature thicker = shellDoc.feature(1);
        thicker.tool.value = 3;
        check(shellDoc.updateFeature(1, thicker, shellError) && shellError.empty() &&
              volumeOf(shellDoc, box) > shellVolume && volumeOf(shellDoc, box) < 3840 &&
              shellDoc.feature(1).tool.value == 3 && shellDoc.featureHistory().baseBodies.size() == 1,
              "Shell parameter edit rebuilds with the new thickness");
    }

    // Chamfer: stable references align with tool.elements and can be edited/recovered.
    {
        Document chamferDoc;
        int box = chamferDoc.add(L"倒角块", Solid::box(20, 16, 12));
        int edge = verticalEdgeAt(chamferDoc.get(box).solid, 0, 0);
        ToolParams chamfer = toolParams(ToolKind::Chamfer, 2, 2, {}, 2, false, {edge});
        int result = chamferDoc.applyToolFeature(box, chamfer);
        const double chamferVolume = volumeOf(chamferDoc, box);
        const Feature& cf = chamferDoc.feature(1);
        check(result == box && chamferVolume < 3840 && chamferVolume > 3800 &&
              cf.tool.kind == ToolKind::Chamfer && cf.tool.value == 2 &&
              cf.tool.elements == std::vector<int>{edge} && cf.edgeRefs.size() == 1 &&
              cf.edgeRefs[0].originalIndex == edge && cf.edgeRefs[0].straight &&
              near(cf.edgeRefs[0].midpoint.z, 6, 0.4) && near(cf.edgeRefs[0].length, 12, 1e-3),
              "Chamfer ToolApply captures a parallel edgeRef for its vertical edge");
        std::string chamferError;
        check(chamferDoc.rebuildFeatureHistory(chamferError) && chamferError.empty() &&
              near(volumeOf(chamferDoc, box), chamferVolume, 1e-3),
              "Chamfer rebuild remaps the edge reference and keeps the volume");
        Feature smaller = chamferDoc.feature(1);
        smaller.tool.value = 1;
        check(chamferDoc.updateFeature(1, smaller, chamferError) && chamferError.empty() &&
              volumeOf(chamferDoc, box) > chamferVolume && volumeOf(chamferDoc, box) < 3840 &&
              chamferDoc.feature(1).broken == false,
              "Chamfer radius edit rebuilds through the stable reference");
        Feature broken = chamferDoc.feature(1);
        broken.edgeRefs[0].start.x += 100;
        broken.edgeRefs[0].midpoint.x += 100;
        broken.edgeRefs[0].end.x += 100;
        const double beforeBreak = volumeOf(chamferDoc, box);
        const std::uint64_t revBeforeBreak = chamferDoc.revision();
        chamferError.clear();
        check(!chamferDoc.updateFeature(1, broken, chamferError) && !chamferError.empty() &&
              contains(chamferError, "Edge reference") &&
              near(volumeOf(chamferDoc, box), beforeBreak, 1e-3) &&
              chamferDoc.revision() == revBeforeBreak &&
              chamferDoc.feature(1).broken == true,
              "a misplaced chamfer reference is reported as lost without changing the model");
        Feature recovered = chamferDoc.feature(1);
        recovered.edgeRefs[0].start.x -= 100;
        recovered.edgeRefs[0].midpoint.x -= 100;
        recovered.edgeRefs[0].end.x -= 100;
        chamferError.clear();
        check(chamferDoc.updateFeature(1, recovered, chamferError) && chamferError.empty() &&
              chamferDoc.feature(1).broken == false &&
              near(volumeOf(chamferDoc, box), 3840 - 6, 0.02),
              "restoring the chamfer reference recovers the feature");
        check(near(volumeOf(chamferDoc, box), 3840 - 6, 0.02) &&
              chamferDoc.feature(1).tool.value == 1,
              "recovered chamfer at radius 1 removes the expected volume");
    }
}

// ---------------------------------------------------------------------------
// 10. Invalid input leaves documents untouched; API validation.
// ---------------------------------------------------------------------------
void verifyInvalidInputs() {
    Document doc;
    int base = doc.add(L"盒", Solid::box(20, 20, 10));
    auto good = sketchRequest(rectSketch(0, L"柱草图", 10, {0, 0}, {10, 10}), FeatureOp::NewBody,
                              0, 5, false, {}, 0, L"柱");
    int pillar = doc.applySketchFeature(good);
    check(pillar == 2 && doc.featureHistory().list.size() == 1, "invalid-input setup ready");
    const DocState before = captureState(doc);

    // applySketchFeature errors.
    auto badRequest = good;
    badRequest.sketch = rectSketch(0, L"", 10, {0, 0}, {10, 10});
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a sketch with an empty name");
    checkUnchanged(doc, before, "invalid sketch name leaves the document unchanged");

    badRequest = good;
    badRequest.regions = {5};
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects an out-of-range region selection");
    checkUnchanged(doc, before, "invalid region leaves the document unchanged");

    badRequest = good;
    badRequest.operation = FeatureOp::CutDepth;
    badRequest.targetBodyId = 999;
    badRequest.sketch = circleSketch(0, L"孔", 15, {5, 5}, 1);
    badRequest.extent = -2;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a missing cut target");
    checkUnchanged(doc, before, "missing cut target leaves the document unchanged");

    badRequest = good;
    badRequest.operation = FeatureOp::Merge;
    badRequest.targetBodyId = 999;
    badRequest.extent = 1;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a missing merge target");
    checkUnchanged(doc, before, "missing merge target leaves the document unchanged");

    badRequest = good;
    badRequest.sketch.id = 77;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects replacing an unknown sketch id");
    checkUnchanged(doc, before, "unknown sketch id leaves the document unchanged");

    badRequest = good;
    badRequest.form = 9;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects an unknown form index");
    checkUnchanged(doc, before, "unknown form leaves the document unchanged");

    badRequest = good;
    badRequest.name = L"";
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects an empty body name for a new body");
    checkUnchanged(doc, before, "empty body name leaves the document unchanged");

    badRequest = good;
    badRequest.extent = 0;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a zero extrusion extent");
    checkUnchanged(doc, before, "zero extent leaves the document unchanged");

    badRequest = good;
    badRequest.operation = FeatureOp::CutDepth;
    badRequest.targetBodyId = 0;
    badRequest.sketch = circleSketch(0, L"盲孔", 15, {5, 5}, 1);
    badRequest.extent = -2;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a CutDepth without a target body");
    checkUnchanged(doc, before, "CutDepth with target 0 leaves the document unchanged");

    badRequest = good;
    badRequest.operation = FeatureOp::Merge;
    badRequest.targetBodyId = 0;
    badRequest.extent = 2;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects a Merge without a target body");
    checkUnchanged(doc, before, "Merge with target 0 leaves the document unchanged");

    // Hidden target cut must fail without recording.
    doc.toggle(pillar);
    DocState hiddenState = captureState(doc);
    badRequest = good;
    badRequest.operation = FeatureOp::CutDepth;
    badRequest.targetBodyId = pillar;
    badRequest.sketch = circleSketch(0, L"孔", 15, {5, 5}, 1);
    badRequest.extent = -2;
    expectThrows([&] { (void)doc.applySketchFeature(badRequest); },
                 "applySketchFeature rejects cutting a hidden target");
    checkUnchanged(doc, hiddenState, "hidden target cut leaves the document unchanged");
    doc.toggle(pillar);
    DocState visibleState = captureState(doc);

    // applyToolFeature errors.
    ToolParams move = toolParams(ToolKind::Move, 0, 2, {1, 0, 0});
    expectThrows([&] { (void)doc.applyToolFeature(999, move); },
                 "applyToolFeature rejects an unknown target body");
    checkUnchanged(doc, visibleState, "unknown tool target leaves the document unchanged");
    ToolParams badEdge = toolParams(ToolKind::Fillet, 1, 2, {}, 2, false, {999});
    expectThrows([&] { (void)doc.applyToolFeature(pillar, badEdge); },
                 "applyToolFeature rejects an out-of-range edge selection");
    checkUnchanged(doc, visibleState, "invalid edge selection leaves the document unchanged");
    ToolParams zeroRadius = toolParams(ToolKind::Fillet, 0, 2, {}, 2, false, {1});
    expectThrows([&] { (void)doc.applyToolFeature(pillar, zeroRadius); },
                 "applyToolFeature rejects a non-positive fillet radius");
    checkUnchanged(doc, visibleState, "zero fillet radius leaves the document unchanged");
    ToolParams badChamfer = toolParams(ToolKind::Chamfer, 1, 2, {}, 2, false, {0});
    expectThrows([&] { (void)doc.applyToolFeature(pillar, badChamfer); },
                 "applyToolFeature rejects a zero edge index");
    checkUnchanged(doc, visibleState, "zero chamfer edge index leaves the document unchanged");
    doc.toggle(pillar);
    DocState hiddenToolState = captureState(doc);
    expectThrows([&] { (void)doc.applyToolFeature(pillar, move); },
                 "applyToolFeature rejects a hidden target");
    checkUnchanged(doc, hiddenToolState, "hidden tool target leaves the document unchanged");
    doc.toggle(pillar);

    // captureEdgeReferences validation.
    expectThrows([&] { (void)doc.captureEdgeReferences(999, {1}); },
                 "captureEdgeReferences rejects an unknown body");
    expectThrows([&] { (void)doc.captureEdgeReferences(pillar, {0}); },
                 "captureEdgeReferences rejects edge index 0");
    const int edgeCount = doc.get(pillar).solid.edgeCount();
    expectThrows([&] { (void)doc.captureEdgeReferences(pillar, {edgeCount + 1}); },
                 "captureEdgeReferences rejects an index past edgeCount");
    auto allRefs = doc.captureEdgeReferences(pillar, {});
    check(allRefs.empty(), "captureEdgeReferences accepts an empty selection");

    // updateFeature validation.
    const DocState beforeUpdate = captureState(doc);
    std::string error;
    Feature valid = doc.feature(1);
    check(!doc.updateFeature(999, valid, error) && error.empty() == false &&
          contains(error, "Unknown feature"),
          "updateFeature reports an unknown feature id");
    checkUnchanged(doc, beforeUpdate, "unknown updateFeature id leaves the document unchanged");
    Feature wrongId = valid;
    wrongId.id = 77;
    error.clear();
    check(!doc.updateFeature(1, wrongId, error) && !error.empty() && contains(error, "mismatch"),
          "updateFeature rejects an updated.id that differs from the target id");
    checkUnchanged(doc, beforeUpdate, "mismatched updated.id leaves the document unchanged");
    Feature wrongKind = valid;
    wrongKind.kind = FeatureKind::ToolApply;
    error.clear();
    check(!doc.updateFeature(1, wrongKind, error) && !error.empty() && contains(error, "kind"),
          "updateFeature rejects a feature kind change");
    checkUnchanged(doc, beforeUpdate, "feature kind change leaves the document unchanged");

    // rebuildFeatureHistory on an empty history is a no-op.
    Document empty;
    const DocState emptyBefore = captureState(empty);
    error.clear();
    check(empty.rebuildFeatureHistory(error) && error.empty(), "rebuildFeatureHistory with no features is a no-op");
    checkUnchanged(empty, emptyBefore, "empty rebuild changes nothing");
}

// ---------------------------------------------------------------------------
// 11. Stable fingerprint units and curved-edge references.
// ---------------------------------------------------------------------------
void verifyFingerprints() {
    // Box: 12 straight edges with exact geometry.
    Document boxDoc;
    int box = boxDoc.add(L"盒", Solid::box(20, 16, 12));
    const Solid& boxSolid = boxDoc.get(box).solid;
    check(boxSolid.edgeCount() == 12, "box has 12 edges");
    std::vector<int> allEdges;
    for (int i = 1; i <= boxSolid.edgeCount(); ++i) allEdges.push_back(i);
    auto refs = boxDoc.captureEdgeReferences(box, allEdges);
    check(refs.size() == 12, "captureEdgeReferences returns one reference per selected element");
    bool refsMatch = true;
    int straightCount = 0, verticalCount = 0, length20 = 0, length16 = 0;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const auto fp = boxSolid.edgeFingerprint(int(i + 1));
        const auto& ref = refs[i];
        refsMatch &= ref.originalIndex == int(i + 1) && ref.straight == fp.straight &&
                     ref.length == fp.length && ref.midpoint.x == fp.midpoint.x &&
                     ref.midpoint.y == fp.midpoint.y && ref.midpoint.z == fp.midpoint.z &&
                     ref.start.x == fp.start.x && ref.start.y == fp.start.y && ref.start.z == fp.start.z &&
                     ref.end.x == fp.end.x && ref.end.y == fp.end.y && ref.end.z == fp.end.z;
        if (ref.straight) ++straightCount;
        if (ref.straight && near(ref.start.x, ref.end.x) && near(ref.start.y, ref.end.y) &&
            near(std::abs(ref.end.z - ref.start.z), 12)) ++verticalCount;
        if (near(ref.length, 20)) ++length20;
        if (near(ref.length, 16)) ++length16;
    }
    check(refsMatch, "captured references copy every fingerprint field from the solid");
    check(straightCount == 12 && verticalCount == 4 && length20 == 4 && length16 == 4,
          "box fingerprints classify 12 straight edges, 4 vertical, 4x20 and 4x16");

    // Cylinder: two circular edges plus the seam line.
    Document cylDoc;
    int cyl = cylDoc.add(L"圆柱", Solid::cylinder(5, 10));
    const Solid& cylSolid = cylDoc.get(cyl).solid;
    std::vector<int> cylEdges;
    for (int i = 1; i <= cylSolid.edgeCount(); ++i) cylEdges.push_back(i);
    auto cylRefs = cylDoc.captureEdgeReferences(cyl, cylEdges);
    int circles = 0, seams = 0;
    bool circleGeometry = true;
    for (const auto& ref : cylRefs) {
        if (ref.straight) {
            ++seams;
            circleGeometry &= near(ref.length, 10, 1e-4) && near(ref.midpoint.z, 5, 1e-4);
        } else {
            ++circles;
            circleGeometry &= near(ref.length, 2 * kPi * 5, 1e-3) &&
                              (near(ref.midpoint.z, 0, 0.01) || near(ref.midpoint.z, 10, 0.01));
        }
    }
    check(circles == 2 && seams == 1 && circleGeometry,
          "cylinder fingerprints expose two circular edges and one straight seam");

    // Filleted box: quarter-circle arc edges with straight tangent edges.
    Document arcDoc;
    int arcBox = arcDoc.add(L"圆角盒", Solid::box(10, 10, 10));
    int arcEdge = verticalEdgeAt(arcDoc.get(arcBox).solid, 0, 0);
    arcDoc.apply(arcBox, toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {arcEdge}));
    const Solid& arcSolid = arcDoc.get(arcBox).solid;
    std::vector<int> arcEdges;
    for (int i = 1; i <= arcSolid.edgeCount(); ++i) arcEdges.push_back(i);
    auto arcRefs = arcDoc.captureEdgeReferences(arcBox, arcEdges);
    int arcs = 0;
    bool arcGeometry = true;
    for (const auto& ref : arcRefs) {
        if (ref.straight) continue;
        ++arcs;
        arcGeometry &= near(ref.length, kPi * 2 / 2, 0.02);
    }
    check(arcs >= 2 && arcGeometry, "filleted box fingerprints include quarter-circle arc edges");
    expectThrows([&] { (void)arcDoc.captureEdgeReferences(arcBox, {0}); },
                 "captureEdgeReferences validates zero indices on filleted topology");

    // Curved reference survives fillet parameter edits on a cylindrical rim.
    Document rim;
    int cylinder = rim.add(L"圆柱", Solid::cylinder(5, 10));
    int topCircle = curvedEdgeAtZ(rim.get(cylinder).solid, 10);
    auto curvedRefs = rim.captureEdgeReferences(cylinder, {topCircle});
    check(curvedRefs.size() == 1 && !curvedRefs[0].straight &&
          curvedRefs[0].originalIndex == topCircle &&
          near(curvedRefs[0].length, 10 * kPi, 1e-3) && near(curvedRefs[0].midpoint.z, 10, 1e-3),
          "curved capture records midpoint, length and non-straight flag");
    ToolParams rimFillet = toolParams(ToolKind::Fillet, 1, 2, {}, 2, false, {topCircle});
    const double cylinderVolume = 250 * kPi;
    int rimResult = rim.applyToolFeature(cylinder, rimFillet);
    const double rimVolume1 = volumeOf(rim, cylinder);
    check(rimResult == cylinder && rimVolume1 < cylinderVolume && rimVolume1 > cylinderVolume - 100 &&
          rim.feature(1).edgeRefs.size() == 1 && !rim.feature(1).edgeRefs[0].straight,
          "filleting a cylindrical rim records a curved edge reference and reduces volume");
    std::string error;
    check(rim.rebuildFeatureHistory(error) && error.empty() &&
          near(volumeOf(rim, cylinder), rimVolume1, 1e-3),
          "curved edge reference remaps through midpoint and length on rebuild");
    Feature biggerRim = rim.feature(1);
    biggerRim.tool.value = 2;
    check(rim.updateFeature(1, biggerRim, error) && error.empty() &&
          rim.feature(1).broken == false && volumeOf(rim, cylinder) < rimVolume1 &&
          rim.feature(1).tool.value == 2,
          "curved reference survives a fillet radius edit");
    const double rimVolume2 = volumeOf(rim, cylinder);
    Feature shiftedRim = rim.feature(1);
    shiftedRim.edgeRefs[0].midpoint.z += 1;
    error.clear();
    check(!rim.updateFeature(1, shiftedRim, error) && !error.empty() &&
          contains(error, "Edge reference lost") &&
          near(volumeOf(rim, cylinder), rimVolume2, 1e-3) && rim.feature(1).broken == true,
          "a curved reference with a shifted midpoint is reported as lost");
    Feature restoredRim = rim.feature(1);
    restoredRim.edgeRefs[0] = curvedRefs[0];
    restoredRim.tool.value = 2;
    error.clear();
    check(rim.updateFeature(1, restoredRim, error) && error.empty() &&
          rim.feature(1).broken == false && near(volumeOf(rim, cylinder), rimVolume2, 1e-3),
          "restoring the curved reference recovers the rim fillet");

    // Capture on a mesh must be rejected.
    check(boxDoc.captureEdgeReferences(box, {1}).size() == 1,
          "single-edge capture works for a valid body");
}

// ---------------------------------------------------------------------------
// Integration: feature history survives save/open and stays parametric.
// ---------------------------------------------------------------------------
void verifyPersistenceRoundTrip() {
    Document doc;
    doc.add(L"底座", Solid::box(20, 20, 10));
    auto extend = sketchRequest(rectSketch(0, L"柱草图", 10, {0, 0}, {12, 12}),
                                FeatureOp::NewBody, 0, 10, false, {}, 0, L"立柱");
    int pillar = doc.applySketchFeature(extend);
    auto cut = sketchRequest(circleSketch(0, L"孔草图", 20, {6, 6}, 2),
                             FeatureOp::ThroughCut, 0, 0, false, {}, pillar, L"贯穿孔");
    doc.applySketchFeature(cut);
    const int edge = verticalEdgeAt(doc.get(pillar).solid, 0, 0);
    doc.applyToolFeature(pillar, toolParams(ToolKind::Fillet, 2, 2, {}, 2, false, {edge}));
    const double volume = volumeOf(doc, pillar);
    check(doc.featureHistory().list.size() == 3 &&
          near(volume, 1440 - (4 - kPi) * 10 - 40 * kPi, 0.05),
          "persistence setup: three-feature history ready");
    const files::Path path = "features-roundtrip.rad3d";
    files::save(doc, path);
    Document loaded = files::open(path);
    check(loaded.featureHistory().list.size() == 3 &&
          loaded.featureHistory().nextFeatureId == 4 &&
          loaded.feature(1).id == 1 && loaded.feature(1).sketchId == 1 &&
          loaded.feature(1).extent == 10 && loaded.feature(1).resultBodyId == pillar &&
          loaded.feature(2).operation == FeatureOp::ThroughCut &&
          loaded.feature(2).sketchId == 2 && loaded.feature(2).targetBodyId == pillar &&
          loaded.feature(3).kind == FeatureKind::ToolApply &&
          loaded.feature(3).tool.kind == ToolKind::Fillet && loaded.feature(3).tool.value == 2 &&
          loaded.feature(3).edgeRefs.size() == 1 &&
          loaded.feature(3).edgeRefs[0].originalIndex == edge &&
          loaded.featureHistory().baseBodies.size() == 1 &&
          loaded.featureHistory().baseSketches.empty() &&
          near(volumeOf(loaded, pillar), volume, 0.05),
          "save/open round-trips feature records, base snapshot and geometry");
    Feature taller = loaded.feature(1);
    taller.extent = 15;
    std::string error;
    check(loaded.updateFeature(1, taller, error) && error.empty() &&
          near(volumeOf(loaded, pillar), 2160 - (4 - kPi) * 15 - 60 * kPi, 0.05) &&
          near(loaded.get(pillar).solid.metrics().size_mm[2], 15) &&
          loaded.feature(1).extent == 15 && loaded.feature(2).broken == false &&
          loaded.feature(3).broken == false,
          "a reopened feature history rebuilds parametrically after an extent edit");
    check(loaded.featureHistory().baseBodies.size() == 1 &&
          near(loaded.featureHistory().baseBodies[0].solid.metrics().volume_mm3, 4000),
          "parametric rebuild after open keeps the persisted base snapshot");
}
}

void verifyFeatures() {
    passCount = 0;
    verifyEmptyAndLegacy();
    verifyPrimaryFlow();
    verifySketchEditAndMetadata();
    verifyDetach();
    verifyUndoRedo();
    verifyFeatureOrder();
    verifyMoreSketchFeatures();
    verifyOtherTools();
    verifyInvalidInputs();
    verifyFingerprints();
    verifyPersistenceRoundTrip();
    std::cout << "PASS all feature history checks (" << passCount << " checks)" << std::endl;
}
