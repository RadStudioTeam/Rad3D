import SwiftUI
import simd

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
    var end: SketchUV
    var through: SketchUV?
    var restart: SketchUV?
    var spline: [SketchUV]?
    var splineKind: String?
    var splineHandles: [SketchUV]?
}

enum SketchSplineMode: String {
    case fit, control

    var title: String { self == .fit ? "拟合" : "控制" }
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
private func firstFitHandles(_ stroke: [SketchUV]) -> [SketchUV] {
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
private func alignedArm(at knot: SketchUV, opposite: SketchUV, length: Double) -> SketchUV? {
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
private struct FitSolution {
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


extension Draft {
    // Adds a new standalone spline or extends an existing one from either
    // endpoint. The stroke is in sketch UV; its first point is the existing
    // endpoint for extensions and its last point is the new endpoint.
    @discardableResult
    mutating func applySplineStroke(mode: SketchSplineMode, stroke raw: [SketchUV],
                                    target: SketchPick? = nil, atEnd: Bool = true) -> SketchPick? {
        var stroke: [SketchUV] = []
        for point in raw {
            if let last = stroke.last, last.distance(to: point) <= 1e-5 { continue }
            stroke.append(point)
        }
        guard stroke.count >= 2, stroke.first!.distance(to: stroke.last!) > 1e-5 else { return nil }
        if let target {
            guard target.contour >= 0, target.contour < profiles.count,
                  target.index >= 0, target.index < profiles[target.contour].chain.count else { return nil }
            var profile = profiles[target.contour]
            guard let storedMode = profile.splineMode(edge: target.index) else { return nil }
            var segment = profile.chain[target.index]
            var full = profile.splineFullPoints(target.index)
            var handles = segment.splineHandles ?? []
            let preliminaryHandles = !handles.isEmpty && handles.count == full.count * 2
            let originalStart = full.first!
            if !atEnd {
                if preliminaryHandles {
                    let count = full.count
                    var reversed = [SketchUV](repeating: SketchUV(u: 0, v: 0), count: count * 2)
                    for i in 0..<count {
                        reversed[2 * i] = handles[2 * (count - 1 - i) + 1]
                        reversed[2 * i + 1] = handles[2 * (count - 1 - i)]
                    }
                    handles = reversed
                }
                full.reverse()
            }
            var uv = stroke
            uv[0] = full.last!
            let newEnd = uv.last!
            guard newEnd.distance(to: full.last!) > 1e-5 else { return nil }
            switch storedMode {
            case .fit:
                guard full.count < 65, var solution = FitSolution(full, handles) else { return nil }
                let end = full.count - 1
                if solution.pins[end] != 0 {
                    guard let arm = alignedArm(at: full[end], opposite: handles[2*end],
                                               length: full[end].distance(to: newEnd)/3) else { return nil }
                    solution.arms[2*end+1] = arm
                }
                solution.insert(newEnd, at: full.count)
                full.append(newEnd)
                guard solution.run(full) else { return nil }
                handles = solution.arms
                segment.splineKind = SketchSplineMode.fit.rawValue
            case .control:
                if preliminaryHandles {
                    // The preliminary fit-like AB curve is replaced by the
                    // quadratic Bezier A-B-C (B is now an external control point).
                    let control = [full.first!, full.last!, newEnd]
                    full = control
                    handles = []
                } else {
                    guard full.count < (segment.splineKind == "control4" ? 65 : 25) else { return nil }
                    full.append(newEnd)
                }
            }
            segment.spline = Array(full.dropFirst().dropLast())
            segment.splineHandles = handles
            segment.end = full.last!
            profile.start = atEnd ? originalStart : full.first!
            profile.chain[target.index] = segment
            profiles[target.contour] = profile
            return target
        }
        var profile = SketchProfile(start: stroke.first!)
        var segment = SketchSegment(end: stroke.last!)
        segment.spline = []
        segment.splineKind = mode == .control ? "control4" : mode.rawValue
        segment.splineHandles = mode == .fit ? firstFitHandles(stroke) : []
        profile.chain = [segment]
        profiles.append(profile)
        return SketchPick(kind: .edge, contour: profiles.count - 1, index: 0)
    }
}

extension Draft {
    // A pick on any part of a spline (its edge or an endpoint vertex) exposes
    // every knot/control point for editing. Fit/control splines are single-edge
    // profiles, so the containing contour identifies the spline.
    var selectedSplineEdges: [(contour: Int, edge: Int)] {
        var result: [(contour: Int, edge: Int)] = []
        var seen = Set<String>()
        for pick in picks where profiles.indices.contains(pick.contour) {
            let profile = profiles[pick.contour]
            switch pick.kind {
            case .edge:
                if profile.chain.indices.contains(pick.index), profile.isSpline(pick.index) {
                    let key = "\(pick.contour):\(pick.index)"
                    if seen.insert(key).inserted { result.append((pick.contour, pick.index)) }
                }
            case .vertex:
                for edge in profile.chain.indices where profile.isSpline(edge) {
                    let key = "\(pick.contour):\(edge)"
                    if seen.insert(key).inserted { result.append((pick.contour, edge)) }
                }
            case .circle:
                break
            }
        }
        return result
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
        case .midpoint: return "中点"
        case .symmetry: return "对称"
        case .horizontal: return "水平"
        case .vertical: return "竖直"
        case .length: return "长度"
        case .parallel: return "平行"
        case .perpendicular: return "垂直"
        case .equalLength: return "等长"
        case .concentric: return "同心"
        case .tangent: return "相切"
        case .angle: return "角度"
        case .radius: return "半径"
        case .coincident: return "重合"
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

struct Draft: Equatable {
    // Layout is sketch-view state and never enters a geometry command.
    var labelOffsets: [DimensionKey: SketchUV] = [:]

    func labelVector(_ delta: CGPoint, canvas: CGSize) -> SketchUV {
        let k = max(0.001,min(canvas.width,canvas.height)/120*scale)
        let c = cos(rotation), s = sin(rotation)
        return SketchUV(u:(c*delta.x+s*delta.y)/k,v:(s*delta.x-c*delta.y)/k)
    }

    func labelPoint(_ key: DimensionKey, from anchor: CGPoint, canvas: CGSize) -> CGPoint? {
        guard let v = labelOffsets[key] else { return nil }
        let k = max(0.001,min(canvas.width,canvas.height)/120*scale)
        return CGPoint(x:anchor.x+k*(v.u*cos(rotation)+v.v*sin(rotation)),
                       y:anchor.y+k*(v.u*sin(rotation)-v.v*cos(rotation)))
    }

    // The first stroke creates the document object. Undo removes that object,
    // but the drawing session and its view remain alive until explicit exit.
    var firstStrokeRedoID: Int32?
    mutating func clearFirstStroke() {
        firstStrokeRedoID = id
        labelOffsets.removeAll()
        id = 0
        profiles.removeAll()
        constraints.removeAll()
        patterns.removeAll()
        parents = nil
        remainingDof = nil
        overConstrained = nil
        analysisFailed = nil
        violated = nil
        picks.removeAll()
        activeContour = nil
        hint = ""
    }

    var id: Int32 = 0
    var name = ""
    // 0 XY, 1 XZ, 2 YZ, 3 selected planar face.  This is only a UI label; the
    // authoritative world-space plane is `plane` and is stored in the document.
    var planeIndex: Int32 = 0
    var support = PickID.zero
    var plane = SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0])
    var profiles: [SketchProfile] = []
    var constraints: [SketchConstraint] = []
    var patterns: [SketchPattern] = []
    var parents: [Int]?
    // Datum-plane or planar-face attachment sent with sketch edits. Only an
    // explicit face binding is persisted as a face reference; unbound legacy
    // sketches keep their fixed plane.
    var supportPayload: SketchSupportInfo? {
        if support.x != 0, support.y != 0 {
            return SketchSupportInfo(kind: "face", body: Int(support.x), face: Int(support.y))
        }
        if (0..<3).contains(planeIndex), Self.isDatumPlane(plane, planeIndex) {
            return SketchSupportInfo(kind: "datum", plane: Int(planeIndex))
        }
        return nil
    }
    static func isDatumPlane(_ plane: SketchPlane, _ index: Int32) -> Bool {
        guard simd_length(plane.originSIMD) < 1e-6 else { return false }
        let expected: (SIMD3<Double>, SIMD3<Double>)
        switch index {
        case 1: expected = (SIMD3(0, -1, 0), SIMD3(1, 0, 0))
        case 2: expected = (SIMD3(1, 0, 0), SIMD3(0, 1, 0))
        default: expected = (SIMD3(0, 0, 1), SIMD3(1, 0, 0))
        }
        return simd_dot(plane.normalSIMD, expected.0) > 0.999999 &&
            simd_dot(plane.rightSIMD, expected.1) > 0.999999
    }
    mutating func adoptSupport(_ info: SketchSupportInfo?, plane snapshotPlane: SketchPlane) {
        guard let info else {
            support = .zero
            planeIndex = Self.inferPlaneIndex(snapshotPlane)
            return
        }
        if info.kind == "face", let body = info.body, let face = info.face, body > 0, face > 0 {
            planeIndex = 3
            support = PickID(UInt32(body), UInt32(face))
        } else if info.kind == "datum" {
            planeIndex = Int32(info.plane ?? 0)
            support = .zero
        } else {
            support = .zero
            planeIndex = Self.inferPlaneIndex(snapshotPlane)
        }
    }
    func isInstance(_ index: Int) -> Bool { patterns.contains { $0.isInstance(index) } }
    var selectedPatterns: [SketchPattern] {
        patterns.filter { pattern in picks.contains { pattern.contains($0.contour) } }
    }
    var picks: [SketchPick] = [] {
        didSet { splinePoint = nil }
    }
    // Transient index in the selected spline, never serialized.
    var splinePoint: Int?

    mutating func removeSplinePoint(_ index: Int) -> Bool {
        guard picks.count == 1, let edge = selectedSplineEdges.first else { return false }
        var segment = profiles[edge.contour].chain[edge.edge]
        guard segment.splineKind != nil, var inner = segment.spline,
              index > 0, index <= inner.count else { return false }
        let full = profiles[edge.contour].splineFullPoints(edge.edge)
        guard full[index-1].distance(to: full[index+1]) > 1e-5 else { return false }
        if let handles = segment.splineHandles, !handles.isEmpty {
            guard var solution = FitSolution(full, handles) else { return false }
            var reduced = full
            reduced.remove(at: index)
            solution.arms.removeSubrange((2*index)..<(2*index+2))
            solution.pins.remove(at: index)
            guard solution.run(reduced) else { return false }
            segment.splineHandles = solution.arms
        }
        inner.remove(at: index-1)
        segment.spline = inner
        profiles[edge.contour].chain[edge.edge] = segment
        splinePoint = nil
        return true
    }

    /// Switch a spline edge between fit and control modes. Single-span fit and
    /// Bezier curves of degree 1...3 convert by exact pole/degree-elevation math;
    /// multi-span curves convert through dense curve samples so handles and
    /// topology never violate core spline validation.
    @discardableResult
    mutating func setSplineMode(_ mode: SketchSplineMode, contour: Int, edge: Int) -> Bool {
        guard profiles.indices.contains(contour) else { return false }
        let profile = profiles[contour]
        guard profile.chain.indices.contains(edge), !profile.isCircle,
              profile.isSpline(edge), let currentMode = profile.splineMode(edge: edge) else { return false }
        if currentMode == mode { return true }
        var segment = profile.chain[edge]
        let full = profile.splineFullPoints(edge)
        guard full.count >= 2 else { return false }

        func distinctPoles(_ poles: [SketchUV]) -> Bool {
            guard poles.count >= 2 else { return false }
            for i in 1..<poles.count where poles[i].distance(to: poles[i - 1]) <= 1e-7 { return false }
            return true
        }

        switch mode {
        case .control:
            let handles = segment.splineHandles ?? []
            if segment.splineKind == "fit", full.count == 2, handles.count == 4 {
                let poles = [full[0], handles[1], handles[2], full[1]]
                if distinctPoles(poles) {
                    segment.splineKind = "control"
                    segment.spline = [poles[1], poles[2]]
                    segment.splineHandles = []
                    segment.end = poles[3]
                    break
                }
            }
            let dense = profile.splineSamples(edge: edge, steps: 64)
            guard dense.count >= 2 else { return false }
            let target = min(24, max(6, full.count * 2))
            let poles = resampleSplineStroke(dense, spans: target - 1)
            guard poles.count <= 65, distinctPoles(poles) else { return false }
            segment.splineKind = "control4"
            segment.spline = Array(poles.dropFirst().dropLast())
            segment.splineHandles = []
            segment.end = poles.last!
        case .fit:
            let poles = full
            let cubic: [SketchUV]?
            switch poles.count {
            case 2:
                let a = poles[0], b = poles[1]
                cubic = [a,
                         SketchUV(u: (2*a.u + b.u)/3, v: (2*a.v + b.v)/3),
                         SketchUV(u: (a.u + 2*b.u)/3, v: (a.v + 2*b.v)/3), b]
            case 3:
                let a = poles[0], b = poles[1], c = poles[2]
                cubic = [a,
                         SketchUV(u: (a.u + 2*b.u)/3, v: (a.v + 2*b.v)/3),
                         SketchUV(u: (2*b.u + c.u)/3, v: (2*b.v + c.v)/3), c]
            case 4:
                cubic = poles
            default:
                cubic = nil
            }
            if let c = cubic {
                segment.splineKind = "fit"
                segment.spline = []
                segment.splineHandles = [c[0], c[1], c[2], c[3]]
                segment.end = c[3]
                break
            }
            let dense = profile.splineSamples(edge: edge, steps: 64)
            guard dense.count >= 2 else { return false }
            let count = min(16, max(4, min(poles.count, 12)))
            let knots = resampleSplineStroke(dense, spans: count - 1)
            guard knots.count == count, distinctPoles(knots) else { return false }
            var initial: [SketchUV] = []
            for i in knots.indices {
                let prev = knots[max(0, i - 1)], next = knots[min(knots.count - 1, i + 1)]
                let tx = (next.u - prev.u) / 6, ty = (next.v - prev.v) / 6
                initial.append(SketchUV(u: knots[i].u - tx, v: knots[i].v - ty))
                initial.append(SketchUV(u: knots[i].u + tx, v: knots[i].v + ty))
            }
            guard var solution = FitSolution(knots, initial), solution.run(knots) else { return false }
            segment.splineKind = "fit"
            segment.spline = Array(knots.dropFirst().dropLast())
            segment.splineHandles = solution.arms
            segment.end = knots.last!
        }
        profiles[contour].chain[edge] = segment
        return true
    }
    var activeContour: Int?
    var snap = true
    var showDimensions = true
    var showRelations = true
    var showAllMeasurements = false
    var automaticRelations = true
    /// Derived by the core from the current constraint system; never persisted.
    var remainingDof: Int?
    var overConstrained: Bool?
    var analysisFailed: Bool?
    var violated: [Int]?

    /// Blue = under-defined, green = fully defined, red = error. All current
    /// constraints are translation-invariant, so exactly two irreducible
    /// translation DOF mark a shape whose form is fully defined.
    var definitionState: SketchDefinitionState {
        .resolve(remainingDof: remainingDof, overConstrained: overConstrained, analysisFailed: analysisFailed)
    }

    static func gridInterval(_ pointsPerMM: CGFloat) -> CGFloat {
        let minimum = 14 / max(0.001, pointsPerMM)
        let decade = pow(CGFloat(10), floor(log10(minimum)))
        return [1, 2, 5, 10].map { CGFloat($0) * decade }.first { $0 >= minimum } ?? decade * 10
    }
    var paused = false
    var rotation: CGFloat = 0
    var hint = ""
    var outline: [CGPoint] = []
    var center = CGPoint(x: 30, y: 20)
    var scale: CGFloat = 1
    var offset: CGSize = .zero

    init() {}

    init(plane: Int32 = 0, support: PickID = .zero, scene: SceneMesh? = nil) {
        self.planeIndex = plane
        self.support = support
        var n = [SIMD3<Double>(0, 0, 1), SIMD3(0, -1, 0), SIMD3(1, 0, 0)][Int(min(max(plane, 0), 2))]
        var elevation = 0.0
        if plane == 3, let m = scene?.metrics.first(where: {
            $0.kind == 0 && $0.body == support.x && $0.element == support.y
        }) {
            n = SIMD3(m.nx, m.ny, m.nz)
            elevation = dot(n, SIMD3(m.x, m.y, m.z))
        }
        let right = abs(n.x) < 0.99 ? SIMD3<Double>(1, 0, 0) : SIMD3<Double>(0, 1, 0)
        let up = normalize(cross(n, right)), u = normalize(cross(up, n))
        self.plane = SketchPlane(origin: (n * elevation).array, normal: n.array, right: u.array)
        guard let scene, let lines = scene.buffers["segments"] else { return }
        lines.withUnsafeBytes { raw in
            let floats = raw.bindMemory(to: Float.self)
            for i in stride(from: 0, to: floats.count, by: 6) {
                let a = SIMD3(Double(floats[i]), Double(floats[i + 1]), Double(floats[i + 2]))
                let b = SIMD3(Double(floats[i + 3]), Double(floats[i + 4]), Double(floats[i + 5]))
                if plane == 3 && max(abs(dot(a, n) - elevation), abs(dot(b, n) - elevation)) > 0.0001 { continue }
                for p in [a, b] { outline.append(CGPoint(x: dot(p, u), y: dot(p, up))) }
            }
        }
        fitToContent()
    }

    init(snapshot: SketchSnapshot, planeIndex: Int32? = nil, scene: SceneMesh? = nil) {
        id = snapshot.id
        name = snapshot.name
        plane = snapshot.plane
        profiles = snapshot.profiles
        constraints = snapshot.constraints
        patterns = snapshot.patterns ?? []
        parents = snapshot.parents
        remainingDof = snapshot.remainingDof
        overConstrained = snapshot.overConstrained
        analysisFailed = snapshot.analysisFailed
        violated = snapshot.violated
        if let index = planeIndex {
            self.planeIndex = index
            support = .zero
        } else {
            adoptSupport(snapshot.support, plane: snapshot.plane)
        }
        activeContour = profiles.indices.last(where: { profiles[$0].standalonePoint != true && !profiles[$0].closed && !isInstance($0) })
        if let scene, let lines = scene.buffers["segments"] {
            let n = snapshot.plane.normalSIMD, u = snapshot.plane.rightSIMD, up = snapshot.plane.upSIMD
            let origin = snapshot.plane.originSIMD
            lines.withUnsafeBytes { raw in
                let floats = raw.bindMemory(to: Float.self)
                for i in stride(from: 0, to: floats.count, by: 6) {
                    let a = SIMD3(Double(floats[i]), Double(floats[i + 1]), Double(floats[i + 2])) - origin
                    let b = SIMD3(Double(floats[i + 3]), Double(floats[i + 4]), Double(floats[i + 5])) - origin
                    if self.planeIndex == 3 && max(abs(dot(a, n)), abs(dot(b, n))) > 0.0001 { continue }
                    for p in [a, b] { outline.append(CGPoint(x: dot(p, u), y: dot(p, up))) }
                }
            }
        }
        fitToContent()
    }

    static func inferPlaneIndex(_ plane: SketchPlane) -> Int32 {
        let n = plane.normalSIMD
        guard simd_length(plane.originSIMD) < 1e-6 else { return 3 }
        if abs(n.z) > 0.999, abs(plane.rightSIMD.x) > 0.999 { return 0 }
        if abs(n.y + 1) < 0.001, abs(plane.rightSIMD.x) > 0.999 { return 1 }
        if abs(n.x - 1) < 0.001, abs(plane.rightSIMD.y) > 0.999 { return 2 }
        return 3
    }

    mutating func fitToContent(canvas: CGSize = .zero) {
        // Leave room on both sides for tools, point badges and dimensions.
        let side = min(canvas.width, canvas.height)
        let span = side > 0 ? min(88, max(32, 120 * (canvas.width - 320) / side)) : 68
        var points: [SketchUV] = []
        for profile in profiles { points.append(contentsOf: profile.samplePoints) }
        if let lowU = points.map(\.u).min(), let highU = points.map(\.u).max(),
           let lowV = points.map(\.v).min(), let highV = points.map(\.v).max() {
            center = CGPoint(x: (lowU + highU) / 2, y: (lowV + highV) / 2)
            scale = min(10, span / max(1, max(highU - lowU, highV - lowV)))
        } else if let lowX = outline.map(\.x).min(), let highX = outline.map(\.x).max(),
                  let lowY = outline.map(\.y).min(), let highY = outline.map(\.y).max() {
            center = CGPoint(x: (lowX + highX) / 2, y: (lowY + highY) / 2)
            scale = min(10, span / max(1, max(highX - lowX, highY - lowY)))
        }
    }

    /// Place the sketch coordinate origin (U=0, V=0) at the centre of the
    /// canvas. The scale still fits everything around that origin, unlike
    /// `fitToContent`, which centres the content's own bounding box.
    mutating func centerOnSketchOrigin() {
        var extent = 0.0
        for profile in profiles {
            for point in profile.samplePoints {
                extent = max(extent, max(abs(Double(point.u)), abs(Double(point.v))))
            }
        }
        for point in outline {
            extent = max(extent, max(abs(Double(point.x)), abs(Double(point.y))))
        }
        center = .zero
        offset = .zero
        rotation = 0
        scale = extent > 1e-9 ? min(10, 88 / max(1, extent * 2)) : 1
    }

    /// Current canvas rotation folded into (-π, π], in radians. A full turn
    /// therefore reads as upright again instead of showing a stale reset.
    var normalizedViewRotation: CGFloat {
        var angle = rotation.truncatingRemainder(dividingBy: 2 * .pi)
        if angle > .pi { angle -= 2 * .pi }
        if angle <= -.pi { angle += 2 * .pi }
        return angle
    }

    var isViewRotated: Bool {
        abs(normalizedViewRotation) > 0.25 * .pi / 180
    }

    /// Restore the upright view without changing the user's pan or zoom.
    mutating func realignView() {
        rotation = 0
    }

    var isEmpty: Bool { profiles.isEmpty }
    var hasSpline: Bool {
        profiles.contains { $0.chain.contains { $0.spline?.isEmpty == false || $0.splineKind != nil } }
    }
    var canStartPattern: Bool {
        !paused && id != 0 && !isEmpty && !picks.isEmpty &&
            picks.allSatisfy { profiles.indices.contains($0.contour) }
    }
    var ready: Bool {
        let solid = profiles.filter { !$0.isConstruction }
        return solid.contains(where: \.closed) && openProfiles == 0
    }
    var openProfiles: Int { profiles.filter { !$0.isConstruction && !$0.closed && $0.standalonePoint != true }.count }
    var planeLabel: String { ["XY", "XZ", "YZ", "面"][Int(min(max(planeIndex, 0), 3))] }
    var nextConstraintID: Int32 { (constraints.map(\.id).max() ?? 0) + 1 }

    mutating func apply(_ snapshot: SketchSnapshot) {
        firstStrokeRedoID = nil
        id = snapshot.id
        name = snapshot.name
        plane = snapshot.plane
        if snapshot.profiles.count < profiles.count ||
            zip(profiles,snapshot.profiles).contains(where:{ $0.edgeCount != $1.edgeCount }) {
            labelOffsets.removeAll()
        }
        profiles = snapshot.profiles
        constraints = snapshot.constraints
        patterns = snapshot.patterns ?? []
        parents = snapshot.parents
        remainingDof = snapshot.remainingDof
        overConstrained = snapshot.overConstrained
        analysisFailed = snapshot.analysisFailed
        violated = snapshot.violated
        adoptSupport(snapshot.support, plane: snapshot.plane)
        picks = picks.filter { pick in
            guard pick.contour < profiles.count else { return false }
            let p = profiles[pick.contour]
            switch pick.kind {
            case .vertex: return pick.index < p.vertexCount
            case .edge: return pick.index < p.edgeCount
            case .circle: return p.isCircle || p.ellipse != nil
            }
        }
        if let activeContour, activeContour < profiles.count, !isInstance(activeContour), profiles[activeContour].standalonePoint != true, !profiles[activeContour].closed {
            self.activeContour = activeContour
        } else {
            activeContour = profiles.indices.last(where: { profiles[$0].standalonePoint != true && !profiles[$0].closed && !isInstance($0) })
        }
    }

    mutating func addCircle(center: SketchUV, radius: Double) {
        guard radius > 1e-6 else { return }
        let index = profiles.count
        profiles.append(SketchProfile(start: center, radius: radius, chain: []))
        constraints.append(SketchConstraint(id: nextConstraintID, kind: .radius, contour: index, value: radius))
        activeContour = nil
    }

    // Continue the currently open contour when the stroke starts at its last
    // point; otherwise start an independent contour. Axis snapping is recorded
    // as an automatic H/V constraint, matching Shapr3D's draw-and-constrain flow.
    @discardableResult
    mutating func addSegment(from a: SketchUV, to b: SketchUV, through: SketchUV?,
                             automatic: SketchConstraintKind? = nil) -> Int? {
        guard a.distance(to: b) > 1e-7 else { return nil }
        var index: Int
        if let current = activeContour, current < profiles.count, !isInstance(current), profiles[current].standalonePoint != true, !profiles[current].closed,
           profiles[current].end.distance(to: a) <= 1e-7 {
            index = current
        } else if let current = profiles.indices.last(where: { profiles[$0].standalonePoint != true && !profiles[$0].closed && !isInstance($0) && profiles[$0].end.distance(to: a) <= 1e-7 }) {
            index = current
        } else {
            profiles.append(SketchProfile(start: a))
            index = profiles.count - 1
        }
        profiles[index].chain.append(SketchSegment(end: b, through: through))
        let edge = profiles[index].chain.count - 1
        if through == nil, let automatic, automatic == .horizontal || automatic == .vertical {
            constraints.append(SketchConstraint(id: nextConstraintID, kind: automatic, contour: index, edge: edge))
        }
        activeContour = profiles[index].closed ? nil : index
        return index
    }

    // A spline is one edge with interior interpolating knots. Like addSegment
    // it continues an open contour whose end is the snapped start point, or
    // starts a new contour; closing on the start yields a single closed spline.
    @discardableResult
    mutating func addSpline(from a: SketchUV, to b: SketchUV, knots: [SketchUV]) -> Int? {
        guard !knots.isEmpty else { return nil }
        var index: Int
        if a.distance(to: b) <= 1e-7 {
            // A closed spline is a standalone loop, like a circle; never append
            // it onto an unrelated open chain that happens to end there.
            profiles.append(SketchProfile(start: a))
            index = profiles.count - 1
        } else if let current = activeContour, current < profiles.count, !isInstance(current),
           profiles[current].standalonePoint != true, !profiles[current].closed, profiles[current].end.distance(to: a) <= 1e-7 {
            index = current
        } else if let current = profiles.indices.last(where: {
            profiles[$0].standalonePoint != true && !profiles[$0].closed && !isInstance($0) && profiles[$0].end.distance(to: a) <= 1e-7
        }) {
            index = current
        } else {
            profiles.append(SketchProfile(start: a))
            index = profiles.count - 1
        }
        profiles[index].chain.append(SketchSegment(end: b, spline: knots))
        activeContour = profiles[index].closed ? nil : index
        return index
    }
}

extension Array where Element == Double {
    var simd3: SIMD3<Double> { SIMD3(self[0], self[1], self[2]) }
}
extension SIMD3 where Scalar == Double {
    var array: [Double] { [x, y, z] }
}

// MARK: - Selection-to-constraint mapping

extension Draft {
    private func valid(_ index: Int) -> SketchProfile? {
        profiles.indices.contains(index) ? profiles[index] : nil
    }
    private func straight(_ pick: SketchPick) -> Bool {
        guard pick.kind == .edge, let p = valid(pick.contour) else { return false }
        return p.isStraight(pick.index)
    }
    private func circle(_ pick: SketchPick) -> Bool {
        pick.kind == .circle && valid(pick.contour)?.isCircle == true
    }

    func canAdd(_ kind: SketchConstraintKind) -> Bool {
        switch kind {
        case .horizontal, .vertical:
            return picks.count == 1 && straight(picks[0])
        case .equalLength, .parallel, .perpendicular, .symmetry:
            return picks.count == 2 && straight(picks[0]) && straight(picks[1]) &&
                !(picks[0].contour == picks[1].contour && picks[0].index == picks[1].index)
        case .midpoint:
            guard picks.count == 2, let line = picks.first(where: straight),
                  let point = picks.first(where: { $0.kind == .vertex }) else { return false }
            let p = profiles[line.contour]
            let end = p.closed && line.index+1 == p.chain.count ? 0 : line.index+1
            return point.contour != line.contour || (point.index != line.index && point.index != end)
        case .coincident:
            return picks.count == 2 && picks[0].kind == .vertex && picks[1].kind == .vertex &&
                !(picks[0].contour == picks[1].contour && picks[0].index == picks[1].index)
        case .concentric:
            return picks.count == 2 && circle(picks[0]) && circle(picks[1]) &&
                picks[0].contour != picks[1].contour
        case .tangent:
            guard picks.count == 2 else { return false }
            if circle(picks[0]) && circle(picks[1]) { return picks[0].contour != picks[1].contour }
            return (straight(picks[0]) && circle(picks[1])) || (circle(picks[0]) && straight(picks[1]))
        case .angle, .length, .radius:
            return false
        }
    }

    func makeConstraint(_ kind: SketchConstraintKind) -> SketchConstraint? {
        guard canAdd(kind) else { return nil }
        var c = SketchConstraint(id: 0, kind: kind)
        switch kind {
        case .horizontal, .vertical:
            let a = picks[0]
            c.contour = a.contour
            c.edge = a.index
        case .equalLength, .parallel, .perpendicular, .symmetry:
            let a = picks[0], b = picks[1]
            c.contour = a.contour; c.edge = a.index
            c.contourB = b.contour; c.edgeB = b.index
        case .midpoint:
            guard let line = picks.first(where: straight),
                  let point = picks.first(where: { $0.kind == .vertex }) else { return nil }
            c.contour = line.contour; c.edge = line.index
            c.contourB = point.contour; c.vertexB = point.index
        case .coincident:
            let a = picks[0], b = picks[1]
            c.contour = a.contour; c.vertex = a.index
            c.contourB = b.contour; c.vertexB = b.index
        case .concentric:
            let a = picks[0], b = picks[1]
            c.contour = a.contour; c.contourB = b.contour
        case .tangent:
            let a = picks[0], b = picks[1]
            if circle(a) && straight(b) {
                c.contour = b.contour; c.edge = b.index; c.contourB = a.contour
            } else if circle(a) && circle(b) {
                c.contour = a.contour; c.contourB = b.contour
            } else {
                c.contour = a.contour; c.edge = a.index; c.contourB = b.contour
            }
        default:
            return nil
        }
        return c
    }

    var dimensionTarget: (title: String, value: Double, contour: Int, edge: Int)? {
        guard picks.count == 1 else { return nil }
        let pick = picks[0]
        guard let p = valid(pick.contour), p.polygonGuide == nil else { return nil }
        if pick.kind == .circle, p.isCircle {
            return ("半径 R", p.radius, pick.contour, 0)
        }
        if pick.kind == .edge, let arc = p.arcGeometry(edge:pick.index) {
            return ("半径 R",arc.radius,pick.contour,pick.index)
        }
        if pick.kind == .edge, p.isStraight(pick.index) {
            let a = p.from(pick.index), b = p.to(pick.index)
            return ("长度", a.distance(to: b), pick.contour, pick.index)
        }
        return nil
    }

    func dimensionValue(contour: Int, edge: Int) -> SketchConstraint? {
        constraints.first { ($0.kind == .length && $0.contour == contour && $0.edge == edge) ||
            ($0.kind == .radius && $0.contour == contour) }
    }

    func constraintCount(kind: SketchConstraintKind) -> Int {
        constraints.filter { $0.kind == kind }.count
    }

    /// Local motion only forwards H/V/coincident to `rad_motion_update_v2`;
    /// other persistent constraints need a shared-solver drag preview.
    var needsSolverDrag: Bool {
        constraints.contains { c in
            switch c.kind {
            case .horizontal, .vertical, .coincident: return false
            default: return true
            }
        }
    }

    /// Standalone point currently selected as a single `.vertex` pick.
    var pointCoordinateTarget: (contour: Int, vertex: Int, point: SketchUV)? {
        guard picks.count == 1, let pick = picks.first, pick.kind == .vertex,
              profiles.indices.contains(pick.contour) else { return nil }
        let p = profiles[pick.contour]
        guard p.standalonePoint == true, pick.index == 0, p.vertexCount == 1 else { return nil }
        return (pick.contour, 0, p.start)
    }

    var pointCoordinates: (x: Double, y: Double)? {
        guard let target = pointCoordinateTarget else { return nil }
        return (target.point.u, target.point.v)
    }

    /// Core `constraints::editPoint` JSON command (`action == "move"`) for one
    /// vertex or standalone point. Validates before building the payload.
    func pointCoordinateCommand(contour: Int, vertex: Int, y: Bool, value: Double) -> SketchCommand? {
        guard value.isFinite, abs(value) <= 100000, profiles.indices.contains(contour) else { return nil }
        let p = profiles[contour]
        guard vertex >= 0, vertex < p.vertexCount else { return nil }
        let current = p.vertex(vertex)
        guard current.u.isFinite, current.v.isFinite else { return nil }
        var command = SketchCommand(action: "move", id: id)
        command.contour = contour
        command.vertex = vertex
        command.u = y ? current.u : value
        command.v = y ? value : current.v
        return command
    }
}

// MARK: - JSON bridge payloads

struct SketchPlaneJSON: Codable {
    var origin: [Double]
    var normal: [Double]
    var right: [Double]
    init(_ plane: SketchPlane) {
        origin = plane.origin; normal = plane.normal; right = plane.right
    }
}

struct SketchPointMove: Codable, Equatable {
    var contour: Int
    var vertex: Int
    var u: Double
    var v: Double
}

struct SketchCommand: Codable {
    var action: String
    var id: Int32
    var name: String?
    var visible: Bool?
    var plane: SketchPlane?
    var profiles: [SketchProfile]?
    var constraints: [SketchConstraint]?
    var support: SketchSupportInfo?
    var constraint: SketchConstraint?
    var contour: Int?
    var edge: Int?
    var value: Double?
    var constraintId: Int32?
    var vertex: Int?
    var u: Double?
    var v: Double?
    var contours: [Int]?
    var count: Int?
    var total: Bool?
    var count2: Int?
    var u2: Double?
    var v2: Double?
    var total2: Bool?
    var linked: Bool?
    var patternId: Int?
    var path: [SketchUV]?
    var picks: [SketchPick]?
    var points: [SketchPointMove]?
    var field: String?

    static func put(_ draft: Draft) -> SketchCommand {
        SketchCommand(action: "put", id: draft.id, name: draft.name, visible: true,
                      plane: draft.plane, profiles: draft.profiles, constraints: draft.constraints,
                      support: draft.supportPayload)
    }
    static func delete(_ id: Int32) -> SketchCommand { SketchCommand(action: "delete", id: id) }
    static func copy(_ id: Int32) -> SketchCommand { SketchCommand(action: "copy", id: id) }
    static func rename(_ id: Int32, _ name: String) -> SketchCommand {
        SketchCommand(action: "rename", id: id, name: name)
    }
    static func visibility(_ id: Int32, _ visible: Bool) -> SketchCommand {
        SketchCommand(action: "visibility", id: id, visible: visible)
    }
    static func addConstraint(_ id: Int32, _ constraint: SketchConstraint) -> SketchCommand {
        var c = constraint
        c.id = 0
        return SketchCommand(action: "constraint", id: id, constraint: c)
    }
    static func dimension(_ id: Int32, contour: Int, edge: Int, value: Double) -> SketchCommand {
        SketchCommand(action: "dimension", id: id, contour: contour, edge: edge, value: value)
    }
    static func removeConstraint(_ id: Int32, constraint: Int32) -> SketchCommand {
        SketchCommand(action: "removeConstraint", id: id, constraintId: constraint)
    }
    static func rebuild(_ id: Int32) -> SketchCommand { SketchCommand(action: "rebuild", id: id) }
    static func erase(_ id: Int32, picks: [SketchPick]) -> SketchCommand {
        SketchCommand(action: "erase", id: id, picks: picks)
    }
    static func movePoints(_ id: Int32, moves: [SketchPointMove]) -> SketchCommand {
        var command = SketchCommand(action: "movePoints", id: id)
        command.points = moves
        return command
    }
    static func arcDimension(_ id: Int32, contour: Int, edge: Int, field: MeasureField,
                             value: Double, currentRadius: Double? = nil) -> SketchCommand? {
        let code: String
        switch field {
        case .radius: code = "radius"
        case .sweep: code = "sweep"
        case .arcLength: code = "arcLength"
        default: return nil
        }
        guard value.isFinite, value > 1e-7, value <= 100000, contour >= 0, edge >= 0 else { return nil }
        if field == .sweep, !(value * Double.pi / 180.0 < 2 * Double.pi - 1e-12) { return nil }
        if field == .arcLength, let r = currentRadius,
           !(r > 1e-7 && value / r < 2 * Double.pi - 1e-12) { return nil }
        var command = SketchCommand(action: "arcDimension", id: id)
        command.contour = contour
        command.edge = edge
        command.field = code
        command.value = value
        return command
    }
    static func lineDirection(_ id: Int32, contour: Int, edge: Int, value: Double) -> SketchCommand? {
        guard value.isFinite, abs(value) <= 100000 else { return nil }
        var command = SketchCommand(action: "lineDirection", id: id)
        command.contour = contour
        command.edge = edge
        command.value = value
        return command
    }
}

enum MeasureField: String, CaseIterable {
    case length = "长度", radius = "半径", sweep = "圆心角", arcLength = "弧长", direction = "方向角"
    case start = "起点", end = "终点", middle = "中点", center = "圆心"
    var degrees: Bool { self == .sweep || self == .direction }
    var coordinate: Bool { [.start,.end,.middle,.center].contains(self) }
}

struct EdgeMeasurements {
    let pick: SketchPick
    let a,b: SketchUV
    let center: SketchUV?
    let sweep: Double
    let radius: Double
    let splineEdge: Bool
    let splineMiddle: SketchUV?
    let splineLength: Double
    private let shared: rad_measure?
    var circle: Bool { pick.kind == .circle }
    var arc: Bool { center != nil && !circle }
    var sharedBacked: Bool { shared != nil }
    var span: Double { arc ? radius * abs(sweep) : splineEdge ? splineLength : a.distance(to: b) }
    var angle: Double { atan2(b.v-a.v,b.u-a.u) }
    var fields: [MeasureField] {
        circle ? [.radius] : arc ? [.radius,.sweep,.arcLength] : splineEdge ? [] : [.length,.direction]
    }
    var points: [MeasureField] {
        circle ? [.center] : arc ? [.start,.middle,.end,.center] : splineEdge ? [] : [.start,.middle,.end]
    }
    init?(_ d: Draft) {
        guard let pick = d.picks.last, d.profiles.indices.contains(pick.contour) else { return nil }
        let p = d.profiles[pick.contour]
        guard p.ellipse == nil else { return nil }
        self.pick = pick
        let isSpline = pick.kind == .edge && p.chain.indices.contains(pick.index) && p.isSpline(pick.index)
        self.splineEdge = isSpline
        if isSpline {
            let samples = p.splineSamples(edge: pick.index, steps: 24)
            self.splineMiddle = samples.isEmpty ? nil : samples[samples.count / 2]
            self.splineLength = zip(samples, samples.dropFirst()).reduce(0) { $0 + $1.0.distance(to: $1.1) }
        } else {
            self.splineMiddle = nil
            self.splineLength = 0
        }
        if let shared = SharedMeasure.measure(d,pick:pick) {
            self.shared = shared
            a = SketchUV(u:shared.a.u,v:shared.a.v)
            b = SketchUV(u:shared.b.u,v:shared.b.v)
            center = shared.kind == UInt32(RAD_MEASURE_LINE) ? nil :
                SketchUV(u:shared.center.u,v:shared.center.v)
            sweep = shared.sweep
            radius = shared.radius
            return
        }
        self.shared = nil
        if pick.kind == .circle && p.isCircle {
            a = p.start; b = p.start; center = p.start; radius = p.radius; sweep = 2 * .pi
            return
        }
        guard pick.kind == .edge, p.chain.indices.contains(pick.index) else { return nil }
        a = p.from(pick.index); b = p.to(pick.index)
        if isSpline { center = nil; sweep = 0; radius = 0; return }
        if let geometry = p.arcGeometry(edge:pick.index) {
            center = geometry.center; sweep = geometry.sweep; radius = geometry.radius
        } else {
            guard p.isStraight(pick.index) else { return nil }
            center = nil; sweep = 0; radius = 0
        }
    }
    func polar(_ fraction: Double, r: Double, turn: Double) -> SketchUV {
        let c = center ?? a
        let t = atan2(a.v-c.v,a.u-c.u) + turn*fraction
        return SketchUV(u:c.u+r*cos(t),v:c.v+r*sin(t))
    }
    func point(_ f: MeasureField) -> SketchUV {
        if let shared, let point = SharedMeasure.point(shared,field:f) { return point }
        switch f {
        case .start: return a
        case .end: return b
        case .center: return center ?? a
        case .middle where splineEdge: return splineMiddle ?? SketchUV(u:(a.u+b.u)/2,v:(a.v+b.v)/2)
        default: return arc ? polar(0.5,r:radius,turn:sweep) : SketchUV(u:(a.u+b.u)/2,v:(a.v+b.v)/2)
        }
    }
    func value(_ f: MeasureField, y: Bool = false) -> Double {
        if let shared, let value = SharedMeasure.value(shared,field:f,y:y) { return value }
        switch f {
        case .length: return splineEdge ? splineLength : a.distance(to:b)
        case .radius: return radius
        case .sweep: return abs(sweep)*180 / .pi
        case .arcLength: return radius*abs(sweep)
        case .direction: return angle*180 / .pi
        default: return y ? point(f).v : point(f).u
        }
    }
    func command(_ draft: Draft, field: MeasureField, y: Bool, value: Double) -> SketchCommand? {
        if shared != nil { return sharedCommand(draft,field:field,y:y,value:value) }
        return legacyCommand(draft,field:field,y:y,value:value)
    }

    private func sharedCommand(_ draft: Draft, field: MeasureField, y: Bool,
                               value: Double) -> SketchCommand? {
        if draft.id != 0, !splineEdge, !draft.hasSpline {
            if arc, field == .radius || field == .sweep || field == .arcLength {
                return SketchCommand.arcDimension(draft.id, contour: pick.contour, edge: pick.index,
                                                  field: field, value: value, currentRadius: radius)
            }
            if !arc, !circle, field == .direction {
                return SketchCommand.lineDirection(draft.id, contour: pick.contour, edge: pick.index, value: value)
            }
        }
        guard !splineEdge, !draft.hasSpline else { return nil }
        guard let code = SharedMeasure.fieldCode(field) else { return nil }
        let (sourceProfiles,sourceSegments) = SharedSelection.geometry(draft)
        var outProfiles = [rad_profile_view](repeating:rad_profile_view(),count:sourceProfiles.count)
        var outSegments = [rad_segment_view](repeating:rad_segment_view(),count:sourceSegments.count)
        var result = rad_edit_result()
        let status = rad_measure_edit_v1(
            sourceProfiles, UInt32(sourceProfiles.count), sourceSegments, UInt32(sourceSegments.count),
            SharedSelection.rawPick(pick), code, y ? 1 : 0, value,
            &outProfiles, &outSegments, &result)
        guard status == 1 else { return nil }
        if result.kind == UInt32(RAD_EDIT_DIMENSION) {
            return .dimension(draft.id,contour:Int(result.contour),edge:Int(result.index),
                              value:result.value)
        }
        guard result.kind == UInt32(RAD_EDIT_RESHAPE) else { return nil }
        let updated = SharedSelection.apply(draft,profiles:outProfiles,segments:outSegments)
        var command = SketchCommand.put(updated)
        command.action = "reshape"
        return command
    }

    private func legacyCommand(_ draft: Draft, field: MeasureField, y: Bool,
                               value: Double) -> SketchCommand? {
        guard value.isFinite, abs(value)<=100000, value>0 || field.coordinate || field == .direction else { return nil }
        let ci = pick.contour, i = pick.index
        if field == .length || (circle && field == .radius) {
            return .dimension(draft.id,contour:ci,edge:i,value:value)
        }
        var p = draft.profiles[ci]
        var first = a, last = b
        if field.coordinate {
            let old = point(field)
            let du = y ? 0 : value-old.u, dv = y ? value-old.v : 0
            func moved(_ v: SketchUV) -> SketchUV { SketchUV(u:v.u+du,v:v.v+dv) }
            if field != .end { first = moved(a) }
            if field != .start { last = moved(b) }
            if arc && (field == .center || field == .middle) {
                p.chain[i].through = moved(point(.middle))
            }
        } else if field == .direction {
            let t = value * .pi/180, len = a.distance(to:b)
            last = SketchUV(u:a.u+len*cos(t),v:a.v+len*sin(t))
        } else {
            let r = field == .radius ? value : radius
            let magnitude = field == .sweep ? value * .pi/180 : field == .arcLength ? value/r : abs(sweep)
            guard magnitude > 0, magnitude < 2 * .pi else { return nil }
            let turn = sweep < 0 ? -magnitude : magnitude
            first = polar(0,r:r,turn:turn)
            last = polar(1,r:r,turn:turn)
            p.chain[i].through = polar(0.5,r:r,turn:turn)
        }
        return reshape(draft,p,first,last)
    }

    // Compute from the original geometry to avoid accumulating drag error.
    func dragged(_ draft: Draft, from origin: SketchUV, to tip: SketchUV, resize: Bool) -> SketchCommand? {
        if resize {
            guard arc, let center else { return nil }
            let r = radius + tip.distance(to:center) - origin.distance(to:center)
            return command(draft,field:.radius,y:false,value:max(0.05,r))
        }
        if let shared = SharedSketchMotion(draft).update(from:origin,to:tip,tolerance:0) {
            return shared.command
        }
        return SketchMotion(draft).update(from:origin,to:tip,tolerance:0)?.command
    }

    private func reshape(_ draft: Draft,_ profile: SketchProfile,_ first: SketchUV,_ last: SketchUV) -> SketchCommand {
        var d = draft, p = profile
        let ci = pick.contour, i = pick.index
        if circle { p.start = first }
        else {
            let closed = p.closed
            if i == 0 {
                p.start = first
                if closed { p.chain[p.chain.count-1].end = first }
            } else { p.chain[i-1].end = first }
            p.chain[i].end = last
            if closed && i == p.chain.count-1 { p.start = last }
        }
        d.profiles[ci] = p
        var command = SketchCommand.put(d)
        command.action = "reshape"
        return command
    }
}

// Build connectivity once at Pencil down. A closed chain's last end and
// first point refer to one vertex. A restart has its own start position.
struct SketchMotion {
    struct Snap {
        let source: SketchUV
        let target: SketchUV
    }
    private let draft: Draft
    private let starts: [SketchUV]
    private let targets: [SketchUV]
    private let xNodes, yNodes: Set<SketchPick>
    private let segments: [(Int,Int,SketchPick,SketchPick)]
    private let circles: [Int]
    let handlePoint: SketchUV?

    private static func linked(_ seeds: Set<SketchPick>, _ pairs: [(SketchPick,SketchPick)],
                               fixed: SketchPick?) -> Set<SketchPick> {
        var graph: [SketchPick:[SketchPick]] = [:]
        for (a,b) in pairs {
            graph[a,default:[]].append(b)
            graph[b,default:[]].append(a)
        }
        var result = seeds, queue = Array(seeds)
        while let p = queue.popLast() {
            for other in graph[p] ?? [] where result.insert(other).inserted { queue.append(other) }
        }
        if let fixed, result.contains(fixed) { return [] }
        return result
    }

    init(_ d: Draft, handle: SketchPick? = nil, end: Bool = false) {
        draft = d
        if let handle {
            let profile = d.profiles[handle.contour]
            handlePoint = end ? profile.to(handle.index) : profile.from(handle.index)
        } else { handlePoint = nil }
        var seeds = Set<SketchPick>(), fixed: SketchPick?
        var nodes: [SketchPick:SketchUV] = [:]
        var shared: [SketchUV:SketchPick] = [:]
        var both: [(SketchPick,SketchPick)] = [], x = both, y = both
        var edges: [(Int,Int,SketchPick,SketchPick)] = []
        var centers: [Int] = []
        let selection = Set(d.picks)
        func vertex(_ ci: Int,_ i: Int) -> SketchPick {
            SketchPick(kind:.vertex,contour:ci,index:i)
        }
        for (ci,p) in d.profiles.enumerated() {
            let closed = p.closed
            func record(_ key: SketchPick,_ point: SketchUV) {
                nodes[key] = point
                if !p.isCircle {
                    if let existing = shared[point] { both.append((existing,key)) }
                    else { shared[point] = key }
                }
            }
            for i in 0..<p.vertexCount {
                let key = vertex(ci,i)
                record(key,p.vertex(i))
                if handle == nil && selection.contains(key) { seeds.insert(key) }
            }
            if p.isCircle {
                centers.append(ci)
                if handle == nil && selection.contains(SketchPick(kind:.circle,contour:ci,index:0)) {
                    seeds.insert(vertex(ci,0))
                }
            }
            for i in p.chain.indices {
                let pick = SketchPick(kind:.edge,contour:ci,index:i)
                let a = p.chain[i].restart == nil ? vertex(ci,i) : pick
                if let restart = p.chain[i].restart { record(a,restart) }
                let b = vertex(ci,closed && i+1 == p.chain.count ? 0 : i+1)
                edges.append((ci,i,a,b))
                if handle == pick {
                    seeds.insert(end ? b : a)
                    fixed = end ? a : b
                } else if handle == nil && selection.contains(pick) {
                    seeds.insert(a); seeds.insert(b)
                }
            }
        }
        for c in d.constraints {
            switch c.kind {
            case .coincident:
                both.append((vertex(c.contour,c.vertex),vertex(c.contourB,c.vertexB)))
            case .horizontal,.vertical:
                let p = d.profiles[c.contour]
                let j = p.closed && c.edge+1 == p.chain.count ? 0 : c.edge+1
                let pair = (vertex(c.contour,c.edge),vertex(c.contour,j))
                if c.kind == .horizontal { y.append(pair) } else { x.append(pair) }
            default: break
            }
        }
        let u = Self.linked(seeds,both+x,fixed:fixed)
        let v = Self.linked(seeds,both+y,fixed:fixed)
        xNodes = u; yNodes = v
        let moving = u.union(v)
        segments = edges.filter { moving.contains($0.2) || moving.contains($0.3) }
        circles = centers.filter { moving.contains(vertex($0,0)) }
        starts = seeds.compactMap { d.profiles[$0.contour].isCircle ? nil : nodes[$0] }
        targets = d.snap ? shared.compactMap { moving.contains($0.value) ? nil : $0.key } : []
    }

    func update(from origin: SketchUV, to tip: SketchUV, tolerance: Double,
                previous: Snap? = nil) -> (command: SketchCommand, snap: Snap?)? {
        // Endpoints follow the tip. A body drag keeps the grab offset.
        let anchor = handlePoint ?? origin
        var du = xNodes.isEmpty ? 0 : tip.u-anchor.u
        var dv = yNodes.isEmpty ? 0 : tip.v-anchor.v
        var snap: Snap?
        var limit = tolerance
        func candidate(_ a: SketchUV,_ b: SketchUV) {
            if xNodes.isEmpty && abs(b.u-a.u)>1e-8 { return }
            if yNodes.isEmpty && abs(b.v-a.v)>1e-8 { return }
            let dist = hypot(b.u-a.u-du,b.v-a.v-dv)
            guard dist < limit else { return }
            limit = dist
            snap = Snap(source:a,target:b)
        }
        if let previous {
            limit = tolerance*1.45
            candidate(previous.source,previous.target)
            limit = tolerance
        }
        if snap == nil && tolerance > 0 {
            for a in starts {
                for b in targets where abs(b.u-a.u-du) < limit { candidate(a,b) }
            }
        }
        func moved(_ p: SketchUV,_ key: SketchPick) -> SketchUV {
            if let snap, p == snap.source { return snap.target }
            return SketchUV(u:p.u+(xNodes.contains(key) ? du : 0),v:p.v+(yNodes.contains(key) ? dv : 0))
        }
        if let hit = snap {
            du = hit.target.u-hit.source.u; dv = hit.target.v-hit.source.v
            // Never magnetize an edge to zero length.
            for (ci,i,a,b) in segments {
                let p = draft.profiles[ci]
                if moved(p.from(i),a).distance(to:moved(p.to(i),b)) < 1e-7 {
                    return update(from:origin,to:tip,tolerance:0)
                }
            }
        }
        var result = draft
        for ci in circles {
            result.profiles[ci].start = moved(draft.profiles[ci].start,SketchPick(kind:.vertex,contour:ci,index:0))
        }
        for (ci,p) in draft.profiles.enumerated() where p.standalonePoint == true {
            // Vertex-only profiles have no segments for the loop below to write
            // their position back through; project vertex 0 from the same motion.
            let key = SketchPick(kind:.vertex, contour:ci, index:0)
            result.profiles[ci].start = moved(p.start, key)
        }
        for (ci,i,a,b) in segments {
            let p = draft.profiles[ci]
            let old = p.from(i), last = p.to(i)
            let first = moved(old,a), end = moved(last,b)
            guard first.distance(to:end)>1e-7 else { return nil }
            if i == 0 { result.profiles[ci].start = first }
            if p.chain[i].restart != nil { result.profiles[ci].chain[i].restart = first }
            result.profiles[ci].chain[i].end = end
            if let mid = p.chain[i].through {
                // Carry the through point in the chord's frame so even a
                // major arc keeps its signed angle when either end moves.
                let x = last.u-old.u, y = last.v-old.v
                let dx = end.u-first.u, dy = end.v-first.v
                let den = x*x+y*y
                guard den > 1e-14 else { return nil }
                let c = (dx*x+dy*y)/den, s = (dy*x-dx*y)/den
                result.profiles[ci].chain[i].through = SketchUV(
                    u:first.u+c*(mid.u-old.u)-s*(mid.v-old.v),
                    v:first.v+s*(mid.u-old.u)+c*(mid.v-old.v))
            }
            if p.isSpline(i) {
                // A spline is one edge: carry its interior knots with whichever
                // endpoint moved (or with the whole-edge translation).
                let endDx = end.u-last.u, endDy = end.v-last.v
                let startDx = first.u-old.u, startDy = first.v-old.v
                let useStart = abs(endDx) + abs(endDy) < 1e-12 && abs(startDx) + abs(startDy) > 1e-12
                let dx = useStart ? startDx : endDx, dy = useStart ? startDy : endDy
                if let knots = p.chain[i].spline, !knots.isEmpty {
                    result.profiles[ci].chain[i].spline = knots.map {
                        SketchUV(u:$0.u+dx, v:$0.v+dy)
                    }
                }
                if let handles = p.chain[i].splineHandles, !handles.isEmpty {
                    result.profiles[ci].chain[i].splineHandles = handles.map {
                        SketchUV(u:$0.u+dx, v:$0.v+dy)
                    }
                }
            }
        }
        var command = SketchCommand.put(result)
        command.action = "reshape"
        return (command,snap)
    }
}

// MARK: - Pencil-only sketch surface

private struct PointCoordinatePadContent: View {
    let title: String
    let onSubmit: (String) -> Bool
    let onCancel: () -> Void
    @State private var text: String
    @State private var error: String?

    init(title: String, initialText: String, onSubmit: @escaping (String) -> Bool,
         onCancel: @escaping () -> Void) {
        self.title = title
        self.onSubmit = onSubmit
        self.onCancel = onCancel
        _text = State(initialValue: initialText)
        _error = State(initialValue: nil)
    }

    var body: some View {
        DimensionPad(title: title, unit: "mm", text: $text, error: error,
                     cancel: onCancel,
                     accept: {
                         if !onSubmit(text) { error = "请输入有效坐标（±100000 内）" }
                     })
    }
}

struct SketchPad: UIViewRepresentable {
    @Binding var draft: Draft
    @Binding var selectedRegion: Int?
    var shortcut: (Bool) -> Void
    var onStroke: (Draft) -> Void
    var onDimensionTap: (Int, Int) -> Void

    var preview: SketchSnapshot?
    @Binding var moving: Draft?
    var onMove: (SketchCommand) -> Void
    var editing: Bool
    var revision: UInt64
    var onToolTap: ((SketchPick?, SketchUV) -> Void)?
    var toolActive = false
    var toolInput: ProfileEdit?
    var onHandle: ((ProfileEdit) -> Void)?
    var primitive: SketchPrimitive?
    var projectionEdges = [SketchProfile]()
    var showGrid = true
    var splineMode = false
    var splineKind: SketchSplineMode = .fit
    var onSplineStroke: (([SketchUV], SketchPick?, Bool) -> Void)?
    var onSolverMovePreview: ((Draft, SketchCommand) -> Draft?)? = nil
    func makeUIView(context: Context) -> SketchSurface { SketchSurface() }
    func updateUIView(_ view: SketchSurface, context: Context) {
        view.model = $draft
        view.preview = preview
        view.moving = $moving
        view.onMove = onMove
        view.editing = editing
        view.revision = revision
        view.shortcut = shortcut
        view.onStroke = onStroke
        view.onDimensionTap = onDimensionTap
        view.selectedRegion = selectedRegion
        view.onRegionTap = { selectedRegion = $0 }
        view.onToolTap = onToolTap
        view.toolActive = toolActive
        view.toolInput = toolInput
        view.onHandle = onHandle
        view.resetConstructionIfNeeded(revision)
        view.primitive = toolActive || draft.paused ? nil : primitive
        view.projectionEdges = projectionEdges
        view.showGrid = showGrid
        view.splineMode = splineMode
        view.splineKind = splineKind
        view.onSplineStroke = onSplineStroke
        view.onSolverMovePreview = onSolverMovePreview
        view.validatePointCoordinatePad()
        view.backgroundColor = SketchStyle.Surface.canvas
        let state = draft.paused ? "区域选择" : splineMode ? "样条绘制" : "编辑中"
        view.accessibilityValue = "\(draft.name)，\(draft.profiles.count) 个轮廓，\(state)"
        view.setNeedsDisplay()
    }
}

final class SketchSurface: UIView, UIPencilInteractionDelegate, UIGestureRecognizerDelegate {
    var model: Binding<Draft>? {
        didSet { validatePointCoordinatePad() }
    }
    var preview: SketchSnapshot?
    var shortcut: ((Bool) -> Void)?
    var onStroke: ((Draft) -> Void)?
    var onDimensionTap: ((Int, Int) -> Void)?
    var moving: Binding<Draft?>?
    var onMove: ((SketchCommand) -> Void)?
    var onSolverMovePreview: ((Draft, SketchCommand) -> Draft?)?
    var editing = false
    var revision: UInt64 = 0 {
        didSet { if revision != oldValue { dismissPointCoordinateEdit() } }
    }
    var selectedRegion: Int?
    var onRegionTap: ((Int?) -> Void)?
    var onToolTap: ((SketchPick?, SketchUV) -> Void)?
    var toolActive = false
    var toolInput: ProfileEdit?
    var onHandle: ((ProfileEdit) -> Void)?
    var showGrid = true
    var splineMode = false
    var splineKind: SketchSplineMode = .fit
    var onSplineStroke: (([SketchUV], SketchPick?, Bool) -> Void)?
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private var sharedEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-drag")
    private var sharedHitEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-hit")
#else
    private var sharedEnabled = true
    private var sharedHitEnabled = true
#endif
    private struct Drag {
        let source: Draft
        let edge: EdgeMeasurements?
        let origin: SketchUV
        let resize: Bool
        let motion: SketchMotionDriver?
        var shared: SharedDrag? = nil
        var sourceRevision: UInt64 = 0
        var solvedPreview: Draft? = nil
    }
    private struct PointCoordinatePadState: Equatable {
        let draftID: Int32
        let contour: Int
        let vertex: Int
        let y: Bool
        let point: SketchUV
        let picks: [SketchPick]
    }
    private var pointPadHost: UIHostingController<PointCoordinatePadContent>?
    private var pointPadState: PointCoordinatePadState?
    private var pointPadRevision: UInt64 = 0
    private(set) var pointPadInitialText = ""
    private enum SplineEditTarget {
        case knot(contour: Int, edge: Int, index: Int)
        case handle(contour: Int, edge: Int, index: Int, isOut: Bool)
        case control(contour: Int, edge: Int, index: Int)
    }
    private struct SplineDrag {
        let source: Draft
        let target: SplineEditTarget
        let distance: CGFloat
        let location: SketchUV
    }
    private var splineHover: CGPoint?
    private var splineHold: Task<Void, Never>?
    private var holdPreview: (preview: Draft, revision: UInt64, mode: SketchSplineMode, label: String)?
    private var drag: Drag?
    private var handleDrag: (layout:SketchHandles, part:SketchHandles.Part, start:CGPoint, original:ProfileEdit)?
    private var handleValue: ProfileEdit?
    private var trimStart: ProfileEdit?
    private var trimLastUpdate: TimeInterval = 0
    private var handleMoved = false
    private var clearingSelection = false
    private var dragSnap: SketchMotion.Snap? {
        didSet {
            if let dragSnap, oldValue?.target != dragSnap.target, window != nil {
                UIImpactFeedbackGenerator(style: .medium).impactOccurred()
                if !UIAccessibility.isReduceMotionEnabled {
                    let pulse = CABasicAnimation(keyPath: "opacity")
                    let halo = CAShapeLayer()
                    let r = SketchStyle.Snap.haloRadius
                    halo.path = CGPath(ellipseIn:CGRect(x:-r,y:-r,width:2*r,height:2*r),transform:nil)
                    halo.position = screenPointForVertex(dragSnap.target.point)
                    halo.fillColor = UIColor.clear.cgColor
                    halo.strokeColor = SketchStyle.Snap.color.cgColor
                    halo.lineWidth = SketchStyle.Snap.ringWidth
                    layer.addSublayer(halo)
                    pulse.fromValue = 1
                    pulse.toValue = 0
                    pulse.duration = 0.22
                    halo.opacity = 0
                    halo.add(pulse, forKey: "snap")
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.23) { halo.removeFromSuperlayer() }
                }
            }
        }
    }
    private var pendingMove: SketchCommand?
    private weak var stroke: UITouch?
    private var ink: [CGPoint] = []
    private var splineDownPoint: CGPoint?
    private var splineMoved = false
    private var splineExtension: (pick: SketchPick, atEnd: Bool)?
    private var splineDrag: SplineDrag?
    private var tracker = PencilArcTracker()
    private var displayedCurve: PencilStroke?
    private var arcStart: CGPoint?
    private var tip = ""
    private var d: Draft { model?.wrappedValue ?? Draft() }
    private var scale: CGFloat { max(0.001, min(bounds.width, bounds.height) / 120 * d.scale) }
    private var pivot: CGPoint { CGPoint(x: bounds.midX + d.offset.width, y: bounds.midY + d.offset.height) }

    // Base (unrotated) screen point used while the drawing context is rotated.
    private func screen(_ p: CGPoint) -> CGPoint {
        CGPoint(x: bounds.midX + d.offset.width + (p.x - d.center.x) * scale,
                y: bounds.midY + d.offset.height - (p.y - d.center.y) * scale)
    }
    private func screen(_ p: SketchUV) -> CGPoint { screen(p.point) }

    // View (touch) point of a base screen point under the sketch rotation.
    private func viewPoint(_ base: CGPoint, rotation: CGFloat) -> CGPoint {
        let dx = base.x - pivot.x, dy = base.y - pivot.y
        let c = cos(rotation), s = sin(rotation)
        return CGPoint(x: pivot.x + dx * c - dy * s, y: pivot.y + dx * s + dy * c)
    }

    // Inverse of both the y flip and the canvas rotation.
    private func localPoint(_ p: CGPoint) -> CGPoint {
        let dx = p.x - pivot.x, dy = p.y - pivot.y
        let c = CGFloat(cos(-d.rotation)), s = CGFloat(sin(-d.rotation))
        return CGPoint(x: pivot.x + dx * c - dy * s, y: pivot.y + dx * s + dy * c)
    }
    // Keep the visible grid and both ends of a new line on one 1–2–5 scale.
    private var gridStep: CGFloat { Draft.gridInterval(scale) }

    private func world(_ p: CGPoint, snap: Bool = true) -> CGPoint {
        let q = unsnappedWorld(p)
        tip = ""
        guard snap, d.snap else { return q }
        if let vertex = nearestVertex(to: SketchUV(q), within: Double(10 / scale)) {
            tip = "端点"
            return vertex
        }
        let step = gridStep
        let gridPoint = CGPoint(x: (q.x / step).rounded() * step, y: (q.y / step).rounded() * step)
        var nearest = q
        var limit = 10 / scale
        func test(_ v: SketchUV, _ label: String) {
            let distance = hypot(v.u - Double(q.x), v.v - Double(q.y))
            if distance < limit {
                nearest = v.point
                limit = CGFloat(distance)
                tip = label
            }
        }
        test(SketchUV(u: 0, v: 0), "原点")
        for (ci, profile) in d.profiles.enumerated() {
            for vi in 0..<profile.vertexCount { test(profile.vertex(vi), "端点") }
            if profile.isCircle { test(profile.start, "圆心") }
            if let ellipse = profile.ellipse, ellipseAxis == nil {
                for i in 0..<4 { test(ellipse.point(Double(i)*0.5 * .pi,center:profile.start),"轴端") }
            }
            if ci == 0, !d.outline.isEmpty { test(SketchUV(d.center), "中心") }
            if !profile.isCircle {
                for edge in profile.chain.indices where profile.isStraight(edge) {
                    test(profile.midpoint(edge), "中点")
                }
            }
        }
        let outline = d.outline
        for i in stride(from: 0, to: outline.count, by: 2) {
            guard i + 1 < outline.count else { break }
            let a = SketchUV(outline[i]), b = SketchUV(outline[i + 1])
            test(a, "端点"); test(b, "端点")
            test(SketchUV(u: (a.u + b.u) / 2, v: (a.v + b.v) / 2), "中点")
        }
        return tip.isEmpty ? gridPoint : nearest
    }

    private func lineGeometry(_ first: CGPoint, _ last: CGPoint) -> (CGPoint, CGPoint, SketchConstraintKind?) {
        let a = world(first)
        let b = world(last)
        guard d.snap, d.automaticRelations, tip.isEmpty, a != b else { return (a,b,nil) }
        let dx = abs(b.x-a.x), dy = abs(b.y-a.y)
        // Alignment must not pull a snapped endpoint off its target.
        if dx == 0 { return (a,CGPoint(x:a.x,y:b.y),.vertical) }
        if dy == 0 { return (a,CGPoint(x:b.x,y:a.y),.horizontal) }
        return (a,b,nil)
    }
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func replay(_ trace: DragReplay.Trace,_ source: Draft,shared: Bool,base: UInt64) -> DragReplay.Result? {
        var result = DragReplay.Result()
        var current = source
        var preview: Draft?
        model = Binding(get:{ current },set:{ current = $0 })
        moving = Binding(get:{ preview },set:{ preview = $0 })
        onMove = { result.commands.append($0) }
        revision = base
        sharedEnabled = shared
        sharedHitEnabled = shared
        for event in trace.events {
            switch event.phase {
            case "down":
                ink = [event.point]
                drag = dragTarget(event.point,time:event.time)
                guard let drag, (drag.shared != nil) == shared else { return nil }
            case "move":
                moveGeometry(to:event.point,finish:false,time:event.time)
                result.previews.append(preview?.profiles)
                result.snaps.append(dragSnap?.target)
            case "up":
                moveGeometry(to:event.point,finish:true,time:event.time)
                cancel()
            case "cancel": cancel()
            default: return nil
            }
        }
        guard drag == nil, preview == nil, current.profiles == source.profiles else { return nil }
        result.picks = current.picks
        return result
    }

    static func verifySlotHandles() -> Bool {
        let a = SketchUV(u:-20,v:0), b = SketchUV(u:20,v:0)
        guard let straight = SketchPrimitive.slot.profile(from:a,to:b,width:12),
              let minor = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:12),widthPoint:SketchUV(u:0,v:18)),
              let major = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:-30),widthPoint:SketchUV(u:0,v:-36))
              else { return false }
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.id = 1
        sample.snap = false
        sample.rotation = 0.4
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        var broken = straight
        broken.chain[1].through?.u += 2
        guard SlotGuide(broken) == nil else { return false }
        for var p in [straight,minor,major] {
            p.construction = true
            guard let g = SlotGuide(p), abs(g.width-12) < 1e-6,
                  g.adjusting(p,width:0) == nil, g.adjusting(p,length:-1) == nil,
                  g.adjusting(p,degrees:g.degrees+360) == p,
                  let shortened = g.adjusting(p,length:24), let sg = SlotGuide(shortened),
                  abs(sg.length-24) < 1e-6, abs(sg.radius-g.radius) < 1e-6, shortened.isConstruction else { return false }
            if g.curved {
                guard g.adjusting(p,width:g.radius*2) == nil, g.adjusting(p,sweepDegrees:359) == nil,
                      g.adjusting(p,sweepDegrees:360) == nil, g.adjusting(p,radius:4) == nil,
                      let sized = g.adjusting(p,radius:35), let rg = SlotGuide(sized),
                      abs(rg.radius-35) < 1e-6, abs(rg.sweep-g.sweep) < 1e-6 else { return false }
            }
            sample.profiles = [p]
            sample.picks = [SketchPick(kind:.edge,contour:0,index:0)]
            let k = Double(view.scale)
            for h in g.handles {
                let expected: SketchProfile?
                switch h {
                case .center: expected = g.adjusting(p,center:SketchUV(u:6,v:7))
                case .width: expected = g.adjusting(p,width:16)
                case .start,.end: expected = g.adjusting(p,length:g.length*0.8)
                case .rotation: expected = g.adjusting(p,degrees:32)
                case .radius: expected = g.adjusting(p,radius:35)
                case .sweep: expected = g.adjusting(p,sweepDegrees:105)
                }
                guard let expected, let target = SlotGuide(expected) else { return false }
                let start = g.point(h,scale:k)
                guard g.hit(start,scale:k) == h else { return false }
                let pen = view.screenPointForVertex(target.point(h,scale:k).point)
                view.ink = [view.screenPointForVertex(start.point)]
                view.slotHandle = h
                var writes = [SketchCommand]()
                view.onMove = { writes.append($0) }
                view.moveSketchPoint(0,to:pen,finish:false)
                guard let preview = view.primitivePreview?.profiles.first, let actual = SlotGuide(preview),
                      sample.profiles == [p], writes.isEmpty, preview.isConstruction, preview.closed,
                      actual.center.distance(to:target.center) < 1e-6, abs(actual.width-target.width) < 1e-6,
                      abs(actual.length-target.length) < 1e-6, abs(actual.radius-target.radius) < 1e-6,
                      abs(actual.sweep-target.sweep) < 1e-6, abs(actual.angle-target.angle) < 1e-6 else { return false }
                view.moveSketchPoint(0,to:pen,finish:true)
                view.cancel()
                guard writes.count == 1, writes[0].action == "reshape", writes[0].profiles == [preview],
                      view.primitivePreview == nil else { return false }
            }
            var committed = false
            view.onMove = { _ in committed = true }
            view.slotHandle = .width
            view.ink = [view.screenPointForVertex(g.point(.width,scale:k).point)]
            view.moveSketchPoint(0,to:view.screenPointForVertex(g.center.point),finish:true)
            view.cancel()
            guard !committed, view.primitivePreview == nil else { return false }
        }
        return true
    }

    static func verifyLabels() -> Bool {
        let size = CGSize(width:820,height:1080)
        for y:CGFloat in [-72,85] {
            let tips = DimensionDrawing().linear(.zero,CGPoint(x:240,y:0),
                label:CGRect(x:100,y:y-24,width:80,height:48))
            guard tips.0 == CGPoint(x:0,y:y), tips.1 == CGPoint(x:240,y:y) else { return false }
        }
        let key = DimensionKey.shape(0)
        var sample = Draft()
        sample.id = 1
        sample.rotation = 0.59
        sample.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        sample.picks = []
        sample.showAllMeasurements = true
        let origin = CGPoint(x:325,y:240)
        let shift = CGPoint(x:122,y:-57)
        sample.labelOffsets[key] = sample.labelVector(shift,canvas:size)
        guard let point = sample.labelPoint(key,from:origin,canvas:size),
              hypot(point.x-origin.x-shift.x,point.y-origin.y-shift.y) < 1e-6 else { return false }
        for width:CGFloat in [375,540,820,1180] {
            let canvas = CGSize(width:width,height:720)
            let m = SketchStyle.Dimension.Metrics(canvas,scaled:24)
            let layout = SketchStyle.Dimension.Grid(canvas:canvas,metrics:m,widths:[98,116,105,118,127])
            guard layout.cell.height >= 48, layout.cell.width >= 88,
                  layout.size.width <= width-2*m.railInset(canvas)+0.1, layout.rows*layout.columns >= 5 else { return false }
        }
        let view = SketchSurface(frame:CGRect(origin:.zero,size:size))
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        sample.labelOffsets = [:]
        func paint() {
            _ = UIGraphicsImageRenderer(size:size).image { context in
                view.drawConstraints(ctx:context.cgContext,draft:sample)
            }
        }
        paint()
        guard let firstMark = view.marks.first, firstMark.frame.height >= 44 else { return false }

        var tapped: (Int, Int)?
        view.onDimensionTap = { tapped = ($0, $1) }
        let original = sample
        let tapDown = CGPoint(x:firstMark.frame.midX,y:firstMark.frame.midY)
        view.labelDrag = (firstMark,tapDown,nil)
        view.moveMark(CGPoint(x:tapDown.x+2,y:tapDown.y+1),finish:false)
        view.moveMark(CGPoint(x:tapDown.x+2,y:tapDown.y+1),finish:true)
        view.cancel()
        guard tapped?.0 == firstMark.contour, tapped?.1 == firstMark.edge, sample == original else { return false }
        view.onDimensionTap = nil

        paint()
        guard let previewMark = view.marks.first(where:{ $0.key == firstMark.key }) else { return false }
        let down = CGPoint(x:previewMark.frame.midX,y:previewMark.frame.midY)
        let end = CGPoint(x:down.x+120,y:down.y+70)
        view.labelDrag = (previewMark,down,nil)
        view.moveMark(end,finish:false)
        paint()
        guard sample == original,
              let liveMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(liveMark.frame.midX-end.x,liveMark.frame.midY-end.y) < 0.5,
              view.mark(at:end)?.key == firstMark.key else { return false }
        view.cancel()
        guard sample == original, view.labelDrag == nil else { return false }

        paint()
        guard let commitMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(commitMark.frame.midX-down.x,commitMark.frame.midY-down.y) < 1e-6 else { return false }
        view.labelDrag = (commitMark,down,nil)
        view.moveMark(end,finish:true)
        view.cancel()
        paint()
        guard sample.profiles == original.profiles, view.mark(at:down) == nil,
              view.mark(at:end)?.key == firstMark.key,
              let restored = sample.labelPoint(firstMark.key,from:commitMark.anchor,canvas:size),
              hypot(restored.x-end.x,restored.y-end.y) < 1e-6 else { return false }

        let p = view.pivot, a = sample.rotation
        let baseAnchor = view.screen(sample.profiles[0].midpoint(0))
        let dx = baseAnchor.x-p.x, dy = baseAnchor.y-p.y
        let expectedAnchor = CGPoint(x:p.x+dx*cos(a)-dy*sin(a),y:p.y+dx*sin(a)+dy*cos(a))
        guard let committedMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(committedMark.anchor.x-expectedAnchor.x,committedMark.anchor.y-expectedAnchor.y) < 1e-6 else { return false }

        var clean = Draft()
        clean.id = 2
        clean.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        clean.showAllMeasurements = false
        clean.picks = []
        sample = clean
        paint()
        guard view.marks.isEmpty else { return false }
        guard let cleanMid = clean.profiles.first?.midpoint(0) else { return false }
        let hiddenPoint = view.viewPoint(view.screen(cleanMid),rotation:clean.rotation)
        guard view.mark(at: hiddenPoint) == nil else { return false }
        clean.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
        sample = clean
        paint()
        guard let selectedEdge = EdgeMeasurements(clean) else { return false }
        let inspector = SketchInspector(draft:clean,edge:selectedEdge,scaled:24,save:{ _, _ in },open:{ _, _, _ in })
        let inspectorPoint = inspector.location(.length,size)
        guard view.marks.isEmpty,
              inspectorPoint.x >= 44, inspectorPoint.x <= size.width - 44,
              inspectorPoint.y >= 44, inspectorPoint.y <= size.height - 44 else { return false }
        clean.picks = []
        sample = clean
        paint()
        guard view.marks.isEmpty,
              view.mark(at: inspectorPoint) == nil,
              view.mark(at: CGPoint(x: size.width/2, y: size.height/2)) == nil else { return false }
        clean.showAllMeasurements = true
        sample = clean
        paint()
        guard let shownMark = view.marks.first,
              view.mark(at: CGPoint(x: shownMark.frame.midX, y: shownMark.frame.midY))?.key == shownMark.key else { return false }

        var rich = Draft()
        rich.id = 3
        rich.addSegment(from:SketchUV(u:-30,v:-15),to:SketchUV(u:30,v:-15),through:nil)
        rich.profiles.append(SketchProfile(start:SketchUV(u:20,v:25),radius:10))
        rich.constraints = [SketchConstraint(id:1,kind:.horizontal,contour:0,edge:0),
                            SketchConstraint(id:2,kind:.length,contour:0,edge:0,value:60)]
        rich.picks = []
        rich.showRelations = true
        rich.showDimensions = true
        rich.showAllMeasurements = true
        view.primitiveBadge = ("R 12.5",CGPoint(x:260,y:220))
        for angle:CGFloat in [0,0.73,-1.9,2.6] {
            rich.rotation = angle
            sample = rich
            view.maxBadgeTilt = 0
            _ = UIGraphicsImageRenderer(size:size).image { _ in view.draw(view.bounds) }
            guard view.maxBadgeTilt < 1e-6,
                  view.marks.contains(where:{ $0.key == DimensionKey.edge(0,0,.length) }),
                  view.marks.contains(where:{ $0.key == DimensionKey.edge(1,0,.radius) }),
                  let lengthMark = view.marks.first(where:{ $0.key == DimensionKey.edge(0,0,.length) }) else { return false }
            let baseMid = view.screen(rich.profiles[0].midpoint(0))
            let mdx = baseMid.x-p.x, mdy = baseMid.y-p.y
            let expectedMid = CGPoint(x:p.x+mdx*cos(angle)-mdy*sin(angle),y:p.y+mdx*sin(angle)+mdy*cos(angle))
            let union = view.marks.reduce(into: CGRect.null) { $0 = $0.union($1.frame) }
            let outside = CGPoint(x: union.maxX + 40, y: union.maxY + 40)
            guard hypot(lengthMark.anchor.x-expectedMid.x,lengthMark.anchor.y-expectedMid.y) < 1e-6,
                  view.mark(at: CGPoint(x: lengthMark.frame.midX, y: lengthMark.frame.midY)) != nil,
                  view.mark(at: outside) == nil else { return false }
        }
        view.primitiveBadge = nil
        guard verifyPointCoordinateLabels() else { return false }
        return true
    }

    static func verifySplineModeConversion() -> Bool {
        let a = SketchUV(u: -10, v: -4), b = SketchUV(u: 14, v: 8)
        let h1 = SketchUV(u: -2, v: 12), h2 = SketchUV(u: 8, v: -14)
        var d = Draft()
        d.profiles = [SketchProfile(start: a, chain: [SketchSegment(
            end: b, spline: [], splineKind: "fit",
            splineHandles: [a, h1, h2, b])])]
        let fitSamples = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard d.setSplineMode(.control, contour: 0, edge: 0),
              d.profiles[0].splineMode(edge: 0) == .control,
              d.profiles[0].chain[0].splineKind == "control",
              (d.profiles[0].chain[0].splineHandles ?? []).isEmpty,
              d.profiles[0].splineFullPoints(0).count == 4 else { return false }
        let controlSamples = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard fitSamples.count == controlSamples.count,
              zip(fitSamples, controlSamples).allSatisfy({ $0.distance(to: $1) < 1e-6 }) else { return false }
        guard d.setSplineMode(.fit, contour: 0, edge: 0),
              d.profiles[0].splineMode(edge: 0) == .fit,
              d.profiles[0].chain[0].splineKind == "fit",
              d.profiles[0].splineFullPoints(0).count == 2 else { return false }
        let roundTrip = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard fitSamples.count == roundTrip.count,
              zip(fitSamples, roundTrip).allSatisfy({ $0.distance(to: $1) < 1e-6 }) else { return false }

        var multi = Draft()
        guard let firstPick = multi.applySplineStroke(mode: .fit, stroke: [
            SketchUV(u: 0, v: 0), SketchUV(u: 12, v: 15),
            SketchUV(u: 26, v: -6), SketchUV(u: 40, v: 10)]),
              multi.applySplineStroke(mode: .fit, stroke: [
                SketchUV(u: 40, v: 10), SketchUV(u: 52, v: 24), SketchUV(u: 64, v: 4)],
              target: firstPick, atEnd: true) != nil,
              multi.profiles[0].splineFullPoints(0).count >= 3 else { return false }
        let before = multi.profiles[0].splineSamples(edge: 0, steps: 64)
        guard multi.setSplineMode(.control, contour: 0, edge: 0),
              multi.profiles[0].chain[0].splineKind == "control4",
              multi.profiles[0].splineMode(edge: 0) == .control else { return false }
        let after = multi.profiles[0].splineSamples(edge: 0, steps: 64)
        guard let f0 = before.first, let f1 = before.last, let a0 = after.first, let a1 = after.last,
              f0.distance(to: a0) < 1e-6, f1.distance(to: a1) < 1e-6 else { return false }
        guard multi.setSplineMode(.fit, contour: 0, edge: 0),
              multi.profiles[0].splineMode(edge: 0) == .fit,
              let back0 = multi.profiles[0].splineSamples(edge: 0, steps: 64).first,
              back0.distance(to: f0) < 1e-6 else { return false }
        return true
    }

    static func verifyBlankTap() -> Bool {
        let size = CGSize(width:820,height:1080)
        var d = Draft()
        d.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        d.hint = "已选直线"
        d.showDimensions = false
        let profileCount = d.profiles.count
        let view = SketchSurface(frame:CGRect(origin:.zero,size:size))
        view.model = Binding(get:{ d },set:{ d = $0 })
        view.primitive = .circle
        let firstTap = SketchUV(u:4,v:6)
        let baseA = SketchUV(u:4,v:6), baseB = SketchUV(u:18,v:9)
        view.firstTap = firstTap
        view.constructionBase = (baseA,baseB)
        view.selectedRegion = 2
        var regionEvents = [Int?]()
        view.onRegionTap = { regionEvents.append($0) }
        var strokeCount = 0, toolTapCount = 0
        view.onStroke = { _ in strokeCount += 1 }
        view.onToolTap = { _, _ in toolTapCount += 1 }

        let blank = CGPoint(x:36,y:42)
        guard view.pick(at:blank) == nil else { return false }
        view.handleFingerBlankTap(at:blank)
        guard d.picks.isEmpty, d.hint.isEmpty, d.profiles.count == profileCount,
              view.selectedRegion == nil, regionEvents.count == 1, regionEvents.last! == nil,
              view.firstTap == firstTap,
              view.constructionBase?.0 == baseA, view.constructionBase?.1 == baseB,
              view.primitive == .circle, strokeCount == 0, toolTapCount == 0 else { return false }

        d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let mid = view.screen(d.profiles[0].midpoint(0))
        view.clearAtBlank(mid)
        return d.picks.count == 1 && regionEvents.count == 1
    }

    static func verifyRectangleHandles() -> Bool {
        let zero = SketchUV(u:0,v:0), end = SketchUV(u:40,v:20)
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.id = 1
        sample.snap = false
        sample.rotation = 0.63
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        guard SketchStyle.canvasSuffix("mm").isEmpty, SketchStyle.canvasSuffix("°") == "°",
              let diagonal = SketchPrimitive.rectangle.profile(from:zero,to:end),
              let centered = SketchPrimitive.centerRectangle.profile(from:zero,to:end),
              let three = SketchPrimitive.threeRectangle.through(zero,end,SketchUV(u:12,v:-24)) else { return false }
        var skewed = diagonal
        skewed.chain[0].end.u += 3
        guard RectangleGuide(skewed) == nil else { return false }
        for p in [diagonal,centered,three] {
            guard let rect = RectangleGuide(p), rect.adjusting(p,length:0) == nil,
                  rect.adjusting(p,width:-1) == nil, rect.adjusting(p,degrees:rect.degrees+360) == p,
                  let resized = rect.adjusting(p,length:18,width:50,degrees:72),
                  let check = RectangleGuide(resized), abs(check.length-18) < 1e-7, abs(check.width-50) < 1e-7,
                  abs(check.degrees-72) < 1e-7, check.winding == rect.winding else { return false }
            sample.profiles = [p]
            sample.picks = [SketchPick(kind:.edge,contour:0,index:1)]
            let k = Double(view.scale)
            for handle in rect.handles {
                var writes = [SketchCommand]()
                view.onMove = { writes.append($0) }
                let down = rect.point(handle,scale:k)
                guard rect.hit(down,scale:k) == handle else { return false }
                view.rectangleHandle = handle
                view.ink = [view.screenPointForVertex(down.point)]
                let target: SketchUV
                switch handle {
                case .center: target = SketchUV(u:rect.center.u+7,v:rect.center.v-12)
                case .rotation: target = SketchUV(u:rect.center.u,v:rect.center.v+30)
                default: target = SketchUV(u:down.u+(down.u-rect.center.u)/2,v:down.v+(down.v-rect.center.v)/2)
                }
                let pen = view.screenPointForVertex(target.point)
                view.moveSketchPoint(0,to:pen,finish:false)
                guard let preview = view.primitivePreview?.profiles.first, let g = RectangleGuide(preview),
                      writes.isEmpty, sample.profiles == [p], g.winding == rect.winding,
                      g.center.distance(to:handle == .center ? target : rect.center) < 1e-7 else { return false }
                var l = rect.length, w = rect.width
                switch handle {
                case .side(let i): if i % 2 == 0 { w *= 1.5 } else { l *= 1.5 }
                case .corner: l *= 1.5; w *= 1.5
                default: break
                }
                guard abs(g.length-l) < 1e-7, abs(g.width-w) < 1e-7,
                      abs(g.degrees-(handle == .rotation ? 90 : rect.degrees)) < 1e-7 else { return false }
                view.moveSketchPoint(0,to:pen,finish:true)
                view.cancel()
                guard writes.count == 1, writes[0].profiles == [preview], view.primitivePreview == nil else { return false }
            }
            view.rectangleHandle = .side(1)
            view.ink = [view.screenPointForVertex(rect.point(.side(1),scale:k).point)]
            var committed = false
            view.onMove = { _ in committed = true }
            view.moveSketchPoint(0,to:view.screenPointForVertex(rect.center.point),finish:true)
            view.cancel()
            guard !committed, view.primitivePreview == nil, sample.profiles == [p] else { return false }
        }
        return true
    }

    static func verifyPrimitiveGestures() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.snap = false
        sample.id = 1
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        var commits = 0
        view.onStroke = { sample = $0; commits += 1 }
        let a = CGPoint(x:250,y:210), b = CGPoint(x:420,y:210)
        view.primitive = .slot
        view.beginPrimitive(.slot,at:a)
        view.updatePrimitive(.slot,at:b,finish:true)
        view.cancel()
        guard commits == 0, view.constructionBase != nil else { return false }
        let width = CGPoint(x:350,y:240)
        view.beginPrimitive(.slot,at:width)
        view.updatePrimitive(.slot,at:width,finish:true)
        view.cancel()
        guard commits == 1, sample.profiles.first?.closed == true else { return false }
        view.primitive = .point
        let point = CGPoint(x:650,y:420)
        view.beginPrimitive(.point,at:point)
        view.updatePrimitive(.point,at:point,finish:true)
        view.cancel()
        guard commits == 2, view.pick(at:point) == SketchPick(kind:.vertex,contour:1,index:0) else { return false }
        view.primitive = .rectangle
        view.beginPrimitive(.rectangle,at:a)
        view.updatePrimitive(.rectangle,at:width,finish:false)
        guard view.primitivePreview?.profiles.count == 3 else { return false }
        view.cancel()
        guard commits == 2 && sample.profiles.count == 2 && view.primitivePreview == nil else { return false }
        func stroke(_ tool: SketchPrimitive, _ p: CGPoint, _ q: CGPoint) {
            view.primitive = tool
            view.beginPrimitive(tool,at:p)
            view.updatePrimitive(tool,at:q,finish:true)
            view.cancel()
        }
        stroke(.threeCircle,a,a)
        stroke(.threeCircle,b,b)
        stroke(.threeCircle,CGPoint(x:300,y:210),CGPoint(x:300,y:210))
        guard commits == 2, view.constructionBase != nil else { return false }
        stroke(.threeCircle,width,width)
        guard commits == 3, sample.profiles.last?.isCircle == true else { return false }
        stroke(.threeRectangle,a,b)
        stroke(.threeRectangle,width,width)
        guard commits == 4, sample.profiles.last?.closed == true else { return false }
        stroke(.arcSlot,a,b)
        stroke(.arcSlot,width,width)
        guard commits == 4, view.arcPoint != nil else { return false }
        stroke(.arcSlot,CGPoint(x:350,y:255),CGPoint(x:350,y:255))
        guard commits == 5, sample.profiles.last?.closed == true else { return false }
        stroke(.ellipse,point,CGPoint(x:720,y:450))
        guard commits == 6, let p = sample.profiles.last, let oval = p.ellipse,
              p.chain.isEmpty, p.closed else { return false }
        let boundary = oval.point(0.53,center:p.start)
        guard oval.distance(boundary,center:p.start) < 1e-8,
              view.pick(at:view.screen(boundary)) == SketchPick(kind:.circle,contour:5,index:0) else { return false }
        let end = CGPoint(x:310,y:130), side = CGPoint(x:290,y:240)
        stroke(.threeEllipse,a,a)
        stroke(.threeEllipse,end,end)
        stroke(.threeEllipse,a,a)
        guard commits == 6, view.constructionBase != nil else { return false }
        stroke(.threeEllipse,side,side)
        guard commits == 7, let e = sample.profiles.last?.ellipse,
              abs(e.x-2*e.y) < 1e-7, e.setting(.minor,to:e.x*3) == nil,
              let resized = e.setting(.major,to:80)?.setting(.minor,to:22)?.setting(.rotation,to:45),
              resized.x == 40, resized.y == 11, abs(resized.angle - .pi/4) < 1e-8 else { return false }
        let center = SketchUV(u:2,v:5), rim = SketchUV(u:5,v:9)
        for n in SketchPrimitive.polygonCounts {
            for inner in [false,true] {
                guard let poly = SketchPrimitive.polygon(n,incircle:inner).profile(from:center,to:rim),
                      let guide = poly.polygonGuide, guide.center.distance(to:center) < 1e-8,
                      abs(guide.radius-5) < 1e-8, poly.chain.count == n else { return false }
                let hit = inner ? SketchUV(u:(poly.start.u+poly.to(0).u)/2,v:(poly.start.v+poly.to(0).v)/2) : poly.start
                guard hit.distance(to:rim) < 1e-8,
                      guide.adjusting(poly,diameter:0) == nil,
                      guide.adjusting(poly,degrees:guide.degrees+360) == poly,
                      let changed = guide.adjusting(poly,center:rim,diameter:30,degrees:-45),
                      let check = changed.polygonGuide, check.inner == inner,
                      check.center.distance(to:rim) < 1e-8, abs(check.radius-15) < 1e-8,
                      abs(check.degrees+45) < 1e-8 else { return false }
                sample.profiles = [poly]
                sample.rotation = 0.42
                sample.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                guard sample.dimensionTarget == nil, view.lengthDimensionGeometry(poly,edge:0) == nil else { return false }
                for handle in PolygonGuide.Handle.allCases {
                    var writes = [SketchCommand]()
                    view.onMove = { writes.append($0) }
                    let origin = guide.point(handle,scale:Double(view.scale))
                    view.polygonHandle = guide.hit(origin,scale:Double(view.scale))
                    view.ink = [view.screenPointForVertex(origin.point)]
                    let target = SketchUV(u:center.u-10,v:center.v)
                    let pen = view.screenPointForVertex(target.point)
                    view.moveSketchPoint(0,to:pen,finish:false)
                    guard writes.isEmpty, sample.profiles == [poly],
                          let preview = view.primitivePreview?.profiles.first,
                          let g = preview.polygonGuide else { return false }
                    let expected = handle == .center ? target : center
                    guard g.center.distance(to:expected) < 1e-7,
                          abs(g.radius-(handle == .diameter ? 10 : 5)) < 1e-7,
                          abs(cos(g.angle)-(handle == .rotation ? -1 : 0.6)) < 1e-7 else { return false }
                    view.moveSketchPoint(0,to:pen,finish:true)
                    view.cancel()
                    guard writes.count == 1, writes.first?.action == "reshape",
                          writes.first?.profiles == [preview], view.primitivePreview == nil else { return false }
                }
            }
        }
        guard SketchPrimitive.polygon(7).profile(from:center,to:rim) == nil else { return false }
        guard verifyPointAndVertexDrags() else { return false }
        guard verifySolverAssistedDrag() else { return false }
        guard verifyTrimLimitations() else { return false }
        guard verifyStrokeLiftProtection() else { return false }
        return true
    }

    func verifyLinePlacement() -> Bool {
        var sample = Draft()
        sample.id = 1
        sample.rotation = .pi/2
        sample.offset = CGSize(width:13,height:-9)
        sample.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:20,v:0),through:SketchUV(u:10,v:10))
        sample.addSegment(from:SketchUV(u:30,v:0),to:SketchUV(u:45,v:0),through:nil)
        sample.addCircle(center:SketchUV(u:10,v:30),radius:5)
        model = Binding(get:{ sample },set:{ sample = $0 })
        func rotated(_ x: CGFloat,_ y: CGFloat) -> CGPoint {
            let p = screen(CGPoint(x:x,y:y))
            return CGPoint(x:pivot.x-(p.y-pivot.y),y:pivot.y+(p.x-pivot.x))
        }
        var rectangle = Draft()
        let corners = [SketchUV(u:0,v:0),SketchUV(u:20,v:0),SketchUV(u:20,v:10),SketchUV(u:0,v:10)]
        for i in 0..<4 { rectangle.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil) }
        guard rectangle.profiles[0].chain.indices.filter(rectangle.profiles[0].liesOnAxis) == [0,3],
              !sample.profiles[0].liesOnAxis(0) else { return false }
        rectangle.picks = [SketchPick(kind:.edge,contour:0,index:1)]
        var offset = ProfileEdit(.offset)
        let chainKnob = offset.handles(rectangle,scale:scale,project:screen)?.knobs.first?.1
        offset.setSingle(true,draft:rectangle)
        guard offset.singleEdge, Double(offset.value) == -2, let prior = chainKnob,
              let singleKnob = offset.handles(rectangle,scale:scale,project:screen)?.knobs.first?.1,
              hypot(prior.x-singleKnob.x,prior.y-singleKnob.y)<1e-6 else { return false }
        let linePick = SketchPick(kind:.edge,contour:1,index:0)
        sample.picks = [linePick]
        var result: ProfileEdit?
        onHandle = { result = $0 }
        toolInput = ProfileEdit(.translate)
        startHandle(rotated(37.5+64/scale,0))
        moveHandle(rotated(40.5+64/scale,4))
        guard result?.u == "3.0", result?.v == "0" else { return false }
        cancel()
        toolInput = ProfileEdit(.offset)
        startHandle(rotated(37.5,2))
        moveHandle(rotated(40.5,-1))
        guard result?.value == "-1.0" else { return false }
        cancel()
        startHandle(rotated(31,0))
        moveHandle(rotated(31,4))
        guard result?.value == "4.0", handleDrag?.original.value == "2" else { return false }
        cancel()
        toolInput = ProfileEdit(.rotate)
        startHandle(rotated(62/scale,0))
        moveHandle(rotated(0,62/scale))
        guard result?.value == "180.0" else { return false }
        cancel()
        var mirror = ProfileEdit(.mirror)
        guard mirror.chooseAxis(sample,linePick), Double(mirror.value) == 0,
              Double(mirror.u) == 37.5, !mirror.chooseAxis(sample,SketchPick(kind:.edge,contour:0,index:0)),
              !mirror.chooseAxis(sample,SketchPick(kind:.circle,contour:2,index:0)) else { return false }
        onHandle = nil
        toolInput = nil
        sample.picks = []
        guard dragTarget(rotated(37,0)) == nil else { return false }
        selectSketch(screenPoint:rotated(10,10))
        guard dragTarget(rotated(0,0))?.motion?.handlePoint == SketchUV(u:0,v:0),
              dragTarget(rotated(20,0))?.motion?.handlePoint == SketchUV(u:20,v:0),
              dragTarget(rotated(10,0))?.resize == false,
              dragTarget(rotated(10,10))?.resize == true else { return false }
        var frame: Draft?
        var committed: SketchCommand?
        moving = Binding(get:{ frame },set:{ frame = $0 })
        onMove = { committed = $0 }
        drag = dragTarget(rotated(19,0))
        moveGeometry(to:rotated(29.5,0),finish:false)
        guard frame?.profiles[0].end == sample.profiles[1].start, dragSnap != nil else { return false }
        moveGeometry(to:rotated(28,3),finish:true)
        guard committed?.profiles == frame?.profiles else { return false }
        cancel()
        moving = nil; onMove = nil
        selectSketch(screenPoint:rotated(37,0))
        selectSketch(screenPoint:rotated(15,30))
        guard sample.picks.count == 3, dragTarget(rotated(10,10))?.resize == false,
              dragTarget(rotated(37,0))?.edge?.pick.contour == 1,
              dragTarget(rotated(10,30))?.edge?.circle == true,
              dragTarget(rotated(50,50)) == nil else { return false }
        selectSketch(screenPoint:rotated(37,0))
        guard sample.picks.count == 2, dragTarget(rotated(37,0)) == nil else { return false }
        guard clearsSelection(at: rotated(50,50)), !clearsSelection(at: rotated(37,0)) else { return false }
        let beforeBlank = sample.profiles
        clearAtBlank(rotated(37,0))
        guard sample.picks.count == 2 else { return false }
        clearAtBlank(rotated(50,50))
        clearAtBlank(rotated(50,50))
        guard sample.picks.isEmpty, sample.profiles == beforeBlank, !sample.paused else { return false }
        model = nil
        let a = CGPoint(x:7.21,y:13.72), b = CGPoint(x:48.61,y:21.38)
        let (start,end,kind) = lineGeometry(screen(a),screen(b))
        let (_,sloped,_) = lineGeometry(screen(a),screen(CGPoint(x:90.3,y:17.72)))
        let (_,origin,_) = lineGeometry(screen(a),screen(CGPoint(x:0.1,y:0.1)))
        guard gridStep == 5, start == CGPoint(x:5,y:15), end == CGPoint(x:50,y:20),
              kind == nil, sloped.y == 20, origin == .zero else { return false }
        sample = Draft()
        sample.scale = 10
        sample.snap = false
        model = Binding(get:{ sample },set:{ sample = $0 })
        defer { model = nil }
        guard gridStep == 0.5, SketchUV(world(screen(a))).distance(to: SketchUV(a)) < 1e-7 else { return false }
        sample.snap = true
        let aligned = screen(CGPoint(x: 18.1, y: 13.72))
        let constrained = lineGeometry(screen(a), aligned)
        sample.automaticRelations = false
        let unconstrained = lineGeometry(screen(a), aligned)
        guard constrained.2 == .horizontal, unconstrained.2 == nil,
              constrained.0 == unconstrained.0, constrained.1 == unconstrained.1 else { return false }
        sample.automaticRelations = true
        sample.id = 1
        sample.addCircle(center: SketchUV(u: 10, v: 10), radius: 3)
        sample.picks = [SketchPick(kind: .circle, contour: 0, index: 0)]
        guard let move = dragTarget(screen(CGPoint(x:10,y:10)))?.motion,
              let result = move.update(from: SketchUV(u:10,v:10), to: SketchUV(u:12.04,v:11.5),
                                       tolerance: Double(11/scale), previous:nil, gridStep:Double(gridStep))
        else { return false }
        return result.snap?.target == SketchUV(u:12,v:11.5) &&
            result.command.profiles?.first?.radius == 3
    }

    func verifySharedSelection() -> String? {
        var sample = Draft()
        sample.rotation = 0.37
        sample.scale = 1.4
        sample.offset = CGSize(width:-23,height:17)
        sample.center = CGPoint(x:30,y:10)
        sample.profiles = [
            SketchProfile(start:SketchUV(u:0,v:0),chain:[
                SketchSegment(end:SketchUV(u:20,v:0)),
                SketchSegment(end:SketchUV(u:20,v:20)),
                SketchSegment(end:SketchUV(u:0,v:0))]),
            SketchProfile(start:SketchUV(u:50,v:10),radius:5),
            SketchProfile(start:SketchUV(u:60,v:0),chain:[
                SketchSegment(end:SketchUV(u:70,v:0)),
                SketchSegment(end:SketchUV(u:90,v:0),through:SketchUV(u:80,v:10)),
                SketchSegment(end:SketchUV(u:100,v:0))]),
            SketchProfile(start:SketchUV(u:0,v:30),chain:[
                SketchSegment(end:SketchUV(u:10,v:30)),
                SketchSegment(end:SketchUV(u:40,v:40),restart:SketchUV(u:30,v:30))]),
            SketchProfile(start:SketchUV(u:130,v:50),ellipse:SketchEllipse(x:14,y:6,angle:0.45)),
            SketchProfile(start:SketchUV(u:-40,v:80),ellipse:SketchEllipse(x:5,y:11,angle:-0.7))
        ]
        model = Binding(get:{ sample },set:{ sample = $0 })
        let saved = sharedHitEnabled
        defer { sharedHitEnabled = saved; model = nil }
        func viewPoint(_ uv: SketchUV) -> CGPoint {
            let base = screen(uv)
            let dx = base.x-pivot.x, dy = base.y-pivot.y
            return CGPoint(x:pivot.x+dx*cos(sample.rotation)-dy*sin(sample.rotation),
                           y:pivot.y+dx*sin(sample.rotation)+dy*cos(sample.rotation))
        }
        var probes: [CGPoint] = []
        let worlds = [
            SketchUV(u:20,v:0), SketchUV(u:20.5,v:0.3), SketchUV(u:10,v:0),
            SketchUV(u:10,v:0.8), SketchUV(u:0,v:0), SketchUV(u:20,v:20),
            SketchUV(u:55,v:10), SketchUV(u:50,v:10), SketchUV(u:53,v:10),
            SketchUV(u:80,v:10), SketchUV(u:70,v:0), SketchUV(u:90,v:0),
            SketchUV(u:30,v:30), SketchUV(u:35,v:35), SketchUV(u:200,v:200),
            SketchUV(u:130,v:50), SketchUV(u:130+14*cos(0.45),v:50+14*sin(0.45)),
            SketchUV(u:130-6*sin(0.45),v:50+6*cos(0.45)), SketchUV(u:126,v:53),
            SketchUV(u:-40,v:80), SketchUV(u:-40+5*cos(-0.7),v:80+5*sin(-0.7)),
            SketchUV(u:-40-11*sin(-0.7),v:80+11*cos(-0.7))
        ]
        for world in worlds {
            let base = viewPoint(world)
            for dx in [-9,-4,0,4,9] {
                for dy in [-9,-4,0,4,9] {
                    probes.append(CGPoint(x:base.x+CGFloat(dx),y:base.y+CGFloat(dy)))
                }
            }
        }
        for x in stride(from:0.0,through:Double(bounds.width),by:37.0) {
            for y in stride(from:0.0,through:Double(bounds.height),by:41.0) {
                probes.append(CGPoint(x:x,y:y))
            }
        }
        for vertices in [true,false] {
            sharedHitEnabled = false
            let legacy = probes.map { pick(at:$0,vertices:vertices) }
            sharedHitEnabled = true
            for index in probes.indices {
                let sharedPick = pick(at:probes[index],vertices:vertices)
                if sharedPick != legacy[index] {
                    return "pick vertices=\(vertices) point=\(probes[index]) legacy=\(String(describing:legacy[index])) shared=\(String(describing:sharedPick))"
                }
            }
            if vertices {
                let kinds = Set(legacy.compactMap { $0?.kind })
                if !(kinds.contains(.vertex) && kinds.contains(.edge) && kinds.contains(.circle)) {
                    return "pick kinds \(kinds)"
                }
            }
        }
        let ellipseRim = viewPoint(SketchUV(u:130+14*cos(0.45),v:50+14*sin(0.45)))
        for enabled in [false,true] {
            sharedHitEnabled = enabled
            let centreHit = pick(at:viewPoint(SketchUV(u:130,v:50)),vertices:true)
            let rimHit = pick(at:ellipseRim,vertices:false)
            let secondRim = pick(at:viewPoint(SketchUV(u:-40+5*cos(-0.7),v:80+5*sin(-0.7))),vertices:false)
            let expectedCentre = SketchPick(kind:.circle,contour:4,index:0)
            let expectedSecond = SketchPick(kind:.circle,contour:5,index:0)
            if centreHit != expectedCentre || rimHit != expectedCentre || secondRim != expectedSecond {
                return "ellipse probe missed shared=\(enabled) centre=\(String(describing:centreHit)) rim=\(String(describing:rimHit)) second=\(String(describing:secondRim))"
            }
        }
        let taps = [
            viewPoint(SketchUV(u:20,v:0)), viewPoint(SketchUV(u:10,v:0)),
            viewPoint(SketchUV(u:80,v:10)), viewPoint(SketchUV(u:55,v:10)),
            viewPoint(SketchUV(u:20,v:0)), viewPoint(SketchUV(u:200,v:200))
        ]
        func selectionSequence(shared: Bool) -> ([[SketchPick]],[String])? {
            var current = sample
            current.picks = []
            model = Binding(get:{ current },set:{ current = $0 })
            sharedHitEnabled = shared
            var picks: [[SketchPick]] = []
            var hints: [String] = []
            for tap in taps {
                selectSketch(screenPoint:tap)
                picks.append(current.picks)
                hints.append(current.hint)
            }
            return (picks,hints)
        }
        guard let legacy = selectionSequence(shared:false),
              let shared = selectionSequence(shared:true) else { return "selection sequence nil" }
        if legacy.0 != shared.0 { return "picks legacy=\(legacy.0) shared=\(shared.0)" }
        if legacy.1 != shared.1 { return "hints differ" }
        if shared.0.map(\.count) != [1,2,3,4,3,0] { return "counts \(shared.0.map(\.count))" }
        guard shared.0[0].first?.kind == .vertex,
              shared.0[1].last?.kind == .edge,
              shared.0[2].last?.kind == .edge,
              shared.0[3].last?.kind == .circle,
              !shared.0[4].contains(shared.0[0][0]) else { return "selection kinds \(shared.0)" }
        return nil
    }

    func verifySharedMeasure() -> String? {
        var sample = Draft()
        sample.profiles = [
            SketchProfile(start:SketchUV(u:0,v:0),chain:[
                SketchSegment(end:SketchUV(u:20,v:0)),
                SketchSegment(end:SketchUV(u:20,v:20)),
                SketchSegment(end:SketchUV(u:0,v:0))]),
            SketchProfile(start:SketchUV(u:50,v:10),radius:5),
            SketchProfile(start:SketchUV(u:0,v:30),chain:[
                SketchSegment(end:SketchUV(u:10,v:30)),
                SketchSegment(end:SketchUV(u:40,v:40),restart:SketchUV(u:30,v:30))]),
            SketchProfile(start:SketchUV(u:60,v:0),chain:[
                SketchSegment(end:SketchUV(u:70,v:0)),
                SketchSegment(end:SketchUV(u:90,v:0),through:SketchUV(u:80,v:10)),
                SketchSegment(end:SketchUV(u:100,v:0))])
        ]
        func measured(_ pick: SketchPick, _ check: (EdgeMeasurements) -> String?) -> String? {
            sample.picks = [pick]
            guard let edge = EdgeMeasurements(sample) else { return "no measurement for \(pick)" }
            guard edge.sharedBacked else { return "legacy fallback for \(pick)" }
            return check(edge)
        }
        let lineIssue = measured(SketchPick(kind:.edge,contour:0,index:0)) { edge in
            guard edge.a == SketchUV(u:0,v:0), edge.b == SketchUV(u:20,v:0),
                  edge.center == nil, abs(edge.value(.length)-20) < 1e-9,
                  abs(edge.value(.direction)) < 1e-9,
                  edge.point(.middle) == SketchUV(u:10,v:0),
                  edge.point(.center) == SketchUV(u:0,v:0) else { return "line measure" }
            return nil
        }
        if let issue = lineIssue { return issue }
        let circleIssue = measured(SketchPick(kind:.circle,contour:1,index:0)) { edge in
            guard edge.circle, edge.center == SketchUV(u:50,v:10),
                  abs(edge.radius-5) < 1e-9, abs(edge.value(.sweep)-360) < 1e-9,
                  abs(edge.value(.arcLength)-10 * .pi) < 1e-9,
                  edge.point(.center) == SketchUV(u:50,v:10) else { return "circle measure" }
            return nil
        }
        if let issue = circleIssue { return issue }
        let arcIssue = measured(SketchPick(kind:.edge,contour:3,index:1)) { edge in
            let middle = edge.point(.middle)
            guard edge.arc, edge.center == SketchUV(u:80,v:0),
                  abs(edge.radius-10) < 1e-9, abs(edge.value(.sweep)-180) < 1e-9,
                  abs(edge.value(.arcLength)-10 * .pi) < 1e-9,
                  abs(middle.u-80) < 1e-9, abs(middle.v-10) < 1e-9
            else { return "arc measure" }
            return nil
        }
        if let issue = arcIssue { return issue }
        let restart = SketchPick(kind:.edge,contour:2,index:1)
        sample.picks = [restart]
        guard EdgeMeasurements(sample) == nil, SharedMeasure.measure(sample,pick:restart) == nil
        else { return "restart measure should be unavailable" }
        return nil
    }

    func verifySharedSlot() -> String? {
        guard var slot = SharedSlot.makeDraft(a:SketchUV(u:0,v:0), b:SketchUV(u:40,v:0), width:10),
              slot.profiles.count == 1, slot.profiles[0].closed,
              slot.profiles[0].chain.count == 4,
              slot.profiles[0].isStraight(0), slot.profiles[0].isStraight(2),
              !slot.profiles[0].isStraight(1), !slot.profiles[0].isStraight(3)
        else { return "slot profile" }
        slot.picks = [SketchPick(kind:.edge,contour:0,index:1)]
        guard let arc = EdgeMeasurements(slot), arc.sharedBacked, arc.arc,
              abs(arc.radius-5) < 1e-9 else { return "slot arc measurement" }
        slot.picks = (0..<4).map { SketchPick(kind:.edge,contour:0,index:$0) }
        guard let update = SharedSketchMotion(slot).update(
            from:SketchUV(u:0,v:5), to:SketchUV(u:6,v:2), tolerance:0),
              let profiles = update.command.profiles, profiles.count == 1,
              profiles[0].closed, profiles[0].start == SketchUV(u:6,v:2),
              profiles[0].chain[0].end == SketchUV(u:46,v:2),
              profiles[0].chain[1].through == SketchUV(u:51,v:-3),
              profiles[0].chain[2].end == SketchUV(u:6,v:-8),
              profiles[0].chain[3].end == SketchUV(u:6,v:2)
        else { return "slot group motion" }
        return nil
    }

    static func verifyPointCoordinateLabels() -> Bool {
        let pointUV = SketchUV(u:10, v:20)
        var base = Draft()
        base.id = 17
        base.snap = false
        base.showDimensions = true
        base.addSegment(from:SketchUV(u:-40, v:-35), to:SketchUV(u:-10, v:-35), through:nil)
        base.profiles.append(SketchProfile(start:pointUV, standalonePoint:true))
        let ci = base.profiles.count - 1
        let pick = SketchPick(kind:.vertex, contour:ci, index:0)

        var sample = base
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:820, height:1080))
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        func paint() {
            _ = UIGraphicsImageRenderer(size:view.bounds.size).image { _ in view.draw(view.bounds) }
        }
        for angle: CGFloat in [0, 0.62, -0.8] {
            sample.rotation = angle
            sample.picks = []
            paint()
            guard view.marks.isEmpty,
                  view.mark(at:view.screenPointForVertex(pointUV.point)) == nil else { return false }
        }
        for angle: CGFloat in [0, 0.59, -1.15, 2.3] {
            sample.rotation = angle
            sample.picks = [pick]
            paint()
            guard view.maxBadgeTilt < 1e-6,
                  let xMark = view.marks.first(where:{ $0.key == DimensionKey.coordinate(ci, 0, false) }),
                  let yMark = view.marks.first(where:{ $0.key == DimensionKey.coordinate(ci, 0, true) }),
                  !xMark.frame.intersects(yMark.frame) else { return false }
            let xCenter = CGPoint(x:xMark.frame.midX, y:xMark.frame.midY)
            let yCenter = CGPoint(x:yMark.frame.midX, y:yMark.frame.midY)
            guard view.mark(at:xCenter)?.key == DimensionKey.coordinate(ci, 0, false),
                  view.mark(at:yCenter)?.key == DimensionKey.coordinate(ci, 0, true),
                  view.dimensionPick(at:xCenter) == nil, view.dimensionPick(at:yCenter) == nil,
                  !view.clearsSelection(at:xCenter), !view.clearsSelection(at:yCenter),
                  view.openPointCoordinateMark(at:xCenter), view.pointPadHost != nil else { return false }
            view.cancelPointCoordinateEdit()
            guard view.pointPadHost == nil, sample.profiles == base.profiles else { return false }
        }

        guard base.pointCoordinateCommand(contour:ci, vertex:0, y:false, value:.infinity) == nil,
              base.pointCoordinateCommand(contour:ci, vertex:0, y:false, value:100001) == nil,
              base.pointCoordinateCommand(contour:ci, vertex:3, y:false, value:1) == nil,
              base.pointCoordinateCommand(contour:99, vertex:0, y:false, value:1) == nil,
              let yCommand = base.pointCoordinateCommand(contour:ci, vertex:0, y:true, value:-12.5),
              yCommand.u == 10, yCommand.v == -12.5, yCommand.action == "move" else { return false }

        for size in [CGSize(width:375, height:320), CGSize(width:1024, height:768)] {
            var current = base
            current.picks = [pick]
            let surface = SketchSurface(frame:CGRect(origin:.zero, size:size))
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            var writes = [SketchCommand]()
            surface.onMove = { writes.append($0) }
            let originalProfiles = current.profiles

            surface.beginPointCoordinateEdit(y:false)
            guard let firstHost = surface.pointPadHost,
                  firstHost.view.superview === surface, firstHost.view.isUserInteractionEnabled,
                  firstHost.view.frame.minX >= -1e-6, firstHost.view.frame.minY >= -1e-6,
                  firstHost.view.frame.maxX <= size.width + 1e-6,
                  firstHost.view.frame.maxY <= size.height + 1e-6,
                  surface.pointPadInitialText == "10" else { return false }

            // Switching X -> Y resets the input seed instead of reusing text.
            surface.beginPointCoordinateEdit(y:true)
            guard let secondHost = surface.pointPadHost, secondHost !== firstHost,
                  firstHost.view.superview == nil, surface.pointPadInitialText == "20" else { return false }
            surface.beginPointCoordinateEdit(y:false)
            guard surface.pointPadInitialText == "10" else { return false }

            for bad in ["abc", "", "nan", "inf", "100001", "-100001"] {
                guard !surface.submitPointCoordinateEdit(bad) else { return false }
            }
            guard writes.isEmpty, surface.pointPadHost != nil else { return false }
            guard surface.submitPointCoordinateEdit("35"), writes.count == 1,
                  surface.pointPadHost == nil, current.profiles == originalProfiles else { return false }
            let cmd = writes[0]
            guard cmd.action == "move", cmd.id == current.id, cmd.contour == ci, cmd.vertex == 0,
                  cmd.u == 35, cmd.v == 20, cmd.points == nil else { return false }

            surface.beginPointCoordinateEdit(y:true)
            guard surface.pointPadHost != nil else { return false }
            surface.cancelPointCoordinateEdit()
            guard surface.pointPadHost == nil, writes.count == 1,
                  current.profiles == originalProfiles else { return false }

            // External selection, revision and geometry changes close without commit.
            surface.beginPointCoordinateEdit(y:false)
            current.picks = []
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
            current.picks = [pick]
            surface.beginPointCoordinateEdit(y:false)
            surface.revision += 1
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
            surface.beginPointCoordinateEdit(y:false)
            current.profiles[ci].start.u = 33
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
        }
        return true
    }

    static func verifyPointAndVertexDrags() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        var sample = Draft()
        sample.id = 11
        sample.snap = false
        sample.center = CGPoint(x:30, y:20)
        sample.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:20, v:0), through:nil)
        sample.profiles.append(SketchProfile(start:SketchUV(u:30, v:20), standalonePoint:true))
        let pointPick = SketchPick(kind:.vertex, contour:1, index:0)
        let lineEndPick = SketchPick(kind:.vertex, contour:0, index:1)
        sample.picks = [pointPick]
        let original = sample.profiles
        var movingFrame: Draft?
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        view.moving = Binding(get:{ movingFrame }, set:{ movingFrame = $0 })
        var moves = [SketchCommand]()
        var strokes = 0
        view.onMove = { moves.append($0) }
        view.onStroke = { _ in strokes += 1 }

        let pointScreen = view.screenPointForVertex(SketchUV(u:30, v:20).point)
        let endScreen = view.screenPointForVertex(SketchUV(u:20, v:0).point)
        guard view.dragTarget(pointScreen)?.edge == nil, view.dragTarget(endScreen)?.edge == nil else { return false }

        // Single selected standalone point drag.
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        let movedScreen = CGPoint(x:pointScreen.x + 36, y:pointScreen.y - 24)
        view.moveGeometry(to:movedScreen, finish:false)
        guard let firstPreview = movingFrame, firstPreview.profiles != original,
              sample.profiles == original, moves.isEmpty, strokes == 0 else { return false }
        view.moveGeometry(to:movedScreen, finish:true)
        guard moves.count == 1, moves[0].action == "reshape",
              moves[0].profiles == firstPreview.profiles else { return false }
        view.cancel()
        guard movingFrame == nil, sample.profiles == original, strokes == 0 else { return false }

        // System-style cancel discards preview and never calls onMove.
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        view.moveGeometry(to:CGPoint(x:pointScreen.x + 60, y:pointScreen.y + 50), finish:false)
        guard movingFrame != nil, moves.count == 1 else { return false }
        view.cancel()
        guard movingFrame == nil, moves.count == 1, sample.profiles == original else { return false }

        // Tap below drag threshold toggles selection without writing geometry.
        sample.picks = [pointPick]
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        view.moveGeometry(to:CGPoint(x:pointScreen.x + 1, y:pointScreen.y + 1), finish:true)
        view.cancel()
        guard moves.count == 1, sample.profiles == original, strokes == 0 else { return false }

        // Selected line endpoint .vertex moves via vertex motion, not freehand ink.
        sample.picks = [lineEndPick]
        view.drag = view.dragTarget(endScreen)
        view.ink = [endScreen]
        let lineTip = CGPoint(x:endScreen.x + 12, y:endScreen.y - 30)
        view.moveGeometry(to:lineTip, finish:false)
        guard let linePreview = movingFrame, linePreview.profiles != original else { return false }
        view.moveGeometry(to:lineTip, finish:true)
        guard moves.count == 2, moves[1].profiles == linePreview.profiles,
              moves[1].profiles?[1] == original[1], strokes == 0 else { return false }
        view.cancel()

        // Multi-selected vertices translate together preserving relative offset.
        sample.picks = [pointPick, lineEndPick]
        view.drag = view.dragTarget(pointScreen)
        guard view.drag?.source.picks.count == 2, view.drag?.edge == nil else { return false }
        view.ink = [pointScreen]
        let groupTip = CGPoint(x:pointScreen.x - 30, y:pointScreen.y + 20)
        view.moveGeometry(to:groupTip, finish:false)
        guard let groupPreview = movingFrame else { return false }
        let d0a = groupPreview.profiles[0].vertex(1).distance(to: original[0].vertex(1))
        let d1a = groupPreview.profiles[1].vertex(0).distance(to: original[1].vertex(0))
        let p0 = groupPreview.profiles[0].vertex(1), p1 = groupPreview.profiles[1].vertex(0)
        let b0 = original[0].vertex(1), b1 = original[1].vertex(0)
        guard d0a > 1, abs(d0a - d1a) < 1e-6,
              (p0.u - b0.u).isFinite, abs((p0.u - b0.u) - (p1.u - b1.u)) < 1e-6,
              abs((p0.v - b0.v) - (p1.v - b1.v)) < 1e-6 else { return false }
        view.moveGeometry(to:groupTip, finish:true)
        guard moves.count == 3, moves[2].profiles == groupPreview.profiles else { return false }
        view.cancel()

        sample.picks = []
        guard view.dragTarget(pointScreen) == nil else { return false }
        return true
    }

    static func verifySolverAssistedDrag() -> Bool {
        do {
            func encoded(_ command: SketchCommand) throws -> String {
                let data = try JSONEncoder().encode(command)
                guard let text = String(data:data, encoding:.utf8) else { throw CocoaError(.coderInvalidValue) }
                return text
            }
            func snapshots(_ bridge: Rad3DCoreBridge) throws -> [SketchSnapshot] {
                let text = try bridge.sketchesJSON()
                return try JSONDecoder().decode([SketchSnapshot].self, from:Data(text.utf8))
            }
            func snapshot(_ bridge: Rad3DCoreBridge, id: Int32) throws -> SketchSnapshot {
                guard let found = try snapshots(bridge).first(where:{ $0.id == id }) else { throw CocoaError(.coderInvalidValue) }
                return found
            }
            func sameProfiles(_ a: [SketchProfile], _ b: [SketchProfile], tolerance: Double) -> Bool {
                guard a.count == b.count else { return false }
                for (pa, pb) in zip(a, b) {
                    guard pa.vertexCount == pb.vertexCount, pa.chain.count == pb.chain.count,
                          abs(pa.radius - pb.radius) <= tolerance else { return false }
                    for vi in 0..<pa.vertexCount where pa.vertex(vi).distance(to:pb.vertex(vi)) > tolerance { return false }
                    for i in pa.chain.indices {
                        switch (pa.chain[i].through, pb.chain[i].through) {
                        case (nil, nil): continue
                        case let (ma?, mb?): if ma.distance(to:mb) > tolerance { return false }
                        default: return false
                        }
                    }
                }
                return true
            }

            let root = Rad3DCoreBridge()
            var initial = Draft()
            initial.name = "约束拖动自检"
            initial.id = 0
            initial.snap = false
            initial.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:40, v:0), through:nil)
            initial.addSegment(from:SketchUV(u:0, v:20), to:SketchUV(u:40, v:20), through:nil)
            guard initial.profiles.count == 2 else { return false }
            var put = SketchCommand.put(initial)
            put.id = 0
            put.support = nil
            let s1 = try root.sketchCommand(encoded(put), revision:root.revision())
            let stored = try snapshots(s1)
            guard stored.count == 1 else { return false }
            var constrained = Draft(snapshot:stored[0])
            constrained.picks = [SketchPick(kind:.edge, contour:0, index:0),
                                 SketchPick(kind:.edge, contour:1, index:0)]
            guard let parallel = constrained.makeConstraint(.parallel) else { return false }
            let session = try s1.sketchCommand(encoded(.addConstraint(constrained.id, parallel)),
                                              revision:s1.revision())
            let sourceSnap = try snapshot(session, id:constrained.id)
            var source = Draft(snapshot:sourceSnap)
            source.snap = false
            source.picks = [SketchPick(kind:.vertex, contour:0, index:1)]
            guard source.needsSolverDrag, source.constraints.count == 1 else { return false }

            let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
            var bound = source
            view.model = Binding(get:{ bound }, set:{ bound = $0 })
            var movingFrame: Draft?
            view.moving = Binding(get:{ movingFrame }, set:{ movingFrame = $0 })
            view.revision = session.revision()
            var moves = [SketchCommand]()
            var strokes = 0
            view.onMove = { moves.append($0) }
            view.onStroke = { _ in strokes += 1 }

            let seedUV = source.profiles[0].vertex(1)
            let startScreen = view.screenPointForVertex(seedUV.point)
            let targetUV = SketchUV(u:seedUV.u + 9, v:seedUV.v + 7)
            let targetScreen = view.screenPointForVertex(targetUV.point)

            // Reproduce the old failure: local H/V-only motion yields a reshape
            // that violates parallel and is rejected by the core.
            let originUV = SketchUV(view.unsnappedWorld(startScreen))
            let tipUV = SketchUV(view.unsnappedWorld(targetScreen))
            guard let naive = SharedSketchMotion(source).update(from:originUV, to:tipUV, tolerance:0,
                                                                 previous:nil, gridStep:0) else { return false }
            if (try? session.sketchCommand(encoded(naive.command), revision:session.revision())) != nil { return false }

            let sourceJSON = try session.sketchesJSON()
            var refuseNext = false
            var lastTargetCommand: SketchCommand?
            view.onSolverMovePreview = { sourceDraft, command in
                if refuseNext { return nil }
                lastTargetCommand = command
                return session.solveSketchPreview(command, baseRevision:session.revision())
            }

            guard let target = view.dragTarget(startScreen), target.edge == nil else { return false }
            view.drag = target
            view.ink = [startScreen]
            view.moveGeometry(to:targetScreen, finish:false)
            guard let preview1 = movingFrame, preview1.profiles != source.profiles,
                  moves.isEmpty, strokes == 0 else { return false }
            let afterPreviewJSON = try session.sketchesJSON()
            guard afterPreviewJSON == sourceJSON else { return false }
            guard preview1.profiles[0].vertex(1).distance(to:targetUV) < 1e-4 else { return false }

            // Parallel residual of preview must hold and reshape candidate must pass check().
            let a0 = preview1.profiles[0].from(0), b0 = preview1.profiles[0].to(0)
            let a1 = preview1.profiles[1].from(0), b1 = preview1.profiles[1].to(0)
            let crossResidual = abs((b0.u - a0.u)*(b1.v - a1.v) - (b0.v - a0.v)*(b1.u - a1.u)) /
                max(1e-9, a0.distance(to:b0) * a1.distance(to:b1))
            guard crossResidual < 1e-6 else { return false }
            var directReshape = SketchCommand.put(preview1)
            directReshape.action = "reshape"
            guard (try? session.sketchCommand(encoded(directReshape),
                                             revision:session.revision())) != nil else { return false }

            // Isolated helper used by ContentView one-line closure gives same result.
            guard let lastTargetCommand,
                  let isolated = Rad3DCoreBridge.solveSketchPreviewIsolated(source, command:lastTargetCommand),
                  sameProfiles(isolated.profiles, preview1.profiles, tolerance:1e-5) else { return false }

            view.moveGeometry(to:targetScreen, finish:true)
            guard moves.count == 1, moves[0].action == "reshape", strokes == 0 else { return false }
            let afterLiftJSON = try session.sketchesJSON()
            guard afterLiftJSON == sourceJSON else { return false }
            view.cancel()
            guard movingFrame == nil, moves.count == 1 else { return false }

            // Committing captured command to the unchanged source session succeeds
            // and matches preview; one undo restores the exact pre-drag sketch.
            guard let committedSession = try? session.sketchCommand(encoded(moves[0]),
                                                                     revision:session.revision()) else { return false }
            let committedSnap = try snapshot(committedSession, id:source.id)
            guard sameProfiles(committedSnap.profiles, preview1.profiles, tolerance:1e-6) else { return false }
            do { _ = try committedSession.undo() } catch { return false }
            let undoneSnap = try snapshot(committedSession, id:source.id)
            guard undoneSnap.profiles == sourceSnap.profiles,
                  undoneSnap.constraints == sourceSnap.constraints else { return false }

            // Infeasible target -> solver returns nil: last valid preview stays on
            // screen, source session untouched, lift commits that valid preview.
            bound = source
            movingFrame = nil
            refuseNext = false
            guard let target2 = view.dragTarget(startScreen) else { return false }
            view.drag = target2
            let midScreen = view.screenPointForVertex(SketchUV(u:seedUV.u + 5, v:seedUV.v + 3).point)
            view.moveGeometry(to:midScreen, finish:false)
            guard let lastGood = movingFrame, lastGood.profiles != source.profiles,
                  moves.count == 1 else { return false }
            refuseNext = true
            let badScreen = view.screenPointForVertex(SketchUV(u:seedUV.u + 400, v:seedUV.v + 300).point)
            view.moveGeometry(to:badScreen, finish:false)
            guard moves.count == 1, movingFrame?.profiles == lastGood.profiles else { return false }
            view.moveGeometry(to:badScreen, finish:true)
            guard moves.count == 2, moves[1].profiles == lastGood.profiles else { return false }
            view.cancel()
            refuseNext = false
            guard movingFrame == nil else { return false }
            let finalSourceJSON = try session.sketchesJSON()
            guard finalSourceJSON == sourceJSON else { return false }

            var invalidMove = SketchCommand(action:"move", id:source.id)
            invalidMove.contour = 0; invalidMove.vertex = 99; invalidMove.u = 0; invalidMove.v = 0
            guard session.solveSketchPreview(invalidMove, baseRevision:session.revision()) == nil else { return false }

            // removeConstraint removes only on candidate success and restores DOF.
            guard let parallelID = sourceSnap.constraints.first(where:{ $0.kind == .parallel })?.id else { return false }
            let remove = SketchCommand.removeConstraint(source.id, constraint:parallelID)
            guard let removedSession = try? session.sketchCommand(encoded(remove),
                                                                  revision:session.revision()) else { return false }
            let removedSnap = try snapshot(removedSession, id:source.id)
            guard !removedSnap.constraints.contains(where:{ $0.id == parallelID }),
                  removedSnap.constraints.count == sourceSnap.constraints.count - 1,
                  let dofBefore = sourceSnap.remainingDof, let dofAfter = removedSnap.remainingDof,
                  dofAfter > dofBefore, !Draft(snapshot:removedSnap).needsSolverDrag else { return false }
            let badRemove = SketchCommand.removeConstraint(source.id, constraint:999999)
            if (try? session.sketchCommand(encoded(badRemove), revision:session.revision())) != nil { return false }
            let endJSON = try session.sketchesJSON()
            guard endJSON == sourceJSON else { return false }
            return true
        } catch {
            return false
        }
    }

    static func verifyTrimLimitations() -> Bool {
        var d = Draft()
        d.id = 23
        d.snap = false
        d.addSegment(from:SketchUV(u:-20, v:-20), to:SketchUV(u:20, v:-20), through:nil)
        guard let oval = SketchPrimitive.ellipse.profile(from:SketchUV(u:40, v:20),
                                                         to:SketchUV(u:50, v:26)) else { return false }
        d.profiles.append(oval)
        var fit = Draft()
        guard fit.applySplineStroke(mode:.fit, stroke:[SketchUV(u:0, v:40), SketchUV(u:10, v:48),
                                                       SketchUV(u:25, v:44), SketchUV(u:40, v:52)]) != nil else { return false }
        d.profiles.append(fit.profiles[0])
        var control = Draft()
        guard control.applySplineStroke(mode:.control, stroke:[SketchUV(u:60, v:40), SketchUV(u:72, v:55),
                                                               SketchUV(u:88, v:42), SketchUV(u:100, v:56)]) != nil else { return false }
        d.profiles.append(control.profiles[0])

        guard d.trimLimitation(contour:0) == nil,
              let ellipseReason = d.trimLimitation(contour:1), ellipseReason.contains("椭圆"),
              let fitReason = d.trimLimitation(contour:2), fitReason.contains("样条"),
              let controlReason = d.trimLimitation(contour:3), controlReason.contains("样条"),
              d.trimLimitation(contour:nil) == nil else { return false }

        var sample = d
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        var moves = 0, taps = 0, handles = 0
        view.onMove = { _ in moves += 1 }
        view.onToolTap = { _, _ in taps += 1 }
        view.onHandle = { _ in handles += 1 }
        let original = sample.profiles

        let targets: [(SketchUV, Int, String)] = [
            (SketchUV(u:50, v:20), 1, ellipseReason),
            (d.profiles[2].splineSamples(edge:0, steps:24)[12], 2, fitReason),
            (d.profiles[3].splineSamples(edge:0, steps:24)[12], 3, controlReason)
        ]
        for (worldPoint, expectedContour, expectedReason) in targets {
            let screen = view.screenPointForVertex(worldPoint.point)
            let beforeTaps = taps
            guard !view.applyTrim(ProfileEdit(.trim), at:screen),
                  sample.profiles == original, sample.hint == expectedReason,
                  moves == 0, handles == 0, taps == beforeTaps else { return false }
            var explicit = ProfileEdit(.trim)
            explicit.trimPick = SketchPick(kind:expectedContour == 1 ? .circle : .edge,
                                           contour:expectedContour, index:0)
            explicit.hit = worldPoint
            guard explicit.command(d) == nil, !view.applyTrim(explicit),
                  sample.profiles == original, moves == 0, handles == 0,
                  taps == beforeTaps else { return false }
        }

        // Stroke path crossing a spline is also refused before onHandle/onMove.
        let s0 = d.profiles[2].splineSamples(edge:0, steps:24)[12]
        var pathTrim = ProfileEdit(.trim)
        pathTrim.trimPath = [SketchUV(u:s0.u - 1, v:s0.v - 15), SketchUV(u:s0.u + 1, v:s0.v + 15)]
        guard d.trimLimitation(edit:pathTrim) != nil, pathTrim.command(d) == nil,
              !view.applyTrim(pathTrim), sample.profiles == original, moves == 0, handles == 0 else { return false }

        // Ordinary straight line is still allowed to enter normal trim flow.
        var lines = Draft()
        lines.id = 24
        lines.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:40, v:0), through:nil)
        var lineSample = lines
        lineSample.picks = []
        let lineView = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        lineView.model = Binding(get:{ lineSample }, set:{ lineSample = $0 })
        var lineTaps = 0, lineMoves = 0
        lineView.onToolTap = { _, _ in lineTaps += 1 }
        lineView.onMove = { _ in lineMoves += 1 }
        guard lines.trimLimitation(contour:0) == nil else { return false }
        var pointTrim = ProfileEdit(.trim)
        pointTrim.trimPick = SketchPick(kind:.edge, contour:0, index:0)
        pointTrim.hit = SketchUV(u:10, v:0)
        guard let command = pointTrim.command(lines), command.action == "trim",
              lineView.applyTrim(pointTrim), lineTaps == 1, lineMoves == 0,
              lineSample.profiles == lines.profiles else { return false }
        lineTaps = 0
        let lineMid = lineView.screenPointForVertex(SketchUV(u:10, v:0).point)
        guard lineView.applyTrim(ProfileEdit(.trim), at:lineMid), lineTaps == 1, lineMoves == 0 else { return false }
        return true
    }

    static func verifyStrokeLiftProtection() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        var sample = Draft()
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        var strokes = 0, moves = 0
        view.onStroke = { _ in strokes += 1 }
        view.onMove = { _ in moves += 1 }
        let staleArc = PencilStroke.ArcFit(start:CGPoint(x:600, y:100), center:CGPoint(x:600, y:160),
                                           end:CGPoint(x:660, y:160), sweep:CGFloat.pi/2)

        // 9 backtracking traces: 3 directions x net chords 3.3 / 4.1 / 4.7 pt,
        // each with travel >= 9 pt. Shared recognizer and lift both refuse.
        func jitterTrace(chord: Double, angle: Double, origin: CGPoint) -> [CGPoint] {
            let dirX = cos(angle), dirY = sin(angle)
            var pts: [CGPoint] = []
            for i in 0...12 {
                let distance = 18.0 * Double(i)/12.0
                pts.append(CGPoint(x:origin.x + CGFloat(dirX*distance), y:origin.y + CGFloat(dirY*distance)))
            }
            for i in 1...12 {
                let distance = 18.0 + (chord - 18.0) * Double(i)/12.0
                pts.append(CGPoint(x:origin.x + CGFloat(dirX*distance), y:origin.y + CGFloat(dirY*distance)))
            }
            return pts
        }
        let origin = CGPoint(x:700, y:520)
        for angle in [0.0, Double.pi*2/3, -Double.pi*2/3] {
            for chord in [3.3, 4.1, 4.7] {
                let trace = jitterTrace(chord:chord, angle:angle, origin:origin)
                if let _ = PencilStroke.recognize(trace) { return false }
                guard let first = trace.first, let last = trace.last else { return false }
                sample = Draft()
                sample.id = 31
                sample.snap = false
                sample.addSegment(from:SketchUV(u:-80, v:-60), to:SketchUV(u:-60, v:-60), through:nil)
                sample.picks = [SketchPick(kind:.edge, contour:0, index:0)]
                let originalProfiles = sample.profiles
                guard view.pick(at:first) == nil else { return false }
                view.ink = Array(trace.dropLast())
                view.displayedCurve = .arc(staleArc) // stale arc cache must be ignored
                let beforeStrokes = strokes
                let committed = view.completeFreehandStroke(tipPoint:last)
                guard !committed, strokes == beforeStrokes, moves == 0,
                      sample.profiles == originalProfiles, sample.picks.isEmpty,
                      view.displayedCurve == nil else { return false }
                view.cancel()
            }
        }

        // Clean long line with an isolated lift sample jumping back near start.
        sample = Draft()
        sample.id = 32
        sample.snap = false
        sample.automaticRelations = false
        let lineStart = CGPoint(x:200, y:300), lineEnd = CGPoint(x:360, y:300)
        var cleanLine: [CGPoint] = []
        for i in 0...40 {
            cleanLine.append(CGPoint(x:lineStart.x + CGFloat(i)*4, y:lineStart.y))
        }
        let jumpBack = CGPoint(x:lineStart.x + 1, y:lineStart.y + 1)
        view.ink = cleanLine
        view.displayedCurve = .arc(staleArc)
        guard view.completeFreehandStroke(tipPoint:jumpBack) else { return false }
        let expectedStart = SketchUV(view.unsnappedWorld(lineStart))
        let expectedEnd = SketchUV(view.unsnappedWorld(lineEnd))
        let jumpUV = SketchUV(view.unsnappedWorld(jumpBack))
        guard strokes == 1, moves == 0, sample.profiles.count == 1 else { return false }
        let lineProfile = sample.profiles[0]
        guard lineProfile.chain.count == 1, lineProfile.isStraight(0),
              lineProfile.start.distance(to:expectedStart) < 1e-4,
              lineProfile.end.distance(to:expectedEnd) < 1e-4,
              lineProfile.end.distance(to:jumpUV) > 5,
              view.displayedCurve == nil else { return false }
        view.cancel()

        // Stale arc cache followed by shaky straight input commits a straight line.
        sample = Draft()
        sample.id = 33
        sample.snap = false
        sample.automaticRelations = false
        var shakyLine: [CGPoint] = []
        for i in 0...64 {
            let x = 120.0 + Double(i) * (160.0/64.0)
            let y = 500.0 + 1.1 * sin(Double(i)*1.7)
            shakyLine.append(CGPoint(x:CGFloat(x), y:CGFloat(y)))
        }
        guard case .line? = PencilStroke.recognize(shakyLine), let shakyTip = shakyLine.last else { return false }
        view.ink = shakyLine
        view.displayedCurve = .arc(staleArc)
        guard view.completeFreehandStroke(tipPoint:shakyTip) else { return false }
        let shakyExpectedStart = SketchUV(view.unsnappedWorld(shakyLine[0]))
        let shakyExpectedEnd = SketchUV(view.unsnappedWorld(shakyTip))
        guard strokes == 2, sample.profiles.count == 1, sample.profiles[0].isStraight(0),
              sample.profiles[0].chain[0].through == nil,
              sample.profiles[0].start.distance(to:shakyExpectedStart) < 1e-4,
              sample.profiles[0].end.distance(to:shakyExpectedEnd) < 1e-4,
              view.displayedCurve == nil else { return false }
        view.cancel()
        return strokes == 2 && moves == 0
    }
