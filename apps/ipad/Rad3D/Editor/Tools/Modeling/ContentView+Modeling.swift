import SwiftUI
import simd
import UIKit

#if !UI_PREVIEW
extension ContentView {
    /// Keeps at most one kernel preview job in flight. A continuous Pencil
    /// drag changes `edit` many times per second; cancelling and restarting
    /// that job on every change prevents any preview from finishing (and
    /// clearing `preview` each time flickers back to the committed mesh).
    /// Instead, keep the last mesh visible for the same target, let the job
    /// finish, and sample the latest edit before publishing. Results only
    /// become confirmable (`previewedEdit`) or visible for the target they
    /// actually describe. Generation, formal revision and busy/saving checks
    /// still reject results from a cancelled or superseded edit.
    func updateModelPreview(_ command: ModelEdit?) {
        validatedSolid = nil
        guard let command = previewable(command) else {
            previewTask?.cancel()
            previewTask = nil
            previewGeneration &+= 1
            preview = nil
            previewedEdit = nil
            return
        }
        // A different operation or picked geometry must not keep its old
        // preview on screen while the new target computes. Same-target drag
        // changes deliberately do keep the last mesh to avoid flicker.
        if let shown = previewedEdit, !samePreviewTarget(shown, command) {
            preview = nil
            previewedEdit = nil
        }
        // The running loop samples `edit` after its current kernel job, so it
        // will converge to this newest command without losing the job in flight.
        if previewTask != nil { return }
        // A failed edge drag can leave the previous mesh visible. Revalidate
        // it when the handle snaps back to that exact value.
        if previewedEdit == command, preview != nil, failure == nil { return }
        previewGeneration &+= 1
        let generation = previewGeneration
        let baseRevision = committed.revision
        previewTask = Task { @MainActor in
            defer { if generation == previewGeneration { previewTask = nil } }
            var next = command
            while !Task.isCancelled, generation == previewGeneration,
                  !busy, !saving, committed.revision == baseRevision {
                do {
                    let result = try await session.apply(next, revision: baseRevision, preview: true)
                    let formalRevision = await session.currentRevision()
                    guard !Task.isCancelled, generation == previewGeneration, !busy, !saving,
                          committed.revision == baseRevision, formalRevision == baseRevision else { return }
                    guard let current = edit, previewable(current) != nil else {
                        preview = nil
                        previewedEdit = nil
                        validatedSolid = nil
                        return
                    }
                    if samePreviewTarget(current, next) {
                        // Publish even the slightly older sample of the same
                        // target: this is what makes the surface track the hand
                        // between kernel jobs. Only an exact match is confirmable.
                        preview = result
                        previewedEdit = next
                        failure = nil
                        if current == next {
                            if next.op.directSolid { validatedSolid = next }
                            return
                        }
                    } else if previewedEdit.map({ samePreviewTarget($0, current) }) != true {
                        preview = nil
                        previewedEdit = nil
                    }
                } catch is CancellationError {
                    return
                } catch {
                    guard !Task.isCancelled, generation == previewGeneration, !busy, !saving,
                          committed.revision == baseRevision, let current = edit else { return }
                    guard previewable(current) != nil else {
                        preview = nil
                        previewedEdit = nil
                        validatedSolid = nil
                        return
                    }
                    if current == next {
                        if edgeDragging, preview != nil,
                           previewedEdit.map({ samePreviewTarget($0, current) }) == true {
                            // Keep the last valid mesh visible during continuous
                            // edge drag past the radius limit to prevent flicker,
                            // while marking the current command unconfirmable.
                            validatedSolid = nil
                            failure = localizedCoreMessage(error)
                            return
                        }
                        preview = nil
                        previewedEdit = nil
                        validatedSolid = nil
                        failure = localizedCoreMessage(error)
                        return
                    }
                    if previewedEdit.map({ samePreviewTarget($0, current) }) != true {
                        preview = nil
                        previewedEdit = nil
                    }
                }
                guard let current = edit, let allowed = previewable(current) else {
                    preview = nil
                    previewedEdit = nil
                    validatedSolid = nil
                    return
                }
                if current == next { return }
                next = allowed
            }
        }
    }

    func cancelEditCommand() {
        // Only the task that acquired busy may release it.
        guard !busy else { return }
        edgeDragging = false
        edgeDragInitialEdit = nil
        resetModelPreviewState(clearPair: true)
        dimensionPreview = nil
        dimensionPreviewedKey = nil
        profilePreview = nil
        failure = nil
        modelNumber = nil
        selection.multiple = false
        selection.ids = []
        if edit?.repairInput != nil { message = "" }
        edit = nil
        Task { await session.discard() }
    }

