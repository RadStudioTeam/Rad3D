// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/selection.h>
#include "sketch_geometry.hpp"

#include <algorithm>
#include <cmath>

using namespace rad3d::interaction_detail;

namespace {

bool hasEllipse(const rad_profile_view& p) {
    return p.ellipse_x != 0 || p.ellipse_y != 0 || p.ellipse_angle != 0;
}

// Closest-point distance on an ellipse, ported from SketchEllipse.distance.
double ellipseDistance(const rad_profile_view& p, rad_uv target) {
    const double du = target.u - p.start.u, dv = target.v - p.start.v;
    const double c = std::cos(p.ellipse_angle), s = std::sin(p.ellipse_angle);
    const double lu = du * c + dv * s, lv = dv * c - du * s;
    const double x = p.ellipse_x, y = p.ellipse_y;
    const double a = std::max(x, y), b = std::min(x, y);
    const double u = std::abs(x >= y ? lu : lv), v = std::abs(x >= y ? lv : lu);
    const double aa = a * a, bb = b * b;
    if (v < 1e-12) {
        if (aa == bb || a * u >= aa - bb) return std::abs(a - u);
        const double k = a * u / (aa - bb);
        return std::hypot(a * k - u, b * std::sqrt(1 - k * k));
    }
    double low = -bb, high = std::hypot(a * u, b * v);
    for (int i = 0; i < 60; ++i) {
        const double m = (low + high) / 2;
        if (std::hypot(a * u / (aa + m), b * v / (bb + m)) > 1) low = m; else high = m;
    }
    return std::hypot(aa * u / (aa + high) - u, bb * v / (bb + high) - v);
}

bool valid(const rad_hit_config& config, const rad_profile_view* profiles, uint32_t profileCount,
           const rad_segment_view* segments, uint32_t segmentCount) {
    if (!std::isfinite(config.origin_x) || !std::isfinite(config.origin_y) ||
        !std::isfinite(config.scale) || !(config.scale > 0) ||
        !std::isfinite(config.rotation) || !std::isfinite(config.tolerance) ||
        !(config.tolerance >= 0) || !std::isfinite(config.vertex_priority) ||
        !(config.vertex_priority >= 0))
        return false;
    return validGeometry(profiles, profileCount, segments, segmentCount);
}

} // namespace

