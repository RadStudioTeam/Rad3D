// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd

// MARK: - Pencil-only sketch surface

struct PointCoordinatePadContent: View {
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
                         if !onSubmit(text) { error = AppText.text("Enter valid coordinates (within ±100000)") }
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
    let document: ObjectIdentifier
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
    var allowsOrbit3D = true
    var onOrbit3D: ((UIGestureRecognizer.State, CGPoint) -> Void)? = nil
    func makeUIView(context: Context) -> SketchSurface { SketchSurface() }
    func updateUIView(_ view: SketchSurface, context: Context) {
        view.model = $draft
        view.preview = preview
        view.moving = $moving
        view.onMove = onMove
        view.editing = editing
        view.document = document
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
        view.primitive = toolActive || draft.paused ? nil : primitive
        view.projectionEdges = projectionEdges
        view.showGrid = showGrid
        view.splineMode = splineMode
        view.splineKind = splineKind
        view.resetConstructionIfNeeded()
        view.invalidateExpiredFeedback()
        view.onSplineStroke = onSplineStroke
        view.onSolverMovePreview = onSolverMovePreview
        view.allowsOrbit3D = allowsOrbit3D
        view.onOrbit3D = onOrbit3D
        view.validatePointCoordinatePad()
        view.backgroundColor = SketchStyle.Surface.canvas
        let state = draft.paused ? AppText.text("Region selection") : splineMode ? AppText.text("Spline drawing") : AppText.text("Editing")
        view.accessibilityValue = AppText.format("%@, %ld profiles, %@",
                                                 draft.name, draft.profiles.count, state)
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
    var allowsOrbit3D = true
    var onOrbit3D: ((UIGestureRecognizer.State, CGPoint) -> Void)?
    weak var panGesture: UIPanGestureRecognizer?
    weak var pinchGesture: UIPinchGestureRecognizer?
    weak var rotateGesture: UIRotationGestureRecognizer?
    weak var orbit3DGesture: ThresholdPanGestureRecognizer?
    weak var blankTapGesture: UITapGestureRecognizer?
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    var sharedEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-drag")
    var sharedHitEnabled = !ProcessInfo.processInfo.arguments.contains("--legacy-sketch-hit")
#else
    var sharedEnabled = true
    var sharedHitEnabled = true
#endif
    struct Drag {
        let source: Draft
        let edge: EdgeMeasurements?
        let origin: SketchUV
        let resize: Bool
        let motion: SketchMotionDriver?
        var shared: SharedDrag? = nil
        var sourceRevision: UInt64 = 0
        var solvedPreview: Draft? = nil
    }
    struct PointCoordinatePadState: Equatable {
        let draftID: Int32
        let contour: Int
        let vertex: Int
        let y: Bool
        let point: SketchUV
        let picks: [SketchPick]
    }
    var pointPadHost: UIHostingController<PointCoordinatePadContent>?
    var pointPadState: PointCoordinatePadState?
    var pointPadRevision: UInt64 = 0
    private(set) var pointPadInitialText = ""
    enum SplineEditTarget {
        case knot(contour: Int, edge: Int, index: Int)
        case handle(contour: Int, edge: Int, index: Int, isOut: Bool)
        case control(contour: Int, edge: Int, index: Int)
    }
    struct SplineDrag {
        let source: Draft
        let target: SplineEditTarget
        let distance: CGFloat
        let location: SketchUV
    }
    var splineHover: CGPoint?
    var splineHold: Task<Void, Never>?
    var holdPreview: (preview: Draft, revision: UInt64, mode: SketchSplineMode, label: String)?
    var drag: Drag?
    var handleDrag: (layout:SketchHandles, part:SketchHandles.Part, start:CGPoint, original:ProfileEdit)?
    var handleValue: ProfileEdit?
    var trimStart: ProfileEdit?
    var trimLastUpdate: TimeInterval = 0
    var handleMoved = false
    var clearingSelection = false
    var dragSnap: SketchMotion.Snap? {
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
    var pendingMove: SketchCommand?
    weak var stroke: UITouch?
    var document: ObjectIdentifier?
    let input = SketchEditor()
    var ink: [CGPoint] {
        get { input.ink }
        set { input.ink = newValue }
        _modify { yield &input.ink }
    }
    var inputContext: SketchEditor.Context {
        let draft = d
        return .init(document: document, revision: revision, sketch: draft.id, plane: draft.plane,
                     bounds: bounds, center: draft.center, offset: draft.offset,
                     scale: draft.scale, rotation: draft.rotation, primitive: primitive,
                     tool: toolInput?.tool, spline: splineMode ? splineKind : nil,
                     editing: editing, paused: draft.paused, toolActive: toolActive)
    }
    var splineDownPoint: CGPoint?
    var splineMoved = false
    var splineFeedback: (draft: Draft, pick: SketchPick)?
    var visibleSpline: (draft: Draft, pick: SketchPick)? {
        guard splineMode, splineMoved, input.matches(inputContext) else { return nil }
        return splineFeedback
    }
    var splineExtension: (pick: SketchPick, atEnd: Bool)?
    var splineDrag: SplineDrag?
    var tracker: PencilArcTracker { input.tracker }
    var displayedCurve: PencilStroke?
    var previewLine: (CGPoint, CGPoint)?
    var tip = ""
    var d: Draft { model?.wrappedValue ?? Draft() }
    var projection: SketchProjection { SketchProjection(d, bounds: bounds) }
    var scale: CGFloat { projection.scale }
    var pivot: CGPoint { projection.pivot }
    func screen(_ p: CGPoint) -> CGPoint { projection.base(p) }
    func screen(_ p: SketchUV) -> CGPoint { screen(p.point) }
    func viewPoint(_ base: CGPoint, rotation: CGFloat) -> CGPoint { projection.rotate(base, by: rotation) }
    func localPoint(_ p: CGPoint) -> CGPoint { projection.rotate(p, by: -d.rotation) }
    func displaySamples(_ profile: SketchProfile, _ edge: Int) -> [SketchUV] {
        SketchRenderer(projection: projection).displaySamples(profile, edge)
    }
    // Keep the visible grid and both ends of a new line on one 1–2–5 scale.
    var gridStep: CGFloat { Draft.gridInterval(scale) }

    var liveSnapPoint: CGPoint?
    var liveSnapGuide: (CGPoint, CGPoint)?
    var effectiveGridSnapStep: Double {
        (d.snap && d.snapOptions.grid) ? Double(gridStep) : 0
    }

    func world(_ p: CGPoint, snap: Bool = true) -> CGPoint {
        let q = unsnappedWorld(p)
        tip = ""
        liveSnapPoint = nil
        liveSnapGuide = nil
        guard snap, d.snap else { return q }
        let opts = d.snapOptions
        let step = gridStep
        let gridPoint = CGPoint(x: (q.x / step).rounded() * step, y: (q.y / step).rounded() * step)
        if opts.sketchGuidePoints,
           let vertex = nearestVertex(to: SketchUV(q), within: Double(10 / scale)) {
            tip = AppText.text("Endpoint")
            liveSnapPoint = vertex
            return vertex
        }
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
        if opts.sketchGuidePoints {
            test(SketchUV(u: 0, v: 0), AppText.text("Origin"))
            for profile in d.profiles {
                for vi in 0..<profile.vertexCount { test(profile.vertex(vi), AppText.text("Endpoint")) }
                if profile.isCircle { test(profile.start, AppText.text("Center")) }
                if let ellipse = profile.ellipse, ellipseAxis == nil {
                    for i in 0..<4 { test(ellipse.point(Double(i)*0.5 * .pi,center:profile.start),AppText.text("Axis end")) }
                }
                if let g = profile.polygonGuide { test(g.center, AppText.text("Center")) }
                if !profile.isCircle {
                    for edge in profile.chain.indices where profile.isStraight(edge) {
                        test(profile.midpoint(edge), AppText.text("Midpoint"))
                    }
                }
            }
        }
        if opts.guidePoints3D {
            if !d.outline.isEmpty { test(SketchUV(d.center), AppText.text("Center [2]")) }
            let outline = d.outline
            for i in stride(from: 0, to: outline.count, by: 2) {
                guard i + 1 < outline.count else { break }
                let a = SketchUV(outline[i]), b = SketchUV(outline[i + 1])
                test(a, AppText.text("Endpoint")); test(b, AppText.text("Endpoint"))
                test(SketchUV(u: (a.u + b.u) / 2, v: (a.v + b.v) / 2), AppText.text("Midpoint"))
            }
        }
        if opts.distantEdges {
            let distant = d.distantOutline
            for i in stride(from: 0, to: distant.count, by: 2) {
                guard i + 1 < distant.count else { break }
                let a = SketchUV(distant[i]), b = SketchUV(distant[i + 1])
                test(a, AppText.text("Distant edge"))
                test(b, AppText.text("Distant edge"))
                test(SketchUV(u: (a.u + b.u) / 2, v: (a.v + b.v) / 2), AppText.text("Distant edge"))
                let dx = b.u - a.u, dy = b.v - a.v
                let len2 = dx * dx + dy * dy
                if len2 > 1e-10 {
                    let t = min(1, max(0, ((Double(q.x) - a.u) * dx + (Double(q.y) - a.v) * dy) / len2))
                    let proj = SketchUV(u: a.u + t * dx, v: a.v + t * dy)
                    test(proj, AppText.text("Distant edge"))
                }
            }
        }
        if !tip.isEmpty {
            liveSnapPoint = nearest
            return nearest
        }
        if opts.sketchGuideLines {
            let guideLimit = 8 / scale
            var bestX: (dx: CGFloat, ref: CGPoint)?
            var bestY: (dy: CGFloat, ref: CGPoint)?
            func testGuide(_ ref: CGPoint) {
                let dx = abs(q.x - ref.x), dy = abs(q.y - ref.y)
                if dx < guideLimit, bestX == nil || dx < bestX!.dx { bestX = (dx, ref) }
                if dy < guideLimit, bestY == nil || dy < bestY!.dy { bestY = (dy, ref) }
            }
            testGuide(.zero)
            for profile in d.profiles {
                for vi in 0..<profile.vertexCount { testGuide(profile.vertex(vi).point) }
                if profile.isCircle { testGuide(profile.start.point) }
                if let g = profile.polygonGuide { testGuide(g.center.point) }
            }
            if bestX != nil || bestY != nil {
                var snapped = q
                if let bx = bestX { snapped.x = bx.ref.x } else if opts.grid { snapped.x = gridPoint.x }
                if let by = bestY { snapped.y = by.ref.y } else if opts.grid { snapped.y = gridPoint.y }
                let ref: CGPoint
                if let bx = bestX, let by = bestY {
                    ref = bx.dx <= by.dy ? bx.ref : by.ref
                } else {
                    ref = bestX?.ref ?? bestY!.ref
                }
                liveSnapPoint = snapped
                liveSnapGuide = (ref, snapped)
                tip = AppText.text("Guide line")
                return snapped
            }
        }
        if opts.grid {
            liveSnapPoint = gridPoint
            return gridPoint
        }
        return q
    }

    func lineGeometry(_ first: CGPoint, _ last: CGPoint) -> (CGPoint, CGPoint, SketchConstraintKind?) {
        let a = world(first)
        let b = world(last)
        guard d.snap, d.automaticRelations, tip.isEmpty, a != b else { return (a,b,nil) }
        let dx = abs(b.x-a.x), dy = abs(b.y-a.y)
        // Alignment must not pull a snapped endpoint off its target.
        if dx == 0 { return (a,CGPoint(x:a.x,y:b.y),.vertical) }
        if dy == 0 { return (a,CGPoint(x:b.x,y:a.y),.horizontal) }
        return (a,b,nil)
    }
    func unsnappedWorld(_ p: CGPoint) -> CGPoint { projection.world(p) }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        isAccessibilityElement = true
        accessibilityLabel = AppText.text("Sketch drawing area")
        accessibilityHint = AppText.text("Use Apple Pencil to draw lines, arcs, or circles; without a Pencil, use toolbar numeric input and constraints.")
        accessibilityTraits = .allowsDirectInteraction
        contentMode = .redraw
        backgroundColor = SketchStyle.Surface.canvas
        NotificationCenter.default.addObserver(self, selector: #selector(appearanceDidChange),
                                               name: .rad3dAppearanceDidChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(interruptStroke),
                                               name: UIApplication.willResignActiveNotification, object: nil)
        let pen = UIPencilInteraction()
        pen.delegate = self
        addInteraction(pen)
        let hover = UIHoverGestureRecognizer(target: self, action: #selector(hoverSpline(_:)))
        hover.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
        hover.cancelsTouchesInView = false
        addGestureRecognizer(hover)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(panCanvas))
        pan.minimumNumberOfTouches = 2
        pan.maximumNumberOfTouches = 2
        panGesture = pan
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(zoom))
        pinchGesture = pinch
        let turn = UIRotationGestureRecognizer(target: self, action: #selector(rotateCanvas))
        rotateGesture = turn
        let orbit3D = ThresholdPanGestureRecognizer(target: self, action: #selector(orbitCanvas3D))
        orbit3D.minimumDistance = 10
        orbit3D.minimumNumberOfTouches = 1
        orbit3D.maximumNumberOfTouches = 1
        orbit3DGesture = orbit3D
        for g in [pan, pinch, turn, orbit3D] as [UIGestureRecognizer] {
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
        blankTap.require(toFail: orbit3D)
        blankTap.delegate = self
        blankTapGesture = blankTap
        addGestureRecognizer(blankTap)
    }
    required init?(coder: NSCoder) { fatalError() }

    deinit {
        dismissPointCoordinateEdit()
    }

    func invalidateExpiredFeedback() {
        guard input.active, !input.matches(inputContext) else { return }
        // Do not publish a binding change during SwiftUI's updateUIView.
        Task { @MainActor [weak self] in
            guard let self, self.input.active, !self.input.matches(self.inputContext) else { return }
            self.resetConstruction()
            self.cancel()
        }
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window == nil { interruptStroke() }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        validatePointCoordinatePad()
    }

    @objc func appearanceDidChange() {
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
    var isOrbit3DActive: Bool {
        orbit3DGesture?.state == .began || orbit3DGesture?.state == .changed
    }
    var isTwoFingerNavActive: Bool {
        [panGesture, pinchGesture, rotateGesture].contains {
            $0?.state == .began || $0?.state == .changed
        }
    }
    var isPencilInteractionActive: Bool {
        input.active || stroke != nil || drag != nil || handleDrag != nil || splineDrag != nil ||
            movingPoint != nil || labelDrag != nil || trimStart != nil
    }
    override func gestureRecognizerShouldBegin(_ gestureRecognizer: UIGestureRecognizer) -> Bool {
        if gestureRecognizer === orbit3DGesture {
            return allowsOrbit3D && onOrbit3D != nil && pointPadHost == nil && !editing &&
                !isPencilInteractionActive && !isTwoFingerNavActive &&
                gestureRecognizer.numberOfTouches == 1
        }
        if gestureRecognizer === panGesture || gestureRecognizer === pinchGesture ||
            gestureRecognizer === rotateGesture {
            return pointPadHost == nil && !isPencilInteractionActive && !isOrbit3DActive
        }
        return true
    }
    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        guard other.view === self else { return false }
        if gestureRecognizer === orbit3DGesture || other === orbit3DGesture { return false }
        if gestureRecognizer === blankTapGesture || other === blankTapGesture { return false }
        return true
    }
    func cancel() {
        dismissPointCoordinateEdit()
        labelDrag = nil
        primitivePreview = nil
        if movingPoint != nil { moving?.wrappedValue = nil }
        movingPoint = nil
        ellipseAxis = nil
        if rectangleHandle != nil || slotHandle != nil || polygonHandle != nil, moving?.wrappedValue != nil { moving?.wrappedValue = nil }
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
        splineFeedback = nil
        splineExtension = nil
        if drag != nil { moving?.wrappedValue = nil; drag = nil }
        dragSnap = nil
        pendingMove = nil
        stroke = nil
        input.reset()
        previewLine = nil
        displayedCurve = nil
        tip = ""
        liveSnapPoint = nil
        liveSnapGuide = nil
        setNeedsDisplay()
    }

    func dragTarget(_ point: CGPoint, time: UInt64 = 0) -> Drag? {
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

    /// SharedDrag owns unconstrained single-edge gestures. Solver drags still
    /// need a motion driver so endpoint vs body intent and snap stay intact.
    func solverMotionDriver(_ current: Drag) -> SketchMotionDriver? {
        if let motion = current.motion { return motion }
        guard !current.resize else { return nil }
        let source = current.source
        let shared = sharedEnabled && !source.hasSpline
        if source.picks.count == 1, let edge = current.edge, !edge.circle {
            let da = current.origin.distance(to:edge.a), db = current.origin.distance(to:edge.b)
            if min(da,db) <= min(Double(13/scale), edge.span*0.34) {
                return shared
                    ? .shared(SharedSketchMotion(source,handle:edge.pick,end:db<da))
                    : .legacy(SketchMotion(source,handle:edge.pick,end:db<da))
            }
        }
        return shared ? .shared(SharedSketchMotion(source)) : .legacy(SketchMotion(source))
    }

    func solverSnapHonored(_ snap: SketchMotion.Snap, source: Draft, solved: Draft) -> Bool {
        guard solved.profiles.count == source.profiles.count else { return false }
        var matched = false
        for ci in source.profiles.indices {
            let before = source.profiles[ci], after = solved.profiles[ci]
            guard before.vertexCount == after.vertexCount else { return false }
            for vi in 0..<before.vertexCount where before.vertex(vi).distance(to:snap.source) <= 1e-7 {
                matched = true
                if after.vertex(vi).distance(to:snap.target) > 1e-4 { return false }
            }
        }
        return matched
    }

    func moveGeometry(to point: CGPoint, finish: Bool, time: UInt64 = 0) {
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
                                              previous:dragSnap,gridStep:effectiveGridSnapStep) else { return }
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

    func moveSelectedVertices(_ current: Drag, to point: CGPoint, finish: Bool) {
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
                                          previous:dragSnap,gridStep:effectiveGridSnapStep),
               let profiles = update.command.profiles, profiles != current.source.profiles {
                onMove?(update.command)
            }
            return
        }
        if moving?.wrappedValue == nil && travel < 4 { return }
        guard let update = motion.update(from:current.origin,to:tip,tolerance:Double(11/scale),
                                         previous:dragSnap,gridStep:effectiveGridSnapStep) else { return }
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

    func updateSolverDrag(_ current: Drag, to point: CGPoint, finish: Bool) {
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

        // Local motion supplies desired target positions, including temporary
        // snap. Persistent constraints are still decided by the shared solver.
        var candidateProfiles: [SketchProfile]?
        var candidateSnap: SketchMotion.Snap?
        let snapTolerance = (source.snap && source.snapOptions.sketchGuidePoints) ? Double(11/scale) : 0
        if current.resize, let edge = current.edge {
            candidateProfiles = edge.dragged(source, from:current.origin, to:tip, resize:true)?.profiles
        } else if let motion = solverMotionDriver(current) {
            if let update = motion.update(from:current.origin, to:tip, tolerance:snapTolerance,
                                          previous:dragSnap, gridStep:(source.snap && source.snapOptions.grid) ? Double(gridStep) : 0) {
                candidateProfiles = update.command.profiles
                candidateSnap = update.snap
            }
        } else if let edge = current.edge {
            candidateProfiles = edge.dragged(source, from:current.origin, to:tip, resize:false)?.profiles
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
        if let candidateSnap, solverSnapHonored(candidateSnap, source:source, solved:frame) {
            dragSnap = candidateSnap
        } else {
            dragSnap = nil
        }
        drag?.solvedPreview = frame
        pendingMove = nil
        moving?.wrappedValue = frame
        setNeedsDisplay()
    }

    @objc func orbitCanvas3D(_ g: UIPanGestureRecognizer) {
        let delta = g.translation(in: self)
        g.setTranslation(.zero, in: self)
        switch g.state {
        case .began:
            guard allowsOrbit3D, pointPadHost == nil, !editing, !isPencilInteractionActive else {
                g.isEnabled = false
                g.isEnabled = true
                return
            }
            cancel()
            onOrbit3D?(.began, delta)
        case .changed:
            onOrbit3D?(.changed, delta)
        case .ended, .cancelled, .failed:
            onOrbit3D?(g.state, .zero)
        default:
            break
        }
    }

    @objc func panCanvas(_ g: UIPanGestureRecognizer) {
        guard pointPadHost == nil, !isPencilInteractionActive, !isOrbit3DActive else {
            g.setTranslation(.zero, in: self); return
        }
        cancel()
        let delta = g.translation(in: self)
        g.setTranslation(.zero, in: self)
        var m = d
        m.offset.width += delta.x; m.offset.height += delta.y
        model?.wrappedValue = m
    }
    @objc func zoom(_ g: UIPinchGestureRecognizer) {
        guard pointPadHost == nil, !isPencilInteractionActive, !isOrbit3DActive else {
            g.scale = 1; return
        }
        cancel()
        model?.wrappedValue.scale = min(100, max(0.01, d.scale * g.scale))
        g.scale = 1
    }
    @objc func rotateCanvas(_ g: UIRotationGestureRecognizer) {
        defer { g.rotation = 0 }
        guard pointPadHost == nil, !isPencilInteractionActive, !isOrbit3DActive else { return }
        var m = d
        m.rotation += g.rotation
        model?.wrappedValue = m
    }

    func selectSketch(screenPoint: CGPoint) {
        guard !d.paused else { return }
        let hit = pick(at:screenPoint)
        if hit == nil, let target = dimensionPick(at: screenPoint) {
            var m = d
            m.hint = AppText.text("Tap a dimension to edit it")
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
            m.hint = slot.curved ? AppText.text("Drag the center to move it, the center-arc midpoint to change radius, or either end to change arc length.") : AppText.text("Drag the center to move it, either end to change the center distance, or the side handle to change slot width.")
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, RectangleGuide(m.profiles[pick.contour]) != nil {
            m.hint = AppText.text("Drag the center to move it, edges or corners to resize, or the outer handle to rotate.")
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, m.profiles[pick.contour].polygonGuide != nil {
            m.hint = AppText.text("Drag the center to move the circle, the handle on the guide circle to change diameter, or the outer handle to rotate.")
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, m.profiles[pick.contour].ellipse != nil {
            m.hint = AppText.text("Drag the axis ends or rotation handles; tap values for precise adjustment.")
            model?.wrappedValue = m
            return
        }
        if m.picks.count == 1, let pick = m.picks.first, pick.kind == .edge,
           m.profiles.indices.contains(pick.contour) {
            let profile = m.profiles[pick.contour]
            if profile.chain.indices.contains(pick.index), profile.isSpline(pick.index) {
                m.hint = AppText.text("Spline selected · drag orange interpolation points to shape the curve, or drag the curve to move it.")
                model?.wrappedValue = m
                return
            }
        }
        m.hint = m.picks.isEmpty ? "" : AppText.format("%ld selected · drag selected entities; tap empty space to deselect", m.picks.count)
        model?.wrappedValue = m
    }

    func lengthDimensionGeometry(_ profile: SketchProfile, edge: Int)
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

    func radiusDimensionGeometry(_ profile: SketchProfile)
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
    struct Mark {
        let contour: Int
        let edge: Int
        let key: DimensionKey
        let anchor: CGPoint
        let frame: CGRect
    }
    var marks: [Mark] = []
    var labelDrag: (mark: Mark, down: CGPoint, center: CGPoint?)?

    func canShowPointCoordinates(for draft: Draft) -> Bool {
        !editing && !toolActive && toolInput == nil && primitive == nil &&
            !splineMode && !draft.paused && draft.showDimensions
    }

    func mark(at point: CGPoint) -> Mark? {
        guard d.showDimensions, !d.paused else { return nil }
        let pointBadgesAllowed = canShowPointCoordinates(for: d)
        return marks.last {
            $0.frame.contains(point) && d.profiles.indices.contains($0.contour) &&
                ($0.key.coordinateTarget == nil || pointBadgesAllowed)
        }
    }

    func dimensionPick(at point: CGPoint) -> (Int, Int)? {
        guard let hit = mark(at:point), hit.key.coordinateTarget == nil else { return nil }
        return (hit.contour,hit.edge)
    }

    func moveMark(_ point:CGPoint, finish:Bool) {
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

    func drawPointCoordinateBadges(_ draft: Draft, metrics: SketchStyle.Dimension.Metrics) {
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

    var owningViewController: UIViewController? {
        var responder = next
        while let current = responder {
            if let controller = current as? UIViewController { return controller }
            responder = current.next
        }
        return nil
    }

    func pointPadFrame(for point: SketchUV) -> CGRect {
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
            title:y ? AppText.text("Y coordinate") : AppText.text("X coordinate"), initialText:pointPadInitialText,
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

    func dismissPointCoordinateEdit() {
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

    func nearestVertex(to target: SketchUV, within limit: Double) -> CGPoint? {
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

    func pick(at point: CGPoint, vertices: Bool = true) -> SketchPick? {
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

    func anchor(_ p: CGPoint) -> CGPoint {
        guard d.snap, let vertex = nearestVertex(to:SketchUV(unsnappedWorld(p)),within:Double(10/scale)) else { return p }
        return screenPointForVertex(vertex)
    }

    func screenPointForVertex(_ vertex: CGPoint) -> CGPoint { projection.project(vertex) }

    func collect(_ pen: UITouch, _ event: UIEvent?) {
        for touch in event?.coalescedTouches(for: pen) ?? [pen] {
            let p = touch.preciseLocation(in: self)
            input.append(p, time: touch.timestamp)
        }
        input.track(anchor: anchor)
        refreshStrokeFeedback()
        setNeedsDisplay()
    }

    func refreshStrokeFeedback() {
        displayedCurve = tracker.result
        previewLine = nil
        switch displayedCurve {
        case .arc, .circle:
            tip = ""
            liveSnapPoint = nil
            liveSnapGuide = nil
        default:
            if ink.count > 1, let first = ink.first, let last = ink.last {
                let (a, b, _) = lineGeometry(first, last)
                previewLine = (a, b)
            }
        }
    }

    // Selected splines expose editable structure: fit knots with in/out
    // handles, control-polygon vertices for Bezier control splines, or legacy
    // interpolation knots for old documents. Hit testing is proximity in screen
    // space after the canvas rotation.
    func splineEditTarget(at point: CGPoint, allowEndpoints: Bool = true, includeHidden: Bool = false) -> SplineDrag? {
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

    func contourOf(_ target: SplineEditTarget) -> Int {
        switch target {
        case let .knot(c, _, _), let .handle(c, _, _, _), let .control(c, _, _): return c
        }
    }
    func edgeOf(_ target: SplineEditTarget) -> Int {
        switch target {
        case let .knot(_, e, _), let .handle(_, e, _, _), let .control(_, e, _): return e
        }
    }


    var maxBadgeTilt: CGFloat = 0
    var movingPoint: Int?
    var primitiveBadge: (String, CGPoint)?
    var primitivePreview: Draft?
    var constructionOwner: SketchEditor.Construction?
    var constructionBase: (SketchUV, SketchUV)?
    var firstTap: SketchUV?
    var arcPoint: SketchUV?
    var constructionPreview: SketchProfile?
    var ellipseAxis: Int?
    var rectangleHandle: RectangleGuide.Handle?
    var slotHandle: SlotGuide.Handle?
    var polygonHandle: PolygonGuide.Handle?
    var primitiveHit: SketchPick?
    var primitiveAnchor: SketchUV?
    var gestureRevision: UInt64 = 0
    var projectionEdges = [SketchProfile]()
    var primitive: SketchPrimitive? {
        didSet {
            if primitive != oldValue {
                resetConstruction()
                cancel()
            }
        }
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        handleTouchesBegan(touches, with: event)
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        handleTouchesMoved(touches, with: event)
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        handleTouchesEnded(touches, with: event)
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        handleTouchesCancelled(touches, with: event)
    }
    override func draw(_ rect: CGRect) {
        renderCanvas(rect)
    }
}
