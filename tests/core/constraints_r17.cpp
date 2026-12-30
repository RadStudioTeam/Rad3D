// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// R17 constraint solver verification: Parallel / Perpendicular / EqualLength /
// Concentric / Tangent / Angle / Radius, circle radius variables and the
// remaining-DOF diagnostics (analyze).
#include <rad3d/constraints.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace rad3d;
using rad3d::constraints::Analysis;
using rad3d::constraints::Code;

namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;

int passed = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
    ++passed;
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double eps = 1e-6) { return std::abs(a - b) <= eps; }
bool nearUV(UV a, UV b, double eps = 1e-6) { return near(a.u, b.u, eps) && near(a.v, b.v, eps); }
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
bool hasId(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// ---------------------------------------------------------------------------
// Fixtures and builders
// ---------------------------------------------------------------------------

Sketch makeSketch(std::initializer_list<Profile> profiles) {
    Sketch s;
    s.id = 1;
    s.name = L"constraints_r17";
    s.plane = Plane::base(0);
    for (const auto& profile : profiles) s.profiles.push_back(profile);
    return s;
}

Profile polyline(std::initializer_list<UV> points) {
    Profile profile;
    auto it = points.begin();
    profile.start = *it++;
    for (; it != points.end(); ++it) profile.chain.push_back(Segment{*it, std::nullopt, std::nullopt});
    return profile;
}

Profile segment(UV a, UV b) { return polyline({a, b}); }

// Semicircle from a to b passing through `through`, radius 5 for the default
// fixture (0,0)-(10,0) through (5,5).
Profile arcProfileAt(UV a, UV b, UV through) {
    return Profile{a, {Segment{b, through, std::nullopt}}, 0.0};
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
Constraint makeTwoEdge(ConstraintKind kind, int ca, int ea, int cb, int eb, double value, int id) {
    Constraint c;
    c.id = id;
    c.kind = kind;
    c.a = PointRef{ca, 0};
    c.b = PointRef{cb, 0};
    c.edge = ea;
    c.edgeB = eb;
    c.value = value;
    return c;
}
Constraint parallel(int ca, int ea, int cb, int eb, int id = 0) {
    return makeTwoEdge(ConstraintKind::Parallel, ca, ea, cb, eb, 0.0, id);
}
Constraint perpendicular(int ca, int ea, int cb, int eb, int id = 0) {
    return makeTwoEdge(ConstraintKind::Perpendicular, ca, ea, cb, eb, 0.0, id);
}
Constraint equalLength(int ca, int ea, int cb, int eb, int id = 0) {
    return makeTwoEdge(ConstraintKind::EqualLength, ca, ea, cb, eb, 0.0, id);
}
Constraint angle(int ca, int ea, int cb, int eb, double degrees, int id = 0) {
    return makeTwoEdge(ConstraintKind::Angle, ca, ea, cb, eb, degrees, id);
}
Constraint radius(int contour, double value, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Radius;
    c.a = PointRef{contour, 0};
    c.value = value;
    return c;
}
Constraint concentric(int ca, int cb, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Concentric;
    c.a = PointRef{ca, 0};
    c.b = PointRef{cb, 0};
    return c;
}
Constraint tangentLineCircle(int lineContour, int lineEdge, int circleContour, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Tangent;
    c.a = PointRef{lineContour, 0};
    c.b = PointRef{circleContour, 0};
    c.edge = lineEdge;
    return c;
}
Constraint tangentCircles(int ca, int cb, int id = 0) {
    Constraint c;
    c.id = id;
    c.kind = ConstraintKind::Tangent;
    c.a = PointRef{ca, 0};
    c.b = PointRef{cb, 0};
    return c;
}

// ---------------------------------------------------------------------------
// Geometry inspection helpers
// ---------------------------------------------------------------------------

UV vertexAt(const Sketch& sketch, int contour, int vertex) {
    return sketch.profiles[static_cast<size_t>(contour)].vertex(static_cast<size_t>(vertex));
}

UV centerOf(const Sketch& sketch, int contour) { return vertexAt(sketch, contour, 0); }

UV edgeVector(const Sketch& sketch, int contour, int edge) {
    const Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
    const UV a = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), false));
    const UV b = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), true));
    return UV{b.u - a.u, b.v - a.v};
}

UV edgeMidpoint(const Sketch& sketch, int contour, int edge) {
    const Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
    const UV a = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), false));
    const UV b = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), true));
    return UV{(a.u + b.u) / 2.0, (a.v + b.v) / 2.0};
}

double edgeLength(const Sketch& sketch, int contour, int edge) {
    const UV d = edgeVector(sketch, contour, edge);
    return std::hypot(d.u, d.v);
}

double normalizedCross(const Sketch& sketch, int ca, int ea, int cb, int eb) {
    const UV d1 = edgeVector(sketch, ca, ea), d2 = edgeVector(sketch, cb, eb);
    const double l1 = std::hypot(d1.u, d1.v), l2 = std::hypot(d2.u, d2.v);
    if (!(l1 > 0.0) || !(l2 > 0.0)) return 1.0;
    return (d1.u * d2.v - d1.v * d2.u) / (l1 * l2);
}

double normalizedDot(const Sketch& sketch, int ca, int ea, int cb, int eb) {
    const UV d1 = edgeVector(sketch, ca, ea), d2 = edgeVector(sketch, cb, eb);
    const double l1 = std::hypot(d1.u, d1.v), l2 = std::hypot(d2.u, d2.v);
    if (!(l1 > 0.0) || !(l2 > 0.0)) return 1.0;
    return (d1.u * d2.u + d1.v * d2.v) / (l1 * l2);
}

double angleBetweenDeg(const Sketch& sketch, int ca, int ea, int cb, int eb) {
    const double c = std::clamp(normalizedDot(sketch, ca, ea, cb, eb), -1.0, 1.0);
    return std::acos(c) * 180.0 / kPi;
}

double directionDeg(const Sketch& sketch, int contour, int edge) {
    const UV d = edgeVector(sketch, contour, edge);
    return std::atan2(d.v, d.u) * 180.0 / kPi;
}

// Distance from a point to the infinite line supporting a straight edge.
double distanceToLine(const Sketch& sketch, int contour, int edge, UV point) {
    const Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
    const UV a = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), false));
    const UV b = profile.vertex(profile.vertexFromPoint(static_cast<size_t>(edge), true));
    const double dx = b.u - a.u, dy = b.v - a.v;
    const double length = std::hypot(dx, dy);
    if (!(length > 0.0)) return std::numeric_limits<double>::infinity();
    return std::abs(dx * (point.v - a.v) - dy * (point.u - a.u)) / length;
}

std::vector<int> idsOf(const Sketch& sketch) {
    std::vector<int> ids;
    for (const auto& constraint : sketch.constraints) ids.push_back(constraint.id);
    return ids;
}

// Exact structural comparison used to prove that failed / duplicate operations
// leave the sketch byte-for-byte unchanged.
bool sameSketch(const Sketch& a, const Sketch& b) {
    if (a.id != b.id || a.name != b.name || a.visible != b.visible) return false;
    if (a.profiles.size() != b.profiles.size() || a.constraints.size() != b.constraints.size()) return false;
    for (size_t i = 0; i < a.profiles.size(); ++i) {
        const Profile& p = a.profiles[i];
        const Profile& q = b.profiles[i];
        if (p.start.u != q.start.u || p.start.v != q.start.v || p.radius != q.radius ||
            p.chain.size() != q.chain.size())
            return false;
        for (size_t e = 0; e < p.chain.size(); ++e) {
            const Segment& x = p.chain[e];
            const Segment& y = q.chain[e];
            if (x.end.u != y.end.u || x.end.v != y.end.v) return false;
            if (x.through.has_value() != y.through.has_value()) return false;
            if (x.through && (x.through->u != y.through->u || x.through->v != y.through->v)) return false;
            if (x.restart.has_value() != y.restart.has_value()) return false;
            if (x.restart && (x.restart->u != y.restart->u || x.restart->v != y.restart->v)) return false;
        }
    }
    for (size_t i = 0; i < a.constraints.size(); ++i) {
        const Constraint& x = a.constraints[i];
        const Constraint& y = b.constraints[i];
        if (x.id != y.id || x.kind != y.kind || x.a.contour != y.a.contour || x.a.vertex != y.a.vertex ||
            x.b.contour != y.b.contour || x.b.vertex != y.b.vertex || x.edge != y.edge || x.edgeB != y.edgeB ||
            x.value != y.value)
            return false;
    }
    return true;
}

void checkNoSideEffects(const Sketch& before, const Sketch& after, const std::string& what) {
    check(sameSketch(before, after), what);
}

bool validates(const Sketch& sketch) {
    try {
        sketch.validate();
        return true;
    } catch (...) {
        return false;
    }
}

void expectInvalid(Sketch& sketch, const Constraint& constraint, const std::string& what) {
    const Sketch before = sketch;
    const auto result = constraints::add(sketch, constraint);
    check(result.code == Code::InvalidReference || result.code == Code::InvalidGeometry,
          what + ": rejected as InvalidReference/InvalidGeometry");
    check(!result.message.empty(), what + ": carries a message");
    check(result.id == 0, what + ": does not return an id");
    check(sameSketch(before, sketch), what + ": sketch unchanged");
}

std::string analysisText(const Analysis& a) {
    std::string violatedText;
    for (size_t i = 0; i < a.violated.size(); ++i) {
        if (i) violatedText += ",";
        violatedText += std::to_string(a.violated[i]);
    }
    return "variables=" + std::to_string(a.variables) + " equations=" + std::to_string(a.equations) +
           " rank=" + std::to_string(a.rank) + " remainingDof=" + std::to_string(a.remainingDof) +
           " overConstrained=" + (a.overConstrained ? "true" : "false") + " violated=[" + violatedText + "]";
}

void checkAnalysis(const Analysis& a, int variables, int equations, int rank, int remainingDof,
                   bool overConstrained, const std::string& what) {
    const bool ok = a.variables == variables && a.equations == equations && a.rank == rank &&
                    a.remainingDof == remainingDof && a.overConstrained == overConstrained;
    check(ok, what + " (" + analysisText(a) + ")");
}

// ---------------------------------------------------------------------------
// Metadata: kindName + describe
// ---------------------------------------------------------------------------

void testMetadataR17() {
    check(std::wstring(constraints::kindName(ConstraintKind::Coincident)) == L"重合", "kindName: Coincident is 重合");
    check(std::wstring(constraints::kindName(ConstraintKind::Horizontal)) == L"水平", "kindName: Horizontal is 水平");
    check(std::wstring(constraints::kindName(ConstraintKind::Vertical)) == L"竖直", "kindName: Vertical is 竖直");
    check(std::wstring(constraints::kindName(ConstraintKind::Length)) == L"固定长度", "kindName: Length is 固定长度");
    check(std::wstring(constraints::kindName(ConstraintKind::Parallel)) == L"平行", "kindName: Parallel is 平行");
    check(std::wstring(constraints::kindName(ConstraintKind::Perpendicular)) == L"垂直",
          "kindName: Perpendicular is 垂直");
    check(std::wstring(constraints::kindName(ConstraintKind::EqualLength)) == L"等长",
          "kindName: EqualLength is 等长");
    check(std::wstring(constraints::kindName(ConstraintKind::Concentric)) == L"同心",
          "kindName: Concentric is 同心");
    check(std::wstring(constraints::kindName(ConstraintKind::Tangent)) == L"相切", "kindName: Tangent is 相切");
    check(std::wstring(constraints::kindName(ConstraintKind::Angle)) == L"角度", "kindName: Angle is 角度");
    check(std::wstring(constraints::kindName(ConstraintKind::Radius)) == L"半径", "kindName: Radius is 半径");

    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8}), Profile::circle({20, 0}, 5.0),
                           Profile::circle({30, 0}, 3.0)});

    const std::string parallelText = constraints::describe(s, parallel(0, 0, 1, 0, 11));
    check(contains(parallelText, "#11") && contains(parallelText, "Parallel") &&
              contains(parallelText, "contour 0") && contains(parallelText, "edge 0") &&
              contains(parallelText, "contour 1") && contains(parallelText, "edge 0"),
          "describe: Parallel shows id, type and both contour/edge references");
    const std::string perpendicularText = constraints::describe(s, perpendicular(1, 0, 0, 0, 12));
    check(contains(perpendicularText, "#12") && contains(perpendicularText, "Perpendicular") &&
              contains(perpendicularText, "contour 1") && contains(perpendicularText, "edge 0"),
          "describe: Perpendicular shows id, type and both references");
    const std::string equalText = constraints::describe(s, equalLength(0, 0, 1, 0, 13));
    check(contains(equalText, "#13") && contains(equalText, "EqualLength") && contains(equalText, "edge 0") &&
              contains(equalText, "contour 1"),
          "describe: EqualLength shows id, type and both references");
    const std::string angleText = constraints::describe(s, angle(0, 0, 1, 0, 60.5, 14));
    check(contains(angleText, "#14") && contains(angleText, "Angle") && contains(angleText, "60.5") &&
              contains(angleText, "deg") && contains(angleText, "contour 1"),
          "describe: Angle shows id, type, references and degrees");
    const std::string radiusText = constraints::describe(s, radius(2, 7.5, 15));
    check(contains(radiusText, "#15") && contains(radiusText, "Radius") && contains(radiusText, "contour 2") &&
              contains(radiusText, "7.5") && contains(radiusText, "mm"),
          "describe: Radius shows id, type, contour and target radius");
    const std::string concentricText = constraints::describe(s, concentric(2, 3, 16));
    check(contains(concentricText, "#16") && contains(concentricText, "Concentric") &&
              contains(concentricText, "contour 2") && contains(concentricText, "contour 3"),
          "describe: Concentric shows id, type and both circles");
    const std::string tangentLineText = constraints::describe(s, tangentLineCircle(0, 0, 2, 17));
    check(contains(tangentLineText, "#17") && contains(tangentLineText, "Tangent") &&
              contains(tangentLineText, "contour 0") && contains(tangentLineText, "edge 0") &&
              contains(tangentLineText, "circle contour 2"),
          "describe: line-circle Tangent shows the line edge and the circle");
    const std::string tangentCirclesText = constraints::describe(s, tangentCircles(2, 3, 18));
    check(contains(tangentCirclesText, "#18") && contains(tangentCirclesText, "Tangent") &&
              contains(tangentCirclesText, "circle contour 2") && contains(tangentCirclesText, "circle contour 3") &&
              contains(tangentCirclesText, "external"),
          "describe: circle-circle Tangent shows both circles and external tangency");

    const std::string junkTangent = constraints::describe(Sketch{}, tangentCircles(-5, 99, 19));
    check(!junkTangent.empty() && contains(junkTangent, "#19") && contains(junkTangent, "Tangent"),
          "describe: tolerates out-of-range Tangent references without throwing");
    const std::string junkRadius = constraints::describe(Sketch{}, radius(-1, -2.0, 20));
    check(!junkRadius.empty() && contains(junkRadius, "#20") && contains(junkRadius, "Radius"),
          "describe: tolerates an invalid Radius reference without throwing");
    const std::string reverseText = constraints::describe(s, tangentLineCircle(2, 0, 0, 21));
    check(!reverseText.empty() && contains(reverseText, "#21") && contains(reverseText, "Tangent"),
          "describe: tolerates a reverse circle/line Tangent record without throwing");
}

