import SwiftUI
import simd

enum Operation: Int32, CaseIterable {
    case extrude, join, cut, through, revolve, fillet, chamfer, shell, move, copy, rotate, mirror, array
    case update, visibility, undo, redo, union, subtract, intersect, width, height, diameter, pushPull, circular, mirrorCopy, rotateEdge
    case loft, sweep, split, offsetFaces, scale, align
    var directSolid: Bool { [.split,.offsetFaces,.scale,.align].contains(self) }
    var label: String {
        [AppText.text("Extrude"),AppText.text("Extrude and fuse"),AppText.text("Depth cut"),AppText.text("Through cut"),AppText.text("Revolve"),AppText.text("Fillet"),AppText.text("Chamfer"),AppText.text("Shell"),AppText.text("Move"),AppText.text("Copy"),AppText.text("Rotate"),AppText.text("Mirror"),AppText.text("Linear pattern"),
         AppText.text("Edit feature"),AppText.text("Show/Hide"),AppText.text("Undo"),AppText.text("Redo"),AppText.text("Union"),AppText.text("Difference"),AppText.text("Intersect"),AppText.text("Sketch width"),AppText.text("Sketch height"),AppText.text("Sketch diameter"),AppText.text("Push/pull face"),AppText.text("Circular pattern"),AppText.text("Mirror copy"),AppText.text("Rotate about edge"),AppText.text("Loft"),AppText.text("Sweep"),AppText.text("Split"),AppText.text("Offset"),AppText.text("Scale"),AppText.text("Align")][Int(rawValue)]
    }
    var boolean: Bool { rawValue >= 17 && rawValue <= 19 }
    var sketch: Bool { rawValue < 5 }
}

struct ModelItem: Identifiable {
    let feature, body: Int32
    let operation: Operation?
    let extrusionSketch: Int32
    let amount: Double
    var id: String { "\(feature)-\(body)-\(operation?.rawValue ?? -1)" }
    init(_ row: [NSNumber]) {
        feature = row[0].int32Value
        body = row[1].int32Value
        operation = Operation(rawValue: row[2].int32Value)
        amount = row[3].doubleValue
        extrusionSketch = row.count > 4 ? row[4].int32Value : 0
    }
}

struct ReferenceDiagnosis: Decodable {
    struct Selection: Codable, Equatable {
        let version, feature, body, slot, index: Int
        let document: String
        let session, revision, generation, option: UInt64
        let rebind: Bool
        var value: Double?
    }
    struct Option: Decodable, Equatable, Identifiable {
        let anchor: [Double]
        let selection: Selection
        let exclusion: String
        var id: UInt64 { selection.option }
        var point: SIMD3<Double> { SIMD3(anchor[0], anchor[1], anchor[2]) }
    }
    struct Input: Decodable, Equatable, Identifiable {
        let feature, slot: Int
        let target, reason: String
        let blocked: [Int]
        let options: [Option]
        var id: Int { slot }
        var eligible: [Option] { options.filter { $0.exclusion.isEmpty && $0.anchor.count == 3 } }
    }
    let version: Int
    let inputs: [Input]
}

struct ModelEdit: Equatable {
    var op: Operation
    var body: Int32 = 0
    var face: Int32 = 0
    var plane: Int32 = 0
    var profile: Int32 = 0
    var axis: Int32 = 2
    var copies: Int32 = 2
    var sketchId: Int32 = 0
    var contour = -1
    var sketchIdB: Int32 = 0
    var profileA: Int32 = 0
    var profileB: Int32 = 0
    var amount = 6.0
    var vector = SIMD3<Double>.zero
    var data: [Double] = []
    var tilted = false
    var azimuth = 45.0
    var inclination = 45.0
    var independent = false
    var factors = SIMD3<Double>(repeating:1)
    var splitNormal: SIMD3<Double> {
        if !tilted {
            var n = SIMD3<Double>.zero
            n[Int(axis)] = 1
            return n
        }
        let a = azimuth * .pi / 180, b = inclination * .pi / 180
        return SIMD3(cos(a)*sin(b),sin(a)*sin(b),cos(b))
    }
    // Keep the picked face for the handle. Only the kernel update uses the feature ID.
    var repairInput: ReferenceDiagnosis.Input?
    var repairChoice: ReferenceDiagnosis.Option?
    var capFeature: Int32 = 0
    var originalExtent = 0.0
    var faceDisplacement: Double { amount - abs(originalExtent) }

    var native: rad3d_edit {
        if capFeature != 0 {
            let extent = originalExtent < 0 ? -amount : amount
            return ModelEdit(op: .update, face: capFeature, amount: extent).native
        }
        var vector = self.vector
        if op == .split && tilted { vector = splitNormal }
        if op == .scale && independent { vector = factors }
        return rad3d_edit(operation: op.rawValue, body: body, face: face, plane: plane, profile: profile,
                   axis: axis, copies: copies, amount: amount, x: vector.x, y: vector.y, z: vector.z)
    }
}

struct ProfilePairPick: Equatable, Identifiable {
    let sketchID: Int32
    let profile: Int
    let anchor: SIMD3<Double>
    var id: String { "\(sketchID)-\(profile)" }
}

enum PencilStroke {
    struct ArcFit {
        let start: CGPoint
        let center: CGPoint
        let end: CGPoint
        let sweep: CGFloat
        var radius: CGFloat { hypot(start.x-center.x,start.y-center.y) }
        var angle: CGFloat { atan2(start.y-center.y,start.x-center.x) }
        var through: CGPoint {
            CGPoint(x:center.x+radius*cos(angle+sweep/2),y:center.y+radius*sin(angle+sweep/2))
        }
    }
    case line
    case arc(ArcFit)
    case circle(CGPoint,CGFloat)