    func clearSelectionAndResidualModes(clearEdgeTool: Bool = true) {
        if !clearEdgeTool, pendingEdgeTool != nil {
            if selection.kind != .edge { selection.kind = .edge }
            selection.multiple = false
            selection.ids = []
        } else {
            if clearEdgeTool { pendingEdgeTool = nil }
            selection = Selection()
        }
        palette = false
        selectedRegion = nil
        regionSketch = nil
        regionPoint = nil
        regionProfile = 0
    }

    /// Blank tap callback from Viewport: clears solid/region selection and
    /// residual multi-select, keeps a dedicated edge tool and never exits a
    /// sketch, cancels an uncommitted model edit or writes history.
    func clearCanvasSelectionState() {
        guard !busy else { return }
        if edit?.repairInput != nil { cancelEditCommand(); return }
        if pairMode { clearProfilePairPicks() }
        clearSelectionAndResidualModes(clearEdgeTool: false)
    }

    /// A normal geometry selection leaves the just-exited sketch's region
    /// candidate behind. Blank taps still clear only the selection, so the
    /// region candidate survives until another geometry object is selected.
    func dismissRegionCandidateForGeometrySelection() {
        guard edit == nil else { return }
        regionSketchID = nil
        regionSketch = nil
        regionPoint = nil
        regionProfile = 0
        selectedRegion = nil
        regionSupport = .zero
    }

    func clearSketchBlankSelection() {
        guard !busy else { return }
        draft?.picks.removeAll()
        draft?.hint = ""
        selectedRegion = nil
        shapeField = nil
        closeDimension()
        closeProfileEdit()
    }

    func resetModelPreviewState(clearPair: Bool = true) {
        previewTask?.cancel()
        previewTask = nil
        previewGeneration &+= 1
        preview = nil
        previewedEdit = nil
        validatedSolid = nil
        if clearPair {
            pairTask?.cancel()
            pairTask = nil
            pairPreview = nil
            pairTool = nil
            pairPicks = []
            pairBusy = false
        }
    }

    /// Clears only transient interaction state. Callers assign `committed` and
    /// `draft` themselves; this method never touches either.
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    nonisolated(unsafe) static var dimCloseStack = ""
#endif
    func resetTransientEditingState() {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        Self.dimCloseStack = Thread.callStackSymbols.prefix(7).joined(separator: " < ")
#endif
        resetModelPreviewState(clearPair: true)
        dragTask?.cancel()
        dragTask = nil
        dragState = nil
        dragCommand = nil
        pulling = false
        edit = nil
        modelNumber = nil
        modelBuffer = ""
        openExtrudePad = false
        pointMove = false
        moveStart = nil
        solidBounds = nil
        solidDragBase = nil
        axisBase = .zero
        dimensionPrompt = false
        pendingDimension = nil
        dimensionText = ""
        dimensionPreview = nil
        dimensionPreviewedKey = nil
        dimensionError = nil
        shapeField = nil
        movingSketch = nil
        profileEdit = nil
        profilePreview = nil
        validatedEdit = nil
        profileError = nil
        primitive = nil
        projectionEdges = []
        splineTool = false
        numericShapePrompt = false
        enteringHeight = false
        palette = false
        pendingEdgeTool = nil
        sketchPlaneMode = false
        hoveredSketchPlane = nil
        planeEntry = nil
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        regionPoint = nil
        selectedRegion = nil
        regionSupport = .zero
        selection = Selection()
        pendingStroke = nil
    }

    var currentBody: Int32 {
        if let id = selection.ids.last { return Int32(id.x) }
        let visible = committed.bodies.filter { $0.amount != 0 }
        return visible.first(where: { $0.body == target })?.body ?? visible.last?.body ?? 0
    }


    // MARK: Modeling commands