#endif
    private func unsnappedWorld(_ p: CGPoint) -> CGPoint {
        let local = localPoint(p)
        let ox = bounds.midX + d.offset.width, oy = bounds.midY + d.offset.height
        return CGPoint(x: d.center.x + (local.x - ox) / scale,
                       y: d.center.y - (local.y - oy) / scale)
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        isAccessibilityElement = true
        accessibilityLabel = "草图绘制区域"
        accessibilityHint = "使用 Apple Pencil 绘制直线、弧或圆；无笔时使用工具栏数值输入与约束。"
        accessibilityTraits = .allowsDirectInteraction
        contentMode = .redraw
        backgroundColor = SketchStyle.Surface.canvas
        NotificationCenter.default.addObserver(self, selector: #selector(appearanceDidChange),
                                               name: .rad3dAppearanceDidChange, object: nil)
        let pen = UIPencilInteraction()
        pen.delegate = self
        addInteraction(pen)
        let hover = UIHoverGestureRecognizer(target: self, action: #selector(hoverSpline(_:)))
        hover.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
        hover.cancelsTouchesInView = false
        addGestureRecognizer(hover)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(panCanvas))
        pan.minimumNumberOfTouches = 1
        pan.maximumNumberOfTouches = 2
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(zoom))
        let turn = UIRotationGestureRecognizer(target: self, action: #selector(rotateCanvas))
        for g in [pan, pinch, turn] as [UIGestureRecognizer] {
            g.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
            g.cancelsTouchesInView = false
            g.delegate = self
            addGestureRecognizer(g)
        }
        let regionTap = UITapGestureRecognizer(target: self, action: #selector(tapRegion(_:)))
        regionTap.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
        regionTap.cancelsTouchesInView = false
        regionTap.delegate = self
        addGestureRecognizer(regionTap)
        let blankTap = UITapGestureRecognizer(target: self, action: #selector(tapBlank(_:)))
        blankTap.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
        blankTap.cancelsTouchesInView = false
        blankTap.require(toFail: pan)
        blankTap.delegate = self
        addGestureRecognizer(blankTap)
    }
    required init?(coder: NSCoder) { fatalError() }

    deinit {
        dismissPointCoordinateEdit()
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        validatePointCoordinatePad()
    }

    @objc private func appearanceDidChange() {
        backgroundColor = SketchStyle.Surface.canvas
        setNeedsDisplay()
    }

    override func traitCollectionDidChange(_ previousTraitCollection: UITraitCollection?) {
        super.traitCollectionDidChange(previousTraitCollection)
        backgroundColor = SketchStyle.Surface.canvas
        setNeedsDisplay()
    }

    func pencilInteractionDidTap(_ interaction: UIPencilInteraction) { shortcut?(false) }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveTap tap: UIPencilInteraction.Tap) { shortcut?(false) }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveSqueeze squeeze: UIPencilInteraction.Squeeze) {
        if squeeze.phase == .ended { shortcut?(true) }
    }
    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        other.view === self
    }
    private func cancel() {
        dismissPointCoordinateEdit()
        labelDrag = nil
        primitivePreview = nil
        movingPoint = nil
        ellipseAxis = nil
        if rectangleHandle != nil || slotHandle != nil, moving?.wrappedValue != nil { moving?.wrappedValue = nil }
        slotHandle = nil
        rectangleHandle = nil
        polygonHandle = nil
        constructionPreview = nil
        primitiveBadge = nil
        primitiveHit = nil
        primitiveAnchor = nil
        handleDrag = nil
        trimStart = nil
        handleValue = nil
        handleMoved = false
        clearingSelection = false
        drag?.shared?.cancel()
        splineHover = nil
        splineHold?.cancel()
        splineHold = nil
        if splineDrag != nil || holdPreview != nil { moving?.wrappedValue = nil }
        holdPreview = nil
        splineDrag = nil
        splineDownPoint = nil
        splineMoved = false
        splineExtension = nil
        if drag != nil { moving?.wrappedValue = nil; drag = nil }
        dragSnap = nil
        pendingMove = nil
        stroke = nil
        tracker = PencilArcTracker()
        displayedCurve = nil
        arcStart = nil
        ink.removeAll(keepingCapacity:true)
        tip = ""
        setNeedsDisplay()
    }

    private func dragTarget(_ point: CGPoint, time: UInt64 = 0) -> Drag? {
        guard !editing, !d.paused, d.id != 0, !d.picks.isEmpty else { return nil }
        let origin = SketchUV(unsnappedWorld(point))
        var source = d
        // C++ motion views only project profile.start for circles and edge 0, so
        // standalone points with empty chains use SketchMotion's node projection.
        let hasSelectedStandalone = source.picks.contains { item in
            item.kind == .vertex && source.profiles.indices.contains(item.contour) &&
                source.profiles[item.contour].standalonePoint == true
        }
        let sharedMotion = sharedEnabled && !source.hasSpline && !hasSelectedStandalone
        if sharedMotion, let edge = EdgeMeasurements(source),
           let native = SharedDrag(source,revision:revision,pivot:pivot,scale:scale,down:point,time:time) {
            return Drag(source:source,edge:edge,origin:origin,resize:false,motion:nil,shared:native,
                        sourceRevision:revision)
        }
        if source.picks.count == 1, let edge = EdgeMeasurements(source), !edge.circle {
            let da = origin.distance(to:edge.a), db = origin.distance(to:edge.b)
            let span = edge.span
            if min(da,db) <= min(Double(13/scale),span*0.34) {
                return Drag(source:source,edge:edge,origin:origin,resize:false,
                            motion:sharedMotion
                                ? .shared(SharedSketchMotion(source,handle:edge.pick,end:db<da))
                                : .legacy(SketchMotion(source,handle:edge.pick,end:db<da)),
                            sourceRevision:revision)
            }
        }
        // Selected vertex / standalone point handles win over circle centers and
        // never fall through to starting a freehand stroke.
        let handleRadius = Double(13/scale)
        var bestVertexDistance: Double?
        for item in source.picks where item.kind == .vertex {
            guard source.profiles.indices.contains(item.contour) else { continue }
            let p = source.profiles[item.contour]
            guard item.index >= 0, item.index < p.vertexCount else { continue }
            let distance = p.vertex(item.index).distance(to: origin)
            guard distance <= handleRadius else { continue }
            if bestVertexDistance.map({ distance < $0 }) ?? true {
                bestVertexDistance = distance
            }
        }
        if bestVertexDistance != nil {
            let motion: SketchMotionDriver = sharedMotion
                ? .shared(SharedSketchMotion(d)) : .legacy(SketchMotion(d))
            return Drag(source:d,edge:nil,origin:origin,resize:false,motion:motion,
                        sourceRevision:revision)
        }
        var limit = Double(13/scale)
        var target: SketchPick?
        func consider(_ center: SketchUV,_ radius: Double,_ pick: SketchPick) {
            let distance = center.distance(to:origin)
            if distance <= min(limit,radius*0.55) {
                limit = distance
                target = pick
            }
        }
        for item in source.picks where source.profiles.indices.contains(item.contour) {
            let p = source.profiles[item.contour]
            if item.kind == .circle { consider(p.start,p.radius,item) }
            if item.kind == .edge, let g = p.arcGeometry(edge:item.index) {
                consider(g.center,g.radius,item)
            }
        }
        let centerHit = target != nil
        guard let hit = target ?? pick(at:point,vertices:false), source.picks.contains(hit) else { return nil }
        source.picks = [hit]
        guard let edge = EdgeMeasurements(source) else { return nil }
        let resize = d.picks.count == 1 && edge.arc && !centerHit
        let motion: SketchMotionDriver? = resize ? nil :
            ((sharedEnabled && !d.hasSpline) ? .shared(SharedSketchMotion(d)) : .legacy(SketchMotion(d)))
        return Drag(source:d,edge:edge,origin:origin,resize:resize,motion:motion,
                    sourceRevision:revision)
    }

    private func moveGeometry(to point: CGPoint, finish: Bool, time: UInt64 = 0) {
        guard let current = drag, d.id == current.source.id, !d.paused, !editing,
              d.profiles == current.source.profiles, d.picks == current.source.picks else { return }
        if current.source.needsSolverDrag && onSolverMovePreview != nil {
            updateSolverDrag(current, to: point, finish: finish)
            return
        }
        if let shared = current.shared {
            switch shared.feed(point,time:time,finish:finish,revision:revision,current:d,pivot:pivot,scale:scale) {
            case .tap: selectSketch(screenPoint:ink.first ?? point)
            case .commit(let command): onMove?(command)
            case .preview(let command,let snap):
                guard let profiles = command.profiles else { return }
                var frame = current.source
                frame.profiles = profiles
                dragSnap = snap
                moving?.wrappedValue = frame
                setNeedsDisplay()
            case .cancelled: moving?.wrappedValue = nil; dragSnap = nil
            case .waiting: break
            }
            return
        }
        if current.edge == nil {
            moveSelectedVertices(current, to: point, finish: finish)
            return
        }
        if finish, let pendingMove {
            if pendingMove.profiles != current.source.profiles { onMove?(pendingMove) }
            return
        }
        let tip = SketchUV(unsnappedWorld(point))
        let distance = tip.distance(to:current.origin)*Double(scale)
        if moving?.wrappedValue == nil && distance < 4 {
            if finish { selectSketch(screenPoint:ink.first ?? point) }
            return
        }
        let command: SketchCommand
        if let motion = current.motion {
            guard let update = motion.update(from:current.origin,to:tip,tolerance:Double(11/scale),
                                              previous:dragSnap,gridStep:Double(gridStep)) else { return }
            dragSnap = update.snap
            command = update.command
        } else {
            guard let edge = current.edge,
                  let resized = edge.dragged(current.source,from:current.origin,to:tip,resize:true) else { return }
            command = resized
        }
        guard let profiles = command.profiles else { return }
        if finish {
            if profiles != current.source.profiles { onMove?(command) }
        } else {
            var frame = current.source
            frame.profiles = profiles
            pendingMove = command
            moving?.wrappedValue = frame
            setNeedsDisplay()
        }
    }

    private func moveSelectedVertices(_ current: Drag, to point: CGPoint, finish: Bool) {
        guard let motion = current.motion else { return }
        let tip = SketchUV(unsnappedWorld(point))
        let travel = tip.distance(to:current.origin) * Double(scale)
        if finish {
            pendingMove = nil
            guard travel >= 4 else {
                if moving?.wrappedValue == nil { selectSketch(screenPoint:ink.first ?? point) }
                moving?.wrappedValue = nil
                return
            }
            if let update = motion.update(from:current.origin,to:tip,tolerance:Double(11/scale),
                                          previous:dragSnap,gridStep:Double(gridStep)),
               let profiles = update.command.profiles, profiles != current.source.profiles {
                onMove?(update.command)
            }
            return
        }
        if moving?.wrappedValue == nil && travel < 4 { return }
        guard let update = motion.update(from:current.origin,to:tip,tolerance:Double(11/scale),
                                         previous:dragSnap,gridStep:Double(gridStep)) else { return }
        dragSnap = update.snap
        pendingMove = update.command
        if let profiles = update.command.profiles, profiles != current.source.profiles {
            var frame = current.source
            frame.profiles = profiles
            moving?.wrappedValue = frame
        } else {
            pendingMove = nil
            moving?.wrappedValue = nil
        }
        setNeedsDisplay()
    }

    private func updateSolverDrag(_ current: Drag, to point: CGPoint, finish: Bool) {
        guard current.sourceRevision == revision else { return }
        if finish {
            let solved = drag?.solvedPreview
            drag?.solvedPreview = nil
            pendingMove = nil
            if let solved, solved.profiles != current.source.profiles {
                var command = SketchCommand.put(solved)
                command.action = "reshape"
                onMove?(command)
            }
            return
        }
        let tip = SketchUV(unsnappedWorld(point))
        let distance = tip.distance(to:current.origin) * Double(scale)
        if moving?.wrappedValue == nil && distance < 4 { return }
        dragSnap = nil
        let source = current.source

        // Collect the selected seed vertices, in deterministic pick order.
        var seeds: [(contour: Int, vertex: Int)] = []
        func appendSeed(_ ci: Int, _ vi: Int) {
            guard ci >= 0, ci < source.profiles.count, vi >= 0,
                  vi < source.profiles[ci].vertexCount else { return }
            if !seeds.contains(where: { $0.contour == ci && $0.vertex == vi }) {
                seeds.append((ci, vi))
            }
        }
        for pick in source.picks where source.profiles.indices.contains(pick.contour) {
            let p = source.profiles[pick.contour]
            switch pick.kind {
            case .vertex:
                appendSeed(pick.contour, pick.index)
            case .circle:
                appendSeed(pick.contour, 0)
            case .edge:
                guard !p.isCircle, p.chain.indices.contains(pick.index) else { continue }
                if p.chain[pick.index].restart == nil { appendSeed(pick.contour, pick.index) }
                let endVertex = p.closed && pick.index + 1 == p.chain.count ? 0 : pick.index + 1
                appendSeed(pick.contour, endVertex)
            }
        }
        guard !seeds.isEmpty else { return }

        // Local motion only supplies desired target positions, never the final
        // geometry. All persistent constraints are decided by the shared solver.
        var candidateProfiles: [SketchProfile]?
        if let motion = current.motion {
            candidateProfiles = motion.update(from:current.origin, to:tip, tolerance:0,
                                              previous:nil, gridStep:0)?.command.profiles
        } else if let edge = current.edge {
            candidateProfiles = edge.dragged(source, from:current.origin, to:tip, resize:true)?.profiles
        }
        let du = tip.u - current.origin.u, dv = tip.v - current.origin.v
        var moves: [SketchPointMove] = []
        for seed in seeds {
            let base = source.profiles[seed.contour].vertex(seed.vertex)
            let target: SketchUV
            if let candidateProfiles, candidateProfiles.indices.contains(seed.contour),
               seed.vertex < candidateProfiles[seed.contour].vertexCount {
                target = candidateProfiles[seed.contour].vertex(seed.vertex)
            } else {
                target = SketchUV(u:base.u + du, v:base.v + dv)
            }
            if target.u.isFinite, target.v.isFinite, target.distance(to:base) > 1e-7 {
                moves.append(SketchPointMove(contour:seed.contour, vertex:seed.vertex, u:target.u, v:target.v))
            }
        }
        if moves.isEmpty {
            guard abs(du) + abs(dv) > 1e-7 else {
                drag?.solvedPreview = source
                moving?.wrappedValue = nil
                setNeedsDisplay()
                return
            }
            moves = seeds.map { seed in
                let base = source.profiles[seed.contour].vertex(seed.vertex)
                return SketchPointMove(contour:seed.contour, vertex:seed.vertex, u:base.u + du, v:base.v + dv)
            }
        }

        var targetCommand: SketchCommand
        if moves.count == 1 {
            targetCommand = SketchCommand(action:"move", id:source.id)
            targetCommand.contour = moves[0].contour
            targetCommand.vertex = moves[0].vertex
            targetCommand.u = moves[0].u
            targetCommand.v = moves[0].v
        } else {
            targetCommand = SketchCommand.movePoints(source.id, moves:moves)
        }
        var solved = onSolverMovePreview?(source, targetCommand)
        if solved == nil, moves.count > 1 {
            // Sequential editPoint on many targets can over-constrain an
            // intermediate step; fall back to the grabbed seed's target.
            let primary = seeds.min { lhs, rhs in
                source.profiles[lhs.contour].vertex(lhs.vertex).distance(to:current.origin) <
                source.profiles[rhs.contour].vertex(rhs.vertex).distance(to:current.origin)
            } ?? seeds[0]
            if let move = moves.first(where: { $0.contour == primary.contour && $0.vertex == primary.vertex }) {
                var single = SketchCommand(action:"move", id:source.id)
                single.contour = move.contour
                single.vertex = move.vertex
                single.u = move.u
                single.v = move.v
                solved = onSolverMovePreview?(source, single)
            }
        }
        guard let solved, solved.profiles.count == source.profiles.count else {
            // Keep the last valid solver preview; never snap back on a failed solve.
            setNeedsDisplay()
            return
        }
        var frame = source
        frame.profiles = solved.profiles
        frame.constraints = solved.constraints
        frame.remainingDof = solved.remainingDof
        frame.overConstrained = solved.overConstrained
        frame.analysisFailed = solved.analysisFailed
        frame.violated = solved.violated
        drag?.solvedPreview = frame
        pendingMove = nil
        moving?.wrappedValue = frame
        setNeedsDisplay()
    }

    @objc private func panCanvas(_ g: UIPanGestureRecognizer) {
        guard pointPadHost == nil, drag == nil, stroke?.type != .pencil else { g.setTranslation(.zero, in: self); return }
        cancel()
        let delta = g.translation(in: self)
        g.setTranslation(.zero, in: self)
        var m = d
        m.offset.width += delta.x; m.offset.height += delta.y
        model?.wrappedValue = m
    }
    @objc private func zoom(_ g: UIPinchGestureRecognizer) {
        guard pointPadHost == nil, drag == nil, stroke?.type != .pencil else { g.scale = 1; return }
        cancel()
        model?.wrappedValue.scale = min(100, max(0.01, d.scale * g.scale))
        g.scale = 1
    }
    @objc private func rotateCanvas(_ g: UIRotationGestureRecognizer) {
        defer { g.rotation = 0 }
        guard pointPadHost == nil, drag == nil, stroke == nil || stroke?.type != .pencil else { return }
        var m = d
        m.rotation += g.rotation
        model?.wrappedValue = m
    }

    private func selectSketch(screenPoint: CGPoint) {
        guard !d.paused else { return }
        let hit = pick(at:screenPoint)
        if hit == nil, let target = dimensionPick(at: screenPoint) {
            var m = d
            m.hint = "点按尺寸修改"
            model?.wrappedValue = m
            onDimensionTap?(target.0, target.1)
            return
        }
        var m = d
        if let hit {
            if !(sharedHitEnabled && SharedSelection.toggle(&m.picks,hit:hit) == true) {
                if let index = m.picks.firstIndex(of: hit) {
                    m.picks.remove(at: index)
                } else {
                    m.picks.append(hit)
                }
            }
        } else {
            m.picks.removeAll()
        }
        if m.picks.count == 1, let pick = m.picks.first, let slot = SlotGuide(m.profiles[pick.contour]) {
            m.hint = slot.curved ? "拖动圆心移动，拖中心弧中点调整半径，拖两端调整弧长" : "拖动中心移动，拖两端调整中心距，拖侧柄调整槽宽"
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, RectangleGuide(m.profiles[pick.contour]) != nil {
            m.hint = "拖动中心移动，拖动边或角调整长宽，拖动外侧手柄旋转"
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, m.profiles[pick.contour].polygonGuide != nil {
            m.hint = "拖动圆心移动，拖动辅助圆上的手柄调整直径，拖动外侧手柄旋转"
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, m.profiles[pick.contour].ellipse != nil {
            m.hint = "拖动轴端或旋转手柄，点按数值精确调整"
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, pick.kind == .edge,
           m.profiles.indices.contains(pick.contour) {
            let profile = m.profiles[pick.contour]
            if profile.chain.indices.contains(pick.index), profile.isSpline(pick.index) {
                m.hint = "已选样条 · 拖动橙色插值点调整曲线，或拖动曲线平移"
                model?.wrappedValue = m
                return
            }
        }
        m.hint = m.picks.isEmpty ? "" : "已选 \(m.picks.count) 项 · 拖动已选图元，点空白取消"
        model?.wrappedValue = m
    }

    private func lengthDimensionGeometry(_ profile: SketchProfile, edge: Int)
        -> (p0: CGPoint, p1: CGPoint, label: CGPoint, dx: CGFloat, dy: CGFloat)? {
        guard profile.isStraight(edge), profile.polygonGuide == nil else { return nil }
        let a = screen(profile.from(edge)), b = screen(profile.to(edge))
        let dx = b.x - a.x, dy = b.y - a.y
        let length = max(1, hypot(dx, dy))
        let normal = CGPoint(x: -dy / length, y: dx / length)
        let off = SketchStyle.Dimension.offset
        let p0 = CGPoint(x: a.x + normal.x * off, y: a.y + normal.y * off)
        let p1 = CGPoint(x: b.x + normal.x * off, y: b.y + normal.y * off)
        return (p0, p1, CGPoint(x: (p0.x + p1.x) / 2, y: (p0.y + p1.y) / 2), dx, dy)
    }

    private func radiusDimensionGeometry(_ profile: SketchProfile)
        -> (center: CGPoint, end: CGPoint, label: CGPoint, direction: CGPoint)? {
        guard profile.isCircle else { return nil }
        let center = screen(profile.start)
        let direction = CGPoint(x: 0.70710678, y: -0.70710678)
        let radius = CGFloat(profile.radius) * scale
        return (center,
                CGPoint(x: center.x + direction.x * radius, y: center.y + direction.y * radius),
                CGPoint(x: center.x + direction.x * radius * 0.55, y: center.y + direction.y * radius * 0.55),
                direction)
    }

    // Marks store view-space anchors and the exact painted view-space badge
    // rect, so hit-testing and drawing share one coordinate space.
    private struct Mark {
        let contour: Int
        let edge: Int
        let key: DimensionKey
        let anchor: CGPoint
        let frame: CGRect
    }
    private var marks: [Mark] = []
    private var labelDrag: (mark: Mark, down: CGPoint, center: CGPoint?)?

    func canShowPointCoordinates(for draft: Draft) -> Bool {
        !editing && !toolActive && toolInput == nil && primitive == nil &&
            !splineMode && !draft.paused && draft.showDimensions
    }

    private func mark(at point: CGPoint) -> Mark? {
        guard d.showDimensions, !d.paused else { return nil }
        let pointBadgesAllowed = canShowPointCoordinates(for: d)
        return marks.last {
            $0.frame.contains(point) && d.profiles.indices.contains($0.contour) &&
                ($0.key.coordinateTarget == nil || pointBadgesAllowed)
        }
    }

    private func dimensionPick(at point: CGPoint) -> (Int, Int)? {
        guard let hit = mark(at:point), hit.key.coordinateTarget == nil else { return nil }
        return (hit.contour,hit.edge)
    }

    private func moveMark(_ point:CGPoint, finish:Bool) {
        guard let drag = labelDrag, drag.mark.key.coordinateTarget == nil,
              gestureRevision == revision, d.showDimensions else { return }
        let delta = CGPoint(x:point.x-drag.down.x,y:point.y-drag.down.y)
        if drag.center == nil && hypot(delta.x,delta.y) < 5 {
            if finish { onDimensionTap?(drag.mark.contour,drag.mark.edge) }
            return
        }
        let center = CGPoint(x:drag.mark.frame.midX+delta.x,y:drag.mark.frame.midY+delta.y)
        labelDrag?.center = center
        if finish {
            var next = d
            let shift = CGPoint(x:center.x-drag.mark.anchor.x,y:center.y-drag.mark.anchor.y)
            next.labelOffsets[drag.mark.key] = d.labelVector(shift,canvas:bounds.size)
            model?.wrappedValue = next
        }
        setNeedsDisplay()
    }

    private func drawPointCoordinateBadges(_ draft: Draft, metrics: SketchStyle.Dimension.Metrics) {
        guard canShowPointCoordinates(for: draft), let target = draft.pointCoordinateTarget else { return }
        let xText = "X " + SketchPadModel.formatResult(target.point.u)
        let yText = "Y " + SketchPadModel.formatResult(target.point.v)
        let wx = metrics.width(xText, minimum: 64), wy = metrics.width(yText, minimum: 64)
        let h = metrics.height, spacing = SketchStyle.Dimension.spacing
        let anchor = viewPoint(screen(target.point), rotation: draft.rotation)
        let pairWidth = wx + spacing + wy
        func box(_ center: CGPoint, _ width: CGFloat) -> CGRect {
            CGRect(x:center.x - width/2, y:center.y - h/2, width:width, height:h)
        }
        func clearPair(_ a: CGRect, _ b: CGRect) -> Bool {
            guard !a.intersects(b.insetBy(dx:-4, dy:-4)),
                  !a.insetBy(dx:-10, dy:-10).contains(anchor),
                  !b.insetBy(dx:-10, dy:-10).contains(anchor) else { return false }
            return !marks.contains { $0.frame.intersects(a.insetBy(dx:-4, dy:-4)) ||
                                     $0.frame.intersects(b.insetBy(dx:-4, dy:-4)) }
        }
        var chosen: (CGRect, CGRect)?
        let verticalOffset = h/2 + 36
        outer: for direction: CGFloat in [1, -1] {
            for shift: CGFloat in [0, -pairWidth*0.45, pairWidth*0.45] {
                let left = anchor.x - pairWidth/2 + shift, top = anchor.y + direction*verticalOffset
                let a0 = box(CGPoint(x:left + wx/2, y:top), wx)
                let b0 = box(CGPoint(x:left + wx + spacing + wy/2, y:top), wy)
                let aCenter = SketchStyle.Dimension.clamp(CGPoint(x:a0.midX,y:a0.midY), extent:a0.size, canvas:bounds.size)
                let bCenter = SketchStyle.Dimension.clamp(CGPoint(x:b0.midX,y:b0.midY), extent:b0.size, canvas:bounds.size)
                let a = box(aCenter, wx), b = box(bCenter, wy)
                if clearPair(a, b) { chosen = (a, b); break outer }
            }
        }
        let baseY = anchor.y < bounds.height/2 ? anchor.y + verticalOffset + h : anchor.y - verticalOffset - h
        let fallbackX = SketchStyle.Dimension.clamp(anchor, extent:CGSize(width:max(wx,wy),height:h),
                                                  canvas:bounds.size).x
        let fallbackA = box(CGPoint(x:fallbackX - (spacing + wx)/2 + wx/2, y:baseY), wx)
        let fallbackB = box(CGPoint(x:fallbackX + (spacing + wy)/2, y:baseY + (h + spacing)), wy)
        let pair = chosen ?? (fallbackA, fallbackB)
        for (text, keyY, frame) in [(xText, false, pair.0), (yText, true, pair.1)] as [(String, Bool, CGRect)] {
            let painted = drawBadge(text, at:CGPoint(x:frame.midX, y:frame.midY),
                                    background:SketchStyle.Dimension.backdrop,
                                    foreground:SketchStyle.Dimension.color,
                                    fontSize:metrics.value, pad:SketchStyle.Dimension.padding,
                                    corner:SketchStyle.Dimension.cornerRadius, minimum:frame.size)
            marks.append(Mark(contour:target.contour, edge:-1,
                              key:DimensionKey.coordinate(target.contour, target.vertex, keyY),
                              anchor:anchor, frame:painted))
        }
    }

    private var owningViewController: UIViewController? {
        var responder = next
        while let current = responder {
            if let controller = current as? UIViewController { return controller }
            responder = current.next
        }
        return nil
    }

    private func pointPadFrame(for point: SketchUV) -> CGRect {
        let size = CGSize(width:max(0, bounds.width), height:max(0, bounds.height))
        let padSize = CGSize(width:SketchStyle.Pad.width, height:SketchStyle.Pad.height)
        let sideInset = min(64, max(0, (size.width - padSize.width)/2))
        let verticalInset = min(16, max(0, (size.height - padSize.height)/2))
        let insets = SketchLayoutInsets(top:verticalInset, left:sideInset,
                                        bottom:verticalInset, right:sideInset)
        let anchor = screenPointForVertex(point.point)
        let center = SketchFloatingLayout.padCenter(anchor:anchor, in:size, padSize:padSize,
            avoid:SketchFloatingLayout.defaultRailAvoid(in:size), insets:insets, gap:16)
        return CGRect(x:center.x - padSize.width/2, y:center.y - padSize.height/2,
                      width:padSize.width, height:padSize.height)
    }

    func validatePointCoordinatePad() {
        guard pointPadHost != nil else { return }
        guard let state = pointPadState, pointPadRevision == revision,
              canShowPointCoordinates(for: d), d.id == state.draftID, d.picks == state.picks,
              d.profiles.indices.contains(state.contour) else {
            dismissPointCoordinateEdit()
            return
        }
        let profile = d.profiles[state.contour]
        guard state.vertex >= 0, state.vertex < profile.vertexCount,
              profile.vertex(state.vertex) == state.point else {
            dismissPointCoordinateEdit()
            return
        }
        pointPadHost?.view.frame = pointPadFrame(for:state.point)
    }

    func beginPointCoordinateEdit(y: Bool) {
        guard let target = d.pointCoordinateTarget else { return }
        beginPointCoordinateEdit(contour:target.contour, vertex:target.vertex, y:y)
    }

    func beginPointCoordinateEdit(contour: Int, vertex: Int, y: Bool) {
        guard canShowPointCoordinates(for: d), bounds.width > 0, bounds.height > 0,
              d.profiles.indices.contains(contour) else { return }
        let profile = d.profiles[contour]
        guard vertex >= 0, vertex < profile.vertexCount else { return }
        let current = profile.vertex(vertex)
        let value = y ? current.v : current.u
        guard d.pointCoordinateCommand(contour:contour, vertex:vertex, y:y, value:value) != nil else { return }

        dismissPointCoordinateEdit()
        pointPadRevision = revision
        pointPadState = PointCoordinatePadState(draftID:d.id, contour:contour, vertex:vertex,
                                                y:y, point:current, picks:d.picks)
        pointPadInitialText = SketchPadModel.formatResult(value)
        let content = PointCoordinatePadContent(
            title:y ? "Y 坐标" : "X 坐标", initialText:pointPadInitialText,
            onSubmit:{ [weak self] text in self?.submitPointCoordinateEdit(text) ?? false },
            onCancel:{ [weak self] in self?.cancelPointCoordinateEdit() })
        let hosting = UIHostingController(rootView:content)
        hosting.view.frame = pointPadFrame(for:current)
        hosting.view.backgroundColor = SketchStyle.Surface.canvas
        hosting.view.isUserInteractionEnabled = true
        hosting.view.clipsToBounds = false
        if let owner = owningViewController {
            owner.addChild(hosting)
            addSubview(hosting.view)
            hosting.didMove(toParent:owner)
        } else {
            addSubview(hosting.view)
        }
        pointPadHost = hosting
        setNeedsDisplay()
    }

    @discardableResult
    func submitPointCoordinateEdit(_ text: String) -> Bool {
        guard let state = pointPadState else { return false }
        let clean = text.trimmingCharacters(in:.whitespacesAndNewlines)
            .replacingOccurrences(of:"−", with:"-")
        guard let value = Double(clean), value.isFinite, abs(value) <= 100000,
              let command = d.pointCoordinateCommand(contour:state.contour, vertex:state.vertex,
                                                     y:state.y, value:value) else { return false }
        dismissPointCoordinateEdit()
        onMove?(command)
        return true
    }

    func cancelPointCoordinateEdit() {
        dismissPointCoordinateEdit()
    }

    private func dismissPointCoordinateEdit() {
        pointPadState = nil
        guard let hosting = pointPadHost else { return }
        pointPadHost = nil
        if hosting.parent != nil {
            hosting.willMove(toParent:nil)
            hosting.view.removeFromSuperview()
            hosting.removeFromParent()
        } else {
            hosting.view.removeFromSuperview()
        }
        setNeedsDisplay()
    }

    @discardableResult
    func openPointCoordinateMark(at point: CGPoint) -> Bool {
        guard canShowPointCoordinates(for: d), let hit = mark(at:point),
              let target = hit.key.coordinateTarget else { return false }
        beginPointCoordinateEdit(contour:target.contour, vertex:target.vertex, y:target.y)
        return pointPadHost != nil
    }

    private func nearestVertex(to target: SketchUV, within limit: Double) -> CGPoint? {
        var best: CGPoint?
        var bestDistance = limit
        for profile in d.profiles {
            for index in 0..<profile.vertexCount {
                let vertex = profile.vertex(index)
                let distance = vertex.distance(to: target)
                if distance <= bestDistance {
                    bestDistance = distance
                    best = vertex.point
                }
            }
        }
        return best
    }

    private func pick(at point: CGPoint, vertices: Bool = true) -> SketchPick? {
        // Legacy pick() went through world(...,snap:false), which clears the
        // sticky snap label. Keep that side effect before taking the shared
        // early return so the next free stroke can re-enter H/V snapping.
        tip = ""
        if sharedHitEnabled,
           let result = SharedSelection.pick(d,pivot:pivot,scale:scale,viewPoint:point,vertices:vertices) {
            switch result {
            case .miss: return nil
            case .hit(let pick): return pick
            }
        }
        let q = world(point, snap: false)
        let tolerance = Double(14 / scale)
        var best: (SketchPick, Double)?
        func consider(_ pick: SketchPick, _ distance: Double) {
            guard distance <= tolerance else { return }
            if best == nil || distance < best!.1 { best = (pick, distance) }
        }
        let target = SketchUV(q)
        for (ci, p) in d.profiles.enumerated() where vertices {
            for vi in 0..<p.vertexCount {
                consider(SketchPick(kind:p.isCircle || p.ellipse != nil ? .circle : .vertex, contour:ci, index:vi), p.vertex(vi).distance(to:target))
            }
        }
        if let vertex = best, vertex.1 <= 7/scale { return vertex.0 }
        for (ci, p) in d.profiles.enumerated() {
            if let ellipse = p.ellipse {
                consider(SketchPick(kind:.circle,contour:ci,index:0),ellipse.distance(target,center:p.start))
                continue
            }
            if p.isCircle {
                let dist = abs(hypot(target.u - p.start.u, target.v - p.start.v) - p.radius)
                consider(SketchPick(kind: .circle, contour: ci, index: 0), dist)
                continue
            }
            for edge in p.chain.indices {
                let samples = p.isSpline(edge) ? displaySamples(p, edge) : p.arcSamples(edge: edge, steps: 32)
                for (a, b) in zip(samples, samples.dropFirst()) {
                    let dx = b.u - a.u, dy = b.v - a.v
                    let len2 = dx * dx + dy * dy
                    let t = len2 > 0 ? max(0, min(1, ((target.u - a.u) * dx + (target.v - a.v) * dy) / len2)) : 0
                    let near = SketchUV(u: a.u + dx * t, v: a.v + dy * t)
                    consider(SketchPick(kind: .edge, contour: ci, index: edge), near.distance(to: target))
                }
            }
        }
        return best?.0
    }

    private func anchor(_ p: CGPoint) -> CGPoint {
        guard d.snap, let vertex = nearestVertex(to:SketchUV(unsnappedWorld(p)),within:Double(10/scale)) else { return p }
        return screenPointForVertex(vertex)
    }

    private func screenPointForVertex(_ vertex: CGPoint) -> CGPoint {
        let v = screen(vertex)
        let x = v.x-pivot.x, y = v.y-pivot.y
        return CGPoint(x:pivot.x+x*cos(d.rotation)-y*sin(d.rotation),
                       y:pivot.y+x*sin(d.rotation)+y*cos(d.rotation))
    }

    private func collect(_ pen: UITouch, _ event: UIEvent?) {
        for touch in event?.coalescedTouches(for: pen) ?? [pen] {
            let p = touch.preciseLocation(in: self)
            // Keep ink in view coordinates; world(_:) inverts the canvas
            // rotation, while draw() maps it into the rotated sketch context.
            if let last = ink.last, hypot(last.x - p.x, last.y - p.y) < 0.5 { continue }
            ink.append(p)
        }
        if let first = ink.first, let last = ink.last {
            if arcStart == nil { arcStart = anchor(first) }
            let start = arcStart ?? first
            var end = anchor(last)
            if end == start { end = last }
            tracker.update(ink,start:start,tip:end)
        }
        setNeedsDisplay()
    }

    // Selected splines expose editable structure: fit knots with in/out
    // handles, control-polygon vertices for Bezier control splines, or legacy
    // interpolation knots for old documents. Hit testing is proximity in screen
    // space after the canvas rotation.
    private func splineEditTarget(at point: CGPoint, allowEndpoints: Bool = true, includeHidden: Bool = false) -> SplineDrag? {
        guard !toolActive, !editing, !d.paused else { return nil }
        var best: SplineDrag?
        func consider(_ target: SplineEditTarget, _ uv: SketchUV, radius: CGFloat = 17) {
            let p = screenPointForVertex(uv.point)
            let distance = hypot(p.x - point.x, p.y - point.y)
            if distance <= radius, best == nil || distance < best!.distance {
                best = SplineDrag(source: d, target: target, distance: distance, location: uv)
            }
        }
        let edges = includeHidden ? splineCandidates() : d.selectedSplineEdges
        for (contour, edge) in edges {
            let profile = d.profiles[contour]
            guard profile.chain.indices.contains(edge), profile.isSpline(edge) else { continue }
            let full = profile.splineFullPoints(edge)
            if profile.usesSplineHandles(edge), let handles = profile.chain[edge].splineHandles,
               handles.count == full.count * 2 {
                for i in full.indices {
                    if (includeHidden || d.splinePoint == nil || d.splinePoint == i), i > 0 {
                        consider(.handle(contour: contour, edge: edge, index: i, isOut: false), handles[2 * i])
                    }
                    if (includeHidden || d.splinePoint == nil || d.splinePoint == i), i < full.count - 1 {
                        consider(.handle(contour: contour, edge: edge, index: i, isOut: true), handles[2 * i + 1])
                    }
                    if allowEndpoints || (i > 0 && i < full.count - 1) {
                        consider(.knot(contour: contour, edge: edge, index: i), full[i],
                                 radius: i == 0 || i == full.count - 1 ? 18 : 17)
                    }
                }
            } else if profile.splineMode(edge: edge) == .control {
                for i in full.indices {
                    if allowEndpoints || (i > 0 && i < full.count - 1) {
                        consider(.control(contour: contour, edge: edge, index: i), full[i],
                                 radius: i == 0 || i == full.count - 1 ? 18 : 17)
                    }
                }
            } else if full.count > 2 {
                // Legacy interpolating spline: interior knots are editable.
                for i in 1..<(full.count - 1) {
                    consider(.knot(contour: contour, edge: edge, index: i), full[i])
                }
            }
        }
        return best
    }

    private func contourOf(_ target: SplineEditTarget) -> Int {
        switch target {
        case let .knot(c, _, _), let .handle(c, _, _, _), let .control(c, _, _): return c
        }
    }
    private func edgeOf(_ target: SplineEditTarget) -> Int {
        switch target {
        case let .knot(_, e, _), let .handle(_, e, _, _), let .control(_, e, _): return e
        }
    }

    private func updateSplineDrag(to point: CGPoint, finish: Bool) {
        guard let drag = splineDrag, let down = ink.first else { return }
        guard hypot(point.x - down.x, point.y - down.y) > 4 else {
            if finish {
                var selected = drag.source
                switch drag.target {
                case let .knot(ci, edge, index), let .control(ci, edge, index):
                    let profile = selected.profiles[ci]
                    if profile.splineMode(edge: edge) != nil {
                        selected.picks = [SketchPick(kind: .edge, contour: ci, index: edge)]
                        if index > 0 && index < profile.splineFullPoints(edge).count - 1 {
                            selected.splinePoint = index
                        }
                        model?.wrappedValue = selected
                    }
                case .handle: break
                }
            }
            moving?.wrappedValue = nil
            return
        }
        let ci = contourOf(drag.target)
        let edge = edgeOf(drag.target)
        var next = drag.source
        guard next.profiles.indices.contains(ci) else { return }
        var profile = next.profiles[ci]
        guard profile.chain.indices.contains(edge), profile.isSpline(edge) else { return }
        var segment = profile.chain[edge]
        // Keep the original pencil-to-handle offset. A free tangent must
        // never jump to the grid, a vertex, or the opposite control arm.
        let origin = unsnappedWorld(down), cursor = unsnappedWorld(point)
        let tip = SketchUV(u: drag.location.u + Double(cursor.x-origin.x),
                           v: drag.location.v + Double(cursor.y-origin.y))
        let oldFull = profile.splineFullPoints(edge)
        switch drag.target {
        case let .handle(_, _, index, isOut):
            guard var handles = segment.splineHandles, index >= 0, index < oldFull.count,
                  handles.count == oldFull.count * 2 else { return }
            let slot = 2 * index + (isOut ? 1 : 0)
            guard handles[slot] != tip else {
                if finish { moving?.wrappedValue = nil; splineDrag = nil }
                return
            }
            if profile.splineMode(edge: edge) == .fit {
                guard moveFitArm(&handles, slot: slot, knot: oldFull[index], to: tip) else {
                    moving?.wrappedValue = nil
                    return
                }
            } else {
                handles[slot] = tip
            }
            if profile.splineMode(edge: edge) == .fit, oldFull.count > 2 {
                guard var solution = FitSolution(oldFull, segment.splineHandles ?? []) else { return }
                solution.pins[index] = 1
                solution.arms = handles
                guard solution.run(oldFull) else { return }
                handles = solution.arms
            }
            segment.splineHandles = handles
        case let .control(_, _, index):
            guard oldFull.indices.contains(index), oldFull[index] != tip else { return }
            if index == 0 {
                profile.start = tip
            } else if index == oldFull.count - 1 {
                segment.end = tip
            } else {
                guard var interior = segment.spline, index - 1 < interior.count else { return }
                interior[index - 1] = tip
                segment.spline = interior
            }
        case let .knot(_, _, index):
            guard index >= 0, index < oldFull.count else { return }
            let old = oldFull[index]
            guard old != tip else {
                if finish { moving?.wrappedValue = nil; splineDrag = nil }
                return
            }
            var handles = segment.splineHandles ?? []
            if profile.usesSplineHandles(edge), handles.count == oldFull.count * 2 {
                let delta = SketchUV(u: tip.u - old.u, v: tip.v - old.v)
                // Moving an on-curve knot carries that knot's own handles.
                for slot in [2 * index, 2 * index + 1] {
                    handles[slot] = SketchUV(u: handles[slot].u + delta.u, v: handles[slot].v + delta.v)
                }
                if profile.splineMode(edge: edge) == .fit, oldFull.count > 2 {
                    guard var solution = FitSolution(oldFull, segment.splineHandles ?? []) else { return }
                    var points = oldFull
                    points[index] = tip
                    solution.arms = handles
                    guard solution.run(points) else { return }
                    handles = solution.arms
                }
                segment.splineHandles = handles
            }
            if index == 0 {
                profile.start = tip
            } else if index == oldFull.count - 1 {
                segment.end = tip
            } else {
                guard var interior = segment.spline, index - 1 < interior.count else { return }
                interior[index - 1] = tip
                segment.spline = interior
            }
        }
        // Reject folded knots/control points before showing or committing a preview.
        let updated = [profile.start] + (segment.spline ?? []) + [segment.end]
        for i in 1..<updated.count where updated[i].distance(to: updated[i - 1]) <= 1e-4 {
            return
        }
        profile.chain[edge] = segment
        next.profiles[ci] = profile
        if finish {
            var command = SketchCommand.put(next)
            command.action = "reshape"
            onMove?(command)
            moving?.wrappedValue = nil
            splineDrag = nil
        } else {
            moving?.wrappedValue = next
            setNeedsDisplay()
        }
    }

    private func regionIndex(at p: SketchUV) -> Int? {
        regionContaining(p,profiles:d.profiles,parents:d.parents)
    }

    private func clearAtBlank(_ point: CGPoint) {
        guard pick(at:point) == nil, mark(at:point) == nil else { return }
        if d.paused && regionIndex(at:SketchUV(unsnappedWorld(point))) != nil { return }
        if !d.picks.isEmpty || !d.hint.isEmpty {
            var next = d
            next.picks.removeAll()
            next.hint = ""
            model?.wrappedValue = next
        }
        selectedRegion = nil
        onRegionTap?(nil)
    }

    private func handleFingerBlankTap(at point: CGPoint) {
        clearAtBlank(point)
        setNeedsDisplay()
    }

    @objc private func tapBlank(_ gesture: UITapGestureRecognizer) {
        guard gesture.state == .ended, moving?.wrappedValue == nil, stroke == nil else { return }
        handleFingerBlankTap(at: gesture.location(in:self))
    }

    @objc private func tapRegion(_ gesture: UITapGestureRecognizer) {
        guard d.paused, gesture.state == .ended else { return }
        let point = gesture.location(in:self)
        guard let index = regionIndex(at:SketchUV(unsnappedWorld(point))) else {
            clearAtBlank(point)
            return
        }
        selectedRegion = index
        onRegionTap?(index)
        setNeedsDisplay()
    }

    private func clearsSelection(at point: CGPoint) -> Bool {
        !d.picks.isEmpty && pick(at: point) == nil && mark(at: point) == nil
    }

    private func startHandle(_ point:CGPoint) {
        guard let input = toolInput, var layout = input.handles(d,scale:scale,project:screen) else { return }
        let local = localPoint(point)
        var part = layout.hit(local)
        if part == nil, input.tool == .offset, let edge = pick(at:point,vertices:false),
           d.picks.contains(where: { $0.contour == edge.contour }),
           !input.singleEdge || ProfileEdit.singleTarget(d) == edge,
           let frame = ProfileEdit.frame(d,edge,single:input.singleEdge) {
            var normal = CGPoint(x:frame.normal.u,y:-frame.normal.v)
            let p = d.profiles[edge.contour]
            // Starting on the source edge measures from zero. A knob drag
            // instead continues from the last numeric or preview distance.
            let circleCenter = p.isCircle ? p.start : p.arcGeometry(edge:edge.index)?.center
            if let center = circleCenter {
                let c = screen(center)
                let len = hypot(local.x-c.x,local.y-c.y)
                guard len > 0 else { return }
                let outward = (frame.anchor.u-center.u)*frame.normal.u + (frame.anchor.v-center.v)*frame.normal.v
                let sign:CGFloat = outward < 0 ? -1 : 1
                normal = CGPoint(x:sign*(local.x-c.x)/len,y:sign*(local.y-c.y)/len)
            }
            var zero = input
            zero.value = "0"
            layout = SketchHandles(input:zero,center:local,scale:scale,normal:normal)
            part = .offset
        }
        guard let part else { return }
        handleDrag = (layout,part,local,input)
        setNeedsDisplay()
    }

    private func moveHandle(_ point:CGPoint) {
        guard let drag = handleDrag, toolInput?.tool == drag.layout.input.tool else { return }
        let tip = localPoint(point)
        guard handleMoved || hypot(tip.x-drag.start.x,tip.y-drag.start.y) >= 3 else { return }
        handleMoved = true
        var next = drag.layout.update(drag.part,from:drag.start,to:tip)
        if drag.part == .angle {
            guard hypot(tip.x-drag.layout.center.x,tip.y-drag.layout.center.y)>8 else { return }
            if let last = Double(handleValue?.value ?? ""), let angle = Double(next.value) {
                // Unwrap successive frames when crossing the ±180° seam.
                next.value = String(((angle + 360*((last-angle)/360).rounded())*1000).rounded()/1000)
            }
        }
        guard handleValue != next else { return }
        handleValue = next
        onHandle?(next)
        setNeedsDisplay()
    }

    private func traceTrim(_ pen:UITouch, event:UIEvent?, finish:Bool) -> Bool {
        guard var input = trimStart, let first = ink.first else { return false }
        for sample in event?.coalescedTouches(for:pen) ?? [pen] {
            let p = sample.preciseLocation(in:self)
            let last = ink.last ?? first
            if hypot(p.x-last.x,p.y-last.y) >= (ink.count==1 ? 5 : 2) { ink.append(p) }
        }
        guard ink.count > 1 else { return false }
        setNeedsDisplay()
        if finish {
            input.trimPath = ink.map { SketchUV(unsnappedWorld($0)) }
            input.hit = nil
            input.trimPick = nil
            _ = applyTrim(input)
        } else if pen.timestamp-trimLastUpdate >= 0.07, d.trimLimitation(edit:input) == nil {
            trimLastUpdate = pen.timestamp
            input.trimPath = ink.map { SketchUV(unsnappedWorld($0)) }
            input.hit = nil
            input.trimPick = nil
            onHandle?(input)
        }
        return true
    }

    /// Single entry for trim tool input. Unsupported ellipse/spline targets are
    /// rejected with a canvas hint before any tool callback or document command.
    @discardableResult
    func applyTrim(_ input: ProfileEdit, at point: CGPoint? = nil) -> Bool {
        guard input.tool == .trim else { return false }
        var resolved = input
        if let point {
            resolved.trimPick = pick(at:point, vertices:false)
            resolved.hit = resolved.trimPick == nil ? nil : SketchUV(unsnappedWorld(point))
            resolved.trimPath = []
        }
        let hasTarget = resolved.trimPath.count >= 2 || resolved.trimPick != nil
        if hasTarget, let limitation = d.trimLimitation(edit:resolved) {
            var next = d
            next.hint = limitation
            model?.wrappedValue = next
            return false
        }
        guard resolved.command(d) != nil else {
            var next = d
            next.hint = "请点选可修剪的区间，或横跨有交点的直线段"
            model?.wrappedValue = next
            return false
        }
        if resolved.trimPath.count >= 2 {
            onHandle?(resolved)
        } else if let target = resolved.trimPick, let hit = resolved.hit {
            onToolTap?(target, hit)
        }
        return true
    }

    // Selected splines win ties when endpoints coincide.
    private func splineCandidates() -> [(contour: Int, edge: Int)] {
        var candidates = d.selectedSplineEdges
        let selected = candidates.count
        for (ci, profile) in d.profiles.enumerated() {
            for ei in profile.chain.indices where profile.splineMode(edge: ei) != nil {
                if !candidates.prefix(selected).contains(where: { $0.contour == ci && $0.edge == ei }) {
                    candidates.append((ci, ei))
                }
            }
        }
        return candidates
    }

    private func splineEndpointTarget(at point: CGPoint) -> (pick: SketchPick, atEnd: Bool, distance: CGFloat)? {
        let candidates = splineCandidates()
        var best: (CGFloat, SketchPick, Bool)?
        for (ci, ei) in candidates {
            guard d.profiles.indices.contains(ci) else { continue }
            let profile = d.profiles[ci]
            guard profile.chain.indices.contains(ei), profile.splineMode(edge: ei) != nil else { continue }
            for (uv, atEnd) in [(profile.from(ei), false), (profile.to(ei), true)] {
                let target = screenPointForVertex(uv.point)
                let distance = hypot(target.x - point.x, target.y - point.y)
                if distance <= 18, best == nil || distance < best!.0 {
                    best = (distance, SketchPick(kind: .edge, contour: ci, index: ei), atEnd)
                }
            }
        }
        guard let best else { return nil }
        return (best.1, best.2, best.0)
    }

    @objc private func hoverSpline(_ gesture: UIHoverGestureRecognizer) {
        let active = gesture.state == .began || gesture.state == .changed
        guard splineMode || splineHover != nil else { return }
        splineHover = active && stroke == nil && splineMode ? gesture.location(in: self) : nil
        setNeedsDisplay()
    }

    private func splineLabel(_ hit: SplineDrag) -> String {
        switch hit.target {
        case .handle: return "切线手柄"
        case let .knot(ci, edge, i), let .control(ci, edge, i):
            let profile = hit.source.profiles[ci]
            if i == 0 || i == profile.splineFullPoints(edge).count - 1 { return "端点" }
            return profile.splineMode(edge: edge) == .control ? "控制点" : "拟合点"
        }
    }

    private func alignedFit(_ hit: SplineDrag) -> Draft? {
        let index: Int
        switch hit.target {
        case let .knot(_, _, i), let .handle(_, _, i, _): index = i
        case .control: return nil
        }
        let ci = contourOf(hit.target), edge = edgeOf(hit.target)
        var next = hit.source
        let profile = next.profiles[ci]
        let points = profile.splineFullPoints(edge)
        guard profile.splineMode(edge: edge) == .fit,
              let handles = profile.chain[edge].splineHandles,
              var solution = FitSolution(points, handles) else { return nil }
        if points.count == 2 { solution.pins[1-index] = 1 }
        solution.pins[index] = 0
        guard solution.run(points), zip(solution.arms, handles).contains(where: { $0.distance(to: $1) > 1e-7 }) else { return nil }
        next.profiles[ci].chain[edge].splineHandles = solution.arms
        next.picks = [SketchPick(kind: .edge, contour: ci, index: edge)]
        return next
    }

    // Project a hold onto the rendered span. Keep insertion separate from
    // point/handle hits and only propose changes to the selected curve.
    private func insertingPoint(at cursor: CGPoint) -> Draft? {
        guard d.picks.count == 1, let hit = d.selectedSplineEdges.first else { return nil }
        let ci = hit.contour, edge = hit.edge
        let profile = d.profiles[ci]
        guard let mode = profile.splineMode(edge: edge) else { return nil }
        var points = profile.splineFullPoints(edge)
        var segment = profile.chain[edge]
        let limit = mode == .control && segment.splineKind != "control4" ? 25 : 65
        guard points.count < limit else { return nil }
        let path = displaySamples(profile, edge)
        let q = SketchUV(unsnappedWorld(cursor))
        var best = 10 / Double(scale), parameter = 0.0
        var projected: SketchUV?
        for i in 1..<path.count {
            let a = path[i-1], b = path[i]
            let v = b.simd - a.simd
            let t = min(1, max(0, simd_dot(q.simd - a.simd, v) / max(1e-18, simd_length_squared(v))))
            let p = SketchUV(u: a.u + t*v.x, v: a.v + t*v.y)
            let distance = p.distance(to: q)
            if distance < best {
                best = distance
                projected = p
                parameter = (Double(i-1)+t)/Double(path.count-1)
            }
        }
        guard let point = projected, parameter > 0, parameter < 1,
              points.allSatisfy({ $0.distance(to: point) > 1e-5 }) else { return nil }
        let index = min(points.count-1, 1 + Int(parameter * Double(points.count-1)))
        if mode == .fit {
            guard var solution = FitSolution(points, segment.splineHandles ?? []) else { return nil }
            solution.insert(point, at: index)
            points.insert(point, at: index)
            guard solution.run(points) else { return nil }
            segment.splineHandles = solution.arms
        } else {
            points.insert(point, at: index)
            segment.splineHandles = []
        }
        segment.spline = Array(points.dropFirst().dropLast())
        var next = d
        next.profiles[ci].chain[edge] = segment
        next.splinePoint = index
        return next
    }


    private func scheduleHold(_ next: Draft?, label: String) {
        guard let next else { return }
        let source = d
        let startRevision = revision, startMode = splineKind
        splineHold = Task { @MainActor [weak self] in
            do { try await Task.sleep(nanoseconds: 500_000_000) } catch { return }
            guard let self, self.stroke != nil, self.splineMode, self.revision == startRevision,
                  self.splineKind == startMode, self.d == source, !self.toolActive, !self.editing else { return }
            self.holdPreview = (next, startRevision, startMode, label)
            self.moving?.wrappedValue = next
            self.setNeedsDisplay()
        }
    }

    // Use the same snapped endpoints for preview and commit. Distribute
    // their offsets along the stroke instead of introducing two sharp kinks.
    private func splineStrokePoints() -> [SketchUV] {
        var points = ink.map { SketchUV(unsnappedWorld($0)) }
        guard points.count > 1 else { return points }
        let start: SketchUV
        if let target = splineExtension {
            let profile = d.profiles[target.pick.contour]
            start = target.atEnd ? profile.to(target.pick.index) : profile.from(target.pick.index)
        } else {
            start = d.snap ? SketchUV(world(ink.first!)) : points[0]
        }
        let end = d.snap ? SketchUV(world(ink.last!)) : points.last!
        if splineExtension == nil && splineKind == .fit {
            let a = points.first!, b = points.last!
            let samples = resampleSplineStroke(points, spans: 24)
            points = samples.enumerated().map { i, p in
                let t = Double(i) / 24
                return SketchUV(u: p.u + (1-t)*(start.u-a.u) + t*(end.u-b.u),
                                v: p.v + (1-t)*(start.v-a.v) + t*(end.v-b.v))
            }
        }
        points[0] = start
        points[points.count-1] = end
        return points
    }

    private func beginSpline(at point: CGPoint) {
        ink = [point]
        let endpoint = splineEndpointTarget(at: point)
        // Selected endpoints move. Only an unselected endpoint starts a new span.
        if let edit = splineEditTarget(at: point),
           edit.distance <= (endpoint?.distance ?? .infinity) {
            splineDrag = edit
            scheduleHold(alignedFit(edit), label: "已恢复自动切线")
            return
        }
        // Hidden geometry can be held, but never captures a freehand stroke.
        if endpoint == nil, d.picks.isEmpty, let hidden = splineEditTarget(at: point, allowEndpoints: false, includeHidden: true),
           hidden.distance <= 10 {
            scheduleHold(alignedFit(hidden), label: "已恢复自动切线")
        } else if endpoint == nil {
            scheduleHold(insertingPoint(at: point), label: "抬笔插入点")
        }
        splineDownPoint = point
        splineMoved = false
        splineExtension = endpoint.map { ($0.pick, $0.atEnd) }
        setNeedsDisplay()
    }

    private var movingPoint: Int?
    private var primitiveBadge: (String,CGPoint)?
    private var primitivePreview: Draft?
    private var constructionBase: (SketchUV, SketchUV)?
    private var firstTap: SketchUV?
    private var arcPoint: SketchUV?
    private var constructionPreview: SketchProfile?
    private var ellipseAxis: Int?
    private var rectangleHandle: RectangleGuide.Handle?
    private var slotHandle: SlotGuide.Handle?
    private var polygonHandle: PolygonGuide.Handle?

    private func resetConstruction() {
        constructionBase = nil
        firstTap = nil
        arcPoint = nil
        constructionPreview = nil
    }
    private var primitiveHit: SketchPick?
    private var primitiveAnchor: SketchUV?
    private var gestureRevision: UInt64 = 0
    var projectionEdges = [SketchProfile]()
    var primitive: SketchPrimitive? {
        didSet {
            if primitive != oldValue {
                resetConstruction()
                cancel()
            }
        }
    }

    func resetConstructionIfNeeded(_ current: UInt64) {
        if gestureRevision != current { resetConstruction() }
    }

    private func beginPrimitive(_ tool: SketchPrimitive, at point: CGPoint) {
        ink = [point]
        gestureRevision = revision
        primitiveAnchor = SketchUV(world(point))
        if tool == .extend || tool == .fillet { primitiveHit = pick(at:point) }
        updatePrimitive(tool, at:point, finish:false)
    }

    private func updatePrimitive(_ tool: SketchPrimitive, at point: CGPoint, finish: Bool) {
        defer { setNeedsDisplay() }
        primitivePreview = nil
        constructionPreview = nil
        primitiveBadge = nil
        guard let start = primitiveAnchor, let down = ink.first, revision == gestureRevision else { return }
        var next = d
        let raw = SketchUV(unsnappedWorld(point))
        let end = SketchUV(world(point))
        let travel = hypot(point.x-down.x,point.y-down.y)
        var issue = tool.hint
        var valid = false
        switch tool {
        case .project:
            if let profile = d.nearestProjection(projectionEdges, at:raw, tolerance:Double(14/scale)),
               !d.profiles.contains(profile) {
                next.profiles.append(profile)
                valid = true
            } else { issue = "请选择尚未投影的紫色边" }
        case .extend:
            if let hit = primitiveHit, let command = d.extendCommand(at: hit) {
                if finish {
                    primitiveHit = nil
                    primitiveBadge = nil
                    primitivePreview = nil
                    onMove?(command)
                } else {
                    primitiveBadge = ("延伸至前方直线", point)
                    model?.wrappedValue.hint = "点按开放直线的端点，抬笔延伸至前方最近直线"
                }
            } else {
                issue = "请点按开放直线的端点，前方需有可相交的直线边界"
                if finish { model?.wrappedValue.hint = issue }
            }
            return
        case .fillet:
            if let hit = primitiveHit, travel >= 4, let r = next.roundCorner(at:hit, drag:raw) {
                next.hint = "圆角 R " + SketchStyle.length(r)
                primitiveBadge = (next.hint, point)
                valid = true
            } else { issue = "请从相邻直线的公共顶点拖动，检查尺寸约束和阵列" }
        case .threeRectangle, .threeCircle, .threeEllipse, .arcSlot:
            if let (a,b) = constructionBase {
                let third = arcPoint ?? end
                let width = arcPoint == nil ? nil : end
                if let profile = tool.through(a,b,third,widthPoint:width) {
                    if tool == .arcSlot && arcPoint == nil {
                        if finish {
                            arcPoint = third
                            model?.wrappedValue.hint = "点按或拖动确定圆弧槽宽"
                        } else { constructionPreview = profile }
                        return
                    }
                    if let oval = profile.ellipse {
                        primitiveBadge = ("短轴 " + SketchStyle.length(oval.value(.minor)),point)
                    } else if tool == .threeCircle {
                        primitiveBadge = ("R " + SketchStyle.length(profile.radius),point)
                    } else if tool == .threeRectangle {
                        primitiveBadge = ("高度 " + SketchStyle.length(profile.to(0).distance(to:profile.to(1))),point)
                    } else {
                        primitiveBadge = ("槽宽 " + SketchStyle.length(profile.to(0).distance(to:profile.to(1))),point)
                    }
                    next.profiles.append(profile)
                    valid = true
                    if finish { resetConstruction() }
                } else {
                    if tool == .threeEllipse { issue = "短轴须大于零，且不能超过长轴" }
                    else { issue = arcPoint == nil ? "第三点不能与前两点共线" : "请调整槽宽，避免内弧消失或两端重叠" }
                }
            } else {
                let first = firstTap ?? start
                if firstTap == nil && travel < 4 {
                    if finish {
                        firstTap = first
                        model?.wrappedValue.hint = tool == .threeEllipse ? "指定长轴端点" : "指定第二点"
                    }
                    return
                }
                guard first.distance(to:end) > 1e-5 else { return }
                if finish {
                    constructionBase = (first,end)
                    firstTap = nil
                    model?.wrappedValue.hint = tool == .threeEllipse ? "沿垂直方向指定短轴长度" : tool == .threeRectangle ? "向底边任一侧拖动确定高度" :
                        tool == .threeCircle ? "指定圆上的第三点" : "指定中心弧经过的点"
                } else {
                    constructionPreview = SketchProfile(start:first,chain:[SketchSegment(end:end)])
                    if tool == .threeEllipse { primitiveBadge = ("长轴 " + SketchStyle.length(2*first.distance(to:end)),point) }
                }
                return
            }
        case .slot:
            if let (a,b) = constructionBase {
                let width = 2 * abs((end.u-a.u)*(b.v-a.v)-(end.v-a.v)*(b.u-a.u))/a.distance(to:b)
                if let profile = tool.profile(from:a,to:b,width:width), width > 1e-5 {
                    next.profiles.append(profile)
                    valid = true
                    primitiveBadge = ("槽宽 " + SketchStyle.length(width), point)
                    if finish { constructionBase = nil }
                } else { issue = "请在中心线外点按以确定槽宽" }
            } else if travel >= 4, let profile = tool.profile(from:start,to:end) {
                if finish {
                    constructionBase = (start,end)
                    model?.wrappedValue.hint = "点按或拖动确定槽宽"
                    return
                }
                next.profiles.append(profile)
                valid = true
            }
        default:
            if (travel >= 4 || tool == .point), let profile = tool.profile(from:start,to:end),
               !d.profiles.contains(profile) {
                if let guide = profile.polygonGuide {
                    primitiveBadge = (guide.diameterTitle+" "+SketchStyle.length(2*guide.radius),point)
                }
                next.profiles.append(profile)
                valid = true
            }
        }
        guard valid else {
            if finish { model?.wrappedValue.hint = issue }
            return
        }
        next.picks = []
        next.activeContour = nil
        if tool != .fillet { next.hint = tool.hint }
        if finish {
            if tool == .extend || tool == .fillet {
                var command = SketchCommand.put(next)
                command.action = "reshape"
                onMove?(command)
            } else { onStroke?(next) }
        } else { primitivePreview = next }
    }

    private func moveSketchPoint(_ index: Int, to point: CGPoint, finish: Bool) {
        guard gestureRevision == revision, let down = ink.first, d.profiles.indices.contains(index) else { return }
        if hypot(point.x-down.x,point.y-down.y) < 4 {
            primitivePreview = nil
            if rectangleHandle != nil || slotHandle != nil { moving?.wrappedValue = nil; primitiveBadge = nil }
            if let slotHandle {
                if finish && slotHandle == .center && pick(at:down) != nil { selectSketch(screenPoint:down) }
                setNeedsDisplay()
                return
            }
            if finish && polygonHandle == nil && rectangleHandle != .rotation && rectangleHandle != .center {
                selectSketch(screenPoint:down)
            }
        } else {
            var next = d
            let raw = slotHandle != nil || polygonHandle == .rotation || polygonHandle == .diameter ||
                (rectangleHandle != nil && rectangleHandle != .center)
            let target = SketchUV(raw ? unsnappedWorld(point) : world(point))
            if let handle = slotHandle {
                let profile = d.profiles[index]
                guard let slot = SlotGuide(profile) else { return }
                let k = Double(scale)
                let origin = slot.point(handle,scale:k)
                let start = SketchUV(unsnappedWorld(down))
                // Preserve the Pencil offset for edge translations and small handles.
                var q = SketchUV(u:origin.u+(target.u-start.u),v:origin.v+(target.v-start.v))
                if handle == .center && d.snap {
                    q = SketchUV(world(screenPointForVertex(q.point)))
                }
                guard let result = slot.dragging(handle,to:q,profile:profile,scale:k),
                      let updated = SlotGuide(result) else {
                    primitivePreview = nil
                    moving?.wrappedValue = nil
                    primitiveBadge = (slot.curved ? "请保留内弧并避免两端重叠" : "槽宽和中心距须大于零",point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
                switch handle {
                case .center: primitiveBadge = nil
                case .width: primitiveBadge = ("槽宽 "+SketchStyle.length(updated.width),point)
                case .rotation: primitiveBadge = (String(format:"旋转 %.3f°",updated.degrees),point)
                case .start,.end: primitiveBadge = ((updated.curved ? "中心弧长 " : "中心距 ")+SketchStyle.length(updated.length),point)
                case .radius: primitiveBadge = ("R "+SketchStyle.length(updated.radius),point)
                case .sweep: primitiveBadge = (String(format:"圆心角 %.3f°",updated.sweepDegrees),point)
                }
                if !finish { moving?.wrappedValue = next }
            } else if let handle = rectangleHandle {
                let profile = d.profiles[index]
                guard let rect = RectangleGuide(profile),
                      let result = rect.dragging(handle,to:target,profile:profile),
                      let adjusted = RectangleGuide(result) else {
                    primitivePreview = nil
                    moving?.wrappedValue = nil
                    primitiveBadge = ("请保持长宽大于零",point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
                switch handle {
                case .center: primitiveBadge = nil
                case .rotation: primitiveBadge = (String(format:"旋转 %.3f°",adjusted.degrees),point)
                case .corner, .side:
                    primitiveBadge = (SketchStyle.length(adjusted.length)+" × "+SketchStyle.length(adjusted.width),point)
                }
                if !finish { moving?.wrappedValue = next }
            } else if let handle = polygonHandle {
                let profile = d.profiles[index]
                guard let g = profile.polygonGuide else { return }
                let result: SketchProfile?
                switch handle {
                case .center:
                    result = g.adjusting(profile,center:target)
                case .diameter:
                    let diameter = 2*g.center.distance(to:target)
                    result = g.adjusting(profile,diameter:diameter)
                    primitiveBadge = (g.diameterTitle+" "+SketchStyle.length(diameter),point)
                case .rotation:
                    let angle = atan2(target.v-g.center.v,target.u-g.center.u)*180 / .pi
                    result = target.distance(to:g.center) > 1e-5 ? g.adjusting(profile,degrees:angle) : nil
                    primitiveBadge = (String(format:"旋转 %.3f°",angle),point)
                }
                guard let result else {
                    primitivePreview = nil
                    primitiveBadge = ("请将手柄移离圆心",point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
            } else if let axis = ellipseAxis, let oval = d.profiles[index].ellipse {
                let center = d.profiles[index].start
                let field: EllipseField
                let number: Double
                if axis == 2 {
                    let q = SketchUV(unsnappedWorld(point))
                    guard q.distance(to:center) > 1e-5 else { return }
                    field = .rotation
                    number = atan2(q.v-center.v,q.u-center.u)*180 / .pi
                } else {
                    let local = oval.local(target,center:center)
                    field = (axis == 0) == (oval.x >= oval.y) ? .major : .minor
                    number = 2*abs(axis == 0 ? local.u : local.v)
                }
                guard let adjusted = oval.setting(field,to:number) else {
                    primitivePreview = nil
                    primitiveBadge = ("请保持长轴 ≥ 短轴 > 0",point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index].ellipse = adjusted
                primitiveBadge = (field.rawValue + String(format:" %.3f",number) + SketchStyle.canvasSuffix(field.unit),point)
            } else { next.profiles[index].start = target }
            if finish {
                guard next.profiles != d.profiles else { return }
                var command = SketchCommand.put(next)
                command.action = "reshape"
                onMove?(command)
            } else { primitivePreview = next }
        }
        setNeedsDisplay()
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !d.paused, let pen = touches.first(where: { $0.type == .pencil }), stroke == nil else { return }
        if pointPadHost != nil {
            cancel()
            return
        }
        cancel()
        stroke = pen
        let point = pen.preciseLocation(in:self)
        if !toolActive, !splineMode, primitive == nil || primitive?.isSlot == true,
           constructionBase == nil, firstTap == nil, d.picks.count == 1, let choice = d.picks.first,
           d.profiles.indices.contains(choice.contour), let slot = SlotGuide(d.profiles[choice.contour]) {
            var handle = slot.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale))
            if handle == nil, pick(at:point)?.contour == choice.contour { handle = .center }
            if let handle {
                slotHandle = handle
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isRectangle == true,
           constructionBase == nil, firstTap == nil, d.picks.count == 1, let choice = d.picks.first,
           d.profiles.indices.contains(choice.contour), let rect = RectangleGuide(d.profiles[choice.contour]) {
            var handle = rect.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale))
            if handle == nil, let edge = pick(at:point,vertices:false), edge.kind == .edge, edge.contour == choice.contour {
                handle = .side(edge.index)
            }
            if let handle {
                rectangleHandle = handle
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isPolygon == true,
           d.picks.count == 1, let choice = d.picks.first, d.profiles.indices.contains(choice.contour),
           let guide = d.profiles[choice.contour].polygonGuide,
           let handle = guide.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale)) {
            polygonHandle = handle
            movingPoint = choice.contour
            gestureRevision = revision
            ink = [point]
            return
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isEllipse == true, d.picks.count == 1, let choice = d.picks.first, choice.kind == .circle,
           let oval = d.profiles[choice.contour].ellipse {
            let center = d.profiles[choice.contour].start
            let q = SketchUV(unsnappedWorld(point))
            var limit = min(14 / Double(scale),q.distance(to:center))
            for i in 0..<4 {
                let dist = q.distance(to:oval.point(Double(i)*0.5 * .pi,center:center))
                if dist < limit { ellipseAxis = i % 2; limit = dist }
            }
            if q.distance(to:oval.rotationHandle(center:center,scale:Double(scale))) < limit { ellipseAxis = 2 }
            if ellipseAxis != nil || q.distance(to:center) < 14 / Double(scale) {
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, toolInput == nil, primitive == nil, !editing {
            // Coordinate badges beat label dragging, selection and blank clear.
            if openPointCoordinateMark(at:point) {
                stroke = nil
                ink.removeAll()
                return
            }
            if let hit = mark(at:point) {
                labelDrag = (hit,point,nil)
                gestureRevision = revision
                return
            }
        }
        if let primitive {
            if primitive.isSlot, constructionBase == nil, firstTap == nil,
               let hit = pick(at:point), SlotGuide(d.profiles[hit.contour]) != nil {
                var next = d
                next.picks = [hit]
                next.hint = "拖动中心移动槽，拖动紫色手柄或点按数值调整"
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isRectangle, constructionBase == nil, firstTap == nil,
               let hit = pick(at:point), RectangleGuide(d.profiles[hit.contour]) != nil {
                var next = d
                next.picks = [hit]
                next.hint = "拖动中心、边或角，点按数值精确调整"
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isPolygon, let hit = pick(at:point), d.profiles[hit.contour].polygonGuide != nil {
                var next = d
                next.picks = [hit]
                next.hint = "拖动圆心移动，点按直径或角度精确调整"
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isEllipse, constructionBase == nil, firstTap == nil, let hit = pick(at:point), d.profiles[hit.contour].ellipse != nil {
                var next = d
                next.picks = [hit]
                next.hint = "拖动轴端或旋转手柄，点按数值精确调整"
                model?.wrappedValue = next
                cancel()
                return
            }
            beginPrimitive(primitive, at:point)
            return
        }
        if splineMode {
            beginSpline(at: point)
            return
        }
        if toolActive {
            ink = [point]
            if toolInput?.tool == .trim { trimStart = toolInput; trimLastUpdate = 0 }
            else { startHandle(point) }
            return
        }
        if let target = splineEditTarget(at: point) {
            ink = [point]
            splineDrag = target
            return
        }
        // Selected vertices and standalone points resolve to a Drag here and
        // must never initialize freehand stroke/tracker buffers.
        drag = dragTarget(point,time:UInt64(pen.timestamp*1_000_000))
        clearingSelection = drag == nil && clearsSelection(at: point)
        if clearingSelection { ink = [point]; return }
        if drag != nil { ink = [point] } else { collect(pen,event) }
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        if labelDrag != nil {
            moveMark(stroke.preciseLocation(in:self),finish:false)
            return
        }
        if let movingPoint { moveSketchPoint(movingPoint, to:stroke.preciseLocation(in:self),finish:false); return }
        if let primitive { updatePrimitive(primitive, at:stroke.preciseLocation(in:self), finish:false); return }
        if holdPreview != nil { return }
        if let down = ink.first, splineHold != nil {
            let p = stroke.preciseLocation(in: self)
            if hypot(p.x - down.x, p.y - down.y) > 4 {
                splineHold?.cancel()
                splineHold = nil
            }
        }
        if splineDrag != nil {
            updateSplineDrag(to: stroke.preciseLocation(in:self), finish: false)
            return
        }
        if splineMode {
            let point = stroke.preciseLocation(in:self)
            for touch in event?.coalescedTouches(for: stroke) ?? [stroke] {
                let sample = touch.preciseLocation(in: self)
                if let last = ink.last, hypot(last.x-sample.x, last.y-sample.y) >= 0.5 { ink.append(sample) }
            }
            if let down = splineDownPoint, hypot(point.x - down.x, point.y - down.y) > 4 { splineMoved = true }
            setNeedsDisplay()
            return
        }
        if toolActive {
            if trimStart != nil { _ = traceTrim(stroke,event:event,finish:false) }
            else { moveHandle(stroke.preciseLocation(in:self)) }
            return
        }
        guard !clearingSelection else { return }
        if drag != nil {
            moveGeometry(to:stroke.preciseLocation(in:self),finish:false,time:UInt64(stroke.timestamp*1_000_000))
        } else { collect(stroke,event) }
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        if labelDrag != nil {
            moveMark(stroke.preciseLocation(in:self),finish:true)
            cancel()
            return
        }
        if let movingPoint {
            moveSketchPoint(movingPoint,to:stroke.preciseLocation(in:self),finish:true)
            cancel()
            return
        }
        if let primitive {
            updatePrimitive(primitive, at:stroke.preciseLocation(in:self), finish:true)
            cancel()
            return
        }
        if let reset = holdPreview {
            defer { cancel() }
            guard revision == reset.revision, splineKind == reset.mode else { return }
            let next = reset.preview
            guard splineMode, !toolActive, !editing, !d.paused, next.id == d.id else { return }
            var command = SketchCommand.put(next)
            command.action = "reshape"
            onMove?(command)
            return
        }
        if splineDrag != nil {
            updateSplineDrag(to: stroke.preciseLocation(in:self), finish: true)
            cancel()
            return
        }
        if splineMode {
            let point = stroke.preciseLocation(in:self)
            defer { cancel() }
            if let last = ink.last, hypot(last.x - point.x, last.y - point.y) >= 0.5 { ink.append(point) }
            guard !ink.isEmpty else { return }
            if let down = splineDownPoint, hypot(point.x - down.x, point.y - down.y) > 4 { splineMoved = true }
            if !splineMoved || ink.count < 2 {
                // A blank tap ends the current spline; there is no closure or
                // modal confirm/cancel step. The tool stays ready for a new stroke.
                var next = d
                let nearby = splineEditTarget(at: point, includeHidden: true)
                let hovered = nearby.flatMap { hit -> SketchPick? in
                    guard hit.distance <= 10 else { return nil }
                    return SketchPick(kind: .edge, contour: contourOf(hit.target), index: edgeOf(hit.target))
                }
                if let hit = splineExtension?.pick ?? hovered ?? pick(at: point, vertices: false),
                   hit.kind == .edge, next.profiles[hit.contour].isSpline(hit.index) {
                    next.picks = [hit]
                    next.hint = "拖动端点调整位置，点空白取消选择后可从端点续画"
                } else if !next.picks.isEmpty {
                    next.picks.removeAll()
                    next.hint = "样条已结束 · 在空白处重新落笔可新建样条"
                }
                model?.wrappedValue = next
                return
            }
            let target = splineExtension
            let uv = splineStrokePoints()
            if target != nil, uv.first!.distance(to: uv.last!) <= 1e-5 {
                var next = d
                next.hint = "续画轨迹太短，请从端点拖出一段曲线"
                model?.wrappedValue = next
                return
            }
            onSplineStroke?(uv, target?.pick, target?.atEnd ?? true)
            return
        }
        if toolActive {
            if traceTrim(stroke,event:event,finish:true) { cancel(); return }
            if handleDrag != nil {
                moveHandle(stroke.preciseLocation(in:self))
            } else if let first = ink.first {
                if toolInput?.tool == .trim {
                    _ = applyTrim(toolInput ?? ProfileEdit(.trim), at:first)
                } else {
                    onToolTap?(pick(at:first, vertices:false), SketchUV(unsnappedWorld(first)))
                }
            }
            cancel()
            return
        }
        if clearingSelection {
            if let first = ink.first { clearAtBlank(first) }
            cancel()
            return
        }
        let tipPoint = stroke.preciseLocation(in:self)
        if drag != nil {
            moveGeometry(to:tipPoint,finish:true,time:UInt64(stroke.timestamp*1_000_000))
            cancel()
            return
        }
        defer { cancel() }
        _ = completeFreehandStroke(tipPoint:tipPoint)
    }

    /// Lift-off for the unified line/arc tool. Always runs the shared recognizer
    /// on the complete final `ink` (including the lift sample) and never uses the
    /// previous frame's `displayedCurve` cache or a raw-endpoint fallback line.
    @discardableResult
    func completeFreehandStroke(tipPoint: CGPoint) -> Bool {
        defer { displayedCurve = nil }
        if let first = ink.first,
           hypot(tipPoint.x-first.x, tipPoint.y-first.y) < 4,
           ink.allSatisfy({ hypot($0.x-first.x, $0.y-first.y) < 4 }) {
            if pick(at:first) == nil && mark(at:first) == nil {
                clearAtBlank(first)
            } else {
                selectSketch(screenPoint:first)
            }
            return false
        }
        if ink.isEmpty || hypot(tipPoint.x - ink[ink.count-1].x, tipPoint.y - ink[ink.count-1].y) >= 0.5 {
            ink.append(tipPoint)
        }
        guard let first = ink.first else { return false }
        guard let recognized = PencilStroke.recognizeDetailed(ink) else {
            // Rejected jitter/scribble: clear selection only when starting on
            // blank space; never emit geometry or an undo entry.
            clearAtBlank(first)
            return false
        }
        var m = d
        switch recognized.stroke {
        case .circle(let center, let radius):
            let cg = world(center, snap:false)
            let r = Double(radius / scale)
            guard r > 0.05 else {
                m.hint = "圆太小，请放大后重画"
                model?.wrappedValue = m
                return false
            }
            m.picks.removeAll()
            m.addCircle(center:SketchUV(cg), radius:r)
            m.hint = "圆 · R" + r.formatted(.number.precision(.fractionLength(0...2)))
            model?.wrappedValue = m
            onStroke?(m)
            return true
        case .arc(let fit):
            m.picks.removeAll()
            let start = unsnappedWorld(fit.start)
            let through = unsnappedWorld(fit.through)
            let end = unsnappedWorld(fit.end)
            guard Double(hypot(end.x - start.x, end.y - start.y)) * Double(scale) > 2 else {
                m.hint = "圆弧轨迹太短，请放大后重画"
                model?.wrappedValue = m
                return false
            }
            m.addSegment(from:SketchUV(start), to:SketchUV(end), through:SketchUV(through))
            m.hint = String(format:"圆弧 · R %.2f · %.1f°", Double(fit.radius)/Double(scale),
                            Double(abs(fit.sweep))*180/Double.pi)
            model?.wrappedValue = m
            onStroke?(m)
            return true
        case .line:
            // Endpoints come from shared recognition (isolated tail outliers
            // already excluded); view-to-mm conversion happens exactly once.
            let (a, b, automatic) = lineGeometry(recognized.start, recognized.end)
            m.picks.removeAll()
            let start = SketchUV(a), end = SketchUV(b)
            guard start.distance(to:end) > 1e-5 else {
                m.hint = "两端吸附到了同一点，请放大后重画"
                model?.wrappedValue = m
                return false
            }
            if let automatic {
                m.hint = (automatic == .horizontal ? "水平线" : "竖直线") + " · 已自动约束"
            } else {
                m.hint = "直线"
            }
            m.addSegment(from:start, to:end, through:nil, automatic:automatic)
            if m.activeContour == nil { m.hint += " · 轮廓已闭合" }
            model?.wrappedValue = m
            onStroke?(m)
            return true
        }
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let stroke, touches.contains(stroke) {
            resetConstruction()
            if let trimStart { onHandle?(trimStart) }
            if let drag = handleDrag, handleMoved { onHandle?(drag.original) }
            cancel()
        }
    }

    // MARK: Drawing

    // Bound the screen-space sagitta from the second differences of a
    // coarse pass. Picking and rendering use the same refinement.
    private func displaySamples(_ profile: SketchProfile, _ edge: Int) -> [SketchUV] {
        let coarse = profile.splineSamples(edge: edge, steps: 24)
        guard coarse.count > 2 else { return coarse }
        var bend = 0.0
        for i in 1..<(coarse.count-1) {
            let diff = coarse[i-1].simd - 2.0 * coarse[i].simd + coarse[i+1].simd
            bend = max(bend, simd_length(diff))
        }
        let factor = sqrt(bend * Double(scale) / (8 * 0.15))
        guard factor > 1 else { return coarse }
        let base = profile.splineMode(edge: edge) == .control ? coarse.count-1 : 24
        let steps = Int(min(256, ceil(Double(base) * factor)))
        return steps > base ? profile.splineSamples(edge: edge, steps: steps) : coarse
    }

    private func appendEdge(_ profile: SketchProfile, _ index: Int, to path: UIBezierPath) {
        if profile.isSpline(index) {
            let points = profile.splineFullPoints(index)
            if let arms = profile.chain[index].splineHandles, arms.count == 2*points.count {
                for i in 1..<points.count {
                    path.addCurve(to: screen(points[i]), controlPoint1: screen(arms[2*i-1]),
                                  controlPoint2: screen(arms[2*i]))
                }
            } else {
                for point in displaySamples(profile, index).dropFirst() {
                    path.addLine(to: screen(point))
                }
            }
        } else if let arc = profile.arcGeometry(edge: index) {
            path.addArc(withCenter: screen(arc.center), radius: CGFloat(arc.radius) * scale,
                        startAngle: -arc.start, endAngle: -(arc.start + arc.sweep), clockwise: arc.sweep < 0)
        } else { path.addLine(to: screen(profile.to(index))) }
    }

    private func profilePath(_ profile: SketchProfile) -> UIBezierPath {
        let path = UIBezierPath()
        if let ellipse = profile.ellipse {
            let center = screen(profile.start)
            let x = CGFloat(ellipse.x)*scale, y = CGFloat(ellipse.y)*scale
            let oval = UIBezierPath(ovalIn:CGRect(x:-x,y:-y,width:2*x,height:2*y))
            oval.apply(CGAffineTransform(translationX:center.x,y:center.y).rotated(by:-ellipse.angle))
            return oval
        }
        if profile.isCircle {
            path.addArc(withCenter: screen(profile.start), radius: CGFloat(profile.radius) * scale,
                        startAngle: 0, endAngle: 2 * .pi, clockwise: true)
            return path
        }
        guard !profile.chain.isEmpty else { return path }
        path.move(to: screen(profile.start))
        for edge in profile.chain.indices { appendEdge(profile, edge, to: path) }
        if profile.closed { path.close() }
        return path
    }

    private var maxBadgeTilt: CGFloat = 0

    @discardableResult
    private func drawBadge(_ text: String, at point: CGPoint, background: UIColor,
                           foreground: UIColor = SketchStyle.Badge.foreground,
                           fontSize: CGFloat = SketchStyle.Badge.fontSize,
                           pad: CGSize = SketchStyle.Badge.padding,
                           corner: CGFloat = SketchStyle.Badge.cornerRadius, minimum:CGSize = .zero) -> CGRect {
        if let ctm = UIGraphicsGetCurrentContext()?.ctm {
            maxBadgeTilt = max(maxBadgeTilt, abs(atan2(ctm.b, ctm.a)))
        }
        let attributes: [NSAttributedString.Key: Any] = [
            .font: UIFont.monospacedDigitSystemFont(ofSize: fontSize, weight: .semibold),
            .foregroundColor: foreground
        ]
        let string = NSAttributedString(string: text, attributes: attributes)
        let size = string.size()
        let width = max(minimum.width,size.width+2*pad.width), height = max(minimum.height,size.height+2*pad.height)
        let rect = CGRect(x:point.x-width/2,y:point.y-height/2,width:width,height:height)
        background.setFill()
        UIBezierPath(roundedRect: rect, cornerRadius: corner).fill()
        string.draw(at: CGPoint(x: point.x - size.width / 2, y: point.y - size.height / 2))
        return rect
    }

    /// Neutral feedback badge for transient tool hints.
    private func drawHintBadge(_ text: String, at point: CGPoint) {
        drawBadge(text, at: point, background: SketchStyle.Badge.background,
                  foreground: SketchStyle.Badge.foreground)
    }

    /// Canvas measurement text: a canvas-coloured knockout rather than a
    /// persistent dark pill, and no millimetre suffix (GB/T 4458.4).
    private var dimensionMetrics: SketchStyle.Dimension.Metrics {
        let font = UIFontMetrics(forTextStyle:.body).scaledValue(for:SketchStyle.Dimension.fontSize,compatibleWith:traitCollection)
        return SketchStyle.Dimension.Metrics(bounds.size,scaled:font)
    }

    private func drawMeasureBadge(_ text: String, at point: CGPoint, selected: Bool = false) {
        drawBadge(text, at: point,
                  background: selected ? SketchStyle.Geometry.selected : SketchStyle.Dimension.backdrop,
                  foreground: selected ? SketchStyle.Dimension.selectedForeground : SketchStyle.Dimension.color,
                  fontSize: dimensionMetrics.value, pad:SketchStyle.Dimension.padding, corner:SketchStyle.Dimension.cornerRadius)
    }

    override func draw(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext(), bounds.width > 0, bounds.height > 0 else { return }
        var draft = primitivePreview ?? moving?.wrappedValue ?? d
        if let preview, preview.id == draft.id { draft.apply(preview) }
        maxBadgeTilt = 0
        var previewLengthBadge: (String, CGPoint)? = nil
        var handleValueBadge: (String, CGPoint)? = nil
        let o = screen(.zero)
        ctx.saveGState()
        ctx.translateBy(x: pivot.x, y: pivot.y)
        ctx.rotate(by: draft.rotation)
        ctx.translateBy(x: -pivot.x, y: -pivot.y)
        let area = ctx.boundingBoxOfClipPath

        let spacing = gridStep * scale
        if !draft.paused && showGrid {
            ctx.setLineWidth(SketchStyle.Surface.gridWidth)
            ctx.setStrokeColor(SketchStyle.Surface.grid.cgColor)
            for x in stride(from: area.minX + (o.x - area.minX).truncatingRemainder(dividingBy: spacing),
                            to: area.maxX, by: spacing) {
                ctx.move(to: CGPoint(x: x, y: area.minY)); ctx.addLine(to: CGPoint(x: x, y: area.maxY))
            }
            for y in stride(from: area.minY + (o.y - area.minY).truncatingRemainder(dividingBy: spacing),
                            to: area.maxY, by: spacing) {
                ctx.move(to: CGPoint(x: area.minX, y: y)); ctx.addLine(to: CGPoint(x: area.maxX, y: y))
            }
            ctx.strokePath()
        }
        ctx.setLineWidth(SketchStyle.Line.axisWidth)
        ctx.setStrokeColor(SketchStyle.Line.axisX.withAlphaComponent(SketchStyle.Line.axisAlpha).cgColor)
        ctx.move(to: CGPoint(x: area.minX, y: o.y)); ctx.addLine(to: CGPoint(x: area.maxX, y: o.y)); ctx.strokePath()
        ctx.setStrokeColor(SketchStyle.Line.axisY.withAlphaComponent(SketchStyle.Line.axisAlpha).cgColor)
        ctx.move(to: CGPoint(x: o.x, y: area.minY)); ctx.addLine(to: CGPoint(x: o.x, y: area.maxY)); ctx.strokePath()

        // Reference silhouettes from the solid, shown while a sketch is active.
        if !draft.paused, !draft.outline.isEmpty {
            ctx.setStrokeColor(SketchStyle.Surface.reference.cgColor)
            ctx.setLineWidth(SketchStyle.Surface.referenceWidth)
            for i in stride(from: 0, to: draft.outline.count, by: 2) where i + 1 < draft.outline.count {
                ctx.move(to: screen(draft.outline[i])); ctx.addLine(to: screen(draft.outline[i + 1]))
            }
            ctx.strokePath()
        }

        if primitive == .project || constructionBase != nil || constructionPreview != nil || firstTap != nil {
            ctx.saveGState()
            ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
            ctx.setLineWidth(SketchStyle.Line.previewWidth)
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
            if primitive == .project {
                for source in projectionEdges { ctx.addPath(profilePath(source).cgPath) }
            }
            if let preview = constructionPreview {
                ctx.addPath(profilePath(preview).cgPath)
            } else if let (a,b) = constructionBase {
                if let m = arcPoint {
                    ctx.addPath(profilePath(SketchProfile(start:a,chain:[SketchSegment(end:b,through:m)])).cgPath)
                } else {
                    ctx.move(to:screen(a))
                    ctx.addLine(to:screen(b))
                }
            }
            ctx.setFillColor(SketchStyle.Line.helper.cgColor)
            for uv in [firstTap,constructionBase?.0,constructionBase?.1,arcPoint].compactMap({ $0 }) {
                let p = screen(uv)
                let r = SketchStyle.Point.previewEndpointRadius
                ctx.fillEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
            }
            ctx.strokePath()
            ctx.restoreGState()
        }
        // Stroke each edge once. Colour reports definition state (or selection),
        // never geometry type. Construction is the same geometry, dashed.
        let geometryColor = SketchStyle.Geometry.color(for: draft.definitionState)
        var previewing = false
        func strokeSketch(_ path: UIBezierPath, color: UIColor, construction: Bool = false) {
            ctx.saveGState()
            ctx.setLineJoin(.round)
            ctx.setLineCap(.round)
            ctx.setLineWidth(previewing ? SketchStyle.Line.previewWidth : SketchStyle.Geometry.width)
            ctx.setStrokeColor(color.cgColor)
            if construction { ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashConstruction) }
            ctx.addPath(path.cgPath)
            ctx.strokePath()
            ctx.restoreGState()
        }
        let selectedEdges = Set(draft.picks.filter { $0.kind == .edge || $0.kind == .circle })
        let selectedContours = Set(selectedEdges.map(\.contour))
        let selectedSlot: (index:Int, guide:SlotGuide)? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), let slot = SlotGuide(draft.profiles[i]) else { return nil }
            return (i,slot)
        }()
        let selectedRectangle: Int? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), RectangleGuide(draft.profiles[i]) != nil else { return nil }
            return i
        }()
        let selectedPolygon: Int? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), draft.profiles[i].polygonGuide != nil else { return nil }
            return i
        }()
        // Replace the old contour only in this frame. On lift the exact
        // same operation is sent once to the document.
        if splineMode, !draft.paused, ink.count > 1, splineMoved {
            if let pick = draft.applySplineStroke(mode: splineKind, stroke: splineStrokePoints(),
                                                  target: splineExtension?.pick, atEnd: splineExtension?.atEnd ?? true) {
                draft.picks = []
                if draft.profiles[pick.contour].splineMode(edge: pick.index) == .control {
                    let polygon = draft.profiles[pick.contour].splineFullPoints(pick.index)
                    ctx.saveGState()
                    ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                    ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                    ctx.setLineWidth(SketchStyle.Line.guideWidth)
                    ctx.addLines(between: polygon.map { screen($0) })
                    ctx.strokePath()
                    ctx.restoreGState()
                }
            }
        }
        // Sketch geometry. Closed profiles get a subtle translucent fill; the
        // region picked after leaving sketch mode is highlighted for extrusion.
        for (ci, profile) in draft.profiles.enumerated() {
            previewing = primitivePreview != nil && (!d.profiles.indices.contains(ci) || d.profiles[ci] != profile)
            if !draft.paused, let guide = profile.polygonGuide {
                let c = screen(guide.center), r = CGFloat(guide.radius)*scale
                ctx.saveGState()
                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                ctx.strokeEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                ctx.setFillColor(SketchStyle.Line.helper.cgColor)
                ctx.fillEllipse(in:CGRect(x:c.x-SketchStyle.Point.centerRadius,y:c.y-SketchStyle.Point.centerRadius,
                                          width:2*SketchStyle.Point.centerRadius,height:2*SketchStyle.Point.centerRadius))
                ctx.restoreGState()
            }
            let path = profilePath(profile)
            let picked = selectedRegion == ci && profile.closed && !profile.isConstruction
            if profile.closed && !profile.isConstruction && (!draft.paused || picked) {
                let fillColor = SketchStyle.Geometry.fill
                (picked ? fillColor.withAlphaComponent(SketchStyle.Geometry.selectedFillAlpha)
                        : fillColor.withAlphaComponent(SketchStyle.Geometry.fillAlpha)).setFill()
                if picked, let parents = draft.parents {
                    let area = UIBezierPath(cgPath:path.cgPath)
                    for i in parents.indices where parents[i] == ci && draft.profiles.indices.contains(i) {
                        area.append(profilePath(draft.profiles[i]))
                    }
                    area.usesEvenOddFillRule = true
                    area.fill()
                } else { path.fill() }
            }
            let isSelected = selectedSlot?.index == ci || selectedRectangle == ci || selectedPolygon == ci || picked || selectedContours.contains(ci)
            if profile.isConstruction {
                strokeSketch(path, color: isSelected ? SketchStyle.Geometry.selected
                            : geometryColor.withAlphaComponent(SketchStyle.Geometry.constructionAlpha),
                            construction: true)
            } else if isSelected || profile.isCircle || profile.ellipse != nil || !selectedContours.contains(ci) {
                strokeSketch(path, color: isSelected ? SketchStyle.Geometry.selected : geometryColor)
            } else {
                let normal = UIBezierPath(), selected = UIBezierPath()
                for edge in profile.chain.indices {
                    let pick = SketchPick(kind: .edge, contour: ci, index: edge)
                    let part = selectedEdges.contains(pick) ? selected : normal
                    part.move(to: screen(profile.from(edge)))
                    appendEdge(profile, edge, to: part)
                }
                strokeSketch(normal, color: geometryColor)
                strokeSketch(selected, color: SketchStyle.Geometry.selected)
            }
        }

        func rotationKnob(from origin: CGPoint, to p: CGPoint) {
            ctx.move(to:origin)
            ctx.addLine(to:p)
            ctx.strokePath()
            ctx.setLineDash(phase:0,lengths:[])
            ctx.setFillColor(SketchStyle.Line.helper.cgColor)
            let knob = SketchStyle.Point.rotationKnobRadius
            ctx.fillEllipse(in:CGRect(x:p.x-knob,y:p.y-knob,width:2*knob,height:2*knob))
            ctx.setStrokeColor(SketchStyle.Point.knobInk.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            ctx.addArc(center:p,radius:knob/2,startAngle:0,endAngle:1.6 * .pi,clockwise:false)
            ctx.strokePath()
            ctx.move(to:CGPoint(x:p.x-2,y:p.y-6))
            ctx.addLine(to:CGPoint(x:p.x+2,y:p.y-5))
            ctx.addLine(to:CGPoint(x:p.x+1,y:p.y-2))
        }

        // Endpoint / center handles and straight-edge midpoints.
        let selectedSplines = draft.selectedSplineEdges
        for (ci, profile) in draft.profiles.enumerated() {
            if ci == selectedRectangle || ci == selectedSlot?.index { continue }
            if let ellipse = profile.ellipse {
                let chosen = selectedContours.contains(ci)
                if chosen || (primitive == .threeEllipse && primitivePreview != nil && ci == draft.profiles.count-1) {
                    ctx.saveGState()
                    ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                    ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.handleGuideAlpha).cgColor)
                    ctx.setLineWidth(SketchStyle.Line.guideWidth)
                    for t in [0.0, Double.pi/2] {
                        ctx.move(to:screen(ellipse.point(t,center:profile.start)))
                        ctx.addLine(to:screen(ellipse.point(t + .pi,center:profile.start)))
                    }
                    if chosen && draft.picks.count == 1 {
                        let p = screen(ellipse.rotationHandle(center:profile.start,scale:Double(scale)))
                        rotationKnob(from:screen(profile.start),to:p)
                    }
                    ctx.strokePath()
                    ctx.restoreGState()
                }
                ctx.setFillColor((chosen ? SketchStyle.Geometry.selected : geometryColor).cgColor)
                let pts = chosen ? [profile.start] + (0..<4).map { ellipse.point(Double($0)*0.5 * .pi,center:profile.start) } : [profile.start]
                let r = SketchStyle.Point.ellipsePointRadius
                for uv in pts {
                    let c = screen(uv)
                    ctx.fillEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                }
                continue
            }
            if profile.isCircle {
                let c = screen(profile.start)
                ctx.setFillColor(geometryColor.cgColor)
                let r = SketchStyle.Point.centerRadius
                ctx.fillEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: 2*r, height: 2*r))
                continue
            }
            for vi in 0..<profile.vertexCount {
                let p = screen(profile.vertex(vi))
                let selected = draft.picks.contains(SketchPick(kind: .vertex, contour: ci, index: vi))
                ctx.setFillColor((selected ? SketchStyle.Geometry.selected : geometryColor).cgColor)
                let r = selected ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.vertexRadius
                ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                ctx.strokeEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
            }
            for edge in profile.chain.indices {
                if let arc = profile.arcGeometry(edge:edge) {
                    let c = screen(arc.center)
                    ctx.setFillColor(geometryColor.cgColor)
                    let r = SketchStyle.Point.centerRadius
                    ctx.fillEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                    continue
                }
                if profile.isSpline(edge) {
                    let selected = selectedSplines.contains {
                        $0.contour == ci && $0.edge == edge
                    }
                    let full = profile.splineFullPoints(edge)
                    func dot(_ p: CGPoint, _ color: UIColor, _ radius: CGFloat) {
                        ctx.setFillColor(color.cgColor)
                        ctx.fillEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                  width: radius * 2, height: radius * 2))
                        ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                        ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                        ctx.strokeEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                    width: radius * 2, height: radius * 2))
                    }
                    // Points stay visible in sketch editing. Only a selection
                    // exposes tangent arms or the control polygon.
                    if !selected {
                        if !draft.paused {
                            for point in full.dropFirst().dropLast() {
                                dot(screen(point), geometryColor, SketchStyle.Point.vertexRadius)
                            }
                        }
                        continue
                    }
                    if profile.usesSplineHandles(edge), let handles = profile.chain[edge].splineHandles,
                       handles.count == full.count * 2 {
                        // Tangent handles: two extended rods at interior knots,
                        // one at each endpoint. Interior pairs share a tangent.
                        for i in full.indices where draft.splinePoint == nil || draft.splinePoint == i {
                            let knot = screen(full[i])
                            if i > 0 {
                                let handle = screen(handles[2 * i])
                                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, SketchStyle.Line.helper, SketchStyle.Point.handleRadius)
                            }
                            if i < full.count - 1 {
                                let handle = screen(handles[2 * i + 1])
                                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, SketchStyle.Line.helper, SketchStyle.Point.handleRadius)
                            }
                        }
                        // On-curve knots (endpoints already drawn as vertices).
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), SketchStyle.Geometry.selected,
                                draft.splinePoint == i ? SketchStyle.Point.selectedVertexRadius + 1
                                                       : SketchStyle.Point.selectedVertexRadius)
                        }
                    } else if profile.splineMode(edge: edge) == .control {
                        // Bezier control polygon: dashed rods plus off-curve
                        // control points; the two endpoints stay on the curve.
                        ctx.saveGState()
                        ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                        ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                        ctx.setLineWidth(SketchStyle.Line.guideWidth)
                        ctx.move(to: screen(full[0]))
                        for point in full.dropFirst() { ctx.addLine(to: screen(point)) }
                        ctx.strokePath()
                        ctx.restoreGState()
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), SketchStyle.Geometry.selected,
                                draft.splinePoint == i ? SketchStyle.Point.selectedVertexRadius + 1
                                                       : SketchStyle.Point.selectedVertexRadius)
                        }
                    } else if full.count > 2 {
                        // Legacy interpolating spline: interior knots.
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), geometryColor, SketchStyle.Point.vertexRadius)
                        }
                    }
                    continue
                }
                let p = screen(profile.midpoint(edge))
                ctx.setFillColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                let r = SketchStyle.Point.midpointRadius
                ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
            }
        }
        if let active = draft.activeContour, draft.profiles.indices.contains(active), !draft.profiles[active].closed {
            let p = screen(draft.profiles[active].end)
            let r = SketchStyle.Point.activeRadius
            ctx.setStrokeColor(geometryColor.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            ctx.strokeEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
        }

        if let slot = selectedSlot?.guide {
            ctx.saveGState()
            let k = Double(scale)
            func position(_ handle: SlotGuide.Handle) -> CGPoint {
                screen(slot.point(handle,scale:k))
            }
            let center = position(.center)
            ctx.setLineDash(phase:0,lengths:SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            if slot.curved {
                ctx.move(to:position(.start))
                ctx.addLine(to:center)
                ctx.addLine(to:position(.sweep))
                ctx.move(to:position(.start))
                ctx.addArc(center:center,radius:slot.radius*k,startAngle:-slot.angle+slot.sweep/2,
                           endAngle:-slot.angle-slot.sweep/2,clockwise:slot.sweep > 0)
            } else {
                ctx.move(to:position(.start))
                ctx.addLine(to:position(.end))
                ctx.move(to:center)
                ctx.addLine(to:position(.width))
            }
            rotationKnob(from:slot.curved ? center : position(.end),to:position(.rotation))
            ctx.strokePath()
            ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
            ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
            for handle in slot.handles where handle != .rotation {
                let p = position(handle)
                let r = handle == .center ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.handleRadius
                let dot = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                ctx.setFillColor((handle == .center ? SketchStyle.Geometry.selected : SketchStyle.Line.helper).cgColor)
                ctx.fillEllipse(in:dot)
                ctx.strokeEllipse(in:dot)
            }
            ctx.restoreGState()
        } else if let i = selectedRectangle, let rect = RectangleGuide(draft.profiles[i]) {
            ctx.saveGState()
            ctx.setLineDash(phase:0,lengths:SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            let k = Double(scale)
            for side in [0,1] {
                ctx.move(to:screen(rect.point(.side(side),scale:k)))
                ctx.addLine(to:screen(rect.point(.side(side+2),scale:k)))
            }
            rotationKnob(from:screen(rect.point(.side(1),scale:k)),to:screen(rect.point(.rotation,scale:k)))
            ctx.strokePath()
            for handle in rect.handles where handle != .rotation {
                let p = screen(rect.point(handle,scale:k))
                let r = handle == .center ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.handleRadius
                let dot = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                let color: UIColor
                if case .side = handle { color = SketchStyle.Line.helper }
                else { color = SketchStyle.Geometry.selected }
                ctx.setFillColor(color.cgColor)
                ctx.fillEllipse(in:dot)
                ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.strokeEllipse(in:dot)
            }
            ctx.restoreGState()
        } else if let i = selectedPolygon, let guide = draft.profiles[i].polygonGuide {
            let center = screen(guide.center)
            let rim = screen(guide.point(.diameter,scale:Double(scale)))
            ctx.saveGState()
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            rotationKnob(from:center,to:screen(guide.point(.rotation,scale:Double(scale))))
            ctx.strokePath()
            let r = SketchStyle.Point.selectedVertexRadius
            ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
            for p in [center,rim] {
                ctx.setFillColor((p == center ? SketchStyle.Geometry.selected : SketchStyle.Line.helper).cgColor)
                let rect = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                ctx.fillEllipse(in:rect)
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.strokeEllipse(in:rect)
            }
            ctx.restoreGState()
        } else if draft.picks.count == 1, let selected = EdgeMeasurements(draft), !selected.circle {
            ctx.saveGState()
            ctx.setStrokeColor(SketchStyle.Geometry.selected.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            let r = SketchStyle.Point.activeRadius
            for endpoint in [selected.a,selected.b] {
                let p = screen(endpoint)
                ctx.strokeEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
            }
            ctx.restoreGState()
        }
        if let snap = dragSnap {
            let p = screen(snap.target)
            ctx.saveGState()
            let snapColor = SketchStyle.Snap.color
            let halo = SketchStyle.Snap.haloRadius
            let ring = SketchStyle.Snap.ringRadius
            let dot = SketchStyle.Snap.dotRadius
            ctx.setStrokeColor(snapColor.cgColor)
            ctx.setFillColor(snapColor.withAlphaComponent(SketchStyle.Snap.haloAlpha).cgColor)
            ctx.fillEllipse(in: CGRect(x:p.x-halo,y:p.y-halo,width:2*halo,height:2*halo))
            ctx.setLineWidth(SketchStyle.Snap.ringWidth)
            ctx.strokeEllipse(in:CGRect(x:p.x-ring,y:p.y-ring,width:2*ring,height:2*ring))
            ctx.setFillColor(snapColor.cgColor)
            ctx.fillEllipse(in:CGRect(x:p.x-dot,y:p.y-dot,width:2*dot,height:2*dot))
            ctx.restoreGState()
        }
        let drawFloatingLabels = { [self] (includePrimitive: Bool) in
            self.drawConstraints(ctx: ctx, draft: draft)
            if includePrimitive, let (text, point) = primitiveBadge {
                self.drawMeasureBadge(text, at: CGPoint(x: point.x, y: point.y - 40))
            }
            if let (text, point) = previewLengthBadge {
                self.drawMeasureBadge(text, at: point)
            }
            if let (text, point) = handleValueBadge {
                self.drawMeasureBadge(text, at: point)
            }
        }
#if targetEnvironment(simulator)
        if ProcessInfo.processInfo.arguments.contains("--show-live-arc"), ink.isEmpty {
            ctx.restoreGState()
            let r = min(bounds.width,bounds.height)*0.21
            let center = CGPoint(x:bounds.midX,y:bounds.midY)
            let sample = PencilArcTracker()
            var points: [CGPoint] = []
            for i in 0...80 {
                let angle = CGFloat(i)*CGFloat.pi/96 - .pi
                let p = CGPoint(x:center.x+r*cos(angle),y:center.y+r*sin(angle))
                points.append(p)
                sample.update(points,start:points[0],tip:p)
            }
            if case let .arc(arc)? = sample.result { drawArcGuide(arc,in:ctx) }
            drawConstraints(ctx: ctx, draft: draft)
            return
        }
#endif
        displayedCurve = nil
        if primitive == nil, !splineMode, trimStart == nil, ink.count > 1, let first = ink.first, let last = ink.last {
            if case let .arc(arc)? = tracker.result {
                displayedCurve = .arc(arc)
                ctx.restoreGState()
                drawArcGuide(arc,in:ctx)
                drawFloatingLabels(true)
                return
            } else if case let .circle(center,r)? = tracker.result {
                displayedCurve = .circle(center,r)
                ctx.restoreGState()
                let circle = PencilStroke.ArcFit(start:CGPoint(x:center.x+r,y:center.y),center:center,
                                                end:CGPoint(x:center.x+r,y:center.y),sweep:2 * .pi)
                drawArcGuide(circle,in:ctx)
                drawFloatingLabels(true)
                return
            } else {
                // "直线 / 弧" defaults to a true two-point line: pen-down start
                // and current pen point as the live end.  The dimension updates
                // continuously until lift-off.
                let (a,b,_) = lineGeometry(first,last)
                let start = screen(a), end = screen(b)
                let pixelLength = hypot(end.x - start.x, end.y - start.y)
                if pixelLength >= 3 {
                    let color = geometryColor
                    ctx.setStrokeColor(color.cgColor)
                    ctx.setLineWidth(SketchStyle.Line.previewWidth); ctx.setLineCap(.round)
                    ctx.move(to: start); ctx.addLine(to: end); ctx.strokePath()
                    ctx.setFillColor(SketchStyle.Geometry.selected.cgColor)
                    let r = SketchStyle.Point.previewEndpointRadius
                    for p in [start, end] {
                        ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
                    }
                    let dx = end.x - start.x, dy = end.y - start.y
                    let normal = CGPoint(x: -dy / max(1, pixelLength), y: dx / max(1, pixelLength))
                    let length = hypot(b.x - a.x, b.y - a.y)
                    let text = Double(length).formatted(.number.precision(.fractionLength(0...2)))
                    let labelBase = CGPoint(x: (start.x + end.x) / 2 + normal.x * 20,
                                            y: (start.y + end.y) / 2 + normal.y * 20)
                    previewLengthBadge = (text, viewPoint(labelBase, rotation: draft.rotation))
                } else {
                    ctx.setStrokeColor(geometryColor.cgColor)
                    ctx.setLineWidth(SketchStyle.Line.previewWidth); ctx.setLineCap(.round)
                    ctx.addLines(between: ink.map(localPoint)); ctx.strokePath()
                }
            }
        }
        if trimStart != nil && ink.count > 1 {
            ctx.setLineWidth(SketchStyle.Line.previewWidth)
            ctx.setStrokeColor(SketchStyle.Geometry.selected.cgColor)
            ctx.addLines(between:ink.map(localPoint))
            ctx.strokePath()
        }
        if let drag = handleDrag, let value = handleValue {
            var layout = drag.layout
            if drag.part == .offset {
                layout = SketchHandles(input:value,center:layout.center,scale:scale,normal:layout.normal)
            } else if let next = value.handles(d,scale:scale,project:screen) { layout = next }
            layout.draw(ctx,active:drag.part)
            if let knob = layout.knobs.first(where:{ $0.0 == drag.part }) {
                let text: String
                switch drag.part {
                case .offset: text = value.value
                case .angle: text = value.value + "°"
                case .u: text = "U " + value.u
                case .v: text = "V " + value.v
                case .free: text = value.u + " / " + value.v
                }
                handleValueBadge = (text, viewPoint(CGPoint(x: knob.1.x, y: knob.1.y - 42), rotation: draft.rotation))
            }
        } else {
            toolInput?.handles(d,scale:scale,project:screen)?.draw(ctx,active:handleDrag?.part)
        }
        ctx.restoreGState()
        // Draw labels in view coordinates so rotation never tilts the text.
        drawFloatingLabels(true)
        if splineMode, let cursor = splineHover,
           let hit = splineEditTarget(at: cursor, includeHidden: true) {
            let p = screenPointForVertex(hit.location.point)
            let radius = SketchStyle.Point.activeRadius
            let ring = UIBezierPath(ovalIn:CGRect(x:p.x-radius,y:p.y-radius,width:2*radius,height:2*radius))
            SketchStyle.Snap.color.setFill()
            ring.fill()
            SketchStyle.Point.ring.setStroke()
            ring.lineWidth = SketchStyle.Point.vertexRingWidth
            ring.stroke()
            drawHintBadge(splineLabel(hit), at: splineBadgePosition(p))
        } else if let holdPreview, let down = ink.first {
            drawHintBadge(holdPreview.label, at: splineBadgePosition(down))
        }
    }

    private func splineBadgePosition(_ p: CGPoint) -> CGPoint {
        CGPoint(x: min(max(p.x, 45), bounds.width - 45), y: p.y < 44 ? p.y + 30 : p.y - 30)
    }

    private func drawArcGuide(_ arc: PencilStroke.ArcFit, in ctx: CGContext) {
        let c = arc.center, r = arc.radius
        let geometry = SketchStyle.Geometry.color(for: d.definitionState)
        let helper = SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha)
        ctx.saveGState()
        ctx.translateBy(x: pivot.x, y: pivot.y)
        ctx.rotate(by: d.rotation)
        ctx.translateBy(x: -pivot.x, y: -pivot.y)
        ctx.setLineCap(.round)
        ctx.setStrokeColor(helper.cgColor)
        ctx.setLineWidth(SketchStyle.Line.guideWidth)
        ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
        ctx.move(to:arc.start); ctx.addLine(to:c); ctx.addLine(to:arc.end); ctx.strokePath()
        ctx.setLineDash(phase:0,lengths:[])
        if r > 30 {
            let anglePath = UIBezierPath(arcCenter:c,radius:min(28,r*0.32),startAngle:arc.angle,
                                         endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
            helper.setStroke(); anglePath.lineWidth = SketchStyle.Line.angleArcWidth; anglePath.stroke()
        }
        let path = UIBezierPath(arcCenter:c,radius:r,startAngle:arc.angle,
                                endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
        geometry.setStroke(); path.lineWidth = SketchStyle.Line.previewWidth; path.stroke()
        ctx.setStrokeColor(helper.cgColor)
        ctx.move(to:CGPoint(x:c.x-9,y:c.y)); ctx.addLine(to:CGPoint(x:c.x+9,y:c.y))
        ctx.move(to:CGPoint(x:c.x,y:c.y-9)); ctx.addLine(to:CGPoint(x:c.x,y:c.y+9)); ctx.strokePath()
        let rp = SketchStyle.Point.handleRadius
        for (p,color) in [(arc.start,geometry),(c,SketchStyle.Line.helper),(arc.end,SketchStyle.Snap.color)] {
            let ring = CGRect(x:p.x-rp,y:p.y-rp,width:2*rp,height:2*rp)
            ctx.setFillColor(color.cgColor); ctx.fillEllipse(in:ring)
            ctx.setStrokeColor(SketchStyle.Point.ring.cgColor); ctx.strokeEllipse(in:ring)
        }
        ctx.restoreGState()
        let text = String(format:"R %.2f   %.1f°",r/scale,abs(arc.sweep)*180/CGFloat.pi)
        let middle = viewPoint(arc.through, rotation: d.rotation)
        let y = middle.y < 85 ? middle.y+50 : middle.y-50
        drawMeasureBadge(text, at: CGPoint(x:max(96,min(bounds.width-96,middle.x)),y:max(24,min(bounds.height-24,y))))
    }

    private func drawConstraints(ctx: CGContext, draft d: Draft) {
        // Painted outside the rotated context: geometry endpoints and anchors
        // are mapped to view space while text stays upright on screen.
        marks.removeAll(keepingCapacity:true)
        func toView(_ base: CGPoint) -> CGPoint { viewPoint(base, rotation: d.rotation) }
        for c in d.constraints where d.showRelations && c.kind != .length && c.kind != .radius {
            guard d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            if p.isCircle || c.kind == .coincident {
                let base = screen(p.isCircle ? p.start : p.vertex(c.vertex))
                let point = CGPoint(x:base.x+SketchStyle.Badge.offset,y:base.y-SketchStyle.Badge.offset)
                drawBadge(c.kind.symbol, at: toView(point), background: SketchStyle.Badge.background)
                continue
            }
            guard c.edge < p.edgeCount, p.isStraight(c.edge) else { continue }
            let a = screen(p.from(c.edge)), b = screen(p.to(c.edge))
            let mid = CGPoint(x: (a.x + b.x) / 2, y: (a.y + b.y) / 2)
            let len = max(1, hypot(b.x - a.x, b.y - a.y))
            let n = CGPoint(x: -(b.y - a.y) / len, y: (b.x - a.x) / len)
            drawBadge(c.kind.symbol, at: toView(CGPoint(x: mid.x - n.x * SketchStyle.Badge.offset,
                                                       y: mid.y - n.y * SketchStyle.Badge.offset)),
                      background: SketchStyle.Badge.background)
        }
        guard d.showDimensions else { return }
        let ink = SketchStyle.Dimension.color

        func inspecting(_ ci: Int, _ i: Int) -> Bool {
            d.picks.contains { $0.kind != .vertex && $0.contour == ci && $0.index == i }
        }

        let metrics = dimensionMetrics
        func dimension(_ text:String, _ ci:Int, _ i:Int, at base:CGPoint) {
            let p = d.profiles[ci]
            let key = DimensionKey.edge(ci,i,p.isCircle ? .radius : .length)
            let anchor = toView(screen(p.isCircle ? p.start : p.midpoint(i)))
            let extent = CGSize(width:metrics.width(text),height:metrics.height)
            let stored = d.labelPoint(key, from: anchor, canvas: bounds.size)
            let dragged = labelDrag?.mark.key == key ? labelDrag?.center : nil
            let baseView = toView(base)
            var target = dragged ?? stored ?? baseView
            func box(_ point:CGPoint) -> CGRect {
                CGRect(x:point.x-extent.width/2,y:point.y-extent.height/2,width:extent.width,height:extent.height)
            }
            if dragged == nil && stored == nil {
                for step in [0,1,-1,2,-2,3,-3] {
                    let q = CGPoint(x:baseView.x,y:baseView.y+CGFloat(step)*(extent.height+SketchStyle.Dimension.spacing))
                    if !marks.contains(where:{ $0.frame.intersects(box(q).insetBy(dx:-4,dy:-4)) }) {
                        target = q
                        break
                    }
                }
            }
            let rect = box(target)
            let drawing = DimensionDrawing()
            if p.isCircle {
                drawing.radial(anchor,radius:CGFloat(p.radius)*scale,label:rect)
            } else {
                drawing.linear(toView(screen(p.from(i))),toView(screen(p.to(i))),label:rect)
            }
            drawing.draw(in:ctx)
            let frame = drawBadge(text,at:target,background:SketchStyle.Dimension.backdrop,foreground:ink,
                                  fontSize:metrics.value,pad:SketchStyle.Dimension.padding,corner:SketchStyle.Dimension.cornerRadius,
                                  minimum:extent)
            marks.append(Mark(contour:ci,edge:i,key:key,anchor:anchor,frame:frame))
        }

        // Driving and free dimensions share the same placement and arrows.
        for c in d.constraints {
            guard d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            if inspecting(c.contour,c.edge) { continue }
            if c.kind == .radius, p.isCircle {
                guard let g = radiusDimensionGeometry(p) else { continue }
                dimension("R" + c.value.formatted(.number.precision(.fractionLength(0...2))), c.contour,c.edge,at:g.label)
            } else if c.kind == .length, c.edge < p.edgeCount, p.isStraight(c.edge) {
                guard let g = lengthDimensionGeometry(p, edge: c.edge) else { continue }
                dimension(c.value.formatted(.number.precision(.fractionLength(0...2))), c.contour,c.edge,at:g.label)
            }
        }

        // Free read-outs are not driving constraints. They appear for the
        // selected item, or for every item when "show all measurements" is on.
        // Driving dimensions above always remain visible.
        for (ci, p) in d.profiles.enumerated() {
            if p.isCircle {
                let selected = d.picks.contains(SketchPick(kind: .circle, contour: ci, index: 0))
                guard d.showAllMeasurements || selected else { continue }
                guard !inspecting(ci,0), d.dimensionValue(contour: ci, edge: 0) == nil,
                      let g = radiusDimensionGeometry(p) else { continue }
                dimension("R" + p.radius.formatted(.number.precision(.fractionLength(0...2))),ci,0,at:g.label)
            } else {
                for edge in p.chain.indices where p.isStraight(edge) {
                    let selected = d.picks.contains(SketchPick(kind: .edge, contour: ci, index: edge))
                    guard d.showAllMeasurements || selected else { continue }
                    guard !inspecting(ci,edge), d.dimensionValue(contour: ci, edge: edge) == nil,
                          let g = lengthDimensionGeometry(p, edge: edge) else { continue }
                    let value = p.from(edge).distance(to: p.to(edge))
                    dimension(value.formatted(.number.precision(.fractionLength(0...2))),ci,edge,at:g.label)
                }
            }
        }
        drawPointCoordinateBadges(d, metrics:metrics)
    }
}

enum ProfileTool: String, CaseIterable {
    case translate, trim, offset, rotate, mirror, linearPattern, circularPattern

    var title: String {
        switch self {
        case .translate: return "平移"
        case .trim: return "修剪"
        case .offset: return "偏移"
        case .rotate: return "旋转"
        case .mirror: return "镜像"
        case .linearPattern: return "线性阵列"
        case .circularPattern: return "环形阵列"
        }
    }
}

struct ProfileEdit: Equatable {
    let tool: ProfileTool
    var u = "0"
    var v = "0"
    var value = "90"
    var count = 4
    var total = false
    var count2 = 1
    var u2 = "0"
    var v2 = "20"
    var total2 = false
    var editingSecond = false
    var linked = true
    var pattern: SketchPattern?
    var trimPath: [SketchUV] = []
    var singleEdge = false
    var copyOriginal = false
    var trimPick: SketchPick?
    var hit: SketchUV?

    init(_ tool: ProfileTool) {
        self.tool = tool
        if tool == .offset { value = "2" }
        if tool == .linearPattern { u = "20" }
    }

    init(pattern p:SketchPattern) {
        self.init(p.circular ? .circularPattern : .linearPattern)
        pattern = p
        u = String(p.u); v = String(p.v)
        u2 = String(p.u2); v2 = String(p.v2)
        value = String(p.angle)
        count = p.count; count2 = p.count2
        total = p.total; total2 = p.total2
    }

    // The active direction owns the visible fields and the draggable gizmo.
    mutating func selectDirection(_ second:Bool) {
        guard second != editingSecond, tool == .linearPattern else { return }
        if second && count2 == 1 {
            count2 = 2
            if let x = Double(u), let y = Double(v), x != 0 || y != 0 {
                let divisor = total ? Double(count-1) : 1
                u2 = String(-y/divisor)
                v2 = String(x/divisor)
            }
        }
        (u,u2) = (u2,u)
        (v,v2) = (v2,v)
        (count,count2) = (count2,count)
        (total,total2) = (total2,total)
        editingSecond = second
    }

    var rotationCenter: SketchUV? {
        guard tool == .rotate, let x = Double(u), let y = Double(v),
              x.isFinite, y.isFinite else { return nil }
        return SketchUV(u:x,v:y)
    }

    static func singleTarget(_ draft: Draft) -> SketchPick? {
        guard draft.picks.count == 1, let pick = draft.picks.first, pick.kind != .vertex else { return nil }
        return pick
    }

    mutating func setSingle(_ single: Bool, draft: Draft) {
        guard single != singleEdge, let pick = Self.singleTarget(draft),
              let chain = Self.frame(draft,pick), let edge = Self.frame(draft,pick,single:true) else { return }
        // Preserve the visible side even when the chain has opposite winding.
        if chain.normal.u*edge.normal.u + chain.normal.v*edge.normal.v < 0, let distance = Double(value) {
            value = String(-distance)
        }
        singleEdge = single
    }

    mutating func setTotal(_ enabled: Bool) {
        guard enabled != total, count > 1 else { return }
        let gaps = Double(count-1)
        if tool == .linearPattern {
            if let x = Double(u) { u = String(enabled ? x*gaps : x/gaps) }
            if let y = Double(v) { v = String(enabled ? y*gaps : y/gaps) }
        } else if tool == .circularPattern, let a = Double(value) {
            if enabled {
                let full = abs(abs(a)*Double(count)-360) < 1e-9
                value = String(full ? (a < 0 ? -360.0 : 360.0) : a*gaps)
            } else {
                value = String(a / (abs(abs(a)-360) < 1e-9 ? Double(count) : gaps))
            }
        }
        total = enabled
    }

    func command(_ draft: Draft) -> SketchCommand? {
        if tool == .rotate && rotationCenter == nil { return nil }
        var cmd = SketchCommand(action:tool.rawValue, id:draft.id)
        if editingSecond {
            var canonical = self
            canonical.selectDirection(false)
            return canonical.command(draft)
        }
        if tool == .trim {
            guard draft.trimLimitation(edit:self) == nil else { return nil }
            if trimPath.count >= 2 { cmd.path = trimPath; return cmd }
            guard let pick = trimPick, let hit, pick.kind != .vertex else { return nil }
            cmd.contours = [pick.contour]
            cmd.edge = pick.kind == .circle ? 0 : pick.index
            cmd.u = hit.u
            cmd.v = hit.v
            return cmd
        }
        guard !draft.picks.isEmpty, let x = Double(u), let y = Double(v),
              let amount = Double(value), x.isFinite, y.isFinite, amount.isFinite else { return nil }
        if tool == .translate && !copyOriginal {
            if let shared = SharedSketchMotion.translation(draft,u:x,v:y) { return shared }
            guard draft.hasSpline else { return nil }
            return SketchMotion(draft).update(from:SketchUV(u:0,v:0),to:SketchUV(u:x,v:y),
                                              tolerance:0)?.command
        }
        if tool == .offset && singleEdge {
            guard let pick = Self.singleTarget(draft) else { return nil }
            cmd.action = "offsetEdge"
            cmd.edge = pick.kind == .circle ? 0 : pick.index
        }
        if tool == .linearPattern || tool == .circularPattern {
            cmd.total = total
            cmd.linked = linked
            cmd.patternId = pattern?.id
            if tool == .linearPattern && count2 > 1 {
                guard let a = Double(u2), let b = Double(v2), a.isFinite, b.isFinite else { return nil }
                cmd.count2 = count2
                cmd.u2 = a
                cmd.v2 = b
                cmd.total2 = total2
            }
        }
        if copyOriginal && (tool == .translate || tool == .rotate) {
            cmd.action = tool == .translate ? "linearPattern" : "circularPattern"
            cmd.count = 2
        }
        cmd.contours = pattern?.sources ?? Set(draft.picks.map { $0.contour }).sorted()
        cmd.u = x
        cmd.v = y
        cmd.value = amount
        if cmd.count == nil { cmd.count = count }
        return cmd
    }
}

// Screen layout is in unrotated canvas points. Pencil input goes through
// localPoint before hit testing, just like the dimensions and sketch edges.
private struct SketchHandles {
    enum Part { case u, v, free, angle, offset }
    let input: ProfileEdit
    let center: CGPoint
    let scale: CGFloat
    let normal: CGPoint
    var direction: CGPoint {
        let r = (Double(input.value) ?? 0) * .pi / 180
        return CGPoint(x:cos(r),y:-sin(r))
    }
    func point(_ vector: CGPoint, _ distance: CGFloat) -> CGPoint {
        CGPoint(x:center.x + vector.x*distance, y:center.y + vector.y*distance)
    }
    var knobs: [(Part,CGPoint)] {
        switch input.tool {
        case .translate, .linearPattern:
            return [(.free,center),(.u,CGPoint(x:center.x+64,y:center.y)),
                    (.v,CGPoint(x:center.x,y:center.y-64))]
        case .rotate, .circularPattern:
            return [(.angle,point(direction,62)),(.free,center)]
        case .offset:
            return [(.offset,point(normal,CGFloat(Double(input.value) ?? 0)*scale))]
        default: return []
        }
    }
    func hit(_ p:CGPoint) -> Part? {
        for (part,q) in knobs where hypot(q.x-p.x,q.y-p.y) <= 19 { return part }
        if input.tool == .rotate || input.tool == .circularPattern,
           abs(hypot(p.x-center.x,p.y-center.y)-62) < 11 { return .angle }
        return nil
    }
    func update(_ part:Part, from start:CGPoint, to tip:CGPoint) -> ProfileEdit {
        var next = input
        let x = (tip.x-start.x)/scale, y = (start.y-tip.y)/scale
        func number(_ n:Double) -> String { String((n*1000).rounded()/1000) }
        switch part {
        case .u, .v, .free:
            if part != .v { next.u = number((Double(input.u) ?? 0)+x) }
            if part != .u { next.v = number((Double(input.v) ?? 0)+y) }
        case .offset:
            let delta = normal.x*x - normal.y*y
            next.value = number((Double(input.value) ?? 0)+delta)
        case .angle:
            guard hypot(tip.x-center.x,tip.y-center.y)>8 else { return input }
            let a = atan2(center.y-start.y,start.x-center.x)
            let b = atan2(center.y-tip.y,tip.x-center.x)
            next.value = number((Double(input.value) ?? 0)+atan2(sin(b-a),cos(b-a))*180/Double.pi)
        }
        return next
    }

    func draw(_ ctx: CGContext, active: Part?) {
        ctx.saveGState()
        defer { ctx.restoreGState() }
        ctx.setLineCap(.round)
        func line(_ a:CGPoint,_ b:CGPoint,_ color:UIColor,_ width:CGFloat = SketchStyle.Line.guideWidth) {
            ctx.setStrokeColor(color.cgColor)
            ctx.setLineWidth(width)
            ctx.move(to:a); ctx.addLine(to:b); ctx.strokePath()
        }
        func disk(_ p:CGPoint,_ r:CGFloat,_ color:UIColor) {
            ctx.setFillColor(color.cgColor)
            ctx.fillEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
        }
        func arrow(_ p:CGPoint,_ d:CGPoint,_ color:UIColor) {
            for side:CGFloat in [-1,1] {
                line(p,CGPoint(x:p.x-9*d.x+side*6*d.y,y:p.y-9*d.y-side*6*d.x),color,SketchStyle.Line.previewWidth)
            }
        }
        if input.tool == .mirror {
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashTransform)
            let span = hypot(ctx.boundingBoxOfClipPath.width,ctx.boundingBoxOfClipPath.height)
                + hypot(center.x,center.y)
            line(point(direction,-span),point(direction,span),SketchStyle.Geometry.selected)
            disk(center,SketchStyle.Point.selectedVertexRadius,SketchStyle.Geometry.selected)
            ctx.setLineDash(phase:0,lengths:[])
        }
        for (part,q) in knobs {
            let color:UIColor = active == part ? SketchStyle.Geometry.selected : SketchStyle.Line.helper
            switch part {
            case .angle:
                ctx.setStrokeColor(color.withAlphaComponent(SketchStyle.Line.handleGuideAlpha).cgColor)
                ctx.setLineWidth(SketchStyle.Line.angleArcWidth)
                ctx.strokeEllipse(in:CGRect(x:center.x-62,y:center.y-62,width:124,height:124))
                line(center,q,color)
            case .offset:
                line(center,q,color.withAlphaComponent(0.7))
                let a = point(normal,-26), b = point(normal,26)
                let lo = CGPoint(x:q.x+a.x-center.x,y:q.y+a.y-center.y)
                let hi = CGPoint(x:q.x+b.x-center.x,y:q.y+b.y-center.y)
                line(lo,hi,color,SketchStyle.Line.previewWidth)
                arrow(lo,CGPoint(x:-normal.x,y:-normal.y),color)
                arrow(hi,normal,color)
            case .u, .v:
                let axis:UIColor = active == part ? SketchStyle.Geometry.selected
                    : (part == .u ? SketchStyle.Line.axisX : SketchStyle.Line.axisY)
                let dir = part == .u ? CGPoint(x:1,y:0) : CGPoint(x:0,y:-1)
                line(point(dir,10),q,axis,SketchStyle.Line.previewWidth)
                arrow(q,dir,axis)
                continue
            case .free: break
            }
            disk(q,SketchStyle.Point.transformRingRadius,SketchStyle.Point.ring)
            disk(q,SketchStyle.Point.transformRadius,color)
            if part == .free { disk(q,SketchStyle.Point.vertexRadius,SketchStyle.Point.ring) }
        }
    }
}

extension Draft {
    /// Explicit user-facing reason when a trim target cannot be trimmed. Menu
    /// buttons pass a specific contour (or nil to inspect current picks).
    func trimLimitation(contour: Int? = nil) -> String? {
        let targets: [Int]
        if let contour {
            guard profiles.indices.contains(contour) else { return nil }
            targets = [contour]
        } else {
            var seen = Set<Int>()
            targets = picks.map(\.contour).filter { profiles.indices.contains($0) && seen.insert($0).inserted }.sorted()
        }
        for ci in targets {
            let p = profiles[ci]
            if p.ellipse != nil { return "椭圆暂不支持修剪，请编辑轴手柄或重绘" }
            if p.chain.indices.contains(where: { p.isSpline($0) }) {
                return "样条暂不支持修剪，请调整控制点或重绘"
            }
        }
        return nil
    }

    func trimLimitation(edit: ProfileEdit) -> String? {
        guard edit.tool == .trim else { return nil }
        if edit.trimPath.count < 2 {
            if let pick = edit.trimPick { return trimLimitation(contour:pick.contour) }
            return trimLimitation(contour:nil)
        }
        func pointSegmentDistance(_ p: SketchUV, _ a: SketchUV, _ b: SketchUV) -> Double {
            let dx = b.u - a.u, dy = b.v - a.v
            let len2 = dx*dx + dy*dy
            if len2 <= 1e-18 { return p.distance(to:a) }
            let t = max(0, min(1, ((p.u - a.u)*dx + (p.v - a.v)*dy) / len2))
            return p.distance(to:SketchUV(u:a.u + t*dx, v:a.v + t*dy))
        }
        func cross(_ o: SketchUV, _ u: SketchUV, _ v: SketchUV) -> Double {
            (u.u - o.u)*(v.v - o.v) - (u.v - o.v)*(v.u - o.u)
        }
        func intersects(_ a: SketchUV, _ b: SketchUV, _ c: SketchUV, _ d: SketchUV) -> Bool {
            let d1 = cross(c,d,a), d2 = cross(c,d,b), d3 = cross(a,b,c), d4 = cross(a,b,d)
            return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
                   ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))
        }
        func segmentDistance(_ a: SketchUV, _ b: SketchUV, _ c: SketchUV, _ d: SketchUV) -> Double {
            if intersects(a, b, c, d) { return 0 }
            return min(pointSegmentDistance(a, c, d), pointSegmentDistance(b, c, d),
                       pointSegmentDistance(c, a, b), pointSegmentDistance(d, a, b))
        }
        let path = edit.trimPath
        let pathMinU = path.map(\.u).min() ?? 0, pathMaxU = path.map(\.u).max() ?? 0
        let pathMinV = path.map(\.v).min() ?? 0, pathMaxV = path.map(\.v).max() ?? 0
        for ci in profiles.indices {
            guard let reason = trimLimitation(contour:ci) else { continue }
            let p = profiles[ci]
            var samples = p.displayPoints(pointsPerMM:2)
            if p.closed, let first = samples.first { samples.append(first) }
            guard samples.count >= 2 else { continue }
            let minU = samples.map(\.u).min() ?? 0, maxU = samples.map(\.u).max() ?? 0
            let minV = samples.map(\.v).min() ?? 0, maxV = samples.map(\.v).max() ?? 0
            if maxU + 2 < pathMinU || minU - 2 > pathMaxU || maxV + 2 < pathMinV || minV - 2 > pathMaxV { continue }
            var touches = false
            for (pa, pb) in zip(path, path.dropFirst()) where !touches {
                for (sa, sb) in zip(samples, samples.dropFirst()) {
                    if segmentDistance(pa, pb, sa, sb) <= 2.0 { touches = true; break }
                }
            }
            if touches { return reason }
        }
        return nil
    }
}

