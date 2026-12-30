// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/selection.h>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Geometry {
    std::vector<rad_profile_view> profiles;
    std::vector<rad_segment_view> segments;

    uint32_t add(rad_uv start, double radius, std::vector<rad_segment_view> chain) {
        const uint32_t first = static_cast<uint32_t>(segments.size());
        profiles.push_back({start, radius, first, static_cast<uint32_t>(chain.size())});
        for (const auto& segment : chain) segments.push_back(segment);
        return static_cast<uint32_t>(profiles.size() - 1);
    }

    uint32_t addEllipse(rad_uv center, double x, double y, double angle) {
        const uint32_t first = static_cast<uint32_t>(segments.size());
        profiles.push_back({center, 0, first, 0, x, y, angle});
        return static_cast<uint32_t>(profiles.size() - 1);
    }
};

rad_segment_view line(rad_uv end) {
    return {end, {}, {}, 0, 0};
}

rad_segment_view arc(rad_uv end, rad_uv through) {
    return {end, through, {}, RAD_SEGMENT_ARC, 0};
}

rad_segment_view restarted(rad_uv restart, rad_uv end) {
    return {end, {}, restart, RAD_SEGMENT_RESTART, 0};
}

rad_hit_config config() {
    return {sizeof(rad_hit_config), 1, 100, 300, 5, 0, 14, 7};
}

rad_uv viewOf(const rad_hit_config& c, rad_uv p) {
    const double cs = std::cos(c.rotation), sn = std::sin(c.rotation);
    return {c.origin_x + c.scale * (cs * p.u + sn * p.v),
            c.origin_y + c.scale * (sn * p.u - cs * p.v)};
}

void pick(const Geometry& geometry, const rad_hit_config& c, rad_uv world,
          uint32_t kind, uint32_t contour, uint32_t index, const char* what) {
    const rad_uv view = viewOf(c, world);
    rad_hit hit{};
    const int found = rad_pick_v1(&c, geometry.profiles.data(),
                                  static_cast<uint32_t>(geometry.profiles.size()),
                                  geometry.segments.data(),
                                  static_cast<uint32_t>(geometry.segments.size()),
                                  view.u, view.v, &hit);
    check(found == 1 && hit.pick.kind == kind && hit.pick.contour == contour &&
              hit.pick.index == index,
          what);
}

void miss(const Geometry& geometry, const rad_hit_config& c, rad_uv world, const char* what) {
    const rad_uv view = viewOf(c, world);
    rad_hit hit{};
    check(rad_pick_v1(&c, geometry.profiles.data(),
                      static_cast<uint32_t>(geometry.profiles.size()),
                      geometry.segments.data(),
                      static_cast<uint32_t>(geometry.segments.size()),
                      view.u, view.v, &hit) == 0,
          what);
}

void testGeometry() {
    Geometry g;
    g.add({0, 0}, 0, {line({20, 0}), line({20, 20})});
    g.add({50, 10}, 5, {});
    g.add({0, 30}, 0, {line({10, 30}), restarted({30, 30}, {40, 40})});
    g.add({60, 0}, 0, {line({70, 0}), arc({90, 0}, {80, 10}), line({100, 0})});
    const rad_hit_config c = config();

    pick(g, c, {20.5, 0.3}, RAD_HIT_VERTEX, 0, 1, "vertex priority beats closer edge");
    pick(g, c, {10, 0.8}, RAD_HIT_EDGE, 0, 0, "straight edge");
    pick(g, c, {1.5, 1.5}, RAD_HIT_EDGE, 0, 0, "edge closer than non-priority vertex");
    pick(g, c, {55, 10}, RAD_HIT_CIRCLE, 1, 0, "circle circumference");
    pick(g, c, {50, 10}, RAD_HIT_CIRCLE, 1, 0, "circle centre vertex");
    pick(g, c, {80, 10}, RAD_HIT_EDGE, 3, 1, "sampled arc");
    miss(g, c, {80, 0}, "arc chord midpoint is outside tolerance");
    pick(g, c, {30, 30}, RAD_HIT_EDGE, 2, 1, "restart edge starts at restart point");
    pick(g, c, {35, 35}, RAD_HIT_EDGE, 2, 1, "restart edge midpoint");

    rad_hit_config noVertices = c;
    noVertices.include_vertices = 0;
    pick(g, noVertices, {20, 0}, RAD_HIT_EDGE, 0, 0, "vertices disabled keeps edge tie order");
    miss(g, noVertices, {50, 10}, "circle centre without vertices is outside tolerance");
    pick(g, noVertices, {53, 10}, RAD_HIT_CIRCLE, 1, 0, "circle circumference without vertices");

    rad_hit_config rotated = c;
    rotated.rotation = std::acos(-1.0) / 2;
    pick(g, rotated, {20, 0}, RAD_HIT_VERTEX, 0, 1, "rotated view");
    pick(g, rotated, {80, 10}, RAD_HIT_EDGE, 3, 1, "rotated sampled arc");

    rad_hit_config closedConfig = c;
    Geometry closed;
    closed.add({0, 0}, 0, {line({20, 0}), line({20, 20}), line({0, 0})});
    pick(closed, closedConfig, {20, 20}, RAD_HIT_VERTEX, 0, 2, "closed profile vertex");
    pick(closed, closedConfig, {10, 10}, RAD_HIT_EDGE, 0, 2, "closed profile closing edge");
    pick(closed, closedConfig, {0, 0}, RAD_HIT_VERTEX, 0, 0, "closed profile seam");
}

