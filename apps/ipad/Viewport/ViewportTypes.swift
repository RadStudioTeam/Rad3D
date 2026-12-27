import SwiftUI
import MetalKit

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
/// Test-only probe: timestamps of real MTKView draw calls while a harness
/// drives camera changes. It never affects the production pipeline.
enum ViewportFrameProbe {
    static var active = false
    static var stamps: [TimeInterval] = []
    /// Test-only monotonic draw sequence (reset by begin()). Zero effect when inactive.
    static private(set) var drawCount: UInt64 = 0
    /// Bounded ring of recent draw submissions: (sequence, referenceDate stamp,
    /// committed mesh identity, preview buffer identity). Only filled while active.
    static private(set) var drawLog: [(seq: UInt64, stamp: TimeInterval, meshID: UUID?, previewID: UUID?)] = []
    static func begin() {
        stamps = []
        drawCount = 0
        drawLog = []
        active = true
    }
    static func record() { record(meshID: nil, previewID: nil) }
    static func record(meshID: UUID?, previewID: UUID?) {
        guard active else { return }
        let now = Date().timeIntervalSinceReferenceDate
        stamps.append(now)
        drawCount &+= 1
        drawLog.append((drawCount, now, meshID, previewID))
        if drawLog.count > 512 { drawLog.removeFirst(drawLog.count - 512) }
    }
    static func finish() -> [TimeInterval] { active = false; return stamps }
    /// First draw submitted strictly after `seq` matching the optional mesh/preview IDs.
    static func firstDraw(after seq: UInt64, meshID: UUID? = nil, previewID: UUID? = nil)
        -> (seq: UInt64, stamp: TimeInterval)? {
        for entry in drawLog where entry.seq > seq {
            if let meshID, entry.meshID != meshID { continue }
            if let previewID, entry.previewID != previewID { continue }
            return (entry.seq, entry.stamp)
        }
        return nil
    }
}
#endif

enum Direction: String, CaseIterable {
    case top, bottom, front, back, left, right
    var title: String {
        switch self {
        case .top: return AppText.text("Top view")
        case .bottom: return AppText.text("Bottom view")
        case .front: return AppText.text("Front view")
        case .back: return AppText.text("Back view")
        case .left: return AppText.text("Left view")
        case .right: return AppText.text("Right view")
        }
    }
    var camera: Camera {
        switch self {
        case .top: return Camera(yaw: 0, tilt: 0)
        case .bottom: return Camera(yaw: 0, tilt: .pi)
        case .front: return Camera(yaw: 0, tilt: -.pi/2)
        case .back: return Camera(yaw: .pi, tilt: -.pi/2)
        case .left: return Camera(yaw: .pi/2, tilt: -.pi/2)
        case .right: return Camera(yaw: -.pi/2, tilt: -.pi/2)
        }
    }
}

typealias PickID = SIMD2<UInt32>
enum PickKind: Int32, CaseIterable {
    case face, edge, vertex, body
    var label: String {
        switch self {
        case .face: return AppText.text("Face")
        case .edge: return AppText.text("Edge")
        case .vertex: return AppText.text("Point")
        case .body: return AppText.text("Body")
        }
    }
}

struct Selection: Equatable {
    var kind: PickKind = .face {
        didSet {
            ids.removeAll()
            // Shapr3D-like edge picking: a second tap adds to the same edge set;
            // the explicit multi-select toggle can still turn it off. Explicit
            // multi-selection passed to init/measurement stays untouched.
            if kind == .edge {
                multiple = true
            } else if oldValue == .edge {
                multiple = false
            }
        }
    }
    var multiple = false {
        didSet { if !multiple { ids = Array(ids.suffix(1)) } }
    }
    var ids: [PickID] = []

    // PickKind raw values (face=0, edge=1, vertex=2, body=3) differ from the
    // RAD_SEL3D_* C ABI enums. Always convert explicitly with switch.
    static func cKind(_ kind: PickKind) -> UInt32 {
        switch kind {
        case .face: return RAD_SEL3D_FACE
        case .edge: return RAD_SEL3D_EDGE
        case .vertex: return RAD_SEL3D_VERTEX
        case .body: return RAD_SEL3D_BODY
        }
    }

    static func pickKind(forCKind cKind: UInt32) -> PickKind? {
        switch cKind {
        case RAD_SEL3D_FACE: return .face
        case RAD_SEL3D_EDGE: return .edge
        case RAD_SEL3D_VERTEX: return .vertex
        case RAD_SEL3D_BODY: return .body
        default: return nil // RAD_SEL3D_NONE and RAD_SEL3D_REGION have no PickKind.
        }
    }

