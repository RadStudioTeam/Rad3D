// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

struct Selection: Equatable {
    var kind: PickKind = .face {
        didSet {
            ids.removeAll()
            // Shapr3D-like edge picking: a second tap adds to the same edge set;
            // the explicit multi-select toggle can still turn it off. Explicit
            // multi-selection passed to init/measurement stays untouched.
            if kind == .edge {
                multiple = true
            } else if oldValue == .edge {
                multiple = false
            }
        }
    }
    var multiple = false {
        didSet { if !multiple { ids = Array(ids.suffix(1)) } }
    }
    var ids: [PickID] = []

    // PickKind raw values (face=0, edge=1, vertex=2, body=3) differ from the
    // RAD_SEL3D_* C ABI enums. Always convert explicitly with switch.
    static func cKind(_ kind: PickKind) -> UInt32 {
        switch kind {
        case .face: return RAD_SEL3D_FACE
        case .edge: return RAD_SEL3D_EDGE
        case .vertex: return RAD_SEL3D_VERTEX
        case .body: return RAD_SEL3D_BODY
        }
    }

    static func pickKind(forCKind cKind: UInt32) -> PickKind? {
        switch cKind {
        case RAD_SEL3D_FACE: return .face
        case RAD_SEL3D_EDGE: return .edge
        case RAD_SEL3D_VERTEX: return .vertex
        case RAD_SEL3D_BODY: return .body
        default: return nil // RAD_SEL3D_NONE and RAD_SEL3D_REGION have no PickKind.
        }
    }

    /// Single shared policy entry backed by core `rad_selection3d_apply_v2`.
    /// `hitKind` must be `RAD_SEL3D_NONE` only for a real blank-space miss
    /// (never inferred from `body == 0` or `element == 0`). Returns the policy
    /// output after applying it in strict `kind -> multiple -> ids` order, or
    /// `nil` when the C call fails (atomic: `self` is left untouched).
    mutating func applyPolicy(hitKind: UInt32, hitBody: UInt32 = 0, hitElement: UInt32 = 0,
                              pointer: UInt32, event: UInt32,
                              edgeTool: Bool = false, regionPick: Bool = false,
                              planePick: Bool = false, multiFace: Bool = false) -> rad_selection3d_output? {
        var input = rad_selection3d_input()
        input.hit.body = hitBody
        input.hit.element = hitElement
        input.hit.kind = hitKind
        input.pointer = pointer
        input.event = event
        input.edge_tool = edgeTool ? 1 : 0
        input.region_pick = regionPick ? 1 : 0
        input.plane_pick = planePick ? 1 : 0
        input.multi_face = multiFace ? 1 : 0
        input.multiple = multiple ? 1 : 0
        input.count = UInt32(ids.count)
        input.selection_kind = Selection.cKind(kind)

        let currentKind = Selection.cKind(kind)
        let itemKind = currentKind == RAD_SEL3D_REGION ? RAD_SEL3D_EDGE : currentKind
        let inItems = ids.map { rad_selection3d_item(body: $0.x, element: $0.y, kind: itemKind) }
        let capacity = max(UInt32(ids.count) + 64, 128)
        var outItems = [rad_selection3d_item](repeating: rad_selection3d_item(body: 0, element: 0, kind: 0),
                                              count: Int(capacity))
        var out = rad_selection3d_output()
        let ok: Int32 = inItems.withUnsafeBufferPointer { inBuffer in
            outItems.withUnsafeMutableBufferPointer { outBuffer in
                withUnsafePointer(to: &input) { inputPointer in
                    withUnsafeMutablePointer(to: &out) { outPointer in
                        rad_selection3d_apply_v2(inBuffer.baseAddress, outBuffer.baseAddress,
                                                 capacity, inputPointer, outPointer)
                    }
                }
            }
        }
        guard ok == 1 else { return nil }

        let nextKind: PickKind
        if let mapped = Selection.pickKind(forCKind: out.selection_kind) {
            nextKind = mapped
        } else if edgeTool {
            // Keep `.edge` alive on CLEAR/toggle-empty so external observers do
            // not drop the dedicated edge tool when kind leaves `.edge`.
            nextKind = .edge
        } else {
            nextKind = kind
        }
        if kind != nextKind { kind = nextKind }
        multiple = out.multiple != 0
        if out.selection_kind == RAD_SEL3D_REGION {
            // Region highlight is owned by the platform region callback, not by
            // solid subshape IDs in `selection.ids`.
            ids = []
        } else {
            ids = (0..<Int(out.count)).map { PickID(outItems[$0].body, outItems[$0].element) }
        }
        return out
    }

