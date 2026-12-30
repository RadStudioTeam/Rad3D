// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/constraints.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace rad3d;
using rad3d::constraints::Code;

namespace {

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double eps = 1e-6) { return std::abs(a - b) <= eps; }
bool nearUV(UV a, UV b, double eps = 1e-6) { return near(a.u, b.u, eps) && near(a.v, b.v, eps); }
bool sameUV(UV a, UV b) { return a.u == b.u && a.v == b.v; }

// Tolerance-based rectangle check: Profile::rectangleShape() compares
// coordinates bitwise, which solver-produced geometry cannot guarantee.
bool axisAlignedRectangle(const Profile& p, double eps = 1e-6) {
    if (p.radius > 0 || p.chain.size() != 4 || !p.closed()) return false;
    for (const auto& segment : p.chain)
        if (segment.through) return false;
    return near(p.start.v, p.chain[0].end.v, eps) && near(p.chain[0].end.u, p.chain[1].end.u, eps) &&
           near(p.chain[1].end.v, p.chain[2].end.v, eps) && near(p.chain[2].end.u, p.start.u, eps);
}
bool hasId(const std::vector<int>& ids, int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

Sketch makeSketch(std::initializer_list<Profile> profiles) {
    Sketch s;
    s.id = 1;
    s.name = L"constraints";
    s.plane = Plane::base(0);
    for (const auto& profile : profiles) s.profiles.push_back(profile);
    return s;
}

Profile polyline(std::initializer_list<UV> points) {
    Profile profile;
    auto it = points.begin();
    profile.start = *it++;
    for (; it != points.end(); ++it)
        profile.chain.push_back(Segment{*it, std::nullopt, std::nullopt});
    return profile;
}

Profile segment(UV a, UV b) { return polyline({a, b}); }

// Semicircle from (0,0) to (10,0) through (5,5): radius 5, centre (5,0).
Profile arcProfile() {
    return Profile{UV{0, 0}, {Segment{UV{10, 0}, UV{5, 5}, std::nullopt}}, 0.0};
}

Constraint coincident(int ca, int va, int cb, int vb, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Coincident;
    c.a = PointRef{ca, va};
    c.b = PointRef{cb, vb};
    return c;
}
Constraint horizontal(int contour, int edge, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Horizontal;
    c.a = PointRef{contour, 0};
    c.edge = edge;
    return c;
}
Constraint vertical(int contour, int edge, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Vertical;
    c.a = PointRef{contour, 0};
    c.edge = edge;
    return c;
}
Constraint length(int contour, int edge, double value, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Length;
    c.a = PointRef{contour, 0};
    c.edge = edge;
    c.value = value;
    return c;
}

UV vertexAt(const Sketch& sketch, int contour, int vertex) {
    return sketch.profiles[static_cast<size_t>(contour)].vertex(static_cast<size_t>(vertex));
}

std::vector<int> idsOf(const Sketch& sketch) {
    std::vector<int> ids;
    for (const auto& constraint : sketch.constraints) ids.push_back(constraint.id);
    return ids;
}

// Exact structural comparison used to prove that failed / duplicate operations
// leave the sketch byte-for-byte unchanged.
bool sameSketch(const Sketch& a, const Sketch& b) {
    if (a.profiles.size() != b.profiles.size() || a.constraints.size() != b.constraints.size()) return false;
    for (size_t i = 0; i < a.profiles.size(); ++i) {
        const Profile& p = a.profiles[i];
        const Profile& q = b.profiles[i];
        if (!sameUV(p.start, q.start) || p.radius != q.radius || p.chain.size() != q.chain.size()) return false;
        for (size_t e = 0; e < p.chain.size(); ++e) {
            const Segment& x = p.chain[e];
            const Segment& y = q.chain[e];
            if (!sameUV(x.end, y.end)) return false;
            if (x.through.has_value() != y.through.has_value()) return false;
            if (x.through && !sameUV(*x.through, *y.through)) return false;
            if (x.restart.has_value() != y.restart.has_value()) return false;
            if (x.restart && !sameUV(*x.restart, *y.restart)) return false;
        }
    }
    for (size_t i = 0; i < a.constraints.size(); ++i) {
        const Constraint& x = a.constraints[i];
        const Constraint& y = b.constraints[i];
        if (x.id != y.id || x.kind != y.kind || x.a.contour != y.a.contour || x.a.vertex != y.a.vertex ||
            x.b.contour != y.b.contour || x.b.vertex != y.b.vertex || x.edge != y.edge || x.value != y.value)
            return false;
    }
    return true;
}

void checkNoSideEffects(const Sketch& before, const Sketch& after, const std::string& what) {
    check(sameSketch(before, after), what);
}

// ---------------------------------------------------------------------------

void testMetadata() {
    check(std::wstring(constraints::kindName(ConstraintKind::Coincident)) == L"重合", "kindName: Coincident is 重合");
    check(std::wstring(constraints::kindName(ConstraintKind::Horizontal)) == L"水平", "kindName: Horizontal is 水平");
    check(std::wstring(constraints::kindName(ConstraintKind::Vertical)) == L"竖直", "kindName: Vertical is 竖直");
    check(std::wstring(constraints::kindName(ConstraintKind::Length)) == L"固定长度", "kindName: Length is 固定长度");

    const Sketch s = makeSketch({Profile::rectangle({0, 0}, {10, 10})});
    const std::string lengthText = constraints::describe(s, length(0, 2, 12.5, 7));
    check(contains(lengthText, "#7") && contains(lengthText, "Length") && contains(lengthText, "12.5") &&
              contains(lengthText, "contour 0") && contains(lengthText, "edge 2"),
          "describe: length shows id, type, contour, edge and value");
    const std::string coincidentText = constraints::describe(s, coincident(0, 1, 3, 4, 9));
    check(contains(coincidentText, "#9") && contains(coincidentText, "Coincident") &&
              contains(coincidentText, "vertex 4"),
          "describe: coincident shows id, type and both references");
    const std::string junk = constraints::describe(Sketch{}, coincident(-4, 99, 5, -2, 3));
    check(!junk.empty() && contains(junk, "#3") && contains(junk, "Coincident"),
          "describe: tolerates invalid references without throwing");
}

// Rectangle with H/V on every side and two driving lengths; edits must keep
// all accepted constraints while following preferred geometry as closely as
// possible.
void testRectangleAndEdits() {
    for (const auto kind:{ConstraintKind::Midpoint,ConstraintKind::Symmetry}) {
        Sketch pair=makeSketch({segment({-5,0},{6,1}),segment({1,2},{2,10})});
        Constraint c;
        c.kind=kind;
        c.b.contour=1;
        check(constraints::add(pair,c).ok() && constraints::check(pair).ok(),"rail constraint solved");
        check(constraints::add(pair,c).code==Code::Duplicate,"duplicate rail constraint rejected");
    }
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30}), segment({100, 0}, {110, 0})});

    auto r1 = constraints::add(s, horizontal(0, 0));
    check(r1.ok() && r1.id == 1, "rectangle: add horizontal on bottom edge gets id 1");
    auto r2 = constraints::add(s, vertical(0, 1));
    check(r2.ok() && r2.id == 2, "rectangle: add vertical on right edge gets id 2");
    auto r3 = constraints::add(s, horizontal(0, 2));
    check(r3.ok() && r3.id == 3, "rectangle: add horizontal on top edge gets id 3");
    auto r4 = constraints::add(s, vertical(0, 3));
    check(r4.ok() && r4.id == 4, "rectangle: add vertical on left edge gets id 4");
    auto r5 = constraints::add(s, length(0, 0, 40.0));
    check(r5.ok() && r5.id == 5, "rectangle: add fixed length 40 on bottom edge gets id 5");
    auto r6 = constraints::add(s, length(0, 1, 30.0));
    check(r6.ok() && r6.id == 6, "rectangle: add fixed length 30 on right edge gets id 6");
    check(s.constraints.size() == 6, "rectangle: six constraints accepted");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "rectangle: accepted constraints are satisfied and check() passes");
    check(nearUV(vertexAt(s, 0, 0), {0, 0}) && nearUV(vertexAt(s, 0, 1), {40, 0}) &&
              nearUV(vertexAt(s, 0, 2), {40, 30}) && nearUV(vertexAt(s, 0, 3), {0, 30}),
          "rectangle: constraints already satisfied leave geometry unchanged");

    // --- equivalent duplicates: Duplicate, existing ids in involved, no side effects.
    const Sketch beforeDuplicates = s;
    auto dupH = constraints::add(s, horizontal(0, 0));
    check(dupH.code == Code::Duplicate && hasId(dupH.involved, 1) && !dupH.ok(),
          "duplicate: horizontal on the same edge is rejected with the existing id");
    auto dupV = constraints::add(s, vertical(0, 1));
    check(dupV.code == Code::Duplicate && hasId(dupV.involved, 2),
          "duplicate: vertical on the same edge is rejected with the existing id");
    auto dupL = constraints::add(s, length(0, 0, 40.0));
    check(dupL.code == Code::Duplicate && hasId(dupL.involved, 5),
          "duplicate: length with the same value on the same edge is rejected with the existing id");
    checkNoSideEffects(beforeDuplicates, s, "duplicate: rejected duplicates do not modify geometry or constraints");

    // --- same edge with a different fixed length: direct contradiction.
    auto wrongLength = constraints::add(s, length(0, 0, 50.0));
    check(wrongLength.code == Code::Conflict && hasId(wrongLength.involved, 5) && !wrongLength.message.empty(),
          "conflict: different length on the same edge is rejected with the existing id");
    checkNoSideEffects(beforeDuplicates, s, "conflict: different-length rejection leaves sketch unchanged");

    // Failed adds must not consume ids: the next accepted constraint is #7.
    auto h7 = constraints::add(s, horizontal(1, 0));
    check(h7.ok() && h7.id == 7, "ids: failed duplicates/conflicts do not consume an id");
    check(idsOf(s) == std::vector<int>({1, 2, 3, 4, 5, 6, 7}), "ids: accepted constraints keep ids 1..7");

    // --- editDimension: resize a length-driven rectangle edge.
    auto d60 = constraints::editDimension(s, 0, 0, 60.0);
    check(d60.ok(), "editDimension: bottom length 40 -> 60 accepted");
    check(near(s.profiles[0].dimension(0), 60.0) && near(s.profiles[0].dimension(1), 30.0) &&
              s.profiles[0].rectangleShape(),
          "editDimension: rectangle becomes 60 x 30 and stays a rectangle");
    check(nearUV(vertexAt(s, 0, 0), {0, 0}) && nearUV(vertexAt(s, 0, 1), {60, 0}) &&
              nearUV(vertexAt(s, 0, 2), {60, 30}) && nearUV(vertexAt(s, 0, 3), {0, 30}),
          "editDimension: geometry matches the resized rectangle");
    check(near(s.constraints[4].value, 60.0), "editDimension: driving Length constraint value follows the edit");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "editDimension: all constraints satisfied after resizing the bottom edge");

    auto d45 = constraints::editDimension(s, 0, 1, 45.0);
    check(d45.ok() && near(s.profiles[0].dimension(0), 60.0) && near(s.profiles[0].dimension(1), 45.0) &&
              s.profiles[0].rectangleShape(),
          "editDimension: right length 30 -> 45 keeps the rectangle 60 x 45");
    check(near(s.constraints[4].value, 60.0) && near(s.constraints[5].value, 45.0),
          "editDimension: only the edited edge's Length constraint changes");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "editDimension: all constraints satisfied after resizing the right edge");

    // --- editPoint: drag top-right corner to (75, 50); the pinned vertex follows
    // preferred exactly while the other corners adjust so bottom = 60, right = 45.
    auto e2 = constraints::editPoint(s, 0, 2, {75, 50});
    check(e2.ok(), "editPoint: dragging a constrained corner is accepted");
    check(nearUV(vertexAt(s, 0, 2), {75, 50}), "editPoint: dragged vertex follows preferred exactly");
    check(nearUV(vertexAt(s, 0, 0), {15, 5}) && nearUV(vertexAt(s, 0, 1), {75, 5}) &&
              nearUV(vertexAt(s, 0, 3), {15, 50}),
          "editPoint: remaining vertices adjust minimally to keep H/V/length constraints");
    check(axisAlignedRectangle(s.profiles[0]) && near(s.profiles[0].dimension(0), 60.0) &&
              near(s.profiles[0].dimension(1), 45.0),
          "editPoint: constrained rectangle keeps 60 x 45 after the drag");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "editPoint: constraints satisfied after dragging a corner");

    auto e0 = constraints::editPoint(s, 0, 0, {-10, -20});
    check(e0.ok() && nearUV(vertexAt(s, 0, 0), {-10, -20}), "editPoint: dragging another corner follows preferred");
    check(nearUV(vertexAt(s, 0, 1), {50, -20}) && nearUV(vertexAt(s, 0, 2), {50, 25}) &&
              nearUV(vertexAt(s, 0, 3), {-10, 25}),
          "editPoint: translated rectangle keeps its fixed sizes (60 x 45)");
    check(axisAlignedRectangle(s.profiles[0]) && constraints::violated(s).empty() && constraints::check(s).ok(),
          "editPoint: translated rectangle remains valid and constrained");

    // --- rejected edits leave the sketch untouched.
    const Sketch settled = s;
    auto nanPoint = constraints::editPoint(s, 0, 1, {std::numeric_limits<double>::quiet_NaN(), 0.0});
    check(nanPoint.code == Code::InvalidReference, "editPoint: non-finite preferred point is rejected");
    auto badContour = constraints::editPoint(s, 5, 0, {0, 0});
    check(badContour.code == Code::InvalidReference, "editPoint: out-of-range contour is rejected");
    auto badVertex = constraints::editPoint(s, 0, 9, {0, 0});
    check(badVertex.code == Code::InvalidReference, "editPoint: out-of-range vertex is rejected");
    auto badEdgeDim = constraints::editDimension(s, 0, 9, 10.0);
    check(badEdgeDim.code == Code::InvalidReference, "editDimension: out-of-range edge is rejected");
    auto badValueDim = constraints::editDimension(s, 0, 0, -3.0);
    check(badValueDim.code == Code::InvalidReference, "editDimension: negative value is rejected");
    auto nanDim = constraints::editDimension(s, 0, 0, std::numeric_limits<double>::quiet_NaN());
    check(nanDim.code == Code::InvalidReference, "editDimension: NaN value is rejected");
    checkNoSideEffects(settled, s, "edits: rejected edits leave geometry and constraints unchanged");
    check(constraints::check(s).ok(), "edits: sketch still checks clean after rejected edits");
}