    /// Single shared policy entry backed by core `rad_selection3d_apply_v2`.
    /// `hitKind` must be `RAD_SEL3D_NONE` only for a real blank-space miss
    /// (never inferred from `body == 0` or `element == 0`). Returns the policy
    /// output after applying it in strict `kind -> multiple -> ids` order, or
    /// `nil` when the C call fails (atomic: `self` is left untouched).
    mutating func applyPolicy(hitKind: UInt32, hitBody: UInt32 = 0, hitElement: UInt32 = 0,
                              pointer: UInt32, event: UInt32,
                              edgeTool: Bool = false, regionPick: Bool = false,
                              planePick: Bool = false, multiFace: Bool = false) -> rad_selection3d_output? {
        var input = rad_selection3d_input()
        input.hit.body = hitBody
        input.hit.element = hitElement
        input.hit.kind = hitKind
        input.pointer = pointer
        input.event = event
        input.edge_tool = edgeTool ? 1 : 0
        input.region_pick = regionPick ? 1 : 0
        input.plane_pick = planePick ? 1 : 0
        input.multi_face = multiFace ? 1 : 0
        input.multiple = multiple ? 1 : 0
        input.count = UInt32(ids.count)
        input.selection_kind = Selection.cKind(kind)

        let currentKind = Selection.cKind(kind)
        let itemKind = currentKind == RAD_SEL3D_REGION ? RAD_SEL3D_EDGE : currentKind
        let inItems = ids.map { rad_selection3d_item(body: $0.x, element: $0.y, kind: itemKind) }
        let capacity = max(UInt32(ids.count) + 64, 128)
        var outItems = [rad_selection3d_item](repeating: rad_selection3d_item(body: 0, element: 0, kind: 0),
                                              count: Int(capacity))
        var out = rad_selection3d_output()
        let ok: Int32 = inItems.withUnsafeBufferPointer { inBuffer in
            outItems.withUnsafeMutableBufferPointer { outBuffer in
                withUnsafePointer(to: &input) { inputPointer in
                    withUnsafeMutablePointer(to: &out) { outPointer in
                        rad_selection3d_apply_v2(inBuffer.baseAddress, outBuffer.baseAddress,
                                                 capacity, inputPointer, outPointer)
                    }
                }
            }
        }
        guard ok == 1 else { return nil }

        let nextKind: PickKind
        if let mapped = Selection.pickKind(forCKind: out.selection_kind) {
            nextKind = mapped
        } else if edgeTool {
            // Keep `.edge` alive on CLEAR/toggle-empty so external observers do
            // not drop the dedicated edge tool when kind leaves `.edge`.
            nextKind = .edge
        } else {
            nextKind = kind
        }
        if kind != nextKind { kind = nextKind }
        multiple = out.multiple != 0
        if out.selection_kind == RAD_SEL3D_REGION {
            // Region highlight is owned by the platform region callback, not by
            // solid subshape IDs in `selection.ids`.
            ids = []
        } else {
            ids = (0..<Int(out.count)).map { PickID(outItems[$0].body, outItems[$0].element) }
        }
        return out
    }

    mutating func tap(_ id: PickID) {
        if kind == .body {
            let body = PickID(id.x, 0)
            if multiple {
                if let i = ids.firstIndex(of: body) { ids.remove(at: i) } else { ids.append(body) }
            } else {
                ids = [body]
            }
            return
        }
        let capacity = UInt32(max(8, ids.count + 1))
        var items = ids.map { rad_ref3d(body:$0.x, element:$0.y) }
        items.append(contentsOf: repeatElement(rad_ref3d(body:0, element:0),
                                               count:Int(capacity) - items.count))
        let count = items.withUnsafeMutableBufferPointer { buffer in
            rad_selection3d_tap_v1(buffer.baseAddress, UInt32(ids.count), capacity,
                                   id.x, id.y, multiple ? 1 : 0)
        }
        ids = (0..<Int(count)).map { PickID(items[$0].body, items[$0].element) }
    }

    /// Pure smart-pick candidate priority: nearest vertex within its tighter
    /// radius > nearest edge > face under the ray; all zero-elements is blank.
    /// GPU subshape IDs from `pick` have `element != 0` iff they hit.
    static func smartPriority(vertex: PickID, edge: PickID, face: PickID) -> (id: PickID, kind: PickKind, cKind: UInt32)? {
        if vertex.y != 0 { return (vertex, .vertex, RAD_SEL3D_VERTEX) }
        if edge.y != 0 { return (edge, .edge, RAD_SEL3D_EDGE) }
        if face.y != 0 { return (face, .face, RAD_SEL3D_FACE) }
        return nil
    }

