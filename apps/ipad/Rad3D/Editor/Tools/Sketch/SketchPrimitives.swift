// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation
import simd

enum SketchPrimitive: Equatable {
    case centerRectangle, threeRectangle, threeCircle, threeEllipse, arcSlot
    case point, rectangle, circle, ellipse, polygon(Int, incircle: Bool = false), slot, project, extend, fillet

    static let polygonCounts = [3,5,6,8]
    var isSlot: Bool { self == .slot || self == .arcSlot }
    var isRectangle: Bool { self == .rectangle || self == .centerRectangle || self == .threeRectangle }
    var isPolygon: Bool {
        if case .polygon = self { return true }
        return false
    }
    var isEllipse: Bool { self == .ellipse || self == .threeEllipse }

    var hint: String {
        switch self {
        case .centerRectangle: return AppText.text("Drag from the center to a corner")
        case .threeRectangle: return AppText.text("Drag the base edge, then tap or drag to set the height")
        case .threeCircle: return AppText.text("Drag two points on the circle, then specify the third point")
        case .arcSlot: return AppText.text("Drag the center arc ends, then set the angle and slot width")
        case .point: return AppText.text("Tap to place a standalone point")
        case .rectangle: return AppText.text("Drag from one corner to the opposite corner")
        case .circle: return AppText.text("Drag from the center to the circumference")
        case .ellipse: return AppText.text("Drag from the center to a bounding box corner")
        case .threeEllipse: return AppText.text("Drag from the center to the major axis endpoint, then specify the minor axis")
        case .polygon(let n, let inner):
            return AppText.format("Regular %ld-gon · drag from center to %@", n,
                                  inner ? AppText.text("Edge midpoint") : AppText.text("Vertex"))
        case .slot: return AppText.text("Drag the slot center line, then tap to set the slot width")
        case .project: return AppText.text("Tap a purple reference edge to project it onto the current sketch")
        case .extend: return AppText.text("Tap the endpoint of an open line to extend it to the nearest line")
        case .fillet: return AppText.text("Drag from the shared vertex of two adjacent lines to adjust the fillet")
        }
    }

    func profile(from a: SketchUV, to b: SketchUV, width: Double? = nil) -> SketchProfile? {
        let dx = b.u-a.u, dy = b.v-a.v, radius = hypot(dx,dy)
        func loop(_ points: [SketchUV]) -> SketchProfile {
            SketchProfile(start: points[0], chain: (Array(points.dropFirst()) + [points[0]]).map { SketchSegment(end: $0) })
        }
        if self == .point { return SketchProfile(start: b, standalonePoint: true) }
        guard radius > 1e-5 else { return nil }
        switch self {
        case .centerRectangle:
            let opposite = SketchUV(u:a.u-dx,v:a.v-dy)
            return SketchPrimitive.rectangle.profile(from:opposite,to:b)
        case .rectangle:
            guard min(abs(dx),abs(dy)) > 1e-5 else { return nil }
            return loop([a, SketchUV(u:b.u,v:a.v), b, SketchUV(u:a.u,v:b.v)])
        case .circle:
            return SketchProfile(start:a, radius:radius)
        case .polygon(let count, let inner):
            guard Self.polygonCounts.contains(count) else { return nil }
            let halfStep = Double.pi / Double(count)
            let outerRadius = inner ? radius/cos(halfStep) : radius
            let first = atan2(dy,dx) - (inner ? halfStep : 0)
            var profile = loop((0..<count).map { i in
                let t = first + 2 * halfStep * Double(i)
                return SketchUV(u:a.u+outerRadius*cos(t),v:a.v+outerRadius*sin(t))
            })
            profile.guideIsIncircle = inner
            return profile
        case .ellipse:
            let x = abs(dx), y = abs(dy)
            guard min(x,y) > 1e-5 else { return nil }
            return SketchProfile(start:a,ellipse:SketchEllipse(x:x,y:y))
        case .slot:
            return SharedSlot.makeDraft(a:a,b:b,width:width ?? radius/3)?.profiles.first
        default: return nil
        }
    }
}