// ---------------------------------------------------------------------------
// Parallel / Perpendicular
// ---------------------------------------------------------------------------

void testParallelAndPerpendicular() {
    // --- Parallel on two initially non-parallel, non-perpendicular segments.
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 10})});
    check(validates(s), "parallel fixture: initial geometry validates");
    auto r = constraints::add(s, parallel(0, 0, 1, 0));
    check(r.ok() && r.id == 1 && r.involved.empty() && r.message.empty(),
          "parallel: add returns Ok with the first id");
    check(std::abs(normalizedCross(s, 0, 0, 1, 0)) <= 1e-7,
          "parallel: two non-parallel segments are projected until their directions are parallel");
    check(nearUV(edgeMidpoint(s, 0, 0), {5, 0}, 1e-5) && nearUV(edgeMidpoint(s, 1, 0), {5, 7.5}, 1e-5),
          "parallel: projection keeps both segment midpoints fixed");
    check(std::abs(normalizedCross(s, 0, 0, 1, 0)) <= 1e-8,
          "parallel: the accepted configuration satisfies the equation to solver precision");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && constraints::check(s).message.empty(),
          "parallel: violated() is empty and check() passes");
    check(validates(s), "parallel: Sketch::validate accepts the constrained sketch");
    check(contains(constraints::describe(s, s.constraints[0]), "Parallel") &&
              std::wstring(constraints::kindName(s.constraints[0].kind)) == L"平行",
          "parallel: stored constraint describes as Parallel / 平行");

    // Duplicate detection: same pair, reversed pair order.
    const Sketch parallelState = s;
    auto dupSame = constraints::add(s, parallel(0, 0, 1, 0));
    check(dupSame.code == Code::Duplicate && hasId(dupSame.involved, 1) && !dupSame.message.empty(),
          "parallel duplicate: same pair is Duplicate and names the existing id");
    auto dupReversed = constraints::add(s, parallel(1, 0, 0, 0));
    check(dupReversed.code == Code::Duplicate && hasId(dupReversed.involved, 1),
          "parallel duplicate: reversed pair order is treated as the same constraint");
    check(s.constraints.size() == 1, "parallel duplicate: no constraint was added");
    checkNoSideEffects(parallelState, s, "parallel duplicate: attempts leave geometry and constraints unchanged");

    // Adding Parallel to two perpendicular lines must not stall at the
    // stationary point of a sin(angle) residual.
    Sketch ortho = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {0, 15})});
    auto orthoResult = constraints::add(ortho, parallel(0, 0, 1, 0));
    check(orthoResult.ok() && orthoResult.id == 1, "parallel: two perpendicular segments are accepted");
    check(std::abs(normalizedCross(ortho, 0, 0, 1, 0)) <= 1e-6,
          "parallel: perpendicular input is rotated away from the 90 degree stationary point");
    check(constraints::check(ortho).ok() && validates(ortho),
          "parallel: the rotated perpendicular pair checks clean and validates");

    // A separate pair is not a duplicate of the first one.
    Sketch two = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8}), segment({20, 0}, {30, 4})});
    check(constraints::add(two, parallel(0, 0, 1, 0)).id == 1, "parallel: first pair accepted as #1");
    auto second = constraints::add(two, parallel(1, 0, 2, 0));
    check(second.ok() && second.id == 2, "parallel: a different edge pair is a new constraint, not a duplicate");
    check(std::abs(normalizedCross(two, 0, 0, 1, 0)) <= 1e-6 &&
              std::abs(normalizedCross(two, 1, 0, 2, 0)) <= 1e-6 && constraints::check(two).ok(),
          "parallel: two parallel constraints on a three-segment chain are both satisfied");

    // --- Perpendicular on two initially parallel segments.
    Sketch t = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
    auto tr = constraints::add(t, perpendicular(0, 0, 1, 0));
    check(tr.ok() && tr.id == 1, "perpendicular: add accepted with id 1");
    check(std::abs(normalizedDot(t, 0, 0, 1, 0)) <= 1e-7,
          "perpendicular: two parallel segments are projected until their directions are perpendicular");
    check(nearUV(edgeMidpoint(t, 0, 0), {5, 0}, 1e-5) && nearUV(edgeMidpoint(t, 1, 0), {5, 5}, 1e-5),
          "perpendicular: both segment midpoints stay fixed");
    check(constraints::violated(t).empty() && constraints::check(t).ok() && validates(t),
          "perpendicular: violated() empty, check() passes and validate() accepts");
    auto dupPerp = constraints::add(t, perpendicular(1, 0, 0, 0));
    check(dupPerp.code == Code::Duplicate && hasId(dupPerp.involved, 1),
          "perpendicular duplicate: reversed edge pair is Duplicate with the existing id");

    // Already-perpendicular geometry is accepted without moving it.
    Sketch already = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {0, 15})});
    auto alreadyResult = constraints::add(already, perpendicular(0, 0, 1, 0));
    check(alreadyResult.ok() && nearUV(vertexAt(already, 0, 0), {0, 0}) &&
              nearUV(vertexAt(already, 0, 1), {10, 0}) && nearUV(vertexAt(already, 1, 0), {0, 5}) &&
              nearUV(vertexAt(already, 1, 1), {0, 15}),
          "perpendicular: an already perpendicular pair is accepted without moving geometry");
    check(constraints::check(already).ok(), "perpendicular: unchanged accepted sketch checks clean");

    // Perpendicular and Parallel on the same pair cannot both hold.
    Sketch c = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8})});
    check(constraints::add(c, parallel(0, 0, 1, 0)).id == 1, "parallel+perpendicular: parallel accepted as #1");
    const Sketch cBefore = c;
    auto conflict = constraints::add(c, perpendicular(0, 0, 1, 0));
    check(conflict.code == Code::Conflict && conflict.id == 0 && !conflict.message.empty(),
          "conflict: Perpendicular on an already parallel pair returns Conflict");
    check(hasId(conflict.involved, 2) && hasId(conflict.involved, 1),
          "conflict: involved contains the new id and the existing opposing constraint");
    checkNoSideEffects(cBefore, c, "conflict: parallel + perpendicular rejection leaves the sketch unchanged");
    auto afterConflict = constraints::add(c, equalLength(0, 0, 1, 0));
    check(afterConflict.ok() && afterConflict.id == 2 && constraints::check(c).ok(),
          "conflict: the rejected Perpendicular did not consume id 2");

    // Perpendicular on a single edge is contradictory; Parallel/EqualLength on
    // a single edge are trivially satisfied duplicates.
    Sketch self = makeSketch({segment({0, 0}, {10, 0})});
    auto perpSelf = constraints::add(self, perpendicular(0, 0, 0, 0));
    check(perpSelf.code == Code::Conflict && hasId(perpSelf.involved, 1),
          "perpendicular: an edge cannot be perpendicular to itself");
    auto parallelSelf = constraints::add(self, parallel(0, 0, 0, 0));
    check(parallelSelf.code == Code::Duplicate, "parallel: an edge with itself is a trivial Duplicate");
    auto equalSelf = constraints::add(self, equalLength(0, 0, 0, 0));
    check(equalSelf.code == Code::Duplicate, "equal length: an edge with itself is a trivial Duplicate");
    check(self.constraints.empty(), "self references: rejected self constraints are not stored");
}

// ---------------------------------------------------------------------------
// EqualLength
// ---------------------------------------------------------------------------

void testEqualLength() {
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 10})});
    auto r = constraints::add(s, equalLength(0, 0, 1, 0));
    check(r.ok() && r.id == 1, "equal length: add accepted as #1");
    check(near(edgeLength(s, 0, 0), edgeLength(s, 1, 0), 1e-7),
          "equal length: the two segment lengths are equal after add");
    // 10 and sqrt(125) are balanced symmetrically: each changes by half the gap.
    check(near(edgeLength(s, 0, 0), 10.59016994, 1e-4) && near(edgeLength(s, 1, 0), 10.59016994, 1e-4),
          "equal length: nearest projection splits the length difference evenly");
    check(nearUV(edgeMidpoint(s, 0, 0), {5, 0}, 1e-5) && nearUV(edgeMidpoint(s, 1, 0), {5, 7.5}, 1e-5),
          "equal length: both segment midpoints stay fixed");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "equal length: violated() empty, check() passes and validate() accepts");

    const Sketch before = s;
    auto dup = constraints::add(s, equalLength(1, 0, 0, 0));
    check(dup.code == Code::Duplicate && hasId(dup.involved, 1) && !dup.message.empty(),
          "equal length duplicate: reversed edge pair is Duplicate with the existing id");
    checkNoSideEffects(before, s, "equal length duplicate: sketch unchanged");

    // Already equal segments are accepted untouched.
    Sketch same = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
    auto sameResult = constraints::add(same, equalLength(0, 0, 1, 0));
    check(sameResult.ok() && nearUV(vertexAt(same, 1, 0), {0, 5}) && nearUV(vertexAt(same, 1, 1), {10, 5}),
          "equal length: an already equal pair is accepted without moving geometry");
    check(constraints::check(same).ok(), "equal length: unchanged equal pair checks clean");

    // EqualLength + Length: driving one length drives the equal partner; a
    // second, different Length on the partner is a solver-detected conflict.
    Sketch c = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 10})});
    check(constraints::add(c, equalLength(0, 0, 1, 0)).id == 1, "equal length conflict fixture: EqualLength #1");
    auto firstLength = constraints::add(c, length(0, 0, 12.0));
    check(firstLength.ok() && firstLength.id == 2 && near(edgeLength(c, 0, 0), 12.0, 1e-7) &&
              near(edgeLength(c, 1, 0), 12.0, 1e-7),
          "equal length + length: fixing one side to 12 drags the equal partner to 12");
    const Sketch cBefore = c;
    auto conflict = constraints::add(c, length(1, 0, 20.0));
    check(conflict.code == Code::Conflict && conflict.id == 0 && !conflict.message.empty(),
          "conflict: a second length 20 on the equal partner is rejected");
    check(hasId(conflict.involved, 3) && hasId(conflict.involved, 2) && hasId(conflict.involved, 1),
          "conflict: involved contains the new Length, the existing Length and EqualLength");
    checkNoSideEffects(cBefore, c, "conflict: equal length + contradictory lengths leaves the sketch unchanged");
    auto nextId = constraints::add(c, length(1, 0, 12.0));
    check(nextId.ok() && nextId.id == 3, "conflict: failed length add did not consume id 3");
    check(constraints::check(c).ok() && near(edgeLength(c, 1, 0), 12.0, 1e-7),
          "conflict: the accepted sketch still checks clean after rollback");
}

// ---------------------------------------------------------------------------
// Concentric
// ---------------------------------------------------------------------------

void testConcentric() {
    Sketch s = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({10, 4}, 3.0)});
    auto r = constraints::add(s, concentric(0, 1));
    check(r.ok() && r.id == 1, "concentric: add accepted as #1");
    check(nearUV(centerOf(s, 0), {5, 2}, 1e-6) && nearUV(centerOf(s, 1), {5, 2}, 1e-6),
          "concentric: the two circle centers meet at their midpoint");
    check(near(s.profiles[0].radius, 5.0, 1e-9) && near(s.profiles[1].radius, 3.0, 1e-9),
          "concentric: neither radius changes");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "concentric: violated() empty, check() passes and validate() accepts");

    auto dup = constraints::add(s, concentric(1, 0));
    check(dup.code == Code::Duplicate && hasId(dup.involved, 1) && !dup.message.empty(),
          "concentric duplicate: reversed circle pair is Duplicate with the existing id");
    auto self = constraints::add(s, concentric(0, 0));
    check(self.code == Code::Duplicate, "concentric duplicate: the same circle twice is a trivial Duplicate");
    check(s.constraints.size() == 1, "concentric duplicate: no extra constraint stored");

    // Already concentric circles are accepted untouched.
    Sketch same = makeSketch({Profile::circle({4, 4}, 2.0), Profile::circle({4, 4}, 6.0)});
    auto sameResult = constraints::add(same, concentric(0, 1));
    check(sameResult.ok() && nearUV(centerOf(same, 0), {4, 4}) && nearUV(centerOf(same, 1), {4, 4}) &&
              near(same.profiles[0].radius, 2.0) && near(same.profiles[1].radius, 6.0),
          "concentric: already concentric circles are accepted without moving");
    check(constraints::check(same).ok(), "concentric: unchanged concentric pair checks clean");

    // Conflicting concentric: centers are welded to the ends of a fixed-length
    // segment, so the distance between them cannot become zero.
    Sketch f = makeSketch({Profile::circle({0, 0}, 2.0), Profile::circle({10, 0}, 2.0), segment({0, 0}, {10, 0})});
    check(constraints::add(f, coincident(0, 0, 2, 0)).id == 1, "concentric conflict fixture: weld circle 0 center #1");
    check(constraints::add(f, coincident(1, 0, 2, 1)).id == 2, "concentric conflict fixture: weld circle 1 center #2");
    check(constraints::add(f, length(2, 0, 10.0)).id == 3, "concentric conflict fixture: fixed 10 mm span #3");
    check(constraints::check(f).ok(), "concentric conflict fixture: initial sketch checks clean");
    const Sketch fBefore = f;
    auto bad = constraints::add(f, concentric(0, 1));
    check(bad.code == Code::Conflict && bad.id == 0 && !bad.message.empty(),
          "conflict: Concentric with centers held 10 mm apart is rejected by the solver");
    check(hasId(bad.involved, 4) && hasId(bad.involved, 3),
          "conflict: involved names the new Concentric and the fixed-span Length");
    checkNoSideEffects(fBefore, f, "conflict: Concentric rejection leaves geometry and constraints unchanged");
    auto next = constraints::add(f, horizontal(2, 0));
    check(next.ok() && next.id == 4 && constraints::check(f).ok(),
          "conflict: the rejected Concentric did not consume id 4");
}

// ---------------------------------------------------------------------------
// Radius
// ---------------------------------------------------------------------------

