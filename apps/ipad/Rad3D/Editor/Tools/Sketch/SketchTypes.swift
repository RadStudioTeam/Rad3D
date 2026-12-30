// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd

struct SketchSnapOptions: Equatable, Codable {
    var grid = true
    var sketchGuideLines = true
    var sketchGuidePoints = true
    var guidePoints3D = true
    var distantEdges = true
}

// MARK: - Persisted sketch objects

struct SketchUV: Codable, Hashable {
    var u: Double
    var v: Double
    init(u: Double, v: Double) { self.u = u; self.v = v }
    init(_ point: CGPoint) { self.u = Double(point.x); self.v = Double(point.y) }
    var point: CGPoint { CGPoint(x: u, y: v) }
    var simd: SIMD3<Double> { SIMD3(u, v, 0) }
    func distance(to other: SketchUV) -> Double { hypot(u - other.u, v - other.v) }

    init(from decoder: Decoder) throws {
        var values = try decoder.unkeyedContainer()
        u = try values.decode(Double.self)
        v = try values.decode(Double.self)
    }
    func encode(to encoder: Encoder) throws {
        var values = encoder.unkeyedContainer()
        try values.encode(u)
        try values.encode(v)
    }
}

struct SketchSegment: Codable, Equatable {
    var elementId: String?
    var end: SketchUV
    var through: SketchUV?
    var restart: SketchUV?
    var spline: [SketchUV]?
    var splineKind: String?
    var splineHandles: [SketchUV]?
}

enum SketchSplineMode: String {
    case fit, control

    var title: String { self == .fit ? AppText.text("Fit") : AppText.text("Control") }
    var symbol: String { self == .fit ? "waveform.path.ecg" : "pentagon" }
}

// MARK: Freehand spline construction
//
// Each stroke adds one span. A new fit spline uses the entire stroke;
// extensions inherit the tangent at the shared endpoint.

func resampleSplineStroke(_ points: [SketchUV], spans: Int) -> [SketchUV] {
    guard points.count >= 2 else { return points }
    let count = max(1, spans)
    guard count > 1 else { return [points.first!, points.last!] }
    var cumulative = [0.0]
    for i in 1..<points.count {
        cumulative.append(cumulative[i - 1] + points[i].distance(to: points[i - 1]))
    }
    let total = cumulative.last ?? 0
    guard total > 1e-9 else { return Array(repeating: points[0], count: count + 1) }
    var result = [points.first!]
    var index = 1
    for step in 1..<count {
        let target = total * Double(step) / Double(count)
        while index < cumulative.count - 1 && cumulative[index] < target { index += 1 }
        let a = points[index - 1], b = points[index]
        let segment = cumulative[index] - cumulative[index - 1]
        let t = segment > 1e-12 ? (target - cumulative[index - 1]) / segment : 0
        result.append(SketchUV(u: a.u + (b.u - a.u) * t, v: a.v + (b.v - a.v) * t))
    }
    result.append(points.last!)
    return result
}

// Fit the two interior cubic Bezier poles with fixed endpoints. Uniform
// arc-length samples keep slow pen-down and lift-off motion from dominating.
func firstFitHandles(_ stroke: [SketchUV]) -> [SketchUV] {
    let a = stroke.first!, b = stroke.last!
    let length = a.distance(to: b)
    guard length > 1e-5 else { return [a, a, b, b] }
    let axis = SIMD2(b.u - a.u, b.v - a.v) / length
    let normal = SIMD2(-axis.y, axis.x)
    let samples = resampleSplineStroke(stroke, spans: 24)
    var aa = 0.0, ab = 0.0, bb = 0.0
    var lhs = SIMD2<Double>.zero, rhs = lhs
    var low = 0.0, high = 0.0
    for i in 1..<24 {
        let t = Double(i) / 24, u = 1 - t
        let w1 = 3*u*u*t, w2 = 3*u*t*t
        let v = SIMD2(samples[i].u - a.u, samples[i].v - a.v)
        let residual = SIMD2(simd_dot(v, axis) - t*t*t*length, simd_dot(v, normal))
        low = min(low, residual.y)
        high = max(high, residual.y)
        aa += w1*w1
        ab += w1*w2
        bb += w2*w2
        lhs += residual*w1
        rhs += residual*w2
    }
    let det = aa*bb - ab*ab
    let first = (lhs*bb - rhs*ab) / det
    let last = (rhs*aa - lhs*ab) / det
    // Ordered chord projections prevent hooks. Ignore small excursions to
    // the opposite side of an arc, but preserve intentional S-shaped strokes.
    let noise = max(length * 0.008, max(high, -low) * 0.08)
    func pole(_ x: Double, _ y: Double) -> SketchUV {
        let height = min(high > noise ? 2*high : 0, max(low < -noise ? 2*low : 0, y))
        let v = axis*x + normal*height
        return SketchUV(u: a.u + v.x, v: a.v + v.y)
    }
    return [a, pole(min(length/2, max(0.01*length, first.x)), first.y),
            pole(max(length/2, min(0.99*length, last.x)), last.y), b]
}

