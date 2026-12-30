// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/solid_interaction.h>

#include <algorithm>
#include <cmath>

extern "C" uint32_t rad_selection3d_tap_v1(rad_ref3d* items, uint32_t count,
                                           uint32_t capacity, uint32_t body,
                                           uint32_t element, uint32_t multiple) {
    try {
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
    } catch (...) {
        // No throwing operation occurs inside the boundary (pure integer
        // copies); if one ever did, report the current selection count unchanged.
        return count;
    }
}

extern "C" int rad_pick3d_nearest_v1(const uint32_t* samples, uint32_t side,
                                     uint32_t radius, rad_ref3d* out) {
    if (!out) return 0;
    try {
        rad_ref3d picked{0, 0};
        bool found = false;
        if (samples && side == 2 * radius + 1 && side != 0) {
            uint32_t best = radius * radius + 1;
            for (uint32_t i = 0; i < side * side; ++i) {
                const uint32_t element = samples[i * 2 + 1];
                if (element == 0) continue;
                const int dx = static_cast<int>(i % side) - static_cast<int>(radius);
                const int dy = static_cast<int>(i / side) - static_cast<int>(radius);
                const uint32_t distance = static_cast<uint32_t>(dx * dx + dy * dy);
                if (distance < best) {
                    best = distance;
                    picked = {samples[i * 2], element};
                    found = true;
                }
            }
        }
        *out = picked;
        return found ? 1 : 0;
    } catch (...) {
        out->body = 0;
        out->element = 0;
        return 0;
    }
}

extern "C" int rad_face_drag_init_v1(rad_face_drag* out, uint32_t body, uint32_t element,
                                     double origin_x, double origin_y, double nx, double ny,
                                     double nz, double camera_yaw, double camera_tilt,
                                     double camera_scale, double viewport_width,
                                     double viewport_height, double radius) {
    try {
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
        rad_face_drag staged{};
        staged.body = body;
        staged.element = element;
        staged.front_facing = front ? 1 : 0;
        staged.valid = 1;
        staged.origin_x = origin_x;
        staged.origin_y = origin_y;
        staged.axis_x = front ? 0 : px / magnitude;
        staged.axis_y = front ? -1 : py / magnitude;
        staged.points_per_mm = std::max(0.01, fit * (front ? 1.0 : magnitude));
        *out = staged;
        return 1;
    } catch (...) {
        return 0;
    }
}

extern "C" double rad_face_drag_distance_v1(rad_face_drag drag, double x, double y) {
    try {
        if (!drag.valid || !std::isfinite(x) || !std::isfinite(y)) return 0;
        const double dx = x - drag.origin_x, dy = y - drag.origin_y;
        const double along = dx * drag.axis_x + dy * drag.axis_y;
        if (std::abs(along) < 3) return 0;
        return std::round(along / drag.points_per_mm * 10.0) / 10.0;
    } catch (...) {
        // Callers treat 0 as "no pull yet" / below the 3 px dead zone (the same
        // value returned for an invalid drag), so 0 is the safe failure value.
        return 0;
    }
}

// ---------------------------------------------------------------------------
// Pure 3D selection policy v2 (see solid_interaction.h for the full contract).
// All inputs are fixed-width integers, so no floating-point/NaN comparison can
// arise. No heap allocation is performed and the C boundary catches everything.