    /// Legacy tuple wrapper sharing the v2 policy path. In this tuple API
    /// `.zero` is the historical "no hit" sentinel; product code with an
    /// explicit resolved kind calls `applyPolicy` directly instead.
    mutating func canvasTap(_ hit: (PickID, PickKind), pencil: Bool, twice: Bool = false) {
        let (id, target) = hit
        let hitKind = id == .zero ? RAD_SEL3D_NONE : Selection.cKind(target)
        _ = applyPolicy(hitKind: hitKind, hitBody: id.x, hitElement: id.y,
                        pointer: pencil ? RAD_POINTER3D_PEN : RAD_POINTER3D_FINGER,
                        event: twice ? RAD_EVT3D_DOUBLE_TAP : RAD_EVT3D_TAP,
                        edgeTool: false, regionPick: false, planePick: false,
                        multiFace: multiple)
    }

    mutating func selectBody(_ body: UInt32) {
        if kind != .body { kind = .body }
        multiple = false
        ids = [PickID(body, 0)]
    }
}

extension Selection {
    /// IDs handed to the viewport highlight shader. A whole-body selection is
    /// represented by one `(body, 0)` marker per body; expanding it into every
    /// face ID made each camera frame rebuild a huge GPU buffer and run a
    /// linear `containsID` scan per vertex/edge. The shader treats `element == 0`
    /// as a body wildcard for faces, so this stays O(1) per vertex.
    var highlightIDs: [PickID] {
        if kind == .body { return ids.map { PickID($0.x, 0) } }
        return ids
    }
}

/// Pan recognizer that stays in `.possible` until the touch travels at least
/// `minimumDistance` points. Pencil pan slop is otherwise tiny, letting hand
/// jitter on a double tap start a face pull or handle drag. Releases below the
/// threshold never enter `.began` and leave selection/preview untouched.
final class ThresholdPanGestureRecognizer: UIPanGestureRecognizer {
    var minimumDistance: CGFloat = 6
    var resetHandler: (() -> Void)?
    private var startLocation: CGPoint?
    private var thresholdMet = false

    override func reset() {
        super.reset()
        startLocation = nil
        thresholdMet = false
        resetHandler?()
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent) {
        let activeCount = event.touches(for: self)?.filter { $0.phase != .ended && $0.phase != .cancelled }.count ?? touches.count
        if !thresholdMet, activeCount > maximumNumberOfTouches {
            state = .failed
            return
        }
        super.touchesBegan(touches, with: event)
        if startLocation == nil, let touch = touches.first {
            startLocation = touch.location(in: view)
        }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent) {
        if thresholdMet {
            super.touchesMoved(touches, with: event)
            return
        }
        let activeCount = event.touches(for: self)?.filter { $0.phase != .ended && $0.phase != .cancelled }.count ?? numberOfTouches
        if activeCount > maximumNumberOfTouches {
            state = .failed
            return
        }
        guard let start = startLocation, let location = touches.first?.location(in: view),
              hypot(location.x - start.x, location.y - start.y) >= minimumDistance else { return }
        thresholdMet = true
        super.touchesMoved(touches, with: event)
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent) {
        // Below threshold UIKit is still in .possible and fails cleanly here
        // without sending any target action for .failed.
        super.touchesEnded(touches, with: event)
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent) {
        super.touchesCancelled(touches, with: event)
    }
}

struct Camera: Equatable {
    var yaw: Float = -0.46
    var tilt: Float = -0.94
    var scale: CGFloat = 1
    var offset: CGSize = .zero

    func rotate(_ p: SIMD3<Double>) -> SIMD3<Double> {
        let a = Double(yaw), b = Double(tilt)
        let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
        return SIMD3(xy.x, cos(b) * xy.y - sin(b) * p.z, sin(b) * xy.y + cos(b) * p.z)
    }

    /// Camera facing straight at a sketch plane (plane normal maps to +viewZ).
    /// Preserves 2D canvas roll around world Z for horizontal planes.
    static func facingSketchPlane(_ plane: SketchPlane, roll: CGFloat = 0) -> Camera {
        let raw = plane.normalSIMD
        let length = simd_length(raw)
        guard length > 1e-9 else { return Camera(yaw: Float(-roll), tilt: 0) }
        let n = raw / length
        let xy = hypot(n.x, n.y)
        let yaw: Float
        let tilt: Float
        if xy > 1e-6 {
            yaw = Float(atan2(-n.x, -n.y))
            tilt = Float(atan2(-xy, n.z))
        } else if n.z >= 0 {
            yaw = Float(-roll)
            tilt = 0
        } else {
            yaw = Float(roll)
            tilt = .pi
        }
        return Camera(yaw: yaw, tilt: tilt)
    }