void testBoundaries() {
    Geometry g;
    g.add({0, 0}, 0, {line({20, 0})});
    rad_hit_config c = config();
    rad_hit hit{};
    const rad_uv view = viewOf(c, {10, 0});
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      view.u, view.v, &hit) == 1, "valid pick");
    c.size = 0;
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      view.u, view.v, &hit) == -1, "wrong ABI size");
    c = config();
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      NAN, view.v, &hit) == -1, "nonfinite view sample");
    c.scale = 0;
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      view.u, view.v, &hit) == -1, "bad scale");
    c = config();
    g.segments[0].flags = 8;
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      view.u, view.v, &hit) == -1, "bad segment flags");
    g.segments[0].flags = 0;
    g.profiles[0].segment_count = 2;
    check(rad_pick_v1(&c, g.profiles.data(), 1, g.segments.data(), 1,
                      view.u, view.v, &hit) == -1, "segment range overflow");

    rad_pick items[2]{};
    uint32_t count = 0;
    const rad_hit first{{RAD_HIT_EDGE, 0, 0}, 0};
    rad_hit second{{RAD_HIT_CIRCLE, 1, 0}, 0};
    check(rad_selection_toggle_v1(items, &count, 2, &first) == 1 && count == 1,
          "selection add first");
    check(rad_selection_toggle_v1(items, &count, 2, &second) == 1 && count == 2,
          "selection add second");
    check(rad_selection_toggle_v1(items, &count, 2, &first) == 1 && count == 1 &&
              items[0].kind == RAD_HIT_CIRCLE,
          "selection removes and preserves order");
    rad_hit third{{RAD_HIT_VERTEX, 0, 1}, 0};
    check(rad_selection_toggle_v1(items, &count, 2, &third) == 1 && count == 2,
          "selection refill");
    check(rad_selection_toggle_v1(items, &count, 2, &first) == 0 && count == 2,
          "selection full leaves list unchanged");
    check(rad_selection_toggle_v1(items, &count, 2, nullptr) == 1 && count == 0,
          "selection null hit clears");
    check(rad_selection_toggle_v1(nullptr, &count, 2, &first) == 0 && count == 0,
          "selection null items rejected");
}

void near(double actual, double expected, const char* what) {
    check(std::abs(actual - expected) <= 1e-9, what);
}