namespace {

static_assert(sizeof(rad_selection3d_item) == 12, "rad_selection3d_item ABI size");

bool validHitKind(uint32_t kind) {
    return kind == RAD_SEL3D_NONE || kind == RAD_SEL3D_VERTEX ||
           kind == RAD_SEL3D_EDGE || kind == RAD_SEL3D_FACE ||
           kind == RAD_SEL3D_BODY || kind == RAD_SEL3D_REGION;
}

bool validStoredKind(uint32_t kind) {
    return kind == RAD_SEL3D_VERTEX || kind == RAD_SEL3D_EDGE ||
           kind == RAD_SEL3D_FACE || kind == RAD_SEL3D_BODY ||
           kind == RAD_SEL3D_REGION;
}

bool isFlag(uint32_t value) { return value == 0 || value == 1; }

uint32_t keptSelectionKind(const rad_selection3d_input* input,
                           const rad_selection3d_item* items) {
    if (input->count == 0) return RAD_SEL3D_NONE;
    if (input->selection_kind != RAD_SEL3D_NONE) return input->selection_kind;
    return items[0].kind;
}

void copyKeptItems(const rad_selection3d_item* items, uint32_t count,
                   rad_selection3d_item* outItems) {
    for (uint32_t i = 0; i < count; ++i) outItems[i] = items[i];
}

void fillKeepOutput(const rad_selection3d_item* items,
                    const rad_selection3d_input* input, uint32_t action,
                    uint32_t error, rad_selection3d_item* outItems,
                    rad_selection3d_output* out) {
    copyKeptItems(items, input->count, outItems);
    out->count = input->count;
    out->multiple = input->multiple;
    out->selection_kind = keptSelectionKind(input, items);
    out->action = action;
    out->error = error;
}

// Toggle `item` inside the current selection, optionally considering only
// entries of `filterKind` (entries of other kinds are replaced, never mixed).
// Overlap-safe when `outItems == items`: writes only ever target indices <= the
// current read index. Returns false without writing when capacity is too small.
bool toggleSelectionItems(const rad_selection3d_item* items, uint32_t count,
                          bool filterByKind, uint32_t filterKind,
                          rad_selection3d_item item, rad_selection3d_item* outItems,
                          uint32_t capacity, uint32_t* outCount, bool* outRemoved) {
    auto skipped = [&](const rad_selection3d_item& entry) {
        if (filterByKind && entry.kind != filterKind) return true;
        return entry.kind == item.kind && entry.body == item.body &&
               entry.element == item.element;
    };
    uint32_t kept = 0;
    bool found = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (filterByKind && items[i].kind != filterKind) continue;
        if (items[i].kind == item.kind && items[i].body == item.body &&
            items[i].element == item.element) {
            found = true;
        } else {
            ++kept;
        }
    }
    const uint32_t newCount = found ? kept : kept + 1;
    if (newCount > capacity) return false;

    uint32_t outIndex = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (skipped(items[i])) continue;
        outItems[outIndex++] = items[i];
    }
    if (!found) outItems[outIndex] = item;
    *outCount = newCount;
    *outRemoved = found;
    return true;
}

