#include <rad3d/solid_interaction.h>

#include <algorithm>
#include <cmath>

extern "C" uint32_t rad_selection3d_tap_v1(rad_ref3d* items, uint32_t count,
                                           uint32_t capacity, uint32_t body,
                                           uint32_t element, uint32_t multiple) {
    if (!items || count > capacity) return count;
    if (element == 0) return 0;
    if (!multiple) {
        items[0] = {body, element};
        return 1;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (items[i].body == body && items[i].element == element) {
            for (uint32_t j = i + 1; j < count; ++j) items[j - 1] = items[j];
            return count - 1;
        }
    }
    if (count >= capacity) return count;
    items[count] = {body, element};
    return count + 1;
}

extern "C" int rad_pick3d_nearest_v1(const uint32_t* samples, uint32_t side,
                                     uint32_t radius, rad_ref3d* out) {
    if (!out) return 0;
    out->body = 0;
    out->element = 0;
    if (!samples || side != 2 * radius + 1 || side == 0) return 0;
    uint32_t best = radius * radius + 1;
    bool found = false;
    for (uint32_t i = 0; i < side * side; ++i) {
        const uint32_t element = samples[i * 2 + 1];
        if (element == 0) continue;
        const int dx = static_cast<int>(i % side) - static_cast<int>(radius);
        const int dy = static_cast<int>(i / side) - static_cast<int>(radius);
        const uint32_t distance = static_cast<uint32_t>(dx * dx + dy * dy);
        if (distance < best) {
            best = distance;
            out->body = samples[i * 2];
            out->element = element;
            found = true;
        }
    }
    return found ? 1 : 0;
}

extern "C" int rad_face_drag_init_v1(rad_face_drag* out, uint32_t body, uint32_t element,
                                     double origin_x, double origin_y, double nx, double ny,
                                     double nz, double camera_yaw, double camera_tilt,
                                     double camera_scale, double viewport_width,
                                     double viewport_height, double radius) {
    if (!out || !std::isfinite(origin_x) || !std::isfinite(origin_y) ||
        !std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz) ||
        !std::isfinite(camera_yaw) || !std::isfinite(camera_tilt) ||
        !std::isfinite(camera_scale) || !(camera_scale > 0) ||
        !std::isfinite(viewport_width) || !std::isfinite(viewport_height) ||
        !std::isfinite(radius) || !(viewport_width > 0) || !(viewport_height > 0) ||
        !(radius > 0))
        return 0;
    const double a = camera_yaw, b = camera_tilt;
    const double xy = std::sin(a) * nx + std::cos(a) * ny;
    const double px = std::cos(a) * nx - std::sin(a) * ny;
    const double py = std::sin(b) * nz - std::cos(b) * xy;
    const double magnitude = std::hypot(px, py);
    const bool front = magnitude < 0.25;
    const double fit = 0.415 * std::min(viewport_width, viewport_height) *
                       camera_scale / radius;
    out->body = body;
    out->element = element;
    out->front_facing = front ? 1 : 0;
    out->valid = 1;
    out->origin_x = origin_x;
    out->origin_y = origin_y;
    out->axis_x = front ? 0 : px / magnitude;
    out->axis_y = front ? -1 : py / magnitude;
    out->points_per_mm = std::max(0.01, fit * (front ? 1.0 : magnitude));
    return 1;
}

extern "C" double rad_face_drag_distance_v1(rad_face_drag drag, double x, double y) {
    if (!drag.valid || !std::isfinite(x) || !std::isfinite(y)) return 0;
    const double dx = x - drag.origin_x, dy = y - drag.origin_y;
    const double along = dx * drag.axis_x + dy * drag.axis_y;
    if (std::abs(along) < 3) return 0;
    return std::round(along / drag.points_per_mm * 10.0) / 10.0;
}
