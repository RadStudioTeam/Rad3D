import SwiftUI
import MetalKit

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
    case face, edge, vertex
    var label: String { self == .face ? "面" : self == .edge ? "边" : "点" }
}

struct Selection {
    var kind: PickKind = .face { didSet { ids.removeAll() } }
    var multiple = false {
        didSet { if !multiple { ids = Array(ids.suffix(1)) } }
    }
    var ids: [PickID] = []
    mutating func tap(_ id: PickID) {
        if id.y == 0 { ids.removeAll() }
        else if !multiple { ids = [id] }
        else if let index = ids.firstIndex(of: id) { ids.remove(at: index) }
        else { ids.append(id) }
    }
}

struct Camera {
    var yaw: Float = -0.46
    var tilt: Float = -0.94
    var scale: CGFloat = 1
    var offset: CGSize = .zero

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

    init(revision: UInt64, buffers: [String: Data]) {
        self.revision = revision
        self.buffers = buffers
        metrics = buffers["metrics"]?.withUnsafeBytes { Array($0.bindMemory(to: Rad3DMetric.self)) } ?? []
    }

    func measurement(_ selection: Selection, digits: Int) -> String {
        let ids = Set(selection.ids)
        let items = metrics.filter { $0.kind == selection.kind.rawValue && ids.contains(PickID($0.body,$0.element)) }
        guard let a = items.first else { return "" }
        func number(_ value: Double) -> String { value.formatted(.number.precision(.fractionLength(digits))) }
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
        }
    }
}

struct Viewport: UIViewRepresentable {
    let mesh: SceneMesh
    let grid: Bool
    @Binding var selection: Selection
    @Binding var camera: Camera
    let panMode: Bool
    var pencilOnly = false
    var onPlane: ((PickID) -> Void)?
    var onShortcut: ((Bool) -> Void)?
    let onFailure: (String) -> Void

    func makeUIView(context: Context) -> PlateView {
        let view = PlateView(frame: .zero, device: MTLCreateSystemDefaultDevice())
        do { try view.prepare(mesh) }
        catch { DispatchQueue.main.async { onFailure(error.localizedDescription) } }
        return view
    }

    func updateUIView(_ view: PlateView, context: Context) {
        view.camera = $camera
        view.selection = $selection
        view.grid = grid
        view.panMode = panMode
        view.pencilOnly = pencilOnly
        view.onPlane = onPlane
        view.onShortcut = onShortcut
        view.setNeedsDisplay()
    }
}

final class PlateView: MTKView, UIGestureRecognizerDelegate, UIPencilInteractionDelegate {
    var pencilOnly = false
    var onPlane: ((PickID) -> Void)?
    var onShortcut: ((Bool) -> Void)?
    private var hoverID = PickID.zero
    private var lastHover = 0.0
    var camera: Binding<Camera>?
    var panMode = false
    var selection: Binding<Selection>?
    var edgeMode: Bool { selection?.wrappedValue.kind == .edge }
    var grid = true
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
    private var vertices: MTLBuffer?
    private var centerRadius = SIMD4<Float>.zero

