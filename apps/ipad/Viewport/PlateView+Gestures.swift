// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

extension PlateView {
    var cameraNavigating: Bool {
        [cameraPan, cameraPinch].contains { $0?.state == .began || $0?.state == .changed }
    }

    func bindInput(to snapshot: UUID?) {
        guard inputSnapshot != snapshot else { return }
        // Replacement must not replay the previous gesture into new bindings.
        cancelViewportInput(restore: false)
        inputSnapshot = snapshot
    }

    func cancelViewportInput(restore: Bool) {
        let pulling = dragging != nil
        let axis = axisDragStarted
        let knob = activeKnob
        viewportInput = ViewportInput()
        dragging = nil
        axisDragStarted = false
        activeKnob = nil
        extrudeDrag = nil
        guide.isHidden = true
        dimension.isHidden = true
        for case let gesture? in [facePan, extrudePan, blankPen, penTap, doubleTap, fingerTap, cameraPan, cameraPinch] where gesture.isEnabled {
            gesture.isEnabled = false
            gesture.isEnabled = true
        }
        dragTouches = 0
        cameraPan?.setTranslation(.zero, in: self)
        cameraPinch?.scale = 1
        guard restore else { return }
        if pulling { onPull?(nil, true) }
        if axis {
            if let knob { onMoveAxis?(knob.index, 0) }
            else { onExtrudeCancel?() }
        }
    }

