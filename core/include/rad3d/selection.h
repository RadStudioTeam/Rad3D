// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <stdint.h>
#include "interaction.h"

#ifdef __cplusplus
extern "C" {
#endif

// Version 1: read-only sketch view for hit-testing, selection and measurement.
// Points are sketch millimetres. View coordinates are logical units with +Y
// down and clockwise rotation, the same convention as rad_drag_config.
enum { RAD_HIT_VERTEX = 1, RAD_HIT_EDGE = 2, RAD_HIT_CIRCLE = 3 };
enum { RAD_SEGMENT_ARC = 1, RAD_SEGMENT_RESTART = 2 };

// Segment indices are relative to one contiguous segment array. A profile
// with radius > 0 is a full circle and owns no segments. An ellipse has
// radius == 0 and segment_count == 0 and carries ellipse_x/ellipse_y (the two
// semi-axes in mm, positive) and ellipse_angle (radians); all three ellipse
// fields are zero on non-ellipse profiles. ellipse_angle alone being non-zero
// with non-positive semi-axes is invalid. Ellipse picks use RAD_HIT_CIRCLE at
// index 0 (circumference and centre vertex), matching the iPad baseline.
typedef struct {
    rad_uv start;
    double radius;
    uint32_t first_segment;
    uint32_t segment_count;
    double ellipse_x, ellipse_y, ellipse_angle;
} rad_profile_view;

// end is chain[i].end; through/restart are read only when their flag is set.
// start of chain[i] is chain[i].restart ?? previous end ?? profile.start.
typedef struct {
    rad_uv end;
    rad_uv through;
    rad_uv restart;
    uint32_t flags;
    uint32_t reserved;
} rad_segment_view;

typedef struct {
    uint32_t size;
    uint32_t include_vertices;
    double origin_x, origin_y, scale, rotation;
    // Logical view units. Baseline: tolerance 14, vertex_priority 7.
    double tolerance;
    double vertex_priority;
} rad_hit_config;

typedef struct {
    uint32_t kind, contour, index;
} rad_pick;

typedef struct {
    rad_pick pick;
    double distance; // sketch mm
} rad_hit;

// Read-only inputs are borrowed for this call. Returns 1 and fills *hit on a
// match, 0 on a miss, and -1 for invalid configuration or view data.
// Hit order matches the iPad baseline: vertices within vertex_priority win
// first; otherwise the closest of vertices, straight edges, sampled arcs
// (32 segments) and full-circle circumferences wins, preserving contour and
// edge order on equal distances. No allocation or shared mutable state.
int rad_pick_v1(const rad_hit_config* config,
                const rad_profile_view* profiles, uint32_t profile_count,
                const rad_segment_view* segments, uint32_t segment_count,
                double view_x, double view_y, rad_hit* hit);

// Toggle a hit in an ordered selection list. A null hit clears the selection.
// Returns 1 when the selection changed, 0 when capacity is full or invalid.
int rad_selection_toggle_v1(rad_pick* items, uint32_t* count, uint32_t capacity,
                            const rad_hit* hit);

// Measurement values and annotation anchors for the selected edge/circle.
// These mirror the iPad EdgeMeasurements fields without platform UI types.
enum {
    RAD_MEASURE_LENGTH = 0, RAD_MEASURE_RADIUS = 1, RAD_MEASURE_SWEEP = 2,
    RAD_MEASURE_ARC_LENGTH = 3, RAD_MEASURE_DIRECTION = 4, RAD_MEASURE_START = 5,
    RAD_MEASURE_END = 6, RAD_MEASURE_MIDDLE = 7, RAD_MEASURE_CENTER = 8
};
enum { RAD_MEASURE_LINE = 0, RAD_MEASURE_ARC = 1, RAD_MEASURE_CIRCLE = 2 };

typedef struct {
    uint32_t kind; // line, arc or circle
    uint32_t reserved;
    rad_uv a, b, center; // center == a for a line; a == b == center for a circle
    double radius, sweep, angle;
} rad_measure;

// Returns 1 and fills *measure for a selected straight edge, arc or circle;
// 0 when the pick cannot be measured (vertex, restart/degenerate curve), and
// -1 for invalid arguments or out-of-range indices.
int rad_measure_v1(const rad_profile_view* profiles, uint32_t profile_count,
                   const rad_segment_view* segments, uint32_t segment_count,
                   rad_pick pick, rad_measure* measure);

// Returns 1 and fills the anchor in sketch millimetres. Returns -1 for an
// invalid argument or unsupported field.
int rad_measure_point_v1(const rad_measure* measure, uint32_t field, rad_uv* out);

// Returns 1 and fills the value. For coordinate fields (start/end/middle/
// center), y selects v instead of u. Returns -1 for invalid arguments.
int rad_measure_value_v1(const rad_measure* measure, uint32_t field, uint32_t y,
                         double* out);

#ifdef __cplusplus
}
#endif
