#include <rad3d/selection.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kClosedTolerance = 1e-7;

bool finite(rad_uv p) { return std::isfinite(p.u) && std::isfinite(p.v); }

struct ArcGeometry {
    rad_uv center{};
    double radius = 0;
    double startAngle = 0;
    double sweep = 0;
};

bool samePick(const rad_pick& a, const rad_pick& b) {
    return a.kind == b.kind && a.contour == b.contour && a.index == b.index;
}

double pointSegmentDistance(rad_uv p, rad_uv a, rad_uv b) {
    const double dx = b.u - a.u, dy = b.v - a.v;
    const double length2 = dx * dx + dy * dy;
    const double t = length2 > 0 ? std::clamp(
        ((p.u - a.u) * dx + (p.v - a.v) * dy) / length2, 0.0, 1.0) : 0;
    const rad_uv near{a.u + dx * t, a.v + dy * t};
    return std::hypot(p.u - near.u, p.v - near.v);
}

rad_uv segmentFrom(const rad_profile_view& profile, const rad_segment_view* segments,
                   uint32_t edge) {
    if (edge == 0) return profile.start;
    const auto& previous = segments[profile.first_segment + edge - 1];
    const auto& current = segments[profile.first_segment + edge];
    return (current.flags & RAD_SEGMENT_RESTART) ? current.restart : previous.end;
}

bool profileClosed(const rad_profile_view& profile, const rad_segment_view* segments) {
    if (profile.radius > 0) return true;
    if (profile.segment_count < 2) return false;
    for (uint32_t i = 0; i < profile.segment_count; ++i)
        if (segments[profile.first_segment + i].flags & RAD_SEGMENT_RESTART) return false;
    const auto& last = segments[profile.first_segment + profile.segment_count - 1].end;
    return std::hypot(profile.start.u - last.u, profile.start.v - last.v) <= kClosedTolerance;
}

uint32_t vertexCount(const rad_profile_view& profile, const rad_segment_view* segments) {
    if (profile.radius > 0) return 1;
    return profileClosed(profile, segments) ? profile.segment_count : profile.segment_count + 1;
}

rad_uv vertexAt(const rad_profile_view& profile, const rad_segment_view* segments,
                uint32_t vertex) {
    if (profile.radius > 0 || vertex == 0) return profile.start;
    return segments[profile.first_segment + vertex - 1].end;
}

double positiveAngle(double value) {
    double wrapped = std::fmod(value, 2 * kPi);
    return wrapped < 0 ? wrapped + 2 * kPi : wrapped;
}

// Same circumcenter / directed-sweep convention as SketchProfile.arcGeometry.
bool arcGeometry(const rad_profile_view& profile, const rad_segment_view* segments,
                 uint32_t edge, ArcGeometry& result) {
    const auto& segment = segments[profile.first_segment + edge];
    if (!(segment.flags & RAD_SEGMENT_ARC)) return false;
    const rad_uv a = segmentFrom(profile, segments, edge);
    const rad_uv b = segment.end;
    const rad_uv m = segment.through;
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

void consider(rad_hit& best, bool& found, const rad_pick& pick, double distance,
              double tolerance) {
    if (distance > tolerance) return;
    // Treat sub-picometre differences as a tie so the earlier candidate wins,
    // matching the legacy baseline at shared arc/line endpoints.
    if (!found || distance < best.distance - 1e-12) {
        best.pick = pick;
        best.distance = distance;
        found = true;
    }
}

rad_uv viewToUV(const rad_hit_config& config, double x, double y) {
    const double vx = (x - config.origin_x) / config.scale;
    const double vy = (y - config.origin_y) / config.scale;
    const double c = std::cos(config.rotation), s = std::sin(config.rotation);
    return {c * vx + s * vy, s * vx - c * vy};
}

bool valid(const rad_hit_config& config, const rad_profile_view* profiles, uint32_t profileCount,
           const rad_segment_view* segments, uint32_t segmentCount) {
    if (profileCount > 0 && !profiles) return false;
    if (segmentCount > 0 && !segments) return false;
    if (!std::isfinite(config.origin_x) || !std::isfinite(config.origin_y) ||
        !std::isfinite(config.scale) || !(config.scale > 0) ||
        !std::isfinite(config.rotation) || !std::isfinite(config.tolerance) ||
        !(config.tolerance >= 0) || !std::isfinite(config.vertex_priority) ||
        !(config.vertex_priority >= 0))
        return false;
    for (uint32_t i = 0; i < profileCount; ++i) {
        const auto& p = profiles[i];
        if (!finite(p.start) || !std::isfinite(p.radius) || p.radius < 0 ||
            p.first_segment > segmentCount ||
            p.segment_count > segmentCount - p.first_segment)
            return false;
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

} // namespace

extern "C" int rad_pick_v1(const rad_hit_config* config, const rad_profile_view* profiles,
                           uint32_t profile_count, const rad_segment_view* segments,
                           uint32_t segment_count, double view_x, double view_y, rad_hit* hit) {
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
                const rad_pick pick{p.radius > 0 ? uint32_t(RAD_HIT_CIRCLE)
                                                 : uint32_t(RAD_HIT_VERTEX), ci, vi};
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
}

extern "C" int rad_selection_toggle_v1(rad_pick* items, uint32_t* count, uint32_t capacity,
                                       const rad_hit* hit) {
    if (!count) return 0;
    if (!hit) {
        *count = 0;
        return 1;
    }
    if (!items || *count > capacity || capacity == 0) return 0;
    for (uint32_t i = 0; i < *count; ++i) {
        if (samePick(items[i], hit->pick)) {
            for (uint32_t j = i + 1; j < *count; ++j) items[j - 1] = items[j];
            --*count;
            return 1;
        }
    }
    if (*count == capacity) return 0;
    items[(*count)++] = hit->pick;
    return 1;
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
}

extern "C" int rad_measure_point_v1(const rad_measure* measure, uint32_t field, rad_uv* out) {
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
}

extern "C" int rad_measure_value_v1(const rad_measure* measure, uint32_t field, uint32_t y,
                                    double* out) {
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
}