    /// Align the 3D inspection camera to the current 2D sketch view so starting
    /// a single-finger orbit begins from the exact sketch position and scale.
    static func matchingSketchDraft(_ draft: Draft, mesh: SceneMesh, viewport: CGSize) -> Camera {
        var cam = facingSketchPlane(draft.plane, roll: draft.rotation)
        let shortSide = min(viewport.width, viewport.height)
        guard shortSide > 1, mesh.radius > 1e-6 else { return cam }
        let targetScale = draft.scale * CGFloat(mesh.radius) / (120 * 0.415)
        cam.scale = min(100, max(0.1, targetScale))
        let worldCenter = draft.plane.world(SketchUV(u: Double(draft.center.x), v: Double(draft.center.y)))
        let projected = cam.project(worldCenter, mesh: mesh, viewport: viewport)
        if projected.x.isFinite && projected.y.isFinite {
            let desiredX = viewport.width / 2 + draft.offset.width
            let desiredY = viewport.height / 2 + draft.offset.height
            cam.offset = CGSize(width: desiredX - projected.x, height: desiredY - projected.y)
        }
        return cam
    }

    func project(_ world: SIMD3<Double>, mesh: SceneMesh, viewport: CGSize) -> CGPoint {
        let p = (world - mesh.center) / mesh.radius
        let a = Double(yaw), b = Double(tilt)
        let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
        let viewY = cos(b) * xy.y - sin(b) * p.z
        let fit = 0.415 * Double(min(viewport.width, viewport.height)) * Double(scale)
        return CGPoint(x: viewport.width / 2 + offset.width + CGFloat(xy.x * fit),
                       y: viewport.height / 2 + offset.height - CGFloat(viewY * fit))
    }

    // Rebase the same world-to-screen transform when a commit changes mesh bounds.
    mutating func reframe(from old: SceneMesh, to new: SceneMesh, viewport: CGSize) {
        guard min(viewport.width, viewport.height) > 0 else { return }
        let center = project(new.center, mesh: old, viewport: viewport)
        offset = CGSize(width: center.x - viewport.width / 2, height: center.y - viewport.height / 2)
        scale *= CGFloat(new.radius / old.radius)
    }

    mutating func drag(_ delta: CGPoint, fingers: Int) {
        switch fingers {
        case 1:
            yaw += Float(delta.x) * 0.009
            tilt += Float(delta.y) * 0.009
        case 2:
            offset.width += delta.x
            offset.height += delta.y
        default:
            return
        }
    }

    mutating func zoom(_ factor: CGFloat, around anchor: CGSize = .zero) {
        let next = min(100, max(0.1, scale * factor))
        offset.width = anchor.width + (offset.width - anchor.width) * next / scale
        offset.height = anchor.height + (offset.height - anchor.height) * next / scale
        scale = next
    }

    func pointsPerMM(radius: Double, viewport: CGSize) -> Double {
        let shortSide = Double(min(viewport.width, viewport.height))
        guard shortSide > 0, radius > 0, scale > 0 else { return 1 }
        return 0.415 * shortSide * Double(scale) / radius
    }

    /// Adaptive 1-2-5 grid step in millimetres: shrinks as the view zooms in
    /// and grows as the view zooms out, matching 2D `Draft.gridInterval`.
    func gridStepMM(radius: Double, viewport: CGSize) -> Double {
        Self.gridInterval(pointsPerMM: pointsPerMM(radius: radius, viewport: viewport))
    }

    static func gridInterval(pointsPerMM: Double) -> Double {
        let minimum = 8.0 / max(0.001, pointsPerMM)
        let decade = pow(10.0, floor(log10(minimum)))
        return [1.0, 2.0, 5.0, 10.0].map { $0 * decade }.first { $0 >= minimum } ?? decade * 10.0
    }

    static func snapToGrid(_ value: Double, step: Double) -> Double {
        guard value.isFinite, step.isFinite, step > 0 else { return value }
        let snapped = (value / step).rounded() * step
        let cleaned = (snapped * 1_000_000).rounded() / 1_000_000
        return cleaned == 0 ? 0 : cleaned
    }
}

struct AxisIndicator: View {
    let camera: Camera
    var body: some View {
        Canvas { ctx, size in
            let origin = CGPoint(x: size.width/2, y: size.height/2)
            let a = camera.yaw, b = camera.tilt
            let axes: [(String, Color, SIMD3<Float>)] = [
                ("X", .red, SIMD3(cos(a), sin(a)*cos(b), sin(a)*sin(b))),
                ("Y", .green, SIMD3(-sin(a), cos(a)*cos(b), cos(a)*sin(b))),
                ("Z", .blue, SIMD3(0, -sin(b), cos(b)))
            ]
            for (label, color, v) in axes.sorted(by: { $0.2.z < $1.2.z }) {
                let end = CGPoint(x: origin.x + 42 * CGFloat(v.x), y: origin.y - 42 * CGFloat(v.y))
                var path = Path()
                path.move(to: origin)
                path.addLine(to: end)
                ctx.stroke(path, with: .color(color), lineWidth: 2)
                ctx.fill(Path(ellipseIn: CGRect(x: end.x-10,y: end.y-10,width: 20,height: 20)),
                         with: .color(color))
                ctx.draw(Text(label).font(.caption.bold()).foregroundColor(.white), at: end)
            }
        }.frame(width: 116,height: 116).accessibilityLabel(AppText.text("3D axes: red X, green Y, blue Z"))
    }
}