bool applySelectionV2(const rad_selection3d_item* items,
                      rad_selection3d_item* outItems, uint32_t capacity,
                      const rad_selection3d_input* input,
                      rad_selection3d_output* out) {
    if (!outItems || !input || !out) return false;
    if (input->count > capacity) return false;
    if (input->count > 0 && !items) return false;
    if (input->pointer != RAD_POINTER3D_PEN && input->pointer != RAD_POINTER3D_FINGER)
        return false;
    if (input->event != RAD_EVT3D_TAP && input->event != RAD_EVT3D_DOUBLE_TAP)
        return false;
    if (!isFlag(input->edge_tool) || !isFlag(input->region_pick) ||
        !isFlag(input->plane_pick) || !isFlag(input->multi_face) ||
        !isFlag(input->multiple))
        return false;
    if (!validHitKind(input->hit.kind) || !validHitKind(input->selection_kind))
        return false;
    for (uint32_t i = 0; i < input->count; ++i) {
        if (!validStoredKind(items[i].kind)) return false;
    }

    const rad_selection3d_item hit = input->hit;
    const bool isPen = input->pointer == RAD_POINTER3D_PEN;
    const bool isDouble = input->event == RAD_EVT3D_DOUBLE_TAP;

    // 1. Blank is solely kind == RAD_SEL3D_NONE. Finger or pen, tap or double tap,
    //    in any tool/step: clear selection and residual multiple flag. Platform
    //    keeps the active tool/step alive on RAD_ACT3D_CLEAR.
    if (hit.kind == RAD_SEL3D_NONE) {
        out->count = 0;
        out->multiple = 0;
        out->selection_kind = RAD_SEL3D_NONE;
        out->action = RAD_ACT3D_CLEAR;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    // 2. "Choose sketch plane" step: both finger and pen may pick plane targets.
    //    Actual plane ray intersection and plane callback belong to the platform.
    if (input->plane_pick) {
        fillKeepOutput(items, input, RAD_ACT3D_KEEP_TOOL_SELECTION,
                       RAD_SEL3D_ERR_NONE, outItems, out);
        return true;
    }

    // 3. Finger never changes geometry selection outside plane_pick (navigation
    //    and blank-clear only); residual `multiple` is left untouched.
    if (!isPen) {
        fillKeepOutput(items, input, RAD_ACT3D_IGNORE_FINGER, RAD_SEL3D_ERR_NONE,
                       outItems, out);
        return true;
    }

    // Below: Pencil, non-blank hit, plane_pick == 0.

    // 4. Dedicated edge tool (fillet/chamfer).
    if (input->edge_tool) {
        if (isDouble) {
            fillKeepOutput(items, input, RAD_ACT3D_IGNORE_DOUBLE,
                           RAD_SEL3D_ERR_NONE, outItems, out);
            return true;
        }
        if (hit.kind != RAD_SEL3D_EDGE) {
            fillKeepOutput(items, input, RAD_ACT3D_KEEP_TOOL_SELECTION,
                           RAD_SEL3D_ERR_NONE, outItems, out);
            return true;
        }
        // Reject any edge belonging to a body different from an already selected
        // edge, keeping the prior selection (including 4+ edges) untouched.
        for (uint32_t i = 0; i < input->count; ++i) {
            if (items[i].kind == RAD_SEL3D_EDGE && items[i].body != hit.body) {
                fillKeepOutput(items, input, RAD_ACT3D_REJECT_CROSS_BODY,
                               RAD_SEL3D_ERR_CROSS_BODY, outItems, out);
                return true;
            }
        }
        uint32_t newCount = 0;
        bool removed = false;
        if (!toggleSelectionItems(items, input->count, true, RAD_SEL3D_EDGE, hit,
                                  outItems, capacity, &newCount, &removed))
            return false;
        out->count = newCount;
        out->multiple = newCount > 0 ? 1u : 0u;
        out->selection_kind = newCount > 0 ? RAD_SEL3D_EDGE : RAD_SEL3D_NONE;
        out->action = RAD_ACT3D_TOGGLE;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    // 5. Closed-region pick after exiting sketch. Only an actual REGION hit is
    //    intercepted here; every other hit continues through the normal smart
    //    selection path below, so an old/current sketch never swallows a
    //    vertex/edge/face tap outside its closed profile. Double tap never
    //    enters this branch, keeping whole-body selection authoritative.
    if (input->region_pick && !isDouble && hit.kind == RAD_SEL3D_REGION) {
        if (capacity < 1) return false;
        outItems[0] = {hit.body, hit.element, RAD_SEL3D_REGION};
        out->count = 1;
        out->multiple = 0;  // Clear residual multi-select (pickableSketches).
        out->selection_kind = RAD_SEL3D_REGION;
        out->action = RAD_ACT3D_SELECT_REGION;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    // 6. Normal smart pick: Pencil double tap on any part of a body selects the
    //    whole body (never toggles an already-selected edge off). When already
    //    in BODY selection mode, double-tapping a different body appends it
    //    (multi-body selection) and double-tapping an already-selected body in
    //    a multi-body set toggles it off; double-tapping the sole selected body
    //    stays idempotent against repeated double-taps.
    if (isDouble) {
        if (hit.kind == RAD_SEL3D_VERTEX || hit.kind == RAD_SEL3D_EDGE ||
            hit.kind == RAD_SEL3D_FACE || hit.kind == RAD_SEL3D_BODY) {
            const rad_selection3d_item bodyItem{hit.body, 0, RAD_SEL3D_BODY};
            bool allBodies = input->count > 0 && input->selection_kind == RAD_SEL3D_BODY;
            for (uint32_t i = 0; i < input->count && allBodies; ++i) {
                if (items[i].kind != RAD_SEL3D_BODY) allBodies = false;
            }
            if (allBodies) {
                if (input->count == 1 && items[0].body == hit.body) {
                    if (capacity < 1) return false;
                    outItems[0] = bodyItem;
                    out->count = 1;
                    out->multiple = 0;
                    out->selection_kind = RAD_SEL3D_BODY;
                    out->action = RAD_ACT3D_SELECT_BODY;
                    out->error = RAD_SEL3D_ERR_NONE;
                    return true;
                }
                uint32_t newCount = 0;
                bool removed = false;
                if (!toggleSelectionItems(items, input->count, true, RAD_SEL3D_BODY,
                                          bodyItem, outItems, capacity, &newCount,
                                          &removed))
                    return false;
                out->count = newCount;
                out->multiple = newCount > 1 ? 1u : 0u;
                out->selection_kind = newCount > 0 ? RAD_SEL3D_BODY : RAD_SEL3D_NONE;
                out->action = RAD_ACT3D_SELECT_BODY;
                out->error = RAD_SEL3D_ERR_NONE;
                return true;
            }
            if (capacity < 1) return false;
            outItems[0] = bodyItem;
            out->count = 1;
            out->multiple = 0;
            out->selection_kind = RAD_SEL3D_BODY;
            out->action = RAD_ACT3D_SELECT_BODY;
            out->error = RAD_SEL3D_ERR_NONE;
            return true;
        }
        fillKeepOutput(items, input, RAD_ACT3D_KEEP, RAD_SEL3D_ERR_NONE, outItems, out);
        return true;
    }

    // Normal smart single tap: universal same-kind multi-select and re-tap
    // deselect across EDGE, VERTEX, FACE, and BODY (switching kinds replaces
    // the previous set rather than mixing incompatible kinds).
    if (hit.kind == RAD_SEL3D_EDGE) {
        uint32_t newCount = 0;
        bool removed = false;
        bool allEdges = input->count > 0 && input->selection_kind == RAD_SEL3D_EDGE;
        for (uint32_t i = 0; i < input->count && allEdges; ++i) {
            if (items[i].kind != RAD_SEL3D_EDGE) allEdges = false;
        }
        if (!toggleSelectionItems(items, input->count, true, RAD_SEL3D_EDGE, hit,
                                  outItems, capacity, &newCount, &removed))
            return false;
        out->count = newCount;
        out->multiple = newCount > 0 ? 1u : 0u;
        out->selection_kind = newCount > 0 ? RAD_SEL3D_EDGE : RAD_SEL3D_NONE;
        out->action = allEdges ? RAD_ACT3D_TOGGLE : RAD_ACT3D_SELECT;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    if (hit.kind == RAD_SEL3D_VERTEX || hit.kind == RAD_SEL3D_FACE) {
        bool sameKind = input->count > 0 && input->selection_kind == hit.kind;
        for (uint32_t i = 0; i < input->count && sameKind; ++i) {
            if (items[i].kind != hit.kind) sameKind = false;
        }
        uint32_t newCount = 0;
        bool removed = false;
        if (!toggleSelectionItems(items, input->count, true, hit.kind, hit,
                                  outItems, capacity, &newCount, &removed))
            return false;
        out->count = newCount;
        out->multiple = (newCount > 1 || (input->multi_face && newCount > 0)) ? 1u : 0u;
        out->selection_kind = newCount > 0 ? hit.kind : RAD_SEL3D_NONE;
        out->action = sameKind ? RAD_ACT3D_TOGGLE : RAD_ACT3D_SELECT;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    if (hit.kind == RAD_SEL3D_BODY) {
        const rad_selection3d_item bodyItem{hit.body, 0, RAD_SEL3D_BODY};
        bool allBodies = input->count > 0 && input->selection_kind == RAD_SEL3D_BODY;
        for (uint32_t i = 0; i < input->count && allBodies; ++i) {
            if (items[i].kind != RAD_SEL3D_BODY) allBodies = false;
        }
        uint32_t newCount = 0;
        bool removed = false;
        if (!toggleSelectionItems(items, input->count, true, RAD_SEL3D_BODY,
                                  bodyItem, outItems, capacity, &newCount,
                                  &removed))
            return false;
        out->count = newCount;
        out->multiple = newCount > 1 ? 1u : 0u;
        out->selection_kind = newCount > 0 ? RAD_SEL3D_BODY : RAD_SEL3D_NONE;
        out->action = allBodies ? RAD_ACT3D_TOGGLE : RAD_ACT3D_SELECT;
        out->error = RAD_SEL3D_ERR_NONE;
        return true;
    }

    // REGION hits outside region_pick do not change geometry selection.
    fillKeepOutput(items, input, RAD_ACT3D_KEEP, RAD_SEL3D_ERR_NONE, outItems, out);
    return true;
}

} // namespace

extern "C" int rad_selection3d_apply_v2(const rad_selection3d_item* items,
                                        rad_selection3d_item* out_items,
                                        uint32_t capacity,
                                        const rad_selection3d_input* input,
                                        rad_selection3d_output* out) {
    try {
        return applySelectionV2(items, out_items, capacity, input, out) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}
