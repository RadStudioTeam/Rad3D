import SwiftUI
import simd
import UIKit

#if !UI_PREVIEW
extension ContentView {
    // MARK: Sketch objects and persistence

    func isPlanarFace(_ id: PickID) -> Bool {
        guard let m = committed.mesh?.metrics.first(where: {
            $0.kind == 0 && $0.body == id.x && $0.element == id.y
        }) else { return false }
        return m.nx * m.nx + m.ny * m.ny + m.nz * m.nz > 0.99
    }

    /// Sketch rail entry: if a single planar solid face is already selected,
    /// enter a sketch on that face directly; otherwise enter plane-pick mode
    /// so the user can tap any planar face or datum plane.
    func triggerSketchTool() {
        showLibrary = false
        if edit != nil { cancelEditCommand() }
        if pairMode { stopProfilePair() }
        pendingEdgeTool = nil
        failure = nil
        message = ""
        if !sketchPlaneMode, selection.kind == .face, selection.ids.count == 1,
           let id = selection.ids.first {
            if isPlanarFace(id) {
                hoveredSketchPlane = nil
                hoveredSketchFace = false
                beginFaceSketchEntry(id)
                return
            }
            failure = AppText.text("The selected face is not planar. Select a planar body face or a base plane.")
        }
        if !sketchPlaneMode {
            hoveredSketchPlane = nil
            hoveredSketchFace = false
        }
        sketchPlaneMode = true
    }

    func newSketch(plane: Int32, support: PickID = .zero) {
        guard free, !busy, !saving, !pulling, edit == nil else { return }
        dismissCanvasTools()
        cancelSketchPlaneEntry()
        if pairMode { stopProfilePair(clearFailure: false) }
        splineTool = false
        var fresh = makeDraft(plane: plane, support: support)
        if plane == 3 && !fresh.outline.isEmpty {
            fresh.fitToContent(canvas: canvasSize)
        } else {
            fresh.centerOnSketchOrigin()
        }
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        sketchPlaneMode = false
        hoveredSketchPlane = nil
        hoveredSketchFace = false
        selection.multiple = false
        selection.ids = []
        failure = nil
        field = nil
        draft = fresh
        lastStableDraft = fresh
        pendingStroke = nil
    }