void testMeasure() {
    Geometry g;
    g.add({0, 0}, 0, {line({20, 0}), line({20, 20})});
    g.add({50, 10}, 5, {});
    g.add({0, 30}, 0, {line({10, 30}), restarted({30, 30}, {40, 40})});
    g.add({60, 0}, 0, {line({70, 0}), arc({90, 0}, {80, 10}), line({100, 0})});
    g.add({110, 0}, 0, {line({120, 20})});
    auto measure = [&](rad_pick pick, rad_measure& m) {
        return rad_measure_v1(g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                              g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                              pick, &m);
    };
    auto point = [](const rad_measure& m, uint32_t field) {
        rad_uv p{};
        check(rad_measure_point_v1(&m, field, &p) == 1, "measure anchor");
        return p;
    };
    auto value = [](const rad_measure& m, uint32_t field, uint32_t y = 0) {
        double result = 0;
        check(rad_measure_value_v1(&m, field, y, &result) == 1, "measure value");
        return result;
    };

    rad_measure m{};
    check(measure({RAD_HIT_EDGE, 0, 0}, m) == 1 && m.kind == RAD_MEASURE_LINE,
          "line measure");
    near(m.a.u, 0, "line a"); near(m.b.u, 20, "line b");
    near(value(m, RAD_MEASURE_LENGTH), 20, "line length");
    near(value(m, RAD_MEASURE_DIRECTION), 0, "line direction");
    near(point(m, RAD_MEASURE_MIDDLE).u, 10, "line middle u");
    near(point(m, RAD_MEASURE_CENTER).u, 0, "line centre fallback");

    check(measure({RAD_HIT_EDGE, 0, 1}, m) == 1, "vertical line measure");
    near(value(m, RAD_MEASURE_LENGTH), 20, "vertical length");
    near(value(m, RAD_MEASURE_DIRECTION), 90, "vertical direction");
    near(value(m, RAD_MEASURE_MIDDLE, 1), 10, "vertical middle v");
    near(value(m, RAD_MEASURE_END, 1), 20, "vertical end v");
    near(value(m, RAD_MEASURE_CENTER, 1), 0, "vertical centre v");

    check(measure({RAD_HIT_EDGE, 4, 0}, m) == 1, "sloped line measure");
    near(value(m, RAD_MEASURE_DIRECTION), 63.43494882292201, "sloped direction");
    near(value(m, RAD_MEASURE_LENGTH), std::sqrt(500.0), "sloped length");

    check(measure({RAD_HIT_CIRCLE, 1, 0}, m) == 1 && m.kind == RAD_MEASURE_CIRCLE,
          "circle measure");
    near(m.radius, 5, "circle radius");
    near(m.sweep, 2 * std::acos(-1.0), "circle sweep");
    near(value(m, RAD_MEASURE_RADIUS), 5, "circle value radius");
    near(value(m, RAD_MEASURE_SWEEP), 360, "circle value sweep");
    near(value(m, RAD_MEASURE_ARC_LENGTH), 10 * std::acos(-1.0), "circle arc length");
    near(point(m, RAD_MEASURE_CENTER).u, 50, "circle centre u");
    near(point(m, RAD_MEASURE_CENTER).v, 10, "circle centre v");
    near(point(m, RAD_MEASURE_MIDDLE).u, 50, "circle midpoint fallback");

    check(measure({RAD_HIT_EDGE, 3, 1}, m) == 1 && m.kind == RAD_MEASURE_ARC,
          "arc measure");
    near(m.a.u, 70, "arc a"); near(m.b.u, 90, "arc b");
    near(m.center.u, 80, "arc centre u"); near(m.center.v, 0, "arc centre v");
    near(m.radius, 10, "arc radius");
    near(m.sweep, -std::acos(-1.0), "arc sweep sign");
    near(value(m, RAD_MEASURE_RADIUS), 10, "arc radius value");
    near(value(m, RAD_MEASURE_SWEEP), 180, "arc sweep degrees");
    near(value(m, RAD_MEASURE_ARC_LENGTH), 10 * std::acos(-1.0), "arc length value");
    near(point(m, RAD_MEASURE_MIDDLE).u, 80, "arc middle u");
    near(point(m, RAD_MEASURE_MIDDLE).v, 10, "arc middle v");
    near(point(m, RAD_MEASURE_CENTER).v, 0, "arc centre anchor v");

    check(measure({RAD_HIT_EDGE, 2, 1}, m) == 0, "restart edge has no measure");
    check(measure({RAD_HIT_VERTEX, 0, 1}, m) == 0, "vertex has no measure");
    check(measure({RAD_HIT_EDGE, 0, 9}, m) == 0, "edge index out of range");
    check(rad_measure_v1(g.profiles.data(), 5, g.segments.data(), 9,
                         {RAD_HIT_EDGE, 9, 0}, &m) == -1, "contour out of range");
    check(rad_measure_v1(nullptr, 5, g.segments.data(), 9,
                         {RAD_HIT_EDGE, 0, 0}, &m) == -1, "null profiles");
    rad_uv anchor{};
    check(rad_measure_point_v1(&m, 99, &anchor) == -1, "bad measure field");
    double number = 0;
    check(rad_measure_value_v1(&m, RAD_MEASURE_LENGTH, 0, nullptr) == -1,
          "null value result");
    check(rad_measure_value_v1(nullptr, RAD_MEASURE_LENGTH, 0, &number) == -1,
          "null measure");
}

