// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import UniformTypeIdentifiers
import Darwin
import UIKit

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
/// Initialized when the app module loads; used only by startup timing probes.
let rad3dProcessStamp = Date()
#endif

@main
struct Rad3DApp: App {
    init() {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        // Force the lazy global to capture app-init time, not first probe use.
        _ = rad3dProcessStamp
#endif
        let preference = AppThemePreference.parse(UserDefaults.standard.string(forKey: "appTheme"))
        let system: ColorScheme = UITraitCollection.current.userInterfaceStyle == .light ? .light : .dark
        SketchStyle.apply(preference.resolved(system: system))
    }
    var body: some Scene { WindowGroup { ContentView() } }
}

#if !UI_PREVIEW
struct ExportItem: Identifiable {
    let url: URL
    var id: URL { url }
}


enum PendingFileAction {
    case exportProject
    case importProject
    case importSTEP
    case newProject
    case openProject(URL)
    case renameProject(URL)
    case trashProject(URL)
}

enum PendingProjectTransition {
    case open(URL?)
}

func isUserCancelledError(_ error: Error) -> Bool {
    if (error as? CocoaError)?.code == .userCancelled { return true }
    let ns = error as NSError
    return ns.domain == NSCocoaErrorDomain && ns.code == NSUserCancelledError
}

func sameFilePath(_ a: URL?, _ b: URL?) -> Bool {
    guard let a, let b else { return false }
    return a.standardizedFileURL.resolvingSymlinksInPath().path
        == b.standardizedFileURL.resolvingSymlinksInPath().path
}

struct ExportPicker: UIViewControllerRepresentable {
    let item: ExportItem
    let finished: (Result<[URL], Error>) -> Void

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let finished: (Result<[URL], Error>) -> Void
        init(_ finished: @escaping (Result<[URL], Error>) -> Void) { self.finished = finished }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            finished(.success(urls))
        }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            finished(.failure(CocoaError(.userCancelled)))
        }
    }

    func makeCoordinator() -> Coordinator { Coordinator(finished) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [item.url], asCopy: true)
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
}

struct RailGroup<Rows: View>: View {
    let alignment: Alignment
    let content: Rows

    var body: some View {
        VStack(spacing: 0) { content }
            .background(alignment: alignment) {
                RoundedRectangle(cornerRadius: 12, style: .continuous)
                    .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                    .overlay(RoundedRectangle(cornerRadius: 12).stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8))
                    .frame(width: 44)
            }
    }
}

#endif

#if UI_PREVIEW
struct ContentView: View {
    var body: some View { Text("Interface preview · Geometry kernel not linked") }
}
#else
struct DimensionPrompt: Equatable {
    let title: String
    let value: Double
    let contour: Int
    let edge: Int
    var field: MeasureField = .length
    var y = false
    var anchor: CGPoint = .zero
}

struct ContentView: View {
    init() {}
    @StateObject var editor = EditorStore()
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    // The verification harness saves and restores synthetic workspaces.
    var session: DocumentSession {
        get { editor.session }
        nonmutating set { editor.install(newValue, state: editor.state) }
    }
    var committed: PlateState {
        get { editor.state }
        nonmutating set { editor.install(editor.session, state: newValue) }
    }
#else
    var session: DocumentSession { editor.session }
    var committed: PlateState { editor.state }
#endif
    @State var preview: PlateState?
    @State var selection = Selection()
    @State var digits = 3
    @State var grid = true
    @State var snapDefault = true
    @AppStorage("snapGrid") var snapGrid = true
    @AppStorage("snapSketchGuideLines") var snapSketchGuideLines = true
    @AppStorage("snapSketchGuidePoints") var snapSketchGuidePoints = true
    @AppStorage("snapGuidePoints3D") var snapGuidePoints3D = true
    @AppStorage("snapDistantEdges") var snapDistantEdges = true
    @AppStorage("showGuidePoints") var showGuidePointsDefault = true
    @AppStorage("showSnapHints") var showSnapHintsDefault = true