extension Draft {
    // Project the visible body's edge polylines into the sketch basis once
    // when entering the tool. Keep complete edges together for picking.
    func projectedEdges(_ mesh: SceneMesh) -> [SketchProfile] {
        guard let data = mesh.buffers["segments"], let ids = mesh.buffers["edges"],
              data.count % 24 == 0, ids.count == data.count/3 else { return [] }
        var result = [SketchProfile]()
        let origin = plane.originSIMD, right = plane.rightSIMD, up = plane.upSIMD
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
            ids.withUnsafeBytes { (keys: UnsafeRawBufferPointer) in
                func project(_ offset: Int) -> SketchUV {
                    func value(_ i: Int) -> Double {
                        Double(raw.loadUnaligned(fromByteOffset: offset+i*4, as: Float.self))
                    }
                    let p = SIMD3(value(0),value(1),value(2)) - origin
                    return SketchUV(u:simd_dot(p,right), v:simd_dot(p,up))
                }
                var last: UInt64?
                for i in 0..<(data.count/24) {
                    let key = keys.loadUnaligned(fromByteOffset:i*8, as:UInt64.self)
                    let a = project(i*24), b = project(i*24+12)
                    guard a.distance(to:b) > 1e-6 else { continue }
                    if last != key || result.last!.end.distance(to:a) > 1e-6 {
                        result.append(SketchProfile(start:a))
                    }
                    result[result.count-1].chain.append(SketchSegment(end:b))
                    last = key
                }
            }
        }
        return result
    }

    func nearestProjection(_ candidates: [SketchProfile], at p: SketchUV, tolerance: Double) -> SketchProfile? {
        var best = tolerance, found: SketchProfile?
        for profile in candidates {
            for i in profile.chain.indices {
                let a = profile.from(i), b = profile.to(i)
                let x = b.u-a.u, y = b.v-a.v
                let t = min(1,max(0,((p.u-a.u)*x+(p.v-a.v)*y)/(x*x+y*y)))
                let distance = p.distance(to: SketchUV(u:a.u+t*x,v:a.v+t*y))
                if distance < best { best = distance; found = profile }
            }
        }
        return found
    }

    /// Shared JSON command descriptor for extending an open straight contour
    /// endpoint to the nearest intersecting straight boundary. Vertex convention:
    /// `hit.index == 0` for start, `p.chain.count` for end.
    func extendCommand(at hit: SketchPick) -> SketchCommand? {
        guard hit.kind == .vertex, profiles.indices.contains(hit.contour), !isInstance(hit.contour) else { return nil }
        let p = profiles[hit.contour]
        guard !p.closed, p.standalonePoint != true, !p.chain.isEmpty,
              hit.index == 0 || hit.index == p.chain.count else { return nil }
        let edge = hit.index == 0 ? 0 : p.chain.count - 1
        guard p.isStraight(edge) else { return nil }
        var command = SketchCommand(action: "extend", id: id)
        command.contours = [hit.contour]
        command.vertex = hit.index
        return command
    }

    mutating func roundCorner(at hit: SketchPick, drag: SketchUV, gridStep: Double = 0) -> Double? {
        let ci = hit.contour, k = hit.index
        guard hit.kind == .vertex, profiles.indices.contains(ci),
              !patterns.contains(where: { $0.contains(ci) }) else { return nil }
        var p = profiles[ci]
        guard p.chain.count >= 2, k < p.chain.count, k > 0 || p.closed else { return nil }
        let before = k == 0 ? p.chain.count-1 : k-1
        guard p.isStraight(before), p.isStraight(k) else { return nil }
        let corner = p.vertex(k), a = p.from(before), b = p.to(k)
        let la = corner.distance(to:a), lb = corner.distance(to:b)
        guard min(la,lb) > 1e-6 else { return nil }
        let u = SIMD2((a.u-corner.u)/la,(a.v-corner.v)/la)
        let v = SIMD2((b.u-corner.u)/lb,(b.v-corner.v)/lb)
        let dot = simd_dot(u,v)
        guard abs(dot) < 0.999999 else { return nil }
        let tanHalf = sqrt((1-dot)/(1+dot))
        let maxT = min(la,lb)*0.999
        var t = min(corner.distance(to:drag), maxT)
        var r = t * tanHalf
        if gridStep > 0 {
            let maxR = maxT * tanHalf
            r = min(maxR, Camera.snapToGrid(r, step: gridStep))
            t = r / max(1e-9, tanHalf)
        }
        guard min(t,r) > 1e-5 else { return nil }
        func offset(_ d: SIMD2<Double>) -> SketchUV { SketchUV(u:corner.u+d.x,v:corner.v+d.y) }
        let first = offset(u*t), last = offset(v*t)
        let mid = offset(simd_normalize(u+v)*(hypot(t,r)-r))
        // Only axis constraints retain an unambiguous target after splitting a corner.
        for i in constraints.indices {
            let c = constraints[i]
            if c.contour == ci {
                guard c.kind == .horizontal || c.kind == .vertical else { return nil }
                if c.edge >= k { constraints[i].edge += 1 }
            } else if c.contourB == ci && [.coincident,.parallel,.perpendicular,.equalLength,.tangent,.concentric,.midpoint,.symmetry].contains(c.kind) {
                return nil
            }
        }
        p.chain[before].end = first
        if k == 0 { p.start = first }
        p.chain.insert(SketchSegment(end:last, through:mid), at:k)
        profiles[ci] = p
        return r
    }
}

