// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// R19 advanced modelling checks: two-section loft and single-path sweep.
// Only the public advanced API plus Solid/Document are exercised here; all
// expected volumes and bounds are analytic or cross-checked against OCCT.
#include <rad3d/advanced.hpp>
#include <rad3d/document.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace rad3d;

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kSqrtHalf = 0.70710678118654752440; // cos(45 deg) = sin(45 deg)
int passCount = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAIL: " + what);
    ++passCount;
    std::cout << "PASS " << what << '\n';
}

bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

double volumeTolerance(double expected) { return std::max(1e-4, 1e-5 * std::abs(expected)); }

// ---------------------------------------------------------------------------
// Sketch / profile builders. Names are non-empty because Sketch::validate()
// requires it; every sketch uses a valid right-handed plane frame.
// ---------------------------------------------------------------------------

Plane xyPlane(double z) { return Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}}; }
// XZ plane at y = offset: u -> +X, v -> +Z, normal -Y.
Plane xzPlane(double y = 0) { return Plane{{0, y, 0}, {0, -1, 0}, {1, 0, 0}}; }
// YZ plane at x = offset: u -> +Y, v -> +Z, normal +X.
Plane yzPlane(double x = 0) { return Plane{{x, 0, 0}, {1, 0, 0}, {0, 1, 0}}; }
// Plane tilted 45 degrees about the X axis: u -> +X, v -> (0, s, s).
Plane tiltedPlane(double z) { return Plane{{0, 0, z}, {0, -kSqrtHalf, kSqrtHalf}, {1, 0, 0}}; }

Sketch makeSketch(const wchar_t* name, Plane plane, Profile profile) {
    Sketch s;
    s.name = name;
    s.plane = plane;
    s.profiles.push_back(std::move(profile));
    return s;
}

Sketch rectSketch(const wchar_t* name, Plane plane, UV a, UV b) {
    return makeSketch(name, plane, Profile::rectangle(a, b));
}

Sketch circleSketch(const wchar_t* name, Plane plane, UV centre, double radius) {
    return makeSketch(name, plane, Profile::circle(centre, radius));
}

// Open or closed polyline from straight segments.
Profile poly(UV start, std::initializer_list<UV> ends) {
    Profile p;
    p.start = start;
    for (const UV end : ends) p.chain.push_back(Segment{end, std::nullopt, std::nullopt});
    return p;
}

// Counter-clockwise stadium centred at `centre`: straight sides half-length
// `half` joined by semicircles of radius `radius`.
Profile stadium(UV centre, double half, double radius) {
    Profile p;
    p.start = {centre.u - half, centre.v - radius};
    p.chain.push_back(Segment{{centre.u + half, centre.v - radius}, std::nullopt, std::nullopt});
    p.chain.push_back(Segment{{centre.u + half, centre.v + radius},
                              UV{centre.u + half + radius, centre.v}, std::nullopt});
    p.chain.push_back(Segment{{centre.u - half, centre.v + radius}, std::nullopt, std::nullopt});
    p.chain.push_back(Segment{{centre.u - half, centre.v - radius},
                              UV{centre.u - half - radius, centre.v}, std::nullopt});
    return p;
}

// Counter-clockwise clockwise-wound circle made of two semicircular arc edges
// (start at the left-most point, upper arc first), centred at `centre`.
Profile twoArcCircle(UV centre, double radius) {
    Profile p;
    p.start = {centre.u - radius, centre.v};
    p.chain.push_back(Segment{{centre.u + radius, centre.v}, UV{centre.u, centre.v + radius}, std::nullopt});
    p.chain.push_back(Segment{{centre.u - radius, centre.v}, UV{centre.u, centre.v - radius}, std::nullopt});
    return p;
}

// Counter-clockwise half-disk "D": diameter along v = 0 and a semicircular arc
// above it, radius `radius`, centred at (centre.u, centre.v).
Profile halfDisk(UV centre, double radius) {
    Profile p;
    p.start = {centre.u - radius, centre.v};
    p.chain.push_back(Segment{{centre.u + radius, centre.v}, std::nullopt, std::nullopt});
    p.chain.push_back(Segment{{centre.u - radius, centre.v}, UV{centre.u, centre.v + radius}, std::nullopt});
    return p;
}

// Path: (0,0) -> (10,0), a 90-degree left arc of radius 5 (through
// (13.5355, 1.4645)) ending at (15,5), then straight to (15,15).
Profile arcPathProfile() {
    Profile p;
    p.start = {0, 0};
    p.chain.push_back(Segment{{10, 0}, std::nullopt, std::nullopt});
    p.chain.push_back(Segment{{15, 5},
                              UV{10 + 5 * std::cos(-kPi / 4), 5 + 5 * std::sin(-kPi / 4)}, std::nullopt});
    p.chain.push_back(Segment{{15, 15}, std::nullopt, std::nullopt});
    return p;
}

// Only the quarter arc: (10,0) -> (15,5), radius 5, tangent +X at the start.
Profile arcOnlyProfile() {
    Profile p;
    p.start = {10, 0};
    p.chain.push_back(Segment{{15, 5},
                              UV{10 + 5 * std::cos(-kPi / 4), 5 + 5 * std::sin(-kPi / 4)}, std::nullopt});
    return p;
}

// Arc first: quarter arc (10,0) -> (15,5), then straight to (15,15).
Profile arcFirstProfile() {
    Profile p;
    p.start = {10, 0};
    p.chain.push_back(Segment{{15, 5},
                              UV{10 + 5 * std::cos(-kPi / 4), 5 + 5 * std::sin(-kPi / 4)}, std::nullopt});
    p.chain.push_back(Segment{{15, 15}, std::nullopt, std::nullopt});
    return p;
}

// ---------------------------------------------------------------------------
// Outcome assertions.
// ---------------------------------------------------------------------------

void expectValid(const AdvancedOutcome& o, const std::string& what) {
    const std::string detail = " [ok=" + std::to_string(int(o.ok)) + " issue=" + std::to_string(int(o.issue)) +
                               " contour=" + std::to_string(o.contour) + " edge=" + std::to_string(o.edge) +
                               " msg=\"" + o.message + "\"]";
    check(o.ok && o.solid.has_value() && o.issue == AdvancedIssue::None && o.contour == -1 && o.edge == -1,
          what + ": succeeds with a solid and no issue" + detail);
    if (!o.solid) throw std::runtime_error("FAIL: " + what + ": no solid to inspect");
    const Metrics m = o.solid->metrics();
    check(m.solid_count == 1 && std::isfinite(m.volume_mm3) && m.volume_mm3 > 0.0 &&
              std::isfinite(m.size_mm[0]) && std::isfinite(m.size_mm[1]) && std::isfinite(m.size_mm[2]),
          what + ": one valid finite solid with positive volume");
}

// Checks volume, bounding-box extents and bounding-box centre (Solid::center()
// is the bounding-box centre). Tolerances default to measured-mm accuracy.
void expectGeometry(const AdvancedOutcome& o, double volume, std::array<double, 3> size, Point centre,
                    const std::string& what, double customVolumeTolerance = -1.0,
                    double sizeTolerance = 2e-3, double centreTolerance = 2e-3) {
    if (!o.solid) throw std::runtime_error("FAIL: " + what + ": no solid to measure");
    const Metrics m = o.solid->metrics();
    const double vt = customVolumeTolerance >= 0.0 ? customVolumeTolerance : volumeTolerance(volume);
    const std::string measured = " [volume=" + std::to_string(m.volume_mm3) + " size=(" +
                                 std::to_string(m.size_mm[0]) + "," + std::to_string(m.size_mm[1]) + "," +
                                 std::to_string(m.size_mm[2]) + ")]";
    check(std::abs(m.volume_mm3 - volume) <= vt, what + ": volume is the expected value" + measured);
    check(near(m.size_mm[0], size[0], sizeTolerance) && near(m.size_mm[1], size[1], sizeTolerance) &&
              near(m.size_mm[2], size[2], sizeTolerance),
          what + ": bounding box matches" + measured);
    const Point c = o.solid->center();
    check(near(c.x, centre.x, centreTolerance) && near(c.y, centre.y, centreTolerance) &&
              near(c.z, centre.z, centreTolerance),
          what + ": bounding-box centre matches");
}

// Checks a diagnosed non-ok outcome: no solid, exact issue, 1-based contour/edge
// localisation (or -1 when not applicable), and message fragments.
void expectFailure(const AdvancedOutcome& o, AdvancedIssue issue, int contour, int edge,
                   std::initializer_list<const char*> fragments, const std::string& what) {
    const std::string detail = " [ok=" + std::to_string(int(o.ok)) + " issue=" + std::to_string(int(o.issue)) +
                               " contour=" + std::to_string(o.contour) + " edge=" + std::to_string(o.edge) +
                               " solid=" + std::to_string(int(o.solid.has_value())) + " msg=\"" + o.message + "\"]";
    check(!o.ok && !o.solid.has_value() && o.issue == issue,
          what + ": fails with issue #" + std::to_string(int(issue)) + " and no solid" + detail);
    check(o.contour == contour && o.edge == edge, what + ": contour/edge localisation" + detail);
    bool text = !o.message.empty();
    for (const char* fragment : fragments) text = text && o.message.find(fragment) != std::string::npos;
    check(text, what + ": message names the cause" + detail);
}