extern "C" int rad_pick_v1(const rad_hit_config* config, const rad_profile_view* profiles,
                           uint32_t profile_count, const rad_segment_view* segments,
                           uint32_t segment_count, double view_x, double view_y, rad_hit* hit) {
    try {
        if (!config || config->size != sizeof(rad_hit_config) || !hit ||
            !std::isfinite(view_x) || !std::isfinite(view_y))
            return -1;
        if (!valid(*config, profiles, profile_count, segments, segment_count)) return -1;
        const double tolerance = config->tolerance / config->scale;
        const double vertexPriority = config->vertex_priority / config->scale;
        const rad_uv target = viewToUV(*config, view_x, view_y);
        rad_hit best{};
        bool found = false;

        if (config->include_vertices) {
            for (uint32_t ci = 0; ci < profile_count; ++ci) {
                const auto& p = profiles[ci];
                const uint32_t count = vertexCount(p, segments);
                for (uint32_t vi = 0; vi < count; ++vi) {
                    const rad_uv v = vertexAt(p, segments, vi);
                    const rad_pick pick{
                        (p.radius > 0 || hasEllipse(p)) ? uint32_t(RAD_HIT_CIRCLE)
                                                        : uint32_t(RAD_HIT_VERTEX),
                        ci, vi};
                    consider(best, found, pick, std::hypot(target.u - v.u, target.v - v.v),
                             tolerance);
                }
            }
            if (found && best.distance <= vertexPriority) {
                *hit = best;
                return 1;
            }
        }

        for (uint32_t ci = 0; ci < profile_count; ++ci) {
            const auto& p = profiles[ci];
            if (hasEllipse(p)) {
                consider(best, found, rad_pick{uint32_t(RAD_HIT_CIRCLE), ci, 0},
                         ellipseDistance(p, target), tolerance);
                continue;
            }
            if (p.radius > 0) {
                const double radial = std::hypot(target.u - p.start.u, target.v - p.start.v);
                const rad_pick pick{uint32_t(RAD_HIT_CIRCLE), ci, 0};
                consider(best, found, pick, std::abs(radial - p.radius), tolerance);
                continue;
            }
            for (uint32_t edge = 0; edge < p.segment_count; ++edge) {
                const auto& segment = segments[p.first_segment + edge];
                const rad_pick pick{uint32_t(RAD_HIT_EDGE), ci, edge};
                ArcGeometry arc{};
                if (!arcGeometry(p, segments, edge, arc)) {
                    const rad_uv a = segmentFrom(p, segments, edge);
                    consider(best, found, pick, pointSegmentDistance(target, a, segment.end),
                             tolerance);
                    continue;
                }
                const rad_uv first{arc.center.u + arc.radius * std::cos(arc.startAngle),
                                   arc.center.v + arc.radius * std::sin(arc.startAngle)};
                rad_uv previous = first;
                for (uint32_t step = 1; step <= 32; ++step) {
                    const double angle = arc.startAngle + arc.sweep * step / 32.0;
                    const rad_uv next{arc.center.u + arc.radius * std::cos(angle),
                                      arc.center.v + arc.radius * std::sin(angle)};
                    consider(best, found, pick, pointSegmentDistance(target, previous, next),
                             tolerance);
                    previous = next;
                }
            }
        }
        if (!found) return 0;
        *hit = best;
        return 1;
    } catch (...) {
        return -1;
    }
}

extern "C" int rad_selection_toggle_v1(rad_pick* items, uint32_t* count, uint32_t capacity,
                                       const rad_hit* hit) {
    try {
        if (!count) return 0;
        if (!hit) {
            *count = 0;
            return 1;
        }
        if (!items || *count > capacity || capacity == 0) return 0;
        // Locate the entry before touching the caller's ordered list; only a
        // successful match removes one item, otherwise the append is guarded by
        // the capacity check. No allocation or throwing operation occurs.
        uint32_t found = *count;
        for (uint32_t i = 0; i < *count; ++i) {
            if (samePick(items[i], hit->pick)) {
                found = i;
                break;
            }
        }
        if (found < *count) {
            for (uint32_t j = found + 1; j < *count; ++j) items[j - 1] = items[j];
            *count = *count - 1;
            return 1;
        }
        if (*count == capacity) return 0;
        items[*count] = hit->pick;
        *count = *count + 1;
        return 1;
    } catch (...) {
        return 0;
    }
}

namespace {

bool validField(uint32_t field) { return field <= uint32_t(RAD_MEASURE_CENTER); }

double sweepRadians(const rad_measure& measure) { return measure.sweep; }

rad_uv measurePolar(const rad_measure& measure, double fraction) {
    const double t = std::atan2(measure.a.v - measure.center.v,
                                measure.a.u - measure.center.u) +
                     sweepRadians(measure) * fraction;
    return {measure.center.u + measure.radius * std::cos(t),
            measure.center.v + measure.radius * std::sin(t)};
}

} // namespace