    func runModel(_ command: ModelEdit) {
        guard !busy, !saving else { return }
        // Undo/redo/visibility are immediate history/object commands; all other
        // model edits must confirm a matching valid preview of this command.
        let directCommand = command.op == .undo || command.op == .redo || command.op == .visibility
        if !directCommand {
            guard edit == command, modelConfirmEnabled(command) else {
                if failure == nil { failure = AppText.text("The preview is not ready or the parameter is invalid. Adjust it and confirm again.") }
                return
            }
        }
        if pairMode { stopProfilePair(clearFailure: false) }
        let revision = committed.revision
        previewTask?.cancel()
        previewTask = nil
        previewGeneration &+= 1
        busy = true; failure = nil; message = ""
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.apply(command, revision: revision)
                if draft == nil, let next = state.mesh {
                    camera.reframe(from: committed.mesh ?? worldMesh, to: next, viewport: canvasSize)
                }
                committed = state
                if command.op == .extrude || command.op == .revolve || command.op == .join {
                    target = state.bodies.last?.body ?? 0
                }
                clearSelectionAndResidualModes(clearEdgeTool: true)
                regionSketchID = nil
                preview = nil
                previewedEdit = nil
                validatedSolid = nil
                if command.sketchId != 0 || command.op == .extrude || command.op == .revolve {
                    draft = nil
                    lastStableDraft = nil
                    pendingStroke = nil
                }
                edit = nil
                await checkpoint(force: true)
            } catch { failure = localizedCoreMessage(error) }
        }
    }

    static func numericShape(_ base: Draft, isCircle: Bool, x: Double, y: Double) -> Draft? {
        guard x > 0.001, isCircle || y > 0.001 else { return nil }
        var d = base
        d.picks.removeAll()
        if isCircle {
            d.addCircle(center: SketchUV(u: 0, v: 0), radius: x / 2)
        } else {
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: x, v: 0),
                          SketchUV(u: x, v: y), SketchUV(u: 0, v: y), SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                d.addSegment(from: a, to: b, through: nil)
            }
        }
        d.fitToContent()
        return d
    }

    func insertNumericShape() {
        guard !busy, var d = draft else { return }
        guard let x = Double(numericShapeX), x.isFinite, x > 0.001 else { failure = AppText.text("Enter a valid width (mm)"); return }
        let y = Double(numericShapeY) ?? 0
        guard numericCircle || (y.isFinite && y > 0.001) else { failure = AppText.text("Enter a valid height (mm)"); return }
        guard let shaped = Self.numericShape(d, isCircle: numericCircle, x: x, y: y) else {
            failure = AppText.text("Could not create the numeric shape"); return
        }
        d = shaped
        draft = d
        selectedRegion = nil
        failure = nil
        numericShapePrompt = false
        persistStroke(d)
    }

    func beginRegion(_ op: Operation, sketch explicitSketch: SketchSnapshot? = nil,
                             profile explicitProfile: Int? = nil, point: SketchUV? = nil) {
        guard !busy else { return }
        if pairMode { stopProfilePair(clearFailure: false) }
        guard let sketch = explicitSketch ?? regionSketch else {
            failure = AppText.text("Select a closed sketch region first")
            return
        }
        let profile = explicitProfile ?? regionProfile
        guard sketch.profiles.indices.contains(profile), sketch.profiles[profile].closed,
              !sketch.profiles[profile].isConstruction else {
            failure = AppText.text("This region is not closed and cannot be formed")
            return
        }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = AppText.text("There is no body to cut or fuse. Extrude a body first.")
            return
        }
        failure = nil
        pendingEdgeTool = nil
        sketchPlaneMode = false
        regionSketch = sketch
        regionProfile = profile
        selection.multiple = false
        selection.ids = []
        resetModelPreviewState(clearPair: false)
        if explicitSketch != nil { regionPoint = point }
        var cmd = ModelEdit(op: op, body: currentBody)
        cmd.sketchId = sketch.id
        cmd.contour = profile
        if op == .revolve { cmd.amount = 360 }
        if op == .extrude, regionSketchID == sketch.id, regionSupport.x != 0 {
            cmd.body = Int32(regionSupport.x)
            cmd.face = Int32(regionSupport.y)
            cmd.op = .join
        }
        edit = cmd
    }

    // MARK: Ordered sketch picks for loft and sweep

    var sweepAvailable: Bool {
        let visible = committed.sketches.filter { $0.visible }
        return visible.contains { section in
            section.profiles.contains { $0.closed && !$0.isConstruction } && visible.contains { path in
                path.id != section.id && path.profiles.contains { !$0.isEmpty && !$0.isConstruction }
            }
        }
    }

    var loftCandidateCount: Int {
        committed.sketches.filter { $0.visible }.reduce(0) { total, sketch in
            total + sketch.profiles.filter { $0.closed && !$0.isConstruction }.count
        }
    }

    var pairCommand: ModelEdit? {
        guard pairPicks.count == 2 else { return nil }
        return ModelEdit(op: pairTool ?? .loft, sketchId: pairPicks[0].sketchID,
                         sketchIdB: pairPicks[1].sketchID,
                         profileA: Int32(pairPicks[0].profile), profileB: Int32(pairPicks[1].profile))
    }

    var pairControlAnchor: CGPoint? {
        guard pairPicks.count == 2 else { return nil }
        let mesh = viewportState.mesh ?? worldMesh
        let center = (pairPicks[0].anchor + pairPicks[1].anchor) / 2
        let projected = camera.project(center, mesh: mesh, viewport: canvasSize)
        guard projected.x.isFinite, projected.y.isFinite else { return nil }
        let x = min(max(projected.x, 96), max(96, canvasSize.width - 96))
        let y = min(max(projected.y - 52, 54), max(54, canvasSize.height - 120))
        return CGPoint(x: x, y: y)
    }

    func pairIcon(_ name: String, active: Bool = false) -> some View {
        modelIcon(name, active: active)
    }

    func stopProfilePair(clearFailure: Bool = true) {
        pairTask?.cancel()
        pairTask = nil
        pairTool = nil
        pairPicks.removeAll()
        pairPreview = nil
        pairBusy = false
        if clearFailure { failure = nil }
    }

    func clearProfilePairPicks() {
        pairTask?.cancel()
        pairTask = nil
        pairPicks.removeAll()
        pairPreview = nil
        pairBusy = false
        failure = nil
    }

    func startProfilePair(_ tool: Operation = .loft) {
        guard free, draft == nil, edit == nil, !busy, preview == nil, !pulling else { return }
        guard tool == .sweep ? sweepAvailable : loftCandidateCount >= 2 else {
            failure = tool == .sweep ? AppText.text("Select a separate profile and path sketch") : AppText.text("Loft needs at least two visible closed sketch regions")
            return
        }
        stopProfilePair(clearFailure: false)
        pairTool = tool
        clearRegionForPair()
        failure = nil
    }

    func clearRegionForPair() {
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        regionPoint = nil
        selectedRegion = nil
        selection.multiple = false
        selection.ids = []
        pendingEdgeTool = nil
        sketchPlaneMode = false
        palette = false
    }

    func pairTap(_ sketch: SketchSnapshot, _ index: Int, _ point: SketchUV) {
        guard pairMode, !busy, sketch.profiles.indices.contains(index),
              !sketch.profiles[index].isConstruction else { return }
        if pairTool == .sweep {
            if let section = pairPicks.first {
                if section.sketchID == sketch.id { clearProfilePairPicks(); return }
            } else if !sketch.profiles[index].closed { return }
        }
        let pick = ProfilePairPick(sketchID: sketch.id, profile: index, anchor: sketch.plane.world(point))
        if let hit = pairPicks.firstIndex(where: { $0.sketchID == pick.sketchID && $0.profile == pick.profile }) {
            pairPicks.remove(at: hit)
        } else if pairPicks.count < 2 {
            pairPicks.append(pick)
        } else {
            pairPicks[1] = pick
        }
        updatePairPreview()
    }

    func updatePairPreview() {
        pairTask?.cancel()
        pairTask = nil
        pairPreview = nil
        pairBusy = false
        failure = nil
        guard pairMode, pairPicks.count == 2, let command = pairCommand else { return }
        let picks = pairPicks
        let revision = committed.revision
        pairBusy = true
        pairTask = Task { @MainActor in
            defer {
                if !Task.isCancelled {
                    pairBusy = false
                    pairTask = nil
                }
            }
            do {
                let state = try await session.apply(command, revision: revision, preview: true)
                guard !Task.isCancelled, pairMode, pairPicks == picks, pairCommand == command,
                      committed.revision == revision else { return }
                pairPreview = state
                failure = nil
            } catch {
                guard !Task.isCancelled, pairMode, pairPicks == picks,
                      committed.revision == revision else { return }
                pairPreview = nil
                failure = localizedCoreMessage(error)
            }
        }
    }

    func commitProfilePair() {
        guard pairMode, let command = pairCommand, pairPreview != nil, !busy else { return }
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.apply(command, revision: committed.revision)
                committed = state
                stopProfilePair()
                selection.multiple = false
                selection.ids = []
                await checkpoint(force: true)
            } catch { failure = localizedCoreMessage(error) }
        }
    }

    func pairHandle(_ anchor: CGPoint) -> some View {
        HStack(spacing: 5) {
            Button { stopProfilePair() } label: { pairIcon("xmark") }
                .accessibilityLabel(pairTool == .sweep ? AppText.text("Cancel sweep") : AppText.text("Cancel loft"))
            Button { clearProfilePairPicks() } label: { pairIcon("arrow.counterclockwise") }
                .accessibilityLabel(AppText.text("Reselect profile"))
            Button { commitProfilePair() } label: { pairIcon("checkmark", active: pairPreview != nil) }
                .disabled(pairPreview == nil || busy)
                .accessibilityLabel(pairTool == .sweep ? AppText.text("Confirm sweep") : AppText.text("Confirm loft"))
            if pairBusy { ProgressView().controlSize(.small) }
        }
        .padding(4)
        .background(.regularMaterial, in: Capsule())
        .overlay(Capsule().stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.capsuleStrokeAlpha),
                                  lineWidth: SketchStyle.FloatingBadge.capsuleStrokeWidth))
        .buttonStyle(.plain)
        .position(anchor)
    }

    var inlineDistance: Bool {
        guard let edit else { return false }
        return isInlineDistanceOp(edit.op)
    }

    /// Outward handle geometry for Shapr3D-style edge fillet (pull out) and
    /// chamfer (push in). Active both immediately after selecting edge(s) on
    /// one body and while refining an active fillet/chamfer command.
    var activeEdgeHandle: (body: Int32, edgeIDs: [Double], origin: SIMD3<Double>, outward: SIMD3<Double>)? {
        guard free, draft == nil, !pairMode, !sketchPlaneMode, !busy,
              let mesh = committed.mesh else { return nil }
        if let cmd = edit {
            guard (cmd.op == .fillet || cmd.op == .chamfer), !cmd.data.isEmpty else { return nil }
            let picks = cmd.data.map { PickID(UInt32(cmd.body), UInt32($0)) }
            guard let geom = mesh.edgeHandleGeometry(edges: picks) else { return nil }
            return (cmd.body, cmd.data, geom.origin, geom.outward)
        }
        guard selection.kind == .edge, !selection.ids.isEmpty else { return nil }
        let bodies = Set(selection.ids.map { $0.x })
        guard bodies.count == 1, let bodyValue = bodies.first, bodyValue > 0,
              visibleBodies.contains(where: { $0.body == Int32(bodyValue) }) else { return nil }
        guard let geom = mesh.edgeHandleGeometry(edges: selection.ids) else { return nil }
        let edgeIDs = selection.ids.map { Double($0.y) }.sorted()
        return (Int32(bodyValue), edgeIDs, geom.origin, geom.outward)
    }

    var showEdgeArrow: Bool {
        activeEdgeHandle != nil && !showExtrudeArrow
    }

    /// Outward handle geometry for single planar face push-pull, both while idle
    /// (showing the blue arrow + 0mm pill before dragging) and while refining
    /// an active `.pushPull` command.
    var activePushPullHandle: (body: Int32, face: Int32, origin: SIMD3<Double>, normal: SIMD3<Double>)? {
        guard free, draft == nil, !pairMode, !sketchPlaneMode, !busy,
              let mesh = committed.mesh else { return nil }
        if let cmd = edit, cmd.op == .pushPull {
            guard let m = mesh.metrics.first(where: {
                $0.kind == 0 && $0.body == cmd.body && $0.element == cmd.face
            }), m.nx * m.nx + m.ny * m.ny + m.nz * m.nz > 0.99 else { return nil }
            let center = mesh.faceHandleCenter(body: UInt32(cmd.body), face: UInt32(cmd.face)) ?? SIMD3(m.x, m.y, m.z)
            return (cmd.body, cmd.face, center, SIMD3(m.nx, m.ny, m.nz))
        }
        guard edit == nil, !pulling,
              selection.kind == .face, selection.ids.count == 1, !selection.multiple,
              let picked = selection.ids.first,
              visibleBodies.contains(where: { $0.body == Int32(picked.x) }) else { return nil }
        guard let m = mesh.metrics.first(where: {
            $0.kind == 0 && $0.body == picked.x && $0.element == picked.y
        }), m.nx * m.nx + m.ny * m.ny + m.nz * m.nz > 0.99 else { return nil }
        let center = mesh.faceHandleCenter(body: picked.x, face: picked.y) ?? SIMD3(m.x, m.y, m.z)
        return (Int32(picked.x), Int32(picked.y), center, SIMD3(m.nx, m.ny, m.nz))
    }

    var showFaceArrow: Bool {
        activePushPullHandle != nil && !showExtrudeArrow && !showEdgeArrow
    }

    var showPushPullEditArrow: Bool {
        showFaceArrow && edit?.op == .pushPull
    }

    func openEdgeNumericInput(op: Operation? = nil) {
        guard !busy, !saving, let handle = activeEdgeHandle else { return }
        let chosen = op ?? pendingEdgeTool ?? .fillet
        var cmd = ModelEdit(op: chosen, body: handle.body, amount: 0)
        cmd.data = handle.edgeIDs
        pendingEdgeTool = nil
        failure = nil
        edit = cmd
        modelBuffer = "0"
        modelNumber = ModelNumber(title: chosen.label, unit: "mm", key: \.amount, positiveOnly: true)
    }

    func faceCommand(_ input: ModelEdit) -> ModelEdit {
        guard input.op == .pushPull, input.capFeature == 0,
              let m = committed.mesh?.metrics.first(where: {
                  $0.kind == 0 && $0.body == input.body && $0.element == input.face
              }) else { return input }
        for item in committed.items.reversed() where item.body == input.body && item.feature != 0 {
            switch item.operation {
            case .width, .height, .diameter, .fillet, .chamfer, .through, .cut: continue
            case .extrude, .join:
                guard item.extrusionSketch != 0,
                      let plane = committed.sketches.first(where: { $0.id == item.extrusionSketch })?.plane
                else { return input }
                let n = plane.normalSIMD
                let offset = simd_dot(SIMD3(m.x,m.y,m.z) - plane.originSIMD, n)
                let alignment = simd_dot(SIMD3(m.nx,m.ny,m.nz), n)
                guard abs(offset - item.amount) < 1e-5,
                      alignment * (item.amount < 0 ? -1 : 1) > 0.999999 else { continue }
                var result = input
                result.capFeature = item.feature
                result.originalExtent = item.amount
                result.amount += abs(item.amount)
                return result
            default: return input
            }
        }
        return input
    }

    func openFacePushPullNumericInput() {
        guard !busy, !saving, let handle = activePushPullHandle else { return }
        selection.multiple = false
        selection.ids = []
        target = handle.body
        failure = nil
        openExtrudePad = true
        edit = faceCommand(ModelEdit(op: .pushPull, body: handle.body, face: handle.face, amount: 0))
    }

    var signedEdgeAmount: Double {
        guard let cmd = edit else { return 0 }
        if cmd.op == .fillet { return cmd.amount }
        if cmd.op == .chamfer { return -cmd.amount }
        return 0
    }

    var current3DGridStep: Double {
        let mesh = viewportState.mesh ?? worldMesh
        return camera.gridStepMM(radius: mesh.radius, viewport: canvasSize)
    }

    func dragEdgeFilletChamfer(_ signedValue: Double) {
        guard signedValue.isFinite, !busy, !saving,
              let handle = activeEdgeHandle else { return }
        let step = current3DGridStep
        let quantized = Camera.snapToGrid(signedValue, step: step)
        if abs(quantized) < step * 0.5 {
            if edgeDragInitialEdit == nil {
                if edit != nil {
                    edit = nil
                }
                failure = nil
            }
            return
        }
        let op: Operation = quantized > 0 ? .fillet : .chamfer
        let amount = abs(quantized)
        var next = ModelEdit(op: op, body: handle.body, amount: amount)
        next.data = handle.edgeIDs
        pendingEdgeTool = nil
        if edit != next {
            edit = next
        }
    }

    func finishEdgeDrag() {
        guard edgeDragging else { return }
        edgeDragging = false
        edgeDragInitialEdit = nil
        if let current = edit, failure != nil, previewedEdit != current {
            // Reconcile error state once the user lifts the Pencil so an
            // invalid radius never stays visually stale or confirmable.
            updateModelPreview(current)
        }
    }

    func changeDistance(_ distance: Double) {
        guard var cmd = edit, inlineDistance, distance.isFinite, !busy, !saving else { return }
        // Face-anchored extrusion/join/cut arrows follow the signed direction:
        // outward along the face normal adds material (.join), inward cuts into
        // the body (.cut, IPAD-003). Explicit region .cut/.through/.pushPull keep
        // the user's chosen op; core validates direction and refuses air cuts.
        if cmd.face != 0, cmd.op == .join || cmd.op == .cut || cmd.op == .extrude {
            cmd.op = distance < 0 ? .cut : .join
        }
        cmd.amount = distance
        edit = cmd
    }

    func distanceAnchor(_ cmd: ModelEdit, mesh: SceneMesh) -> CGPoint {
        if let origin = regionArrowOrigin, let sketch = regionSketch, cmd.sketchId == sketch.id {
            return camera.project(origin + sketch.plane.normalSIMD * cmd.amount, mesh: mesh, viewport: canvasSize)
        }
        if let face = mesh.metrics.first(where: { $0.kind == 0 && $0.body == cmd.body && $0.element == cmd.face }) {
            let origin = mesh.faceHandleCenter(body: UInt32(cmd.body), face: UInt32(cmd.face)) ?? SIMD3(face.x, face.y, face.z)
            let normal = SIMD3(face.nx, face.ny, face.nz)
            return camera.project(origin + normal * cmd.faceDisplacement, mesh: mesh, viewport: canvasSize)
        }
        return CGPoint(x: canvasSize.width / 2, y: canvasSize.height / 2)
    }

    func setRegionOp(_ op: Operation) {
        guard var cmd = edit, cmd.sketchId != 0 else { return }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = AppText.text("There is no body to cut or fuse. Extrude a body first.")
            return
        }
        cmd.op = op
        if op == .revolve { cmd.amount = 360 }
        failure = nil
        edit = cmd
    }

    func startEdgeTool(_ op: Operation) {
        guard currentBody > 0, !busy, !saving else { failure = AppText.text("Select a body first"); return }
        clearRegionForPair()
        pendingEdgeTool = op
        selection.kind = .edge
        selection.multiple = true
        selection.ids = []
        failure = nil
        message = ""
    }

    func pickMovePoint(_ id: PickID) {
        guard let cmd = edit, cmd.op == .move, pointMove, !busy else { return }
        guard let m = committed.mesh?.metrics.first(where: {
            $0.kind == PickKind.vertex.rawValue && $0.body == id.x && $0.element == id.y
        }) else { failure = AppText.text("Select a visible vertex"); return }
        let point = SIMD3(m.x,m.y,m.z)
        if let start = moveStart {
            guard simd_distance(start,point) > 1e-7 else { failure = AppText.text("Select a different target vertex"); return }
            edit?.vector = point-start
            pointMove = false
        } else {
            guard id.x == cmd.body else { failure = AppText.text("The start point must be on the body to move"); return }
            moveStart = point
        }
        failure = nil
    }

    func moveAxes(_ mesh: SceneMesh) -> MoveHandles? {
        guard let cmd = edit, [.move,.split,.scale,.offsetFaces].contains(cmd.op), !pointMove, !busy, canvasSize.width > 0 else { return nil }
        let vertices = mesh.metrics.filter { $0.kind == PickKind.vertex.rawValue && $0.body == cmd.body }
        let center = vertices.isEmpty ? mesh.center :
            vertices.reduce(SIMD3<Double>.zero) { $0 + SIMD3($1.x,$1.y,$1.z) } / Double(vertices.count)
        var origin = cmd.op.directSolid ? (solidBounds?.center ?? center) : center + cmd.vector
        if cmd.op == .split { origin += cmd.splitNormal * cmd.amount }
        if cmd.op == .offsetFaces, let face = mesh.metrics.first(where: {
            $0.kind == 0 && $0.body == cmd.body && $0.element == cmd.face
        }) { origin = SIMD3(face.x,face.y,face.z) }
        let point = camera.project(origin, mesh:mesh, viewport:canvasSize)
        return MoveHandles(center:point,camera:camera,size:canvasSize,radius:mesh.radius,
                           normal:cmd.tilted ? cmd.splitNormal : nil)
    }

    func moveAxis(_ index: Int, _ delta: Double?) {
        if let cmd = edit, cmd.op.directSolid, !busy {
            guard let delta else { solidDragBase = cmd; return }
            guard var next = solidDragBase, next.op == cmd.op else { return }
            if delta != 0 {
                if cmd.op == .split && !cmd.tilted && index < 3 { next.axis = Int32(index) }
                if cmd.op == .scale && cmd.independent && index < 3 {
                    let half = solidBounds?.half[index] ?? 1
                    next.factors[index] += delta / max(0.001,half)
                } else {
                    next.amount += cmd.op == .scale ? delta / max(1,committed.mesh?.radius ?? 1) : delta
                }
            }
            edit = next
            return
        }
        guard let cmd = edit, cmd.op == .move, !pointMove, !busy else { return }
        guard let delta else { axisBase = cmd.vector; return }
        var next = axisBase
        next[index] += delta
        edit?.vector = next
    }

    func begin(_ op: Operation) {
        guard !busy, !saving else { return }
        if draft == nil, op == .fillet || op == .chamfer {
            let bodies = Set(selection.ids.map { $0.x })
            guard selection.kind == .edge, !selection.ids.isEmpty, bodies.count == 1,
                  let bodyValue = bodies.first, bodyValue > 0, UInt32(currentBody) == bodyValue,
                  visibleBodies.contains(where: { $0.body == Int32(bodyValue) }) else {
                failure = selection.kind != .edge || selection.ids.isEmpty
                    ? AppText.text("Select edges on the same body first, then use ") + op.label
                    : AppText.text("Fillets and chamfers can select edges from only one body")
                return
            }
        }
        resetModelPreviewState(clearPair: false)
        if pairMode { stopProfilePair(clearFailure: false) }
        pointMove = false
        moveStart = nil
        failure = nil
        var cmd = ModelEdit(op: op, body: currentBody)
        if let d = draft {
            guard d.id != 0 else { failure = AppText.text("Draw a sketch with Apple Pencil first"); return }
            guard d.ready else { failure = AppText.text("Close all sketch profiles first"); return }
            let formable = d.profiles.indices.filter {
                d.profiles[$0].closed && !d.profiles[$0].isConstruction
            }
            if d.paused {
                guard let region = selectedRegion, formable.contains(region) else {
                    failure = AppText.text("Select a closed region first, then choose Extrude/Cut")
                    return
                }
                cmd.contour = region
            } else if formable.isEmpty {
                failure = AppText.text("There is no normal closed profile to form")
                return
            } else if formable.count > 1 {
                failure = AppText.text("Exit the sketch, then select the region to form")
                return
            } else { cmd.contour = formable[0] }
            cmd.sketchId = d.id
            if d.planeIndex == 3, d.support.x != 0 {
                cmd.body = Int32(d.support.x)
                cmd.face = Int32(d.support.y)
            }
            if op == .revolve { cmd.amount = 360 }
        } else {
            cmd.amount = [.rotate,.rotateEdge].contains(op) ? 45 : 1
            if op.directSolid { solidBounds = committed.mesh?.bodyBounds(cmd.body) }
            if op == .split { cmd.amount = 0 }
            if op == .scale { cmd.amount = 1.2 }
            if op == .align {
                guard let other = committed.bodies.first(where: { $0.body != cmd.body && $0.amount != 0 }) else { return }
                if selection.kind == .face, selection.ids.count == 1, let source = selection.ids.first {
                    cmd.face = Int32(source.y)
                    cmd.data = []
                } else { cmd.data = [Double(other.body)] }
                cmd.amount = 0
            }
            if op == .offsetFaces {
                guard selection.kind == .face, !selection.ids.isEmpty,
                      selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else {
                    failure = AppText.text("Select faces on the same body to offset"); return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
                cmd.face = Int32(selection.ids.first!.y)
            }
            if op == .rotateEdge {
                guard selection.kind == .edge, selection.ids.count == 1,
                      let edge = selection.ids.first else { failure = AppText.text("Select a straight edge first"); return }
                cmd.body = Int32(edge.x)
                cmd.data = [Double(edge.y)]
            }
            if op == .circular { cmd.amount = 90; cmd.copies = 4 }
            if [.copy,.array].contains(op) { cmd.vector.x = 20 }
            if op == .fillet || op == .chamfer {
                guard selection.kind == .edge, !selection.ids.isEmpty,
                      Set(selection.ids.map { $0.x }).count == 1,
                      selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else {
                    failure = AppText.text("Fillets and chamfers can select edges from only one body")
                    return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op == .shell {
                guard selection.kind == .face, !selection.ids.isEmpty,
                      selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else {
                    failure = AppText.text("Select faces on the same body to shell"); return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op.boolean {
                guard let other = visibleBodies.first(where: { $0.body != cmd.body }) else {
                    failure = AppText.text("Boolean operations need at least two visible bodies (hidden bodies are excluded)")
                    return
                }
                cmd.face = other.body
                cmd.copies = 0
            }
        }
        pendingEdgeTool = nil
        edit = cmd
    }

    func pullFace(_ input: ModelEdit?, finished: Bool) {
        let command = input.map(faceCommand)
        guard free, !busy, edit == nil else { return }
        if finished {
            dragTask?.cancel()
            dragTask = nil
            dragState = nil
            dragCommand = nil
            pulling = false
            failure = nil
            if let command {
                selection.multiple = false
                selection.ids = []
                target = command.body
                edit = command
            } else { Task { await session.discard() } }
            return
        }
        if !pulling { failure = nil }
        pulling = true
        if command?.amount.sign != dragCommand?.amount.sign { dragState = nil }
        dragCommand = command
        guard dragTask == nil else { return }
        // One OCCT job at a time: skip intermediate distances, keep the newest.
        let baseRevision = committed.revision
        dragTask = Task { @MainActor in
            var previous: ModelEdit?
            while !Task.isCancelled && pulling && committed.revision == baseRevision {
                let latest = dragCommand
                if let latest, latest != previous {
                    do {
                        let result = try await session.apply(latest, revision: baseRevision, preview: true)
                        guard !Task.isCancelled, pulling, committed.revision == baseRevision else { return }
                        if dragCommand == latest { dragState = result }
                    } catch {
                        if !Task.isCancelled, dragCommand == latest { dragState = nil }
                    }
                }
                previous = latest
                try? await Task.sleep(nanoseconds: 32_000_000)
            }
        }
    }

    func beginRepair(_ input: ReferenceDiagnosis.Input) {
        guard !busy, !saving, draft == nil, edit == nil, committed.mesh != nil, !input.eligible.isEmpty,
              let item = committed.items.first(where: { $0.feature == input.feature }) else { return }
        resetModelPreviewState()
        clearSelectionAndResidualModes()
        showLibrary = false
        failure = nil
        message = AppText.text("Tap a marked input with Pencil. Tap blank space to cancel.")
        edit = ModelEdit(op: .update, face: item.feature, amount: item.amount, repairInput: input)
    }

    func pickRepairOption(_ point: CGPoint) {
        guard !busy, !saving, modelNumber == nil, var command = edit,
              let input = command.repairInput, let mesh = committed.mesh else { return }
        let hits = input.eligible.filter { option in
            let p = camera.project(option.point, mesh: mesh, viewport: canvasSize)
            return hypot(point.x - p.x, point.y - p.y) <= 14
        }
        guard hits.count == 1, let choice = hits.first else {
            if hits.isEmpty { cancelEditCommand() }
            else { message = AppText.text("Rotate or zoom to separate the marked inputs.") }
            return
        }
        command.repairChoice = choice
        message = ""
        edit = command
    }

    @ViewBuilder func repairMarkers(_ input: ReferenceDiagnosis.Input,
                                    selected: ReferenceDiagnosis.Option?) -> some View {
        if let mesh = committed.mesh {
            ForEach(input.eligible) { option in
                Circle()
                    .fill(option.id == selected?.id ? Color.accentColor : Color(uiColor: .systemBackground))
                    .overlay(Circle().stroke(Color.accentColor, lineWidth: 2))
                    .frame(width: option.id == selected?.id ? 18 : 12, height: option.id == selected?.id ? 18 : 12)
                    .position(camera.project(option.point, mesh: mesh, viewport: canvasSize))
                    .allowsHitTesting(false)
            }
        }
    }

    func editFeature(_ item: ModelItem) {
        guard let op = item.operation, !busy, !saving,
              [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op) else { return }
        resetModelPreviewState(clearPair: true)
        showLibrary = false
        edit = ModelEdit(op: [.width,.height,.diameter].contains(op) ? op : .update,
                         face: item.feature, amount: item.amount)
    }

}
#endif