// Semi-axis lengths and rotation in the sketch basis. Sampling is display-only.
struct SketchEllipse: Codable, Equatable {
    var x: Double
    var y: Double
    var angle: Double = 0

    func point(_ t: Double, center: SketchUV) -> SketchUV {
        let u = x*cos(t), v = y*sin(t)
        return SketchUV(u:center.u+u*cos(angle)-v*sin(angle),v:center.v+u*sin(angle)+v*cos(angle))
    }

    func local(_ p: SketchUV, center: SketchUV) -> SketchUV {
        let u = p.u-center.u, v = p.v-center.v
        return SketchUV(u:u*cos(angle)+v*sin(angle),v:v*cos(angle)-u*sin(angle))
    }

    // Solve the closest-point Lagrange multiplier on the first quadrant.
    func distance(_ p: SketchUV, center: SketchUV) -> Double {
        let q = local(p,center:center)
        let a = max(x,y), b = min(x,y)
        let u = abs(x >= y ? q.u : q.v), v = abs(x >= y ? q.v : q.u)
        let aa = a*a, bb = b*b
        if v < 1e-12 {
            if aa == bb || a*u >= aa-bb { return abs(a-u) }
            let c = a*u/(aa-bb)
            return hypot(a*c-u,b*sqrt(1-c*c))
        }
        var low = -bb, high = hypot(a*u,b*v)
        for _ in 0..<60 {
            let m = (low+high)/2
            if hypot(a*u/(aa+m),b*v/(bb+m)) > 1 { low = m } else { high = m }
        }
        return hypot(aa*u/(aa+high)-u,bb*v/(bb+high)-v)
    }
}

