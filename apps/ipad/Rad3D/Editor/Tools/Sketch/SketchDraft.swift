import SwiftUI
import simd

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
    var snapOptions = SketchSnapOptions()
    var showDimensions = true
    var showRelations = true
    var showAllMeasurements = false
    var showGuidePoints = true
    var showSnapHints = true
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
        let minimum = 8 / max(0.001, pointsPerMM)
        let decade = pow(CGFloat(10), floor(log10(minimum)))
        return [1, 2, 5, 10].map { CGFloat($0) * decade }.first { $0 >= minimum } ?? decade * 10
    }
    var paused = false
    var rotation: CGFloat = 0
    var hint = ""
    var outline: [CGPoint] = []
    var distantOutline: [CGPoint] = []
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
                let pa = CGPoint(x: dot(a, u), y: dot(a, up))
                let pb = CGPoint(x: dot(b, u), y: dot(b, up))
                let offPlane = max(abs(dot(a, n) - elevation), abs(dot(b, n) - elevation)) > 0.002
                if offPlane {
                    if hypot(pb.x - pa.x, pb.y - pa.y) > 1e-4 {
                        distantOutline.append(pa); distantOutline.append(pb)
                    }
                    if plane == 3 { continue }
                }
                outline.append(pa); outline.append(pb)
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
                    let pa = CGPoint(x: dot(a, u), y: dot(a, up))
                    let pb = CGPoint(x: dot(b, u), y: dot(b, up))
                    let offPlane = max(abs(dot(a, n)), abs(dot(b, n))) > 0.002
                    if offPlane {
                        if hypot(pb.x - pa.x, pb.y - pa.y) > 1e-4 {
                            distantOutline.append(pa); distantOutline.append(pb)
                        }
                        if self.planeIndex == 3 { continue }
                    }
                    outline.append(pa); outline.append(pb)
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
    var planeLabel: String { ["XY", "XZ", "YZ", AppText.text("Face")][Int(min(max(planeIndex, 0), 3))] }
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
    func valid(_ index: Int) -> SketchProfile? {
        profiles.indices.contains(index) ? profiles[index] : nil
    }
    func straight(_ pick: SketchPick) -> Bool {
        guard pick.kind == .edge, let p = valid(pick.contour) else { return false }
        return p.isStraight(pick.index)
    }
    func circle(_ pick: SketchPick) -> Bool {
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
        guard let p = valid(pick.contour) else { return nil }
        if let g = p.polygonGuide {
            return (g.diameterTitle, 2 * g.radius, pick.contour, pick.index)
        }
        if pick.kind == .circle, p.isCircle {
            return (AppText.text("Radius R"), p.radius, pick.contour, 0)
        }
        if pick.kind == .edge, let arc = p.arcGeometry(edge:pick.index) {
            return (AppText.text("Radius R"),arc.radius,pick.contour,pick.index)
        }
        if pick.kind == .edge, p.isStraight(pick.index) {
            let a = p.from(pick.index), b = p.to(pick.index)
            return (AppText.text("Length"), a.distance(to: b), pick.contour, pick.index)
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
            if p.ellipse != nil { return AppText.text("Trimming is not available for ellipses. Drag the axis handles or redraw.") }
            if p.chain.indices.contains(where: { p.isSpline($0) }) {
                return AppText.text("Trimming is not available for splines. Adjust the control points or redraw.")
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