struct SceneMesh {
    let revision: UInt64
    let buffers: [String: Data]
    let metrics: [Rad3DMetric]
    let center: SIMD3<Double>
    let radius: Double
    /// Memoized per mesh value. Every new snapshot creates a fresh mesh and
    /// therefore a fresh memo; camera-only SwiftUI updates share this one.
    private let measurementMemo = SceneMeshMeasurementMemo()

    init(center: SIMD3<Double>, radius: Double) {
        revision = 0
        buffers = [:]
        metrics = []
        self.center = center
        self.radius = max(0.001, radius)
    }

    init(revision: UInt64, buffers: [String: Data]) {
        self.revision = revision
        self.buffers = buffers
        metrics = buffers["metrics"]?.withUnsafeBytes { Array($0.bindMemory(to: Rad3DMetric.self)) } ?? []
        var low = SIMD3<Double>(repeating: .infinity)
        var high = SIMD3<Double>(repeating: -.infinity)
        if let data = buffers["vertices"], data.count % 12 == 0 {
            data.withUnsafeBytes { raw in
                let values = raw.bindMemory(to: Float.self)
                for i in stride(from: 0, to: values.count, by: 3) {
                    let p = SIMD3<Double>(Double(values[i]), Double(values[i + 1]), Double(values[i + 2]))
                    low = simd_min(low, p)
                    high = simd_max(high, p)
                }
            }
        }
        if low.x.isFinite {
            center = (low + high) / 2
            radius = max(0.001, simd_length(high - low) / 2)
        } else {
            center = .zero
            radius = 1
        }
    }

    func bodyBounds(_ id: Int32) -> (center: SIMD3<Double>, half: SIMD3<Double>)? {
        guard let vertices = buffers["vertices"], let faces = buffers["faces"],
              vertices.count % 36 == 0, faces.count == vertices.count / 36 * 8 else { return nil }
        var low = SIMD3<Double>(repeating:.infinity)
        var high = SIMD3<Double>(repeating:-.infinity)
        vertices.withUnsafeBytes { raw in
            faces.withUnsafeBytes { ids in
                let values = raw.bindMemory(to:Float.self)
                let refs = ids.bindMemory(to:rad_ref3d.self)
                for i in refs.indices where refs[i].body == UInt32(id) {
                    for j in stride(from:i*9,to:i*9+9,by:3) {
                        let point = SIMD3(Double(values[j]),Double(values[j+1]),Double(values[j+2]))
                        low = simd_min(low,point)
                        high = simd_max(high,point)
                    }
                }
            }
        }
        guard low.x.isFinite else { return nil }
        return ((low+high)/2,(high-low)/2)
    }

    /// Bounding quad (in the sketch plane's U/V basis) of one planar face's
    /// triangles. Used only as the source shape for the plane-entry
    /// transition; it never changes picking or the stored sketch geometry.
    func faceQuadCorners(body: UInt32, face: UInt32, plane: SketchPlane) -> [SIMD3<Double>]? {
        guard let vertices = buffers["vertices"], let faces = buffers["faces"],
              vertices.count % 36 == 0, faces.count == vertices.count / 36 * 8 else { return nil }
        let origin = plane.originSIMD, right = plane.rightSIMD, up = plane.upSIMD
        var lowU = Double.infinity, highU = -Double.infinity
        var lowV = Double.infinity, highV = -Double.infinity
        var found = false
        vertices.withUnsafeBytes { raw in
            faces.withUnsafeBytes { ids in
                let values = raw.bindMemory(to: Float.self)
                let refs = ids.bindMemory(to: rad_ref3d.self)
                for tri in refs.indices where refs[tri].body == body && refs[tri].element == face {
                    found = true
                    let base = tri * 9
                    for k in stride(from: base, to: base + 9, by: 3) {
                        let p = SIMD3(Double(values[k]), Double(values[k + 1]), Double(values[k + 2])) - origin
                        let u = simd_dot(p, right), v = simd_dot(p, up)
                        lowU = min(lowU, u); highU = max(highU, u)
                        lowV = min(lowV, v); highV = max(highV, v)
                    }
                }
            }
        }
        guard found, highU - lowU > 1e-6, highV - lowV > 1e-6 else { return nil }
        return [SketchUV(u: lowU, v: lowV), SketchUV(u: highU, v: lowV),
                SketchUV(u: highU, v: highV), SketchUV(u: lowU, v: highV)]
            .map { plane.world($0) }
    }