extension SketchPrimitive {
    func through(_ a: SketchUV, _ b: SketchUV, _ third: SketchUV, widthPoint: SketchUV? = nil) -> SketchProfile? {
        let length = a.distance(to:b)
        guard length > 1e-5 else { return nil }
        if self == .threeEllipse {
            let angle = atan2(b.v-a.v,b.u-a.u)
            let minor = abs((third.v-a.v)*cos(angle)-(third.u-a.u)*sin(angle))
            guard minor > 1e-5, minor <= length+1e-8 else { return nil }
            return SketchProfile(start:a,ellipse:SketchEllipse(x:length,y:min(minor,length),angle:angle))
        }
        if self == .threeRectangle {
            let nx = (a.v-b.v)/length, ny = (b.u-a.u)/length
            let height = (third.u-a.u)*nx+(third.v-a.v)*ny
            guard abs(height) > 1e-5 else { return nil }
            func shifted(_ p: SketchUV) -> SketchUV { SketchUV(u:p.u+nx*height,v:p.v+ny*height) }
            return SketchProfile(start:a,chain:[b,shifted(b),shifted(a),a].map { SketchSegment(end:$0) })
        }
        let guide = SketchProfile(start:a,chain:[SketchSegment(end:b,through:third)])
        guard let arc = guide.arcGeometry(edge:0), arc.radius.isFinite, arc.radius > 1e-5,
              arc.radius < 1e6*length else { return nil }
        if self == .threeCircle { return SketchProfile(start:arc.center,radius:arc.radius) }
        guard self == .arcSlot else { return nil }
        guard let widthPoint else { return guide }
        let half = abs(arc.center.distance(to:widthPoint)-arc.radius)
        guard half > 1e-5, half < arc.radius-1e-5,
              abs(arc.sweep) <= .pi || 2*half < length-1e-5 else { return nil }
        let end = arc.start+arc.sweep, mid = arc.start+arc.sweep/2
        func radial(_ t: Double, _ offset: Double) -> SketchUV {
            SketchUV(u:arc.center.u+(arc.radius+offset)*cos(t),v:arc.center.v+(arc.radius+offset)*sin(t))
        }
        func cap(_ p: SketchUV, _ t: Double, _ sign: Double) -> SketchUV {
            let h = sign * (arc.sweep > 0 ? half : -half)
            return SketchUV(u:p.u-h*sin(t),v:p.v+h*cos(t))
        }
        let start = radial(arc.start,half)
        return SketchProfile(start:start,chain:[
            SketchSegment(end:radial(end,half),through:radial(mid,half)),
            SketchSegment(end:radial(end,-half),through:cap(b,end,1)),
            SketchSegment(end:radial(arc.start,-half),through:radial(mid,-half)),
            SketchSegment(end:start,through:cap(a,arc.start,-1))])
    }
}

enum EllipseField: String, CaseIterable {
    case major, minor, rotation
    var title: String {
        switch self {
        case .major: return AppText.text("Major axis")
        case .minor: return AppText.text("Minor axis")
        case .rotation: return AppText.text("Rotate")
        }
    }
    var unit: String { self == .rotation ? "°" : "mm" }
}

extension SketchEllipse {
    var majorAngle: Double { angle + (y > x ? .pi/2 : 0) }

    func value(_ field: EllipseField) -> Double {
        switch field {
        case .major: return 2*max(x,y)
        case .minor: return 2*min(x,y)
        case .rotation: return (majorAngle * 180 / .pi).truncatingRemainder(dividingBy:360)
        }
    }

    func setting(_ field: EllipseField, to number: Double) -> SketchEllipse? {
        guard number.isFinite else { return nil }
        var result = SketchEllipse(x:max(x,y),y:min(x,y),angle:majorAngle)
        switch field {
        case .major: result.x = number/2
        case .minor: result.y = number/2
        case .rotation: result.angle = number.truncatingRemainder(dividingBy:360) * .pi / 180
        }
        guard result.y > 1e-5, result.x >= result.y else { return nil }
        return result
    }

    func rotationHandle(center: SketchUV, scale: Double) -> SketchUV {
        let offset = max(x,y) + 35/scale
        return SketchUV(u:center.u+offset*cos(majorAngle),v:center.v+offset*sin(majorAngle))
    }
}

