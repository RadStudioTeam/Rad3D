// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

extension PlateView {
    func announceSelection() {
        guard UIAccessibility.isVoiceOverRunning else { return }
        let sel = selection?.wrappedValue ?? Selection()
        let text = currentScene?.measurement(sel, digits: 1) ?? ""
        UIAccessibility.post(notification: .announcement, argument: text.isEmpty ? AppText.text("Selection cleared") : text)
    }

    /// Automatic local picking: a tap near a vertex picks the vertex, otherwise
    /// near an edge picks the edge, otherwise the face under the tap. There is
    /// no face/edge/vertex mode switch. A Pencil double tap selects the body.
    func smartPick(_ point: CGPoint, from viewpoint: Camera? = nil) -> (PickID, PickKind) {
        // Lazy queries avoid GPU readback of lower tiers after a hit.
        let hit = Selection.smartPriority(
            vertex: pick(point, edge: false, vertex: true, from: viewpoint, radiusPixels: 12),
            edge: pick(point, edge: true, from: viewpoint, radiusPixels: 10),
            face: pick(point, edge: false, from: viewpoint))
        return (hit?.id ?? .zero, hit?.kind ?? .face)
    }

    /// Resolved semantic hit passed to the shared v2 policy. `cKind` is the
    /// explicit RAD_SEL3D_* kind: blank iff `cKind == RAD_SEL3D_NONE` (never
    /// inferred from `id == .zero`, since body 0 and region profile 0 are valid).
    struct ResolvedHit {
        var id: PickID = .zero
        var cKind: UInt32 = RAD_SEL3D_NONE
        var region: (SketchSnapshot, Int, SketchUV)? = nil
        var plane: PlaneTarget? = nil
        var nonPlanarFace: Bool = false

        static var blank: ResolvedHit { ResolvedHit() }
        static func element(_ id: PickID, _ cKind: UInt32) -> ResolvedHit {
            ResolvedHit(id: id, cKind: cKind, region: nil, plane: nil, nonPlanarFace: false)
        }
    }

    func smartResolvedHit(at point: CGPoint) -> ResolvedHit {
        let sp = smartPick(point)
        guard sp.0.y != 0 else { return .blank }
        return ResolvedHit(id: sp.0, cKind: Selection.cKind(sp.1), region: nil)
    }

    /// Hit priority before policy: dedicated plane target -> dedicated edge
    /// tool edge/geometry -> projected closed region -> smart vertex/edge/face.
    /// Checking `hitSketchRegion` before `smartPick` ensures a tap inside a
    /// closed profile lying on a solid face picks the region, not the face.
    func resolveSelectionHit(at point: CGPoint, planePick: Bool, edgeTool: Bool,
                             regionPick: Bool) -> ResolvedHit {
        if planePick {
            switch planeHit(at: point) {
            case .target(.base(let index)):
                return ResolvedHit(id: PickID(0, UInt32(index + 1)), cKind: RAD_SEL3D_FACE,
                                   region: nil, plane: .base(index), nonPlanarFace: false)
            case .target(.face(let id)):
                return ResolvedHit(id: id, cKind: RAD_SEL3D_FACE,
                                   region: nil, plane: .face(id), nonPlanarFace: false)
            case .nonPlanarFace:
                return ResolvedHit(id: .zero, cKind: RAD_SEL3D_NONE,
                                   region: nil, plane: nil, nonPlanarFace: true)
            case .none:
                return .blank
            }
        }
        if edgeTool {
            let edge = pick(point, edge: true, radiusPixels: 10)
            if edge.y != 0 { return .element(edge, RAD_SEL3D_EDGE) }
            // Non-edge geometry is NOT blank: policy returns KEEP_TOOL_SELECTION
            // so a stray tap on a face/vertex keeps the tool and its edges.
            let vertex = pick(point, edge: false, vertex: true, radiusPixels: 12)
            if vertex.y != 0 { return .element(vertex, RAD_SEL3D_VERTEX) }
            let face = pick(point, edge: false)
            if face.y != 0 { return .element(face, RAD_SEL3D_FACE) }
            return .blank
        }
        if regionPick {
            if let region = hitSketchRegion(at: point) {
                let id = PickID(UInt32(bitPattern: region.0.id), UInt32(region.1))
                return ResolvedHit(id: id, cKind: RAD_SEL3D_REGION, region: region)
            }
            // Non-region geometry falls through to normal smart selection; a
            // visible sketch never swallows an outside face/edge/vertex tap.
            return smartResolvedHit(at: point)
        }
        return smartResolvedHit(at: point)
    }

