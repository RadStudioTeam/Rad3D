// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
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

    enum PlaneTarget: Equatable {
        case base(Int), face(PickID)
    }

    enum PlaneHitResult: Equatable {
        case target(PlaneTarget)
        case nonPlanarFace
        case none
    }

    /// Resolve a 3D point during sketch-plane selection.
    /// Solid planar faces and origin construction planes are compared along the
    /// exact view ray (larger `viewZ` = closer to the eye), with solid planar
    /// faces winning coplanar ties. A curved solid face occludes background
    /// construction planes rather than silently picking them.
    func planeHit(at point: CGPoint) -> PlaneHitResult {
        let baseHit = hitConstructionPlaneWithDepth(at: point)
        if !metrics.isEmpty {
            let id = pick(point, edge: false)
            if id != .zero {
                if let m = metrics.first(where: { $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
                   m.nx * m.nx + m.ny * m.ny + m.nz * m.nz > 0.99 {
                    if let baseHit, let ray = viewRay(at: point) {
                        let normal = SIMD3<Double>(m.nx, m.ny, m.nz)
                        let denom = simd_dot(ray.towardEye, normal)
                        if abs(denom) > 1e-9 {
                            let facePos = SIMD3<Double>(m.x, m.y, m.z)
                            let faceViewZ = simd_dot(facePos - ray.origin, normal) / denom
                            if baseHit.viewZ > faceViewZ + 1e-4 {
                                return .target(.base(baseHit.index))
                            }
                        }
                    }
                    return .target(.face(id))
                }
                return .nonPlanarFace
            }
        }
        if let baseHit { return .target(.base(baseHit.index)) }
        return .none
    }

    func planeTarget(at point: CGPoint) -> PlaneTarget? {
        if case .target(let target) = planeHit(at: point) { return target }
        return nil
    }

    func showPlaneHover(_ target: PlaneTarget?) {
        let index: Int?
        let face: PickID
        switch target {
        case .base(let i): index = i; face = .zero
        case .face(let id): index = nil; face = id
        case nil: index = nil; face = .zero
        }
        if hoveredPlane != index {
            hoveredPlane = index
            onPlaneHover?(index)
        }
        let faceActive = face != .zero
        if hoveredFace != faceActive {
            hoveredFace = faceActive
            onSketchFaceHover?(faceActive)
        }
        if hoverID != face || hoverKind != .face {
            hoverID = face
            hoverKind = .face
            setNeedsDisplay()
        }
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
               pass: .identifiers(vertex ? .vertex : (edge ? .edge : .face)), viewpoint: viewpoint)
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
