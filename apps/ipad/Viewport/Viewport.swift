import MetalKit
import SwiftUI
import simd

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
    var faceCommand: ((ModelEdit) -> ModelEdit)?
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
    var onSketchFaceHover: ((Bool) -> Void)?
    var onSketchPlane: ((Int) -> Void)?
    var onSketchFace: ((PickID) -> Void)?
    var moveHandles: MoveHandles?
    var onMoveAxis: ((Int, Double?) -> Void)?
    var onMateFace: ((PickID) -> Void)?
    var onRepairTap: ((CGPoint) -> Void)?
    var onMovePoint: ((PickID) -> Void)?
    var extrudeDragEnabled = false
    var extrudeNormal: SIMD3<Double>?
    var onExtrudeCancel: (() -> Void)?
    var onExtrudeDragStart: (() -> Void)?
    var onExtrudeDrag: ((Double) -> Void)?
    var onExtrudeDragEnd: (() -> Void)?
    var dedicatedEdgeTool: Bool = false
    var allowsBlankWorldPenSketch: Bool = false
    var inspectOnly: Bool = false
    var onSelectionNotice: ((String?) -> Void)? = nil
    var onSelectionChange: ((Selection) -> Void)? = nil

    func makeUIView(context: Context) -> PlateView {
        let view = PlateView(frame: .zero, device: MTLCreateSystemDefaultDevice())
        do { try view.prepare(mesh, identity: identity) }
        catch { DispatchQueue.main.async { onFailure(CoreIssue.describe(error).message) } }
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
        view.faceCommand = faceCommand
        view.onInvalidEdgeBody = { onFailure(AppText.text("Fillets and chamfers can select edges from only one body")) }
        view.onInvalidFace = { onFailure(AppText.text("Push/pull supports planar faces only. Avoid cylindrical faces and fillets.")) }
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
        view.onSketchFaceHover = onSketchFaceHover
        view.onSketchPlane = onSketchPlane
        view.onSketchFace = onSketchFace
        view.moveHandles = moveHandles
        view.onMoveAxis = onMoveAxis
        view.onMateFace = onMateFace
        view.onRepairTap = onRepairTap
        view.onMovePoint = onMovePoint
        view.extrudeDragEnabled = extrudeDragEnabled
        view.extrudeNormal = extrudeNormal
        view.onExtrudeCancel = onExtrudeCancel
        view.onExtrudeDragStart = onExtrudeDragStart
        view.onExtrudeDrag = onExtrudeDrag
        view.onExtrudeDragEnd = onExtrudeDragEnd
        view.dedicatedEdgeTool = dedicatedEdgeTool
        view.allowsBlankWorldPenSketch = allowsBlankWorldPenSketch
        view.inspectOnly = inspectOnly
        view.onSelectionNotice = onSelectionNotice
        view.onSelectionChange = onSelectionChange
        view.syncDisplayState(mesh: mesh, identity: identity, previewID: pullPreviewID,
                              camera: camera, selection: selection, grid: grid,
                              surfaceStyle: surfaceStyle, visibleEdges: visibleEdges,
                              hiddenEdges: hiddenEdges)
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
                hoveredFace = false
                planeNoticeActive = false
                setNeedsDisplay()
            }
        }
    }
    var hoveredPlane: Int?
    var hoveredFace = false
    var planeNoticeActive = false
    var onPlaneHover: ((Int?) -> Void)?
    var onSketchFaceHover: ((Bool) -> Void)?
    var onSketchPlane: ((Int) -> Void)?
    var onSketchFace: ((PickID) -> Void)?
    var moveHandles: MoveHandles?
    var onMoveAxis: ((Int, Double?) -> Void)?
    var onMateFace: ((PickID) -> Void)?
    var onRepairTap: ((CGPoint) -> Void)?
    var onMovePoint: ((PickID) -> Void)?
    var extrudeDragEnabled = false
    var extrudeNormal: SIMD3<Double>?
    var onExtrudeCancel: (() -> Void)?
    var onExtrudeDragStart: (() -> Void)?
    var onExtrudeDrag: ((Double) -> Void)?
    var onExtrudeDragEnd: (() -> Void)?
    var dedicatedEdgeTool = false
    var allowsBlankWorldPenSketch = false {
        didSet { blankPen?.isEnabled = allowsBlankWorldPenSketch }
    }
    var inspectOnly = false {
        didSet {
            if inspectOnly, hoverID != .zero {
                hoverID = .zero
                setNeedsDisplay()
            }
        }
    }
    var onSelectionNotice: ((String?) -> Void)?
    var onSelectionChange: ((Selection) -> Void)?
    static let crossBodyMessage = AppText.text("Fillets and chamfers can select edges from only one body")
    var crossBodyNoticeActive = false
    weak var facePan: UIPanGestureRecognizer?
    weak var blankPen: UIPanGestureRecognizer?
    weak var cameraPan: UIPanGestureRecognizer?
    weak var cameraPinch: UIPinchGestureRecognizer?
    weak var penTap: UITapGestureRecognizer?
    weak var doubleTap: UITapGestureRecognizer?
    weak var fingerTap: UITapGestureRecognizer?
    weak var hoverGesture: UIGestureRecognizer?
    /// Mirrors every `require(toFail:)` installed in `prepare` as (dependent, prerequisite).
    var failureRequirements: [(from: String, to: String)] = []
    var lastPencilTapEndTime: TimeInterval = -1000
    var lastPencilTapEndPoint = CGPoint.zero
    var pencilDownPoint: CGPoint?
    var pencilTouchMoved = false

    var isPencilModelDragActive: Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude.state == .began || extrude.state == .changed { return true }
        if activeKnob != nil, extrudeDrag != nil { return true }
        return false
    }

    func isOtherModelDragActive(than recognizer: UIGestureRecognizer) -> Bool {
        if dragging != nil { return true }
        if let pan = facePan, pan !== recognizer, pan.state == .began || pan.state == .changed { return true }
        if let extrude = extrudePan, extrude !== recognizer, extrude.state == .began || extrude.state == .changed { return true }
        return false
    }
    var activeKnob: MoveHandles.Knob?
    weak var extrudePan: UIPanGestureRecognizer?
    var extrudeDrag: FaceDrag?
    var penDown = CGPoint.zero
    var dragging: FaceDrag?
    var metrics: [Rad3DMetric] = []
    var onPull: ((ModelEdit?,Bool) -> Void)?
    var faceCommand: ((ModelEdit) -> ModelEdit)?
    var allowPull = false
    var previewBuffers: (UUID,MTLBuffer,MTLBuffer,MTLBuffer)?
    let guide = CAShapeLayer()
    let dimension = UILabel()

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

    func require(_ gesture: UIGestureRecognizer, toFail other: UIGestureRecognizer,
                         name: String, otherName: String) {
        gesture.require(toFail: other)
        failureRequirements.append((from: name, to: otherName))
    }

    /// Apple Pencil double-tap protection window: a second pen contact within
    /// 0.35 s and 24 pt of a light (non-dragging) pen tap is a double tap, never a
    /// fresh pull-drag start.
    func isInDoubleTapWindow(at location: CGPoint) -> Bool {
        let elapsed = CACurrentMediaTime() - lastPencilTapEndTime
        guard elapsed >= 0, elapsed < 0.35 else { return false }
        return hypot(location.x - lastPencilTapEndPoint.x, location.y - lastPencilTapEndPoint.y) < 24
    }

    func isNavigationGesture(_ gesture: UIGestureRecognizer) -> Bool {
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
        if inspectOnly {
            if gestureRecognizer === cameraPan || gestureRecognizer === cameraPinch {
                return touch.type == .direct
            }
            return false
        }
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

    private func showGuide(_ d: FaceDrag, _ amount: Double, value: Double) {
        let badge = SketchStyle.FloatingBadge.self
        let color: UIColor = value < 0 ? badge.cutBorder : badge.stretchBorder
        let borderColor: UIColor = abs(amount) < 1e-9 ? badge.idleBorder : color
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
        dimension.attributedText = badge.attributedDimension(
            title: value < 0 ? AppText.text("Cut") : AppText.text("Extrude"),
            value: value,
            unit: "mm",
            signed: value == amount && abs(amount) >= 1e-9
        )
        dimension.layer.backgroundColor = badge.labelBackground.cgColor
        dimension.layer.borderColor = borderColor.cgColor
        dimension.layer.shadowOpacity = Float(badge.shadowOpacity)
        let measured = dimension.sizeThatFits(CGSize(width: badge.labelMaxWidth, height: badge.labelHeight))
        let width = min(badge.labelMaxWidth, max(badge.labelMinWidth, ceil(measured.width) + badge.labelHorizontalPadding * 2))
        dimension.bounds = CGRect(x: 0, y: 0, width: width, height: badge.labelHeight)
        let halfWidth = width / 2
        let halfHeight = badge.labelHeight / 2
        dimension.center = CGPoint(x:max(halfWidth + 8, min(bounds.width - halfWidth - 8, tip.x)),
                                   y:max(halfHeight + 6, min(bounds.height - halfHeight - 6, tip.y - halfHeight - 22)))
        dimension.isHidden = false
    }

    @objc private func interruptPull() {
        requiresSystemDraw = true
        guard dragging != nil else { return }
        dragging = nil
        guide.isHidden = true
        dimension.isHidden = true
        onPull?(nil,true)
        facePan?.isEnabled = false
        facePan?.isEnabled = true
        setNeedsDisplay()
    }

    @objc func pullFace(_ g: UIPanGestureRecognizer) {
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
        let amount = d.gridDistance(to: g.location(in: self))
        let raw = ModelEdit(op:.pushPull,body:Int32(d.id.x),face:Int32(d.id.y),amount:amount)
        let cmd = faceCommand?(raw) ?? raw
        let finished = g.state != .began && g.state != .changed
        if finished {
            dragging = nil
            guide.isHidden = true
            dimension.isHidden = true
        } else { showGuide(d,amount,value:cmd.amount) }
        let valid = amount != 0 && (!finished || g.state == .ended)
        onPull?(valid ? cmd : nil,finished)
        setNeedsDisplay()
    }

    var hoverID = PickID.zero
    var hoverKind: PickKind = .face
    var lastHover = 0.0
    var camera: Binding<Camera>?
    var dragTouches = 0
    var selection: Binding<Selection>?
    var edgeMode: Bool { selection?.wrappedValue.kind == .edge }
    var grid = true
    var surfaceStyle = SurfaceStyle.shaded
    var visibleEdges = true
    var hiddenEdges = false
    var occludedDepth: MTLDepthStencilState?
    var currentScene: SceneMesh?
    var gridPipeline: MTLRenderPipelineState?
    var points: MTLBuffer?
    var pointIDs: MTLBuffer?
    var edgePipeline: MTLRenderPipelineState?
    var pickFaces: MTLRenderPipelineState?
    var pickEdges: MTLRenderPipelineState?
    var faces: MTLBuffer?
    var segments: MTLBuffer?
    var edges: MTLBuffer?
    var pipeline: MTLRenderPipelineState?
    var depth: MTLDepthStencilState?
    var queue: MTLCommandQueue?
    var normals: MTLBuffer?
    var vertices: MTLBuffer?
    var centerRadius = SIMD4<Float>.zero

    var meshIdentity: UUID?
    var prepared = false

    func prepare(_ scene: SceneMesh, identity: UUID) throws {
        if !prepared {
            let failure = NSError(domain: "Rad3D", code: 1,
                                  userInfo: [NSLocalizedDescriptionKey: AppText.text("Could not create the Metal viewport or load the mesh")])
            guard let device, let queue = device.makeCommandQueue() else { throw failure }
            self.queue = queue
            isPaused = true
            enableSetNeedsDisplay = true
            isMultipleTouchEnabled = true
            isAccessibilityElement = true
            accessibilityLabel = AppText.text("3D modeling viewport")
            accessibilityHint = AppText.text("One finger rotates; two fingers pan and zoom. Use Pencil to pick faces, edges, or vertices; double-tap to select a whole body; tap empty space to clear selection. Use either a finger or Pencil to pick a sketch plane; press and drag a face with Apple Pencil to push/pull; draw on the selected face from the sketch menu.")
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
            NotificationCenter.default.addObserver(self,selector:#selector(appDidBecomeActive),
                name:UIApplication.didBecomeActiveNotification,object:nil)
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
            dimension.font = .monospacedDigitSystemFont(ofSize: badge.labelFontSize, weight: .semibold)
            dimension.layer.backgroundColor = badge.labelBackground.cgColor
            dimension.layer.cornerRadius = badge.labelHeight / 2
            dimension.layer.borderWidth = badge.borderWidth
            dimension.layer.shadowColor = badge.shadowColor.cgColor
            dimension.layer.shadowOpacity = Float(badge.shadowOpacity)
            dimension.layer.shadowRadius = badge.shadowRadius
            dimension.layer.shadowOffset = CGSize(width: 0, height: badge.shadowY)
            dimension.clipsToBounds = false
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

    @objc func appearanceDidChange() {
        applyViewportAppearance()
        setNeedsDisplay()
    }

    @objc private func appDidBecomeActive() {
        requiresSystemDraw = true
        setNeedsDisplay()
    }

    struct RenderSignature: Equatable {
        let identity: UUID
        let previewID: UUID?
        let camera: Camera
        let selection: Selection
        let grid: Bool
        let surfaceStyle: SurfaceStyle
        let visibleEdges: Bool
        let hiddenEdges: Bool
        let appearance: UIUserInterfaceStyle
    }
    var appliedAppearance: UIUserInterfaceStyle?
    var lastAccessibilityKey: (UUID, Selection)?
    var lastRenderSignature: RenderSignature?
    private var isDrawingFrame = false
    private var hasScheduledSystemDraw = false
    private var requiresSystemDraw = true
    private var frameSubmissions: UInt64 = 0
    private var lastSubmittedSignature: RenderSignature?
    private var lastSubmittedBoundsSize: CGSize = .zero
    private var lastSubmittedDrawableSize: CGSize = .zero
    private var lastSubmittedScale: CGFloat = 0

    override func setNeedsDisplay() {
        hasScheduledSystemDraw = true
        super.setNeedsDisplay()
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        requiresSystemDraw = true
        if window == nil {
            hasScheduledSystemDraw = false
        } else {
            setNeedsDisplay()
        }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        let scale = contentScaleFactor
        if bounds.size != lastSubmittedBoundsSize
            || drawableSize != lastSubmittedDrawableSize
            || scale != lastSubmittedScale {
            requiresSystemDraw = true
            setNeedsDisplay()
        }
    }

    private var canDrawImmediately: Bool {
        guard !isDrawingFrame, !hasScheduledSystemDraw, !requiresSystemDraw else { return false }
        guard let window, !window.isHidden,
              window.windowScene?.activationState == .foregroundActive else { return false }
        let scale = contentScaleFactor
        guard bounds.width > 0, bounds.height > 0, scale > 0,
              drawableSize.width > 0, drawableSize.height > 0,
              bounds.size == lastSubmittedBoundsSize,
              drawableSize == lastSubmittedDrawableSize,
              scale == lastSubmittedScale else { return false }
        return true
    }

    /// First non-empty mesh, layout and lifecycle changes stay on UIKit's draw
    /// path. Once a frame has been submitted in a stable scene, camera/preview
    /// updates can submit now; any failure falls back to setNeedsDisplay().
    private func requestDisplayUpdate() {
        if hasScheduledSystemDraw { return }
        if requiresSystemDraw {
            setNeedsDisplay()
            return
        }
        guard lastSubmittedSignature != lastRenderSignature else { return }
        guard canDrawImmediately else {
            requiresSystemDraw = true
            setNeedsDisplay()
            return
        }
        let submittedBefore = frameSubmissions
        draw()
        if frameSubmissions == submittedBefore {
            setNeedsDisplay()
        }
    }

    func syncDisplayState(mesh: SceneMesh, identity: UUID, previewID: UUID?,
                          camera: Camera, selection: Selection, grid: Bool,
                          surfaceStyle: SurfaceStyle, visibleEdges: Bool,
                          hiddenEdges: Bool) {
        if lastAccessibilityKey?.0 != identity || lastAccessibilityKey?.1 != selection {
            lastAccessibilityKey = (identity, selection)
            let selected = mesh.measurement(selection, digits: 1)
            accessibilityValue = selected.isEmpty ? AppText.text("Nothing selected") : selected
        }
        applyViewportAppearance()
        let signature = RenderSignature(
            identity: identity, previewID: previewID, camera: camera,
            selection: selection, grid: grid, surfaceStyle: surfaceStyle,
            visibleEdges: visibleEdges, hiddenEdges: hiddenEdges,
            appearance: SketchStyle.appearance
        )
        if lastRenderSignature != signature {
            lastRenderSignature = signature
            requestDisplayUpdate()
        }
    }

    func applyViewportAppearance() {
        let current = SketchStyle.appearance
        guard appliedAppearance != current else { return }
        appliedAppearance = current
        let (r, g, b, _) = SketchStyle.rgb(SketchStyle.Viewport.canvas)
        clearColor = MTLClearColorMake(Double(r), Double(g), Double(b), 1)
        guide.fillColor = SketchStyle.FloatingBadge.stroke.cgColor
        dimension.textColor = SketchStyle.FloatingBadge.labelForeground
        dimension.layer.backgroundColor = SketchStyle.FloatingBadge.labelBackground.cgColor
        dimension.layer.shadowOpacity = Float(SketchStyle.FloatingBadge.shadowOpacity)
    }

    /// Reuses the same MTKView/pipelines/gestures across edits. Only the mesh
    /// buffers are replaced, avoiding a new Metal view for every committed
    /// state (the previous `.id(viewportState.id)` path).
    func setMesh(_ scene: SceneMesh, identity: UUID) {
        guard meshIdentity != identity else { return }
        // updateUIView calls syncDisplayState next, so that single display
        // request submits the new mesh together with the latest view state.
        do { try loadMesh(scene, identity: identity, scheduleRedraw: false) }
        catch { onInvalidFace?() }
    }

    func loadMesh(_ scene: SceneMesh, identity: UUID, scheduleRedraw: Bool = true) throws {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if ProcessInfo.processInfo.arguments.contains("--verify-kernel"),
           let vertices = scene.buffers["vertices"], !vertices.isEmpty { testScene = scene }
#endif
        let failure = NSError(domain: "Rad3D", code: 1,
                              userInfo: [NSLocalizedDescriptionKey: AppText.text("Could not create the Metal viewport or load the mesh")])
        currentScene = scene
        guard let device else { throw failure }
        let hadGeometry = (vertices?.length ?? 0) > 0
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
        let hasGeometry = !mesh.isEmpty
        if hadGeometry != hasGeometry { requiresSystemDraw = true }
        if scheduleRedraw { setNeedsDisplay() }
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
    @objc func startBlankSketch(_ gesture: UIPanGestureRecognizer) {
        guard allowsBlankWorldPenSketch, blankPen?.isEnabled == true,
              gesture.state == .began, let onBlankPen,
              selection?.wrappedValue.ids.isEmpty == true else { return }
        onBlankPen()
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

    @objc func preselect(_ hover: UIHoverGestureRecognizer) {
        if pickSketchPlanes {
            let active = hover.state == .changed || hover.state == .began
            showPlaneHover(active ? planeTarget(at: hover.location(in: self)) : nil)
            return
        }
        guard !isPencilModelDragActive, previewBuffers == nil else {
            if hoverID != .zero {
                hoverID = .zero
                setNeedsDisplay()
            }
            return
        }
        if hover.state == .changed || hover.state == .began {
            let now = CACurrentMediaTime()
            guard now - lastHover > 1 / 30.0 else { return }
            lastHover = now
            let loc = hover.location(in: self)
            let nextID: PickID
            let nextKind: PickKind
            if pickingEdges || dedicatedEdgeTool {
                nextID = pick(loc, edge: true, radiusPixels: 10)
                nextKind = .edge
            } else {
                let picked = smartPick(loc)
                nextID = picked.0
                nextKind = picked.1
            }
            if nextID != hoverID || nextKind != hoverKind {
                hoverID = nextID
                hoverKind = nextKind
                setNeedsDisplay()
            }
        } else if hoverID != .zero {
            hoverID = .zero
            setNeedsDisplay()
        }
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

    @objc func moveCamera(_ g: UIPanGestureRecognizer) {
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

    @objc func magnify(_ g: UIPinchGestureRecognizer) {
        guard !isPencilModelDragActive, g.numberOfTouches == 2, var c = camera?.wrappedValue, g.state == .changed else { g.scale = 1; return }
        let a = g.location(in: self)
        c.zoom(g.scale, around: CGSize(width: a.x - bounds.midX, height: a.y - bounds.midY))
        g.scale = 1
        camera?.wrappedValue = c
    }


#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    var testScene: SceneMesh?
    var checked = false
#endif

    override func draw(_ rect: CGRect) {
        hasScheduledSystemDraw = false
        guard !isDrawingFrame else { return }
        isDrawingFrame = true
        defer { isDrawingFrame = false }
        guard bounds.width > 0, bounds.height > 0,
              let pass = currentRenderPassDescriptor, let drawable = currentDrawable,
              let cmd = queue?.makeCommandBuffer(),
              let encoder = cmd.makeRenderCommandEncoder(descriptor: pass) else { return }
        encode(encoder, size: bounds.size, origin: CGPoint(x: bounds.midX, y: bounds.midY),
               picking: false, edge: !pickSketchPlanes && edgeMode, vertex: !pickSketchPlanes && selection?.wrappedValue.kind == .vertex)
        encoder.endEncoding()
        cmd.present(drawable)
        cmd.commit()
        frameSubmissions &+= 1
        lastSubmittedSignature = lastRenderSignature
        lastSubmittedBoundsSize = bounds.size
        lastSubmittedDrawableSize = drawableSize
        lastSubmittedScale = contentScaleFactor
        requiresSystemDraw = false
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        verifyPicking()
        if ViewportFrameProbe.active {
            ViewportFrameProbe.record(meshID: meshIdentity, previewID: previewBuffers?.0)
        }
#endif
    }

    func encode(_ encoder: MTLRenderCommandEncoder, size: CGSize, origin: CGPoint,
                        picking: Bool, edge: Bool, vertex: Bool, viewpoint: Camera? = nil) {
        let live = picking ? nil : previewBuffers
        guard let c = viewpoint ?? camera?.wrappedValue, let depth else { return }
        let fit = 0.83 * min(bounds.width, bounds.height) * c.scale
        let transform = SIMD4<Float>(Float(fit / size.width), Float(fit / size.height),
            Float(2 * (bounds.midX + c.offset.width - origin.x) / size.width),
            Float(-2 * (bounds.midY + c.offset.height - origin.y) / size.height))
        let options = SIMD4<Float>(Float(size.width), Float(size.height),
                                   picking ? (vertex ? 2 : (edge ? 1 : 0)) : 0,
                                   picking ? 1 : (live == nil ? 0 : -1))
        var uniforms = (centerRadius, transform, SIMD4(cos(c.yaw), sin(c.yaw), cos(c.tilt), sin(c.tilt)), options)
        var appearance: Int32 = SketchStyle.isLight ? 1 : 0
        if grid && !picking, let gridPipeline {
            var gridStep = Float(c.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size))
            encoder.setRenderPipelineState(gridPipeline)
            encoder.setFragmentBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
            encoder.setFragmentBytes(&gridStep, length: 4, index: 3)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }
        guard let vertices = live?.1 ?? self.vertices, let faces = live?.2 ?? self.faces,
              let fill = picking ? pickFaces : pipeline else { return }
        func bindSelected(_ ids: [PickID]) {
            let selected = [PickID(UInt32(ids.count), 0)] + ids
            selected.withUnsafeBytes { raw in
                if raw.count <= 4096 {
                    encoder.setVertexBytes(raw.baseAddress!, length: raw.count, index: 3)
                } else {
                    encoder.setVertexBuffer(device?.makeBuffer(bytes: raw.baseAddress!, length: raw.count), offset: 0, index: 3)
                }
            }
        }
        let sel = selection?.wrappedValue
        var faceIDs: [PickID] = []
        var edgeIDs: [PickID] = []
        var vertexIDs: [PickID] = []
        if !picking && live == nil {
            if let dragging {
                faceIDs = [dragging.id]
            } else if pickSketchPlanes {
                if hoverID.y != 0 { faceIDs = [hoverID] }
            } else {
                if let sel {
                    switch sel.kind {
                    case .face, .body: faceIDs = sel.highlightIDs
                    case .edge: edgeIDs = sel.highlightIDs
                    case .vertex: vertexIDs = sel.highlightIDs
                    }
                }
                if hoverID.y != 0 {
                    switch hoverKind {
                    case .face: faceIDs.append(hoverID)
                    case .edge: edgeIDs.append(hoverID)
                    case .vertex: vertexIDs.append(hoverID)
                    case .body: break
                    }
                }
            }
        }
        encoder.setRenderPipelineState(fill)
        var style = SIMD2<Int32>(Int32(surfaceStyle.rawValue), 0)
        if !picking {
            encoder.setFragmentBytes(&style, length: 8, index: 0)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
        }
        encoder.setDepthStencilState(depth)
        encoder.setVertexBuffer(vertices, offset: 0, index: 0)
        encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
        encoder.setVertexBuffer(faces, offset: 0, index: 2)
        encoder.setVertexBuffer(live?.3 ?? normals, offset: 0, index: 4)
        bindSelected(faceIDs)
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
            else if edge { lines(segments, edges) }
            return
        }
        let hasActiveEdges = !edgeIDs.isEmpty
        if visibleEdges || hiddenEdges || edge || hasActiveEdges {
            uniforms.3.z = (edge || hasActiveEdges) ? 1 : 0
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            bindSelected(edgeIDs)
            if hiddenEdges { lines(segments, edges, hidden: true) }
            if visibleEdges || edge || hasActiveEdges {
                lines(segments, edges)
            }
        }
        let hasActiveVertices = !vertexIDs.isEmpty
        if vertex || hasActiveVertices {
            uniforms.3.z = 2
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            bindSelected(vertexIDs)
            lines(points, pointIDs)
        }
    }

    static let shader = """
    #include <metal_stdlib>
    using namespace metal;
    struct GridOut { float4 position [[position]]; float2 clip; };
    vertex GridOut gridVertex(uint i [[vertex_id]]) {
        float2 p = float2(i==1 ? 3 : -1, i==2 ? 3 : -1);
        return {float4(p, 1, 1), p};
    }
    fragment float4 gridColor(GridOut in [[stage_in]], constant float4 *u [[buffer(1)]],
                             constant int &appearance [[buffer(2)]],
                             constant float &gridStep [[buffer(3)]]) {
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
        float stepSize=max(gridStep,0.001);
        float2 d=abs(xy-stepSize*round(xy/stepSize))/pixel;
        float2 line=(1-smoothstep(.2,1.2,d))*(1-smoothstep(.12,.35,pixel/stepSize));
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
    // Body selections pass (body, 0): match their faces without expanding
    // the selection into hundreds of thousands of face IDs on the CPU.
    bool containsFaceID(constant uint2 *selected, uint2 ref) {
        for (uint i=1; i<=selected[0].x; ++i) {
            uint2 s=selected[i];
            if (all(ref==s) || (s.y==0 && ref.x==s.x)) return true;
        }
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
        float highlight = (ref.y && containsFaceID(selected,ref)) ? 1.0 : 0.0;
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