// ===========================================================================
// 1. Loft: valid two-section solids.
// ===========================================================================
void verifyLoftSuccess() {
    // --- Rectangles on parallel planes -------------------------------------
    {
        const auto o = loft(rectSketch(L"截面 A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"截面 B", xyPlane(10), {0, 0}, {10, 10}));
        expectValid(o, "loft: aligned 10x10 squares at z=0 and z=10");
        expectGeometry(o, 1000.0, {10, 10, 10}, {5, 5, 5}, "loft: aligned squares form a prism");
    }
    {
        // Concentric taper: 20x20 at z=0 to 10x10 at z=10.
        // V = h/3 * (A1 + sqrt(A1*A2) + A2) = 10/3 * (400 + 200 + 100).
        const auto o = loft(rectSketch(L"下截面", xyPlane(0), {-10, -10}, {10, 10}),
                            rectSketch(L"上截面", xyPlane(10), {-5, -5}, {5, 5}));
        expectValid(o, "loft: concentric 20x20 to 10x10 taper");
        expectGeometry(o, 7000.0 / 3.0, {20, 20, 10}, {0, 0, 5}, "loft: concentric taper");
    }
    {
        // Offset and differently sized rectangles with the same start corner:
        // cross-section at t is a rectangle of width (10 - 4t) and height (10 - 4t);
        // V = 10 * integral_0^1 (10 - 4t)^2 dt = 1960/3. A rotated start or
        // reversed winding of B must still pair these corners (no twist).
        const auto expected = 1960.0 / 3.0;
        const auto a = rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10});
        const auto aligned = loft(a, rectSketch(L"B", xyPlane(10), {20, 0}, {26, 6}));
        expectValid(aligned, "loft: offset 10x10 to 6x6 rectangle");
        expectGeometry(aligned, expected, {26, 10, 10}, {13, 5, 5}, "loft: offset rectangle taper");
        const auto rotated = loft(a, makeSketch(L"B 旋转起点", xyPlane(10),
                                                 poly({26, 0}, {{26, 6}, {20, 6}, {20, 0}, {26, 0}})));
        expectValid(rotated, "loft: offset rectangle with rotated start corner");
        expectGeometry(rotated, expected, {26, 10, 10}, {13, 5, 5}, "loft: offset taper (rotated start)");
        const auto reversed = loft(a, makeSketch(L"B 反向", xyPlane(10),
                                                  poly({20, 0}, {{20, 6}, {26, 6}, {26, 0}, {20, 0}})));
        expectValid(reversed, "loft: offset rectangle with reversed winding");
        expectGeometry(reversed, expected, {26, 10, 10}, {13, 5, 5}, "loft: offset taper (reversed winding)");
    }
    {
        // Section B below section A: the loft axis simply points down.
        const auto o = loft(rectSketch(L"A", xyPlane(10), {0, 0}, {10, 10}),
                            rectSketch(L"B", xyPlane(0), {0, 0}, {10, 10}));
        expectValid(o, "loft: prism from a higher section to a lower one");
        expectGeometry(o, 1000.0, {10, 10, 10}, {5, 5, 5}, "loft: downward prism");
    }
    {
        // Same sketch frame but the normal of B is flipped (-Z, right +X), so
        // its local v maps to world -Y: B spans y in [-10, 0] at z=10. The
        // non-twisted correspondence is the sheared prism pairing A(x,y,0) with
        // B(x,y-10,10); volume 1000, bounds x 0..10, y -10..10, z 0..10.
        const auto o = loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"B 反向法向", Plane{{0, 0, 10}, {0, 0, -1}, {1, 0, 0}}, {0, 0}, {10, 10}));
        expectValid(o, "loft: squares on parallel planes with opposite normals");
        expectGeometry(o, 1000.0, {10, 20, 10}, {5, 0, 5}, "loft: opposite-normal squares shear without twisting");
    }
    {
        // B rotated 180 degrees in its plane: origin (0,0,10), normal +Z,
        // right -X, so local (u,v) maps to (-u,-v,10). The twist-free pairing is
        // A(x,y,0) <-> B(x-10,y-10,10): a sheared prism spanning [-10,10]^2.
        const auto o = loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"B 面内旋转", Plane{{0, 0, 10}, {0, 0, 1}, {-1, 0, 0}}, {0, 0}, {10, 10}));
        expectValid(o, "loft: square section rotated 180 degrees in its plane");
        expectGeometry(o, 1000.0, {20, 20, 10}, {0, 0, 5}, "loft: in-plane rotated square shares the loft axis");
    }
    // --- Perpendicular / tilted section planes ------------------------------
    {
        // A at z=0 spans x,y in [0,10]; B in the YZ plane at x=20 spans y,z in
        // [0,10]. The disjoint sections loft into a wedge: the cross-section at
        // fixed y is the triangle {0 <= z <= x/2 <= 10} of area 100, times 10 in
        // y -> volume 1000, bounds x 0..20.
        const auto o = loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"B 在 YZ 平面", yzPlane(20), {0, 0}, {10, 10}));
        expectValid(o, "loft: XY square to YZ square at x=20");
        expectGeometry(o, 1000.0, {20, 10, 10}, {10, 5, 5}, "loft: perpendicular disjoint sections (YZ)");
    }
    {
        // B in the XZ plane at y=10, lifted to z in [10,20].
        const auto o = loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"B 在 XZ 平面", xzPlane(10), {0, 10}, {10, 20}));
        expectValid(o, "loft: XY square to XZ square at y=10 (z 10..20)");
        expectGeometry(o, 1000.0, {10, 10, 20}, {5, 5, 10}, "loft: perpendicular disjoint sections (XZ)");
    }
    {
        // The same YZ-to-XY pair with the arguments swapped must give the
        // same solid: the alignment logic does not depend on section order.
        const auto o = loft(rectSketch(L"A 在 YZ 平面", yzPlane(20), {0, 0}, {10, 10}),
                            rectSketch(L"B", xyPlane(0), {0, 0}, {10, 10}));
        expectValid(o, "loft: YZ square at x=20 to XY square (swapped argument order)");
        expectGeometry(o, 1000.0, {20, 10, 10}, {10, 5, 5}, "loft: perpendicular disjoint sections (swapped)");
    }
    {
        // Rectangle to a different 4-edge shape: B is the trapezoid
        // (0,0)-(10,0)-(8,10)-(2,10) at z=10. Corresponding corners pair by
        // transverse position; at fraction t the section is a trapezoid of
        // height 10 with parallel sides 10 and 10-4t, area 100-20t;
        // V = 10 * integral_0^1 (100-20t) dt = 900.
        const auto trapezoid = makeSketch(L"梯形", xyPlane(10), poly({0, 0}, {{10, 0}, {8, 10}, {2, 10}, {0, 0}}));
        const auto o = loft(rectSketch(L"矩形", xyPlane(0), {0, 0}, {10, 10}), trapezoid);
        expectValid(o, "loft: 10x10 rectangle to a 4-edge trapezoid");
        expectGeometry(o, 900.0, {10, 10, 10}, {5, 5, 5}, "loft: rectangle to trapezoid");
    }
    {
        // B is a 10x10 square centred at (0,0,10) in a plane tilted 45 degrees
        // about X. With the affine correspondence the cross-section at t is
        // (10 x 10) sheared in y and z; integrating the Jacobian
        // 10 * ((1-t) + t cos45) over t gives V = 500 * (1 + cos45).
        const auto o = loft(rectSketch(L"A", xyPlane(0), {-5, -5}, {5, 5}),
                            rectSketch(L"B 倾斜 45°", tiltedPlane(10), {-5, -5}, {5, 5}));
        expectValid(o, "loft: square to a square on a 45-degree tilted plane");
        expectGeometry(o, 500.0 * (1.0 + kSqrtHalf), {10, 10, 10 + 5 * kSqrtHalf},
                       {0, 0, 5 + 2.5 * kSqrtHalf}, "loft: tilted-plane square");
    }
    // --- Circles ------------------------------------------------------------
    {
        // Frustum r=5 at z=0 to r=3 at z=10: V = 10*pi/3 * (25 + 15 + 9) = 490*pi/3.
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                            circleSketch(L"圆 B", xyPlane(10), {0, 0}, 3));
        expectValid(o, "loft: circle r=5 to circle r=3 at z=10");
        expectGeometry(o, 490.0 * kPi / 3.0, {10, 10, 10}, {0, 0, 5}, "loft: circular frustum");
    }
    {
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 2),
                            circleSketch(L"圆 B", xyPlane(10), {0, 0}, 2));
        expectValid(o, "loft: circle r=2 to circle r=2 at z=10");
        expectGeometry(o, 40.0 * kPi, {4, 4, 10}, {0, 0, 5}, "loft: circular cylinder");
    }
    {
        // Oblique frustum: same radii, centres offset by (5,0) over height 10.
        // By Cavalieri / the prismatoid formula the volume stays 490*pi/3.
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                            circleSketch(L"圆 B", xyPlane(10), {5, 0}, 3));
        expectValid(o, "loft: circle r=5 at (0,0,0) to circle r=3 at (5,0,10)");
        expectGeometry(o, 490.0 * kPi / 3.0, {13, 10, 10}, {1.5, 0, 5}, "loft: oblique circular frustum");
    }
    {
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 2),
                            circleSketch(L"圆 B", xyPlane(10), {5, 0}, 2));
        expectValid(o, "loft: circle r=2 at (0,0,0) to circle r=2 at (5,0,10)");
        expectGeometry(o, 40.0 * kPi, {9, 4, 10}, {2.5, 0, 5}, "loft: oblique circular cylinder");
    }
    {
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                            circleSketch(L"圆 B", xyPlane(-10), {0, 0}, 3));
        expectValid(o, "loft: circle r=5 at z=0 to circle r=3 at z=-10");
        expectGeometry(o, 490.0 * kPi / 3.0, {10, 10, 10}, {0, 0, -5}, "loft: downward circular frustum");
    }
    {
        // Circle B on an opposite-normal plane at z=10 (v maps to -Y; the centre
        // is still at (0,0,10), so the solid is the same frustum).
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                            circleSketch(L"圆 B 反向法向", Plane{{0, 0, 10}, {0, 0, -1}, {1, 0, 0}}, {0, 0}, 3));
        expectValid(o, "loft: circles on parallel planes with opposite normals");
        expectGeometry(o, 490.0 * kPi / 3.0, {10, 10, 10}, {0, 0, 5}, "loft: opposite-normal circles");
    }
    {
        // Circle B rotated 180 degrees in its plane (right -X, normal +Z).
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                            circleSketch(L"圆 B 面内旋转", Plane{{0, 0, 10}, {0, 0, 1}, {-1, 0, 0}}, {0, 0}, 3));
        expectValid(o, "loft: circle on an in-plane rotated frame");
        expectGeometry(o, 490.0 * kPi / 3.0, {10, 10, 10}, {0, 0, 5}, "loft: in-plane rotated circle");
    }
    {
        // Perpendicular disjoint circles: r=3 at z=0 centred on the origin and
        // r=2 at x=20 in the YZ plane. Bounds follow from the two caps.
        const auto o = loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 3),
                            circleSketch(L"圆 B", yzPlane(20), {0, 0}, 2));
        expectValid(o, "loft: XY circle r=3 to YZ circle r=2 at x=20");
        expectGeometry(o, 146.608, {23, 6, 4}, {8.5, 0, 0}, "loft: perpendicular disjoint circles", 0.05);
    }
    // --- Closed chains with arcs -------------------------------------------
    {
        // Stadium 14x4 (half 5, radius 2), area 40 + 4*pi, lofted to an identical
        // section at z=10 -> prism, V = 10*(40 + 4*pi), bounds 14 x 4 x 10.
        const auto o = loft(makeSketch(L"跑道 A", xyPlane(0), stadium({0, 0}, 5, 2)),
                            makeSketch(L"跑道 B", xyPlane(10), stadium({0, 0}, 5, 2)));
        expectValid(o, "loft: identical stadium chains with arcs");
        expectGeometry(o, 10.0 * (40.0 + 4.0 * kPi), {14, 4, 10}, {0, 0, 5}, "loft: stadium prism");
    }
    {
        // Stadium A (half 5, r 2) at z=0 to stadium B (half 3, r 1) at z=8.
        // At height fraction t the section is a stadium with half-length 5-2t
        // and radius 2-t, area = (10-4t)(4-2t) + pi*(2-t)^2. Integrating over
        // t in [0,1] and multiplying by the height 8 gives (592 + 56*pi)/3.
        const auto o = loft(makeSketch(L"跑道 A", xyPlane(0), stadium({0, 0}, 5, 2)),
                            makeSketch(L"跑道 B", xyPlane(8), stadium({0, 0}, 3, 1)));
        expectValid(o, "loft: stadium half=5 r=2 to stadium half=3 r=1 at z=8");
        expectGeometry(o, (592.0 + 56.0 * kPi) / 3.0, {14, 4, 8}, {0, 0, 4}, "loft: scaled stadium taper");
    }
    {
        // B is the same stadium traced clockwise: the alignment must reverse it.
        Profile reversed;
        reversed.start = {-5, -2};
        reversed.chain.push_back(Segment{{-5, 2}, UV{-7, 0}, std::nullopt});
        reversed.chain.push_back(Segment{{5, 2}, std::nullopt, std::nullopt});
        reversed.chain.push_back(Segment{{5, -2}, UV{7, 0}, std::nullopt});
        reversed.chain.push_back(Segment{{-5, -2}, std::nullopt, std::nullopt});
        const auto o = loft(makeSketch(L"跑道 A", xyPlane(0), stadium({0, 0}, 5, 2)),
                            makeSketch(L"跑道 B 顺时针", xyPlane(10), reversed));
        expectValid(o, "loft: stadium B wound clockwise");
        expectGeometry(o, 10.0 * (40.0 + 4.0 * kPi), {14, 4, 10}, {0, 0, 5}, "loft: stadium prism (B reversed)");
    }
    {
        // B is the same stadium with a rotated start vertex (starts at (5,2)).
        Profile rotated;
        rotated.start = {5, 2};
        rotated.chain.push_back(Segment{{-5, 2}, std::nullopt, std::nullopt});
        rotated.chain.push_back(Segment{{-5, -2}, UV{-7, 0}, std::nullopt});
        rotated.chain.push_back(Segment{{5, -2}, std::nullopt, std::nullopt});
        rotated.chain.push_back(Segment{{5, 2}, UV{7, 0}, std::nullopt});
        const auto o = loft(makeSketch(L"跑道 A", xyPlane(0), stadium({0, 0}, 5, 2)),
                            makeSketch(L"跑道 B 旋转起点", xyPlane(10), rotated));
        expectValid(o, "loft: stadium B with rotated start vertex");
        expectGeometry(o, 10.0 * (40.0 + 4.0 * kPi), {14, 4, 10}, {0, 0, 5}, "loft: stadium prism (rotated start)");
    }
    {
        // Two-arc "chain circles": r=2 at z=0 to r=1 at z=10 -> frustum, 70*pi/3.
        const auto o = loft(makeSketch(L"双弧圆 A", xyPlane(0), twoArcCircle({0, 0}, 2)),
                            makeSketch(L"双弧圆 B", xyPlane(10), twoArcCircle({0, 0}, 1)));
        expectValid(o, "loft: two-arc chain circle r=2 to r=1");
        expectGeometry(o, 70.0 * kPi / 3.0, {4, 4, 10}, {0, 0, 5}, "loft: two-arc chain frustum");
    }
    {
        // D-shaped half-disks (line + semicircular arc): radius 2 at z=0 to
        // radius 1 at z=10. The sections are homothetic: area(t) = (pi/2)(2-t)^2,
        // V = 10 * (pi/2) * integral_0^1 (2-t)^2 dt = 35*pi/3.
        const auto o = loft(makeSketch(L"D A", xyPlane(0), halfDisk({0, 0}, 2)),
                            makeSketch(L"D B", xyPlane(10), halfDisk({0, 0}, 1)));
        expectValid(o, "loft: half-disk chain with a semicircular arc");
        expectGeometry(o, 35.0 * kPi / 3.0, {4, 2, 10}, {0, 1, 5}, "loft: half-disk taper");
    }
    {
        // Mixed edge types are allowed when the edge counts match: 4-line
        // rectangle to the 4-edge stadium centred at (5,5) (half 3, r 2).
        const auto o = loft(rectSketch(L"矩形", xyPlane(0), {0, 0}, {10, 10}),
                            makeSketch(L"跑道", xyPlane(10), stadium({5, 5}, 3, 2)));
        expectValid(o, "loft: 4-line rectangle to 4-edge stadium (mixed line/arc)");
        expectGeometry(o, 664.329, {10, 10, 10}, {5, 5, 5}, "loft: rectangle to rounded rectangle", 0.05);
    }
    {
        // Triangle prism: area 40, height 10 -> 400.
        const auto tri = poly({0, 0}, {{10, 0}, {5, 8}, {0, 0}});
        const auto o = loft(makeSketch(L"三角 A", xyPlane(0), tri), makeSketch(L"三角 B", xyPlane(10), tri));
        expectValid(o, "loft: matching triangle chains");
        expectGeometry(o, 400.0, {10, 8, 10}, {5, 4, 5}, "loft: triangle prism");
    }
}