extern "C" int rad_measure_v1(const rad_profile_view* profiles, uint32_t profile_count,
                              const rad_segment_view* segments, uint32_t segment_count,
                              rad_pick pick, rad_measure* measure) {
    try {
        if (!measure || !profiles || pick.contour >= profile_count) return -1;
        const auto& profile = profiles[pick.contour];
        if (!std::isfinite(profile.start.u) || !std::isfinite(profile.start.v) ||
            !std::isfinite(profile.radius) || profile.radius < 0 ||
            profile.first_segment > segment_count ||
            profile.segment_count > segment_count - profile.first_segment ||
            (profile.segment_count > 0 && !segments))
            return -1;
        if (pick.kind == RAD_HIT_CIRCLE) {
            if (!(profile.radius > 0)) return 0;
            rad_measure result{};
            result.kind = RAD_MEASURE_CIRCLE;
            result.a = result.b = result.center = profile.start;
            result.radius = profile.radius;
            result.sweep = 2 * kPi;
            result.angle = 0;
            *measure = result;
            return 1;
        }
        if (pick.kind != RAD_HIT_EDGE || pick.index >= profile.segment_count) return 0;
        const auto& segment = segments[profile.first_segment + pick.index];
        if ((segment.flags & ~uint32_t(RAD_SEGMENT_ARC | RAD_SEGMENT_RESTART)) != 0 ||
            !finite(segment.end) ||
            ((segment.flags & RAD_SEGMENT_ARC) && !finite(segment.through)) ||
            ((segment.flags & RAD_SEGMENT_RESTART) && !finite(segment.restart)))
            return -1;
        ArcGeometry arc{};
        rad_measure result{};
        if (arcGeometry(profile, segments, pick.index, arc)) {
            result.kind = RAD_MEASURE_ARC;
            result.a = segmentFrom(profile, segments, pick.index);
            result.b = segment.end;
            result.center = arc.center;
            result.radius = arc.radius;
            result.sweep = arc.sweep;
            result.angle = std::atan2(result.b.v - result.a.v, result.b.u - result.a.u);
            *measure = result;
            return 1;
        }
        // Edges with an arc/restart flag but degenerate geometry have no measure,
        // matching EdgeMeasurements: only a plain straight edge can fall through.
        if (segment.flags & (RAD_SEGMENT_ARC | RAD_SEGMENT_RESTART)) return 0;
        result.kind = RAD_MEASURE_LINE;
        result.a = segmentFrom(profile, segments, pick.index);
        result.b = segment.end;
        result.center = result.a;
        result.angle = std::atan2(result.b.v - result.a.v, result.b.u - result.a.u);
        *measure = result;
        return 1;
    } catch (...) {
        return -1;
    }
}

extern "C" int rad_measure_point_v1(const rad_measure* measure, uint32_t field, rad_uv* out) {
    try {
        if (!measure || !out || !validField(field)) return -1;
        switch (field) {
        case RAD_MEASURE_START: *out = measure->a; return 1;
        case RAD_MEASURE_END: *out = measure->b; return 1;
        case RAD_MEASURE_CENTER: *out = measure->center; return 1;
        case RAD_MEASURE_MIDDLE:
            *out = measure->kind == RAD_MEASURE_ARC
                       ? measurePolar(*measure, 0.5)
                       : rad_uv{(measure->a.u + measure->b.u) / 2,
                                (measure->a.v + measure->b.v) / 2};
            return 1;
        default: return -1;
        }
    } catch (...) {
        return -1;
    }
}

extern "C" int rad_measure_value_v1(const rad_measure* measure, uint32_t field, uint32_t y,
                                    double* out) {
    try {
        if (!measure || !out || !validField(field)) return -1;
        switch (field) {
        case RAD_MEASURE_LENGTH:
            *out = std::hypot(measure->b.u - measure->a.u, measure->b.v - measure->a.v);
            return 1;
        case RAD_MEASURE_RADIUS: *out = measure->radius; return 1;
        case RAD_MEASURE_SWEEP: *out = std::abs(measure->sweep) * 180 / kPi; return 1;
        case RAD_MEASURE_ARC_LENGTH:
            *out = measure->radius * std::abs(measure->sweep);
            return 1;
        case RAD_MEASURE_DIRECTION: *out = measure->angle * 180 / kPi; return 1;
        default: {
            rad_uv point{};
            if (rad_measure_point_v1(measure, field, &point) != 1) return -1;
            *out = y ? point.v : point.u;
            return 1;
        }
        }
    } catch (...) {
        return -1;
    }
}
