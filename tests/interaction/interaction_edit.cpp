// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/sketch_edit.h>
#include <rad3d/selection.h>

#include <cmath>
#include <iostream>
#include <stdexcept>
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
};

rad_segment_view line(rad_uv end) { return {end, {}, {}, 0, 0}; }
rad_segment_view arc(rad_uv end, rad_uv through) {
    return {end, through, {}, RAD_SEGMENT_ARC, 0};
}

Geometry arcGeometry() {
    Geometry g;
    g.add({0, 0}, 0, {arc({10, 0}, {5, 5})});
    return g;
}

rad_pick edgePick(uint32_t index = 0) { return {RAD_HIT_EDGE, 0, index}; }

double measured(const Geometry& g, uint32_t field, uint32_t y = 0) {
    rad_measure measure{};
    check(rad_measure_v1(g.profiles.data(), static_cast<uint32_t>(g.profiles.size()),
                         g.segments.data(), static_cast<uint32_t>(g.segments.size()),
                         edgePick(), &measure) == 1,
          "measure after edit");
    double value = 0;
    check(rad_measure_value_v1(&measure, field, y, &value) == 1, "measure value after edit");
    return value;
}

bool edit(Geometry& g, uint32_t field, uint32_t y, double value, rad_edit_result* result = nullptr,
          rad_pick pick = edgePick()) {
    Geometry out;
    out.profiles.resize(g.profiles.size());
    out.segments.resize(g.segments.size());
    rad_edit_result local{};
    const int status = rad_measure_edit_v1(
        g.profiles.data(), static_cast<uint32_t>(g.profiles.size()), g.segments.data(),
        static_cast<uint32_t>(g.segments.size()), pick, field, y, value,
        out.profiles.data(), out.segments.data(), &local);
    if (result) *result = local;
    if (status <= 0) return false;
    if (local.kind == RAD_EDIT_RESHAPE) g = out;
    return true;
}

bool close(double a, double b) { return std::abs(a - b) <= 1e-7; }

void testArcNumeric() {
    Geometry g = arcGeometry();
    struct Edit {
        uint32_t field;
        double value;
    };
    for (const auto& item : std::vector<Edit>{
             {RAD_MEASURE_RADIUS, 20.0}, {RAD_MEASURE_SWEEP, 252.7585},
             {RAD_MEASURE_ARC_LENGTH, 55.0}, {RAD_MEASURE_CENTER, 80.0},
             {RAD_MEASURE_MIDDLE, 81.0}, {RAD_MEASURE_START, 75.0},
             {RAD_MEASURE_END, 87.0}}) {
        check(edit(g, item.field, 0, item.value), "arc numeric edit failed");
        check(close(measured(g, item.field), item.value), "arc numeric value mismatch");
        rad_measure m{};
        check(rad_measure_v1(g.profiles.data(), 1, g.segments.data(), 1, edgePick(), &m) == 1 &&
                  m.kind == RAD_MEASURE_ARC,
              "arc lost after numeric edit");
    }
    check(!edit(g, RAD_MEASURE_SWEEP, 0, 360), "full-turn sweep accepted");
    check(!edit(g, RAD_MEASURE_RADIUS, 0, 0), "zero radius accepted");
    check(!edit(g, RAD_MEASURE_RADIUS, 0, -2), "negative radius accepted");
    check(!edit(g, RAD_MEASURE_SWEEP, 0, 0), "zero sweep accepted");
    check(!edit(g, RAD_MEASURE_ARC_LENGTH, 0, std::nan("")), "NaN accepted");
    check(!edit(g, RAD_MEASURE_LENGTH, 0, 100001), "too large accepted");

    // Radius and sweep edits keep the same centre and update the through point.
    Geometry fresh = arcGeometry();
    rad_measure before{};
    check(rad_measure_v1(fresh.profiles.data(), 1, fresh.segments.data(), 1, edgePick(), &before) == 1,
          "fresh arc measure");
    check(edit(fresh, RAD_MEASURE_RADIUS, 0, 8), "radius reshape");
    rad_measure after{};
    check(rad_measure_v1(fresh.profiles.data(), 1, fresh.segments.data(), 1, edgePick(), &after) == 1,
          "resized arc measure");
    check(close(after.center.u, before.center.u) && close(after.center.v, before.center.v),
          "radius changed centre");
    check(close(after.sweep, before.sweep) && close(after.radius, 8), "radius reshape shape");
    check(close(measured(fresh, RAD_MEASURE_MIDDLE, 0),
                before.center.u) &&
              close(measured(fresh, RAD_MEASURE_MIDDLE, 1), before.center.v + 8),
          "arc through not updated");

    Geometry sweep = arcGeometry();
    check(edit(sweep, RAD_MEASURE_SWEEP, 0, 90), "sweep reshape");
    check(close(measured(sweep, RAD_MEASURE_SWEEP), 90), "sweep value");
    check(close(measured(sweep, RAD_MEASURE_RADIUS), 5), "sweep changed radius");
}