    func prepare(_ scene: SceneMesh) throws {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if ProcessInfo.processInfo.arguments.contains("--verify-kernel") { testScene = scene }
#endif
        let failure = NSError(domain: "Rad3D", code: 1,
                              userInfo: [NSLocalizedDescriptionKey: "无法创建 Metal 视口或加载网格"])
        guard let device, let queue = device.makeCommandQueue(),
              let mesh = scene.buffers["vertices"], !mesh.isEmpty, mesh.count % 36 == 0,
              let ids = scene.buffers["faces"], ids.count == mesh.count / 36 * 8,
              let lines = scene.buffers["segments"], lines.count % 24 == 0,
              let refs = scene.buffers["edges"], refs.count == lines.count / 24 * 8 else { throw failure }
        func upload(_ data: Data) throws -> MTLBuffer {
            try data.withUnsafeBytes { raw in
                guard let p = raw.baseAddress, let b = device.makeBuffer(bytes: p, length: raw.count)
                else { throw failure }
                return b
            }
        }
        faces = try upload(ids)
        let nodes = scene.metrics.filter { $0.kind == PickKind.vertex.rawValue }
        if !nodes.isEmpty {
            let xyz = nodes.flatMap { [Float($0.x),Float($0.y),Float($0.z)] }
            let keys = nodes.map { PickID($0.body,$0.element) }
            points = try xyz.withUnsafeBytes { try upload(Data($0)) }
            pointIDs = try keys.withUnsafeBytes { try upload(Data($0)) }
        }
        if !lines.isEmpty {
            segments = try upload(lines)
            edges = try upload(refs)
        }
        self.queue = queue
        isPaused = true
        enableSetNeedsDisplay = true
        isMultipleTouchEnabled = true
        depthStencilPixelFormat = .depth32Float
        sampleCount = device.supportsTextureSampleCount(4) ? 4 : 1
        clearColor = MTLClearColorMake(0.93, 0.95, 0.97, 1)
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
        try mesh.withUnsafeBytes { bytes in
            guard let ptr = bytes.baseAddress,
                  let buffer = device.makeBuffer(bytes: ptr, length: bytes.count) else { throw failure }
            vertices = buffer
            let floats = bytes.bindMemory(to: Float.self)
            var low = SIMD3<Float>(repeating: .infinity)
            var high = -low
            for i in stride(from: 0, to: floats.count, by: 3) {
                let point = SIMD3(floats[i], floats[i+1], floats[i+2])
                low = simd_min(low, point)
                high = simd_max(high, point)
            }
            centerRadius = SIMD4((low + high) / 2, max(0.001, length(high - low) / 2))
        }
        let drag = UIPanGestureRecognizer(target: self, action: #selector(moveCamera))
        drag.maximumNumberOfTouches = 1
        let pan = UIPanGestureRecognizer(target: self, action: #selector(moveCamera))
        pan.minimumNumberOfTouches = 2
        pan.maximumNumberOfTouches = 2
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(magnify))
        pinch.delegate = self
        let tap = UITapGestureRecognizer(target: self, action: #selector(selectAtTap))
        tap.require(toFail: drag)
        for recognizer in [drag, pan, pinch, tap] {
            recognizer.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
            addGestureRecognizer(recognizer)
        }
        let pen = UITapGestureRecognizer(target: self, action: #selector(selectAtTap))
        let twice = UITapGestureRecognizer(target: self, action: #selector(openPlane))
        twice.numberOfTapsRequired = 2
        pen.require(toFail: twice)
        let hover = UIHoverGestureRecognizer(target: self, action: #selector(preselect))
        for recognizer in [pen,twice,hover] {
            recognizer.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
            addGestureRecognizer(recognizer)
        }
        let pencil = UIPencilInteraction()
        pencil.delegate = self
        addInteraction(pencil)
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
    @objc private func openPlane(_ tap: UITapGestureRecognizer) {
        let face = pick(tap.location(in: self),edge: false)
        if face.y != 0 { onPlane?(face) }
    }
    @objc private func preselect(_ hover: UIHoverGestureRecognizer) {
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
        (other as? UIPanGestureRecognizer)?.minimumNumberOfTouches == 2
    }

    @objc private func moveCamera(_ g: UIPanGestureRecognizer) {
        guard var c = camera?.wrappedValue, g.state == .changed else { return }
        let delta = g.translation(in: self)
        g.setTranslation(.zero, in: self)
        if panMode || g.minimumNumberOfTouches == 2 {
            c.offset.width += delta.x
            c.offset.height += delta.y
        } else {
            c.yaw -= Float(delta.x) * 0.009
            c.tilt -= Float(delta.y) * 0.009
        }
        camera?.wrappedValue = c
    }

    @objc private func magnify(_ g: UIPinchGestureRecognizer) {
        guard var c = camera?.wrappedValue, g.state == .changed else { return }
        let a = g.location(in: self)
        c.zoom(g.scale, around: CGSize(width: a.x - bounds.midX, height: a.y - bounds.midY))
        g.scale = 1
        camera?.wrappedValue = c
    }

    @objc private func selectAtTap(_ tap: UITapGestureRecognizer) {
        if pencilOnly && !tap.allowedTouchTypes.contains(NSNumber(value: UITouch.TouchType.pencil.rawValue)) { return }
        hoverID = .zero
        selection?.wrappedValue.tap(pick(tap.location(in: self), edge: edgeMode,
                                         vertex: selection?.wrappedValue.kind == .vertex))
    }

    // A small orthographic crop centred on the touch. One sample per UIKit point.
    func pick(_ point: CGPoint, edge: Bool, vertex: Bool = false, from viewpoint: Camera? = nil) -> SIMD2<UInt32> {
        let radius = edge || vertex ? 12 : 0
        let side = 2 * radius + 1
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
        var best = radius * radius + 1
        var hit = SIMD2<UInt32>.zero
        for (i, ref) in samples.enumerated() where ref.y != 0 {
            let dx = i % side - radius, dy = i / side - radius
            let distance = dx*dx + dy*dy
            if distance < best { best = distance; hit = ref }
        }
        return hit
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
        let valid = toggled && span == "距离 " + mm(74) && gap.hasPrefix("间距 " + mm(6)) &&
            diameter.hasPrefix("直径 Ø" + mm(10)) && !directions.contains(0) && Set(directions).count == 6 &&
            face != 0 && back != 0 && face != back && rim != 0 && lower != 0 &&
            rim != lower && hit(-5,true,top) == rim && hit(5,true,moved) == rim &&
            hit(0,false,top) == 0 && hit(20,true,top) == 0 && hit(60,false,top) == 0
        let report = (valid ? "PASS" : "FAIL") + " faces=\(directions) rims=\(rim),\(lower) \(span) \(gap) \(diameter)"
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
#endif

    override func draw(_ rect: CGRect) {
        guard bounds.width > 0, bounds.height > 0,
              let pass = currentRenderPassDescriptor, let drawable = currentDrawable,
              let cmd = queue?.makeCommandBuffer(),
              let encoder = cmd.makeRenderCommandEncoder(descriptor: pass) else { return }
        encode(encoder, size: bounds.size, origin: CGPoint(x: bounds.midX, y: bounds.midY),
               picking: false, edge: edgeMode, vertex: selection?.wrappedValue.kind == .vertex)
        encoder.endEncoding()
        cmd.present(drawable)
        cmd.commit()
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        verifyPicking()
#endif
    }

    private func encode(_ encoder: MTLRenderCommandEncoder, size: CGSize, origin: CGPoint,
                        picking: Bool, edge: Bool, vertex: Bool, viewpoint: Camera? = nil) {
        guard let c = viewpoint ?? camera?.wrappedValue, let vertices, let faces, let depth,
              let fill = picking ? pickFaces : pipeline else { return }
        let fit = 0.83 * min(bounds.width, bounds.height) * c.scale
        let transform = SIMD4<Float>(Float(fit / size.width), Float(fit / size.height),
            Float(2 * (bounds.midX + c.offset.width - origin.x) / size.width),
            Float(-2 * (bounds.midY + c.offset.height - origin.y) / size.height))
        let options = SIMD4<Float>(Float(size.width), Float(size.height), vertex ? 2 : (edge ? 1 : 0), picking ? 1 : 0)
        var uniforms = (centerRadius, transform, SIMD4(cos(c.yaw), sin(c.yaw), cos(c.tilt), sin(c.tilt)), options)
        if grid && !picking, let gridPipeline {
            encoder.setRenderPipelineState(gridPipeline)
            encoder.setFragmentBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }
        var ids = selection?.wrappedValue.ids ?? []
        if !picking && hoverID.y != 0 { ids.append(hoverID) }
        let selected = [PickID(UInt32(ids.count),0)] + ids
        encoder.setRenderPipelineState(fill)
        encoder.setDepthStencilState(depth)
        encoder.setVertexBuffer(vertices, offset: 0, index: 0)
        encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
        encoder.setVertexBuffer(faces, offset: 0, index: 2)
        selected.withUnsafeBytes { raw in
            if raw.count <= 4096 {
                encoder.setVertexBytes(raw.baseAddress!, length: raw.count, index: 3)
            } else {
                encoder.setVertexBuffer(device?.makeBuffer(bytes: raw.baseAddress!, length: raw.count), offset: 0, index: 3)
            }
        }
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: vertices.length / 12)
        if edge || vertex, let segments = vertex ? points : segments,
           let edges = vertex ? pointIDs : edges, let stroke = picking ? pickEdges : edgePipeline {
            encoder.setRenderPipelineState(stroke)
            encoder.setVertexBuffer(segments, offset: 0, index: 0)
            encoder.setVertexBuffer(edges, offset: 0, index: 2)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: edges.length / 8 * 6)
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
    fragment float4 gridColor(GridOut in [[stage_in]], constant float4 *u [[buffer(1)]]) {
        // Invert the orthographic camera on world Z=0, in millimetres.
        float4 r=u[2];
        float2 q=(in.clip-u[1].zw)*u[0].w/u[1].xy;
        float3 base=float3(.93,.95,.97);
        if (abs(r.z)<.015) {
            float axis=abs(q.y-u[0].z*r.w)/max(fwidth(q.y),.0001);
            return float4(mix(base,float3(.54,.64,.73),1-smoothstep(.5,1.5,axis)),1);
        }
        q.y=(q.y-u[0].z*r.w)/r.z;
        float2 xy=u[0].xy+float2(r.x*q.x+r.y*q.y,-r.y*q.x+r.x*q.y);
        float2 pixel=max(fwidth(xy),float2(.0001));
        float2 d=abs(xy-10*round(xy/10))/pixel;
        float2 line=(1-smoothstep(.2,1.2,d))*(1-smoothstep(1.,3.,pixel));
        float3 color=mix(base,float3(.78,.83,.88),max(line.x,line.y));
        float2 axis=1-smoothstep(.8,2.,abs(xy)/pixel);
        color=mix(color,float3(.26,.65,.45),axis.x);
        color=mix(color,float3(.86,.37,.32),axis.y);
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
    };
    float3 rotatePoint(float3 p, float4 r) {
        float2 xy = float2(r.x*p.x-r.y*p.y, r.y*p.x+r.x*p.y);
        return float3(xy.x, r.z*xy.y-r.w*p.z, r.w*xy.y+r.z*p.z);
    }
    float4 project(float3 vertexPosition, constant float4 *u) {
        float3 p = rotatePoint((vertexPosition-u[0].xyz)/u[0].w, u[2]);
        return float4(p.xy*u[1].xy+u[1].zw, 0.5-0.48*p.z, 1);
    }
    vertex Out projectMesh(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]]) {
        uint base = (i/3)*3;
        float3 a = v[base], b = v[base+1], c = v[base+2];
        float3 n = rotatePoint(normalize(cross(b-a,c-a)), u[2]);
        float light = saturate(dot(n, normalize(float3(-0.4,0.7,0.65))));
        uint2 ref = u[3].z > 0 ? uint2(0) : ids[i/3];
        float3 color = mix(float3(0.09,0.23,0.38),float3(0.34,0.72,0.95),light);
        if (ref.y && containsID(selected,ref)) color = mix(float3(.8,.27,.03),float3(1,.72,.18),light);
        return {project(v[i],u), color, ref};
    }
    vertex Out projectEdge(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]]) {
        uint s=i/6, k=i%6;
        bool active=containsID(selected,ids[s]) && u[3].w==0;
        if (u[3].z==2) {
            float4 point=project(v[s],u);
            float2 corner=float2(k==0 || k==1 || k==3 ? -1 : 1,k==0 || k==2 || k==5 ? -1 : 1);
            point.xy += corner*(active ? 14 : 9)/u[3].xy;
            point.z -= .00015;
            return {point,active ? float3(1,.47,.02) : float3(.06,.16,.26),ids[s]};
        }
        float4 a=project(v[2*s],u), b=project(v[2*s+1],u);
        float2 delta=(b.xy-a.xy)*u[3].xy;
        float2 normal=float2(-delta.y,delta.x)/max(length(delta),0.00001);
        float4 p=(k==0 || k==1 || k==3) ? a : b;
        float signValue=(k==0 || k==2 || k==5) ? -1 : 1;
        p.xy += signValue*normal*(active ? 4.5 : 1.6)/u[3].xy;
        p.z -= 0.00015;
        return {p,active ? float3(1,.47,.02) : float3(.06,.16,.26),ids[s]};
    }
    fragment float4 shade(Out in [[stage_in]]) { return float4(in.color,1); }
    fragment uint2 identify(Out in [[stage_in]]) { return in.ref; }
    """
}
