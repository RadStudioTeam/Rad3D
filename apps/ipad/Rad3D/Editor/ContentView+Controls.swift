// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import UIKit

#if !UI_PREVIEW
extension ContentView {
    // MARK: Tool rails

    @ViewBuilder var sketchPlaneButtons: some View {
        if selection.kind == .face, let id = selection.ids.last, isPlanarFace(id) {
            Button(AppText.text("Draw on selected face")) { startFace(id) }
        }
        if !committed.bodies.isEmpty {
            Button(AppText.text("Choose body plane…")) {
                completeSketch()
                hoveredSketchPlane = nil
                hoveredSketchFace = false
                sketchPlaneMode = true
            }
        }
        ForEach(0..<3, id: \.self) { i in
            Button([AppText.text("XY top face"), AppText.text("XZ front face"), AppText.text("YZ side face")][i]) { newSketch(plane: Int32(i)) }
        }
    }

    func closeProfileEdit() {
        cancelSketchPreview(.profile)
        profileEdit = nil
        validatedEdit = nil
        profilePreview = nil
        profileError = nil
    }

    func profilePanel(_ input: ProfileEdit, _ active: Draft) -> some View {
        ProfileHandleControls(input: Binding(get:{ profileEdit ?? input }, set:{ profileEdit = $0 }),
                         draft:active, message:profileError, ready:validatedEdit == input && sketchTool?.kind == .profile && sketchTool?.current(in: editor) == true && !busy,
                         detach: {
                             guard let p = input.pattern, !busy else { return }
                             closeProfileEdit()
                             editActiveSketch(SketchCommand(action:"unlinkPattern",id:active.id,patternId:p.id),
                                              hint:AppText.text("Detached and kept all instances"))
                         }, cancel:closeProfileEdit) {
            guard !busy, profileEdit == input, validatedEdit == input, let command = input.command(active),
                  let tool = sketchTool, tool.kind == .profile, tool.take(in: editor) else { return }
            closeProfileEdit()
            editActiveSketch(command, hint:AppText.format("%@ done", input.tool.title), clearPicks:input.tool != .translate || input.copyOriginal, proposal:tool)
        }
        .onChange(of:committed.revision) { _ in closeProfileEdit() }
        .id(sketchBaseline)
        .task(id:input) {
            guard !Task.isCancelled, profileEdit == input else { return }
            let tool = SketchEditTool(.profile, in: editor)
            sketchTool = tool
            profilePreview = nil
            validatedEdit = nil
            profileError = nil
            guard let command = input.command(active) else {
                profilePreview = nil
                if input.tool == .mirror && input.value.isEmpty { profileError = AppText.text("Select a sketch line as the mirror axis or enter an angle") }
                else if input.tool != .trim && input.tool != .translate { profileError = AppText.text("Enter a valid number") }
                return
            }
            do {
                let result = try await tool.preview(command, in: editor)
                guard !Task.isCancelled, profileEdit == input, tool.current(in: editor),
                      let preview = result.sketches.first(where:{ $0.id == active.id }) else { return }
                profilePreview = preview
                validatedEdit = input
            } catch { if !Task.isCancelled && tool.current(in: editor) && profileEdit == input { profilePreview = nil; profileError = localizedCoreMessage(error) } }
        }
    }

    func activateSketchTool(_ next:ProfileEdit) {
        if let current = profileEdit, current.tool == next.tool, current.pattern?.id == next.pattern?.id { return }
        dismissCanvasTools()
        failure = nil
        profileEdit = next
    }

    /// Short (<=2 Han characters) rail titles; full names stay in menus and
    /// accessibility labels.
    func profileRailTitle(_ tool: ProfileTool) -> String {
        switch tool {
        case .linearPattern: return AppText.text("Linear")
        case .circularPattern: return AppText.text("Circular")
        case .translate: return AppText.text("Translate")
        case .trim: return AppText.text("Trim")
        case .offset: return AppText.text("Offset")
        case .rotate: return AppText.text("Rotate")
        case .mirror: return AppText.text("Mirror")
        }
    }

    func trimToolLimitation(_ tool: ProfileTool, _ active: Draft) -> String? {
        guard tool == .trim else { return nil }
        let contour = active.picks.count == 1 ? active.picks.first?.contour : nil
        return active.trimLimitation(contour: contour)
    }

    func sketchAction(_ tool:ProfileTool, _ symbol:String, _ active:Draft) -> some View {
        SketchToolRow(title:profileRailTitle(tool),systemImage:symbol,active:profileEdit?.tool == tool) {
            activateSketchTool(ProfileEdit(tool))
        }.disabled(busy || dimensionPrompt || active.id == 0 || active.isEmpty ||
                   (tool != .trim && active.picks.isEmpty) || trimToolLimitation(tool, active) != nil)
            .accessibilityLabel(tool.title)
            .accessibilityHint(trimToolLimitation(tool, active) ?? tool.title)
    }

    func startNumericShape(circle:Bool) {
        numericCircle = circle
        dismissCanvasTools()
        enteringHeight = false
        numericShapeX = "80"
        numericShapeY = "50"
        numericShapePrompt = true
    }

    func activatePrimitive(_ tool: SketchPrimitive) {
        guard !busy else { return }
        dismissCanvasTools()
        switch tool {
        case .rectangle, .centerRectangle, .threeRectangle: rectangleMode = tool
        case .circle, .threeCircle: circleMode = tool
        case .ellipse, .threeEllipse: ellipseMode = tool
        case .slot, .arcSlot: slotMode = tool
        case .polygon(let sides,let inner): polygonSides = sides; polygonInner = inner
        default: break
        }
        draft?.picks.removeAll()
        draft?.splinePoint = nil
        failure = nil
        message = ""
        if tool == .project {
            guard let active = draft, let mesh = committed.mesh else { return }
            projectionEdges = active.projectedEdges(mesh)
            guard !projectionEdges.isEmpty else { failure = AppText.text("The current plane has no body edges to project"); return }
        }
        primitive = tool
        draft?.hint = tool.hint
    }

    func primitiveButton(_ tool: SketchPrimitive, _ title: String, _ icon: String) -> some View {
        SketchToolRow(title:title, systemImage:icon, active:primitive == tool) {
            activatePrimitive(tool)
        }.disabled(busy)
    }

    /// The whole icon + label row is the hit target; no transparent extra
    /// overlay is placed on top of the 44pt icon column.
    @ViewBuilder func variant<Options: View>(_ title:String, _ icon:String, _ detail:String,
        label:String? = nil, active:Bool, @ViewBuilder options:() -> Options) -> some View {
        Menu {
            options()
        } label: {
            ToolRailItem(title: title, systemImage: icon, active: active, more: true, detail: detail)
        }
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .accessibilityLabel(label ?? title)
        .accessibilityHint(detail)
    }

    @ViewBuilder func sketchActions(_ active:Draft) -> some View {
        Button {
            dismissCanvasTools()
            draft?.picks.removeAll()
        } label: {
            ToolRailItem(title: AppText.text("Line/arc"), systemImage: "scribble.variable",
                         active: !sketchOverlayOpen && !splineTool && primitive == nil)
        }.accessibilityLabel(AppText.text("Lines, arcs, and circles")).disabled(busy)
        variant(AppText.text("Spline"),splineModeKind.symbol,splineModeKind.title,label:AppText.text("Spline curve"),active:splineTool) { splineModeButtons() }.disabled(busy)
        primitiveButton(.point, AppText.text("Point"), "smallcircle.filled.circle")
        variant(AppText.text("Rectangle"),"rectangle",numericShapePrompt && !numericCircle ? AppText.text("Enter width and height") : rectangleMode == .centerRectangle ? AppText.text("Center [2]") :
                rectangleMode == .threeRectangle ? AppText.text("Three-point") : AppText.text("Diagonals"),label:AppText.text("Rectangle [2]"),active:primitive == rectangleMode || (numericShapePrompt && !numericCircle)) {
            Button(AppText.text("Diagonals")) { activatePrimitive(.rectangle) }
            Button(AppText.text("Center [2]")) { activatePrimitive(.centerRectangle) }
            Button(AppText.text("Three-point")) { activatePrimitive(.threeRectangle) }
            Button(AppText.text("Enter width and height")) { startNumericShape(circle:false) }
        }.disabled(busy)
        variant(AppText.text("Circle"),"circle.circle",numericShapePrompt && numericCircle ? AppText.text("Enter diameter") : circleMode == .threeCircle ? AppText.text("Three-point") : AppText.text("Center"),
                active:primitive == circleMode || (numericShapePrompt && numericCircle)) {
            Button(AppText.text("Center and radius")) { activatePrimitive(.circle) }
            Button(AppText.text("Three-point circle")) { activatePrimitive(.threeCircle) }
            Button(AppText.text("Enter diameter")) { startNumericShape(circle:true) }
        }.disabled(busy)
        variant(AppText.text("Ellipse"),"oval",ellipseMode == .threeEllipse ? AppText.text("Three-point") : AppText.text("Center [2]"),active:primitive == ellipseMode) {
            Button(AppText.text("Center and bounds")) { activatePrimitive(.ellipse) }
            Button(AppText.text("Three points · center, major, minor")) { activatePrimitive(.threeEllipse) }
        }.disabled(busy)
        let polygon = SketchPrimitive.polygon(polygonSides,incircle:polygonInner)
        variant(AppText.text("Polygon"),"pentagon",AppText.format("%@ · %ld sides", polygonInner ? AppText.text("Inscribed circle") : AppText.text("Circumscribed circle"), polygonSides),label:AppText.text("Polygon [2]"),active:primitive == polygon) {
            ForEach([false,true],id:\.self) { inner in
                Section(inner ? AppText.text("Inscribed circle") : AppText.text("Circumscribed circle")) {
                    ForEach(SketchPrimitive.polygonCounts,id:\.self) { n in
                        Button(AppText.format("Regular %ld-gon", n)) { activatePrimitive(.polygon(n,incircle:inner)) }
                    }
                }
            }
        }.disabled(busy)
        variant(AppText.text("Slot [2]"),"capsule",slotMode == .arcSlot ? AppText.text("Arc slot") : AppText.text("Center to center"),active:primitive == slotMode) {
            Button(AppText.text("Straight slot · center to center")) { activatePrimitive(.slot) }
            Button(AppText.text("Arc slot")) { activatePrimitive(.arcSlot) }
        }.disabled(busy)
        primitiveButton(.project, AppText.text("Project"), ToolIcon.project.rawValue).disabled(committed.mesh == nil)
    }

    @ViewBuilder func sketchEdits(_ active: Draft) -> some View {
        sketchAction(.trim,"scissors",active)
        sketchAction(.offset,ToolIcon.offset.rawValue,active)
        primitiveButton(.extend, AppText.text("Extend"), "arrow.right.to.line").disabled(active.isEmpty)
        primitiveButton(.fillet, AppText.text("Fillet"), ToolIcon.fillet.rawValue).disabled(active.isEmpty)
        sketchAction(.translate,"arrow.up.and.down.and.arrow.left.and.right",active)
        sketchAction(.rotate,"rotate.right",active)
        sketchAction(.mirror,"arrow.left.and.right",active)
        variant(AppText.text("Pattern"), (patternMode == .circularPattern ? ToolIcon.arrayCircular : .arrayLinear).rawValue,
                patternMode.title,
                label:patternMode.title,
                active:profileEdit?.tool == .linearPattern || profileEdit?.tool == .circularPattern) {
            patternChoices(active)
        }.disabled(!active.canStartPattern || busy || dimensionPrompt)
        constructionToggle(active)
    }

    func constructionContours(_ d: Draft) -> Set<Int> {
        Set(d.picks.compactMap { pick in
            guard d.profiles.indices.contains(pick.contour), pick.kind == .edge || pick.kind == .circle else { return nil }
            return pick.contour
        })
    }