void testRadius() {
    Sketch s = makeSketch({Profile::circle({2, 3}, 5.0)});
    auto r = constraints::add(s, radius(0, 8.0));
    check(r.ok() && r.id == 1, "radius: add accepted as #1");
    check(near(s.profiles[0].radius, 8.0, 1e-9) && nearUV(centerOf(s, 0), {2, 3}, 1e-9),
          "radius: the radius variable drives profile.radius to the target and keeps the center");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "radius: violated() empty, check() passes and validate() accepts");

    const Sketch beforeDuplicates = s;
    auto dupSame = constraints::add(s, radius(0, 8.0));
    check(dupSame.code == Code::Duplicate && hasId(dupSame.involved, 1) && !dupSame.message.empty(),
          "radius duplicate: same contour and same value is Duplicate with the existing id");
    auto dupDifferent = constraints::add(s, radius(0, 4.0));
    check(dupDifferent.code == Code::Duplicate && hasId(dupDifferent.involved, 1),
          "radius duplicate: same contour with a different value is still Duplicate");
    check(s.constraints.size() == 1, "radius duplicate: no extra Radius constraint was stored");
    checkNoSideEffects(beforeDuplicates, s, "radius duplicate: attempts leave geometry and constraints unchanged");

    // The same target on a different circle is a distinct constraint.
    Sketch two = makeSketch({Profile::circle({0, 0}, 3.0), Profile::circle({10, 0}, 4.0)});
    check(constraints::add(two, radius(0, 6.0)).id == 1, "radius: first circle target 6 accepted as #1");
    auto second = constraints::add(two, radius(1, 6.0));
    check(second.ok() && second.id == 2 && near(two.profiles[0].radius, 6.0) && near(two.profiles[1].radius, 6.0) &&
              nearUV(centerOf(two, 0), {0, 0}) && nearUV(centerOf(two, 1), {10, 0}),
          "radius: the same radius on another circle is accepted independently");

    // Dragging a Radius-driven circle center keeps the radius.
    auto drag = constraints::editPoint(s, 0, 0, {9, -2});
    check(drag.ok() && nearUV(centerOf(s, 0), {9, -2}, 1e-7) && near(s.profiles[0].radius, 8.0, 1e-7) &&
              constraints::check(s).ok(),
          "radius: dragging the center follows the preferred point and keeps the constrained radius");

    // Editing the circle dimension updates the driving Radius constraint
    // instead of letting the solver pull the circle back.
    auto dim = constraints::editDimension(s, 0, 0, 12.0);
    check(dim.ok() && near(s.profiles[0].radius, 12.0, 1e-7) && near(s.constraints[0].value, 12.0, 1e-9),
          "radius: editDimension resizes the circle and updates the driving Radius value");
    check(nearUV(centerOf(s, 0), {9, -2}, 1e-7) && constraints::check(s).ok(),
          "radius: the resized circle keeps its center and checks clean");
    auto afterEdit = constraints::editPoint(s, 0, 0, {1, 1});
    check(afterEdit.ok() && nearUV(centerOf(s, 0), {1, 1}) && near(s.profiles[0].radius, 12.0, 1e-7),
          "radius: a later center drag still keeps the updated radius");

    // violated()/check() tolerance for the radius residual.
    Sketch gate = makeSketch({Profile::circle({0, 0}, 5.0)});
    check(constraints::add(gate, radius(0, 8.0)).id == 1, "radius tolerance fixture: Radius 8 accepted");
    gate.profiles[0].radius = 8.0 + 5e-7;
    check(constraints::violated(gate).empty() && constraints::check(gate).ok(),
          "radius tolerance: a 5e-7 residual is within the default 1e-6 tolerance");
    check(hasId(constraints::violated(gate, 1e-7), 1),
          "radius tolerance: the same residual is reported under a tighter tolerance");
    gate.profiles[0].radius = 8.0 + 2e-6;
    auto gateCheck = constraints::check(gate);
    check(hasId(constraints::violated(gate), 1) && gateCheck.code == Code::Conflict && hasId(gateCheck.involved, 1),
          "radius tolerance: a 2e-6 residual exceeds the default tolerance and is reported as Conflict");
    gate.profiles[0].radius = 8.0;
    check(constraints::violated(gate).empty() && constraints::check(gate).ok(),
          "radius tolerance: restoring the radius makes the sketch pass again");

    // A Radius on a non-circle contour stored by hand is invalid, not a crash.
    Sketch badStored = makeSketch({Profile::rectangle({0, 0}, {10, 10})});
    badStored.constraints.push_back(radius(0, 5.0, 7));
    auto badCheck = constraints::check(badStored);
    check(badCheck.code == Code::InvalidReference && hasId(badCheck.involved, 7) && !badCheck.message.empty(),
          "radius: a stored Radius on a rectangle is InvalidReference with its id");
    check(hasId(constraints::violated(badStored), 7), "radius: a stored invalid Radius counts as violated");
}

// ---------------------------------------------------------------------------
// Angle
// ---------------------------------------------------------------------------

void testAngle() {
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
    auto r = constraints::add(s, angle(0, 0, 1, 0, 60.0));
    check(r.ok() && r.id == 1, "angle: add accepted as #1");
    check(near(angleBetweenDeg(s, 0, 0, 1, 0), 60.0, 1e-4),
          "angle: two parallel segments are adjusted until the unsigned angle is 60 degrees");
    check(nearUV(edgeMidpoint(s, 0, 0), {5, 0}, 1e-5) && nearUV(edgeMidpoint(s, 1, 0), {5, 5}, 1e-5),
          "angle: both segment midpoints stay fixed");
    check(near(directionDeg(s, 0, 0), -30.0, 1e-3) && near(directionDeg(s, 1, 0), 30.0, 1e-3),
          "angle: the edges rotate symmetrically by +/-30 degrees to the nearest 60 degree branch");
    check(near(edgeLength(s, 0, 0), 5.0 * std::sqrt(3.0), 1e-4) &&
              near(edgeLength(s, 1, 0), 5.0 * std::sqrt(3.0), 1e-4),
          "angle: both edges shorten to the nearest length 10*cos(30)");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "angle: violated() empty, check() passes and validate() accepts");

    const Sketch before = s;
    auto dup = constraints::add(s, angle(0, 0, 1, 0, 60.0));
    check(dup.code == Code::Duplicate && hasId(dup.involved, 1) && !dup.message.empty(),
          "angle duplicate: same pair and value is Duplicate with the existing id");
    auto dupReversed = constraints::add(s, angle(1, 0, 0, 0, 60.0));
    check(dupReversed.code == Code::Duplicate && hasId(dupReversed.involved, 1),
          "angle duplicate: reversed pair with the same value is Duplicate");
    auto conflict = constraints::add(s, angle(0, 0, 1, 0, 90.0));
    check(conflict.code == Code::Conflict && conflict.id == 0 && hasId(conflict.involved, 2) &&
              hasId(conflict.involved, 1) && !conflict.message.empty(),
          "angle conflict: a different angle on the same edge pair is rejected at once");
    check(s.constraints.size() == 1, "angle duplicate/conflict: no extra constraint stored");
    checkNoSideEffects(before, s, "angle duplicate/conflict: geometry and constraints unchanged");

    // 90 degrees from parallel input; unsigned angle, so either rotation sense
    // satisfies it.
    Sketch right = makeSketch({segment({0, 0}, {10, 0}), segment({2, 5}, {12, 5})});
    auto rightResult = constraints::add(right, angle(0, 0, 1, 0, 90.0));
    check(rightResult.ok() && near(angleBetweenDeg(right, 0, 0, 1, 0), 90.0, 1e-4) &&
              std::abs(normalizedDot(right, 0, 0, 1, 0)) <= 1e-7 && constraints::check(right).ok(),
          "angle: a 90 degree target turns parallel segments into perpendicular ones");

    // Existing angle is preserved and the constraint is accepted untouched.
    Sketch already = makeSketch({segment({0, 0}, {10, 0}), segment({0, 0}, {5, 5 * std::sqrt(3.0)})});
    auto alreadyResult = constraints::add(already, angle(0, 0, 1, 0, 60.0));
    check(alreadyResult.ok() && near(angleBetweenDeg(already, 0, 0, 1, 0), 60.0, 1e-4) &&
              nearUV(vertexAt(already, 1, 1), {5, 5 * std::sqrt(3.0)}, 1e-6),
          "angle: an already 60 degree pair is accepted without moving geometry");

    // Parallel + Angle(60) on the same pair is contradictory.
    Sketch pa = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8})});
    check(constraints::add(pa, parallel(0, 0, 1, 0)).id == 1, "parallel+angle conflict fixture: Parallel #1");
    const Sketch paBefore = pa;
    auto paConflict = constraints::add(pa, angle(0, 0, 1, 0, 60.0));
    check(paConflict.code == Code::Conflict && hasId(paConflict.involved, 2) && hasId(paConflict.involved, 1),
          "conflict: Angle 60 on a pair already forced parallel is rejected with both ids involved");
    checkNoSideEffects(paBefore, pa, "conflict: parallel + angle leaves the sketch unchanged");

    // H + V lock the adjacent rectangle edges at 90 degrees; Angle 60 conflicts.
    Sketch box = makeSketch({Profile::rectangle({0, 0}, {20, 10})});
    check(constraints::add(box, horizontal(0, 0)).id == 1, "angle box fixture: horizontal #1");
    check(constraints::add(box, vertical(0, 1)).id == 2, "angle box fixture: vertical #2");
    check(constraints::check(box).ok(), "angle box fixture: initial rectangle checks clean");
    const Sketch boxBefore = box;
    auto boxConflict = constraints::add(box, angle(0, 0, 0, 1, 60.0));
    check(boxConflict.code == Code::Conflict && boxConflict.id == 0 && hasId(boxConflict.involved, 3) &&
              hasId(boxConflict.involved, 1) && hasId(boxConflict.involved, 2),
          "conflict: Angle 60 cannot coexist with horizontal + vertical on adjacent edges");
    checkNoSideEffects(boxBefore, box, "conflict: angle against H+V rectangle leaves the sketch unchanged");
    auto boxNext = constraints::add(box, angle(0, 0, 0, 1, 90.0));
    check(boxNext.ok() && boxNext.id == 3 && constraints::check(box).ok(),
          "angle: 90 degrees on the H+V rectangle is accepted as #3 (conflict did not consume an id)");

    // An edge with itself has a 0 degree angle.
    Sketch self = makeSketch({segment({0, 0}, {10, 0})});
    auto selfResult = constraints::add(self, angle(0, 0, 0, 0, 45.0));
    check(selfResult.code == Code::Conflict && hasId(selfResult.involved, 1),
          "angle: an edge with itself cannot have a 45 degree angle (Conflict)");
    check(self.constraints.empty(), "angle: rejected self angle is not stored");

    // Unsigned angle: two edges at 120 degrees can also be driven to 30 degrees
    // by the nearer branch, and a negative initial orientation reaches -target.
    Sketch obtuse = makeSketch({segment({0, 0}, {10, 0}), segment({0, 0}, {-5, 5 * std::sqrt(3.0)})});
    // Edge 1 points at 120 degrees. The unsigned angle is 120; target 150 keeps
    // the 120->150 branch (30 degree rotation) instead of flipping to -150.
    auto obtuseResult = constraints::add(obtuse, angle(0, 0, 1, 0, 150.0));
    check(obtuseResult.ok() && near(angleBetweenDeg(obtuse, 0, 0, 1, 0), 150.0, 1e-3) &&
              constraints::check(obtuse).ok(),
          "angle: a 120 degree pair is driven to 150 degrees along the nearest unsigned branch");
}

// ---------------------------------------------------------------------------
// Tangent: line-circle
// ---------------------------------------------------------------------------

void testTangentLineCircle() {
    // Symmetric fixture: line y = 0, circle center directly above the line's
    // midpoint.  The nearest projection distributes the 5 mm gap over the line
    // (2 endpoints), the center and the radius: line up 1, center down 2,
    // radius grows by 2.
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({5, 10}, 5.0)});
    auto r = constraints::add(s, tangentLineCircle(0, 0, 1));
    check(r.ok() && r.id == 1, "tangent line-circle: add accepted as #1");
    check(nearUV(vertexAt(s, 0, 0), {0, 1}, 1e-5) && nearUV(vertexAt(s, 0, 1), {10, 1}, 1e-5),
          "tangent line-circle: the line lifts by 1 mm in the nearest projection");
    check(nearUV(centerOf(s, 1), {5, 8}, 1e-5) && near(s.profiles[1].radius, 7.0, 1e-5),
          "tangent line-circle: the center drops by 2 mm and the radius grows to 7 mm");
    check(near(distanceToLine(s, 0, 0, centerOf(s, 1)), s.profiles[1].radius, 1e-7),
          "tangent line-circle: center-to-infinite-line distance equals the radius");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "tangent line-circle: violated() empty, check() passes and validate() accepts");

    const Sketch before = s;
    auto dup = constraints::add(s, tangentLineCircle(0, 0, 1));
    check(dup.code == Code::Duplicate && hasId(dup.involved, 1) && !dup.message.empty(),
          "tangent line-circle duplicate: the same line/circle reference is Duplicate");
    checkNoSideEffects(before, s, "tangent line-circle duplicate: sketch unchanged");

    // Already tangent: circle center 4 mm above a horizontal line, radius 4.
    Sketch already = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({5, 4}, 4.0)});
    auto alreadyResult = constraints::add(already, tangentLineCircle(0, 0, 1));
    check(alreadyResult.ok() && nearUV(centerOf(already, 1), {5, 4}) &&
              near(already.profiles[1].radius, 4.0) && nearUV(vertexAt(already, 0, 0), {0, 0}),
          "tangent line-circle: an already tangent circle is accepted without moving");
    check(constraints::check(already).ok(), "tangent line-circle: unchanged tangent sketch checks clean");

    // Asymmetric fixture: the nearest projection may move both the line and the
    // circle; the constraint only requires tangency to the infinite line.
    Sketch a = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({0, 10}, 5.0)});
    auto ar = constraints::add(a, tangentLineCircle(0, 0, 1));
    check(ar.ok() && ar.id == 1, "tangent line-circle: asymmetric non-tangent fixture accepted");
    check(near(distanceToLine(a, 0, 0, centerOf(a, 1)), a.profiles[1].radius, 1e-7),
          "tangent line-circle: asymmetric projection satisfies center distance == radius");
    check(constraints::check(a).ok() && validates(a) && a.profiles[1].radius > 0.0,
          "tangent line-circle: asymmetric result is valid and checks clean");

    // The distance is measured to the infinite supporting line, even when the
    // tangent point lies outside a short segment.
    Sketch shortLine = makeSketch({segment({0, 0}, {2, 0}), Profile::circle({20, 8}, 3.0)});
    auto shortResult = constraints::add(shortLine, tangentLineCircle(0, 0, 1));
    check(shortResult.ok() && near(distanceToLine(shortLine, 0, 0, centerOf(shortLine, 1)),
                                   shortLine.profiles[1].radius, 1e-7) &&
              constraints::check(shortLine).ok() && validates(shortLine),
          "tangent line-circle: tangency uses the infinite line, not the finite segment extent");

    // Impossible line-circle distance: the line starts at the circle center and
    // is held horizontal, so the center always lies on the supporting line and
    // its distance (0) can never equal the fixed radius (2).
    {
        Sketch l = makeSketch({Profile::circle({0, 0}, 2.0), segment({0, 0}, {10, 0})});
        check(constraints::add(l, coincident(1, 0, 0, 0)).id == 1,
              "tangent line-circle conflict fixture: line start welded to the circle center #1");
        check(constraints::add(l, horizontal(1, 0)).id == 2,
              "tangent line-circle conflict fixture: horizontal line through the center #2");
        check(constraints::add(l, radius(0, 2.0)).id == 3,
              "tangent line-circle conflict fixture: Radius 2 #3");
        check(constraints::check(l).ok(), "tangent line-circle conflict fixture: initial sketch checks clean");
        const Sketch lBefore = l;
        auto bad = constraints::add(l, tangentLineCircle(1, 0, 0));
        check(bad.code == Code::Conflict && bad.id == 0 && !bad.message.empty(),
              "conflict: a line through the circle center cannot be tangent to the fixed-radius circle");
        check(hasId(bad.involved, 4) && hasId(bad.involved, 3) && hasId(bad.involved, 2) &&
                  hasId(bad.involved, 1),
              "conflict: involved names the new Tangent, the Radius, the Horizontal and the Coincident");
        checkNoSideEffects(lBefore, l, "conflict: impossible line-circle tangency leaves the sketch unchanged");
        auto next = constraints::add(l, length(1, 0, 10.0));
        check(next.ok() && next.id == 4 && constraints::check(l).ok(),
              "conflict: the rejected Tangent did not consume id 4");
    }

    // Radius constraint fixes the radius while the line and center share the
    // adjustment; then the circle center is dragged with tangency preserved.
    Sketch t = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({5, 10}, 5.0)});
    check(constraints::add(t, radius(1, 5.0)).id == 1, "tangent+radius fixture: Radius 5 accepted as #1");
    auto tr = constraints::add(t, tangentLineCircle(0, 0, 1));
    check(tr.ok() && tr.id == 2, "tangent+radius fixture: Tangent accepted as #2");
    // radius fixed at 5: line up t, center down u with u + t = 5, 2t^2 + u^2 minimised at t = 5/3, u = 10/3.
    check(near(t.profiles[1].radius, 5.0, 1e-7), "tangent+radius: Radius constraint keeps the radius at 5");
    check(near(vertexAt(t, 0, 0).v, 5.0 / 3.0, 1e-5) && near(vertexAt(t, 0, 1).v, 5.0 / 3.0, 1e-5),
          "tangent+radius: the line rises by 5/3 mm");
    check(nearUV(centerOf(t, 1), {5, 20.0 / 3.0}, 1e-5),
          "tangent+radius: the center drops by 10/3 mm while the radius stays fixed");
    check(near(distanceToLine(t, 0, 0, centerOf(t, 1)), 5.0, 1e-7) && constraints::check(t).ok() && validates(t),
          "tangent+radius: tangency holds at radius 5 and the sketch checks clean");

    auto drag = constraints::editPoint(t, 1, 0, {2, 8});
    check(drag.ok() && nearUV(centerOf(t, 1), {2, 8}, 1e-7) && near(t.profiles[1].radius, 5.0, 1e-7),
          "tangent+radius: dragging the center follows preferred and keeps the fixed radius");
    check(near(distanceToLine(t, 0, 0, centerOf(t, 1)), 5.0, 1e-6) && constraints::check(t).ok(),
          "tangent+radius: dragging the center keeps the line tangent to the circle");

    // editDimension on a tangent, Radius-driven circle updates the Radius value;
    // the line and center re-project to the new radius.
    Sketch d = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({5, 10}, 5.0)});
    check(constraints::add(d, radius(1, 5.0)).id == 1, "tangent edit fixture: Radius 5 accepted as #1");
    check(constraints::add(d, tangentLineCircle(0, 0, 1)).id == 2, "tangent edit fixture: Tangent accepted as #2");
    auto dim = constraints::editDimension(d, 1, 0, 8.0);
    check(dim.ok() && near(d.profiles[1].radius, 8.0, 1e-6) && near(d.constraints[0].value, 8.0, 1e-9),
          "tangent edit: editDimension grows the circle to 8 mm and updates the Radius constraint");
    check(near(distanceToLine(d, 0, 0, centerOf(d, 1)), 8.0, 1e-6) && constraints::check(d).ok() && validates(d),
          "tangent edit: the line/center re-project to keep tangency at the new radius");
    check(nearUV(centerOf(d, 1), {5, 26.0 / 3.0}, 1e-4) && near(vertexAt(d, 0, 0).v, 2.0 / 3.0, 1e-4),
          "tangent edit: the center moves up 2 mm and the line down 1 mm for the 3 mm radius increase");
}