extension SketchProfile {
    // Recompute from the actual vertices, so a translated or rotated polygon
    // keeps its reference circle. A deformed polygon no longer has a guide.
    var polygonGuide: PolygonGuide? {
        guard let inner = guideIsIncircle, closed, SketchPrimitive.polygonCounts.contains(chain.count),
              chain.indices.allSatisfy(isStraight) else { return nil }
        let n = Double(chain.count)
        let center = SketchUV(u:chain.reduce(0){ $0+$1.end.u }/n, v:chain.reduce(0){ $0+$1.end.v }/n)
        let radius = center.distance(to:start)
        let side = 2*radius*sin(.pi/n), tolerance = max(1e-5, radius*1e-6)
        guard radius > tolerance, chain.indices.allSatisfy({
            abs(center.distance(to:to($0))-radius) <= tolerance &&
            abs(from($0).distance(to:to($0))-side) <= tolerance
        }) else { return nil }
        let reference = inner ? midpoint(0) : start
        return PolygonGuide(center:center, radius:inner ? radius*cos(.pi/n) : radius,
                            outerRadius:radius, angle:atan2(reference.v-center.v,reference.u-center.u),
                            inner:inner, sides:chain.count)
    }
}

struct PolygonGuide {
    enum Handle: CaseIterable { case center, diameter, rotation }

    let center: SketchUV
    let radius: Double
    let outerRadius: Double
    let angle: Double
    let inner: Bool
    let sides: Int
    var degrees: Double { angle*180 / .pi }
    var sideLength: Double { 2 * outerRadius * sin(.pi / Double(sides)) }
    var diameterTitle: String { inner ? AppText.text("Inscribed circle diameter") : AppText.text("Circumscribed circle diameter") }

    func point(_ handle: Handle, scale: Double) -> SketchUV {
        if handle == .center { return center }
        let r = handle == .rotation ? radius + 35/scale : radius
        return SketchUV(u:center.u+r*cos(angle),v:center.v+r*sin(angle))
    }

    func hit(_ p: SketchUV, scale: Double) -> Handle? {
        Handle.allCases.map { ($0,p.distance(to:point($0,scale:scale))*scale) }
            .filter { $0.1 < 15 }.min { $0.1 < $1.1 }?.0
    }

    // Apply the same similarity to each vertex, preserving edge references
    // and the winding of mirrored polygons.
    func adjusting(_ profile: SketchProfile, center destination: SketchUV? = nil,
                   diameter: Double? = nil, sideLength: Double? = nil, degrees: Double? = nil) -> SketchProfile? {
        let r: Double
        if let sideLength {
            let sinHalf = sin(.pi / Double(sides))
            guard sideLength.isFinite, sideLength > 1e-5, sinHalf > 1e-9 else { return nil }
            let outer = sideLength / (2 * sinHalf)
            r = inner ? outer * cos(.pi / Double(sides)) : outer
        } else {
            r = diameter.map { $0/2 } ?? radius
        }
        let turn = (degrees.map { ($0-self.degrees).truncatingRemainder(dividingBy:360) } ?? 0) * .pi/180
        guard r.isFinite, r > 1e-5, turn.isFinite else { return nil }
        let target = destination ?? center
        if abs(r-radius) < 1e-9, abs(sin(turn/2)) < 1e-10, target.distance(to:center) < 1e-9 { return profile }
        let c = cos(turn)*r/radius, s = sin(turn)*r/radius
        func transform(_ p: SketchUV) -> SketchUV {
            let x = p.u-center.u, y = p.v-center.v
            return SketchUV(u:target.u+c*x-s*y,v:target.v+s*x+c*y)
        }
        var copy = profile
        copy.start = transform(profile.start)
        for i in copy.chain.indices { copy.chain[i].end = transform(profile.chain[i].end) }
        copy.chain[copy.chain.count-1].end = copy.start
        guard copy.polygonGuide != nil else { return nil }
        return copy
    }
}

// Local axes follow the first two edges, including clockwise sketches.
// Recover the frame on every edit so saved and mirrored rectangles work too.
struct RectangleGuide {
    enum Handle: Equatable { case center, rotation, side(Int), corner(Int) }
    let center: SketchUV
    let length: Double
    let width: Double
    let angle: Double
    let winding: Double
    var degrees: Double { angle*180 / .pi }
    var handles: [Handle] {
        [.center,.rotation] + (0..<4).map(Handle.side) + (0..<4).map(Handle.corner)
    }