    // Recognition thresholds and fitting live in core/src/interaction/recognition.cpp.
    // Coordinates stay in the caller's raw view space (Swift y-down convention).
    static func recognize(_ raw: [CGPoint]) -> PencilStroke? {
        guard !raw.isEmpty else { return nil }
        let points = raw.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var stroke = rad_stroke()
        guard rad_recognize_stroke_v1(points,UInt32(points.count),&stroke) == 1 else { return nil }
        return convert(stroke)
    }

    static func convert(_ stroke: rad_stroke) -> PencilStroke? {
        switch stroke.kind {
        case UInt32(RAD_STROKE_LINE):
            return .line
        case UInt32(RAD_STROKE_ARC):
            return .arc(ArcFit(start:CGPoint(x:stroke.start.u,y:stroke.start.v),
                                center:CGPoint(x:stroke.center.u,y:stroke.center.v),
                                end:CGPoint(x:stroke.end.u,y:stroke.end.v),
                                sweep:CGFloat(stroke.sweep)))
        case UInt32(RAD_STROKE_CIRCLE):
            return .circle(CGPoint(x:stroke.center.u,y:stroke.center.v),CGFloat(stroke.radius))
        default:
            return nil
        }
    }
}

// Once curvature is established the pen controls geometry, not the classifier.
// The hysteresis and closing-circle transitions are owned by the shared
// rad_arc_tracker handle; this class only adapts CGPoint arrays to rad_uv.
final class PencilArcTracker {
    private var handle: OpaquePointer?
    private(set) var result: PencilStroke?

    init() {
        handle = rad_arc_tracker_create_v1()
    }

    deinit {
        if let handle { rad_arc_tracker_destroy_v1(handle) }
    }

    func update(_ ink: [CGPoint], start: CGPoint, tip: CGPoint) {
        guard let handle else { return }
        let points = ink.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var out = rad_stroke()
        let status = rad_arc_tracker_update_v1(
            handle,points,UInt32(points.count),
            rad_uv(u:Double(start.x),v:Double(start.y)),
            rad_uv(u:Double(tip.x),v:Double(tip.y)),&out)
        guard status == 1 else { return }
        result = PencilStroke.convert(out)
    }
}

extension PencilStroke {
    /// Runs the shared stroke recognizer on the complete stroke and keeps the
    /// recognizer's start/end anchors (for lines these already exclude a single
    /// isolated lift-off outlier sample that `recognize` drops internally).
    static func recognizeDetailed(_ raw: [CGPoint]) -> (stroke: PencilStroke, start: CGPoint, end: CGPoint)? {
        guard raw.count >= 2 else { return nil }
        let points = raw.map { rad_uv(u: Double($0.x), v: Double($0.y)) }
        var stroke = rad_stroke()
        guard rad_recognize_stroke_v1(points, UInt32(points.count), &stroke) == 1,
              let converted = convert(stroke) else { return nil }
        return (converted,
                CGPoint(x: stroke.start.u, y: stroke.start.v),
                CGPoint(x: stroke.end.u, y: stroke.end.v))
    }
}

extension Rad3DCoreBridge {
    /// Evaluates a sketch command on an independent candidate session derived
    /// from `self` at `baseRevision`. Never mutates `self` or throws; returns
    /// the solved draft for `command.id` on success.
    func solveSketchPreview(_ command: SketchCommand, baseRevision: UInt64) -> Draft? {
        guard let data = try? JSONEncoder().encode(command),
              let json = String(data: data, encoding: .utf8),
              let candidate = try? sketchCommand(json, revision: baseRevision),
              let text = try? candidate.sketchesJSON(),
              let snapshots = try? JSONDecoder().decode([SketchSnapshot].self, from: Data(text.utf8)),
              let snapshot = snapshots.first(where: { $0.id == command.id }) else { return nil }
        return Draft(snapshot: snapshot)
    }

    /// Solves a drag target without requiring synchronous access to the actor
    /// that owns the document bridge. The source draft (geometry, plane and
    /// constraints) is staged into a fresh local session with an unbound plane
    /// copy, solved by the shared solver, and transplanted back onto `source` so
    /// `id`, `support`, `planeIndex` and selection remain those of the document.
    static func solveSketchPreviewIsolated(_ source: Draft, command: SketchCommand) -> Draft? {
        let seed = Rad3DCoreBridge()
        var put = SketchCommand.put(source)
        put.id = 0
        put.support = nil
        guard let putData = try? JSONEncoder().encode(put),
              let putJSON = String(data: putData, encoding: .utf8),
              let staged = try? seed.sketchCommand(putJSON, revision: seed.revision()),
              let text = try? staged.sketchesJSON(),
              let snapshots = try? JSONDecoder().decode([SketchSnapshot].self, from: Data(text.utf8)),
              snapshots.count == 1, let stagedSnapshot = snapshots.first else { return nil }
        var local = command
        local.id = stagedSnapshot.id
        guard let solved = staged.solveSketchPreview(local, baseRevision: staged.revision()) else { return nil }
        var result = source
        result.profiles = solved.profiles
        result.constraints = solved.constraints
        result.remainingDof = solved.remainingDof
        result.overConstrained = solved.overConstrained
        result.analysisFailed = solved.analysisFailed
        return result
    }
}