// ---------------------------------------------------------------------------
// Tangent: circle-circle external
// ---------------------------------------------------------------------------

void testTangentCircles() {
    // Two separated circles: distance 20, radii 5 and 3.  Nearest projection
    // moves each center 3 mm inward and grows each radius by 3 mm.
    Sketch s = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 3.0)});
    auto r = constraints::add(s, tangentCircles(0, 1));
    check(r.ok() && r.id == 1, "tangent circles: add accepted as #1");
    check(nearUV(centerOf(s, 0), {3, 0}, 1e-5) && nearUV(centerOf(s, 1), {17, 0}, 1e-5),
          "tangent circles: both centers move 3 mm toward each other");
    check(near(s.profiles[0].radius, 8.0, 1e-5) && near(s.profiles[1].radius, 6.0, 1e-5),
          "tangent circles: both radii grow by 3 mm");
    const double distance = std::hypot(centerOf(s, 1).u - centerOf(s, 0).u, centerOf(s, 1).v - centerOf(s, 0).v);
    check(near(distance, s.profiles[0].radius + s.profiles[1].radius, 1e-7),
          "tangent circles: center distance equals the sum of radii");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "tangent circles: violated() empty, check() passes and validate() accepts");

    const Sketch before = s;
    auto dupReversed = constraints::add(s, tangentCircles(1, 0));
    check(dupReversed.code == Code::Duplicate && hasId(dupReversed.involved, 1) && !dupReversed.message.empty(),
          "tangent circles duplicate: reversed circle pair is Duplicate");
    Constraint ignoredEdges = tangentCircles(1, 0, 5);
    ignoredEdges.edge = 9;
    ignoredEdges.edgeB = -4;
    auto dupEdges = constraints::add(s, ignoredEdges);
    check(dupEdges.code == Code::Duplicate && hasId(dupEdges.involved, 1),
          "tangent circles duplicate: edge/edgeB are ignored for circle-circle tangency");
    check(s.constraints.size() == 1, "tangent circles duplicate: no extra constraint stored");
    checkNoSideEffects(before, s, "tangent circles duplicate: geometry and constraints unchanged");

    // Already externally tangent circles are accepted untouched.
    Sketch already = makeSketch({Profile::circle({0, 0}, 2.0), Profile::circle({6, 0}, 4.0)});
    auto alreadyResult = constraints::add(already, tangentCircles(0, 1));
    check(alreadyResult.ok() && nearUV(centerOf(already, 0), {0, 0}) && nearUV(centerOf(already, 1), {6, 0}) &&
              near(already.profiles[0].radius, 2.0) && near(already.profiles[1].radius, 4.0),
          "tangent circles: already tangent circles are accepted without moving");
    check(constraints::check(already).ok(), "tangent circles: unchanged tangent pair checks clean");

    // Overlapping circles: distance 3, radii 4 and 2.  The nearest projection
    // separates the centers by 0.75 mm each and shrinks each radius by 0.75 mm.
    Sketch overlap = makeSketch({Profile::circle({0, 0}, 4.0), Profile::circle({3, 0}, 2.0)});
    auto overlapResult = constraints::add(overlap, tangentCircles(0, 1));
    check(overlapResult.ok(), "tangent circles: overlapping circles are separated, not rejected");
    check(nearUV(centerOf(overlap, 0), {-0.75, 0}, 1e-4) && nearUV(centerOf(overlap, 1), {3.75, 0}, 1e-4),
          "tangent circles: overlapping centers spread apart by 0.75 mm each");
    check(near(overlap.profiles[0].radius, 3.25, 1e-4) && near(overlap.profiles[1].radius, 1.25, 1e-4),
          "tangent circles: overlapping radii shrink by 0.75 mm each");
    check(near(std::hypot(centerOf(overlap, 1).u - centerOf(overlap, 0).u,
                          centerOf(overlap, 1).v - centerOf(overlap, 0).v),
               overlap.profiles[0].radius + overlap.profiles[1].radius, 1e-6) &&
              constraints::check(overlap).ok(),
          "tangent circles: separated overlap satisfies external tangency");

    // Exactly coincident centers: the zero distance is a non-smooth point of
    // hypot(); the solver still has to escape it and produce a valid tangent pair.
    Sketch stacked = makeSketch({Profile::circle({0, 0}, 3.0), Profile::circle({0, 0}, 4.0)});
    auto stackedResult = constraints::add(stacked, tangentCircles(0, 1));
    check(stackedResult.ok(), "tangent circles: circles with coincident centers are made externally tangent");
    check(near(std::hypot(centerOf(stacked, 1).u - centerOf(stacked, 0).u,
                          centerOf(stacked, 1).v - centerOf(stacked, 0).v),
               stacked.profiles[0].radius + stacked.profiles[1].radius, 1e-6) &&
              stacked.profiles[0].radius > 1e-6 && stacked.profiles[1].radius > 1e-6 &&
              constraints::check(stacked).ok() && validates(stacked),
          "tangent circles: coincident-center result has positive radii and satisfies the distance equation");

    // A tiny circle inside a big one at (almost) the same center: the
    // unconstrained step would drive the small radius negative, so the solver
    // pins the radii and moves the centers instead.
    Sketch extreme = makeSketch({Profile::circle({0, 0}, 0.5), Profile::circle({0, 0}, 10.0)});
    auto extremeResult = constraints::add(extreme, tangentCircles(0, 1));
    check(extremeResult.ok(), "tangent circles: extreme radius ratio is accepted via the radius-pinned fallback");
    check(near(extreme.profiles[0].radius, 0.5, 1e-6) && near(extreme.profiles[1].radius, 10.0, 1e-6),
          "tangent circles: the radius-pinned fallback keeps both radii unchanged");
    check(near(std::hypot(centerOf(extreme, 1).u - centerOf(extreme, 0).u,
                          centerOf(extreme, 1).v - centerOf(extreme, 0).v),
               10.5, 1e-6) && constraints::check(extreme).ok() && validates(extreme),
          "tangent circles: the centers separate to 10.5 mm, the sum of the pinned radii");

    // Radius constraints + fixed center distance: feasible tangent pair, then
    // drag one center; the other center must swing around it at fixed distance.
    Sketch fixed = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 3.0)});
    check(constraints::add(fixed, radius(0, 5.0)).id == 1, "tangent drag fixture: Radius circle 0 = 5 (#1)");
    check(constraints::add(fixed, radius(1, 3.0)).id == 2, "tangent drag fixture: Radius circle 1 = 3 (#2)");
    auto tangentResult = constraints::add(fixed, tangentCircles(0, 1));
    check(tangentResult.ok() && tangentResult.id == 3, "tangent drag fixture: Tangent accepted as #3");
    check(nearUV(centerOf(fixed, 0), {6, 0}, 1e-5) && nearUV(centerOf(fixed, 1), {14, 0}, 1e-5) &&
              near(fixed.profiles[0].radius, 5.0) && near(fixed.profiles[1].radius, 3.0),
          "tangent drag fixture: fixed radii move the centers to 6 mm and 14 mm (distance 8)");
    auto drag = constraints::editPoint(fixed, 0, 0, {0, 10});
    check(drag.ok() && nearUV(centerOf(fixed, 0), {0, 10}, 1e-7) && near(fixed.profiles[0].radius, 5.0, 1e-7) &&
              near(fixed.profiles[1].radius, 3.0, 1e-7),
          "tangent drag: dragging one circle follows preferred while both radii stay fixed");
    check(nearUV(centerOf(fixed, 1), {6.509867, 5.350095}, 1e-4),
          "tangent drag: the other center projects onto the radius-8 circle around the dragged center");
    check(near(std::hypot(centerOf(fixed, 1).u - centerOf(fixed, 0).u,
                          centerOf(fixed, 1).v - centerOf(fixed, 0).v),
               8.0, 1e-6) && constraints::check(fixed).ok() && validates(fixed),
          "tangent drag: external tangency is preserved while dragging");

    // Concentric + fixed radii makes external tangency impossible.
    Sketch conflict = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({8, 0}, 3.0)});
    check(constraints::add(conflict, concentric(0, 1)).id == 1, "tangent conflict fixture: Concentric #1");
    check(constraints::add(conflict, radius(0, 5.0)).id == 2, "tangent conflict fixture: Radius circle 0 = 5 (#2)");
    check(constraints::add(conflict, radius(1, 3.0)).id == 3, "tangent conflict fixture: Radius circle 1 = 3 (#3)");
    check(constraints::check(conflict).ok(), "tangent conflict fixture: concentric circles with radii 5/3 check clean");
    const Sketch conflictBefore = conflict;
    auto bad = constraints::add(conflict, tangentCircles(0, 1));
    check(bad.code == Code::Conflict && bad.id == 0 && !bad.message.empty(),
          "conflict: externally tangent circles cannot be concentric (distance 0 != 5 + 3)");
    check(hasId(bad.involved, 4) && hasId(bad.involved, 2) && hasId(bad.involved, 3),
          "conflict: involved names the new Tangent and both fixed Radius constraints");
    checkNoSideEffects(conflictBefore, conflict, "conflict: rejected concentric tangency leaves the sketch unchanged");
    auto afterConflict = constraints::add(conflict, horizontal(0, 0));
    check(afterConflict.code == Code::InvalidReference,
          "conflict: the rejected Tangent did not consume an id and the fixture is unchanged (no horizontal on circle)");

    // Tangent followed by Concentric: the two circles are already 14 mm apart,
    // so requiring coincident centers is infeasible (radii would have to be 0).
    Sketch reverse = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 3.0)});
    check(constraints::add(reverse, tangentCircles(0, 1)).id == 1, "tangent then concentric: Tangent #1");
    check(constraints::check(reverse).ok(), "tangent then concentric: tangent pair checks clean");
    const Sketch reverseBefore = reverse;
    auto reverseBad = constraints::add(reverse, concentric(0, 1));
    check(reverseBad.code == Code::Conflict && hasId(reverseBad.involved, 2) && hasId(reverseBad.involved, 1),
          "conflict: Concentric on an already externally tangent pair is rejected");
    checkNoSideEffects(reverseBefore, reverse, "conflict: concentric after tangency leaves the sketch unchanged");
    auto reverseNext = constraints::add(reverse, horizontal(0, 0));
    check(reverseNext.code == Code::InvalidReference,
          "conflict: rejected Concentric did not consume an id (and a circle is not a line)");
    Sketch reverseLine = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 3.0), segment({0, 0}, {10, 0})});
    check(constraints::add(reverseLine, tangentCircles(0, 1)).id == 1, "tangent then concentric line fixture: Tangent #1");
    const Sketch reverseLineBefore = reverseLine;
    auto reverseLineBad = constraints::add(reverseLine, concentric(0, 1));
    check(reverseLineBad.code == Code::Conflict && hasId(reverseLineBad.involved, 2) &&
              hasId(reverseLineBad.involved, 1),
          "conflict: Concentric after external tangency is rejected");
    checkNoSideEffects(reverseLineBefore, reverseLine,
                       "conflict: concentric after tangency leaves the line fixture unchanged");
    auto reverseLineNext = constraints::add(reverseLine, horizontal(2, 0));
    check(reverseLineNext.ok() && reverseLineNext.id == 2,
          "conflict: rejected Concentric did not consume id 2 (next accepted constraint gets #2)");
}

// ---------------------------------------------------------------------------
// New constraints combined with old ones
// ---------------------------------------------------------------------------

