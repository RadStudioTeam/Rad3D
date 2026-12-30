// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/solid_interaction.h>

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void testSelectionTap() {
    std::vector<rad_ref3d> items(4);
    uint32_t count = 0;
    count = rad_selection3d_tap_v1(items.data(), count, 4, 1, 2, 1);
    check(count == 1 && items[0].body == 1 && items[0].element == 2, "first tap");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 3, 4, 1);
    check(count == 2 && items[1].body == 3 && items[1].element == 4, "append tap");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 1, 2, 1);
    check(count == 1 && items[0].body == 3 && items[0].element == 4, "remove preserves order");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 0, 0, 1);
    check(count == 0, "empty tap clears");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 5, 6, 0);
    check(count == 1 && items[0].body == 5, "single replace");
    count = rad_selection3d_tap_v1(items.data(), count, 4, 7, 8, 0);
    check(count == 1 && items[0].body == 7 && items[0].element == 8, "single replacement");
    // Capacity full leaves list unchanged.
    count = rad_selection3d_tap_v1(items.data(), count, 1, 9, 10, 1);
    check(count == 1 && items[0].body == 7, "capacity full");
}

void testNearestPick() {
    constexpr uint32_t side = 5, radius = 2;
    std::array<uint32_t, side * side * 2> samples{};
    auto put = [&](uint32_t x, uint32_t y, uint32_t body, uint32_t element) {
        const uint32_t i = y * side + x;
        samples[i * 2] = body;
        samples[i * 2 + 1] = element;
    };
    put(0, 0, 9, 9);   // low distance index but 8 px away
    put(2, 2, 1, 10);  // centre, distance 0
    put(3, 2, 2, 20);  // 1 px right
    rad_ref3d out{};
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 1 && out.element == 10,
          "nearest sample");
    samples[(2 * side + 2) * 2 + 1] = 0;  // clear the centre
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 2 && out.element == 20,
          "nearest after clear");
    // Equal-distance candidates keep the first in row-major scan order.
    std::array<uint32_t, side * side * 2> tie{};
    tie[(0 * side + 2) * 2] = 4;
    tie[(0 * side + 2) * 2 + 1] = 1;
    tie[(2 * side + 0) * 2] = 5;
    tie[(2 * side + 0) * 2 + 1] = 2;
    check(rad_pick3d_nearest_v1(tie.data(), side, radius, &out) == 1 &&
              out.body == 4 && out.element == 1,
          "tie scan order");
    std::array<uint32_t, side * side * 2> empty{};
    check(rad_pick3d_nearest_v1(empty.data(), side, radius, &out) == 0 &&
              out.body == 0 && out.element == 0,
          "empty crop");
    check(rad_pick3d_nearest_v1(samples.data(), 4, radius, &out) == 0,
          "wrong crop side");
    check(rad_pick3d_nearest_v1(nullptr, side, radius, &out) == 0,
          "null samples");
}

void testFaceDrag() {
    rad_face_drag drag{};
    // Looking straight at a top face: no projected direction, screen-down.
    check(rad_face_drag_init_v1(&drag, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 100, 100, 10) == 1,
          "face drag init");
    check(drag.front_facing == 1, "top face should be front facing");
    const double unit = 0.415 * 100.0 / 10.0;  // 4.15 px/mm
    check(std::abs(rad_face_drag_distance_v1(drag, 0, -unit * 5) - 5) < 1e-9,
          "top face +5");
    check(std::abs(rad_face_drag_distance_v1(drag, 0, unit * 5) + 5) < 1e-9,
          "top face -5");
    check(rad_face_drag_distance_v1(drag, 0, -2) == 0, "below 3 px threshold");
    check(std::abs(rad_face_drag_distance_v1(drag, 0, -unit * 5.01) - 5.0) < 1e-9,
          "rounding to 0.1 mm");

    // Side face with moved camera scale: projected normal is -X.
    check(rad_face_drag_init_v1(&drag, 1, 2, 0, 0, -1, 0, 0, 0, 0, 1.5, 100, 100, 10) == 1,
          "side face init");
    check(drag.front_facing == 0, "side face not front facing");
    check(drag.axis_x == -1 && drag.axis_y == 0, "side face axis");
    const double sideUnit = 0.415 * 100.0 / 10.0 * 1.5;  // 6.225 px/mm
    check(std::abs(rad_face_drag_distance_v1(drag, -sideUnit * 4, 0) - 4) < 1e-9,
          "side face 4 mm");
    check(rad_face_drag_distance_v1(drag, 0, sideUnit * 10) == 0,
          "perpendicular drag is zero");

    rad_face_drag bad{};
    check(rad_face_drag_init_v1(&bad, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 100, 100, 0) == 0,
          "zero radius rejected");
    check(rad_face_drag_init_v1(&bad, 1, 2, 0, 0, NAN, 0, 1, 0, 0, 1, 100, 100, 10) == 0,
          "NaN normal rejected");
    check(rad_face_drag_distance_v1({}, 0, -100) == 0, "invalid drag distance");
}

// --- v2 pure selection policy tests ----------------------------------------

constexpr uint32_t kPen = RAD_POINTER3D_PEN;
constexpr uint32_t kFinger = RAD_POINTER3D_FINGER;
constexpr uint32_t kTap = RAD_EVT3D_TAP;
constexpr uint32_t kDouble = RAD_EVT3D_DOUBLE_TAP;

rad_selection3d_item item(uint32_t body, uint32_t element, uint32_t kind) {
    return {body, element, kind};
}

