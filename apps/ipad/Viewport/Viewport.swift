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
    case top = "顶视", bottom = "底视", front = "前视", back = "后视", left = "左视", right = "右视"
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
        case .face: return "面"
        case .edge: return "边"
        case .vertex: return "点"
        case .body: return "实体"
        }
    }
}

struct Selection {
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

struct Camera {
    var yaw: Float = -0.46
    var tilt: Float = -0.94
    var scale: CGFloat = 1
    var offset: CGSize = .zero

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
        let next = min(12, max(0.2, scale * factor))
        offset.width = anchor.width + (offset.width - anchor.width) * next / scale
        offset.height = anchor.height + (offset.height - anchor.height) * next / scale
        scale = next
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
        }.frame(width: 116,height: 116).accessibilityLabel("三维坐标轴，红 X，绿 Y，蓝 Z")
    }
}

struct SceneMesh {
    let revision: UInt64
    let buffers: [String: Data]
    let metrics: [Rad3DMetric]
    let center: SIMD3<Double>
    let radius: Double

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

    func measurement(_ selection: Selection, digits: Int) -> String {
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
            return "尺寸 \(number(size.x)) × \(number(size.y)) × \(number(size.z)) mm · 体积 \(number(abs(volume))) mm³"
        }
        let items = metrics.filter { $0.kind == selection.kind.rawValue && ids.contains(PickID($0.body,$0.element)) }
        guard let a = items.first else { return "" }
        func position(_ m: Rad3DMetric) -> SIMD3<Double> { SIMD3(m.x,m.y,m.z) }
        func normal(_ m: Rad3DMetric) -> SIMD3<Double> { SIMD3(m.nx,m.ny,m.nz) }
        let total = number(items.reduce(0) { $0 + $1.size })
        switch selection.kind {
        case .edge:
            if items.count == 1 && a.diameter > 0 { return "直径 Ø\(number(a.diameter)) mm · 周长 \(total) mm" }
            return (items.count > 1 ? "总长 " : "边长 ") + total + " mm"
        case .face:
            let area = "面积 \(total) mm²"
            guard items.count == 2 else { return area }
            let b = items[1]
            guard abs(dot(normal(a), normal(b))) > 1 - 1e-10 else { return area + " · 请选择两个平行平面测距" }
            let gap = abs(dot(position(b)-position(a),normal(a)))
            return "间距 \(number(gap)) mm · " + area
        case .vertex:
            if items.count == 1 { return "XYZ (\(number(a.x)), \(number(a.y)), \(number(a.z))) mm" }
            guard items.count == 2 else { return "请选择两个顶点测距" }
            return "距离 \(number(distance(position(a),position(items[1])))) mm"
        case .body:
            return ""
        }
    }
}

// Same orthographic projection as rotatePoint() in the Metal shader.
struct FaceDrag {
    let id: PickID
    let origin: CGPoint
    private let shared: rad_face_drag

    var axis: SIMD2<Double> { SIMD2(shared.axis_x, shared.axis_y) }
    var pointsPerMM: Double { shared.points_per_mm }
    var frontFacing: Bool { shared.front_facing != 0 }

    init(id: PickID, origin: CGPoint, normal n: SIMD3<Double>, camera: Camera,
         viewport: CGSize, radius: Float) {
        self.id = id
        self.origin = origin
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
    var name: String { ["着色", "哑光", "法线"][rawValue] }
}

struct Viewport: UIViewRepresentable {
    let mesh: SceneMesh
    let identity: UUID
    let grid: Bool
    var surfaceStyle: SurfaceStyle = .shaded
    var visibleEdges = true
    var hiddenEdges = false
    @Binding var selection: Selection
    @Binding var camera: Camera
    var onShortcut: ((Bool) -> Void)?
    var allowPull = false
    var onPull: ((ModelEdit?,Bool) -> Void)?
    var pullPreview: SceneMesh?
    var pullPreviewID: UUID?
    let onFailure: (String) -> Void
    var sketchRegions: [SketchSnapshot] = []
    var sweepSection: ProfilePairPick?
    var pickingPair = false
    var pickingEdges = false
    var onRegionTap: ((SketchSnapshot, Int, SketchUV) -> Void)?
    var onRegionMiss: (() -> Void)?
    var onClearSelection: (() -> Void)?
    var onBlankPen: (() -> Void)?
    var pickSketchPlanes = false
    var onPlaneHover: ((Int?) -> Void)?
    var onSketchPlane: ((Int) -> Void)?
    var onSketchFace: ((PickID) -> Void)?
    var moveHandles: MoveHandles?
    var onMoveAxis: ((Int, Double?) -> Void)?
    var onMateFace: ((PickID) -> Void)?
    var onMovePoint: ((PickID) -> Void)?
    var extrudeDragEnabled = false
    var extrudeNormal: SIMD3<Double>?
    var onExtrudeCancel: (() -> Void)?
    var onExtrudeDragStart: (() -> Void)?
    var onExtrudeDrag: ((Double) -> Void)?
    var dedicatedEdgeTool: Bool = false
    var allowsBlankWorldPenSketch: Bool = false
    var onSelectionNotice: ((String?) -> Void)? = nil
    var onSelectionChange: ((Selection) -> Void)? = nil

    func makeUIView(context: Context) -> PlateView {
        let view = PlateView(frame: .zero, device: MTLCreateSystemDefaultDevice())
        do { try view.prepare(mesh, identity: identity) }
        catch { DispatchQueue.main.async { onFailure(error.localizedDescription) } }
        return view
    }

    func updateUIView(_ view: PlateView, context: Context) {
        view.setMesh(mesh, identity: identity)
        view.camera = $camera
        view.selection = $selection
        view.grid = grid
        view.surfaceStyle = surfaceStyle
        view.visibleEdges = visibleEdges
        view.hiddenEdges = hiddenEdges
        view.allowPull = allowPull
        view.onPull = onPull
        view.onInvalidEdgeBody = { onFailure("圆角和倒角只能选择同一实体的边") }
        view.onInvalidFace = { onFailure("推拉只支持平面，请避开圆柱面或圆角") }
        view.setPreview(pullPreview,id:pullPreviewID)
        view.onShortcut = onShortcut
        view.sketchRegions = sketchRegions
        view.sweepSection = sweepSection
        view.pickingPair = pickingPair
        view.pickingEdges = pickingEdges
        view.onRegionTap = onRegionTap
        view.onRegionMiss = onRegionMiss
        view.onClearSelection = onClearSelection
        view.onBlankPen = onBlankPen
        view.pickSketchPlanes = pickSketchPlanes
        view.onPlaneHover = onPlaneHover
        view.onSketchPlane = onSketchPlane
        view.onSketchFace = onSketchFace
        view.moveHandles = moveHandles
        view.onMoveAxis = onMoveAxis
        view.onMateFace = onMateFace
        view.onMovePoint = onMovePoint
        view.extrudeDragEnabled = extrudeDragEnabled
        view.extrudeNormal = extrudeNormal
        view.onExtrudeCancel = onExtrudeCancel
        view.onExtrudeDragStart = onExtrudeDragStart
        view.onExtrudeDrag = onExtrudeDrag
        view.dedicatedEdgeTool = dedicatedEdgeTool
        view.allowsBlankWorldPenSketch = allowsBlankWorldPenSketch
        view.onSelectionNotice = onSelectionNotice
        view.onSelectionChange = onSelectionChange
        let selected = mesh.measurement(selection, digits: 1)
        view.accessibilityValue = selected.isEmpty ? "未选择" : selected
        view.applyViewportAppearance()
        view.setNeedsDisplay()
    }
}

final class PlateView: MTKView, UIGestureRecognizerDelegate, UIPencilInteractionDelegate {
    var onShortcut: ((Bool) -> Void)?
    var onInvalidEdgeBody: (() -> Void)?
    var onInvalidFace: (() -> Void)?
    var sketchRegions: [SketchSnapshot] = []
    var sweepSection: ProfilePairPick?
    var pickingPair = false
    var pickingEdges = false
    var onRegionTap: ((SketchSnapshot, Int, SketchUV) -> Void)?
    var onRegionMiss: (() -> Void)?
    var onClearSelection: (() -> Void)?
    var onBlankPen: (() -> Void)?
    var pickSketchPlanes = false {
        didSet {
            if oldValue != pickSketchPlanes {
                hoverID = .zero
                hoveredPlane = nil
                setNeedsDisplay()
            }
        }
    }
    private var hoveredPlane: Int?
    var onPlaneHover: ((Int?) -> Void)?
    var onSketchPlane: ((Int) -> Void)?
    var onSketchFace: ((PickID) -> Void)?
    var moveHandles: MoveHandles?
    var onMoveAxis: ((Int, Double?) -> Void)?
    var onMateFace: ((PickID) -> Void)?
    var onMovePoint: ((PickID) -> Void)?
    var extrudeDragEnabled = false
    var extrudeNormal: SIMD3<Double>?
    var onExtrudeCancel: (() -> Void)?
    var onExtrudeDragStart: (() -> Void)?
    var onExtrudeDrag: ((Double) -> Void)?
    var dedicatedEdgeTool = false
    var allowsBlankWorldPenSketch = false {
        didSet { blankPen?.isEnabled = allowsBlankWorldPenSketch }
    }
    var onSelectionNotice: ((String?) -> Void)?
    var onSelectionChange: ((Selection) -> Void)?
    static let crossBodyMessage = "圆角和倒角只能选择同一实体的边"
    private var crossBodyNoticeActive = false
    private weak var facePan: UIPanGestureRecognizer?
    private weak var blankPen: UIPanGestureRecognizer?
    private weak var cameraPan: UIPanGestureRecognizer?
    private weak var cameraPinch: UIPinchGestureRecognizer?
    private weak var penTap: UITapGestureRecognizer?
    private weak var doubleTap: UITapGestureRecognizer?
    private weak var fingerTap: UITapGestureRecognizer?
    private weak var hoverGesture: UIGestureRecognizer?
    /// Mirrors every `require(toFail:)` installed in `prepare` as (dependent, prerequisite).
    private var failureRequirements: [(from: String, to: String)] = []
    private var lastPencilTapEndTime: TimeInterval = -1000
    private var lastPencilTapEndPoint = CGPoint.zero
    private var pencilDownPoint: CGPoint?
    private var pencilTouchMoved = false

    var isPencilModelDragActive: Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude.state == .began || extrude.state == .changed { return true }
        if activeKnob != nil, extrudeDrag != nil { return true }
        return false
    }