    /// Fold the selected 3D plane onto the screen, then zoom through and fade
    /// out to reveal the origin-centred sketch. The selected plane stays the
    /// same visual object through the whole move; there is no cross-fade.
    func beginSketchEntry(plane: Int32, support: PickID = .zero) {
        guard free, !busy, !saving, !pulling, edit == nil else { return }
        guard !UIAccessibility.isReduceMotionEnabled,
              let shape = sketchPlaneEntryShape(plane: plane, support: support),
              canvasSize.width > 1, canvasSize.height > 1 else {
            newSketch(plane: plane, support: support)
            return
        }
        let corners = shape.corners
        let aspect = shape.aspect
        cancelSketchPlaneEntry()
        let entry = SketchPlaneEntryAnimation(from: corners, aspect: aspect)
        planeEntry = entry
        DispatchQueue.main.asyncAfter(deadline: .now() + SketchPlaneEntryAnimation.flipDuration) {
            guard planeEntry?.id == entry.id, free, !busy, !saving, !pulling, edit == nil else {
                if planeEntry?.id == entry.id { cancelSketchPlaneEntry() }
                return
            }
            newSketch(plane: plane, support: support)
            // newSketch cancels the flip entry; restore it only when the sketch
            // actually opened so the appearing sketch surface runs the reveal.
            guard draft != nil else { return }
            planeEntry = entry
            DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
                if planeEntry?.id == entry.id { planeEntry = nil }
            }
        }
    }

    func beginFaceSketchEntry(_ id: PickID) {
        guard free, !busy, !saving, !pulling, edit == nil else { return }
        guard isPlanarFace(id) else { failure = AppText.text("Select a plane"); return }
        target = Int32(id.x)
        beginSketchEntry(plane: 3, support: id)
    }

    func cancelSketchPlaneEntry() {
        planeEntry = nil
    }

    /// The zoom/fade starts only once the sketch surface has actually
    /// appeared, so a delayed SwiftUI commit cannot leave the reveal running
    /// behind the 3D view where nobody can see it.
    func startSketchEntryReveal() {
        guard let entry = planeEntry, entry.phase == .flip else { return }
        let reveal = SketchPlaneEntryAnimation(from: entry.from, aspect: entry.aspect, phase: .reveal)
        planeEntry = reveal
        DispatchQueue.main.asyncAfter(deadline: .now() + SketchPlaneEntryAnimation.revealDuration) {
            if planeEntry?.id == reveal.id { planeEntry = nil }
        }
    }

    /// Screen-space quad of the plane the user tapped: the exact datum
    /// rectangle drawn by `SketchOverlay`, or the planar face's bounding quad
    /// measured in its sketch basis.
    func sketchPlaneEntryShape(plane: Int32, support: PickID) -> (corners: [CGPoint], aspect: CGFloat)? {
        guard canvasSize.width > 1, canvasSize.height > 1 else { return nil }
        let mesh = viewportState.mesh ?? worldMesh
        let e = max(24.0, min(60.0, mesh.radius * 0.75))
        var corners: [SIMD3<Double>]
        var aspect: CGFloat = 1
        switch plane {
        case 0:
            corners = [SIMD3(-e, -e, 0), SIMD3(e, -e, 0), SIMD3(e, e, 0), SIMD3(-e, e, 0)]
        case 1:
            corners = [SIMD3(-e, 0, -e), SIMD3(e, 0, -e), SIMD3(e, 0, e), SIMD3(-e, 0, e)]
        case 2:
            corners = [SIMD3(0, -e, -e), SIMD3(0, e, -e), SIMD3(0, e, e), SIMD3(0, -e, e)]
        default:
            guard support.x != 0, support.y != 0 else { return nil }
            let basis = makeDraft(plane: 3, support: support).plane
            if let face = mesh.faceQuadCorners(body: support.x, face: support.y, plane: basis) {
                corners = face
                let us = corners.map { simd_dot($0 - basis.originSIMD, basis.rightSIMD) }
                let vs = corners.map { simd_dot($0 - basis.originSIMD, basis.upSIMD) }
                let du = (us.max() ?? 0) - (us.min() ?? 0)
                let dv = (vs.max() ?? 0) - (vs.min() ?? 0)
                if du > 1e-6, dv > 1e-6 { aspect = CGFloat(du / dv) }
            } else {
                let o = basis.originSIMD, r = basis.rightSIMD * e, u = basis.upSIMD * e
                corners = [o - r - u, o + r - u, o + r + u, o - r + u]
            }
        }
        let projected = corners.map { camera.project($0, mesh: mesh, viewport: canvasSize) }
        return projected.allSatisfy { $0.x.isFinite && $0.y.isFinite }
            ? (projected, aspect) : nil
    }

    func startFace(_ id: PickID) {
        guard free, !busy, !saving, !pulling, edit == nil else { return }
        guard isPlanarFace(id) else { failure = AppText.text("Select a plane"); return }
        target = Int32(id.x)
        newSketch(plane: 3, support: id)
    }

    func editSketch(_ snapshot: SketchSnapshot) {
        guard !busy, !saving, !pulling, edit == nil else { return }
        dismissCanvasTools()
        resetModelPreviewState(clearPair: true)
        draft = Draft(snapshot: snapshot, scene: committed.mesh)
        draft?.snap = snapDefault
        draft?.snapOptions = currentSnapOptions
        draft?.showGuidePoints = showGuidePointsDefault
        draft?.showSnapHints = showSnapHintsDefault
        lastStableDraft = draft
        pendingStroke = nil
        cancelSketchPlaneEntry()
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        sketchPlaneMode = false
        splineTool = false
        showLibrary = false
        selection.multiple = false
        selection.ids = []
        failure = nil
        field = nil
    }

    func persistStroke(_ proposed: Draft) {
        pendingStroke = proposed
        guard !strokeDrainerRunning else { return }
        strokeDrainerRunning = true
        let externalBusy = busy
        if !externalBusy {
            busy = true
            failure = nil
        }
        Task { @MainActor in
            var ownsBusy = !externalBusy
            defer {
                if ownsBusy { busy = false }
                strokeDrainerRunning = false
            }
            while true {
                if pendingStroke == nil { break }
                if !ownsBusy {
                    if busy {
                        try? await Task.sleep(nanoseconds: 20_000_000)
                        continue
                    }
                    busy = true
                    ownsBusy = true
                    failure = nil
                }
                guard let next = pendingStroke else { continue }
                pendingStroke = nil
                await commitStroke(next)
                if failure != nil {
                    pendingStroke = nil
                    break
                }
            }
        }
    }

    func commitStroke(_ proposed: Draft) async {
        do {
            let state = try await session.applySketch(SketchCommand.put(proposed))
            committed = state
            preview = nil
            let snapshot: SketchSnapshot?
            if proposed.id != 0 {
                snapshot = state.sketches.first(where: { $0.id == proposed.id })
            } else {
                snapshot = state.sketches.first(where: { $0.name == proposed.name }) ??
                    state.sketches.max(by: { $0.id < $1.id })
            }
            if let snapshot {
                func belongs(_ value: Draft?) -> Bool {
                    guard let value else { return false }
                    return value.id == snapshot.id ||
                        (proposed.id == 0 && value.id == 0 && value.name == proposed.name)
                }
                if belongs(draft), pendingStroke == nil, var current = draft {
                    current.apply(snapshot)
                    current.hint = proposed.hint
                    draft = current
                    lastStableDraft = current
                } else if belongs(draft) || belongs(lastStableDraft) {
                    var stable = proposed
                    stable.apply(snapshot)
                    stable.hint = proposed.hint
                    lastStableDraft = stable
                }
            }
            await checkpoint()
        } catch {
            failure = localizedCoreMessage(error)
            pendingStroke = nil
            let sameDraft = draft.map {
                $0.id == proposed.id || (proposed.id == 0 && $0.id == 0 && $0.name == proposed.name)
            } ?? false
            if sameDraft, let stable = lastStableDraft { draft = stable }
        }
    }

    func editActiveSketch(_ command: SketchCommand, hint: String? = nil,
                                  clearPicks: Bool = true) {
        guard !busy, let before = draft, before.id != 0 else { return }
        let revision = committed.revision
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.applySketch(command,baseRevision:revision)
                committed = state
                preview = nil
                if var updated = draft, let snapshot = state.sketches.first(where: { $0.id == before.id }) {
                    updated.apply(snapshot)
                    if clearPicks { updated.picks.removeAll() }
                    if let hint { updated.hint = hint }
                    draft = updated
                    lastStableDraft = updated
                }
                await checkpoint()
            } catch {
                failure = localizedCoreMessage(error)
                if clearPicks, let stable = lastStableDraft { draft = stable }
            }
        }
    }

    func addConstraint(_ kind: SketchConstraintKind) {
        guard let d = draft, d.id != 0, let constraint = d.makeConstraint(kind) else {
            failure = AppText.format("Select a line, circle, or endpoint for the %@ constraint", kind.label)
            return
        }
        editActiveSketch(.addConstraint(d.id, constraint), hint: AppText.format("%@ constraint added", kind.label))
    }

    // MARK: Left toolbar deletion

    func sketchDeletablePicks(_ d: Draft) -> [SketchPick] {
        d.picks.filter {
            d.profiles.indices.contains($0.contour) && ($0.kind == .edge || $0.kind == .circle ||
                ($0.kind == .vertex && d.profiles[$0.contour].standalonePoint == true))
        }
    }

    func canEraseSelection(_ active: Draft) -> Bool {
        !active.paused && active.id != 0 && !sketchDeletablePicks(active).isEmpty
    }

    func deleteTool(_ active: Draft?) -> some View {
        let canErase = active.map(canEraseSelection) ?? false
        // A picked region represents a whole sketch only for a single profile.
        let target = active == nil && !pairMode && !sketchPlaneMode && regionSketch?.profiles.count == 1
            && regionSketch?.feature == 0 ? regionSketch : nil
        let fullTitle = target != nil ? AppText.text("Delete sketch") : (active?.splinePoint != nil ? AppText.text("Delete spline point") : AppText.text("Delete"))
        return railGroup(alignment: leftRailGroupAlignment) {
            SketchToolRow(title: AppText.text("Delete"), systemImage: "trash") {
                if let active, canErase { deleteSketchSelection(active) }
                else if let target { deleteSketch(target) }
            }.disabled(busy || sketchOverlayOpen || (!canErase && target == nil))
                .accessibilityLabel(fullTitle)
        }
    }

    func deleteSketchSelection(_ d: Draft) {
        guard !busy else { return }
        if let index = d.splinePoint {
            var next = d
            guard next.removeSplinePoint(index) else {
                failure = AppText.text("Cannot remove this spline point")
                return
            }
            var command = SketchCommand.put(next)
            command.action = "reshape"
            editActiveSketch(command, hint: AppText.text("Spline point deleted"))
            return
        }
        let picks = sketchDeletablePicks(d)
        guard !picks.isEmpty else {
            failure = AppText.text("Select the edge or circle to delete with Apple Pencil first")
            return
        }
        editActiveSketch(.erase(d.id, picks: picks), hint: AppText.text("Selected sketch entity deleted"))
    }

    // MARK: Freehand spline drawing and extension

    var splineModeKind: SketchSplineMode {
        SketchSplineMode(rawValue: splineModeRaw) ?? .fit
    }

    func activateSpline(_ mode: SketchSplineMode) {
        guard !busy else { return }
        dismissCanvasTools()
        splineModeRaw = mode.rawValue
        splineTool = true
        failure = nil
    }

    func convertSelectedSplines(to mode: SketchSplineMode) {
        splineModeRaw = mode.rawValue
        guard let active = draft, !busy else { return }
        var next = active
        for target in active.selectedSplineEdges {
            _ = next.setSplineMode(mode, contour: target.contour, edge: target.edge)
        }
        guard next != active else { return }
        failure = nil
        if next.id == 0 {
            draft = next
            return
        }
        var command = SketchCommand.put(next)
        command.action = "reshape"
        editActiveSketch(command, hint: mode == .fit ? AppText.text("Switched to fit spline") : AppText.text("Switched to control spline"), clearPicks: false)
    }

    @ViewBuilder func splineModeButtons() -> some View {
        ForEach([SketchSplineMode.fit, .control], id: \.rawValue) { mode in
            Button {
                activateSpline(mode)
            } label: {
                Label(splineModeKind == mode ? AppText.format("%@ spline (current)", mode.title) : AppText.format("%@ spline", mode.title),
                      systemImage: mode.symbol)
            }
        }
    }

    func splineStroke(_ points: [SketchUV], target: SketchPick?, atEnd: Bool) {
        guard splineTool, !busy, let active = draft, points.count >= 2 else { return }
        var next = active
        guard next.applySplineStroke(mode: splineModeKind, stroke: points,
                                     target: target, atEnd: atEnd) != nil else {
            failure = AppText.text("The spline stroke is invalid. Draw it again.")
            return
        }
        next.picks.removeAll()
        next.hint = ""
        failure = nil
        message = ""
        commitSplineProposal(next)
    }

    func commitSplineProposal(_ proposed: Draft) {
        guard !busy, draft != nil else { return }
        let revision = committed.revision
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                var command = SketchCommand.put(proposed)
                if proposed.id != 0 { command.action = "reshape" }
                let state = try await session.applySketch(command, baseRevision: revision)
                committed = state
                preview = nil
                let snapshot: SketchSnapshot?
                if proposed.id != 0 {
                    snapshot = state.sketches.first(where: { $0.id == proposed.id })
                } else {
                    snapshot = state.sketches.first(where: { $0.name == proposed.name }) ??
                        state.sketches.max(by: { $0.id < $1.id })
                }
                if let snapshot {
                    var updated = proposed
                    updated.apply(snapshot)
                    updated.picks.removeAll()
                    draft = updated
                    lastStableDraft = updated
                } else if let stable = lastStableDraft {
                    draft = stable
                }
                await checkpoint()
            } catch {
                failure = localizedCoreMessage(error)
                if let stable = lastStableDraft { draft = stable }
            }
        }
    }

    func askDimension() {
        guard let target = draft?.dimensionTarget else {
            failure = AppText.text("Select a line or circle with Apple Pencil first")
            return
        }
        presentDimension(contour: target.contour, edge: target.edge)
    }

    func dimensionTapped(contour: Int, edge: Int) {
        presentDimension(contour: contour, edge: edge)
    }

    func presentDimension(contour: Int, edge: Int) {
        guard let d = draft, d.profiles.indices.contains(contour) else { return }
        let profile = d.profiles[contour]
        if let slot = SlotGuide(profile) {
            let target = SketchPick(kind:.edge,contour:contour,index:edge)
            if d.picks == [target] {
                shapeField = edge % 2 == 1 ? .width : slot.curved ? .slotRadius : .length
            } else {
                draft?.picks = [target]
                draft?.hint = AppText.text("Tap the slot dimensions to adjust the whole profile")
            }
            return
        }
        if profile.polygonGuide != nil {
            let target = SketchPick(kind:.edge,contour:contour,index:min(max(edge,0),max(0,profile.chain.count-1)))
            if d.picks != [target] { draft?.picks = [target] }
            shapeField = .diameter
            return
        }
        if !profile.isCircle, profile.chain.indices.contains(edge), profile.isSpline(edge) {
            failure = AppText.text("Numeric dimensions are not available for splines. Drag endpoints or control points instead.")
            return
        }
        let isCircle = profile.isCircle
        draft?.picks = [SketchPick(kind:isCircle ? .circle : .edge,contour:contour,index:edge)]
        openMeasure(isCircle || !profile.isStraight(edge) ? .radius : .length,false,.zero)
    }

    func openMeasure(_ field: MeasureField,_ y: Bool,_ anchor: CGPoint) {
        guard let d = draft, let e = EdgeMeasurements(d), !busy else { return }
        let value = e.value(field,y:y)
        let title = field.title + (field.coordinate ? (y ? " Y" : " X") : "")
        pendingDimension = DimensionPrompt(title:title,value:value,contour:e.pick.contour,edge:e.pick.index,
                                           field:field,y:y,anchor:anchor)
        dimensionText = String(format:"%.6f",value).replacingOccurrences(of:"\\.?0+$",with:"",options:.regularExpression)
        dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil; failure = nil; dimensionPrompt = true
    }

    func closeDimension() {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        Self.dimCloseStack = Thread.callStackSymbols.prefix(7).joined(separator: " < ")
#endif
        dimensionPrompt = false; pendingDimension = nil; dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil
    }

    func measurePreviewKey(_ text: String? = nil) -> String {
        guard let t = pendingDimension else { return "none" }
        return "\(draft?.id ?? 0)|\(committed.revision)|\(t.contour)|\(t.edge)|\(t.field.rawValue)|\(t.y ? 1 : 0)|\(text ?? dimensionText)"
    }

    func measurePadRule(for field: MeasureField) -> SketchPadRule {
        switch field {
        case .length, .radius, .arcLength, .sweep: return .positive
        default: return .unrestricted
        }
    }

    func measureCommand() -> SketchCommand? {
        guard let d = draft, let t = pendingDimension, let e = EdgeMeasurements(d),
              e.pick.contour == t.contour, e.pick.index == t.edge,
              let value = Double(dimensionText), value.isFinite,
              measurePadRule(for: t.field).validate(value) == nil else { return nil }
        return e.command(d,field:t.field,y:t.y,value:value)
    }

    var measureCanAccept: Bool {
        dimensionError == nil && dimensionPreview != nil && dimensionPreviewedKey == measurePreviewKey()
            && measureCommand() != nil
    }

    func previewMeasure() async {
        let text = dimensionText
        let key = measurePreviewKey(text)
        let revision = committed.revision
        dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil
        guard let d = draft, let command = measureCommand() else {
            dimensionError = AppText.text("Enter a valid number"); return
        }
        do {
            try await Task.sleep(nanoseconds:90_000_000)
            try Task.checkCancellation()
            let state = try await session.applySketch(command,previewOnly:true,baseRevision:revision)
            try Task.checkCancellation()
            guard !Task.isCancelled, dimensionText == text, measurePreviewKey(text) == key,
                  committed.revision == revision, pendingDimension != nil else { return }
            let nextPreview = state.sketches.first { $0.id == d.id }
            dimensionPreview = nextPreview
            dimensionPreviewedKey = nextPreview == nil ? nil : key
            if nextPreview == nil { dimensionError = AppText.text("Could not create the dimension preview") }
        } catch {
            if !Task.isCancelled, dimensionText == text {
                dimensionPreview = nil
                dimensionPreviewedKey = nil
                dimensionError = localizedCoreMessage(error)
            }
        }
    }

    func applyDimension() {
        guard !busy, measureCanAccept else { return }
        if let t = pendingDimension, let value = Double(dimensionText), abs(t.value-value)<0.00000051 {
            closeDimension(); return
        }
        guard let command = measureCommand() else { dimensionError = AppText.text("Check the input range"); return }
        closeDimension()
        editActiveSketch(command,hint:AppText.text("Parameters updated"),clearPicks:false)
    }

    func saveLabel(_ key:DimensionKey, _ vector:SketchUV) {
        draft?.labelOffsets[key] = vector
        lastStableDraft?.labelOffsets[key] = vector
    }

    func measureOverlay(_ active: Draft) -> some View {
        GeometryReader { geo in
            if active.picks.count == 1, let pick = active.picks.first, !active.paused,
               active.profiles.indices.contains(pick.contour),
               !dimensionPrompt, active.profiles[pick.contour].ellipse != nil ||
               active.profiles[pick.contour].polygonGuide != nil || RectangleGuide(active.profiles[pick.contour]) != nil ||
               SlotGuide(active.profiles[pick.contour]) != nil {
                ShapeInspector(draft:active,contour:pick.contour,save:saveLabel,profile:active.profiles[pick.contour],field:$shapeField) { result in
                    var changed = active
                    changed.profiles[pick.contour] = result
                    var command = SketchCommand.put(changed)
                    command.action = "reshape"
                    let hint = result.ellipse != nil ? AppText.text("Ellipse updated") : result.polygonGuide != nil ? AppText.text("Polygon updated") :
                        SlotGuide(result) != nil ? AppText.text("Slot updated") : AppText.text("Rectangle updated")
                    editActiveSketch(command,hint:hint,clearPicks:false)
                }.id(pick).disabled(busy)
            } else if dimensionPrompt, let t = pendingDimension, let original = EdgeMeasurements(active) {
                let size = geo.size
                let inspector = SketchInspector(draft:active,edge:original,scaled:dimensionFont,save:saveLabel,open:openMeasure)
                let anchor = inspector.location(t.field,size)
                let keypad = inspector.keypad(anchor,size)
                let preview: Draft = {
                    var copy = active
                    if let dimensionPreview { copy.apply(dimensionPreview) }
                    return copy
                }()
                if let edge = EdgeMeasurements(preview) {
                    SketchInspector(draft:preview,edge:edge,scaled:dimensionFont,save:saveLabel,open:openMeasure).allowsHitTesting(false)
                }
                DimensionPad(title:t.title,unit:t.field.degrees ? "°" : "mm",text:$dimensionText,
                             error:dimensionError,cancel:closeDimension,accept:applyDimension,
                             canAccept:measureCanAccept,rule:measurePadRule(for:t.field))
                    .id(t.field)
                    .position(keypad)
                    .task(id:dimensionText) { await previewMeasure() }
            } else if active.picks.count == 1, let edge = EdgeMeasurements(active), !active.paused {
                SketchInspector(draft:active,edge:edge,scaled:dimensionFont,save:saveLabel,open:openMeasure).id(edge.pick)
            }
        }
        .onChange(of:active.picks) { picks in
            shapeField = nil
            if let t = pendingDimension, picks.last?.index != t.edge || picks.last?.contour != t.contour {
                closeDimension()
            }
        }
        .onDisappear { shapeField = nil; movingSketch = nil; closeDimension() }
    }

    static func numberText(_ value: Double) -> String {
        let text = value.formatted(.number.precision(.fractionLength(0...3)))
        return text.replacingOccurrences(of: ",", with: "")
    }

    func removeConstraint(_ constraint: SketchConstraint) {
        guard let d = draft, !busy, d.id != 0 else { return }
        editActiveSketch(.removeConstraint(d.id, constraint: constraint.id),
                         hint: AppText.format("Removed constraint #%ld", Int(constraint.id)), clearPicks: false)
    }

    func modifySketchObject(_ command: SketchCommand) {
        guard !busy else { return }
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.applySketch(command)
                committed = state
                preview = nil
                if command.action == "delete", regionSketchID == command.id || regionSketch?.id == command.id {
                    regionSketch = nil
                    regionSketchID = nil
                    regionProfile = 0
                }
                if command.action == "delete", draft?.id == command.id {
                    draft = nil
                    lastStableDraft = nil
                    pendingStroke = nil
                } else if let active = draft, let snapshot = state.sketches.first(where: { $0.id == active.id }) {
                    var updated = active
                    updated.apply(snapshot)
                    draft = updated
                    lastStableDraft = updated
                }
                await checkpoint()
            } catch {
                failure = localizedCoreMessage(error)
            }
        }
    }

    func toggleSketchVisibility(_ snapshot: SketchSnapshot) {
        modifySketchObject(.visibility(snapshot.id, !snapshot.visible))
    }

    func copySketch(_ snapshot: SketchSnapshot) {
        modifySketchObject(.copy(snapshot.id))
    }

    func deleteSketch(_ snapshot: SketchSnapshot) {
        guard snapshot.feature == 0 else {
            failure = AppText.text("This sketch is used for modeling and cannot be deleted alone. Undo the related features first.")
            return
        }
        modifySketchObject(.delete(snapshot.id))
    }

    func beginRename(_ snapshot: SketchSnapshot) {
        renameTarget = snapshot.id
        renameText = snapshot.name
        renamePrompt = true
    }

    func confirmRename() {
        let text = renameText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let renameTarget, !text.isEmpty else { failure = AppText.text("Enter a valid sketch name"); return }
        modifySketchObject(.rename(renameTarget, text))
        renamePrompt = false
    }

    func undoSketch(redo: Bool = false) {
        guard !busy, let active = draft else { return }
        let sketchID = redo ? (active.firstStrokeRedoID ?? active.id) : active.id
        guard sketchID != 0, redo ? committed.canRedo : (committed.canUndo && !active.profiles.isEmpty) else { return }
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.apply(ModelEdit(op: redo ? .redo : .undo), revision: committed.revision)
                committed = state
                preview = nil
                var updated = active
                if let snapshot = state.sketches.first(where: { $0.id == sketchID }) {
                    updated.apply(snapshot)
                    updated.picks.removeAll()
                } else if !redo {
                    updated.clearFirstStroke()
                }
                draft = updated
                lastStableDraft = updated
                selectedRegion = nil
                selection.multiple = false
                selection.ids = []
                await checkpoint()
            } catch { failure = localizedCoreMessage(error) }
        }
    }

    func exitSketch() {
        // One finish action, no paused/continue intermediate screen: leave the
        // 2D sketch editor for the 3D workspace. The just-finished sketch stays
        // visible there; its closed profiles are selectable as regions, with or
        // without an existing body.
        let id = draft?.id ?? 0
        splineTool = false
        regionSupport = draft?.support ?? .zero
        completeSketch()
        if id != 0 { regionSketchID = id }
    }

    func resumeSketch() {
        dismissCanvasTools()
        draft?.paused = false
        splineTool = false
        selectedRegion = nil
        lastStableDraft = draft
        failure = nil
    }

    // MARK: 3D sketch inspection (single-finger orbit while staying in sketch mode)

    func sketch3DSnapshots(for active: Draft) -> [SketchSnapshot] {
        let live = SketchSnapshot(
            id: active.id,
            name: active.name,
            visible: true,
            patterns: active.patterns,
            parents: active.parents,
            support: active.supportPayload,
            plane: active.plane,
            profiles: active.profiles,
            constraints: active.constraints,
            remainingDof: active.remainingDof,
            overConstrained: active.overConstrained,
            analysisFailed: active.analysisFailed,
            violated: active.violated
        )
        var result = committed.sketches
        if active.id != 0, let index = result.firstIndex(where: { $0.id == active.id }) {
            result[index] = live
        } else {
            result.append(live)
        }
        return result
    }

    func sketch3DPlaneBounds(for active: Draft) -> (minU: Double, maxU: Double, minV: Double, maxV: Double)? {
        var minU = Double.infinity, maxU = -Double.infinity
        var minV = Double.infinity, maxV = -Double.infinity
        for profile in active.profiles {
            if profile.standalonePoint == true {
                minU = min(minU, profile.start.u); maxU = max(maxU, profile.start.u)
                minV = min(minV, profile.start.v); maxV = max(maxV, profile.start.v)
            }
            for point in profile.samplePoints {
                minU = min(minU, point.u); maxU = max(maxU, point.u)
                minV = min(minV, point.v); maxV = max(maxV, point.v)
            }
        }
        guard minU.isFinite else { return nil }
        return (minU, maxU, minV, maxV)
    }

    @ViewBuilder func sketch3DInspectCanvas(_ active: Draft) -> some View {
        let snapshots = sketch3DSnapshots(for: active)
        let mesh = viewportState.mesh ?? PlateState.computeWorldMesh(from: snapshots)
        ZStack {
            Viewport(mesh: mesh, identity: viewportState.id, grid: grid, surfaceStyle: surfaceStyle,
                     visibleEdges: visibleEdges, hiddenEdges: hiddenEdges,
                     selection: .constant(Selection()),
                     camera: $sketch3DCamera,
                     onShortcut: shortcut,
                     onFailure: { failure = $0 },
                     inspectOnly: true)
            SketchOverlay(sketches: snapshots, camera: sketch3DCamera, mesh: mesh,
                          showAxes: empty || viewportState.mesh == nil,
                          showHorizontalAxes: empty || viewportState.mesh == nil,
                          activeSketchPlane: active.plane,
                          activeSketchBounds: sketch3DPlaneBounds(for: active))
                .allowsHitTesting(false)
        }
    }

    func beginSketch3DInspection(for active: Draft, initialDelta: CGPoint = .zero) {
        let snapshots = sketch3DSnapshots(for: active)
        let mesh = viewportState.mesh ?? PlateState.computeWorldMesh(from: snapshots)
        var cam = Camera.matchingSketchDraft(active, mesh: mesh, viewport: canvasSize)
        if initialDelta != .zero {
            cam.drag(initialDelta, fingers: 1)
        }
        sketch3DCamera = cam
        sketchInspect3D = true
    }

    func handleSketchOrbit3D(state: UIGestureRecognizer.State, delta: CGPoint, active: Draft) {
        switch state {
        case .began:
            guard !busy, !sketchOverlayOpen, !numericShapePrompt else { return }
            sketch3DOrbitingFrom2D = true
            beginSketch3DInspection(for: active, initialDelta: delta)
        case .changed:
            guard sketchInspect3D, sketch3DOrbitingFrom2D else { return }
            sketch3DCamera.drag(delta, fingers: 1)
        case .ended, .cancelled, .failed:
            sketch3DOrbitingFrom2D = false
        default:
            break
        }
    }

    func exitSketch3DInspection() {
        sketchInspect3D = false
        sketch3DOrbitingFrom2D = false
    }

    func completeSketch() {
        exitSketch3DInspection()
        draft = nil
        cancelSketchPlaneEntry()
        splineTool = false
        lastStableDraft = nil
        pendingStroke = nil
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        sketchPlaneMode = false
        hoveredSketchPlane = nil
        hoveredSketchFace = false
        selection.multiple = false
        selection.ids = []
        dismissCanvasTools()
        failure = nil
    }

    func shortcut(_ squeeze: Bool) {
        guard !sketchOverlayOpen else { return }
        guard !busy, !pulling, edit == nil else { return }
        if squeeze && free { palette = true }
        else if draft != nil { undoSketch() }
        else { clearSelectionAndResidualModes(clearEdgeTool: false) }
    }

}
#endif