bool sameItem(rad_selection3d_item a, rad_selection3d_item b) {
    return a.body == b.body && a.element == b.element && a.kind == b.kind;
}

void checkItems(const rad_selection3d_item* actual, uint32_t count,
                const std::vector<rad_selection3d_item>& expected,
                const char* what) {
    check(count == expected.size(), what);
    for (uint32_t i = 0; i < count; ++i) {
        check(sameItem(actual[i], expected[i]), what);
    }
}

struct ApplyOptions {
    uint32_t pointer = kPen;
    uint32_t event = kTap;
    uint32_t edge_tool = 0;
    uint32_t region_pick = 0;
    uint32_t plane_pick = 0;
    uint32_t multi_face = 0;
    uint32_t multiple = 0;
    uint32_t selection_kind = RAD_SEL3D_NONE;
};

ApplyOptions baseOptions(const std::vector<rad_selection3d_item>& items) {
    ApplyOptions o;
    o.multiple = 0;
    o.selection_kind = items.empty() ? RAD_SEL3D_NONE : items.front().kind;
    return o;
}

// Runs v2 with generous capacity and verifies global invariants on success.
rad_selection3d_output applyOk(const std::vector<rad_selection3d_item>& current,
                               rad_selection3d_item hit, const ApplyOptions& opt,
                               std::vector<rad_selection3d_item>& outItems,
                               uint32_t capacityOverride = 0) {
    rad_selection3d_input input{};
    input.hit = hit;
    input.pointer = opt.pointer;
    input.event = opt.event;
    input.edge_tool = opt.edge_tool;
    input.region_pick = opt.region_pick;
    input.plane_pick = opt.plane_pick;
    input.multi_face = opt.multi_face;
    input.multiple = opt.multiple;
    input.count = static_cast<uint32_t>(current.size());
    input.selection_kind = opt.selection_kind;

    uint32_t capacity = capacityOverride ? capacityOverride
                                         : std::max<uint32_t>(64, input.count + 16);
    check(capacity >= input.count, "test capacity >= input count");
    outItems.assign(capacity, item(0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu));
    rad_selection3d_output out{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u,
                               0x55555555u};
    const int rc = rad_selection3d_apply_v2(
        current.empty() ? nullptr : current.data(), outItems.data(), capacity,
        &input, &out);
    check(rc == 1, "v2 apply should succeed");
    check(out.count <= capacity, "out.count within capacity");
    check(out.multiple == 0 || out.multiple == 1, "out.multiple is 0 or 1");
    check(out.error == RAD_SEL3D_ERR_NONE || out.error == RAD_SEL3D_ERR_CROSS_BODY,
          "out.error is a defined code");
    if (out.count == 0) {
        check(out.selection_kind == RAD_SEL3D_NONE, "empty selection kind is NONE");
    } else if (out.action != RAD_ACT3D_KEEP &&
               out.action != RAD_ACT3D_KEEP_TOOL_SELECTION &&
               out.action != RAD_ACT3D_IGNORE_FINGER &&
               out.action != RAD_ACT3D_IGNORE_DOUBLE &&
               out.action != RAD_ACT3D_REJECT_CROSS_BODY) {
        for (uint32_t i = 0; i < out.count; ++i) {
            check(outItems[i].kind == out.selection_kind,
                  "selection array is homogeneous in kind");
        }
    }
    outItems.resize(out.count);
    return out;
}

rad_selection3d_output step(std::vector<rad_selection3d_item>& state,
                            uint32_t& multiple, rad_selection3d_item hit,
                            const ApplyOptions& opt) {
    ApplyOptions o = opt;
    o.multiple = multiple;
    o.selection_kind = state.empty() ? RAD_SEL3D_NONE : state.front().kind;
    std::vector<rad_selection3d_item> next;
    const rad_selection3d_output out = applyOk(state, hit, o, next);
    state = next;
    multiple = out.multiple;
    return out;
}

void testUpstreamNearestPriorityUnchanged() {
    // rad_pick3d_nearest_v1: strictly nearest wins even from a later scan slot,
    // and body==0 is valid as long as element != 0 (only element==0 is skipped).
    constexpr uint32_t side = 5, radius = 2;
    std::array<uint32_t, side * side * 2> samples{};
    auto put = [&](uint32_t x, uint32_t y, uint32_t body, uint32_t element) {
        const uint32_t i = y * side + x;
        samples[i * 2] = body;
        samples[i * 2 + 1] = element;
    };
    put(2, 0, 7, 70);  // distance 4 (up), earlier in row-major
    put(0, 2, 8, 80);  // distance 4 (left), later in row-major -> tie keeps first
    rad_ref3d out{};
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 7 && out.element == 70,
          "equidistant tie keeps row-major order");
    put(1, 2, 0, 5);   // distance 1 (left-adjacent), body 0 with non-zero element
    check(rad_pick3d_nearest_v1(samples.data(), side, radius, &out) == 1 &&
              out.body == 0 && out.element == 5,
          "strictly closer later sample wins and body 0 is not skipped");

    // Upstream smartPick order VERTEX(12pt) > EDGE(10pt) > FACE resolves one hit;
    // v2 acts on that resolved kind (VERTEX near an edge yields VERTEX selection).
    std::vector<rad_selection3d_item> sel;
    uint32_t multiple = 0;
    ApplyOptions opt = baseOptions(sel);
    auto res = step(sel, multiple, item(1, 31, RAD_SEL3D_VERTEX), opt);
    check(res.action == RAD_ACT3D_SELECT && sel.size() == 1 &&
              sel[0].kind == RAD_SEL3D_VERTEX,
          "resolved vertex hit selects vertex even near edge");
    res = step(sel, multiple, item(1, 12, RAD_SEL3D_EDGE), opt);
    check(res.selection_kind == RAD_SEL3D_EDGE && sel.size() == 1 &&
              sel[0].kind == RAD_SEL3D_EDGE,
          "resolved edge hit selects edge");
    res = step(sel, multiple, item(1, 4, RAD_SEL3D_FACE), opt);
    check(res.selection_kind == RAD_SEL3D_FACE && sel.size() == 1 &&
              sel[0].kind == RAD_SEL3D_FACE,
          "resolved face hit replaces edge selection with face");
}