    private func isOtherModelDragActive(than recognizer: UIGestureRecognizer) -> Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan !== recognizer, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude !== recognizer, extrude.state == .began || extrude.state == .changed { return true }
        return false
    }
    private var activeKnob: MoveHandles.Knob?
    private weak var extrudePan: UIPanGestureRecognizer?
    private var extrudeDrag: FaceDrag?
    private var penDown = CGPoint.zero
    private var dragging: FaceDrag?
    private var metrics: [Rad3DMetric] = []
    var onPull: ((ModelEdit?,Bool) -> Void)?
    var allowPull = false
    private var previewBuffers: (UUID,MTLBuffer,MTLBuffer,MTLBuffer)?
    private let guide = CAShapeLayer()
    private let dimension = UILabel()

    func setPreview(_ mesh: SceneMesh?, id: UUID?) {
        guard let mesh, let id else { previewBuffers = nil; return }
        guard previewBuffers?.0 != id, let device,
              let triangles = mesh.buffers["vertices"], let ids = mesh.buffers["faces"],
              !triangles.isEmpty, triangles.count % 36 == 0, ids.count == triangles.count / 36 * 8 else { return }
        func buffer(_ data: Data) -> MTLBuffer? {
            data.withUnsafeBytes { bytes in
                guard let address = bytes.baseAddress else { return nil }
                return device.makeBuffer(bytes: address, length: bytes.count)
            }
        }
        if let data = mesh.buffers["normals"], data.count == triangles.count,
           let v = buffer(triangles), let f = buffer(ids), let n = buffer(data) {
            previewBuffers = (id,v,f,n)
        }
        else { previewBuffers = nil }
    }

    private func require(_ gesture: UIGestureRecognizer, toFail other: UIGestureRecognizer,
                         name: String, otherName: String) {
        gesture.require(toFail: other)
        failureRequirements.append((from: name, to: otherName))
    }

    /// Apple Pencil double-tap protection window: a second pen contact within
    /// 0.35 s and 24 pt of a light (non-dragging) pen tap is a double tap, never a
    /// fresh pull-drag start.
    private func isInDoubleTapWindow(at location: CGPoint) -> Bool {
        let elapsed = CACurrentMediaTime() - lastPencilTapEndTime
        guard elapsed >= 0, elapsed < 0.35 else { return false }
        return hypot(location.x - lastPencilTapEndPoint.x, location.y - lastPencilTapEndPoint.y) < 24
    }

    private func isNavigationGesture(_ gesture: UIGestureRecognizer) -> Bool {
        gesture === cameraPan || gesture === cameraPinch || gesture === fingerTap
    }

    override func gestureRecognizerShouldBegin(_ gestureRecognizer: UIGestureRecognizer) -> Bool {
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
            return !isPencilModelDragActive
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

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesBegan(touches, with: event)
        for touch in touches where touch.type == .pencil {
            pencilDownPoint = touch.preciseLocation(in: self)
            pencilTouchMoved = false
        }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesMoved(touches, with: event)
        for touch in touches where touch.type == .pencil {
            if let start = pencilDownPoint {
                let p = touch.preciseLocation(in: self)
                if hypot(p.x - start.x, p.y - start.y) > 6 { pencilTouchMoved = true }
            }
        }
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesEnded(touches, with: event)
        for touch in touches where touch.type == .pencil {
            if pencilTouchMoved {
                lastPencilTapEndTime = -1000
            } else {
                lastPencilTapEndTime = CACurrentMediaTime()
                lastPencilTapEndPoint = touch.preciseLocation(in: self)
            }
            pencilDownPoint = nil
            pencilTouchMoved = false
        }
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesCancelled(touches, with: event)
        lastPencilTapEndTime = -1000
        pencilDownPoint = nil
        pencilTouchMoved = false
    }

    private func showGuide(_ d: FaceDrag, _ amount: Double) {
        let badge = SketchStyle.FloatingBadge.self
        let color: UIColor = amount < 0 ? badge.cutBorder : badge.stretchBorder
        let tip = CGPoint(x:d.origin.x + d.axis.x*amount*d.pointsPerMM,
                          y:d.origin.y + d.axis.y*amount*d.pointsPerMM)
        let path = UIBezierPath()
        let sign = amount < 0 ? -1.0 : 1.0
        let direction = d.axis * sign
        let arrow = SIMD2(Double(tip.x),Double(tip.y)) + direction * 26
        let wing = SIMD2(-direction.y,direction.x) * 7
        let base = arrow - direction * 12
        path.move(to:d.origin); path.addLine(to:CGPoint(x:arrow.x,y:arrow.y))
        path.move(to:CGPoint(x:base.x+wing.x,y:base.y+wing.y))
        path.addLine(to:CGPoint(x:arrow.x,y:arrow.y))
        path.addLine(to:CGPoint(x:base.x-wing.x,y:base.y-wing.y))
        path.close()
        for p in [d.origin,tip] { path.append(UIBezierPath(ovalIn:CGRect(x:p.x-4,y:p.y-4,width:8,height:8))) }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        guide.path = path.cgPath
        guide.strokeColor = color.cgColor
        guide.isHidden = false
        CATransaction.commit()
        dimension.text = (amount < 0 ? "切除  " : "拉伸  ") + String(format:"%+.1f",amount)
        dimension.layer.borderColor = color.cgColor
        let halfWidth = badge.labelMaxWidth / 2
        let halfHeight = badge.labelHeight / 2
        dimension.center = CGPoint(x:max(halfWidth + 8, min(bounds.width - halfWidth - 8, tip.x)),
                                   y:max(halfHeight + 6, min(bounds.height - halfHeight - 6, tip.y - halfHeight - 22)))
        dimension.isHidden = false
    }

    @objc private func interruptPull() {
        guard dragging != nil else { return }
        dragging = nil
        guide.isHidden = true
        dimension.isHidden = true
        onPull?(nil,true)
        facePan?.isEnabled = false
        facePan?.isEnabled = true
        setNeedsDisplay()
    }

    @objc private func pullFace(_ g: UIPanGestureRecognizer) {
        if g.state == .began {
            guard allowPull, let camera = camera?.wrappedValue else { return }
            let id = pick(penDown,edge:false)
            guard id.y != 0 else { return }
            guard let m = metrics.first(where:{ $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
                  m.nx*m.nx+m.ny*m.ny+m.nz*m.nz > 0.99 else {
                onInvalidFace?()
                return
            }
            hoverID = .zero
            dragging = FaceDrag(id:id,origin:penDown,normal:SIMD3(m.nx,m.ny,m.nz),
                                camera:camera,viewport:bounds.size,radius:centerRadius.w)
        }
        guard let d = dragging else { return }
        let amount = d.distance(to:g.location(in:self))
        let finished = g.state != .began && g.state != .changed
        if finished {
            dragging = nil
            guide.isHidden = true
            dimension.isHidden = true
        } else { showGuide(d,amount) }
        let valid = amount != 0 && (!finished || g.state == .ended)
        let cmd = ModelEdit(op:.pushPull,body:Int32(d.id.x),face:Int32(d.id.y),amount:amount)
        onPull?(valid ? cmd : nil,finished)
        setNeedsDisplay()
    }

    private var hoverID = PickID.zero
    private var lastHover = 0.0
    var camera: Binding<Camera>?
    private var dragTouches = 0
    var selection: Binding<Selection>?
    var edgeMode: Bool { selection?.wrappedValue.kind == .edge }
    var grid = true
    var surfaceStyle = SurfaceStyle.shaded
    var visibleEdges = true
    var hiddenEdges = false
    private var occludedDepth: MTLDepthStencilState?
    private var currentScene: SceneMesh?
    private var gridPipeline: MTLRenderPipelineState?
    private var points: MTLBuffer?
    private var pointIDs: MTLBuffer?
    private var edgePipeline: MTLRenderPipelineState?
    private var pickFaces: MTLRenderPipelineState?
    private var pickEdges: MTLRenderPipelineState?
    private var faces: MTLBuffer?
    private var segments: MTLBuffer?
    private var edges: MTLBuffer?
    private var pipeline: MTLRenderPipelineState?
    private var depth: MTLDepthStencilState?
    private var queue: MTLCommandQueue?
    private var normals: MTLBuffer?
    private var vertices: MTLBuffer?
    private var centerRadius = SIMD4<Float>.zero

    private var meshIdentity: UUID?
    private var prepared = false

    func prepare(_ scene: SceneMesh, identity: UUID) throws {
        if !prepared {
            let failure = NSError(domain: "Rad3D", code: 1,
                                  userInfo: [NSLocalizedDescriptionKey: "无法创建 Metal 视口或加载网格"])
            guard let device, let queue = device.makeCommandQueue() else { throw failure }
            self.queue = queue
            isPaused = true
            enableSetNeedsDisplay = true
            isMultipleTouchEnabled = true
            isAccessibilityElement = true
            accessibilityLabel = "三维建模视口"
            accessibilityHint = "单指旋转，双指平移缩放；用笔点选面、边或顶点，双击选择整个实体，手指或笔点空白取消；选草图平面时手指或笔都可点按；Apple Pencil 按住平面拖动推拉；从草图菜单可在所选面上绘制。"
            accessibilityTraits = .allowsDirectInteraction
            depthStencilPixelFormat = .depth32Float
            sampleCount = device.supportsTextureSampleCount(4) ? 4 : 1
            applyViewportAppearance()
            NotificationCenter.default.addObserver(self, selector: #selector(appearanceDidChange),
                                                   name: .rad3dAppearanceDidChange, object: nil)
            let library = try device.makeLibrary(source: Self.shader, options: nil)
            let p = MTLRenderPipelineDescriptor()
            p.vertexFunction = library.makeFunction(name: "projectMesh")
            p.fragmentFunction = library.makeFunction(name: "shade")
            p.colorAttachments[0].pixelFormat = colorPixelFormat
            p.depthAttachmentPixelFormat = depthStencilPixelFormat
            p.rasterSampleCount = sampleCount
            pipeline = try device.makeRenderPipelineState(descriptor: p)
            p.vertexFunction = library.makeFunction(name: "projectEdge")
            edgePipeline = try device.makeRenderPipelineState(descriptor: p)
            p.vertexFunction = library.makeFunction(name: "gridVertex")
            p.fragmentFunction = library.makeFunction(name: "gridColor")
            gridPipeline = try device.makeRenderPipelineState(descriptor: p)
            p.vertexFunction = library.makeFunction(name: "projectEdge")
            p.rasterSampleCount = 1
            p.colorAttachments[0].pixelFormat = .rg32Uint
            p.fragmentFunction = library.makeFunction(name: "identify")
            pickEdges = try device.makeRenderPipelineState(descriptor: p)
            p.vertexFunction = library.makeFunction(name: "projectMesh")
            pickFaces = try device.makeRenderPipelineState(descriptor: p)
            let d = MTLDepthStencilDescriptor()
            d.depthCompareFunction = .less
            d.isDepthWriteEnabled = true
            guard let state = device.makeDepthStencilState(descriptor: d) else { throw failure }
            depth = state
            d.depthCompareFunction = .greater
            d.isDepthWriteEnabled = false
            occludedDepth = device.makeDepthStencilState(descriptor: d)
            NotificationCenter.default.addObserver(self,selector:#selector(interruptPull),
                name:UIApplication.willResignActiveNotification,object:nil)
            let pull = ThresholdPanGestureRecognizer(target:self,action:#selector(pullFace))
            pull.minimumDistance = 6
            pull.maximumNumberOfTouches = 1
            pull.allowedTouchTypes = [NSNumber(value:UITouch.TouchType.pencil.rawValue)]
            pull.delegate = self
            facePan = pull
            addGestureRecognizer(pull)
            // Blank-world pen sketching is disabled by default: blank pen/finger
            // taps clear selection and never auto-create an XY sketch. Sketch
            // entry goes through the Sketch tool -> plane/face choice.
            let startPen = UIPanGestureRecognizer(target: self, action: #selector(startBlankSketch(_:)))
            startPen.maximumNumberOfTouches = 1
            startPen.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
            startPen.delegate = self
            startPen.cancelsTouchesInView = false
            startPen.isEnabled = allowsBlankWorldPenSketch
            addGestureRecognizer(startPen)
            blankPen = startPen
            let extrude = ThresholdPanGestureRecognizer(target: self, action: #selector(dragExtrude(_:)))
            extrude.minimumDistance = 6
            extrude.maximumNumberOfTouches = 1
            extrude.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
            extrude.delegate = self
            extrude.cancelsTouchesInView = false
            extrude.resetHandler = { [weak self] in
                self?.activeKnob = nil
                self?.extrudeDrag = nil
            }
            addGestureRecognizer(extrude)
            extrudePan = extrude
            guide.fillColor = SketchStyle.FloatingBadge.stroke.cgColor
            guide.lineWidth = SketchStyle.Geometry.width
            guide.isHidden = true
            layer.addSublayer(guide)
            let badge = SketchStyle.FloatingBadge.self
            dimension.frame = CGRect(x: 0, y: 0, width: badge.labelMaxWidth, height: badge.labelHeight)
            dimension.textAlignment = .center
            dimension.textColor = badge.labelForeground
            dimension.backgroundColor = badge.labelBackground
            dimension.font = .monospacedDigitSystemFont(ofSize: badge.labelFontSize, weight: .semibold)
            dimension.layer.cornerRadius = badge.cornerRadius
            dimension.layer.borderWidth = badge.borderWidth
            dimension.clipsToBounds = true
            dimension.isHidden = true
            addSubview(dimension)
            // Finger navigation: single-finger rotate, two-finger pan/pinch,
            // single-finger blank tap clears. Never triggered by Pencil touches.
            let drag = UIPanGestureRecognizer(target: self, action: #selector(moveCamera))
            drag.maximumNumberOfTouches = 2
            drag.delegate = self
            cameraPan = drag
            let pinch = UIPinchGestureRecognizer(target: self, action: #selector(magnify))
            pinch.delegate = self
            cameraPinch = pinch
            let tap = UITapGestureRecognizer(target: self, action: #selector(clearIfBlank))
            tap.delegate = self
            tap.cancelsTouchesInView = false
            fingerTap = tap
            for recognizer in [drag, pinch, tap] {
                recognizer.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
                addGestureRecognizer(recognizer)
            }
            // Pencil selection: `pen` depends on `twice` failing so a double tap
            // never emits a stray single-tap selection/toggle. `twice` and `pull`
            // have no require(toFail:) edges (pull uses >=6pt threshold plus the
            // double-tap time/position window), keeping the graph acyclic.
            let pen = UITapGestureRecognizer(target: self, action: #selector(selectAtTap))
            pen.delegate = self
            pen.cancelsTouchesInView = false
            penTap = pen
            let twice = UITapGestureRecognizer(target: self, action: #selector(selectBodyAtDoubleTap))
            twice.numberOfTapsRequired = 2
            twice.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
            twice.cancelsTouchesInView = false
            twice.delegate = self
            doubleTap = twice
            require(pen, toFail: twice, name: "pen", otherName: "twice")
            let hover = UIHoverGestureRecognizer(target: self, action: #selector(preselect))
            hover.delegate = self
            hoverGesture = hover
            for recognizer in [pen,hover] {
                recognizer.allowedTouchTypes = [NSNumber(value:UITouch.TouchType.pencil.rawValue)]
                addGestureRecognizer(recognizer)
            }
            addGestureRecognizer(twice)
            let pencil = UIPencilInteraction()
            pencil.delegate = self
            addInteraction(pencil)
            prepared = true
        }
        try loadMesh(scene, identity: identity)
    }

    @objc private func appearanceDidChange() {
        applyViewportAppearance()
        setNeedsDisplay()
    }

    func applyViewportAppearance() {
        let (r, g, b, _) = SketchStyle.rgb(SketchStyle.Viewport.canvas)
        clearColor = MTLClearColorMake(Double(r), Double(g), Double(b), 1)
        guide.fillColor = SketchStyle.FloatingBadge.stroke.cgColor
        dimension.textColor = SketchStyle.FloatingBadge.labelForeground
        dimension.backgroundColor = SketchStyle.FloatingBadge.labelBackground
    }

    /// Reuses the same MTKView/pipelines/gestures across edits. Only the mesh
    /// buffers are replaced, avoiding a new Metal view for every committed
    /// state (the previous `.id(viewportState.id)` path).
    func setMesh(_ scene: SceneMesh, identity: UUID) {
        guard meshIdentity != identity else { return }
        do { try loadMesh(scene, identity: identity) }
        catch { onInvalidFace?() }
    }

    private func loadMesh(_ scene: SceneMesh, identity: UUID) throws {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if ProcessInfo.processInfo.arguments.contains("--verify-kernel"),
           let vertices = scene.buffers["vertices"], !vertices.isEmpty { testScene = scene }
#endif
        let failure = NSError(domain: "Rad3D", code: 1,
                              userInfo: [NSLocalizedDescriptionKey: "无法创建 Metal 视口或加载网格"])
        currentScene = scene
        guard let device else { throw failure }
        let mesh = scene.buffers["vertices"] ?? Data()
        let shading = scene.buffers["normals"] ?? Data()
        let ids = scene.buffers["faces"] ?? Data()
        let lines = scene.buffers["segments"] ?? Data()
        let refs = scene.buffers["edges"] ?? Data()
        guard shading.count == mesh.count, mesh.count % 36 == 0, ids.count == mesh.count / 36 * 8,
              lines.count % 24 == 0, refs.count == lines.count / 24 * 8 else { throw failure }
        func upload(_ data: Data) throws -> MTLBuffer {
            try data.withUnsafeBytes { raw in
                guard let p = raw.baseAddress, let b = device.makeBuffer(bytes: p, length: raw.count)
                else { throw failure }
                return b
            }
        }
        normals = mesh.isEmpty ? nil : try upload(shading)
        faces = mesh.isEmpty ? nil : try upload(ids)
        let nodes = scene.metrics.filter { $0.kind == PickKind.vertex.rawValue }
        points = nil
        pointIDs = nil
        if !nodes.isEmpty {
            let xyz = nodes.flatMap { [Float($0.x),Float($0.y),Float($0.z)] }
            let keys = nodes.map { PickID($0.body,$0.element) }
            points = try xyz.withUnsafeBytes { try upload(Data($0)) }
            pointIDs = try keys.withUnsafeBytes { try upload(Data($0)) }
        }
        segments = nil
        edges = nil
        if !lines.isEmpty {
            segments = try upload(lines)
            edges = try upload(refs)
        }
        if mesh.isEmpty {
            vertices = nil
        } else {
            try mesh.withUnsafeBytes { bytes in
                guard let ptr = bytes.baseAddress,
                      let buffer = device.makeBuffer(bytes: ptr, length: bytes.count) else { throw failure }
                vertices = buffer
            }
        }
        // Grid/world and sketch overlays use the same center/radius as the
        // scene; an empty scene supplies an explicit blank-world center.
        centerRadius = SIMD4(Float(scene.center.x), Float(scene.center.y), Float(scene.center.z),
                             Float(max(0.001, scene.radius)))
        metrics = scene.metrics
        meshIdentity = identity
        setNeedsDisplay()
    }

    func pencilInteractionDidTap(_ interaction: UIPencilInteraction) { onShortcut?(false) }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveTap tap: UIPencilInteraction.Tap) {
        onShortcut?(false)
    }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveSqueeze squeeze: UIPencilInteraction.Squeeze) {
        if squeeze.phase == .ended { onShortcut?(true) }
    }
    @objc private func startBlankSketch(_ gesture: UIPanGestureRecognizer) {
        guard allowsBlankWorldPenSketch, blankPen?.isEnabled == true,
              gesture.state == .began, let onBlankPen,
              selection?.wrappedValue.ids.isEmpty == true else { return }
        onBlankPen()
    }

    private enum PlaneTarget: Equatable {
        case base(Int), face(PickID)
    }

    private func planeTarget(at point: CGPoint) -> PlaneTarget? {
        if let index = hitConstructionPlane(at:point) { return .base(index) }
        guard !metrics.isEmpty else { return nil }
        let id = pick(point, edge:false)
        guard id != .zero,
              let m = metrics.first(where:{ $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
              m.nx*m.nx + m.ny*m.ny + m.nz*m.nz > 0.99 else { return nil }
        return .face(id)
    }

    private func showPlaneHover(_ target: PlaneTarget?) {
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
        if hoverID != face { hoverID = face; setNeedsDisplay() }
    }

    @objc private func preselect(_ hover: UIHoverGestureRecognizer) {
        if pickSketchPlanes {
            let active = hover.state == .changed || hover.state == .began
            showPlaneHover(active ? planeTarget(at:hover.location(in:self)) : nil)
            return
        }
        guard !isPencilModelDragActive, previewBuffers == nil else { hoverID = .zero; setNeedsDisplay(); return }
        if hover.state == .changed || hover.state == .began {
            let now = CACurrentMediaTime()
            guard now-lastHover > 1/30.0 else { return }
            lastHover = now
            hoverID = pick(hover.location(in: self), edge: edgeMode, vertex: selection?.wrappedValue.kind == .vertex)
        } else { hoverID = .zero }
        setNeedsDisplay()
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

    @objc private func moveCamera(_ g: UIPanGestureRecognizer) {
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

    @objc private func magnify(_ g: UIPinchGestureRecognizer) {
        guard !isPencilModelDragActive, g.numberOfTouches == 2, var c = camera?.wrappedValue, g.state == .changed else { g.scale = 1; return }
        let a = g.location(in: self)
        c.zoom(g.scale, around: CGSize(width: a.x - bounds.midX, height: a.y - bounds.midY))
        g.scale = 1
        camera?.wrappedValue = c
    }

    /// Hit-test the three origin construction planes (XY/XZ/YZ) used by the
    /// Sketch tool. Because the rectangles overlap on screen, invert the tap
    /// ray and choose the nearest plane intersection (not the average depth).
    private func hitConstructionPlane(at point: CGPoint) -> Int? {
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
        func world(viewZ: Double) -> SIMD3<Double> {
            let xy = cb * viewY + sb * viewZ
            let pz = -sb * viewY + cb * viewZ
            let px = ca * nx + sa * xy
            let py = -sa * nx + ca * xy
            return center + radius * SIMD3<Double>(px, py, pz)
        }
        let e = max(24.0, min(60.0, radius * 0.75))
        var hits: [(Int, Double)] = []
        // XY plane: world z = 0.
        if abs(cb) > 1e-6 {
            let pz = -center.z / radius
            let viewZ = (pz + sb * viewY) / cb
            let w = world(viewZ: viewZ)
            if abs(w.x) <= e, abs(w.y) <= e { hits.append((0, viewZ)) }
        }
        // XZ plane: world y = 0.
        if abs(ca) > 1e-6, abs(sb) > 1e-6 {
            let py = -center.y / radius
            let xy = (py + sa * nx) / ca
            let viewZ = (xy - cb * viewY) / sb
            let w = world(viewZ: viewZ)
            if abs(w.x) <= e, abs(w.z) <= e { hits.append((1, viewZ)) }
        }
        // YZ plane: world x = 0.
        if abs(sa) > 1e-6, abs(sb) > 1e-6 {
            let px = -center.x / radius
            let xy = (px - ca * nx) / sa
            let viewZ = (xy - cb * viewY) / sb
            let w = world(viewZ: viewZ)
            if abs(w.y) <= e, abs(w.z) <= e { hits.append((2, viewZ)) }
        }
        return hits.max(by: { $0.1 < $1.1 })?.0
    }

    private func prepareExtrusion(at origin:CGPoint,normal:SIMD3<Double>,camera:Camera) {
        extrudeDrag = FaceDrag(id:.zero,origin:origin,normal:normal,camera:camera,
                               viewport:bounds.size,radius:centerRadius.w)
    }

    @objc private func dragExtrude(_ gesture: UIPanGestureRecognizer) {
        if let knob = activeKnob {
            let offset = gesture.translation(in:self)
            let p = CGPoint(x:knob.drag.origin.x+offset.x, y:knob.drag.origin.y+offset.y)
            switch gesture.state {
            case .began:
                onMoveAxis?(knob.index, nil)
                fallthrough
            case .changed, .ended:
                onMoveAxis?(knob.index, knob.drag.distance(to:p))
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
            onExtrudeDrag?(drag.distance(to:gesture.location(in:self)))
            if gesture.state == .ended { extrudeDrag = nil }
        case .cancelled, .failed:
            extrudeDrag = nil
            onExtrudeCancel?()
        default: break
        }
    }

    /// Hit-test closed sketch regions projected into the current 3D view.
    /// This is used after exiting a sketch on a solid: tapping the projected
    /// region selects that sketch/profile for extrusion/cut.
    private func hitSketchRegion(at point: CGPoint) -> (SketchSnapshot, Int, SketchUV)? {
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

    private func announceSelection() {
        guard UIAccessibility.isVoiceOverRunning else { return }
        let sel = selection?.wrappedValue ?? Selection()
        let text = currentScene?.measurement(sel, digits: 1) ?? ""
        UIAccessibility.post(notification: .announcement, argument: text.isEmpty ? "已清除选择" : text)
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

        static var blank: ResolvedHit { ResolvedHit() }
        static func element(_ id: PickID, _ cKind: UInt32) -> ResolvedHit {
            ResolvedHit(id: id, cKind: cKind, region: nil)
        }
    }

    private func smartResolvedHit(at point: CGPoint) -> ResolvedHit {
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
            switch planeTarget(at: point) {
            case .base(let index):
                return .element(PickID(0, UInt32(index + 1)), RAD_SEL3D_FACE)
            case .face(let id):
                return .element(id, RAD_SEL3D_FACE)
            case nil:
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

    private func normalizeClearedSelection(edgeTool: Bool) {
        guard let selection else { return }
        // Strict order: kind -> multiple -> ids.
        if edgeTool, selection.wrappedValue.kind != .edge {
            selection.wrappedValue.kind = .edge
        }
        selection.wrappedValue.multiple = false
        selection.wrappedValue.ids = []
    }

    private func clearCrossBodyNoticeIfNeeded() {
        guard crossBodyNoticeActive else { return }
        crossBodyNoticeActive = false
        onSelectionNotice?(nil)
    }

    private func lookupRegion(for id: PickID) -> (SketchSnapshot, Int, SketchUV)? {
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
            if planePick { showPlaneHover(nil) }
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
                    chooseSketchPlane(at: point)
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

    @objc private func clearIfBlank(_ tap: UITapGestureRecognizer) {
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

    private func chooseSketchPlane(at point: CGPoint) {
        let target = planeTarget(at: point)
        showPlaneHover(nil)
        // Policy keeps geometry selection unchanged during plane_pick; only the
        // dedicated plane callbacks advance the plane-pick step.
        guard let target else { return }
        switch target {
        case .base(let index): onSketchPlane?(index)
        case .face(let id): onSketchFace?(id)
        }
    }

    @objc private func selectAtTap(_ tap: UITapGestureRecognizer) {
        guard tap.state == .ended else { return }
        handlePencilTap(at: tap.location(in: self))
    }

    func handlePencilTap(at point: CGPoint) {
        guard dragging == nil else { return }
        _ = processSelectionEvent(at: point, pointer: RAD_POINTER3D_PEN, event: RAD_EVT3D_TAP)
    }

    @objc private func selectBodyAtDoubleTap(_ gesture: UITapGestureRecognizer) {
        guard moveHandles == nil, dragging == nil, gesture.state == .ended else { return }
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

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private var testScene: SceneMesh?
    private var checked = false
    private func verifyPicking() {
        let process = ProcessInfo.processInfo
        guard !checked, let testScene, process.arguments.contains("--verify-kernel"),
              let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
        checked = true
        let radius = CGFloat(centerRadius.w)
        let unit = 0.415 * min(bounds.width, bounds.height) / radius
        let top = Direction.top.camera
        let bottom = Direction.bottom.camera
        func hit(_ x: CGFloat, _ edge: Bool, _ c: Camera) -> UInt32 {
            let p = CGPoint(x: bounds.midX + x*unit*c.scale + c.offset.width,
                            y: bounds.midY + c.offset.height)
            return pick(p, edge: edge, from: c).y
        }
        let face = hit(20,false,top), back = hit(20,false,bottom)
        let rim = hit(5,true,top), lower = hit(5,true,bottom)
        let moved = Camera(yaw: 0, tilt: 0, scale: 1.5, offset: CGSize(width: -32,height: 44))
        let directions = Direction.allCases.map { hit(10,false,$0.camera) }
        func vertexAt(_ x: CGFloat) -> PickID {
            let p = CGPoint(x: bounds.midX + x*unit, y: bounds.midY + 25*unit)
            return pick(p, edge: false, vertex: true, from: top)
        }
        let a = vertexAt(-37), b = vertexAt(37)
        var sample = Selection(kind: .vertex, multiple: true)
        sample.tap(a)
        sample.tap(b)
        let span = testScene.measurement(sample,digits: 3)
        sample.tap(a)
        let toggled = sample.ids == [b]
        sample.kind = .face
        sample.tap(PickID(1,face))
        sample.tap(PickID(1,back))
        let gap = testScene.measurement(sample,digits: 3)
        sample.kind = .edge
        sample.tap(PickID(1,rim))
        let diameter = testScene.measurement(sample,digits: 3)
        func mm(_ value: Double) -> String {
            value.formatted(.number.precision(.fractionLength(3))) + " mm"
        }
        let drag = FaceDrag(id:PickID(1,face),origin:.zero,normal:SIMD3(0,0,1),
                            camera:top,viewport:bounds.size,radius:centerRadius.w)
        let sideDrag = FaceDrag(id:PickID(1,face),origin:.zero,normal:SIMD3(-1,0,0),
                                camera:moved,viewport:bounds.size,radius:centerRadius.w)
        let savedRadius = centerRadius.w
        centerRadius.w = 50
        prepareExtrusion(at:.zero,normal:SIMD3(0,0,1),camera:top)
        let displaced = CGPoint(x:0,y:-50)
        let distanceBefore = extrudeDrag?.distance(to:displaced)
        centerRadius.w = 100
        let frozen = (distanceBefore ?? 0) > 0 && extrudeDrag?.distance(to:displaced) == distanceBefore
        centerRadius.w = savedRadius
        extrudeDrag = nil
        let projectionOK = frozen && drag.distance(to:CGPoint(x:0,y:-unit*5)) == 5 &&
            drag.distance(to:CGPoint(x:0,y:unit*5)) == -5 &&
            sideDrag.distance(to:CGPoint(x:-unit*6,y:0)) == 4 &&
            sideDrag.distance(to:CGPoint(x:0,y:unit*10)) == 0
        var navigation = Direction.front.camera
        navigation.drag(CGPoint(x: 10, y: 20), fingers: 1)
        let rotated = navigation
        navigation.drag(CGPoint(x: -32, y: 44), fingers: 2)
        let anchor = CGSize(width: 8, height: 14)
        navigation.zoom(2, around: anchor)
        let enlarged = navigation.scale == 2 && navigation.offset == CGSize(width: -72, height: 74)
        navigation.zoom(0.5, around: anchor)
        let navigationOK = rotated.yaw > 0 && rotated.tilt > Direction.front.camera.tilt &&
            rotated.offset == .zero && rotated.scale == 1 && enlarged &&
            navigation.yaw == rotated.yaw && navigation.tilt == rotated.tilt &&
            navigation.offset == moved.offset && navigation.scale == 1
        var edgeMulti = Selection()
        edgeMulti.kind = .edge
        edgeMulti.tap(PickID(1, rim))
        edgeMulti.tap(PickID(1, lower))
        let edgeMultiOK = edgeMulti.ids.count == 2 && edgeMulti.multiple
        edgeMulti.kind = .face
        let edgeResetOK = !edgeMulti.multiple && edgeMulti.ids.isEmpty
        var bodySel = Selection(kind: .body)
        bodySel.tap(PickID(1, 0))
        let bodyMeasure = testScene.measurement(bodySel, digits: 3)
        let bodyOK = bodyMeasure.contains("尺寸 80.000 × 50.000 × 6.000 mm") && bodyMeasure.contains("体积")
        let facePoint = CGPoint(x: bounds.midX + 20 * unit * top.scale + top.offset.width,
                                y: bounds.midY + top.offset.height)
        let edgePoint = CGPoint(x: bounds.midX + (-5) * unit * top.scale + top.offset.width,
                                y: bounds.midY + top.offset.height)
        let vertexPoint = CGPoint(x: bounds.midX - 37 * unit, y: bounds.midY + 25 * unit)
        let sf = smartPick(facePoint, from: top).1, se = smartPick(edgePoint, from: top).1, sv = smartPick(vertexPoint, from: top).1
        var taps = Selection()
        let tapRules = [vertexPoint,edgePoint,facePoint].allSatisfy { point in
            let hit = smartPick(point,from:top)
            taps.canvasTap(hit,pencil:true)
            guard taps.kind == hit.1, taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:false)
            guard taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:false,twice:true)
            guard taps.kind == hit.1, taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:true,twice:true)
            guard taps.kind == .body, taps.ids == [PickID(hit.0.x,0)] else { return false }
            taps.canvasTap((.zero,.face),pencil:false)
            guard taps.ids.isEmpty else { return false }
            taps.canvasTap(hit,pencil:true)
            taps.canvasTap((.zero,.face),pencil:true)
            return taps.ids.isEmpty
        }
        let smartOK = tapRules && sf == .face && se == .edge && sv == .vertex
        let smartDebug = "\(sf.label),\(se.label),\(sv.label)"
        let square = SketchProfile(start: SketchUV(u: -10, v: 10), chain: [
            SketchSegment(end: SketchUV(u: 10, v: 10)),
            SketchSegment(end: SketchUV(u: 10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: 10))
        ])
        let testRegion = SketchSnapshot(id: 77, name: "region-test", visible: true,
                                        plane: SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0]),
                                        profiles: [square])
        var ring = testRegion
        ring.profiles = [SketchProfile(start:SketchUV(u:0,v:0),radius:3),square]
        ring.parents = [1,-1]
        sketchRegions = [ring]
        let rc = camera?.wrappedValue ?? Camera()
        let cc = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let relative = (SIMD3<Double>(0, 0, 0) - cc) / Double(centerRadius.w)
        let px = cos(Double(rc.yaw)) * relative.x - sin(Double(rc.yaw)) * relative.y
        let py = sin(Double(rc.yaw)) * relative.x + cos(Double(rc.yaw)) * relative.y
        let viewY = cos(Double(rc.tilt)) * py - sin(Double(rc.tilt)) * relative.z
        let regionFit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(rc.scale)
        let regionPoint = CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(px * regionFit),
                                  y: bounds.height / 2 + rc.offset.height - CGFloat(viewY * regionFit))
        let regionOK = hitSketchRegion(at: regionPoint)?.1 == 0 && hitSketchRegion(at: CGPoint(x: 3, y: 3)) == nil
        let bandRel = (SIMD3<Double>(7, 0, 0) - cc) / Double(centerRadius.w)
        let bandX = cos(Double(rc.yaw)) * bandRel.x - sin(Double(rc.yaw)) * bandRel.y
        let bandY = sin(Double(rc.yaw)) * bandRel.x + cos(Double(rc.yaw)) * bandRel.y
        let bandViewY = cos(Double(rc.tilt)) * bandY - sin(Double(rc.tilt)) * bandRel.z
        let bandPoint = CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(bandX * regionFit),
                                y: bounds.height / 2 + rc.offset.height - CGFloat(bandViewY * regionFit))
        let bandOK = hitSketchRegion(at: bandPoint)?.1 == 1
        var constructionOnly = testRegion
        constructionOnly.id = 82
        constructionOnly.profiles[0].construction = true
        sketchRegions = [constructionOnly]
        let constructionHitOK = hitSketchRegion(at: regionPoint) == nil
        var front = testRegion
        front.id = 79
        let yaw = Double(rc.yaw), tilt = Double(rc.tilt)
        front.plane.origin = [sin(yaw)*sin(tilt),cos(yaw)*sin(tilt),cos(tilt)]
        sketchRegions = [front,ring]
        let nearestOK = hitSketchRegion(at:regionPoint)?.0.id == front.id
        front.visible = false
        var coplanar = testRegion
        coplanar.id = 80
        sketchRegions = [ring,coplanar,front]
        let overlapOK = hitSketchRegion(at:regionPoint)?.0.id == ring.id
        var path = testRegion
        path.id = 78
        path.profiles = [SketchProfile(start:SketchUV(u:-10,v:0),chain:[SketchSegment(end:SketchUV(u:10,v:0))])]
        let openHitOK: Bool
        sketchRegions = [path]
        openHitOK = hitSketchRegion(at: regionPoint) == nil && hitSketchRegion(at: bandPoint) == nil
        sweepSection = ProfilePairPick(sketchID:ring.id,profile:0,anchor:.zero)
        sketchRegions = [ring,path]
        let pathOK = hitSketchRegion(at:regionPoint)?.0.id == path.id
        sweepSection = nil
        sketchRegions = []
        let pe = max(24.0, min(60.0, Double(centerRadius.w) * 0.75))
        func projectWorld(_ world: SIMD3<Double>) -> CGPoint {
            let rel = (world - cc) / Double(centerRadius.w)
            let qx = cos(Double(rc.yaw)) * rel.x - sin(Double(rc.yaw)) * rel.y
            let qy = sin(Double(rc.yaw)) * rel.x + cos(Double(rc.yaw)) * rel.y
            let vy = cos(Double(rc.tilt)) * qy - sin(Double(rc.tilt)) * rel.z
            return CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(qx * regionFit),
                           y: bounds.height / 2 + rc.offset.height - CGFloat(vy * regionFit))
        }
        let hp0 = hitConstructionPlane(at: projectWorld(SIMD3(pe * 0.8, pe * 0.8, 0)))
        let hp1 = hitConstructionPlane(at: projectWorld(SIMD3(pe * 0.8, 0, pe * 0.8)))
        let hp2 = hitConstructionPlane(at: projectWorld(SIMD3(0, pe * 0.8, pe * 0.8)))
        let hoverPoints = [SIMD3(pe*0.8,pe*0.8,0), SIMD3(pe*0.8,0,pe*0.8), SIMD3(0,pe*0.8,pe*0.8)]
        let hoverOK = hoverPoints.enumerated().allSatisfy { index, point in
            let target = planeTarget(at:projectWorld(point))
            showPlaneHover(target)
            return target == .base(index) && hoveredPlane == index && hoverID == .zero
        }
        showPlaneHover(nil)
        let planeOK = hp0 == 0 && hp1 == 1 && hp2 == 2 && hoverOK && hoveredPlane == nil
        let planeDebug = "\(hp0 ?? -1),\(hp1 ?? -1),\(hp2 ?? -1) e=\(pe)"
        // The finger tap path must reach the same plane selection as Pencil;
        // this is the state method behind the direct-touch tap recognizer.
        let savedPlane = onSketchPlane, savedFace = onSketchFace
        let savedPickPlanes = pickSketchPlanes
        var directPlaneIndex: Int?
        onSketchPlane = { directPlaneIndex = $0 }
        onSketchFace = { _ in }
        pickSketchPlanes = true
        handleDirectTap(at: projectWorld(SIMD3(pe * 0.8, pe * 0.8, 0)))
        let directPlaneOK = directPlaneIndex == 0
        pickSketchPlanes = savedPickPlanes
        onSketchPlane = savedPlane
        onSketchFace = savedFace
        // The plane-turn transition uses the actual face rectangle as its
        // source quad; the board's top face is 80 x 50 mm.
        let topPlane = SketchPlane(origin: [0, 0, 6], normal: [0, 0, 1], right: [1, 0, 0])
        var faceQuadOK = false
        if let quad = testScene.faceQuadCorners(body: 1, face: face, plane: topPlane), quad.count == 4 {
            let us = quad.map { simd_dot($0 - topPlane.originSIMD, topPlane.rightSIMD) }
            let vs = quad.map { simd_dot($0 - topPlane.originSIMD, topPlane.upSIMD) }
            let uSpan = (us.max() ?? 0) - (us.min() ?? 0)
            let vSpan = (vs.max() ?? 0) - (vs.min() ?? 0)
            faceQuadOK = abs(uSpan - 80) < 0.5 && abs(vSpan - 50) < 0.5
        }
        let handles = MoveHandles(center:CGPoint(x:bounds.midX,y:bounds.midY), camera:top, size:bounds.size, radius:Double(radius))
        let tilted = MoveHandles(center:handles.center,camera:top,size:bounds.size,radius:Double(radius),
                                 normal:simd_normalize(SIMD3<Double>(1,2,3)))
        let normalOK = tilted.knobs.count == 1 && tilted.hit(tilted.knobs[0].point)?.index == 3
        let axisOK = normalOK && handles.knobs.count == 2 && handles.knobs.allSatisfy { handles.hit($0.point)?.index == $0.index }
            && handles.hit(handles.center) == nil
        // Pencil preview selection: with an extrusion preview on screen, Pencil
        // tap on another face still reselects via smartPick and blank clears
        // selection without going through the finger handleDirectTap branch.
        var previewPencilOK = false
        if let buf = device?.makeBuffer(length:16,options:.storageModeShared), selection != nil {
            let savedBuffers = previewBuffers
            let savedHandles = moveHandles
            let savedMate = onMateFace
            let savedMovePoint = onMovePoint
            let savedPickPlanes = pickSketchPlanes
            let savedPickingPair = pickingPair
            let savedClear = onClearSelection
            let savedSelection = selection?.wrappedValue
            let savedCamera = camera?.wrappedValue
            let savedRegions = sketchRegions
            let savedSection = sweepSection
            let savedPickingEdgesOuter = pickingEdges
            let savedDedicatedOuter = dedicatedEdgeTool

            previewBuffers = (UUID(),buf,buf,buf)
            moveHandles = nil
            onMateFace = nil
            onMovePoint = nil
            pickSketchPlanes = false
            pickingPair = false
            pickingEdges = false
            dedicatedEdgeTool = false
            sketchRegions = []
            sweepSection = nil
            camera?.wrappedValue = top
            var clearCalls = 0
            onClearSelection = { clearCalls += 1 }

            let expectedHit = smartPick(facePoint, from: top)
            selection?.wrappedValue.multiple = false
            selection?.wrappedValue.kind = .face
            selection?.wrappedValue.ids = [PickID(1, back)]
            handlePencilTap(at: facePoint)
            let reselected = expectedHit.0 != .zero &&
                selection?.wrappedValue.kind == expectedHit.1 &&
                selection?.wrappedValue.ids == [expectedHit.0] && clearCalls == 0

            let candidates = [CGPoint(x:4,y:4),CGPoint(x:bounds.maxX-4,y:4),
                              CGPoint(x:4,y:bounds.maxY-4),CGPoint(x:bounds.maxX-4,y:bounds.maxY-4),
                              CGPoint(x:-30,y:-30)]
            let blankPoint = candidates.first { smartPick($0,from:top).0 == .zero } ?? CGPoint(x:-30,y:-30)
            handlePencilTap(at: blankPoint)
            let clearedBlank = smartPick(blankPoint,from:top).0 == .zero &&
                selection?.wrappedValue.ids.isEmpty == true && clearCalls == 1

            let savedPickingEdges = pickingEdges
            pickingEdges = true
            selection?.wrappedValue.kind = .edge
            handlePencilTap(at:edgePoint)
            handlePencilTap(at:facePoint)
            handleDirectTap(at:edgePoint)
            let keptEdge = selection?.wrappedValue.ids == [PickID(1,rim)] && clearCalls == 1
            handlePencilTap(at:edgePoint)
            let toggledEdge = selection?.wrappedValue.ids.isEmpty == true
            handlePencilTap(at:edgePoint)
            handlePencilTap(at:blankPoint)
            let clearedEdge = selection?.wrappedValue.ids.isEmpty == true && clearCalls == 2
            pickingEdges = savedPickingEdges
            previewBuffers = savedBuffers
            moveHandles = savedHandles
            onMateFace = savedMate
            onMovePoint = savedMovePoint
            pickSketchPlanes = savedPickPlanes
            pickingPair = savedPickingPair
            onClearSelection = savedClear
            if let savedSelection { selection?.wrappedValue = savedSelection }
            sketchRegions = savedRegions
            sweepSection = savedSection
            if let savedCamera { camera?.wrappedValue = savedCamera }
            pickingEdges = savedPickingEdgesOuter
            dedicatedEdgeTool = savedDedicatedOuter
            previewPencilOK = reselected && clearedBlank && keptEdge && toggledEdge && clearedEdge
        }
        let v2 = verifySelectionPolicyV2()
        let valid = axisOK && navigationOK && projectionOK && toggled && span == "距离 " + mm(74) && gap.hasPrefix("间距 " + mm(6)) &&
            diameter.hasPrefix("直径 Ø" + mm(10)) && !directions.contains(0) && Set(directions).count == 6 &&
            face != 0 && back != 0 && face != back && rim != 0 && lower != 0 &&
            rim != lower && hit(-5,true,top) == rim && hit(5,true,moved) == rim &&
            hit(0,false,top) == 0 && hit(20,true,top) == 0 && hit(60,false,top) == 0 &&
            edgeMultiOK && edgeResetOK && bodyOK && smartOK && regionOK && bandOK && constructionHitOK &&
            openHitOK && nearestOK && overlapOK && pathOK && planeOK && directPlaneOK && faceQuadOK &&
            previewPencilOK && v2.allSatisfied
        let policyFlags = " policyV2=\(v2.policyV2) bodyTapZero=\(v2.bodyTapZero) doubleTapBody=\(v2.doubleTapBody)" +
            " noBlankSketchOnBlank=\(v2.noBlankSketchOnBlank) fingerGeometryIgnore=\(v2.fingerGeometryIgnore)" +
            " edgeToolPersist=\(v2.edgeToolPersist) crossBodyGuard=\(v2.crossBodyGuard)" +
            " regionMultiReset=\(v2.regionMultiReset) planePickStep=\(v2.planePickStep)" +
            " gestureMutex=\(v2.gestureMutex) smartPriority=\(v2.smartPriority)" +
            (v2.debugDetail.isEmpty ? "" : " " + v2.debugDetail)
        let report = (valid ? "PASS" : "FAIL") + " faces=\(directions) rims=\(rim),\(lower) \(span) \(gap) \(diameter) projection=\(projectionOK) frozen=\(frozen) moveAxes=\(axisOK) navigation=\(navigationOK) edgeMulti=\(edgeMultiOK) edgeReset=\(edgeResetOK) body=\(bodyOK) tapRules=\(tapRules) smartPick=\(smartOK) smartKinds=\(smartDebug) sweepPath=\(pathOK) region3d=\(regionOK) depth=\(nearestOK) overlap=\(overlapOK) planeHover=\(hoverOK) planeHit=\(planeOK) planeKinds=\(planeDebug) directPlane=\(directPlaneOK) faceQuad=\(faceQuadOK) previewPencil=\(previewPencilOK) bodyMeasure=\(bodyMeasure)" + policyFlags
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("pick-\(run.uuidString).txt")
        try? report.write(to: url, atomically: true, encoding: .utf8)
        if valid {
            let ref = SIMD2<UInt32>(1, edgeMode ? rim : face)
            DispatchQueue.main.async {
                self.selection?.wrappedValue.tap(ref)
                if process.arguments.contains("--show-measure") {
                    self.selection?.wrappedValue.multiple = true
                    self.selection?.wrappedValue.tap(PickID(1,back))
                }
            }
        }
    }

    private struct PolicyV2Flags {
        var policyV2 = false
        var bodyTapZero = false
        var doubleTapBody = false
        var noBlankSketchOnBlank = false
        var fingerGeometryIgnore = false
        var edgeToolPersist = false
        var crossBodyGuard = false
        var regionMultiReset = false
        var planePickStep = false
        var gestureMutex = false
        var smartPriority = false
        var debugDetail = ""
        var allSatisfied: Bool {
            policyV2 && bodyTapZero && doubleTapBody && noBlankSketchOnBlank &&
                fingerGeometryIgnore && edgeToolPersist && crossBodyGuard &&
                regionMultiReset && planePickStep && gestureMutex && smartPriority
        }
    }

    /// Pure Viewport/policy self-checks driving the same production entry points
    /// (`processSelectionEvent`, `applyResolvedSelection`, `handlePencilTap`,
    /// `handleDirectTap`, `Selection.applyPolicy`). Restores all mutated state
    /// and closures before returning so the host document is never touched.
    private func verifySelectionPolicyV2() -> PolicyV2Flags {
        var flags = PolicyV2Flags()
        let savedSelection = selection?.wrappedValue
        let savedCamera = camera?.wrappedValue
        let savedRegions = sketchRegions
        let savedSection = sweepSection
        let savedPickingEdges = pickingEdges
        let savedDedicated = dedicatedEdgeTool
        let savedPlanePick = pickSketchPlanes
        let savedPair = pickingPair
        let savedHandles = moveHandles
        let savedBuffers = previewBuffers
        let savedAllowPull = allowPull
        let savedExtrudeEnabled = extrudeDragEnabled
        let savedClear = onClearSelection
        let savedRegionTap = onRegionTap
        let savedRegionMiss = onRegionMiss
        let savedBlankPen = onBlankPen
        let savedSketchPlane = onSketchPlane
        let savedSketchFace = onSketchFace
        let savedPull = onPull
        let savedInvalidEdge = onInvalidEdgeBody
        let savedNotice = onSelectionNotice
        let savedChange = onSelectionChange
        let savedMate = onMateFace
        let savedMovePoint = onMovePoint
        let savedCrossActive = crossBodyNoticeActive
        let savedTapTime = lastPencilTapEndTime
        let savedTapPoint = lastPencilTapEndPoint
        let savedHoverID = hoverID

        defer {
            if let savedSelection { selection?.wrappedValue = savedSelection }
            if let savedCamera { camera?.wrappedValue = savedCamera }
            sketchRegions = savedRegions
            sweepSection = savedSection
            pickingEdges = savedPickingEdges
            dedicatedEdgeTool = savedDedicated
            pickSketchPlanes = savedPlanePick
            pickingPair = savedPair
            moveHandles = savedHandles
            previewBuffers = savedBuffers
            allowPull = savedAllowPull
            extrudeDragEnabled = savedExtrudeEnabled
            onClearSelection = savedClear
            onRegionTap = savedRegionTap
            onRegionMiss = savedRegionMiss
            onBlankPen = savedBlankPen
            onSketchPlane = savedSketchPlane
            onSketchFace = savedSketchFace
            onPull = savedPull
            onInvalidEdgeBody = savedInvalidEdge
            onSelectionNotice = savedNotice
            onSelectionChange = savedChange
            onMateFace = savedMate
            onMovePoint = savedMovePoint
            crossBodyNoticeActive = savedCrossActive
            lastPencilTapEndTime = savedTapTime
            lastPencilTapEndPoint = savedTapPoint
            hoverID = savedHoverID
            setNeedsDisplay()
        }

        guard selection != nil else { return flags }

        var clearCalls = 0
        var blankPenCalls = 0
        var regionTapCount = 0
        var regionTapProfiles: [Int] = []
        var regionTapSketchIDs: [Int32] = []
        var planeIndexCalls: [Int] = []
        var planeFaceCalls: [PickID] = []
        var pullCalls = 0
        var notices: [String?] = []
        var invalidEdgeCalls = 0
        var changeCalls = 0

        onClearSelection = { clearCalls += 1 }
        onBlankPen = { blankPenCalls += 1 }
        onRegionTap = { sketch, index, _ in
            regionTapCount += 1
            regionTapProfiles.append(index)
            regionTapSketchIDs.append(sketch.id)
        }
        onRegionMiss = { }
        onSketchPlane = { planeIndexCalls.append($0) }
        onSketchFace = { planeFaceCalls.append($0) }
        onPull = { _, _ in pullCalls += 1 }
        onInvalidEdgeBody = { invalidEdgeCalls += 1 }
        onSelectionNotice = { notices.append($0) }
        onSelectionChange = { _ in changeCalls += 1 }
        onMateFace = nil
        onMovePoint = nil

        func sketchCallbackCount() -> Int { planeIndexCalls.count + planeFaceCalls.count }
        // Guaranteed blank point (misses edge, vertex and face GPU picks).
        var blankCandidates: [CGPoint] = []
        for x in stride(from: CGFloat(10), through: max(20, bounds.width - 10), by: 24) {
            for y in stride(from: CGFloat(10), through: max(20, bounds.height - 10), by: 24) {
                blankCandidates.append(CGPoint(x: x, y: y))
            }
        }
        blankCandidates.append(contentsOf: [CGPoint(x: -40, y: -40), CGPoint(x: bounds.maxX + 40, y: bounds.maxY + 40)])
        let verifiedBlankPoint = blankCandidates.first {
            resolveSelectionHit(at: $0, planePick: false, edgeTool: false, regionPick: false).cKind == RAD_SEL3D_NONE
        } ?? CGPoint(x: -40, y: -40)
        func resetModes() {
            pickingEdges = false
            dedicatedEdgeTool = false
            pickSketchPlanes = false
            pickingPair = false
            sketchRegions = []
            sweepSection = nil
            moveHandles = nil
            previewBuffers = nil
            allowPull = false
            extrudeDragEnabled = false
            dragging = nil
            crossBodyNoticeActive = false
            hoverID = .zero
        }
        func setSelection(_ kind: PickKind, _ multiple: Bool, _ ids: [PickID]) {
            selection?.wrappedValue.kind = kind
            selection?.wrappedValue.multiple = multiple
            selection?.wrappedValue.ids = ids
        }
        func tapElement(_ id: PickID, _ cKind: UInt32, pointer: UInt32 = RAD_POINTER3D_PEN,
                        event: UInt32 = RAD_EVT3D_TAP, edgeTool: Bool = false,
                        regionPick: Bool = false, planePick: Bool = false) -> rad_selection3d_output? {
            applyResolvedSelection(at: CGPoint(x: 10, y: 10), hit: .element(id, cKind),
                                   pointer: pointer, event: event,
                                   edgeTool: edgeTool, regionPick: regionPick, planePick: planePick)
        }
        let pen = RAD_POINTER3D_PEN, finger = RAD_POINTER3D_FINGER
        let tapEvt = RAD_EVT3D_TAP, doubleEvt = RAD_EVT3D_DOUBLE_TAP

        // 1. Shared policy entry, explicit PickKind <-> RAD_SEL3D_* mapping,
        //    didSet-safe assignment order, multi-select residue clearing.
        let mappingOK = Selection.cKind(.face) == RAD_SEL3D_FACE &&
            Selection.cKind(.edge) == RAD_SEL3D_EDGE &&
            Selection.cKind(.vertex) == RAD_SEL3D_VERTEX &&
            Selection.cKind(.body) == RAD_SEL3D_BODY &&
            Selection.pickKind(forCKind: RAD_SEL3D_FACE) == .face &&
            Selection.pickKind(forCKind: RAD_SEL3D_EDGE) == .edge &&
            Selection.pickKind(forCKind: RAD_SEL3D_VERTEX) == .vertex &&
            Selection.pickKind(forCKind: RAD_SEL3D_BODY) == .body &&
            Selection.pickKind(forCKind: RAD_SEL3D_NONE) == nil &&
            Selection.pickKind(forCKind: RAD_SEL3D_REGION) == nil &&
            UInt32(PickKind.face.rawValue) != RAD_SEL3D_FACE
        var pure = Selection()
        for e in [UInt32(11), 12, 13, 14] {
            _ = pure.applyPolicy(hitKind: RAD_SEL3D_EDGE, hitBody: 0, hitElement: e,
                                 pointer: pen, event: tapEvt, edgeTool: false)
        }
        let pureEdgeAccum = pure.ids.count == 4 && pure.multiple && pure.kind == .edge &&
            pure.ids.allSatisfy { $0.x == 0 }
        pure.ids = [PickID(0, 14)]
        pure.multiple = false
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_EDGE, hitBody: 0, hitElement: 15,
                             pointer: pen, event: tapEvt, edgeTool: false)
        let pureExternalMultipleOff = pure.ids == [PickID(0, 14), PickID(0, 15)]
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_FACE, hitBody: 0, hitElement: 77,
                             pointer: pen, event: tapEvt, edgeTool: false)
        let pureFaceReplacesEdges = pure.kind == .face && pure.ids == [PickID(0, 77)] && !pure.multiple
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_NONE, pointer: finger, event: tapEvt, edgeTool: false)
        let pureBlankClearsMultiple = pure.ids.isEmpty && !pure.multiple
        var legacyTap = Selection()
        legacyTap.canvasTap((PickID(0, 9), .edge), pencil: true)
        legacyTap.canvasTap((PickID(0, 10), .edge), pencil: true)
        legacyTap.canvasTap((.zero, .face), pencil: false)
        let legacyWrapperOK = legacyTap.ids.isEmpty && !legacyTap.multiple
        // History/model revision must be untouched at Viewport layer.
        let modelRevisionBefore = currentScene?.revision
        flags.policyV2 = mappingOK && pureEdgeAccum && pureExternalMultipleOff &&
            pureFaceReplacesEdges && pureBlankClearsMultiple && legacyWrapperOK

        // 2. Body 0 (element 0 for BODY, non-zero for face/edge) is never blank.
        resetModes()
        _ = tapElement(PickID(0, 0), RAD_SEL3D_BODY)
        let bodyZeroTap = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)] && selection?.wrappedValue.multiple == false
        _ = tapElement(PickID(0, 42), RAD_SEL3D_FACE, event: doubleEvt)
        let bodyZeroFaceDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)]
        _ = tapElement(PickID(0, 7), RAD_SEL3D_EDGE, event: doubleEvt)
        let bodyZeroEdgeDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)]
        _ = tapElement(PickID(0, 42), RAD_SEL3D_FACE)
        let bodyZeroFaceSingle = selection?.wrappedValue.kind == .face &&
            selection?.wrappedValue.ids == [PickID(0, 42)]
        flags.bodyTapZero = bodyZeroTap && bodyZeroFaceDouble && bodyZeroEdgeDouble &&
            bodyZeroFaceSingle && blankPenCalls == 0

        // 3. Double tap selects body from edge/face/vertex, never toggles off,
        //    never fires blank-sketch/pull/sketch callbacks, and a stray single
        //    tap followed by double tap still ends on whole-body selection.
        resetModes()
        setSelection(.face, false, [])
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let dtEdge = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let dtRepeat = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 33), RAD_SEL3D_FACE, event: doubleEvt)
        let dtFace = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 34), RAD_SEL3D_VERTEX, event: doubleEvt)
        let dtVertex = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        setSelection(.face, false, [])
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE) // simulated early single tap
        let straySingleBefore = selection?.wrappedValue.ids == [PickID(5, 31)]
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let strayThenDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(5, 0)] && selection?.wrappedValue.multiple == false

        // Screen-level single+double through processSelectionEvent at real GPU points.
        let rcTop = Direction.top.camera
        camera?.wrappedValue = rcTop
        let unitTop = 0.415 * min(bounds.width, bounds.height) / CGFloat(centerRadius.w)
        let scrFace = CGPoint(x: bounds.midX + 20 * unitTop + rcTop.offset.width,
                              y: bounds.midY + rcTop.offset.height)
        let scrEdge = CGPoint(x: bounds.midX - 5 * unitTop + rcTop.offset.width,
                              y: bounds.midY + rcTop.offset.height)
        processSelectionEvent(at: scrFace, pointer: pen, event: doubleEvt)
        let screenFaceDouble = selection?.wrappedValue.kind == .body &&
            (selection?.wrappedValue.ids.first?.y == 0) &&
            selection?.wrappedValue.ids.isEmpty == false
        let scrEdgeHit = smartPick(scrEdge, from: rcTop)
        handlePencilTap(at: scrEdge)
        let screenSingle = scrEdgeHit.0.y != 0 && selection?.wrappedValue.ids.isEmpty == false
        processSelectionEvent(at: scrEdge, pointer: pen, event: doubleEvt)
        let screenDouble = scrEdgeHit.0.y != 0 &&
            selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(scrEdgeHit.0.x, 0)]
        let noSideEffectsOnSelect = blankPenCalls == 0 && pullCalls == 0 &&
            sketchCallbackCount() == 0 && currentScene?.revision == modelRevisionBefore
        flags.doubleTapBody = dtEdge && dtRepeat && dtFace && dtVertex && straySingleBefore &&
            strayThenDouble && screenFaceDouble && screenSingle && screenDouble && noSideEffectsOnSelect

        // 4. Finger taps on geometry never change selection; finger & pen on
        //    blank clear ids, multiple and local highlight without creating
        //    sketches or touching model callbacks.
        resetModes()
        setSelection(.edge, true, [PickID(5, 41), PickID(5, 42)])
        let beforeFinger = selection?.wrappedValue
        for (id, ck) in [(PickID(5, 51), RAD_SEL3D_FACE), (PickID(5, 41), RAD_SEL3D_EDGE),
                         (PickID(5, 61), RAD_SEL3D_VERTEX)] {
            _ = tapElement(id, ck, pointer: finger, event: tapEvt)
            _ = tapElement(id, ck, pointer: finger, event: doubleEvt)
        }
        _ = applyResolvedSelection(at: CGPoint(x: 5, y: 5),
                                   hit: ResolvedHit(id: PickID(9, 0), cKind: RAD_SEL3D_REGION),
                                   pointer: finger, event: tapEvt,
                                   edgeTool: false, regionPick: false, planePick: false)
        handleDirectTap(at: scrEdge)
        let fingerIgnored = selection?.wrappedValue.ids == beforeFinger?.ids &&
            selection?.wrappedValue.kind == beforeFinger?.kind &&
            selection?.wrappedValue.multiple == beforeFinger?.multiple &&
            clearCalls == 0
        let clearBeforeFingerBlank = clearCalls
        hoverID = PickID(5, 41)
        processSelectionEvent(at: verifiedBlankPoint, pointer: finger, event: tapEvt)
        let fingerBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false && clearCalls == clearBeforeFingerBlank + 1 &&
            hoverID == .zero
        setSelection(.edge, true, [PickID(5, 41), PickID(5, 42)])
        hoverID = PickID(5, 42)
        processSelectionEvent(at: verifiedBlankPoint, pointer: pen, event: tapEvt)
        let penBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false
        setSelection(.face, true, [PickID(5, 52), PickID(5, 53)])
        _ = tapElement(.zero, RAD_SEL3D_NONE, pointer: pen, event: doubleEvt)
        let penDoubleBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false
        // Also verify with an external clear callback that resets selection to default.
        onClearSelection = {
            clearCalls += 1
            setSelection(.face, false, [])
        }
        setSelection(.vertex, true, [PickID(5, 61), PickID(5, 62)])
        _ = tapElement(.zero, RAD_SEL3D_NONE, pointer: finger, event: tapEvt)
        let externalClearConsistent = selection?.wrappedValue.kind == .face &&
            selection?.wrappedValue.multiple == false && selection?.wrappedValue.ids.isEmpty == true
        flags.fingerGeometryIgnore = fingerIgnored
        flags.noBlankSketchOnBlank = fingerBlankCleared && penBlankCleared &&
            penDoubleBlankCleared && externalClearConsistent &&
            blankPenCalls == 0 && sketchCallbackCount() == 0 && pullCalls == 0 &&
            allowsBlankWorldPenSketch == false && blankPen?.isEnabled == false &&
            currentScene?.revision == modelRevisionBefore
        flags.debugDetail = "nbSub=\(fingerBlankCleared ? 1 : 0)\(penBlankCleared ? 1 : 0)\(penDoubleBlankCleared ? 1 : 0)\(externalClearConsistent ? 1 : 0) nbSide=\(blankPenCalls),\(sketchCallbackCount()),\(pullCalls),\(allowsBlankWorldPenSketch ? 1 : 0),\(blankPen?.isEnabled == true ? 1 : 0)"

        // 5. Dedicated edge tool: accumulate 4, toggle one off (3), survive
        //    external multiple=false, keep tool on face/vertex taps, ignore
        //    double tap, reject cross-body edges with notice and clear notice on
        //    next valid same-body edge.
        resetModes()
        pickingEdges = true
        setSelection(.edge, true, [])
        for e in [UInt32(101), 102, 103, 104] {
            _ = tapElement(PickID(5, e), RAD_SEL3D_EDGE, edgeTool: true)
        }
        let accum4 = selection?.wrappedValue.ids.count == 4 && selection?.wrappedValue.multiple == true &&
            selection?.wrappedValue.kind == .edge
        _ = tapElement(PickID(5, 102), RAD_SEL3D_EDGE, edgeTool: true)
        let removedOne = selection?.wrappedValue.ids.count == 3 &&
            selection?.wrappedValue.ids.contains(PickID(5, 102)) == false
        // Note: Selection.multiple = false itself truncates ids to suffix(1);
        // seed one known edge, clear multiple, then tap a new edge and verify
        // it appends instead of replacing the existing edge.
        selection?.wrappedValue.ids = [PickID(5, 104)]
        selection?.wrappedValue.multiple = false
        _ = tapElement(PickID(5, 105), RAD_SEL3D_EDGE, edgeTool: true)
        let accumDespiteExternalFalse = selection?.wrappedValue.ids == [PickID(5, 104), PickID(5, 105)]
        let keptEdgeIDs = selection?.wrappedValue.ids ?? []
        let clearBeforeMiss = clearCalls
        _ = tapElement(PickID(5, 201), RAD_SEL3D_FACE, edgeTool: true)
        let faceMissKept = selection?.wrappedValue.ids == keptEdgeIDs && pickingEdges == true &&
            selection?.wrappedValue.kind == .edge && clearCalls == clearBeforeMiss
        _ = tapElement(PickID(5, 202), RAD_SEL3D_VERTEX, edgeTool: true)
        let vertexMissKept = selection?.wrappedValue.ids == keptEdgeIDs && pickingEdges == true
        _ = tapElement(PickID(5, 104), RAD_SEL3D_EDGE, event: doubleEvt, edgeTool: true)
        let edgeToolDoubleIgnored = selection?.wrappedValue.ids == keptEdgeIDs &&
            selection?.wrappedValue.ids.contains(PickID(5, 104)) == true
        _ = tapElement(PickID(5, 201), RAD_SEL3D_FACE, event: doubleEvt, edgeTool: true)
        let edgeToolFaceDoubleIgnored = selection?.wrappedValue.ids == keptEdgeIDs
        flags.edgeToolPersist = accum4 && removedOne && accumDespiteExternalFalse &&
            faceMissKept && vertexMissKept && edgeToolDoubleIgnored && edgeToolFaceDoubleIgnored

        let invalidBeforeCross = invalidEdgeCalls
        let idsBeforeCross = selection?.wrappedValue.ids
        _ = tapElement(PickID(8, 301), RAD_SEL3D_EDGE, edgeTool: true) // different body (8 != 5)
        let crossRejected = selection?.wrappedValue.ids == idsBeforeCross &&
            invalidEdgeCalls == invalidBeforeCross + 1 &&
            (notices.last ?? nil)?.contains("同一实体") == true && crossBodyNoticeActive
        let noticeCountAfterReject = notices.count
        _ = tapElement(PickID(5, 106), RAD_SEL3D_EDGE, edgeTool: true)
        let nextSameBodyOK = selection?.wrappedValue.ids.count == keptEdgeIDs.count + 1 &&
            selection?.wrappedValue.ids.contains(PickID(5, 106)) == true &&
            keptEdgeIDs.allSatisfy { selection?.wrappedValue.ids.contains($0) == true } &&
            notices.count == noticeCountAfterReject + 1 &&
            (notices.last ?? nil) == nil && !crossBodyNoticeActive &&
            pickingEdges == true
        // Blank CLEAR inside edge tool keeps local edge tool alive and kind .edge.
        _ = tapElement(.zero, RAD_SEL3D_NONE, edgeTool: true)
        let edgeToolBlankKeepsTool = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false &&
            selection?.wrappedValue.kind == .edge && pickingEdges == true
        // dedicatedEdgeTool parameter drives the same edge_tool policy path.
        pickingEdges = false
        dedicatedEdgeTool = true
        _ = tapElement(PickID(5, 111), RAD_SEL3D_EDGE, edgeTool: dedicatedEdgeTool || pickingEdges)
        _ = tapElement(PickID(5, 112), RAD_SEL3D_EDGE, edgeTool: dedicatedEdgeTool || pickingEdges)
        let dedicatedParamWorks = selection?.wrappedValue.ids.count == 2 &&
            selection?.wrappedValue.ids.contains(PickID(5, 111)) == true &&
            selection?.wrappedValue.kind == .edge
        flags.crossBodyGuard = crossRejected && nextSameBodyOK &&
            edgeToolBlankKeepsTool && dedicatedParamWorks

        // 6. Region pick: residual multiple=true is reset, profile index 0
        //    (element == 0) is valid, region callback fires exactly once via
        //    the real screen path; outside geometry still smart-selects, and
        //    double tap selects the underlying whole body.
        resetModes()
        camera?.wrappedValue = rcTop
        let square = SketchProfile(start: SketchUV(u: -10, v: 10), chain: [
            SketchSegment(end: SketchUV(u: 10, v: 10)),
            SketchSegment(end: SketchUV(u: 10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: 10))
        ])
        let snap = SketchSnapshot(id: 91, name: "v2-region", visible: true,
                                  plane: SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0]),
                                  profiles: [square])
        sketchRegions = [snap]
        let rc = camera?.wrappedValue ?? rcTop
        let cc = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let fit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(rc.scale)
        func projectWorld(_ world: SIMD3<Double>) -> CGPoint {
            let rel = (world - cc) / Double(centerRadius.w)
            let qx = cos(Double(rc.yaw)) * rel.x - sin(Double(rc.yaw)) * rel.y
            let qy = sin(Double(rc.yaw)) * rel.x + cos(Double(rc.yaw)) * rel.y
            let vy = cos(Double(rc.tilt)) * qy - sin(Double(rc.tilt)) * rel.z
            return CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(qx * fit),
                           y: bounds.height / 2 + rc.offset.height - CGFloat(vy * fit))
        }
        let regionScreenPoint = projectWorld(snap.plane.world(SketchUV(u: 2, v: 3)))
        // Screen point that hits solid face/edge but lies outside the test region.
        let nonRegionFacePoint = blankCandidates.first {
            smartPick($0).0.y != 0 && hitSketchRegion(at: $0) == nil
        } ?? CGPoint(x: bounds.midX + 20 * unitTop, y: bounds.midY)
        let regionBlankPoint = blankCandidates.first {
            resolveSelectionHit(at: $0, planePick: false, edgeTool: false, regionPick: true).cKind == RAD_SEL3D_NONE
        }
        setSelection(.edge, true, [PickID(5, 501), PickID(5, 502)])
        let regionHitsOnScreen = hitSketchRegion(at: regionScreenPoint)?.1 == 0 &&
            hitSketchRegion(at: regionScreenPoint)?.0.id == 91
        handlePencilTap(at: regionScreenPoint)
        let regionSelectedOnce = regionTapCount == 1 && regionTapProfiles == [0] &&
            regionTapSketchIDs == [91] && selection?.wrappedValue.multiple == false &&
            selection?.wrappedValue.ids.isEmpty == true
        // Non-region solid geometry while region_pick still follows normal
        // vertex/edge/face selection and never gets swallowed or cleared.
        setSelection(.edge, false, [PickID(5, 601)])
        let nonRegionSmart = smartPick(nonRegionFacePoint)
        let nonRegionIsSolid = nonRegionSmart.0.y != 0 && hitSketchRegion(at: nonRegionFacePoint) == nil
        handlePencilTap(at: nonRegionFacePoint)
        let regionNonGeomSelected = nonRegionIsSolid && regionTapCount == 1 &&
            selection?.wrappedValue.ids == [nonRegionSmart.0]
        // Double tap on a projected region must select the underlying whole
        // body, not fire the region callback or keep the old selection.
        let regionUnderlying = smartPick(regionScreenPoint)
        setSelection(.face, false, [PickID(5, 602)])
        _ = processSelectionEvent(at: regionScreenPoint, pointer: pen, event: doubleEvt)
        let regionDoubleSelectsBody = regionUnderlying.0.y != 0 && regionTapCount == 1 &&
            selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(regionUnderlying.0.x, 0)]
        // Explicit region hit with sketch/body id 0 AND profile 0 still selects (not blank).
        if let region = hitSketchRegion(at: regionScreenPoint) {
            _ = applyResolvedSelection(at: regionScreenPoint,
                                       hit: ResolvedHit(id: .zero, cKind: RAD_SEL3D_REGION, region: region),
                                       pointer: pen, event: tapEvt,
                                       edgeTool: false, regionPick: true, planePick: false)
        }
        let regionZeroIdsOK = regionTapCount == 2 && selection?.wrappedValue.multiple == false
        let regionBlankCleared: Bool
        if let regionBlankPoint {
            handlePencilTap(at: regionBlankPoint)
            regionBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
                selection?.wrappedValue.multiple == false && regionTapCount == 2
        } else {
            regionBlankCleared = false
        }
        flags.regionMultiReset = regionHitsOnScreen && regionSelectedOnce && nonRegionIsSolid &&
            regionNonGeomSelected && regionDoubleSelectsBody && regionZeroIdsOK && regionBlankCleared &&
            sketchCallbackCount() == 0 && blankPenCalls == 0

        // 7. Plane pick step: both finger and Pencil route to plane callback via
        //    policy KEEP_TOOL_SELECTION without mutating existing selection.
        resetModes()
        sketchRegions = []
        pickSketchPlanes = true
        let pe = max(24.0, min(60.0, Double(centerRadius.w) * 0.75))
        let planeScreenPoint = projectWorld(SIMD3<Double>(pe * 0.8, pe * 0.8, 0))
        let presetIDs = [PickID(5, 701), PickID(5, 702)]
        setSelection(.edge, true, presetIDs)
        handleDirectTap(at: planeScreenPoint)
        let fingerPlaneOK = planeIndexCalls.last == 0 && planeIndexCalls.count == 1 &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        handlePencilTap(at: planeScreenPoint)
        let penPlaneOK = planeIndexCalls.last == 0 && planeIndexCalls.count == 2 &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        var purePlane = Selection(kind: .edge, multiple: true, ids: presetIDs)
        let purePlaneOut = purePlane.applyPolicy(hitKind: RAD_SEL3D_FACE, hitBody: 5, hitElement: 709,
                                                 pointer: finger, event: tapEvt, edgeTool: false, planePick: true)
        let purePlaneKept = purePlaneOut?.action == RAD_ACT3D_KEEP_TOOL_SELECTION &&
            purePlane.ids == presetIDs && purePlane.multiple
        flags.planePickStep = fingerPlaneOK && penPlaneOK && purePlaneKept

        // 8. Gesture separation, acyclic failure graph, double-tap window and
        //    model-drag vs camera mutual exclusion.
        let pencilTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
        let fingerTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
        // Topological check of failureRequirements (edges from -> to).
        var adjacency: [String: [String]] = [:]
        var nodes = Set<String>()
        for edge in failureRequirements {
            adjacency[edge.from, default: []].append(edge.to)
            nodes.insert(edge.from)
            nodes.insert(edge.to)
        }
        var visiting = Set<String>(), visited = Set<String>()
        func hasCycle(_ node: String) -> Bool {
            if visiting.contains(node) { return true }
            if visited.contains(node) { return false }
            visiting.insert(node)
            for next in adjacency[node] ?? [] where hasCycle(next) { return true }
            visiting.remove(node)
            visited.insert(node)
            return false
        }
        let acyclic = !nodes.contains(where: { hasCycle($0) })
        let depsOK = acyclic && failureRequirements.count == 1 &&
            failureRequirements.first?.from == "pen" && failureRequirements.first?.to == "twice"
        let typesOK = penTap?.allowedTouchTypes == pencilTypes &&
            doubleTap?.allowedTouchTypes == pencilTypes &&
            penTap?.delegate != nil && doubleTap?.delegate != nil &&
            cameraPan?.allowedTouchTypes == fingerTypes &&
            cameraPinch?.allowedTouchTypes == fingerTypes &&
            fingerTap?.allowedTouchTypes == fingerTypes &&
            cameraPan?.delegate != nil && cameraPinch?.delegate != nil && fingerTap?.delegate != nil &&
            (facePan as? ThresholdPanGestureRecognizer)?.minimumDistance ?? 0 >= 5 &&
            (extrudePan as? ThresholdPanGestureRecognizer)?.minimumDistance ?? 0 >= 5
        resetModes()
        allowPull = true
        setSelection(.face, false, [PickID(5, 801)])
        let pullPoint = CGPoint(x: bounds.midX + 30, y: bounds.midY)
        penDown = pullPoint
        // Double-tap second contact inside 0.35s / 24pt blocks pull shouldBegin.
        lastPencilTapEndTime = CACurrentMediaTime()
        lastPencilTapEndPoint = CGPoint(x: pullPoint.x + 3, y: pullPoint.y - 2)
        let pullBlockedInWindow = facePan.map { !gestureRecognizerShouldBegin($0) } ?? false
        // Pause beyond 0.35s allows normal single pull.
        lastPencilTapEndTime = CACurrentMediaTime() - 1.0
        let pullAllowedAfterPause = facePan.map { gestureRecognizerShouldBegin($0) } ?? false
        // Active model drag blocks camera pan/pinch begin and simultaneous.
        let savedDragging = dragging
        dragging = FaceDrag(id: PickID(5, 801), origin: pullPoint, normal: SIMD3(0, 0, 1),
                            camera: rcTop, viewport: bounds.size, radius: centerRadius.w)
        let modelActive = isPencilModelDragActive
        let camPanBlocked = cameraPan.map { !gestureRecognizerShouldBegin($0) } ?? false
        let camPinchBlocked = cameraPinch.map { !gestureRecognizerShouldBegin($0) } ?? false
        let pullBlockedDuringOtherDrag = facePan.map { !gestureRecognizerShouldBegin($0) } ?? false
        let noSimulWithCamera: Bool = {
            guard let cp = cameraPan, let cz = cameraPinch else { return false }
            return !gestureRecognizer(cp, shouldRecognizeSimultaneouslyWith: cz)
        }()
        dragging = savedDragging
        lastPencilTapEndTime = savedTapTime
        flags.gestureMutex = depsOK && typesOK && pullBlockedInWindow && pullAllowedAfterPause &&
            modelActive && camPanBlocked && camPinchBlocked && pullBlockedDuringOtherDrag &&
            noSimulWithCamera
        flags.debugDetail += " gmSub=\(depsOK ? 1 : 0)\(typesOK ? 1 : 0)\(pullBlockedInWindow ? 1 : 0)\(pullAllowedAfterPause ? 1 : 0)\(modelActive ? 1 : 0)\(camPanBlocked ? 1 : 0)\(camPinchBlocked ? 1 : 0)\(pullBlockedDuringOtherDrag ? 1 : 0)\(noSimulWithCamera ? 1 : 0)"

        // 9. Smart pick priority: pure candidates + real GPU overlapping crops.
        let pVertex = Selection.smartPriority(vertex: PickID(0, 9), edge: PickID(0, 5), face: PickID(0, 3))
        let pEdge = Selection.smartPriority(vertex: .zero, edge: PickID(0, 5), face: PickID(0, 3))
        let pFace = Selection.smartPriority(vertex: .zero, edge: .zero, face: PickID(0, 3))
        let pBlank = Selection.smartPriority(vertex: .zero, edge: .zero, face: .zero)
        let purePriorityOK = pVertex?.kind == .vertex && pVertex?.cKind == RAD_SEL3D_VERTEX &&
            pEdge?.kind == .edge && pEdge?.cKind == RAD_SEL3D_EDGE &&
            pFace?.kind == .face && pFace?.cKind == RAD_SEL3D_FACE && pBlank == nil
        // Real GPU probes (same probes as smartOK); smartOK separately proves
        // vertex/edge/face kinds on the board. Overlap booleans confirm lower
        // tiers are present when available so priority is not vacuous.
        let vc = CGPoint(x: bounds.midX - 37 * unitTop, y: bounds.midY + 25 * unitTop)
        let vertexPointHit = smartPick(vc, from: rcTop)
        let gpuPriorityOK = vertexPointHit.1 == .vertex && smartPick(scrEdge, from: rcTop).1 == .edge
        flags.smartPriority = purePriorityOK && gpuPriorityOK

        flags.policyV2 = flags.policyV2 && modelRevisionBefore == currentScene?.revision
        return flags
    }