    var currentSnapOptions: SketchSnapOptions {
        SketchSnapOptions(grid: snapGrid, sketchGuideLines: snapSketchGuideLines,
                          sketchGuidePoints: snapSketchGuidePoints, guidePoints3D: snapGuidePoints3D,
                          distantEdges: snapDistantEdges)
    }
    @State var surfaceStyle = SurfaceStyle.shaded
    @State var visibleEdges = true
    @State var hiddenEdges = false
    @State var failure: String?
    @State var camera = Camera()
    @State var inputs = ["80", "50", "6"]
    @State var recipes = [["80","50","6"], ["40","25","10"], ["3"]]
    @State var busy = false
    @State var saving = false
    @State var previewedEdit: ModelEdit?
    @FocusState var field: Int?
    @State var file: URL?
    @State var diskRevision: UInt64?
    @State var savedBaseline: PlateState?
    @State var recoveryRevision: UInt64?
    @State var recoveryFailed = false
    @State var lastSaveFailed = false
    @State var projects: [URL] = []
    @State var projectFolders: [URL] = []
    @State var recoveries: [URL] = []
    @State var trashedProjects: [URL] = []
    @State var showHome: Bool = ContentView.shouldStartOnHome()
    @State var hasEnteredWorkspace = false
    @State var returnedFromBackground = false
    @State var projectRenamePrompt = false
    @State var projectRenameTarget: URL?
    @State var projectRenameText = ""
    @State var projectTrashPrompt = false
    @State var projectTrashTargets: [URL] = []
    @State var projectDeletePrompt = false
    @State var projectDeleteTarget: URL?
    @State var projectEmptyTrashPrompt = false
    @State var name = ""
    @State var naming = false
    @State var savingIndependentCopy = false
    @State var recoveringProject = false
    @State var discardWarning = false
    @State var destination: URL?
    @State var pendingTransition: PendingProjectTransition?
    @State var pendingFileAction: PendingFileAction?
    @State var exporting: ExportItem?
    @State var startupReady = false
    @State var queuedDocument: URL?
    @State var openingSource: URL?
    @State var lastSystemProject: (url: URL, state: UUID)?
    @State var incoming: PreparedOpen?
    @State var fileDiagnostic: String?
    @State var showingFileDiagnostic = false
    @State var importingFile = false
    @State var importMode: ImportMode = .project
    @State var stepImportNotice = false
    @State var message = ""
    @State var free = true
    @State var draft: Draft?
    @State var lastStableDraft: Draft?
    @State var pendingStroke: Draft?
    @State var strokeDrainerRunning = false
    @State var sketchInspect3D = false
    @State var sketch3DCamera = Camera()
    @State var sketch3DOrbitingFrom2D = false
    @State var selectedRegion: Int?
    @State var regionSketch: SketchSnapshot?
    @State var regionSupport: PickID = .zero
    @State var regionSketchID: Int32?
    @State var regionProfile: Int = 0
    @State var regionPoint: SketchUV?
    @State var pairTool: Operation?
    var pairMode: Bool { pairTool != nil }
    @State var pairPicks: [ProfilePairPick] = []
    @State var pairPreview: PlateState?
    @State var pairBusy = false
    @State var pendingEdgeTool: Operation?
    @State var sketchPlaneMode = false
    @State var hoveredSketchPlane: Int?
    @State var hoveredSketchFace = false
    @State var planeEntry: SketchPlaneEntryAnimation?
    @State var pointMove = false
    @State var moveStart: SIMD3<Double>?
    @State var solidBounds: (center: SIMD3<Double>, half: SIMD3<Double>)?
    @State var validatedSolid: ModelEdit?
    @State var solidDragBase: ModelEdit?
    @State var axisBase = SIMD3<Double>.zero
    @State var canvasSize: CGSize = .zero
    @State var extrudeDragBase: Double = 6
    @State var edgeDragBase: Double = 0
    @State var edgeDragInitialEdit: ModelEdit?
    @State var edgeDragging = false
    @State var profileEdit: ProfileEdit?
    @State var primitive: SketchPrimitive?
    @State var projectionEdges = [SketchProfile]()
    @State var polygonSides = 6
    @State var polygonInner = false
    @State var rectangleMode: SketchPrimitive = .rectangle
    @State var circleMode: SketchPrimitive = .circle
    @State var ellipseMode: SketchPrimitive = .ellipse
    @State var slotMode: SketchPrimitive = .slot
    @State var patternMode: ProfileTool = .linearPattern
    @State var shapeField: ShapeField?
    @State var splineTool = false
    @AppStorage("splineMode") var splineModeRaw = SketchSplineMode.fit.rawValue
    @State var profilePreview: SketchSnapshot?
    @State var sketchTool: SketchEditTool?
    @State var sketchBaseline = UUID()
    @State var validatedEdit: ProfileEdit?
    @State var profileError: String?
    @State var numericCircle = false
    @State var enteringHeight = false
    @State var numericShapePrompt = false
    @State var numericShapeX = "80"
    @State var numericShapeY = "50"
    struct ModelNumber {
        let title, unit: String
        let key: WritableKeyPath<ModelEdit,Double>?
        var positiveOnly = false
    }
    @State var modelNumber: ModelNumber?
    @State var modelBuffer = ""
    @State var openExtrudePad = false
    @State var edit: ModelEdit?
    @State var pulling = false
    @State var dragCommand: ModelEdit?
    @State var dragState: PlateState?
    @State var target: Int32 = 0
    @State var palette = false
    @State var showLibrary = false
    @State var repairInputs: [ReferenceDiagnosis.Input] = []
    @State var dependencyJSON: String?
    @State var affectedFeaturesText: String?
    @State var objectTooltipContentHeight: CGFloat = 0
    @State var showProjects = false
    @State var showOpenSourceLicenses = false
    @State var showConstraintList = false
    @State var dimensionPrompt = false
    @State var pendingDimension: DimensionPrompt?
    @State var dimensionText = ""
    @State var movingSketch: Draft?
    @State var dimensionPreview: SketchSnapshot?
    @State var dimensionPreviewedKey: String?
    @State var dimensionError: String?
    @State var renamePrompt = false
    @State var renameTarget: Int32?
    @State var renameText = ""
    @AppStorage("leftHand") var leftHand = false
    @AppStorage("appTheme") var appTheme = AppThemePreference.system.rawValue
    @Environment(\.colorScheme) var systemColorScheme
    @Environment(\.scenePhase) var scenePhase
    @ScaledMetric(relativeTo: .body) var dimensionFont = SketchStyle.Dimension.fontSize

    static func shouldStartOnHome() -> Bool {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        let args = ProcessInfo.processInfo.arguments
        if args.contains("--show-home") { return true }
        if args.contains(where: { $0.hasPrefix("--verify-") || $0.hasPrefix("--show-") }) {
            return false
        }
#endif
        return true
    }