void testCombinedConstraints() {
    // H + Parallel + EqualLength + Length shape a two-segment chain.
    Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8})});
    check(constraints::add(s, horizontal(0, 0)).id == 1, "combined: Horizontal on segment 0 accepted as #1");
    check(constraints::add(s, parallel(0, 0, 1, 0)).id == 2, "combined: Parallel on both segments accepted as #2");
    check(constraints::add(s, equalLength(0, 0, 1, 0)).id == 3,
          "combined: EqualLength on both segments accepted as #3");
    auto drive = constraints::add(s, length(0, 0, 10.0));
    check(drive.ok() && drive.id == 4 && near(edgeLength(s, 0, 0), 10.0, 1e-7) &&
              near(edgeLength(s, 1, 0), 10.0, 1e-7),
          "combined: Length 10 drives both parallel equal-length segments to 10 mm");
    check(std::abs(edgeVector(s, 0, 0).v) <= 1e-7 && std::abs(normalizedCross(s, 0, 0, 1, 0)) <= 1e-7 &&
              std::abs(edgeVector(s, 1, 0).v) <= 1e-6,
          "combined: shared geometry stays horizontal, parallel and equal length");
    check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
          "combined: the fully accepted chain checks clean and validates");
    checkAnalysis(constraints::analyze(s), 8, 4, 4, 4, false,
                  "combined: H + Parallel + EqualLength + Length leaves 4 remaining DOF");

    auto drag = constraints::editPoint(s, 1, 1, {20, 12});
    check(drag.ok() && nearUV(vertexAt(s, 1, 1), {20, 12}, 1e-7) &&
              nearUV(vertexAt(s, 1, 0), {10, 12}, 1e-5),
          "combined drag: pinned endpoint follows preferred and the parallel equal partner lands at 10 mm horizontally");
    check(nearUV(vertexAt(s, 0, 0), {0, 0}, 1e-5) && nearUV(vertexAt(s, 0, 1), {10, 0}, 1e-5) &&
              near(edgeLength(s, 0, 0), 10.0, 1e-6) && near(edgeLength(s, 1, 0), 10.0, 1e-6) &&
              std::abs(normalizedCross(s, 0, 0, 1, 0)) <= 1e-6,
          "combined drag: the constrained chain keeps H, Parallel, EqualLength and Length while dragging");
    check(constraints::check(s).ok() && validates(s), "combined drag: sketch stays clean and valid");

    // editDimension on one of two parallel, equal-length segments: the resize
    // proposal is projected back onto the shared relations (both end up equal,
    // the partner is dragged along) and the sketch stays valid.
    {
        Sketch e = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
        check(constraints::add(e, parallel(0, 0, 1, 0)).id == 1, "combined editDimension: Parallel #1");
        check(constraints::add(e, equalLength(0, 0, 1, 0)).id == 2, "combined editDimension: EqualLength #2");
        auto dim = constraints::editDimension(e, 0, 0, 20.0);
        check(dim.ok() && near(edgeLength(e, 0, 0), edgeLength(e, 1, 0), 1e-6) &&
                  std::abs(normalizedCross(e, 0, 0, 1, 0)) <= 1e-6 && constraints::check(e).ok() &&
                  validates(e),
              "combined editDimension: resizing a parallel equal-length segment drags its partner along");
        check(edgeLength(e, 0, 0) > 10.0 && edgeLength(e, 0, 0) < 20.0,
              "combined editDimension: the projection balances the proposed 20 mm resize between both segments");
    }

    // Rectangle with H/V/Length + circle with Radius tangent to a long side.
    Sketch box = makeSketch({Profile::rectangle({0, 0}, {40, 20}), Profile::circle({20, 30}, 6.0)});
    check(constraints::add(box, horizontal(0, 0)).id == 1, "box tangent fixture: horizontal bottom #1");
    check(constraints::add(box, vertical(0, 1)).id == 2, "box tangent fixture: vertical right #2");
    check(constraints::add(box, horizontal(0, 2)).id == 3, "box tangent fixture: horizontal top #3");
    check(constraints::add(box, vertical(0, 3)).id == 4, "box tangent fixture: vertical left #4");
    auto bottomLength = constraints::add(box, length(0, 0, 40.0));
    check(bottomLength.ok() && bottomLength.id == 5, "box tangent fixture: bottom length 40 #5");
    auto sideLength = constraints::add(box, length(0, 1, 20.0));
    check(sideLength.ok() && sideLength.id == 6, "box tangent fixture: side length 20 #6");
    auto boxRadius = constraints::add(box, radius(1, 6.0));
    check(boxRadius.ok() && boxRadius.id == 7, "box tangent fixture: circle radius 6 #7");
    check(nearUV(centerOf(box, 1), {20, 30}, 1e-6) && near(box.profiles[1].radius, 6.0, 1e-9),
          "box tangent fixture: the circle radius is 6 mm before tangency");
    auto boxTangent = constraints::add(box, tangentLineCircle(0, 0, 1));
    check(boxTangent.ok() && boxTangent.id == 8, "box tangent fixture: bottom-edge/circle Tangent accepted as #8");
    // The 40x20 box has 4 vertices (8 vars, moving as a rigid rectangle) and the
    // circle has center + radius. Sharing a 24 mm vertical gap with 4 box
    // vertices, the circle center and the radius: 4*t^2 + u^2 + (24-t-u)^2 is
    // minimised at t = u = 24/6 = 4.  With the radius pinned to 6, the box rises
    // by 4.8 mm and the circle drops by 19.2 mm.
    check(near(edgeLength(box, 0, 0), 40.0, 1e-5) && near(edgeLength(box, 0, 1), 20.0, 1e-5) &&
              near(vertexAt(box, 0, 0).v, 4.8, 1e-4) && near(vertexAt(box, 0, 1).v, 4.8, 1e-4) &&
              near(vertexAt(box, 0, 2).v, 24.8, 1e-4) && near(vertexAt(box, 0, 3).v, 24.8, 1e-4),
          "box tangent: the fixed 40x20 rectangle translates up 4.8 mm as one rigid frame");
    check(nearUV(centerOf(box, 1), {20, 10.8}, 1e-4) && near(box.profiles[1].radius, 6.0, 1e-6),
          "box tangent: the radius-6 circle center drops to 10.8 mm (6 mm above the moved bottom edge)");
    check(near(distanceToLine(box, 0, 0, centerOf(box, 1)), 6.0, 1e-6) && constraints::check(box).ok() &&
              validates(box),
          "box tangent: bottom edge is tangent to the circle and all accepted constraints check clean");
    checkAnalysis(constraints::analyze(box), 11, 8, 8, 3, false,
                  "box tangent: 11 variables, 8 independent equations, 3 remaining DOF");

    // Coincident + Concentric + Radius + Tangent (circle-circle) all at once.
    Sketch rings = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 5.0),
                               Profile::circle({40, 0}, 4.0)});
    check(constraints::add(rings, radius(0, 5.0)).id == 1, "rings fixture: Radius circle 0 = 5 (#1)");
    check(constraints::add(rings, radius(1, 3.0)).id == 2, "rings fixture: Radius circle 1 = 3 (#2)");
    check(constraints::add(rings, concentric(1, 2)).id == 3, "rings fixture: Concentric circles 1/2 (#3)");
    auto ringTangent = constraints::add(rings, tangentCircles(0, 1));
    check(ringTangent.ok() && ringTangent.id == 4, "rings fixture: Tangent circle 0 / circle 1 (#4)");
    // The shared center moves two circles (cost 2 per mm), the single circle
    // center costs 1 per mm: the 22 mm gap is closed by 14.667 + 7.333 mm.
    check(nearUV(centerOf(rings, 1), centerOf(rings, 2), 1e-6) &&
              nearUV(centerOf(rings, 0), {44.0 / 3.0, 0}, 1e-4) &&
              nearUV(centerOf(rings, 1), {68.0 / 3.0, 0}, 1e-4),
          "rings fixture: circles 1 and 2 remain concentric after the tangent solve");
    const double ringDistance = std::hypot(centerOf(rings, 1).u - centerOf(rings, 0).u,
                                           centerOf(rings, 1).v - centerOf(rings, 0).v);
    check(near(ringDistance, 8.0, 1e-6) && near(rings.profiles[0].radius, 5.0, 1e-7) &&
              near(rings.profiles[1].radius, 3.0, 1e-7) && near(rings.profiles[2].radius, 4.0, 1e-7),
          "rings fixture: circle 0 (r=5) is externally tangent to the concentric pair (r=3, r=4)");
    check(constraints::check(rings).ok() && validates(rings), "rings fixture: combined constraints check clean");
    // Radius(0), Radius(1), Concentric (2 equations), Tangent: 5 equations.
    checkAnalysis(constraints::analyze(rings), 9, 5, 5, 4, false,
                  "rings fixture: 9 variables, 5 independent equations, 4 remaining DOF");

    auto ringDrag = constraints::editPoint(rings, 1, 0, {0, 12});
    check(ringDrag.ok() && nearUV(centerOf(rings, 1), {0, 12}, 1e-6) &&
              nearUV(centerOf(rings, 2), {0, 12}, 1e-6) && near(rings.profiles[1].radius, 3.0, 1e-7) &&
              near(rings.profiles[2].radius, 4.0, 1e-7),
          "rings drag: dragging one of two welded centers moves both to preferred and keeps the radii");
    check(near(std::hypot(centerOf(rings, 1).u - centerOf(rings, 0).u,
                          centerOf(rings, 1).v - centerOf(rings, 0).v),
               8.0, 1e-6) && constraints::check(rings).ok(),
          "rings drag: tangency between the radius-5 circle and the concentric pair is preserved");
}

// ---------------------------------------------------------------------------
// editPoint / editDimension with new constraints
// ---------------------------------------------------------------------------

void testEditsWithNewConstraints() {
    // Parallel drag: the dragged endpoint follows preferred and the partner rotates.
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8})});
        check(constraints::add(s, parallel(0, 0, 1, 0)).id == 1, "parallel drag fixture: Parallel #1");
        auto drag = constraints::editPoint(s, 1, 1, {20, 10});
        check(drag.ok() && nearUV(vertexAt(s, 1, 1), {20, 10}, 1e-7),
              "parallel drag: the dragged endpoint reaches preferred");
        check(std::abs(normalizedCross(s, 0, 0, 1, 0)) <= 1e-6 && constraints::check(s).ok() && validates(s),
              "parallel drag: the pair stays parallel and the sketch checks clean");
    }

    // EqualLength drag: the dragged endpoint follows and both lengths stay equal.
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
        check(constraints::add(s, equalLength(0, 0, 1, 0)).id == 1, "equal length drag fixture: EqualLength #1");
        auto drag = constraints::editPoint(s, 0, 1, {16, 3});
        check(drag.ok() && nearUV(vertexAt(s, 0, 1), {16, 3}, 1e-7),
              "equal length drag: the dragged endpoint reaches preferred");
        check(near(edgeLength(s, 0, 0), edgeLength(s, 1, 0), 1e-6) && constraints::check(s).ok() &&
                  validates(s),
              "equal length drag: both edges keep matching lengths and the sketch checks clean");
    }

    // Angle drag: the dragged endpoint follows and the 60 degree angle is kept.
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
        check(constraints::add(s, angle(0, 0, 1, 0, 60.0)).id == 1, "angle drag fixture: Angle 60 #1");
        auto drag = constraints::editPoint(s, 0, 1, {12, 4});
        check(drag.ok() && nearUV(vertexAt(s, 0, 1), {12, 4}, 1e-7),
              "angle drag: the dragged endpoint reaches preferred");
        check(near(angleBetweenDeg(s, 0, 0, 1, 0), 60.0, 1e-3) && constraints::check(s).ok() && validates(s),
              "angle drag: the 60 degree angle is preserved while dragging");
    }

    // Concentric drag: the dragged center follows and the other center follows it.
    {
        Sketch s = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({10, 4}, 3.0)});
        check(constraints::add(s, concentric(0, 1)).id == 1, "concentric drag fixture: Concentric #1");
        auto drag = constraints::editPoint(s, 0, 0, {7, -3});
        check(drag.ok() && nearUV(centerOf(s, 0), {7, -3}, 1e-7) && nearUV(centerOf(s, 1), {7, -3}, 1e-6) &&
                  near(s.profiles[0].radius, 5.0, 1e-7) && near(s.profiles[1].radius, 3.0, 1e-7),
              "concentric drag: the dragged center follows preferred, the other center coincides at it and radii stay");
        check(constraints::check(s).ok() && validates(s), "concentric drag: sketch checks clean after the drag");
    }

    // A full editPoint regression with only old constraints + a circle radius variable.
    {
        Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(s, horizontal(0, 0)).id == 1, "old edit fixture: horizontal #1");
        check(constraints::add(s, vertical(0, 1)).id == 2, "old edit fixture: vertical #2");
        check(constraints::add(s, horizontal(0, 2)).id == 3, "old edit fixture: horizontal top #3");
        check(constraints::add(s, vertical(0, 3)).id == 4, "old edit fixture: vertical left #4");
        check(constraints::add(s, length(0, 0, 40.0)).id == 5, "old edit fixture: length 40 #5");
        check(constraints::add(s, length(0, 1, 30.0)).id == 6, "old edit fixture: length 30 #6");
        auto drag = constraints::editPoint(s, 0, 1, {55, 7});
        check(drag.ok() && nearUV(vertexAt(s, 0, 1), {55, 7}, 1e-6) &&
                  nearUV(vertexAt(s, 0, 0), {15, 7}, 1e-5) && nearUV(vertexAt(s, 0, 2), {55, 37}, 1e-5) &&
                  nearUV(vertexAt(s, 0, 3), {15, 37}, 1e-5),
              "old edit regression: dragging a fully dimensioned rectangle carries the whole frame");
        check(constraints::check(s).ok() && validates(s),
              "old edit regression: the dragged rectangle checks clean and validates");
        auto dim = constraints::editDimension(s, 0, 0, 50.0);
        check(dim.ok() && near(s.profiles[0].dimension(0), 50.0, 1e-6) &&
                  near(s.profiles[0].dimension(1), 30.0, 1e-6) &&
                  near(s.constraints[4].value, 50.0, 1e-9) && constraints::check(s).ok(),
              "old edit regression: editDimension on the Length-driven rectangle updates the Length value");
    }

    // editDimension on a circle with two conflicting stored Radius constraints
    // must be rejected with both ids involved and no side effects.
    {
        Sketch m = makeSketch({Profile::circle({0, 0}, 5.0)});
        m.constraints.push_back(radius(0, 6.0, 1));
        m.constraints.push_back(radius(0, 8.0, 2));
        const Sketch mBefore = m;
        auto conflict = constraints::editDimension(m, 0, 0, 7.0);
        check(conflict.code == Code::Conflict && conflict.id == 0 && !conflict.message.empty(),
              "editDimension: conflicting stored Radius constraints are rejected as Conflict");
        check(hasId(conflict.involved, 1) && hasId(conflict.involved, 2),
              "editDimension: involved names both conflicting Radius ids");
        checkNoSideEffects(mBefore, m, "editDimension: conflicting Radius rejection leaves the sketch unchanged");
    }

    // Redundant, identical stored Radius constraints are not a conflict: both
    // driving values follow the edited dimension.
    {
        Sketch m = makeSketch({Profile::circle({0, 0}, 6.0)});
        m.constraints.push_back(radius(0, 6.0, 1));
        m.constraints.push_back(radius(0, 6.0, 2));
        check(constraints::check(m).ok(), "editDimension redundant radius fixture: duplicate equal Radius constraints check clean");
        auto edit = constraints::editDimension(m, 0, 0, 7.0);
        check(edit.ok() && near(m.profiles[0].radius, 7.0, 1e-7) && near(m.constraints[0].value, 7.0, 1e-9) &&
                  near(m.constraints[1].value, 7.0, 1e-9) && constraints::check(m).ok(),
              "editDimension: redundant equal Radius constraints both follow the new dimension");
    }

    // editDimension on a circle that is tangent to a line with blocked geometry
    // is infeasible: the circle center is welded to a fixed point and a second
    // Radius constraint pins the partner, so the tangent equation cannot hold.
    {
        Sketch f = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({8, 0}, 3.0), segment({0, 0}, {8, 0})});
        check(constraints::add(f, coincident(0, 0, 2, 0)).id == 1, "edit conflict fixture: weld circle 0 center #1");
        check(constraints::add(f, coincident(1, 0, 2, 1)).id == 2, "edit conflict fixture: weld circle 1 center #2");
        check(constraints::add(f, length(2, 0, 8.0)).id == 3, "edit conflict fixture: fixed 8 mm span #3");
        check(constraints::add(f, radius(0, 5.0)).id == 4, "edit conflict fixture: Radius circle 0 = 5 (#4)");
        check(constraints::add(f, radius(1, 3.0)).id == 5, "edit conflict fixture: Radius circle 1 = 3 (#5)");
        check(constraints::add(f, tangentCircles(0, 1)).id == 6, "edit conflict fixture: Tangent #6");
        check(constraints::check(f).ok(), "edit conflict fixture: 5 + 3 = 8 tangent fixture checks clean");
        const Sketch fBefore = f;
        auto bad = constraints::editDimension(f, 0, 0, 6.0);
        check(bad.code == Code::Conflict && bad.id == 0 && !bad.message.empty(),
              "editDimension: growing the radius to 6 while the partner stays 3 at a fixed 8 mm span is Conflict");
        check(hasId(bad.involved, 4) && hasId(bad.involved, 5) && hasId(bad.involved, 6),
              "editDimension: involved names both Radius constraints and Tangent");
        checkNoSideEffects(fBefore, f, "editDimension: infeasible tangent radius edit leaves the sketch unchanged");
        check(constraints::check(f).ok() && near(f.profiles[0].radius, 5.0),
              "editDimension: the original tangent sketch still checks clean after the rejected edit");
    }

    // Circle + old Coincident: dragging the welded circle center moves the
    // segment endpoint and keeps the radius (radius variable must not disturb
    // the old point-only behaviour).
    {
        Sketch w = makeSketch({Profile::circle({0, 0}, 5.0), segment({3, 4}, {10, 4})});
        auto weld = constraints::add(w, coincident(0, 0, 1, 0));
        check(weld.ok() && weld.id == 1 && nearUV(centerOf(w, 0), {1.5, 2}) &&
                  nearUV(vertexAt(w, 1, 0), {1.5, 2}) && near(w.profiles[0].radius, 5.0, 1e-9),
              "circle coincident regression: circle center and segment endpoint merge at the midpoint, radius kept");
        auto drag = constraints::editPoint(w, 0, 0, {0, 0});
        check(drag.ok() && nearUV(centerOf(w, 0), {0, 0}) && nearUV(vertexAt(w, 1, 0), {0, 0}) &&
                  near(w.profiles[0].radius, 5.0, 1e-7) && constraints::check(w).ok(),
              "circle coincident regression: dragging the welded center keeps the weld and the radius");
    }
}