void testV2BlankAndFingerRules() {
    // Zero body/element values must never be mistaken for blank in v2.
    {
        std::vector<rad_selection3d_item> outItems;
        ApplyOptions opt;
        opt.selection_kind = RAD_SEL3D_NONE;
        auto out = applyOk({}, item(0, 0, RAD_SEL3D_FACE), opt, outItems);
        check(out.action == RAD_ACT3D_SELECT && out.count == 1 &&
                  sameItem(outItems[0], item(0, 0, RAD_SEL3D_FACE)),
              "body=0 element=0 FACE is a real hit, not blank");
        out = applyOk({}, item(0, 0, RAD_SEL3D_EDGE), opt, outItems);
        check(out.count == 1 && outItems[0].kind == RAD_SEL3D_EDGE,
              "body=0 element=0 EDGE is a real hit");
        out = applyOk({}, item(0, 0, RAD_SEL3D_BODY), opt, outItems);
        check(out.count == 1 && outItems[0].kind == RAD_SEL3D_BODY,
              "body=0 element=0 BODY is a real hit");
        ApplyOptions regionOpt;
        regionOpt.region_pick = 1;
        regionOpt.multiple = 1;
        out = applyOk({}, item(0, 0, RAD_SEL3D_REGION), regionOpt, outItems);
        check(out.action == RAD_ACT3D_SELECT_REGION && out.count == 1 &&
                  out.selection_kind == RAD_SEL3D_REGION && out.multiple == 0 &&
                  sameItem(outItems[0], item(0, 0, RAD_SEL3D_REGION)),
              "body=0 element=0 REGION index 0 is a valid region, not blank");
    }

    // Blank clears for pen and finger, single and double tap, and ignores
    // body/element payloads on a NONE hit. Residual multiple always resets to 0.
    for (uint32_t pointer : {kPen, kFinger}) {
        for (uint32_t event : {kTap, kDouble}) {
            for (uint32_t mode = 0; mode < 4; ++mode) {
                ApplyOptions opt;
                opt.pointer = pointer;
                opt.event = event;
                opt.edge_tool = (mode == 0) ? 1 : 0;
                opt.region_pick = (mode == 1) ? 1 : 0;
                opt.plane_pick = (mode == 2) ? 1 : 0;
                opt.multi_face = (mode == 3) ? 1 : 0;
                opt.multiple = 1;
                opt.selection_kind = RAD_SEL3D_EDGE;
                const std::vector<rad_selection3d_item> current = {
                    item(1, 11, RAD_SEL3D_EDGE), item(1, 12, RAD_SEL3D_EDGE)};
                std::vector<rad_selection3d_item> outItems;
                const rad_selection3d_output out = applyOk(
                    current, item(987, 654, RAD_SEL3D_NONE), opt, outItems);
                check(out.action == RAD_ACT3D_CLEAR && out.count == 0 &&
                          outItems.empty() && out.multiple == 0 &&
                          out.selection_kind == RAD_SEL3D_NONE && out.error == 0,
                      "blank tap/double by pen/finger in any mode clears selection & multiple");
            }
        }
    }

    // Dedicated edge tool after a blank clear: edges cleared, tool stays, and
    // next edge tap with multiple==0 still force-accumulates.
    {
        ApplyOptions opt;
        opt.edge_tool = 1;
        opt.multiple = 0;
        opt.selection_kind = RAD_SEL3D_NONE;
        std::vector<rad_selection3d_item> outItems;
        auto out = applyOk({}, item(1, 10, RAD_SEL3D_EDGE), opt, outItems);
        check(out.count == 1 && out.multiple == 1 &&
              outItems[0].kind == RAD_SEL3D_EDGE,
              "edge_tool edge tap after blank clear still appends");
    }

    // Finger on non-blank geometry outside plane_pick never changes selection
    // or modes, even with residual multiple == 1 (or 0).
    const std::vector<rad_selection3d_item> seed = {
        item(3, 10, RAD_SEL3D_EDGE), item(3, 11, RAD_SEL3D_EDGE)};
    for (uint32_t event : {kTap, kDouble}) {
        for (uint32_t residualMultiple : {0u, 1u}) {
            for (uint32_t hitKind : {RAD_SEL3D_VERTEX, RAD_SEL3D_EDGE, RAD_SEL3D_FACE,
                                    RAD_SEL3D_BODY, RAD_SEL3D_REGION}) {
                ApplyOptions opt;
                opt.pointer = kFinger;
                opt.event = event;
                opt.multiple = residualMultiple;
                opt.selection_kind = RAD_SEL3D_EDGE;
                opt.edge_tool = (hitKind == RAD_SEL3D_EDGE) ? 1u : 0u;
                opt.region_pick = (hitKind == RAD_SEL3D_REGION) ? 1u : 0u;
                std::vector<rad_selection3d_item> outItems;
                const rad_selection3d_output out = applyOk(
                    seed, item(3, 12, hitKind), opt, outItems);
                check(out.action == RAD_ACT3D_IGNORE_FINGER && out.error == 0 &&
                          out.multiple == residualMultiple &&
                          out.count == seed.size(),
                      "finger on geometry returns IGNORE_FINGER and keeps modes");
                checkItems(outItems.data(), out.count, seed,
                           "finger on geometry copies input items unchanged");
            }
        }
    }

    // plane_pick == 1 allows finger and pen on plane targets and hands the
    // target to the platform callback without altering selection here.
    for (uint32_t pointer : {kFinger, kPen}) {
        ApplyOptions opt;
        opt.pointer = pointer;
        opt.plane_pick = 1;
        opt.multiple = 1;
        opt.selection_kind = RAD_SEL3D_FACE;
        const std::vector<rad_selection3d_item> current = {
            item(2, 5, RAD_SEL3D_FACE)};
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            current, item(2, 6, RAD_SEL3D_FACE), opt, outItems);
        check(out.action == RAD_ACT3D_KEEP_TOOL_SELECTION && out.error == 0 &&
                  out.multiple == 1 && out.count == 1,
              "plane_pick keeps modes and selection");
        checkItems(outItems.data(), out.count, current,
                   "plane_pick non-blank keeps selection and returns KEEP_TOOL_SELECTION");
    }
    {
        // Null items pointer with count == 0 is legal.
        rad_selection3d_item outBuf[4]{};
        rad_selection3d_input input{};
        input.hit = item(1, 2, RAD_SEL3D_FACE);
        input.pointer = kFinger;
        input.event = kTap;
        input.plane_pick = 1;
        rad_selection3d_output out{};
        check(rad_selection3d_apply_v2(nullptr, outBuf, 4, &input, &out) == 1 &&
                  out.action == RAD_ACT3D_KEEP_TOOL_SELECTION && out.count == 0,
              "null items with count 0 accepted");
    }
}