// Keep the opposite arm fixed, including its length. Moving just one arm
// restores tangent continuity without changing the preceding span.
func alignedArm(at knot: SketchUV, opposite: SketchUV, length: Double) -> SketchUV? {
    let radius = knot.distance(to: opposite)
    guard radius > 1e-9, length > 1e-9 else { return nil }
    return SketchUV(u: knot.u + (knot.u - opposite.u) * length / radius,
                    v: knot.v + (knot.v - opposite.v) * length / radius)
}

// The dragged tip defines the tangent. Only its own radius may change.
func moveFitArm(_ handles: inout [SketchUV], slot: Int, knot: SketchUV, to tip: SketchUV) -> Bool {
    guard handles.indices.contains(slot), handles.count.isMultiple(of: 2),
          tip.distance(to: knot) > 1e-8 else { return false }
    let other = slot ^ 1
    if slot >= 2 && slot < handles.count - 2 {
        let radius = handles[other].distance(to: knot)
        guard let opposite = alignedArm(at: knot, opposite: tip,
                                        length: radius > 1e-9 ? radius : knot.distance(to: tip)) else { return false }
        handles[other] = opposite
    }
    handles[slot] = tip
    return true
}

// The shared solver stores cubic poles so rendering and modeling consume
// the same curve. Infer manual tangents before changing the point topology.
struct FitSolution {
    var arms: [SketchUV]
    var pins: [UInt8]

    init?(_ points: [SketchUV], _ handles: [SketchUV]) {
        guard points.count >= 2, handles.count == points.count * 2 else { return nil }
        arms = handles
        pins = Array(repeating: 0, count: points.count)
        // AB uses the original freehand fit until a third point is placed.
        if points.count > 2 && !run(points, classify: true) { return nil }
    }

    mutating func run(_ points: [SketchUV], classify: Bool = false) -> Bool {
        guard points.count == pins.count, arms.count == points.count * 2 else { return false }
        let uv = points.flatMap { [$0.u, $0.v] }
        var values = arms.flatMap { [$0.u, $0.v] }
        guard rad3d_spline_fit_v1(uv, Int32(points.count), &values, &pins, classify ? 1 : 0) == 1 else { return false }
        if !classify {
            arms = arms.indices.map { SketchUV(u: values[2*$0], v: values[2*$0+1]) }
        }
        return true
    }

    mutating func insert(_ p: SketchUV, at index: Int) {
        arms.insert(contentsOf: [p, p], at: index*2)
        pins.insert(0, at: index)
    }
}



// Shared spline sampling used by display, hit-testing and solid geometry.
// `kind` selects the C++ geometry: nil = legacy interpolation, .fit = cubic
// Hermite chain, .control = clamped B-spline or a legacy Bezier polygon.
func splineCurveSamples(_ points: [SketchUV], handles: [SketchUV] = [],
                        kind: SketchSplineMode? = nil, bounded: Bool = false, steps: Int = 24) -> [SketchUV] {
    guard points.count >= 2 else { return points }
    let kindCode: Int32 = bounded ? 3 : kind == .fit ? 1 : kind == .control ? 2 : 0
    let perSpan = max(2, min(256, steps))
    let spans = points.count - 1
    let effective: Int
    let hasHandleGeometry = !handles.isEmpty && handles.count == points.count * 2
    if kind == .control && !hasHandleGeometry {
        effective = max(perSpan, 8 * max(1, spans))
    } else {
        effective = spans * perSpan
    }
    let capacity = max(1, effective) + 1
    var raw: [Double] = []
    raw.reserveCapacity(points.count * 2)
    for point in points { raw.append(point.u); raw.append(point.v) }
    var rawHandles: [Double] = []
    rawHandles.reserveCapacity(handles.count * 2)
    for handle in handles { rawHandles.append(handle.u); rawHandles.append(handle.v) }
    var out = [Double](repeating: 0, count: capacity * 2)
    let produced = raw.withUnsafeBufferPointer { input in
        rawHandles.withUnsafeBufferPointer { handleInput in
            out.withUnsafeMutableBufferPointer { buffer in
                rad3d_spline_samples_v2(input.baseAddress, Int32(points.count),
                                        handles.isEmpty ? nil : handleInput.baseAddress,
                                        Int32(handles.count), kindCode, Int32(perSpan),
                                        buffer.baseAddress, Int32(capacity))
            }
        }
    }
    guard produced > 1 else { return points }
    return (0..<Int(produced)).map { SketchUV(u: out[$0 * 2], v: out[$0 * 2 + 1]) }
}