    mutating func tap(_ id: PickID) {
        if kind == .body {
            let body = PickID(id.x, 0)
            if multiple {
                if let i = ids.firstIndex(of: body) { ids.remove(at: i) } else { ids.append(body) }
            } else {
                ids = [body]
            }
            return
        }
        let capacity = UInt32(max(8, ids.count + 1))
        var items = ids.map { rad_ref3d(body:$0.x, element:$0.y) }
        items.append(contentsOf: repeatElement(rad_ref3d(body:0, element:0),
                                               count:Int(capacity) - items.count))
        let count = items.withUnsafeMutableBufferPointer { buffer in
            rad_selection3d_tap_v1(buffer.baseAddress, UInt32(ids.count), capacity,
                                   id.x, id.y, multiple ? 1 : 0)
        }
        ids = (0..<Int(count)).map { PickID(items[$0].body, items[$0].element) }
    }

    /// Pure smart-pick candidate priority: nearest vertex within its configured
    /// radius > nearest edge > face under the ray; all zero-elements is blank.
    /// GPU subshape IDs from `pick` have `element != 0` iff they hit.
    static func smartPriority(vertex: PickID, edge: @autoclosure () -> PickID, face: @autoclosure () -> PickID) -> (id: PickID, kind: PickKind, cKind: UInt32)? {
        if vertex.y != 0 { return (vertex, .vertex, RAD_SEL3D_VERTEX) }
        let edge = edge()
        if edge.y != 0 { return (edge, .edge, RAD_SEL3D_EDGE) }
        let face = face()
        if face.y != 0 { return (face, .face, RAD_SEL3D_FACE) }
        return nil
    }

    /// Legacy tuple wrapper sharing the v2 policy path. In this tuple API
    /// `.zero` is the historical "no hit" sentinel; product code with an
    /// explicit resolved kind calls `applyPolicy` directly instead.
    mutating func canvasTap(_ hit: (PickID, PickKind), pencil: Bool, twice: Bool = false) {
        let (id, target) = hit
        let hitKind = id == .zero ? RAD_SEL3D_NONE : Selection.cKind(target)
        _ = applyPolicy(hitKind: hitKind, hitBody: id.x, hitElement: id.y,
                        pointer: pencil ? RAD_POINTER3D_PEN : RAD_POINTER3D_FINGER,
                        event: twice ? RAD_EVT3D_DOUBLE_TAP : RAD_EVT3D_TAP,
                        edgeTool: false, regionPick: false, planePick: false,
                        multiFace: multiple)
    }

    mutating func selectBody(_ body: UInt32) {
        if kind != .body { kind = .body }
        multiple = false
        ids = [PickID(body, 0)]
    }
}

extension Selection {
    /// IDs handed to the viewport highlight shader. A whole-body selection is
    /// represented by one `(body, 0)` marker per body; expanding it into every
    /// face ID made each camera frame rebuild a huge GPU buffer and run a
    /// linear `containsID` scan per vertex/edge. The shader treats `element == 0`
    /// as a body wildcard for faces, so this stays O(1) per vertex.
    var highlightIDs: [PickID] {
        if kind == .body { return ids.map { PickID($0.x, 0) } }
        return ids
    }
}
