// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/motion.h>
#include <rad3d/selection.h>

#include "sketch_geometry.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace rad3d::interaction_detail;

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
rad_uv at(const Geometry& g, uint32_t contour, uint32_t vertex) {
    return vertexAt(g.profiles[contour], g.segments.data(), vertex);
}
rad_uv from(const Geometry& g, uint32_t contour, uint32_t edge) {
    return segmentFrom(g.profiles[contour], g.segments.data(), edge);
}
rad_uv to(const Geometry& g, uint32_t contour, uint32_t edge) {
    return g.segments[g.profiles[contour].first_segment + edge].end;
}

struct Result {
    Geometry geometry;
    rad_motion_frame frame{};
};

Result update(const Geometry& source, const rad_motion_config& config,
              std::vector<rad_pick> selection = {},
              std::vector<rad_motion_constraint> constraints = {}, double grid = 0) {
    Result result;
    result.geometry.profiles.resize(source.profiles.size());
    result.geometry.segments.resize(source.segments.size());
    const int status = rad_motion_update_v2(
        &config, grid, source.profiles.data(), static_cast<uint32_t>(source.profiles.size()),
        source.segments.data(), static_cast<uint32_t>(source.segments.size()),
        selection.data(), static_cast<uint32_t>(selection.size()), constraints.data(),
        static_cast<uint32_t>(constraints.size()), result.geometry.profiles.data(),
        result.geometry.segments.data(), &result.frame);
    check(status == 1, "motion update failed");
    return result;
}

Geometry endpointSketch() {
    Geometry g;
    g.add({0, 0}, 0, {line({20, 0}), arc({40, 0}, {30, 20})});
    g.add({25, 12}, 0, {line({28, 15})});
    g.add({20, 0}, 0, {line({20, -15})});
    return g;
}

void testEndpointSnap() {
    const Geometry source = endpointSketch();
    const std::vector<rad_motion_constraint> constraints{
        {RAD_MOTION_COINCIDENT, 0, 1, 2, 0, 0, 0}};
    const rad_pick linePick{RAD_HIT_EDGE, 0, 0};
    const rad_pick arcPick{RAD_HIT_EDGE, 0, 1};
    const rad_uv joint{20, 0}, near{25.6, 11.8}, target{25, 12};
    const double originalSweep = [&] {
        rad_measure measure{};
        check(rad_measure_v1(source.profiles.data(), 3, source.segments.data(), 4, arcPick,
                             &measure) == 1,
              "original arc measure");
        return measure.sweep;
    }();

    for (const auto& pick : {linePick, arcPick}) {
        rad_motion_config cfg{};
        cfg.size = sizeof(cfg);
        cfg.has_handle = 1;
        cfg.handle = pick;
        cfg.handle_end = pick.kind == linePick.kind && pick.contour == linePick.contour &&
                         pick.index == linePick.index;
        cfg.snap = 1;
        cfg.origin = joint;
        cfg.tip = near;
        cfg.tolerance = 1;
        const auto moved = update(source, cfg, {}, constraints);
        check(moved.frame.snapped == 1, "endpoint did not snap");
        check(moved.frame.target.u == target.u && moved.frame.target.v == target.v,
              "endpoint snap target");
        check(at(moved.geometry, 0, 0).u == 0 && at(moved.geometry, 0, 0).v == 0,
              "fixed endpoint moved");
        check(to(moved.geometry, 0, 0).u == target.u && to(moved.geometry, 0, 0).v == target.v,
              "line endpoint not propagated");
        check(from(moved.geometry, 0, 1).u == target.u && from(moved.geometry, 0, 1).v == target.v,
              "arc start not propagated");
        check(at(moved.geometry, 2, 0).u == target.u && at(moved.geometry, 2, 0).v == target.v,
              "coincident vertex not propagated");
        rad_measure measured{};
        check(rad_measure_v1(moved.geometry.profiles.data(), 3,
                             moved.geometry.segments.data(), 4, arcPick, &measured) == 1,
              "moved arc measure");
        check(measured.sweep == originalSweep, "arc sweep changed");
    }

    // Previous snap hysteresis: leave after tolerance, hold inside leave band.
    rad_motion_config cfg{};
    cfg.size = sizeof(cfg);
    cfg.has_handle = 1;
    cfg.handle = linePick;
    cfg.handle_end = 1;
    cfg.snap = 1;
    cfg.origin = joint;
    cfg.tip = near;
    cfg.tolerance = 1;
    const auto first = update(source, cfg, {}, constraints);
    cfg.has_previous_snap = 1;
    cfg.previous_source = first.frame.source;
    cfg.previous_target = first.frame.target;
    cfg.tip = {26.2, 12};
    check(update(source, cfg, {}, constraints).frame.snapped == 1, "held snap was released");
    cfg.tip = {27, 12};
    check(update(source, cfg, {}, constraints).frame.snapped == 0, "snap did not leave");

    // Group translation with the straight edge and arc selected.
    std::vector<rad_pick> selection{linePick, arcPick};
    cfg.has_previous_snap = 0;
    cfg.has_handle = 0;
    cfg.tip = near;
    const auto group = update(source, cfg, selection, constraints);
    check(group.frame.snapped == 1 && group.frame.target.u == 25 && group.frame.target.v == 12,
          "group snap target");
    check(at(group.geometry, 0, 0).u == 5 && at(group.geometry, 0, 0).v == 12,
          "group start");
    check(to(group.geometry, 0, 0).u == 25 && to(group.geometry, 0, 0).v == 12,
          "group joint");
    check(to(group.geometry, 0, 1).u == 45 && to(group.geometry, 0, 1).v == 12,
          "group end");
    check(group.geometry.segments[1].through.u == 35 &&
              group.geometry.segments[1].through.v == 32,
          "group arc through");
    check(at(group.geometry, 2, 0).u == 25 && at(group.geometry, 2, 0).v == 12,
          "group coincident");

    // Disabled snap keeps the raw tip delta.
    cfg.snap = 0;
    cfg.has_handle = 1;
    cfg.handle = linePick;
    cfg.handle_end = 1;
    const auto free = update(source, cfg, {}, constraints);
    check(free.frame.snapped == 0, "snap disabled still snapped");
    check(std::hypot(to(free.geometry, 0, 0).u - 25.6, to(free.geometry, 0, 0).v - 11.8) < 1e-9,
          "free endpoint");
}