    init?(_ p: SketchProfile) {
        guard p.chain.count == 4, p.closed, p.chain.indices.allSatisfy(p.isStraight) else { return nil }
        let a = p.start, b = p.to(0), c = p.to(1), d = p.to(2)
        let x = b.u-a.u, y = b.v-a.v, u = d.u-a.u, v = d.v-a.v
        length = hypot(x,y)
        width = hypot(u,v)
        guard length > 1e-5, width > 1e-5, length.isFinite, width.isFinite,
              abs(x*u+y*v) <= 1e-8*length*width,
              hypot(c.u-b.u-u,c.v-b.v-v) <= max(1e-8,min(length,width)*1e-8) else { return nil }
        angle = atan2(y,x)
        winding = x*v-y*u > 0 ? 1 : -1
        center = SketchUV(u:(a.u+c.u)/2,v:(a.v+c.v)/2)
    }

    func point(_ handle: Handle, scale: Double) -> SketchUV {
        let x: Double, y: Double
        switch handle {
        case .center: return center
        case .rotation: x = length/2+35/scale; y = 0
        case .side(let i):
            x = i == 1 ? length/2 : i == 3 ? -length/2 : 0
            y = i == 0 ? -width/2 : i == 2 ? width/2 : 0
        case .corner(let i):
            x = i == 1 || i == 2 ? length/2 : -length/2
            y = i < 2 ? -width/2 : width/2
        }
        return SketchUV(u:center.u+x*cos(angle)-winding*y*sin(angle),
                        v:center.v+x*sin(angle)+winding*y*cos(angle))
    }

    func hit(_ p: SketchUV, scale: Double) -> Handle? {
        handles.map { ($0,p.distance(to:point($0,scale:scale))*scale) }
            .filter { $0.1 < 15 }.min { $0.1 < $1.1 }?.0
    }

    func adjusting(_ profile: SketchProfile, center target: SketchUV? = nil,
                   length l: Double? = nil, width w: Double? = nil, degrees rotation: Double? = nil) -> SketchProfile? {
        let a = l ?? length, b = w ?? width, origin = target ?? center
        let delta = ((rotation ?? degrees)-degrees).truncatingRemainder(dividingBy:360)*Double.pi/180
        guard a.isFinite, b.isFinite, a > 1e-5, b > 1e-5, delta.isFinite else { return nil }
        if abs(a-length) < 1e-9, abs(b-width) < 1e-9, abs(sin(delta/2)) < 1e-10,
           center.distance(to:origin) < 1e-9 { return profile }
        let c = cos(angle+delta), s = sin(angle+delta)
        func corner(_ x: Double,_ y: Double) -> SketchUV {
            SketchUV(u:origin.u+(x*a*c-y*winding*b*s)/2,v:origin.v+(x*a*s+y*winding*b*c)/2)
        }
        var result = profile
        result.start = corner(-1,-1)
        result.chain[0].end = corner(1,-1)
        result.chain[1].end = corner(1,1)
        result.chain[2].end = corner(-1,1)
        result.chain[3].end = result.start
        return RectangleGuide(result) == nil ? nil : result
    }

    func dragging(_ handle: Handle, to p: SketchUV, profile: SketchProfile) -> SketchProfile? {
        let u = p.u-center.u, v = p.v-center.v
        let x = 2*(u*cos(angle)+v*sin(angle))
        let y = 2*winding*(v*cos(angle)-u*sin(angle))
        switch handle {
        case .center: return adjusting(profile,center:p)
        case .rotation:
            guard hypot(u,v) > 1e-5 else { return nil }
            return adjusting(profile,degrees:atan2(v,u)*180 / .pi)
        case .side(let i):
            return i % 2 == 0 ? adjusting(profile,width:i == 0 ? -y : y)
                              : adjusting(profile,length:i == 1 ? x : -x)
        case .corner(let i):
            return adjusting(profile,length:i == 1 || i == 2 ? x : -x,width:i < 2 ? -y : y)
        }
    }
}

