import SwiftUI
import simd
import UIKit

#if !UI_PREVIEW
extension ContentView {
    // MARK: Tool rails

    @ViewBuilder var sketchPlaneButtons: some View {
        if selection.kind == .face, let id = selection.ids.last, isPlanarFace(id) {
            Button("在所选面上绘制") { startFace(id) }
        }
        if !committed.bodies.isEmpty {
            Button("选择实体平面…") {
                completeSketch()
                hoveredSketchPlane = nil
                hoveredSketchFace = false
                sketchPlaneMode = true
            }
        }
        ForEach(0..<3, id: \.self) { i in
            Button(["XY 顶面", "XZ 前面", "YZ 侧面"][i]) { newSketch(plane: Int32(i)) }
        }
    }

    func closeProfileEdit() {
        profileEdit = nil
        validatedEdit = nil
        profilePreview = nil
        profileError = nil
    }

    func profilePanel(_ input: ProfileEdit, _ active: Draft) -> some View {
        ProfileHandleControls(input: Binding(get:{ profileEdit ?? input }, set:{ profileEdit = $0 }),
                         draft:active, message:profileError, ready:validatedEdit == input && !busy,
                         detach: {
                             guard let p = input.pattern, !busy else { return }
                             closeProfileEdit()
                             editActiveSketch(SketchCommand(action:"unlinkPattern",id:active.id,patternId:p.id),
                                              hint:"已解除关联并保留所有实例")
                         }, cancel:closeProfileEdit) {
            guard validatedEdit == input, let command = input.command(active) else { return }
            closeProfileEdit()
            editActiveSketch(command, hint:input.tool.title + "完成", clearPicks:input.tool != .translate || input.copyOriginal)
        }
        .onChange(of:committed.revision) { _ in closeProfileEdit() }
        .task(id:input) {
            guard !Task.isCancelled else { return }
            validatedEdit = nil
            profileError = nil
            guard let command = input.command(active) else {
                profilePreview = nil
                if input.tool == .mirror && input.value.isEmpty { profileError = "请点选草图直线作为镜像轴或输入角度" }
                else if input.tool != .trim && input.tool != .translate { profileError = "请输入有效数值" }
                return
            }
            do {
                let baseRevision = committed.revision
                let result = try await session.applySketch(command, previewOnly:true, baseRevision:baseRevision)
                guard !Task.isCancelled, profileEdit == input, committed.revision == baseRevision,
                      let preview = result.sketches.first(where:{ $0.id == active.id }) else { return }
                profilePreview = preview
                validatedEdit = input
            } catch { if !Task.isCancelled && profileEdit == input { profilePreview = nil; profileError = error.localizedDescription } }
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
        case .linearPattern: return "线阵"
        case .circularPattern: return "环阵"
        case .translate: return "平移"
        case .trim: return "修剪"
        case .offset: return "偏移"
        case .rotate: return "旋转"
        case .mirror: return "镜像"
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
            guard !projectionEdges.isEmpty else { failure = "当前平面没有可投影的实体边"; return }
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
            ToolRailItem(title: "线弧", systemImage: "scribble.variable",
                         active: !sketchOverlayOpen && !splineTool && primitive == nil)
        }.accessibilityLabel("直线、圆弧和圆").disabled(busy)
        variant("样条",splineModeKind.symbol,splineModeKind.title,label:"样条曲线",active:splineTool) { splineModeButtons() }.disabled(busy)
        primitiveButton(.point, "点", "smallcircle.filled.circle")
        variant("矩形","rectangle",numericShapePrompt && !numericCircle ? "输入宽高" : rectangleMode == .centerRectangle ? "中心" :
                rectangleMode == .threeRectangle ? "三点" : "对角线",label:"长方形",active:primitive == rectangleMode || (numericShapePrompt && !numericCircle)) {
            Button("对角线") { activatePrimitive(.rectangle) }
            Button("中心") { activatePrimitive(.centerRectangle) }
            Button("三点") { activatePrimitive(.threeRectangle) }
            Button("输入宽高") { startNumericShape(circle:false) }
        }.disabled(busy)
        variant("圆","circle.circle",numericShapePrompt && numericCircle ? "输入直径" : circleMode == .threeCircle ? "三点" : "圆心",
                active:primitive == circleMode || (numericShapePrompt && numericCircle)) {
            Button("圆心和半径") { activatePrimitive(.circle) }
            Button("三点圆") { activatePrimitive(.threeCircle) }
            Button("输入直径") { startNumericShape(circle:true) }
        }.disabled(busy)
        variant("椭圆","oval",ellipseMode == .threeEllipse ? "三点" : "中心",active:primitive == ellipseMode) {
            Button("中心和包围框") { activatePrimitive(.ellipse) }
            Button("三点 · 中心、长轴、短轴") { activatePrimitive(.threeEllipse) }
        }.disabled(busy)
        let polygon = SketchPrimitive.polygon(polygonSides,incircle:polygonInner)
        variant("多角","pentagon",(polygonInner ? "内切圆" : "外接圆")+" · \(polygonSides) 边",label:"多边形",active:primitive == polygon) {
            ForEach([false,true],id:\.self) { inner in
                Section(inner ? "内切圆" : "外接圆") {
                    ForEach(SketchPrimitive.polygonCounts,id:\.self) { n in
                        Button("正\(n)边形") { activatePrimitive(.polygon(n,incircle:inner)) }
                    }
                }
            }
        }.disabled(busy)
        variant("槽","capsule",slotMode == .arcSlot ? "圆弧槽" : "中心到中心",active:primitive == slotMode) {
            Button("直槽 · 中心到中心") { activatePrimitive(.slot) }
            Button("圆弧槽") { activatePrimitive(.arcSlot) }
        }.disabled(busy)
        primitiveButton(.project, "投影", ToolIcon.project.rawValue).disabled(committed.mesh == nil)
    }

