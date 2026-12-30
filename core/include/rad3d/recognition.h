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

// Stroke kinds returned by rad_recognize_stroke_v1 and
// rad_arc_tracker_update_v1.
enum {
    RAD_STROKE_NONE = 0,
    RAD_STROKE_LINE = 1,
    RAD_STROKE_ARC = 2,
    RAD_STROKE_CIRCLE = 3
};

// A recognized Pencil stroke in the caller's view/sketch coordinates (same
// axes as rad_uv; +v is down, so a positive sweep turns clockwise on screen).
// Field meaning depends on kind; unused fields are always zeroed:
// - RAD_STROKE_LINE:   start/end are the pen-down and final/current points;
//                      center, sweep and radius are zero.
// - RAD_STROKE_ARC:    start/end are points on the fitted circle, center is
//                      its centre, radius its radius and sweep the signed
//                      angle in radians. The fitted midpoint ("through") is
//                      center + radius * (cos(angle + sweep/2),
//                      sin(angle + sweep/2)) with
//                      angle = atan2(start.v - center.v, start.u - center.u).
// - RAD_STROKE_CIRCLE: center and radius describe the full circle; start,
//                      end and sweep are zero.
// - RAD_STROKE_NONE:   no stroke; all other fields are zero.
// reserved is zero and exists so the struct can grow without renumbering the
// kind values.
typedef struct rad_stroke {
    uint32_t kind;
    uint32_t reserved;
    rad_uv start;
    rad_uv center;
    rad_uv end;
    double sweep;
    double radius;
} rad_stroke;

// Recognize one raw Pencil stroke: resample by travelled distance, smooth,
// classify line/circle/arc, fit a least-squares circle, and fall back to a
// line from pen-down to final point. This is the shared equivalent of Swift
// `PencilStroke.recognize`; the thresholds are ported unchanged.
//
// Returns 1 and fills *out when a stroke is recognized. Returns 0 when
// recognition yields nil (fewer than two samples, total travelled length
// below 9, or a final chord shorter than 3) and sets out->kind to
// RAD_STROKE_NONE with zeroed fields. Returns -1 for invalid arguments:
// out is null, or raw is null with count > 0; on -1 *out is untouched.
// A null raw with count == 0 is an empty stroke (returns 0). raw is borrowed
// only for the duration of the call.
int rad_recognize_stroke_v1(const rad_uv* raw, uint32_t count, rad_stroke* out);

// Live arc tracker for one Pencil stroke, the shared equivalent of Swift
// `PencilArcTracker`. Once curvature is established the initial tangent is
// locked and each update derives geometry from the pen-down point and current
// tip, keeping the candidate hysteresis, radius adjustment on reverse drag,
// and closing-circle transition. One handle belongs to one stroke. It is
// single-threaded, opaque and owned by the caller.
typedef struct rad_arc_tracker rad_arc_tracker;

// Returns null if allocation fails. destroy is safe to call with null.
rad_arc_tracker* rad_arc_tracker_create_v1(void);
void rad_arc_tracker_destroy_v1(rad_arc_tracker* tracker);

// Feed the ordered ink samples of the current stroke (pen-down .. tip) and
// report the tracker result. `ink` is borrowed only for this call. count < 2
// makes the call a no-op that reports the previous result, like the Swift
// guard. `start` is the pen-down point and `tip` is the current pen position.
//
// Returns 1 and fills *out on every valid call; out->kind may be
// RAD_STROKE_NONE while no result exists. For tracker LINE results (the line
// fallback carries no fit of its own), out.start/out.end are the `start` and
// `tip` passed to the update that produced the result. ARC results use
// start == `start`, end == `tip`, center/radius from the tracked arc and a
// signed sweep; CIRCLE results use center/radius. A result preserved because
// count < 2 is copied unchanged.
//
// Returns -1 for invalid arguments (null tracker or out, or null ink with
// count >= 2) without changing the tracker or *out.
int rad_arc_tracker_update_v1(rad_arc_tracker* tracker, const rad_uv* ink,
                              uint32_t count, rad_uv start, rad_uv tip,
                              rad_stroke* out);

#ifdef __cplusplus
}
#endif
