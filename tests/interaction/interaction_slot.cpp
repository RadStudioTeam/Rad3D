// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/motion.h>
#include <rad3d/selection.h>
#include <rad3d/slot.h>

#include "sketch_geometry.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace rad3d::interaction_detail;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Slot {
    rad_profile_view profile{};
    rad_segment_view segments[4]{};
    std::vector<rad_profile_view> profiles;
    std::vector<rad_segment_view> segmentList;

    void seal() {
        profiles = {profile};
        segmentList.assign(segments, segments + 4);
    }
};

Slot makeSlot(rad_uv a, rad_uv b, double width) {
    Slot slot;
    rad_slot_config config{a, b, width};
    check(rad_slot_profile_v1(&config, &slot.profile, slot.segments) == 1, "slot creation");
    slot.seal();
    return slot;
}

void testSlotGeometryAndSharedQueries() {
    const Slot slot = makeSlot({0, 0}, {40, 0}, 10);
    check(profileClosed(slot.profile, slot.segments), "slot should be a closed profile");
    check(slot.profile.segment_count == 4, "slot segment count");
    check(slot.profile.start.u == 0 && slot.profile.start.v == 5, "slot top-left start");
    check(slot.segments[1].flags == RAD_SEGMENT_ARC &&
              slot.segments[3].flags == RAD_SEGMENT_ARC,
          "slot arcs");

    rad_profile_view reused{{1, 2}, 0, 0, 0, 14, 6, 0.5};
    rad_segment_view reusedSegments[4]{};
    const rad_slot_config resetConfig{{0, 0}, {40, 0}, 10};
    check(rad_slot_profile_v1(&resetConfig, &reused, reusedSegments) == 1 &&
              reused.ellipse_x == 0 && reused.ellipse_y == 0 && reused.ellipse_angle == 0,
          "slot clears stale ellipse fields on reused profile");

    rad_hit_config config{sizeof(rad_hit_config), 1, 100, 300, 5, 0, 14, 7};
    auto view = [](rad_uv p) { return rad_uv{100 + p.u * 5, 300 - p.v * 5}; };
    rad_hit hit{};
    auto hitAt = [&](rad_uv world, uint32_t kind, uint32_t index) {
        const rad_uv point = view(world);
        rad_hit result{};
        check(rad_pick_v1(&config, slot.profiles.data(), 1, slot.segmentList.data(), 4,
                          point.u, point.v, &result) == 1,
              "slot hit");
        hit = result;
        return result.pick.kind == kind && result.pick.index == index;
    };
    check(hitAt({20, 5}, RAD_HIT_EDGE, 0), "slot top line hit");
    check(hitAt({45, 0}, RAD_HIT_EDGE, 1), "slot right arc hit");
    check(hitAt({20, -5}, RAD_HIT_EDGE, 2), "slot bottom line hit");
    check(hitAt({-5, 0}, RAD_HIT_EDGE, 3), "slot left arc hit");
    check(hitAt({40, 5}, RAD_HIT_VERTEX, 1), "slot vertex priority");
    check(hit.pick.contour == 0, "slot contour");

    for (uint32_t edge : {1u, 3u}) {
        rad_measure measure{};
        check(rad_measure_v1(slot.profiles.data(), 1, slot.segmentList.data(), 4,
                             {RAD_HIT_EDGE, 0, edge}, &measure) == 1,
              "slot arc measure");
        check(measure.kind == RAD_MEASURE_ARC, "slot arc kind");
        check(std::abs(measure.radius - 5) < 1e-9, "slot arc radius");
        double sweep = 0;
        check(rad_measure_value_v1(&measure, RAD_MEASURE_SWEEP, 0, &sweep) == 1 &&
                  std::abs(sweep - 180) < 1e-9,
              "slot arc sweep");
    }
    for (uint32_t edge : {0u, 2u}) {
        rad_measure measure{};
        check(rad_measure_v1(slot.profiles.data(), 1, slot.segmentList.data(), 4,
                             {RAD_HIT_EDGE, 0, edge}, &measure) == 1,
              "slot line measure");
        double length = 0;
        check(rad_measure_value_v1(&measure, RAD_MEASURE_LENGTH, 0, &length) == 1 &&
                  std::abs(length - 40) < 1e-9,
              "slot line length");
    }
}

void testSlotGroupMoveUsesSameMotion() {
    const Slot source = makeSlot({0, 0}, {40, 0}, 10);
    std::vector<rad_pick> selection{
        {RAD_HIT_EDGE, 0, 0}, {RAD_HIT_EDGE, 0, 1},
        {RAD_HIT_EDGE, 0, 2}, {RAD_HIT_EDGE, 0, 3}};
    rad_motion_config config{};
    config.size = sizeof(config);
    config.snap = 1;
    config.origin = {0, 5};
    config.tip = {6, 2};
    config.tolerance = 0;
    std::vector<rad_profile_view> profiles(1);
    std::vector<rad_segment_view> segments(4);
    rad_motion_frame frame{};
    check(rad_motion_update_v1(&config, source.profiles.data(), 1, source.segmentList.data(), 4,
                               selection.data(), 4, nullptr, 0, profiles.data(),
                               segments.data(), &frame) == 1,
          "slot group move");
    check(frame.snapped == 0, "slot move should not snap with tolerance 0");
    check(profileClosed(profiles[0], segments.data()), "moved slot should stay closed");
    check(profiles[0].start.u == 6 && profiles[0].start.v == 2, "slot start should move by delta");
    check(segments[0].end.u == 46 && segments[0].end.v == 2, "slot top line moved");
    check(segments[1].through.u == 51 && segments[1].through.v == -3,
          "slot right arc through moved");
    check(segments[3].end.u == 6 && segments[3].end.v == 2, "slot closing copy moved");
    check(source.profiles[0].start.u == 0 && source.profiles[0].start.v == 5,
          "slot source mutated");
}

void testInvalidConfig() {
    rad_profile_view profile{};
    rad_segment_view segments[4]{};
    rad_slot_config config{{0, 0}, {0, 0}, 10};
    check(rad_slot_profile_v1(&config, &profile, segments) == 0, "zero-length slot accepted");
    config = {{0, 0}, {40, 0}, 0};
    check(rad_slot_profile_v1(&config, &profile, segments) == 0, "zero-width slot accepted");
    config = {{0, 0}, {40, 0}, -5};
    check(rad_slot_profile_v1(&config, &profile, segments) == 0, "negative-width slot accepted");
    config = {{0, 0}, {40, 0}, std::nan("")};
    check(rad_slot_profile_v1(&config, &profile, segments) == -1, "nonfinite width accepted");
    config = {{0, 0}, {40, 0}, 10};
    check(rad_slot_profile_v1(nullptr, &profile, segments) == -1, "null config accepted");
    check(rad_slot_profile_v1(&config, nullptr, segments) == -1, "null profile accepted");
    check(rad_slot_profile_v1(&config, &profile, nullptr) == -1, "null segments accepted");
}

} // namespace

int main() try {
    testSlotGeometryAndSharedQueries();
    testSlotGroupMoveUsesSameMotion();
    testInvalidConfig();
    std::cout << "PASS slot profile through shared selection/measure/motion\n";
    std::cout << "PASS slot boundaries\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
