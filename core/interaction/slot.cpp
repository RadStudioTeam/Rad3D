#include <rad3d/slot.h>

#include <cmath>

extern "C" int rad_slot_profile_v1(const rad_slot_config* config, rad_profile_view* profile,
                                   rad_segment_view* segments) {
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
    profile->start = topA;
    profile->radius = 0;
    profile->first_segment = 0;
    profile->segment_count = 4;
    segments[0] = {topB, {}, {}, 0, 0};
    segments[1] = {bottomB, {config->b.u + tx * h, config->b.v + ty * h}, {},
                   RAD_SEGMENT_ARC, 0};
    segments[2] = {bottomA, {}, {}, 0, 0};
    segments[3] = {topA, {config->a.u - tx * h, config->a.v - ty * h}, {},
                   RAD_SEGMENT_ARC, 0};
    return 1;
}