extension ProfileEdit {
    static func frame(_ draft:Draft, _ pick:SketchPick, single:Bool = false) -> rad_tool_frame? {
        guard draft.profiles.indices.contains(pick.contour), pick.index >= 0 else { return nil }
        var source = Draft()
        let profile = draft.profiles[pick.contour]
        if pick.kind == .edge, profile.chain.indices.contains(pick.index),
           profile.isSpline(pick.index) { return nil }
        var edge = pick.kind == .edge ? pick.index : 0
        if single && !profile.isCircle {
            guard pick.kind == .edge, profile.chain.indices.contains(edge) else { return nil }
            var segment = profile.chain[edge]
            segment.restart = nil
            source.profiles = [SketchProfile(start:profile.from(edge),chain:[segment])]
            edge = 0
        } else {
            source.profiles = [profile]
        }
        let (profiles,segments) = SharedSelection.geometry(source)
        var p = profiles[0]
        var result = rad_tool_frame()
        guard rad_tool_frame_v1(&p,segments,UInt32(segments.count),UInt32(edge),&result) == 1 else { return nil }
        return result
    }

    mutating func chooseAxis(_ draft:Draft, _ pick:SketchPick) -> Bool {
        guard tool == .mirror, pick.kind == .edge, let frame = Self.frame(draft,pick),
              frame.straight != 0 else { return false }
        u = String(frame.anchor.u)
        v = String(frame.anchor.v)
        value = String(frame.angle_degrees)
        return true
    }