    /// Bounding-box center of one face's triangles in world coordinates so the
    /// push-pull arrow and dimension pill sit cleanly at the visual center of
    /// the selected planar face rather than the plane's arbitrary UV origin.
    func faceHandleCenter(body: UInt32, face: UInt32) -> SIMD3<Double>? {
        guard let vertices = buffers["vertices"], let faces = buffers["faces"],
              vertices.count % 36 == 0, faces.count == vertices.count / 36 * 8 else { return nil }
        var low = SIMD3<Double>(repeating: .infinity)
        var high = SIMD3<Double>(repeating: -.infinity)
        var found = false
        vertices.withUnsafeBytes { raw in
            faces.withUnsafeBytes { ids in
                let values = raw.bindMemory(to: Float.self)
                let refs = ids.bindMemory(to: rad_ref3d.self)
                for tri in refs.indices where refs[tri].body == body && refs[tri].element == face {
                    found = true
                    let base = tri * 9
                    for k in stride(from: base, to: base + 9, by: 3) {
                        let p = SIMD3(Double(values[k]), Double(values[k + 1]), Double(values[k + 2]))
                        low = simd_min(low, p)
                        high = simd_max(high, p)
                    }
                }
            }
        }
        guard found, low.x.isFinite else { return nil }
        return (low + high) / 2
    }