struct SketchProfile: Codable, Equatable {
    var elementId: String?
    var start: SketchUV
    var radius: Double = 0
    var chain: [SketchSegment] = []
    var standalonePoint: Bool?
    var guideIsIncircle: Bool?
    var ellipse: SketchEllipse?
    var construction: Bool?

    /// Reference-only geometry: still pickable, snappable and constrained, but
    /// excluded from closed-region fills and solid forming.
    var isConstruction: Bool { construction == true }
    var isCircle: Bool { radius > 1e-9 }
    var edgeCount: Int { isCircle || ellipse != nil ? 1 : chain.count }
    var vertexCount: Int { isCircle || ellipse != nil ? 1 : (closed ? chain.count : chain.count + 1) }
    var closed: Bool {
        if ellipse != nil { return true }
        if isCircle { return radius > 0 }
        guard !chain.isEmpty, chain.allSatisfy({ $0.restart == nil }) else { return false }
        guard chain.count >= 2 || chain[0].spline?.isEmpty == false || chain[0].splineKind != nil else { return false }
        return (chain.last?.end ?? start).distance(to: start) <= 1e-7
    }
    var end: SketchUV { isCircle ? start : (chain.last?.end ?? start) }
    var isEmpty: Bool { standalonePoint != true && ellipse == nil && !isCircle && chain.isEmpty }

    func vertex(_ index: Int) -> SketchUV {
        if isCircle { return start }
        return index == 0 ? start : chain[index - 1].end
    }
    func from(_ index: Int) -> SketchUV {
        if isCircle { return start }
        if index == 0 { return start }
        return chain[index].restart ?? chain[index - 1].end
    }
    func to(_ index: Int) -> SketchUV { chain[index].end }
    func splineMode(edge: Int) -> SketchSplineMode? {
        guard chain.indices.contains(edge), let raw = chain[edge].splineKind else { return nil }
        return raw == "control4" ? .control : SketchSplineMode(rawValue: raw)
    }
    func isLegacySpline(_ index: Int) -> Bool {
        !isCircle && chain[index].splineKind == nil && chain[index].spline?.isEmpty == false
    }
    func isSpline(_ index: Int) -> Bool {
        !isCircle && (chain[index].spline?.isEmpty == false || chain[index].splineKind != nil)
    }
    // Fit splines are editable through knots and handles. A control spline is
    // a Bezier control polygon once it has three or more control points; older
    // two-point control strokes can still have preliminary tangent handles.
    func usesSplineHandles(_ index: Int) -> Bool {
        guard chain.indices.contains(index), isSpline(index) else { return false }
        if chain[index].splineKind == "fit" { return true }
        if chain[index].splineKind == "control" {
            return !(chain[index].splineHandles?.isEmpty ?? true)
        }
        return false
    }
    func splineFullPoints(_ index: Int) -> [SketchUV] {
        [from(index)] + (chain[index].spline ?? []) + [to(index)]
    }
    func liesOnAxis(_ index: Int) -> Bool {
        guard isStraight(index) else { return false }
        let a = from(index), b = to(index)
        return (abs(a.u) <= 1e-7 && abs(b.u) <= 1e-7) ||
               (abs(a.v) <= 1e-7 && abs(b.v) <= 1e-7)
    }
    func isStraight(_ index: Int) -> Bool {
        chain.indices.contains(index) && !isCircle && chain[index].through == nil && chain[index].restart == nil && !isSpline(index)
    }
    func length(of index: Int) -> Double {
        if isCircle { return 2 * .pi * radius }
        if isSpline(index) {
            let pieces = splineSamples(edge: index, steps: 32)
            return zip(pieces, pieces.dropFirst()).reduce(0) { $0 + $1.0.distance(to: $1.1) }
        }
        if chain[index].through != nil {
            let pieces = arcSamples(edge: index, steps: 48)
            return zip(pieces, pieces.dropFirst()).reduce(0) { $0 + $1.0.distance(to: $1.1) }
        }
        return from(index).distance(to: to(index))
    }
    func midpoint(_ index: Int) -> SketchUV {
        if isCircle { return SketchUV(u: start.u + radius, v: start.v) }
        if isSpline(index) {
            let samples = splineSamples(edge: index, steps: 24)
            return samples.isEmpty ? from(index) : samples[samples.count / 2]
        }
        if chain[index].through != nil { return arcSamples(edge: index, steps: 2)[1] }
        let a = from(index), b = to(index)
        return SketchUV(u: (a.u + b.u) / 2, v: (a.v + b.v) / 2)
    }