    fileprivate func handles(_ draft:Draft, scale:CGFloat, project:(SketchUV)->CGPoint) -> SketchHandles? {
        let source = pattern?.sources.first.map { SketchPick(kind:.edge,contour:$0,index:0) }
        guard tool != .trim, let selected = source ?? draft.picks.last,
              let frame = Self.frame(draft,selected,single:singleEdge),
              let x = Double(u), let y = Double(v), let amount = Double(value),
              x.isFinite, y.isFinite, amount.isFinite else { return nil }
        var anchor = SketchUV(u:x,v:y)
        switch tool {
        case .translate, .linearPattern, .offset:
            let p = draft.profiles[selected.contour]
            var base = SketchUV(u:frame.anchor.u,v:frame.anchor.v)
            if selected.kind == .vertex, selected.index < p.vertexCount { base = p.vertex(selected.index) }
            if (p.isCircle || p.ellipse != nil) && tool != .offset { base = p.start }
            anchor = tool == .offset ? base : SketchUV(u:base.u+x,v:base.v+y)
        default: break
        }
        return SketchHandles(input:self,center:project(anchor),scale:scale,
                             normal:CGPoint(x:frame.normal.u,y:-frame.normal.v))
    }
}

extension Draft {
    func canvasAnchor(_ size: CGSize, tool: ProfileEdit? = nil, point: SketchUV? = nil) -> CGPoint {
        let k = max(0.001,min(size.width,size.height)/120*scale)
        let pivot = CGPoint(x:size.width/2+offset.width,y:size.height/2+offset.height)
        func local(_ p:SketchUV) -> CGPoint {
            CGPoint(x:pivot.x+(p.u-center.x)*k,y:pivot.y-(p.v-center.y)*k)
        }
        let layout = tool?.handles(self,scale:k,project:local)
        let hit = tool?.trimPath.last ?? tool?.hit
        if tool?.tool == .trim && hit == nil { return CGPoint(x:size.width/2,y:size.height/2) }
        // Keep the whole rotation ring clear as its angle changes.
        let arrow = tool?.tool == .offset ? layout?.knobs.first?.1 : nil
        let p = arrow ?? layout?.center ?? local(point ?? hit ?? SketchUV(u:0,v:0))
        let x = p.x-pivot.x, y = p.y-pivot.y
        return CGPoint(x:pivot.x+x*cos(rotation)-y*sin(rotation),y:pivot.y+x*sin(rotation)+y*cos(rotation))
    }
}