    /// Construction is a profile-level data flag. Selecting any edge of a
    /// contour toggles that whole contour, matching how the data model stores
    /// regions; construction stays pickable, snappable and constrained but is
    /// excluded from region fills and forming.
    func constructionToggle(_ active: Draft) -> some View {
        let targets = constructionContours(active)
        let on = !targets.isEmpty && targets.allSatisfy { active.profiles[$0].isConstruction }
        return SketchToolRow(title: on ? AppText.text("Normal") : AppText.text("Construction"), systemImage: "square.dashed", active: on) {
            toggleConstruction(active)
        }.disabled(busy || dimensionPrompt || active.id == 0 || targets.isEmpty)
            .accessibilityLabel(on ? AppText.text("Normal line") : AppText.text("Construction line"))
    }

    func toggleConstruction(_ d: Draft) {
        guard !busy else { return }
        let targets = constructionContours(d)
        guard !targets.isEmpty else { return }
        let makeConstruction = !targets.allSatisfy { d.profiles[$0].isConstruction }
        var next = d
        for ci in targets {
            next.profiles[ci].construction = makeConstruction ? true : nil
        }
        var command = SketchCommand.put(next)
        command.action = "reshape"
        editActiveSketch(command, hint: makeConstruction ? AppText.text("Set as a construction line · reference only, not used for forming") : AppText.text("Set as normal geometry"), clearPicks: false)
    }

    @ViewBuilder func patternChoices(_ active: Draft) -> some View {
        ForEach([ProfileTool.linearPattern,.circularPattern],id:\.rawValue) { tool in
            Button(tool.title) {
                patternMode = tool
                activateSketchTool(ProfileEdit(tool))
            }
        }
        ForEach(active.selectedPatterns) { pattern in
            Button(AppText.format("Re-edit pattern #%ld", pattern.id)) {
                let next = ProfileEdit(pattern:pattern)
                patternMode = next.tool
                activateSketchTool(next)
            }
        }
    }

    func compactEdits(_ active: Draft) -> some View {
        let detail = profileEdit?.tool.title ?? (primitive == .extend ? AppText.text("Extend") : primitive == .fillet ? AppText.text("Fillet") : "")
        return Menu {
            ForEach([ProfileTool.trim,.offset,.translate,.rotate,.mirror],id:\.rawValue) { tool in
                Button(tool.title) { activateSketchTool(ProfileEdit(tool)) }
                    .disabled(dimensionPrompt || active.id == 0 || active.isEmpty ||
                              (tool != .trim && active.picks.isEmpty) || trimToolLimitation(tool, active) != nil)
                    .accessibilityHint(trimToolLimitation(tool, active) ?? tool.title)
            }
            Button(AppText.text("Extend")) { activatePrimitive(.extend) }.disabled(active.isEmpty)
            Button(AppText.text("Fillet")) { activatePrimitive(.fillet) }.disabled(active.isEmpty)
            Section(AppText.text("Pattern")) { patternChoices(active).disabled(!active.canStartPattern || dimensionPrompt) }
            Button(AppText.text("Add dimension")) { dismissCanvasTools(); askDimension() }.disabled(active.dimensionTarget == nil)
            let targets = constructionContours(active)
            let on = !targets.isEmpty && targets.allSatisfy { active.profiles[$0].isConstruction }
            Button(on ? AppText.text("Normal line") : AppText.text("Construction line")) { toggleConstruction(active) }
                .disabled(dimensionPrompt || active.id == 0 || targets.isEmpty)
        } label: {
            ToolRailItem(title:AppText.text("More"),systemImage:"ellipsis",active:!detail.isEmpty,more:true)
        }
        .accessibilityHint(detail)
        .disabled(busy)
    }

    func railHistory(_ active: Draft?) -> some View {
        railGroup(alignment: leftRailGroupAlignment) {
            SketchToolRow(title:AppText.text("Objects"), systemImage:"square.stack.3d.up", active: showLibrary) {
                if showLibrary {
                    showLibrary = false
                } else {
                    dismissCanvasTools()
                    showLibrary = true
                }
            }
            .accessibilityLabel(AppText.text("Object list"))
            ForEach([false,true], id:\.self) { redo in
                let available = redo ? committed.canRedo : committed.canUndo
                let allowed = active.map { d in
                    !sketchOverlayOpen && HistoryTool.sketchID(d, redo: redo) != nil
                } ?? true
                Button {
                    stepHistory(redo: redo, active: active)
                } label: {
                    ToolRailItem(title: redo ? AppText.text("Redo") : AppText.text("Undo"),
                                 systemImage: redo ? "arrow.uturn.forward.circle" : "arrow.uturn.backward.circle")
                }
                .accessibilityLabel(redo ? AppText.text("Redo") : AppText.text("Undo"))
                .disabled(busy || saving || !available || !allowed)
            }
        }
    }