    var themePreference: AppThemePreference { AppThemePreference.parse(appTheme) }
    var preferredScheme: ColorScheme? { themePreference.preferredColorScheme }
    var resolvedAppearance: UIUserInterfaceStyle { themePreference.resolved(system: systemColorScheme) }

    @discardableResult
    func syncAppearance() -> Bool {
        SketchStyle.apply(resolvedAppearance)
    }
    var pullResult: PlateState? { pulling ? dragState : preview }
    var viewportState: PlateState { edit == nil ? shown : committed }

    var regionArrowOrigin: SIMD3<Double>? {
        guard let sketch = regionSketch, sketch.profiles.indices.contains(regionProfile) else { return nil }
        if sketch.profiles.count > 1, let regionPoint { return sketch.plane.world(regionPoint) }
        var points = sketch.profiles[regionProfile].samplePoints.map { sketch.plane.world($0) }
        if points.count > 1, points.first == points.last { points.removeLast() }
        guard !points.isEmpty else { return nil }
        return points.reduce(SIMD3<Double>.zero, +) / Double(points.count)
    }

    var pickableSketches: [SketchSnapshot] {
        guard free, !busy, draft == nil, edit == nil, !sketchPlaneMode else { return [] }
        // Loft/sweep explicitly select two visible sketch profiles; ordinary 3D
        // work only exposes the sketch just exited as a region candidate.
        if pairMode { return committed.sketches.filter { $0.visible } }
        guard pendingEdgeTool == nil, !selection.multiple, let candidate = regionSketchID else {
            return []
        }
        return committed.sketches.filter { $0.visible && $0.id == candidate }
    }

    var showExtrudeArrow: Bool {
        guard edit?.sketchId != 0, let sketch = regionSketch else { return false }
        return sketch.profiles.indices.contains(regionProfile) && edit?.op != .revolve && edit?.op != .through
    }

    /// A grid-only world when there is no visible solid, so a new project is a
    /// real 3D workspace (not an empty panel). Cached on `PlateState` per revision
    /// to avoid rescanning all sketch sample points on every SwiftUI body refresh.
    var worldMesh: SceneMesh { committed.worldMesh }
    var title: String { file?.deletingPathExtension().lastPathComponent ?? FileText.untitled.text }
    var empty: Bool { committed.bodies.isEmpty && committed.sketches.isEmpty }
    var hasBody: Bool { !committed.bodies.isEmpty }
    var visibleBodies: [ModelItem] { committed.bodies.filter { $0.amount != 0 } }

    func sameDocumentContent(_ a: PlateState, _ b: PlateState) -> Bool {
        guard a.stage == b.stage, a.sketches == b.sketches, abs(a.volume - b.volume) < 1e-6,
              a.items.count == b.items.count else { return false }
        if (a.mesh == nil) != (b.mesh == nil) { return false }
        if let ma = a.mesh, let mb = b.mesh, ma.buffers != mb.buffers { return false }
        for (x, y) in zip(a.items, b.items) {
            guard x.feature == y.feature, x.body == y.body, x.operation == y.operation,
                  abs(x.amount - y.amount) < 1e-9 else { return false }
        }
        return true
    }

    var hasUnpersistedDraft: Bool {
        if pendingStroke != nil { return true }
        guard let d = draft, !d.profiles.isEmpty else { return false }
        if d.id == 0 { return true }
        if let stable = lastStableDraft, d.profiles != stable.profiles { return true }
        return false
    }

    /// Content-based unsaved state: undoing back to the last saved geometry is
    /// clean even though `Document::undo` advances `revision`.
    var dirty: Bool {
        if hasUnpersistedDraft { return true }
        if file == nil { return !empty }
        if let savedBaseline { return !sameDocumentContent(committed, savedBaseline) }
        return committed.revision != (diskRevision ?? 0)
    }
    var showingSketch: Bool { draft != nil && edit == nil }

    static func starterDraft(plane: Int32 = 0) -> Draft {
        var d = Draft(plane: plane)
        d.name = "草图 01"
        return d
    }

    static func sketchName(_ sketches: [SketchSnapshot]) -> String {
        let used = Set(sketches.map(\.name))
        var n = (sketches.map(\.id).max() ?? 0) + 1
        while used.contains("草图 " + String(format: "%02d", n)) { n += 1 }
        return "草图 " + String(format: "%02d", n)
    }

    func makeDraft(plane: Int32, support: PickID = .zero,
                           sketches: [SketchSnapshot]? = nil) -> Draft {
        var d = Draft(plane: plane, support: support, scene: committed.mesh)
        d.snap = snapDefault
        d.snapOptions = currentSnapOptions
        d.showGuidePoints = showGuidePointsDefault
        d.showSnapHints = showSnapHintsDefault
        d.name = Self.sketchName(sketches ?? committed.sketches)
        return d
    }