void testClosedCornerConstraints() {
    Geometry g;
    g.add({0, 0}, 0, {line({20, 0}), line({20, 20}), line({0, 0})});
    const std::vector<rad_motion_constraint> constraints{
        {RAD_MOTION_HORIZONTAL, 0, 0, 0, 0, 0, 0},
        {RAD_MOTION_VERTICAL, 0, 1, 0, 0, 1, 0}};
    const rad_pick linePick{RAD_HIT_EDGE, 0, 0};
    const rad_uv joint{20, 0}, near{25.6, 11.8};

    rad_motion_config cfg{};
    cfg.size = sizeof(cfg);
    cfg.has_handle = 1;
    cfg.handle = linePick;
    cfg.handle_end = 1;
    cfg.snap = 1;
    cfg.origin = joint;
    cfg.tip = near;
    cfg.tolerance = 1;
    const auto aligned = update(g, cfg, {}, constraints);
    check(to(aligned.geometry, 0, 0).v == 0, "horizontal constraint lost");
    check(to(aligned.geometry, 0, 1).u == to(aligned.geometry, 0, 0).u,
          "vertical propagation lost");
    check(profileClosed(aligned.geometry.profiles[0], aligned.geometry.segments.data()),
          "closed corner opened");

    // Dragging the seam start (handle.from) must keep the closing copy in sync.
    cfg.handle_end = 0;
    cfg.origin = {0, 0};
    const auto seam = update(g, cfg, {}, constraints);
    check(profileClosed(seam.geometry.profiles[0], seam.geometry.segments.data()),
          "seam not closed");
    check(seam.geometry.profiles[0].start.u == 25.6,
          "seam start not moved");
    check(to(seam.geometry, 0, 2).u == 25.6 && to(seam.geometry, 0, 2).v == 0,
          "seam closing copy not moved");
}