// Under-constrained sketches keep their remaining degrees of freedom.
void testUnderConstrained() {
    Sketch s = makeSketch({polyline({UV{0, 0}, UV{10, 0}, UV{10, 5}})});
    auto h = constraints::add(s, horizontal(0, 0));
    check(h.ok() && h.id == 1, "under-constrained: single horizontal constraint accepted");
    check(constraints::violated(s).empty(), "under-constrained: initial geometry satisfies the horizontal");

    auto e1 = constraints::editPoint(s, 0, 1, {20, 7});
    check(e1.ok(), "under-constrained: dragging the right endpoint of the horizontal edge is accepted");
    check(nearUV(vertexAt(s, 0, 1), {20, 7}), "under-constrained: dragged endpoint reaches preferred (free u and v)");
    check(near(vertexAt(s, 0, 0).v, 7.0) && near(vertexAt(s, 0, 0).u, 0.0),
          "under-constrained: other endpoint follows in v to stay horizontal, its u DOF is untouched");
    check(nearUV(vertexAt(s, 0, 2), {10, 5}), "under-constrained: unrelated vertex is not moved");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "under-constrained: horizontal constraint still satisfied after dragging");

    auto e2 = constraints::editPoint(s, 0, 0, {3, -2});
    check(e2.ok() && nearUV(vertexAt(s, 0, 0), {3, -2}) && nearUV(vertexAt(s, 0, 1), {20, -2}),
          "under-constrained: dragging the other endpoint is symmetric and keeps horizontal");
    auto e3 = constraints::editPoint(s, 0, 2, {30, 12});
    check(e3.ok() && nearUV(vertexAt(s, 0, 2), {30, 12}) && nearUV(vertexAt(s, 0, 0), {3, -2}) &&
              nearUV(vertexAt(s, 0, 1), {20, -2}),
          "under-constrained: unconstrained vertex moves freely without disturbing constrained vertices");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "under-constrained: sketch checks clean after free moves");

    // Unconstrained geometry: editPoint sets the point directly.
    Sketch free = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    auto freeEdit = constraints::editPoint(free, 0, 1, {55, 7});
    check(freeEdit.ok() && nearUV(vertexAt(free, 0, 1), {55, 7}) && nearUV(vertexAt(free, 0, 0), {0, 0}) &&
              nearUV(vertexAt(free, 0, 2), {40, 30}) && nearUV(vertexAt(free, 0, 3), {0, 30}),
          "editPoint: unconstrained vertex is set directly to preferred");
    check(free.constraints.empty() && constraints::check(free).ok(),
          "editPoint: unconstrained edit adds no constraints and passes check");

    // Unconstrained editDimension behaves like resizeElement.
    Sketch raw = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    auto rawResize = constraints::editDimension(raw, 0, 0, 50.0);
    check(rawResize.ok() && near(raw.profiles[0].dimension(0), 50.0) && near(raw.profiles[0].dimension(1), 30.0) &&
              raw.profiles[0].rectangleShape() && nearUV(raw.profiles[0].start, {0, 0}),
          "editDimension: unconstrained rectangle behaves like resizeElement (50 x 30)");
    check(constraints::check(raw).ok(), "editDimension: unconstrained resize passes check");

    // Dimension edit on a length + horizontal constrained segment.
    Sketch seg = makeSketch({segment({0, 0}, {10, 0})});
    check(constraints::add(seg, horizontal(0, 0)).ok() && constraints::add(seg, length(0, 0, 10.0)).id == 2,
          "editDimension: horizontal + length constraints accepted on a segment");
    auto segEdit = constraints::editDimension(seg, 0, 0, 25.0);
    check(segEdit.ok() && near(seg.profiles[0].dimension(0), 25.0) && nearUV(vertexAt(seg, 0, 1), {25, 0}) &&
              nearUV(vertexAt(seg, 0, 0), {0, 0}),
          "editDimension: length-driven segment is resized and projected to 25");
    check(near(seg.constraints[1].value, 25.0), "editDimension: driving Length constraint value is updated");
    check(constraints::violated(seg).empty() && constraints::check(seg).ok(),
          "editDimension: updated segment satisfies horizontal + length");

    // Dimension edit on an elbow: resizeElement proposes 20 for edge 0, but the
    // vertical constraint on edge 1 pulls the shared vertex back to 15.
    Sketch elbow = makeSketch({polyline({UV{0, 0}, UV{10, 0}, UV{10, 10}})});
    check(constraints::add(elbow, horizontal(0, 0)).ok() && constraints::add(elbow, vertical(0, 1)).ok(),
          "editDimension: horizontal + vertical constraints accepted on an elbow");
    auto elbowEdit = constraints::editDimension(elbow, 0, 0, 20.0);
    check(elbowEdit.ok() && nearUV(vertexAt(elbow, 0, 1), {15, 0}) && nearUV(vertexAt(elbow, 0, 2), {15, 10}),
          "editDimension: projection keeps the vertical edge and balances the shared vertex at u=15");
    check(near(vertexAt(elbow, 0, 0).v, vertexAt(elbow, 0, 1).v) && near(vertexAt(elbow, 0, 1).u, vertexAt(elbow, 0, 2).u) &&
              constraints::violated(elbow).empty() && constraints::check(elbow).ok(),
          "editDimension: elbow remains horizontal/vertical after projection");

    // Gate: an unconstrained segment projects to its closest feasible point.
    Sketch slant = makeSketch({segment({0, 0}, {10, 4})});
    auto hSlant = constraints::add(slant, horizontal(0, 0));
    check(hSlant.ok() && nearUV(vertexAt(slant, 0, 0), {0, 2}) && nearUV(vertexAt(slant, 0, 1), {10, 2}) &&
              near(slant.profiles[0].dimension(0), std::hypot(10.0, 0.0)) && constraints::check(slant).ok(),
          "projection: horizontal on a slanted segment levels both endpoints symmetrically");
    Sketch steep = makeSketch({segment({0, 0}, {10, 5})});
    auto vSteep = constraints::add(steep, vertical(0, 0));
    check(vSteep.ok() && nearUV(vertexAt(steep, 0, 0), {5, 0}) && nearUV(vertexAt(steep, 0, 1), {5, 5}) &&
              constraints::check(steep).ok(),
          "projection: vertical on a slanted segment aligns both endpoints symmetrically");
    Sketch grow = makeSketch({segment({0, 0}, {10, 0})});
    auto growLen = constraints::add(grow, length(0, 0, 20.0));
    check(growLen.ok() && nearUV(vertexAt(grow, 0, 0), {-5, 0}) && nearUV(vertexAt(grow, 0, 1), {15, 0}) &&
              near(grow.profiles[0].dimension(0), 20.0) && constraints::violated(grow).empty() &&
              constraints::check(grow).ok(),
          "projection: fixed length 20 extends a free 10 mm segment symmetrically about its midpoint");
    Sketch tilt = makeSketch({segment({0, 0}, {3, 4})});
    auto tiltLen = constraints::add(tilt, length(0, 0, 10.0));
    check(tiltLen.ok() && nearUV(vertexAt(tilt, 0, 0), {-1.5, -2}) && nearUV(vertexAt(tilt, 0, 1), {4.5, 6}) &&
              near(tilt.profiles[0].dimension(0), 10.0) && constraints::check(tilt).ok(),
          "projection: fixed length 10 stretches a 3-4-5 segment along its own direction");

    // Closed chain: vertex 0 aliases the trailing end of the last edge.
    Sketch alias = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    check(alias.profiles[0].vertexCount() == 4, "alias: closed rectangle exposes four vertices");
    auto aliasLen = constraints::add(alias, length(0, 3, 40.0));
    check(aliasLen.ok() && aliasLen.id == 1, "alias: length constraint on the closing edge is accepted");
    check(nearUV(vertexAt(alias, 0, 0), {0, -5}) && nearUV(vertexAt(alias, 0, 3), {0, 35}),
          "alias: both endpoints of the closing edge move symmetrically to reach length 40");
    check(alias.profiles[0].closed() && near(alias.profiles[0].chain.back().end.v, -5.0) &&
              near(alias.profiles[0].start.v, -5.0),
          "alias: trailing end follows vertex 0 and the chain stays closed");
    check(near(alias.profiles[0].dimension(3), 40.0) && constraints::violated(alias).empty() &&
              constraints::check(alias).ok(),
          "alias: closing edge length is satisfied and the sketch checks clean");
    auto aliasBad = constraints::add(alias, coincident(0, 0, 0, 4));
    check(aliasBad.code == Code::InvalidReference,
          "alias: trailing vertex index of an already closed chain is not exposed");
}