// ===========================================================================
// 2. Loft: diagnosed failures.
// ===========================================================================
void verifyLoftFailures() {
    const auto goodA = rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10});
    const auto goodB = rectSketch(L"B", xyPlane(10), {0, 0}, {10, 10});

    // --- Empty inputs -------------------------------------------------------
    expectFailure(loft(Sketch{}, goodB), AdvancedIssue::EmptySketch, -1, -1,
                  {"Section A", "empty", "no profile"}, "loft: empty section A sketch");
    expectFailure(loft(goodA, Sketch{}), AdvancedIssue::EmptySketch, -1, -1,
                  {"Section B", "empty", "no profile"}, "loft: empty section B sketch");
    expectFailure(loft(Sketch{}, Sketch{}), AdvancedIssue::EmptySketch, -1, -1,
                  {"Section A", "empty"}, "loft: both sketches empty");
    {
        const auto emptyProfile = makeSketch(L"空轮廓", xyPlane(0), Profile{});
        expectFailure(loft(emptyProfile, goodB), AdvancedIssue::InvalidSection, 1, -1,
                      {"Section A", "profile 1 is empty"}, "loft: section A has an empty profile");
    }

    // --- Invalid section geometry ------------------------------------------
    {
        // Open chain: 2 segments, break between edge 1 (0-based) and the start.
        const auto open = makeSketch(L"开放", xyPlane(0), poly({0, 0}, {{10, 0}, {10, 10}}));
        expectFailure(loft(open, goodB), AdvancedIssue::InvalidSection, 1, 2,
                      {"Section A", "profile 1 is invalid", "open"}, "loft: open section chain");
    }
    {
        // Closed chain with a zero-length second segment (0-based edge 1).
        const auto degenerate = makeSketch(L"退化边", xyPlane(0),
                                           poly({0, 0}, {{10, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}));
        expectFailure(loft(goodA, degenerate), AdvancedIssue::InvalidSection, 1, 2,
                      {"Section B", "degenerate", "edge 1"}, "loft: zero-length edge in section B");
    }
    {
        const auto nan = makeSketch(L"非有限", xyPlane(0),
                                    poly({0, 0}, {{std::nan(""), 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}));
        expectFailure(loft(nan, goodB), AdvancedIssue::InvalidSection, 1, 1,
                      {"Section A", "degenerate"}, "loft: non-finite section point");
    }
    {
        // Bow-tie: edge 0 crosses edge 2.
        const auto bowtie = makeSketch(L"自交", xyPlane(0), poly({0, 0}, {{10, 10}, {10, 0}, {0, 10}, {0, 0}}));
        expectFailure(loft(bowtie, goodB), AdvancedIssue::InvalidSection, 1, 1,
                      {"Section A", "self-intersect", "edge 2"}, "loft: self-intersecting section A");
    }
    {
        const auto badCircle = makeSketch(L"负半径", xyPlane(0), Profile{UV{0, 0}, {}, -2.0});
        expectFailure(loft(badCircle, goodB), AdvancedIssue::InvalidSection, 1, -1,
                      {"Section A", "circle", "radius"}, "loft: section circle with negative radius");
    }
    {
        auto badPlane = goodA;
        badPlane.plane.normal = {0, 0, 0};
        expectFailure(loft(badPlane, goodB), AdvancedIssue::InvalidSection, 1, -1,
                      {"Section A", "not a valid sketch profile", "Invalid sketch"},
                      "loft: section sketch with an invalid plane");
    }

    // --- Multi-contour sections / inner holes -------------------------------
    {
        auto multi = goodB;
        multi.profiles.push_back(Profile::rectangle({20, 0}, {25, 5}));
        expectFailure(loft(goodA, multi), AdvancedIssue::InvalidSection, 2, -1,
                      {"Section B", "2 separate contours", "exactly one"}, "loft: section B has two disjoint profiles");
    }
    {
        auto hole = rectSketch(L"A", xyPlane(0), {0, 0}, {20, 20});
        hole.profiles.push_back(Profile::rectangle({5, 5}, {10, 10}));
        expectFailure(loft(hole, goodB), AdvancedIssue::InvalidSection, 2, -1,
                      {"Section A", "inner hole", "contour 2"}, "loft: section A has an inner hole contour");
    }

    // --- Kind / topology incompatibility ------------------------------------
    {
        const auto circle = circleSketch(L"圆", xyPlane(0), {0, 0}, 5);
        expectFailure(loft(circle, goodB), AdvancedIssue::InvalidSection, -1, -1,
                      {"incompatible section kinds", "circle", "closed chain"}, "loft: circle section A vs rectangle B");
    }
    {
        const auto circle = circleSketch(L"圆", xyPlane(10), {0, 0}, 5);
        expectFailure(loft(goodA, circle), AdvancedIssue::InvalidSection, -1, -1,
                      {"incompatible section kinds", "closed chain", "circle"}, "loft: rectangle A vs circle section B");
    }
    {
        const auto triangle = makeSketch(L"三角", xyPlane(10), poly({0, 0}, {{10, 0}, {5, 8}, {0, 0}}));
        expectFailure(loft(goodA, triangle), AdvancedIssue::InvalidSection, -1, -1,
                      {"incompatible section topology", "4 edges", "3 edges"}, "loft: 4-edge chain vs 3-edge chain");
    }

    // --- Orientation problems ------------------------------------------------
    {
        // Coplanar identical rectangles.
        expectFailure(loft(goodA, rectSketch(L"B", xyPlane(0), {0, 0}, {10, 10})),
                      AdvancedIssue::Orientation, -1, -1, {"same plane", "orientation"},
                      "loft: identical coplanar rectangles");
    }
    {
        // Coplanar, spatially separate rectangles: still no loft volume.
        expectFailure(loft(goodA, rectSketch(L"B", xyPlane(0), {20, 0}, {30, 10})),
                      AdvancedIssue::Orientation, -1, -1, {"same plane", "orientation"},
                      "loft: disjoint coplanar rectangles");
    }
    {
        expectFailure(loft(circleSketch(L"圆 A", xyPlane(0), {0, 0}, 5),
                           circleSketch(L"圆 B", xyPlane(0), {0, 0}, 3)),
                      AdvancedIssue::Orientation, -1, -1, {"same plane"},
                      "loft: coplanar concentric circles");
    }
    {
        // Perpendicular sections that share their centre (both centred on the
        // origin; the loops intersect) leave the loft direction undefined.
        expectFailure(loft(rectSketch(L"A", xyPlane(0), {-5, -5}, {5, 5}),
                           rectSketch(L"B", xzPlane(0), {-5, -5}, {5, 5})),
                      AdvancedIssue::Orientation, -1, -1, {"same centre", "undefined"},
                      "loft: perpendicular sections sharing their centre");
    }

    // --- Kernel-level failures on touching perpendicular sections ----------
    {
        // A at z=0 spans x,y in [0,10]; B in the XZ plane at y=10 spans x in
        // [0,10], z in [0,10]. The two loops share the hinge edge
        // (x, 10, 0); OCCT ThruSections refuses intersecting/touching sections,
        // so this must be reported as a kernel failure, never as a solid.
        expectFailure(loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                           rectSketch(L"B 铰链 XZ", xzPlane(10), {0, 0}, {10, 10})),
                      AdvancedIssue::KernelFailure, -1, -1, {"loft kernel did not complete", "intersect"},
                      "loft: perpendicular sections touching along a hinge edge (XZ)");
    }
    {
        expectFailure(loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                           rectSketch(L"B 铰链 YZ", yzPlane(10), {0, 0}, {10, 10})),
                      AdvancedIssue::KernelFailure, -1, -1, {"loft kernel did not complete", "intersect"},
                      "loft: perpendicular sections touching along a hinge edge (YZ)");
    }
}