void testEllipsePick() {
    const double pi = std::acos(-1.0);
    Geometry g;
    g.add({0, 0}, 0, {line({40, 0}), line({40, 30})});
    const uint32_t e0 = g.addEllipse({120, 40}, 14, 6, 0.45);
    const uint32_t e1 = g.addEllipse({-80, 60}, 5, 11, -0.7);
    rad_hit_config c = config();

    auto ellipsePoint = [](rad_uv center, double x, double y, double angle, double t) {
        const double u = x * std::cos(t), v = y * std::sin(t);
        return rad_uv{center.u + u * std::cos(angle) - v * std::sin(angle),
                      center.v + u * std::sin(angle) + v * std::cos(angle)};
    };
    auto referenceDistance = [&](rad_uv center, double x, double y, double angle, rad_uv target) {
        double best = 1e300;
        for (int i = 0; i < 400000; ++i) {
            const rad_uv p = ellipsePoint(center, x, y, angle, 2 * pi * i / 400000.0);
            best = std::min(best, std::hypot(p.u - target.u, p.v - target.v));
        }
        return best;
    };

    const rad_uv e0Major = ellipsePoint({120, 40}, 14, 6, 0.45, 0.0);
    pick(g, c, e0Major, RAD_HIT_CIRCLE, e0, 0, "ellipse major vertex on curve");
    pick(g, c, {120, 40}, RAD_HIT_CIRCLE, e0, 0, "ellipse centre vertex");
    pick(g, c, ellipsePoint({120, 40}, 14, 6, 0.45, 0.9), RAD_HIT_CIRCLE, e0, 0,
         "rotated ellipse oblique curve");
    const rad_uv e1MinorTop = ellipsePoint({-80, 60}, 5, 11, -0.7, pi / 2);
    pick(g, c, e1MinorTop, RAD_HIT_CIRCLE, e1, 0, "x<y ellipse local minor endpoint");

    rad_hit_config noVertices = c;
    noVertices.include_vertices = 0;
    miss(g, noVertices, {120, 40}, "ellipse centre without vertices outside curve tolerance");
    pick(g, noVertices, ellipsePoint({120, 40}, 14, 6, 0.45, 1.1), RAD_HIT_CIRCLE, e0, 0,
         "ellipse curve without vertices");

    // Exact distance cross-check against dense polyline sampling across both
    // semi-axis orderings, axis endpoints and interior/exterior targets.
    rad_hit_config wide = c;
    wide.include_vertices = 0;
    wide.tolerance = 1e7;
    const auto checkDistance = [&](uint32_t contour, double x, double y, double angle,
                                  rad_uv center, rad_uv target, const char* what) {
        rad_hit hit{};
        const rad_uv view = viewOf(wide, target);
        const int found = rad_pick_v1(&wide, g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                                      g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                                      view.u, view.v, &hit);
        const double expected = referenceDistance(center, x, y, angle, target);
        const std::string detail = std::string(what) + " [found=" + std::to_string(found) +
            " kind=" + std::to_string(hit.pick.kind) + " contour=" + std::to_string(hit.pick.contour) +
            " wantContour=" + std::to_string(contour) + " dist=" + std::to_string(hit.distance) +
            " ref=" + std::to_string(expected) + "]";
        check(found == 1 && hit.pick.kind == RAD_HIT_CIRCLE && hit.pick.contour == contour,
              detail.c_str());
        check(std::abs(hit.distance - expected) < 2e-4, detail.c_str());
    };
    checkDistance(e0, 14, 6, 0.45, {120, 40}, {120, 40}, "ellipse centre distance is semi-axis");
    checkDistance(e0, 14, 6, 0.45, {120, 40}, ellipsePoint({120, 40}, 14, 6, 0.45, 2.1),
                  "ellipse exact curve point has zero distance");
    checkDistance(e0, 14, 6, 0.45, {120, 40}, {150, 62}, "ellipse exterior target distance");
    checkDistance(e1, 5, 11, -0.7, {-80, 60}, {-62, 88}, "x<y ellipse exterior target distance");
    checkDistance(e1, 5, 11, -0.7, {-80, 60}, {-76, 55}, "x<y ellipse interior target distance");

    // Priorities: a closer straight edge beats a farther ellipse curve and vice
    // versa; an off-curve target has its nearest ellipse curve point chosen.
    Geometry mixed;
    mixed.addEllipse({0, 0}, 10, 4, 0);
    mixed.add({10.3, -20}, 0, {line({10.3, 20})});
    pick(mixed, c, {10.2, 0}, RAD_HIT_EDGE, 1, 0, "closer line edge beats ellipse curve");
    pick(mixed, c, {10.05, 0}, RAD_HIT_CIRCLE, 0, 0, "closer ellipse curve beats line edge");

    Geometry circleOverlap;
    circleOverlap.addEllipse({0, 0}, 12, 8, 0);
    circleOverlap.add({0, 0}, 10, {});
    pick(circleOverlap, c, {10, 0}, RAD_HIT_CIRCLE, 1, 0, "circle circumference beats inner ellipse point");
    pick(circleOverlap, c, {12, 0}, RAD_HIT_CIRCLE, 0, 0, "ellipse major rim beats concentric circle");

    rad_measure m{};
    check(rad_measure_v1(g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                         g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                         {RAD_HIT_CIRCLE, e0, 0}, &m) == 0,
          "ellipse circumference has no circle measurement");
    check(rad_measure_v1(g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                         g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                         {RAD_HIT_CIRCLE, e0, 3}, &m) == 0,
          "ellipse centre pick has no circle measurement");

    const rad_uv sampleView = viewOf(c, e0Major);
    auto expectInvalid = [&](const char* what) {
        rad_hit hit{};
        check(rad_pick_v1(&c, g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                          g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                          sampleView.u, sampleView.v, &hit) == -1, what);
    };
    const size_t savedIndex = e0;
    rad_profile_view saved = g.profiles[savedIndex];
    g.profiles[savedIndex].ellipse_x = -14;
    expectInvalid("negative ellipse semi-axis rejected");
    g.profiles[savedIndex] = saved;
    g.profiles[savedIndex].ellipse_y = 0;
    expectInvalid("zero ellipse semi-axis rejected");
    g.profiles[savedIndex] = saved;
    g.profiles[savedIndex].ellipse_x = 0;
    g.profiles[savedIndex].ellipse_y = 0;
    g.profiles[savedIndex].ellipse_angle = 0.4;
    expectInvalid("ellipse angle without semi-axes rejected");
    g.profiles[savedIndex] = saved;
    g.profiles[savedIndex].ellipse_angle = NAN;
    expectInvalid("NaN ellipse angle rejected");
    g.profiles[savedIndex] = saved;
    g.profiles[savedIndex].radius = 3;
    expectInvalid("ellipse with non-zero circle radius rejected");
    g.profiles[savedIndex] = saved;
    g.profiles[savedIndex].first_segment = 0;
    g.profiles[savedIndex].segment_count = 1;
    expectInvalid("ellipse with segments rejected");
    g.profiles[savedIndex] = saved;

    check(g.profiles[0].ellipse_x == 0 && g.profiles[0].ellipse_y == 0 &&
              g.profiles[0].ellipse_angle == 0,
          "aggregate profile init leaves non-ellipse fields zeroed");
    pick(g, c, {20, 0}, RAD_HIT_EDGE, 0, 0, "non-ellipse profile behavior unchanged");
}

} // namespace

int main() try {
    testGeometry();
    testBoundaries();
    testMeasure();
    testEllipsePick();
    std::cout << "PASS selection geometry and priority\n";
    std::cout << "PASS selection toggle and boundaries\n";
    std::cout << "PASS measurement values and annotation anchors\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