void testCoincident() {
    // Merge the end of one segment with the start of another (different contours).
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({12, 3}, {22, 3})});
    auto r = constraints::add(s, coincident(0, 1, 1, 0));
    check(r.ok() && r.id == 1, "coincident: merging points across two contours is accepted");
    check(nearUV(vertexAt(s, 0, 1), {11, 1.5}), "coincident: merged point moves to the minimum-movement midpoint");
    check(nearUV(vertexAt(s, 1, 0), {11, 1.5}), "coincident: both points coincide and the gap is closed");
    check(nearUV(vertexAt(s, 0, 0), {0, 0}) && nearUV(vertexAt(s, 1, 1), {22, 3}),
          "coincident: outer endpoints are left untouched");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "coincident: merged sketch satisfies the constraint and checks clean");

    const Sketch merged = s;
    auto dupSame = constraints::add(s, coincident(0, 1, 1, 0));
    check(dupSame.code == Code::Duplicate && hasId(dupSame.involved, 1),
          "coincident: identical pair is rejected as Duplicate with the existing id");
    auto dupReversed = constraints::add(s, coincident(1, 0, 0, 1));
    check(dupReversed.code == Code::Duplicate && hasId(dupReversed.involved, 1),
          "coincident: reversed pair is treated as the same unordered duplicate");
    checkNoSideEffects(merged, s, "coincident: duplicate attempts leave sketch unchanged");

    auto drag = constraints::editPoint(s, 0, 1, {15, 4});
    check(drag.ok() && nearUV(vertexAt(s, 0, 1), {15, 4}) && nearUV(vertexAt(s, 1, 0), {15, 4}),
          "coincident: dragging one welded point moves both points together to preferred");
    check(nearUV(vertexAt(s, 0, 0), {0, 0}) && nearUV(vertexAt(s, 1, 1), {22, 3}) &&
              constraints::violated(s).empty() && constraints::check(s).ok(),
          "coincident: welded pair stays coincident after the drag and the sketch checks clean");

    // Redundant coincidences (a triangle of welds) form a rank-deficient but
    // consistent system: the solver must still merge all three points and the
    // constraints must stay accepted.
    Sketch triangleOfWelds = makeSketch({segment({0, 0}, {1, 0}), segment({4, 0}, {5, 0}), segment({8, 0}, {9, 0})});
    auto w1 = constraints::add(triangleOfWelds, coincident(0, 1, 1, 0));
    auto w2 = constraints::add(triangleOfWelds, coincident(1, 0, 2, 0));
    auto w3 = constraints::add(triangleOfWelds, coincident(2, 0, 0, 1));
    check(w1.ok() && w2.ok() && w3.ok() && w1.id == 1 && w2.id == 2 && w3.id == 3,
          "coincident: cycle of three pairwise-distinct welds is accepted (redundant, not Duplicate)");
    check(nearUV(vertexAt(triangleOfWelds, 0, 1), {13.0 / 3.0, 0}) && nearUV(vertexAt(triangleOfWelds, 1, 0), {13.0 / 3.0, 0}) &&
              nearUV(vertexAt(triangleOfWelds, 2, 0), {13.0 / 3.0, 0}),
          "coincident: rank-deficient weld cycle converges to the shared centroid");
    check(nearUV(vertexAt(triangleOfWelds, 0, 0), {0, 0}) && nearUV(vertexAt(triangleOfWelds, 1, 1), {5, 0}) &&
              nearUV(vertexAt(triangleOfWelds, 2, 1), {9, 0}),
          "coincident: outer endpoints of the weld cycle stay fixed");
    check(constraints::violated(triangleOfWelds).empty() && constraints::check(triangleOfWelds).ok(),
          "coincident: redundant weld cycle satisfies all constraints and checks clean");

    // Closing the gap of a single open chain: 4 edges, start (0,1), end (0,2).
    Sketch c = makeSketch({polyline({UV{0, 1}, UV{10, 1}, UV{10, 11}, UV{0, 11}, UV{0, 2}})});
    check(!c.profiles[0].closed() && c.profiles[0].vertexCount() == 5 && c.profiles[0].chain.size() == 4,
          "seam: starts as an open 4-edge chain exposing 5 vertices");
    check(constraints::add(c, horizontal(0, 0)).id == 1 && constraints::add(c, vertical(0, 1)).id == 2 &&
              constraints::add(c, horizontal(0, 2)).id == 3,
          "seam: horizontal/vertical constraints accepted before closing the gap");
    auto closed = constraints::add(c, coincident(0, 4, 0, 0));
    check(closed.ok() && closed.id == 4, "seam: coincident closing vertex 4 to vertex 0 is accepted");
    check(c.profiles[0].closed() && c.profiles[0].chain.size() == 4 && c.profiles[0].vertexCount() == 4,
          "seam: open chain becomes a closed 4-edge chain with 4 exposed vertices");
    check(c.constraints.size() == 3 && idsOf(c) == std::vector<int>({1, 2, 3}),
          "seam: the closing Coincident is absorbed by the closed chain; retained constraints stay");
    check(nearUV(vertexAt(c, 0, 0), {0, 4.0 / 3.0}) && nearUV(vertexAt(c, 0, 1), {10, 4.0 / 3.0}) &&
              nearUV(vertexAt(c, 0, 2), {10, 11}) && nearUV(vertexAt(c, 0, 3), {0, 11}),
          "seam: closing projection balances the seam at the constrained minimum (y = 4/3)");
    check(c.profiles[0].chain.back().end.u == c.profiles[0].start.u &&
              near(c.profiles[0].chain.back().end.v, c.profiles[0].start.v),
          "seam: trailing end is the same vertex as vertex 0 after closing");
    check(constraints::violated(c).empty() && constraints::check(c).ok(),
          "seam: closed chain satisfies all retained constraints and check() passes");

    // Re-adding the seam coincidence on the now-closed chain is rejected.
    const Sketch closedState = c;
    auto seamAgain = constraints::add(c, coincident(0, 4, 0, 0));
    check(seamAgain.code == Code::InvalidReference || seamAgain.code == Code::Duplicate,
          "seam: adding the seam coincidence again on the closed chain is rejected");
    auto seamSelf = constraints::add(c, coincident(0, 0, 0, 0));
    check(seamSelf.code == Code::Duplicate, "seam: self-coincident on vertex 0 is rejected as trivial Duplicate");
    checkNoSideEffects(closedState, c, "seam: rejected seam coincidences have no side effects");

    // Dragging the closed chain keeps it closed and constrained.
    auto move = constraints::editPoint(c, 0, 1, {20, 6});
    check(move.ok() && nearUV(vertexAt(c, 0, 1), {20, 6}), "seam: dragging a vertex of the closed chain follows preferred");
    check(c.profiles[0].closed() && c.profiles[0].chain.size() == 4 &&
              c.profiles[0].chain.back().end.u == c.profiles[0].start.u &&
              c.profiles[0].chain.back().end.v == c.profiles[0].start.v,
          "seam: closed chain remains closed after dragging (implicit seam stays welded)");
    check(nearUV(vertexAt(c, 0, 0), {0, 6}) && nearUV(vertexAt(c, 0, 2), {20, 11}) &&
              nearUV(vertexAt(c, 0, 3), {0, 11}),
          "seam: retained H/V constraints shape the dragged closed chain into (0,6)-(20,11)");
    check(constraints::violated(c).empty() && constraints::check(c).ok(),
          "seam: closed chain stays consistent and checks clean after dragging");

    // Closing indirectly through a shared external point: the second
    // coincidence closes the chain, the reference to the old trailing vertex is
    // rewritten to vertex 0 and the constraint is kept in normalised form.
    Sketch indirect = makeSketch({polyline({UV{0, 1}, UV{10, 1}, UV{10, 11}, UV{0, 11}, UV{0, 2}}),
                                  segment({0, 0}, {5, 0})});
    auto i1 = constraints::add(indirect, coincident(0, 0, 1, 0));
    check(i1.ok() && i1.id == 1 && !indirect.profiles[0].closed() && indirect.profiles[0].vertexCount() == 5,
          "seam indirect: first coincidence welds the start to an external point, chain stays open");
    auto i2 = constraints::add(indirect, coincident(0, 4, 1, 0));
    check(i2.ok() && i2.id == 2 && indirect.profiles[0].closed() && indirect.profiles[0].chain.size() == 4 &&
              indirect.profiles[0].vertexCount() == 4,
          "seam indirect: second coincidence closes the chain through the shared external point");
    check(indirect.constraints.size() == 2 && indirect.constraints[0].a.vertex == 0 &&
              indirect.constraints[1].a.vertex == 0 && indirect.constraints[1].b.contour == 1,
          "seam indirect: the trailing-vertex reference is normalised to vertex 0 and the constraint is kept");
    check(nearUV(vertexAt(indirect, 0, 0), {0, 1}) && nearUV(vertexAt(indirect, 1, 0), {0, 1}) &&
              nearUV(vertexAt(indirect, 0, 3), {0, 11}),
          "seam indirect: shared point settles where the two weld energies balance (y = 1)");
    check(constraints::violated(indirect).empty() && constraints::check(indirect).ok(),
          "seam indirect: normalised closed chain and constraints check clean");

    // Dimension edit on the closed chain also keeps it closed and constrained.
    auto dim = constraints::editDimension(c, 0, 0, 15.0);
    check(dim.ok(), "seam: dimension edit on a closed chain is accepted");
    check(c.profiles[0].closed() && c.profiles[0].chain.size() == 4 &&
              c.profiles[0].chain.back().end.u == c.profiles[0].start.u &&
              c.profiles[0].chain.back().end.v == c.profiles[0].start.v,
          "seam: closed chain remains closed after dimension edit");
    check(near(c.profiles[0].dimension(0), 15.0) && near(c.profiles[0].dimension(1), 5.0) &&
              nearUV(vertexAt(c, 0, 1), {15, 6}) && nearUV(vertexAt(c, 0, 2), {15, 11}),
          "seam: dimension edit resizes the closed rectangle to 15 x 5");
    check(constraints::violated(c).empty() && constraints::check(c).ok(),
          "seam: closed chain satisfies retained constraints and checks clean after dimension edit");
}