// ===========================================================================
// 3. Sweep: valid section + path combinations.
// ===========================================================================
void verifySweepSuccess() {
    const auto circleSec = circleSketch(L"圆截面 r=2", xyPlane(0), {0, 0}, 2);
    const auto circle1 = circleSketch(L"圆截面 r=1", xyPlane(0), {0, 0}, 1);
    const auto rectSec = rectSketch(L"矩形截面", xyPlane(0), {-1, -0.5}, {1, 0.5});

    // --- Straight paths -----------------------------------------------------
    {
        // Required case: circle r=2 along an XZ-plane line of length 10 -> cylinder.
        const auto path = makeSketch(L"XZ 直线", xzPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(circleSec, path);
        expectValid(o, "sweep: circle r=2 along XZ-plane line of length 10");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {5, 0, 0}, "sweep: cylinder along world +X");
    }
    {
        const auto path = makeSketch(L"XY 直线", xyPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(circleSec, path);
        expectValid(o, "sweep: circle r=2 along XY-plane line");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {5, 0, 0}, "sweep: cylinder (path in XY plane)");
    }
    {
        // Longer straight path (20 mm) matching the R19 UI preview case:
        // V = pi * 2^2 * 20 = 80*pi = 251.327.
        const auto path = makeSketch(L"XZ 直线 20", xzPlane(0), poly({0, 0}, {{20, 0}}));
        const auto o = sweep(circleSec, path);
        expectValid(o, "sweep: circle r=2 along XZ-plane line of length 20");
        expectGeometry(o, 80.0 * kPi, {20, 4, 4}, {10, 0, 0}, "sweep: 20 mm cylinder along world +X");
    }
    {
        // YZ-plane path: local (u,v) maps to world (0,u,v); (0,0)->(0,10) runs +Z.
        const auto path = makeSketch(L"YZ 直线", yzPlane(0), poly({0, 0}, {{0, 10}}));
        const auto o = sweep(circleSec, path);
        expectValid(o, "sweep: circle r=2 along YZ-plane line");
        expectGeometry(o, 40.0 * kPi, {4, 4, 10}, {0, 0, 5}, "sweep: cylinder along world +Z");
    }
    {
        // Path starts at x=2, not at the origin.
        const auto path = makeSketch(L"偏移直线", xzPlane(0), poly({2, 0}, {{12, 0}}));
        const auto o = sweep(circleSec, path);
        expectValid(o, "sweep: circle r=2 along an XZ line starting at x=2");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {7, 0, 0}, "sweep: cylinder placed at the path start");
    }
    {
        // Rectangle section: at the path start the sketch right axis (+X) is
        // parallel to the tangent, so the up axis (+Y) becomes the frame X axis
        // and +Z becomes the frame Y axis: u spans world Y, v spans world Z.
        const auto path = makeSketch(L"直线 12", xyPlane(0), poly({0, 0}, {{12, 0}}));
        const auto o = sweep(rectSec, path);
        expectValid(o, "sweep: 2x1 rectangle along an XY line of length 12");
        expectGeometry(o, 24.0, {12, 2, 1}, {6, 0, 0}, "sweep: rectangular prism along +X");
    }
    {
        // Off-centre section (u in [0,2], v in [0,1]): the offset is preserved.
        const auto offsetSec = rectSketch(L"偏心矩形", xyPlane(0), {0, 0}, {2, 1});
        const auto path = makeSketch(L"直线 10", xyPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(offsetSec, path);
        expectValid(o, "sweep: off-centre 2x1 rectangle along an XY line");
        expectGeometry(o, 20.0, {10, 2, 1}, {5, 1, 0.5}, "sweep: off-centre section keeps its offset");
    }
    {
        // Circle section centred at (2,0) in its sketch: rigid placement moves
        // it to start + 2 * frameX; frameX is +Y here -> cylinder axis at y=2.
        const auto offsetCircle = circleSketch(L"偏心圆", xyPlane(0), {2, 0}, 2);
        const auto path = makeSketch(L"XZ 直线", xzPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(offsetCircle, path);
        expectValid(o, "sweep: off-centre circle r=2 along an XZ line");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {5, 2, 0}, "sweep: off-centre circle keeps its offset");
    }
    {
        // Asymmetric rectangle on the XY plane swept along a YZ-plane path
        // that runs +Y. The tangent (+Y) is perpendicular to the sketch right
        // axis (+X), so frameX = +X and frameY = tangent x frameX = -Z:
        // u in [0,2] spans world X, v in [0,1] spans world Z in [-1,0].
        const auto asym = rectSketch(L"非对称矩形", xyPlane(0), {0, 0}, {2, 1});
        const auto path = makeSketch(L"YZ 直线 +Y", yzPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(asym, path);
        expectValid(o, "sweep: asymmetric rectangle along +Y with sketch right projected to frameX");
        expectGeometry(o, 20.0, {2, 10, 1}, {1, 5, -0.5}, "sweep: frame X/Y from projected sketch right axis");
    }
    {
        // The same rectangle along a YZ-plane path that runs +Z: frameX = +X
        // and frameY = tangent x frameX = +Y, so v spans world Y in [0,1].
        const auto asym = rectSketch(L"非对称矩形", xyPlane(0), {0, 0}, {2, 1});
        const auto path = makeSketch(L"YZ 直线 +Z", yzPlane(0), poly({0, 0}, {{0, 10}}));
        const auto o = sweep(asym, path);
        expectValid(o, "sweep: asymmetric rectangle along +Z");
        expectGeometry(o, 20.0, {2, 1, 10}, {1, 0.5, 5}, "sweep: frame orientation along +Z");
    }
    {
        // Section sketched on the XZ plane, swept along an XZ-plane straight path.
        const auto xzCircle = circleSketch(L"XZ 平面圆", xzPlane(0), {0, 0}, 2);
        const auto path = makeSketch(L"XZ 直线", xzPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(xzCircle, path);
        expectValid(o, "sweep: circle sketched on the XZ plane along an XZ line");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {5, 0, 0}, "sweep: section on a non-XY sketch plane");
    }
    {
        // Section is a closed chain of two arcs (a "chain circle" of radius 2).
        const auto arcSec = makeSketch(L"双弧圆截面", xyPlane(0), twoArcCircle({0, 0}, 2));
        const auto path = makeSketch(L"XZ 直线", xzPlane(0), poly({0, 0}, {{10, 0}}));
        const auto o = sweep(arcSec, path);
        expectValid(o, "sweep: two-arc chain section of radius 2 along an XZ line");
        expectGeometry(o, 40.0 * kPi, {10, 4, 4}, {5, 0, 0}, "sweep: two-arc chain section");
    }

    // --- Polyline paths (mitred corners) ------------------------------------
    {
        // L path (0,0)->(10,0)->(10,8) with the 2x1 rectangle (2 in the bend
        // plane, 1 along world Z). Each mitred corner piece keeps the area of
        // the straight prism of the same centreline length, so V = 2 * 18 = 36.
        // The miter line x+y=10 removes the inner corner (9,1) and extends the
        // outer corner to (11,-1): bounds x 0..11, y -1..8, z -0.5..0.5.
        const auto path = makeSketch(L"L 路径", xyPlane(0), poly({0, 0}, {{10, 0}, {10, 8}}));
        const auto o = sweep(rectSec, path);
        expectValid(o, "sweep: 2x1 rectangle along L path 10x8");
        expectGeometry(o, 36.0, {11, 9, 1}, {5.5, 3.5, 0}, "sweep: rectangular elbow with mitred corner");
    }
    {
        // Mirrored L path (0,0)->(0,8)->(10,8).
        const auto path = makeSketch(L"L 路径 2", xyPlane(0), poly({0, 0}, {{0, 8}, {10, 8}}));
        const auto o = sweep(rectSec, path);
        expectValid(o, "sweep: 2x1 rectangle along L path 8x10");
        expectGeometry(o, 36.0, {11, 9, 1}, {4.5, 4.5, 0}, "sweep: rectangular elbow in the other direction");
    }
    {
        // L path in the XZ plane: (0,0,0)->(10,0,0)->(10,0,8). frameX is +Y
        // and frameY is +Z, so the rectangle's 2 mm width lies along Z and its
        // 1 mm thickness along Y. V = 2*18 = 36; the bend at x=10 adds the
        // outer mitre corner (10.5, 0, -0.5) and the path ends at z=8.
        // Bounds: x 0..10.5, y -1..1, z -0.5..8.
        const auto path = makeSketch(L"XZ 折线", xzPlane(0), poly({0, 0}, {{10, 0}, {10, 8}}));
        const auto o = sweep(rectSec, path);
        expectValid(o, "sweep: 2x1 rectangle along an L path in the XZ plane");
        expectGeometry(o, 36.0, {10.5, 2, 8.5}, {5.25, 0, 3.75}, "sweep: rectangular elbow in the XZ plane");
    }
    {
        // Circle r=1 along the same XZ-plane L path: V = pi * 18; bounds
        // x 0..11, y -1..1, z -1..8 (round outer corner reaches x=11, z=-1).
        const auto path = makeSketch(L"XZ 折线", xzPlane(0), poly({0, 0}, {{10, 0}, {10, 8}}));
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along an L path in the XZ plane");
        expectGeometry(o, 18.0 * kPi, {11, 2, 9}, {5.5, 0, 3.5}, "sweep: round elbow in the XZ plane");
    }
    {
        // Obtuse V path (0,0)->(10,0)->(5,5) with the 2x1 rectangle: centreline
        // length 10 + sqrt(50); the mitred sections keep the straight-prism
        // area, V = 2*(10 + sqrt(50)). The 135-degree bend pushes the outer
        // mitre corner to (12.4142, -1) while the end cap reaches y=5.7071.
        const auto path = makeSketch(L"V 路径", xyPlane(0), poly({0, 0}, {{10, 0}, {5, 5}}));
        const auto o = sweep(rectSec, path);
        expectValid(o, "sweep: 2x1 rectangle along an obtuse V path");
        expectGeometry(o, 2.0 * (10.0 + std::sqrt(50.0)),
                       {10.0 + 1.0 + std::sqrt(2.0), 5.0 + kSqrtHalf + 1.0, 1.0},
                       {6.20711, 2.35355, 0}, "sweep: obtuse rectangular elbow", -1.0, 5e-3);
    }
    {
        // Circular section r=1 along L path 10x8: V = pi * 18 (the symmetric
        // circular section's mitre cut and extension cancel at the corner).
        const auto path = makeSketch(L"L 路径", xyPlane(0), poly({0, 0}, {{10, 0}, {10, 8}}));
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along L path 10x8");
        expectGeometry(o, 18.0 * kPi, {11, 9, 2}, {5.5, 3.5, 0}, "sweep: round elbow with mitred corner");
    }
    {
        // Two collinear segments behave as one 12 mm straight path.
        const auto path = makeSketch(L"共线两段", xyPlane(0), poly({0, 0}, {{6, 0}, {12, 0}}));
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along two collinear segments");
        expectGeometry(o, 12.0 * kPi, {12, 2, 2}, {6, 0, 0}, "sweep: collinear polyline is a straight tube");
    }
    {
        // Obtuse V path (0,0)->(10,0)->(5,5): lengths 10 + sqrt(50); circular
        // section r=1 keeps V = pi*(10 + sqrt(50)); the outer mitre point is at
        // (10 + 1 + sqrt(2), -1) = (12.4142, -1).
        const auto path = makeSketch(L"V 路径", xyPlane(0), poly({0, 0}, {{10, 0}, {5, 5}}));
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along an obtuse V path");
        expectGeometry(o, kPi * (10.0 + std::sqrt(50.0)),
                       {10.0 + 1.0 + std::sqrt(2.0), 5.0 + kSqrtHalf + 1.0, 2.0},
                       {6.20711, 2.35355, 0}, "sweep: obtuse mitred elbow", -1.0, 5e-3);
    }

    // --- Paths with arcs ----------------------------------------------------
    {
        // Arc path: line 10 + quarter arc R5 (length 2.5*pi) + line 10.
        // Circle r=1 -> V = pi*(20 + 2.5*pi); bounds x 0..16, y -1..15.
        const auto path = makeSketch(L"直线-圆弧-直线", xyPlane(0), arcPathProfile());
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along line + quarter arc + line");
        expectGeometry(o, 20.0 * kPi + 2.5 * kPi * kPi, {16, 16, 2}, {8, 7, 0}, "sweep: path with an arc segment");
    }
    {
        // Single quarter arc of radius 5 (length 2.5*pi), tangent +X at start.
        const auto path = makeSketch(L"仅圆弧", xyPlane(0), arcOnlyProfile());
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along a single quarter arc");
        expectGeometry(o, 2.5 * kPi * kPi, {6, 6, 2}, {13, 2, 0}, "sweep: single-arc path");
    }
    {
        // Arc first, then straight: quarter arc R5 + line 10.
        const auto path = makeSketch(L"圆弧-直线", xyPlane(0), arcFirstProfile());
        const auto o = sweep(circle1, path);
        expectValid(o, "sweep: circle r=1 along quarter arc + line");
        expectGeometry(o, 10.0 * kPi + 2.5 * kPi * kPi, {6, 16, 2}, {13, 7, 0}, "sweep: arc-first path");
    }

    // --- Closed paths -------------------------------------------------------
    {
        // Rectangular section [-0.5,0.5]x[-1,1] around a circular path R10:
        // tube volume = A * 2*pi*R = 1*2 * 20*pi = 40*pi, bounds +-10.5 in XY.
        const auto loop = circleSketch(L"圆路径", xyPlane(0), {0, 0}, 10);
        const auto sec = rectSketch(L"窄矩形", xyPlane(0), {-0.5, -1}, {0.5, 1});
        const auto o1 = sweep(sec, loop);
        expectValid(o1, "sweep: rectangle section along a closed circular path");
        expectGeometry(o1, 40.0 * kPi, {21, 21, 2}, {0, 0, 0}, "sweep: rectangular ring around a circle");
        // Circle r=2 around a circular path R10 -> torus, V = 2*pi^2*R*r^2.
        const auto o2 = sweep(circleSec, loop);
        expectValid(o2, "sweep: circle r=2 along a closed circular path R10 (torus)");
        expectGeometry(o2, 80.0 * kPi * kPi, {24, 24, 4}, {0, 0, 0}, "sweep: torus along a closed circle");
        // Closed circle path in a 45-degree tilted plane, section on XY: the
        // same torus rotated about the X axis; y/z extents are +-(10*cos45 + 2).
        const auto tiltedLoop = circleSketch(L"倾斜圆路径", tiltedPlane(0), {0, 0}, 10);
        const auto o3 = sweep(circleSec, tiltedLoop);
        expectValid(o3, "sweep: circle r=2 along a closed circle in a tilted plane");
        expectGeometry(o3, 80.0 * kPi * kPi, {24, 20 * kSqrtHalf + 4, 20 * kSqrtHalf + 4}, {0, 0, 0},
                       "sweep: tilted torus", -1.0, 5e-3);
    }
    {
        // Closed rectangular chain path 10x8 with mitred corners.
        const auto loop = makeSketch(L"矩形回路", xyPlane(0), Profile::rectangle({0, 0}, {10, 8}));
        // Circle r=1: V = pi * perimeter = 36*pi; bounds grown by 1 in plane.
        const auto o1 = sweep(circle1, loop);
        expectValid(o1, "sweep: circle r=1 along a closed 10x8 rectangle chain");
        expectGeometry(o1, 36.0 * kPi, {12, 10, 2}, {5, 4, 0}, "sweep: round ring around a rectangle");
        // Rectangle 2 (world Y) x 1 (world Z): V = 2*1 * 36 = 72; bounds grown
        // by 1 in plane and 0.5 in Z.
        const auto o2 = sweep(rectSec, loop);
        expectValid(o2, "sweep: 2x1 rectangle along a closed 10x8 rectangle chain");
        expectGeometry(o2, 72.0, {12, 10, 1}, {5, 4, 0}, "sweep: rectangular ring around a rectangle");
        // Closed stadium chain (two 10 mm lines + two semicircular arcs of
        // radius 2): perimeter 20 + 4*pi; circle r=1 -> V = pi*(20 + 4*pi);
        // bounds are the stadium (+-7, +-2) grown by the 1 mm tube radius.
        const auto stadiumLoop = makeSketch(L"跑道回路", xyPlane(0), stadium({0, 0}, 5, 2));
        const auto o3 = sweep(circle1, stadiumLoop);
        expectValid(o3, "sweep: circle r=1 along a closed stadium chain with arcs");
        expectGeometry(o3, kPi * (20.0 + 4.0 * kPi), {16, 6, 2}, {0, 0, 0}, "sweep: closed stadium loop");
        // Closed two-arc circle of radius 10: same ring as the circular path.
        const auto arcLoop = makeSketch(L"双弧圆回路", xyPlane(0), twoArcCircle({0, 0}, 10));
        const auto o4 = sweep(circleSec, arcLoop);
        expectValid(o4, "sweep: circle r=2 along a closed two-arc circle chain R10");
        expectGeometry(o4, 80.0 * kPi * kPi, {24, 24, 4}, {0, 0, 0}, "sweep: torus along a two-arc chain loop");
    }
    {
        // Construction closed loops are guide curves, not section regions: a
        // closed construction chain must sweep like its non-construction twin,
        // while construction sections stay invalid and defective construction
        // loops report loop defects rather than "no profiles".
        Profile loopProfile = Profile::rectangle({0, 0}, {10, 8});
        loopProfile.construction = true;
        const auto loop = makeSketch(L"构造矩形回路", xyPlane(0), loopProfile);
        const auto reference = makeSketch(L"普通矩形回路", xyPlane(0), Profile::rectangle({0, 0}, {10, 8}));
        const auto ref = sweep(circle1, reference);
        expectValid(ref, "sweep: ordinary rectangle loop reference");
        const auto o1 = sweep(circle1, loop);
        expectValid(o1, "sweep: circle r=1 along a construction rectangle loop");
        expectGeometry(o1, 36.0 * kPi, {12, 10, 2}, {5, 4, 0}, "sweep: construction rectangle loop");
        check(std::abs(o1.solid->metrics().volume_mm3 - ref.solid->metrics().volume_mm3) < 1e-6,
              "sweep: construction loop volume matches non-construction loop");

        auto circleLoopProfile = Profile::circle({0, 0}, 10);
        circleLoopProfile.construction = true;
        const auto circleLoop = makeSketch(L"构造圆路径", xyPlane(0), circleLoopProfile);
        const auto torus = sweep(circleSec, circleLoop);
        expectValid(torus, "sweep: circle r=2 along a construction circle path");
        expectGeometry(torus, 80.0 * kPi * kPi, {24, 24, 4}, {0, 0, 0}, "sweep: torus along a construction circle");

        Document doc;
        Sketch docSection = circle1;
        std::string why;
        check(doc.replaceSketch(docSection, false, why), "document accepts circle section for sweep");
        Sketch docPath = loop;
        check(doc.replaceSketch(docPath, false, why), "document accepts construction loop for sweep");
        const int docSectionId = doc.sketches().at(0).id;
        const int docPathId = doc.sketches().at(1).id;
        const int bodyId = doc.applySweepFeature(docSectionId, 0, docPathId, 0);
        check(near(doc.get(bodyId).solid.metrics().volume_mm3, 36.0 * kPi, 1e-3),
              "Document::applySweepFeature sweeps along a construction closed path");

        Profile secProfile = Profile::circle({0, 0}, 1);
        secProfile.construction = true;
        const auto constructionSection = makeSketch(L"构造圆截面", xyPlane(0), secProfile);
        expectFailure(sweep(constructionSection, loop), AdvancedIssue::InvalidSection, 1, -1,
                      {"Sweep section", "no profiles"}, "sweep: construction circle section remains rejected");
        const std::size_t bodiesBefore = doc.bodies().size();
        Sketch docConstructionSection = constructionSection;
        check(doc.replaceSketch(docConstructionSection, false, why),
              "document stores construction circle sketch as reference geometry");
        const int docConstructionSectionId = doc.sketches().back().id;
        bool rejectedSection = false;
        try {
            (void)doc.applySweepFeature(docConstructionSectionId, 0, docPathId, 0);
        } catch (const std::exception&) {
            rejectedSection = true;
        }
        check(rejectedSection && doc.bodies().size() == bodiesBefore,
              "Document::applySweepFeature rejects a construction section without creating a body");

        Profile bowtieProfile = poly({0, 0}, {{10, 10}, {10, 0}, {0, 10}, {0, 0}});
        bowtieProfile.construction = true;
        const auto bowtieLoop = makeSketch(L"构造自交回路", xyPlane(0), bowtieProfile);
        const auto bowtieOutcome = sweep(circle1, bowtieLoop);
        expectFailure(bowtieOutcome, AdvancedIssue::InvalidPath, 1, 1,
                      {"closed loop", "self-intersect", "edge 2"}, "sweep: construction bow-tie loop rejected");
        check(bowtieOutcome.message.find("no profiles") == std::string::npos,
              "sweep: construction bow-tie failure does not misreport no profiles");

        Profile foldedProfile = poly({0, 0}, {{10, 0}, {0, 0}});
        foldedProfile.construction = true;
        const auto foldedLoop = makeSketch(L"构造折叠回路", xyPlane(0), foldedProfile);
        const auto foldedOutcome = sweep(circle1, foldedLoop);
        expectFailure(foldedOutcome, AdvancedIssue::InvalidPath, 1, -1,
                      {"closed loop", "degenerate"}, "sweep: construction folded loop rejected");
        check(foldedOutcome.message.find("no profiles") == std::string::npos,
              "sweep: construction folded failure does not misreport no profiles");
    }
}

// ===========================================================================
// 4. Sweep: diagnosed failures.
// ===========================================================================
void verifySweepFailures() {
    const auto goodSec = circleSketch(L"圆截面", xyPlane(0), {0, 0}, 2);
    const auto goodPath = makeSketch(L"直线路径", xzPlane(0), poly({0, 0}, {{10, 0}}));

    // --- Empty inputs -------------------------------------------------------
    expectFailure(sweep(Sketch{}, goodPath), AdvancedIssue::EmptySketch, -1, -1,
                  {"Sweep section", "empty", "no profile"}, "sweep: empty section sketch");
    expectFailure(sweep(goodSec, Sketch{}), AdvancedIssue::EmptySketch, -1, -1,
                  {"Path sketch", "empty", "no path profile"}, "sweep: empty path sketch");
    expectFailure(sweep(Sketch{}, Sketch{}), AdvancedIssue::EmptySketch, -1, -1,
                  {"Sweep section", "empty"}, "sweep: both sketches empty");
    {
        const auto emptyProfile = makeSketch(L"空截面", xyPlane(0), Profile{});
        expectFailure(sweep(emptyProfile, goodPath), AdvancedIssue::InvalidSection, 1, -1,
                      {"Sweep section", "profile 1 is empty"}, "sweep: section has an empty profile");
    }

    // --- Invalid sections ---------------------------------------------------
    {
        const auto open = makeSketch(L"开放截面", xyPlane(0), poly({0, 0}, {{5, 0}, {5, 5}}));
        expectFailure(sweep(open, goodPath), AdvancedIssue::InvalidSection, 1, 2,
                      {"Sweep section", "open"}, "sweep: open section chain");
    }
    {
        const auto bowtie = makeSketch(L"自交截面", xyPlane(0), poly({0, 0}, {{10, 10}, {10, 0}, {0, 10}, {0, 0}}));
        expectFailure(sweep(bowtie, goodPath), AdvancedIssue::InvalidSection, 1, 1,
                      {"Sweep section", "self-intersect", "edge 2"}, "sweep: self-intersecting section");
    }
    {
        const auto degenerate = makeSketch(L"退化截面", xyPlane(0),
                                           poly({0, 0}, {{10, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}));
        expectFailure(sweep(degenerate, goodPath), AdvancedIssue::InvalidSection, 1, 2,
                      {"Sweep section", "degenerate", "edge 1"}, "sweep: zero-length edge in section");
    }
    {
        auto multi = goodSec;
        multi.profiles.push_back(Profile::circle({8, 0}, 1));
        expectFailure(sweep(multi, goodPath), AdvancedIssue::InvalidSection, 2, -1,
                      {"Sweep section", "2 separate contours", "exactly one"}, "sweep: section has two contours");
    }
    {
        auto hole = rectSketch(L"带孔截面", xyPlane(0), {0, 0}, {10, 10});
        hole.profiles.push_back(Profile::rectangle({3, 3}, {6, 6}));
        expectFailure(sweep(hole, goodPath), AdvancedIssue::InvalidSection, 2, -1,
                      {"Sweep section", "inner hole", "contour 2"}, "sweep: section has an inner hole");
    }
    {
        const auto badCircle = makeSketch(L"负半径截面", xyPlane(0), Profile{UV{0, 0}, {}, -1.0});
        expectFailure(sweep(badCircle, goodPath), AdvancedIssue::InvalidSection, 1, -1,
                      {"Sweep section", "circle", "radius"}, "sweep: section circle with negative radius");
    }
    {
        auto badPlane = goodSec;
        badPlane.plane.normal = {0, 0, 0};
        expectFailure(sweep(badPlane, goodPath), AdvancedIssue::InvalidSection, 1, -1,
                      {"Sweep section", "not a valid sketch profile", "Invalid sketch"},
                      "sweep: section sketch with an invalid plane");
    }

    // --- Invalid paths ------------------------------------------------------
    {
        auto multi = goodPath;
        multi.profiles.push_back(poly({0, 5}, {{10, 5}}));
        expectFailure(sweep(goodSec, multi), AdvancedIssue::InvalidPath, 2, -1,
                      {"Path sketch has 2 profiles", "exactly one"}, "sweep: path sketch has two profiles");
    }
    {
        const auto emptyProfile = makeSketch(L"空路径", xyPlane(0), Profile{});
        expectFailure(sweep(goodSec, emptyProfile), AdvancedIssue::InvalidPath, 1, -1,
                      {"profile 1 is empty", "neither a circle nor a chain"}, "sweep: path has an empty profile");
    }
    {
        const auto zeroLength = makeSketch(L"零长路径", xyPlane(0), poly({3, 3}, {{3, 3}}));
        expectFailure(sweep(goodSec, zeroLength), AdvancedIssue::InvalidPath, 1, 1,
                      {"segment 0", "edge 1", "degenerate"}, "sweep: single zero-length path segment");
    }
    {
        // Second segment is zero-length: path start (0,0), (10,0), (10,0).
        const auto zeroSecond = makeSketch(L"第二段零长", xyPlane(0), poly({0, 0}, {{10, 0}, {10, 0}}));
        expectFailure(sweep(goodSec, zeroSecond), AdvancedIssue::InvalidPath, 1, 2,
                      {"segment 1", "edge 2", "degenerate"}, "sweep: zero-length second path segment");
    }
    {
        // Arc segment whose start, through and end points are collinear.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{10, 0}, UV{5, 0}, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"共线圆弧", xyPlane(0), p)),
                      AdvancedIssue::InvalidPath, 1, 1, {"segment 0", "arc", "collinear"},
                      "sweep: path arc with collinear points");
    }
    {
        // Arc segment whose through point coincides with the start point.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{10, 0}, UV{0, 0}, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"重合圆弧点", xyPlane(0), p)),
                      AdvancedIssue::InvalidPath, 1, 1, {"segment 0", "through point coincides"},
                      "sweep: path arc whose through point equals its start");
    }
    {
        // Path point with a non-finite coordinate.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{std::nan(""), 0}, std::nullopt, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"非有限路径", xyPlane(0), p)),
                      AdvancedIssue::InvalidPath, 1, 1, {"segment 0", "edge 1", "non-finite"},
                      "sweep: path with a non-finite point");
    }
    {
        // Two straight segments going out and back enclose no area: rejected as
        // a degenerate closed loop by the planar analysis.
        const auto closedTwo = makeSketch(L"两段闭环", xyPlane(0), poly({0, 0}, {{10, 0}, {0, 0}}));
        expectFailure(sweep(goodSec, closedTwo), AdvancedIssue::InvalidPath, 1, -1,
                      {"closed loop", "degenerate"}, "sweep: closed path of two straight segments folds back");
    }
    {
        const auto bowtieLoop = makeSketch(L"自交回路", xyPlane(0),
                                           poly({0, 0}, {{10, 10}, {10, 0}, {0, 10}, {0, 0}}));
        expectFailure(sweep(goodSec, bowtieLoop), AdvancedIssue::InvalidPath, 1, 1,
                      {"closed loop", "self-intersect", "edge 2"}, "sweep: self-intersecting closed path loop");
    }
    {
        auto badPlane = goodPath;
        badPlane.plane.normal = {1, 1, 0};
        expectFailure(sweep(goodSec, badPlane), AdvancedIssue::InvalidPath, 1, -1,
                      {"Path", "not a valid sketch profile", "Invalid sketch"},
                      "sweep: path sketch with an invalid plane");
    }
    {
        // Circular path with a non-positive radius in a hand-built profile.
        const auto badCircle = makeSketch(L"负半径路径", xyPlane(0), Profile{UV{0, 0}, {}, -3.0});
        expectFailure(sweep(goodSec, badCircle), AdvancedIssue::InvalidPath, 1, -1,
                      {"path profile 1 is a circle", "invalid radius"},
                      "sweep: circular path with negative radius");
    }

    // --- Discontinuous paths (restart segments) -----------------------------
    {
        // Restart at 0-based segment index 2 (the third edge starts a new run).
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{5, 0}, std::nullopt, std::nullopt});
        p.chain.push_back(Segment{{10, 0}, std::nullopt, std::nullopt});
        p.chain.push_back(Segment{{25, 0}, std::nullopt, UV{20, 0}});
        p.chain.push_back(Segment{{30, 0}, std::nullopt, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"断开路径", xyPlane(0), p)),
                      AdvancedIssue::PathDiscontinuous, 1, 3,
                      {"discontinuous", "segment 2", "edge 3", "(20, 0)"},
                      "sweep: path restart at segment index 2 reports edge 3");
    }
    {
        // Restart at 0-based segment index 0 (the first edge already starts a
        // new run): 1-based edge 1.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{5, 0}, std::nullopt, UV{1, 0}});
        p.chain.push_back(Segment{{10, 0}, std::nullopt, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"首段断开", xyPlane(0), p)),
                      AdvancedIssue::PathDiscontinuous, 1, 1,
                      {"discontinuous", "segment 0", "edge 1", "(1, 0)"},
                      "sweep: path restart at segment index 0 reports edge 1");
    }
    {
        // Restart at segment index 1 where that restart segment is itself
        // zero-length: the discontinuity must win over degenerate-segment
        // diagnostics and report edge 2.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{8, 0}, std::nullopt, std::nullopt});
        p.chain.push_back(Segment{{2, 0}, std::nullopt, UV{2, 0}});
        p.chain.push_back(Segment{{12, 0}, std::nullopt, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"断开零长段", xzPlane(0), p)),
                      AdvancedIssue::PathDiscontinuous, 1, 2,
                      {"discontinuous", "segment 1", "edge 2", "(2, 0)"},
                      "sweep: restart with a zero-length run is still PathDiscontinuous at edge 2");
    }
    {
        // R19 UI-style broken path: run 1 is (0,0)->(8,0); run 2 restarts at
        // (2,0) and ends at (12,0), attached to the second segment.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{8, 0}, std::nullopt, std::nullopt});
        p.chain.push_back(Segment{{12, 0}, std::nullopt, UV{2, 0}});
        expectFailure(sweep(goodSec, makeSketch(L"断开路径(UI)", xzPlane(0), p)),
                      AdvancedIssue::PathDiscontinuous, 1, 2,
                      {"discontinuous", "segment 1", "edge 2", "(2, 0)"},
                      "sweep: UI-style discontinuous path reports edge 2 (second segment)");
    }
    {
        // Two restarts: the first one (segment index 1) is reported.
        Profile p;
        p.start = {0, 0};
        p.chain.push_back(Segment{{5, 0}, std::nullopt, std::nullopt});
        p.chain.push_back(Segment{{8, 0}, std::nullopt, UV{7, 0}});
        p.chain.push_back(Segment{{12, 0}, std::nullopt, UV{11, 0}});
        p.chain.push_back(Segment{{15, 0}, std::nullopt, std::nullopt});
        expectFailure(sweep(goodSec, makeSketch(L"多处断开", xyPlane(0), p)),
                      AdvancedIssue::PathDiscontinuous, 1, 2,
                      {"segment 1", "edge 2"}, "sweep: first of several path restarts is reported");
    }

    // --- Kernel failure on a self-intersecting sweep ------------------------
    {
        // A 12 mm wide rectangle section on a quarter arc of centreline radius
        // 5: the inner half of the section overlaps itself across the centre of
        // curvature. OCCT builds an invalid shape, which must not be accepted.
        const auto wide = rectSketch(L"过宽矩形", xyPlane(0), {-6, -0.5}, {6, 0.5});
        const auto arcPath = makeSketch(L"仅圆弧", xyPlane(0), arcOnlyProfile());
        expectFailure(sweep(wide, arcPath), AdvancedIssue::KernelFailure, -1, -1,
                      {"sweep result failed the OCCT validity check"},
                      "sweep: section wider than the bend radius is rejected");
    }
}