    var leftRail: some View {
        GeometryReader { geo in
            let compact = showingSketch && draft?.paused == false && geo.size.height < 680
            ScrollView(.vertical, showsIndicators: false) {
                VStack(alignment: .leading, spacing: 6) {
                    if showingSketch, let active = draft {
                        railHistory(active)
                        railGroup(alignment: leftRailGroupAlignment) {
                            if active.paused {
                                SketchToolRow(title: AppText.text("Continue"), systemImage: "pencil.tip", active: true) { resumeSketch() }
                                SketchToolRow(title: AppText.text("Done"), systemImage: "checkmark") { completeSketch() }
                            } else {
                                SketchToolRow(title: AppText.text("Exit"), systemImage: "checkmark") {
                                    if sketchInspect3D { camera = sketch3DCamera }
                                    dismissCanvasTools()
                                    exitSketch()
                                }
                            }
                            if active.isEmpty {
                                Menu { sketchPlaneButtons } label: {
                                    ToolRailItem(title: AppText.text("Plane"), systemImage: "square.on.square", active: true, more: true)
                                }.accessibilityHint(active.planeLabel).disabled(sketchOverlayOpen)
                            }
                        }
                        if !active.paused {
                            railGroup(alignment: leftRailGroupAlignment) { sketchActions(active) }
                        }
                        railGroup(alignment: leftRailGroupAlignment) {
                            if compact {
                                compactEdits(active)
                            } else {
                                if !active.paused { sketchEdits(active) }
                                SketchToolRow(title: AppText.text("Dimension"), systemImage: "ruler") { dismissCanvasTools(); askDimension() }
                                    .disabled(active.paused || active.dimensionTarget == nil)
                                if active.paused, selectedRegion != nil, active.ready {
                                    SketchToolRow(title: AppText.text("Extrude"), systemImage: ToolIcon.extrude.rawValue, active: true) { begin(.extrude) }
                                    Menu {
                                        Button(AppText.text("Revolve")) { begin(.revolve) }
                                        if currentBody > 0 {
                                            Divider()
                                            Button(AppText.text("Extrude and fuse")) { begin(.join) }
                                            Button(AppText.text("Depth cut")) { begin(.cut) }
                                            Button(AppText.text("Through cut")) { begin(.through) }
                                        }
                                    } label: {
                                        ToolRailItem(title: AppText.text("Form"), systemImage: "cube", more: true)
                                    }
                                }
                            }
                        }
                        deleteTool(active)
                    } else if free {
                        railHistory(nil)
                        railGroup(alignment: leftRailGroupAlignment) {
                            if regionSketch != nil {
                                SketchToolRow(title: AppText.text("Extrude"), systemImage: ToolIcon.extrude.rawValue, active: true) {
                                    beginRegion(.extrude)
                                }
                                Menu {
                                    Button(AppText.text("Revolve")) { beginRegion(.revolve) }
                                    if currentBody > 0 {
                                        Divider()
                                        Button(AppText.text("Extrude and fuse")) { beginRegion(.join) }
                                        Button(AppText.text("Depth cut")) { beginRegion(.cut) }
                                        Button(AppText.text("Through cut")) { beginRegion(.through) }
                                    }
                                } label: {
                                    ToolRailItem(title: AppText.text("Form"), systemImage: "cube", more: true)
                                }
                                SketchToolRow(title: AppText.text("Cancel"), systemImage: "xmark") {
                                    regionSketch = nil
                                    regionSketchID = nil
                                    regionProfile = 0
                                }
                            }
                            if !pairMode {
                                SketchToolRow(title: AppText.text("Loft"), systemImage: "rectangle.stack") { startProfilePair() }
                                    .disabled(loftCandidateCount < 2)
                                SketchToolRow(title: AppText.text("Sweep"), systemImage: ToolIcon.sweep.rawValue) {
                                    startProfilePair(.sweep)
                                }.disabled(!sweepAvailable)
                                if !sketchPlaneMode && !selection.ids.isEmpty && currentBody > 0 {
                                    SketchToolRow(title: AppText.text("Split"), systemImage: "rectangle.split.2x1") { begin(.split) }
                                    SketchToolRow(title: AppText.text("Offset"), systemImage: ToolIcon.offsetFace.rawValue) { begin(.offsetFaces) }
                                        .disabled(selection.kind != .face)
                                    SketchToolRow(title: AppText.text("Scale"), systemImage: "arrow.up.left.and.arrow.down.right") { begin(.scale) }
                                    SketchToolRow(title: AppText.text("Align"), systemImage: "align.horizontal.center") { begin(.align) }
                                        .disabled(committed.bodies.filter { $0.amount != 0 }.count < 2)
                                }
                            }
                            SketchToolRow(title: AppText.text("Sketch"), systemImage: "square.and.pencil", active: sketchPlaneMode) {
                                triggerSketchTool()
                            }
                            if !sketchPlaneMode, selection.kind == .face, selection.ids.count == 1, currentBody > 0 {
                                SketchToolRow(title: AppText.text("Push/pull"), systemImage: ToolIcon.pushPull.rawValue) {
                                    if let id = selection.ids.first {
                                        pullFace(ModelEdit(op: .pushPull, body: Int32(id.x), face: Int32(id.y), amount: 1), finished: true)
                                    }
                                }
                                SketchToolRow(title: AppText.text("Shell"), systemImage: ToolIcon.shell.rawValue) { begin(.shell) }
                            }
                            if pendingEdgeTool == nil, !sketchPlaneMode {
                                if selection.kind == .edge, !selection.ids.isEmpty, currentBody > 0 {
                                    SketchToolRow(title: AppText.text("Fillet"), systemImage: ToolIcon.fillet.rawValue, active: edit?.op == .fillet) { begin(.fillet) }
                                    SketchToolRow(title: AppText.text("Chamfer"), systemImage: ToolIcon.chamfer.rawValue, active: edit?.op == .chamfer) { begin(.chamfer) }
                                } else if currentBody > 0 {
                                    Menu {
                                        Button(AppText.text("Fillet")) { startEdgeTool(.fillet) }
                                        Button(AppText.text("Chamfer")) { startEdgeTool(.chamfer) }
                                    } label: { ToolRailItem(title: AppText.text("Fillet"), systemImage: ToolIcon.fillet.rawValue, more: true) }
                                }
                            }
                            if currentBody > 0, !sketchPlaneMode {
                                Menu {
                                    Button(AppText.text("Rotate around selected edge")) { begin(.rotateEdge) }
                                        .disabled(selection.kind != .edge || selection.ids.count != 1)
                                    Button(AppText.text("Two-point move")) {
                                        begin(.move)
                                        pointMove = true
                                    }
                                    ForEach([Operation.move, .copy, .rotate, .mirror, .array, .circular], id: \.self) { op in
                                        Button(op.label) { begin(op) }
                                    }
                                } label: { ToolRailItem(title: AppText.text("Transform"), systemImage: "move.3d", more: true) }
                                if visibleBodies.count > 1, !pairMode {
                                    Menu {
                                        ForEach([Operation.union, .subtract, .intersect], id: \.self) { op in
                                            Button(op.label) { begin(op) }
                                        }
                                    } label: { ToolRailItem(title: AppText.text("Boolean"), systemImage: "circle.circle", more: true) }
                                }
                            }
                        }
                        deleteTool(nil)
                    }
                }
                .padding(1)
                .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .frame(width: SketchStyle.Chrome.railPanelWidth)
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
    }

    var railGridText: String {
        if showingSketch, !sketchInspect3D, let draft {
            let scale = min(canvasSize.width, canvasSize.height) / 120 * draft.scale
            return Self.numberText(Double(Draft.gridInterval(scale)))
        }
        let mesh: SceneMesh
        let activeCamera: Camera
        if showingSketch, sketchInspect3D, let active = draft {
            let snapshots = sketch3DSnapshots(for: active)
            mesh = viewportState.mesh ?? PlateState.computeWorldMesh(from: snapshots)
            activeCamera = sketch3DCamera
        } else {
            mesh = viewportState.mesh ?? worldMesh
            activeCamera = camera
        }
        return Self.numberText(activeCamera.gridStepMM(radius: mesh.radius, viewport: canvasSize))
    }

    func fitWorkspace() {
        if showingSketch, var active = draft {
            exitSketch3DInspection()
            active.realignView()
            active.offset = .zero
            active.scale = 1
            active.fitToContent(canvas: canvasSize)
            draft = active
            lastStableDraft = active
        } else { camera = Camera() }
    }

    func rotateWorkspace(_ sign: CGFloat) {
        if showingSketch {
            if sketchInspect3D {
                sketch3DCamera.yaw -= Float(sign) * .pi/2
            } else {
                draft?.rotation += sign * .pi/2
            }
        } else {
            camera.yaw -= Float(sign) * .pi/2
        }
    }

    var sketchViewCubeCamera: Camera {
        if sketchInspect3D { return sketch3DCamera }
        guard let active = draft else { return Camera(yaw: 0, tilt: 0) }
        return Camera.facingSketchPlane(active.plane, roll: active.rotation)
    }

    var orientationControl: some View {
        let cubeCamera = showingSketch ? sketchViewCubeCamera : camera
        let cubeSelectsSketchView = showingSketch
        return ZStack(alignment: .top) {
            ViewCube(yaw: cubeCamera.yaw, tilt: cubeCamera.tilt,
                     selectsSketchView: cubeSelectsSketchView, light: SketchStyle.isLight) { direction in
                if cubeSelectsSketchView { resetSketchToPlanarView() }
                else { selectView(direction) }
            }.equatable()
            HStack(spacing: 54) {
                ForEach([-1,1], id: \.self) { sign in
                    Button { rotateWorkspace(CGFloat(sign)) } label: {
                        Image(systemName: sign < 0 ? "rotate.left" : "rotate.right")
                            .font(.system(size: 13, weight: .bold))
                            .frame(width: 30,height: 30).background(.thinMaterial,in:Circle())
                    }.accessibilityLabel(sign < 0 ? AppText.text("Rotate left 90°") : AppText.text("Rotate right 90°"))
                }
            }
        }.buttonStyle(.plain).disabled(busy || sketchOverlayOpen)
    }

    func railLabel(_ title: String, symbol: String, detail: String = "", active: Bool = false,
                           more: Bool = false) -> some View {
        ToolRailItem(title: title, systemImage: symbol, active: active, more: more, detail: detail)
            .accessibilityHint(detail)
    }

    /// The rail's 44pt background follows its icon column: when the tool rail
    /// moves to the right for left-handed layout, labels stay on the canvas
    /// side of the icons and the backdrop flips with it.
    var leftRailGroupAlignment: Alignment { leftHand ? .trailing : .leading }
    var rightRailGroupAlignment: Alignment { leftHand ? .leading : .trailing }

    // Bound SwiftUI metadata depth at the group boundary using a concrete View
    // struct instead of AnyView, preserving static diffing without Debug stack overflow.
    func railGroup<Rows: View>(alignment: Alignment = .trailing, @ViewBuilder rows: () -> Rows) -> some View {
        RailGroup(alignment: alignment, content: rows())
    }

    var viewSettings: some View {
        railGroup(alignment: rightRailGroupAlignment) {
            let snap = draft?.snap ?? snapDefault
            Menu {
                Toggle(AppText.text("Auto snap"), isOn: Binding(
                    get: { draft?.snap ?? snapDefault },
                    set: { snapDefault = $0; draft?.snap = $0 }
                ))
                Section(AppText.text("Snap options")) {
                    Toggle(AppText.text("Grid"), isOn: Binding(
                        get: { draft?.snapOptions.grid ?? snapGrid },
                        set: { snapGrid = $0; draft?.snapOptions.grid = $0 }
                    ))
                    Toggle(AppText.text("Sketch guide lines"), isOn: Binding(
                        get: { draft?.snapOptions.sketchGuideLines ?? snapSketchGuideLines },
                        set: { snapSketchGuideLines = $0; draft?.snapOptions.sketchGuideLines = $0 }
                    ))
                    Toggle(AppText.text("Sketch guide points"), isOn: Binding(
                        get: { draft?.snapOptions.sketchGuidePoints ?? snapSketchGuidePoints },
                        set: { snapSketchGuidePoints = $0; draft?.snapOptions.sketchGuidePoints = $0 }
                    ))
                    Toggle(AppText.text("3D guide points"), isOn: Binding(
                        get: { draft?.snapOptions.guidePoints3D ?? snapGuidePoints3D },
                        set: { snapGuidePoints3D = $0; draft?.snapOptions.guidePoints3D = $0 }
                    ))
                    Toggle(AppText.text("Distant edges"), isOn: Binding(
                        get: { draft?.snapOptions.distantEdges ?? snapDistantEdges },
                        set: { snapDistantEdges = $0; draft?.snapOptions.distantEdges = $0 }
                    ))
                }
                Section(AppText.text("Display")) {
                    Toggle(AppText.text("Show guide points"), isOn: Binding(
                        get: { draft?.showGuidePoints ?? showGuidePointsDefault },
                        set: { showGuidePointsDefault = $0; draft?.showGuidePoints = $0 }
                    ))
                    Toggle(AppText.text("Show snap hints"), isOn: Binding(
                        get: { draft?.showSnapHints ?? showSnapHintsDefault },
                        set: { showSnapHintsDefault = $0; draft?.showSnapHints = $0 }
                    ))
                }
            } label: {
                railLabel(AppText.text("Snap"), symbol: "scope", detail: snap ? AppText.text("On") : AppText.text("Off"), active: snap, more: true)
            }
            Button { grid.toggle() } label: {
                railLabel(AppText.text("Grid"), symbol: "grid", detail: railGridText, active: grid)
            }.accessibilityValue(grid ? AppText.text("Grid shown") : AppText.text("Grid hidden"))
            Menu {
                Button(AppText.text("Fit all")) { fitWorkspace() }
                if showingSketch {
                    Button(AppText.text("Front view of sketch")) { resetSketchToPlanarView() }
                    Button(AppText.text("Rotate left 90° [2]")) { rotateWorkspace(-1) }
                    Button(AppText.text("Rotate right 90° [2]")) { rotateWorkspace(1) }
                } else {
                    Button(AppText.text("Zoom in")) { camera.zoom(1.25) }
                    Button(AppText.text("Zoom out")) { camera.zoom(0.8) }
                }
                Section(showingSketch ? AppText.text("Exit sketch and switch to 3D view") : AppText.text("View options")) {
                    ForEach(Direction.allCases, id: \.self) { direction in
                        Button(direction.title) {
                            if showingSketch { dismissCanvasTools(); exitSketch() }
                            selectView(direction)
                        }
                    }
                }
            } label: { railLabel(AppText.text("View"), symbol: "cube", more: true) }
        }
    }

    var displaySettings: some View {
        railGroup(alignment: rightRailGroupAlignment) {
            Menu {
                Toggle(AppText.text("Show grid"), isOn: $grid)
                if showingSketch {
                    Toggle(AppText.text("Show dimensions"), isOn: Binding(get: { draft?.showDimensions ?? false }, set: { draft?.showDimensions = $0 }))
                    Button(AppText.text("Reset dimension positions")) {
                        draft?.labelOffsets.removeAll()
                        lastStableDraft?.labelOffsets.removeAll()
                    }.disabled(draft?.labelOffsets.isEmpty != false)
                    Toggle(AppText.text("Show all measurements"), isOn: Binding(get: { draft?.showAllMeasurements ?? false }, set: { draft?.showAllMeasurements = $0 }))
                    Toggle(AppText.text("Show constraints"), isOn: Binding(get: { draft?.showRelations ?? false }, set: { draft?.showRelations = $0 }))
                    Toggle(AppText.text("Show guide points"), isOn: Binding(
                        get: { draft?.showGuidePoints ?? showGuidePointsDefault },
                        set: { showGuidePointsDefault = $0; draft?.showGuidePoints = $0 }
                    ))
                    Toggle(AppText.text("Show snap hints"), isOn: Binding(
                        get: { draft?.showSnapHints ?? showSnapHintsDefault },
                        set: { showSnapHintsDefault = $0; draft?.showSnapHints = $0 }
                    ))
                }
                Section(AppText.text("3D shader")) {
                    Picker(AppText.text("Shader mode"), selection: $surfaceStyle) {
                        ForEach(SurfaceStyle.allCases, id: \.self) { style in Text(style.name).tag(style) }
                    }.pickerStyle(.inline)
                    Toggle(AppText.text("Show edges"), isOn: $visibleEdges)
                    Toggle(AppText.text("Show hidden edges"), isOn: $hiddenEdges)
                }
            } label: {
                railLabel(AppText.text("Show"), symbol: "circle.lefthalf.filled", detail: surfaceStyle.name, more: true)
            }
            Button { fitWorkspace() } label: {
                railLabel(AppText.text("Fit [2]"), symbol: "arrow.up.left.and.arrow.down.right")
            }
        }
    }

    func relationSettings(_ active: Draft) -> some View {
        railGroup(alignment: rightRailGroupAlignment) {
            Button {
                if showConstraintList { showConstraintList = false }
                else { dismissCanvasTools(); showConstraintList = true }
            } label: {
                railLabel(AppText.text("Constraints"), symbol: ToolIcon.constraint.rawValue, detail: AppText.format("%ld added", active.constraints.count), active: showConstraintList)
                    .accessibilityLabel(AppText.text("Constraint list"))
            }
            Menu {
                ForEach(SketchConstraintKind.panelKinds, id: \.self) { kind in
                    let enabled = !sketchOverlayOpen && active.canAdd(kind)
                    Button { addConstraint(kind) } label: {
                        HStack(spacing: 10) {
                            RelationIcon(kind: kind).frame(width: 24, height: 24)
                            Text(kind.label)
                        }
                    }
                    .disabled(!enabled)
                }
            } label: {
                railLabel(AppText.text("Add"), symbol: "plus.square.on.square", detail: AppText.text("Add constraint"), more: true)
                    .accessibilityLabel(AppText.text("Add constraint"))
            }
        }
    }

    var rightRail: some View {
        VStack(alignment: .trailing, spacing: 5) {
            orientationControl
            ScrollView(.vertical, showsIndicators: false) {
                VStack(alignment: .trailing, spacing: 6) {
                    viewSettings
                    displaySettings
                    if showingSketch, let active = draft, !active.paused {
                        relationSettings(active)
                    }
                }
                .padding(1)
            }
            .frame(maxHeight: 640)
        }
        .frame(width: SketchStyle.Chrome.railPanelWidth, alignment: .trailing)
        .buttonStyle(.plain).menuIndicator(.hidden)
        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
        .disabled(busy)
    }

    // MARK: Edit bar and canvas overlays

    func pickMateFace(_ hit: PickID) {
        guard var cmd = edit, cmd.op == .align, cmd.face > 0, cmd.data.isEmpty, !busy else { return }
        guard Int32(hit.x) != cmd.body else { failure = AppText.text("Select a plane on another body"); return }
        failure = nil
        cmd.data = [Double(hit.x),Double(cmd.face),Double(hit.y)]
        edit = cmd
    }

    func solidBodyAnchor(_ cmd: ModelEdit,_ mesh: SceneMesh) -> CGPoint {
        if let solidBounds { return camera.project(solidBounds.center,mesh:mesh,viewport:canvasSize) }
        let points = mesh.metrics.filter { $0.kind == 0 && $0.body == cmd.body }
        let center = points.isEmpty ? mesh.center :
            points.reduce(SIMD3<Double>.zero) { $0 + SIMD3($1.x,$1.y,$1.z) } / Double(points.count)
        return camera.project(center,mesh:mesh,viewport:canvasSize)
    }

    // MARK: - Canvas floating model and tool controls

    func modelIcon(_ name: String, active: Bool = false, disabled: Bool = false) -> some View {
        Group {
            if let icon = ToolIcon(rawValue: name) {
                ToolIconView(icon: icon).frame(width: 20, height: 20)
            } else {
                Image(systemName: name)
                    .font(.system(size: SketchStyle.FloatingBadge.iconFontSize, weight: .semibold))
            }
        }
        .foregroundStyle(Color(uiColor: active ? SketchStyle.FloatingBadge.activeForeground : SketchStyle.FloatingBadge.iconForeground))
        .frame(width: SketchStyle.FloatingBadge.iconSize, height: SketchStyle.FloatingBadge.iconSize)
        .background(Color(uiColor: disabled ? SketchStyle.FloatingBadge.disabledBackground : (active ? SketchStyle.FloatingBadge.activeBackground : SketchStyle.FloatingBadge.iconBackground)),
                    in: Circle())
        .overlay(Circle()
            .stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.strokeAlpha),
                    lineWidth: SketchStyle.FloatingBadge.strokeWidth))
        .shadow(color: Color(uiColor: SketchStyle.FloatingBadge.shadowColor)
                    .opacity(SketchStyle.FloatingBadge.shadowOpacity),
                radius: SketchStyle.FloatingBadge.shadowRadius,
                y: SketchStyle.FloatingBadge.shadowY)
    }