// Exercise the same view-space arbitration as Pencil input in --verify-ui-flow.
extension SketchSurface {
    static func verifySplineTargets(_ draft: Draft, contour: Int) -> Bool {
        let view = SketchSurface(frame: CGRect(x: 0, y: 0, width: 900, height: 600))
        var source = draft
        source.rotation = 0.47
        source.offset = CGSize(width: 31, height: -23)
        let edge = SketchPick(kind: .edge, contour: contour, index: 0)
        guard source.picks.isEmpty else { return false }
        view.model = .constant(source)
        let profile = source.profiles[contour]
        let points = profile.splineFullPoints(0)
        guard points.count == 4 else { return false }
        // A shallow arch with a lift-off hook must stay above its chord and
        // progress forward, even when the two endpoint samples are noisy.
        let arch = [SketchUV(u: 0,v: 0), SketchUV(u: -0.4,v: -0.2),
                    SketchUV(u: 5,v: 3), SketchUV(u: 10,v: 4), SketchUV(u: 15,v: 3),
                    SketchUV(u: 20.4,v: -0.2), SketchUV(u: 20,v: 0)]
        let curve = splineCurveSamples([arch.first!, arch.last!], handles: firstFitHandles(arch), kind: .fit)
        guard curve.count > 2, abs(curve[curve.count/2].v - 4) < 0.6,
              curve.allSatisfy({ $0.v >= -1e-8 }),
              zip(curve, curve.dropFirst()).allSatisfy({ $0.u < $1.u }) else { return false }
        // Render a small patch at each unselected interior point. Compare
        // its centre with a reference pixel in the same colour space.
        for point in points.dropFirst().dropLast() {
            let p = view.screenPointForVertex(point.point)
            guard let ctx = CGContext(data: nil, width: 12, height: 12, bitsPerComponent: 8,
                                      bytesPerRow: 48, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue),
                  let data = ctx.data else { return false }
            UIGraphicsPushContext(ctx)
            ctx.saveGState()
            ctx.translateBy(x: 6 - p.x, y: 6 - p.y)
            view.draw(view.bounds)
            ctx.restoreGState()
            ctx.setFillColor(SketchStyle.Geometry.color(for: source.definitionState).cgColor)
            ctx.fill(CGRect(x: 0, y: 0, width: 1, height: 1))
            UIGraphicsPopContext()
            let pixels = data.assumingMemoryBound(to: UInt32.self)
            guard pixels[5 * 12 + 6] == pixels[11 * 12] else { return false }
        }
        func hover(_ point: SketchUV) -> SplineDrag? {
            view.splineEditTarget(at: view.screenPointForVertex(point.point), includeHidden: true)
        }
        for i in points.indices {
            let label = (i == 0 || i == 3) ? "端点" : (profile.usesSplineHandles(0) ? "拟合点" : "控制点")
            guard let target = hover(points[i]), view.splineLabel(target) == label else { return false }
        }
        if let handles = profile.chain[0].splineHandles, profile.usesSplineHandles(0) {
            for i in 1...2 {
                let slot = i * 2 + 1
                let knot = points[i]
                let arm = handles[slot]
                let r = knot.distance(to: arm)
                guard let handle = hover(arm), view.splineLabel(handle) == "切线手柄",
                      let aligned = alignedArm(at: knot, opposite: handles[slot-1], length: r),
                      arm.distance(to: aligned) < 1e-7, view.alignedFit(handle) == nil else { return false }
                for active in [slot-1, slot] {
                    let other = active ^ 1
                    let length = handles[other].distance(to: knot)
                    let tip = SketchUV(u: knot.u + 3, v: knot.v + 4)
                    var pair = handles
                    guard moveFitArm(&pair, slot: active, knot: knot, to: tip),
                          pair[active] == tip,
                          abs(pair[other].u - knot.u + 0.6 * length) < 1e-7,
                          abs(pair[other].v - knot.v + 0.8 * length) < 1e-7,
                          handles.indices.allSatisfy({ $0 / 2 == i || pair[$0] == handles[$0] }),
                          !moveFitArm(&pair, slot: active, knot: knot, to: knot) else { return false }
                }
                var bent = source
                var moved = handles
                moved[slot] = SketchUV(u: knot.u - (arm.v-knot.v), v: knot.v + (arm.u-knot.u))
                guard var custom = FitSolution(points, handles),
                      moveFitArm(&moved, slot: slot, knot: knot, to: moved[slot]) else { return false }
                custom.pins[i] = 1
                custom.arms = moved
                guard custom.run(points) else { return false }
                bent.profiles[contour].chain[0].splineHandles = custom.arms
                view.model = .constant(bent)
                for location in [knot, moved[slot]] {
                    guard let target = hover(location), let restored = view.alignedFit(target),
                          let result = restored.profiles[contour].chain[0].splineHandles,
                          result[slot].distance(to: arm) < 1e-7,
                          handles.indices.allSatisfy({ result[$0].distance(to: handles[$0]) < 1e-7 }) else { return false }
                }
                view.model = .constant(source)
            }
        }
        guard view.d.picks.isEmpty else { return false }
        func hit(_ uv: SketchUV) -> SplineEditTarget? {
            view.cancel()
            view.beginSpline(at: view.screenPointForVertex(uv.point))
            return view.splineDrag?.target
        }
        for i in [0, 3] {
            guard hit(points[i]) == nil, view.splineExtension?.pick == edge,
                  view.splineExtension?.atEnd == (i == 3) else { return false }
        }
        guard hit(SketchUV(u: -45, v: -38)) == nil, view.splineExtension == nil else { return false }
        source.picks = [edge]
        view.model = .constant(source)
        let samples = profile.splineSamples(edge: 0, steps: 128)
        let cursor = view.screenPointForVertex(samples[samples.count/2].point)
        guard var inserted = view.insertingPoint(at: cursor), let added = inserted.splinePoint,
              inserted.profiles[contour].splineFullPoints(0).count == 5,
              inserted.removeSplinePoint(added),
              inserted.profiles[contour].splineFullPoints(0) == points else { return false }
        var changes: [SketchCommand] = []
        view.onMove = { changes.append($0) }
        for i in [0, 3] {
            let down = view.screenPointForVertex(points[i].point)
            guard hit(points[i]) != nil, view.splineExtension == nil else { return false }
            view.updateSplineDrag(to: down, finish: true)
            guard changes.isEmpty, hit(points[i]) != nil else { return false }
            let destination = CGPoint(x: down.x + 48, y: down.y - 36)
            view.updateSplineDrag(to: destination, finish: false)
            guard changes.isEmpty else { return false }
            view.cancel()
            guard changes.isEmpty, hit(points[i]) != nil else { return false }
            view.updateSplineDrag(to: destination, finish: true)
            guard changes.count == 1, changes[0].action == "reshape",
                  let moved = changes[0].profiles?[contour] else { return false }
            let after = moved.splineFullPoints(0)
            guard after.count == points.count, after[i] != points[i],
                  points.indices.allSatisfy({ $0 == i || after[$0] == points[$0] }) else { return false }
            if profile.usesSplineHandles(0) {
                guard let arms = moved.chain[0].splineHandles, let auto = FitSolution(after, arms),
                      auto.pins.allSatisfy({ $0 == 0 }) else { return false }
            }
            changes.removeAll()
        }
        var trimmed = source
        guard trimmed.removeSplinePoint(1),
              trimmed.profiles[contour].splineFullPoints(0) == [points[0], points[2], points[3]],
              !profile.usesSplineHandles(0) || trimmed.profiles[contour].chain[0].splineHandles?.count == 6
        else { return false }
        for i in 1...2 {
            if profile.usesSplineHandles(0) {
                guard case let .knot(_, _, index)? = hit(points[i]), index == i,
                      let handles = profile.chain[0].splineHandles else { return false }
                for slot in (2*i)...(2*i+1) {
                    guard case let .handle(_, _, knot, outgoing)? = hit(handles[slot]),
                          knot == i, outgoing == (slot % 2 == 1) else { return false }
                }
            } else {
                guard case let .control(_, _, index)? = hit(points[i]), index == i else { return false }
            }
        }
        return true
    }