#endif

    override func draw(_ rect: CGRect) {
        guard bounds.width > 0, bounds.height > 0,
              let pass = currentRenderPassDescriptor, let drawable = currentDrawable,
              let cmd = queue?.makeCommandBuffer(),
              let encoder = cmd.makeRenderCommandEncoder(descriptor: pass) else { return }
        encode(encoder, size: bounds.size, origin: CGPoint(x: bounds.midX, y: bounds.midY),
               picking: false, edge: !pickSketchPlanes && edgeMode, vertex: !pickSketchPlanes && selection?.wrappedValue.kind == .vertex)
        encoder.endEncoding()
        cmd.present(drawable)
        cmd.commit()
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        verifyPicking()
        if ViewportFrameProbe.active {
            ViewportFrameProbe.record(meshID: meshIdentity, previewID: previewBuffers?.0)
        }
#endif
    }

    private func encode(_ encoder: MTLRenderCommandEncoder, size: CGSize, origin: CGPoint,
                        picking: Bool, edge: Bool, vertex: Bool, viewpoint: Camera? = nil) {
        let live = picking ? nil : previewBuffers
        guard let c = viewpoint ?? camera?.wrappedValue, let depth else { return }
        let fit = 0.83 * min(bounds.width, bounds.height) * c.scale
        let transform = SIMD4<Float>(Float(fit / size.width), Float(fit / size.height),
            Float(2 * (bounds.midX + c.offset.width - origin.x) / size.width),
            Float(-2 * (bounds.midY + c.offset.height - origin.y) / size.height))
        let options = SIMD4<Float>(Float(size.width), Float(size.height), vertex ? 2 : (edge ? 1 : 0),
                                   picking ? 1 : (live == nil ? 0 : -1))
        var uniforms = (centerRadius, transform, SIMD4(cos(c.yaw), sin(c.yaw), cos(c.tilt), sin(c.tilt)), options)
        var appearance: Int32 = SketchStyle.isLight ? 1 : 0
        if grid && !picking, let gridPipeline {
            encoder.setRenderPipelineState(gridPipeline)
            encoder.setFragmentBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }
        guard let vertices = live?.1 ?? self.vertices, let faces = live?.2 ?? self.faces,
              let fill = picking ? pickFaces : pipeline else { return }
        var ids = selection?.wrappedValue.ids ?? []
        if let sel = selection?.wrappedValue, sel.kind == .body {
            let wanted = Set(sel.ids.map { $0.x })
            ids = metrics.filter { $0.kind == PickKind.face.rawValue && wanted.contains($0.body) }
                .map { PickID($0.body, $0.element) }
        }
        if pickSketchPlanes { ids = [] }
        if !picking && hoverID.y != 0 { ids.append(hoverID) }
        if let dragging { ids = [dragging.id] }
        if live != nil { ids = [] }
        let selected = [PickID(UInt32(ids.count),0)] + ids
        encoder.setRenderPipelineState(fill)
        var style = SIMD2<Int32>(Int32(surfaceStyle.rawValue),0)
        if !picking {
            encoder.setFragmentBytes(&style, length: 8, index: 0)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
        }
        encoder.setDepthStencilState(depth)
        encoder.setVertexBuffer(vertices, offset: 0, index: 0)
        encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
        encoder.setVertexBuffer(faces, offset: 0, index: 2)
        encoder.setVertexBuffer(live?.3 ?? normals, offset: 0, index: 4)
        selected.withUnsafeBytes { raw in
            if raw.count <= 4096 {
                encoder.setVertexBytes(raw.baseAddress!, length: raw.count, index: 3)
            } else {
                encoder.setVertexBuffer(device?.makeBuffer(bytes: raw.baseAddress!, length: raw.count), offset: 0, index: 3)
            }
        }
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: vertices.length / 12)
        // Visual overlay passes never change the integer ID pick pass.
        guard live == nil, let stroke = picking ? pickEdges : edgePipeline else { return }
        encoder.setRenderPipelineState(stroke)
        func lines(_ positions: MTLBuffer?, _ ids: MTLBuffer?, hidden: Bool = false) {
            guard let positions, let ids else { return }
            encoder.setDepthStencilState(hidden ? occludedDepth : depth)
            if !picking {
                style.y = hidden ? 1 : (!visibleEdges && uniforms.3.z == 1 ? 2 : 0)
                encoder.setFragmentBytes(&style, length: 8, index: 0)
            }
            encoder.setVertexBuffer(positions, offset: 0, index: 0)
            encoder.setVertexBuffer(ids, offset: 0, index: 2)
            encoder.setVertexBytes(&appearance, length: 4, index: 5)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: ids.length / 8 * 6)
        }
        if picking {
            if vertex { lines(points, pointIDs) }
            else if edge { lines(segments,edges) }
            return
        }
        if visibleEdges || hiddenEdges || edge {
            uniforms.3.z = edge ? 1 : 0
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            if hiddenEdges { lines(segments, edges, hidden: true) }
            if visibleEdges || edge {
                lines(segments,edges)
            }
        }
        if vertex {
            uniforms.3.z = 2
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            lines(points,pointIDs)
        }
    }

    private static let shader = """
    #include <metal_stdlib>
    using namespace metal;
    struct GridOut { float4 position [[position]]; float2 clip; };
    vertex GridOut gridVertex(uint i [[vertex_id]]) {
        float2 p = float2(i==1 ? 3 : -1, i==2 ? 3 : -1);
        return {float4(p, 1, 1), p};
    }
    fragment float4 gridColor(GridOut in [[stage_in]], constant float4 *u [[buffer(1)]],
                             constant int &appearance [[buffer(2)]]) {
        // Invert the orthographic camera on world Z=0, in millimetres.
        float4 r=u[2];
        float2 q=(in.clip-u[1].zw)*u[0].w/u[1].xy;
        bool light = appearance == 1;
        float3 base = light ? float3(.933,.941,.953) : float3(.075,.085,.10);
        float3 side = light ? float3(.62,.66,.70) : float3(.30,.36,.44);
        float3 grid = light ? float3(.72,.75,.78) : float3(.16,.20,.25);
        float3 axisX = light ? float3(.72,.24,.20) : float3(.86,.37,.32);
        float3 axisY = light ? float3(.14,.48,.32) : float3(.26,.65,.45);
        if (abs(r.z)<.015) {
            float axis=abs(q.y-u[0].z*r.w)/max(fwidth(q.y),.0001);
            return float4(mix(base,side,1-smoothstep(.5,1.5,axis)),1);
        }
        q.y=(q.y-u[0].z*r.w)/r.z;
        float2 xy=u[0].xy+float2(r.x*q.x+r.y*q.y,-r.y*q.x+r.x*q.y);
        float2 pixel=max(fwidth(xy),float2(.0001));
        float2 d=abs(xy-10*round(xy/10))/pixel;
        float2 line=(1-smoothstep(.2,1.2,d))*(1-smoothstep(1.,3.,pixel));
        float3 color=mix(base,grid,max(line.x,line.y));
        float2 axis=1-smoothstep(.8,2.,abs(xy)/pixel);
        color=mix(color,axisX,axis.y);
        color=mix(color,axisY,axis.x);
        return float4(color,1);
    }
    bool containsID(constant uint2 *selected, uint2 ref) {
        for (uint i=1; i<=selected[0].x; ++i) if (all(ref==selected[i])) return true;
        return false;
    }
    struct Out {
        float4 position [[position]];
        float3 color;
        uint2 ref [[flat]];
        float3 normal;
        float strokeDistance;
    };
    float3 rotatePoint(float3 p, float4 r) {
        float2 xy = float2(r.x*p.x-r.y*p.y, r.y*p.x+r.x*p.y);
        return float3(xy.x, r.z*xy.y-r.w*p.z, r.w*xy.y+r.z*p.z);
    }
    float4 project(float3 vertexPosition, constant float4 *u) {
        float3 p = rotatePoint((vertexPosition-u[0].xyz)/u[0].w, u[2]);
        return float4(p.xy*u[1].xy+u[1].zw, 0.5-(u[3].w<0 ? 0.025 : 0.48)*p.z, 1);
    }
    vertex Out projectMesh(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]],
                           device const packed_float3 *normals [[buffer(4)]]) {
        float3 n = normals[i];
        if (dot(n,n) < 0.0001) {
            // Imported triangle meshes have no analytic surface.
            uint base = (i/3)*3;
            float3 a = v[base], b = v[base+1], c = v[base+2];
            n = cross(b-a,c-a);
        }
        uint2 ref = u[3].z > 0 ? uint2(0) : ids[i/3];
        float highlight = (ref.y && containsID(selected,ref)) ? 1.0 : 0.0;
        return {project(v[i],u), float3(highlight), ref, rotatePoint(n,u[2]),0};
    }
    vertex Out projectEdge(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]],
                           constant int *appearance [[buffer(5)]]) {
        uint s=i/6, k=i%6;
        bool active=u[3].z>0 && containsID(selected,ids[s]) && u[3].w==0;
        float3 idle = (appearance && appearance[0]==1) ? float3(.18,.22,.28) : float3(.06,.16,.26);
        if (u[3].z==2) {
            float4 point=project(v[s],u);
            float2 corner=float2(k==0 || k==1 || k==3 ? -1 : 1,k==0 || k==2 || k==5 ? -1 : 1);
            point.xy += corner*(active ? 14 : 9)/u[3].xy;
            point.z -= .00015;
            return {point,active ? float3(1,.47,.02) : idle,ids[s],float3(0),0};
        }
        float4 a=project(v[2*s],u), b=project(v[2*s+1],u);
        float2 delta=(b.xy-a.xy)*u[3].xy;
        float2 normal=float2(-delta.y,delta.x)/max(length(delta),0.00001);
        float4 p=(k==0 || k==1 || k==3) ? a : b;
        float signValue=(k==0 || k==2 || k==5) ? -1 : 1;
        p.xy += signValue*normal*(active ? 4.5 : 1.6)/u[3].xy;
        p.z -= 0.00015;
        return {p,active ? float3(1,.47,.02) : idle,ids[s],float3(0), (k==0 || k==1 || k==3) ? 0.0 : length(delta)*.5};
    }
    fragment float4 shade(Out in [[stage_in]], constant int2 &style [[buffer(0)]],
                          constant int &appearance [[buffer(2)]]) {
        if (style.y==1) {
            if (fract(in.strokeDistance/14.0) > .58) discard_fragment();
            return appearance==1 ? float4(.42,.45,.50,1) : float4(.42,.49,.58,1);
        }
        if (style.y==2 && in.color.x<.9) discard_fragment();
        if (dot(in.normal,in.normal) == 0) return float4(in.color,1);
        float light = saturate(dot(normalize(in.normal),normalize(float3(-0.4,0.7,0.65))));
        float3 color = mix(float3(0.09,0.23,0.38),float3(0.34,0.72,0.95),light);
        if (style.x==1) color = mix(float3(.22,.23,.25),float3(.87,.88,.90),light);
        if (style.x==2) color = .5+.5*normalize(in.normal);
        if (in.color.x > 0.5) color = mix(float3(.8,.27,.03),float3(1,.72,.18),light);
        return float4(color,1);
    }
    fragment uint2 identify(Out in [[stage_in]]) { return in.ref; }
    """
}
