// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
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

// ---------------------------------------------------------------------------
// Pure 3D selection policy (v2).
//
// One semantic event (pointer kind + tap/double-tap + already-resolved hit +
// current selection and mode flags) in, next selection + mode/action out.
// Purely functional: never touches Document, never creates sketch geometry,
// never exits a tool/sketch, and structurally cannot write undo history.
//
// Upstream hit priority (owned by the platform viewport, unchanged here):
// Viewport `smartPick` resolves local picking in this order before calling v2:
//   VERTEX (nearest non-empty ID within 12 pt) > EDGE (nearest within 10 pt)
//   > FACE (direct ray/crop face hit).
// Within one crop `rad_pick3d_nearest_v1` picks the strictly closest sample and
// keeps row-major scan order on exact distance ties. v2 receives that single
// resolved `hit` and applies selection rules to `hit.kind`.
//
// BLANK RULE (v2 only): a hit is blank if and only if `hit.kind ==
// RAD_SEL3D_NONE`. Never test `body == 0` or `element == 0` for blankness in v2:
// - `body` may be 0 (body id 0, or platform sketch id 0 for a region);
// - `element` is conventionally 0 for `RAD_SEL3D_BODY` (iPad `PickID(body, 0)`);
// - `element` is the 0-based profile/region index for `RAD_SEL3D_REGION`, so
//   profile/region index 0 is valid and has `element == 0`;
// - platform/legacy callers may supply `element == 0` for other kinds too.
// Legacy `rad_selection3d_tap_v1` and `rad_pick3d_nearest_v1` keep their original
// `element == 0` empty-element semantics untouched; platform adapters convert
// an empty GPU pick (`element == 0` in GPU face/edge/vertex IDs, or no region
// hit while region-picking) into `hit.kind = RAD_SEL3D_NONE` before calling v2.
// For `RAD_SEL3D_REGION`, `body` carries the platform sketch/group identifier
// (e.g. `UInt32(sketch.id)`) and `element` carries the profile/region index or
// platform region code (0 is valid). On `RAD_ACT3D_SELECT_REGION` the platform
// maps `(hit.body, hit.element)` back to its `(sketch, profile)` and runs its
// region callback (for example `beginRegion`), using the returned `multiple = 0`
// so residual multi-select cannot hide `pickableSketches`.
//
// Swift `PickKind` warning: Swift `PickKind` raw values are face=0, edge=1,
// vertex=2, body=3, which DO NOT match `RAD_SEL3D_*` below. Always map between
// `PickKind` and `RAD_SEL3D_*` with an explicit switch, never `rawValue` casts.
// All `RAD_SEL3D_*`, `RAD_POINTER3D_*`, `RAD_EVT3D_*`, `RAD_ACT3D_*` and
// `RAD_SEL3D_ERR_*` macros have C type `unsigned int` (`uint32_t`), matching the
// struct fields and imported into Swift as `UInt32`.

// Primitive / target kinds (`kind` in item and `selection_kind` in input/output).
#define RAD_SEL3D_NONE 0u     // Empty space (blank hit only); items never use NONE.
#define RAD_SEL3D_VERTEX 1u   // Topological vertex.
#define RAD_SEL3D_EDGE 2u     // Topological edge.
#define RAD_SEL3D_FACE 3u     // Topological face.
#define RAD_SEL3D_BODY 4u     // Whole solid body; `element` ignored (use 0).
#define RAD_SEL3D_REGION 5u   // Closed sketch region; `element` = region/profile id.

// Pointer / input device kind (`pointer`).
#define RAD_POINTER3D_PEN 1u    // Apple Pencil (or stylus).
#define RAD_POINTER3D_FINGER 2u // Direct finger touch.

// Semantic event type (`event`).
#define RAD_EVT3D_TAP 1u        // Single tap.
#define RAD_EVT3D_DOUBLE_TAP 2u // Double tap (platform suppresses single taps).

// Result action (`action`). The `out_items`/`count`/`multiple`/`selection_kind`
// fields always contain the complete next selection state for return==1; Swift
// applies them directly and then performs only the side effect named by action:
#define RAD_ACT3D_KEEP 0u                // Selection kept unchanged; no side effect.
#define RAD_ACT3D_SELECT 1u              // Single item selected/replaced.
#define RAD_ACT3D_TOGGLE 2u              // Item appended to or removed from set.
#define RAD_ACT3D_CLEAR 3u               // Selection cleared (count=0, multiple=0).
                                         // Clear selection UI/region highlight as
                                         // usual, but do NOT exit sketch, exit
                                         // edge/plane tool, or create geometry.
#define RAD_ACT3D_SELECT_BODY 4u         // Whole body selected (1 BODY item).
#define RAD_ACT3D_SELECT_REGION 5u       // Region selected (1 REGION item, mult=0);
                                         // platform runs region pick callback.
#define RAD_ACT3D_REJECT_CROSS_BODY 6u   // Edge of another body rejected; prior
                                         // selection kept; show transient cross-
                                         // body hint (error == 1). Tool stays.
