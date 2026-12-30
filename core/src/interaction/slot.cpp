// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/slot.h>

#include <cmath>

extern "C" int rad_slot_profile_v1(const rad_slot_config* config, rad_profile_view* profile,
                                   rad_segment_view* segments) {
    try {
        if (!config || !profile || !segments) return -1;
        if (!std::isfinite(config->a.u) || !std::isfinite(config->a.v) ||
            !std::isfinite(config->b.u) || !std::isfinite(config->b.v) ||
            !std::isfinite(config->width))
            return -1;
        const double dx = config->b.u - config->a.u, dy = config->b.v - config->a.v;
        const double length = std::hypot(dx, dy);
        if (!(length > 1e-7) || !(config->width > 1e-7) || config->width > 100000)
            return 0;
        const double tx = dx / length, ty = dy / length;
        const double nx = -ty, ny = tx;
        const double h = config->width / 2;
        const rad_uv topA{config->a.u + nx * h, config->a.v + ny * h};
        const rad_uv topB{config->b.u + nx * h, config->b.v + ny * h};
        const rad_uv bottomB{config->b.u - nx * h, config->b.v - ny * h};
        const rad_uv bottomA{config->a.u - nx * h, config->a.v - ny * h};
        // Stage the complete profile and all four segments, then publish them
        // together so a failure cannot leave half a slot in caller memory.
        rad_profile_view stagedProfile{};
        stagedProfile.start = topA;
        stagedProfile.radius = 0;
        stagedProfile.first_segment = 0;
        stagedProfile.segment_count = 4;
        stagedProfile.ellipse_x = 0;
        stagedProfile.ellipse_y = 0;
        stagedProfile.ellipse_angle = 0;
        rad_segment_view stagedSegments[4]{};
        stagedSegments[0] = {topB, {}, {}, 0, 0};
        stagedSegments[1] = {bottomB, {config->b.u + tx * h, config->b.v + ty * h}, {},
                             RAD_SEGMENT_ARC, 0};
        stagedSegments[2] = {bottomA, {}, {}, 0, 0};
        stagedSegments[3] = {topA, {config->a.u - tx * h, config->a.v - ty * h}, {},
                             RAD_SEGMENT_ARC, 0};
        *profile = stagedProfile;
        for (uint32_t i = 0; i < 4; ++i) segments[i] = stagedSegments[i];
        return 1;
    } catch (...) {
        return -1;
    }
}