void testConflictsAndRollback() {
    // Horizontal + Vertical on the same straight edge: the only solution
    // collapses the edge, which is degenerate geometry -> Conflict.
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    auto h = constraints::add(s, horizontal(0, 0));
    check(h.ok() && h.id == 1, "conflict: horizontal on edge 0 accepted as #1");
    const Sketch before = s;
    auto v = constraints::add(s, vertical(0, 0));
    check(v.code == Code::Conflict, "conflict: vertical on the same horizontal edge is rejected as Conflict");
    check(hasId(v.involved, 1) && hasId(v.involved, 2),
          "conflict: involved lists the existing horizontal (#1) and the new constraint (#2)");
    check(!v.message.empty() && contains(v.message, "Vertical") && contains(v.message, "geometry"),
          "conflict: message explains the rejected vertical constraint and geometry");
    checkNoSideEffects(before, s, "conflict: geometry and constraint list rolled back after H+V conflict");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && s.constraints.size() == 1,
          "conflict: sketch stays satisfiable after H+V rollback");

    // Solver-detected conflict: opposite sides of a rectangle driven to
    // different fixed lengths cannot both be satisfied.
    Sketch u = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    std::vector<int> expectedIds = {1, 2, 3, 4, 5};
    int next = 0;
    for (const auto& c : {horizontal(0, 0), vertical(0, 1), horizontal(0, 2), vertical(0, 3), length(0, 0, 40.0)}) {
        auto r = constraints::add(u, c);
        check(r.ok() && r.id == expectedIds[static_cast<size_t>(next)], "conflict: rectangle setup constraint accepted in order");
        ++next;
    }
    check(constraints::check(u).ok() && near(u.profiles[0].dimension(0), 40.0),
          "conflict: constrained rectangle starts satisfiable at 40 x 30");
    const Sketch uBefore = u;
    auto lb = constraints::add(u, length(0, 2, 50.0));
    check(lb.code == Code::Conflict, "conflict: opposite side fixed to 50 while bottom is 40 is rejected by the solver");
    check(hasId(lb.involved, 5) && hasId(lb.involved, 6),
          "conflict: involved reports both conflicting length constraints (#5 and new #6)");
    check(!lb.message.empty() && contains(lb.message, "Length"),
          "conflict: solver message names the rejected Length constraint");
    checkNoSideEffects(uBefore, u, "conflict: solver-detected conflict rolls back geometry and constraint list");
    check(u.constraints.size() == 5 && constraints::violated(u).empty() && constraints::check(u).ok() &&
              near(u.profiles[0].dimension(0), 40.0) && near(u.profiles[0].dimension(1), 30.0),
          "conflict: accepted rectangle remains intact and satisfiable after rollback");
    auto afterConflict = constraints::add(u, length(0, 1, 30.0));
    check(afterConflict.ok() && afterConflict.id == 6 && constraints::check(u).ok(),
          "conflict: failed solver add did not consume an id (next accepted is #6)");

    // A fresh rectangle (no stale state) verifies ids are not consumed either.
    Sketch ids = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    check(constraints::add(ids, horizontal(0, 0)).id == 1 && constraints::add(ids, length(0, 0, 40.0)).id == 2,
          "conflict: id fixture accepted as #1 and #2");
    auto failedLength = constraints::add(ids, length(0, 0, 55.0));
    check(failedLength.code == Code::Conflict, "conflict: different fixed length rejected");
    auto nextId = constraints::add(ids, horizontal(0, 2));
    check(nextId.ok() && nextId.id == 3, "conflict: failed add does not consume an id (next accepted is #3)");

    // Genuine geometric conflict: a triangle whose three sides are fixed to
    // 10, 10 and 30 violates the triangle inequality.
    Sketch tri = makeSketch({polyline({UV{0, 0}, UV{10, 0}, UV{5, 8}, UV{0, 0}})});
    check(tri.profiles[0].closed() && tri.profiles[0].vertexCount() == 3, "conflict: triangle fixture is a closed 3-edge chain");
    auto t0 = constraints::add(tri, length(0, 0, 10.0));
    auto t1 = constraints::add(tri, length(0, 1, 10.0));
    check(t0.ok() && t1.ok(), "conflict: triangle sides 10 and 10 accepted");
    check(constraints::violated(tri).empty() && constraints::check(tri).ok(),
          "conflict: two-side triangle is satisfiable");
    const Sketch triBefore = tri;
    auto t2 = constraints::add(tri, length(0, 2, 30.0));
    check(t2.code == Code::Conflict, "conflict: triangle inequality violation (10, 10, 30) is rejected by the solver");
    check(hasId(t2.involved, 3), "conflict: involved contains the new conflicting length id (#3)");
    checkNoSideEffects(triBefore, tri, "conflict: infeasible triangle leaves sketch and constraints unchanged");
    check(tri.constraints.size() == 2 && constraints::violated(tri).empty() && constraints::check(tri).ok(),
          "conflict: two-side triangle remains valid after rollback");

    // editDimension: conflicting driving length on the opposite side.
    Sketch locked = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    next = 0;
    for (const auto& c : {horizontal(0, 0), vertical(0, 1), horizontal(0, 2), vertical(0, 3), length(0, 0, 40.0),
                          length(0, 2, 40.0)}) {
        auto r = constraints::add(locked, c);
        check(r.ok() && r.id == ++next, "locked: H/V + both horizontal lengths 40 accepted in order");
    }
    check(constraints::check(locked).ok() && near(locked.profiles[0].dimension(0), 40.0) &&
              near(locked.profiles[0].dimension(2), 40.0),
          "locked: locked rectangle starts satisfiable at 40 x 30");
    const Sketch lockedBefore = locked;
    auto lockedFail = constraints::editDimension(locked, 0, 0, 60.0);
    check(lockedFail.code == Code::Conflict, "editDimension: resizing bottom to 60 conflicts with the fixed top length 40");
    check(hasId(lockedFail.involved, 5) && hasId(lockedFail.involved, 6),
          "editDimension: involved names both conflicting length constraints (#5 and #6)");
    checkNoSideEffects(lockedBefore, locked, "editDimension: failed edit rolls back geometry and constraint values");
    check(locked.constraints[4].value == 40.0 && locked.constraints[5].value == 40.0 &&
              near(locked.profiles[0].dimension(0), 40.0) && constraints::check(locked).ok(),
          "editDimension: Length constraint values restored after rollback and sketch checks clean");

    // Editing an undriven edge and dragging a corner still work on the locked rectangle.
    auto lockedHeight = constraints::editDimension(locked, 0, 1, 45.0);
    check(lockedHeight.ok() && near(locked.profiles[0].dimension(0), 40.0) && near(locked.profiles[0].dimension(1), 45.0) &&
              near(locked.profiles[0].dimension(2), 40.0) && locked.profiles[0].rectangleShape(),
          "editDimension: undriven right edge resizes the locked rectangle to 40 x 45");
    check(constraints::violated(locked).empty() && constraints::check(locked).ok(),
          "editDimension: locked rectangle keeps both 40 lengths and stays valid");
    auto lockedDrag = constraints::editPoint(locked, 0, 2, {100, 80});
    check(lockedDrag.ok() && nearUV(vertexAt(locked, 0, 2), {100, 80}) && nearUV(vertexAt(locked, 0, 1), {100, 0}) &&
              nearUV(vertexAt(locked, 0, 0), {60, 0}) && nearUV(vertexAt(locked, 0, 3), {60, 80}),
          "editPoint: dragging top-right of the locked rectangle pins it at (100,80); bottom stays on y=0, width stays 40");
    check(axisAlignedRectangle(locked.profiles[0]) && near(locked.profiles[0].dimension(0), 40.0) &&
              near(locked.profiles[0].dimension(2), 40.0) && constraints::violated(locked).empty() &&
              constraints::check(locked).ok(),
          "editPoint: locked rectangle keeps both fixed 40 lengths, stays axis-aligned and checks clean after drag");

    // Fully locked rectangle: H/V on all sides plus all four lengths (a rank
    // deficient but consistent system with only translation freedom).
    Sketch full = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    std::vector<Constraint> fullSetup = {horizontal(0, 0), vertical(0, 1), horizontal(0, 2), vertical(0, 3),
                                         length(0, 0, 40.0), length(0, 1, 30.0), length(0, 2, 40.0), length(0, 3, 30.0)};
    next = 0;
    for (const auto& c : fullSetup) {
        auto r = constraints::add(full, c);
        check(r.ok() && r.id == ++next, "fully locked: H/V + all four lengths accepted in order");
    }
    check(constraints::check(full).ok() && constraints::violated(full).empty(),
          "fully locked: 40 x 30 rectangle with eight constraints is satisfiable");
    auto fullDrag = constraints::editPoint(full, 0, 2, {100, 80});
    check(fullDrag.ok() && nearUV(vertexAt(full, 0, 2), {100, 80}) && nearUV(vertexAt(full, 0, 1), {100, 50}) &&
              nearUV(vertexAt(full, 0, 0), {60, 50}) && nearUV(vertexAt(full, 0, 3), {60, 80}),
          "fully locked: dragging one corner translates the rigid 40 x 30 rectangle to (60,50)-(100,80)");
    check(axisAlignedRectangle(full.profiles[0]) && near(full.profiles[0].dimension(0), 40.0) &&
              near(full.profiles[0].dimension(1), 30.0) && near(full.profiles[0].dimension(2), 40.0) &&
              near(full.profiles[0].dimension(3), 30.0) && constraints::violated(full).empty() &&
              constraints::check(full).ok(),
          "fully locked: all eight constraints stay satisfied after dragging a corner");
    auto fullBack = constraints::editPoint(full, 0, 0, {0, 0});
    check(fullBack.ok() && nearUV(vertexAt(full, 0, 0), {0, 0}) && nearUV(vertexAt(full, 0, 1), {40, 0}) &&
              nearUV(vertexAt(full, 0, 2), {40, 30}) && nearUV(vertexAt(full, 0, 3), {0, 30}),
          "fully locked: dragging the opposite corner back restores the original 40 x 30 rectangle");
    const Sketch fullBefore = full;
    auto fullResize = constraints::editDimension(full, 0, 0, 50.0);
    check(fullResize.code == Code::Conflict && hasId(fullResize.involved, 5) && hasId(fullResize.involved, 7),
          "fully locked: resizing the bottom to 50 conflicts with the fixed top length (#5 and #7 involved)");
    checkNoSideEffects(fullBefore, full, "fully locked: failed resize rolls back completely");
    check(constraints::check(full).ok() && near(full.profiles[0].dimension(0), 40.0),
          "fully locked: rectangle stays 40 x 30 after the rejected resize");
}