void testCenterSnap() {
    Geometry g;
    g.add({10, 10}, 3, {});
    g.add({25, 15}, 7, {});
    g.add({40, 5}, 0, {line({60, 5})});
    rad_motion_config cfg{};
    cfg.size = sizeof(cfg);
    cfg.snap = 1;
    cfg.tolerance = 1;
    cfg.origin = {11, 10}; // preserve the pen offset from the center
    for (const auto target : {rad_uv{25, 15}, rad_uv{40, 5}, rad_uv{0, 0}}) {
        cfg.tip = {target.u + 1.5, target.v};
        const auto r = update(g, cfg, {{RAD_HIT_CIRCLE, 0, 0}});
        const auto& circle = r.geometry.profiles[0];
        check(r.frame.snapped && circle.start.u == target.u && circle.start.v == target.v &&
              circle.radius == 3 && r.geometry.profiles[1].start.u == 25, "circle snap");
    }
    cfg.tip = {16.2, 20.1};
    const auto grid = update(g, cfg, {{RAD_HIT_CIRCLE, 0, 0}}, {}, 5);
    check(grid.frame.snapped && grid.geometry.profiles[0].start.u == 15 &&
          grid.geometry.profiles[0].start.v == 20, "circle grid snap");
    cfg.tip = {18, 22};
    check(!update(g, cfg, {{RAD_HIT_CIRCLE, 0, 0}}, {}, 5).frame.snapped, "grid forced");
    cfg.tip = {3, 0};
    check(!update(g, cfg, {{RAD_HIT_CIRCLE, 0, 0}}).frame.snapped, "circle free motion");
    cfg.tip = {1.5, 0};
    cfg.snap = 0;
    check(!update(g, cfg, {{RAD_HIT_CIRCLE, 0, 0}}).frame.snapped, "circle snap disabled");
}

void testGroupWithCircle() {
    Geometry g;
    // Closed square, an arc edge, and a circle; mirror verifySketchDrags.
    g.add({0, 0}, 0, {line({20, 0}), line({20, 20}), line({0, 20}), line({0, 0})});
    g.add({40, 0}, 0, {arc({60, 0}, {50, 10})});
    g.add({85, 20}, 7, {});
    const std::vector<rad_pick> selection{
        {RAD_HIT_EDGE, 0, 0}, {RAD_HIT_EDGE, 0, 1}, {RAD_HIT_EDGE, 0, 2},
        {RAD_HIT_EDGE, 0, 3}, {RAD_HIT_EDGE, 1, 0}, {RAD_HIT_CIRCLE, 2, 0}};
    rad_motion_config cfg{};
    cfg.size = sizeof(cfg);
    cfg.snap = 1;
    cfg.origin = {0, 0};
    cfg.tip = {-8, 11};
    cfg.tolerance = 0;
    const auto moved = update(g, cfg, selection);
    for (uint32_t i = 0; i < 4; ++i)
        check(at(moved.geometry, 0, i).u == at(g, 0, i).u - 8 &&
                  at(moved.geometry, 0, i).v == at(g, 0, i).v + 11,
              "square group moved wrong");
    check(moved.geometry.profiles[2].radius == 7 &&
              moved.geometry.profiles[2].start.u == 77 &&
              moved.geometry.profiles[2].start.v == 31,
          "circle group moved wrong");
    check(moved.geometry.segments[4].through.u == 42 && moved.geometry.segments[4].through.v == 21,
          "arc group through wrong");
}

void testInvalid() {
    const Geometry g = endpointSketch();
    rad_motion_config cfg{};
    cfg.size = 0;
    rad_motion_frame frame{};
    Geometry out;
    out.profiles.resize(g.profiles.size());
    out.segments.resize(g.segments.size());
    check(rad_motion_update_v1(&cfg, g.profiles.data(), 3, g.segments.data(), 4, nullptr, 0,
                               nullptr, 0, out.profiles.data(), out.segments.data(),
                               &frame) == -1,
          "bad ABI size accepted");
    cfg.size = sizeof(cfg);
    cfg.has_handle = 1;
    cfg.handle = {RAD_HIT_EDGE, 9, 0};
    check(rad_motion_update_v1(&cfg, g.profiles.data(), 3, g.segments.data(), 4, nullptr, 0,
                               nullptr, 0, out.profiles.data(), out.segments.data(),
                               &frame) == -1,
          "bad handle accepted");
    cfg.has_handle = 0;
    const rad_pick badSelection{RAD_HIT_EDGE, 0, 99};
    check(rad_motion_update_v1(&cfg, g.profiles.data(), 3, g.segments.data(), 4, &badSelection,
                               1, nullptr, 0, out.profiles.data(), out.segments.data(),
                               &frame) == -1,
          "bad selection accepted");
}