// ---------------------------------------------------------------------------
// eraseElement: prune / remap constraints that reference removed elements
// ---------------------------------------------------------------------------

// Profiles: 0 rectangle A (0,0)-(40,30); 1 circle C1 (60,0) r5; 2 circle C2
// (80,0) r5; 3 segment S3 (0,50)-(10,50); 4 segment S4 (20,50)-(20,60);
// 5 circle C5 (100,100) r4; 6 segment S6 (200,0)-(210,0); 7 circle C7 (205,20) r3.
Sketch eraseFixture() {
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30}), Profile::circle({60, 0}, 5.0),
                           Profile::circle({80, 0}, 5.0), segment({0, 50}, {10, 50}),
                           segment({20, 50}, {20, 60}), Profile::circle({100, 100}, 4.0),
                           segment({200, 0}, {210, 0}), Profile::circle({205, 20}, 3.0)});
    auto addOk = [&](const Constraint& c, int id, const std::string& name) {
        const auto r = constraints::add(s, c);
        check(r.ok() && r.id == id, "erase fixture: " + name + " accepted as #" + std::to_string(id));
    };
    addOk(horizontal(0, 0), 1, "horizontal bottom");
    addOk(vertical(0, 1), 2, "vertical right");
    addOk(parallel(0, 0, 3, 0), 3, "parallel rect-bottom/S3");
    addOk(perpendicular(3, 0, 4, 0), 4, "perpendicular S3/S4");
    addOk(equalLength(3, 0, 4, 0), 5, "equal length S3/S4");
    addOk(angle(3, 0, 4, 0, 90.0), 6, "right angle S3/S4");
    addOk(concentric(1, 2), 7, "concentric C1/C2");
    addOk(radius(1, 5.0), 8, "radius C1");
    addOk(tangentCircles(2, 5), 9, "tangent C2/C5");
    addOk(radius(7, 3.0), 10, "radius C7");
    addOk(tangentLineCircle(6, 0, 7), 11, "tangent S6/C7");
    addOk(parallel(3, 0, 0, 2), 12, "parallel S3/rect-top");
    check(s.constraints.size() == 12 && s.profiles.size() == 8, "erase fixture: 8 profiles and 12 constraints ready");
    check(constraints::check(s).ok() && constraints::violated(s).empty() && validates(s),
          "erase fixture: initial sketch checks clean and validates");
    return s;
}

void testEraseR17() {
    // (a) Erase one edge of the 4-edge rectangle (contour 0): the profile stays
    // as a 3-edge open chain and every constraint that references contour 0 is
    // pruned -- including #12 whose *second* contour is the rectangle.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 0, 0);
        check(s.profiles.size() == 8 && s.profiles[0].chain.size() == 3 && !s.profiles[0].closed(),
              "erase rect edge: rectangle loses one edge and stays as a 3-edge open chain");
        check(idsOf(s) == std::vector<int>({4, 5, 6, 7, 8, 9, 10, 11}),
              "erase rect edge: #1,#2,#3 (first contour) and #12 (second contour) are pruned, others remain");
        check(s.constraints[0].a.contour == 3 && s.constraints[0].b.contour == 4 &&
                  s.constraints[3].a.contour == 1 && s.constraints[3].b.contour == 2 &&
                  s.constraints[5].a.contour == 2 && s.constraints[5].b.contour == 5,
              "erase rect edge: surviving constraints keep their contour references");
        check(constraints::check(s).ok() && constraints::violated(s).empty(),
              "erase rect edge: the remaining sketch checks clean");
    }

    // (b) Erase circle contour 2 (whole profile removed): Concentric(1,2) is
    // pruned because its second contour is the circle, Tangent(2,5) because its
    // first contour is; higher contours shift and both a/b references remap.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 2, 0);
        check(s.profiles.size() == 7, "erase circle 2: the circle profile is removed");
        check(idsOf(s) == std::vector<int>({1, 2, 3, 4, 5, 6, 8, 10, 11, 12}),
              "erase circle 2: #7 (Concentric second contour) and #9 (Tangent first contour) are pruned");
        check(s.constraints[2].id == 3 && s.constraints[2].a.contour == 0 && s.constraints[2].b.contour == 2,
              "erase circle 2: #3 parallel(rect-bottom, S3) remaps S3 from contour 3 to 2");
        check(s.constraints[3].id == 4 && s.constraints[3].a.contour == 2 && s.constraints[3].b.contour == 3 &&
                  s.constraints[4].id == 5 && s.constraints[4].a.contour == 2 && s.constraints[4].b.contour == 3 &&
                  s.constraints[5].id == 6 && s.constraints[5].a.contour == 2 && s.constraints[5].b.contour == 3,
              "erase circle 2: Perpendicular/EqualLength/Angle remap both contours (3->2 and 4->3)");
        check(s.constraints[6].id == 8 && s.constraints[6].a.contour == 1 &&
                  near(s.profiles[1].radius, 5.0, 1e-7),
              "erase circle 2: Radius on the surviving circle C1 keeps contour 1 and its radius");
        check(s.constraints[7].id == 10 && s.constraints[7].a.contour == 6 && s.constraints[7].kind == ConstraintKind::Radius,
              "erase circle 2: Radius on C7 remaps contour 7 -> 6");
        check(s.constraints[8].id == 11 && s.constraints[8].a.contour == 5 && s.constraints[8].b.contour == 6 &&
                  s.constraints[8].kind == ConstraintKind::Tangent,
              "erase circle 2: line-circle Tangent remaps both the line (6->5) and the circle (7->6)");
        check(s.constraints[9].id == 12 && s.constraints[9].a.contour == 2 && s.constraints[9].b.contour == 0,
              "erase circle 2: #12 parallel(S3, rect-top) remaps S3 (3->2) and keeps the rectangle at 0");
        check(constraints::check(s).ok() && constraints::violated(s).empty() && validates(s),
              "erase circle 2: every remapped constraint still acts on the right geometry and checks clean");
    }

    // (c) Erase segment S3 (single-edge contour 3 => whole profile removed):
    // two-segment constraints whose *other* segment survives are still removed.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 3, 0);
        check(s.profiles.size() == 7 && s.profiles[3].chain.size() == 1 && !s.profiles[3].closed(),
              "erase S3: single-edge profile is removed as a whole and S4 shifts into index 3");
        check(idsOf(s) == std::vector<int>({1, 2, 7, 8, 9, 10, 11}),
              "erase S3: #3,#4,#5,#6,#12 (referencing S3) are pruned even though S4 survives");
        check(s.constraints[4].id == 9 && s.constraints[4].a.contour == 2 && s.constraints[4].b.contour == 4,
              "erase S3: Tangent circle 2 / C5 remaps C5 from contour 5 to 4");
        check(s.constraints[5].id == 10 && s.constraints[5].a.contour == 6 &&
                  s.constraints[6].id == 11 && s.constraints[6].a.contour == 5 && s.constraints[6].b.contour == 6,
              "erase S3: constraints on C7 and S6 remap 7->6 and 6->5");
        check(constraints::check(s).ok() && constraints::violated(s).empty(),
              "erase S3: surviving constraints on other profiles check clean");
    }

    // (d) Erase the tangent line S6 (contour 6): the line-circle Tangent is
    // pruned; the circle C7 shifts from 7 to 6 and its Radius follows.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 6, 0);
        check(s.profiles.size() == 7 && idsOf(s) == std::vector<int>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12}),
              "erase S6: the single-edge tangent line is removed and #11 (line-circle Tangent) is pruned");
        check(s.constraints[9].id == 10 && s.constraints[9].a.contour == 6 &&
                  near(s.profiles[6].radius, 3.0, 1e-7),
              "erase S6: Radius on C7 remaps contour 7 -> 6 and still targets the circle");
        check(constraints::check(s).ok() && constraints::violated(s).empty(),
              "erase S6: remaining constraints check clean");
    }

    // (e) Erase circle C7 (contour 7): Radius(7) and line-circle Tangent(.., 7)
    // are pruned; no other contour changes index.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 7, 0);
        check(s.profiles.size() == 7 && idsOf(s) == std::vector<int>({1, 2, 3, 4, 5, 6, 7, 8, 9, 12}),
              "erase C7: Radius and line-circle Tangent that refer to C7 are pruned");
        check(s.constraints[9].id == 12 && s.constraints[9].b.contour == 0 &&
                  s.constraints[8].id == 9 && s.constraints[8].b.contour == 5,
              "erase C7: constraints on lower contours keep their indices");
        check(constraints::check(s).ok() && constraints::violated(s).empty(),
              "erase C7: remaining constraints on the untouched geometry check clean");
    }

    // (f) Erase circle C1 (contour 1): the surviving circles C2/C5/C7 and both
    // rectangles/segments shift down; Concentric(1,2) and Radius(C1) are pruned.
    {
        Sketch s = eraseFixture();
        constraints::eraseElement(s, 1, 0);
        check(s.profiles.size() == 7 && idsOf(s) == std::vector<int>({1, 2, 3, 4, 5, 6, 9, 10, 11, 12}),
              "erase C1: only Radius(C1) and Concentric(C1,C2) are pruned; Tangent(C2,C5) stays");
        check(s.constraints[6].id == 9 && s.constraints[6].a.contour == 1 && s.constraints[6].b.contour == 4,
              "erase C1: Tangent(C2,C5) remaps both circle references (2->1 and 5->4)");
        check(s.constraints[7].id == 10 && s.constraints[7].a.contour == 6 &&
                  s.constraints[8].id == 11 && s.constraints[8].a.contour == 5 && s.constraints[8].b.contour == 6,
              "erase C1: radius on C7 and line-circle Tangent remap 7->6 and 6->5");
        check(s.constraints[1].id == 2 && s.constraints[1].a.contour == 0 &&
                  s.constraints[2].id == 3 && s.constraints[2].b.contour == 2,
              "erase C1: constraints with a lower first contour remap their second contour (S3: 3->2)");
        check(constraints::check(s).ok() && constraints::violated(s).empty() && validates(s),
              "erase C1: remapped tangent constraints still hold on the surviving circles and check clean");
    }

    // (g) Erasing a 3-edge chain edge keeps the profile as a 2-edge chain; the
    // constraints that referenced it are pruned and the remaining contours are
    // untouched.  Erasing one of the remaining two edges then removes the whole
    // profile and remaps higher contour references.
    {
        Sketch s = makeSketch({polyline({UV{0, 0}, UV{10, 0}, UV{10, 10}, UV{0, 10}}),
                               Profile::circle({30, 0}, 4.0), segment({0, 30}, {10, 30})});
        check(constraints::add(s, horizontal(0, 0)).id == 1, "erase 3-chain fixture: horizontal on chain edge 0 #1");
        check(constraints::add(s, vertical(0, 1)).id == 2, "erase 3-chain fixture: vertical on chain edge 1 #2");
        check(constraints::add(s, parallel(2, 0, 0, 2)).id == 3,
              "erase 3-chain fixture: parallel segment/chain-edge-2 #3");
        check(constraints::add(s, radius(1, 4.0)).id == 4, "erase 3-chain fixture: Radius on the circle #4");
        check(constraints::check(s).ok(), "erase 3-chain fixture: initial sketch checks clean");
        constraints::eraseElement(s, 0, 0);
        check(s.profiles.size() == 3 && s.profiles[0].chain.size() == 2 && !s.profiles[0].closed(),
              "erase 3-chain edge: a 3-edge chain becomes a 2-edge chain and stays");
        check(idsOf(s) == std::vector<int>({4}),
              "erase 3-chain edge: #1,#2 (first contour) and #3 (second contour) are pruned");
        check(s.profiles[1].radius == 4.0 && constraints::check(s).ok(),
              "erase 3-chain edge: the circle and its Radius constraint are untouched and check clean");
        constraints::eraseElement(s, 0, 0);
        check(s.profiles.size() == 2 && near(s.profiles[0].radius, 4.0),
              "erase 3-chain edge again: the 2-edge profile is removed as a whole and the circle shifts to index 0");
        check(idsOf(s) == std::vector<int>({4}) && s.constraints[0].a.contour == 0 &&
                  constraints::check(s).ok(),
              "erase 3-chain edge again: the Radius constraint on the shifted circle remaps 1 -> 0 and checks clean");
    }
}

// ---------------------------------------------------------------------------
// analyze(): variables, equations, rank, remaining DOF, violations
// ---------------------------------------------------------------------------