    /// Camera orbit/pan and every SwiftUI body update re-read the selected
    /// measurement. Scanning every triangle for a whole-body selection on each
    /// of those frames made navigation visibly stutter, so results are keyed
    /// by mesh value, selection and precision. A new snapshot has a new memo.
    func measurement(_ selection: Selection, digits: Int) -> String {
        let key = SceneMeshMeasurementMemo.Key(kind: selection.kind.rawValue,
                                                ids: selection.ids, digits: digits)
        if let cached = measurementMemo.value(for: key) { return cached }
        let value = computeMeasurement(selection, digits: digits)
        measurementMemo.store(value, for: key)
        return value
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    /// Test-only observation that repeated UI reads hit the memo.
    var measurementMisses: Int { measurementMemo.misses }
#endif

    private func computeMeasurement(_ selection: Selection, digits: Int) -> String {
        let ids = Set(selection.ids)
        func number(_ value: Double) -> String { value.formatted(.number.precision(.fractionLength(digits))) }
        if selection.kind == .body {
            guard let vdata = buffers["vertices"], let fdata = buffers["faces"],
                  vdata.count % 36 == 0, fdata.count == vdata.count / 36 * 8,
                  !selection.ids.isEmpty else { return "" }
            let wanted = Set(selection.ids.map { $0.x })
            var low = SIMD3<Double>(repeating: .infinity)
            var high = SIMD3<Double>(repeating: -.infinity)
            var volume = 0.0
            var found = false
            vdata.withUnsafeBytes { rawV in
                fdata.withUnsafeBytes { rawF in
                    let values = rawV.bindMemory(to: Float.self)
                    let refs = rawF.bindMemory(to: rad_ref3d.self)
                    for tri in 0..<refs.count where wanted.contains(refs[tri].body) {
                        found = true
                        let base = tri * 9
                        let a = SIMD3<Double>(Double(values[base]), Double(values[base+1]), Double(values[base+2]))
                        let b = SIMD3<Double>(Double(values[base+3]), Double(values[base+4]), Double(values[base+5]))
                        let c = SIMD3<Double>(Double(values[base+6]), Double(values[base+7]), Double(values[base+8]))
                        low = simd_min(low, a); low = simd_min(low, b); low = simd_min(low, c)
                        high = simd_max(high, a); high = simd_max(high, b); high = simd_max(high, c)
                        volume += dot(a, cross(b, c)) / 6
                    }
                }
            }
            guard found else { return "" }
            let size = high - low
            return AppText.format("Size %@ × %@ × %@ mm · Volume %@ mm³",
                                  number(size.x), number(size.y), number(size.z), number(abs(volume)))
        }
        let items = metrics.filter { $0.kind == selection.kind.rawValue && ids.contains(PickID($0.body,$0.element)) }
        guard let a = items.first else { return "" }
        func position(_ m: Rad3DMetric) -> SIMD3<Double> { SIMD3(m.x,m.y,m.z) }
        func normal(_ m: Rad3DMetric) -> SIMD3<Double> { SIMD3(m.nx,m.ny,m.nz) }
        let total = number(items.reduce(0) { $0 + $1.size })
        switch selection.kind {
        case .edge:
            if items.count == 1 && a.diameter > 0 {
                return AppText.format("Diameter Ø%@ mm · Circumference %@ mm", number(a.diameter), total)
            }
            return AppText.format(items.count > 1 ? "Total length %@ mm" : "Edge length %@ mm", total)
        case .face:
            let area = AppText.format("Area %@ mm²", total)
            guard items.count == 2 else { return area }
            let b = items[1]
            guard abs(dot(normal(a), normal(b))) > 1 - 1e-10 else { return area + AppText.text(" · Select two parallel faces to measure") }
            let gap = abs(dot(position(b)-position(a),normal(a)))
            return AppText.format("Gap %@ mm · %@", number(gap), area)
        case .vertex:
            if items.count == 1 { return AppText.format("XYZ (%@, %@, %@) mm", number(a.x), number(a.y), number(a.z)) }
            guard items.count == 2 else { return AppText.text("Select two vertices to measure") }
            return AppText.format("Distance %@ mm", number(distance(position(a),position(items[1]))))
        case .body:
            return ""
        }
    }

    /// Computes a world-space handle origin and outward drag direction for a
    /// homogeneous set of selected edges on one body. Pulling along `+outward`
    /// fillets the edges; pushing along `-outward` chamfers them.
    func edgeHandleGeometry(edges wanted: [PickID]) -> (origin: SIMD3<Double>, outward: SIMD3<Double>)? {
        guard let target = wanted.last, target.x > 0, target.y > 0,
              let lines = buffers["segments"], let refs = buffers["edges"],
              lines.count % 24 == 0, refs.count == lines.count / 3 else { return nil }
        var origin: SIMD3<Double>?
        var tangent = SIMD3<Double>(0, 0, 1)
        var longest = -1.0
        lines.withUnsafeBytes { raw in
            refs.withUnsafeBytes { keys in
                for i in 0..<(lines.count / 24) {
                    let body = keys.loadUnaligned(fromByteOffset: i * 8, as: UInt32.self)
                    let element = keys.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                    guard target == PickID(body, element) else { continue }
                    let base = i * 24
                    func endpoint(_ offset: Int) -> SIMD3<Double> {
                        func value(_ axis: Int) -> Double {
                            Double(raw.loadUnaligned(fromByteOffset: base + (offset + axis) * 4, as: Float.self))
                        }
                        return SIMD3(value(0), value(1), value(2))
                    }
                    let a = endpoint(0), b = endpoint(3)
                    let lenSq = simd_length_squared(b - a)
                    if lenSq > longest {
                        longest = lenSq
                        origin = (a + b) * 0.5
                        let len = sqrt(lenSq)
                        if len > 1e-7 { tangent = (b - a) / len }
                    }
                }
            }
        }
        guard let anchor = origin else { return nil }

        // Combine outward normals of adjacent planar faces passing through the edge.
        var normalSum = SIMD3<Double>.zero
        var adjacentCount = 0
        for m in metrics where m.kind == 0 && m.body == target.x {
            let n = SIMD3<Double>(m.nx, m.ny, m.nz)
            let nLen = simd_length(n)
            guard nLen > 0.99 else { continue }
            let unitN = n / nLen
            if abs(simd_dot(unitN, tangent)) > 0.35 { continue }
            let facePoint = SIMD3<Double>(m.x, m.y, m.z)
            let planeDistance = abs(simd_dot(anchor - facePoint, unitN))
            if planeDistance <= 0.5 {
                normalSum += unitN
                adjacentCount += 1
            }
        }
        func orthogonalized(_ raw: SIMD3<Double>) -> SIMD3<Double>? {
            let projected = raw - simd_dot(raw, tangent) * tangent
            let len = simd_length(projected)
            return len > 1e-5 ? projected / len : nil
        }
        if adjacentCount >= 2, let outward = orthogonalized(normalSum) {
            return (anchor, outward)
        }
        let bodyCenter = bodyBounds(Int32(target.x))?.center ?? center
        let radial = anchor - bodyCenter
        if let radialUnit = orthogonalized(radial) {
            if adjacentCount == 1, let faceUnit = orthogonalized(normalSum),
               let blended = orthogonalized(faceUnit + radialUnit) {
                return (anchor, blended)
            }
            return (anchor, radialUnit)
        }
        if adjacentCount >= 1, let outward = orthogonalized(normalSum) {
            return (anchor, outward)
        }
        let fallback = abs(tangent.z) < 0.9 ? SIMD3<Double>(0, 0, 1) : SIMD3<Double>(1, 0, 0)
        return (anchor, orthogonalized(fallback) ?? SIMD3<Double>(0, 0, 1))
    }
}

/// Per-SceneMesh measurement cache. `SceneMesh` is copied through SwiftUI
/// state on every frame; the class reference (and its entries) survive those
/// copies, while a freshly decoded/previewed mesh gets an independent cache.
private final class SceneMeshMeasurementMemo: @unchecked Sendable {
    struct Key: Hashable {
        let kind: Int32
        let ids: [PickID]
        let digits: Int
    }

