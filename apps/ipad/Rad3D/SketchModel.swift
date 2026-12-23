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
// Both modes start with a freehand stroke. A stroke is turned into a sequence
// of on-curve fit knots with tangent-derived handles. In fit mode every knot
// stays editable; in control mode the first extension discards the preliminary
// fit shape and regenerates the whole spline as an N-degree Bezier whose
// interior control points are the previous stroke endpoints.

func splineUnitVector(_ v: SketchUV) -> SketchUV {
    let length = hypot(v.u, v.v)
    return length > 1e-12 ? SketchUV(u: v.u / length, v: v.v / length) : SketchUV(u: 1, v: 0)
}

func splineTangent(_ points: [SketchUV], atStart: Bool) -> SketchUV {
    guard points.count >= 2, let anchor = atStart ? points.first : points.last else {
        return SketchUV(u: 1, v: 0)
    }
    var total = 0.0
    for i in 1..<points.count { total += points[i].distance(to: points[i - 1]) }
    let target = min(max(total * 0.22, 0.2), 6.0)
    var accumulated = 0.0
    var far = atStart ? points.last! : points.first!
    if atStart {
        for i in 1..<points.count {
            accumulated += points[i].distance(to: points[i - 1])
            if accumulated >= target { far = points[i]; break }
        }
    } else {
        for i in stride(from: points.count - 2, through: 0, by: -1) {
            accumulated += points[i].distance(to: points[i + 1])
            if accumulated >= target { far = points[i]; break }
        }
    }
    var direction = atStart
        ? SketchUV(u: far.u - anchor.u, v: far.v - anchor.v)
        : SketchUV(u: anchor.u - far.u, v: anchor.v - far.v)
    if hypot(direction.u, direction.v) < 1e-9 {
        let other = atStart ? points.last! : points.first!
        direction = atStart
            ? SketchUV(u: other.u - anchor.u, v: other.v - anchor.v)
            : SketchUV(u: anchor.u - other.u, v: anchor.v - other.v)
    }
    return splineUnitVector(direction)
}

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

func fitStrokeGeometry(_ stroke: [SketchUV], maxSpans: Int)
    -> (knots: [SketchUV], tangents: [SketchUV])? {
    guard stroke.count >= 2 else { return nil }
    var length = 0.0
    for i in 1..<stroke.count { length += stroke[i].distance(to: stroke[i - 1]) }
    guard length > 1e-5, maxSpans >= 1 else { return nil }
    let spans = min(maxSpans, max(1, min(8, Int((length / 8.0).rounded()))))
    let knots = resampleSplineStroke(stroke, spans: spans)
    guard knots.count >= 2 else { return nil }
    var tangents: [SketchUV] = []
    for i in knots.indices {
        if i == 0 {
            tangents.append(splineTangent(stroke, atStart: true))
        } else if i == knots.count - 1 {
            tangents.append(splineTangent(stroke, atStart: false))
        } else {
            tangents.append(splineUnitVector(
                SketchUV(u: knots[i + 1].u - knots[i - 1].u,
                         v: knots[i + 1].v - knots[i - 1].v)))
        }
    }
    return (knots, tangents)
}

func fitHandles(knots: [SketchUV], tangents: [SketchUV]) -> [SketchUV] {
    let count = knots.count
    var handles = [SketchUV](repeating: SketchUV(u: 0, v: 0), count: count * 2)
    for i in 0..<count {
        let before = i > 0 ? knots[i].distance(to: knots[i - 1]) : 0
        let after = i + 1 < count ? knots[i].distance(to: knots[i + 1]) : 0
        handles[2 * i] = i == 0 ? knots[i] : SketchUV(
            u: knots[i].u - tangents[i].u * before / 3,
            v: knots[i].v - tangents[i].v * before / 3)
        handles[2 * i + 1] = i == count - 1 ? knots[i] : SketchUV(
            u: knots[i].u + tangents[i].u * after / 3,
            v: knots[i].v + tangents[i].v * after / 3)
    }
    return handles
}