void testV2SmartPickAndDoubleTap() {
    std::vector<rad_selection3d_item> sel;
    uint32_t multiple = 0;
    ApplyOptions opt;  // Pencil single tap, all special flags 0.

    // Vertex -> edge -> face priority semantics and kind exclusivity.
    step(sel, multiple, item(1, 101, RAD_SEL3D_FACE), opt);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_FACE && multiple == 0,
          "single face tap");
    step(sel, multiple, item(1, 55, RAD_SEL3D_VERTEX), opt);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_VERTEX && multiple == 0,
          "vertex replaces face");
    step(sel, multiple, item(1, 10, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_EDGE,
          "edge replaces vertex (no mixed kinds)");
    step(sel, multiple, item(1, 11, RAD_SEL3D_EDGE), opt);
    step(sel, multiple, item(1, 12, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 3 && multiple == 1 && sel[0].element == 10 &&
              sel[1].element == 11 && sel[2].element == 12,
          "four-edge style continuous edge append in first-tap order");
    step(sel, multiple, item(1, 11, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 2 && sel[0].element == 10 && sel[1].element == 12,
          "re-tap selected edge removes it and keeps order");
    // Switching edge -> face never mixes the old edges with the new face.
    step(sel, multiple, item(1, 102, RAD_SEL3D_FACE), opt);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_FACE &&
              sel[0].element == 102 && multiple == 0,
          "face after edges replaces whole edge set");
    // Universal default multi-select + re-tap deselect for faces without a toggle.
    step(sel, multiple, item(1, 103, RAD_SEL3D_FACE), opt);
    check(sel.size() == 2 && sel[0].element == 102 && sel[1].element == 103 &&
              multiple == 1,
          "second face tap appends to face selection by default");
    step(sel, multiple, item(1, 102, RAD_SEL3D_FACE), opt);
    check(sel.size() == 1 && sel[0].element == 103 && multiple == 0,
          "re-tapping selected face deselects it");
    step(sel, multiple, item(1, 103, RAD_SEL3D_FACE), opt);
    check(sel.empty() && multiple == 0,
          "re-tapping last selected face clears selection");
    step(sel, multiple, item(1, 13, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_EDGE,
          "edge after cleared face selects edge");
    // Toggling the last edge off normalizes multiple and selection_kind.
    step(sel, multiple, item(1, 13, RAD_SEL3D_EDGE), opt);
    check(sel.empty() && multiple == 0,
          "toggling last edge off clears selection and multiple");

    // Universal default multi-select + re-tap deselect for vertices and bodies.
    step(sel, multiple, item(1, 501, RAD_SEL3D_VERTEX), opt);
    step(sel, multiple, item(1, 502, RAD_SEL3D_VERTEX), opt);
    check(sel.size() == 2 && sel[0].kind == RAD_SEL3D_VERTEX && multiple == 1,
          "vertices multi-select by default");
    step(sel, multiple, item(1, 501, RAD_SEL3D_VERTEX), opt);
    check(sel.size() == 1 && sel[0].element == 502 && multiple == 0,
          "re-tapping selected vertex deselects it");
    step(sel, multiple, item(1, 0, RAD_SEL3D_BODY), opt);
    step(sel, multiple, item(2, 0, RAD_SEL3D_BODY), opt);
    check(sel.size() == 2 && sel[0].kind == RAD_SEL3D_BODY && multiple == 1,
          "bodies multi-select by default");
    step(sel, multiple, item(1, 0, RAD_SEL3D_BODY), opt);
    check(sel.size() == 1 && sel[0].body == 2 && multiple == 0,
          "re-tapping selected body deselects it");
    sel.clear();
    multiple = 0;

    // Explicit multi_face toggle: face/vertex distance measurement multi-select.
    ApplyOptions multi = opt;
    multi.multi_face = 1;
    sel.clear();
    multiple = 1;
    step(sel, multiple, item(1, 201, RAD_SEL3D_FACE), multi);
    step(sel, multiple, item(1, 202, RAD_SEL3D_FACE), multi);
    check(sel.size() == 2 && sel[0].element == 201 && sel[1].element == 202 &&
              multiple == 1,
          "multi_face=1 face taps accumulate for measurement");
    step(sel, multiple, item(1, 201, RAD_SEL3D_FACE), multi);
    check(sel.size() == 1 && sel[0].element == 202,
          "multi_face=1 face re-tap toggles off one face");
    // Switching from multi-FACE to VERTEX replaces (never mixes FACE + VERTEX).
    step(sel, multiple, item(1, 301, RAD_SEL3D_VERTEX), multi);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_VERTEX &&
              sel[0].element == 301,
          "switching multi_face type replaces selection");
    step(sel, multiple, item(1, 302, RAD_SEL3D_VERTEX), multi);
    check(sel.size() == 2 && sel[0].kind == RAD_SEL3D_VERTEX &&
              sel[1].kind == RAD_SEL3D_VERTEX,
          "multi_face=1 vertex taps accumulate for two-point distance");
    // multi_face=1 with existing non-EDGE selection and an EDGE hit replaces
    // with a single edge rather than mixing.
    multi.multi_face = 0;
    step(sel, multiple, item(1, 105, RAD_SEL3D_FACE), opt);
    multi.multi_face = 1;
    step(sel, multiple, item(1, 14, RAD_SEL3D_EDGE), multi);
    check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_EDGE &&
              sel[0].element == 14,
          "multi_face=1 EDGE tap over FACE replaces with single edge");
    step(sel, multiple, item(1, 15, RAD_SEL3D_EDGE), multi);
    check(sel.size() == 2 && sel[0].kind == RAD_SEL3D_EDGE &&
              sel[1].kind == RAD_SEL3D_EDGE,
          "multi_face=1 EDGE tap over EDGE still appends edges");

    // Pencil double tap on VERTEX / EDGE / FACE selects whole body and never
    // toggles an already-selected edge off.
    for (uint32_t hitKind : {RAD_SEL3D_VERTEX, RAD_SEL3D_EDGE, RAD_SEL3D_FACE}) {
        const std::vector<rad_selection3d_item> fourEdges = {
            item(5, 10, RAD_SEL3D_EDGE), item(5, 11, RAD_SEL3D_EDGE),
            item(5, 12, RAD_SEL3D_EDGE), item(5, 13, RAD_SEL3D_EDGE)};
        ApplyOptions dOpt;
        dOpt.event = kDouble;
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            fourEdges, item(5, 11, hitKind), dOpt, outItems);
        check(out.action == RAD_ACT3D_SELECT_BODY && out.count == 1 &&
                  out.multiple == 0 && out.selection_kind == RAD_SEL3D_BODY &&
                  out.error == 0 &&
                  sameItem(outItems[0], item(5, 0, RAD_SEL3D_BODY)),
              "double tap on selected edge/vertex/face selects body without toggling");
    }
    {
        // body == 0 whole-body selection.
        ApplyOptions dOpt;
        dOpt.event = kDouble;
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            {}, item(0, 77, RAD_SEL3D_EDGE), dOpt, outItems);
        check(out.action == RAD_ACT3D_SELECT_BODY && out.count == 1 &&
                  sameItem(outItems[0], item(0, 0, RAD_SEL3D_BODY)),
              "double tap on body 0 selects body 0");
    }

    // Sequence / idempotency combinations a UIKit wiring might produce.
    for (uint32_t hitKind : {RAD_SEL3D_EDGE, RAD_SEL3D_FACE, RAD_SEL3D_VERTEX}) {
        // (a) UIKit delivers double tap only -> whole body.
        sel.clear();
        multiple = 0;
        ApplyOptions dOpt;
        dOpt.event = kDouble;
        step(sel, multiple, item(2, 20, hitKind), dOpt);
        check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_BODY &&
                  sel[0].body == 2 && multiple == 0,
              "double-tap-only sequence selects body");

        // (b) One single tap leaks before the double tap -> still whole body.
        sel.clear();
        multiple = 0;
        ApplyOptions tOpt;
        step(sel, multiple, item(2, 20, hitKind), tOpt);
        step(sel, multiple, item(2, 20, hitKind), dOpt);
        check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_BODY &&
                  sel[0].body == 2 && multiple == 0,
              "single-then-double sequence ends as whole body");

        // (c) Two single taps then double tap -> two taps on the same element
        //     cancel by toggle, and the final double tap still deterministically
        //     selects the whole body.
        sel.clear();
        multiple = 0;
        step(sel, multiple, item(2, 20, hitKind), tOpt);
        step(sel, multiple, item(2, 20, hitKind), tOpt);
        check(sel.empty(), "two leaked single taps on same element cancel by toggle");
        step(sel, multiple, item(2, 20, hitKind), dOpt);
        check(sel.size() == 1 && sel[0].kind == RAD_SEL3D_BODY && multiple == 0,
              "two-taps-then-double still ends as whole body");
    }
}