    // Split the canvas into type-erased layers. A single ZStack of the sketch
    // pad, viewport, rails and floating editors overflows the device Debug stack
    // while instantiating ContentView.canvas.
    var canvas: some View {
        canvasRoot
        .overlay {
            if busy {
                ProgressView()
                    .padding(12)
                    .background(.regularMaterial, in: Circle())
                    .allowsHitTesting(false)
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
                    .onAppear {
                        ViewportFrameProbe.feedbackAt = ProcessInfo.processInfo.systemUptime
                        if ViewportFrameProbe.trackFeedback { ProgressDisplayProbe.start() }
                    }
#endif
            }
        }
        .overlay {
            if let entry = planeEntry {
                SketchPlaneEntryOverlay(entry: entry, size: canvasSize)
                    .frame(width: canvasSize.width, height: canvasSize.height)
            }
        }
        .overlay(alignment: .top) {
            if let active = draft, edit == nil, (sketchInspect3D || active.isViewRotated) {
                sketchViewRealignButton(active).padding(.top, 10)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .clipped()
    }

    var canvasRoot: some View {
        ZStack {
            AnyView(canvasPrimary)
            AnyView(canvasRails)
            AnyView(canvasEditors)
        }
    }

    var canvasPrimary: some View {
        ZStack {
            if let active = draft, edit == nil {
                if sketchInspect3D {
                    sketch3DInspectCanvas(active)
                }
                let binding = Binding<Draft>(get: { draft ?? active }, set: { if draft != nil { draft = $0 } })
                SketchPad(draft: binding, selectedRegion: $selectedRegion, shortcut: shortcut, onStroke: persistStroke,
                          onDimensionTap: dimensionTapped, preview:profileEdit != nil ? profilePreview : dimensionPreview, moving:$movingSketch,
                          onMove:{ editActiveSketch($0,hint:AppText.text("Geometry updated"),clearPicks:false) },
                          editing:dimensionPrompt,revision:committed.revision,document:ObjectIdentifier(session),
                          onToolTap: { pick, point in
                              if profileEdit?.tool == .rotate || profileEdit?.tool == .circularPattern {
                                  profileEdit?.u = String(format:"%.6f", locale:Locale(identifier:"en_US_POSIX"), point.u)
                                  profileEdit?.v = String(format:"%.6f", locale:Locale(identifier:"en_US_POSIX"), point.v)
                                  return
                              }
                              guard let pick else {
                                  clearSketchBlankSelection()
                                  return
                              }
                              if var input = profileEdit, input.tool == .mirror {
                                  guard input.chooseAxis(active,pick) else {
                                      input.value = ""
                                      profileEdit = input
                                      validatedEdit = nil
                                      profilePreview = nil
                                      profileError = AppText.text("Select a sketch line as the mirror axis")
                                      return
                                  }
                                  profileError = nil
                                  profileEdit = input
                                  return
                              }
                              guard profileEdit?.tool == .trim else { return }
                              profileEdit?.trimPath = []
                              profileEdit?.trimPick = pick
                              profileEdit?.hit = point
                          }, toolActive:profileEdit != nil || canvasToolsOpen || dimensionPrompt || shapeField != nil, toolInput:profileEdit,
                          onHandle: { next in
                              if profileEdit?.tool == next.tool { profileEdit = next }
                          }, primitive: primitive, projectionEdges: projectionEdges, showGrid: grid, splineMode: splineTool, splineKind: splineModeKind, onSplineStroke: splineStroke,
                          onSolverMovePreview: { source, command in
                              Rad3DCoreBridge.solveSketchPreviewIsolated(source, command: command)
                          },
                          allowsOrbit3D: !busy && !sketchOverlayOpen && !numericShapePrompt,
                          onOrbit3D: { state, delta in
                              handleSketchOrbit3D(state: state, delta: delta, active: active)
                          })
                    .opacity(sketchInspect3D ? 0 : 1)
                    .allowsHitTesting(!sketchInspect3D || sketch3DOrbitingFrom2D)
                    .accessibilityHidden(sketchInspect3D)
                    .disabled(busy)
                    .onAppear { startSketchEntryReveal() }
            } else {
                let mesh = viewportState.mesh ?? worldMesh
                let handles = moveAxes(mesh)
                Viewport(mesh: mesh, identity: viewportState.id, inputSnapshot: committed.id, grid: grid, surfaceStyle: surfaceStyle,
                         visibleEdges: visibleEdges, hiddenEdges: hiddenEdges, selection: $selection,
                         camera: $camera,
                         onShortcut: shortcut,
                         allowPull: !palette && !sketchPlaneMode && free && !busy && edit == nil && !pairMode, onPull: pullFace, faceCommand: faceCommand,
                         pullPreview: pullResult?.mesh, pullPreviewID: pullResult?.id,
                         onFailure: { failure = $0 },
                         sketchRegions: pickableSketches,
                         sweepSection: pairTool == .sweep ? pairPicks.first : nil,
                         pickingPair: pairMode,
                         pickingEdges: pendingEdgeTool != nil && edit == nil,
                         onRegionTap: { sketch, index, point in
                             if pairMode {
                                 pairTap(sketch, index, point)
                                 return
                             }
                             regionProfile = index
                             regionSketch = sketch
                             selection.multiple = false
                             selection.ids = []
                             pendingEdgeTool = nil
                             failure = nil
                             // Shapr3D: tapping a closed profile immediately
                             // activates Extrude; Pencil can then drag the arrow.
                             beginRegion(.extrude, sketch: sketch, profile: index, point:point)
                             edit?.amount = 0
                         },
                         onRegionMiss: {
                             if pairMode { return }
                             selection.multiple = false
                             selection.ids = []
                             selectedRegion = nil
                             if edit == nil {
                                 regionSketch = nil
                                 regionProfile = 0
                                 regionPoint = nil
                             }
                         },
                         onClearSelection: clearCanvasSelectionState,
                         onBlankPen: nil,
                         pickSketchPlanes: sketchPlaneMode,
                         onPlaneHover: { hoveredSketchPlane = $0 },
                         onSketchFaceHover: { hoveredSketchFace = $0 },
                         onSketchPlane: { index in
                             sketchPlaneMode = false
                             hoveredSketchPlane = nil
                             hoveredSketchFace = false
                             beginSketchEntry(plane: Int32(index))
                         },
                         onSketchFace: { id in
                             sketchPlaneMode = false
                             hoveredSketchPlane = nil
                             hoveredSketchFace = false
                             beginFaceSketchEntry(id)
                         },
                         moveHandles: handles, onMoveAxis: moveAxis,
                         onMateFace: edit?.op == .align && edit?.data.isEmpty == true ? pickMateFace : nil,
                         onRepairTap: edit?.repairInput == nil ? nil : pickRepairOption,
                         onMovePoint: pointMove && edit?.op == .move ? pickMovePoint : nil,
                         extrudeDragEnabled: free && !busy && (showExtrudeArrow || showEdgeArrow || showPushPullEditArrow),
                         extrudeNormal: showExtrudeArrow ? regionSketch?.plane.normalSIMD : (showEdgeArrow ? activeEdgeHandle?.outward : (showPushPullEditArrow ? activePushPullHandle?.normal : nil)),
                         onExtrudeCancel: {
                             if showExtrudeArrow || showPushPullEditArrow {
                                 changeDistance(extrudeDragBase)
                             } else if edgeDragging {
                                 edgeDragging = false
                                 edit = edgeDragInitialEdit
                                 edgeDragInitialEdit = nil
                             }
                         },
                         onExtrudeDragStart: {
                             if showExtrudeArrow || showPushPullEditArrow {
                                 extrudeDragBase = edit?.amount ?? 0
                             } else if showEdgeArrow {
                                 edgeDragBase = signedEdgeAmount
                                 edgeDragInitialEdit = edit
                                 edgeDragging = true
                             }
                         },
                         onExtrudeDrag: { delta in
                             if showExtrudeArrow || showPushPullEditArrow {
                                 let target = Camera.snapToGrid(extrudeDragBase + delta, step: current3DGridStep)
                                 changeDistance(target)
                             } else if edgeDragging || showEdgeArrow {
                                 if !edgeDragging {
                                     edgeDragBase = signedEdgeAmount
                                     edgeDragInitialEdit = edit
                                     edgeDragging = true
                                 }
                                 dragEdgeFilletChamfer(edgeDragBase + delta)
                             }
                         },
                         onExtrudeDragEnd: {
                             finishEdgeDrag()
                         },
                         dedicatedEdgeTool: edit?.op == .fillet || edit?.op == .chamfer,
                         allowsBlankWorldPenSketch: false,
                         onSelectionNotice: { notice in failure = notice },
                         onSelectionChange: { sel in
                             syncSelectionToEdit(sel)
                             dismissRegionCandidateForGeometrySelection()
                         })
                if let cmd = edit, cmd.op == .split, let bounds = solidBounds {
                    splitPlane(cmd,bounds.center,bounds.half,mesh)
                }
                if let handles { handles.overlay }
                if pointMove, edit?.op == .move, let start = moveStart {
                    Circle().stroke(Color.orange,lineWidth:3).frame(width:20,height:20)
                        .position(camera.project(start,mesh:mesh,viewport:canvasSize)).allowsHitTesting(false)
                }
                SketchOverlay(sketches: committed.sketches, camera: camera, mesh: mesh,
                              selectedSketchID: regionSketch?.id,
                              selectedProfile: regionSketch == nil ? nil : regionProfile,
                              showAxes: empty || viewportState.mesh == nil || sketchPlaneMode,
                              showHorizontalAxes: empty || viewportState.mesh == nil || sketchPlaneMode,
                              showConstructionPlanes: sketchPlaneMode,
                              hoveredPlane: hoveredSketchPlane,
                              extrudeArrowOrigin: showExtrudeArrow ? regionArrowOrigin : (showEdgeArrow ? activeEdgeHandle?.origin : (showFaceArrow ? activePushPullHandle?.origin : nil)),
                              extrudeArrowNormal: showExtrudeArrow ? regionSketch?.plane.normalSIMD : (showEdgeArrow ? activeEdgeHandle?.outward : (showFaceArrow ? activePushPullHandle?.normal : nil)),
                              extrudeArrowAmount: showExtrudeArrow ? (edit?.amount ?? 0) : (showEdgeArrow ? signedEdgeAmount : (showPushPullEditArrow ? (edit?.faceDisplacement ?? 0) : 0)),
                              pairPicks: pairMode ? pairPicks : [], sweepMode:pairTool == .sweep)
                    .allowsHitTesting(false)
                if pairMode, let anchor = pairControlAnchor {
                    pairHandle(anchor)
                        .disabled(busy)
                }
            }
        }
    }

    var canvasRails: some View {
        ZStack {
            AnyView(leftRail)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topTrailing : .topLeading)
                .padding(.top, SketchStyle.Chrome.topBarClearance)
                .padding(.horizontal, SketchStyle.Chrome.railOuterPadding)
                .padding(.bottom, SketchStyle.Chrome.railOuterPadding)
                .environment(\.railLabelFirst, leftHand)
            AnyView(rightRail)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topLeading : .topTrailing)
                .padding(.top, SketchStyle.Chrome.topBarClearance)
                .padding(.horizontal, SketchStyle.Chrome.railOuterPadding)
                .padding(.bottom, SketchStyle.Chrome.railOuterPadding)
                .environment(\.railLabelFirst, !leftHand)
        }
    }