// Slots are stored as ordinary sketch edges. Accept only matching semicircular
// caps and tangent flanks, so editing never converts an unrelated contour.
struct SlotGuide {
    enum Handle: CaseIterable { case center, start, end, width, radius, sweep, rotation }
    let center: SketchUV
    let width: Double
    let length: Double
    let angle: Double
    let radius: Double
    let sweep: Double
    private let mirrored: Bool

    var curved: Bool { radius > 0 }
    var degrees: Double { angle*180 / .pi }
    var sweepDegrees: Double { abs(sweep)*180 / .pi }
    var handles: [Handle] {
        curved ? Handle.allCases : [.center,.start,.end,.width,.rotation]
    }

    init?(_ p: SketchProfile) {
        guard p.chain.count == 4, p.closed,
              p.chain.indices.allSatisfy({ !p.isSpline($0) && p.chain[$0].restart == nil }),
              let a = p.arcGeometry(edge:3), let b = p.arcGeometry(edge:1),
              abs(abs(a.sweep) - .pi) < 1e-7, abs(a.sweep-b.sweep) < 1e-7,
              abs(a.radius-b.radius) < max(1e-8,a.radius*1e-7) else { return nil }
        width = a.radius+b.radius
        let span = a.center.distance(to:b.center)
        guard width > 1e-5, span > 1e-5 else { return nil }
        if p.isStraight(0), p.isStraight(2) {
            let x = (b.center.u-a.center.u)/span, y = (b.center.v-a.center.v)/span
            let h = a.sweep < 0 ? width/2 : -width/2
            let tolerance = max(1e-8,width*1e-7)
            guard p.start.distance(to:SketchUV(u:a.center.u-h*y,v:a.center.v+h*x)) < tolerance,
                  p.to(0).distance(to:SketchUV(u:b.center.u-h*y,v:b.center.v+h*x)) < tolerance else { return nil }
            mirrored = a.sweep > 0
            center = SketchUV(u:(a.center.u+b.center.u)/2,v:(a.center.v+b.center.v)/2)
            angle = atan2(y,x)
            length = span
            radius = 0
            sweep = 0
        } else {
            guard let outer = p.arcGeometry(edge:0), let inner = p.arcGeometry(edge:2) else { return nil }
            let r = (outer.radius+inner.radius)/2
            let tolerance = max(1e-8,r*1e-7)
            guard outer.radius > inner.radius, outer.sweep*a.sweep > 0,
                  outer.center.distance(to:inner.center) < tolerance,
                  abs(outer.sweep+inner.sweep) < 1e-7,
                  abs(outer.radius-inner.radius-width) < tolerance,
                  abs(outer.center.distance(to:a.center)-r) < tolerance,
                  abs(outer.center.distance(to:b.center)-r) < tolerance,
                  abs(outer.sweep) <= .pi || span > width+1e-5 else { return nil }
            let mid = outer.start+outer.sweep/2
            angle = atan2(sin(mid),cos(mid))
            mirrored = false
            center = outer.center
            radius = r
            sweep = outer.sweep
            length = r*abs(sweep)
        }
    }

    private func polar(_ distance: Double, _ direction: Double) -> SketchUV {
        SketchUV(u:center.u+distance*cos(direction),v:center.v+distance*sin(direction))
    }

    func point(_ handle: Handle, scale: Double) -> SketchUV {
        switch handle {
        case .center: return center
        case .start: return curved ? polar(radius,angle-sweep/2) : polar(-length/2,angle)
        case .end: return curved ? polar(radius,angle+sweep/2) : polar(length/2,angle)
        case .width: return polar(radius+width/2+22/scale,curved ? angle : angle + .pi/2)
        case .radius: return polar(radius,angle)
        case .sweep: return polar(radius+width/2+28/scale,angle+sweep/2)
        case .rotation:
            return polar(curved ? radius+width/2+22/scale+35/scale : (length+width)/2+35/scale,angle)
        }
    }