    private let lock = NSLock()
    private var values: [Key: String] = [:]
    private var order: [Key] = []
    private let capacity = 16
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private var missCount = 0
    var misses: Int {
        lock.lock(); defer { lock.unlock() }
        return missCount
    }
#endif

    func value(for key: Key) -> String? {
        lock.lock(); defer { lock.unlock() }
        if let value = values[key] { return value }
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        missCount += 1
#endif
        return nil
    }

    func store(_ value: String, for key: Key) {
        lock.lock(); defer { lock.unlock() }
        if values[key] == nil { order.append(key) }
        values[key] = value
        while order.count > capacity, let old = order.first {
            order.removeFirst()
            values.removeValue(forKey: old)
        }
    }
}

// Same orthographic projection as rotatePoint() in the Metal shader.
struct FaceDrag {
    let id: PickID
    let origin: CGPoint
    let gridStep: Double
    private let shared: rad_face_drag

    var axis: SIMD2<Double> { SIMD2(shared.axis_x, shared.axis_y) }
    var pointsPerMM: Double { shared.points_per_mm }
    var frontFacing: Bool { shared.front_facing != 0 }

    init(id: PickID, origin: CGPoint, normal n: SIMD3<Double>, camera: Camera,
         viewport: CGSize, radius: Float) {
        self.id = id
        self.origin = origin
        self.gridStep = camera.gridStepMM(radius: Double(radius), viewport: viewport)
        var drag = rad_face_drag()
        _ = rad_face_drag_init_v1(&drag, id.x, id.y, Double(origin.x), Double(origin.y),
                                  n.x, n.y, n.z, Double(camera.yaw), Double(camera.tilt),
                                  Double(camera.scale), Double(viewport.width),
                                  Double(viewport.height), Double(radius))
        shared = drag
    }

    func distance(to point: CGPoint) -> Double {
        rad_face_drag_distance_v1(shared, Double(point.x), Double(point.y))
    }

    /// Quantizes the projected drag distance to multiples of the current view's
    /// adaptive grid unit (keeping the shared 3 px dead zone).
    func gridDistance(to point: CGPoint) -> Double {
        guard shared.valid != 0, point.x.isFinite, point.y.isFinite else { return 0 }
        let dx = Double(point.x) - shared.origin_x
        let dy = Double(point.y) - shared.origin_y
        let along = dx * shared.axis_x + dy * shared.axis_y
        if abs(along) < 3 { return 0 }
        let rawMM = along / max(0.01, shared.points_per_mm)
        return Camera.snapToGrid(rawMM, step: gridStep)
    }
}

struct MoveHandles {
    struct Knob {
        let index: Int
        let point: CGPoint
        let drag: FaceDrag
    }
    let center: CGPoint
    let knobs: [Knob]

    init(center: CGPoint, camera: Camera, size: CGSize, radius: Double,
         normal: SIMD3<Double>? = nil) {
        self.center = center
        knobs = (normal == nil ? [0,1,2] : [3]).compactMap { i -> Knob? in
            var direction = SIMD3<Double>.zero
            if let normal { direction = normal } else { direction[i] = 1 }
            let drag = FaceDrag(id:.zero, origin:center, normal:direction, camera:camera,
                                viewport:size, radius:Float(radius))
            guard !drag.frontFacing else { return nil }
            let point = CGPoint(x:center.x + 78 * drag.axis.x, y:center.y + 78 * drag.axis.y)
            return Knob(index:i, point:point, drag:drag)
        }
    }

    func hit(_ p: CGPoint) -> Knob? {
        func distance(_ k: Knob) -> CGFloat { hypot(p.x-k.point.x,p.y-k.point.y) }
        guard let k = knobs.min(by: { distance($0) < distance($1) }), distance(k) <= 22 else { return nil }
        return k
    }

    var overlay: some View {
        Canvas { ctx, _ in
            for k in knobs {
                let color = [Color.red, .green, .blue, .accentColor][k.index]
                var path = Path()
                path.move(to:center); path.addLine(to:k.point)
                ctx.stroke(path, with:.color(color), lineWidth:3)
                ctx.fill(Path(ellipseIn:CGRect(x:k.point.x-16,y:k.point.y-16,width:32,height:32)), with:.color(color))
                ctx.draw(Text(["X","Y","Z","N"][k.index]).bold().foregroundColor(.white), at:k.point)
            }
        }.allowsHitTesting(false)
    }
}

enum SurfaceStyle: Int, CaseIterable {
    case shaded, matte, normals
    var name: String { [AppText.text("Shaded"), AppText.text("Matte"), AppText.text("Normals")][rawValue] }
}
