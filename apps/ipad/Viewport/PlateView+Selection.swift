import MetalKit
import SwiftUI
import simd

extension PlateView {
    /// View-ray helper matching the Metal orthographic camera: larger `viewZ`
    /// is closer to the eye.
    func viewRay(at point: CGPoint) -> (origin: SIMD3<Double>, towardEye: SIMD3<Double>)? {
        guard let camera = camera?.wrappedValue, centerRadius.w > 0,
              bounds.width > 0, bounds.height > 0 else { return nil }
        let center = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let radius = Double(centerRadius.w)
        let fit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(camera.scale)
        guard fit > 0 else { return nil }
        let nx = (Double(point.x) - Double(bounds.width) / 2 - Double(camera.offset.width)) / fit
        let viewY = -(Double(point.y) - Double(bounds.height) / 2 - Double(camera.offset.height)) / fit
        let a = Double(camera.yaw), b = Double(camera.tilt)
        let ca = cos(a), sa = sin(a), cb = cos(b), sb = sin(b)
        let xy0 = cb * viewY
        let pz0 = -sb * viewY
        let origin = center + radius * SIMD3<Double>(ca * nx + sa * xy0, -sa * nx + ca * xy0, pz0)
        let towardEye = radius * SIMD3<Double>(sa * sb, ca * sb, cb)
        return (origin, towardEye)
    }

    /// Hit-test the three origin construction planes (XY/XZ/YZ) used by the
    /// Sketch tool, returning both the plane index and its view-ray depth
    /// (`viewZ`, larger = closer to the eye) so solid planar faces can be
    /// depth-sorted against them accurately.
    func hitConstructionPlaneWithDepth(at point: CGPoint) -> (index: Int, viewZ: Double)? {
        guard let ray = viewRay(at: point) else { return nil }
        let radius = Double(centerRadius.w)
        let e = max(24.0, min(60.0, radius * 0.75))
        var hits: [(Int, Double)] = []
        // XY plane: world z = 0.
        if abs(ray.towardEye.z) > 1e-9 {
            let viewZ = -ray.origin.z / ray.towardEye.z
            let w = ray.origin + viewZ * ray.towardEye
            if abs(w.x) <= e, abs(w.y) <= e { hits.append((0, viewZ)) }
        }
        // XZ plane: world y = 0.
        if abs(ray.towardEye.y) > 1e-9 {
            let viewZ = -ray.origin.y / ray.towardEye.y
            let w = ray.origin + viewZ * ray.towardEye
            if abs(w.x) <= e, abs(w.z) <= e { hits.append((1, viewZ)) }
        }
        // YZ plane: world x = 0.
        if abs(ray.towardEye.x) > 1e-9 {
            let viewZ = -ray.origin.x / ray.towardEye.x
            let w = ray.origin + viewZ * ray.towardEye
            if abs(w.y) <= e, abs(w.z) <= e { hits.append((2, viewZ)) }
        }
        return hits.max(by: { $0.1 < $1.1 })
    }

    func hitConstructionPlane(at point: CGPoint) -> Int? {
        hitConstructionPlaneWithDepth(at: point)?.index
    }

    func prepareExtrusion(at origin:CGPoint,normal:SIMD3<Double>,camera:Camera) {
        extrudeDrag = FaceDrag(id:.zero,origin:origin,normal:normal,camera:camera,
                               viewport:bounds.size,radius:centerRadius.w)
    }