    // Sample the circular arc that starts at `from(edge)`, passes through
    // `through`, and ends at `to(edge)`. Using samples for both drawing and
    // hit-testing keeps the UIKit y-down convention from flipping the sweep.
    func arcGeometry(edge: Int) -> (center: SketchUV, radius: Double, start: Double, sweep: Double)? {
        guard chain.indices.contains(edge) else { return nil }
        let a = from(edge), b = to(edge)
        guard let m = chain[edge].through else { return nil }
        // Solve for the circumcenter relative to the first vertex. The
        // determinant and both numerators use the same order: start, mid, end.
        let x = m.u-a.u, y = m.v-a.v
        let u = b.u-a.u, v = b.v-a.v
        let det = 2*(x*v-y*u)
        let mm = x*x+y*y, bb = u*u+v*v
        guard abs(det) > 1e-14 * max(mm,bb) else { return nil }
        let cx = a.u + (mm*v-bb*y)/det
        let cy = a.v + (bb*x-mm*u)/det
        let r = hypot(a.u - cx, a.v - cy)
        guard r > 1e-9 else { return nil }
        let a0 = atan2(a.v - cy, a.u - cx)
        let a1 = atan2(b.v - cy, b.u - cx)
        let am = atan2(m.v - cy, m.u - cx)
        func positive(_ value: Double) -> Double {
            let wrapped = value.truncatingRemainder(dividingBy: 2 * .pi)
            return wrapped < 0 ? wrapped + 2 * .pi : wrapped
        }
        let ccw = positive(a1 - a0)
        let sweep = positive(am - a0) <= ccw + 1e-9 ? ccw : ccw - 2 * .pi
        return (SketchUV(u:cx,v:cy),r,a0,sweep)
    }

    func arcSamples(edge: Int, steps: Int = 32) -> [SketchUV] {
        if isSpline(edge) { return splineSamples(edge: edge, steps: max(8, steps)) }
        guard let (center,r,a0,sweep) = arcGeometry(edge:edge) else { return [from(edge),to(edge)] }
        let cx = center.u, cy = center.v
        return (0...max(1, steps)).map { index in
            let angle = a0 + sweep * Double(index) / Double(max(1, steps))
            return SketchUV(u: cx + r * cos(angle), v: cy + r * sin(angle))
        }
    }

    // Shared OCCT interpolant: interior knots live in the document, while the
    // exact sampled curve comes from the C++ spline helper so display,
    // hit-testing and the extruded solid always agree.
    func splineSamples(edge: Int, steps: Int = 24) -> [SketchUV] {
        guard chain.indices.contains(edge), isSpline(edge) else {
            return [from(edge), to(edge)]
        }
        return splineCurveSamples(splineFullPoints(edge),
                                  handles: chain[edge].splineHandles ?? [],
                                  kind: splineMode(edge: edge), bounded: chain[edge].splineKind == "control4", steps: steps)
    }