// ===========================================================================
// 5. Robustness: malformed sketches never throw and never yield solids, and
//    results interoperate with Document/Solid.
// ===========================================================================
void verifyRobustness() {
    const auto goodSection = circleSketch(L"截面", xyPlane(0), {0, 0}, 2);
    const auto goodRect = rectSketch(L"矩形截面", xyPlane(0), {-1, -1}, {1, 1});
    const auto goodPath = makeSketch(L"路径", xzPlane(0), poly({0, 0}, {{10, 0}}));

    // An open chain is invalid as a section but is a perfectly good sweep path:
    // circle r=2 along the V path (0,0)->(5,0)->(5,5) is a mitred tube of
    // volume pi*4*(5+5) = 40*pi with bounds x 0..7, y -2..5, z -2..2.
    const auto openV = makeSketch(L"开放折线", xyPlane(0), poly({0, 0}, {{5, 0}, {5, 5}}));
    const auto vSweep = sweep(goodSection, openV);
    expectValid(vSweep, "robustness: an open 2-segment chain is accepted as a sweep path");
    expectGeometry(vSweep, 40.0 * kPi, {7, 7, 4}, {3.5, 1.5, 0}, "sweep: V path with a circular section");

    std::vector<Sketch> malformed;
    malformed.push_back(Sketch{});
    malformed.push_back(makeSketch(L"空轮廓", xyPlane(0), Profile{}));
    malformed.push_back(openV); // valid only as an open sweep path
    malformed.push_back(makeSketch(L"自交", xyPlane(0), poly({0, 0}, {{10, 10}, {10, 0}, {0, 10}, {0, 0}})));
    malformed.push_back(makeSketch(L"零长边", xyPlane(0), poly({0, 0}, {{5, 0}, {5, 0}, {5, 5}, {0, 5}, {0, 0}})));
    malformed.push_back(makeSketch(L"非有限", xyPlane(0), poly({0, 0}, {{std::nan(""), 0}, {5, 0}, {5, 5}, {0, 5}, {0, 0}})));
    malformed.push_back(makeSketch(L"负圆", xyPlane(0), Profile{UV{0, 0}, {}, -1.0}));
    {
        auto multi = makeSketch(L"多轮廓", xyPlane(0), Profile::rectangle({0, 0}, {10, 10}));
        multi.profiles.push_back(Profile::rectangle({20, 0}, {25, 5}));
        malformed.push_back(multi);
    }
    {
        auto hole = makeSketch(L"带孔", xyPlane(0), Profile::rectangle({0, 0}, {20, 20}));
        hole.profiles.push_back(Profile::rectangle({5, 5}, {10, 10}));
        malformed.push_back(hole);
    }
    {
        auto badPlane = goodRect;
        badPlane.plane.normal = {0, 0, 0};
        malformed.push_back(badPlane);
    }
    {
        Profile run;
        run.start = {0, 0};
        run.chain.push_back(Segment{{5, 0}, std::nullopt, std::nullopt});
        run.chain.push_back(Segment{{10, 0}, std::nullopt, UV{8, 0}});
        malformed.push_back(makeSketch(L"断开", xyPlane(0), run));
    }
    {
        Profile arc;
        arc.start = {0, 0};
        arc.chain.push_back(Segment{{10, 0}, UV{5, 0}, std::nullopt});
        malformed.push_back(makeSketch(L"共线弧", xyPlane(0), arc));
    }
    std::vector<Sketch> malformedPaths;
    for (std::size_t i = 0; i < malformed.size(); ++i)
        if (i != 2) malformedPaths.push_back(malformed[i]);

    // Every malformed sketch as either loft section, sweep section or sweep
    // path must come back as a clean diagnosed failure (no throw, no solid).
    bool loftClean = true, sweepSectionClean = true, sweepPathClean = true;
    try {
        for (const auto& bad : malformed) {
            const auto asB = loft(goodRect, bad);
            const auto asA = loft(bad, goodRect);
            for (const auto* o : {&asB, &asA})
                if (o->ok || o->solid.has_value() || o->issue == AdvancedIssue::None || o->message.empty())
                    loftClean = false;
            const auto s = sweep(bad, goodPath);
            if (s.ok || s.solid.has_value() || s.issue == AdvancedIssue::None || s.message.empty())
                sweepSectionClean = false;
        }
        for (const auto& bad : malformedPaths) {
            const auto p = sweep(goodSection, bad);
            if (p.ok || p.solid.has_value() || p.issue == AdvancedIssue::None || p.message.empty())
                sweepPathClean = false;
        }
    } catch (const std::exception&) {
        loftClean = sweepSectionClean = sweepPathClean = false;
    } catch (...) {
        loftClean = sweepSectionClean = sweepPathClean = false;
    }
    check(loftClean, "robustness: all " + std::to_string(malformed.size() * 2) +
                         " malformed loft inputs return diagnosed failures without throwing");
    check(sweepSectionClean, "robustness: all " + std::to_string(malformed.size()) +
                                 " malformed sweep section inputs return diagnosed failures without throwing");
    check(sweepPathClean, "robustness: all " + std::to_string(malformedPaths.size()) +
                              " malformed sweep path inputs return diagnosed failures without throwing");

    // A sweep on the two-swap order of valid inputs is unaffected by a
    // previously failed call (no leaking kernel state): same volume each time.
    const auto failed = sweep(goodSection, Sketch{});
    const auto again = sweep(goodSection, goodPath);
    check(!failed.ok && failed.issue == AdvancedIssue::EmptySketch && again.ok && again.solid &&
              near(again.solid->metrics().volume_mm3, 40.0 * kPi, 1e-3),
          "robustness: a failed sweep does not disturb a following sweep");

    // Loft and sweep outcomes are ordinary Solids: they can be added to a
    // Document, measured and undone like any other body.
    const auto prism = loft(rectSketch(L"A", xyPlane(0), {0, 0}, {10, 10}),
                            rectSketch(L"B", xyPlane(10), {0, 0}, {10, 10}));
    const auto pipe = sweep(circleSketch(L"圆截面", xyPlane(0), {0, 0}, 2),
                            makeSketch(L"路径", xzPlane(0), poly({0, 0}, {{10, 0}})));
    Document doc;
    const int loftId = doc.add(L"放样体", *prism.solid);
    const int sweepId = doc.add(L"扫掠体", *pipe.solid);
    check(loftId == 1 && sweepId == 2 && doc.bodies().size() == 2 && doc.revision() == 2 &&
              near(doc.get(loftId).solid.metrics().volume_mm3, 1000.0, 1e-6) &&
              near(doc.get(sweepId).solid.metrics().volume_mm3, 40.0 * kPi, 1e-3),
          "integration: loft and sweep solids are added to a Document as ordinary bodies");
    doc.undo();
    check(doc.bodies().size() == 1 && doc.get(loftId).name == L"放样体" && doc.revision() == 3,
          "integration: undoing a swept body restores the document with the lofted body intact");
}

} // namespace

void verifyAdvanced() {
    verifyLoftSuccess();
    verifyLoftFailures();
    verifySweepSuccess();
    verifySweepFailures();
    verifyRobustness();
    std::cout << "advanced summary: " << passCount << " checks passed" << std::endl;
}