void testAnalyzeR17() {
    // Empty sketch: no variables, no equations.
    {
        Sketch empty = makeSketch({});
        const Sketch snap = empty;
        const Analysis a = constraints::analyze(empty);
        checkAnalysis(a, 0, 0, 0, 0, false, "analyze empty sketch: no variables/equations/DOF");
        check(a.violated.empty(), "analyze empty sketch: nothing violated");
        check(sameSketch(snap, empty), "analyze empty sketch: sketch is not modified");
    }

    // Blank rectangle: 4 vertices = 8 variables, no equations.
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        const Sketch snap = rect;
        const Analysis a = constraints::analyze(rect);
        checkAnalysis(a, 8, 0, 0, 8, false, "analyze blank rectangle: 8 variables and 8 remaining DOF");
        check(a.violated.empty(), "analyze blank rectangle: nothing violated");
        check(sameSketch(snap, rect), "analyze blank rectangle: sketch is not modified");
    }

    // Rectangle + Horizontal + Vertical: 2 independent equations, DOF 8 -> 6.
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(rect, horizontal(0, 0)).id == 1, "analyze H/V fixture: horizontal #1");
        check(constraints::add(rect, vertical(0, 1)).id == 2, "analyze H/V fixture: vertical #2");
        const Analysis a = constraints::analyze(rect);
        checkAnalysis(a, 8, 2, 2, 6, false, "analyze rectangle + H + V: 2 equations, rank 2, DOF 6");
        check(a.violated.empty(), "analyze rectangle + H + V: nothing violated");
    }

    // Rectangle with all four H/V sides: DOF 4 (translation + width + height).
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(rect, horizontal(0, 0)).id == 1, "analyze 4xH/V fixture: H0 #1");
        check(constraints::add(rect, vertical(0, 1)).id == 2, "analyze 4xH/V fixture: V1 #2");
        check(constraints::add(rect, horizontal(0, 2)).id == 3, "analyze 4xH/V fixture: H2 #3");
        check(constraints::add(rect, vertical(0, 3)).id == 4, "analyze 4xH/V fixture: V3 #4");
        const Analysis a = constraints::analyze(rect);
        checkAnalysis(a, 8, 4, 4, 4, false, "analyze rectangle + 4x H/V: rank 4, remaining DOF 4");
        check(a.violated.empty() && constraints::check(rect).ok(), "analyze 4xH/V: geometry checks clean");
    }

    // Rectangle + 4x H/V + two driving lengths: DOF 2 (translation only).
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(rect, horizontal(0, 0)).id == 1, "analyze full rectangle: H0 #1");
        check(constraints::add(rect, vertical(0, 1)).id == 2, "analyze full rectangle: V1 #2");
        check(constraints::add(rect, horizontal(0, 2)).id == 3, "analyze full rectangle: H2 #3");
        check(constraints::add(rect, vertical(0, 3)).id == 4, "analyze full rectangle: V3 #4");
        check(constraints::add(rect, length(0, 0, 40.0)).id == 5, "analyze full rectangle: length 40 #5");
        check(constraints::add(rect, length(0, 1, 30.0)).id == 6, "analyze full rectangle: length 30 #6");
        const Analysis a = constraints::analyze(rect);
        checkAnalysis(a, 8, 6, 6, 2, false,
                      "analyze fully dimensioned rectangle: 6 independent equations, 2 remaining translational DOF");
        check(a.violated.empty() && constraints::check(rect).ok(), "analyze full rectangle: checks clean");
        auto edit = constraints::editDimension(rect, 0, 1, 35.0);
        check(edit.ok() && constraints::check(rect).ok(), "analyze full rectangle: resize edit still accepted");
        const Analysis afterEdit = constraints::analyze(rect);
        checkAnalysis(afterEdit, 8, 6, 6, 2, false,
                      "analyze fully dimensioned rectangle after resize: rank and DOF unchanged");
    }

    // Redundant but consistent top length: the equation count exceeds the rank.
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(rect, horizontal(0, 0)).id == 1, "analyze redundant fixture: H0 #1");
        check(constraints::add(rect, vertical(0, 1)).id == 2, "analyze redundant fixture: V1 #2");
        check(constraints::add(rect, horizontal(0, 2)).id == 3, "analyze redundant fixture: H2 #3");
        check(constraints::add(rect, vertical(0, 3)).id == 4, "analyze redundant fixture: V3 #4");
        check(constraints::add(rect, length(0, 0, 40.0)).id == 5, "analyze redundant fixture: bottom length 40 #5");
        const auto top = constraints::add(rect, length(0, 2, 40.0));
        check(top.ok() && top.id == 6, "analyze redundant fixture: top length 40 accepted as a consistent redundant #6");
        check(constraints::check(rect).ok(), "analyze redundant fixture: redundant system still checks clean");
        const Analysis a = constraints::analyze(rect);
        check(a.variables == 8 && a.equations == 6, "analyze redundant rectangle: 8 variables and 6 equations");
        check(a.rank == 5 && a.remainingDof == 3,
              "analyze redundant rectangle: the redundant top length adds no rank (rank 5, DOF 3)");
        check(a.overConstrained && a.violated.empty(),
              "analyze redundant rectangle: consistent redundancy is reported as overConstrained without violations");
    }

    // Two free segments: Parallel / Perpendicular / Angle each remove one DOF.
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 10})});
        check(constraints::add(s, parallel(0, 0, 1, 0)).id == 1, "analyze parallel: Parallel #1");
        checkAnalysis(constraints::analyze(s), 8, 1, 1, 7, false,
                      "analyze two segments + Parallel: 1 equation, rank 1, 7 remaining DOF");
        auto eq = constraints::add(s, equalLength(0, 0, 1, 0));
        check(eq.ok() && eq.id == 2 && constraints::check(s).ok(), "analyze parallel: EqualLength #2 accepted");
        checkAnalysis(constraints::analyze(s), 8, 2, 2, 6, false,
                      "analyze Parallel + EqualLength: 2 independent equations, 6 remaining DOF");
        auto len = constraints::add(s, length(0, 0, 12.0));
        check(len.ok() && len.id == 3 && constraints::check(s).ok(), "analyze parallel: Length 12 #3 accepted");
        checkAnalysis(constraints::analyze(s), 8, 3, 3, 5, false,
                      "analyze Parallel + EqualLength + Length: 3 independent equations, 5 remaining DOF");
        auto badAdd = constraints::add(s, length(1, 0, 20.0));
        check(badAdd.code == Code::Conflict, "analyze parallel: contradictory second length is rejected");
        checkAnalysis(constraints::analyze(s), 8, 3, 3, 5, false,
                      "analyze parallel: rejected conflict does not change the analysis");
    }
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
        check(constraints::add(s, perpendicular(0, 0, 1, 0)).id == 1, "analyze perpendicular: Perpendicular #1");
        checkAnalysis(constraints::analyze(s), 8, 1, 1, 7, false,
                      "analyze two segments + Perpendicular: 1 equation, rank 1, 7 remaining DOF");
        auto ang = constraints::add(s, angle(0, 0, 1, 0, 90.0));
        check(ang.ok() && ang.id == 2 && constraints::check(s).ok(),
              "analyze perpendicular: Angle 90 is accepted as a consistent redundant constraint");
        const Analysis a = constraints::analyze(s);
        check(a.variables == 8 && a.equations == 2, "analyze Perpendicular + Angle 90: 2 equations");
        check(a.rank == 1 && a.remainingDof == 7 && a.overConstrained && a.violated.empty(),
              "analyze Perpendicular + Angle 90: redundant system has rank 1, DOF 7 and overConstrained=true");
    }
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 5})});
        check(constraints::add(s, angle(0, 0, 1, 0, 60.0)).id == 1, "analyze angle: Angle 60 #1");
        checkAnalysis(constraints::analyze(s), 8, 1, 1, 7, false,
                      "analyze two segments + Angle 60: 1 equation, rank 1, 7 remaining DOF");
    }
    {
        // Coincident still contributes two equations.
        Sketch weld = makeSketch({segment({0, 0}, {10, 0}), segment({12, 3}, {22, 3})});
        check(constraints::add(weld, coincident(0, 1, 1, 0)).id == 1, "analyze coincident: Coincident #1");
        checkAnalysis(constraints::analyze(weld), 8, 2, 2, 6, false,
                      "analyze two welded segments: Coincident gives 2 equations, rank 2, 6 remaining DOF");
    }

    // Circles: the radius is an extra variable (2 center + 1 radius).
    {
        Sketch bare = makeSketch({Profile::circle({0, 0}, 5.0)});
        checkAnalysis(constraints::analyze(bare), 3, 0, 0, 3, false,
                      "analyze bare circle: 3 variables (center u, center v, radius), 3 remaining DOF");
        auto rad = constraints::add(bare, radius(0, 8.0));
        check(rad.ok() && rad.id == 1, "analyze radius circle: Radius 8 #1");
        checkAnalysis(constraints::analyze(bare), 3, 1, 1, 2, false,
                      "analyze circle + Radius: 1 equation, rank 1, 2 remaining DOF (translation)");
        auto drag = constraints::editPoint(bare, 0, 0, {4, 4});
        check(drag.ok() && constraints::check(bare).ok(), "analyze radius circle: center drag accepted");
        checkAnalysis(constraints::analyze(bare), 3, 1, 1, 2, false,
                      "analyze circle + Radius after drag: DOF unchanged");
    }
    {
        Sketch two = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({10, 4}, 3.0)});
        checkAnalysis(constraints::analyze(two), 6, 0, 0, 6, false,
                      "analyze two bare circles: 6 variables (2 centers + 2 radii)");
        check(constraints::add(two, concentric(0, 1)).id == 1, "analyze concentric: Concentric #1");
        checkAnalysis(constraints::analyze(two), 6, 2, 2, 4, false,
                      "analyze two circles + Concentric: 2 equations, rank 2, 4 remaining DOF");
        check(constraints::add(two, radius(0, 5.0)).id == 2, "analyze concentric: Radius circle 0 #2");
        checkAnalysis(constraints::analyze(two), 6, 3, 3, 3, false,
                      "analyze Concentric + one Radius: 3 independent equations, 3 remaining DOF");
        check(constraints::add(two, radius(1, 3.0)).id == 3, "analyze concentric: Radius circle 1 #3");
        checkAnalysis(constraints::analyze(two), 6, 4, 4, 2, false,
                      "analyze Concentric + two Radii: 4 independent equations, 2 remaining translational DOF");
        check(constraints::check(two).ok(), "analyze concentric: full concentric/radius fixture checks clean");
    }
    {
        Sketch lc = makeSketch({segment({0, 0}, {10, 0}), Profile::circle({5, 10}, 5.0)});
        check(constraints::add(lc, tangentLineCircle(0, 0, 1)).id == 1, "analyze tangent line-circle: Tangent #1");
        checkAnalysis(constraints::analyze(lc), 7, 1, 1, 6, false,
                      "analyze line + circle + Tangent: 7 variables, 1 equation, 6 remaining DOF");
        Sketch cc = makeSketch({Profile::circle({0, 0}, 5.0), Profile::circle({20, 0}, 3.0)});
        check(constraints::add(cc, tangentCircles(0, 1)).id == 1, "analyze tangent circles: Tangent #1");
        checkAnalysis(constraints::analyze(cc), 6, 1, 1, 5, false,
                      "analyze two circles + Tangent: 6 variables, 1 equation, 5 remaining DOF");
    }

    // A violated system: perturbed rectangle + violated Radius.
    {
        Sketch rect = makeSketch({Profile::rectangle({0, 0}, {40, 30})});
        check(constraints::add(rect, horizontal(0, 0)).id == 1, "analyze violated fixture: horizontal #1");
        check(constraints::add(rect, length(0, 0, 40.0)).id == 2, "analyze violated fixture: length 40 #2");
        rect.profiles[0].setVertex(1, {55, 3});
        const Analysis bad = constraints::analyze(rect);
        check(bad.variables == 8 && bad.equations == 2 && bad.rank == 2 && bad.remainingDof == 6,
              "analyze violated rectangle: rank and DOF are still reported at the current geometry");
        check(bad.overConstrained && hasId(bad.violated, 1) && hasId(bad.violated, 2),
              "analyze violated rectangle: both violated ids are reported and overConstrained is true");
        check(hasId(constraints::violated(rect), 1) && hasId(constraints::violated(rect), 2),
              "analyze violated rectangle: violated() agrees with analyze()");
        rect.profiles[0].setVertex(1, {40, 0});
        const Analysis restored = constraints::analyze(rect);
        checkAnalysis(restored, 8, 2, 2, 6, false,
                      "analyze violated rectangle: restoring the geometry clears the violations");
        check(restored.violated.empty(), "analyze violated rectangle: restored system has no violations");
    }
    {
        Sketch circle = makeSketch({Profile::circle({0, 0}, 5.0)});
        check(constraints::add(circle, radius(0, 8.0)).id == 1, "analyze violated circle: Radius 8 #1");
        circle.profiles[0].radius = 6.0;
        const Analysis bad = constraints::analyze(circle);
        checkAnalysis(bad, 3, 1, 1, 2, true, "analyze violated circle: violated Radius gives overConstrained=true");
        check(bad.violated.size() == 1 && hasId(bad.violated, 1),
              "analyze violated circle: Radius id is reported as violated");
        circle.profiles[0].radius = 8.0;
        const Analysis good = constraints::analyze(circle);
        checkAnalysis(good, 3, 1, 1, 2, false, "analyze restored circle: violation cleared, overConstrained=false");
        check(good.violated.empty(), "analyze restored circle: no violations after restoring the radius");
    }
    {
        // A violated direction constraint (new kind) is reported like any other.
        Sketch pv = makeSketch({segment({0, 0}, {10, 0}), segment({0, 5}, {10, 8})});
        check(constraints::add(pv, parallel(0, 0, 1, 0)).id == 1, "analyze violated parallel: Parallel #1");
        const Sketch accepted = pv;
        pv.profiles[1].setVertex(1, {10, 12});
        const Analysis bad = constraints::analyze(pv);
        check(bad.variables == 8 && bad.equations == 1 && bad.rank == 1 && bad.remainingDof == 7,
              "analyze violated parallel: counts and rank are reported at the perturbed geometry");
        check(bad.overConstrained && bad.violated.size() == 1 && hasId(bad.violated, 1),
              "analyze violated parallel: the perturbed Parallel id is violated and overConstrained is true");
        check(hasId(constraints::violated(pv), 1), "analyze violated parallel: violated() agrees with analyze()");
        // Re-solving is not analyze's job; restoring the accepted parallel
        // configuration clears the violation.
        pv = accepted;
        const Analysis restored = constraints::analyze(pv);
        check(restored.violated.empty() && !restored.overConstrained && restored.rank == 1,
              "analyze violated parallel: restoring a parallel configuration clears the violation");
    }

    // Invalid references inside analyze(): reported as violated, no crash, not
    // counted among the equations.
    {
        Sketch bad = makeSketch({Profile::rectangle({0, 0}, {10, 10}), Profile::circle({20, 0}, 4.0)});
        bad.constraints.push_back(radius(0, 5.0, 1));             // Radius on a rectangle
        bad.constraints.push_back(angle(0, 0, 0, 1, 0.0, 2));      // Angle 0 is invalid
        bad.constraints.push_back(tangentLineCircle(1, 0, 0, 3)); // reverse circle/line order
        bad.constraints.push_back(concentric(1, 1, 4));            // self concentric: valid but trivial? (see below)
        const Sketch snap = bad;
        const Analysis a = constraints::analyze(bad);
        check(a.variables == 11, "analyze invalid refs: circle radius adds a variable (8 + 3 = 11)");
        check(hasId(a.violated, 1) && hasId(a.violated, 2) && hasId(a.violated, 3),
              "analyze invalid refs: all invalid ids are listed as violated without throwing");
        check(a.overConstrained, "analyze invalid refs: overConstrained is true when references are invalid");
        check(sameSketch(snap, bad), "analyze invalid refs: sketch is not modified");
        const auto checkResult = constraints::check(bad);
        check(checkResult.code == Code::InvalidReference && hasId(checkResult.involved, 1) &&
                  hasId(checkResult.involved, 2) && hasId(checkResult.involved, 3),
              "check invalid refs: InvalidReference lists the invalid stored ids");
        const auto violatedIds = constraints::violated(bad);
        check(hasId(violatedIds, 1) && hasId(violatedIds, 2) && hasId(violatedIds, 3),
              "violated invalid refs: invalid stored constraints count as violated");
    }

    // Degenerate geometry must not crash analyze().
    {
        Sketch broken = makeSketch({Profile{UV{0, 0}, {Segment{UV{0, 0}, std::nullopt, std::nullopt}}, 0.0}});
        broken.constraints.push_back(horizontal(0, 0, 1));
        const Analysis a = constraints::analyze(broken);
        check(a.variables == 4 && a.equations == 1 && a.rank <= 1 && a.remainingDof >= 3,
              "analyze degenerate geometry: reports counts without throwing or crashing");
        check(!a.overConstrained, "analyze degenerate geometry: a single horizontal equation is not over-constrained");
    }
}