void testStandalonePoint() {
    Geometry g;
    g.add({20, 10}, 0, {line({30, 10})});
    g.add({7, -3}, 0, {});
    const rad_pick pointPick{RAD_HIT_VERTEX, 1, 0};

    rad_motion_config freeCfg{};
    freeCfg.size = sizeof(freeCfg);
    freeCfg.origin = {7, -3};
    freeCfg.tip = {19, 14};
    freeCfg.tolerance = 2.0;
    const auto moved = update(g, freeCfg, {pointPick});
    check(moved.geometry.profiles[1].start.u == 19 && moved.geometry.profiles[1].start.v == 14,
          "standalone point start follows vertex drag");
    check(moved.geometry.profiles[0].start.u == 20 && moved.geometry.profiles[0].start.v == 10,
          "standalone point drag leaves other profiles unchanged");
    check(g.profiles[1].start.u == 7 && g.profiles[1].start.v == -3,
          "standalone point source geometry not mutated");

    rad_motion_config snapCfg = freeCfg;
    snapCfg.snap = 1;
    snapCfg.origin = {7, -3};
    snapCfg.tip = {20.8, 10.4};
    const auto snapped = update(g, snapCfg, {pointPick});
    check(snapped.frame.snapped == 1 && snapped.frame.target.u == 20 && snapped.frame.target.v == 10,
          "standalone point snaps to stationary line vertex");
    check(snapped.geometry.profiles[1].start.u == 20 && snapped.geometry.profiles[1].start.v == 10,
          "snapped standalone point start equals snap target");

    // Snap hysteresis keeps writing back the snapped standalone start position.
    rad_motion_config hysteresisCfg = snapCfg;
    hysteresisCfg.has_previous_snap = 1;
    hysteresisCfg.previous_source = snapped.frame.source;
    hysteresisCfg.previous_target = snapped.frame.target;
    hysteresisCfg.tip = {21.4, 10.9};
    const auto held = update(g, hysteresisCfg, {pointPick});
    check(held.frame.snapped == 1 && held.geometry.profiles[1].start.u == 20 &&
              held.geometry.profiles[1].start.v == 10,
          "standalone point hysteresis keeps snapped start");

    rad_motion_frame frame{};
    rad_profile_view outProfile{};
    rad_segment_view outSegment{};

    // Empty selection seeds nothing: motion reports 0 (no preview), not garbage.
    check(rad_motion_update_v2(&freeCfg, 0, g.profiles.data(), 2, g.segments.data(), 1,
                               nullptr, 0, nullptr, 0, &outProfile, &outSegment, &frame) == 0,
          "unselected standalone point produces no motion preview");

    // Out-of-range vertex index on a 0-segment contour is rejected by validation.
    const rad_pick badVertex{RAD_HIT_VERTEX, 1, 1};
    check(rad_motion_update_v2(&freeCfg, 0, g.profiles.data(), 2, g.segments.data(), 1,
                               &badVertex, 1, nullptr, 0, &outProfile, &outSegment, &frame) == -1,
          "standalone point vertex index 1 rejected");
}

} // namespace

int main() try {
    Geometry g;
    g.add({0,0},0,{line({6,6})});
    g.add({0,0},0,{line({0,4}),line({4,4}),line({4,0}),line({0,0})});
    g.add({0,0},0,{line({4,0}),line({4,4}),line({0,4}),line({0,0})});
    g.add({-4,0},0,{arc({4,0},{0,4})});
    g.add({3,4},2,{});
    g.add({0,0},0,{line({4,0}),line({4,4})});
    rad_tool_frame f{};
    auto frame=[&](int i,int edge=0) {
        return rad_tool_frame_v1(&g.profiles[i],g.segments.data(),g.segments.size(),edge,&f);
    };
    check(frame(0) && f.straight && f.anchor.u==3 && std::abs(f.angle_degrees-45)<1e-8,"axis frame");
    check(frame(1) && f.normal.u < -0.99 && frame(2) && f.normal.v < -0.99,"closed normals");
    check(frame(3) && !f.straight && f.normal.v>0.99 && f.anchor.v>3.99,"arc frame");
    check(frame(4) && !f.straight && f.anchor.u==5 && f.normal.u==1,"circle frame");
    check(frame(5) && f.normal.v < -0.99 && !frame(5,2),"open normal and invalid edge");
    testEndpointSnap();
    testClosedCornerConstraints();
    testCenterSnap();
    testGroupWithCircle();
    testInvalid();
    testStandalonePoint();
    std::cout << "PASS endpoint propagation, group move, H/V and snap\n";
    std::cout << "PASS motion boundaries\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