void testV2EdgeToolRules() {
    ApplyOptions opt;
    opt.edge_tool = 1;
    opt.multiple = 0;  // External multiple stays 0: must NOT break edge append!

    std::vector<rad_selection3d_item> sel;
    uint32_t multiple = 0;
    step(sel, multiple, item(1, 10, RAD_SEL3D_EDGE), opt);
    step(sel, multiple, item(1, 11, RAD_SEL3D_EDGE), opt);
    step(sel, multiple, item(1, 12, RAD_SEL3D_EDGE), opt);
    step(sel, multiple, item(1, 13, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 4 && multiple == 1 &&
              sel[0].element == 10 && sel[1].element == 11 &&
              sel[2].element == 12 && sel[3].element == 13,
          "edge_tool force-accumulates edges even with external multiple=0");

    // Re-tap one selected edge removes only that edge.
    step(sel, multiple, item(1, 11, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 3 && sel[0].element == 10 && sel[1].element == 12 &&
              sel[2].element == 13,
          "edge_tool re-tap removes only that edge");
    // Re-add edge 11 to restore 4 edges (10, 12, 13, 11) then cross-body tests.
    step(sel, multiple, item(1, 14, RAD_SEL3D_EDGE), opt);
    check(sel.size() == 4, "edge_tool restored to 4 edges");

    // Mis-tap FACE / VERTEX / BODY keeps tool selection and edges unchanged.
    for (uint32_t kind : {RAD_SEL3D_FACE, RAD_SEL3D_VERTEX, RAD_SEL3D_BODY,
                         RAD_SEL3D_REGION}) {
        const std::vector<rad_selection3d_item> before = sel;
        uint32_t m = multiple;
        const rad_selection3d_output out =
            step(sel, m, item(1, 500 + kind, kind), opt);
        check(out.action == RAD_ACT3D_KEEP_TOOL_SELECTION && out.error == 0 &&
                  m == multiple,
              "edge_tool mis-tap non-edge keeps tool and multiple");
        checkItems(sel.data(), static_cast<uint32_t>(sel.size()), before,
                   "edge_tool mis-tap non-edge keeps all selected edges");
    }

    // Cross-body edge rejection preserves all 4 edges and sets error=1; the
    // very next valid same-body edge clears error back to 0 atomically.
    {
        const std::vector<rad_selection3d_item> before = sel;
        uint32_t m = multiple;
        const rad_selection3d_output out1 =
            step(sel, m, item(2, 99, RAD_SEL3D_EDGE), opt);
        check(out1.action == RAD_ACT3D_REJECT_CROSS_BODY &&
                  out1.error == RAD_SEL3D_ERR_CROSS_BODY && m == multiple,
              "cross-body edge rejected with error=1");
        checkItems(sel.data(), static_cast<uint32_t>(sel.size()), before,
                   "cross-body edge rejection keeps original 4 edges");

        const rad_selection3d_output out2 =
            step(sel, m, item(1, 15, RAD_SEL3D_EDGE), opt);
        check(out2.action == RAD_ACT3D_TOGGLE && out2.error == RAD_SEL3D_ERR_NONE &&
              sel.size() == 5,
              "valid same-body edge after rejection clears error and appends");

        // Mis-tap face also leaves error=0 (per-event error, non-sticky).
        const rad_selection3d_output out3 =
            step(sel, m, item(1, 777, RAD_SEL3D_FACE), opt);
        check(out3.error == RAD_SEL3D_ERR_NONE &&
                  out3.action == RAD_ACT3D_KEEP_TOOL_SELECTION && sel.size() == 5,
              "non-edge mis-tap after valid edge has no stale error");
    }

    // Cross-body rejection also works with exact capacity == count (no append).
    {
        const std::vector<rad_selection3d_item> four = sel.size() >= 4
            ? std::vector<rad_selection3d_item>(sel.begin(), sel.begin() + 4)
            : sel;
        std::vector<rad_selection3d_item> outItems;
        ApplyOptions cross = opt;
        cross.multiple = 1;
        const rad_selection3d_output out = applyOk(
            four, item(99, 3, RAD_SEL3D_EDGE), cross, outItems,
            static_cast<uint32_t>(four.size()));
        check(out.action == RAD_ACT3D_REJECT_CROSS_BODY &&
                  out.error == RAD_SEL3D_ERR_CROSS_BODY,
              "cross-body reject at exact capacity returns cross-body action");
        checkItems(outItems.data(), out.count, four,
                   "cross-body reject at exact capacity keeps items");
    }

    // Double tap inside dedicated edge tool never selects body and never
    // toggles an already-selected edge off.
    for (uint32_t kind : {RAD_SEL3D_EDGE, RAD_SEL3D_FACE, RAD_SEL3D_VERTEX}) {
        const std::vector<rad_selection3d_item> before = sel;
        ApplyOptions dOpt = opt;
        dOpt.event = kDouble;
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            before, item(1, before[0].element, kind), dOpt, outItems);
        check(out.action == RAD_ACT3D_IGNORE_DOUBLE && out.error == 0 &&
                  out.count == before.size(),
              "edge_tool double tap returns IGNORE_DOUBLE");
        checkItems(outItems.data(), out.count, before,
                   "edge_tool double tap leaves selection unchanged");
    }
}

void testV2RegionPickRules() {
    ApplyOptions opt;
    opt.region_pick = 1;
    opt.multiple = 1;  // Residual multiple from earlier edge selection (A:1907).
    opt.selection_kind = RAD_SEL3D_EDGE;

    const std::vector<rad_selection3d_item> residual = {
        item(1, 10, RAD_SEL3D_EDGE), item(1, 11, RAD_SEL3D_EDGE)};
    for (uint32_t profile : {0u, 3u}) {
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            residual, item(77, profile, RAD_SEL3D_REGION), opt, outItems);
        check(out.action == RAD_ACT3D_SELECT_REGION && out.count == 1 &&
                  out.multiple == 0 && out.selection_kind == RAD_SEL3D_REGION &&
                  out.error == 0 &&
                  sameItem(outItems[0], item(77, profile, RAD_SEL3D_REGION)),
              "region_pick selects region and forces residual multiple to 0");
    }

    // A non-region hit while a region candidate exists still follows normal
    // vertex/edge/face selection; it must not be swallowed or clear the region
    // selection through KEEP_TOOL_SELECTION.
    ApplyOptions plain;
    plain.region_pick = 1;
    plain.selection_kind = RAD_SEL3D_NONE;
    for (uint32_t kind : {RAD_SEL3D_EDGE, RAD_SEL3D_FACE, RAD_SEL3D_VERTEX}) {
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            {}, item(1, 22, kind), plain, outItems);
        check(out.action == RAD_ACT3D_SELECT && out.error == 0 &&
                  out.count == 1 && out.selection_kind == kind &&
                  sameItem(outItems[0], item(1, 22, kind)),
              "region_pick non-region still performs normal smart selection");
    }

    // Double tap is body selection, never a region hit (Viewport also resolves
    // the underlying hit without region picking before calling this policy).
    for (uint32_t kind : {RAD_SEL3D_EDGE, RAD_SEL3D_FACE, RAD_SEL3D_VERTEX}) {
        ApplyOptions dbl = plain;
        dbl.event = kDouble;
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            {}, item(7, 22, kind), dbl, outItems);
        check(out.action == RAD_ACT3D_SELECT_BODY && out.error == 0 &&
                  out.count == 1 && out.selection_kind == RAD_SEL3D_BODY &&
                  sameItem(outItems[0], item(7, 0, RAD_SEL3D_BODY)),
              "region_pick double tap selects whole body instead of region");
    }
    {
        ApplyOptions dbl = plain;
        dbl.event = kDouble;
        std::vector<rad_selection3d_item> outItems;
        const rad_selection3d_output out = applyOk(
            {}, item(7, 0, RAD_SEL3D_REGION), dbl, outItems);
        check(out.action == RAD_ACT3D_KEEP && out.error == 0 && out.count == 0,
              "region_pick double tap does not select a REGION hit");
    }
}