#define RAD_ACT3D_KEEP_TOOL_SELECTION 7u // Tool/step selection kept unchanged:
                                         // - edge_tool tap on non-edge: ignore tap;
                                         // - region_pick single tap on non-region falls
                                         //   through to normal smart selection;
                                         // - plane_pick non-blank tap (pen/finger):
                                         //   run platform plane-pick callback
                                         //   (`planeTarget` / `chooseSketchPlane`),
                                         //   do not alter selection here.
#define RAD_ACT3D_IGNORE_FINGER 8u       // Finger tap on geometry outside plane_pick:
                                         // geometry selection & modes unchanged.
#define RAD_ACT3D_IGNORE_DOUBLE 9u       // Double tap ignored (edge_tool non-blank):
                                         // selection, multiple & tool unchanged.

// Per-event error/notice codes (`error`). Always freshly computed for the
// current call (never carried over from an earlier rejection).
#define RAD_SEL3D_ERR_NONE 0u      // No error for this event.
#define RAD_SEL3D_ERR_CROSS_BODY 1u // Cross-body edge rejected in edge_tool.

// One selected item or hit (fixed 12-byte value type, no pointers).
typedef struct {
    uint32_t body;    // Body id (0 is valid); for REGION, platform sketch id.
    uint32_t element; // Subshape id (0 valid for BODY and REGION); ignored if NONE.
    uint32_t kind;    // RAD_SEL3D_* constant.
} rad_selection3d_item;

// Inputs to rad_selection3d_apply_v2. Boolean flags must be 0 or 1.
typedef struct {
    rad_selection3d_item hit; // Resolved hit; blank iff hit.kind == RAD_SEL3D_NONE.
    uint32_t pointer;         // RAD_POINTER3D_PEN or RAD_POINTER3D_FINGER.
    uint32_t event;           // RAD_EVT3D_TAP or RAD_EVT3D_DOUBLE_TAP.
    uint32_t edge_tool;       // 0/1: dedicated edge-only tool (fillet/chamfer).
    uint32_t region_pick;     // 0/1: closed-region pick step after exiting sketch.
    uint32_t plane_pick;      // 0/1: "choose sketch plane" step before sketch entry.
    uint32_t multi_face;      // 0/1: explicit user multi-select toggle (face/vertex
                              // measurement); ordinary smart pick uses 0.
    uint32_t multiple;        // Current multiple flag (0/1); may be normalized.
    uint32_t count;           // Number of entries in `items` (0 <= count <= capacity).
    uint32_t selection_kind;  // Current selection kind (RAD_SEL3D_*; NONE if empty).
} rad_selection3d_input;

// Outputs from rad_selection3d_apply_v2 (written only when the call returns 1).
typedef struct {
    uint32_t count;          // Number of items written to out_items (<= capacity).
    uint32_t multiple;       // Next multiple flag (0 or 1).
    uint32_t selection_kind; // RAD_SEL3D_NONE when count == 0, else item kind.
    uint32_t action;         // RAD_ACT3D_* action for platform side effects.
    uint32_t error;          // RAD_SEL3D_ERR_* (0 unless cross-body rejection).
} rad_selection3d_output;

// Evaluate one semantic 3D selection event.
//
// `items` points to `input->count` current selection items (`input->count == 0`
// may have `items == NULL`). `out_items` must be non-null with room for
// `capacity` items (`items` and `out_items` may be the same buffer; writes never
// clobber unread inputs). `out` must be non-null and distinct from input/output
// arrays.
//
// Returns 1 on success and fills `out_items[0..out->count-1]` and `*out`.
// Returns 0 for invalid parameters or insufficient capacity: null `out_items`,
// `input` or `out`, `input->count > capacity`, null `items` with
// `input->count > 0`, non-0/1 flags, unknown pointer/event/kind enum values,
// `items[i].kind == RAD_SEL3D_NONE`, or a result that needs more than `capacity`
// items (e.g. appending a new edge when `input->count == capacity`). On return 0
// neither `out_items` nor `*out` is modified (atomic output). Appending when full
// is never silently dropped and never overwrites unselected edges; pass
// `capacity > input->count` (for example `count + 64`) to allow appends.
//
// Mode precedence when flags are combined: blank (`hit.kind == RAD_SEL3D_NONE`)
// first; then `plane_pick` > `edge_tool` > `region_pick` > normal smart pick.
// Finger rule outside `plane_pick`: non-blank hits always yield IGNORE_FINGER
// with selection and `multiple` copied unchanged (in every mode); blank taps by
// finger or pen (single or double) yield CLEAR with count=0, multiple=0,
// selection_kind=NONE (platform keeps any active tool/step alive).
int rad_selection3d_apply_v2(const rad_selection3d_item* items,
                             rad_selection3d_item* out_items,
                             uint32_t capacity,
                             const rad_selection3d_input* input,
                             rad_selection3d_output* out);

#ifdef __cplusplus
}
#endif