// ---------------------------------------------------------------------------
// Invalid references / values
// ---------------------------------------------------------------------------

void testInvalidR17() {
    Sketch s = makeSketch({Profile::rectangle({0, 0}, {10, 10}), Profile::circle({20, 0}, 5.0),
                           Profile::circle({30, 0}, 3.0), segment({0, 20}, {10, 20}),
                           segment({20, 20}, {30, 30}), arcProfileAt({0, 40}, {10, 40}, {5, 45})});
    const Sketch before = s;

    expectInvalid(s, parallel(9, 0, 3, 0), "invalid Parallel: first contour out of range");
    expectInvalid(s, parallel(0, 0, 9, 0), "invalid Parallel: second contour out of range");
    expectInvalid(s, parallel(0, 9, 3, 0), "invalid Parallel: first edge out of range");
    expectInvalid(s, parallel(0, 0, 3, 9), "invalid Parallel: edgeB out of range");
    expectInvalid(s, parallel(1, 0, 3, 0), "invalid Parallel: circle used as a straight line");
    expectInvalid(s, parallel(3, 0, 1, 0), "invalid Parallel: circle used as the second straight line");
    expectInvalid(s, parallel(5, 0, 3, 0), "invalid Parallel: arc used as a straight line");
    expectInvalid(s, perpendicular(1, 0, 3, 0), "invalid Perpendicular: circle used as first line");
    expectInvalid(s, perpendicular(3, 0, 1, 0), "invalid Perpendicular: circle used as second line");
    expectInvalid(s, perpendicular(3, 0, 5, 0), "invalid Perpendicular: arc used as second line");
    expectInvalid(s, equalLength(1, 0, 3, 0), "invalid EqualLength: circle used as first line");
    expectInvalid(s, equalLength(3, 0, 5, 0), "invalid EqualLength: arc used as second line");
    expectInvalid(s, angle(3, 0, 1, 0, 45.0), "invalid Angle: circle used as second line");
    expectInvalid(s, angle(3, 9, 4, 0, 45.0), "invalid Angle: first edge out of range");
    expectInvalid(s, angle(3, 0, 4, 9, 45.0), "invalid Angle: edgeB out of range");
    expectInvalid(s, angle(3, 0, 4, 0, 0.0), "invalid Angle: 0 degrees");
    expectInvalid(s, angle(3, 0, 4, 0, 180.0), "invalid Angle: 180 degrees");
    expectInvalid(s, angle(3, 0, 4, 0, -30.0), "invalid Angle: negative degrees");
    expectInvalid(s, angle(3, 0, 4, 0, 200.0), "invalid Angle: above 180 degrees");
    expectInvalid(s, angle(3, 0, 4, 0, std::numeric_limits<double>::quiet_NaN()), "invalid Angle: NaN degrees");
    expectInvalid(s, angle(3, 0, 4, 0, std::numeric_limits<double>::infinity()), "invalid Angle: infinite degrees");
    expectInvalid(s, radius(3, 5.0), "invalid Radius: straight line is not a circle");
    expectInvalid(s, radius(5, 5.0), "invalid Radius: arc is not a circle");
    expectInvalid(s, radius(99, 5.0), "invalid Radius: contour out of range");
    {
        Constraint c = radius(1, 5.0);
        c.a.vertex = 1;
        expectInvalid(s, c, "invalid Radius: a circle only exposes vertex 0");
    }
    expectInvalid(s, radius(1, 0.0), "invalid Radius: zero value");
    expectInvalid(s, radius(1, -2.0), "invalid Radius: negative value");
    expectInvalid(s, radius(1, std::numeric_limits<double>::quiet_NaN()), "invalid Radius: NaN value");
    expectInvalid(s, radius(1, std::numeric_limits<double>::infinity()), "invalid Radius: infinite value");
    expectInvalid(s, concentric(1, 3), "invalid Concentric: circle + straight line");
    expectInvalid(s, concentric(3, 1), "invalid Concentric: straight line + circle");
    expectInvalid(s, concentric(3, 4), "invalid Concentric: two straight lines");
    expectInvalid(s, concentric(5, 1), "invalid Concentric: arc + circle");
    expectInvalid(s, concentric(1, 9), "invalid Concentric: second contour out of range");
    expectInvalid(s, concentric(9, 1), "invalid Concentric: first contour out of range");
    expectInvalid(s, tangentLineCircle(1, 0, 3), "invalid Tangent: reverse circle/line order is not supported");
    expectInvalid(s, tangentLineCircle(3, 0, 4), "invalid Tangent: line-line is not a tangent pair");
    expectInvalid(s, tangentLineCircle(5, 0, 1), "invalid Tangent: arc as the first reference");
    expectInvalid(s, tangentLineCircle(3, 0, 5), "invalid Tangent: arc is not a circle");
    expectInvalid(s, tangentLineCircle(3, 9, 1), "invalid Tangent: line edge out of range");
    expectInvalid(s, tangentLineCircle(9, 0, 1), "invalid Tangent: first contour out of range");
    expectInvalid(s, tangentLineCircle(3, 0, 9), "invalid Tangent: second contour out of range");
    {
        Constraint c = tangentLineCircle(3, 0, 1);
        c.a.vertex = 7;
        expectInvalid(s, c, "invalid Tangent: a.vertex out of range");
    }
    expectInvalid(s, horizontal(1, 0), "invalid Horizontal: circle is not a line");
    expectInvalid(s, vertical(5, 0), "invalid Vertical: arc is not a line");
    expectInvalid(s, length(1, 0, 10.0), "invalid Length: circle is not a line");
    expectInvalid(s, length(3, 0, -4.0), "invalid Length: negative value");

    check(s.constraints.empty(), "invalid references: nothing was stored by any rejected add");
    checkNoSideEffects(before, s, "invalid references: all rejected adds leave the sketch byte-identical");
    auto firstValid = constraints::add(s, horizontal(3, 0));
    check(firstValid.ok() && firstValid.id == 1,
          "invalid references: rejected adds do not consume ids (first valid constraint gets #1)");
    check(constraints::check(s).ok(), "invalid references: the sketch still checks clean after the valid add");

    // Stored invalid constraints: check() / violated() / analyze() / describe().
    Sketch bad = makeSketch({Profile::rectangle({0, 0}, {10, 10}), Profile::circle({20, 0}, 4.0)});
    bad.constraints.push_back(radius(0, 5.0, 1));
    bad.constraints.push_back(angle(0, 0, 0, 1, 0.0, 2));
    bad.constraints.push_back(tangentLineCircle(1, 0, 0, 3));
    const auto badCheck = constraints::check(bad);
    check(badCheck.code == Code::InvalidReference && hasId(badCheck.involved, 1) &&
              hasId(badCheck.involved, 2) && hasId(badCheck.involved, 3) && !badCheck.message.empty(),
          "check: stored invalid Radius/Angle/Tangent records return InvalidReference with their ids");
    const auto badViolated = constraints::violated(bad);
    check(hasId(badViolated, 1) && hasId(badViolated, 2) && hasId(badViolated, 3),
          "violated: stored invalid new constraints are reported as violated");
    const Analysis badAnalysis = constraints::analyze(bad);
    check(badAnalysis.variables == 11 && badAnalysis.equations == 0 && badAnalysis.rank == 0 &&
              badAnalysis.remainingDof == 11 && badAnalysis.overConstrained,
          "analyze: stored invalid new constraints are skipped as equations, reported as violated");
    check(hasId(badAnalysis.violated, 1) && hasId(badAnalysis.violated, 2) && hasId(badAnalysis.violated, 3),
          "analyze: all stored invalid ids are violated");
    check(!constraints::describe(bad, bad.constraints[0]).empty() &&
              contains(constraints::describe(bad, bad.constraints[0]), "Radius"),
          "describe: a stored invalid Radius record still produces readable text");

    // check() reports conflict for a residual beyond tolerance on a new kind.
    Sketch residualBad = makeSketch({Profile::circle({0, 0}, 5.0)});
    check(constraints::add(residualBad, radius(0, 8.0)).id == 1, "check residual fixture: Radius 8 accepted");
    residualBad.profiles[0].radius = 10.0;
    const auto residualCheck = constraints::check(residualBad);
    check(residualCheck.code == Code::Conflict && hasId(residualCheck.involved, 1),
          "check: a satisfied-by-value Radius that drifted returns Conflict with its id");
    residualBad.profiles[0].radius = 0.0;
    const auto zeroRadiusCheck = constraints::check(residualBad);
    check(zeroRadiusCheck.code == Code::InvalidGeometry || zeroRadiusCheck.code == Code::InvalidReference,
          "check: a zero-radius circle in a stored sketch is reported as invalid geometry/reference");
}

// ---------------------------------------------------------------------------
// Existing Coincident / H / V / Length regression inside the R17 suite
// ---------------------------------------------------------------------------

void testExistingRegressionR17() {
    {
        Sketch s = makeSketch({Profile::rectangle({0, 0}, {40, 30}), segment({100, 0}, {110, 0})});
        check(constraints::add(s, horizontal(0, 0)).id == 1, "regression: rectangle H bottom #1");
        check(constraints::add(s, vertical(0, 1)).id == 2, "regression: rectangle V right #2");
        check(constraints::add(s, horizontal(0, 2)).id == 3, "regression: rectangle H top #3");
        check(constraints::add(s, vertical(0, 3)).id == 4, "regression: rectangle V left #4");
        check(constraints::add(s, length(0, 0, 40.0)).id == 5, "regression: rectangle length 40 #5");
        check(constraints::add(s, length(0, 1, 30.0)).id == 6, "regression: rectangle length 30 #6");
        check(constraints::check(s).ok() && constraints::violated(s).empty() && validates(s),
              "regression: H/V/Length rectangle checks clean and validates");
        auto dup = constraints::add(s, horizontal(0, 0));
        check(dup.code == Code::Duplicate && hasId(dup.involved, 1),
              "regression: duplicate Horizontal on the same edge is rejected with the existing id");
        const Sketch before = s;
        auto badLength = constraints::add(s, length(0, 0, 50.0));
        check(badLength.code == Code::Conflict && hasId(badLength.involved, 5) && !badLength.message.empty(),
              "regression: a different Length on the same edge conflicts with the existing length");
        checkNoSideEffects(before, s, "regression: rejected length conflict leaves the sketch unchanged");
        auto edit = constraints::editDimension(s, 0, 0, 50.0);
        check(edit.ok() && near(s.profiles[0].dimension(0), 50.0, 1e-6) &&
                  near(s.profiles[0].dimension(1), 30.0, 1e-6) && near(s.constraints[4].value, 50.0, 1e-9) &&
                  constraints::check(s).ok(),
              "regression: editDimension on the Length-driven rectangle updates the value and resizes");
    }
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0}), segment({12, 3}, {22, 3})});
        auto merge = constraints::add(s, coincident(0, 1, 1, 0));
        check(merge.ok() && merge.id == 1 && nearUV(vertexAt(s, 0, 1), {11, 1.5}) &&
                  nearUV(vertexAt(s, 1, 0), {11, 1.5}),
              "regression: Coincident merges two segment endpoints at the midpoint");
        check(constraints::violated(s).empty() && constraints::check(s).ok() && validates(s),
              "regression: merged segments check clean and validate");
        const auto dup = constraints::add(s, coincident(1, 0, 0, 1));
        check(dup.code == Code::Duplicate && hasId(dup.involved, 1),
              "regression: reversed Coincident pair is Duplicate");
        auto drag = constraints::editPoint(s, 0, 1, {15, 4});
        check(drag.ok() && nearUV(vertexAt(s, 0, 1), {15, 4}) && nearUV(vertexAt(s, 1, 0), {15, 4}) &&
                  constraints::check(s).ok(),
              "regression: dragging a welded endpoint moves both endpoints to preferred");
    }
    {
        Sketch s = makeSketch({segment({0, 0}, {10, 0})});
        check(constraints::add(s, horizontal(0, 0)).id == 1, "regression: horizontal #1");
        check(constraints::add(s, length(0, 0, 10.0)).id == 2, "regression: length #2");
        auto edit = constraints::editDimension(s, 0, 0, 25.0);
        check(edit.ok() && near(s.profiles[0].dimension(0), 25.0, 1e-6) &&
                  near(s.constraints[1].value, 25.0, 1e-9) && constraints::check(s).ok(),
              "regression: editDimension on a horizontal length-driven segment resizes it and updates the value");
        const Sketch before = s;
        auto bad = constraints::add(s, vertical(0, 0));
        check(bad.code == Code::Conflict && hasId(bad.involved, 3) && hasId(bad.involved, 1) &&
                  !bad.message.empty(),
              "regression: Vertical on a horizontal edge returns Conflict with both ids involved");
        checkNoSideEffects(before, s, "regression: H+V conflict leaves the sketch unchanged");
        auto next = constraints::add(s, horizontal(0, 0));
        check(next.code == Code::Duplicate, "regression: failed conflict did not consume an id or corrupt the sketch");
    }
    {
        Sketch half = makeSketch({arcProfileAt({0, 0}, {10, 0}, {5, 5})});
        check(near(half.profiles[0].dimension(0), 5.0, 1e-9), "regression: arc fixture has radius 5");
        auto arcLen = constraints::add(half, length(0, 0, 20.0));
        check(arcLen.code == Code::InvalidReference && contains(arcLen.message, "arc") &&
                  contains(arcLen.message, "straight"),
              "regression: Length on an arc is still rejected with an arc/straight message");
        auto arcEdit = constraints::editDimension(half, 0, 0, 8.0);
        check(arcEdit.ok() && near(half.profiles[0].dimension(0), 8.0, 1e-9) && constraints::check(half).ok(),
              "regression: editDimension on an arc still works and the radius variable does not disturb it");
    }
}

}  // namespace

void verifyConstraintsR17() {
    passed = 0;
    testMetadataR17();
    testParallelAndPerpendicular();
    testEqualLength();
    testConcentric();
    testRadius();
    testAngle();
    testTangentLineCircle();
    testTangentCircles();
    testCombinedConstraints();
    testEditsWithNewConstraints();
    testEraseR17();
    testAnalyzeR17();
    testInvalidR17();
    testExistingRegressionR17();
    std::cout << "constraints_r17: " << passed << " checks passed" << std::endl;
}