    var isPencilModelDragActive: Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude.state == .began || extrude.state == .changed { return true }
        if activeKnob != nil, extrudeDrag != nil { return true }
        return false
    }

    func isOtherModelDragActive(than recognizer: UIGestureRecognizer) -> Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan !== recognizer, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude !== recognizer, extrude.state == .began || extrude.state == .changed { return true }
        return false
    }
    func require(_ gesture: UIGestureRecognizer, toFail other: UIGestureRecognizer,
                         name: String, otherName: String) {
        gesture.require(toFail: other)
        failureRequirements.append((from: name, to: otherName))
    }

    /// Apple Pencil double-tap protection window: a second pen contact within
    /// 0.35 s and 24 pt of a light (non-dragging) pen tap is a double tap, never a
    /// fresh pull-drag start.
    func isInDoubleTapWindow(at location: CGPoint) -> Bool {
        viewportInput.protectsTap(at: location, time: CACurrentMediaTime())
    }

    func isNavigationGesture(_ gesture: UIGestureRecognizer) -> Bool {
        gesture === cameraPan || gesture === cameraPinch || gesture === fingerTap
    }

    func canBeginGesture(_ gestureRecognizer: UIGestureRecognizer, navigating: Bool) -> Bool {
        if !isNavigationGesture(gestureRecognizer), navigating { return false }
        if gestureRecognizer === fingerTap { return !isPencilModelDragActive && !viewportInput.tracking }
        if gestureRecognizer === facePan {
            guard allowPull, selection?.wrappedValue.kind == .face,
                  selection?.wrappedValue.multiple == false,
                  !isOtherModelDragActive(than: gestureRecognizer),
                  !isInDoubleTapWindow(at: penDown) else { return false }
            return true
        }
        if gestureRecognizer === extrudePan {
            return !isOtherModelDragActive(than: gestureRecognizer)
        }
        if gestureRecognizer === cameraPan || gestureRecognizer === cameraPinch {
            return !isPencilModelDragActive && !viewportInput.tracking
        }
        if gestureRecognizer === blankPen {
            // Even explicit opt-in never hijacks regions, handles or solid geometry.
            let start = gestureRecognizer.location(in: self)
            guard allowsBlankWorldPenSketch, moveHandles == nil,
                  hitSketchRegion(at: start) == nil,
                  smartPick(start).0.y == 0 else { return false }
            return true
        }
        if gestureRecognizer === penTap || gestureRecognizer === doubleTap {
            return dragging == nil
        }
        return true
    }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldReceive touch: UITouch) -> Bool {
        if touch.type == .pencil && cameraNavigating { return false }
        if inspectOnly {
            if gestureRecognizer === cameraPan || gestureRecognizer === cameraPinch {
                return touch.type == .direct
            }
            return false
        }
        // Touch types are separated at recognizer admission (plus allowedTouchTypes)
        // rather than cached global state, so a prior Pencil stroke can never make
        // a later finger contact look like a Pencil.
        if gestureRecognizer === cameraPan || gestureRecognizer === cameraPinch ||
            gestureRecognizer === fingerTap {
            return touch.type == .direct
        }
        if gestureRecognizer === facePan {
            guard touch.type == .pencil, allowPull,
                  selection?.wrappedValue.kind == .face,
                  selection?.wrappedValue.multiple == false else { return false }
            penDown = touch.preciseLocation(in: self)
            return true
        }
        if gestureRecognizer === extrudePan {
            guard touch.type == .pencil, !isOtherModelDragActive(than: gestureRecognizer) else { return false }
            let extrudeDragStart = touch.preciseLocation(in: self)
            activeKnob = moveHandles?.hit(extrudeDragStart)
            extrudeDrag = nil
            if activeKnob != nil { return true }
            guard extrudeDragEnabled, let normal = extrudeNormal, let camera = camera?.wrappedValue else { return false }
            prepareExtrusion(at:extrudeDragStart,normal:normal,camera:camera)
            return true
        }
        if gestureRecognizer === penTap || gestureRecognizer === doubleTap ||
            gestureRecognizer === blankPen || gestureRecognizer === hoverGesture {
            return touch.type == .pencil
        }
        return true
    }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        // Model drags (face pull, extrude arrow, move knob) and Pencil taps never
        // share recognition with camera navigation or other model gestures.
        if isPencilModelDragActive { return false }
        if gestureRecognizer === cameraPan && other === cameraPinch { return true }
        if gestureRecognizer === cameraPinch && other === cameraPan { return true }
        return false
    }

    @objc func moveCamera(_ g: UIPanGestureRecognizer) {
        let fingers = g.numberOfTouches
        // Rebase when a finger joins or leaves so the centroid shift never rotates the model.
        defer {
            dragTouches = fingers
            g.setTranslation(.zero, in: self)
        }
        guard g.state == .changed, fingers == dragTouches,
              !isPencilModelDragActive, var c = camera?.wrappedValue else { return }
        c.drag(g.translation(in: self), fingers: fingers)
        camera?.wrappedValue = c
    }

    @objc func magnify(_ g: UIPinchGestureRecognizer) {
        guard !isPencilModelDragActive, g.numberOfTouches == 2, var c = camera?.wrappedValue, g.state == .changed else { g.scale = 1; return }
        let a = g.location(in: self)
        c.zoom(g.scale, around: CGSize(width: a.x - bounds.midX, height: a.y - bounds.midY))
        g.scale = 1
        camera?.wrappedValue = c
    }


    func prepareExtrusion(at origin:CGPoint,normal:SIMD3<Double>,camera:Camera) {
        extrudeDrag = FaceDrag(id:.zero,origin:origin,normal:normal,camera:camera,
                               viewport:bounds.size,radius:centerRadius.w)
    }

    @objc func dragExtrude(_ gesture: UIPanGestureRecognizer) {
        if gesture.state == .began { axisDragStarted = true }
        defer {
            if gesture.state == .ended || gesture.state == .cancelled || gesture.state == .failed {
                axisDragStarted = false
            }
        }
        if let knob = activeKnob {
            let offset = gesture.translation(in:self)
            let p = CGPoint(x:knob.drag.origin.x+offset.x, y:knob.drag.origin.y+offset.y)
            switch gesture.state {
            case .began:
                onMoveAxis?(knob.index, nil)
                fallthrough
            case .changed, .ended:
                onMoveAxis?(knob.index, knob.drag.gridDistance(to: p))
            case .cancelled, .failed:
                onMoveAxis?(knob.index, 0)
            default: break
            }
            if gesture.state == .ended || gesture.state == .cancelled || gesture.state == .failed {
                activeKnob = nil
            }
            return
        }
        guard let drag = extrudeDrag else { return }
        guard extrudeDragEnabled else { extrudeDrag = nil; return }
        switch gesture.state {
        case .began:
            onExtrudeDragStart?()
            fallthrough
        case .changed, .ended:
            onExtrudeDrag?(drag.gridDistance(to: gesture.location(in: self)))
            if gesture.state == .ended {
                extrudeDrag = nil
                onExtrudeDragEnd?()
            }
        case .cancelled, .failed:
            extrudeDrag = nil
            onExtrudeCancel?()
        default: break
        }
    }
}