    /// Checks the view-only entry state used after tapping a sketch plane:
    /// the origin is centred without discarding the pan/zoom reset, and the
    /// view-realign affordance only reports genuinely rotated canvases.
    static func verifySketchEntryView() -> Bool {
        var draft = Draft()
        draft.outline = [CGPoint(x: -20, y: -10), CGPoint(x: 100, y: 60)]
        draft.center = CGPoint(x: 30, y: 20)
        draft.offset = CGSize(width: 12, height: -8)
        draft.rotation = 0.4
        draft.centerOnSketchOrigin()
        guard draft.center == .zero, draft.offset == .zero, draft.rotation == 0,
              abs(draft.scale - 88.0 / 200.0) < 1e-9 else { return false }

        var blank = Draft()
        blank.center = CGPoint(x: 30, y: 20)
        blank.centerOnSketchOrigin()
        guard blank.center == .zero, blank.scale == 1 else { return false }

        var view = draft
        view.rotation = .pi / 2
        guard view.isViewRotated,
              abs(view.normalizedViewRotation - .pi / 2) < 1e-9 else { return false }
        let scale = view.scale, center = view.center, offset = view.offset
        view.realignView()
        guard view.rotation == 0, view.scale == scale, view.center == center,
              view.offset == offset, !view.isViewRotated else { return false }
        view.rotation = 2 * .pi
        guard !view.isViewRotated else { return false }
        view.rotation = -3 * .pi / 2
        guard abs(view.normalizedViewRotation - .pi / 2) < 1e-9 else { return false }

        // The plane-turn transition lands on a centred, screen-aligned
        // rectangle independent of the source's winding or starting corner.
        let area = CGSize(width: 800, height: 600)
        let quad = [CGPoint(x: 120, y: 90), CGPoint(x: 620, y: 180),
                    CGPoint(x: 560, y: 520), CGPoint(x: 80, y: 470)]
        let aligned = SketchPlaneEntryAnimation.screenTarget(from: quad, size: area)
        let xs = aligned.map(\.x), ys = aligned.map(\.y)
        guard aligned.count == 4,
              aligned.allSatisfy({ $0.x >= 0 && $0.x <= area.width && $0.y >= 0 && $0.y <= area.height }),
              abs(xs.max()! - xs.min()! - 396) < 1e-9,
              abs(ys.max()! - ys.min()! - 396) < 1e-9,
              abs((xs.max()! + xs.min()!) / 2 - area.width / 2) < 1e-9,
              abs((ys.max()! + ys.min()!) / 2 - area.height / 2) < 1e-9 else { return false }
        let wide = SketchPlaneEntryAnimation.screenTarget(from: quad, size: area, aspect: 2)
        let wx = wide.map(\.x).max()! - wide.map(\.x).min()!
        let wy = wide.map(\.y).max()! - wide.map(\.y).min()!
        guard abs(wx / wy - 2) < 1e-9 else { return false }
        guard SketchPlaneEntryAnimation.screenTarget(from: aligned, size: area) == aligned else { return false }
        guard SketchPlaneEntryAnimation.totalDuration > 0.5 else { return false }
        return true
    }
}