void testEraseElement() {
    // Profiles: 0 rectangle (0,0)-(40,30), 1 rectangle (40,0)-(60,20),
    // 2 circle centre (40,0) r4, 3 two-edge chain (40,0)->(50,0)->(50,10).
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30}), Profile::rectangle({40, 0}, {60, 20}),
                           Profile::circle({40, 0}, 4.0), polyline({UV{40, 0}, UV{50, 0}, UV{50, 10}})});
    auto addOk = [&](const Constraint& c, int id) {
        auto r = constraints::add(s, c);
        check(r.ok() && r.id == id, "erase fixture: constraint #" + std::to_string(id) + " accepted");
    };
    addOk(horizontal(0, 0), 1);
    addOk(vertical(0, 1), 2);
    addOk(length(0, 0, 40.0), 3);
    addOk(coincident(1, 0, 0, 1), 4);
    addOk(horizontal(1, 0), 5);
    addOk(vertical(1, 1), 6);
    addOk(coincident(2, 0, 1, 0), 7);
    addOk(coincident(2, 0, 3, 0), 8);
    addOk(horizontal(3, 0), 9);
    check(s.constraints.size() == 9 && s.profiles.size() == 4, "erase fixture: 4 profiles and 9 constraints ready");
    check(constraints::violated(s).empty() && constraints::check(s).ok(), "erase fixture: initial sketch checks clean");

    const Profile rect0 = s.profiles[0];
    const Profile circle = s.profiles[2];
    const Profile chain = s.profiles[3];

    // 1) Erase one edge of contour 1 (4 edges -> 3 edges): profile stays, all
    //    constraints touching contour 1 are pruned, other contours keep their
    //    indices (no remap), geometry of other profiles is untouched.
    constraints::eraseElement(s, 1, 0);
    check(s.profiles.size() == 4 && s.profiles[1].chain.size() == 3 && !s.profiles[1].closed(),
          "erase edge: 4-edge rectangle loses one edge and stays as a 3-edge open chain");
    check(idsOf(s) == std::vector<int>({1, 2, 3, 8, 9}),
          "erase edge: constraints on the edited contour (#4,#5,#6,#7) are pruned, others remain");
    check(s.constraints[3].a.contour == 2 && s.constraints[3].b.contour == 3 && s.constraints[4].a.contour == 3,
          "erase edge: contour indices of constraints on other profiles are unchanged");
    check(sameUV(s.profiles[0].start, rect0.start) && s.profiles[0].chain.size() == rect0.chain.size() &&
              sameUV(s.profiles[2].start, circle.start) && s.profiles[2].radius == circle.radius &&
              sameUV(s.profiles[3].start, chain.start) && s.profiles[3].chain.size() == chain.chain.size(),
          "erase edge: other profiles are preserved");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "erase edge: remaining sketch checks clean (validate not required by eraseElement)");

    // 2) Erase the circle at contour 2: whole profile removed, constraints that
    //    refer to it are pruned, and contours above it shift down by one.
    constraints::eraseElement(s, 2, 0);
    check(s.profiles.size() == 3 && s.profiles[2].chain.size() == 2 && !s.profiles[2].closed(),
          "erase circle: circle profile is removed and the higher chain shifts to index 2");
    check(s.profiles[0].chain.size() == 4 && s.profiles[1].chain.size() == 3,
          "erase circle: lower profiles keep their positions");
    check(idsOf(s) == std::vector<int>({1, 2, 3, 9}),
          "erase circle: the Coincident referencing the circle (#8) is pruned");
    check(s.constraints[3].a.contour == 2, "erase circle: constraint #9 is remapped from contour 3 to contour 2");
    check(nearUV(vertexAt(s, 2, 0), {40, 0}) && nearUV(vertexAt(s, 2, 2), {50, 10}),
          "erase circle: the shifted chain keeps its geometry");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "erase circle: remaining constraints are satisfied and the sketch checks clean");

    // 3) Erase one edge of the two-edge chain at contour 2: erasing would leave
    //    a single edge, so the whole profile is removed together with #9.
    constraints::eraseElement(s, 2, 0);
    check(s.profiles.size() == 2 && s.profiles[0].chain.size() == 4 && s.profiles[1].chain.size() == 3,
          "erase last chain edge: two-edge chain is removed as a whole profile");
    check(idsOf(s) == std::vector<int>({1, 2, 3}) && s.constraints[2].a.contour == 0,
          "erase last chain edge: constraints referencing the removed contour (#9) are pruned, others intact");
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "erase last chain edge: remaining rectangle checks clean");

    // 4) Erase an edge of contour 0: 4 -> 3 edges, profile stays, constraints
    //    referring to contour 0 (#1,#2,#3) are pruned, nothing else to remap.
    constraints::eraseElement(s, 0, 0);
    check(s.profiles.size() == 2 && s.profiles[0].chain.size() == 3 && !s.profiles[0].closed() &&
              s.profiles[1].chain.size() == 3,
          "erase rect edge: contour 0 loses one edge and remains; contour 1 is preserved");
    check(s.constraints.empty(), "erase rect edge: constraints on contour 0 are pruned");
    check(constraints::check(s).ok(), "erase rect edge: sketch without constraints still checks clean");

    // 5) Erasing a 3-edge chain's edge leaves 2 edges; erasing one of those two
    //    removes the whole profile.
    constraints::eraseElement(s, 1, 0);
    check(s.profiles.size() == 2 && s.profiles[1].chain.size() == 2,
          "erase 3->2 edges: profile with two edges remains");
    constraints::eraseElement(s, 1, 0);
    check(s.profiles.size() == 1 && s.profiles[0].chain.size() == 3,
          "erase 2->1 edges: profile is removed instead of leaving a single edge");
    check(constraints::check(s).ok(), "erase chain: final single profile checks clean");

    // A profile that consists of a single edge (or an arc) is removed as a
    // whole when its only element is erased, together with its constraints.
    Sketch single = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({30, 0}, 2.0)});
    check(constraints::add(single, horizontal(0, 0)).id == 1 && constraints::add(single, coincident(0, 1, 1, 0)).ok(),
          "erase single edge: fixture constraints on single-edge profile and circle accepted");
    constraints::eraseElement(single, 0, 0);
    check(single.profiles.size() == 1 && single.profiles[0].radius == 2.0 && single.constraints.empty(),
          "erase single edge: one-edge profile is removed as a whole, its constraints pruned");
    check(constraints::check(single).ok(), "erase single edge: remaining circle checks clean");
    Sketch arcOnly = makeSketch({arcProfile(), segment({50, 0}, {60, 0})});
    check(constraints::add(arcOnly, horizontal(1, 0)).id == 1 && constraints::add(arcOnly, coincident(0, 1, 1, 0)).ok(),
          "erase arc: fixture arc + segment with horizontal and coincident constraints accepted");
    constraints::eraseElement(arcOnly, 0, 0);
    check(arcOnly.profiles.size() == 1 && arcOnly.profiles[0].chain.size() == 1 &&
              arcOnly.constraints.size() == 1 && arcOnly.constraints[0].id == 1 &&
              arcOnly.constraints[0].a.contour == 0,
          "erase arc: single-arc profile is removed as a whole, its coincident pruned, segment horizontal remapped to contour 0");
    check(constraints::check(arcOnly).ok(), "erase arc: remaining segment checks clean");

    // Out-of-range requests are ignored without modifying anything, and a
    // profile deleted at index 0 shifts every higher constraint reference.
    const Sketch untouched = s;
    constraints::eraseElement(s, 5, 0);
    constraints::eraseElement(s, 0, 9);
    constraints::eraseElement(s, -1, 0);
    checkNoSideEffects(untouched, s, "erase: invalid contour/edge requests are ignored");
    check(sameSketch(untouched, s), "erase: invalid requests keep sketch byte-identical");

    Sketch r = makeSketch({Profile::circle({0, 0}, 2.0), Profile::rectangle({10, 0}, {30, 10}),
                           segment({50, 0}, {60, 0})});
    check(constraints::add(r, horizontal(1, 0)).id == 1 && constraints::add(r, horizontal(2, 0)).id == 2,
          "erase shift fixture: constraints on contours 1 and 2 accepted");
    constraints::eraseElement(r, 0, 0);
    check(r.profiles.size() == 2 && r.profiles[0].chain.size() == 4 && r.profiles[1].chain.size() == 1,
          "erase shift: deleting the leading circle shifts rectangle and segment down");
    check(r.constraints.size() == 2 && r.constraints[0].a.contour == 0 && r.constraints[1].a.contour == 1,
          "erase shift: constraints on contours 1 and 2 are remapped to 0 and 1");
    check(constraints::violated(r).empty() && constraints::check(r).ok(),
          "erase shift: remapped constraints still act on their original profiles and check clean");
}