    func normalizeClearedSelection(edgeTool: Bool) {
        guard let selection else { return }
        // Strict order: kind -> multiple -> ids.
        if edgeTool, selection.wrappedValue.kind != .edge {
            selection.wrappedValue.kind = .edge
        }
        selection.wrappedValue.multiple = false
        selection.wrappedValue.ids = []
    }

    func clearCrossBodyNoticeIfNeeded() {
        guard crossBodyNoticeActive else { return }
        crossBodyNoticeActive = false
        onSelectionNotice?(nil)
    }

    func lookupRegion(for id: PickID) -> (SketchSnapshot, Int, SketchUV)? {
        let sketchId = Int32(bitPattern: id.x)
        let profileIndex = Int(id.y)
        guard let sketch = sketchRegions.first(where: { $0.id == sketchId }),
              sketch.profiles.indices.contains(profileIndex) else { return nil }
        let uv = sketch.profiles[profileIndex].samplePoints.first ?? SketchUV(u: 0, v: 0)
        return (sketch, profileIndex, uv)
    }

    /// Shared semantic selection entry used by Pencil tap, Pencil double tap,
    /// finger tap, and self-checks. Resolves hits from the screen point and
    /// dispatches through `applyResolvedSelection` -> `Selection.applyPolicy`.
    @discardableResult
    func processSelectionEvent(at point: CGPoint, pointer: UInt32, event: UInt32) -> rad_selection3d_output? {
        guard selection != nil, dragging == nil else { return nil }
        let edgeTool = pickingEdges || dedicatedEdgeTool
        let planePick = pickSketchPlanes
        // Double tap always resolves and selects the whole body. Region
        // interception is only for ordinary single taps and explicit pair
        // picking, so a visible sketch can never steal a body double tap.
        let regionPick = !sketchRegions.isEmpty &&
            !(event == RAD_EVT3D_DOUBLE_TAP && !pickingPair)
        let isPen = pointer == RAD_POINTER3D_PEN

        if isPen, event == RAD_EVT3D_TAP, !planePick, !edgeTool {
            if let onMateFace {
                let face = pick(point, edge: false)
                if face.y != 0 {
                    onMateFace(face)
                    return nil
                }
            } else if let onMovePoint {
                onMovePoint(pick(point, edge: false, vertex: true, radiusPixels: 12))
                return nil
            }
        }

        let hit = resolveSelectionHit(at: point, planePick: planePick,
                                      edgeTool: edgeTool, regionPick: regionPick)
        // Handle-axis and mate-target modes only clear selection on blank; they
        // never convert an ordinary geometry tap into a new selection.
        if !planePick, (moveHandles != nil || onMateFace != nil), hit.cKind != RAD_SEL3D_NONE {
            return nil
        }
        return applyResolvedSelection(at: point, hit: hit, pointer: pointer, event: event,
                                      edgeTool: edgeTool, regionPick: regionPick, planePick: planePick)
    }