    var canvasEditors: some View {
        ZStack {
            if numericShapePrompt, let active = draft {
                shapePad(active).disabled(busy)
            } else if canvasToolsOpen {
                canvasTooltip
                    .background(.regularMaterial, in:RoundedRectangle(cornerRadius:16))
                    .disabled(busy)
                    .frame(maxWidth:.infinity, maxHeight:.infinity, alignment:leftHand ? .topLeading : .topTrailing)
                    .padding(.horizontal, canvasSize.width > 540
                             ? SketchStyle.Chrome.railPanelWidth + SketchStyle.Chrome.railOuterPadding : 12)
                    .padding(.top, SketchStyle.Chrome.topBarClearance)
                    .padding(.bottom, 12)
            } else if let input = profileEdit, let active = draft {
                profilePanel(input, active).id(input.tool.rawValue + String(input.pattern?.id ?? -1))
            }
            if let active = draft, edit == nil, !sketchInspect3D, profileEdit == nil, !canvasToolsOpen { measureOverlay(movingSketch ?? active) }
            if inlineDistance, let cmd = edit {
                ExtrusionDimension(anchor: distanceAnchor(cmd, mesh: committed.mesh ?? worldMesh),
                    size: canvasSize, amount: cmd.amount,
                    removing: cmd.op == .cut || cmd.op == .through || (cmd.op == .pushPull && cmd.amount < 0),
                    error: failure, change: changeDistance,
                    accept: { if let edit, modelConfirmEnabled(edit) { runModel(edit) } },
                    cancel: cancelEditCommand,
                    selectType: cmd.sketchId != 0 ? setExtrusionType : nil,
                    allowTargetOps: currentBody > 0,
                    allowZeroAmount: cmd.op == .through,
                    openOnAppear: openExtrudePad,
                    onOpenedPad: { openExtrudePad = false })
                    .disabled(busy)
            }
            VStack(spacing: 6) {
                if let statusText {
                    Text(statusText)
                        .font(.footnote.weight(.medium))
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                        .multilineTextAlignment(.center)
                        .padding(.horizontal, 14).padding(.vertical, 8)
                        .background(
                            Capsule()
                                .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                                .overlay(Capsule().stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8))
                        )
                        .allowsHitTesting(false)
                }
                if !showingSketch {
                    bottomEntityBar
                }
            }
            .padding(.horizontal, SketchStyle.Chrome.railPanelWidth + SketchStyle.Chrome.railOuterPadding)
            .padding(.bottom, edit == nil ? 12 : 16)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom)
            if let cmd = edit, !inlineDistance {
                if let input = cmd.repairInput { repairMarkers(input, selected: cmd.repairChoice) }
                if cmd.repairInput != nil && cmd.repairChoice == nil {
                    EmptyView()
                } else if let modelNumber {
                    modelCalculator(modelNumber, cmd)
                } else {
                    modelFloatingControls(cmd)
                }
            }
            if edit == nil {
                sketchPlaneToolControls()
                edgeToolControls()
                idleArrowDimensionControls()
                if let active = draft, !sketchInspect3D, !active.paused, !pairMode, profileEdit == nil, !canvasToolsOpen,
                   !sketchPlaneMode, !active.selectedSplineEdges.isEmpty {
                    splineModeControls(active)
                }
            }
            if showLibrary {
                objectTooltip
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 16, style: .continuous))
                    .overlay(
                        RoundedRectangle(cornerRadius: 16, style: .continuous)
                            .stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8)
                    )
                    .shadow(color: Color(uiColor: SketchStyle.Chrome.shadowColor)
                                .opacity(SketchStyle.Chrome.shadowOpacity),
                            radius: 12, y: 4)
                    .disabled(busy)
                    .frame(maxWidth: .infinity, maxHeight: .infinity,
                           alignment: leftHand ? .topTrailing : .topLeading)
                    .padding(.horizontal, canvasSize.width > 540
                             ? SketchStyle.Chrome.railPanelWidth + SketchStyle.Chrome.railOuterPadding : 12)
                    .padding(.top, SketchStyle.Chrome.topBarClearance)
                    .padding(.bottom, 12)
            }
        }
    }

    @ViewBuilder var bottomEntityBar: some View {
        if !showingSketch {
            if edit == nil, let scene = viewportState.mesh,
               (!selection.ids.isEmpty || pendingEdgeTool != nil) {
                selectionTools(scene)
            } else if shown.stage > 0 || !shown.bodies.isEmpty {
                entitySummaryBar
            }
        }
    }

    var body: some View {
        let _ = syncAppearance()
        Group {
            if showHome {
                homeRoot
            } else {
                workspaceRoot
            }
        }
        .preferredColorScheme(preferredScheme)
        .onAppear { syncAppearance() }
        .onChange(of: appTheme) { _ in syncAppearance() }
        .onChange(of: systemColorScheme) { _ in
            if themePreference == .system { syncAppearance() }
        }
        .onChange(of: scenePhase) { phase in
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
            let args = ProcessInfo.processInfo.arguments
            let isAutomatedRun = args.contains { $0.hasPrefix("--verify-") || $0.hasPrefix("--show-") }
            // Document-host tests explicitly exercise the real background →
            // foreground transition before a system file URL arrives.
            let lifecycleTest = args.contains("--verify-document-host")
            guard !isAutomatedRun || lifecycleTest else { return }
#endif
            handleDocumentPhase(phase)
        }
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button(AppText.text("Done")) { field = nil }
            }
        }
        .sheet(isPresented: $showProjects, onDismiss: drainPendingFileAction) { projectBrowser }
        .sheet(isPresented: $showOpenSourceLicenses) { OpenSourceLicensesView() }
        .fileImporter(isPresented: $importingFile, allowedContentTypes: importMode.contentTypes,
                      allowsMultipleSelection: false, onCompletion: fileImporterResult)
        .sheet(item: $exporting) { item in
            ExportPicker(item: item) { result in
                exporting = nil
                Task { @MainActor in
                    await finishExportToFiles(item: item, result: result)
                }
            }
        }
        .alert(FileText.details.text, isPresented: $showingFileDiagnostic) {
            Button(FileText.close.text, role: .cancel) {}
        } message: { Text(fileDiagnostic ?? "") }
        .alert(FileText.saveLocal.text, isPresented: $naming) {
            TextField(FileText.name.text, text: $name)
            Button(FileText.cancel.text, role: .cancel) {}
            Button(FileText.save.text) { save(name, updating: false, independent: savingIndependentCopy) }
        }
        .alert(FileText.discardTitle.text, isPresented: $discardWarning) {
            if incoming != nil {
                if file == nil { TextField(FileText.name.text, text: $name) }
                Button(FileText.saveContinue.text) { continueIncoming(saveFirst: true) }
            }
            Button(FileText.cancel.text, role: .cancel) {
                cancelIncoming()
                pendingTransition = nil
                destination = nil
            }
            Button(FileText.discard.text, role: .destructive) {
                if incoming != nil { continueIncoming(saveFirst: false); return }
                let transition = pendingTransition
                pendingTransition = nil
                destination = nil
                switch transition {
                case .open(let url):
                    switchProject(url)
                case nil:
                    break
                }
            }
        } message: {
            Text(FileText.discardNote.text)
        }
        .alert(FileText.renameTitle.text, isPresented: $projectRenamePrompt) {
            TextField(FileText.name.text, text: $projectRenameText)
            Button(FileText.cancel.text, role: .cancel) { projectRenameTarget = nil }
            Button(FileText.rename.text) { commitProjectRename() }
        } message: {
            Text(FileText.renameNote.text)
        }
        .alert(FileText.trashTitle.text, isPresented: $projectTrashPrompt) {
            Button(FileText.cancel.text, role: .cancel) { projectTrashTargets = [] }
            Button(FileText.moveTrash.text, role: .destructive) { commitTrashProject(discardCurrent: trashNeedsDiscard) }
        } message: {
            Text(trashConfirmation)
        }
        .alert(AppText.text("Rename sketch"), isPresented: $renamePrompt) {
            TextField(AppText.text("Sketch name"), text: $renameText)
            Button(AppText.text("Cancel"), role: .cancel) { renameTarget = nil }
            Button(AppText.text("OK")) { confirmRename() }
        }
        .alert(FileText.stepTitle.text, isPresented: $stepImportNotice) {
            Button(FileText.cancel.text, role: .cancel) {}
            Button(FileText.stepChoice.text) { importMode = .step; importingFile = true }
        } message: {
            Text(FileText.stepNote.text)
        }
        // Canvas tool dismissal on sketch switch/resume runs synchronously inside
        // newSketch/editSketch/completeSketch/resumeSketch; a deferred .onChange here
        // would fire after the next await and close panels opened on the new draft.
        .onChange(of: edit.map { modelEditTargetKey($0) ?? "" }) { _ in modelNumber = nil }
        .onChange(of: edit) { updateModelPreview($0) }
        .onChange(of: selection.kind) { kind in
            if kind != .edge { pendingEdgeTool = nil }
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didReceiveMemoryWarningNotification)) { _ in
            releaseModelPreviews()
        }
        .onOpenURL { receiveDocument($0) }
        .onChange(of: busy) { _ in drainDocument() }
        .onChange(of: saving) { _ in drainDocument() }
        .task {
            await startupTasks()
            startupReady = true
            drainDocument()
        }
    }

    var homeRoot: some View {
        HomeView(
            projects: projects,
            folders: projectFolders,
            recoveries: recoveries,
            trashedProjects: trashedProjects,
            currentFile: hasEnteredWorkspace ? file : nil,
            activeDraft: activeHomeDraft,
            canResumeWorkspace: hasEnteredWorkspace,
            busy: busy || saving,
            failure: failure,
            message: message,
            leftHand: $leftHand,
            appTheme: $appTheme,
            versionDisplay: versionDisplay,
            onNewProject: newProjectFromHome,
            onResumeWorkspace: resumeWorkspaceFromHome,
            onOpenProject: openProjectFromHome,
            onDuplicateProject: copyProject,
            onRenameProject: beginRenameProject,
            onTrashProject: beginTrashProjects,
            onRestoreProject: restoreProjects,
            onDeleteTrashProject: { url in
                projectDeleteTarget = url
                projectDeletePrompt = true
            },
            onEmptyTrash: {
                projectEmptyTrashPrompt = true
            },
            onImportProject: {
                importMode = .project
                importingFile = true
            },
            onImportStep: {
                stepImportNotice = true
            },
            onCreateFolder: createFolderFromHome,
            onOpenLicenses: {
                showOpenSourceLicenses = true
            },
            onRefresh: {
                Task { @MainActor in try? await refreshProjectLists() }
            }
        )
        .confirmationDialog(FileText.deleteTitle.text, isPresented: $projectDeletePrompt,
                            presenting: projectDeleteTarget) { url in
            Button(FileText.deleteItem.text, role: .destructive) {
                projectDeleteTarget = nil
                performFile {
                    try await session.permanentlyDeleteTrash(url)
                    try await refreshProjectLists()
                    message = FileText.deleted.format(url.lastPathComponent)
                }
            }
            Button(FileText.cancel.text, role: .cancel) { projectDeleteTarget = nil }
        } message: { url in
            Text(FileText.deleteNote.format(url.deletingPathExtension().lastPathComponent))
        }
        .confirmationDialog(FileText.emptyTitle.text, isPresented: $projectEmptyTrashPrompt) {
            Button(FileText.emptyTrash.text, role: .destructive) {
                performFile {
                    try await session.emptyTrash()
                    try await refreshProjectLists()
                    message = FileText.emptied.text
                }
            }
            Button(FileText.cancel.text, role: .cancel) {}
        } message: {
            Text(FileText.emptyNote.text)
        }
    }

    var workspaceRoot: some View {
        canvas
            .onGeometryChange(for: CGSize.self) { $0.size } action: { canvasSize = $0 }
            .overlay(alignment: .top) {
                workspaceHeader
            }
    }

    var workspaceHeader: some View {
        HStack(spacing: 12) {
            HStack(spacing: 8) {
                Button {
                    openHome()
                } label: {
                    Image(systemName: "house")
                        .font(.system(size: 16, weight: .medium))
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                        .frame(width: 32, height: 32)
                        .contentShape(Rectangle())
                }
                .accessibilityLabel(AppText.text("Home"))
                .accessibilityIdentifier("workspace.home")
                .disabled(pulling || busy || saving || preview != nil || edit != nil)

                Rectangle()
                    .fill(Color(uiColor: SketchStyle.Chrome.railStroke))
                    .frame(width: 1, height: 18)

                HStack(spacing: 8) {
                    Text(title)
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    if !saveStatus.isEmpty {
                        Text(saveStatus)
                            .font(.caption.weight(.medium))
                            .lineLimit(1)
                            .foregroundStyle(recoveryFailed
                                             ? Color(uiColor: SketchStyle.Geometry.error)
                                             : Color(uiColor: SketchStyle.Chrome.railDetailForeground))
                            .layoutPriority(1)
                    }
                }
                .padding(.trailing, 6)
            }
            .padding(.horizontal, 6)
            .frame(height: SketchStyle.Chrome.topBarHeight)
            .background(
                RoundedRectangle(cornerRadius: 12, style: .continuous)
                    .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                    .overlay(
                        RoundedRectangle(cornerRadius: 12, style: .continuous)
                            .stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8)
                    )
            )
            .frame(maxWidth: 320, alignment: .leading)

            Spacer(minLength: 12)

            HStack(spacing: 2) {
                fileMenu
                settings
            }
            .padding(.horizontal, 4)
            .frame(height: SketchStyle.Chrome.topBarHeight)
            .background(
                RoundedRectangle(cornerRadius: 12, style: .continuous)
                    .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                    .overlay(
                        RoundedRectangle(cornerRadius: 12, style: .continuous)
                            .stroke(Color(uiColor: SketchStyle.Chrome.railStroke), lineWidth: 0.8)
                    )
            )
        }
        .padding(.horizontal, SketchStyle.Chrome.railOuterPadding)
        .padding(.top, SketchStyle.Chrome.railOuterPadding)
    }

    var settings: some View {
        Menu {
            Toggle(AppText.text("Left-handed tool layout"), isOn: $leftHand)
            Picker(AppText.text("Appearance"), selection: Binding(
                get: { themePreference.rawValue },
                set: { appTheme = AppThemePreference.parse($0).rawValue })) {
                Text(AppText.text("System")).tag(AppThemePreference.system.rawValue)
                Text(AppText.text("Light")).tag(AppThemePreference.light.rawValue)
                Text(AppText.text("Dark")).tag(AppThemePreference.dark.rawValue)
            }
            Divider()
            Text(versionDisplay).font(.caption).foregroundStyle(.secondary)
            Button(AppText.text("Open source licenses…")) { showOpenSourceLicenses = true }
        } label: {
            Image(systemName: "ellipsis")
                .font(.system(size: 16, weight: .medium))
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                .frame(width: 34, height: 34)
                .contentShape(Rectangle())
        }
        .accessibilityLabel(AppText.text("More"))
        .accessibilityIdentifier("workspace.more")
        .disabled(pulling || busy || saving || edit != nil || preview != nil)
    }


    // MARK: Startup and self-check entry points

    func handleDocumentPhase(_ phase: ScenePhase) {
        switch phase {
        case .background:
            returnedFromBackground = true
        case .active:
            if returnedFromBackground {
                returnedFromBackground = false
                if !importingFile && exporting == nil && incoming == nil && queuedDocument == nil {
                    showHome = true
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
                    publishDocumentHostState()
#endif
                    Task { try? await refreshProjectLists() }
                }
            }
        default:
            break
        }
    }

    func startupTasks() async {
        do {
            projects = try await session.projects()
            projectFolders = try await session.folders()
            recoveries = try await session.snapshots()
            trashedProjects = try await session.trashedProjects()
        }
        catch { failure = localizedCoreMessage(error) }
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        await runVerificationStartupTasks()
#endif
    }
}
#endif