    // Bound projected chord error to 0.12 pt. Use the same polyline for
    // the world overlay and its hit test, independent of document geometry.
    func displayPoints(pointsPerMM: Double) -> [SketchUV] {
        func steps(_ radius: Double, _ sweep: Double) -> Int {
            let r = max(1, radius * pointsPerMM)
            let angle = 2 * acos(1 - 0.12 / r)
            return Int(min(2048, max(8, ceil(abs(sweep) / angle))))
        }
        if let ellipse {
            let count = max(48, steps(max(ellipse.x,ellipse.y),2 * .pi))
            return (0..<count).map { ellipse.point(2 * .pi * Double($0)/Double(count),center:start) }
        }
        if isCircle {
            let count = max(48, steps(radius, 2 * .pi))
            return (0..<count).map { index in
                let angle = 2 * Double.pi * Double(index) / Double(count)
                return SketchUV(u: start.u + radius * cos(angle), v: start.v + radius * sin(angle))
            }
        }
        var points = [start]
        for edge in chain.indices {
            if let arc = arcGeometry(edge: edge) {
                let count = steps(arc.radius, arc.sweep)
                points.append(contentsOf: arcSamples(edge: edge, steps: count).dropFirst())
            } else if isSpline(edge) {
                let count = max(12, min(160, Int(ceil(length(of: edge) * pointsPerMM / 5))))
                points.append(contentsOf: splineSamples(edge: edge, steps: count).dropFirst())
            } else { points.append(to(edge)) }
        }
        return points
    }

    var samplePoints: [SketchUV] {
        if let ellipse { return (0..<64).map { ellipse.point(.pi * Double($0)/32,center:start) } }
        if isCircle {
            return (0..<16).map { i in
                let a = Double(i) * 2 * .pi / 16
                return SketchUV(u: start.u + radius * cos(a), v: start.v + radius * sin(a))
            }
        }
        var points: [SketchUV] = [start]
        for index in chain.indices {
            if isSpline(index) {
                points.append(contentsOf: splineSamples(edge: index, steps: 16).dropFirst())
            } else if chain[index].through != nil {
                points.append(contentsOf: arcSamples(edge: index, steps: 12))
            } else {
                points.append(chain[index].end)
            }
        }
        return points
    }
}

enum SketchConstraintKind: String, Codable, CaseIterable {
    case midpoint, symmetry
    case horizontal, vertical, length, parallel, perpendicular
    case equalLength = "equal_length"
    case concentric, tangent, angle, radius, coincident

    var label: String {
        switch self {
        case .midpoint: return AppText.text("Midpoint")
        case .symmetry: return AppText.text("Symmetry")
        case .horizontal: return AppText.text("Horizontal")
        case .vertical: return AppText.text("Vertical")
        case .length: return AppText.text("Length")
        case .parallel: return AppText.text("Parallel")
        case .perpendicular: return AppText.text("Perpendicular")
        case .equalLength: return AppText.text("Equal length")
        case .concentric: return AppText.text("Concentric")
        case .tangent: return AppText.text("Tangent")
        case .angle: return AppText.text("Angle")
        case .radius: return AppText.text("Radius")
        case .coincident: return AppText.text("Coincident")
        }
    }
    var symbol: String {
        switch self {
        case .midpoint: return "⊙"
        case .symmetry: return "◁┊▷"
        case .horizontal: return "H"
        case .vertical: return "V"
        case .length: return "↔"
        case .parallel: return "∥"
        case .perpendicular: return "⊥"
        case .equalLength: return "＝"
        case .concentric: return "◎"
        case .tangent: return "◠"
        case .angle: return "∠"
        case .radius: return "R"
        case .coincident: return "●"
        }
    }
    static let panelKinds: [SketchConstraintKind] =
        [.parallel, .perpendicular, .tangent, .coincident, .midpoint, .concentric, .horizontal, .vertical, .equalLength, .symmetry]
}

struct SketchConstraint: Codable, Equatable, Identifiable {
    var id: Int32
    var kind: SketchConstraintKind
    var contour: Int = 0
    var vertex: Int = 0
    var edge: Int = 0
    var contourB: Int = 0
    var vertexB: Int = 0
    var edgeB: Int = 0
    var value: Double = 0
}