    /// Applies the shared v2 policy to an already-resolved hit and performs only
    /// the platform side effect named by `out.action`. Zero model writes, zero
    /// undo records, never creates/exits a sketch, never starts pull previews.
    @discardableResult
    func applyResolvedSelection(at point: CGPoint, hit: ResolvedHit,
                                pointer: UInt32, event: UInt32,
                                edgeTool: Bool, regionPick: Bool,
                                planePick: Bool) -> rad_selection3d_output? {
        guard let selection else { return nil }
        let multiFace = selection.wrappedValue.multiple && !edgeTool
        guard let out = selection.wrappedValue.applyPolicy(
            hitKind: hit.cKind, hitBody: hit.id.x, hitElement: hit.id.y,
            pointer: pointer, event: event,
            edgeTool: edgeTool, regionPick: regionPick, planePick: planePick,
            multiFace: multiFace
        ) else {
            // Policy returned 0: atomic no-op; leave selection, tools and hints alone.
            return nil
        }

        if pointer == RAD_POINTER3D_PEN, !planePick { hoverID = .zero }

        switch out.action {
        case RAD_ACT3D_CLEAR:
            // Selection and residual multiple flag clear, but edge/plane tools
            // and sketch mode are never exited by Viewport.
            hoverID = .zero
            normalizeClearedSelection(edgeTool: edgeTool)
            onClearSelection?()
            normalizeClearedSelection(edgeTool: edgeTool)
            if planePick {
                showPlaneHover(nil)
                if hit.nonPlanarFace {
                    planeNoticeActive = true
                    onSelectionNotice?(AppText.text("Select a planar body face or base plane; sketches cannot be created on curved surfaces"))
                } else if planeNoticeActive {
                    planeNoticeActive = false
                    onSelectionNotice?(nil)
                }
            }
            clearCrossBodyNoticeIfNeeded()
            setNeedsDisplay()

        case RAD_ACT3D_SELECT, RAD_ACT3D_TOGGLE, RAD_ACT3D_SELECT_BODY:
            clearCrossBodyNoticeIfNeeded()
            announceSelection()
            onSelectionChange?(selection.wrappedValue)
            setNeedsDisplay()

        case RAD_ACT3D_SELECT_REGION:
            clearCrossBodyNoticeIfNeeded()
            if let region = hit.region ?? lookupRegion(for: hit.id) {
                onRegionTap?(region.0, region.1, region.2)
            }
            setNeedsDisplay()

        case RAD_ACT3D_REJECT_CROSS_BODY:
            crossBodyNoticeActive = true
            onInvalidEdgeBody?()
            onSelectionNotice?(Self.crossBodyMessage)
            setNeedsDisplay()

        case RAD_ACT3D_KEEP_TOOL_SELECTION:
            clearCrossBodyNoticeIfNeeded()
            if out.error == RAD_SEL3D_ERR_NONE {
                if planePick {
                    if planeNoticeActive {
                        planeNoticeActive = false
                        onSelectionNotice?(nil)
                    }
                    if let target = hit.plane {
                        chooseSketchPlane(target)
                    } else {
                        chooseSketchPlane(at: point)
                    }
                } else if regionPick, !edgeTool {
                    onRegionMiss?()
                }
            }
            setNeedsDisplay()

        case RAD_ACT3D_IGNORE_FINGER, RAD_ACT3D_IGNORE_DOUBLE, RAD_ACT3D_KEEP:
            // Selection, tools and modes unchanged.
            break

        default:
            break
        }
        return out
    }

    @objc func clearIfBlank(_ tap: UITapGestureRecognizer) {
        guard tap.state == .ended else { return }
        handleDirectTap(at: tap.location(in: self))
    }

    /// Finger tap path: plane selection step accepts finger taps on dedicated
    /// plane targets; outside that step policy ignores finger-on-geometry and
    /// clears only on blank. `onMovePoint` / move knobs stay Pencil/drag owned.
    func handleDirectTap(at point: CGPoint) {
        guard dragging == nil, moveHandles?.hit(point) == nil else { return }
        if onMovePoint != nil, !pickSketchPlanes {
            // Still allow finger blank clear while a point-pick step is active.
            let blank = smartPick(point).0 == .zero
            guard blank else { return }
        }
        _ = processSelectionEvent(at: point, pointer: RAD_POINTER3D_FINGER, event: RAD_EVT3D_TAP)
    }

    func chooseSketchPlane(_ target: PlaneTarget) {
        showPlaneHover(nil)
        switch target {
        case .base(let index): onSketchPlane?(index)
        case .face(let id): onSketchFace?(id)
        }
    }

    func chooseSketchPlane(at point: CGPoint) {
        let target = planeTarget(at: point)
        showPlaneHover(nil)
        // Policy keeps geometry selection unchanged during plane_pick; only the
        // dedicated plane callbacks advance the plane-pick step.
        guard let target else { return }
        chooseSketchPlane(target)
    }

    @objc func selectAtTap(_ tap: UITapGestureRecognizer) {
        guard tap.state == .ended else { return }
        handlePencilTap(at: tap.location(in: self))
    }

    func handlePencilTap(at point: CGPoint) {
        guard dragging == nil else { return }
        if let onRepairTap { onRepairTap(point); return }
        _ = processSelectionEvent(at: point, pointer: RAD_POINTER3D_PEN, event: RAD_EVT3D_TAP)
    }

    @objc func selectBodyAtDoubleTap(_ gesture: UITapGestureRecognizer) {
        guard onRepairTap == nil, moveHandles == nil, dragging == nil, gesture.state == .ended else { return }
        // Always dispatch DOUBLE_TAP to policy; never degrade into a single-tap
        // toggle in edge tools, plane pick, region pick or preview modes.
        _ = processSelectionEvent(at: gesture.location(in: self),
                                  pointer: RAD_POINTER3D_PEN, event: RAD_EVT3D_DOUBLE_TAP)
    }
}
