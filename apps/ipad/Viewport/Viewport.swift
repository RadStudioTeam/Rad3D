// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

struct Viewport: UIViewRepresentable {
    let mesh: SceneMesh
    let identity: UUID
    var inputSnapshot: UUID? = nil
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
        view.bindInput(to: inputSnapshot)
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
    var viewportInput = ViewportInput()
    var axisDragStarted = false
    var inputSnapshot: UUID?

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

    override func gestureRecognizerShouldBegin(_ gestureRecognizer: UIGestureRecognizer) -> Bool {
        canBeginGesture(gestureRecognizer, navigating: cameraNavigating)
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesBegan(touches, with: event)
        for touch in touches where touch.type == .pencil && !inspectOnly {
            viewportInput.begin(ObjectIdentifier(touch), at: touch.preciseLocation(in: self), navigating: cameraNavigating)
        }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesMoved(touches, with: event)
        for touch in touches where touch.type == .pencil {
            viewportInput.move(ObjectIdentifier(touch), to: touch.preciseLocation(in: self))
        }
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesEnded(touches, with: event)
        for touch in touches where touch.type == .pencil {
            viewportInput.end(ObjectIdentifier(touch), at: touch.preciseLocation(in: self), time: CACurrentMediaTime())
        }
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        super.touchesCancelled(touches, with: event)
        for touch in touches where touch.type == .pencil { viewportInput.cancel(ObjectIdentifier(touch)) }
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
        cancelViewportInput(restore: true)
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
                self?.axisDragStarted = false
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
            cancelViewportInput(restore: false)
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
        let uploadStart = ProcessInfo.processInfo.systemUptime
        defer {
            let elapsed = ProcessInfo.processInfo.systemUptime - uploadStart
            ViewportFrameProbe.uploadMs = max(ViewportFrameProbe.uploadMs, elapsed * 1000)
        }
#endif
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
               pass: .display(edges: !pickSketchPlanes && edgeMode,
                              vertices: !pickSketchPlanes && selection?.wrappedValue.kind == .vertex))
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
}