    func floatingBarPosition(anchor: CGPoint, width: CGFloat = 320, in size: CGSize) -> CGPoint {
        let halfW = width / 2
        let minX = min(size.width / 2, max(64, 56 + halfW))
        let maxX = max(minX, size.width - minX)
        let minY: CGFloat = 72
        let maxY = max(minY, size.height - 132)
        let above = anchor.y - 84
        let below = anchor.y + 84
        let preferred = above >= minY ? above : (below <= maxY ? below : anchor.y)
        return CGPoint(x: max(minX, min(maxX, anchor.x)), y: max(minY, min(maxY, preferred)))
    }

    func modelControlAnchor(_ cmd: ModelEdit, _ mesh: SceneMesh) -> CGPoint {
        if let option = cmd.repairChoice {
            return camera.project(option.point, mesh: mesh, viewport: canvasSize)
        }
        if cmd.sketchId != 0 && !cmd.op.directSolid { return distanceAnchor(cmd, mesh: mesh) }
        if (cmd.op == .fillet || cmd.op == .chamfer), let handle = activeEdgeHandle {
            let signed = cmd.op == .fillet ? cmd.amount : -cmd.amount
            return camera.project(handle.origin + handle.outward * signed, mesh: mesh, viewport: canvasSize)
        }
        return moveAxes(mesh)?.center ?? solidBodyAnchor(cmd, mesh)
    }

