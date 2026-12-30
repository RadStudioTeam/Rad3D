// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/sketch_edit.h>

#include "sketch_geometry.hpp"

#include <cmath>
#include <vector>

using namespace rad3d::interaction_detail;

namespace {

bool coordinateField(uint32_t field) {
    return field == RAD_MEASURE_START || field == RAD_MEASURE_END ||
           field == RAD_MEASURE_MIDDLE || field == RAD_MEASURE_CENTER;
}

bool validField(uint32_t field) { return field <= RAD_MEASURE_CENTER; }

bool fieldAllowed(uint32_t kind, uint32_t field) {
    switch (kind) {
    case RAD_MEASURE_LINE:
        return field == RAD_MEASURE_LENGTH || field == RAD_MEASURE_DIRECTION ||
               field == RAD_MEASURE_START || field == RAD_MEASURE_END ||
               field == RAD_MEASURE_MIDDLE;
    case RAD_MEASURE_ARC:
        return field == RAD_MEASURE_RADIUS || field == RAD_MEASURE_SWEEP ||
               field == RAD_MEASURE_ARC_LENGTH || field == RAD_MEASURE_START ||
               field == RAD_MEASURE_END || field == RAD_MEASURE_MIDDLE ||
               field == RAD_MEASURE_CENTER;
    case RAD_MEASURE_CIRCLE:
        return field == RAD_MEASURE_RADIUS || field == RAD_MEASURE_CENTER;
    default: return false;
    }
}

rad_measure measureFor(const rad_profile_view* profiles, uint32_t profileCount,
                       const rad_segment_view* segments, uint32_t segmentCount, rad_pick pick,
                       bool& ok) {
    rad_measure measure{};
    ok = rad_measure_v1(profiles, profileCount, segments, segmentCount, pick, &measure) == 1;
    return measure;
}

rad_uv pointOf(const rad_measure& measure, uint32_t field) {
    rad_uv point{};
    rad_measure_point_v1(&measure, field, &point);
    return point;
}

} // namespace

extern "C" int rad_measure_edit_v1(const rad_profile_view* profiles, uint32_t profile_count,
                                   const rad_segment_view* segments, uint32_t segment_count,
                                   rad_pick pick, uint32_t field, uint32_t y, double value,
                                   rad_profile_view* out_profiles,
                                   rad_segment_view* out_segments, rad_edit_result* result) {
    try {
        if (!result || !validField(field) || !std::isfinite(value) ||
            !validGeometry(profiles, profile_count, segments, segment_count) ||
            pick.contour >= profile_count || !std::isfinite(value))
            return -1;
        if ((profile_count > 0 && !out_profiles) || (segment_count > 0 && !out_segments))
            return -1;
        bool measured = false;
        const rad_measure measure =
            measureFor(profiles, profile_count, segments, segment_count, pick, measured);
        if (!measured) return 0;
        if (!fieldAllowed(measure.kind, field)) return 0;
        if (!(std::abs(value) <= 100000))
            return 0;
        if (!(value > 0 || coordinateField(field) || field == RAD_MEASURE_DIRECTION)) return 0;

        const bool circle = measure.kind == RAD_MEASURE_CIRCLE;
        const bool arc = measure.kind == RAD_MEASURE_ARC;
        if (field == RAD_MEASURE_LENGTH || (circle && field == RAD_MEASURE_RADIUS)) {
            rad_edit_result edited{};
            edited.kind = RAD_EDIT_DIMENSION;
            edited.contour = pick.contour;
            edited.index = pick.index;
            edited.value = value;
            *result = edited;
            return 1;
        }

        const uint32_t contour = pick.contour;
        const uint32_t edge = pick.index;
        const auto& profile = profiles[contour];
        const uint32_t absolute = profile.first_segment + edge;
        rad_uv first = measure.a, last = measure.b;
        rad_uv through = segments[absolute].through;
        bool setThrough = false;

        if (coordinateField(field)) {
            const rad_uv old = pointOf(measure, field);
            const double du = y ? 0 : value - old.u;
            const double dv = y ? value - old.v : 0;
            if (field != RAD_MEASURE_END) first = {measure.a.u + du, measure.a.v + dv};
            if (field != RAD_MEASURE_START) last = {measure.b.u + du, measure.b.v + dv};
            if (arc && (field == RAD_MEASURE_CENTER || field == RAD_MEASURE_MIDDLE)) {
                const rad_uv middle = pointOf(measure, RAD_MEASURE_MIDDLE);
                through = {middle.u + du, middle.v + dv};
                setThrough = true;
            }
        } else if (field == RAD_MEASURE_DIRECTION) {
            const double t = value * kPi / 180;
            const double length = std::hypot(measure.b.u - measure.a.u, measure.b.v - measure.a.v);
            last = {measure.a.u + length * std::cos(t), measure.a.v + length * std::sin(t)};
        } else {
            ArcGeometry geometry{};
            const auto& segment = segments[absolute];
            if (!arcGeometryFromPoints(segmentFrom(profile, segments, edge), segment.through,
                                       segment.end, geometry))
                return 0;
            if (!arcNumericTarget(geometry, field, value, first, last, through)) return 0;
            setThrough = true;
        }

        // Stage the whole crystal array pair in local buffers, apply the edit
        // there, and publish only once everything succeeded. A failure therefore
        // leaves out_profiles/out_segments/result untouched.
        std::vector<rad_profile_view> stagedProfiles;
        std::vector<rad_segment_view> stagedSegments;
        if (profile_count > 0) stagedProfiles.assign(profiles, profiles + profile_count);
        if (segment_count > 0) stagedSegments.assign(segments, segments + segment_count);
        if (setThrough) stagedSegments[absolute].through = through;

        if (circle) {
            stagedProfiles[contour].start = first;
        } else {
            const bool closed = profileClosed(profile, segments);
            if (edge == 0) {
                stagedProfiles[contour].start = first;
                if (closed)
                    stagedSegments[profile.first_segment + profile.segment_count - 1].end = first;
            } else {
                stagedSegments[profile.first_segment + edge - 1].end = first;
            }
            stagedSegments[absolute].end = last;
            if (closed && edge + 1 == profile.segment_count)
                stagedProfiles[contour].start = last;
        }

        rad_edit_result edited{};
        edited.kind = RAD_EDIT_RESHAPE;
        edited.contour = contour;
        edited.index = edge;
        edited.value = value;
        for (uint32_t i = 0; i < profile_count; ++i) out_profiles[i] = stagedProfiles[i];
        for (uint32_t i = 0; i < segment_count; ++i) out_segments[i] = stagedSegments[i];
        *result = edited;
        return 1;
    } catch (...) {
        return -1;
    }
}
