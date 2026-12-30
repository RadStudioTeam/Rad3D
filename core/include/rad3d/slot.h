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

// Slot primitive shared by drawing tools: two parallel straight edges joined
// by two tangent semicircular ends. The caller supplies the centreline and
// width; this returns one closed profile with exactly four segments
// (line, arc, line, arc). It is plain geometry, not a document command.
typedef struct {
    rad_uv a, b;
    double width;
} rad_slot_config;

// Returns 1 when a valid slot was written, 0 for zero centreline length,
// non-positive/non-finite width or another degenerate/size input, -1 for null
// pointers or non-finite coordinates. segments must hold four entries.
int rad_slot_profile_v1(const rad_slot_config* config, rad_profile_view* profile,
                        rad_segment_view* segments);

#ifdef __cplusplus
}
#endif