void testCirclesArcsAndChecks() {
    // --- circle: only point references (its center) and radius editing.
    Sketch c = makeSketch({Profile::circle({2, 3}, 5.0)});
    check(constraints::check(c).ok(), "circle: initial circle passes check");
    auto cr = constraints::editDimension(c, 0, 0, 7.5);
    check(cr.ok() && near(c.profiles[0].radius, 7.5) && nearUV(c.profiles[0].start, {2, 3}),
          "circle: radius edit 5 -> 7.5 works without constraints and keeps the center");
    check(constraints::check(c).ok(), "circle: resized circle passes check");
    auto cm = constraints::editPoint(c, 0, 0, {4, -1});
    check(cm.ok() && nearUV(c.profiles[0].start, {4, -1}) && near(c.profiles[0].radius, 7.5),
          "circle: center edit moves the center and keeps the radius");
    auto cbadEdge = constraints::editDimension(c, 0, 1, 9.0);
    check(cbadEdge.code == Code::InvalidReference, "circle: out-of-range dimension index is rejected");
    auto cneg = constraints::editDimension(c, 0, 0, -1.0);
    check(cneg.code == Code::InvalidReference, "circle: negative radius is rejected");
    check(constraints::check(c).ok(), "circle: circle remains valid after rejected edits");

    // Length/Horizontal/Vertical on a circle are rejected with clear messages.
    const Sketch circleBefore = c;
    auto circleLen = constraints::add(c, length(0, 0, 10.0));
    check(circleLen.code == Code::InvalidReference && contains(circleLen.message, "straight"),
          "circle: Length on a circle is rejected with a straight-segment message");
    auto circleH = constraints::add(c, horizontal(0, 0));
    check(circleH.code == Code::InvalidReference && contains(circleH.message, "Horizontal") &&
              contains(circleH.message, "straight"),
          "circle: Horizontal on a circle is rejected with a clear message");
    auto circleV = constraints::add(c, vertical(0, 0));
    check(circleV.code == Code::InvalidReference && contains(circleV.message, "straight"),
          "circle: Vertical on a circle is rejected with a clear message");
    checkNoSideEffects(circleBefore, c, "circle: rejected straight-edge constraints leave the circle unchanged");
    check(c.constraints.empty(), "circle: rejected constraints are not stored");

    // The circle center is a valid point reference for Coincident; dragging the
    // center carries the welded segment endpoint.
    Sketch weld = makeSketch({Profile::circle({0, 0}, 5.0), segment({3, 4}, {10, 4})});
    auto wc = constraints::add(weld, coincident(0, 0, 1, 0));
    check(wc.ok() && nearUV(vertexAt(weld, 0, 0), {1.5, 2}) && nearUV(vertexAt(weld, 1, 0), {1.5, 2}) &&
              near(weld.profiles[0].radius, 5.0),
          "circle: coincident merges the circle center with a segment endpoint (midpoint)");
    check(constraints::violated(weld).empty() && constraints::check(weld).ok(),
          "circle: welded circle + segment checks clean");
    auto wd = constraints::editPoint(weld, 0, 0, {0, 0});
    check(wd.ok() && nearUV(vertexAt(weld, 0, 0), {0, 0}) && nearUV(vertexAt(weld, 1, 0), {0, 0}),
          "circle: dragging the welded center moves the segment endpoint to preferred too");
    check(nearUV(vertexAt(weld, 1, 1), {10, 4}) && near(weld.profiles[0].radius, 5.0) &&
              constraints::violated(weld).empty() && constraints::check(weld).ok(),
          "circle: welded pair stays coincident after drag and the sketch checks clean");

    // Two circles welded by their centers: centers are valid point references
    // and the radii are preserved while the welded centers move together.
    Sketch rings = makeSketch({Profile::circle({0, 0}, 3.0), Profile::circle({10, 0}, 4.0)});
    auto ringWeld = constraints::add(rings, coincident(0, 0, 1, 0));
    check(ringWeld.ok() && nearUV(vertexAt(rings, 0, 0), {5, 0}) && nearUV(vertexAt(rings, 1, 0), {5, 0}) &&
              near(rings.profiles[0].radius, 3.0) && near(rings.profiles[1].radius, 4.0),
          "circle: coincident merges two circle centers at the midpoint and keeps both radii");
    check(constraints::violated(rings).empty() && constraints::check(rings).ok(),
          "circle: welded concentric circles check clean");
    auto ringDrag = constraints::editPoint(rings, 0, 0, {1, 2});
    check(ringDrag.ok() && nearUV(vertexAt(rings, 0, 0), {1, 2}) && nearUV(vertexAt(rings, 1, 0), {1, 2}) &&
              near(rings.profiles[0].radius, 3.0) && near(rings.profiles[1].radius, 4.0),
          "circle: dragging one welded center moves the other center with it");
    check(constraints::violated(rings).empty() && constraints::check(rings).ok(),
          "circle: welded concentric circles stay coincident after the drag");

    // --- arc: straight-edge constraints are rejected; arc radius editing works.
    Sketch arcs = makeSketch({arcProfile()});
    check(near(arcs.profiles[0].dimension(0), 5.0, 1e-9), "arc: semicircle fixture has radius 5");
    const Sketch arcsBefore = arcs;
    auto arcLen = constraints::add(arcs, length(0, 0, 20.0));
    check(arcLen.code == Code::InvalidReference && contains(arcLen.message, "arc") &&
              contains(arcLen.message, "straight"),
          "arc: Length on an arc is rejected with a clear message");
    auto arcH = constraints::add(arcs, horizontal(0, 0));
    check(arcH.code == Code::InvalidReference && contains(arcH.message, "arc"),
          "arc: Horizontal on an arc is rejected with a clear message");
    auto arcV = constraints::add(arcs, vertical(0, 0));
    check(arcV.code == Code::InvalidReference, "arc: Vertical on an arc is rejected");
    checkNoSideEffects(arcsBefore, arcs, "arc: rejected constraints leave the arc unchanged");

    auto arcRadius = constraints::editDimension(arcs, 0, 0, 8.0);
    check(arcRadius.ok() && near(arcs.profiles[0].dimension(0), 8.0, 1e-9),
          "arc: radius edit 5 -> 8 works without constraints");
    check(nearUV(arcs.profiles[0].start, {0, 0}) && nearUV(arcs.profiles[0].chain[0].end, {10, 0}),
          "arc: radius edit keeps the arc endpoints fixed");
    check(constraints::check(arcs).ok(), "arc: edited arc passes check");
    const Sketch arcEdited = arcs;
    auto tooSmall = constraints::editDimension(arcs, 0, 0, 4.0);
    check(tooSmall.code == Code::InvalidGeometry && !tooSmall.message.empty(),
          "arc: radius below half the chord is rejected as InvalidGeometry");
    checkNoSideEffects(arcEdited, arcs, "arc: failed radius edit leaves the sketch unchanged");
    check(constraints::check(arcs).ok(), "arc: arc still valid after rejected radius edit");

    // Arc endpoint may take part in Coincident; collapsing the arc is rejected.
    auto arcCollapse = constraints::editPoint(arcs, 0, 1, {0, 0});
    check(!arcCollapse.ok() && !arcCollapse.message.empty(), "arc: collapsing an endpoint onto the other is rejected");
    checkNoSideEffects(arcEdited, arcs, "arc: failed endpoint edit leaves the arc unchanged");

    Sketch welded = makeSketch({arcProfile(), segment({10, 2}, {20, 0})});
    auto weldArc = constraints::add(welded, coincident(0, 1, 1, 0));
    check(weldArc.ok() && nearUV(vertexAt(welded, 0, 1), {10, 1}) && nearUV(vertexAt(welded, 1, 0), {10, 1}),
          "arc: coincident merges an arc endpoint with a segment endpoint (midpoint)");
    check(welded.profiles[0].chain[0].through.has_value() && nearUV(*welded.profiles[0].chain[0].through, {5, 5}),
          "arc: coincident adjustment of the endpoint keeps the arc through point");
    check(constraints::violated(welded).empty() && constraints::check(welded).ok(),
          "arc: welded arc + segment checks clean");

    // Arc endpoint dragged while a horizontal constraint holds on the segment:
    // the pinned arc endpoint follows preferred and the segment's other endpoint
    // adjusts; the arc-through point stays put and the arc remains valid.
    Sketch arcDrag = makeSketch({arcProfile(), segment({10, 2}, {20, 2})});
    check(constraints::add(arcDrag, horizontal(1, 0)).ok(), "arc drag: horizontal on the segment accepted");
    auto arcMove = constraints::editPoint(arcDrag, 0, 1, {10, 6});
    check(arcMove.ok() && nearUV(vertexAt(arcDrag, 0, 1), {10, 6}),
          "arc drag: arc endpoint follows preferred while constrained");
    check(near(vertexAt(arcDrag, 0, 0).v, 0.0) && nearUV(*arcDrag.profiles[0].chain[0].through, {5, 5}),
          "arc drag: other arc endpoint and through point stay fixed");
    check(constraints::check(arcDrag).ok(), "arc drag: deformed arc still passes geometry validation");

    // --- check() and violated(): manual perturbation, tolerance and restore.
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    check(constraints::add(s, horizontal(0, 0)).id == 1 && constraints::add(s, length(0, 0, 40.0)).id == 2,
          "check: horizontal + length constraints accepted on a rectangle");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && constraints::check(s).message.empty(),
          "check: satisfied constraints return Ok with no involved ids");
    s.profiles[0].setVertex(1, {55, 3});
    const std::vector<int> bad = constraints::violated(s);
    check(bad.size() == 2 && hasId(bad, 1) && hasId(bad, 2),
          "violated: reports every constraint whose residual exceeds the tolerance");
    check(constraints::violated(s, 100.0).empty(), "violated: honours a custom larger tolerance");
    const auto badCheck = constraints::check(s);
    check(badCheck.code == Code::Conflict && hasId(badCheck.involved, 1) && hasId(badCheck.involved, 2) &&
              !badCheck.message.empty(),
          "check: unsatisfied constraints return Conflict with the offending ids");
    s.profiles[0].setVertex(1, {40, 0});
    check(constraints::violated(s).empty() && constraints::check(s).ok(),
          "check: restoring the geometry makes the sketch pass again");

    // Tolerance gate: satisfied within 1e-6, violated above it.
    Sketch gate = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
    check(constraints::add(gate, horizontal(0, 0)).ok(), "check tolerance: horizontal accepted on a rectangle");
    gate.profiles[0].setVertex(1, {40, 5e-7});
    check(constraints::violated(gate).empty() && constraints::check(gate).ok(),
          "check tolerance: residual 5e-7 is within the default 1e-6 tolerance");
    check(constraints::violated(gate, 1e-7).size() == 1 && hasId(constraints::violated(gate, 1e-7), 1),
          "violated tolerance: the same residual is reported under a tighter tolerance");
    gate.profiles[0].setVertex(1, {40, 2e-6});
    const auto gateCheck = constraints::check(gate);
    check(gateCheck.code == Code::Conflict && hasId(gateCheck.involved, 1),
          "check tolerance: residual 2e-6 exceeds the default tolerance and is reported as Conflict");
    gate.profiles[0].setVertex(1, {40, 0});
    check(constraints::violated(gate).empty() && constraints::check(gate).ok(),
          "check tolerance: restoring exact geometry passes check again");

    // --- invalid references in add: InvalidReference, nothing stored, no ids used.
    Sketch refs = makeSketch({Profile::rectangle({0, 0}, {10, 10})});
    const Sketch refsBefore = refs;
    auto badContourH = constraints::add(refs, horizontal(5, 0));
    check(badContourH.code == Code::InvalidReference && !badContourH.message.empty(),
          "invalid reference: horizontal on a missing contour is rejected");
    auto badEdgeH = constraints::add(refs, vertical(0, 9));
    check(badEdgeH.code == Code::InvalidReference, "invalid reference: edge index out of range is rejected");
    auto badEdgeNeg = constraints::add(refs, horizontal(0, -1));
    check(badEdgeNeg.code == Code::InvalidReference, "invalid reference: negative edge index is rejected");
    auto badVertex = constraints::add(refs, coincident(0, 0, 0, 7));
    check(badVertex.code == Code::InvalidReference, "invalid reference: vertex index out of range is rejected");
    auto badContourC = constraints::add(refs, coincident(3, 0, 0, 0));
    check(badContourC.code == Code::InvalidReference, "invalid reference: coincident contour out of range is rejected");
    auto badPointRef = horizontal(0, 0);
    badPointRef.a.vertex = 7;
    auto badPointRefResult = constraints::add(refs, badPointRef);
    check(badPointRefResult.code == Code::InvalidReference,
          "invalid reference: out-of-range a.vertex on a horizontal constraint is rejected");
    auto badNegativeVertex = horizontal(0, 0);
    badNegativeVertex.a.vertex = -2;
    auto badNegativeVertexResult = constraints::add(refs, badNegativeVertex);
    check(badNegativeVertexResult.code == Code::InvalidReference,
          "invalid reference: negative a.vertex on a horizontal constraint is rejected");
    auto badLength = constraints::add(refs, length(0, 0, -5.0));
    check(badLength.code == Code::InvalidReference, "invalid value: negative length is rejected");
    auto zeroLength = constraints::add(refs, length(0, 0, 0.0));
    check(zeroLength.code == Code::InvalidReference, "invalid value: zero length is rejected");
    auto nanLength = constraints::add(refs, length(0, 0, std::numeric_limits<double>::quiet_NaN()));
    check(nanLength.code == Code::InvalidReference, "invalid value: NaN length is rejected");
    auto infLength = constraints::add(refs, length(0, 0, std::numeric_limits<double>::infinity()));
    check(infLength.code == Code::InvalidReference, "invalid value: infinite length is rejected");
    checkNoSideEffects(refsBefore, refs, "invalid references: all rejected adds leave the sketch unchanged");
    check(refs.constraints.empty(), "invalid references: nothing was stored by rejected adds");
    auto firstValid = constraints::add(refs, horizontal(0, 0));
    check(firstValid.ok() && firstValid.id == 1, "invalid references: rejected adds do not consume ids");

    // --- structurally invalid constraint stored in the sketch.
    Sketch dangling = makeSketch({Profile::rectangle({0, 0}, {10, 10})});
    dangling.constraints.push_back(horizontal(2, 0, 1));
    const auto danglingCheck = constraints::check(dangling);
    check(danglingCheck.code == Code::InvalidReference && hasId(danglingCheck.involved, 1) &&
              !danglingCheck.message.empty(),
          "check: a constraint with an invalid reference returns InvalidReference with its id");
    const auto danglingViolated = constraints::violated(dangling);
    check(hasId(danglingViolated, 1), "violated: a constraint with an invalid reference counts as unsatisfied");

    Sketch trivial = makeSketch({Profile::rectangle({0, 0}, {10, 10})});
    trivial.constraints.push_back(coincident(0, 0, 0, 0, 1));
    const auto trivialCheck = constraints::check(trivial);
    check(trivialCheck.code == Code::InvalidReference && hasId(trivialCheck.involved, 1),
          "check: a self-coincident stored in the sketch returns InvalidReference with its id");

    // --- invalid geometry: zero-length edge.
    Sketch broken = makeSketch({Profile{UV{0, 0}, {Segment{UV{0, 0}, std::nullopt, std::nullopt}}, 0.0}});
    const auto brokenCheck = constraints::check(broken);
    check(brokenCheck.code == Code::InvalidGeometry && !brokenCheck.message.empty(),
          "check: degenerate zero-length edge returns InvalidGeometry");
    const auto brokenAdd = constraints::add(broken, horizontal(0, 0));
    check(!brokenAdd.ok(), "add: a constraint on a degenerate sketch is rejected");
    check(constraints::check(broken).code == Code::InvalidGeometry,
          "add: the degenerate sketch is left unchanged by the rejected add");

    // --- editPoint failure with constraints: invalid arc geometry rolls back.
    Sketch arcConstrained = makeSketch({arcProfile(), segment({20, 0}, {30, 0})});
    check(constraints::add(arcConstrained, horizontal(1, 0)).ok(), "edit rollback: horizontal on segment accepted");
    const Sketch arcConstrainedBefore = arcConstrained;
    auto badArcMove = constraints::editPoint(arcConstrained, 0, 1, {0, 0});
    check(badArcMove.code == Code::Conflict && !badArcMove.message.empty() && !badArcMove.involved.empty(),
          "editPoint: edit that collapses an arc is rejected as Conflict with involved ids");
    checkNoSideEffects(arcConstrainedBefore, arcConstrained, "editPoint: failed constrained edit rolls back completely");
    check(constraints::check(arcConstrained).ok(), "editPoint: sketch still checks clean after failed edit");
}