    @objc func dragExtrude(_ gesture: UIPanGestureRecognizer) {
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

    /// Hit-test closed sketch regions projected into the current 3D view.
    /// This is used after exiting a sketch on a solid: tapping the projected
    /// region selects that sketch/profile for extrusion/cut.
    func hitSketchRegion(at point: CGPoint) -> (SketchSnapshot, Int, SketchUV)? {
        guard !sketchRegions.isEmpty, let camera = camera?.wrappedValue,
              centerRadius.w > 0, bounds.width > 0, bounds.height > 0 else { return nil }
        let center = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let radius = Double(centerRadius.w)
        func project(_ world: SIMD3<Double>) -> CGPoint {
            let p = (world - center) / radius
            let a = Double(camera.yaw), b = Double(camera.tilt)
            let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
            let viewY = cos(b) * xy.y - sin(b) * p.z
            let fit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(camera.scale)
            return CGPoint(x: bounds.width / 2 + camera.offset.width + CGFloat(xy.x * fit),
                           y: bounds.height / 2 + camera.offset.height - CGFloat(viewY * fit))
        }
        if let section = sweepSection {
            // Screen distance works even when the path plane is viewed edge-on.
            var best: CGFloat = 12
            var nearest: (SketchSnapshot,Int,SketchUV)?
            let scale = 0.415 * Double(min(bounds.width,bounds.height)) * Double(camera.scale) / radius
            for sketch in sketchRegions where sketch.visible && sketch.id != section.sketchID {
                for (index,profile) in sketch.profiles.enumerated() where !profile.isEmpty && !profile.isConstruction {
                    var samples = profile.displayPoints(pointsPerMM:scale)
                    if profile.isCircle || profile.ellipse != nil, let first = samples.first { samples.append(first) }
                    for (a,b) in zip(samples,samples.dropFirst()) {
                        let p = project(sketch.plane.world(a)), q = project(sketch.plane.world(b))
                        let dx = q.x-p.x, dy = q.y-p.y
                        let t = max(0,min(1,((point.x-p.x)*dx+(point.y-p.y)*dy)/max(1e-12,dx*dx+dy*dy)))
                        let distance = hypot(point.x-p.x-t*dx,point.y-p.y-t*dy)
                        if distance < best {
                            best = distance
                            nearest = (sketch,index,SketchUV(u:a.u+Double(t)*(b.u-a.u),v:a.v+Double(t)*(b.v-a.v)))
                        }
                    }
                }
            }
            if let nearest { return nearest }
        }
        // Compare the actual intersections along the view ray, not plane origins.
        let yaw = Double(camera.yaw), tilt = Double(camera.tilt)
        let towardEye = SIMD3(sin(yaw)*sin(tilt),cos(yaw)*sin(tilt),cos(tilt))
        var bestDepth = -Double.infinity
        var bestArea = Double.infinity
        var hit: (SketchSnapshot,Int,SketchUV)?
        for sketch in sketchRegions where sketch.visible {
            let plane = sketch.plane
            let origin = project(plane.originSIMD)
            let u = project(plane.originSIMD+plane.rightSIMD)
            let v = project(plane.originSIMD+plane.upSIMD)
            let ux = u.x-origin.x, uy = u.y-origin.y
            let vx = v.x-origin.x, vy = v.y-origin.y
            let det = ux*vy-uy*vx
            guard abs(det) > 1e-10 else { continue }
            let x = point.x-origin.x, y = point.y-origin.y
            let uv = SketchUV(u:(x*vy-y*vx)/det,v:(y*ux-x*uy)/det)
            if let index = regionContaining(uv,profiles:sketch.profiles,parents:sketch.parents) {
                if let section = sweepSection, section.sketchID != sketch.id || section.profile != index { continue }
                let depth = simd_dot(plane.world(uv)-center,towardEye)
                guard depth >= bestDepth-1e-7 else { continue }
                let vertices = sketch.profiles[index].samplePoints
                guard var previous = vertices.last else { continue }
                var twiceArea = 0.0
                for vertex in vertices {
                    twiceArea += previous.u*vertex.v-previous.v*vertex.u
                    previous = vertex
                }
                let area = abs(twiceArea*det)
                if abs(depth-bestDepth) <= 1e-7 {
                    if area > bestArea || (area == bestArea && sketch.id < (hit?.0.id ?? 0)) { continue }
                }
                bestDepth = depth
                bestArea = area
                hit = (sketch,index,uv)
            }
        }
        return hit
    }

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
        // Vertices get a tighter tolerance than edges so a tap near the middle
        // of an edge selects the edge, not the nearest endpoint. GPU subshape
        // picks always have element != 0 on a hit and return .zero on a miss.
        let vertex = pick(point, edge: false, vertex: true, from: viewpoint, radiusPixels: 12)
        if vertex.y != 0 { return (PickID(vertex.x, vertex.y), .vertex) }
        let edge = pick(point, edge: true, from: viewpoint, radiusPixels: 10)
        if edge.y != 0 { return (PickID(edge.x, edge.y), .edge) }
        let face = pick(point, edge: false, from: viewpoint)
        if face.y == 0 { return (.zero, .face) }
        return (PickID(face.x, face.y), .face)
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

    // A small orthographic crop centred on the touch. One sample per UIKit point.
    func pick(_ point: CGPoint, edge: Bool, vertex: Bool = false, from viewpoint: Camera? = nil,
              radiusPixels: UInt32? = nil) -> SIMD2<UInt32> {
        let radius = radiusPixels ?? (edge || vertex ? 12 : 0)
        let side = 2 * Int(radius) + 1
        guard let device, let cmd = queue?.makeCommandBuffer() else { return .zero }
        func texture(_ format: MTLPixelFormat, storage: MTLStorageMode) -> MTLTexture? {
            let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: format, width: side,
                                                            height: side, mipmapped: false)
            d.storageMode = storage
            d.usage = .renderTarget
            return device.makeTexture(descriptor: d)
        }
        guard let color = texture(.rg32Uint, storage: .shared),
              let z = texture(.depth32Float, storage: .private) else { return .zero }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = color
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].storeAction = .store
        pass.depthAttachment.texture = z
        pass.depthAttachment.loadAction = .clear
        pass.depthAttachment.storeAction = .dontCare
        guard let encoder = cmd.makeRenderCommandEncoder(descriptor: pass) else { return .zero }
        encode(encoder, size: CGSize(width: side, height: side), origin: point,
               picking: true, edge: edge, vertex: vertex, viewpoint: viewpoint)
        encoder.endEncoding()
        cmd.commit()
        cmd.waitUntilCompleted()
        guard cmd.status == .completed else { return .zero }
        var samples = Array(repeating: SIMD2<UInt32>.zero, count: side * side)
        samples.withUnsafeMutableBytes {
            color.getBytes($0.baseAddress!, bytesPerRow: side * 8,
                           from: MTLRegionMake2D(0, 0, side, side), mipmapLevel: 0)
        }
        var raw: [UInt32] = []
        raw.reserveCapacity(samples.count * 2)
        for sample in samples {
            raw.append(sample.x)
            raw.append(sample.y)
        }
        var hit = rad_ref3d()
        guard rad_pick3d_nearest_v1(raw, UInt32(side), UInt32(radius), &hit) == 1 else {
            return .zero
        }
        return SIMD2(hit.body, hit.element)
    }

}
