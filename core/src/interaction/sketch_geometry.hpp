// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once

#include <rad3d/selection.h>

#include <algorithm>
#include <cmath>

// Internal, allocation-free geometry helpers shared by the interaction
// modules. This is not a public ABI: callers outside core/interaction use the
// rad_* C functions in selection.h and the drag/motion/edit headers.
namespace rad3d::interaction_detail {

inline constexpr double kPi = 3.141592653589793238462643383279502884;
inline constexpr double kClosedTolerance = 1e-7;

inline bool finite(rad_uv p) { return std::isfinite(p.u) && std::isfinite(p.v); }

inline bool samePick(const rad_pick& a, const rad_pick& b) {
    return a.kind == b.kind && a.contour == b.contour && a.index == b.index;
}

inline double pointSegmentDistance(rad_uv p, rad_uv a, rad_uv b) {
    const double dx = b.u - a.u, dy = b.v - a.v;
    const double length2 = dx * dx + dy * dy;
    const double t = length2 > 0 ? std::clamp(
        ((p.u - a.u) * dx + (p.v - a.v) * dy) / length2, 0.0, 1.0) : 0;
    const rad_uv near{a.u + dx * t, a.v + dy * t};
    return std::hypot(p.u - near.u, p.v - near.v);
}

inline rad_uv segmentFrom(const rad_profile_view& profile, const rad_segment_view* segments,
                          uint32_t edge) {
    if (edge == 0) return profile.start;
    const auto& previous = segments[profile.first_segment + edge - 1];
    const auto& current = segments[profile.first_segment + edge];
    return (current.flags & RAD_SEGMENT_RESTART) ? current.restart : previous.end;
}

inline bool profileClosed(const rad_profile_view& profile, const rad_segment_view* segments) {
    if (profile.radius > 0) return true;
    if (profile.segment_count < 2) return false;
    for (uint32_t i = 0; i < profile.segment_count; ++i)
        if (segments[profile.first_segment + i].flags & RAD_SEGMENT_RESTART) return false;
    const auto& last = segments[profile.first_segment + profile.segment_count - 1].end;
    return std::hypot(profile.start.u - last.u, profile.start.v - last.v) <= kClosedTolerance;
}

inline uint32_t vertexCount(const rad_profile_view& profile, const rad_segment_view* segments) {
    if (profile.radius > 0) return 1;
    return profileClosed(profile, segments) ? profile.segment_count : profile.segment_count + 1;
}

inline rad_uv vertexAt(const rad_profile_view& profile, const rad_segment_view* segments,
                       uint32_t vertex) {
    if (profile.radius > 0 || vertex == 0) return profile.start;
    return segments[profile.first_segment + vertex - 1].end;
}

inline double positiveAngle(double value) {
    double wrapped = std::fmod(value, 2 * kPi);
    return wrapped < 0 ? wrapped + 2 * kPi : wrapped;
}

struct ArcGeometry {
    rad_uv center{};
    double radius = 0;
    double startAngle = 0;
    double sweep = 0;
};

// Same circumcenter / directed-sweep convention as SketchProfile.arcGeometry.
inline bool arcGeometryFromPoints(rad_uv a, rad_uv m, rad_uv b, ArcGeometry& result) {
    const double x = m.u - a.u, y = m.v - a.v;
    const double u = b.u - a.u, v = b.v - a.v;
    const double det = 2 * (x * v - y * u);
    const double mm = x * x + y * y, bb = u * u + v * v;
    if (!(std::abs(det) > 1e-14 * std::max(mm, bb))) return false;
    const double cx = a.u + (mm * v - bb * y) / det;
    const double cy = a.v + (bb * x - mm * u) / det;
    const double radius = std::hypot(a.u - cx, a.v - cy);
    if (!(radius > 1e-9)) return false;
    const double a0 = std::atan2(a.v - cy, a.u - cx);
    const double a1 = std::atan2(b.v - cy, b.u - cx);
    const double am = std::atan2(m.v - cy, m.u - cx);
    const double ccw = positiveAngle(a1 - a0);
    const double sweep = positiveAngle(am - a0) <= ccw + 1e-9 ? ccw : ccw - 2 * kPi;
    result = {{cx, cy}, radius, a0, sweep};
    return true;
}

inline bool arcGeometry(const rad_profile_view& profile, const rad_segment_view* segments,
                        uint32_t edge, ArcGeometry& result) {
    const auto& segment = segments[profile.first_segment + edge];
    if (!(segment.flags & RAD_SEGMENT_ARC)) return false;
    return arcGeometryFromPoints(segmentFrom(profile, segments, edge), segment.through,
                                 segment.end, result);
}

// Single numeric target for arc radius / center-angle sweep / arc length edits.
// Radius keeps center and signed sweep (endpoints radial); sweep and arc length
// keep center, radius and start point, preserving CW/CCW sign. Sweep angle must
// stay strictly inside (0, 2*pi). Shared by C measure-edit and C++ solver edits.
inline bool arcNumericTarget(const ArcGeometry& arc, uint32_t field, double value,
                             rad_uv& first, rad_uv& last, rad_uv& through) {
    if (!std::isfinite(value) || !(arc.radius > 0) || std::abs(arc.sweep) < 1e-12) return false;
    if (!(std::abs(value) <= 100000)) return false;
    if (field != RAD_MEASURE_RADIUS && !(value > 0)) return false;
    const double radius = field == RAD_MEASURE_RADIUS ? value : arc.radius;
    const double magnitude =
        field == RAD_MEASURE_SWEEP ? value * (kPi / 180.0)
        : field == RAD_MEASURE_ARC_LENGTH ? value / radius
        : std::abs(arc.sweep);
    if (!(radius > 1e-7) || !(magnitude > 0) || !(magnitude < 2 * kPi - 1e-12)) return false;
    const double turn = arc.sweep < 0 ? -magnitude : magnitude;
    first = {arc.center.u + radius * std::cos(arc.startAngle),
             arc.center.v + radius * std::sin(arc.startAngle)};
    last = {arc.center.u + radius * std::cos(arc.startAngle + turn),
            arc.center.v + radius * std::sin(arc.startAngle + turn)};
    through = {arc.center.u + radius * std::cos(arc.startAngle + turn * 0.5),
               arc.center.v + radius * std::sin(arc.startAngle + turn * 0.5)};
    return std::isfinite(first.u) && std::isfinite(first.v) &&
           std::isfinite(last.u) && std::isfinite(last.v);
}

// Affine chord map carrying an arc midpoint from (oldA, oldB) to (newA, newB)
// after a solver moved endpoints; preserves arc bulge ratio and side.
inline rad_uv mapArcThrough(rad_uv oldA, rad_uv oldM, rad_uv oldB, rad_uv newA, rad_uv newB) {
    const double dx = oldB.u - oldA.u, dy = oldB.v - oldA.v;
    const double oldLen = std::hypot(dx, dy);
    const double nx = newB.u - newA.u, ny = newB.v - newA.v;
    const double newLen = std::hypot(nx, ny);
    if (oldLen < 1e-9 || newLen < 1e-9) return oldM;
    const double tx = dx / oldLen, ty = dy / oldLen;
    const double mx = oldM.u - oldA.u, my = oldM.v - oldA.v;
    const double along = (mx * tx + my * ty) / oldLen;
    const double perp = (-mx * ty + my * tx) / oldLen;
    const double ux = nx / newLen, uy = ny / newLen;
    return {newA.u + (along * ux - perp * uy) * newLen,
            newA.v + (along * uy + perp * ux) * newLen};
}

inline void consider(rad_hit& best, bool& found, const rad_pick& pick, double distance,
                     double tolerance) {
    if (distance > tolerance) return;
    // Treat sub-picometre differences as a tie so the earlier candidate wins,
    // matching the baseline at shared arc/line endpoints.
    if (!found || distance < best.distance - 1e-12) {
        best.pick = pick;
        best.distance = distance;
        found = true;
    }
}

inline rad_uv viewToUV(const rad_hit_config& config, double x, double y) {
    const double vx = (x - config.origin_x) / config.scale;
    const double vy = (y - config.origin_y) / config.scale;
    const double c = std::cos(config.rotation), s = std::sin(config.rotation);
    return {c * vx + s * vy, s * vx - c * vy};
}

// Geometry validity shared by hit testing and edit entry points.
inline bool validGeometry(const rad_profile_view* profiles, uint32_t profileCount,
                          const rad_segment_view* segments, uint32_t segmentCount) {
    if (profileCount > 0 && !profiles) return false;
    if (segmentCount > 0 && !segments) return false;
    for (uint32_t i = 0; i < profileCount; ++i) {
        const auto& p = profiles[i];
        if (!finite(p.start) || !std::isfinite(p.radius) || p.radius < 0 ||
            p.first_segment > segmentCount ||
            p.segment_count > segmentCount - p.first_segment)
            return false;
        if (p.ellipse_x != 0 || p.ellipse_y != 0 || p.ellipse_angle != 0) {
            if (!std::isfinite(p.ellipse_x) || !std::isfinite(p.ellipse_y) ||
                !std::isfinite(p.ellipse_angle) || !(p.ellipse_x > 0) || !(p.ellipse_y > 0) ||
                p.radius != 0 || p.segment_count != 0)
                return false;
        }
        for (uint32_t j = 0; j < p.segment_count; ++j) {
            const auto& s = segments[p.first_segment + j];
            if ((s.flags & ~uint32_t(RAD_SEGMENT_ARC | RAD_SEGMENT_RESTART)) != 0 ||
                !finite(s.end))
                return false;
            if ((s.flags & RAD_SEGMENT_ARC) && !finite(s.through)) return false;
            if ((s.flags & RAD_SEGMENT_RESTART) && !finite(s.restart)) return false;
        }
    }
    return true;
}

} // namespace rad3d::interaction_detail