void testEllipseDegreesOfFreedom() {
    Profile oval;
    oval.start = {10, 20};
    oval.ellipse = Ellipse{8, 4, 0.3};
    Sketch bare = makeSketch({oval});
    bare.validate();
    const auto bareAnalysis = constraints::analyze(bare);
    check(bareAnalysis.variables == 5 && bareAnalysis.equations == 0 &&
              bareAnalysis.remainingDof == 5 && !bareAnalysis.overConstrained,
          "ellipse: bare ellipse has centre plus x/y/angle DOF (5 variables, remainingDof 5)");

    const auto movedBare = constraints::editPoint(bare, 0, 0, {30, 40});
    check(movedBare.ok() && nearUV(bare.profiles[0].start, {30, 40}) &&
              bare.profiles[0].ellipse->x == 8.0 && bare.profiles[0].ellipse->y == 4.0 &&
              bare.profiles[0].ellipse->angle == 0.3 && bare.profiles[0].chain.empty() &&
              bare.profiles[0].radius == 0.0 && constraints::check(bare).ok(),
          "ellipse: unconstrained editPoint moves centre and keeps semi-axes and angle");

    Sketch linked = makeSketch({oval, segment({0, 0}, {50, 0})});
    check(constraints::add(linked, coincident(0, 0, 1, 0)).ok(),
          "ellipse: centre Coincident with segment endpoint is accepted");
    const auto linkedAnalysis = constraints::analyze(linked);
    check(linkedAnalysis.variables == 9 && linkedAnalysis.rank == 2 &&
              linkedAnalysis.remainingDof == 7 && linkedAnalysis.remainingDof > 2 &&
              !linkedAnalysis.overConstrained,
          "ellipse: Coincident only pins centre, leaving 3 shape DOF plus 4 line/translation DOF");
    const auto movedLinked = constraints::editPoint(linked, 0, 0, {15, 25});
    const UV linkedCentre = linked.profiles[0].vertex(0);
    const UV linkedSegStart = linked.profiles[1].vertex(0);
    check(movedLinked.ok() && nearUV(linkedCentre, {15, 25}) &&
              nearUV(linkedCentre, linkedSegStart) &&
              near(linked.profiles[0].ellipse->x, 8.0) &&
              near(linked.profiles[0].ellipse->y, 4.0) &&
              near(linked.profiles[0].ellipse->angle, 0.3) && constraints::check(linked).ok(),
          "ellipse: constrained editPoint moves shared centre while keeping ellipse x/y/angle");

    const Sketch beforeBadDimension = linked;
    const auto badDim = constraints::editDimension(linked, 0, 0, 12.0);
    check(badDim.code == Code::InvalidReference && contains(badDim.message, "Ellipse") &&
              !contains(badDim.message, "out of range"),
          "ellipse: editDimension reports a clear ellipse message instead of edge out-of-range");
    checkNoSideEffects(beforeBadDimension, linked, "ellipse: rejected editDimension leaves sketch unchanged");

    const Sketch beforeConflict = linked;
    const auto impossible = constraints::add(linked, coincident(0, 0, 1, 1));
    check(!impossible.ok() && constraints::analyze(linked).remainingDof >= 3,
          "ellipse: conflicting second centre Coincident is rejected without dropping shape DOF");
    checkNoSideEffects(beforeConflict, linked, "ellipse: rejected Coincident leaves ellipse unchanged");
}

void testMidpointBlameAndAnalysisFailure() {
    Sketch s = makeSketch({segment({-10, 20}, {10, 20}),
                           polyline({{-5, 10}, {-2.5, 10}, {0, 20}, {20, 25}}),
                           Profile::circle({30, 30}, 4)});
    const auto h = constraints::add(s, horizontal(1, 0));
    check(h.ok(), "midpoint blame setup adds Horizontal on edge touching v0/v1");
    Constraint mid;
    mid.kind = ConstraintKind::Midpoint;
    mid.a = PointRef{0, 0};
    mid.edge = 0;
    mid.b = PointRef{1, 2};
    const auto m = constraints::add(s, mid);
    check(m.ok(), "midpoint blame setup adds Midpoint targeting b.vertex=2");
    Constraint rad;
    rad.kind = ConstraintKind::Radius;
    rad.a = PointRef{2, 0};
    rad.value = 5.0;
    const auto r = constraints::add(s, rad);
    check(r.ok(), "midpoint blame setup adds Radius on circle centre");

    const auto at2 = constraints::detail::constraintsTouchingVertex(s, 1, 2);
    check(hasId(at2, m.id) && !hasId(at2, h.id),
          "P2-6 blame: b.vertex=2 Midpoint is blamed on v2 and Horizontal on v0/v1 is not");
    const auto at0 = constraints::detail::constraintsTouchingVertex(s, 1, 0);
    check(hasId(at0, h.id) && !hasId(at0, m.id),
          "P2-6 blame: v0 receives Horizontal but not a Midpoint targeting b.vertex=2");
    const auto at1 = constraints::detail::constraintsTouchingVertex(s, 1, 1);
    check(hasId(at1, h.id) && !hasId(at1, m.id),
          "P2-6 blame: v1 receives Horizontal but not a Midpoint targeting b.vertex=2");
    const auto circleCentre = constraints::detail::constraintsTouchingVertex(s, 2, 0);
    check(hasId(circleCentre, r.id),
          "P2-6 blame: circle Radius ref still matches exposed centre vertex 0");

    const auto failed = constraints::detail::failedAnalysis(
        constraints::Analysis{20, 10, 7, 13, true, {m.id}});
    check(failed.analysisFailed && failed.variables == 20 && failed.equations == 10 &&
              failed.rank == 0 && failed.remainingDof == 0 && !failed.overConstrained &&
              failed.violated.empty(),
          "P2-8 failedAnalysis marks failure and zeroes partial rank/remainingDof flags");
    const auto normal = constraints::analyze(s);
    check(!normal.analysisFailed && !normal.overConstrained,
          "P2-8 analyze reports analysisFailed=false for a satisfiable sketch");
}