    @ViewBuilder func sketchEdits(_ active: Draft) -> some View {
        sketchAction(.trim,"scissors",active)
        sketchAction(.offset,ToolIcon.offset.rawValue,active)
        primitiveButton(.extend, "延伸", "arrow.right.to.line").disabled(active.isEmpty)
        primitiveButton(.fillet, "圆角", ToolIcon.fillet.rawValue).disabled(active.isEmpty)
        sketchAction(.translate,"arrow.up.and.down.and.arrow.left.and.right",active)
        sketchAction(.rotate,"rotate.right",active)
        sketchAction(.mirror,"arrow.left.and.right",active)
        variant("阵列", (patternMode == .circularPattern ? ToolIcon.arrayCircular : .arrayLinear).rawValue,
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
        return SketchToolRow(title: on ? "普通" : "构造", systemImage: "square.dashed", active: on) {
            toggleConstruction(active)
        }.disabled(busy || dimensionPrompt || active.id == 0 || targets.isEmpty)
            .accessibilityLabel(on ? "普通线" : "构造线")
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
        editActiveSketch(command, hint: makeConstruction ? "已设为构造线 · 仅作参考，不参与成型" : "已设为普通几何", clearPicks: false)
    }

    @ViewBuilder func patternChoices(_ active: Draft) -> some View {
        ForEach([ProfileTool.linearPattern,.circularPattern],id:\.rawValue) { tool in
            Button(tool.title) {
                patternMode = tool
                activateSketchTool(ProfileEdit(tool))
            }
        }
        ForEach(active.selectedPatterns) { pattern in
            Button("重编辑阵列 #\(pattern.id)") {
                let next = ProfileEdit(pattern:pattern)
                patternMode = next.tool
                activateSketchTool(next)
            }
        }
    }

    func compactEdits(_ active: Draft) -> some View {
        let detail = profileEdit?.tool.title ?? (primitive == .extend ? "延伸" : primitive == .fillet ? "圆角" : "")
        return Menu {
            ForEach([ProfileTool.trim,.offset,.translate,.rotate,.mirror],id:\.rawValue) { tool in
                Button(tool.title) { activateSketchTool(ProfileEdit(tool)) }
                    .disabled(dimensionPrompt || active.id == 0 || active.isEmpty ||
                              (tool != .trim && active.picks.isEmpty) || trimToolLimitation(tool, active) != nil)
                    .accessibilityHint(trimToolLimitation(tool, active) ?? tool.title)
            }
            Button("延伸") { activatePrimitive(.extend) }.disabled(active.isEmpty)
            Button("圆角") { activatePrimitive(.fillet) }.disabled(active.isEmpty)
            Section("阵列") { patternChoices(active).disabled(!active.canStartPattern || dimensionPrompt) }
            Button("标注尺寸") { dismissCanvasTools(); askDimension() }.disabled(active.dimensionTarget == nil)
            let targets = constructionContours(active)
            let on = !targets.isEmpty && targets.allSatisfy { active.profiles[$0].isConstruction }
            Button(on ? "普通线" : "构造线") { toggleConstruction(active) }
                .disabled(dimensionPrompt || active.id == 0 || targets.isEmpty)
        } label: {
            ToolRailItem(title:"更多",systemImage:"ellipsis",active:!detail.isEmpty,more:true)
        }
        .accessibilityHint(detail)
        .disabled(busy)
    }

    func railHistory(_ active: Draft?) -> some View {
        railGroup(alignment: leftRailGroupAlignment) {
            SketchToolRow(title:"对象", systemImage:"square.stack.3d.up", active: showLibrary) {
                if showLibrary {
                    showLibrary = false
                } else {
                    dismissCanvasTools()
                    showLibrary = true
                }
            }
            .accessibilityLabel("对象列表")
            ForEach([false,true], id:\.self) { redo in
                let available = redo ? committed.canRedo : committed.canUndo
                let allowed = active.map { d in
                    !sketchOverlayOpen && (redo ? d.id != 0 || d.firstStrokeRedoID != nil : d.id != 0 && !d.profiles.isEmpty)
                } ?? true
                Button {
                    if active != nil { undoSketch(redo:redo) }
                    else { runModel(ModelEdit(op:redo ? .redo : .undo)) }
                } label: {
                    ToolRailItem(title: redo ? "重做" : "撤销",
                                 systemImage: redo ? "arrow.uturn.forward.circle" : "arrow.uturn.backward.circle")
                }
                .accessibilityLabel(redo ? "重做" : "撤销")
                .disabled(busy || !available || !allowed)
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
                                SketchToolRow(title: "继续", systemImage: "pencil.tip", active: true) { resumeSketch() }
                                SketchToolRow(title: "完成", systemImage: "checkmark") { completeSketch() }
                            } else {
                                SketchToolRow(title: "退出", systemImage: "checkmark") {
                                    if sketchInspect3D { camera = sketch3DCamera }
                                    dismissCanvasTools()
                                    exitSketch()
                                }
                            }
                            if active.isEmpty {
                                Menu { sketchPlaneButtons } label: {
                                    ToolRailItem(title: "平面", systemImage: "square.on.square", active: true, more: true)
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
                                SketchToolRow(title: "标注", systemImage: "ruler") { dismissCanvasTools(); askDimension() }
                                    .disabled(active.paused || active.dimensionTarget == nil)
                                if active.paused, selectedRegion != nil, active.ready {
                                    SketchToolRow(title: "拉伸", systemImage: ToolIcon.extrude.rawValue, active: true) { begin(.extrude) }
                                    Menu {
                                        Button("旋转成型") { begin(.revolve) }
                                        if currentBody > 0 {
                                            Divider()
                                            Button("合并拉伸") { begin(.join) }
                                            Button("定深切除") { begin(.cut) }
                                            Button("贯穿切除") { begin(.through) }
                                        }
                                    } label: {
                                        ToolRailItem(title: "成型", systemImage: "cube", more: true)
                                    }
                                }
                            }
                        }
                        deleteTool(active)
                    } else if free {
                        railHistory(nil)
                        railGroup(alignment: leftRailGroupAlignment) {
                            if regionSketch != nil {
                                SketchToolRow(title: "拉伸", systemImage: ToolIcon.extrude.rawValue, active: true) {
                                    beginRegion(.extrude)
                                }
                                Menu {
                                    Button("旋转成型") { beginRegion(.revolve) }
                                    if currentBody > 0 {
                                        Divider()
                                        Button("合并拉伸") { beginRegion(.join) }
                                        Button("定深切除") { beginRegion(.cut) }
                                        Button("贯穿切除") { beginRegion(.through) }
                                    }
                                } label: {
                                    ToolRailItem(title: "成型", systemImage: "cube", more: true)
                                }
                                SketchToolRow(title: "取消", systemImage: "xmark") {
                                    regionSketch = nil
                                    regionSketchID = nil
                                    regionProfile = 0
                                }
                            }
                            if !pairMode {
                                SketchToolRow(title: "放样", systemImage: "rectangle.stack") { startProfilePair() }
                                    .disabled(loftCandidateCount < 2)
                                SketchToolRow(title: "扫掠", systemImage: ToolIcon.sweep.rawValue) {
                                    startProfilePair(.sweep)
                                }.disabled(!sweepAvailable)
                                if !sketchPlaneMode && !selection.ids.isEmpty && currentBody > 0 {
                                    SketchToolRow(title: "分割", systemImage: "rectangle.split.2x1") { begin(.split) }
                                    SketchToolRow(title: "偏移", systemImage: ToolIcon.offsetFace.rawValue) { begin(.offsetFaces) }
                                        .disabled(selection.kind != .face)
                                    SketchToolRow(title: "缩放", systemImage: "arrow.up.left.and.arrow.down.right") { begin(.scale) }
                                    SketchToolRow(title: "对齐", systemImage: "align.horizontal.center") { begin(.align) }
                                        .disabled(committed.bodies.filter { $0.amount != 0 }.count < 2)
                                }
                            }
                            SketchToolRow(title: "草图", systemImage: "square.and.pencil", active: sketchPlaneMode) {
                                triggerSketchTool()
                            }
                            if !sketchPlaneMode, selection.kind == .face, selection.ids.count == 1, currentBody > 0 {
                                SketchToolRow(title: "推拉", systemImage: ToolIcon.pushPull.rawValue) {
                                    if let id = selection.ids.first {
                                        pullFace(ModelEdit(op: .pushPull, body: Int32(id.x), face: Int32(id.y), amount: 1), finished: true)
                                    }
                                }
                                SketchToolRow(title: "抽壳", systemImage: ToolIcon.shell.rawValue) { begin(.shell) }
                            }
                            if pendingEdgeTool == nil, !sketchPlaneMode {
                                if selection.kind == .edge, !selection.ids.isEmpty, currentBody > 0 {
                                    SketchToolRow(title: "圆角", systemImage: ToolIcon.fillet.rawValue, active: edit?.op == .fillet) { begin(.fillet) }
                                    SketchToolRow(title: "倒角", systemImage: ToolIcon.chamfer.rawValue, active: edit?.op == .chamfer) { begin(.chamfer) }
                                } else if currentBody > 0 {
                                    Menu {
                                        Button("圆角") { startEdgeTool(.fillet) }
                                        Button("倒角") { startEdgeTool(.chamfer) }
                                    } label: { ToolRailItem(title: "圆角", systemImage: ToolIcon.fillet.rawValue, more: true) }
                                }
                            }
                            if currentBody > 0, !sketchPlaneMode {
                                Menu {
                                    Button("绕所选直边旋转") { begin(.rotateEdge) }
                                        .disabled(selection.kind != .edge || selection.ids.count != 1)
                                    Button("双点平移") {
                                        begin(.move)
                                        pointMove = true
                                    }
                                    ForEach([Operation.move, .copy, .rotate, .mirror, .array, .circular], id: \.self) { op in
                                        Button(op.label) { begin(op) }
                                    }
                                } label: { ToolRailItem(title: "变换", systemImage: "move.3d", more: true) }
                                if visibleBodies.count > 1, !pairMode {
                                    Menu {
                                        ForEach([Operation.union, .subtract, .intersect], id: \.self) { op in
                                            Button(op.label) { begin(op) }
                                        }
                                    } label: { ToolRailItem(title: "布尔", systemImage: "circle.circle", more: true) }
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
        ZStack(alignment: .top) {
            ViewCube(camera: showingSketch ? sketchViewCubeCamera : camera) { direction in
                if showingSketch { resetSketchToPlanarView() }
                else { selectView(direction) }
            }
            HStack(spacing: 54) {
                ForEach([-1,1], id: \.self) { sign in
                    Button { rotateWorkspace(CGFloat(sign)) } label: {
                        Image(systemName: sign < 0 ? "rotate.left" : "rotate.right")
                            .font(.system(size: 13, weight: .bold))
                            .frame(width: 30,height: 30).background(.thinMaterial,in:Circle())
                    }.accessibilityLabel(sign < 0 ? "左转九十度" : "右转九十度")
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
            Button {
                snapDefault = !snap
                draft?.snap = !snap
            } label: {
                railLabel("吸附", symbol: "scope", detail: snap ? "开" : "关", active: snap)
            }
            Button { grid.toggle() } label: {
                railLabel("网格", symbol: "grid", detail: railGridText, active: grid)
            }.accessibilityValue(grid ? "网格显示" : "网格隐藏")
            Menu {
                Button("适配全部") { fitWorkspace() }
                if showingSketch {
                    Button("正视草图") { resetSketchToPlanarView() }
                    Button("向左旋转 90°") { rotateWorkspace(-1) }
                    Button("向右旋转 90°") { rotateWorkspace(1) }
                } else {
                    Button("放大") { camera.zoom(1.25) }
                    Button("缩小") { camera.zoom(0.8) }
                }
                Section(showingSketch ? "退出草图并切换到三维视图" : "视图选择") {
                    ForEach(Direction.allCases, id: \.self) { direction in
                        Button(direction.rawValue) {
                            if showingSketch { dismissCanvasTools(); exitSketch() }
                            selectView(direction)
                        }
                    }
                }
            } label: { railLabel("视图", symbol: "cube", more: true) }
        }
    }

    var displaySettings: some View {
        railGroup(alignment: rightRailGroupAlignment) {
            Menu {
                Toggle("显示网格", isOn: $grid)
                if showingSketch {
                    Toggle("显示尺寸标注", isOn: Binding(get: { draft?.showDimensions ?? false }, set: { draft?.showDimensions = $0 }))
                    Button("重置标注位置") {
                        draft?.labelOffsets.removeAll()
                        lastStableDraft?.labelOffsets.removeAll()
                    }.disabled(draft?.labelOffsets.isEmpty != false)
                    Toggle("显示全部测量", isOn: Binding(get: { draft?.showAllMeasurements ?? false }, set: { draft?.showAllMeasurements = $0 }))
                    Toggle("显示约束", isOn: Binding(get: { draft?.showRelations ?? false }, set: { draft?.showRelations = $0 }))
                }
                Section("三维着色器") {
                    Picker("着色器模式", selection: $surfaceStyle) {
                        ForEach(SurfaceStyle.allCases, id: \.self) { style in Text(style.name).tag(style) }
                    }.pickerStyle(.inline)
                    Toggle("显示边线", isOn: $visibleEdges)
                    Toggle("显示隐藏边", isOn: $hiddenEdges)
                }
            } label: {
                railLabel("显示", symbol: "circle.lefthalf.filled", detail: surfaceStyle.name, more: true)
            }
            Button { fitWorkspace() } label: {
                railLabel("适配", symbol: "arrow.up.left.and.arrow.down.right")
            }
        }
    }

    func relationSettings(_ active: Draft) -> some View {
        railGroup(alignment: rightRailGroupAlignment) {
            Button {
                if showConstraintList { showConstraintList = false }
                else { dismissCanvasTools(); showConstraintList = true }
            } label: {
                railLabel("约束", symbol: ToolIcon.constraint.rawValue, detail: "已添加 \(active.constraints.count)", active: showConstraintList)
                    .accessibilityLabel("约束列表")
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
                railLabel("添加", symbol: "plus.square.on.square", detail: "添加约束", more: true)
                    .accessibilityLabel("添加约束")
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
        guard Int32(hit.x) != cmd.body else { failure = "请选择另一个实体的平面"; return }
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
            Section("基准与缩放方式") {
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
                            Button("任意角度") { edit?.tilted = true }
                        } else if cmd.face > 0 {
                            Button("重新拾取贴合面") { failure = nil; edit?.data = [] }
                        }
                    } label: {
                        Text("方向 " + (cmd.tilted ? "任意角度" : ["X", "Y", "Z"][Int(cmd.axis)]))
                    }
                }
                if cmd.op == .align {
                    if cmd.data.count == 1 {
                        Menu("居中到实体 \(Int(cmd.data[0]))") {
                            ForEach(committed.bodies.filter { $0.body != cmd.body && $0.amount != 0 }) { body in
                                Button("实体 \(body.body)") { edit?.data = [Double(body.body)] }
                            }
                        }
                    } else {
                        Button(cmd.data.isEmpty ? "点选目标平面" : "重选贴合面") { failure = nil; edit?.data = [] }
                    }
                }
                if cmd.op == .scale {
                    Button(cmd.independent ? "切换为等比缩放" : "切换为分轴缩放") {
                        var next = cmd
                        if !next.independent && next.factors == SIMD3<Double>(repeating: 1) {
                            next.factors = SIMD3(repeating: cmd.amount)
                        }
                        next.independent.toggle()
                        edit = next
                    }
                }
            }
            Section("数值") {
                if cmd.independent {
                    modelNumberButton("X", "×", cmd.factors.x, \.factors.x, positiveOnly: true)
                    modelNumberButton("Y", "×", cmd.factors.y, \.factors.y, positiveOnly: true)
                    modelNumberButton("Z", "×", cmd.factors.z, \.factors.z, positiveOnly: true)
                } else {
                    let unit = cmd.op == .scale ? "×" : "mm"
                    modelNumberButton(cmd.op.label, unit, cmd.amount, \.amount, positiveOnly: cmd.op == .scale)
                }
                if cmd.tilted {
                    modelNumberButton("方位", "°", cmd.azimuth, \.azimuth)
                    modelNumberButton("倾角", "°", cmd.inclination, \.inclination)
                }
            }
        } else {
            Group {
                if cmd.op == .move && pointMove {
                    Text(moveStart == nil ? "点选源实体顶点" : "点选目标顶点")
                    Button("重选起点") { moveStart = nil; failure = nil }
                } else if [.move, .copy, .array].contains(cmd.op) {
                    modelNumberButton("X", "mm", cmd.vector.x, \.vector.x)
                    modelNumberButton("Y", "mm", cmd.vector.y, \.vector.y)
                    modelNumberButton("Z", "mm", cmd.vector.z, \.vector.z)
                    if cmd.op == .array {
                        modelNumberButton("数量", "", Double(cmd.copies), nil)
                    }
                } else if cmd.op == .circular {
                    modelNumberButton("数量", "", Double(cmd.copies), nil)
                    modelNumberButton("间隔", "°", cmd.amount, \.amount)
                    Button("整圆均布") { edit?.amount = (cmd.amount < 0 ? -360.0 : 360.0) / Double(cmd.copies) }
                    Button("反向") { edit?.amount.negate() }
                } else if cmd.op.boolean {
                    Text("目标实体 \(cmd.body)")
                    Menu("工具实体：\(cmd.face)") {
                        ForEach(committed.bodies.filter { $0.body != cmd.body && $0.amount != 0 }) { body in
                            Button("实体 \(body.body)") { edit?.face = body.body }
                        }
                    }
                    modelControlToggle("保留工具", cmd.copies != 0) {
                        edit?.copies = cmd.copies != 0 ? 0 : 1
                    }
                } else if cmd.op == .through {
                    Button(cmd.amount > 0 ? "方向：向内" : "方向：反向") { edit?.amount.negate() }
                } else if cmd.op != .mirror && cmd.op != .mirrorCopy {
                    let angle = [.rotate, .revolve, .rotateEdge].contains(cmd.op)
                    modelNumberButton(angle ? "角度" : cmd.op.label, angle ? "°" : "mm", cmd.amount, \.amount)
                    if [.extrude, .join, .pushPull, .rotateEdge, .rotate].contains(cmd.op) {
                        Button("反向") { edit?.amount.negate() }
                    }
                }
            }
            if cmd.op == .mirror || cmd.op == .mirrorCopy {
                modelControlToggle("保留原件", cmd.op == .mirrorCopy) {
                    edit?.op = cmd.op == .mirrorCopy ? .mirror : .mirrorCopy
                }
            }
            if [.rotate, .circular, .mirror, .mirrorCopy].contains(cmd.op) {
                Section(cmd.op == .mirror || cmd.op == .mirrorCopy ? "平面法线" : "旋转轴") {
                    Menu("轴 " + ["X", "Y", "Z"][Int(cmd.axis)]) {
                        ForEach(0..<3, id: \.self) { i in
                            Button(["X", "Y", "Z"][i]) { edit?.axis = Int32(i) }
                        }
                    }
                    modelNumberButton("经过点 X", "mm", cmd.vector.x, \.vector.x)
                    modelNumberButton("经过点 Y", "mm", cmd.vector.y, \.vector.y)
                    modelNumberButton("经过点 Z", "mm", cmd.vector.z, \.vector.z)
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
        .accessibilityLabel("参数与选项")
    }

    func modelConfirmEnabled(_ cmd: ModelEdit) -> Bool {
        guard !busy, !saving, failure == nil, preview != nil, previewedEdit == cmd, edit == cmd else { return false }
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
                .accessibilityLabel("取消")
            if cmd.sketchId != 0 {
                Menu {
                    Button("拉伸") { setRegionOp(.extrude) }
                    Button("旋转成型") { setRegionOp(.revolve) }
                    Button("合并拉伸") { setRegionOp(.join) }.disabled(currentBody <= 0)
                    Button("定深切除") { setRegionOp(.cut) }.disabled(currentBody <= 0)
                    Button("贯穿切除") { setRegionOp(.through) }.disabled(currentBody <= 0)
                } label: {
                    modelIcon(ToolIcon.extrude.rawValue, active: true)
                }
                .accessibilityLabel("成型类型：" + cmd.op.label)
            }
            if isEdgeOp {
                Menu {
                    Button("圆角") { edit?.op = .fillet }
                    Button("倒角") { edit?.op = .chamfer }
                } label: {
                    modelIcon(cmd.op == .fillet ? ToolIcon.fillet.rawValue : ToolIcon.chamfer.rawValue)
                }
                .accessibilityLabel("切换圆角/倒角")
            } else {
                modelParameterMenu(cmd)
            }
            if !(cmd.op.directSolid && cmd.independent) {
                if [.move, .copy, .array].contains(cmd.op), !(cmd.op == .move && pointMove) {
                    modelNumberButton("ΔX", "mm", cmd.vector.x, \.vector.x)
                } else if cmd.op == .circular {
                    modelNumberButton("数量", "", Double(cmd.copies), nil)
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
                .accessibilityLabel("重选起点")
            }
            Button { runModel(cmd) } label: { modelIcon("checkmark", active: ok, disabled: !ok) }
                .disabled(!ok || busy)
                .accessibilityLabel("确认")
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
                            error: valid ? nil : (target.key == nil ? "数量须为 2 至 50 的整数" : (modelPadValueNeedsPositive(target, command) ? "数值须大于 0" : "请输入有效数值")),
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
            .accessibilityLabel("取消草图平面选择")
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
                    .accessibilityLabel("取消" + pending.label + "工具")
                Menu {
                    Button("圆角") { pendingEdgeTool = .fillet }
                    Button("倒角") { pendingEdgeTool = .chamfer }
                } label: {
                    modelIcon(pending == .fillet ? ToolIcon.fillet.rawValue : ToolIcon.chamfer.rawValue, active: true)
                }
                .accessibilityLabel("切换圆角/倒角")
                if activeEdgeHandle != nil {
                    Button { openEdgeNumericInput(op: pending) } label: {
                        FloatingDimensionPill(title: pending.label, value: 0, unit: "mm", tone: .idle)
                    }
                    .accessibilityLabel("编辑" + pending.label + "尺寸")
                    .accessibilityValue("0mm")
                }
                Button { begin(pending) } label: { modelIcon("checkmark", active: ready, disabled: !ready) }
                    .disabled(!ready)
                    .accessibilityLabel("确认" + pending.label)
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
                .accessibilityLabel("圆角或倒角尺寸")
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
                Button { openFacePushPullNumericInput() } label: {
                    FloatingDimensionPill(title: "拉伸", value: 0, unit: "mm", tone: .idle)
                }
                .buttonStyle(.plain)
                .accessibilityLabel("推拉拉伸距离")
                .accessibilityValue("0mm")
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
                Section("绘制模式") {
                    splineModeButtons()
                }
                Section("转换选中样条") {
                    Button("转为拟合样条") { convertSelectedSplines(to: .fit) }
                    Button("转为控制样条") { convertSelectedSplines(to: .control) }
                }
            } label: {
                modelIcon(splineModeKind.symbol, active: true)
            }
            .buttonStyle(.plain)
            .menuIndicator(.hidden)
            .accessibilityLabel("样条模式")
            .position(pos)
        }
    }

    var statusText: String? {
        if profileEdit != nil { return nil }
        if sketchPlaneMode {
            if let index = hoveredSketchPlane {
                return "点按在 " + ["XY", "XZ", "YZ"][index] + " 平面绘制草图"
            }
            if hoveredSketchFace {
                return "点按在实体平面绘制草图"
            }
            if let failure { return failure }
            return "选择草图平面 · 悬停预览，手指或 Pencil 点按基准面或实体平面"
        }
        if pairMode {
            if let failure { return failure }
            if pairTool == .sweep {
                if pairPicks.isEmpty { return "扫掠 · 点选无孔闭合截面" }
                if pairPicks.count == 1 { return "扫掠 · 点选另一草图的路径边" }
                return pairBusy ? "扫掠 · 正在预览" : "扫掠 · 点选新路径替换，或点勾确认"
            }
            if pairPicks.isEmpty { return "放样 · 用 Apple Pencil 依次点选两个闭合截面" }
            if pairPicks.count == 1 { return "放样 · 再点选第 2 个闭合截面；点已选截面可取消" }
            if pairBusy { return "放样 · 正在生成预览" }
            if pairPreview == nil { return "放样 · 请调整截面，等待有效预览" }
            return "放样预览 · 点手柄旁确认，或点选另一截面替换第 2 个"
        }
        if let failure { return failure }
        if recoveryFailed { return FileText.autoRetry.text }
        if edit?.op == .align && edit?.data.isEmpty == true { return "贴合 · 用 Pencil 点选另一实体的目标平面" }
        if edit?.tilted == true { return "方位角从 X 轴起算，倾角从 Z 轴起算 · 拖动 N 调整距离" }
        if inlineDistance { return nil }
        if edit?.op == .move {
            if pointMove { return nil }
            return "用 Apple Pencil 拖动轴端，或输入 X、Y、Z 位移（mm）"
        }
        if !message.isEmpty { return message }
        if let active = draft, edit == nil {
            if sketchInspect3D {
                return "三维查看草图 · 单指旋转，双指平移缩放 · 点顶部「正视草图」或右上立方体面返回"
            }
            if active.paused {
                if selectedRegion != nil { return "已选封闭区域 · 选择拉伸/成型，或「继续编辑」返回草图" }
                return "已退出草图 · 点选一个封闭区域，再选择拉伸/切除；「继续编辑」可返回"
            }
            if let primitive { return active.hint.isEmpty ? primitive.hint : active.hint }
            if splineTool {
                if let selected = active.selectedSplineEdges.first,
                   let mode = active.profiles[selected.contour].splineMode(edge: selected.edge) {
                    let name = mode == .fit ? "拟合样条" : "控制样条"
                    let editable = mode == .fit ? "插值点或手柄" : "控制点"
                    return "已选\(name) · 拖动端点或\(editable)调整 · 长按曲线插点 · 点空白后续画"
                }
                let action = splineModeKind == .fit ? "拟合 · 画过拟合点的曲线" : "控制 · 逐段画控制折线"
                return action + " · 抬笔生效 · 从端点续画，空白起笔新建，点曲线编辑"
            }
            return active.hint.isEmpty
                ? "Apple Pencil 绘制与点选 · 点空白清选择 · 「完成草图」进入 3D · 手指单指旋转 · 双指平移缩放"
                : active.hint
        }
        if pulling { return "拖动平面推拉 · 抬笔后输入精确距离" }
        if let sketch = regionSketch {
            if edit?.sketchId == sketch.id && !showExtrudeArrow { return nil }
            if edit?.sketchId == sketch.id {
                return "沿蓝色箭头拖动 Apple Pencil 调整距离"
            }
            return "已选草图区域「" + sketch.name + "」· 点附近浮动图标成型或点空白清除选择"
        }
        if regionSketchID != nil, draft == nil, edit == nil {
            return "已退出草图 · 点选 3D 中的闭合草图区域，再选择拉伸/成型"
        }
        if let pending = pendingEdgeTool {
            return (pending == .fillet ? "圆角" : "倒角") + "工具 · 点选边（可多选），用边上浮动图标确认或取消"
        }
        if free, draft == nil, edit == nil, viewportState.mesh == nil {
            return empty ? nil : "实体已隐藏 · 在「对象」中显示实体"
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
            Text("体积 \(shown.volume.formatted(.number.precision(.fractionLength(digits)))) mm³")
                .font(.caption.weight(.semibold))
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                .monospacedDigit()
                .lineLimit(1)
            if preview != nil || pairPreview != nil {
                Text("预览 · 未提交")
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
                    Text(pending == .fillet ? "圆角 · 选边" : "倒角 · 选边")
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(Color(uiColor: SketchStyle.Geometry.selected))
                }
                if !selection.ids.isEmpty {
                    Text("已选 \(selection.ids.count) 个\(selection.kind.label)")
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                    Text(selection.ids.prefix(3).map { "实体\($0.x)·\(selection.kind.label)\($0.y)" }
                        .joined(separator: "、") + (selection.ids.count > 3 ? "…" : ""))
                        .font(.caption)
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
                        .lineLimit(1)
                        .truncationMode(.tail)
                }
                Spacer(minLength: 6)
                if !selection.ids.isEmpty {
                    Menu("精度 \(digits) 位") {
                        ForEach(2...4, id: \.self) { d in
                            Button("\(d) 位小数") { digits = d }
                        }
                    }
                    .font(.caption)
                    .fixedSize()
                }
                if !selection.ids.isEmpty {
                    Button("清空") { clearSelectionAndResidualModes(clearEdgeTool: true) }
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

    var objectTooltip: some View {
        let features = committed.items.filter { $0.feature != 0 }
        let maxScrollHeight = min(480, max(200, canvasSize.height - SketchStyle.Chrome.topBarClearance - 110))
        let panelWidth = min(360, max(280, canvasSize.width - 24))
        let primaryInk = Color(uiColor: SketchStyle.Chrome.railIdleForeground)
        let secondaryInk = Color(uiColor: SketchStyle.Chrome.railDetailForeground)
        let rowFill = Color(uiColor: SketchStyle.Chrome.railIdleForeground).opacity(0.07)
        let content = VStack(alignment: .leading, spacing: 10) {
            VStack(alignment: .leading, spacing: 6) {
                Text("草图对象")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if committed.sketches.isEmpty {
                    Text("尚无草图对象")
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
                            .accessibilityLabel(snapshot.visible ? "隐藏草图" : "显示草图")
                            .accessibilityValue(snapshot.name)
                            VStack(alignment: .leading, spacing: 2) {
                                Text(snapshot.name)
                                    .font(.subheadline.weight(.semibold))
                                    .foregroundStyle(primaryInk)
                                    .lineLimit(1)
                                Text("\(sketchPlaneLabel(snapshot)) · \(snapshot.profiles.count) 个轮廓 · \(snapshot.constraints.count) 个约束" +
                                     (snapshot.feature > 0 ? " · 已建模" : ""))
                                    .font(.caption2)
                                    .foregroundStyle(secondaryInk)
                                    .fixedSize(horizontal: false, vertical: true)
                            }
                            Spacer(minLength: 4)
                            Button("编辑") { editSketch(snapshot) }
                                .buttonStyle(.borderedProminent)
                                .controlSize(.mini)
                                .disabled(edit != nil)
                            Menu {
                                Button(snapshot.visible ? "隐藏" : "显示") { toggleSketchVisibility(snapshot) }
                                Button("复制为独立草图") { copySketch(snapshot) }
                                Button("重命名…") { beginRename(snapshot) }
                                Button("删除草图", role: .destructive) { deleteSketch(snapshot) }
                                    .disabled(snapshot.feature != 0)
                            } label: {
                                Image(systemName: "ellipsis.circle")
                                    .font(.body)
                                    .foregroundStyle(primaryInk)
                                    .frame(width: 28, height: 28)
                                    .contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel("更多操作")
                            .accessibilityValue(snapshot.name)
                        }
                        if snapshot.feature > 0 {
                            Text("此草图由其拉伸/切除特征引用，可独立编辑并重建实体。")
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
                    Label("新建 XY 草图", systemImage: "plus.square.on.square")
                        .font(.subheadline)
                }
                .buttonStyle(.borderless)
                .disabled(!free || busy || saving || pulling || edit != nil)
                .padding(.top, 2)
            }

            Divider()

            VStack(alignment: .leading, spacing: 6) {
                Text("实体")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if committed.bodies.isEmpty {
                    Text("尚无实体")
                        .font(.caption)
                        .foregroundStyle(secondaryInk)
                }
                ForEach(committed.bodies) { item in
                    HStack(spacing: 8) {
                        Text("实体 \(item.body)")
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(primaryInk)
                        if item.body == currentBody {
                            Text("当前")
                                .font(.caption2.weight(.semibold))
                                .foregroundStyle(Color.accentColor)
                        }
                        if item.amount == 0 {
                            Text("已隐藏")
                                .font(.caption2)
                                .foregroundStyle(secondaryInk)
                        }
                        Spacer(minLength: 4)
                        Button("设为当前") {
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
                        .accessibilityLabel(item.amount == 0 ? "显示实体" : "隐藏实体")
                        .accessibilityValue("实体 \(item.body)")
                    }
                    .padding(.horizontal, 8)
                    .padding(.vertical, 6)
                    .background(rowFill, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
                }
            }

            Divider()

            VStack(alignment: .leading, spacing: 6) {
                Text("特征历史 · 点按修改")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(secondaryInk)
                if features.isEmpty {
                    Text("尚无建模特征")
                        .font(.caption)
                        .foregroundStyle(secondaryInk)
                }
                ForEach(features) { item in
                    if let op = item.operation {
                        let editable = [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op)
                        Button {
                            editFeature(item)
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
                Text("对象与历史")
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
                .accessibilityLabel("新建草图")
                Button("完成") { showLibrary = false }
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
    }

    func sketchPlaneLabel(_ snapshot: SketchSnapshot) -> String {
        ["XY", "XZ", "YZ", "面"][Int(Draft.inferPlaneIndex(snapshot.plane))]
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
            DimensionPad(title:numericCircle ? "圆直径" : enteringHeight ? "矩形高" : "矩形宽",
                         unit:"mm",text:enteringHeight ? $numericShapeY : $numericShapeX,
                         error:valid ? nil : "尺寸须大于 0.001 mm",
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
                    if active.ready { Button("拉伸") { palette = false; begin(.extrude) } }
                    if active.dimensionTarget != nil { Button("尺寸") { palette = false; askDimension() } }
                } else {
                    Button("复位视图") { palette = false; camera = Camera() }
                }
                Button("清空选择") {
                    draft?.picks.removeAll()
                    clearSelectionAndResidualModes(clearEdgeTool: true)
                }
                Button("关闭") { palette = false }
            }.padding()
        }
    }

    var constraintTooltip: some View {
        VStack {
            HStack {
                Text("约束设置").bold()
                Spacer()
                Button("完成") { showConstraintList = false }
            }
            ScrollView {
                LazyVStack(spacing:12) {
                    if let active = draft {
                        Toggle("自动添加水平与竖直约束", isOn:Binding(get:{ draft?.automaticRelations ?? true }, set:{ draft?.automaticRelations = $0 }))
                        Toggle("显示约束标记",isOn:Binding(get:{ draft?.showRelations ?? true },set:{ draft?.showRelations = $0 }))
                        Text("中点需选一点和一条直线。对称需先选线段，再选对称轴。").font(.caption).foregroundStyle(.secondary)
                        Text("绿色表示形状完全定义（仍可整体平移），当前未提供固定原点").font(.caption).foregroundStyle(.secondary)
                        if active.analysisFailed == true || active.overConstrained == true || active.definitionState == .error {
                            Text(constraintConflictSummary(active))
                                .font(.caption)
                                .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                        }
                        if let failure {
                            Text("核心约束诊断：" + failure)
                                .font(.caption)
                                .foregroundStyle(Color(uiColor: SketchStyle.Geometry.error))
                        }
                        Divider()
                        if active.constraints.isEmpty { Text("尚无约束").foregroundStyle(.secondary) }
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
                                        Text("冲突 · 核心报告未满足或受牵连")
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
                                    .accessibilityLabel("编辑尺寸")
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
                                    ? "删除冲突约束 \(constraint.kind.label) #\(constraint.id)"
                                    : "删除约束 \(constraint.kind.label) #\(constraint.id)")
                            }
                            .padding(.horizontal, 6).padding(.vertical, 4)
                            .background(isViolated
                                ? Color(uiColor: SketchStyle.Geometry.error).opacity(0.14)
                                : Color.clear,
                                in: RoundedRectangle(cornerRadius: 8))
                            .accessibilityElement(children: .contain)
                            .accessibilityValue(isViolated ? "冲突约束" : "")
                        }
                    } else {
                        Text("当前没有活动草图").foregroundStyle(.secondary)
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
            return "约束分析失败：核心未能完成约束求解分析。当前约束 \(all)，请逐条移除最近添加的约束以恢复。"
        }
        if !ids.isEmpty {
            return "约束冲突：核心定位到冲突或受牵连约束 \(ids)，请移除对应行并重试。"
        }
        return "约束过约束或冗余：核心未标出具体违反残差的约束，请移除最近添加的约束后重试。"
    }

    func constraintViolationIDs(_ active: Draft) -> Set<Int32> {
        Set((active.violated ?? []).compactMap { Int32(exactly: $0) })
    }

    func constraintDetail(_ c: SketchConstraint, draft: Draft) -> String {
        func value() -> String { Self.numberText(c.value) + " mm" }
        switch c.kind {
        case .length, .radius: return "尺寸 \(value())"
        case .angle: return "角度 \(Self.numberText(c.value))°"
        case .horizontal, .vertical: return "轮廓 \(c.contour + 1) · 边 \(c.edge + 1)"
        case .midpoint: return "直线中点与所选点重合"
        case .symmetry: return "第一条线段的两端关于第二条直线对称"
        case .coincident: return "点(\(c.contour + 1),\(c.vertex + 1)) ↔ 点(\(c.contourB + 1),\(c.vertexB + 1))"
        case .concentric: return "轮廓 \(c.contour + 1) ↔ 轮廓 \(c.contourB + 1)"
        case .tangent: return "轮廓 \(c.contour + 1) ↔ 轮廓 \(c.contourB + 1)"
        case .parallel, .perpendicular, .equalLength:
            return "轮廓 \(c.contour + 1) · 边 \(c.edge + 1) ↔ 轮廓 \(c.contourB + 1) · 边 \(c.edgeB + 1)"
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
                Text("正视草图")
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
        .accessibilityLabel("正视草图")
        .accessibilityIdentifier("sketch.lookAt")
        .accessibilityValue(inspecting3D ? "三维查看中" : (abs(angle) < 1 ? "小于 1 度" : "\(Int(abs(angle).rounded())) 度"))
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