void testLineNumeric() {
    Geometry g;
    g.add({1, 2}, 0, {line({15, 6})});
    rad_edit_result result{};
    check(edit(g, RAD_MEASURE_DIRECTION, 1, -32.5, &result), "line direction edit");
    check(result.kind == RAD_EDIT_RESHAPE, "direction should reshape");
    check(close(measured(g, RAD_MEASURE_DIRECTION, 1), -32.5), "line direction mismatch");
    check(close(measured(g, RAD_MEASURE_LENGTH), std::hypot(14, 4)), "direction changed length");
    check(close(g.profiles[0].start.u, 1) && close(g.profiles[0].start.v, 2),
          "direction moved start");

    check(edit(g, RAD_MEASURE_MIDDLE, 1, -5, &result), "line middle y edit");
    check(result.kind == RAD_EDIT_RESHAPE, "middle should reshape");
    check(close(measured(g, RAD_MEASURE_MIDDLE, 1), -5), "line middle y mismatch");
    check(close(measured(g, RAD_MEASURE_LENGTH), std::hypot(14, 4)), "middle y changed length");

    double beforeRadius = g.segments[0].end.u;
    check(edit(g, RAD_MEASURE_LENGTH, 0, 25, &result), "line length command");
    check(result.kind == RAD_EDIT_DIMENSION && result.contour == 0 && result.index == 0 &&
              result.value == 25,
          "line length dimension result");
    check(g.segments[0].end.u == beforeRadius, "dimension command mutated geometry");
    check(!edit(g, RAD_MEASURE_SWEEP, 0, 30, &result), "line sweep should be unsupported");
    check(!edit(g, RAD_MEASURE_ARC_LENGTH, 0, 5, &result), "line arc length unsupported");
}

void testCircleNumeric() {
    Geometry g;
    g.add({50, 10}, 5, {});
    rad_edit_result result{};
    check(edit(g, RAD_MEASURE_RADIUS, 0, 9, &result, {RAD_HIT_CIRCLE, 0, 0}),
          "circle radius command");
    check(result.kind == RAD_EDIT_DIMENSION && result.value == 9, "circle radius should be dimension");
    check(g.profiles[0].radius == 5, "circle dimension mutated geometry");
    check(!edit(g, RAD_MEASURE_RADIUS, 0, 0, &result, {RAD_HIT_CIRCLE, 0, 0}),
          "circle zero radius accepted");
}

void testInvalid() {
    Geometry g = arcGeometry();
    rad_edit_result result{};
    Geometry out;
    out.profiles.resize(1);
    out.segments.resize(1);
    check(rad_measure_edit_v1(nullptr, 1, g.segments.data(), 1, edgePick(),
                              RAD_MEASURE_RADIUS, 0, 8, out.profiles.data(),
                              out.segments.data(), &result) == -1,
          "null profiles accepted");
    check(rad_measure_edit_v1(g.profiles.data(), 1, g.segments.data(), 1, edgePick(),
                              RAD_MEASURE_RADIUS, 0, 8, nullptr, out.segments.data(),
                              &result) == -1,
          "null output accepted");
    check(!edit(g, RAD_MEASURE_RADIUS, 0, 8, &result, {RAD_HIT_VERTEX, 0, 0}),
          "vertex numeric edit accepted");
    check(!edit(g, 99, 0, 8, &result), "bad field accepted");
}

} // namespace

int main() try {
    testArcNumeric();
    testLineNumeric();
    testCircleNumeric();
    testInvalid();
    std::cout << "PASS numeric reshape and dimension intents\n";
    std::cout << "PASS numeric boundaries\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
