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

// Shared numeric-edit intent for EdgeMeasurements: coordinate/direction,
// radius/sweep/arc-length reshapes and dimension commands. The caller owns
// the candidate profile/segment arrays; no document or OCCT is touched.
enum { RAD_EDIT_RESHAPE = 1, RAD_EDIT_DIMENSION = 2 };

typedef struct {
    uint32_t kind;     // RAD_EDIT_RESHAPE or RAD_EDIT_DIMENSION
    uint32_t contour;
    uint32_t index;
    double value;      // requested dimension value (mm or degrees)
} rad_edit_result;

// Applies the same validation and branch rules as the iPad EdgeMeasurements
// command. Returns 1 when result is filled (reshape output arrays are then
// fully written; dimension leaves them untouched), 0 for an invalid value or
// unsupported edit, -1 for malformed arguments/buffers.
int rad_measure_edit_v1(const rad_profile_view* profiles, uint32_t profile_count,
                        const rad_segment_view* segments, uint32_t segment_count,
                        rad_pick pick, uint32_t field, uint32_t y, double value,
                        rad_profile_view* out_profiles, rad_segment_view* out_segments,
                        rad_edit_result* result);

#ifdef __cplusplus
}
#endif
