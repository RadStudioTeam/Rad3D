#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Shared 3D selection/push-pull intent. Rendering and GPU ID/depth readback
// stay in the platform viewport; these functions own the deterministic
// policy around the readback and the screen-space drag projection.
typedef struct {
    uint32_t body, element;
} rad_ref3d;

// Toggle/append/remove one picked reference. element == 0 is empty space.
// multiple == 0 replaces with a single item. Returns the new count and writes
// items only within capacity. Same ordering semantics as the iPad Selection.
uint32_t rad_selection3d_tap_v1(rad_ref3d* items, uint32_t count, uint32_t capacity,
                                uint32_t body, uint32_t element, uint32_t multiple);

// Pick the nearest non-empty ID in a square crop. samples is row-major
// side*side pairs of (body, element); side must be 2*radius+1. Strictly closer
// candidates win, preserving scan order on ties. Returns 1 when out is filled.
int rad_pick3d_nearest_v1(const uint32_t* samples, uint32_t side, uint32_t radius,
                          rad_ref3d* out);

// Screen-space projection of a planar face normal for tap/drag push-pull.
// Camera yaw/tilt and viewport/radius use the same units as the iPad viewport.
// front_facing is true when the face normal is nearly aligned with the view;
// distance() then follows screen-down and still rounds to 0.1 mm.
typedef struct {
    uint32_t body, element;
    uint32_t front_facing;
    uint32_t valid;
    double origin_x, origin_y;
    double axis_x, axis_y;
    double points_per_mm;
} rad_face_drag;

// Returns 1 and fills *out on valid finite inputs; 0 otherwise.
int rad_face_drag_init_v1(rad_face_drag* out, uint32_t body, uint32_t element,
                          double origin_x, double origin_y, double nx, double ny, double nz,
                          double camera_yaw, double camera_tilt, double camera_scale,
                          double viewport_width, double viewport_height, double radius);

// Signed pull distance in mm, rounded to 0.1 mm, matching FaceDrag.distance.
double rad_face_drag_distance_v1(rad_face_drag drag, double x, double y);

#ifdef __cplusplus
}
#endif