void expectSameAnalysis(const constraints::Analysis& split, const constraints::Analysis& dense,
                        const std::string& label) {
    check(split.variables == dense.variables && split.equations == dense.equations &&
              split.rank == dense.rank && split.remainingDof == dense.remainingDof &&
              split.overConstrained == dense.overConstrained &&
              split.violated == dense.violated &&
              split.analysisFailed == dense.analysisFailed,
          label + " matches dense rank reference");
}

void compareBoth(const Sketch& s, const std::string& label,
                 double tolerance = 1e-6) {
    expectSameAnalysis(constraints::analyze(s, tolerance),
                       constraints::detail::analyzeDense(s, tolerance), label);
}

Constraint makeRandomConstraint(std::mt19937& rng, const Sketch& s, int id) {
    static const ConstraintKind kinds[] = {
        ConstraintKind::Coincident,  ConstraintKind::Horizontal, ConstraintKind::Vertical,
        ConstraintKind::Length,      ConstraintKind::Parallel,   ConstraintKind::Perpendicular,
        ConstraintKind::EqualLength, ConstraintKind::Concentric, ConstraintKind::Tangent,
        ConstraintKind::Angle,       ConstraintKind::Radius,     ConstraintKind::Midpoint,
        ConstraintKind::Symmetry};
    std::uniform_int_distribution<size_t> kindPick(0, std::size(kinds) - 1);
    auto vertexIndex = [&](int contour) {
        if (contour < 0 || contour >= static_cast<int>(s.profiles.size())) return 0;
        const size_t count = s.profiles[static_cast<size_t>(contour)].vertexCount();
        return count ? static_cast<int>(rng() % count) : 0;
    };
    auto edgeIndex = [&](int contour) {
        if (contour < 0 || contour >= static_cast<int>(s.profiles.size())) return 0;
        const size_t count = s.profiles[static_cast<size_t>(contour)].chain.size();
        return count ? static_cast<int>(rng() % count) : 0;
    };
    std::uniform_int_distribution<int> contourPick(0, static_cast<int>(s.profiles.size()));
    Constraint c;
    c.id = id;
    c.kind = kinds[kindPick(rng)];
    c.a.contour = contourPick(rng);
    c.b.contour = contourPick(rng);
    c.a.vertex = vertexIndex(c.a.contour);
    c.b.vertex = vertexIndex(c.b.contour);
    c.edge = edgeIndex(c.a.contour);
    c.edgeB = edgeIndex(c.b.contour);
    std::uniform_real_distribution<double> lengthDist(3.0, 40.0);
    std::uniform_real_distribution<double> angleDist(20.0, 150.0);
    c.value = c.kind == ConstraintKind::Angle ? angleDist(rng) : lengthDist(rng);
    return c;
}

void testConnectedComponentRankEquivalence() {
    compareBoth(Sketch{}, "P2-1 empty sketch");

    Profile oval;
    oval.start = {140, 30};
    oval.ellipse = Ellipse{9, 4, 0.4};
    Profile pointOnly;
    pointOnly.start = {210, 15};
    pointOnly.standalonePoint = true;

    Sketch islands = makeSketch({Profile::rectangle({0, 0}, {40, 20}),
                                 segment({300, 0}, {330, 12}),
                                 Profile::circle({600, 0}, 10),
                                 Profile::circle({615, 0}, 8),
                                 oval, pointOnly});
    Sketch bridged = islands;
    bridged.constraints.push_back(horizontal(0, 0, 1));
    bridged.constraints.push_back(vertical(0, 1, 2));
    Constraint len;
    len.id = 3;
    len.kind = ConstraintKind::Length;
    len.a = PointRef{1, 0};
    len.edge = 0;
    len.value = 32.0;
    bridged.constraints.push_back(len);
    Constraint concentric;
    concentric.id = 4;
    concentric.kind = ConstraintKind::Concentric;
    concentric.a = PointRef{2, 0};
    concentric.b = PointRef{3, 0};
    bridged.constraints.push_back(concentric);
    Constraint radius;
    radius.id = 5;
    radius.kind = ConstraintKind::Radius;
    radius.a = PointRef{3, 0};
    radius.value = 8.0;
    bridged.constraints.push_back(radius);
    // Unsatisfied and invalid-reference constraints both exercise violated ids.
    Constraint unsatisfied = len;
    unsatisfied.id = 6;
    unsatisfied.value = 95.0;
    bridged.constraints.push_back(unsatisfied);
    Constraint invalidRef = horizontal(99, 0, 7);
    bridged.constraints.push_back(invalidRef);
    compareBoth(bridged, "P2-1 multi-island mixed constraints", 1e-6);
    compareBoth(bridged, "P2-1 negative tolerance fallback", -3.0);
    compareBoth(bridged, "P2-1 NaN tolerance fallback",
                std::numeric_limits<double>::quiet_NaN());

    // Bridge two formerly separate islands with cross-contour constraints so a
    // single connected component spans multiple profiles.
    Sketch cross = makeSketch({segment({0, 0}, {20, 5}), segment({500, 100}, {530, 100}),
                               Profile::circle({900, 50}, 6), Profile::circle({920, 50}, 6)});
    cross.constraints.push_back(coincident(0, 1, 1, 0, 1));
    cross.constraints.push_back(horizontal(1, 0, 2));
    Constraint tangent;
    tangent.id = 3;
    tangent.kind = ConstraintKind::Tangent;
    tangent.a = PointRef{0, 0};
    tangent.edge = 0;
    tangent.b = PointRef{2, 0};
    cross.constraints.push_back(tangent);
    Constraint angle;
    angle.id = 4;
    angle.kind = ConstraintKind::Angle;
    angle.a = PointRef{0, 0};
    angle.edge = 0;
    angle.b = PointRef{1, 0};
    angle.edgeB = 0;
    angle.value = 30.0;
    cross.constraints.push_back(angle);
    compareBoth(cross, "P2-1 bridged cross-island chain");

    std::mt19937 rng(20261224);
    int nonTrivialIslands = 0;
    int mismatches = 0;
    for (int iter = 0; iter < 300; ++iter) {
        Sketch s;
        s.id = 1;
        s.name = L"component-rank-fuzz";
        s.plane = Plane::base(0);
        std::uniform_int_distribution<int> profileCountDist(2, 7);
        const int profileCount = profileCountDist(rng);
        std::uniform_real_distribution<double> jitter(-18.0, 18.0);
        for (int p = 0; p < profileCount; ++p) {
            const double base = static_cast<double>(p) * 220.0;
            const int shape = static_cast<int>(rng() % 5);
            Profile prof;
            if (shape == 0) {
                prof = segment({base + jitter(rng), jitter(rng)},
                               {base + 25.0 + jitter(rng), 10.0 + jitter(rng)});
            } else if (shape == 1) {
                prof = polyline({{base, 0}, {base + 20.0, 5.0}, {base + 18.0, 22.0},
                                 {base - 4.0, 15.0}});
            } else if (shape == 2) {
                prof = Profile::circle({base, jitter(rng)}, 5.0 + std::abs(jitter(rng)));
            } else if (shape == 3) {
                prof.start = {base, jitter(rng)};
                prof.ellipse = Ellipse{6.0 + std::abs(jitter(rng)), 3.0 + std::abs(jitter(rng) / 3.0),
                                      jitter(rng) * 0.05};
            } else {
                prof = Profile::rectangle({base, jitter(rng)}, {base + 30.0, 16.0 + jitter(rng)});
            }
            s.profiles.push_back(prof);
        }
        std::uniform_int_distribution<int> constraintCountDist(0, 18);
        const int constraintCount = constraintCountDist(rng);
        for (int k = 0; k < constraintCount; ++k)
            s.constraints.push_back(makeRandomConstraint(rng, s, 100 + k));
        const auto split = constraints::analyze(s);
        const auto dense = constraints::detail::analyzeDense(s);
        const bool same = split.variables == dense.variables &&
                          split.equations == dense.equations && split.rank == dense.rank &&
                          split.remainingDof == dense.remainingDof &&
                          split.overConstrained == dense.overConstrained &&
                          split.violated == dense.violated &&
                          split.analysisFailed == dense.analysisFailed;
        if (!same) {
            ++mismatches;
            std::cerr << "component mismatch iter=" << iter
                      << " vars " << split.variables << "/" << dense.variables
                      << " eq " << split.equations << "/" << dense.equations
                      << " rank " << split.rank << "/" << dense.rank
                      << " remaining " << split.remainingDof << "/" << dense.remainingDof
                      << " over " << split.overConstrained << "/" << dense.overConstrained
                      << std::endl;
        }
        if (s.profiles.size() >= 3 && !s.constraints.empty() && dense.rank >= 3)
            ++nonTrivialIslands;
    }
    check(mismatches == 0,
          "P2-1 300 randomized multi-island sketches match dense analyze rank/DOF/flags");
    check(nonTrivialIslands >= 100,
          "P2-1 fuzz corpus covers enough non-trivial rank cases (got " +
              std::to_string(nonTrivialIslands) + ")");
}

}  // namespace

void verifyConstraints() {
    testMetadata();
    testRectangleAndEdits();
    testUnderConstrained();
    testCoincident();
    testConflictsAndRollback();
    testEraseElement();
    testCirclesArcsAndChecks();
    testEllipseDegreesOfFreedom();
    testMidpointBlameAndAnalysisFailure();
    testConnectedComponentRankEquivalence();
}