func extendFitSpline(existing: [SketchUV], handles: [SketchUV], stroke: [SketchUV])
    -> (full: [SketchUV], handles: [SketchUV])? {
    guard existing.count >= 2, handles.count == existing.count * 2,
          existing.count < 65, let geometry = fitStrokeGeometry(
            stroke, maxSpans: max(1, min(8, 66 - existing.count))) else { return nil }
    let knots = geometry.knots
    let tangents = geometry.tangents
    guard knots.count >= 2 else { return nil }
    var full = existing
    var resultHandles = handles
    let startTangent = tangents[0]
    let firstChord = knots[0].distance(to: knots[1])
    let oldEnd = full.last!
    resultHandles[2 * (full.count - 1) + 1] = SketchUV(
        u: oldEnd.u + startTangent.u * firstChord / 3,
        v: oldEnd.v + startTangent.v * firstChord / 3)
    for j in 1..<knots.count {
        let knot = knots[j]
        let tangent = tangents[j]
        let previous = knots[j - 1]
        let previousChord = knot.distance(to: previous)
        let isLast = j == knots.count - 1
        let incoming = SketchUV(u: knot.u - tangent.u * previousChord / 3,
                                v: knot.v - tangent.v * previousChord / 3)
        var outgoing = knot
        if !isLast {
            let nextChord = knot.distance(to: knots[j + 1])
            outgoing = SketchUV(u: knot.u + tangent.u * nextChord / 3,
                                v: knot.v + tangent.v * nextChord / 3)
        }
        full.append(knot)
        resultHandles.append(incoming)
        resultHandles.append(outgoing)
    }
    return (full, resultHandles)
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
                guard let extended = extendFitSpline(existing: full, handles: handles, stroke: uv) else {
                    return nil
                }
                full = extended.full
                handles = extended.handles
                segment.splineKind = SketchSplineMode.fit.rawValue
            case .control:
                if preliminaryHandles {
                    // The preliminary fit-like AB curve is replaced by the
                    // quadratic Bezier A-B-C (B is now an external control point).
                    let control = [full.first!, full.last!, newEnd]
                    full = control
                    handles = []
                } else {
                    guard full.count < 25 else { return nil }
                    full.append(newEnd)
                }
                segment.splineKind = SketchSplineMode.control.rawValue
            }
            segment.spline = Array(full.dropFirst().dropLast())
            segment.splineHandles = handles
            segment.end = full.last!
            profile.start = atEnd ? originalStart : full.first!
            profile.chain[target.index] = segment
            profiles[target.contour] = profile
            return target
        }
        guard let geometry = fitStrokeGeometry(stroke, maxSpans: 8),
              geometry.knots.count >= 2 else { return nil }
        let handles = fitHandles(knots: geometry.knots, tangents: geometry.tangents)
        var profile = SketchProfile(start: geometry.knots.first!)
        var segment = SketchSegment(end: geometry.knots.last!)
        segment.spline = Array(geometry.knots.dropFirst().dropLast())
        segment.splineKind = mode.rawValue
        segment.splineHandles = handles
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
// Hermite chain through knots, .control = N-degree Bezier control polygon
// (a two-point control spline with handles is a preliminary Hermite curve).
func splineCurveSamples(_ points: [SketchUV], handles: [SketchUV] = [],
                        kind: SketchSplineMode? = nil, steps: Int = 24) -> [SketchUV] {
    guard points.count >= 2 else { return points }
    let kindCode: Int32 = kind == .fit ? 1 : kind == .control ? 2 : 0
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

    var isCircle: Bool { radius > 1e-9 }
    var edgeCount: Int { isCircle ? 1 : chain.count }
    var vertexCount: Int { isCircle ? 1 : (closed ? chain.count : chain.count + 1) }
    var closed: Bool {
        if isCircle { return radius > 0 }
        guard !chain.isEmpty, chain.allSatisfy({ $0.restart == nil }) else { return false }
        guard chain.count >= 2 || chain[0].spline?.isEmpty == false || chain[0].splineKind != nil else { return false }
        return (chain.last?.end ?? start).distance(to: start) <= 1e-7
    }
    var end: SketchUV { isCircle ? start : (chain.last?.end ?? start) }
    var isEmpty: Bool { !isCircle && chain.isEmpty }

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
        return SketchSplineMode(rawValue: raw)
    }
    func isLegacySpline(_ index: Int) -> Bool {
        !isCircle && chain[index].splineKind == nil && chain[index].spline?.isEmpty == false
    }
    func isSpline(_ index: Int) -> Bool {
        !isCircle && (chain[index].spline?.isEmpty == false || chain[index].splineKind != nil)
    }
    // Fit splines are editable through knots and handles. A control spline is
    // a Bezier control polygon once it has three or more control points; the
    // very first two-point control stroke keeps preliminary tangent handles.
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
    func isStraight(_ index: Int) -> Bool {
        !isCircle && chain[index].through == nil && chain[index].restart == nil && !isSpline(index)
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
                                  kind: splineMode(edge: edge), steps: steps)
    }

    // Bound projected chord error to 0.12 pt. Use the same polyline for
    // the world overlay and its hit test, independent of document geometry.
    func displayPoints(pointsPerMM: Double) -> [SketchUV] {
        func steps(_ radius: Double, _ sweep: Double) -> Int {
            let r = max(1, radius * pointsPerMM)
            let angle = 2 * acos(1 - 0.12 / r)
            return Int(min(2048, max(8, ceil(abs(sweep) / angle))))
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
    case horizontal, vertical, length, parallel, perpendicular
    case equalLength = "equal_length"
    case concentric, tangent, angle, radius, coincident

    var label: String {
        switch self {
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
        [.horizontal, .vertical, .coincident, .equalLength, .parallel, .perpendicular, .concentric, .tangent]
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
    for (ci, profile) in profiles.enumerated() where profile.closed {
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

struct Draft: Equatable {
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
    var picks: [SketchPick] = []
    var activeContour: Int?
    var snap = true
    var showDimensions = true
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
        if let index = planeIndex {
            self.planeIndex = index
            support = .zero
        } else {
            adoptSupport(snapshot.support, plane: snapshot.plane)
        }
        activeContour = profiles.indices.last(where: { !profiles[$0].closed && !isInstance($0) })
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

    mutating func fitToContent() {
        var points: [SketchUV] = []
        for profile in profiles { points.append(contentsOf: profile.samplePoints) }
        if let lowU = points.map(\.u).min(), let highU = points.map(\.u).max(),
           let lowV = points.map(\.v).min(), let highV = points.map(\.v).max() {
            center = CGPoint(x: (lowU + highU) / 2, y: (lowV + highV) / 2)
            scale = min(10, 88 / max(1, max(highU - lowU, highV - lowV)))
        } else if let lowX = outline.map(\.x).min(), let highX = outline.map(\.x).max(),
                  let lowY = outline.map(\.y).min(), let highY = outline.map(\.y).max() {
            center = CGPoint(x: (lowX + highX) / 2, y: (lowY + highY) / 2)
            scale = min(10, 88 / max(1, max(highX - lowX, highY - lowY)))
        }
    }

    var isEmpty: Bool { profiles.isEmpty }
    var hasSpline: Bool {
        profiles.contains { $0.chain.contains { $0.spline?.isEmpty == false || $0.splineKind != nil } }
    }
    var canStartPattern: Bool {
        !paused && id != 0 && !isEmpty && !picks.isEmpty &&
            picks.allSatisfy { profiles.indices.contains($0.contour) }
    }
    var ready: Bool { !profiles.isEmpty && profiles.allSatisfy(\.closed) }
    var openProfiles: Int { profiles.filter { !$0.closed }.count }
    var planeLabel: String { ["XY", "XZ", "YZ", "面"][Int(min(max(planeIndex, 0), 3))] }
    var nextConstraintID: Int32 { (constraints.map(\.id).max() ?? 0) + 1 }

    mutating func apply(_ snapshot: SketchSnapshot) {
        id = snapshot.id
        name = snapshot.name
        plane = snapshot.plane
        profiles = snapshot.profiles
        constraints = snapshot.constraints
        patterns = snapshot.patterns ?? []
        parents = snapshot.parents
        adoptSupport(snapshot.support, plane: snapshot.plane)
        picks = picks.filter { pick in
            guard pick.contour < profiles.count else { return false }
            let p = profiles[pick.contour]
            switch pick.kind {
            case .vertex: return pick.index < p.vertexCount
            case .edge: return pick.index < p.edgeCount
            case .circle: return p.isCircle
            }
        }
        if let activeContour, activeContour < profiles.count, !isInstance(activeContour), !profiles[activeContour].closed {
            self.activeContour = activeContour
        } else {
            activeContour = profiles.indices.last(where: { !profiles[$0].closed && !isInstance($0) })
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
        if let current = activeContour, current < profiles.count, !isInstance(current), !profiles[current].closed,
           profiles[current].end.distance(to: a) <= 1e-7 {
            index = current
        } else if let current = profiles.indices.last(where: { !profiles[$0].closed && !isInstance($0) && profiles[$0].end.distance(to: a) <= 1e-7 }) {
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
           !profiles[current].closed, profiles[current].end.distance(to: a) <= 1e-7 {
            index = current
        } else if let current = profiles.indices.last(where: {
            !profiles[$0].closed && !isInstance($0) && profiles[$0].end.distance(to: a) <= 1e-7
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
        case .equalLength, .parallel, .perpendicular:
            return picks.count == 2 && straight(picks[0]) && straight(picks[1]) &&
                !(picks[0].contour == picks[1].contour && picks[0].index == picks[1].index)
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
        case .equalLength, .parallel, .perpendicular:
            let a = picks[0], b = picks[1]
            c.contour = a.contour; c.edge = a.index
            c.contourB = b.contour; c.edgeB = b.index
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
        guard let p = valid(pick.contour) else { return nil }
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
    var onBlank: (() -> Void)?
    var onToolTap: ((SketchPick?, SketchUV) -> Void)?
    var toolActive = false
    var toolInput: ProfileEdit?
    var onHandle: ((ProfileEdit) -> Void)?
    var splineMode = false
    var onSplineStroke: (([SketchUV], SketchPick?, Bool) -> Void)?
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
        view.onBlank = onBlank
        view.onToolTap = onToolTap
        view.toolActive = toolActive
        view.toolInput = toolInput
        view.onHandle = onHandle
        view.splineMode = splineMode
        view.onSplineStroke = onSplineStroke
        let state = draft.paused ? "区域选择" : splineMode ? "样条绘制" : "编辑中"
        view.accessibilityValue = "\(draft.name)，\(draft.profiles.count) 个轮廓，\(state)"
        view.setNeedsDisplay()
    }
}

final class SketchSurface: UIView, UIPencilInteractionDelegate, UIGestureRecognizerDelegate {
    var model: Binding<Draft>?
    var preview: SketchSnapshot?
    var shortcut: ((Bool) -> Void)?
    var onStroke: ((Draft) -> Void)?
    var onDimensionTap: ((Int, Int) -> Void)?
    var moving: Binding<Draft?>?
    var onMove: ((SketchCommand) -> Void)?
    var editing = false
    var revision: UInt64 = 0
    var selectedRegion: Int?
    var onRegionTap: ((Int?) -> Void)?
    var onBlank: (() -> Void)?
    var onToolTap: ((SketchPick?, SketchUV) -> Void)?
    var toolActive = false
    var toolInput: ProfileEdit?
    var onHandle: ((ProfileEdit) -> Void)?
    var splineMode = false
    var onSplineStroke: (([SketchUV], SketchPick?, Bool) -> Void)?
    private var sharedEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-drag")
    private var sharedHitEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-hit")
    private struct Drag {
        let source: Draft
        let edge: EdgeMeasurements
        let origin: SketchUV
        let resize: Bool
        let motion: SketchMotionDriver?
        var shared: SharedDrag? = nil
    }
    private enum SplineEditTarget {
        case knot(contour: Int, edge: Int, index: Int)
        case handle(contour: Int, edge: Int, index: Int, isOut: Bool)
        case control(contour: Int, edge: Int, index: Int)
    }
    private struct SplineDrag {
        let source: Draft
        let target: SplineEditTarget
        let origin: SketchUV
    }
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
                    halo.path = CGPath(ellipseIn: CGRect(x: -16, y: -16, width: 32, height: 32), transform: nil)
                    halo.position = screenPointForVertex(dragSnap.target.point)
                    halo.fillColor = UIColor.clear.cgColor
                    halo.strokeColor = UIColor.systemGreen.cgColor
                    halo.lineWidth = 3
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

    // Inverse of both the y flip and the canvas rotation.
    private func localPoint(_ p: CGPoint) -> CGPoint {
        let dx = p.x - pivot.x, dy = p.y - pivot.y
        let c = CGFloat(cos(-d.rotation)), s = CGFloat(sin(-d.rotation))
        return CGPoint(x: pivot.x + dx * c - dy * s, y: pivot.y + dx * s + dy * c)
    }
    // Keep the visible grid and both ends of a new line on one 1–2–5 scale.
    private var gridStep: CGFloat {
        let minimum = 14 / scale
        let decade = pow(CGFloat(10), floor(log10(minimum)))
        return [1, 2, 5, 10].map { CGFloat($0) * decade }.first { $0 >= minimum } ?? decade * 10
    }

    private func world(_ p: CGPoint, snap: Bool = true) -> CGPoint {
        let q = unsnappedWorld(p)
        tip = ""
        guard snap else { return q }
        if let vertex = nearestVertex(to: SketchUV(q), within: Double(10 / scale)) {
            tip = "端点"
            return vertex
        }
        let step = gridStep
        let gridPoint = CGPoint(x: (q.x / step).rounded() * step, y: (q.y / step).rounded() * step)
        guard d.snap else { return gridPoint }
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
        guard d.snap, tip.isEmpty, a != b else { return (a,b,nil) }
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
              dragTarget(rotated(37,0))?.edge.pick.contour == 1,
              dragTarget(rotated(10,30))?.edge.circle == true,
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
        guard gridStep == 0.5, world(screen(a)) == CGPoint(x:7,y:13.5) else { return false }
        sample.snap = true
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
                SketchSegment(end:SketchUV(u:40,v:40),restart:SketchUV(u:30,v:30))])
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
            SketchUV(u:30,v:30), SketchUV(u:35,v:35), SketchUV(u:200,v:200)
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
        overrideUserInterfaceStyle = .dark
        isAccessibilityElement = true
        accessibilityLabel = "草图绘制区域"
        accessibilityHint = "使用 Apple Pencil 绘制直线、弧或圆；无笔时使用工具栏数值输入与约束。"
        accessibilityTraits = .allowsDirectInteraction
        contentMode = .redraw
        backgroundColor = UIColor(white: 0.075, alpha: 1)
        let pen = UIPencilInteraction()
        pen.delegate = self
        addInteraction(pen)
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
        handleDrag = nil
        trimStart = nil
        handleValue = nil
        handleMoved = false
        clearingSelection = false
        drag?.shared?.cancel()
        if splineDrag != nil { moving?.wrappedValue = nil }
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
        let sharedMotion = sharedEnabled && !source.hasSpline
        if sharedMotion, let edge = EdgeMeasurements(source),
           let native = SharedDrag(source,revision:revision,pivot:pivot,scale:scale,down:point,time:time) {
            return Drag(source:source,edge:edge,origin:origin,resize:false,motion:nil,shared:native)
        }
        if source.picks.count == 1, let edge = EdgeMeasurements(source), !edge.circle {
            let da = origin.distance(to:edge.a), db = origin.distance(to:edge.b)
            let span = edge.span
            if min(da,db) <= min(Double(13/scale),span*0.34) {
                return Drag(source:source,edge:edge,origin:origin,resize:false,
                            motion:sharedMotion
                                ? .shared(SharedSketchMotion(source,handle:edge.pick,end:db<da))
                                : .legacy(SketchMotion(source,handle:edge.pick,end:db<da)))
            }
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
        for item in source.picks {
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
        return Drag(source:d,edge:edge,origin:origin,resize:resize,motion:motion)
    }

    private func moveGeometry(to point: CGPoint, finish: Bool, time: UInt64 = 0) {
        guard let drag, d.id == drag.source.id, !d.paused, !editing,
              d.profiles == drag.source.profiles, d.picks == drag.source.picks else { return }
        if let shared = drag.shared {
            switch shared.feed(point,time:time,finish:finish,revision:revision,current:d,pivot:pivot,scale:scale) {
            case .tap: selectSketch(screenPoint:ink.first ?? point)
            case .commit(let command): onMove?(command)
            case .preview(let command,let snap):
                guard let profiles = command.profiles else { return }
                var frame = drag.source
                frame.profiles = profiles
                dragSnap = snap
                moving?.wrappedValue = frame
                setNeedsDisplay()
            case .cancelled: moving?.wrappedValue = nil; dragSnap = nil
            case .waiting: break
            }
            return
        }
        if finish, let pendingMove {
            if pendingMove.profiles != drag.source.profiles { onMove?(pendingMove) }
            return
        }
        let tip = SketchUV(unsnappedWorld(point))
        let distance = tip.distance(to:drag.origin)*scale
        if moving?.wrappedValue == nil && distance < 4 {
            if finish { selectSketch(screenPoint:ink.first ?? point) }
            return
        }
        let command: SketchCommand
        if let motion = drag.motion {
            guard let update = motion.update(from:drag.origin,to:tip,tolerance:Double(11/scale),
                                              previous:dragSnap,gridStep:Double(gridStep)) else { return }
            dragSnap = update.snap
            command = update.command
        } else {
            guard let resized = drag.edge.dragged(drag.source,from:drag.origin,to:tip,resize:true) else { return }
            command = resized
        }
        guard let profiles = command.profiles else { return }
        if finish {
            if profiles != drag.source.profiles { onMove?(command) }
        } else {
            var frame = drag.source
            frame.profiles = profiles
            pendingMove = command
            moving?.wrappedValue = frame
            setNeedsDisplay()
        }
    }

    @objc private func panCanvas(_ g: UIPanGestureRecognizer) {
        guard drag == nil, stroke?.type != .pencil else { g.setTranslation(.zero, in: self); return }
        cancel()
        let delta = g.translation(in: self)
        g.setTranslation(.zero, in: self)
        var m = d
        m.offset.width += delta.x; m.offset.height += delta.y
        model?.wrappedValue = m
    }
    @objc private func zoom(_ g: UIPinchGestureRecognizer) {
        guard drag == nil, stroke?.type != .pencil else { g.scale = 1; return }
        cancel()
        model?.wrappedValue.scale = min(100, max(0.01, d.scale * g.scale))
        g.scale = 1
    }
    @objc private func rotateCanvas(_ g: UIRotationGestureRecognizer) {
        defer { g.rotation = 0 }
        guard drag == nil, stroke == nil || stroke?.type != .pencil else { return }
        var m = d
        m.rotation += g.rotation
        model?.wrappedValue = m
    }

    private func selectSketch(screenPoint: CGPoint) {
        guard !d.paused else { return }
        let basePoint = localPoint(screenPoint)
        let hit = pick(at:screenPoint)
        if hit == nil, let target = dimensionPick(at: basePoint) {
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
        guard profile.isStraight(edge) else { return nil }
        let a = screen(profile.from(edge)), b = screen(profile.to(edge))
        let dx = b.x - a.x, dy = b.y - a.y
        let length = max(1, hypot(dx, dy))
        let normal = CGPoint(x: -dy / length, y: dx / length)
        let off: CGFloat = 22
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

    // Dimension labels are painted inside the rotated sketch context, so
    // hit-testing happens in the same unrotated base coordinate space.
    private func dimensionPick(at point: CGPoint) -> (Int, Int)? {
        guard d.showDimensions else { return nil }
        var best: ((Int, Int), CGFloat)?
        func consider(_ target: (Int, Int), _ center: CGPoint) {
            let dx = (point.x - center.x) / 31, dy = (point.y - center.y) / 20
            let distance = dx * dx + dy * dy
            if d.picks.contains(where:{ $0.kind != .vertex && $0.contour == target.0 && $0.index == target.1 }) { return }
            if distance <= 1, best == nil || distance < best!.1 { best = (target, distance) }
        }
        for (ci, profile) in d.profiles.enumerated() {
            if let geometry = radiusDimensionGeometry(profile) {
                consider((ci, 0), geometry.label)
            } else {
                for edge in profile.chain.indices where profile.isStraight(edge) {
                    if let geometry = lengthDimensionGeometry(profile, edge: edge) {
                        consider((ci, edge), geometry.label)
                    }
                }
            }
        }
        return best?.0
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
                consider(SketchPick(kind:p.isCircle ? .circle : .vertex, contour:ci, index:vi), p.vertex(vi).distance(to:target))
            }
        }
        if let vertex = best, vertex.1 <= 7/scale { return vertex.0 }
        for (ci, p) in d.profiles.enumerated() {
            if p.isCircle {
                let dist = abs(hypot(target.u - p.start.u, target.v - p.start.v) - p.radius)
                consider(SketchPick(kind: .circle, contour: ci, index: 0), dist)
                continue
            }
            for edge in p.chain.indices {
                let samples = p.isStraight(edge) ? [p.from(edge), p.to(edge)] : p.arcSamples(edge: edge, steps: 32)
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
    private func splineEditTarget(at point: CGPoint, allowEndpoints: Bool = true) -> SplineDrag? {
        guard !toolActive, !editing, !d.paused else { return nil }
        var best: (distance: CGFloat, target: SplineEditTarget)?
        func consider(_ target: SplineEditTarget, _ uv: SketchUV) {
            let p = screenPointForVertex(screen(uv))
            let distance = hypot(p.x - point.x, p.y - point.y)
            if distance <= 17, best == nil || distance < best!.distance {
                best = (distance, target)
            }
        }
        for (contour, edge) in d.selectedSplineEdges {
            let profile = d.profiles[contour]
            guard profile.chain.indices.contains(edge), profile.isSpline(edge) else { continue }
            let full = profile.splineFullPoints(edge)
            if profile.usesSplineHandles(edge), let handles = profile.chain[edge].splineHandles,
               handles.count == full.count * 2 {
                for i in full.indices {
                    if i > 0 {
                        consider(.handle(contour: contour, edge: edge, index: i, isOut: false), handles[2 * i])
                    }
                    if i < full.count - 1 {
                        consider(.handle(contour: contour, edge: edge, index: i, isOut: true), handles[2 * i + 1])
                    }
                    if allowEndpoints || (i > 0 && i < full.count - 1) {
                        consider(.knot(contour: contour, edge: edge, index: i), full[i])
                    }
                }
            } else if profile.splineMode(edge: edge) == .control {
                for i in full.indices {
                    if allowEndpoints || (i > 0 && i < full.count - 1) {
                        consider(.control(contour: contour, edge: edge, index: i), full[i])
                    }
                }
            } else if full.count > 2 {
                // Legacy interpolating spline: interior knots are editable.
                for i in 1..<(full.count - 1) {
                    consider(.knot(contour: contour, edge: edge, index: i), full[i])
                }
            }
        }
        guard let best else { return nil }
        return SplineDrag(source: d, target: best.target, origin: SketchUV(unsnappedWorld(point)))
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
        guard let drag = splineDrag else { return }
        let ci = contourOf(drag.target)
        let edge = edgeOf(drag.target)
        var next = drag.source
        guard next.profiles.indices.contains(ci) else { return }
        var profile = next.profiles[ci]
        guard profile.chain.indices.contains(edge), profile.isSpline(edge) else { return }
        var segment = profile.chain[edge]
        let tip = SketchUV(world(point))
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
            handles[slot] = tip
            segment.splineHandles = handles
        case let .control(_, _, index):
            guard index >= 0, index < oldFull.count else { return }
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
        guard pick(at:point) == nil, dimensionPick(at:localPoint(point)) == nil else { return }
        if d.paused && regionIndex(at:SketchUV(unsnappedWorld(point))) != nil { return }
        var next = d
        next.picks.removeAll()
        next.hint = ""
        model?.wrappedValue = next
        selectedRegion = nil
        onRegionTap?(nil)
        onBlank?()
    }

    @objc private func tapBlank(_ gesture: UITapGestureRecognizer) {
        guard gesture.state == .ended, moving?.wrappedValue == nil, stroke == nil else { return }
        clearAtBlank(gesture.location(in:self))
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
        !d.picks.isEmpty && pick(at: point) == nil && dimensionPick(at: localPoint(point)) == nil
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
        if finish || pen.timestamp-trimLastUpdate >= 0.07 {
            trimLastUpdate = pen.timestamp
            input.trimPath = ink.map { SketchUV(unsnappedWorld($0)) }
            input.hit = nil
            input.trimPick = nil
            onHandle?(input)
        }
        return true
    }

    // A stroke that starts at an existing fit/control spline endpoint extends
    // that spline. Selected splines are checked first so a dense sketch keeps
    // the user's current object unambiguous.
    private func splineEndpointTarget(at point: CGPoint) -> (pick: SketchPick, atEnd: Bool)? {
        var candidates: [(ci: Int, ei: Int)] = d.selectedSplineEdges.map { (ci: $0.contour, ei: $0.edge) }
        for (ci, profile) in d.profiles.enumerated() {
            for ei in profile.chain.indices where profile.splineMode(edge: ei) != nil {
                if !candidates.contains(where: { $0.ci == ci && $0.ei == ei }) {
                    candidates.append((ci, ei))
                }
            }
        }
        var best: (CGFloat, SketchPick, Bool)?
        for (ci, ei) in candidates {
            guard d.profiles.indices.contains(ci) else { continue }
            let profile = d.profiles[ci]
            guard profile.chain.indices.contains(ei), profile.splineMode(edge: ei) != nil else { continue }
            for (uv, atEnd) in [(profile.from(ei), false), (profile.to(ei), true)] {
                let target = screenPointForVertex(screen(uv))
                let distance = hypot(target.x - point.x, target.y - point.y)
                if distance <= 18, best == nil || distance < best!.0 {
                    best = (distance, SketchPick(kind: .edge, contour: ci, index: ei), atEnd)
                }
            }
        }
        guard let best else { return nil }
        return (best.1, best.2)
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !d.paused, let pen = touches.first(where: { $0.type == .pencil }), stroke == nil else { return }
        cancel()
        stroke = pen
        let point = pen.preciseLocation(in:self)
        if splineMode {
            // While the spline tool stays active, interior knots, control
            // points and tangent handles remain directly draggable. An endpoint
            // is reserved for the "continue drawing from the endpoint" gesture.
            if let target = splineEditTarget(at: point, allowEndpoints: false) {
                ink = [point]
                splineDrag = target
                return
            }
            ink = [point]
            splineDownPoint = point
            splineMoved = false
            splineExtension = splineEndpointTarget(at: point)
            setNeedsDisplay()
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
        drag = dragTarget(point,time:UInt64(pen.timestamp*1_000_000))
        clearingSelection = drag == nil && clearsSelection(at: point)
        if clearingSelection { ink = [point]; return }
        if drag != nil { ink = [point] } else { collect(pen,event) }
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        if splineDrag != nil {
            updateSplineDrag(to: stroke.preciseLocation(in:self), finish: false)
            return
        }
        if splineMode {
            let point = stroke.preciseLocation(in:self)
            if let last = ink.last, hypot(last.x - point.x, last.y - point.y) >= 0.5 { ink.append(point) }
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
            if !splineMoved || ink.count < 2 {
                // A blank tap ends the current spline; there is no closure or
                // modal confirm/cancel step. The tool stays ready for a new stroke.
                var next = d
                if !next.picks.isEmpty {
                    next.picks.removeAll()
                    next.hint = "样条已结束 · 在空白处重新落笔可新建样条"
                }
                model?.wrappedValue = next
                return
            }
            let target = splineExtension
            var uv = ink.map { SketchUV(unsnappedWorld($0)) }
            if let target, d.profiles.indices.contains(target.pick.contour) {
                let profile = d.profiles[target.pick.contour]
                if profile.chain.indices.contains(target.pick.index) {
                    uv[0] = target.atEnd ? profile.to(target.pick.index) : profile.from(target.pick.index)
                }
            } else {
                uv[0] = SketchUV(world(ink.first!))
            }
            uv[uv.count - 1] = SketchUV(world(ink.last!))
            if let target, uv.first!.distance(to: uv.last!) <= 1e-5 {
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
            } else if let first = ink.first { onToolTap?(pick(at:first, vertices:false), SketchUV(unsnappedWorld(first))) }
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
        if let first = ink.first, hypot(tipPoint.x-first.x,tipPoint.y-first.y) < 4,
           ink.allSatisfy({ hypot($0.x-first.x,$0.y-first.y) < 4 }) {
            if pick(at:first) == nil && dimensionPick(at:localPoint(first)) == nil {
                clearAtBlank(first)
            } else {
                selectSketch(screenPoint:first)
            }
            cancel()
            return
        }
        // A lift sample may jump across the tangent or onto a nearby vertex.
        // Commit the curve that the user actually saw in the last frame.
        if displayedCurve == nil, tracker.result == nil { collect(stroke, event) }
        defer { cancel() }
        var m = d
        var changed = false
        defer {
            model?.wrappedValue = m
            if changed { onStroke?(m) }
        }
        guard let first = ink.first, let last = ink.last, let shape = displayedCurve ?? tracker.result else {
            m.hint = "轨迹太短，请拖动 Apple Pencil 绘制直线或弧"; return
        }
        if case let .circle(center, radius) = shape {
            let cg = world(center, snap: false)
            let r = Double(radius / scale)
            guard r > 0.05 else { m.hint = "圆太小，请放大后重画"; return }
            m.picks.removeAll()
            m.addCircle(center: SketchUV(cg), radius: r)
            changed = true
            m.hint = "圆 · R" + r.formatted(.number.precision(.fractionLength(0...2)))
            return
        }
        if case let .arc(fit) = shape {
            m.picks.removeAll()
            let start = unsnappedWorld(fit.start)
            let through = unsnappedWorld(fit.through)
            let end = unsnappedWorld(fit.end)
            guard hypot(end.x - start.x, end.y - start.y) * scale > 2 else {
                m.hint = "圆弧轨迹太短，请放大后重画"; return
            }
            m.addSegment(from: SketchUV(start), to: SketchUV(end), through: SketchUV(through))
            changed = true
            m.hint = String(format:"圆弧 · R %.2f mm · %.1f°",fit.radius/scale,abs(fit.sweep)*180/CGFloat.pi)
            return
        }
        let (a,b,automatic) = lineGeometry(first,last)
        m.picks.removeAll()
        guard a != b else { m.hint = "两端吸附到了同一点，请放大后重画"; return }
        let start = SketchUV(a), end = SketchUV(b)
        if m.snap, let automatic {
            m.hint = (automatic == .horizontal ? "水平线" : "竖直线") + " · 已自动约束"
        } else {
            m.hint = "直线"
        }
        m.addSegment(from: start, to: end, through: nil, automatic: automatic)
        changed = true
        if m.activeContour == nil { m.hint += " · 轮廓已闭合" }
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let stroke, touches.contains(stroke) {
            if let trimStart { onHandle?(trimStart) }
            if let drag = handleDrag, handleMoved { onHandle?(drag.original) }
            cancel()
        }
    }

    // MARK: Drawing

    private func appendEdge(_ profile: SketchProfile, _ index: Int, to path: UIBezierPath) {
        if profile.isSpline(index) {
            for point in profile.splineSamples(edge: index, steps: 24).dropFirst() {
                path.addLine(to: screen(point))
            }
        } else if let arc = profile.arcGeometry(edge: index) {
            path.addArc(withCenter: screen(arc.center), radius: CGFloat(arc.radius) * scale,
                        startAngle: -arc.start, endAngle: -(arc.start + arc.sweep), clockwise: arc.sweep < 0)
        } else { path.addLine(to: screen(profile.to(index))) }
    }

    private func profilePath(_ profile: SketchProfile) -> UIBezierPath {
        let path = UIBezierPath()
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

    private func drawBadge(_ text: String, at point: CGPoint, background: UIColor, foreground: UIColor = .white) {
        let attributes: [NSAttributedString.Key: Any] = [
            .font: UIFont.monospacedDigitSystemFont(ofSize: 11, weight: .semibold),
            .foregroundColor: foreground
        ]
        let string = NSAttributedString(string: text, attributes: attributes)
        let size = string.size()
        let rect = CGRect(x: point.x - size.width / 2 - 5, y: point.y - size.height / 2 - 2,
                          width: size.width + 10, height: size.height + 4)
        background.setFill()
        UIBezierPath(roundedRect: rect, cornerRadius: 4).fill()
        string.draw(at: CGPoint(x: point.x - size.width / 2, y: point.y - size.height / 2))
    }

    private func drawArrow(at point: CGPoint, direction: CGPoint, color: UIColor) {
        let len = hypot(direction.x, direction.y)
        guard len > 0.001 else { return }
        let unit = CGPoint(x: direction.x / len, y: direction.y / len)
        let normal = CGPoint(x: -unit.y, y: unit.x)
        let path = UIBezierPath()
        path.move(to: point)
        path.addLine(to: CGPoint(x: point.x - unit.x * 7 + normal.x * 3.5,
                                 y: point.y - unit.y * 7 + normal.y * 3.5))
        path.addLine(to: CGPoint(x: point.x - unit.x * 7 - normal.x * 3.5,
                                 y: point.y - unit.y * 7 - normal.y * 3.5))
        path.close()
        color.setFill(); path.fill()
    }

    override func draw(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext(), bounds.width > 0, bounds.height > 0 else { return }
        var draft = moving?.wrappedValue ?? d
        if let preview, preview.id == draft.id { draft.apply(preview) }
        let o = screen(.zero)
        ctx.saveGState()
        ctx.translateBy(x: pivot.x, y: pivot.y)
        ctx.rotate(by: draft.rotation)
        ctx.translateBy(x: -pivot.x, y: -pivot.y)
        let area = ctx.boundingBoxOfClipPath

        let spacing = gridStep * scale
        if !draft.paused {
            ctx.setLineWidth(0.6)
            ctx.setStrokeColor(UIColor.separator.cgColor)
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
        ctx.setLineWidth(1.2)
        ctx.setStrokeColor(UIColor.systemRed.withAlphaComponent(0.75).cgColor)
        ctx.move(to: CGPoint(x: area.minX, y: o.y)); ctx.addLine(to: CGPoint(x: area.maxX, y: o.y)); ctx.strokePath()
        ctx.setStrokeColor(UIColor.systemGreen.withAlphaComponent(0.75).cgColor)
        ctx.move(to: CGPoint(x: o.x, y: area.minY)); ctx.addLine(to: CGPoint(x: o.x, y: area.maxY)); ctx.strokePath()

        // Reference silhouettes from the solid, shown while a sketch is active.
        if !draft.paused, !draft.outline.isEmpty {
            ctx.setStrokeColor(UIColor.secondaryLabel.withAlphaComponent(0.35).cgColor)
            ctx.setLineWidth(0.8)
            for i in stride(from: 0, to: draft.outline.count, by: 2) where i + 1 < draft.outline.count {
                ctx.move(to: screen(draft.outline[i])); ctx.addLine(to: screen(draft.outline[i + 1]))
            }
            ctx.strokePath()
        }

        // Sketch geometry. Closed profiles get a subtle translucent fill; the
        // region picked after leaving sketch mode is highlighted for extrusion.
        for (ci, profile) in draft.profiles.enumerated() {
            let path = profilePath(profile)
            let picked = selectedRegion == ci && profile.closed
            if profile.closed && (!draft.paused || picked) {
                UIColor.systemTeal.withAlphaComponent(picked ? 0.28 : 0.10).setFill()
                if picked, let parents = draft.parents {
                    let area = UIBezierPath(cgPath:path.cgPath)
                    for i in parents.indices where parents[i] == ci && draft.profiles.indices.contains(i) {
                        area.append(profilePath(draft.profiles[i]))
                    }
                    area.usesEvenOddFillRule = true
                    area.fill()
                } else { path.fill() }
            }
            path.lineJoinStyle = .round
            path.lineCapStyle = .round
            path.lineWidth = picked ? 3.2 : 2.1
            (picked ? UIColor.systemOrange : UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 1)).setStroke()
            path.stroke()
        }

        if splineMode, !draft.paused, ink.count > 1 {
            // Raw freehand trace while the pen is down. Points are converted
            // back to the unrotated canvas frame because draw()'s context is
            // rotated around the canvas pivot.
            let path = UIBezierPath()
            path.move(to: localPoint(ink[0]))
            for point in ink.dropFirst() { path.addLine(to: localPoint(point)) }
            path.lineWidth = 2.4
            path.lineJoinStyle = .round
            path.lineCapStyle = .round
            UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 1).setStroke()
            path.stroke()
            if let target = splineExtension, d.profiles.indices.contains(target.pick.contour) {
                let profile = d.profiles[target.pick.contour]
                if profile.chain.indices.contains(target.pick.index) {
                    let endpoint = target.atEnd ? profile.to(target.pick.index) : profile.from(target.pick.index)
                    let p = screen(endpoint)
                    ctx.setStrokeColor(UIColor.systemGreen.cgColor)
                    ctx.setLineWidth(2)
                    ctx.strokeEllipse(in: CGRect(x: p.x - 8, y: p.y - 8, width: 16, height: 16))
                }
            }
        }

        // Selected edges and circles are orange, like a CAD selection.
        for pick in draft.picks {
            guard draft.profiles.indices.contains(pick.contour) else { continue }
            let profile = draft.profiles[pick.contour]
            let path = UIBezierPath()
            if pick.kind == .circle, profile.isCircle {
                path.append(profilePath(profile))
            } else if pick.kind == .edge, pick.index < profile.edgeCount {
                path.move(to: screen(profile.from(pick.index)))
                appendEdge(profile, pick.index, to: path)
            }
            path.lineWidth = 4.2
            path.lineCapStyle = .round
            UIColor.systemOrange.setStroke()
            path.stroke()
        }

        // Endpoint / center handles and straight-edge midpoints.
        for (ci, profile) in draft.profiles.enumerated() {
            if profile.isCircle {
                let c = screen(profile.start)
                ctx.setFillColor(UIColor.systemBlue.cgColor)
                ctx.fillEllipse(in: CGRect(x: c.x - 3, y: c.y - 3, width: 6, height: 6))
                continue
            }
            for vi in 0..<profile.vertexCount {
                let p = screen(profile.vertex(vi))
                let selected = draft.picks.contains(SketchPick(kind: .vertex, contour: ci, index: vi))
                ctx.setFillColor((selected ? UIColor.systemOrange : UIColor.systemBlue).cgColor)
                let r: CGFloat = selected ? 6.5 : 4.5
                ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
                ctx.setStrokeColor(UIColor.white.withAlphaComponent(0.9).cgColor)
                ctx.setLineWidth(1.2)
                ctx.strokeEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
            }
            for edge in profile.chain.indices {
                if let arc = profile.arcGeometry(edge:edge) {
                    let c = screen(arc.center)
                    ctx.setFillColor(UIColor.systemBlue.cgColor)
                    ctx.fillEllipse(in:CGRect(x:c.x-3,y:c.y-3,width:6,height:6))
                    continue
                }
                if profile.isSpline(edge) {
                    let selected = draft.selectedSplineEdges.contains {
                        $0.contour == ci && $0.edge == edge
                    }
                    guard selected else { continue }
                    let full = profile.splineFullPoints(edge)
                    func dot(_ p: CGPoint, _ color: UIColor, _ radius: CGFloat) {
                        ctx.setFillColor(color.cgColor)
                        ctx.fillEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                  width: radius * 2, height: radius * 2))
                        ctx.setStrokeColor(UIColor.white.withAlphaComponent(0.95).cgColor)
                        ctx.setLineWidth(1.4)
                        ctx.strokeEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                    width: radius * 2, height: radius * 2))
                    }
                    if profile.usesSplineHandles(edge), let handles = profile.chain[edge].splineHandles,
                       handles.count == full.count * 2 {
                        // Tangent handles: two extended rods at interior knots,
                        // one at each endpoint. They are independent.
                        for i in full.indices {
                            let knot = screen(full[i])
                            if i > 0 {
                                let handle = screen(handles[2 * i])
                                ctx.setStrokeColor(UIColor.systemPurple.withAlphaComponent(0.85).cgColor)
                                ctx.setLineWidth(1.3)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, .systemPurple, 4.4)
                            }
                            if i < full.count - 1 {
                                let handle = screen(handles[2 * i + 1])
                                ctx.setStrokeColor(UIColor.systemPurple.withAlphaComponent(0.85).cgColor)
                                ctx.setLineWidth(1.3)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, .systemPurple, 4.4)
                            }
                        }
                        // On-curve knots (endpoints already drawn as vertices).
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), .systemOrange, 5)
                        }
                    } else if profile.splineMode(edge: edge) == .control {
                        // Bezier control polygon: dashed rods plus off-curve
                        // control points; the two endpoints stay on the curve.
                        ctx.saveGState()
                        ctx.setLineDash(phase: 0, lengths: [5, 4])
                        ctx.setStrokeColor(UIColor.systemPurple.withAlphaComponent(0.85).cgColor)
                        ctx.setLineWidth(1.3)
                        ctx.move(to: screen(full[0]))
                        for point in full.dropFirst() { ctx.addLine(to: screen(point)) }
                        ctx.strokePath()
                        ctx.restoreGState()
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), .systemOrange, 5.2)
                        }
                    } else if full.count > 2 {
                        // Legacy interpolating spline: interior knots.
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), .systemOrange, 4.8)
                        }
                    }
                    continue
                }
                let p = screen(profile.midpoint(edge))
                ctx.setFillColor(UIColor.systemPurple.withAlphaComponent(0.8).cgColor)
                ctx.fillEllipse(in: CGRect(x: p.x - 2.5, y: p.y - 2.5, width: 5, height: 5))
            }
        }
        if let active = draft.activeContour, draft.profiles.indices.contains(active), !draft.profiles[active].closed {
            let p = screen(draft.profiles[active].end)
            ctx.setStrokeColor(UIColor.systemBlue.cgColor)
            ctx.setLineWidth(2)
            ctx.strokeEllipse(in: CGRect(x: p.x - 8, y: p.y - 8, width: 16, height: 16))
        }

        drawConstraints(ctx: ctx, draft: draft)
        if draft.picks.count == 1, let selected = EdgeMeasurements(draft), !selected.circle {
            ctx.saveGState()
            ctx.setStrokeColor(UIColor.systemOrange.cgColor)
            ctx.setLineWidth(1.5)
            for endpoint in [selected.a,selected.b] {
                let p = screen(endpoint)
                ctx.strokeEllipse(in:CGRect(x:p.x-8,y:p.y-8,width:16,height:16))
            }
            ctx.restoreGState()
        }
        if let snap = dragSnap {
            let p = screen(snap.target)
            ctx.saveGState()
            ctx.setStrokeColor(UIColor.systemGreen.cgColor)
            ctx.setFillColor(UIColor.systemGreen.withAlphaComponent(0.24).cgColor)
            ctx.fillEllipse(in: CGRect(x:p.x-19,y:p.y-19,width:38,height:38))
            ctx.setLineWidth(3)
            ctx.strokeEllipse(in:CGRect(x:p.x-11,y:p.y-11,width:22,height:22))
            ctx.setFillColor(UIColor.systemGreen.cgColor)
            ctx.fillEllipse(in:CGRect(x:p.x-4,y:p.y-4,width:8,height:8))
            ctx.restoreGState()
        }
#if targetEnvironment(simulator)
        if ProcessInfo.processInfo.arguments.contains("--show-live-arc"), ink.isEmpty {
            ctx.restoreGState()
            let r = min(bounds.width,bounds.height)*0.21
            let center = CGPoint(x:bounds.midX,y:bounds.midY)
            var sample = PencilArcTracker()
            var points: [CGPoint] = []
            for i in 0...80 {
                let angle = CGFloat(i)*CGFloat.pi/96 - .pi
                let p = CGPoint(x:center.x+r*cos(angle),y:center.y+r*sin(angle))
                points.append(p)
                sample.update(points,start:points[0],tip:p)
            }
            if case let .arc(arc)? = sample.result { drawArcGuide(arc,in:ctx) }
            return
        }
#endif
        displayedCurve = nil
        if trimStart == nil, ink.count > 1, let first = ink.first, let last = ink.last {
            if case let .arc(arc)? = tracker.result {
                displayedCurve = .arc(arc)
                ctx.restoreGState()
                drawArcGuide(arc,in:ctx)
                return
            } else if case let .circle(center,r)? = tracker.result {
                displayedCurve = .circle(center,r)
                ctx.restoreGState()
                let circle = PencilStroke.ArcFit(start:CGPoint(x:center.x+r,y:center.y),center:center,
                                                end:CGPoint(x:center.x+r,y:center.y),sweep:2 * .pi)
                drawArcGuide(circle,in:ctx)
                return
            } else {
                // "直线 / 弧" defaults to a true two-point line: pen-down start
                // and current pen point as the live end.  The dimension updates
                // continuously until lift-off.
                let (a,b,_) = lineGeometry(first,last)
                let start = screen(a), end = screen(b)
                let pixelLength = hypot(end.x - start.x, end.y - start.y)
                if pixelLength >= 3 {
                    let color = UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 1)
                    ctx.setStrokeColor(color.cgColor)
                    ctx.setLineWidth(2.4); ctx.setLineCap(.round)
                    ctx.move(to: start); ctx.addLine(to: end); ctx.strokePath()
                    ctx.setFillColor(UIColor.systemOrange.cgColor)
                    for p in [start, end] {
                        ctx.fillEllipse(in: CGRect(x: p.x - 4.5, y: p.y - 4.5, width: 9, height: 9))
                    }
                    let dx = end.x - start.x, dy = end.y - start.y
                    let normal = CGPoint(x: -dy / max(1, pixelLength), y: dx / max(1, pixelLength))
                    let length = hypot(b.x - a.x, b.y - a.y)
                    let text = Double(length).formatted(.number.precision(.fractionLength(0...2))) + " mm"
                    drawBadge(text,
                              at: CGPoint(x: (start.x + end.x) / 2 + normal.x * 20,
                                          y: (start.y + end.y) / 2 + normal.y * 20),
                              background: color.withAlphaComponent(0.95))
                } else {
                    ctx.setStrokeColor(UIColor.systemBlue.cgColor)
                    ctx.setLineWidth(2.5); ctx.setLineCap(.round)
                    ctx.addLines(between: ink.map(localPoint)); ctx.strokePath()
                }
            }
        }
        if trimStart != nil && ink.count > 1 {
            ctx.setLineWidth(3)
            ctx.setStrokeColor(UIColor.systemOrange.cgColor)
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
                case .offset: text = value.value + " mm"
                case .angle: text = value.value + "°"
                case .u: text = "U " + value.u + " mm"
                case .v: text = "V " + value.v + " mm"
                case .free: text = value.u + " / " + value.v + " mm"
                }
                drawBadge(text,at:CGPoint(x:knob.1.x,y:knob.1.y-42),background:.systemBlue)
            }
        } else {
            toolInput?.handles(d,scale:scale,project:screen)?.draw(ctx,active:handleDrag?.part)
        }
        ctx.restoreGState()
    }

    private func drawArcGuide(_ arc: PencilStroke.ArcFit, in ctx: CGContext) {
        let c = arc.center, r = arc.radius
        let blue = UIColor(red:0.23,green:0.72,blue:1,alpha:1)
        let amber = UIColor.systemOrange
        ctx.saveGState()
        ctx.setLineCap(.round)
        ctx.setStrokeColor(amber.withAlphaComponent(0.85).cgColor)
        ctx.setLineWidth(1.3)
        ctx.setLineDash(phase:0,lengths:[5,4])
        ctx.move(to:arc.start); ctx.addLine(to:c); ctx.addLine(to:arc.end); ctx.strokePath()
        ctx.setLineDash(phase:0,lengths:[])
        if r > 30 {
            let anglePath = UIBezierPath(arcCenter:c,radius:min(28,r*0.32),startAngle:arc.angle,
                                         endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
            amber.setStroke(); anglePath.lineWidth = 1.6; anglePath.stroke()
        }
        let path = UIBezierPath(arcCenter:c,radius:r,startAngle:arc.angle,
                                endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
        blue.setStroke(); path.lineWidth = 2.6; path.stroke()
        ctx.setStrokeColor(amber.cgColor)
        ctx.move(to:CGPoint(x:c.x-9,y:c.y)); ctx.addLine(to:CGPoint(x:c.x+9,y:c.y))
        ctx.move(to:CGPoint(x:c.x,y:c.y-9)); ctx.addLine(to:CGPoint(x:c.x,y:c.y+9)); ctx.strokePath()
        for (p,color) in [(arc.start,blue),(c,amber),(arc.end,UIColor.systemGreen)] {
            let ring = CGRect(x:p.x-4.5,y:p.y-4.5,width:9,height:9)
            ctx.setFillColor(color.cgColor); ctx.fillEllipse(in:ring)
            ctx.setStrokeColor(UIColor.white.cgColor); ctx.strokeEllipse(in:ring)
        }
        let text = String(format:"R %.2f mm   %.1f°",r/scale,abs(arc.sweep)*180/CGFloat.pi)
        let middle = arc.through
        let y = middle.y < 85 ? middle.y+50 : middle.y-50
        drawBadge(text,at:CGPoint(x:max(96,min(bounds.width-96,middle.x)),y:max(24,min(bounds.height-24,y))),
                  background:UIColor(white:0.1,alpha:0.94),foreground:amber)
        ctx.restoreGState()
    }

    private func drawConstraints(ctx: CGContext, draft d: Draft) {
        // Small H/V glyphs make automatic constraints visible without covering geometry.
        for c in d.constraints {
            guard c.kind == .horizontal || c.kind == .vertical,
                  d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            guard c.edge < p.edgeCount, p.isStraight(c.edge) else { continue }
            let a = screen(p.from(c.edge)), b = screen(p.to(c.edge))
            let mid = CGPoint(x: (a.x + b.x) / 2, y: (a.y + b.y) / 2)
            let len = max(1, hypot(b.x - a.x, b.y - a.y))
            let n = CGPoint(x: -(b.y - a.y) / len, y: (b.x - a.x) / len)
            drawBadge(c.kind.symbol, at: CGPoint(x: mid.x - n.x * 13, y: mid.y - n.y * 13),
                      background: UIColor(red: 0.08, green: 0.45, blue: 0.55, alpha: 0.92))
        }
        guard d.showDimensions else { return }
        let amber = UIColor(red: 0.98, green: 0.77, blue: 0.25, alpha: 1)
        let dark = UIColor(white: 0.08, alpha: 0.94)

        func inspecting(_ ci: Int, _ i: Int) -> Bool {
            d.picks.contains { $0.kind != .vertex && $0.contour == ci && $0.index == i }
        }

        // Driving dimensions also draw the familiar extension lines and arrows.
        for c in d.constraints {
            guard d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            if inspecting(c.contour,c.edge) { continue }
            if c.kind == .radius, p.isCircle {
                guard let g = radiusDimensionGeometry(p) else { continue }
                ctx.setStrokeColor(amber.cgColor); ctx.setLineWidth(1.2)
                ctx.move(to: g.center); ctx.addLine(to: g.end); ctx.strokePath()
                drawArrow(at: g.end, direction: g.direction, color: amber)
                drawBadge("R" + c.value.formatted(.number.precision(.fractionLength(0...2))),
                          at: g.label, background: dark, foreground: amber)
            } else if c.kind == .length, c.edge < p.edgeCount, p.isStraight(c.edge) {
                guard let g = lengthDimensionGeometry(p, edge: c.edge) else { continue }
                let a = screen(p.from(c.edge)), b = screen(p.to(c.edge))
                let len = max(1, hypot(g.dx, g.dy))
                let n = CGPoint(x: -g.dy / len, y: g.dx / len)
                let off: CGFloat = 22
                ctx.setStrokeColor(amber.withAlphaComponent(0.9).cgColor); ctx.setLineWidth(1.2)
                ctx.move(to: CGPoint(x: a.x + n.x * 5, y: a.y + n.y * 5))
                ctx.addLine(to: CGPoint(x: a.x + n.x * (off + 5), y: a.y + n.y * (off + 5)))
                ctx.move(to: CGPoint(x: b.x + n.x * 5, y: b.y + n.y * 5))
                ctx.addLine(to: CGPoint(x: b.x + n.x * (off + 5), y: b.y + n.y * (off + 5)))
                ctx.move(to: g.p0); ctx.addLine(to: g.p1); ctx.strokePath()
                drawArrow(at: g.p0, direction: CGPoint(x: -g.dx, y: -g.dy), color: amber)
                drawArrow(at: g.p1, direction: CGPoint(x: g.dx, y: g.dy), color: amber)
                drawBadge(c.value.formatted(.number.precision(.fractionLength(0...2))),
                          at: g.label, background: dark, foreground: amber)
            }
        }

        // Every finished straight edge and circle gets a visible measurement
        // pill even before a driving dimension constraint is added.  Tapping
        // this pill opens the size editor and creates/updates that constraint.
        for (ci, p) in d.profiles.enumerated() {
            if p.isCircle {
                guard !inspecting(ci,0), d.dimensionValue(contour: ci, edge: 0) == nil,
                      let g = radiusDimensionGeometry(p) else { continue }
                let selected = d.picks.contains(SketchPick(kind: .circle, contour: ci, index: 0))
                drawBadge("R" + p.radius.formatted(.number.precision(.fractionLength(0...2))),
                          at: g.label,
                          background: selected ? UIColor.systemOrange : dark,
                          foreground: selected ? .white : amber)
            } else {
                for edge in p.chain.indices where p.isStraight(edge) {
                    guard !inspecting(ci,edge), d.dimensionValue(contour: ci, edge: edge) == nil,
                          let g = lengthDimensionGeometry(p, edge: edge) else { continue }
                    let value = p.from(edge).distance(to: p.to(edge))
                    let selected = d.picks.contains(SketchPick(kind: .edge, contour: ci, index: edge))
                    drawBadge(value.formatted(.number.precision(.fractionLength(0...2))),
                              at: g.label,
                              background: selected ? UIColor.systemOrange : dark,
                              foreground: selected ? .white : amber)
                }
            }
        }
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
        func line(_ a:CGPoint,_ b:CGPoint,_ color:UIColor,_ width:CGFloat = 2) {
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
                line(p,CGPoint(x:p.x-9*d.x+side*6*d.y,y:p.y-9*d.y-side*6*d.x),color,3)
            }
        }
        if input.tool == .mirror {
            ctx.setLineDash(phase:0,lengths:[9,5])
            let span = hypot(ctx.boundingBoxOfClipPath.width,ctx.boundingBoxOfClipPath.height)
                + hypot(center.x,center.y)
            line(point(direction,-span),point(direction,span),.systemOrange)
            disk(center,5,.systemOrange)
        }
        for (part,q) in knobs {
            let color:UIColor = active == part ? .systemOrange : .systemBlue
            switch part {
            case .angle:
                ctx.setStrokeColor(color.withAlphaComponent(0.72).cgColor)
                ctx.setLineWidth(2)
                ctx.strokeEllipse(in:CGRect(x:center.x-62,y:center.y-62,width:124,height:124))
                line(center,q,color)
            case .offset:
                line(center,q,color.withAlphaComponent(0.7))
                let a = point(normal,-26), b = point(normal,26)
                let lo = CGPoint(x:q.x+a.x-center.x,y:q.y+a.y-center.y)
                let hi = CGPoint(x:q.x+b.x-center.x,y:q.y+b.y-center.y)
                line(lo,hi,color,3)
                arrow(lo,CGPoint(x:-normal.x,y:-normal.y),color)
                arrow(hi,normal,color)
            case .u, .v:
                let axis:UIColor = active == part ? .systemOrange : (part == .u ? .systemRed : .systemGreen)
                let dir = part == .u ? CGPoint(x:1,y:0) : CGPoint(x:0,y:-1)
                line(point(dir,10),q,axis,3)
                arrow(q,dir,axis)
                continue
            case .free: break
            }
            disk(q,9,.white)
            disk(q,7,color)
            if part == .free { disk(q,3,.white) }
        }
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
            if p.isCircle && tool != .offset { base = p.start }
            anchor = tool == .offset ? base : SketchUV(u:base.u+x,v:base.v+y)
        default: break
        }
        return SketchHandles(input:self,center:project(anchor),scale:scale,
                             normal:CGPoint(x:frame.normal.u,y:-frame.normal.v))
    }
}

extension Draft {
    func canvasAnchor(_ size: CGSize, tool: ProfileEdit? = nil) -> CGPoint {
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
        let p = arrow ?? layout?.center ?? local(hit ?? SketchUV(u:0,v:0))
        let x = p.x-pivot.x, y = p.y-pivot.y
        return CGPoint(x:pivot.x+x*cos(rotation)-y*sin(rotation),y:pivot.y+x*sin(rotation)+y*cos(rotation))
    }
}