    func modelNumberButton(_ title: String, _ unit: String, _ value: Double,
                                   _ key: WritableKeyPath<ModelEdit, Double>? = nil,
                                   positiveOnly: Bool = false,
                                   tone: FloatingDimensionTone? = nil) -> some View {
        let resolvedTone: FloatingDimensionTone = tone ?? (abs(value) < 1e-9 ? .idle : .stretch)
        return Button {
            modelBuffer = value.formatted(.number.locale(Locale(identifier: "en_US_POSIX")).grouping(.never).precision(.fractionLength(0...6)))
            modelNumber = ModelNumber(title: title, unit: unit, key: key, positiveOnly: positiveOnly)
        } label: {
            FloatingDimensionPill(title: title, value: value, unit: unit, tone: resolvedTone)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
        .accessibilityValue(SketchStyle.FloatingBadge.formatDimension(value, unit: unit))
    }

    func modelControlToggle(_ title: String, _ on: Bool, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: on ? "checkmark.square" : "square")
                Text(title)
            }
        }
    }

    @ViewBuilder func modelParameterItems(_ cmd: ModelEdit) -> some View {
        if cmd.op.directSolid {
            Section(AppText.text("Reference and scale mode")) {
                if cmd.op == .split || cmd.op == .align {
                    Menu {
                        ForEach(0..<3, id: \.self) { axis in
                            Button(["X", "Y", "Z"][axis]) {
                                var next = cmd
                                next.axis = Int32(axis)
                                next.tilted = false
                                if cmd.op == .align {
                                    guard let body = committed.bodies.first(where: { $0.body != cmd.body && $0.amount != 0 }) else { return }
                                    next.data = [next.data.first ?? Double(body.body)]
                                }
                                failure = nil
                                edit = next
                            }
                        }
                        if cmd.op == .split {
                            Button(AppText.text("Any angle")) { edit?.tilted = true }
                        } else if cmd.face > 0 {
                            Button(AppText.text("Pick the target face again")) { failure = nil; edit?.data = [] }
                        }
                    } label: {
                        Text(AppText.text("Direction ") + (cmd.tilted ? AppText.text("Any angle") : ["X", "Y", "Z"][Int(cmd.axis)]))
                    }
                }
                if cmd.op == .align {
                    if cmd.data.count == 1 {
                        Menu(AppText.format("Center on body %ld", Int(cmd.data[0]))) {
                            ForEach(committed.bodies.filter { $0.body != cmd.body && $0.amount != 0 }) { body in
                                Button(AppText.format("Body %ld", Int(body.body))) { edit?.data = [Double(body.body)] }
                            }
                        }
                    } else {
                        Button(cmd.data.isEmpty ? AppText.text("Select target plane") : AppText.text("Reselect face")) { failure = nil; edit?.data = [] }
                    }
                }
                if cmd.op == .scale {
                    Button(cmd.independent ? AppText.text("Switch to uniform scale") : AppText.text("Switch to per-axis scale")) {
                        var next = cmd
                        if !next.independent && next.factors == SIMD3<Double>(repeating: 1) {
                            next.factors = SIMD3(repeating: cmd.amount)
                        }
                        next.independent.toggle()
                        edit = next
                    }
                }
            }
            Section(AppText.text("Values")) {
                if cmd.independent {
                    modelNumberButton("X", "×", cmd.factors.x, \.factors.x, positiveOnly: true)
                    modelNumberButton("Y", "×", cmd.factors.y, \.factors.y, positiveOnly: true)
                    modelNumberButton("Z", "×", cmd.factors.z, \.factors.z, positiveOnly: true)
                } else {
                    let unit = cmd.op == .scale ? "×" : "mm"
                    modelNumberButton(cmd.op.label, unit, cmd.amount, \.amount, positiveOnly: cmd.op == .scale)
                }
                if cmd.tilted {
                    modelNumberButton(AppText.text("Azimuth"), "°", cmd.azimuth, \.azimuth)
                    modelNumberButton(AppText.text("Inclination"), "°", cmd.inclination, \.inclination)
                }
            }
        } else {
            Group {
                if cmd.op == .move && pointMove {
                    Text(moveStart == nil ? AppText.text("Select source body vertex") : AppText.text("Select target vertex"))
                    Button(AppText.text("Reselect start point")) { moveStart = nil; failure = nil }
                } else if [.move, .copy, .array].contains(cmd.op) {
                    modelNumberButton("X", "mm", cmd.vector.x, \.vector.x)
                    modelNumberButton("Y", "mm", cmd.vector.y, \.vector.y)
                    modelNumberButton("Z", "mm", cmd.vector.z, \.vector.z)
                    if cmd.op == .array {
                        modelNumberButton(AppText.text("Count"), "", Double(cmd.copies), nil)
                    }
                } else if cmd.op == .circular {
                    modelNumberButton(AppText.text("Count"), "", Double(cmd.copies), nil)
                    modelNumberButton(AppText.text("Spacing"), "°", cmd.amount, \.amount)
                    Button(AppText.text("Distribute evenly around circle")) { edit?.amount = (cmd.amount < 0 ? -360.0 : 360.0) / Double(cmd.copies) }
                    Button(AppText.text("Reverse")) { edit?.amount.negate() }
                } else if cmd.op.boolean {
                    Text(AppText.format("Target body %ld", Int(cmd.body)))
                    Menu(AppText.format("Tool body: %ld", Int(cmd.face))) {
                        ForEach(committed.bodies.filter { $0.body != cmd.body && $0.amount != 0 }) { body in
                            Button(AppText.format("Body %ld", Int(body.body))) { edit?.face = body.body }
                        }
                    }
                    modelControlToggle(AppText.text("Keep tool body"), cmd.copies != 0) {
                        edit?.copies = cmd.copies != 0 ? 0 : 1
                    }
                } else if cmd.op == .through {
                    Button(cmd.amount > 0 ? AppText.text("Direction: inward") : AppText.text("Direction: reversed")) { edit?.amount.negate() }
                } else if cmd.op != .mirror && cmd.op != .mirrorCopy {
                    let angle = [.rotate, .revolve, .rotateEdge].contains(cmd.op)
                    modelNumberButton(angle ? AppText.text("Angle") : cmd.op.label, angle ? "°" : "mm", cmd.amount, \.amount)
                    if [.extrude, .join, .pushPull, .rotateEdge, .rotate].contains(cmd.op) {
                        Button(AppText.text("Reverse")) { edit?.amount.negate() }
                    }
                }
            }
            if cmd.op == .mirror || cmd.op == .mirrorCopy {
                modelControlToggle(AppText.text("Keep original"), cmd.op == .mirrorCopy) {
                    edit?.op = cmd.op == .mirrorCopy ? .mirror : .mirrorCopy
                }
            }
            if [.rotate, .circular, .mirror, .mirrorCopy].contains(cmd.op) {
                Section(cmd.op == .mirror || cmd.op == .mirrorCopy ? AppText.text("Plane normal") : AppText.text("Rotation axis")) {
                    Menu(AppText.text("Axis ") + ["X", "Y", "Z"][Int(cmd.axis)]) {
                        ForEach(0..<3, id: \.self) { i in
                            Button(["X", "Y", "Z"][i]) { edit?.axis = Int32(i) }
                        }
                    }
                    modelNumberButton(AppText.text("Through X"), "mm", cmd.vector.x, \.vector.x)
                    modelNumberButton(AppText.text("Through Y"), "mm", cmd.vector.y, \.vector.y)
                    modelNumberButton(AppText.text("Through Z"), "mm", cmd.vector.z, \.vector.z)
                }
            }
        }
    }

    func modelParameterMenu(_ cmd: ModelEdit) -> some View {
        Menu {
            modelParameterItems(cmd)
        } label: {
            modelIcon("slider.horizontal.3")
        }
        .accessibilityLabel(AppText.text("Parameters and options"))
    }

    func modelConfirmEnabled(_ cmd: ModelEdit) -> Bool {
        guard !busy, !saving, failure == nil, RotationTool.valid(cmd), preview != nil, previewedEdit == cmd, edit == cmd else { return false }
        if cmd.capFeature != 0 && (cmd.amount <= 0 || cmd.faceDisplacement == 0) { return false }
        if cmd.op.directSolid { return validatedSolid == cmd }
        if cmd.op == .move && (pointMove || cmd.vector == .zero) { return false }
        if isInlineDistanceOp(cmd.op) && cmd.op != .through && cmd.amount == 0 { return false }
        if cmd.op == .scale {
            if !cmd.independent && cmd.amount <= 0 { return false }
            if cmd.independent && (cmd.factors.x <= 0 || cmd.factors.y <= 0 || cmd.factors.z <= 0) { return false }
        }
        return true
    }

    func modelFloatingControls(_ cmd: ModelEdit) -> some View {
        let mesh = viewportState.mesh ?? worldMesh
        let anchor = modelControlAnchor(cmd, mesh)
        let isEdgeOp = cmd.op == .fillet || cmd.op == .chamfer
        let pos: CGPoint = isEdgeOp
            ? SketchFloatingLayout.controlCenter(
                anchor: anchor,
                in: canvasSize,
                controlSize: CGSize(width: 268, height: SketchStyle.FloatingBadge.labelHeight),
                avoid: SketchFloatingLayout.defaultRailAvoid(in: canvasSize),
                gap: 10)
            : floatingBarPosition(anchor: anchor, width: 360, in: canvasSize)
        let ok = modelConfirmEnabled(cmd)
        let numberTone: FloatingDimensionTone = {
            if failure != nil { return .error }
            if abs(cmd.amount) < 1e-9 { return .idle }
            if cmd.op == .chamfer { return .cut }
            return .stretch
        }()
        return HStack(spacing: SketchStyle.Pad.spacing) {
            Button(action: cancelEditCommand) { modelIcon("xmark") }
                .accessibilityLabel(AppText.text("Cancel"))
            if cmd.sketchId != 0 {
                Menu {
                    Button(AppText.text("Extrude")) { setRegionOp(.extrude) }
                    Button(AppText.text("Revolve")) { setRegionOp(.revolve) }
                    Button(AppText.text("Extrude and fuse")) { setRegionOp(.join) }.disabled(currentBody <= 0)
                    Button(AppText.text("Depth cut")) { setRegionOp(.cut) }.disabled(currentBody <= 0)
                    Button(AppText.text("Through cut")) { setRegionOp(.through) }.disabled(currentBody <= 0)
                } label: {
                    modelIcon(ToolIcon.extrude.rawValue, active: true)
                }
                .accessibilityLabel(AppText.text("Form type: ") + cmd.op.label)
            }
            if isEdgeOp {
                Menu {
                    Button(AppText.text("Fillet")) { edit?.op = .fillet }
                    Button(AppText.text("Chamfer")) { edit?.op = .chamfer }
                } label: {
                    modelIcon(cmd.op == .fillet ? ToolIcon.fillet.rawValue : ToolIcon.chamfer.rawValue)
                }
                .accessibilityLabel(AppText.text("Switch fillet/chamfer"))
            } else {
                modelParameterMenu(cmd)
            }
            if !(cmd.op.directSolid && cmd.independent) {
                if [.move, .copy, .array].contains(cmd.op), !(cmd.op == .move && pointMove) {
                    modelNumberButton("ΔX", "mm", cmd.vector.x, \.vector.x)
                } else if cmd.op == .circular {
                    modelNumberButton(AppText.text("Count"), "", Double(cmd.copies), nil)
                } else if !cmd.op.boolean && cmd.op != .through && cmd.op != .mirror && cmd.op != .mirrorCopy {
                    let angle = [.rotate, .revolve, .rotateEdge].contains(cmd.op)
                    let unit = cmd.op.directSolid && cmd.op == .scale ? "×" : (angle ? "°" : "mm")
                    modelNumberButton(cmd.op.label, unit, cmd.amount, \.amount,
                                      positiveOnly: isEdgeOp || cmd.op == .scale,
                                      tone: numberTone)
                }
            }
            if cmd.op == .move && pointMove {
                Button {
                    moveStart = nil
                    failure = nil
                } label: {
                    modelIcon("arrow.counterclockwise")
                }
                .accessibilityLabel(AppText.text("Reselect start point"))
            }
            Button { runModel(cmd) } label: { modelIcon("checkmark", active: ok, disabled: !ok) }
                .disabled(!ok || busy)
                .accessibilityLabel(AppText.text("Confirm"))
        }
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .disabled(busy)
        .position(pos)
    }

    func modelPadValueNeedsPositive(_ target: ModelNumber, _ command: ModelEdit) -> Bool {
        target.positiveOnly || [.width, .height, .diameter].contains(command.op)
    }

    func modelPadValueValid(_ target: ModelNumber, _ command: ModelEdit, _ n: Double) -> Bool {
        guard n.isFinite, abs(n) <= 100000 else { return false }
        if target.key == nil { return (2...50).contains(n) && n.rounded() == n }
        return !modelPadValueNeedsPositive(target, command) || n > 0
    }

    func modelPadRule(_ target: ModelNumber, _ command: ModelEdit) -> SketchPadRule {
        if target.key == nil { return .count(min: 2, max: 50) }
        if modelPadValueNeedsPositive(target, command) { return .positive }
        return .unrestricted
    }

    func modelCalculator(_ target: ModelNumber, _ command: ModelEdit) -> some View {
        let mesh = viewportState.mesh ?? worldMesh
        let anchor = modelControlAnchor(command, mesh)
        let n = Double(modelBuffer) ?? .nan
        let valid = modelPadValueValid(target, command, n)
        let isIdleEdge = (command.op == .fillet || command.op == .chamfer) && command.amount == 0
        let ready = valid && failure == nil && (isIdleEdge || (preview != nil && previewedEdit == command))
        return DimensionPad(title: target.title, unit: target.unit, text: $modelBuffer,
                            error: valid ? nil : (target.key == nil ? AppText.text("Count must be a whole number from 2 to 50") : (modelPadValueNeedsPositive(target, command) ? AppText.text("The value must be greater than 0") : AppText.text("Enter a valid number"))),
                            cancel: {
                                modelNumber = nil
                                if isIdleEdge { edit = nil }
                            },
                            accept: {
                                let liveValue = Double(modelBuffer) ?? .nan
                                guard failure == nil, modelPadValueValid(target, command, liveValue),
                                      var updated = edit, updated == command else { return }
                                if let key = target.key { updated[keyPath: key] = liveValue }
                                else { updated.copies = Int32(liveValue) }
                                modelNumber = nil
                                edit = updated
                            },
                            canAccept: ready,
                            rule: modelPadRule(target, command))
        .id(target.key)
        .position(DimensionPad.position(anchor, in: canvasSize, railInset: 108))
        .disabled(busy)
    }

    func splitPlane(_ cmd: ModelEdit, _ center: SIMD3<Double>, _ half: SIMD3<Double>, _ mesh: SceneMesh) -> some View {
        let n = cmd.splitNormal
        let ref = abs(n.z) < 0.95 ? SIMD3<Double>(0, 0, 1) : SIMD3<Double>(0, 1, 0)
        let u = simd_normalize(simd_cross(ref, n)), v = simd_cross(n, u)
        let extent = simd_length(half) * 1.05
        let ok = abs(cmd.amount) < simd_dot(simd_abs(n), half) && failure == nil
        let color = Color(uiColor: ok ? SketchStyle.SplitPreview.plane : SketchStyle.SplitPreview.error)
        let path = Path { path in
            for i in 0..<4 {
                var point = center + n * cmd.amount
                point += u * (i == 0 || i == 3 ? -extent : extent)
                point += v * (i < 2 ? -extent : extent)
                let p = camera.project(point, mesh: mesh, viewport: canvasSize)
                if i == 0 { path.move(to: p) } else { path.addLine(to: p) }
            }
            path.closeSubpath()
        }
        return path.fill(color.opacity(SketchStyle.SplitPreview.fillAlpha))
            .overlay(path.stroke(color, lineWidth: SketchStyle.SplitPreview.width))
            .allowsHitTesting(false)
    }

    func setExtrusionType(_ op: Operation) {
        guard edit != nil, !busy else { return }
        modelNumber = nil
        setRegionOp(op)
    }

    @ViewBuilder func sketchPlaneToolControls() -> some View {
        if sketchPlaneMode {
            let mesh = viewportState.mesh ?? worldMesh
            let origin = camera.project(.zero, mesh: mesh, viewport: canvasSize)
            let minX: CGFloat = 110
            let maxX = max(minX, canvasSize.width - 110)
            let minY: CGFloat = 88
            let maxY = max(minY, canvasSize.height - 140)
            let pos = CGPoint(x: max(minX, min(maxX, origin.x)), y: max(minY, min(maxY, origin.y - 96)))
            Button {
                sketchPlaneMode = false
                hoveredSketchPlane = nil
                hoveredSketchFace = false
                failure = nil
            } label: {
                modelIcon("xmark")
            }
            .buttonStyle(.plain)
            .accessibilityLabel(AppText.text("Cancel sketch plane selection"))
            .position(pos)
        }
    }

    @ViewBuilder func edgeToolControls() -> some View {
        if draft == nil, edit == nil, !pairMode, !sketchPlaneMode, let pending = pendingEdgeTool {
            let mesh = viewportState.mesh ?? worldMesh
            let anchorWorld: SIMD3<Double> = {
                guard let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"],
                      lines.count % 24 == 0, refs.count == lines.count / 3 else { return mesh.center }
                guard let last = selection.ids.last else { return mesh.center }
                var anchor = mesh.center
                var longest = -1.0
                lines.withUnsafeBytes { raw in
                    refs.withUnsafeBytes { keys in
                        for i in 0..<(lines.count / 24) {
                            let body = keys.loadUnaligned(fromByteOffset: i * 8, as: UInt32.self)
                            let element = keys.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                            guard last == PickID(body, element) else { continue }
                            let base = i * 24
                            func endpoint(_ offset: Int) -> SIMD3<Double> {
                                func value(_ axis: Int) -> Double {
                                    Double(raw.loadUnaligned(fromByteOffset: base + (offset + axis) * 4, as: Float.self))
                                }
                                return SIMD3(value(0), value(1), value(2))
                            }
                            let a = endpoint(0), b = endpoint(3)
                            let length = simd_length_squared(b - a)
                            if length > longest {
                                longest = length
                                anchor = (a + b) / 2
                            }
                        }
                    }
                }
                return anchor
            }()
            let screen = camera.project(activeEdgeHandle?.origin ?? anchorWorld, mesh: mesh, viewport: canvasSize)
            let ready = selection.kind == .edge && !selection.ids.isEmpty &&
                Set(selection.ids.map { $0.x }).count == 1 && currentBody > 0 && !busy
            let barWidth: CGFloat = activeEdgeHandle != nil ? 250 : 156
            let pos = SketchFloatingLayout.controlCenter(
                anchor: screen,
                in: canvasSize,
                controlSize: CGSize(width: barWidth, height: SketchStyle.FloatingBadge.labelHeight),
                avoid: SketchFloatingLayout.defaultRailAvoid(in: canvasSize),
                gap: 10)
            HStack(spacing: SketchStyle.Pad.spacing) {
                Button { clearSelectionAndResidualModes(clearEdgeTool: true) } label: { modelIcon("xmark") }
                    .accessibilityLabel(AppText.text("Cancel") + pending.label + AppText.text("Tool"))
                Menu {
                    Button(AppText.text("Fillet")) { pendingEdgeTool = .fillet }
                    Button(AppText.text("Chamfer")) { pendingEdgeTool = .chamfer }
                } label: {
                    modelIcon(pending == .fillet ? ToolIcon.fillet.rawValue : ToolIcon.chamfer.rawValue, active: true)
                }
                .accessibilityLabel(AppText.text("Switch fillet/chamfer"))
                if activeEdgeHandle != nil {
                    Button { openEdgeNumericInput(op: pending) } label: {
                        FloatingDimensionPill(title: pending.label, value: 0, unit: "mm", tone: .idle)
                    }
                    .accessibilityLabel(AppText.text("Edit") + pending.label + AppText.text("Size"))
                    .accessibilityValue("0mm")
                }
                Button { begin(pending) } label: { modelIcon("checkmark", active: ready, disabled: !ready) }
                    .disabled(!ready)
                    .accessibilityLabel(AppText.text("Confirm") + pending.label)
            }
            .buttonStyle(.plain)
            .menuIndicator(.hidden)
            .position(pos)
        }
    }

    /// Idle 0mm dimension pill shown beside the blue drag arrow whenever edges
    /// or a planar face are selected and ready to be pulled/pushed before a drag
    /// starts. Tapping opens the floating DimensionPad directly.
    @ViewBuilder func idleArrowDimensionControls() -> some View {
        if edit == nil, draft == nil, !pairMode, !sketchPlaneMode, !busy {
            let mesh = viewportState.mesh ?? worldMesh
            if showEdgeArrow, pendingEdgeTool == nil, let handle = activeEdgeHandle {
                let anchor = camera.project(handle.origin, mesh: mesh, viewport: canvasSize)
                let pos = SketchFloatingLayout.controlCenter(
                    anchor: anchor,
                    in: canvasSize,
                    controlSize: CGSize(width: 82, height: SketchStyle.FloatingBadge.labelHeight),
                    avoid: SketchFloatingLayout.defaultRailAvoid(in: canvasSize),
                    gap: 8)
                Button { openEdgeNumericInput() } label: {
                    FloatingDimensionPill(title: nil, value: 0, unit: "mm", tone: .idle)
                }
                .buttonStyle(.plain)
                .accessibilityLabel(AppText.text("Fillet or chamfer size"))
                .accessibilityValue("0mm")
                .position(pos)
            } else if showFaceArrow, !pulling, let handle = activePushPullHandle {
                let anchor = camera.project(handle.origin, mesh: mesh, viewport: canvasSize)
                let pos = SketchFloatingLayout.controlCenter(
                    anchor: anchor,
                    in: canvasSize,
                    controlSize: CGSize(width: 108, height: SketchStyle.FloatingBadge.labelHeight),
                    avoid: SketchFloatingLayout.defaultRailAvoid(in: canvasSize),
                    gap: 8)
                let height = faceCommand(ModelEdit(op: .pushPull, body: handle.body, face: handle.face, amount: 0)).amount
                Button { openFacePushPullNumericInput() } label: {
                    FloatingDimensionPill(title: AppText.text("Extrude"), value: height, unit: "mm", tone: .idle)
                }
                .buttonStyle(.plain)
                .accessibilityLabel(AppText.text("Push/pull distance"))
                .accessibilityValue(SketchStyle.FloatingBadge.formatDimension(height))
                .position(pos)
            }
        }
    }

    @ViewBuilder func splineModeControls(_ active: Draft) -> some View {
        if let first = active.selectedSplineEdges.first, active.profiles.indices.contains(first.contour) {
            let profile = active.profiles[first.contour]
            let samples = profile.splineSamples(edge: first.edge, steps: 32)
            let full = profile.splineFullPoints(first.edge)
            let knot = active.splinePoint.flatMap { full.indices.contains($0) ? full[$0] : nil }
            let fallback: SketchUV? = samples.isEmpty ? nil : samples[samples.count / 2]
            let base = active.canvasAnchor(canvasSize, point: knot ?? fallback)
            let pos = floatingBarPosition(anchor: CGPoint(x: base.x, y: base.y - 18), width: 100, in: canvasSize)
            Menu {
                Section(AppText.text("Drawing mode")) {
                    splineModeButtons()
                }
                Section(AppText.text("Convert selected spline")) {
                    Button(AppText.text("Convert to fit spline")) { convertSelectedSplines(to: .fit) }
                    Button(AppText.text("Convert to control spline")) { convertSelectedSplines(to: .control) }
                }
            } label: {
                modelIcon(splineModeKind.symbol, active: true)
            }
            .buttonStyle(.plain)
            .menuIndicator(.hidden)
            .accessibilityLabel(AppText.text("Spline mode"))
            .position(pos)
        }
    }

    var statusText: String? {
        if profileEdit != nil { return nil }
        if sketchPlaneMode {
            if let index = hoveredSketchPlane {
                return AppText.text("Tap on the ") + ["XY", "XZ", "YZ"][index] + AppText.text(" plane to sketch")
            }
            if hoveredSketchFace {
                return AppText.text("Tap a body plane to sketch")
            }
            if let failure { return failure }
            return AppText.text("Choose a sketch plane · hover to preview, then tap a base or body plane with a finger or Pencil")
        }
        if pairMode {
            if let failure { return failure }
            if pairTool == .sweep {
                if pairPicks.isEmpty { return AppText.text("Sweep · select a closed profile without holes") }
                if pairPicks.count == 1 { return AppText.text("Sweep · select a path edge from another sketch") }
                return pairBusy ? AppText.text("Sweep · previewing") : AppText.text("Sweep · select a new path to replace it, or tap the checkmark to confirm")
            }
            if pairPicks.isEmpty { return AppText.text("Loft · pick two closed profiles in order with Apple Pencil") }
            if pairPicks.count == 1 { return AppText.text("Loft · pick the second closed profile; tap a selected profile to deselect") }
            if pairBusy { return AppText.text("Loft · generating preview") }
            if pairPreview == nil { return AppText.text("Loft · adjust the profiles and wait for a valid preview") }
            return AppText.text("Loft preview · confirm beside the handles, or pick another profile to replace the second")
        }
        if let failure { return failure }
        if recoveryFailed { return FileText.autoRetry.text }
        if edit?.op == .align && edit?.data.isEmpty == true { return AppText.text("Align · pick the target face on another body with Pencil") }
        if edit?.tilted == true { return AppText.text("Azimuth from X axis, inclination from Z axis · drag N to adjust distance") }
        if inlineDistance { return nil }
        if edit?.op == .move {
            if pointMove { return nil }
            return AppText.text("Drag the axis end with Apple Pencil, or enter X, Y, Z displacement (mm)")
        }
        if !message.isEmpty { return message }
        if let active = draft, edit == nil {
            if sketchInspect3D {
                return AppText.text("3D sketch review · one finger rotates, two fingers pan and zoom · tap “Front view of sketch” or a view cube face to return")
            }
            if active.paused {
                if selectedRegion != nil { return AppText.text("Closed region selected · choose Extrude/Form, or “Continue” to return to the sketch") }
                return AppText.text("Exited sketch · select a closed region, then choose Extrude/Cut; “Continue” returns to the sketch")
            }
            if let primitive { return active.hint.isEmpty ? primitive.hint : active.hint }
            if splineTool {
                if let selected = active.selectedSplineEdges.first,
                   let mode = active.profiles[selected.contour].splineMode(edge: selected.edge) {
                    let name = mode == .fit ? AppText.text("Fit spline") : AppText.text("Control spline")
                    let editable = mode == .fit ? AppText.text("Interpolation points or handles") : AppText.text("Control point")
                    return AppText.format("Selected %@ · drag endpoints or %@ to adjust · press and hold a curve to insert a point · tap empty space to continue", name, editable)
                }
                let action = splineModeKind == .fit ? AppText.text("Fit · draw a curve through fit points") : AppText.text("Control · draw a control polyline segment by section")
                return AppText.format("%@ · lift Pencil to apply · continue from an endpoint, start on empty space to create, tap a curve to edit", action)
            }
            return active.hint.isEmpty
                ? AppText.text("Draw and pick with Apple Pencil · tap empty space to clear selection · “Finish sketch” enters 3D · one finger rotates, two fingers pan and zoom")
                : active.hint
        }
        if pulling { return AppText.text("Drag a face to push/pull · lift Pencil to enter an exact distance") }
        if let sketch = regionSketch {
            if edit?.sketchId == sketch.id && !showExtrudeArrow { return nil }
            if edit?.sketchId == sketch.id {
                return AppText.text("Drag along the blue arrow with Apple Pencil to adjust distance")
            }
            return AppText.format("Sketch region “%@” selected · tap the nearby floating icon to form, or tap empty space to clear selection", sketch.name)
        }
        if regionSketchID != nil, draft == nil, edit == nil {
            return AppText.text("Exited sketch · select a closed sketch region in 3D, then choose Extrude/Form")
        }
        if let pending = pendingEdgeTool {
            return (pending == .fillet ? AppText.text("Fillet") : AppText.text("Chamfer")) + AppText.text(" tool · select edges (multi-select supported), then use the floating icon on the edge to confirm or cancel")
        }
        if free, draft == nil, edit == nil, viewportState.mesh == nil {
            return empty ? nil : AppText.text("Body hidden · show it in “Objects”")
        }
        return nil
    }

    var saveStatus: String {
        if saving { return FileText.saving.text }
        if recoveryFailed { return FileText.autoFailed.text }
        if empty && !hasUnpersistedDraft { return "" }
        if file != nil && !dirty && !lastSaveFailed { return FileText.saved.text }
        if let recoveryRevision, recoveryRevision == committed.revision, !empty {
            return FileText.autoSaved.text
        }
        return FileText.unsaved.text
    }

    var versionDisplay: String {
        let info = Bundle.main.infoDictionary
        let short = info?["CFBundleShortVersionString"] as? String ?? "0.0.1"
        let build = info?["CFBundleVersion"] as? String ?? "1"
        return "Rad3D Beta \(short) (\(build))"
    }

    /// Target identity of a ModelEdit, excluding numeric values edited by the
    /// calculator so live parameter previews never close the open pad.
    func modelEditTargetKey(_ e: ModelEdit?) -> String? {
        guard let e else { return nil }
        let dataKey = e.data.map { String(format: "%.4f", $0) }.joined(separator: ",")
        return [String(e.op.rawValue), String(e.body), String(e.face), String(e.plane),
                String(e.profile), String(e.axis), String(e.sketchId), String(e.contour),
                String(e.sketchIdB), String(e.profileA), String(e.profileB),
                e.tilted ? "1" : "0", e.independent ? "1" : "0", dataKey].joined(separator: "|")
    }

    var headerDetail: String {
        if !free && !shown.dimensions.isEmpty { return shown.dimensions }
        if let active = draft, edit == nil {
            return FileText.plane.format(active.name, active.planeLabel)
        }
        if committed.bodies.isEmpty && committed.sketches.isEmpty { return FileText.blank.text }
        let bodyCount = committed.bodies.filter { $0.amount != 0 }.count
        return FileText.summary.format(bodyCount, committed.sketches.count)
    }

    var entitySummaryBar: some View {
        HStack(spacing: 10) {
            if busy {
                ProgressView()
                    .controlSize(.mini)
            }
            Text(headerDetail)
                .font(.caption.weight(.medium))
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
                .lineLimit(1)
            Text("·")
                .font(.caption)
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
            Text(AppText.format("Volume %@ mm³", shown.volume.formatted(.number.precision(.fractionLength(digits)))))
                .font(.caption.weight(.semibold))
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                .monospacedDigit()
                .lineLimit(1)
            if preview != nil || pairPreview != nil {
                Text(AppText.text("Preview · not committed"))
                    .font(.caption.weight(.medium))
                    .foregroundStyle(Color(uiColor: SketchStyle.Geometry.selected))
                    .lineLimit(1)
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 7)
        .background(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                .overlay(
                    RoundedRectangle(cornerRadius: 12, style: .continuous)
                        .stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8)
                )
        )
    }

    func selectionTools(_ scene: SceneMesh) -> some View {
        let measurement = scene.measurement(selection, digits: digits)
        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                if let pending = pendingEdgeTool {
                    Text(pending == .fillet ? AppText.text("Fillet · select edges") : AppText.text("Chamfer · select edges"))
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(Color(uiColor: SketchStyle.Geometry.selected))
                }
                if !selection.ids.isEmpty {
                    Text(AppText.format("%ld %@ selected", selection.ids.count, selection.kind.label))
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                    Text(selection.ids.prefix(3).map { AppText.format("Body %@·%@%@", String($0.x), selection.kind.label, String($0.y)) }
                        .joined(separator: AppText.text(", ")) + (selection.ids.count > 3 ? "…" : ""))
                        .font(.caption)
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
                        .lineLimit(1)
                        .truncationMode(.tail)
                }
                Spacer(minLength: 6)
                if !selection.ids.isEmpty {
                    Menu(AppText.format("Precision: %ld digits", digits)) {
                        ForEach(2...4, id: \.self) { d in
                            Button(AppText.format("%ld decimal places", d)) { digits = d }
                        }
                    }
                    .font(.caption)
                    .fixedSize()
                }
                if !selection.ids.isEmpty {
                    Button(AppText.text("Clear")) { clearSelectionAndResidualModes(clearEdgeTool: true) }
                        .controlSize(.mini)
                        .fixedSize()
                }
            }
            if !measurement.isEmpty {
                Text(measurement)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                    .monospacedDigit()
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 8)
        .frame(maxWidth: 460, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                .overlay(
                    RoundedRectangle(cornerRadius: 12, style: .continuous)
                        .stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8)
                )
        )
        .buttonStyle(.bordered)
    }

    var dependencySummary: (nodes: Int, edges: Int, broken: Int, needsRebuild: Bool, detached: Bool, failedID: Int?)? {
        guard let text = dependencyJSON, let data = text.data(using: .utf8),
              let object = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any],
              let nodes = object["nodes"] as? [[String: Any]],
              let edges = object["edges"] as? [[String: Any]] else { return nil }
        let failures = nodes.filter { ($0["broken"] as? Bool) == true }
        return (nodes.count, edges.count, failures.count,
                (object["needsRebuild"] as? Bool) == true,
                (object["detached"] as? Bool) == true, failures.first?["id"] as? Int)
    }

    var dependencyImpactQuery: String {
        guard selection.kind == .body, selection.ids.count == 1,
              let body = selection.ids.first else { return "" }
        return "body:\(body.x)"
    }

    var objectTooltip: some View {
        let historySource = editor.origin
        let features = committed.items.filter { $0.feature != 0 }
        let maxScrollHeight = min(480, max(200, canvasSize.height - SketchStyle.Chrome.topBarClearance - 110))
        let panelWidth = min(360, max(280, canvasSize.width - 24))
        let primaryInk = Color(uiColor: SketchStyle.Chrome.railIdleForeground)
        let secondaryInk = Color(uiColor: SketchStyle.Chrome.railDetailForeground)
        let rowFill = Color(uiColor: SketchStyle.Chrome.railIdleForeground).opacity(0.07)
        let content = VStack(alignment: .leading, spacing: 10) {
            VStack(alignment: .leading, spacing: 4) {
                Text(AppText.text("Dependencies"))
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if let summary = dependencySummary {
                    Text(AppText.format("%ld nodes · %ld links · %ld failed",
                                        summary.nodes, summary.edges, summary.broken))
                        .font(.caption)
                        .foregroundStyle(primaryInk)
                    if let id = summary.failedID {
                        Label(AppText.format("Feature #%@ failed to rebuild. The model shows the last valid shape. Repair the feature or open a working copy before saving or exporting.", String(id)),
                              systemImage: "exclamationmark.triangle")
                            .font(.caption)
                            .foregroundStyle(primaryInk)
                            .fixedSize(horizontal: false, vertical: true)
                            .accessibilityIdentifier("workspace.failedFeature")
                        ForEach(repairInputs.filter { committed.mesh != nil && $0.feature == id && !$0.eligible.isEmpty }) { input in
                            Button {
                                beginRepair(input)
                            } label: {
                                Label(AppText.format("Reselect input %ld", input.slot + 1),
                                      systemImage: "scope")
                            }
                            .disabled(busy || saving || draft != nil || edit != nil)
                        }
                    }
                    if let affected = affectedFeaturesText {
                        Text(AppText.format("Downstream features: %@",
                                            affected == "[]" ? AppText.text("None") : affected))
                            .font(.caption2)
                            .foregroundStyle(secondaryInk)
                    }
                    if summary.needsRebuild {
                        Text(AppText.text("Sketch changes are waiting to be rebuilt"))
                            .font(.caption2)
                            .foregroundStyle(secondaryInk)
                    }
                    if summary.detached {
                        Text(AppText.text("History is detached"))
                            .font(.caption2)
                            .foregroundStyle(secondaryInk)
                    }
                } else {
                    Text(AppText.text("Loading dependencies…"))
                        .font(.caption2)
                        .foregroundStyle(secondaryInk)
                }
            }
            Divider()
            VStack(alignment: .leading, spacing: 6) {
                Text(AppText.text("Sketch objects"))
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if committed.sketches.isEmpty {
                    Text(AppText.text("No sketch objects yet"))
                        .font(.caption)
                        .foregroundStyle(secondaryInk)
                }
                ForEach(committed.sketches) { snapshot in
                    VStack(alignment: .leading, spacing: 4) {
                        HStack(spacing: 8) {
                            Button { toggleSketchVisibility(snapshot) } label: {
                                Image(systemName: snapshot.visible ? "square.dashed" : "eye.slash")
                                    .foregroundStyle(snapshot.visible ? Color.accentColor : secondaryInk)
                                    .frame(width: 24, height: 24)
                                    .contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel(snapshot.visible ? AppText.text("Hide sketch") : AppText.text("Show sketch"))
                            .accessibilityValue(snapshot.name)
                            VStack(alignment: .leading, spacing: 2) {
                                Text(snapshot.name)
                                    .font(.subheadline.weight(.semibold))
                                    .foregroundStyle(primaryInk)
                                    .lineLimit(1)
                                Text(AppText.format("%@ · %ld profiles · %ld constraints", sketchPlaneLabel(snapshot), snapshot.profiles.count, snapshot.constraints.count) +
                                     (snapshot.feature > 0 ? AppText.text(" · Modeled") : ""))
                                    .font(.caption2)
                                    .foregroundStyle(secondaryInk)
                                    .fixedSize(horizontal: false, vertical: true)
                            }
                            Spacer(minLength: 4)
                            Button(AppText.text("Edit")) { editSketch(snapshot) }
                                .buttonStyle(.borderedProminent)
                                .controlSize(.mini)
                                .disabled(edit != nil)
                            Menu {
                                Button(snapshot.visible ? AppText.text("Hide") : AppText.text("Show")) { toggleSketchVisibility(snapshot) }
                                Button(AppText.text("Copy as standalone sketch")) { copySketch(snapshot) }
                                Button(AppText.text("Rename…")) { beginRename(snapshot) }
                                Button(AppText.text("Delete sketch"), role: .destructive) { deleteSketch(snapshot) }
                                    .disabled(snapshot.feature != 0)
                            } label: {
                                Image(systemName: "ellipsis.circle")
                                    .font(.body)
                                    .foregroundStyle(primaryInk)
                                    .frame(width: 28, height: 28)
                                    .contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel(AppText.text("More actions"))
                            .accessibilityValue(snapshot.name)
                        }
                        if snapshot.feature > 0 {
                            Text(AppText.text("This sketch is referenced by its extrude/cut features. Edit it independently and rebuild the body."))
                                .font(.caption2)
                                .foregroundStyle(secondaryInk)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                    }
                    .padding(.horizontal, 8)
                    .padding(.vertical, 6)
                    .background(rowFill, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
                }
                Button {
                    showLibrary = false
                    newSketch(plane: 0)
                } label: {
                    Label(AppText.text("New XY sketch"), systemImage: "plus.square.on.square")
                        .font(.subheadline)
                }
                .buttonStyle(.borderless)
                .disabled(!free || busy || saving || pulling || edit != nil)
                .padding(.top, 2)
            }

            Divider()

            VStack(alignment: .leading, spacing: 6) {
                Text(AppText.text("Body"))
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if committed.bodies.isEmpty {
                    Text(AppText.text("No bodies yet"))
                        .font(.caption)
                        .foregroundStyle(secondaryInk)
                }
                ForEach(committed.bodies) { item in
                    HStack(spacing: 8) {
                        Text(AppText.format("Body %ld", Int(item.body)))
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(primaryInk)
                        if item.body == currentBody {
                            Text(AppText.text("Current"))
                                .font(.caption2.weight(.semibold))
                                .foregroundStyle(Color.accentColor)
                        }
                        if item.amount == 0 {
                            Text(AppText.text("Hidden"))
                                .font(.caption2)
                                .foregroundStyle(secondaryInk)
                        }
                        Spacer(minLength: 4)
                        Button(AppText.text("Make current")) {
                            selection.multiple = false
                            selection.ids = []
                            target = item.body
                        }
                        .buttonStyle(.bordered)
                        .controlSize(.mini)
                        Button { runModel(ModelEdit(op: .visibility, body: item.body)) } label: {
                            Image(systemName: item.amount == 0 ? "eye.slash" : "eye")
                                .frame(width: 28, height: 28)
                                .contentShape(Rectangle())
                        }
                        .buttonStyle(.borderless)
                        .accessibilityLabel(item.amount == 0 ? AppText.text("Show body") : AppText.text("Hide body"))
                        .accessibilityValue(AppText.format("Body %ld", Int(item.body)))
                    }
                    .padding(.horizontal, 8)
                    .padding(.vertical, 6)
                    .background(rowFill, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
                }
            }

            Divider()

            VStack(alignment: .leading, spacing: 6) {
                Text(AppText.text("Feature history · tap to edit"))
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if features.isEmpty {
                    Text(AppText.text("No modeling features yet"))
                        .font(.caption)
                        .foregroundStyle(secondaryInk)
                }
                ForEach(features) { item in
                    if let op = item.operation {
                        let editable = HistoryTool.feature(item) != nil
                        Button {
                            editFeature(item, from: historySource)
                        } label: {
                            HStack {
                                Text("\(item.feature)  \(op.label)")
                                    .font(.subheadline)
                                    .foregroundStyle(editable ? primaryInk : secondaryInk)
                                Spacer()
                                if editable {
                                    Text(item.amount.formatted(.number.precision(.fractionLength(0...3))))
                                        .font(.subheadline)
                                        .foregroundStyle(primaryInk)
                                        .monospacedDigit()
                                    Image(systemName: "chevron.right")
                                        .font(.caption2)
                                        .foregroundStyle(secondaryInk)
                                }
                            }
                            .padding(.horizontal, 8)
                            .padding(.vertical, 6)
                            .background(rowFill, in: RoundedRectangle(cornerRadius: 8, style: .continuous))
                        }
                        .buttonStyle(.plain)
                        .disabled(!editable)
                    }
                }
            }

        }
        return VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 8) {
                Text(AppText.text("Objects and history"))
                    .font(.headline)
                    .foregroundStyle(primaryInk)
                Spacer()
                Button {
                    showLibrary = false
                    newSketch(plane: 0)
                } label: {
                    Image(systemName: "plus")
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(primaryInk)
                        .frame(width: 28, height: 28)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .disabled(!free || busy || saving || pulling || edit != nil)
                .accessibilityLabel(AppText.text("New sketch"))
                Button(AppText.text("Done")) { showLibrary = false }
                    .font(.subheadline.weight(.medium))
            }
            if let failure {
                Text(failure)
                    .font(.caption)
                    .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
            }
            Divider()
            ScrollView(.vertical, showsIndicators: true) {
                content
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .topLeading)
                    .onGeometryChange(for: CGFloat.self) { $0.size.height } action: {
                        objectTooltipContentHeight = $0
                    }
            }
            .frame(height: objectTooltipContentHeight > 0 ? min(objectTooltipContentHeight, maxScrollHeight) : maxScrollHeight,
                   alignment: .top)
            .onDisappear { objectTooltipContentHeight = 0 }
        }
        .padding(14)
        .frame(width: panelWidth)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("workspace.objectTooltip")
        .task(id: committed.id) {
            let source = session, stateID = committed.id
            repairInputs = []
            dependencyJSON = nil
            let graph = try? await source.dependenciesJSON()
            guard !Task.isCancelled, source === session, stateID == committed.id else { return }
            dependencyJSON = graph
            if dependencySummary?.failedID != nil {
                let inputs = try? await source.repairInputs()
                guard !Task.isCancelled, source === session, stateID == committed.id else { return }
                repairInputs = inputs ?? []
            }
        }
        .task(id: committed.id.uuidString + dependencyImpactQuery) {
            affectedFeaturesText = nil
            let query = dependencyImpactQuery
            let source = session, stateID = committed.id
            guard query.hasPrefix("body:"), let id = Int(query.dropFirst(5)) else { return }
            let affected = try? await source.affectedFeaturesJSON(kind: 1, id: id)
            guard !Task.isCancelled, source === session, stateID == committed.id,
                  query == dependencyImpactQuery else { return }
            affectedFeaturesText = affected
        }
    }

    func sketchPlaneLabel(_ snapshot: SketchSnapshot) -> String {
        ["XY", "XZ", "YZ", AppText.text("Face")][Int(Draft.inferPlaneIndex(snapshot.plane))]
    }

    var sketchOverlayOpen: Bool {
        profileEdit != nil || canvasToolsOpen || dimensionPrompt || shapeField != nil
    }

    var canvasToolsOpen: Bool {
        showConstraintList || numericShapePrompt || palette
    }

    func dismissCanvasTools() {
        exitSketch3DInspection()
        resetModelPreviewState(clearPair: false)
        shapeField = nil
        if primitive != nil { draft?.hint = "" }
        primitive = nil
        projectionEdges = []
        showLibrary = false
        showConstraintList = false
        numericShapePrompt = false
        palette = false
        splineTool = false
        closeProfileEdit()
        closeDimension()
    }

    func shapePad(_ active:Draft) -> some View {
        GeometryReader { geo in
            let origin = active.canvasAnchor(geo.size)
            let number = Double(enteringHeight ? numericShapeY : numericShapeX) ?? 0
            let valid = number.isFinite && number > 0.001
            Circle().stroke(Color(uiColor:SketchStyle.Line.helper),lineWidth:SketchStyle.Point.activeRingWidth).frame(width:2*SketchStyle.Point.activeRadius,height:2*SketchStyle.Point.activeRadius).position(origin).allowsHitTesting(false)
            DimensionPad(title:numericCircle ? AppText.text("Circle diameter") : enteringHeight ? AppText.text("Rectangle height") : AppText.text("Rectangle width"),
                         unit:"mm",text:enteringHeight ? $numericShapeY : $numericShapeX,
                         error:valid ? nil : AppText.text("Size must be greater than 0.001 mm"),
                         cancel:{ numericShapePrompt = false },
                         accept:{
                guard valid else { return }
                if numericCircle || enteringHeight { insertNumericShape() }
                else { enteringHeight = true }
            }, canAccept:valid, rule:.positive).id(enteringHeight).position(DimensionPad.position(origin,in:geo.size))
        }
    }

    @ViewBuilder var canvasTooltip: some View {
        if showConstraintList {
            constraintTooltip
        } else if palette {
            HStack {
                if let active = draft {
                    if active.ready { Button(AppText.text("Extrude")) { palette = false; begin(.extrude) } }
                    if active.dimensionTarget != nil { Button(AppText.text("Size")) { palette = false; askDimension() } }
                } else {
                    Button(AppText.text("Reset view")) { palette = false; camera = Camera() }
                }
                Button(AppText.text("Clear selection")) {
                    draft?.picks.removeAll()
                    clearSelectionAndResidualModes(clearEdgeTool: true)
                }
                Button(AppText.text("Close")) { palette = false }
            }.padding()
        }
    }

    var constraintTooltip: some View {
        VStack {
            HStack {
                Text(AppText.text("Constraint settings")).bold()
                Spacer()
                Button(AppText.text("Done")) { showConstraintList = false }
            }
            ScrollView {
                LazyVStack(spacing:12) {
                    if let active = draft {
                        Toggle(AppText.text("Add horizontal and vertical constraints automatically"), isOn:Binding(get:{ draft?.automaticRelations ?? true }, set:{ draft?.automaticRelations = $0 }))
                        Toggle(AppText.text("Show constraint markers"),isOn:Binding(get:{ draft?.showRelations ?? true },set:{ draft?.showRelations = $0 }))
                        Text(AppText.text("Midpoint needs a point and a line. Symmetry needs a line segment first, then the symmetry axis.")).font(.caption).foregroundStyle(.secondary)
                        Text(AppText.text("Green means the shape is fully defined (it can still translate as a whole); no fixed origin is available yet.")).font(.caption).foregroundStyle(.secondary)
                        if active.analysisFailed == true || active.overConstrained == true || active.definitionState == .error {
                            Text(constraintConflictSummary(active))
                                .font(.caption)
                                .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                        }
                        if let failure {
                            Text(AppText.text("Core constraint diagnostics: ") + failure)
                                .font(.caption)
                                .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                        }
                        Divider()
                        if active.constraints.isEmpty { Text(AppText.text("No constraints yet")).foregroundStyle(.secondary) }
                        let violatedIDs = constraintViolationIDs(active)
                        ForEach(active.constraints) { constraint in
                            let isViolated = violatedIDs.contains(constraint.id)
                            HStack {
                                Text(constraint.kind.symbol).font(.title3).frame(width: 30)
                                VStack(alignment: .leading) {
                                    Text(constraint.kind.label + " #\(constraint.id)").font(.headline)
                                    Text(constraintDetail(constraint, draft: active))
                                        .font(.caption).foregroundStyle(.secondary)
                                    if isViolated {
                                        Text(AppText.text("Conflict · core reports unsatisfied or involved constraints"))
                                            .font(.caption2.weight(.semibold))
                                            .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                                    }
                                }
                                Spacer()
                                if constraint.kind == .length || constraint.kind == .radius {
                                    Button {
                                        showConstraintList = false
                                        presentDimension(contour:constraint.contour, edge:constraint.edge)
                                    } label: { Image(systemName:"pencil").frame(width: 28, height: 28).contentShape(Rectangle()) }
                                    .buttonStyle(.plain)
                                    .accessibilityLabel(AppText.text("Edit dimension"))
                                }
                                Button { removeConstraint(constraint) } label: {
                                    Image(systemName: "minus.circle")
                                        .frame(width: 32, height: 32)
                                        .contentShape(Rectangle())
                                }
                                .buttonStyle(.plain)
                                .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                                .disabled(busy || active.id == 0)
                                .accessibilityLabel(isViolated
                                    ? AppText.format("Delete conflicting %@ constraint #%ld", constraint.kind.label, Int(constraint.id))
                                    : AppText.format("Delete %@ constraint #%ld", constraint.kind.label, Int(constraint.id)))
                            }
                            .padding(.horizontal, 6).padding(.vertical, 4)
                            .background(isViolated
                                ? Color(uiColor: SketchStyle.Geometry.error).opacity(0.14)
                                : Color.clear,
                                in: RoundedRectangle(cornerRadius: 8))
                            .accessibilityElement(children: .contain)
                            .accessibilityValue(isViolated ? AppText.text("Conflicting constraint") : "")
                        }
                    } else {
                        Text(AppText.text("No active sketch")).foregroundStyle(.secondary)
                    }
                }
            }
            .frame(maxHeight:min(320,canvasSize.height * 0.45))
        }.padding().frame(width:310)
    }

    func constraintConflictSummary(_ active: Draft) -> String {
        let violated = active.violated ?? []
        let ids = violated.map { "#\($0)" }.joined(separator: ", ")
        if active.analysisFailed == true {
            let all = active.constraints.map { "#\($0.id)" }.joined(separator: ", ")
            return AppText.format("Constraint analysis failed. The core could not finish solving constraints. Current constraints: %@. Remove recently added constraints one by one to recover.", all)
        }
        if !ids.isEmpty {
            return AppText.format("Constraint conflict. The core identified conflicting or involved constraints: %@. Remove the matching rows and try again.", ids)
        }
        return AppText.text("Over-constrained or redundant constraints. The core did not identify which constraints violate the residual. Remove recently added constraints and try again.")
    }

    func constraintViolationIDs(_ active: Draft) -> Set<Int32> {
        Set((active.violated ?? []).compactMap { Int32(exactly: $0) })
    }

    func constraintDetail(_ c: SketchConstraint, draft: Draft) -> String {
        func value() -> String { Self.numberText(c.value) + " mm" }
        switch c.kind {
        case .length, .radius: return AppText.format("Dimension %@", value())
        case .angle: return AppText.format("Angle %@°", Self.numberText(c.value))
        case .horizontal, .vertical: return AppText.format("Profile %ld · Edge %ld", c.contour + 1, c.edge + 1)
        case .midpoint: return AppText.text("Line midpoint coincides with the selected point")
        case .symmetry: return AppText.text("Both ends of the first line segment are symmetric about the second line")
        case .coincident: return AppText.format("Point(%ld,%ld) ↔ Point(%ld,%ld)", c.contour + 1, c.vertex + 1, c.contourB + 1, c.vertexB + 1)
        case .concentric: return AppText.format("Profile %ld ↔ Profile %ld", c.contour + 1, c.contourB + 1)
        case .tangent: return AppText.format("Profile %ld ↔ Profile %ld", c.contour + 1, c.contourB + 1)
        case .parallel, .perpendicular, .equalLength:
            return AppText.format("Profile %ld · Edge %ld ↔ Profile %ld · Edge %ld", c.contour + 1, c.edge + 1, c.contourB + 1, c.edgeB + 1)
        }
    }

    func selectView(_ direction: Direction) {
        camera.yaw = direction.camera.yaw
        camera.tilt = direction.camera.tilt
        camera.offset = .zero
    }

    func sketchViewRealignButton(_ active: Draft) -> some View {
        let angle = Double(active.normalizedViewRotation) * 180 / .pi
        let inspecting3D = sketchInspect3D
        return Button { resetSketchToPlanarView() } label: {
            HStack(spacing: 5) {
                Image(systemName: inspecting3D ? "viewfinder" : "arrow.counterclockwise")
                Text(AppText.text("Front view of sketch"))
                if !inspecting3D {
                    Text(abs(angle).formatted(.number.precision(.fractionLength(0...1))) + "°")
                        .monospacedDigit()
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
                }
            }
            .font(.footnote.weight(.semibold))
            .foregroundStyle(Color(uiColor: inspecting3D
                                   ? SketchStyle.FloatingBadge.activeForeground
                                   : SketchStyle.Chrome.railIdleForeground))
            .padding(.horizontal, 12).padding(.vertical, 8)
            .background(
                Capsule()
                    .fill(Color(uiColor: inspecting3D
                                ? SketchStyle.FloatingBadge.activeBackground
                                : SketchStyle.Chrome.railBackground))
                    .overlay(
                        Capsule().stroke(
                            Color(uiColor: inspecting3D
                                  ? SketchStyle.FloatingBadge.stroke.withAlphaComponent(SketchStyle.FloatingBadge.strokeAlpha)
                                  : SketchStyle.Chrome.railStroke),
                            lineWidth: SketchStyle.FloatingBadge.strokeWidth
                        )
                    )
            )
        }
        .buttonStyle(.plain)
        .accessibilityLabel(AppText.text("Front view of sketch"))
        .accessibilityIdentifier("sketch.lookAt")
        .accessibilityValue(inspecting3D ? AppText.text("Viewing in 3D") : (abs(angle) < 1 ? AppText.text("Less than 1°") : AppText.format("%ld°", Int(abs(angle).rounded()))))
    }

    func resetSketchViewRotation() {
        guard var updated = draft else { return }
        updated.realignView()
        draft = updated
        if var stable = lastStableDraft {
            stable.realignView()
            lastStableDraft = stable
        }
    }

    func resetSketchToPlanarView() {
        exitSketch3DInspection()
        resetSketchViewRotation()
    }

}
#endif