struct SketchPlane: Codable, Equatable {
    var origin: [Double]
    var normal: [Double]
    var right: [Double]
    var originSIMD: SIMD3<Double> { SIMD3(origin[0], origin[1], origin[2]) }
    var normalSIMD: SIMD3<Double> { SIMD3(normal[0], normal[1], normal[2]) }
    var rightSIMD: SIMD3<Double> { SIMD3(right[0], right[1], right[2]) }
    var upSIMD: SIMD3<Double> { simd_normalize(simd_cross(normalSIMD, rightSIMD)) }
    func world(_ point: SketchUV) -> SIMD3<Double> {
        originSIMD + rightSIMD * point.u + upSIMD * point.v
    }
}

struct SketchPattern: Codable, Equatable, Identifiable {
    let id, first, count, count2: Int
    let sources: [Int]
    let circular, total, total2: Bool
    let u, v, u2, v2, angle: Double

    func contains(_ index: Int) -> Bool {
        sources.contains(index) || isInstance(index)
    }

    func isInstance(_ index: Int) -> Bool {
        (first..<(first + sources.count*(count*count2-1))).contains(index)
    }
}

// A hit belongs to the deepest enclosing contour, independent of drawing order.
func pickedContour(_ hits:[Int],parents:[Int]?) -> Int? {
    guard hits.count>1 else { return hits.first }
    guard let parents else { return nil }
    let containers = Set(hits.compactMap { parents.indices.contains($0) ? parents[$0] : nil })
    let leaves = hits.filter { !containers.contains($0) }
    return leaves.count == 1 ? leaves.first : nil
}

func regionContaining(_ p:SketchUV,profiles:[SketchProfile],parents:[Int]?) -> Int? {
    var hits = [Int]()
    for (ci, profile) in profiles.enumerated() where profile.closed && !profile.isConstruction {
        if let ellipse = profile.ellipse {
            let local = ellipse.local(p,center:profile.start)
            if hypot(local.u/ellipse.x,local.v/ellipse.y) <= 1 { hits.append(ci) }
            continue
        }
        if profile.isCircle {
            if hypot(p.u - profile.start.u, p.v - profile.start.v) <= profile.radius { hits.append(ci) }
            continue
        }
        var vertices = [profile.start]
        for edge in profile.chain.indices {
            if profile.isStraight(edge) {
                vertices.append(profile.to(edge))
            } else {
                vertices.append(contentsOf: profile.arcSamples(edge: edge, steps: 20).dropFirst())
            }
        }
        guard vertices.count >= 3 else { continue }
        var inside = false
        var j = vertices.count - 1
        for i in 0..<vertices.count {
            let a = vertices[i], b = vertices[j]
            if ((a.v > p.v) != (b.v > p.v)) &&
                p.u < (b.u - a.u) * (p.v - a.v) / (b.v - a.v) + a.u {
                inside.toggle()
            }
            j = i
        }
        if inside { hits.append(ci) }
    }
    return pickedContour(hits,parents:parents)
}

struct SketchSnapshot: Codable, Equatable, Identifiable {
    var id: Int32
    var name: String
    var visible: Bool
    var feature: Int32 = 0
    var patterns: [SketchPattern]?
    var parents: [Int]?
    var support: SketchSupportInfo?
    var plane: SketchPlane
    var profiles: [SketchProfile] = []
    var constraints: [SketchConstraint] = []
    /// Read-only diagnostics from constraints::analyze. Not stored in .rad3d;
    /// the core recomputes them for every state snapshot.
    var remainingDof: Int?
    var overConstrained: Bool?
    var analysisFailed: Bool?
    var violated: [Int]?

    var definitionState: SketchDefinitionState {
        .resolve(remainingDof: remainingDof, overConstrained: overConstrained, analysisFailed: analysisFailed)
    }
}

struct SketchSupportInfo: Codable, Equatable {
    var kind: String
    var plane: Int?
    var body: Int?
    var face: Int?
    var origin: [Double]?
    var normal: [Double]?
    var anchor: [Double]?
}

enum SketchPickKind: String, Codable { case vertex, edge, circle }

struct SketchPick: Codable, Equatable, Hashable {
    var kind: SketchPickKind
    var contour: Int
    var index: Int
}

// MARK: - Editable sketch state

enum DimensionKey: Hashable {
    case edge(Int,Int,MeasureField)
    case shape(Int)
    case coordinate(Int,Int,Bool)

    var coordinateTarget: (contour: Int, vertex: Int, y: Bool)? {
        if case let .coordinate(contour, vertex, y) = self { return (contour, vertex, y) }
        return nil
    }
}