    func hit(_ p: SketchUV, scale: Double) -> Handle? {
        handles.map { ($0,p.distance(to:point($0,scale:scale))*scale) }
            .filter { $0.1 < 15 }.min { $0.1 < $1.1 }?.0
    }

    // Length is the path between the cap centres. For an arc only two of
    // length, radius and sweep are independent. A radius edit holds sweep.
    func adjusting(_ profile: SketchProfile, center newCenter: SketchUV? = nil,
                   width newWidth: Double? = nil, length newLength: Double? = nil,
                   degrees rotation: Double? = nil, radius newRadius: Double? = nil,
                   sweepDegrees newSweep: Double? = nil) -> SketchProfile? {
        let origin = newCenter ?? center, w = newWidth ?? width, r = newRadius ?? radius
        let turn = ((rotation ?? degrees)-degrees).truncatingRemainder(dividingBy:360) * .pi/180
        let direction = angle+turn
        let span = newLength ?? length
        guard w.isFinite, w > 1e-5, span.isFinite, span > 1e-5, turn.isFinite,
              origin.u.isFinite, origin.v.isFinite, r.isFinite else { return nil }
        let theta: Double
        if curved {
            guard r > w/2+1e-5 else { return nil }
            if let newSweep { theta = newSweep * .pi/180 }
            else { theta = newLength == nil ? abs(sweep) : span/r }
            guard theta > 0, theta < 2 * .pi else { return nil }
        } else {
            guard newRadius == nil, newSweep == nil else { return nil }
            theta = 0
        }
        if origin.distance(to:center) < 1e-9, abs(sin(turn/2)) < 1e-10, abs(w-width) < 1e-9,
           abs(span-length) < 1e-9, abs(r-radius) < 1e-9, abs(theta-abs(sweep)) < 1e-10 { return profile }
        func pos(_ d: Double, _ t: Double) -> SketchUV {
            SketchUV(u:origin.u+d*cos(t),v:origin.v+d*sin(t))
        }
        var next: SketchProfile
        if curved {
            let half = sweep > 0 ? theta/2 : -theta/2
            guard let shape = SketchPrimitive.arcSlot.through(pos(r,direction-half),pos(r,direction+half),
                pos(r,direction),widthPoint:pos(r+w/2,direction)) else { return nil }
            next = shape
        } else {
            guard var shape = SharedSlot.makeDraft(a:pos(-span/2,direction),b:pos(span/2,direction),width:w)?.profiles.first
                else { return nil }
            if mirrored {
                let old = shape
                shape.start = old.to(2)
                shape.chain[0].end = old.to(1)
                shape.chain[1].end = old.to(0)
                shape.chain[2].end = old.start
                shape.chain[3].end = shape.start
            }
            next = shape
        }
        next.construction = profile.construction
        guard SlotGuide(next) != nil else { return nil }
        return next
    }

    func dragging(_ handle: Handle, to p: SketchUV, profile: SketchProfile, scale: Double) -> SketchProfile? {
        let x = p.u-center.u, y = p.v-center.v
        let along = x*cos(angle)+y*sin(angle), normal = y*cos(angle)-x*sin(angle)
        switch handle {
        case .center: return adjusting(profile,center:p)
        case .width:
            let offset = 22/scale
            return adjusting(profile,width:2*((curved ? along-radius : normal)-offset))
        case .radius: return adjusting(profile,radius:along)
        case .rotation:
            guard hypot(x,y) > 1e-5 else { return nil }
            return adjusting(profile,degrees:atan2(y,x)*180 / .pi)
        case .start,.end,.sweep:
            let side = handle == .start ? -1.0 : 1.0
            if !curved { return adjusting(profile,length:2*side*along) }
            let theta = 2*atan2(normal,along)*side*(sweep < 0 ? -1 : 1)
            guard hypot(x,y) > 1e-5, theta > 0 else { return nil }
            return adjusting(profile,sweepDegrees:theta*180 / .pi)
        }
    }
}