void testV2CapacityInPlaceAndInvalidInputs() {
    const rad_selection3d_item sentinelItem = item(0xAAAAu, 0xBBBBu, 0xCCCCu);
    const rad_selection3d_output sentinelOut = {0xDEADu, 0xBEEFu, 0x1234u, 0x5678u, 0x9ABCu};

    auto expectReject = [&](const rad_selection3d_item* items,
                            const rad_selection3d_input* input,
                            uint32_t capacity, const char* what) {
        std::vector<rad_selection3d_item> buffer(std::max<uint32_t>(capacity, 8),
                                                 sentinelItem);
        rad_selection3d_output out = sentinelOut;
        const int rc = rad_selection3d_apply_v2(items, buffer.data(), capacity,
                                                input, &out);
        check(rc == 0, what);
        for (uint32_t i = 0; i < buffer.size(); ++i) {
            check(sameItem(buffer[i], sentinelItem), "out_items untouched on error");
        }
        check(out.count == sentinelOut.count && out.multiple == sentinelOut.multiple &&
                  out.selection_kind == sentinelOut.selection_kind &&
                  out.action == sentinelOut.action && out.error == sentinelOut.error,
              "out struct untouched on error");
    };

    rad_selection3d_item validItems[2] = {item(1, 10, RAD_SEL3D_EDGE),
                                          item(1, 11, RAD_SEL3D_EDGE)};
    rad_selection3d_input base{};
    base.hit = item(1, 12, RAD_SEL3D_EDGE);
    base.pointer = kPen;
    base.event = kTap;
    base.count = 2;
    base.selection_kind = RAD_SEL3D_EDGE;
    base.multiple = 1;

    // Null pointers.
    {
        rad_selection3d_item outBuf[4];
        rad_selection3d_output out = sentinelOut;
        check(rad_selection3d_apply_v2(validItems, nullptr, 4, &base, &out) == 0,
              "null out_items rejected");
        check(rad_selection3d_apply_v2(validItems, outBuf, 4, nullptr, &out) == 0,
              "null input rejected");
        check(rad_selection3d_apply_v2(validItems, outBuf, 4, &base, nullptr) == 0,
              "null out rejected");
        check(rad_selection3d_apply_v2(nullptr, outBuf, 4, &base, &out) == 0,
              "null items with count > 0 rejected");
        check(out.count == sentinelOut.count && out.error == sentinelOut.error,
              "out untouched for null argument errors");
    }

    // Count exceeding capacity, including huge count (never reads items).
    {
        rad_selection3d_input in = base;
        in.count = 3;
        expectReject(validItems, &in, 2, "count > capacity rejected");
        in.count = 0xFFFFFFFFu;
        expectReject(validItems, &in, 4, "huge count rejected before reading items");
    }

    // Capacity full on append: returns 0 and keeps caller array intact.
    expectReject(validItems, &base, 2, "edge append at full capacity rejected");
    {
        // Toggle-remove at full capacity still succeeds.
        rad_selection3d_input in = base;
        in.hit = item(1, 10, RAD_SEL3D_EDGE);
        rad_selection3d_item outBuf[2] = {sentinelItem, sentinelItem};
        rad_selection3d_output out{};
        check(rad_selection3d_apply_v2(validItems, outBuf, 2, &in, &out) == 1 &&
                  out.count == 1 && sameItem(outBuf[0], validItems[1]) &&
                  out.multiple == 1,
              "edge toggle-off works at exact capacity");
    }
    // capacity == 0 with single-item result rejected; with clear result returns 1
    // and writes 0 items.
    {
        rad_selection3d_input in = base;
        in.count = 0;
        in.hit = item(1, 5, RAD_SEL3D_FACE);
        expectReject(nullptr, &in, 0, "capacity 0 cannot hold single selected item");
        in.hit = item(0, 0, RAD_SEL3D_NONE);
        rad_selection3d_item outBuf[1] = {sentinelItem};
        rad_selection3d_output out{};
        check(rad_selection3d_apply_v2(nullptr, outBuf, 0, &in, &out) == 1 &&
                  out.count == 0 && out.action == RAD_ACT3D_CLEAR &&
                  sameItem(outBuf[0], sentinelItem),
              "blank clear succeeds with capacity 0 and writes no items");
    }

    // Invalid enum values and non-0/1 flags.
    for (uint32_t badPointer : {0u, 3u, 99u}) {
        rad_selection3d_input in = base;
        in.pointer = badPointer;
        expectReject(validItems, &in, 8, "invalid pointer enum rejected");
    }
    for (uint32_t badEvent : {0u, 3u, 99u}) {
        rad_selection3d_input in = base;
        in.event = badEvent;
        expectReject(validItems, &in, 8, "invalid event enum rejected");
    }
    for (int field = 0; field < 5; ++field) {
        rad_selection3d_input in = base;
        switch (field) {
            case 0: in.edge_tool = 2; break;
            case 1: in.region_pick = 2; break;
            case 2: in.plane_pick = 2; break;
            case 3: in.multi_face = 2; break;
            default: in.multiple = 2; break;
        }
        expectReject(validItems, &in, 8, "non-0/1 flag rejected");
    }
    for (uint32_t badKind : {6u, 42u, 0xFFFFFFFFu}) {
        rad_selection3d_input in = base;
        in.hit.kind = badKind;
        expectReject(validItems, &in, 8, "invalid hit.kind rejected");
        in = base;
        in.selection_kind = badKind;
        expectReject(validItems, &in, 8, "invalid input selection_kind rejected");
    }
    {
        // Invalid kind at the LAST input item proves all inputs are validated
        // before any output item is written.
        rad_selection3d_item badItems[2] = {item(1, 10, RAD_SEL3D_EDGE),
                                            item(1, 11, RAD_SEL3D_NONE)};
        rad_selection3d_input in = base;
        expectReject(badItems, &in, 8, "NONE kind inside stored items rejected");
        badItems[1].kind = 77u;
        expectReject(badItems, &in, 8, "unknown kind inside stored items rejected");
    }

    // multi_face append at full capacity rejected atomically.
    {
        rad_selection3d_item faces[2] = {item(1, 20, RAD_SEL3D_FACE),
                                         item(1, 21, RAD_SEL3D_FACE)};
        rad_selection3d_input in = base;
        in.hit = item(1, 22, RAD_SEL3D_FACE);
        in.multi_face = 1;
        in.selection_kind = RAD_SEL3D_FACE;
        expectReject(faces, &in, 2, "multi_face append at full capacity rejected");
    }

    // In-place execution (out_items == items) is safe for append, remove,
    // cross-body keep and failed-capacity atomicity.
    {
        rad_selection3d_item buf[8] = {item(1, 10, RAD_SEL3D_EDGE),
                                       item(1, 11, RAD_SEL3D_EDGE), {}, {}, {}, {}, {}, {}};
        rad_selection3d_input in = base;
        in.count = 2;
        in.hit = item(1, 12, RAD_SEL3D_EDGE);
        rad_selection3d_output out{};
        check(rad_selection3d_apply_v2(buf, buf, 8, &in, &out) == 1 && out.count == 3 &&
                  buf[0].element == 10 && buf[1].element == 11 && buf[2].element == 12,
              "in-place edge append");
        in.count = 3;
        in.hit = item(1, 11, RAD_SEL3D_EDGE);
        check(rad_selection3d_apply_v2(buf, buf, 8, &in, &out) == 1 && out.count == 2 &&
                  buf[0].element == 10 && buf[1].element == 12,
              "in-place edge removal shifts without clobbering unread items");
        in.count = 2;
        in.edge_tool = 1;
        in.hit = item(2, 50, RAD_SEL3D_EDGE);
        check(rad_selection3d_apply_v2(buf, buf, 8, &in, &out) == 1 && out.error == 1 &&
                  buf[0].element == 10 && buf[1].element == 12,
              "in-place cross-body rejection keeps items");
        in.edge_tool = 0;
        in.hit = item(1, 13, RAD_SEL3D_EDGE);
        check(rad_selection3d_apply_v2(buf, buf, 2, &in, &out) == 0 &&
                  buf[0].element == 10 && buf[1].element == 12 && buf[2].element == 12,
              "in-place full-capacity failure leaves buffer unchanged");
    }
}

} // namespace

int main() try {
    testSelectionTap();
    testNearestPick();
    testFaceDrag();
    std::cout << "PASS 3D selection policy\n";
    std::cout << "PASS push-pull projection and rounding\n";
    testUpstreamNearestPriorityUnchanged();
    testV2BlankAndFingerRules();
    testV2SmartPickAndDoubleTap();
    testV2EdgeToolRules();
    testV2RegionPickRules();
    testV2CapacityInPlaceAndInvalidInputs();
    std::cout << "PASS 3D selection v2 priority/blank/finger/smart-pick/double-tap\n";
    std::cout << "PASS 3D selection v2 edge-tool/cross-body/region/capacity/atomicity\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
