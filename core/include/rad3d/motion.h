// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <stdint.h>
#include "selection.h"

#ifdef __cplusplus
extern "C" {
#endif

// Local sketch frame for a picked edge. Anchor is its midpoint. The normal
// points toward positive offset. Only a straight edge can define a mirror axis.
// Returns 1 on success, 0 on a stale, degenerate or malformed target.
typedef struct {
    rad_uv anchor, normal;
    double angle_degrees;
    uint32_t straight;
} rad_tool_frame;
int rad_tool_frame_v1(const rad_profile_view* profile, const rad_segment_view* segments,
                      uint32_t segment_count, uint32_t edge, rad_tool_frame* out);

// Sketch-level drag semantics shared by iPad and Android: selected endpoint
// propagation, multi-selection group translation, arc body radius changes,
// circle translation, H/V/coincident propagation and temporary vertex snap.
// One call computes one preview from immutable geometry; there is no hidden
// state, so the platform remains responsible for gesture lifetime and commit.
enum {
    RAD_MOTION_COINCIDENT = 1,
    RAD_MOTION_HORIZONTAL = 2,
    RAD_MOTION_VERTICAL = 3
};

typedef struct {
    uint32_t kind;
    uint32_t contour, vertex;       // coincident: first vertex; H/V: first edge vertex
    uint32_t contour_b, vertex_b;   // coincident: second vertex
    uint32_t edge;                  // horizontal/vertical edge on contour
    uint32_t reserved;
} rad_motion_constraint;

typedef struct {
    uint32_t size;
    uint32_t has_handle;            // 1: endpoint drag uses handle/end; 0: selection seeds
    rad_pick handle;                // handle edge for endpoint propagation
    uint32_t handle_end;            // 0: handle.from, 1: handle.to
    uint32_t has_previous_snap;
    uint32_t snap;                  // 0 disables temporary vertex snapping
    rad_uv origin, tip;             // sketch millimetres
    double tolerance;               // logical view units (same scale as callers)
    rad_uv previous_source, previous_target;
} rad_motion_config;

typedef struct {
    uint32_t snapped;
    uint32_t reserved;
    rad_uv source, target;
} rad_motion_frame;

// Returns 1 with out geometry and optional snap; 0 when no valid preview is
// possible (degenerate result, bad handle); -1 for malformed arguments.
// out_profiles/out_segments must have the same counts/layout as the inputs and
// are fully overwritten on success. The function allocates no memory.
int rad_motion_update_v1(const rad_motion_config* config,
                         const rad_profile_view* profiles, uint32_t profile_count,
                         const rad_segment_view* segments, uint32_t segment_count,
                         const rad_pick* selection, uint32_t selection_count,
                         const rad_motion_constraint* constraints, uint32_t constraint_count,
                         rad_profile_view* out_profiles, rad_segment_view* out_segments,
                         rad_motion_frame* frame);

// Optional grid in sketch units for single-circle drags. Geometry has priority.
// Zero preserves v1 behavior. The config and frame layouts are unchanged.
int rad_motion_update_v2(const rad_motion_config* config, double grid_step,
                         const rad_profile_view* profiles, uint32_t profile_count,
                         const rad_segment_view* segments, uint32_t segment_count,
                         const rad_pick* selection, uint32_t selection_count,
                         const rad_motion_constraint* constraints, uint32_t constraint_count,
                         rad_profile_view* out_profiles, rad_segment_view* out_segments,
                         rad_motion_frame* frame);

#ifdef __cplusplus
}
#endif
