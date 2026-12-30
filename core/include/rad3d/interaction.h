// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Version 1: a single selected straight edge. All points are sketch mm.
// View coordinates are logical units, with +Y down and clockwise rotation.
typedef struct rad_drag rad_drag;
typedef struct { double u, v; } rad_uv;
// For a segment, link=1 preserves shared U (vertical), 2 shared V
// (horizontal). 3 adds a coincident vertex pair, not a drawable segment.
typedef struct { uint32_t a, b, link; } rad_edge;
typedef struct {
    uint32_t size, selected, snap;
    uint64_t revision;
    double origin_x, origin_y, scale, rotation;
} rad_drag_config;
enum { RAD_PEN = 1, RAD_FINGER = 2 };
enum { RAD_DOWN = 1, RAD_MOVE, RAD_UP, RAD_CANCEL };
typedef struct {
    uint64_t time_us, pointer_id;
    uint32_t device, phase;
    double x, y;
} rad_input;
enum { RAD_ENDPOINT = 1, RAD_TRANSLATE };
enum { RAD_WAIT = 0, RAD_PREVIEW, RAD_COMMIT, RAD_TAP, RAD_ABORT, RAD_UNCHANGED };
typedef struct {
    uint32_t status, intent, snapped;
    rad_uv source, target;
    // Read-only until next feed or destroy. Same indices as input.
    const rad_uv* points;
} rad_drag_frame;

// Input buffers are borrowed only for this call. Equal vertices move together.
// Null for unsupported input or a miss. One handle per gesture, single thread.
rad_drag* rad_drag_begin_v1(const rad_drag_config* config, const rad_uv* points,
    uint32_t point_count, const rad_edge* edges, uint32_t edge_count, const rad_input* down);
// Ordered, measured events only. Return 0 on invalid use. Commit is emitted once.
// A commit is a proposal: the caller must still check document revision and solve.
int rad_drag_feed_v1(rad_drag* handle, uint64_t revision, const rad_input* events,
    uint32_t count, rad_drag_frame* result);
void rad_drag_destroy_v1(rad_drag* handle);

#ifdef __cplusplus
}
#endif
