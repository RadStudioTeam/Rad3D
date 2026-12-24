import SwiftUI
import simd
import UniformTypeIdentifiers
import Darwin
import UIKit

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
/// Initialized when the app module loads; used only by startup timing probes.
private let rad3dProcessStamp = Date()
#endif

@main
struct Rad3DApp: App {
    init() {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        // Force the lazy global to capture app-init time, not first probe use.
        _ = rad3dProcessStamp
#endif
    }
    var body: some Scene { WindowGroup { ContentView() } }
}

#if !UI_PREVIEW
private struct ExportItem: Identifiable {
    let url: URL
    var id: URL { url }
}

private enum ImportMode { case project, step }

private func sameFilePath(_ a: URL?, _ b: URL?) -> Bool {
    guard let a, let b else { return false }
    return a.standardizedFileURL.resolvingSymlinksInPath().path
        == b.standardizedFileURL.resolvingSymlinksInPath().path
}

private struct ExportPicker: UIViewControllerRepresentable {
    let item: ExportItem
    let finished: (Bool) -> Void

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let finished: (Bool) -> Void
        init(_ finished: @escaping (Bool) -> Void) { self.finished = finished }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            finished(!urls.isEmpty)
        }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) { finished(false) }
    }

    func makeCoordinator() -> Coordinator { Coordinator(finished) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [item.url], asCopy: true)
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
}

private struct PlateState {
    var stage = 0
    var revision: UInt64 = 0
    var canRedo = false
    var canUndo = false
    var mesh: SceneMesh?
    var volume = 0.0
    var dimensions = ""
    var items: [ModelItem] = []
    var sketches: [SketchSnapshot] = []
    var bodies: [ModelItem] { items.filter { $0.feature == 0 } }
    let id = UUID()
}

private struct PlateCommand: Equatable {
    let action: Int
    let revision: UInt64
    let values: [Double]
}

private actor PlateSession {
    private var core = Rad3DCoreBridge()
    private var dimensions = ""
    private var pending: (PlateCommand, Rad3DCoreBridge, PlateState)?

    private var candidate: (ModelEdit, Rad3DCoreBridge, PlateState)?
    func discard() { pending = nil; candidate = nil }

    private func sketchSnapshots(_ bridge: Rad3DCoreBridge) throws -> [SketchSnapshot] {
        let json = try bridge.sketchesJSON()
        return try JSONDecoder().decode([SketchSnapshot].self, from: Data(json.utf8))
    }

    private func snapshot(_ next: Rad3DCoreBridge) throws -> PlateState {
        let items = try next.items().map(ModelItem.init)
        let visible = items.contains { $0.feature == 0 && $0.amount != 0 }
        let sketches = try sketchSnapshots(next)
        return PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                          mesh: visible ? SceneMesh(revision: next.revision(), buffers: try next.scene()) : nil,
                          volume: try next.volume().doubleValue, dimensions: "\(next.bodyCount()) 个实体",
                          items: items, sketches: sketches)
    }

    func apply(_ edit: ModelEdit, revision: UInt64, preview: Bool = false) throws -> PlateState {
        try Task.checkCancellation()
        guard revision == core.revision() else { throw CocoaError(.fileWriteFileExists) }
        if candidate?.0 != edit {
            let next: Rad3DCoreBridge
            if edit.op == .sweep {
                next = try core.sweep(fromSketch: NSInteger(edit.sketchId), profile: NSInteger(edit.profileA),
                                      sketch: NSInteger(edit.sketchIdB), profile: NSInteger(edit.profileB),
                                      revision: revision)
            } else if edit.op == .loft {
                next = try core.loft(fromSketch: NSInteger(edit.sketchId), profile: NSInteger(edit.profileA),
                                     sketch: NSInteger(edit.sketchIdB), profile: NSInteger(edit.profileB),
                                     revision: revision)
            } else if edit.sketchId != 0 {
                let operation: Int32
                switch edit.op {
                case .extrude, .revolve: operation = 0
                case .join: operation = 1
                case .cut: operation = 2
                case .through: operation = 3
                default: throw NSError(domain: "Rad3D", code: 4,
                    userInfo: [NSLocalizedDescriptionKey: "此操作不能使用草图对象"])
                }
                next = try core.formSketch(NSInteger(edit.sketchId), contour:edit.contour, operation: NSInteger(operation),
                                           form: edit.op == .revolve ? 1 : 0, amount: edit.amount,
                                           reverse: edit.amount < 0, body: NSInteger(edit.body),
                                           revision: revision)
            } else {
                next = try core.edit(edit.native, revision: revision, values: edit.data.map { NSNumber(value:$0) })
            }
            candidate = (edit, next, try snapshot(next))
        }
        try Task.checkCancellation()
        guard let (_, next, state) = candidate else { throw CancellationError() }
        if !preview { core = next; discard() }
        return state
    }

    func applySketch(_ command: SketchCommand, previewOnly: Bool = false, baseRevision: UInt64? = nil) throws -> PlateState {
        try Task.checkCancellation()
        let data = try JSONEncoder().encode(command)
        guard let json = String(data: data, encoding: .utf8) else { throw CocoaError(.coderInvalidValue) }
        let next = try core.sketchCommand(json, revision: baseRevision ?? core.revision())
        let state = try snapshot(next)
        if previewOnly { return state }
        core = next
        discard()
        return state
    }

    private func directory() throws -> URL {
        var folder = try FileManager.default.url(for: .applicationSupportDirectory, in: .userDomainMask,
                                                appropriateFor: nil, create: true).appendingPathComponent("Projects")
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        let process = ProcessInfo.processInfo
        if process.arguments.contains("--verify-kernel") || process.arguments.contains("--verify-reopen") ||
            process.arguments.contains("--verify-ui-flow") ||
            process.arguments.contains("--verify-file-delivery") ||
            process.arguments.contains("--verify-general-modeling") ||
            process.arguments.contains("--verify-step-import") ||
            process.arguments.contains("--verify-crash-resume") ||
            process.arguments.contains("--verify-undo-depth") ||
            process.arguments.contains("--verify-frame-rate") ||
            process.arguments.contains("--verify-startup-probe") ||
            process.arguments.contains("--verify-memory") ||
            process.arguments.contains("--verify-soak") ||
            process.arguments.contains("--verify-frame-rate-large") ||
            process.arguments.contains("--verify-input-latency"),
           let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) {
            folder.appendPathComponent(".tests/" + run.uuidString)
        }
#endif
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    private var recovery: (url:URL, revision:UInt64)?
    private func recoveryDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".recovery")
        try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true)
        return folder
    }
    func historyStats() -> (steps: Int, bytes: UInt64) {
        (core.historySteps, core.historyBytes)
    }

    func snapshots() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(at:recoveryDirectory(),
            includingPropertiesForKeys:[.contentModificationDateKey])
        return files.filter { $0.pathExtension == "rad3d" }.sorted {
            let a = try? $0.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            let b = try? $1.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            return (a ?? .distantPast) > (b ?? .distantPast)
        }
    }
    func checkpoint(_ title: String) throws -> [URL] {
        if let previous = recovery {
            if !FileManager.default.fileExists(atPath:previous.url.path) { recovery = nil }
            else if previous.revision == core.revision() { return try snapshots() }
        }
        let containsSketch = try !sketchSnapshots(core).isEmpty
        if core.bodyCount() == 0 && !containsSketch {
            if let previous = recovery {
                do { try FileManager.default.removeItem(at:previous.url) }
                catch CocoaError.fileNoSuchFile { }
                recovery = nil
            }
        } else {
            let stem = String(title.prefix(28)) + " · " + Date().formatted(.dateTime.month().day().hour().minute().second())
                .replacingOccurrences(of:"/",with:"-").replacingOccurrences(of:":",with:"-")
                + " " + String(UUID().uuidString.prefix(6))
            let url = try recovery?.url ?? recoveryDirectory().appendingPathComponent(stem).appendingPathExtension("rad3d")
            try core.saveProject(url.path,create:recovery == nil,revision:recovery?.revision ?? 0)
            recovery = (url,core.revision())
        }
        return try snapshots()
    }

    func projects() throws -> [URL] {
        try FileManager.default.contentsOfDirectory(at: directory(), includingPropertiesForKeys: nil,
                                                   options: .skipsHiddenFiles)
            .filter { $0.pathExtension == "rad3d" }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    private func trashDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".trash")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    func trashedProjects() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(at: trashDirectory(),
                                                               includingPropertiesForKeys: nil,
                                                               options: .skipsHiddenFiles)
        return files.filter { $0.pathExtension == "rad3d" }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    private func validatedProjectStem(_ raw: String) throws -> String {
        var stem = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if stem.lowercased().hasSuffix(".rad3d") { stem.removeLast(6) }
        guard !stem.isEmpty, !stem.hasPrefix("."), !stem.hasSuffix("."), stem.utf8.count <= 220,
              stem.rangeOfCharacter(from: .controlCharacters.union(CharacterSet(charactersIn: "/\\:*?\"<>|"))) == nil else {
            throw NSError(domain: "Rad3D", code: 3, userInfo: [NSLocalizedDescriptionKey: "请输入有效的工程名称"])
        }
        return stem
    }

    func save(_ name: String, diskRevision: UInt64?) throws -> URL {
        let stem = try validatedProjectStem(name)
        let url = try directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        try core.saveProject(url.path, create: diskRevision == nil, revision: diskRevision ?? 0)
        return url
    }

    private func projectStem(_ raw: String) -> String {
        let invalid = CharacterSet.controlCharacters.union(CharacterSet(charactersIn: "/\\:*?\"<>|"))
        var stem = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            .components(separatedBy: invalid).filter { !$0.isEmpty }.joined(separator: "-")
        if stem.isEmpty { stem = "工程" }
        if stem.utf8.count > 180 {
            var capped = ""
            var bytes = 0
            for character in stem {
                let size = String(character).utf8.count
                if bytes + size > 180 { break }
                capped.append(character)
                bytes += size
            }
            stem = capped.isEmpty ? "工程" : capped
        }
        return stem
    }

    /// Writes a self-contained project snapshot to a temporary file suitable
    /// for UIDocumentPicker export. The live project and its file association
    /// are unchanged; a cancelled or failed picker leaves the original intact.
    func exportProjectCopy(named name: String) throws -> URL {
        let folder = FileManager.default.temporaryDirectory
            .appendingPathComponent("rad3d-export-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
        let url = folder.appendingPathComponent(projectStem(name)).appendingPathExtension("rad3d")
        do {
            try core.saveProject(url.path, create: true, revision: 0)
            return url
        } catch {
            try? FileManager.default.removeItem(at: folder)
            throw error
        }
    }

    /// Validates a project chosen in the system document picker and copies it
    /// into the app's writable Projects directory without overwriting existing
    /// names. The source file is never modified. Returns the imported URL.
    func importProject(from source: URL) throws -> URL {
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        guard source.pathExtension.lowercased() == "rad3d" else {
            throw NSError(domain: "Rad3D", code: 5,
                          userInfo: [NSLocalizedDescriptionKey: "请选择 .rad3d 工程文件"])
        }
        _ = try Rad3DCoreBridge().openProject(source.path)
        let fm = FileManager.default
        let base = projectStem(source.deletingPathExtension().lastPathComponent)
        var suffix = 2
        var destination = try directory().appendingPathComponent(base).appendingPathExtension("rad3d")
        while fm.fileExists(atPath: destination.path) {
            destination = try directory().appendingPathComponent("\(base)-导入\(suffix)")
                .appendingPathExtension("rad3d")
            suffix += 1
        }
        try fm.copyItem(at: source, to: destination)
        return destination
    }

    /// Imports STEP/STP solids into the current general project. OCCT converts
    /// the file's declared units to mm; the source file is read-only. The
    /// resulting state is dirty against the current project file until saved.
    func importStep(from source: URL) throws -> PlateState {
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        let ext = source.pathExtension.lowercased()
        guard ext == "step" || ext == "stp" else {
            throw NSError(domain: "Rad3D", code: 6,
                          userInfo: [NSLocalizedDescriptionKey: "请选择 .step 或 .stp 文件"])
        }
        let next = try core.importSTEP(source.path, revision: core.revision())
        let state = try snapshot(next)
        core = next
        discard()
        return state
    }

    /// Imports an STL mesh (millimetres) as a single mesh body. Used by the
    /// Q01 high-poly viewport probe; it does not change the STEP import path.
    func importSTL(from source: URL) throws -> PlateState {
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        guard source.pathExtension.lowercased() == "stl" else {
            throw NSError(domain: "Rad3D", code: 6,
                          userInfo: [NSLocalizedDescriptionKey: "请选择 .stl 文件"])
        }
        let next = try core.importSTL(source.path, revision: core.revision())
        // Mesh bodies intentionally have no exact B-rep properties, so the
        // regular snapshot (which asks for exact volume) cannot be used here.
        // Build the state from the same scene/items and a signed mesh volume.
        let items = try next.items().map(ModelItem.init)
        let sketches = try sketchSnapshots(next)
        let scene = SceneMesh(revision: next.revision(), buffers: try next.scene())
        let state = PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                               mesh: scene, volume: meshVolume(scene),
                               dimensions: "\(next.bodyCount()) 个实体（STL 网格）",
                               items: items, sketches: sketches)
        core = next
        recovery = nil
        discard()
        return state
    }

    private func meshVolume(_ mesh: SceneMesh) -> Double {
        guard let data = mesh.buffers["vertices"] else { return 0 }
        return data.withUnsafeBytes { raw -> Double in
            let values = raw.bindMemory(to: Float.self)
            var volume = 0.0
            for i in stride(from: 0, to: values.count, by: 9) {
                let ax = Double(values[i]), ay = Double(values[i + 1]), az = Double(values[i + 2])
                let bx = Double(values[i + 3]), by = Double(values[i + 4]), bz = Double(values[i + 5])
                let cx = Double(values[i + 6]), cy = Double(values[i + 7]), cz = Double(values[i + 8])
                volume += ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx)
            }
            return abs(volume) / 6
        }
    }

    /// Copies an existing project into a uniquely named sibling. The source
    /// file is not modified and the live project association stays untouched.
    func copyProject(_ url: URL) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let base = projectStem(url.deletingPathExtension().lastPathComponent) + "-副本"
        var destination = try directory().appendingPathComponent(base).appendingPathExtension("rad3d")
        var suffix = 2
        while fm.fileExists(atPath: destination.path) {
            destination = try directory().appendingPathComponent("\(base)\(suffix)")
                .appendingPathExtension("rad3d")
            suffix += 1
        }
        try fm.copyItem(at: url, to: destination)
        return destination
    }

    /// Renames a project file in place. An existing sibling name is rejected
    /// rather than overwritten; the caller updates `file` if it was open.
    func renameProject(_ url: URL, to raw: String) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let stem = try validatedProjectStem(raw)
        let destination = try directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        if sameFilePath(destination, url) { return url }
        if fm.fileExists(atPath: destination.path) {
            throw NSError(domain: "Rad3D", code: 4,
                          userInfo: [NSLocalizedDescriptionKey: "同名工程已存在，请换一个名称"])
        }
        try fm.moveItem(at: url, to: destination)
        return destination
    }

    /// Moves a project into the hidden `.trash` folder so it can be restored.
    func moveProjectToTrash(_ url: URL) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let trash = try trashDirectory()
        let base = projectStem(url.deletingPathExtension().lastPathComponent)
        var destination = trash.appendingPathComponent(base).appendingPathExtension("rad3d")
        var suffix = 2
        while fm.fileExists(atPath: destination.path) {
            destination = trash.appendingPathComponent("\(base)-\(suffix)")
                .appendingPathExtension("rad3d")
            suffix += 1
        }
        try fm.moveItem(at: url, to: destination)
        return destination
    }

    /// Restores a trashed project, avoiding collisions with active projects.
    func restoreProject(_ url: URL) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let base = projectStem(url.deletingPathExtension().lastPathComponent)
        var destination = try directory().appendingPathComponent(base).appendingPathExtension("rad3d")
        var suffix = 2
        while fm.fileExists(atPath: destination.path) {
            destination = try directory().appendingPathComponent("\(base)-已恢复\(suffix)")
                .appendingPathExtension("rad3d")
            suffix += 1
        }
        try fm.moveItem(at: url, to: destination)
        return destination
    }

    /// Permanently deletes one project from the app trash. Only files that
    /// actually live in the app's `.trash` folder are accepted.
    func permanentlyDeleteTrash(_ url: URL) throws {
        let fm = FileManager.default
        guard url.pathExtension.lowercased() == "rad3d", fm.fileExists(atPath: url.path),
              sameFilePath(url.deletingLastPathComponent(), try trashDirectory()) else {
            throw CocoaError(.fileNoSuchFile)
        }
        try fm.removeItem(at: url)
    }

    func emptyTrash() throws {
        for url in try trashedProjects() { try permanentlyDeleteTrash(url) }
    }

    func load(_ url: URL) throws -> (PlateState, [[String]]) {
        let opened = try core.openProject(url.path)
        let p = opened.plateValues.map { $0.doubleValue }
        if p.isEmpty {
            let state = try snapshot(opened)
            core = opened
            recovery = nil
            discard()
            return (state, [["80","50","6"],["40","25","10"],["3"]])
        }
        guard p.count >= 3 else { throw CocoaError(.fileReadCorruptFile) }
        let size = p.prefix(3).map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
        let state = PlateState(stage: opened.stage, revision: opened.revision(),
                               mesh: SceneMesh(revision: opened.revision(), buffers: try opened.scene()),
                               volume: try opened.volume().doubleValue, dimensions: size)
        let hole = p.count >= 6 ? Array(p[3...5]) : [p[0]/2,p[1]/2,min(10,min(p[0],p[1])/2)]
        let params = [Array(p.prefix(3)),hole,[p.count == 7 ? p[6] : 3]].map { $0.map { String($0) } }
        core = opened
        recovery = nil
        dimensions = size
        pending = nil
        return (state, params)
    }

    func export(_ name: String, format: String) throws -> URL {
        let temp = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: false)
        let url = temp.appendingPathComponent(name).appendingPathExtension(format)
        do {
            try core.exportProject(url.path, format: format == "step" ? 1 : 2)
            return url
        } catch {
            try? FileManager.default.removeItem(at: temp)
            throw error
        }
    }

    func run(_ command: PlateCommand, preview: Bool) throws -> PlateState {
        guard core.revision() == command.revision else {
            throw NSError(domain: "Rad3D", code: 2, userInfo: [NSLocalizedDescriptionKey: "工程已更新，请重新确认"])
        }
        if pending?.0 != command {
            let v = command.values + [0,0,0]
            let next = try core.candidate(command.action, revision: command.revision, a: v[0], b: v[1], c: v[2])
            let size = command.action == 1
                ? command.values.map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
                : dimensions
            var state = PlateState(stage: next.stage, revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                                   volume: try next.volume().doubleValue, dimensions: size)
            if next.bodyCount() > 0 {
                state.mesh = SceneMesh(revision: state.revision, buffers: try next.scene())
            }
            pending = (command, next, state)
        }
        guard let (_, candidate, state) = pending else { throw CancellationError() }
        try Task.checkCancellation()
        if !preview {
            core = candidate
            dimensions = state.dimensions
            pending = nil
        }
        return state
    }

    #if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func sample() throws -> PlateState {
        let block = ModelEdit(op:.extrude,data:[0,0,80,50])
        let staged = try apply(block,revision:0,preview:true)
        let base = try apply(block,revision:0)
        guard staged.id == base.id, let scene = base.mesh,
              let top = scene.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.999 }) else { throw CocoaError(.coderInvalidValue) }
        let id = PickID(UInt32(top.body),UInt32(top.element))
        let hole = ModelEdit(op:.through,body:Int32(id.x),face:Int32(id.y),plane:3,
                             profile:1,data:[40,25,10])
        let cut = try apply(hole,revision:base.revision)
        guard let mesh = cut.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"]
            else { throw CocoaError(.coderInvalidValue) }
        var edges = Set<Double>()
        for i in 0..<(refs.count/8) {
            func coord(_ j:Int) -> Float { lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset:i*24+j*4,as:Float.self) } }
            if (coord(0) == 0 || coord(0) == 80) && abs(coord(2)-coord(5))>5.99 {
                edges.insert(Double(refs.withUnsafeBytes { $0.loadUnaligned(fromByteOffset:i*8+4,as:UInt32.self) }))
            }
        }
        guard edges.count == 4 else { throw CocoaError(.coderInvalidValue) }
        let round = ModelEdit(op:.fillet,body:Int32(id.x),amount:3,data:edges.sorted())
        let final = try apply(round,revision:cut.revision)
        let back = try apply(ModelEdit(op:.undo),revision:final.revision)
        let restored = try apply(ModelEdit(op:.redo),revision:back.revision)
        guard abs(back.volume-cut.volume)<1e-5, abs(restored.volume-23482.407105255374)<1e-5,
              restored.items.count == 7 else { throw CocoaError(.coderInvalidValue) }
        return restored
    }

    private func verifyProfileTools() async throws -> Bool {
        var d = Draft()
        let size = CGSize(width:800,height:600)
        var rotated = Draft()
        rotated.center = CGPoint(x:10,y:0)
        rotated.scale = 1
        rotated.rotation = .pi/2
        rotated.offset = .zero
        var trace = ProfileEdit(.trim)
        trace.trimPath = [SketchUV(u:0,v:0),SketchUV(u:10,v:0)]
        let tail = rotated.canvasAnchor(size,tool:trace)
        guard abs(tail.x-400)<0.001, abs(tail.y-300)<0.001 else { return false }
        let origin = rotated.canvasAnchor(size)
        guard abs(origin.x-400)<0.001, abs(origin.y-250)<0.001 else { return false }
        for point in [origin,.zero,CGPoint(x:800,y:600),CGPoint(x:780,y:300)] {
            let tools = ProfileHandleControls.position(point,in:size,extent:CGSize(width:240,height:126),gap:32)
            guard (228...572).contains(tools.x), (63...537).contains(tools.y),
                  abs(tools.y-point.y) >= 95 else { return false }
            let pad = DimensionPad.position(point,in:size)
            guard (256...544).contains(pad.x), (148...452).contains(pad.y),
                  abs(point.x-pad.x)>148 || abs(point.y-pad.y)>148 else { return false }
        }
        let cells = PlateSession()
        var circles = Draft()
        circles.name = "同心圆选区"
        circles.addCircle(center:SketchUV(u:0,v:0),radius:5)
        circles.addCircle(center:SketchUV(u:0,v:0),radius:10)
        let baseCells = try await cells.applySketch(.put(circles))
        guard let sk = baseCells.sketches.first, sk.parents == [1,-1],
              pickedContour([0,1],parents:sk.parents) == 0 else { return false }
        var cmd = ModelEdit(op:.extrude,sketchId:sk.id,contour:1,amount:10)
        let annulus = try await cells.apply(cmd,revision:baseCells.revision,preview:true)
        cmd.contour = 0
        let disk = try await cells.apply(cmd,revision:baseCells.revision)
        guard abs(annulus.volume-750*Double.pi)<1e-5, abs(disk.volume-250*Double.pi)<1e-5 else { return false }
        d.name = "轮廓工具"
        d.addSegment(from:SketchUV(u:-10,v:0), to:SketchUV(u:10,v:0), through:nil)
        d.addCircle(center:SketchUV(u:0,v:0), radius:5)
        let trial = PlateSession()
        let base = try await trial.applySketch(.put(d))
        guard let snapshot = base.sketches.first else { return false }
        d.apply(snapshot)
        let edge = SketchPick(kind:.edge, contour:0, index:0)
        var emptySketch = Draft()
        emptySketch.id = 1
        emptySketch.picks = [edge]
        guard !emptySketch.canStartPattern, !d.canStartPattern else { return false }
        d.picks = [edge]
        guard d.canStartPattern else { return false }
        var offset = ProfileEdit(.offset)
        let firstKnob = d.canvasAnchor(size,tool:offset)
        offset.value = "8"
        let movedKnob = d.canvasAnchor(size,tool:offset)
        guard abs(hypot(movedKnob.x-firstKnob.x,movedKnob.y-firstKnob.y)-30*d.scale)<0.001 else { return false }
        for tool in ProfileTool.allCases {
            var input = ProfileEdit(tool)
            input.trimPick = edge
            input.hit = SketchUV(u:0,v:0)
            if tool == .mirror || tool == .circularPattern { input.u = "30" }
            if tool == .translate { input.u = "3" }
            guard let cmd = input.command(d) else { return false }
            let preview = try await trial.applySketch(cmd, previewOnly:true, baseRevision:base.revision)
            if tool == .translate {
                guard preview.sketches.first?.profiles.first?.start.u == -7 else { return false }
                continue
            }
            if tool == .rotate {
                guard let profiles = preview.sketches.first?.profiles, profiles.count == 2,
                      profiles[0].start.distance(to:SketchUV(u:0,v:-10)) < 1e-7 else { return false }
                continue
            }
            let expected = tool == .linearPattern || tool == .circularPattern ? 5 : 3
            guard preview.sketches.first?.profiles.count == expected else { return false }
        }
        for tool in [ProfileTool.translate, .rotate, .linearPattern, .circularPattern, .offset] {
            var input = ProfileEdit(tool)
            switch tool {
            case .translate: input.copyOriginal = true; input.u = "24"
            case .rotate: input.copyOriginal = true
            case .linearPattern:
                input.setTotal(true)
                guard Double(input.u) == 60 else { return false }
                input.count = 5
            case .circularPattern:
                input.u = "30"
                input.setTotal(true)
                guard Double(input.value) == 360 else { return false }
                input.count = 6
            case .offset: input.setSingle(true,draft:d)
            default: return false
            }
            guard let cmd = input.command(d) else { return false }
            let state = try await trial.applySketch(cmd,previewOnly:true,baseRevision:base.revision)
            guard let profiles = state.sketches.first?.profiles, profiles.first == d.profiles.first,
                  let last = profiles.last else { return false }
            switch tool {
            case .translate: guard profiles.count == 3, last.start.u == 14 else { return false }
            case .rotate: guard profiles.count == 3, abs(last.start.v+10)<1e-7 else { return false }
            case .linearPattern: guard profiles.count == 6, last.start.u == 50 else { return false }
            case .circularPattern: guard profiles.count == 7, abs(last.start.u-10)<1e-7 else { return false }
            case .offset: guard cmd.action == "offsetEdge", last.start.v == 2 else { return false }
            default: return false
            }
        }
        var sweep = ProfileEdit(.trim)
        sweep.trimPath = [SketchUV(u:0,v:-2),SketchUV(u:0,v:2)]
        guard let cut = sweep.command(d) else { return false }
        let swept = try await trial.applySketch(cut,previewOnly:true,baseRevision:base.revision)
        guard swept.sketches.first?.profiles.count == 3 else { return false }
        let other = PlateSession()
        var array = ProfileEdit(.linearPattern)
        array.selectDirection(true)
        array.count = 3
        array.u = "3"
        array.v = "12"
        var fresh = Draft(snapshot:snapshot)
        fresh.id = 0
        let original = try await other.applySketch(.put(fresh))
        guard let newSnapshot = original.sketches.first else { return false }
        var work = Draft(snapshot:newSnapshot)
        work.picks = [edge]
        guard let create = array.command(work) else { return false }
        let made = try await other.applySketch(create)
        guard made.sketches.first?.profiles.count == 13 else { return false }
        let path = try await other.exportProjectCopy(named:"阵列回读")
        defer { try? FileManager.default.removeItem(at:path.deletingLastPathComponent()) }
        let reopened = PlateSession()
        let (loaded,_) = try await reopened.load(path)
        guard let persisted = loaded.sketches.first, let record = persisted.patterns?.first,
              record.count2 == 3, record.u2 == 3 else { return false }
        work.apply(persisted)
        var continuation = work
        let end = continuation.profiles[record.first].end
        continuation.activeContour = record.first
        continuation.addSegment(from:end,to:SketchUV(u:end.u,v:end.v+5),through:nil)
        guard continuation.profiles.count == 14, continuation.profiles[record.first].chain.count == 1 else { return false }
        work.picks = [SketchPick(kind:.edge,contour:2,index:0)]
        var revised = ProfileEdit(pattern:record)
        revised.count = 2
        guard work.selectedPatterns.count == 1, let edit = revised.command(work) else { return false }
        let resized = try await reopened.applySketch(edit)
        guard resized.sketches.first?.profiles.count == 7 else { return false }
        let back = try await reopened.apply(ModelEdit(op:.undo),revision:resized.revision)
        guard back.sketches.first == persisted else { return false }
        var trim = ProfileEdit(.trim)
        trim.trimPick = edge
        trim.hit = SketchUV(u:0,v:0)
        guard let cmd = trim.command(d) else { return false }
        let changed = try await trial.applySketch(cmd, baseRevision:base.revision)
        let restored = try await trial.apply(ModelEdit(op:.undo), revision:changed.revision)
        return restored.sketches.first == snapshot
    }

    /// Sketch style token contract: the derived DOF fields decode into the
    /// definition-state cue, and a construction flag round-trips as data while
    /// keeping the contour unformable. This is a state-level check, not a
    /// screenshot/colour comparison.
    private func verifySketchStyleRules() async throws -> Bool {
        let probe = PlateSession()
        var rect = Draft()
        rect.name = "样式规则验证"
        let points = [SketchUV(u: 0, v: 0), SketchUV(u: 30, v: 0),
                      SketchUV(u: 30, v: 20), SketchUV(u: 0, v: 20),
                      SketchUV(u: 0, v: 0)]
        for (a, b) in zip(points, points.dropFirst()) {
            rect.addSegment(from: a, to: b, through: nil)
        }
        guard rect.ready, rect.constraints.isEmpty else { return false }
        var state = try await probe.applySketch(.put(rect))
        let snapshot = state.sketches.first(where: { $0.name == rect.name })
        guard let snapshot, snapshot.remainingDof == 8, snapshot.overConstrained == false,
              snapshot.definitionState == .underDefined else { return false }
        var marked = Draft(snapshot: snapshot)
        marked.profiles[0].construction = true
        var command = SketchCommand.put(marked)
        command.action = "reshape"
        state = try await probe.applySketch(command, baseRevision: state.revision)
        guard let constructed = state.sketches.first(where: { $0.id == snapshot.id }),
              constructed.profiles.first?.isConstruction == true else { return false }
        var refused = false
        do {
            _ = try await probe.apply(ModelEdit(op: .extrude, sketchId: snapshot.id, amount: 2),
                                      revision: state.revision)
        } catch { refused = true }
        guard refused else { return false }
        let undone = try await probe.apply(ModelEdit(op: .undo), revision: state.revision)
        guard undone.sketches.first(where: { $0.id == snapshot.id })?.profiles.first?.isConstruction != true else {
            return false
        }
        var synthetic = snapshot
        synthetic.remainingDof = 2
        synthetic.overConstrained = false
        guard synthetic.definitionState == .fullyDefined else { return false }
        synthetic.overConstrained = true
        guard synthetic.definitionState == .error else { return false }
        await probe.discard()
        return true
    }

    private func verifySketchSupportPlane() async throws -> Bool {
        let session = PlateSession()
        var base = Draft()
        base.name = "支撑面底座"
        let corners = [SketchUV(u:0,v:0),SketchUV(u:40,v:0),SketchUV(u:40,v:30),SketchUV(u:0,v:30)]
        for i in corners.indices {
            base.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil)
        }
        let storedBase = try await session.applySketch(.put(base))
        guard let baseSnapshot = storedBase.sketches.first,
              baseSnapshot.support?.kind == "datum", baseSnapshot.support?.plane == 0 else { return false }
        let raised = try await session.apply(
            ModelEdit(op:.extrude, sketchId:baseSnapshot.id, contour:0, amount:10),
            revision:storedBase.revision)
        guard abs(raised.volume-12000)<1e-5,
              let top = raised.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 && $0.z > 9.9 })
        else { return false }
        let faceID = PickID(UInt32(top.body), UInt32(top.element))
        var hole = Draft(plane:3, support:faceID, scene:raised.mesh)
        hole.name = "顶面圆槽"
        hole.addCircle(center:SketchUV(u:20,v:15), radius:5)
        guard abs(hole.plane.origin[2]-10)<1e-5, hole.supportPayload?.kind == "face" else { return false }
        let storedHole = try await session.applySketch(.put(hole))
        guard let holeSnapshot = storedHole.sketches.first(where:{ $0.id != baseSnapshot.id }),
              let holeInfo = holeSnapshot.support, holeInfo.kind == "face",
              holeInfo.body == Int(top.body), holeInfo.face == Int(top.element),
              abs(holeSnapshot.plane.origin[2]-10)<1e-5,
              let restored = Optional(Draft(snapshot:holeSnapshot)),
              restored.planeIndex == 3, restored.support == faceID else { return false }
        let pocketed = try await session.apply(
            ModelEdit(op:.cut, body:Int32(top.body), sketchId:holeSnapshot.id, contour:0, amount:4),
            revision:storedHole.revision)
        let initial = 12000-25*Double.pi*4
        guard abs(pocketed.volume-initial)<1e-4,
              let cutSketch = pocketed.sketches.first(where:{ $0.id == holeSnapshot.id }),
              cutSketch.support?.kind == "face",
              abs(cutSketch.plane.origin[2]-10)<1e-5,
              let feature = pocketed.items.first(where:{ $0.operation == .extrude }) else { return false }
        let taller = try await session.apply(
            ModelEdit(op:.update, face:feature.feature, amount:20), revision:pocketed.revision)
        let moved = 40.0*30.0*20.0-25*Double.pi*4
        guard abs(taller.volume-moved)<1e-4,
              let movedSketch = taller.sketches.first(where:{ $0.id == holeSnapshot.id }),
              movedSketch.support?.kind == "face",
              abs(movedSketch.plane.origin[2]-20)<1e-5,
              let movedTop = taller.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 && $0.z > 19.9 }),
              abs(movedTop.z-20)<1e-5 else { return false }
        let undone = try await session.apply(ModelEdit(op:.undo), revision:taller.revision)
        guard abs(undone.volume-initial)<1e-4,
              abs((undone.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-10)<1e-5
        else { return false }
        let redone = try await session.apply(ModelEdit(op:.redo), revision:undone.revision)
        guard abs(redone.volume-moved)<1e-4,
              abs((redone.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-20)<1e-5
        else { return false }
        let url = try await session.save("支撑面验证", diskRevision:nil)
        let reopened = PlateSession()
        let (loaded,_) = try await reopened.load(url)
        guard abs(loaded.volume-moved)<1e-4,
              let loadedSketch = loaded.sketches.first(where:{ $0.id == holeSnapshot.id }),
              loadedSketch.support?.kind == "face", loadedSketch.support?.body == Int(top.body),
              abs(loadedSketch.plane.origin[2]-20)<1e-5,
              let loadedExtrude = loaded.items.first(where:{ $0.operation == .extrude }) else { return false }
        let final = try await reopened.apply(
            ModelEdit(op:.update, face:loadedExtrude.feature, amount:30), revision:loaded.revision)
        guard abs(final.volume-(40.0*30.0*30.0-25*Double.pi*4))<1e-4,
              abs((final.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-30)<1e-5
        else { return false }
        return true
    }

    private func verifyAdvancedSolids() async throws -> Bool {
        let session = PlateSession()
        func apply(_ cmd: ModelEdit,revision: UInt64,preview: Bool = false) async throws -> PlateState {
            do { return try await session.apply(cmd,revision:revision,preview:preview) }
            catch { throw NSError(domain:"Rad3D",code:1,userInfo:[NSLocalizedDescriptionKey:cmd.op.label + " " + error.localizedDescription]) }
        }
        let box = try await apply(ModelEdit(op:.extrude,amount:10,data:[0,0,10,10]),revision:0)
        guard let a = box.bodies.first?.body else { return false }
        let split = ModelEdit(op:.split,body:a,amount:0,tilted:true,azimuth:35,inclination:60)
        let preview = try await apply(split,revision:box.revision,preview:true)
        let halves = try await apply(split,revision:box.revision)
        guard preview.bodies.count == 2, abs(halves.volume-1000)<0.001,
              let b = halves.bodies.first(where:{$0.body != a})?.body,
              let faces = halves.mesh?.metrics,
              let source = faces.first(where:{$0.kind == 0 && $0.body == a && $0.nx < -0.99}),
              let target = faces.first(where:{$0.kind == 0 && $0.body == b && $0.nz > 0.99}) else { return false }
        let mate = ModelEdit(op:.align,body:a,amount:0,
                             data:[Double(b),Double(source.element),Double(target.element)])
        let joined = try await apply(mate,revision:halves.revision)
        let scale = ModelEdit(op:.scale,body:b,independent:true,factors:SIMD3(2,3,0.5))
        let scaled = try await apply(scale,revision:joined.revision)
        guard abs(scaled.volume-2000)<0.01 else { return false }
        let round = ModelEdit(op:.extrude,profile:1,amount:10,data:[40,25,10])
        let cylinder = try await apply(round,revision:scaled.revision)
        guard let c = cylinder.bodies.first(where:{$0.body != a && $0.body != b})?.body,
              let side = cylinder.mesh?.metrics.first(where:{$0.kind == 0 && $0.body == c && abs($0.nz)<0.1})
        else { return false }
        let offset = ModelEdit(op:.offsetFaces,body:c,amount:1,data:[Double(side.element)])
        let result = try await apply(offset,revision:cylinder.revision)
        guard abs(result.volume-cylinder.volume-110*Double.pi)<0.01 else { return false }
        let url = try await session.exportProjectCopy(named:"斜切贴合回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let (loaded,_) = try await PlateSession().load(url)
        return loaded.bodies.count == 3 && abs(loaded.volume-result.volume)<0.01
    }

    private func verifyDirectSolids() async throws -> Bool {
        let session = PlateSession()
        let box = try await session.apply(ModelEdit(op:.extrude,data:[0,0,80,50]),revision:0)
        guard let a = box.bodies.first?.body else { return false }
        let split = ModelEdit(op:.split,body:a,amount:0)
        let preview = try await session.apply(split,revision:box.revision,preview:true)
        let parts = try await session.apply(split,revision:box.revision)
        guard preview.bodies.count == 2, abs(parts.volume-box.volume)<1e-4,
              let b = parts.bodies.first(where:{$0.body != a})?.body else { return false }
        guard let mesh = parts.mesh else { return false }
        let faces = mesh.metrics.filter { $0.kind == 0 && $0.body == a && ($0.nx > 0.9 || $0.ny > 0.9) }
        guard faces.count == 2 else { return false }
        let enlarged = try await session.apply(ModelEdit(op:.offsetFaces,body:a,amount:1,
            data:faces.map { Double($0.element) }),revision:parts.revision)
        let scaled = try await session.apply(ModelEdit(op:.scale,body:b,amount:2),revision:enlarged.revision)
        let aligned = try await session.apply(ModelEdit(op:.align,body:b,axis:0,amount:0,data:[Double(a)]),revision:scaled.revision)
        let url = try await session.exportProjectCopy(named:"分割回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let (loaded,_) = try await PlateSession().load(url)
        return loaded.bodies.count == 2 && loaded.items.filter { $0.operation?.directSolid == true }.count == 4 &&
            abs(loaded.volume-aligned.volume)<1e-4 && enlarged.volume > parts.volume && scaled.volume > enlarged.volume
    }

    private func verifySweep() async throws -> Bool {
        let session = PlateSession()
        var section = Draft()
        section.name = "截面"
        section.addCircle(center:SketchUV(u:0,v:0),radius:2)
        let a = try await session.applySketch(.put(section))
        var path = Draft(plane:1)
        path.name = "路径"
        path.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
        let b = try await session.applySketch(.put(path))
        guard let first = a.sketches.first, let last = b.sketches.first(where:{$0.id != first.id}) else { return false }
        let command = ModelEdit(op:.sweep,sketchId:first.id,sketchIdB:last.id,profileA:0,profileB:0)
        let preview = try await session.apply(command,revision:b.revision,preview:true)
        let made = try await session.apply(command,revision:b.revision)
        guard abs(preview.volume-40*Double.pi)<1e-4, made.items.contains(where:{$0.operation == .sweep}) else { return false }
        let url = try await session.exportProjectCopy(named:"扫掠回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let reopened = PlateSession()
        let (loaded,_) = try await reopened.load(url)
        guard loaded.items.contains(where:{$0.operation == .sweep}) else { return false }
        var extended = Draft(snapshot:last)
        extended.profiles[0].chain[0].end = SketchUV(u:20,v:0)
        let changed = try await reopened.applySketch(.put(extended))
        let undone = try await reopened.apply(ModelEdit(op:.undo),revision:changed.revision)
        return abs(changed.volume-80*Double.pi)<1e-4 && abs(undone.volume-40*Double.pi)<1e-4
    }

    private func verifyLoft() async throws -> String? {
        func squareDraft(_ name: String, width: Double, z: Double = 0) -> Draft {
            var d = Draft()
            d.name = name
            if z != 0 {
                d.planeIndex = 3
                d.plane = SketchPlane(origin: [0, 0, z], normal: [0, 0, 1], right: [1, 0, 0])
            }
            let corners = [SketchUV(u: 0, v: 0), SketchUV(u: width, v: 0),
                           SketchUV(u: width, v: 10), SketchUV(u: 0, v: 10)]
            for i in corners.indices {
                d.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
            }
            return d
        }
        let session = PlateSession()
        let storedA = try await session.applySketch(.put(squareDraft("放样截面 A", width: 10)))
        guard let sa = storedA.sketches.first else { return "guard 1" }
        let storedB = try await session.applySketch(.put(squareDraft("放样截面 B", width: 10, z: 10)))
        guard let sb = storedB.sketches.first(where: { $0.id != sa.id }) else { return "guard 2" }
        let cmd = ModelEdit(op: .loft, sketchId: sa.id, sketchIdB: sb.id, profileA: 0, profileB: 0)
        let preview = try await session.apply(cmd, revision: storedB.revision, preview: true)
        guard abs(preview.volume - 1000) < 1e-4, storedB.bodies.isEmpty else { return "guard 3" }
        let made = try await session.apply(cmd, revision: storedB.revision)
        guard made.bodies.count == 1, abs(made.volume - 1000) < 1e-4,
              made.items.contains(where: { $0.operation == .loft }) else { return "guard 4" }
        var wide = Draft(snapshot: sa)
        wide.profiles = []; wide.constraints = []; wide.patterns = []; wide.picks = []
        let corners = [SketchUV(u: 0, v: 0), SketchUV(u: 20, v: 0),
                       SketchUV(u: 20, v: 10), SketchUV(u: 0, v: 10)]
        for i in corners.indices {
            wide.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
        }
        let widened = try await session.applySketch(.put(wide))
        guard abs(widened.volume - 1500) < 1e-4 else { return "guard 5" }
        let undone = try await session.apply(ModelEdit(op: .undo), revision: widened.revision)
        guard abs(undone.volume - 1000) < 1e-4 else { return "guard 6" }
        let url = try await session.save("放样验证", diskRevision: nil)
        let reopened = PlateSession()
        let (loaded, _) = try await reopened.load(url)
        guard abs(loaded.volume - 1000) < 1e-4,
              loaded.items.contains(where: { $0.operation == .loft }),
              let loadedA = loaded.sketches.first(where: { $0.id == sa.id }) else { return "guard 7" }
        var again = Draft(snapshot: loadedA)
        again.profiles = []; again.constraints = []; again.patterns = []; again.picks = []
        for i in corners.indices {
            again.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
        }
        let final = try await reopened.applySketch(.put(again))
        guard abs(final.volume - 1500) < 1e-4 else { return "guard 8" }
        var rejected = false
        do {
            _ = try await reopened.apply(
                ModelEdit(op: .loft, sketchId: sa.id, sketchIdB: sa.id, profileA: 0, profileB: 0),
                revision: final.revision, preview: true)
        } catch { rejected = true }
        guard rejected, abs(final.volume - 1500) < 1e-4 else { return "guard 9" }
        return nil
    }

    private func verifySplineAndDelete() async throws -> String? {
        // A closed freehand-like spline loop must form a region and extrude,
        // survive undo/redo and a save/reopen with its interior knots.
        var draft = Draft()
        draft.name = "样条验证"
        let radius = 10.0
        let start = SketchUV(u: radius, v: 0)
        var knots: [SketchUV] = []
        for i in 1..<8 {
            let angle = Double(i) * Double.pi / 4
            knots.append(SketchUV(u: radius * cos(angle), v: radius * sin(angle)))
        }
        guard draft.addSpline(from: start, to: start, knots: knots) != nil,
              draft.profiles.count == 1, draft.profiles[0].closed,
              draft.profiles[0].isSpline(0), draft.profiles[0].chain[0].spline?.count == 7,
              draft.profiles[0].splineSamples(edge: 0, steps: 12).count > 20 else {
            return "spline draft"
        }
        let session = PlateSession()
        let stored = try await session.applySketch(.put(draft))
        guard let snapshot = stored.sketches.first, snapshot.id != 0,
              abs(stored.volume) < 1e-9 else { return "spline store" }
        let command = ModelEdit(op: .extrude, sketchId: snapshot.id, contour: 0, amount: 10)
        let preview = try await session.apply(command, revision: stored.revision, preview: true)
        guard preview.bodies.count == 1, stored.bodies.isEmpty,
              preview.volume > 2950, preview.volume < 3300 else {
            return "spline preview bodies=\(preview.bodies.count) volume=\(preview.volume)"
        }
        let formed = try await session.apply(command, revision: stored.revision)
        guard formed.bodies.count == 1, formed.volume > 2950, formed.volume < 3300 else {
            return "spline form"
        }
        let undone = try await session.apply(ModelEdit(op: .undo), revision: formed.revision)
        guard undone.bodies.isEmpty, abs(undone.volume) < 1e-9 else { return "spline undo" }
        let redone = try await session.apply(ModelEdit(op: .redo), revision: undone.revision)
        guard abs(redone.volume - formed.volume) < 1e-4 else { return "spline redo" }
        let url = try await session.save("样条验证", diskRevision: nil)
        let reopened = PlateSession()
        let (loaded, _) = try await reopened.load(url)
        guard abs(loaded.volume - formed.volume) < 1e-4,
              loaded.sketches.contains(where: { $0.profiles.first?.chain.first?.spline?.count == 7 }) else {
            return "spline reopen"
        }

        // Deleting a selected line and circle leaves the spline chain intact,
        // in the same snapshot/undo/redo transaction.
        let eraseSession = PlateSession()
        var shapes = Draft()
        shapes.name = "删除验证"
        shapes.addSegment(from: SketchUV(u: 0, v: 20), to: SketchUV(u: 20, v: 20), through: nil)
        shapes.addSpline(from: SketchUV(u: 20, v: 20), to: SketchUV(u: 30, v: 35),
                         knots: [SketchUV(u: 23, v: 31), SketchUV(u: 27, v: 34)])
        shapes.addSegment(from: SketchUV(u: 30, v: 35), to: SketchUV(u: 0, v: 20), through: nil)
        shapes.addCircle(center: SketchUV(u: 50, v: 0), radius: 5)
        guard shapes.profiles.count == 2, shapes.profiles[0].closed,
              shapes.profiles[0].chain.count == 3, shapes.profiles[0].isSpline(1),
              shapes.profiles[1].isCircle else { return "erase fixture" }
        let eraseStored = try await eraseSession.applySketch(.put(shapes))
        guard let eraseSnapshot = eraseStored.sketches.first else { return "erase store" }
        let before = eraseStored.sketches
        let eraseCommand = SketchCommand.erase(eraseSnapshot.id, picks: [
            SketchPick(kind: .edge, contour: 0, index: 0),
            SketchPick(kind: .circle, contour: 1, index: 0)])
        let erased = try await eraseSession.applySketch(eraseCommand, baseRevision: eraseStored.revision)
        guard let after = erased.sketches.first(where: { $0.id == eraseSnapshot.id }),
              after.profiles.count == 1, after.profiles[0].chain.count == 2,
              !after.profiles[0].closed, after.profiles[0].isSpline(0),
              after.profiles[0].chain[0].spline?.count == 2,
              after.constraints.isEmpty else { return "erase result" }
        let restored = try await eraseSession.apply(ModelEdit(op: .undo), revision: erased.revision)
        guard restored.sketches == before else { return "erase undo" }
        let redoneErase = try await eraseSession.apply(ModelEdit(op: .redo), revision: restored.revision)
        guard redoneErase.sketches == erased.sketches else { return "erase redo" }
        let eraseURL = try await eraseSession.save("删除验证", diskRevision: nil)
        let (eraseLoaded, _) = try await PlateSession().load(eraseURL)
        guard eraseLoaded.sketches == erased.sketches else { return "erase reopen" }
        do {
            _ = try await eraseSession.applySketch(
                .erase(eraseSnapshot.id, picks: [SketchPick(kind: .vertex, contour: 0, index: 0)]),
                baseRevision: redoneErase.revision)
            return "vertex delete accepted"
        } catch {}
        return nil
    }

    private func verifySketchDrags() async throws -> Bool {
        var sketch = Draft()
        sketch.name = "直接拖动"
        sketch.addSegment(from:SketchUV(u:15,v:9),to:SketchUV(u:45,v:9),through:SketchUV(u:30,v:39))
        sketch.addSegment(from:SketchUV(u:50,v:3),to:SketchUV(u:65,v:8),through:nil)
        sketch.addCircle(center:SketchUV(u:80,v:40),radius:6)
        let trial = PlateSession()
        let initial = try await trial.applySketch(.put(sketch))
        guard let snapshot = initial.sketches.first else { return false }
        sketch.apply(snapshot)
        sketch.picks = [SketchPick(kind:.circle,contour:2,index:0)]
        guard let shift = SharedSketchMotion.translation(sketch,u:-15.1,v:-31.9),
              let movedCircle = shift.profiles?.last,
              movedCircle.start.distance(to:SketchUV(u:64.9,v:8.1)) < 1e-8,
              movedCircle.radius == 6, SharedSketchMotion.translation(sketch,u:0,v:0) == nil
        else { return false }
        for index in 0...2 {
            sketch.picks = [SketchPick(kind:index == 2 ? .circle : .edge,contour:index,index:0)]
            guard let e = EdgeMeasurements(sketch) else { return false }
            let origin = e.center ?? e.point(.middle)
            let tip = SketchUV(u:origin.u+5,v:origin.v-3)
            guard let cmd = e.dragged(sketch,from:origin,to:tip,resize:false) else { return false }
            let moved = try await trial.applySketch(cmd)
            guard let result = moved.sketches.first else { return false }
            var copy = sketch
            copy.apply(result)
            guard let m = EdgeMeasurements(copy), abs(m.radius-e.radius)<1e-6, abs(m.sweep-e.sweep)<1e-6,
                  abs(m.a.u-e.a.u-5)<1e-6, abs(m.a.v-e.a.v+3)<1e-6,
                  abs(m.b.u-e.b.u-5)<1e-6, abs(m.b.v-e.b.v+3)<1e-6 else { return false }
            let restored = try await trial.apply(ModelEdit(op:.undo),revision:moved.revision)
            guard restored.sketches == initial.sketches else { return false }
            if e.arc {
                for delta in [-5.0,8.0] {
                    let r = e.radius+delta
                    let end = e.polar(0.5,r:r,turn:e.sweep)
                    guard let resize = e.dragged(sketch,from:e.point(.middle),to:end,resize:true) else { return false }
                    let changed = try await trial.applySketch(resize)
                    guard let shape = changed.sketches.first else { return false }
                    copy.apply(shape)
                    guard let fit = EdgeMeasurements(copy), let center = fit.center,
                          center.distance(to:origin)<1e-6, abs(fit.sweep-e.sweep)<1e-6,
                          fit.a.distance(to:e.polar(0,r:r,turn:e.sweep))<1e-6,
                          fit.b.distance(to:e.polar(1,r:r,turn:e.sweep))<1e-6 else { return false }
                    let back = try await trial.apply(ModelEdit(op:.undo),revision:changed.revision)
                    guard back.sketches == initial.sketches else { return false }
                }
            }
        }
        // A shared corner must move only once, even across a closed seam.
        var group = Draft()
        group.name = "多选移动"
        let corners = [SketchUV(u:0,v:0),SketchUV(u:20,v:0),SketchUV(u:20,v:20),SketchUV(u:0,v:20)]
        for i in corners.indices {
            group.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil)
        }
        group.addSegment(from:SketchUV(u:40,v:0),to:SketchUV(u:60,v:0),through:SketchUV(u:50,v:10))
        group.addCircle(center:SketchUV(u:85,v:20),radius:7)
        let session = PlateSession()
        let before = try await session.applySketch(.put(group))
        guard let original = before.sketches.first else { return false }
        group.apply(original)
        group.picks = corners.indices.map { SketchPick(kind:.edge,contour:0,index:$0) }
        group.picks.append(SketchPick(kind:.edge,contour:1,index:0))
        group.picks.append(SketchPick(kind:.circle,contour:2,index:0))
        guard let hit = EdgeMeasurements(group),
              let command = hit.dragged(group,from:corners[0],to:SketchUV(u:-8,v:11),resize:false) else { return false }
        let after = try await session.applySketch(command)
        guard let moved = after.sketches.first, moved.profiles.count == 3,
              moved.profiles[0].closed, moved.profiles[2].radius == 7,
              moved.profiles[1].chain[0].through == SketchUV(u:42,v:21) else { return false }
        for (a,b) in zip(original.profiles,moved.profiles) {
            for i in 0..<a.vertexCount {
                guard b.vertex(i) == SketchUV(u:a.vertex(i).u-8,v:a.vertex(i).v+11) else { return false }
            }
        }
        let undo = try await session.apply(ModelEdit(op:.undo),revision:after.revision)
        return undo.sketches == before.sketches
    }

    private func verifyEndpointDrags() async throws -> Bool {
        var sketch = Draft()
        sketch.name = "共享端点吸附"
        let a = SketchUV(u:0,v:0), joint = SketchUV(u:20,v:0), b = SketchUV(u:40,v:0)
        let target = SketchUV(u:25,v:12), near = SketchUV(u:25.6,v:11.8)
        sketch.addSegment(from:a,to:joint,through:nil)
        sketch.addSegment(from:joint,to:b,through:SketchUV(u:30,v:20))
        sketch.addSegment(from:target,to:SketchUV(u:28,v:15),through:nil)
        sketch.addSegment(from:joint,to:SketchUV(u:20,v:-15),through:nil)
        sketch.constraints.append(SketchConstraint(id:sketch.nextConstraintID,kind:.coincident,
                                                  contour:0,vertex:1,contourB:2,vertexB:0))
        let trial = PlateSession()
        let initial = try await trial.applySketch(.put(sketch))
        guard let saved = initial.sketches.first else { return false }
        sketch.apply(saved)
        let line = SketchPick(kind:.edge,contour:0,index:0)
        let arc = SketchPick(kind:.edge,contour:0,index:1)
        guard let original = sketch.profiles[0].arcGeometry(edge:1) else { return false }
        for pick in [line,arc] {
            sketch.picks = [pick]
            let move = SketchMotion(sketch,handle:pick,end:pick == line)
            guard let update = move.update(from:joint,to:near,tolerance:1),
                  update.snap?.target == target,
                  move.update(from:joint,to:SketchUV(u:26.2,v:12),tolerance:1,previous:update.snap)?.snap != nil,
                  move.update(from:joint,to:SketchUV(u:27,v:12),tolerance:1,previous:update.snap)?.snap == nil
            else { return false }
            let state = try await trial.applySketch(update.command)
            guard let result = state.sketches.first, result.profiles == update.command.profiles,
                  result.profiles[0].start == a, result.profiles[0].end == b,
                  result.profiles[0].to(0) == target, result.profiles[0].from(1) == target,
                  result.profiles[2].start == target,
                  let fit = result.profiles[0].arcGeometry(edge:1),
                  abs(fit.sweep-original.sweep)<1e-7 else { return false }
            let undo = try await trial.apply(ModelEdit(op:.undo),revision:state.revision)
            guard undo.sketches == initial.sketches else { return false }
        }
        sketch.picks = [line]
        let slide = SketchMotion(sketch)
        guard let moved = slide.update(from:joint,to:near,tolerance:1), moved.snap?.target == target,
              let profiles = moved.command.profiles, profiles[0].start == SketchUV(u:5,v:12),
              profiles[0].to(0) == target, profiles[2].start == target else { return false }
        sketch.picks = [line,arc]
        guard let group = SketchMotion(sketch).update(from:joint,to:near,tolerance:1),
              group.snap?.target == target, let shifted = group.command.profiles,
              shifted[0].start == SketchUV(u:5,v:12), shifted[0].end == SketchUV(u:45,v:12),
              shifted[0].chain[1].through == SketchUV(u:35,v:32),
              shifted[1] == sketch.profiles[1] else { return false }
        sketch.picks = [line]
        sketch.snap = false
        guard let free = SketchMotion(sketch,handle:line,end:true).update(from:joint,to:near,tolerance:1),
              free.snap == nil, free.command.profiles?[0].to(0).distance(to:near) ?? 1 < 1e-7 else { return false }

        var corners = Draft()
        corners.addSegment(from:a,to:joint,through:nil,automatic:.horizontal)
        corners.addSegment(from:joint,to:SketchUV(u:20,v:20),through:nil,automatic:.vertical)
        corners.addSegment(from:SketchUV(u:20,v:20),to:a,through:nil)
        corners.picks = [line]
        let adjust = SketchMotion(corners,handle:line,end:true)
        guard let aligned = adjust.update(from:joint,to:near,tolerance:1)?.command.profiles?.first,
              aligned.to(0).v == 0, aligned.to(1).u == aligned.to(0).u, aligned.closed,
              let seam = SketchMotion(corners,handle:line).update(from:a,to:near,tolerance:1)?.command.profiles?.first,
              seam.closed, seam.start == seam.end, seam.start.u == near.u else { return false }
        return true
    }

    private func verifySharedReplay() async throws -> String? {
        let fixture = try DragReplay.load()
        guard fixture.format == "rad3d.interaction.example.v1", !fixture.cases.isEmpty else { return "format" }
        if let issue = await DragReplay.verifyAdapter(revision: fixture.initial.revision) {
            return "adapter \(issue)"
        }
        let trial = PlateSession()
        // Project persistence requires a body. Keep it independent of the replay sketch.
        let body = try await trial.apply(ModelEdit(op:.extrude,data:[0,0,80,50]),revision:0)
        let bodySketchIds = Set(body.sketches.map(\.id))
        var draft = fixture.draft()
        let initial = try await trial.applySketch(.put(draft))
        guard let saved = initial.sketches.first(where: { !bodySketchIds.contains($0.id) }) else { return "create" }
        draft.apply(saved)
        var revision = initial.revision
        for trace in fixture.cases {
            let comparison = await fixture.compare(trace,draft)
            guard let replay = comparison.result else { return trace.name+": "+(comparison.issue ?? "mismatch") }
            guard let cmd = replay.commands.first else { continue }
            if trace.name == "shared-endpoint" {
                var rejected = false
                do { _ = try await trial.applySketch(cmd,baseRevision:revision &- 1) }
                catch { rejected = true }
                guard rejected else { return "stale revision accepted" }
            }
            let state = try await trial.applySketch(cmd,baseRevision:revision)
            guard state.sketches.first(where: { $0.id == saved.id })?.profiles == cmd.profiles
            else { return trace.name+" commit" }
            if trace.name == "shared-endpoint" {
                let url = try await trial.save("M1-replay",diskRevision:nil)
                let (loaded,_) = try await PlateSession().load(url)
                guard loaded.sketches == state.sketches else { return "reopen" }
            }
            let undo = try await trial.apply(ModelEdit(op:.undo),revision:state.revision)
            guard undo.sketches == initial.sketches else { return trace.name+" undo" }
            revision = undo.revision
        }
        return nil
    }

    func verifyKernel() async throws -> String {
        if let reason = try await verifySharedReplay() { return "FAIL M1 replay " + reason }
        guard try await verifyEndpointDrags() else { return "FAIL endpoint snap" }
        guard try await verifyProfileTools() else { return "FAIL profile tools" }
        guard try await verifySketchStyleRules() else { return "FAIL sketch style rules" }
        guard try await verifySketchSupportPlane() else { return "FAIL sketch support plane" }
        guard try await verifyAdvancedSolids() else { return "FAIL advancedSolids" }
        guard try await verifyDirectSolids() else { return "FAIL directSolids" }
        guard try await verifySweep() else { return "FAIL sweep" }
        if let reason = try await verifyLoft() { return "FAIL loft " + reason }
        if let reason = try await verifySplineAndDelete() { return "FAIL spline/delete " + reason }
        guard try await verifySketchDrags() else { return "FAIL sketch drag" }
        let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
        for _ in 0..<10 {
            let probe = Rad3DCoreBridge()
            try probe.createMountingPlate()
            let volume = try probe.volume().doubleValue
            guard probe.bodyCount() == 1, abs(volume - expected) < 1e-5 else {
                return "FAIL plate: \(probe.bodyCount()), \(volume)"
            }
            try probe.undo()
            guard probe.bodyCount() == 0 else { return "FAIL undo" }
            try probe.redo()
            let restored = try probe.volume().doubleValue
            guard probe.bodyCount() == 1, abs(restored - expected) < 1e-5 else {
                return "FAIL redo"
            }
        }
        let trial = PlateSession()
        let blank = PlateCommand(action: 1, revision: 0, values: [80,50,6])
        _ = try await trial.run(blank, preview: true)
        await trial.discard()
        _ = try await trial.run(blank, preview: false)
        _ = try await trial.run(PlateCommand(action: 2, revision: 1, values: [40,25,10]), preview: false)
        let fillet = PlateCommand(action: 3, revision: 2, values: [3])
        let staged = try await trial.run(fillet, preview: true)
        let finished = try await trial.run(fillet, preview: false)
        let undone = try await trial.run(PlateCommand(action: 4, revision: 3, values: []), preview: false)
        let redone = try await trial.run(PlateCommand(action: 5, revision: 4, values: []), preview: false)
        guard staged.id == finished.id, undone.stage == 2, undone.canRedo,
              redone.stage == 3, abs(redone.volume-expected)<1e-5,
              core.stage == 3, abs(try core.volume().doubleValue-expected)<1e-5 else { return "FAIL modeling" }
        let project = try await trial.save("安装板验证", diskRevision: nil)
        let reopened = PlateSession()
        let (state, _) = try await reopened.load(project)
        guard state.stage == 3, abs(state.volume-expected)<1e-5 else { return "FAIL reopen" }
        let freePlacement = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifyLinePlacement()
        }
        guard freePlacement else { return "FAIL line forced onto grid" }
        let sharedSelection = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedSelection()
        }
        if let issue = sharedSelection { return "FAIL shared selection " + issue }
        let sharedMeasure = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedMeasure()
        }
        if let issue = sharedMeasure { return "FAIL shared measure " + issue }
        let sharedSlot = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedSlot()
        }
        if let issue = sharedSlot { return "FAIL shared slot " + issue }
        let sketchEntryView = await MainActor.run { SketchSurface.verifySketchEntryView() }
        guard sketchEntryView else { return "FAIL sketch entry view" }
        for mode in 0...3 {
            var tracker = PencilArcTracker()
            var path = [CGPoint]()
            for i in 0...100 {
                let x = CGFloat(i)*2
                let noise: CGFloat
                switch mode {
                case 0: noise = 3*sin(x*0.37)
                case 1: noise = 7*exp(-pow((x-40)/8,2))
                case 2: noise = 6*sin(x*CGFloat.pi/120)
                default: noise = i == 35 ? 12 : 0
                }
                let p = CGPoint(x:x,y:x*0.3+noise)
                path.append(p)
                tracker.update(path,start:path[0],tip:p)
                if case .arc? = tracker.result { return "FAIL false arc mode \(mode) sample \(i)" }
            }
            guard case .line? = tracker.result else { return "FAIL shaky line" }
        }
        let line = (0...50).map { CGPoint(x:Double($0)*2,y:sin(Double($0))) }
        func trace(_ angle: Double) -> [CGPoint] {
            (0...80).map { i in
                let a = Double(i)*angle/80
                let r = 40 + sin(7*a)
                return CGPoint(x:r*cos(a),y:r*sin(a))
            }
        }
        func arcTrace(_ angle: Double) -> [CGPoint] {
            (0...80).map { i in
                let a = Double(i)*angle/80
                return CGPoint(x:40*cos(a),y:40*sin(a))
            }
        }
        let noisyArc = (0...80).map { i -> CGPoint in
            let a = Double(i)*1.2/80
            let radius = 40 + 1.5*sin(Double(i)*2.7) + 1.2*sin(Double(i)*4.1)
            return CGPoint(x: radius*cos(a) + 1.3*sin(Double(i)*3.1),
                           y: radius*sin(a) + 1.3*cos(Double(i)*2.3))
        }
        guard case .line? = PencilStroke.recognize(line),
              case .line? = PencilStroke.recognize(arcTrace(0.6)),
              case .circle? = PencilStroke.recognize(trace(-2 * .pi)),
              case .arc? = PencilStroke.recognize(arcTrace(1.2)),
              case .arc? = PencilStroke.recognize(noisyArc),
              case .arc? = PencilStroke.recognize(trace(.pi)),
              PencilStroke.recognize([.zero,.zero]) == nil else { return "FAIL stroke recognition" }
        guard case let .arc(fitted)? = PencilStroke.recognize(arcTrace(1.2)) else {
            return "FAIL arc fit"
        }
        let arcStart = CGPoint(x: 40, y: 0)
        let arcEnd = CGPoint(x: 40*cos(1.2), y: 40*sin(1.2))
        let arcThrough = CGPoint(x: 40*cos(0.6), y: 40*sin(0.6))
        guard hypot(fitted.start.x-arcStart.x, fitted.start.y-arcStart.y) < 0.05,
              hypot(fitted.end.x-arcEnd.x, fitted.end.y-arcEnd.y) < 0.05,
              hypot(fitted.through.x-arcThrough.x, fitted.through.y-arcThrough.y) < 0.05 else {
            return "FAIL arc geometry"
        }
        for direction: CGFloat in [-1,1] {
            var tracker = PencilArcTracker()
            var points = [CGPoint]()
            for i in 0...72 {
                let angle = direction * CGFloat(i) * .pi/36
                let p = CGPoint(x:90*cos(angle),y:90*sin(angle))
                points.append(p)
                tracker.update(points,start:points[0],tip:p)
                if [18,36,54,68].contains(i) {
                    guard case let .arc(live)? = tracker.result, live.start == points[0], live.end == p,
                          abs(live.radius-90)<1, abs(live.sweep-angle)<0.03 else { return "FAIL tracking at \(i)" }
                }
                if i == 18 {
                    let adjust = PencilArcTracker()
                    for j in 0...i {
                        adjust.update(Array(points.prefix(j+1)), start:points[0], tip:points[j])
                    }
                    let moved = CGPoint(x:30,y:60*direction)
                    adjust.update(points+[moved],start:points[0],tip:moved)
                    guard case let .arc(smaller)? = adjust.result, smaller.end == moved,
                          abs(smaller.radius-60)<1 else { return "FAIL adjusting radius" }
                    let back = CGPoint(x:72,y:30*direction)
                    adjust.update(points+[moved,back],start:points[0],tip:back)
                    guard case let .arc(shorter)? = adjust.result, shorter.end == back,
                          abs(shorter.sweep)<abs(smaller.sweep) else { return "FAIL reverse drag" }
                }
            }
            guard case .circle? = tracker.result else { return "FAIL closing circle" }
        }
        // Exercise the actual persisted profile and the sampler used by the
        // canvas, hit testing and 3D overlay. A center at zero hides sign errors.
        var strokes = Draft()
        strokes.name = "圆弧抬笔回读"
        let turns: [CGFloat] = [0.7,-1.5,.pi,4.8,-5.6]
        var previews = [PencilStroke.ArcFit]()
        for (i,turn) in turns.enumerated() {
            let center = CGPoint(x:75+CGFloat(i)*40,y:-32)
            let end = CGPoint(x:center.x+14*cos(turn),y:center.y+14*sin(turn))
            let arc = PencilStroke.ArcFit(start:CGPoint(x:center.x+14,y:center.y),
                                         center:center,end:end,sweep:turn)
            previews.append(arc)
            strokes.addSegment(from:SketchUV(arc.start),to:SketchUV(arc.end),through:SketchUV(arc.through))
        }
        let measureSession = PlateSession()
        let roundTrip = try await measureSession.applySketch(.put(strokes))
        guard let saved = roundTrip.sketches.first, saved.profiles.count == turns.count else {
            return "FAIL arc count after lift"
        }
        strokes.apply(saved)
        for (profile,arc) in zip(strokes.profiles,previews) {
            let path = profile.arcSamples(edge:0,steps:32)
            guard path.count == 33, !profile.isStraight(0) else { return "FAIL arc lost after lift" }
            for (i,p) in path.enumerated() {
                let theta = Double(arc.sweep)*Double(i)/32
                let expected = SketchUV(u:Double(arc.center.x)+14*cos(theta),v:Double(arc.center.y)+14*sin(theta))
                guard p.distance(to:expected)<1e-6 else { return "FAIL arc after lift vertex \(i)" }
            }
        }
        let baseline = roundTrip
        guard let initial = baseline.sketches.first else { return "FAIL inspector source" }
        var selected = Draft(snapshot:initial)
        selected.picks = [SketchPick(kind:.edge,contour:4,index:0)]
        for (field,value) in [(MeasureField.radius,20.0),(.sweep,252.7585),(.arcLength,55),(.center,80),(.middle,81),(.start,75),(.end,87)] {
            guard let e = EdgeMeasurements(selected),
                  let command = e.command(selected,field:field,y:false,value:value) else { return "FAIL inspector command" }
            let candidate = try await measureSession.applySketch(command,previewOnly:true)
            let updated = try await measureSession.applySketch(command)
            guard let snapshot = updated.sketches.first, candidate.revision == updated.revision,
                  candidate.sketches == updated.sketches else { return "FAIL preview changed history" }
            selected.apply(snapshot)
            guard let result = EdgeMeasurements(selected), abs(result.value(field)-value)<1e-5,
                  result.arc else { return "FAIL inspector edit " + field.rawValue }
        }
        guard let arcEdge = EdgeMeasurements(selected),
              arcEdge.command(selected,field:.sweep,y:false,value:360) == nil,
              arcEdge.command(selected,field:.radius,y:false,value:0) == nil else { return "FAIL invalid arc" }
        var segment = Draft()
        segment.name = "直线参数"
        segment.addSegment(from:SketchUV(u:1,v:2),to:SketchUV(u:15,v:6),through:nil)
        let lineSession = PlateSession()
        let initialLine = try await lineSession.applySketch(.put(segment))
        guard let lineSnapshot = initialLine.sketches.first else { return "FAIL inspector line" }
        segment.apply(lineSnapshot)
        segment.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        for (field,value) in [(MeasureField.direction,-32.5),(.middle,-5),(.length,25)] {
            guard let e = EdgeMeasurements(segment),
                  let command = e.command(segment,field:field,y:true,value:value) else { return "FAIL line command" }
            let state = try await lineSession.applySketch(command)
            guard let snapshot = state.sketches.first else { return "FAIL line update" }
            segment.apply(snapshot)
            guard let result = EdgeMeasurements(segment), abs(result.value(field,y:true)-value)<1e-5 else {
                return "FAIL line edit " + field.rawValue
            }
        }
        var chain = Draft()
        chain.name = "弧测试"
        chain.addSegment(from: SketchUV(u:0,v:0), to: SketchUV(u:10,v:0), through: SketchUV(u:5,v:5))
        guard !chain.ready else { return "FAIL open arc" }
        chain.addSegment(from: SketchUV(u:10,v:0), to: SketchUV(u:0,v:0), through: nil)
        guard chain.ready, chain.profiles.first != nil else { return "FAIL arc profile" }
        let arcSession = PlateSession()
        let storedArc = try await arcSession.applySketch(SketchCommand.put(chain))
        guard let storedArcID = storedArc.sketches.last?.id else { return "FAIL arc storage" }
        let mixed = try await arcSession.apply(
            ModelEdit(op:.extrude,sketchId:storedArcID,amount:2), revision: storedArc.revision)
        guard abs(mixed.volume-25*Double.pi)<1e-5 else { return "FAIL arc profile" }
        let constraintSession = PlateSession()
        var constrained = Draft()
        constrained.name = "约束验证"
        let rect = [SketchUV(u:0,v:0), SketchUV(u:80,v:0), SketchUV(u:80,v:50),
                    SketchUV(u:0,v:50), SketchUV(u:0,v:0)]
        let auto: [SketchConstraintKind] = [.horizontal, .vertical, .horizontal, .vertical]
        for (index, (a, b)) in zip(rect, rect.dropFirst()).enumerated() {
            constrained.addSegment(from: a, to: b, through: nil, automatic: auto[index])
        }
        guard constrained.ready, constrained.profiles.count == 1,
              constrained.constraints.count == 4 else { return "FAIL sketch constraints" }
        let storedConstraints = try await constraintSession.applySketch(SketchCommand.put(constrained))
        guard let constrainedID = storedConstraints.sketches.last?.id else { return "FAIL sketch storage" }
        let sized = try await constraintSession.applySketch(
            .dimension(constrainedID, contour: 0, edge: 0, value: 100))
        guard let sizedSketch = sized.sketches.first(where: { $0.id == constrainedID }),
              sizedSketch.constraints.contains(where: { $0.kind == .length && $0.value == 100 }),
              abs(sizedSketch.profiles[0].from(0).u - 0) < 1e-6,
              abs(sizedSketch.profiles[0].from(2).u - 100) < 1e-6 else { return "FAIL sketch dimension" }
        let built = try await constraintSession.apply(
            ModelEdit(op:.extrude, sketchId: constrainedID, amount: 2), revision: sized.revision)
        guard abs(built.volume - 100*50*2) < 1e-4,
              built.sketches.first(where: { $0.id == constrainedID })?.visible == true else {
            return "FAIL constrained extrude"
        }
        let resized = try await constraintSession.applySketch(
            .dimension(constrainedID, contour: 0, edge: 0, value: 120))
        guard abs(resized.volume - 120*50*2) < 1e-4 else { return "FAIL sketch rebuild" }
        let resizedUndo = try await constraintSession.apply(
            ModelEdit(op:.undo), revision: resized.revision)
        guard abs(resizedUndo.volume - 100*50*2) < 1e-4 else { return "FAIL sketch undo" }
        let model = PlateSession()
        let original = try await model.sample()
        let ring = ModelEdit(op:.circular, body:1, axis:2, copies:4, amount:90, vector:SIMD3(-10,0,0))
        let pattern = try await model.apply(ring,revision:original.revision,preview:true)
        guard pattern.bodies.count == 4, abs(pattern.volume - original.volume*4) < 1e-4,
              pattern.items.contains(where: { $0.operation == .circular && abs($0.amount-90)<1e-6 })
        else { return "FAIL circular pattern" }
        await model.discard()
        let copies = try await model.checkpoint("自由建模验证")
        guard copies.count == 1 else { return "FAIL recovery" }
        _ = try await model.save("自由建模验证", diskRevision:nil)
        guard let top = original.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 }) else { return "FAIL top" }
        let pull = ModelEdit(op:.pushPull,body:Int32(top.body),face:Int32(top.element),amount:2)
        var inward = pull
        inward.amount = -1
        let testCut = try await model.apply(inward,revision:original.revision,preview:true)
        await model.discard()
        let proposal = try await model.apply(pull,revision:original.revision,preview:true)
        let taller = try await model.apply(pull,revision:original.revision)
        guard abs(testCut.volume-expected*5/6)<1e-5, proposal.id == taller.id,
              abs(taller.volume-expected*8/6)<1e-5 else { return "FAIL push/pull" }
        _ = try await model.save("推拉验证",diskRevision:nil)
        return "PASS sessions=10 bodies=\(core.bodyCount()) volume_mm3=\(try core.volume().doubleValue) plate=ok files=ok free=ok pushPull=ok circular=ok translate=ok stroke=ok freeLine=ok jitter=ok liveArc=ok arcLift=ok inspector=ok drag=ok groupMove=ok endpointSnap=ok replay=ok mixed=ok sketch=ok profileTools=ok selectedCell=ok supportPlane=ok loft=ok sweep=ok spline=ok delete=ok directSolids=ok advancedSolids=ok calculatorAnchor=ok handleControls=ok patternAvailability=ok sketchHandles=ok sketchOptions=ok patternReopen=ok trimStroke=ok"
    }

    /// Automated file-delivery and failure-injection checks that do not need
    /// the system document picker UI. They exercise the same temp-copy /
    /// readback / import-copy / overwrite / stale-write code the picker uses.
    func verifyFileDelivery() async throws -> String {
        let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
        let fm = FileManager.default
        let temp = fm.temporaryDirectory.appendingPathComponent("rad3d-delivery-" + UUID().uuidString)
        try fm.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: temp) }
        let trial = PlateSession()
        _ = try await trial.run(PlateCommand(action: 1, revision: 0, values: [80, 50, 6]), preview: false)
        _ = try await trial.run(PlateCommand(action: 2, revision: 1, values: [40, 25, 10]), preview: false)
        let done = try await trial.run(PlateCommand(action: 3, revision: 2, values: [3]), preview: false)
        guard done.stage == 3, abs(done.volume - expected) < 1e-5 else { return "FAIL delivery model" }

        // App-local project, then a standalone snapshot for a Files export.
        let local = try await trial.save("交付源", diskRevision: nil)
        let copy = try await trial.exportProjectCopy(named: "交付源")
        guard fm.fileExists(atPath: copy.path),
              copy.deletingLastPathComponent() != local.deletingLastPathComponent(),
              let copyBytes = try? Data(contentsOf: copy), !copyBytes.isEmpty else {
            return "FAIL delivery export copy"
        }
        let opened = try Rad3DCoreBridge().openProject(copy.path)
        guard opened.stage == 3, opened.bodyCount() == 1,
              abs(try opened.volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery external readback"
        }

        // Long CJK names stay within a safe UTF-8 file-name budget.
        let longName = String(repeating: "长", count: 100)
        let longCopy = try await trial.exportProjectCopy(named: longName)
        let longImported = try await trial.importProject(from: longCopy)
        guard fm.fileExists(atPath: longCopy.path), fm.fileExists(atPath: longImported.path),
              longCopy.lastPathComponent.utf8.count <= 220,
              abs(try Rad3DCoreBridge().openProject(longImported.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery long Chinese name"
        }

        // Import the external copy twice: no overwrite, same geometry.
        let beforeImports = try await trial.projects().count
        let imported = try await trial.importProject(from: copy)
        guard imported != local, fm.fileExists(atPath: imported.path) else { return "FAIL delivery import" }
        let importedAgain = try await trial.importProject(from: copy)
        guard importedAgain != imported, fm.fileExists(atPath: importedAgain.path),
              try await trial.projects().count == beforeImports + 2 else {
            return "FAIL delivery import collision"
        }
        let (importedState, _) = try await trial.load(imported)
        guard importedState.stage == 3, abs(importedState.volume - expected) < 1e-5 else {
            return "FAIL delivery import readback"
        }

        // R01 project management: copy, rename, trash and restore without
        // overwriting or losing geometry.
        let copied = try await trial.copyProject(local)
        guard copied != local, fm.fileExists(atPath: copied.path),
              fm.fileExists(atPath: local.path),
              abs(try Rad3DCoreBridge().openProject(copied.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project copy"
        }
        let renamed = try await trial.renameProject(copied, to: "交付源 改名")
        guard !fm.fileExists(atPath: copied.path), fm.fileExists(atPath: renamed.path),
              abs(try Rad3DCoreBridge().openProject(renamed.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project rename"
        }
        var renameCollisionRefused = false
        do { _ = try await trial.renameProject(renamed, to: "交付源") } catch { renameCollisionRefused = true }
        guard renameCollisionRefused, fm.fileExists(atPath: renamed.path) else {
            return "FAIL delivery rename collision guard"
        }
        let trashed = try await trial.moveProjectToTrash(renamed)
        let trashList = try await trial.trashedProjects()
        let activeList = try await trial.projects()
        guard !fm.fileExists(atPath: renamed.path), fm.fileExists(atPath: trashed.path),
              trashList.contains(where: { sameFilePath($0, trashed) }),
              !activeList.contains(where: { sameFilePath($0, trashed) }) else {
            return "FAIL delivery project trash"
        }
        let restored = try await trial.restoreProject(trashed)
        let restoredTrashList = try await trial.trashedProjects()
        let restoredActiveList = try await trial.projects()
        guard fm.fileExists(atPath: restored.path),
              !restoredTrashList.contains(where: { sameFilePath($0, trashed) }),
              restoredActiveList.contains(where: { sameFilePath($0, restored) }),
              abs(try Rad3DCoreBridge().openProject(restored.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project restore"
        }
        let deleteCopy = try await trial.copyProject(restored)
        let deleteTrash = try await trial.moveProjectToTrash(deleteCopy)
        try await trial.permanentlyDeleteTrash(deleteTrash)
        guard !fm.fileExists(atPath: deleteTrash.path),
              !(try await trial.trashedProjects()).contains(where: { sameFilePath($0, deleteTrash) }) else {
            return "FAIL delivery permanent trash delete"
        }
        let emptyCopy = try await trial.copyProject(restored)
        let emptyTrashFile = try await trial.moveProjectToTrash(emptyCopy)
        try await trial.emptyTrash()
        guard (try await trial.trashedProjects()).isEmpty,
              !fm.fileExists(atPath: emptyTrashFile.path) else {
            return "FAIL delivery empty trash"
        }

        // Invalid files are rejected before being copied into Projects.
        let invalid = temp.appendingPathComponent("not-a-project.rad3d")
        try Data("not a rad3d project".utf8).write(to: invalid)
        let beforeInvalid = try await trial.projects().count
        do {
            _ = try await trial.importProject(from: invalid)
            return "FAIL delivery invalid import accepted"
        } catch {}
        guard try await trial.projects().count == beforeInvalid else {
            return "FAIL delivery invalid import wrote a file"
        }

        // Existing-file and stale-revision writes must fail without touching bytes.
        let originalBytes = try Data(contentsOf: copy)
        var refusedExisting = false
        do { try opened.saveProject(copy.path, create: true, revision: 0) } catch { refusedExisting = true }
        guard refusedExisting, try Data(contentsOf: copy) == originalBytes else {
            return "FAIL delivery existing-file guard"
        }
        let stalePath = temp.appendingPathComponent("stale.rad3d")
        let blank = Rad3DCoreBridge()
        let staged = try blank.candidate(1, revision: 0, a: 80, b: 50, c: 6)
        try staged.saveProject(stalePath.path, create: true, revision: 0)
        let staleBytes = try Data(contentsOf: stalePath)
        let nextStage = try staged.candidate(2, revision: staged.revision(), a: 40, b: 25, c: 10)
        var refusedStale = false
        do { try nextStage.saveProject(stalePath.path, create: false, revision: 0) } catch { refusedStale = true }
        guard refusedStale, try Data(contentsOf: stalePath) == staleBytes else {
            return "FAIL delivery stale-revision guard"
        }

        // A generator failure must surface as an error, never a success state.
        let readOnly = temp.appendingPathComponent("readonly")
        try fm.createDirectory(at: readOnly, withIntermediateDirectories: true)
        try fm.setAttributes([.posixPermissions: 0o555], ofItemAtPath: readOnly.path)
        defer { try? fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: readOnly.path) }
        let denied = readOnly.appendingPathComponent("denied.rad3d")
        var refusedDisk = false
        do { try opened.saveProject(denied.path, create: true, revision: 0) } catch { refusedDisk = true }
        guard refusedDisk, !fm.fileExists(atPath: denied.path) else {
            return "FAIL delivery read-only guard"
        }

        // A recovery copy is independently readable and matches the committed model.
        let snapshots = try await trial.checkpoint("交付恢复")
        guard let recovery = snapshots.first else { return "FAIL delivery recovery checkpoint" }
        let (recovered, _) = try await PlateSession().load(recovery)
        guard recovered.stage == 3, abs(recovered.volume - expected) < 1e-5 else {
            return "FAIL delivery recovery readback"
        }

        // Export artifacts are non-empty; reopen/export validation remains in verifyKernel.
        let step = try await trial.export("交付验收", format: "step")
        let stl = try await trial.export("交付验收", format: "stl")
        let stepBytes = (try? Data(contentsOf: step))?.count ?? 0
        let stlBytes = (try? Data(contentsOf: stl))?.count ?? 0
        guard fm.fileExists(atPath: step.path), fm.fileExists(atPath: stl.path),
              stepBytes > 0, stlBytes > 0 else {
            return "FAIL delivery export artifacts"
        }
        return "PASS fileDelivery export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 deleteTrash=1 emptyTrash=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1"
    }
    #endif
}
#endif

#if UI_PREVIEW
struct ContentView: View {
    var body: some View { Text("界面预览 · 未链接几何内核") }
}
#else
private struct DimensionPrompt: Equatable {
    let title: String
    let value: Double
    let contour: Int
    let edge: Int
    var field: MeasureField = .length
    var y = false
    var anchor: CGPoint = .zero
}

struct ContentView: View {
    @State private var session = PlateSession()
    @State private var committed = PlateState()
    @State private var preview: PlateState?
    @State private var selection = Selection()
    @State private var digits = 3
    @State private var grid = true
    @State private var snapDefault = true
    @State private var surfaceStyle = SurfaceStyle.shaded
    @State private var visibleEdges = true
    @State private var hiddenEdges = false
    @State private var failure: String?
    @State private var camera = Camera()
    @State private var inputs = ["80", "50", "6"]
    @State private var recipes = [["80","50","6"], ["40","25","10"], ["3"]]
    @State private var busy = false
    @State private var previewTask: Task<Void, Never>?
    @FocusState private var field: Int?
    @State private var file: URL?
    @State private var diskRevision: UInt64?
    @State private var projects: [URL] = []
    @State private var recoveries: [URL] = []
    @State private var trashedProjects: [URL] = []
    @State private var projectRenamePrompt = false
    @State private var projectRenameTarget: URL?
    @State private var projectRenameText = ""
    @State private var projectTrashPrompt = false
    @State private var projectTrashTarget: URL?
    @State private var projectDeletePrompt = false
    @State private var projectDeleteTarget: URL?
    @State private var projectEmptyTrashPrompt = false
    @State private var name = ""
    @State private var naming = false
    @State private var discardWarning = false
    @State private var destination: URL?
    @State private var exporting: ExportItem?
    @State private var importingFile = false
    @State private var importMode: ImportMode = .project
    @State private var stepImportNotice = false
    @State private var message = ""
    @State private var free = true
    @State private var draft: Draft?
    @State private var lastStableDraft: Draft?
    @State private var selectedRegion: Int?
    @State private var regionSketch: SketchSnapshot?
    @State private var regionSupport: PickID = .zero
    @State private var regionSketchID: Int32?
    @State private var regionProfile: Int = 0
    @State private var regionPoint: SketchUV?
    @State private var pairTool: Operation?
    private var pairMode: Bool { pairTool != nil }
    @State private var pairPicks: [ProfilePairPick] = []
    @State private var pairPreview: PlateState?
    @State private var pairTask: Task<Void,Never>?
    @State private var pairBusy = false
    @State private var pendingEdgeTool: Operation?
    @State private var sketchPlaneMode = false
    @State private var hoveredSketchPlane: Int?
    @State private var planeEntry: SketchPlaneEntryAnimation?
    @State private var pointMove = false
    @State private var moveStart: SIMD3<Double>?
    @State private var solidBounds: (center: SIMD3<Double>, half: SIMD3<Double>)?
    @State private var validatedSolid: ModelEdit?
    @State private var solidDragBase: ModelEdit?
    @State private var axisBase = SIMD3<Double>.zero
    @State private var canvasSize: CGSize = .zero
    @State private var extrudeDragBase: Double = 6
    @State private var profileEdit: ProfileEdit?
    @State private var primitive: SketchPrimitive?
    @State private var projectionEdges = [SketchProfile]()
    @State private var polygonSides = 6
    @State private var polygonInner = false
    @State private var rectangleMode: SketchPrimitive = .rectangle
    @State private var circleMode: SketchPrimitive = .circle
    @State private var ellipseMode: SketchPrimitive = .ellipse
    @State private var slotMode: SketchPrimitive = .slot
    @State private var patternMode: ProfileTool = .linearPattern
    @State private var shapeField: ShapeField?
    @State private var splineTool = false
    @AppStorage("splineMode") private var splineModeRaw = SketchSplineMode.fit.rawValue
    @State private var profilePreview: SketchSnapshot?
    @State private var validatedEdit: ProfileEdit?
    @State private var profileError: String?
    @State private var numericCircle = false
    @State private var enteringHeight = false
    @State private var numericShapePrompt = false
    @State private var numericShapeX = "80"
    @State private var numericShapeY = "50"
    private struct ModelNumber {
        let title, unit: String
        let key: WritableKeyPath<ModelEdit,Double>?
    }
    @State private var modelNumber: ModelNumber?
    @State private var modelBuffer = ""
    @State private var edit: ModelEdit?
    @State private var pulling = false
    @State private var dragCommand: ModelEdit?
    @State private var dragState: PlateState?
    @State private var dragTask: Task<Void,Never>?
    @State private var target: Int32 = 0
    @State private var palette = false
    @State private var showLibrary = false
    @State private var showProjects = false
    @State private var showConstraintList = false
    @State private var dimensionPrompt = false
    @State private var pendingDimension: DimensionPrompt?
    @State private var dimensionText = ""
    @State private var movingSketch: Draft?
    @State private var dimensionPreview: SketchSnapshot?
    @State private var dimensionError: String?
    @State private var renamePrompt = false
    @State private var renameTarget: Int32?
    @State private var renameText = ""
    @AppStorage("leftHand") private var leftHand = false
    @AppStorage("appTheme") private var appTheme = "dark"

    private var preferredScheme: ColorScheme { appTheme == "light" ? .light : .dark }
    private var pullResult: PlateState? { pulling ? dragState : preview }
    private var viewportState: PlateState { edit == nil ? shown : committed }

    private var regionArrowOrigin: SIMD3<Double>? {
        guard let sketch = regionSketch, sketch.profiles.indices.contains(regionProfile) else { return nil }
        if sketch.profiles.count > 1, let regionPoint { return sketch.plane.world(regionPoint) }
        var points = sketch.profiles[regionProfile].samplePoints.map { sketch.plane.world($0) }
        if points.count > 1, points.first == points.last { points.removeLast() }
        guard !points.isEmpty else { return nil }
        return points.reduce(SIMD3<Double>.zero, +) / Double(points.count)
    }

    private var pickableSketches: [SketchSnapshot] {
        guard free, !busy, draft == nil, edit == nil, !sketchPlaneMode,
              pairMode || (pendingEdgeTool == nil && !selection.multiple) else { return [] }
        return committed.sketches.filter { $0.visible }
    }

    private var showExtrudeArrow: Bool {
        guard edit?.sketchId != 0, let sketch = regionSketch else { return false }
        return sketch.profiles.indices.contains(regionProfile) && edit?.op != .revolve && edit?.op != .through
    }

    /// A grid-only world when there is no visible solid, so a new project is a
    /// real 3D workspace (not an empty panel). Sketch bounds give the camera a
    /// useful center once a sketch exists; otherwise the world origin is used.
    private var worldMesh: SceneMesh {
        var low = SIMD3<Double>(repeating: .infinity)
        var high = SIMD3<Double>(repeating: -.infinity)
        for sketch in committed.sketches where sketch.visible {
            for profile in sketch.profiles {
                for uv in profile.samplePoints {
                    let p = sketch.plane.world(uv)
                    low = simd_min(low, p)
                    high = simd_max(high, p)
                }
            }
        }
        if low.x.isFinite {
            return SceneMesh(center: (low + high) / 2,
                             radius: max(20, simd_length(high - low) / 2 * 1.15))
        }
        return SceneMesh(center: .zero, radius: 50)
    }
    private var title: String { file?.deletingPathExtension().lastPathComponent ?? "未命名零件" }
    private var empty: Bool { committed.bodies.isEmpty && committed.sketches.isEmpty }
    private var hasBody: Bool { !committed.bodies.isEmpty }
    private var dirty: Bool { committed.revision != (diskRevision ?? 0) }
    private var showingSketch: Bool { draft != nil && edit == nil }

    private static func starterDraft(plane: Int32 = 0) -> Draft {
        var d = Draft(plane: plane)
        d.name = "草图 01"
        return d
    }

    private static func sketchName(_ sketches: [SketchSnapshot]) -> String {
        let used = Set(sketches.map(\.name))
        var n = (sketches.map(\.id).max() ?? 0) + 1
        while used.contains("草图 " + String(format: "%02d", n)) { n += 1 }
        return "草图 " + String(format: "%02d", n)
    }

    private func makeDraft(plane: Int32, support: PickID = .zero,
                           sketches: [SketchSnapshot]? = nil) -> Draft {
        var d = Draft(plane: plane, support: support, scene: committed.mesh)
        d.snap = snapDefault
        d.name = Self.sketchName(sketches ?? committed.sketches)
        return d
    }

    private func performFile(_ work: @escaping @MainActor () async throws -> Void) {
        guard !busy, preview == nil, pairPreview == nil else { return }
        field = nil
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do { try await work() }
            catch { message = ""; failure = error.localizedDescription }
        }
    }

    private func checkpoint() async {
        do { recoveries = try await session.checkpoint(title) }
        catch { message = "恢复副本写入失败，请手动保存"; failure = error.localizedDescription }
    }

    private func save(_ filename: String, updating: Bool) {
        performFile {
            message = "保存中…"
            file = try await session.save(filename, diskRevision: updating ? diskRevision : nil)
            diskRevision = committed.revision
            message = ""
            if let file, !projects.contains(file) { projects.insert(file, at: 0) }
        }
    }

    private func loadProject(_ url: URL?) async throws {
        let state: PlateState
        let values: [[String]]
        if let url {
            (state, values) = try await session.load(url)
        } else {
            session = PlateSession()
            state = PlateState()
            values = [["80","50","6"],["40","25","10"],["3"]]
        }
        free = true
        // New projects open in the blank 3D world (grid/axes), not in an
        // implicit XY sketch. Start a sketch from the left Sketch menu.
        draft = nil
        lastStableDraft = nil
        target = 0
        let recovering = url?.deletingLastPathComponent().lastPathComponent == ".recovery"
        file = recovering ? nil : url
        diskRevision = file == nil ? nil : state.revision
        committed = state
        selection = Selection()
        recipes = values
        inputs = state.stage < 3 ? values[state.stage] : []
        camera = Camera()
        showLibrary = false
        showConstraintList = false
        edit = nil
        preview = nil
        selectedRegion = nil
        regionSketch = nil
        regionProfile = 0
        pendingEdgeTool = nil
        sketchPlaneMode = false
        cancelSketchPlaneEntry()
        regionSupport = .zero
        // A saved project that contains only sketches should still expose its
        // closed profiles for selection in the 3D world.
        regionSketchID = (url != nil && state.bodies.isEmpty)
            ? state.sketches.last(where: { $0.visible })?.id : nil
        failure = nil
        message = ""
    }

    private func switchProject(_ url: URL?) {
        performFile { try await loadProject(url) }
    }

    private func importProject(_ url: URL) {
        performFile {
            message = "正在导入工程…"
            let imported = try await session.importProject(from: url)
            try await refreshProjectLists()
            if dirty {
                destination = imported
                discardWarning = true
                message = ""
            } else {
                try await loadProject(imported)
                message = "已从「文件」导入 " + imported.lastPathComponent
            }
        }
    }

    private func importStep(_ url: URL) {
        performFile {
            let before = committed.bodies.count
            message = "正在导入 STEP…"
            let state = try await session.importStep(from: url)
            committed = state
            preview = nil
            edit = nil
            draft = nil
            lastStableDraft = nil
            selection = Selection()
            target = state.bodies.last?.body ?? 0
            camera = Camera()
            free = true
            showLibrary = false
            showConstraintList = false
            failure = nil
            let added = max(0, state.bodies.count - before)
            message = "已导入 \(added) 个实体（当前共 \(state.bodies.count) 个；STEP 装配关系不保留）"
            await checkpoint()
        }
    }

    private func refreshProjectLists() async throws {
        projects = try await session.projects()
        recoveries = try await session.snapshots()
        trashedProjects = try await session.trashedProjects()
    }

    private func copyProject(_ url: URL) {
        performFile {
            let copy = try await session.copyProject(url)
            try await refreshProjectLists()
            message = "已复制为 " + copy.lastPathComponent
        }
    }

    private func beginRenameProject(_ url: URL) {
        projectRenameTarget = url
        projectRenameText = url.deletingPathExtension().lastPathComponent
        projectRenamePrompt = true
    }

    private func commitProjectRename() {
        guard let target = projectRenameTarget else { projectRenamePrompt = false; return }
        let newName = projectRenameText
        projectRenamePrompt = false
        projectRenameTarget = nil
        performFile {
            let wasCurrent = sameFilePath(file, target)
            let renamed = try await session.renameProject(target, to: newName)
            if wasCurrent { file = renamed }
            try await refreshProjectLists()
            message = "已重命名为 " + renamed.lastPathComponent
        }
    }

    private func beginTrashProject(_ url: URL) {
        if sameFilePath(file, url) && dirty {
            failure = "当前工程有未保存的修改，请先保存后再移入回收站"
            return
        }
        projectTrashTarget = url
        projectTrashPrompt = true
    }

    private func commitTrashProject() {
        guard let target = projectTrashTarget else { projectTrashPrompt = false; return }
        projectTrashPrompt = false
        projectTrashTarget = nil
        let wasCurrent = sameFilePath(file, target)
        performFile {
            _ = try await session.moveProjectToTrash(target)
            if wasCurrent { try await loadProject(nil) }
            try await refreshProjectLists()
            message = wasCurrent ? "已移入回收站并新建工程" : "已移入回收站"
        }
    }

    private func restoreProject(_ url: URL) {
        performFile {
            let restored = try await session.restoreProject(url)
            try await refreshProjectLists()
            message = "已恢复为 " + restored.lastPathComponent
        }
    }

    private func requestSwitch(_ url: URL?) {
        guard !busy else { return }
        if dirty { destination = url; discardWarning = true }
        else { switchProject(url) }
    }

    private func closeProjectsAnd(_ action: @escaping () -> Void) {
        showProjects = false
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4, execute: action)
    }

    private func projectModified(_ url: URL) -> String {
        let values = try? url.resourceValues(forKeys: [.contentModificationDateKey, .fileSizeKey])
        let date = values?.contentModificationDate?.formatted(.dateTime.month().day().hour().minute()) ?? "—"
        if let bytes = values?.fileSize {
            return date + " · " + ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file)
        }
        return date
    }

    private var projectBrowser: some View {
        NavigationStack {
            List {
                if let file {
                    Section("当前工程") {
                        VStack(alignment: .leading, spacing: 3) {
                            Text(file.deletingPathExtension().lastPathComponent).font(.headline)
                            Text(projectModified(file)).font(.caption).foregroundStyle(.secondary)
                        }
                    }
                }
                Section("已保存工程") {
                    if projects.isEmpty {
                        Text("尚无已保存工程").foregroundStyle(.secondary)
                    }
                    ForEach(projects, id: \.self) { url in
                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.headline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                if sameFilePath(file, url) {
                                    Text("当前").font(.caption).foregroundStyle(.secondary)
                                }
                                Button("打开") { closeProjectsAnd { requestSwitch(url) } }
                                    .buttonStyle(.borderedProminent)
                                Menu("更多") {
                                    Button("复制") { copyProject(url) }
                                    Button("重命名…") { closeProjectsAnd { beginRenameProject(url) } }
                                    Button("移入回收站", role: .destructive) { closeProjectsAnd { beginTrashProject(url) } }
                                }
                            }
                        }
                    }
                }
                if !recoveries.isEmpty {
                    Section("恢复副本（打开后另存）") {
                        ForEach(recoveries, id: \.self) { url in
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.subheadline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button("打开并另存") { closeProjectsAnd { requestSwitch(url) } }
                            }
                        }
                    }
                }
                if !trashedProjects.isEmpty {
                    Section {
                        ForEach(trashedProjects, id: \.self) { url in
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.subheadline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button("恢复") { restoreProject(url) }
                                Menu("更多") {
                                    Button("永久删除…", role: .destructive) {
                                        projectDeleteTarget = url
                                        projectDeletePrompt = true
                                    }
                                }
                            }
                        }
                    } header: {
                        HStack {
                            Text("回收站")
                            Spacer()
                            Button("清空回收站…", role: .destructive) { projectEmptyTrashPrompt = true }
                                .font(.caption)
                        }
                    }
                }
                Section("更多") {
                    Button("从「文件」导入工程…") {
                        closeProjectsAnd { importMode = .project; importingFile = true }
                    }
                    Button("另存到「文件」…") {
                        guard let file else { return }
                        closeProjectsAnd {
                            performFile {
                                message = "正在准备工程副本…"
                                exporting = ExportItem(url: try await session.exportProjectCopy(named: file.deletingPathExtension().lastPathComponent))
                                message = ""
                            }
                        }
                    }.disabled(empty)
                }
            }
            .navigationTitle("项目管理")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("关闭") { showProjects = false }
                }
                ToolbarItem(placement: .primaryAction) {
                    Button("新建工程") { closeProjectsAnd { requestSwitch(nil) } }
                }
            }
            .task { try? await refreshProjectLists() }
            .confirmationDialog("永久删除这个工程？", isPresented: $projectDeletePrompt,
                                presenting: projectDeleteTarget) { url in
                Button("永久删除", role: .destructive) {
                    projectDeleteTarget = nil
                    performFile {
                        try await session.permanentlyDeleteTrash(url)
                        try await refreshProjectLists()
                        message = "已永久删除 " + url.lastPathComponent
                    }
                }
                Button("取消", role: .cancel) { projectDeleteTarget = nil }
            } message: { url in
                Text("将永久删除「\(url.deletingPathExtension().lastPathComponent)」，无法恢复。")
            }
            .confirmationDialog("清空回收站？", isPresented: $projectEmptyTrashPrompt) {
                Button("清空回收站", role: .destructive) {
                    performFile {
                        try await session.emptyTrash()
                        try await refreshProjectLists()
                        message = "回收站已清空"
                    }
                }
                Button("取消", role: .cancel) {}
            } message: {
                Text("回收站内工程将全部永久删除，无法恢复。")
            }
        }
    }

    private var fileMenu: some View {
        Menu {
            Button("新建工程") { requestSwitch(nil) }
            if !recoveries.isEmpty {
                Menu("恢复副本 · 打开后另存") {
                    ForEach(recoveries, id: \.self) { url in
                        Button(url.deletingPathExtension().lastPathComponent) { requestSwitch(url) }
                    }
                }
            }
            Button("项目管理…") { showProjects = true }
            if !trashedProjects.isEmpty {
                Menu("回收站") {
                    ForEach(trashedProjects, id: \.self) { url in
                        Button("恢复 " + url.deletingPathExtension().lastPathComponent) {
                            restoreProject(url)
                        }
                    }
                }
            }
            Divider()
            Button("保存") {
                if file == nil { name = title; naming = true }
                else { save(title, updating: true) }
            }.disabled(empty || !dirty)
            Button("另存为…") { name = title + " 副本"; naming = true }.disabled(empty)
            Button("另存到「文件」…") {
                performFile {
                    message = "正在准备工程副本…"
                    exporting = ExportItem(url: try await session.exportProjectCopy(named: title))
                    message = ""
                }
            }.disabled(empty)
            Button("从「文件」导入工程…") { importMode = .project; importingFile = true }
            Button("导入 STEP 模型…") { stepImportNotice = true }
            Divider()
            ForEach(["step","stl"], id: \.self) { format in
                Button(format == "step" ? "导出 STEP…" : "导出 STL（精细 · mm）…") {
                    performFile {
                        message = "正在生成并校验 \(format.uppercased())…"
                        exporting = ExportItem(url: try await session.export(title, format: format))
                        message = ""
                    }
                }.disabled(empty || !hasBody)
            }
        } label: { Label("文件", systemImage: "folder") }
        .disabled(pulling || busy || preview != nil || edit != nil)
        .alert("保存到本地工程", isPresented: $naming) {
            TextField("工程名称", text: $name)
            Button("取消", role: .cancel) {}
            Button("保存") { save(name, updating: false) }
        }
        .alert("放弃未保存的建模更改？", isPresented: $discardWarning) {
            Button("取消", role: .cancel) {}
            Button("放弃并继续", role: .destructive) { switchProject(destination) }
        }
        .alert("重命名工程", isPresented: $projectRenamePrompt) {
            TextField("工程名称", text: $projectRenameText)
            Button("取消", role: .cancel) { projectRenameTarget = nil }
            Button("重命名") { commitProjectRename() }
        } message: {
            Text("只重命名应用内的工程文件；同名工程不会被覆盖。")
        }
        .alert("移入回收站？", isPresented: $projectTrashPrompt) {
            Button("取消", role: .cancel) { projectTrashTarget = nil }
            Button("移入回收站", role: .destructive) { commitTrashProject() }
        } message: {
            Text("可在「项目管理」的回收站恢复。当前打开的工程若被移入，会关闭并新建空工程。")
        }
        .alert("导入 STEP 的装配关系可能丢失", isPresented: $stepImportNotice) {
            Button("取消", role: .cancel) {}
            Button("选择 STEP 文件") { importMode = .step; importingFile = true }
        } message: {
            Text("多实体将展开为独立实体；装配树、实例约束与 PMI 不保留。源文件只读取，不会覆盖。")
        }
        .fileImporter(isPresented: $importingFile, allowedContentTypes: [.item],
                      allowsMultipleSelection: false) { result in
            switch result {
            case .success(let urls):
                if let url = urls.first {
                    let mode = importMode
                    Task { @MainActor in
                        if mode == .step { importStep(url) } else { importProject(url) }
                    }
                }
            case .failure(let error):
                if (error as NSError).code != NSUserCancelledError {
                    failure = error.localizedDescription
                }
            }
        }
        .sheet(item: $exporting) { item in
            ExportPicker(item: item) { success in
                let prefix = item.url.pathExtension.lowercased() == "rad3d"
                    ? "已保存到「文件」 " : "已导出 "
                message = success ? prefix + item.url.lastPathComponent : ""
                exporting = nil
            }.onDisappear { try? FileManager.default.removeItem(at: item.url.deletingLastPathComponent()) }
        }
    }

    private var shown: PlateState { preview ?? pairPreview ?? committed }

    private func updateModelPreview(_ command: ModelEdit?) {
        validatedSolid = nil
        guard let command, !(command.op == .align && command.data.isEmpty), !busy, !(command.op == .move && command.vector == .zero), !(inlineDistance && command.amount == 0) else {
            previewTask?.cancel()
            previewTask = nil
            preview = nil
            return
        }
        // One kernel job in flight. Keep displaying the last mesh while the
        // Pencil moves and sample the latest distance after each completion.
        if previewTask != nil { return }
        let revision = committed.revision
        previewTask = Task { @MainActor in
            defer { if !Task.isCancelled { previewTask = nil } }
            var next = command
            while !Task.isCancelled, !busy, committed.revision == revision {
                do {
                    let result = try await session.apply(next, revision: revision, preview: true)
                    guard !Task.isCancelled, !busy, committed.revision == revision,
                          let current = edit else { return }
                    if current.op == next.op && current.sketchId == next.sketchId && current.contour == next.contour {
                        preview = result
                        if current == next && current.op.directSolid { validatedSolid = current }
                        failure = nil
                    }
                } catch {
                    guard !Task.isCancelled, !busy, edit != nil else { return }
                    if edit == next {
                        preview = nil
                        failure = error.localizedDescription
                    }
                }
                guard let current = edit, current != next else { return }
                next = current
            }
        }
    }

    private func cancelEditCommand() {
        // Only the task that acquired busy may release it.
        guard !busy else { return }
        previewTask?.cancel()
        previewTask = nil
        validatedSolid = nil
        preview = nil
        failure = nil
        selection.ids.removeAll()
        edit = nil
        Task { await session.discard() }
    }

    private var currentBody: Int32 {
        if let id = selection.ids.last { return Int32(id.x) }
        let visible = committed.bodies.filter { $0.amount != 0 }
        return visible.first(where: { $0.body == target })?.body ?? visible.last?.body ?? 0
    }

    // MARK: Sketch objects and persistence

    private func newSketch(plane: Int32, support: PickID = .zero) {
        guard free, !busy, !pulling, edit == nil else { return }
        cancelSketchPlaneEntry()
        if pairMode { stopProfilePair(clearFailure: false) }
        splineTool = false
        var fresh = makeDraft(plane: plane, support: support)
        fresh.centerOnSketchOrigin()
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        sketchPlaneMode = false
        selection.ids.removeAll()
        failure = nil
        field = nil
        draft = fresh
        lastStableDraft = fresh
    }

    /// Fold the selected 3D plane onto the screen, then zoom through and fade
    /// out to reveal the origin-centred sketch. The selected plane stays the
    /// same visual object through the whole move; there is no cross-fade.
    private func beginSketchEntry(plane: Int32, support: PickID = .zero) {
        guard free, !busy, !pulling, edit == nil else { return }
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
            guard planeEntry?.id == entry.id, free, !busy, !pulling, edit == nil else {
                if planeEntry?.id == entry.id { cancelSketchPlaneEntry() }
                return
            }
            newSketch(plane: plane, support: support)
            // newSketch cancels the flip entry; restore it so the appearing
            // sketch surface can start the reveal at the right moment.
            planeEntry = entry
            DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
                if planeEntry?.id == entry.id { planeEntry = nil }
            }
        }
    }

    private func beginFaceSketchEntry(_ id: PickID) {
        guard free, !busy, !pulling, edit == nil else { return }
        guard let m = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
              m.nx*m.nx + m.ny*m.ny + m.nz*m.nz > 0.99 else { failure = "请选取一个平面"; return }
        target = Int32(id.x)
        beginSketchEntry(plane: 3, support: id)
    }

    private func cancelSketchPlaneEntry() {
        planeEntry = nil
    }

    /// The zoom/fade starts only once the sketch surface has actually
    /// appeared, so a delayed SwiftUI commit cannot leave the reveal running
    /// behind the 3D view where nobody can see it.
    private func startSketchEntryReveal() {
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
    private func sketchPlaneEntryShape(plane: Int32, support: PickID) -> (corners: [CGPoint], aspect: CGFloat)? {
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

    private func startFace(_ id: PickID) {
        guard free, !busy, !pulling, edit == nil else { return }
        guard let m = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
              m.nx*m.nx + m.ny*m.ny + m.nz*m.nz > 0.99 else { failure = "请选取一个平面"; return }
        target = Int32(id.x)
        newSketch(plane: 3, support: id)
    }

    private func editSketch(_ snapshot: SketchSnapshot) {
        guard !busy, !pulling, edit == nil else { return }
        draft = Draft(snapshot: snapshot, scene: committed.mesh)
        draft?.snap = snapDefault
        lastStableDraft = draft
        cancelSketchPlaneEntry()
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        sketchPlaneMode = false
        splineTool = false
        showLibrary = false
        selection.ids.removeAll()
        failure = nil
        field = nil
    }

    private func persistStroke(_ proposed: Draft) {
        guard !busy else { return }
        let command = SketchCommand.put(proposed)
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.applySketch(command)
                committed = state
                preview = nil
                let snapshot: SketchSnapshot?
                if proposed.id != 0 {
                    snapshot = state.sketches.first(where: { $0.id == proposed.id })
                } else {
                    snapshot = state.sketches.first(where: { $0.name == proposed.name }) ??
                        state.sketches.max(by: { $0.id < $1.id })
                }
                if var updated = draft, let snapshot {
                    updated.apply(snapshot)
                    updated.hint = proposed.hint
                    draft = updated
                    lastStableDraft = updated
                }
                await checkpoint()
            } catch {
                failure = error.localizedDescription
                if let stable = lastStableDraft { draft = stable }
            }
        }
    }

    private func editActiveSketch(_ command: SketchCommand, hint: String? = nil,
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
                failure = error.localizedDescription
                if clearPicks, let stable = lastStableDraft { draft = stable }
            }
        }
    }

    private func addConstraint(_ kind: SketchConstraintKind) {
        guard let d = draft, d.id != 0, let constraint = d.makeConstraint(kind) else {
            failure = "请选择 \(kind.label) 约束需要的直线、圆或端点"
            return
        }
        editActiveSketch(.addConstraint(d.id, constraint), hint: "已添加\(kind.label)约束")
    }

    // MARK: Left toolbar deletion

    private func sketchDeletablePicks(_ d: Draft) -> [SketchPick] {
        d.picks.filter {
            d.profiles.indices.contains($0.contour) && ($0.kind == .edge || $0.kind == .circle ||
                ($0.kind == .vertex && d.profiles[$0.contour].standalonePoint == true))
        }
    }

    private func canEraseSelection(_ active: Draft) -> Bool {
        !active.paused && active.id != 0 && !sketchDeletablePicks(active).isEmpty
    }

    private func deleteTool(_ active: Draft?) -> some View {
        let canErase = active.map(canEraseSelection) ?? false
        // A picked region represents a whole sketch only for a single profile.
        let target = active == nil && !pairMode && !sketchPlaneMode && regionSketch?.profiles.count == 1
            && regionSketch?.feature == 0 ? regionSketch : nil
        let title = target != nil ? "删除草图" : (active?.splinePoint != nil ? "删除样条点" : "删除")
        return railGroup(alignment: .leading) {
            SketchToolRow(title: title, systemImage: "trash") {
                if let active, canErase { deleteSketchSelection(active) }
                else if let target { deleteSketch(target) }
            }.disabled(busy || sketchOverlayOpen || (!canErase && target == nil))
        }
    }

    private func deleteSketchSelection(_ d: Draft) {
        guard !busy else { return }
        if let index = d.splinePoint {
            var next = d
            guard next.removeSplinePoint(index) else {
                failure = "无法移除此样条点"
                return
            }
            var command = SketchCommand.put(next)
            command.action = "reshape"
            editActiveSketch(command, hint: "已删除样条点")
            return
        }
        let picks = sketchDeletablePicks(d)
        guard !picks.isEmpty else {
            failure = "请先用 Apple Pencil 选择要删除的边或圆"
            return
        }
        editActiveSketch(.erase(d.id, picks: picks), hint: "已删除所选草图图元")
    }

    // MARK: Freehand spline drawing and extension

    private var splineModeKind: SketchSplineMode {
        SketchSplineMode(rawValue: splineModeRaw) ?? .fit
    }

    private func activateSpline(_ mode: SketchSplineMode) {
        guard !busy else { return }
        dismissCanvasTools()
        splineModeRaw = mode.rawValue
        splineTool = true
        draft?.picks.removeAll()
        failure = nil
    }

    @ViewBuilder private func splineModeButtons() -> some View {
        ForEach([SketchSplineMode.fit, .control], id: \.rawValue) { mode in
            Button {
                activateSpline(mode)
            } label: {
                Label(splineModeKind == mode ? "\(mode.title)样条（当前）" : "\(mode.title)样条",
                      systemImage: mode.symbol)
            }
        }
    }

    private func splineStroke(_ points: [SketchUV], target: SketchPick?, atEnd: Bool) {
        guard splineTool, !busy, let active = draft, points.count >= 2 else { return }
        var next = active
        guard next.applySplineStroke(mode: splineModeKind, stroke: points,
                                     target: target, atEnd: atEnd) != nil else {
            failure = "样条轨迹无效，请重新绘制"
            return
        }
        next.picks.removeAll()
        next.hint = ""
        failure = nil
        message = ""
        commitSplineProposal(next)
    }

    private func commitSplineProposal(_ proposed: Draft) {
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
                failure = error.localizedDescription
                if let stable = lastStableDraft { draft = stable }
            }
        }
    }

    private func askDimension() {
        guard let target = draft?.dimensionTarget else {
            failure = "请先用 Apple Pencil 选中一条直线或一个圆"
            return
        }
        presentDimension(contour: target.contour, edge: target.edge)
    }

    private func dimensionTapped(contour: Int, edge: Int) {
        presentDimension(contour: contour, edge: edge)
    }

    private func presentDimension(contour: Int, edge: Int) {
        guard let d = draft, d.profiles.indices.contains(contour) else { return }
        let profile = d.profiles[contour]
        if let slot = SlotGuide(profile) {
            let target = SketchPick(kind:.edge,contour:contour,index:edge)
            if d.picks == [target] {
                shapeField = edge % 2 == 1 ? .width : slot.curved ? .slotRadius : .length
            } else {
                draft?.picks = [target]
                draft?.hint = "点按槽的尺寸调整整个轮廓"
            }
            return
        }
        if !profile.isCircle, profile.chain.indices.contains(edge), profile.isSpline(edge) {
            failure = "样条不支持数值尺寸，可拖动端点或控制点调整"
            return
        }
        let isCircle = profile.isCircle
        draft?.picks = [SketchPick(kind:isCircle ? .circle : .edge,contour:contour,index:edge)]
        openMeasure(isCircle || !profile.isStraight(edge) ? .radius : .length,false,.zero)
    }

    private func openMeasure(_ field: MeasureField,_ y: Bool,_ anchor: CGPoint) {
        guard let d = draft, let e = EdgeMeasurements(d), !busy else { return }
        let value = e.value(field,y:y)
        let title = field.rawValue + (field.coordinate ? (y ? " Y" : " X") : "")
        pendingDimension = DimensionPrompt(title:title,value:value,contour:e.pick.contour,edge:e.pick.index,
                                           field:field,y:y,anchor:anchor)
        dimensionText = String(format:"%.6f",value).replacingOccurrences(of:"\\.?0+$",with:"",options:.regularExpression)
        dimensionPreview = nil; dimensionError = nil; failure = nil; dimensionPrompt = true
    }

    private func closeDimension() {
        dimensionPrompt = false; pendingDimension = nil; dimensionPreview = nil; dimensionError = nil
    }

    private func measureCommand() -> SketchCommand? {
        guard let d = draft, let t = pendingDimension, let e = EdgeMeasurements(d),
              e.pick.contour == t.contour, e.pick.index == t.edge,
              let value = Double(dimensionText) else { return nil }
        return e.command(d,field:t.field,y:t.y,value:value)
    }

    private func previewMeasure() async {
        dimensionPreview = nil; dimensionError = nil
        guard let d = draft, let command = measureCommand() else {
            dimensionError = "请输入有效数值"; return
        }
        do {
            try await Task.sleep(nanoseconds:90_000_000)
            let state = try await session.applySketch(command,previewOnly:true)
            try Task.checkCancellation()
            dimensionPreview = state.sketches.first { $0.id == d.id }
        } catch {
            if !Task.isCancelled { dimensionError = error.localizedDescription }
        }
    }

    private func applyDimension() {
        guard !busy, dimensionError == nil else { return }
        if let t = pendingDimension, let value = Double(dimensionText), abs(t.value-value)<0.00000051 {
            closeDimension(); return
        }
        guard let command = measureCommand() else { dimensionError = "请检查输入范围"; return }
        closeDimension()
        editActiveSketch(command,hint:"参数已更新",clearPicks:false)
    }

    @ScaledMetric(relativeTo:.body) private var dimensionFont = SketchStyle.Dimension.fontSize
    private func saveLabel(_ key:DimensionKey, _ vector:SketchUV) {
        draft?.labelOffsets[key] = vector
        lastStableDraft?.labelOffsets[key] = vector
    }

    private func measureOverlay(_ active: Draft) -> some View {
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
                    let hint = result.ellipse != nil ? "已更新椭圆" : result.polygonGuide != nil ? "已更新多边形" :
                        SlotGuide(result) != nil ? "已更新槽" : "已更新长方形"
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
                             error:dimensionError,cancel:closeDimension,accept:applyDimension)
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
        .onChange(of:active.paused) { _ in closeDimension() }
        .onChange(of:active.id) { _ in closeDimension() }
        .onChange(of:committed.id) { _ in closeDimension() }
        .onDisappear { shapeField = nil; movingSketch = nil; closeDimension() }
    }

    private static func numberText(_ value: Double) -> String {
        let text = value.formatted(.number.precision(.fractionLength(0...3)))
        return text.replacingOccurrences(of: ",", with: "")
    }

    private func removeConstraint(_ constraint: SketchConstraint) {
        guard let d = draft else { return }
        showConstraintList = false
        editActiveSketch(.removeConstraint(d.id, constraint: constraint.id), hint: "已移除约束")
    }

    private func modifySketchObject(_ command: SketchCommand) {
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
                } else if let active = draft, let snapshot = state.sketches.first(where: { $0.id == active.id }) {
                    var updated = active
                    updated.apply(snapshot)
                    draft = updated
                    lastStableDraft = updated
                }
                await checkpoint()
            } catch {
                failure = error.localizedDescription
            }
        }
    }

    private func toggleSketchVisibility(_ snapshot: SketchSnapshot) {
        modifySketchObject(.visibility(snapshot.id, !snapshot.visible))
    }

    private func copySketch(_ snapshot: SketchSnapshot) {
        modifySketchObject(.copy(snapshot.id))
    }

    private func deleteSketch(_ snapshot: SketchSnapshot) {
        guard snapshot.feature == 0 else {
            failure = "此草图已用于建模，不能单独删除；请先撤销对应特征"
            return
        }
        modifySketchObject(.delete(snapshot.id))
    }

    private func beginRename(_ snapshot: SketchSnapshot) {
        renameTarget = snapshot.id
        renameText = snapshot.name
        renamePrompt = true
    }

    private func confirmRename() {
        let text = renameText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let renameTarget, !text.isEmpty else { failure = "请输入有效的草图名称"; return }
        modifySketchObject(.rename(renameTarget, text))
        renamePrompt = false
    }

    private func undoSketch(redo: Bool = false) {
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
                selection.ids.removeAll()
                await checkpoint()
            } catch { failure = error.localizedDescription }
        }
    }

    private func exitSketch() {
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

    private func resumeSketch() {
        draft?.paused = false
        splineTool = false
        selectedRegion = nil
        lastStableDraft = draft
        failure = nil
    }

    private func completeSketch() {
        draft = nil
        cancelSketchPlaneEntry()
        splineTool = false
        lastStableDraft = nil
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        sketchPlaneMode = false
        selection.ids.removeAll()
        failure = nil
        camera = Camera()
    }

    private func shortcut(_ squeeze: Bool) {
        guard !sketchOverlayOpen else { return }
        guard !busy, !pulling, edit == nil else { return }
        if squeeze && free { palette = true }
        else if draft != nil { undoSketch() }
        else { selection.ids.removeAll() }
    }

    // MARK: Modeling commands

    private func runModel(_ command: ModelEdit) {
        guard !busy else { return }
        if pairMode { stopProfilePair(clearFailure: false) }
        let revision = committed.revision
        previewTask?.cancel()
        previewTask = nil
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
                selection.ids = []
                regionSketch = nil
                regionSketchID = nil
                regionProfile = 0
                preview = nil
                if command.sketchId != 0 || command.op == .extrude || command.op == .revolve {
                    draft = nil
                    lastStableDraft = nil
                }
                edit = nil
                await checkpoint()
            } catch { failure = error.localizedDescription }
        }
    }

    private static func numericShape(_ base: Draft, isCircle: Bool, x: Double, y: Double) -> Draft? {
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

    private func insertNumericShape() {
        guard !busy, var d = draft else { return }
        guard let x = Double(numericShapeX), x.isFinite, x > 0.001 else { failure = "请输入有效的宽（mm）"; return }
        let y = Double(numericShapeY) ?? 0
        guard numericCircle || (y.isFinite && y > 0.001) else { failure = "请输入有效的高度（mm）"; return }
        guard let shaped = Self.numericShape(d, isCircle: numericCircle, x: x, y: y) else {
            failure = "无法生成数值图形"; return
        }
        d = shaped
        draft = d
        selectedRegion = nil
        failure = nil
        numericShapePrompt = false
        persistStroke(d)
    }

    private func beginRegion(_ op: Operation, sketch explicitSketch: SketchSnapshot? = nil,
                             profile explicitProfile: Int? = nil, point: SketchUV? = nil) {
        guard !busy else { return }
        if pairMode { stopProfilePair(clearFailure: false) }
        guard let sketch = explicitSketch ?? regionSketch else {
            failure = "请先点选一个封闭草图区域"
            return
        }
        let profile = explicitProfile ?? regionProfile
        guard sketch.profiles.indices.contains(profile), sketch.profiles[profile].closed,
              !sketch.profiles[profile].isConstruction else {
            failure = "该区域未闭合，无法成型"
            return
        }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = "当前没有可切除/合并的实体，请先拉伸一个实体"
            return
        }
        failure = nil
        pendingEdgeTool = nil
        sketchPlaneMode = false
        regionSketch = sketch
        regionProfile = profile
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

    private var sweepAvailable: Bool {
        let visible = committed.sketches.filter { $0.visible }
        return visible.contains { section in
            section.profiles.contains { $0.closed && !$0.isConstruction } && visible.contains { path in
                path.id != section.id && path.profiles.contains { !$0.isEmpty && !$0.isConstruction }
            }
        }
    }

    private var loftCandidateCount: Int {
        committed.sketches.filter { $0.visible }.reduce(0) { total, sketch in
            total + sketch.profiles.filter { $0.closed && !$0.isConstruction }.count
        }
    }

    private var pairCommand: ModelEdit? {
        guard pairPicks.count == 2 else { return nil }
        return ModelEdit(op: pairTool ?? .loft, sketchId: pairPicks[0].sketchID,
                         sketchIdB: pairPicks[1].sketchID,
                         profileA: Int32(pairPicks[0].profile), profileB: Int32(pairPicks[1].profile))
    }

    private var pairControlAnchor: CGPoint? {
        guard pairPicks.count == 2 else { return nil }
        let mesh = viewportState.mesh ?? worldMesh
        let center = (pairPicks[0].anchor + pairPicks[1].anchor) / 2
        let projected = camera.project(center, mesh: mesh, viewport: canvasSize)
        guard projected.x.isFinite, projected.y.isFinite else { return nil }
        let x = min(max(projected.x, 96), max(96, canvasSize.width - 96))
        let y = min(max(projected.y - 52, 54), max(54, canvasSize.height - 120))
        return CGPoint(x: x, y: y)
    }

    private func pairIcon(_ name: String, active: Bool = false) -> some View {
        Image(systemName: name).font(.system(size: 15, weight: .semibold))
            .foregroundStyle(active ? Color.white : Color.primary)
            .frame(width: 38, height: 38)
            .background(active ? AnyShapeStyle(Color.blue) : AnyShapeStyle(.regularMaterial), in: Circle())
            .overlay(Circle().stroke(active ? Color.blue : Color.secondary.opacity(0.35), lineWidth: 1))
    }

    private func stopProfilePair(clearFailure: Bool = true) {
        pairTask?.cancel()
        pairTask = nil
        pairTool = nil
        pairPicks.removeAll()
        pairPreview = nil
        pairBusy = false
        if clearFailure { failure = nil }
    }

    private func clearProfilePairPicks() {
        pairTask?.cancel()
        pairTask = nil
        pairPicks.removeAll()
        pairPreview = nil
        pairBusy = false
        failure = nil
    }

    private func startProfilePair(_ tool: Operation = .loft) {
        guard free, draft == nil, edit == nil, !busy, preview == nil, !pulling else { return }
        guard tool == .sweep ? sweepAvailable : loftCandidateCount >= 2 else {
            failure = tool == .sweep ? "请选择独立的截面和路径草图" : "至少需要两个可见的闭合草图区域才能放样"
            return
        }
        stopProfilePair(clearFailure: false)
        pairTool = tool
        clearRegionForPair()
        failure = nil
    }

    private func clearRegionForPair() {
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        regionPoint = nil
        selectedRegion = nil
        selection.ids.removeAll()
        pendingEdgeTool = nil
        sketchPlaneMode = false
        palette = false
    }

    private func pairTap(_ sketch: SketchSnapshot, _ index: Int, _ point: SketchUV) {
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

    private func updatePairPreview() {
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
                guard !Task.isCancelled, pairMode, pairPicks == picks,
                      committed.revision == revision else { return }
                pairPreview = state
                failure = nil
            } catch {
                guard !Task.isCancelled, pairMode, pairPicks == picks,
                      committed.revision == revision else { return }
                pairPreview = nil
                failure = error.localizedDescription
            }
        }
    }

    private func commitProfilePair() {
        guard pairMode, let command = pairCommand, pairPreview != nil, !busy else { return }
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.apply(command, revision: committed.revision)
                committed = state
                stopProfilePair()
                selection.ids.removeAll()
                await checkpoint()
            } catch { failure = error.localizedDescription }
        }
    }

    private func pairHandle(_ anchor: CGPoint) -> some View {
        HStack(spacing: 5) {
            Button { stopProfilePair() } label: { pairIcon("xmark") }
                .accessibilityLabel(pairTool == .sweep ? "取消扫掠" : "取消放样")
            Button { clearProfilePairPicks() } label: { pairIcon("arrow.counterclockwise") }
                .accessibilityLabel("重选截面")
            Button { commitProfilePair() } label: { pairIcon("checkmark", active: pairPreview != nil) }
                .disabled(pairPreview == nil || busy)
                .accessibilityLabel(pairTool == .sweep ? "确认扫掠" : "确认放样")
            if pairBusy { ProgressView().controlSize(.small) }
        }
        .padding(4)
        .background(.regularMaterial, in: Capsule())
        .overlay(Capsule().stroke(.white.opacity(0.16), lineWidth: 0.6))
        .position(anchor)
    }

    private var inlineDistance: Bool {
        guard let edit else { return false }
        return [.extrude, .cut, .join, .pushPull].contains(edit.op)
    }

    private func changeDistance(_ distance: Double) {
        guard var cmd = edit, inlineDistance, distance.isFinite, !busy else { return }
        cmd.amount = distance
        if cmd.sketchId != 0 && cmd.face != 0 {
            cmd.op = distance < 0 ? .cut : .join
        }
        edit = cmd
    }

    private func distanceAnchor(_ cmd: ModelEdit, mesh: SceneMesh) -> CGPoint {
        if let origin = regionArrowOrigin, let sketch = regionSketch, cmd.sketchId == sketch.id {
            return camera.project(origin + sketch.plane.normalSIMD * cmd.amount, mesh: mesh, viewport: canvasSize)
        }
        if let face = mesh.metrics.first(where: { $0.kind == 0 && $0.body == cmd.body && $0.element == cmd.face }) {
            let origin = SIMD3(face.x, face.y, face.z)
            let normal = SIMD3(face.nx, face.ny, face.nz)
            return camera.project(origin + normal * cmd.amount, mesh: mesh, viewport: canvasSize)
        }
        return CGPoint(x: canvasSize.width / 2, y: canvasSize.height / 2)
    }

    private func setRegionOp(_ op: Operation) {
        guard var cmd = edit, cmd.sketchId != 0 else { return }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = "当前没有可切除/合并的实体，请先拉伸一个实体"
            return
        }
        cmd.op = op
        if op == .revolve { cmd.amount = 360 }
        failure = nil
        edit = cmd
    }

    private func startEdgeTool(_ op: Operation) {
        guard currentBody > 0 else { failure = "请先选择实体"; return }
        pendingEdgeTool = op
        selection.kind = .edge
        selection.ids.removeAll()
        failure = nil
        message = ""
    }

    private func pickMovePoint(_ id: PickID) {
        guard let cmd = edit, cmd.op == .move, pointMove, !busy else { return }
        guard let m = committed.mesh?.metrics.first(where: {
            $0.kind == PickKind.vertex.rawValue && $0.body == id.x && $0.element == id.y
        }) else { failure = "请点选可见顶点"; return }
        let point = SIMD3(m.x,m.y,m.z)
        if let start = moveStart {
            guard simd_distance(start,point) > 1e-7 else { failure = "请选择不同的目标顶点"; return }
            edit?.vector = point-start
            pointMove = false
        } else {
            guard id.x == cmd.body else { failure = "起点须在待移动实体上"; return }
            moveStart = point
        }
        failure = nil
    }

    private func moveAxes(_ mesh: SceneMesh) -> MoveHandles? {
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

    private func moveAxis(_ index: Int, _ delta: Double?) {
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

    private func begin(_ op: Operation) {
        guard !busy else { return }
        if pairMode { stopProfilePair(clearFailure: false) }
        pointMove = false
        moveStart = nil
        failure = nil
        pendingEdgeTool = nil
        var cmd = ModelEdit(op: op, body: currentBody)
        if let d = draft {
            guard d.id != 0 else { failure = "请先用 Apple Pencil 绘制草图"; return }
            guard d.ready else { failure = "请先闭合全部草图轮廓"; return }
            let formable = d.profiles.indices.filter {
                d.profiles[$0].closed && !d.profiles[$0].isConstruction
            }
            if d.paused {
                guard let region = selectedRegion, formable.contains(region) else {
                    failure = "请先点选一个封闭区域，再选择拉伸/切除"
                    return
                }
                cmd.contour = region
            } else if formable.isEmpty {
                failure = "没有可成型的普通封闭轮廓"
                return
            } else if formable.count > 1 {
                failure = "请退出草图后点选要成型的区域"
                return
            } else { cmd.contour = formable[0] }
            cmd.sketchId = d.id
            if d.planeIndex == 3, d.support.x != 0 {
                cmd.body = Int32(d.support.x)
                cmd.face = Int32(d.support.y)
            }
            if op == .revolve { cmd.amount = 360 }
            camera = Camera()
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
                    failure = "请在同一实体上选择要偏移的面"; return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
                cmd.face = Int32(selection.ids.first!.y)
            }
            if op == .rotateEdge {
                guard selection.kind == .edge, selection.ids.count == 1,
                      let edge = selection.ids.first else { failure = "请先选一条直边"; return }
                cmd.body = Int32(edge.x)
                cmd.data = [Double(edge.y)]
            }
            if op == .circular { cmd.amount = 90; cmd.copies = 4 }
            if [.copy,.array].contains(op) { cmd.vector.x = 20 }
            if [.fillet,.chamfer,.shell].contains(op) {
                guard selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else { failure = "请选择同一实体上的元素"; return }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op.boolean {
                cmd.face = committed.bodies.first { $0.body != cmd.body }?.body ?? 0
                cmd.copies = 0
            }
        }
        edit = cmd
    }

    private func pullFace(_ command: ModelEdit?, finished: Bool) {
        guard free, !busy, edit == nil else { return }
        if finished {
            dragTask?.cancel()
            dragTask = nil
            dragState = nil
            dragCommand = nil
            pulling = false
            failure = nil
            if let command {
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
        dragTask = Task { @MainActor in
            var previous: ModelEdit?
            while !Task.isCancelled && pulling {
                let latest = dragCommand
                if let latest, latest != previous {
                    do {
                        let result = try await session.apply(latest, revision: committed.revision, preview: true)
                        guard !Task.isCancelled, pulling else { return }
                        if let now = dragCommand, now.amount.sign == latest.amount.sign { dragState = result }
                    } catch {
                        if !Task.isCancelled { dragState = nil }
                    }
                }
                previous = latest
                try? await Task.sleep(nanoseconds: 32_000_000)
            }
        }
    }

    private func editFeature(_ item: ModelItem) {
        guard let op = item.operation,
              [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op) else { return }
        showLibrary = false
        preview = nil
        edit = ModelEdit(op: [.width,.height,.diameter].contains(op) ? op : .update,
                         face: item.feature, amount: item.amount)
    }

    // MARK: Tool rails

    @ViewBuilder private var sketchPlaneButtons: some View {
        if selection.kind == .face, let id = selection.ids.last {
            Button("在所选面上绘制") { startFace(id) }
        }
        ForEach(0..<3, id: \.self) { i in
            Button(["XY 顶面", "XZ 前面", "YZ 侧面"][i]) { newSketch(plane: Int32(i)) }
        }
    }

    private func closeProfileEdit() {
        profileEdit = nil
        validatedEdit = nil
        profilePreview = nil
        profileError = nil
    }

    private func profilePanel(_ input: ProfileEdit, _ active: Draft) -> some View {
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
                let result = try await session.applySketch(command, previewOnly:true, baseRevision:committed.revision)
                guard !Task.isCancelled, profileEdit == input,
                      let preview = result.sketches.first(where:{ $0.id == active.id }) else { return }
                profilePreview = preview
                validatedEdit = input
            } catch { if !Task.isCancelled && profileEdit == input { profilePreview = nil; profileError = error.localizedDescription } }
        }
    }

    private func activateSketchTool(_ next:ProfileEdit) {
        if let current = profileEdit, current.tool == next.tool, current.pattern?.id == next.pattern?.id { return }
        dismissCanvasTools()
        failure = nil
        profileEdit = next
    }

    private func sketchAction(_ tool:ProfileTool, _ symbol:String, _ active:Draft) -> some View {
        SketchToolRow(title:tool == .offset ? "偏移边" : tool.title,systemImage:symbol,active:profileEdit?.tool == tool) {
            activateSketchTool(ProfileEdit(tool))
        }.disabled(busy || dimensionPrompt || active.id == 0 || active.isEmpty ||
                   (tool != .trim && active.picks.isEmpty))
    }

    private func startNumericShape(circle:Bool) {
        numericCircle = circle
        dismissCanvasTools()
        enteringHeight = false
        numericShapeX = "80"
        numericShapeY = "50"
        numericShapePrompt = true
    }

    private func activatePrimitive(_ tool: SketchPrimitive) {
        switch tool {
        case .rectangle, .centerRectangle, .threeRectangle: rectangleMode = tool
        case .circle, .threeCircle: circleMode = tool
        case .ellipse, .threeEllipse: ellipseMode = tool
        case .slot, .arcSlot: slotMode = tool
        case .polygon(let sides,let inner): polygonSides = sides; polygonInner = inner
        default: break
        }
        dismissCanvasTools()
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

    private func primitiveButton(_ tool: SketchPrimitive, _ title: String, _ icon: String) -> some View {
        SketchToolRow(title:title, systemImage:icon, active:primitive == tool) {
            activatePrimitive(tool)
        }.disabled(busy)
    }

    @ViewBuilder private func variant<Options: View>(_ title:String, _ icon:String, _ detail:String,
        active:Bool, activate:@escaping () -> Void, @ViewBuilder options:() -> Options) -> some View {
        let row = ToolRailItem(title:title,systemImage:icon,active:active,more:true,detail:detail)
        if active {
            Menu { options() } label: { row }
        } else {
            Button(action:activate) { row }
        }
    }

    @ViewBuilder private func sketchActions(_ active:Draft) -> some View {
        Button {
            dismissCanvasTools()
            draft?.picks.removeAll()
        } label: {
            ToolRailItem(title: "直线 / 弧", systemImage: "scribble.variable",
                         active: !sketchOverlayOpen && !splineTool && primitive == nil, detail: "自动识别")
        }.accessibilityLabel("直线、圆弧和圆").disabled(busy)
        variant("样条曲线",splineModeKind.symbol,splineModeKind.title,active:splineTool,
                activate:{ activateSpline(splineModeKind) }) { splineModeButtons() }.disabled(busy)
        primitiveButton(.point, "点", "smallcircle.filled.circle")
        variant("长方形","rectangle",numericShapePrompt && !numericCircle ? "输入宽高" : rectangleMode == .centerRectangle ? "中心" :
                rectangleMode == .threeRectangle ? "三点" : "对角线",active:primitive == rectangleMode || (numericShapePrompt && !numericCircle),
                activate:{ activatePrimitive(rectangleMode) }) {
            Button("对角线") { activatePrimitive(.rectangle) }
            Button("中心") { activatePrimitive(.centerRectangle) }
            Button("三点") { activatePrimitive(.threeRectangle) }
            Button("输入宽高") { startNumericShape(circle:false) }
        }.disabled(busy)
        variant("圆","circle.circle",numericShapePrompt && numericCircle ? "输入直径" : circleMode == .threeCircle ? "三点" : "圆心",
                active:primitive == circleMode || (numericShapePrompt && numericCircle),
                activate:{ activatePrimitive(circleMode) }) {
            Button("圆心和半径") { activatePrimitive(.circle) }
            Button("三点圆") { activatePrimitive(.threeCircle) }
            Button("输入直径") { startNumericShape(circle:true) }
        }.disabled(busy)
        variant("椭圆","oval",ellipseMode == .threeEllipse ? "三点" : "中心",active:primitive == ellipseMode,
                activate:{ activatePrimitive(ellipseMode) }) {
            Button("中心和包围框") { activatePrimitive(.ellipse) }
            Button("三点 · 中心、长轴、短轴") { activatePrimitive(.threeEllipse) }
        }.disabled(busy)
        let polygon = SketchPrimitive.polygon(polygonSides,incircle:polygonInner)
        variant("多边形","pentagon",(polygonInner ? "内切圆" : "外接圆")+" · \(polygonSides) 边",active:primitive == polygon,
                activate:{ activatePrimitive(polygon) }) {
            ForEach([false,true],id:\.self) { inner in
                Section(inner ? "内切圆" : "外接圆") {
                    ForEach(SketchPrimitive.polygonCounts,id:\.self) { n in
                        Button("正\(n)边形") { activatePrimitive(.polygon(n,incircle:inner)) }
                    }
                }
            }
        }.disabled(busy)
        variant("槽","capsule",slotMode == .arcSlot ? "圆弧槽" : "中心到中心",active:primitive == slotMode,
                activate:{ activatePrimitive(slotMode) }) {
            Button("直槽 · 中心到中心") { activatePrimitive(.slot) }
            Button("圆弧槽") { activatePrimitive(.arcSlot) }
        }.disabled(busy)
        primitiveButton(.project, "投影", ToolIcon.project.rawValue).disabled(committed.mesh == nil)
    }

    @ViewBuilder private func sketchEdits(_ active: Draft) -> some View {
        sketchAction(.trim,"scissors",active)
        sketchAction(.offset,ToolIcon.offset.rawValue,active)
        primitiveButton(.extend, "延伸", "arrow.right.to.line").disabled(active.isEmpty)
        primitiveButton(.fillet, "圆角", ToolIcon.fillet.rawValue).disabled(active.isEmpty)
        sketchAction(.translate,"arrow.up.and.down.and.arrow.left.and.right",active)
        sketchAction(.rotate,"rotate.right",active)
        sketchAction(.mirror,"arrow.left.and.right",active)
        variant("阵列", (patternMode == .circularPattern ? ToolIcon.arrayCircular : .arrayLinear).rawValue,
                patternMode.title,
                active:profileEdit?.tool == .linearPattern || profileEdit?.tool == .circularPattern,
                activate:{ activateSketchTool(ProfileEdit(patternMode)) }) {
            patternChoices(active)
        }.disabled(!active.canStartPattern || busy || dimensionPrompt)
        constructionToggle(active)
    }

    private func constructionContours(_ d: Draft) -> Set<Int> {
        Set(d.picks.compactMap { pick in
            guard d.profiles.indices.contains(pick.contour), pick.kind == .edge || pick.kind == .circle else { return nil }
            return pick.contour
        })
    }

    /// Construction is a profile-level data flag. Selecting any edge of a
    /// contour toggles that whole contour, matching how the data model stores
    /// regions; construction stays pickable, snappable and constrained but is
    /// excluded from region fills and forming.
    private func constructionToggle(_ active: Draft) -> some View {
        let targets = constructionContours(active)
        let on = !targets.isEmpty && targets.allSatisfy { active.profiles[$0].isConstruction }
        return SketchToolRow(title: on ? "普通线" : "构造线", systemImage: "square.dashed", active: on) {
            toggleConstruction(active)
        }.disabled(busy || dimensionPrompt || active.id == 0 || targets.isEmpty)
    }

    private func toggleConstruction(_ d: Draft) {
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

    @ViewBuilder private func patternChoices(_ active: Draft) -> some View {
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

    private func compactEdits(_ active: Draft) -> some View {
        let detail = profileEdit?.tool.title ?? (primitive == .extend ? "延伸" : primitive == .fillet ? "圆角" : "")
        return Menu {
            ForEach([ProfileTool.trim,.offset,.translate,.rotate,.mirror],id:\.rawValue) { tool in
                Button(tool.title) { activateSketchTool(ProfileEdit(tool)) }
                    .disabled(dimensionPrompt || active.id == 0 || active.isEmpty || (tool != .trim && active.picks.isEmpty))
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
            ToolRailItem(title:"更多",systemImage:"ellipsis",active:!detail.isEmpty,more:true,detail:detail)
        }.disabled(busy)
    }

    private func railHistory(_ active: Draft?, height: CGFloat) -> some View {
        VStack(alignment:.leading,spacing:6) {
            railGroup(alignment:.leading) {
                SketchToolRow(title:"对象列表",systemImage:"square.stack.3d.up") {
                    dismissCanvasTools()
                    showLibrary = true
                }
            }
            HStack(spacing:6) {
                ForEach([false,true],id:\.self) { redo in
                    let available = redo ? committed.canRedo : committed.canUndo
                    let allowed = active.map { d in
                        !sketchOverlayOpen && (redo ? d.id != 0 || d.firstStrokeRedoID != nil : d.id != 0 && !d.profiles.isEmpty)
                    } ?? true
                    railGroup(alignment:.leading) {
                        Button {
                            if active != nil { undoSketch(redo:redo) }
                            else { runModel(ModelEdit(op:redo ? .redo : .undo)) }
                        } label: {
                            Image(systemName:redo ? "arrow.uturn.forward.circle" : "arrow.uturn.backward.circle")
                                .font(.system(size:23)).frame(width:44,height:height).contentShape(Rectangle())
                        }.accessibilityLabel(redo ? "重做" : "撤销").disabled(busy || !available || !allowed)
                    }
                }
            }
        }
    }

    private var leftRail: some View {
        GeometryReader { geo in
            let empty = draft?.isEmpty == true
            let compact = showingSketch && draft?.paused == false && geo.size.height < (empty ? 24 : 23)*44+32
            let rows: CGFloat = showingSketch ? (draft?.paused == true ? 9 : (compact ? 15 : 24) + (empty ? 1 : 0)) : 18
            let height = min(44,max(28,(geo.size.height-32)/rows))
            VStack(alignment: .leading, spacing: 6) {
                if showingSketch, let active = draft {
                    railHistory(active,height:height)
                    railGroup(alignment: .leading) {
                        if active.paused {
                            SketchToolRow(title: "继续绘制", systemImage: "pencil.tip", active: true) { resumeSketch() }
                            SketchToolRow(title: "完成草图", systemImage: "checkmark") { completeSketch() }
                        } else {
                            SketchToolRow(title: "退出草图", systemImage: "checkmark") { dismissCanvasTools(); exitSketch() }
                        }
                        if active.isEmpty {
                            Menu { sketchPlaneButtons } label: {
                                ToolRailItem(title: "草图平面", systemImage: "square.on.square", active:true, more:true, detail:active.planeLabel)
                            }.disabled(sketchOverlayOpen)
                        }
                    }
                    if !active.paused {
                        railGroup(alignment: .leading) { sketchActions(active) }
                    }
                    railGroup(alignment: .leading) {
                        if compact {
                            compactEdits(active)
                        } else {
                        if !active.paused { sketchEdits(active) }
                        SketchToolRow(title: "标注尺寸", systemImage: "ruler") { dismissCanvasTools(); askDimension() }
                            .disabled(active.paused || active.dimensionTarget == nil)
                        if active.paused {
                            if selectedRegion != nil, active.ready {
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
                                    ToolRailItem(title: "更多成型", systemImage: "cube", more:true)
                                }
                            } else if active.ready {
                                ToolRailItem(title: "选择区域", systemImage: "hand.tap")
                            } else {
                                ToolRailItem(title: "未闭合", systemImage: "lock.open")
                            }
                        } else if active.ready {
                            ToolRailItem(title: "轮廓闭合", systemImage: "cube")
                        } else {
                            ToolRailItem(title: "未闭合", systemImage: "lock.open")
                        }
                        }
                    }
                    deleteTool(active)

                } else if free && edit == nil {
                    railHistory(nil,height:height)
                    railGroup(alignment: .leading) {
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
                                ToolRailItem(title: "更多成型", systemImage: "cube", more:true)
                            }
                            SketchToolRow(title: "清除选择", systemImage: "xmark") {
                                regionSketch = nil
                                regionSketchID = nil
                                regionProfile = 0
                            }
                        }
                        if pairMode {
                            SketchToolRow(title: "取消", systemImage: "xmark") { stopProfilePair() }
                        } else {
                            SketchToolRow(title: "放样", systemImage: "rectangle.stack") { startProfilePair() }
                                .disabled(loftCandidateCount < 2)
                            SketchToolRow(title:"扫掠",systemImage:ToolIcon.sweep.rawValue) {
                                startProfilePair(.sweep)
                            }.disabled(!sweepAvailable)
                            if !sketchPlaneMode && !selection.ids.isEmpty && currentBody > 0 {
                                SketchToolRow(title:"分割",systemImage:"rectangle.split.2x1") { begin(.split) }
                                SketchToolRow(title:"偏移面",systemImage:ToolIcon.offsetFace.rawValue) { begin(.offsetFaces) }
                                    .disabled(selection.kind != .face)
                                SketchToolRow(title:"缩放",systemImage:"arrow.up.left.and.arrow.down.right") { begin(.scale) }
                                SketchToolRow(title:"对齐",systemImage:"align.horizontal.center") { begin(.align) }
                                    .disabled(committed.bodies.filter { $0.amount != 0 }.count < 2)
                            }
                        }
                        SketchToolRow(title: "绘制草图", systemImage: "square.and.pencil", active: sketchPlaneMode) {
                            if pairMode { stopProfilePair() }
                            if !sketchPlaneMode { hoveredSketchPlane = nil }
                            sketchPlaneMode = true
                            pendingEdgeTool = nil
                            failure = nil
                            message = ""
                        }
                        if sketchPlaneMode {
                            SketchToolRow(title: "取消", systemImage: "xmark") { sketchPlaneMode = false }
                        }
                        if selection.kind == .face, selection.ids.count == 1, currentBody > 0 {
                            SketchToolRow(title: "推拉", systemImage: ToolIcon.pushPull.rawValue) {
                                if let id = selection.ids.first {
                                    pullFace(ModelEdit(op: .pushPull, body: Int32(id.x), face: Int32(id.y), amount: 1), finished: true)
                                }
                            }
                            SketchToolRow(title: "抽壳", systemImage: ToolIcon.shell.rawValue) { begin(.shell) }
                        }
                        if let pending = pendingEdgeTool {
                            SketchToolRow(title: pending == .fillet ? "圆角" : "倒角",
                                systemImage: "checkmark.circle", active: true) {
                                begin(pending)
                            }
                                .disabled(selection.kind != .edge || selection.ids.isEmpty || currentBody <= 0)
                            SketchToolRow(title: "取消", systemImage: "xmark") { pendingEdgeTool = nil }
                        } else if selection.kind == .edge, !selection.ids.isEmpty, currentBody > 0 {
                            SketchToolRow(title: "圆角", systemImage: ToolIcon.fillet.rawValue) { begin(.fillet) }
                            SketchToolRow(title: "倒角", systemImage: ToolIcon.chamfer.rawValue) { begin(.chamfer) }
                        } else if currentBody > 0 {
                            Menu {
                                Button("圆角…") { startEdgeTool(.fillet) }
                                Button("倒角…") { startEdgeTool(.chamfer) }
                            } label: { ToolRailItem(title: "圆角 / 倒角", systemImage: ToolIcon.fillet.rawValue, more:true) }
                        }
                        if currentBody > 0 {
                            Menu {
                                Button("绕所选直边旋转") { begin(.rotateEdge) }
                                    .disabled(selection.kind != .edge || selection.ids.count != 1)
                                Button("双点平移") {
                                    begin(.move)
                                    pointMove = true
                                }
                                ForEach([Operation.move,.copy,.rotate,.mirror,.array,.circular], id: \.self) { op in
                                    Button(op.label) { begin(op) }
                                }
                            } label: { ToolRailItem(title: "变换", systemImage: "move.3d", more:true) }
                            if committed.bodies.count > 1 {
                                Menu {
                                    ForEach([Operation.union,.subtract,.intersect], id: \.self) { op in
                                        Button(op.label) { begin(op) }
                                    }
                                } label: { ToolRailItem(title: "布尔运算", systemImage: "circle.circle", more:true) }
                            }
                        }
                    }
                    deleteTool(nil)

                }
            }.padding(1).environment(\.railHeight,height)
        }
            .frame(width: 128)
            .buttonStyle(.plain).menuIndicator(.hidden)
            .foregroundStyle(.white)
    }

    private var railGridText: String {
        guard showingSketch, let draft else { return "10" }
        let scale = min(canvasSize.width, canvasSize.height) / 120 * draft.scale
        return Self.numberText(Double(Draft.gridInterval(scale)))
    }

    private func fitWorkspace() {
        if showingSketch, var active = draft {
            active.realignView()
            active.offset = .zero
            active.scale = 1
            active.fitToContent(canvas: canvasSize)
            draft = active
            lastStableDraft = active
        } else { camera = Camera() }
    }

    private func rotateWorkspace(_ sign: CGFloat) {
        if showingSketch {
            draft?.rotation += sign * .pi/2
        } else {
            camera.yaw -= Float(sign) * .pi/2
        }
    }

    private var orientationControl: some View {
        ZStack(alignment: .top) {
            ViewCube(camera: showingSketch ? Camera(yaw: -Float(draft?.rotation ?? 0), tilt: 0) : camera) { direction in
                if showingSketch { resetSketchViewRotation() }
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

    private func railLabel(_ title: String, symbol: String, detail: String = "", active: Bool = false) -> some View {
        HStack(spacing: 7) {
            VStack(alignment:.trailing, spacing:1) {
                Text(title).font(.system(size:13, weight:.semibold))
                if !detail.isEmpty { Text(detail).font(.system(size:10)).foregroundStyle(.secondary) }
            }.lineLimit(1).minimumScaleFactor(0.8).shadow(color:.black,radius:3)
            .frame(width:74,alignment:.trailing)
            Group {
                if let icon = ToolIcon(rawValue: symbol) {
                    ToolIconView(icon: icon).frame(width: 20, height: 20)
                } else if symbol == "magnet" {
                    ZStack(alignment: .top) {
                        Path { path in
                            path.move(to: CGPoint(x: 4, y: 4))
                            path.addLine(to: CGPoint(x: 4, y: 13))
                            path.addArc(center: CGPoint(x: 11, y: 13), radius: 7,
                                        startAngle: .degrees(180), endAngle: .zero, clockwise: true)
                            path.addLine(to: CGPoint(x: 18, y: 4))
                        }.stroke(lineWidth: 5).frame(width: 22, height: 23)
                        Image(systemName: "bolt.fill").font(.system(size: 11)).foregroundStyle(.white)
                    }
                } else {
                    Image(systemName:symbol).font(.system(size:18,weight:.medium))
                }
            }
                .foregroundStyle(active ? Color.cyan : Color.white)
                .frame(width:44,height:44)
        }.contentShape(Rectangle())
    }

    // Bound SwiftUI metadata depth at the group boundary. Expanding both
    // rails into the canvas type overflows the device stack in Debug builds.
    private func railGroup<Rows: View>(alignment: Alignment = .trailing, @ViewBuilder rows: () -> Rows) -> AnyView {
        AnyView(VStack(spacing:0, content:rows)
            .background(alignment:alignment) {
                RoundedRectangle(cornerRadius:12,style:.continuous)
                    .fill(Color(white:0.17).opacity(0.97))
                    .overlay(RoundedRectangle(cornerRadius:12).stroke(.white.opacity(0.13),lineWidth:0.8))
                    .frame(width:44)
            })
    }

    private var viewSettings: some View {
        railGroup {
            let snap = draft?.snap ?? snapDefault
            Button {
                snapDefault = !snap
                draft?.snap = !snap
            } label: {
                railLabel("自动吸附", symbol:"magnet", detail:snap ? "开" : "关",active:snap)
            }
            Button { grid.toggle() } label: {
                HStack(spacing:7) {
                    Text("网格").font(.system(size:13,weight:.semibold)).frame(width:74,alignment:.trailing)
                    VStack(spacing:0) {
                        Text(railGridText).monospacedDigit().minimumScaleFactor(0.6).lineLimit(1)
                        Text("毫米")
                    }.font(.system(size:11,weight:.semibold)).frame(width:44,height:44)
                    .foregroundStyle(grid ? Color.white : Color.gray)
                }.contentShape(Rectangle())
            }.accessibilityValue(grid ? "网格显示" : "网格隐藏")
            Menu {
                Button("适配全部") { fitWorkspace() }
                if showingSketch {
                    Button("回正草图") { resetSketchViewRotation() }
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
            } label: { railLabel("视图",symbol:"cube") }
        }
    }

    private var displaySettings: some View {
        railGroup {
            Menu {
                Toggle("显示网格",isOn:$grid)
                if showingSketch {
                    Toggle("显示尺寸标注",isOn:Binding(get:{ draft?.showDimensions ?? false },set:{ draft?.showDimensions = $0 }))
                    Button("重置标注位置") {
                        draft?.labelOffsets.removeAll()
                        lastStableDraft?.labelOffsets.removeAll()
                    }.disabled(draft?.labelOffsets.isEmpty != false)
                    Toggle("显示全部测量",isOn:Binding(get:{ draft?.showAllMeasurements ?? false },set:{ draft?.showAllMeasurements = $0 }))
                    Toggle("显示约束",isOn:Binding(get:{ draft?.showRelations ?? false },set:{ draft?.showRelations = $0 }))
                }
                Section("三维着色器") {
                    Picker("着色器模式",selection:$surfaceStyle) {
                        ForEach(SurfaceStyle.allCases,id:\.self) { style in Text(style.name).tag(style) }
                    }.pickerStyle(.inline)
                    Toggle("显示边线",isOn:$visibleEdges)
                    Toggle("显示隐藏边",isOn:$hiddenEdges)
                }
            } label: {
                railLabel("显示模式",symbol:"circle.lefthalf.filled",detail:surfaceStyle.name)
            }
            Button { fitWorkspace() } label: {
                railLabel("适配",symbol:"arrow.up.left.and.arrow.down.right")
            }
        }
    }

    private func relationSettings(_ active: Draft) -> some View {
        VStack(spacing:6) {
            railGroup {
                Button {
                    if showConstraintList { showConstraintList = false }
                    else { dismissCanvasTools(); showConstraintList = true }
                } label: {
                    railLabel("约束设置",symbol:ToolIcon.constraint.rawValue,detail:"已添加 \(active.constraints.count)",active:showConstraintList)
                }
            }
            railGroup {
                ForEach(SketchConstraintKind.panelKinds, id: \.self) { kind in
                    let enabled = !sketchOverlayOpen && active.canAdd(kind)
                    Button { addConstraint(kind) } label: {
                        HStack(spacing:7) {
                            Text(kind.label).font(.system(size:13,weight:.semibold))
                                .frame(width:74,alignment:.trailing)
                            RelationIcon(kind:kind).frame(width:44,height:42)
                        }.contentShape(Rectangle())
                    }.disabled(!enabled).opacity(enabled ? 1 : 0.46)
                }
            }
        }
    }

    private var rightRail: some View {
        VStack(alignment:.trailing,spacing:5) {
            orientationControl
            ScrollView(.vertical,showsIndicators:false) {
                VStack(alignment:.trailing,spacing:6) {
                    viewSettings
                    displaySettings
                    if showingSketch, let active = draft, !active.paused {
                        Divider().frame(width:44)
                        relationSettings(active)
                    }
                }.padding(1)
            }.frame(maxHeight:showingSketch ? 730 : 232)
        }
        .frame(width:128,alignment:.trailing)
        .buttonStyle(.plain).menuIndicator(.hidden)
        .foregroundStyle(.white)
        .disabled(busy)
    }

    // MARK: Edit bar and canvas overlays

    private func modelTooltipHeight(_ command: ModelEdit) -> CGFloat {
        if pointMove && command.op == .move { return 82 }
        switch command.op {
        case .circular: return 425
        case .rotate, .mirror, .mirrorCopy: return 380
        case .array, .move, .copy: return 260
        default: return 185
        }
    }

    private func modelCalculator(_ target:ModelNumber,_ command:ModelEdit) -> some View {
        GeometryReader { geo in
            let mesh = viewportState.mesh ?? worldMesh
            let anchor = moveAxes(mesh)?.center ?? (command.op.directSolid ? solidBodyAnchor(command,mesh) : distanceAnchor(command,mesh:mesh))
            let n = Double(modelBuffer) ?? .nan
            let valid = n.isFinite && (!command.op.directSolid || abs(n) <= 100000) && !(command.op == .scale && n <= 0) && (target.key != nil || ((2...50).contains(n) && n.rounded() == n))
            DimensionPad(title:target.title,unit:target.unit,text:$modelBuffer,
                         error:valid ? nil : target.key == nil ? "数量须为 2 至 50 的整数" : "请输入有效数值",
                         cancel:{ modelNumber = nil }) {
                guard valid, var updated = edit else { return }
                if let key = target.key { updated[keyPath:key] = n }
                else { updated.copies = Int32(n) }
                modelNumber = nil
                edit = updated
            }.position(DimensionPad.position(anchor,in:geo.size,railInset:0))
        }.disabled(busy)
    }

    private func splitPlane(_ cmd: ModelEdit,_ center: SIMD3<Double>,_ half: SIMD3<Double>,_ mesh: SceneMesh) -> some View {
        let n = cmd.splitNormal
        let ref = abs(n.z) < 0.95 ? SIMD3<Double>(0,0,1) : SIMD3<Double>(0,1,0)
        let u = simd_normalize(simd_cross(ref,n)), v = simd_cross(n,u)
        let extent = simd_length(half)*1.05
        let color: Color = abs(cmd.amount) < simd_dot(simd_abs(n),half) && failure == nil ? .blue : .red
        let path = Path { path in
            for i in 0..<4 {
                var point = center + n * cmd.amount
                point += u * (i == 0 || i == 3 ? -extent : extent)
                point += v * (i < 2 ? -extent : extent)
                let p = camera.project(point,mesh:mesh,viewport:canvasSize)
                if i == 0 { path.move(to:p) } else { path.addLine(to:p) }
            }
            path.closeSubpath()
        }
        return path.fill(color.opacity(0.15)).overlay(path.stroke(color,lineWidth:1.5)).allowsHitTesting(false)
    }

    private func pickMateFace(_ hit: PickID) {
        guard var cmd = edit, cmd.op == .align, cmd.face > 0, cmd.data.isEmpty, !busy else { return }
        guard Int32(hit.x) != cmd.body else { failure = "请选择另一个实体的平面"; return }
        failure = nil
        cmd.data = [Double(hit.x),Double(cmd.face),Double(hit.y)]
        edit = cmd
    }

    private func solidValue(_ cmd: ModelEdit,_ title: String,_ unit: String,
                            _ key: WritableKeyPath<ModelEdit,Double>) -> some View {
        let value = cmd[keyPath:key]
        return Button {
            modelBuffer = String(value)
            modelNumber = ModelNumber(title:title,unit:unit,key:key)
        } label: {
            Text((key == \.amount ? "" : title) + value.formatted(.number.precision(.fractionLength(0...3))) + unit)
                .monospacedDigit()
        }
    }

    @ViewBuilder private func solidModes(_ cmd: ModelEdit) -> some View {
        if cmd.op == .split || cmd.op == .align {
            Menu {
                ForEach(0..<3,id:\.self) { axis in
                    Button(["X","Y","Z"][axis]) {
                        var next = cmd
                        next.axis = Int32(axis)
                        next.tilted = false
                        if cmd.op == .align {
                            guard let target = committed.bodies.first(where: { $0.body != cmd.body && $0.amount != 0 }) else { return }
                            next.data = [next.data.first ?? Double(target.body)]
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
                if cmd.tilted { Image(systemName:"angle") }
                else if cmd.op == .align && cmd.data.count != 1 { Image(systemName:"rectangle.on.rectangle") }
                else { Text(["X","Y","Z"][Int(cmd.axis)]) }
            }
        }
        if cmd.op == .scale {
            Button {
                var next = cmd
                if !next.independent && next.factors == SIMD3<Double>(repeating:1) { next.factors = SIMD3(repeating:cmd.amount) }
                next.independent.toggle()
                edit = next
            } label: { Image(systemName:cmd.independent ? "arrow.up.left.and.down.right.and.arrow.up.right.and.down.left" : "link") }
                .accessibilityLabel(cmd.independent ? "等比缩放" : "分轴缩放")
        }
    }

    private func solidControls(_ cmd: ModelEdit) -> some View {
        let mesh = viewportState.mesh ?? worldMesh
        let anchor = moveAxes(mesh)?.center ?? solidBodyAnchor(cmd,mesh)
        let unit = cmd.op == .scale ? "×" : "mm"
        return HStack(spacing:5) {
            solidModes(cmd)
            if cmd.op == .align {
                if cmd.data.count == 1 {
                    Menu {
                        ForEach(committed.bodies.filter { $0.body != cmd.body && $0.amount != 0 }) { target in
                            Button("实体 \(target.body)") { edit?.data = [Double(target.body)] }
                        }
                    } label: { Text("居中 → \(Int(cmd.data[0]))") }
                } else {
                    Button(cmd.data.isEmpty ? "点选目标平面" : "重选贴合面") { failure = nil; edit?.data = [] }
                }
            } else if cmd.independent {
                VStack(spacing:3) {
                    solidValue(cmd,"X",unit,\.factors.x)
                    solidValue(cmd,"Y",unit,\.factors.y)
                    solidValue(cmd,"Z",unit,\.factors.z)
                }
            } else {
                VStack(spacing:3) {
                    solidValue(cmd,cmd.op.label,unit,\.amount)
                    if cmd.tilted {
                        solidValue(cmd,"方位","°",\.azimuth)
                        solidValue(cmd,"倾角","°",\.inclination)
                    }
                }
            }
            Button(action:cancelEditCommand) { Image(systemName:"xmark") }.accessibilityLabel("取消")
            Button { runModel(cmd) } label: { Image(systemName:"checkmark") }
                .accessibilityLabel("确认").disabled(failure != nil || preview == nil || validatedSolid != cmd)
        }
        .buttonStyle(.bordered).controlSize(.small).fixedSize().disabled(busy)
        .position(x:max(150,min(canvasSize.width-150,anchor.x)),
                  y:max(65,min(canvasSize.height-65,anchor.y > 205 ? anchor.y-140 : anchor.y+140)))
    }

    private func solidBodyAnchor(_ cmd: ModelEdit,_ mesh: SceneMesh) -> CGPoint {
        if let solidBounds { return camera.project(solidBounds.center,mesh:mesh,viewport:canvasSize) }
        let points = mesh.metrics.filter { $0.kind == 0 && $0.body == cmd.body }
        let center = points.isEmpty ? mesh.center :
            points.reduce(SIMD3<Double>.zero) { $0 + SIMD3($1.x,$1.y,$1.z) } / Double(points.count)
        return camera.project(center,mesh:mesh,viewport:canvasSize)
    }

    @ViewBuilder private var modelTooltip: some View {
        if let activeEdit = edit, !inlineDistance {
            let binding = Binding<ModelEdit>(
                get: { edit ?? activeEdit },
                set: { if edit != nil { edit = $0 } })
            if let modelNumber {
                modelCalculator(modelNumber,activeEdit)
            } else if activeEdit.op.directSolid {
                solidControls(activeEdit)
            } else {
                VStack(spacing: 10) {
                    ScrollView {
                        VStack(spacing: 10) {
                            if activeEdit.op == .move && pointMove {
                                Text(moveStart == nil ? "点选源实体顶点" : "点选目标顶点")
                                Button("重选") { moveStart = nil; failure = nil }
                            } else {
                                EditFields(cmd:binding,bodies:committed.bodies) { title,unit,value,key in
                                    modelBuffer = String(value)
                                    modelNumber = ModelNumber(title:title,unit:unit,key:key)
                                }
                            }
                            if activeEdit.sketchId != 0 {
                                Menu {
                                    Button("拉伸") { setRegionOp(.extrude) }
                                    Button("旋转成型") { setRegionOp(.revolve) }
                                    Divider()
                                    Button("合并拉伸") { setRegionOp(.join) }.disabled(currentBody <= 0)
                                    Button("定深切除") { setRegionOp(.cut) }.disabled(currentBody <= 0)
                                    Button("贯穿切除") { setRegionOp(.through) }.disabled(currentBody <= 0)
                                } label: {
                                    Text("类型：" + activeEdit.op.label)
                                }
                            }
                        }.frame(maxWidth:.infinity)
                    }
                    .frame(height:min(max(96,canvasSize.height - 185), modelTooltipHeight(activeEdit)))
                    HStack {
                        Button("取消") { cancelEditCommand() }
                        Button("确认") { if let edit { runModel(edit) } }
                            .disabled(activeEdit.op == .move && (pointMove || activeEdit.vector == .zero))
                            .buttonStyle(.borderedProminent)
                        if busy { ProgressView() }
                    }
                }.padding(14).frame(width:245)
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 18))
                    .disabled(busy)
            }
        }
    }

    private var statusText: String? {
        if profileEdit != nil { return nil }
        if sketchPlaneMode {
            if let index = hoveredSketchPlane {
                return "点按在 " + ["XY", "XZ", "YZ"][index] + " 平面绘制草图"
            }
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
        if edit?.op == .align && edit?.data.isEmpty == true { return "贴合 · 用 Pencil 点选另一实体的目标平面" }
        if edit?.tilted == true { return "方位角从 X 轴起算，倾角从 Z 轴起算 · 拖动 N 调整距离" }
        if inlineDistance { return nil }
        if edit?.op == .move {
            if pointMove { return nil }
            return "用 Apple Pencil 拖动轴端，或输入 X、Y、Z 位移（mm）"
        }
        if !message.isEmpty { return message }
        if let active = draft, edit == nil {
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
                ? "Apple Pencil 绘制 · 点空白取消选择 · 「完成草图」进入 3D · 单指平移 · 双指旋转/缩放"
                : active.hint
        }
        if pulling { return "拖动平面推拉 · 抬笔后输入精确距离" }
        if let sketch = regionSketch {
            if edit?.sketchId == sketch.id && !showExtrudeArrow { return nil }
            if edit?.sketchId == sketch.id {
                return "沿蓝色箭头拖动 Apple Pencil 调整距离"
            }
            return "已选草图区域「" + sketch.name + "」· 选择拉伸/成型，或「取消区域」"
        }
        if regionSketchID != nil, draft == nil, edit == nil {
            return "已退出草图 · 点选 3D 中的闭合草图区域，再选择拉伸/成型"
        }
        if let pending = pendingEdgeTool {
            return (pending == .fillet ? "圆角" : "倒角") + "工具 · 点选边（可多选），再点「确认」；或取消工具"
        }
        if free && selection.kind == .face && !selection.multiple && edit == nil && !pulling,
           viewportState.mesh != nil {
            return "用笔拖动平面推拉 · 正视时向上拉伸、向下切除"
        }
        if free, draft == nil, edit == nil, viewportState.mesh == nil {
            return empty ? "空白世界 · 用 Apple Pencil 直接起笔，或从左侧「草图」选择平面" : "实体已隐藏 · 从左侧「对象」显示实体"
        }
        return nil
    }

    private var headerDetail: String {
        if !free && !shown.dimensions.isEmpty { return shown.dimensions }
        if let active = draft, edit == nil {
            return active.name + " · " + active.planeLabel + " 平面"
        }
        if committed.bodies.isEmpty && committed.sketches.isEmpty { return "空白世界 · 三维空间" }
        let bodyCount = committed.bodies.filter { $0.amount != 0 }.count
        return "\(bodyCount) 个实体 · \(committed.sketches.count) 个草图"
    }

    private func selectionTools(_ scene: SceneMesh) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                if let pending = pendingEdgeTool {
                    Text(pending == .fillet ? "圆角工具 · 点选边（可多选）" : "倒角工具 · 点选边（可多选）")
                        .font(.caption).foregroundStyle(.orange)
                } else {
                    Text("用笔点选面/边/点 · 双击选实体 · 点空白取消").font(.caption).foregroundStyle(.secondary)
                }
                Spacer()
                Toggle("多选", isOn: $selection.multiple).toggleStyle(.button)
            }
            if !selection.ids.isEmpty {
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("已选 \(selection.ids.count) 个\(selection.kind.label)")
                        Menu("精度 \(digits) 位") {
                            ForEach(2...4, id: \.self) { d in
                                Button("\(d) 位小数") { digits = d }
                            }
                        }
                        Button("清空") { selection.ids.removeAll() }
                    }
                    Text(selection.ids.prefix(4).map { "实体 \($0.x) · \(selection.kind.label) \($0.y)" }
                        .joined(separator: "，") + (selection.ids.count > 4 ? "…" : ""))
                        .foregroundStyle(.secondary)
                    Text(scene.measurement(selection, digits: digits)).monospacedDigit().bold()
                }.font(.subheadline)
            }
        }
        .padding(10)
        .frame(maxWidth: 330, alignment: .leading)
        .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 13, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 13, style: .continuous).stroke(.white.opacity(0.16), lineWidth: 0.8))
        .buttonStyle(.bordered)
    }

    private var objectLibrary: some View {
        NavigationView {
            List {
                if let failure {
                    Section { Text(failure).foregroundStyle(.red) }
                }
                Section("草图对象") {
                    if committed.sketches.isEmpty {
                        Text("尚无草图对象").foregroundStyle(.secondary)
                    }
                    ForEach(committed.sketches) { snapshot in
                        VStack(alignment: .leading, spacing: 8) {
                            HStack(spacing: 8) {
                                Image(systemName: snapshot.visible ? "square.dashed" : "eye.slash")
                                    .foregroundStyle(snapshot.visible ? Color.accentColor : .secondary)
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(snapshot.name).font(.headline)
                                    Text("\(sketchPlaneLabel(snapshot)) · \(snapshot.profiles.count) 个轮廓 · \(snapshot.constraints.count) 个约束" +
                                         (snapshot.feature > 0 ? " · 已建模" : ""))
                                        .font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button("编辑") { editSketch(snapshot) }
                                    .buttonStyle(.borderedProminent)
                                    .controlSize(.small)
                                Menu {
                                    Button(snapshot.visible ? "隐藏" : "显示") { toggleSketchVisibility(snapshot) }
                                    Button("复制为独立草图") { copySketch(snapshot) }
                                    Button("重命名…") { beginRename(snapshot) }
                                    Button("删除草图", role: .destructive) { deleteSketch(snapshot) }
                                        .disabled(snapshot.feature != 0)
                                } label: {
                                    Image(systemName: "ellipsis.circle").font(.title3)
                                }
                            }
                            if snapshot.feature > 0 {
                                Text("此草图由其拉伸/切除特征引用，可独立编辑并重建实体。").font(.caption2).foregroundStyle(.secondary)
                            }
                        }.padding(.vertical, 3)
                    }
                    Button {
                        showLibrary = false
                        newSketch(plane: 0)
                    } label: { Label("新建 XY 草图", systemImage: "plus.square.on.square") }
                }
                Section("实体") {
                    if committed.bodies.isEmpty { Text("尚无实体").foregroundStyle(.secondary) }
                    ForEach(committed.bodies) { item in
                        HStack {
                            Text("实体 \(item.body)").font(.headline)
                            if item.amount == 0 { Text("已隐藏").font(.caption).foregroundStyle(.secondary) }
                            Spacer()
                            Button("设为当前") { selection.ids = []; target = item.body }
                                .buttonStyle(.bordered).controlSize(.small)
                            Button { runModel(ModelEdit(op: .visibility, body: item.body)) } label: {
                                Image(systemName: item.amount == 0 ? "eye.slash" : "eye")
                            }.buttonStyle(.borderless)
                        }
                    }
                }
                Section("特征历史 · 点按修改") {
                    if committed.items.filter({ $0.feature != 0 }).isEmpty {
                        Text("尚无建模特征").foregroundStyle(.secondary)
                    }
                    ForEach(committed.items.filter { $0.feature != 0 }) { item in
                        if let op = item.operation {
                            let editable = [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op)
                            Button {
                                editFeature(item)
                            } label: {
                                HStack {
                                    Text("\(item.feature)  \(op.label)").font(.subheadline)
                                    Spacer()
                                    if editable { Text(item.amount.formatted(.number.precision(.fractionLength(0...3)))) .monospacedDigit() }
                                    if editable { Image(systemName: "chevron.right").font(.caption).foregroundStyle(.secondary) }
                                }
                            }.disabled(!editable)
                        }
                    }
                }
            }
            .navigationTitle("对象与历史")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("完成") { showLibrary = false }
                }
                ToolbarItem(placement: .primaryAction) {
                    Button {
                        showLibrary = false
                        newSketch(plane: 0)
                    } label: { Label("新建草图", systemImage: "plus") }
                }
            }
            .alert("重命名草图", isPresented: $renamePrompt) {
                TextField("草图名称", text: $renameText)
                Button("取消", role: .cancel) { renameTarget = nil }
                Button("确定") { confirmRename() }
            }
        }
        .preferredColorScheme(preferredScheme)
    }

    private func sketchPlaneLabel(_ snapshot: SketchSnapshot) -> String {
        ["XY", "XZ", "YZ", "面"][Int(Draft.inferPlaneIndex(snapshot.plane))]
    }

    private var sketchOverlayOpen: Bool {
        profileEdit != nil || canvasToolsOpen || dimensionPrompt || shapeField != nil
    }

    private var canvasToolsOpen: Bool {
        showConstraintList || numericShapePrompt || palette
    }

    private func dismissCanvasTools() {
        shapeField = nil
        if primitive != nil { draft?.hint = "" }
        primitive = nil
        projectionEdges = []
        showConstraintList = false
        numericShapePrompt = false
        palette = false
        splineTool = false
        closeProfileEdit()
        closeDimension()
    }

    private func shapePad(_ active:Draft) -> some View {
        GeometryReader { geo in
            let origin = active.canvasAnchor(geo.size)
            let number = Double(enteringHeight ? numericShapeY : numericShapeX) ?? 0
            let valid = number.isFinite && number > 0.001
            Circle().stroke(Color(uiColor:SketchStyle.Line.helper),lineWidth:SketchStyle.Point.activeRingWidth).frame(width:2*SketchStyle.Point.activeRadius,height:2*SketchStyle.Point.activeRadius).position(origin).allowsHitTesting(false)
            DimensionPad(title:numericCircle ? "圆直径" : enteringHeight ? "矩形高" : "矩形宽",
                         unit:"mm",text:enteringHeight ? $numericShapeY : $numericShapeX,
                         error:valid ? nil : "尺寸须大于 0.001 mm",
                         cancel:{ numericShapePrompt = false }) {
                guard valid else { return }
                if numericCircle || enteringHeight { insertNumericShape() }
                else { enteringHeight = true }
            }.id(enteringHeight).position(DimensionPad.position(origin,in:geo.size))
        }
    }

    @ViewBuilder private var canvasTooltip: some View {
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
                    palette = false
                    draft?.picks.removeAll()
                    selectedRegion = nil
                    selection.ids.removeAll()
                }
                Button("关闭") { palette = false }
            }.padding()
        }
    }

    private var constraintTooltip: some View {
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
                        Divider()
                        if active.constraints.isEmpty { Text("尚无约束").foregroundStyle(.secondary) }
                        ForEach(active.constraints) { constraint in
                            HStack {
                                Text(constraint.kind.symbol).font(.title3).frame(width: 30)
                                VStack(alignment: .leading) {
                                    Text(constraint.kind.label + " #\(constraint.id)").font(.headline)
                                    Text(constraintDetail(constraint, draft: active))
                                        .font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                if constraint.kind == .length || constraint.kind == .radius {
                                    Button {
                                        showConstraintList = false
                                        presentDimension(contour:constraint.contour, edge:constraint.edge)
                                    } label: { Image(systemName:"pencil") }
                                    .accessibilityLabel("编辑尺寸")
                                }
                            }
                        }
                    } else {
                        Text("当前没有活动草图").foregroundStyle(.secondary)
                    }
                }
            }
            .frame(maxHeight:min(320,canvasSize.height * 0.45))
        }.padding().frame(width:310)
    }

    private func constraintDetail(_ c: SketchConstraint, draft: Draft) -> String {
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

    private func selectView(_ direction: Direction) {
        camera.yaw = direction.camera.yaw
        camera.tilt = direction.camera.tilt
        camera.offset = .zero
    }

    private func sketchViewRealignButton(_ active: Draft) -> some View {
        let angle = Double(active.normalizedViewRotation) * 180 / .pi
        return Button { resetSketchViewRotation() } label: {
            HStack(spacing: 5) {
                Image(systemName: "arrow.counterclockwise")
                Text("回正")
                Text(abs(angle).formatted(.number.precision(.fractionLength(0...1))) + "°")
                    .monospacedDigit()
                    .foregroundStyle(.secondary)
            }
            .font(.footnote.weight(.semibold))
            .padding(.horizontal, 12).padding(.vertical, 8)
            .background(.ultraThinMaterial, in: Capsule())
            .overlay(Capsule().stroke(.white.opacity(0.16), lineWidth: 0.7))
        }
        .buttonStyle(.plain)
        .accessibilityLabel("视图回正")
        .accessibilityValue(abs(angle) < 1 ? "小于 1 度" : "\(Int(abs(angle).rounded())) 度")
    }

    private func resetSketchViewRotation() {
        guard var updated = draft else { return }
        updated.realignView()
        draft = updated
        if var stable = lastStableDraft {
            stable.realignView()
            lastStableDraft = stable
        }
    }

    private var canvas: some View {
        ZStack {
            if let active = draft, edit == nil {
                let binding = Binding<Draft>(get: { draft ?? active }, set: { if draft != nil { draft = $0 } })
                SketchPad(draft: binding, selectedRegion: $selectedRegion, shortcut: shortcut, onStroke: persistStroke,
                          onDimensionTap: dimensionTapped, preview:profileEdit != nil ? profilePreview : dimensionPreview, moving:$movingSketch,
                          onMove:{ editActiveSketch($0,hint:"几何已更新",clearPicks:false) },
                          editing:dimensionPrompt,revision:committed.revision,
                          onBlank: { if !splineTool { dismissCanvasTools() } }, onToolTap: { pick, point in
                              if profileEdit?.tool == .rotate || profileEdit?.tool == .circularPattern {
                                  profileEdit?.u = String(format:"%.6f", locale:Locale(identifier:"en_US_POSIX"), point.u)
                                  profileEdit?.v = String(format:"%.6f", locale:Locale(identifier:"en_US_POSIX"), point.v)
                                  return
                              }
                              guard let pick else {
                                  draft?.picks.removeAll()
                                  draft?.hint = ""
                                  selectedRegion = nil
                                  dismissCanvasTools()
                                  return
                              }
                              if var input = profileEdit, input.tool == .mirror {
                                  guard input.chooseAxis(active,pick) else {
                                      input.value = ""
                                      profileEdit = input
                                      validatedEdit = nil
                                      profilePreview = nil
                                      profileError = "请点选草图直线作为镜像轴"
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
                          }, primitive: primitive, projectionEdges: projectionEdges, showGrid: grid, splineMode: splineTool, splineKind: splineModeKind, onSplineStroke: splineStroke)
                    .disabled(busy)
                    .onAppear { startSketchEntryReveal() }
            } else {
                let mesh = viewportState.mesh ?? worldMesh
                let handles = moveAxes(mesh)
                Viewport(mesh: mesh, identity: viewportState.id, grid: grid, surfaceStyle: surfaceStyle,
                         visibleEdges: visibleEdges, hiddenEdges: hiddenEdges, selection: $selection,
                         camera: $camera,
                         onShortcut: shortcut,
                         allowPull: !palette && !sketchPlaneMode && free && !busy && edit == nil && !pairMode, onPull: pullFace,
                         pullPreview: pullResult?.mesh, pullPreviewID: pullResult?.id,
                         onFailure: { failure = $0 },
                         sketchRegions: pickableSketches,
                         sweepSection: pairTool == .sweep ? pairPicks.first : nil,
                         pickingPair: pairMode,
                         onRegionTap: { sketch, index, point in
                             if pairMode {
                                 pairTap(sketch, index, point)
                                 return
                             }
                             regionProfile = index
                             regionSketch = sketch
                             selection.ids.removeAll()
                             pendingEdgeTool = nil
                             failure = nil
                             // Shapr3D: tapping a closed profile immediately
                             // activates Extrude; Pencil can then drag the arrow.
                             beginRegion(.extrude, sketch: sketch, profile: index, point:point)
                             edit?.amount = 0
                         },
                         onRegionMiss: {
                             if pairMode { return }
                             if edit == nil, regionSketch != nil {
                                 regionSketch = nil
                                 regionProfile = 0
                             }
                         },
                         onClearSelection: {
                             guard !busy else { return }
                             if pairMode {
                                 clearProfilePairPicks()
                                 return
                             }
                             if edit != nil { cancelEditCommand() }
                             regionSketch = nil
                             regionProfile = 0
                             selectedRegion = nil
                             pendingEdgeTool = nil
                             palette = false
                         },
                         onBlankPen: (!pairMode && !sketchPlaneMode && viewportState.mesh == nil && regionSketchID == nil
                                      && draft == nil && edit == nil && free && !busy) ? { newSketch(plane: 0) } : nil,
                         pickSketchPlanes: sketchPlaneMode,
                         onPlaneHover: { hoveredSketchPlane = $0 },
                         onSketchPlane: { index in
                             sketchPlaneMode = false
                             beginSketchEntry(plane: Int32(index))
                         },
                         onSketchFace: { id in
                             sketchPlaneMode = false
                             beginFaceSketchEntry(id)
                         },
                         moveHandles: handles, onMoveAxis: moveAxis,
                         onMateFace: edit?.op == .align && edit?.data.isEmpty == true ? pickMateFace : nil,
                         onMovePoint: pointMove && edit?.op == .move ? pickMovePoint : nil,
                         extrudeDragEnabled: free && !busy && showExtrudeArrow,
                         extrudeNormal: regionSketch?.plane.normalSIMD,
                         onExtrudeCancel: { changeDistance(extrudeDragBase) },
                         onExtrudeDragStart: { extrudeDragBase = edit?.amount ?? 6 },
                         onExtrudeDrag: { delta in
                             changeDistance(extrudeDragBase + delta)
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
                              extrudeArrowOrigin: showExtrudeArrow ? regionArrowOrigin : nil,
                              extrudeArrowNormal: showExtrudeArrow ? regionSketch?.plane.normalSIMD : nil,
                              extrudeArrowAmount: edit?.amount ?? 0,
                              pairPicks: pairMode ? pairPicks : [], sweepMode:pairTool == .sweep)
                    .allowsHitTesting(false)
                if pairMode, let anchor = pairControlAnchor {
                    pairHandle(anchor)
                        .disabled(busy)
                }
            }

            if edit == nil && (showingSketch || !canvasToolsOpen) {
                AnyView(leftRail)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topTrailing : .topLeading)
                    .padding(8)
                AnyView(rightRail)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topLeading : .topTrailing)
                    .padding(8)
                selectionToolsCard
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                    .padding(.top, 8)
                    .padding(.horizontal, 130)
            } else if edit != nil && !canvasToolsOpen {
                AnyView(rightRail)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topLeading : .topTrailing)
                    .padding(8)
                selectionToolsCard
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                    .padding(.top, 8)
                    .padding(.horizontal, 130)
            }

            if numericShapePrompt, let active = draft {
                shapePad(active).disabled(busy)
            } else if canvasToolsOpen {
                canvasTooltip
                    .background(.regularMaterial, in:RoundedRectangle(cornerRadius:16))
                    .disabled(busy)
                    .frame(maxWidth:.infinity, maxHeight:.infinity, alignment:leftHand ? .topLeading : .topTrailing)
                    .padding(.horizontal,showingSketch && canvasSize.width > 540 ? 114 : 12)
                    .padding(.vertical,12)
            } else if let input = profileEdit, let active = draft {
                profilePanel(input, active).id(input.tool.rawValue + String(input.pattern?.id ?? -1))
            }
            if let active = draft, edit == nil, profileEdit == nil, !canvasToolsOpen { measureOverlay(movingSketch ?? active) }
            if inlineDistance, let cmd = edit {
                ExtrusionDimension(anchor: distanceAnchor(cmd, mesh: committed.mesh ?? worldMesh),
                    size: canvasSize, amount: cmd.amount,
                    removing: cmd.op == .cut || (cmd.op == .pushPull && cmd.amount < 0),
                    error: failure, change: changeDistance,
                    accept: { if let edit, edit.amount != 0 { runModel(edit) } },
                    cancel: cancelEditCommand)
                    .disabled(busy)
            }
            if let statusText {
                Text(statusText)
                    .font(.footnote.weight(.medium))
                    .multilineTextAlignment(.center)
                    .padding(.horizontal, 14).padding(.vertical, 9)
                    .background(.ultraThinMaterial, in: Capsule())
                    .overlay(Capsule().stroke(.white.opacity(0.14), lineWidth: 0.6))
                    .padding(.horizontal, 76).padding(.bottom, edit == nil ? 10 : 80)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom)
                    .allowsHitTesting(false)
            }
        }
        .overlay {
            if let entry = planeEntry {
                SketchPlaneEntryOverlay(entry: entry, size: canvasSize)
                    .frame(width: canvasSize.width, height: canvasSize.height)
            }
        }
        .overlay(alignment: .top) {
            if let active = draft, edit == nil, active.isViewRotated {
                sketchViewRealignButton(active).padding(.top, 10)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .clipped()
    }

    @ViewBuilder private var selectionToolsCard: some View {
        if !showingSketch, edit == nil, let scene = viewportState.mesh {
            selectionTools(scene)
        }
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 14) {
                fileMenu
                settings
                VStack(alignment: .leading) {
                    Text(title).font(.headline).lineLimit(1)
                    Text(headerDetail).font(.subheadline).foregroundStyle(.secondary)
                }
                Spacer()
                if busy { ProgressView() }
                if preview != nil || pairPreview != nil {
                    Text("预览 · 未提交").font(.caption).foregroundStyle(.orange)
                }
                if shown.stage > 0 || !shown.bodies.isEmpty {
                    Text("体积 \(shown.volume.formatted(.number.precision(.fractionLength(3)))) mm³")
                        .font(.subheadline).monospacedDigit()
                }
            }.padding(.horizontal).frame(height: 52)
            Divider()
            canvas
                .onGeometryChange(for: CGSize.self) { $0.size } action: { canvasSize = $0 }
                .overlay(alignment: leftHand ? .topTrailing : .topLeading) {
                    modelTooltip.padding(modelNumber == nil && edit?.op.directSolid != true ? 12 : 0)
                }
        }
        .preferredColorScheme(preferredScheme)
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("完成") { field = nil }
            }
        }
        .sheet(isPresented: $showLibrary) { objectLibrary }
        .sheet(isPresented: $showProjects) { projectBrowser }
        .onChange(of: draft?.id) { [previousID = draft?.id] id in
            // The first stroke persists this same draft. Keep the Pencil tool
            // active when the temporary ID becomes a document ID.
            if splineTool || primitive != nil, previousID == 0, let id, id > 0 { return }
            dismissCanvasTools()
        }
        .onChange(of: draft?.paused) { _ in dismissCanvasTools() }
        .onChange(of: edit) { modelNumber = nil; updateModelPreview($0) }
        .onChange(of: selection.kind) { kind in
            if kind != .edge { pendingEdgeTool = nil }
        }
        .task { await startupTasks() }
    }

    private var settings: some View {
        Menu {
            Toggle("左手工具布局", isOn: $leftHand)
            Toggle("浅色外观", isOn: Binding(
                get: { appTheme == "light" },
                set: { appTheme = $0 ? "light" : "dark" }))
        } label: { Label("输入", systemImage: "pencil.tip.crop.circle") }
        .disabled(pulling || busy || edit != nil || preview != nil)
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private func waitForIdle(_ timeout: TimeInterval = 12) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if !busy { return true }
            try? await Task.sleep(nanoseconds: 40_000_000)
        }
        return !busy
    }

    private func writeUIFlowReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("ui-flow-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeGeneralModelingReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("general-modeling-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeStepImportReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("step-import-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeCrashResumeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("crash-resume-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeUndoDepthReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("undo-depth-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeFrameRateReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("frame-rate-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeInputLatencyReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("input-latency-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeStartupProbeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("startup-probe-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeMemoryProbeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("memory-probe-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeSoakReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("soak-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    private func writeSoakProgress(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("soak-progress-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    // Exercises the same ContentView state transitions used by the rails and
    // object sheet: persist a Pencil-recognized contour, constrain it, drive a
    // dimension, form a solid, manage another sketch object, and edit the
    // referenced sketch back through the parametric rebuild.
    private func verifySlotHistory(_ base: Draft) async throws -> Bool {
        let probe = PlateSession()
        var sample = base
        let a = SketchUV(u:-30,v:0), b = SketchUV(u:30,v:0)
        guard let line = SketchPrimitive.slot.profile(from:SketchUV(u:0,v:-90),to:SketchUV(u:50,v:-90),width:12),
              let arc = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:20),widthPoint:SketchUV(u:0,v:26))
              else { return false }
        sample.profiles = [line,arc]
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first else { return false }
        sample.apply(snapshot)
        guard let straight = SlotGuide(line)?.adjusting(line,width:16,length:65,degrees:15),
              let curved = SlotGuide(arc)?.adjusting(arc,width:8,degrees:72,radius:40,sweepDegrees:140) else { return false }
        sample.profiles = [straight,curved]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles else { return false }
        let url = try await probe.save("槽编辑验证",diskRevision:nil)
        let restored = try await PlateSession().load(url).0
        guard let profiles = restored.sketches.first?.profiles, profiles.count == 2,
              let s = SlotGuide(profiles[0]), let c = SlotGuide(profiles[1]) else { return false }
        return abs(s.length-65) < 1e-6 && abs(s.width-16) < 1e-6 && abs(s.degrees-15) < 1e-6 &&
            abs(c.radius-40) < 1e-6 && abs(c.width-8) < 1e-6 && abs(c.sweepDegrees-140) < 1e-6 &&
            abs(c.degrees-72) < 1e-6
    }

    private func verifyRectangleHistory(_ base: Draft) async throws -> Bool {
        let probe = PlateSession()
        guard var sample = Self.numericShape(base,isCircle:false,x:80,y:50) else { return false }
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first, let p = snapshot.profiles.first,
              let updated = RectangleGuide(p)?.adjusting(p,center:SketchUV(u:18,v:19),length:33,width:66,degrees:-25)
              else { return false }
        sample.apply(snapshot)
        sample.profiles = [updated]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles,
              let result = redo.sketches.first?.profiles.first, let g = RectangleGuide(result) else { return false }
        return abs(g.degrees+25) < 1e-7 && abs(g.length-33) < 1e-7 && abs(g.width-66) < 1e-7 &&
            g.center.distance(to:SketchUV(u:18,v:19)) < 1e-7
    }

    private func verifyPolygonHistory(_ base: Draft) async throws -> Bool {
        let probe = PlateSession()
        var sample = base
        let origin = SketchUV(u:0,v:0), rim = SketchUV(u:10,v:0)
        guard let poly = SketchPrimitive.polygon(6,incircle:true).profile(from:origin,to:rim) else { return false }
        sample.profiles = [poly]
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first else { return false }
        sample.apply(snapshot)
        guard let p = sample.profiles.first,
              let updated = p.polygonGuide?.adjusting(p,center:rim,diameter:30,degrees:25) else { return false }
        sample.profiles = [updated]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles,
              let g = redo.sketches.first?.profiles.first?.polygonGuide else { return false }
        return g.inner && abs(g.degrees-25) < 1e-7 && abs(g.radius-15) < 1e-7 && g.center.distance(to:rim) < 1e-7
    }

    private func uiFlowSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.UIFlow", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()

            for circle in [true,false] {
                let blank = makeDraft(plane:0)
                draft = blank
                lastStableDraft = blank
                startNumericShape(circle:circle)
                numericShapeX = "20"
                numericShapeY = "12"
                insertNumericShape()
                guard lastStableDraft?.id == 0, await waitForIdle(), failure == nil,
                      let saved = draft, saved.id != 0, saved.ready,
                      saved.profiles.first?.isCircle == circle, let url = recoveries.first else {
                    throw fail("numeric first shape or recovery missing")
                }
                let (restored,_) = try await PlateSession().load(url)
                guard restored.bodies.isEmpty, restored.sketches == committed.sketches else {
                    throw fail("sketch-only recovery changed the sketch")
                }
                undoSketch()
                guard await waitForIdle(), failure == nil, committed.sketches.isEmpty,
                      !FileManager.default.fileExists(atPath:url.path) else {
                    throw fail("empty undo kept stale recovery")
                }
            }
            session = PlateSession()
            committed = PlateState()
            numericCircle = false
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready, rectangle.constraints.isEmpty else {
                throw fail("freehand rectangle was not closed")
            }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, let stored = draft, stored.id != 0 else {
                throw fail("persisting the drawn sketch failed: \(failure ?? "no id")")
            }

            let firstID = stored.id
            newSketch(plane:1)
            guard let centered = draft, centered.center == .zero, centered.offset == .zero,
                  centered.rotation == 0 else { throw fail("new sketch origin was not centred") }
            draft?.rotation = .pi / 2
            guard draft?.isViewRotated == true else { throw fail("rotated view did not ask for realign") }
            resetSketchViewRotation()
            guard draft?.rotation == 0, draft?.center == .zero, draft?.offset == .zero,
                  draft?.profiles.isEmpty == true else { throw fail("view realign changed the sketch view") }
            let beforeBlank = committed.revision
            shortcut(false)
            guard !busy, failure == nil, committed.revision == beforeBlank, var line = draft,
                  line.id == 0 else { throw fail("blank Pencil undo crossed sketch boundary") }
            line.scale = 2
            line.offset = CGSize(width:12,height:34)
            line.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
            draft = line
            persistStroke(line)
            guard await waitForIdle(), let lineID = draft?.id, lineID != 0 else { throw fail("first stroke") }
            shortcut(false)
            guard await waitForIdle(), failure == nil, let blank = draft, blank.id == 0,
                  blank.firstStrokeRedoID == lineID, blank.profiles.isEmpty, blank.planeIndex == 1,
                  blank.scale == line.scale, blank.offset == line.offset, committed.canRedo,
                  committed.sketches.map({ $0.id }) == [firstID] else { throw fail("first stroke undo exited sketch") }
            let boundary = committed.revision
            shortcut(false)
            guard !busy, committed.revision == boundary, draft == blank else { throw fail("repeated blank undo") }
            undoSketch(redo:true)
            guard await waitForIdle(), draft?.id == lineID, draft?.profiles.count == 1 else { throw fail("first stroke redo") }
            shortcut(false)
            guard await waitForIdle(), let original = committed.sketches.first(where:{$0.id == firstID}) else {
                throw fail("lost earlier sketch")
            }
            editSketch(original)
            for (edge, kind) in [(0, SketchConstraintKind.horizontal), (1, .vertical),
                                 (2, .horizontal), (3, .vertical)] {
                draft?.picks = [SketchPick(kind: .edge, contour: 0, index: edge)]
                guard draft?.canAdd(kind) == true else { throw fail("\(kind.label) should be enabled") }
                addConstraint(kind)
                guard await waitForIdle(), failure == nil, draft?.constraints.count == edge + 1 else {
                    throw fail("adding \(kind.label) failed: \(failure ?? "count mismatch")")
                }
            }

            // Direct dimension-label tap path (the sketch surface resolves the
            // label hit and calls this same method).
            dimensionTapped(contour: 0, edge: 0)
            guard dimensionPrompt, let requested = pendingDimension else {
                throw fail("dimension prompt was not prepared")
            }
            dimensionText = "100"
            applyDimension()
            dimensionPrompt = false
            pendingDimension = nil
            guard await waitForIdle(), failure == nil,
                  let sized = draft,
                  sized.constraints.contains(where: { $0.kind == .length && abs($0.value - 100) < 1e-6 }),
                  abs(sized.profiles[0].from(0).distance(to: sized.profiles[0].to(0)) - 100) < 1e-5 else {
                throw fail("dimension \(requested.title) did not drive the rectangle")
            }

            selectView(.front)
            guard abs(camera.tilt - Direction.front.camera.tilt) < 1e-6 else {
                throw fail("view cube direction did not update the camera")
            }
            selectView(.top)
            begin(.extrude)
            guard let command = edit else { throw fail("extrude command was not prepared") }
            runModel(command)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  let firstSketch = committed.sketches.first(where: { $0.id == firstID }),
                  firstSketch.feature > 0, firstSketch.visible else {
                throw fail("constrained sketch did not form the solid: \(failure ?? "missing feature")")
            }
            let formedVolume = committed.volume
            guard abs(formedVolume - 100 * 50 * 6) < 0.05 else {
                throw fail("unexpected formed volume \(formedVolume)")
            }

            newSketch(plane: 0)
            guard var second = draft, second.id == 0 else { throw fail("second sketch was not created") }
            second.addCircle(center: SketchUV(u: 30, v: 25), radius: 8)
            draft = second
            lastStableDraft = second
            persistStroke(second)
            guard await waitForIdle(), failure == nil, let savedSecond = draft, savedSecond.id != 0,
                  committed.sketches.count == 2 else {
                throw fail("second sketch object was not persisted")
            }

            modifySketchObject(.copy(savedSecond.id))
            guard await waitForIdle(), failure == nil, committed.sketches.count == 3,
                  let copy = committed.sketches.max(by: { $0.id < $1.id }) else {
                throw fail("sketch copy failed")
            }
            modifySketchObject(.rename(copy.id, "辅助草图"))
            guard await waitForIdle(), failure == nil,
                  committed.sketches.contains(where: { $0.id == copy.id && $0.name == "辅助草图" }) else {
                throw fail("sketch rename failed")
            }
            if let copyNow = committed.sketches.first(where: { $0.id == copy.id }) {
                toggleSketchVisibility(copyNow)
            }
            guard await waitForIdle(), failure == nil,
                  committed.sketches.first(where: { $0.id == copy.id })?.visible == false else {
                throw fail("sketch visibility failed")
            }
            if let copyNow = committed.sketches.first(where: { $0.id == copy.id }) {
                deleteSketch(copyNow)
            }
            guard await waitForIdle(), failure == nil,
                  !committed.sketches.contains(where: { $0.id == copy.id }) else {
                throw fail("unreferenced sketch delete failed")
            }

            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            guard draft?.id == firstID else { throw fail("object sheet did not reopen the sketch") }
            exitSketch()
            // With a solid present, leaving the sketch now goes straight to the
            // 3D region-selection state (the just-exited sketch is the candidate).
            guard draft == nil, regionSketchID == firstID else {
                throw fail("exit sketch did not enter 3D region selection")
            }
            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            guard draft?.paused == false else { throw fail("reopen sketch after 3D region exit failed") }
            completeSketch()
            guard draft == nil else { throw fail("finish sketch did not return to 3D") }

            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            draft?.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            guard let target = draft?.dimensionTarget else { throw fail("dimension target missing") }
            pendingDimension = DimensionPrompt(title: target.title, value: 100,
                                               contour: target.contour, edge: target.edge)
            dimensionText = "120"
            applyDimension()
            pendingDimension = nil
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - 120 * 50 * 6) < 0.05 else {
                throw fail("editing a referenced dimension did not rebuild: \(failure ?? "\(committed.volume)")")
            }
            undoSketch()
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - formedVolume) < 0.05 else {
                throw fail("sketch undo did not restore the solid")
            }
            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                failure = nil
                deleteSketch(firstNow)
            }
            guard failure != nil else { throw fail("referenced sketch delete must be refused") }
            let numericBase = makeDraft(plane: 0)
            guard SketchSurface.verifyPrimitiveGestures() else { throw fail("primitive gestures") }
            guard SketchSurface.verifySlotHandles() else { throw fail("slot handles") }
            guard try await verifySlotHistory(numericBase) else { throw fail("slot history") }
            guard SketchSurface.verifyLabels() else { throw fail("dimension labels") }
            guard SketchSurface.verifyRectangleHandles() else { throw fail("rectangle handles") }
            guard try await verifyRectangleHistory(numericBase) else { throw fail("rectangle history") }
            guard try await verifyPolygonHistory(numericBase) else { throw fail("polygon history") }
            var primitives = numericBase
            let zero = SketchUV(u:0,v:0), far = SketchUV(u:20,v:10)
            for tool in [SketchPrimitive.point,.rectangle,.circle,.ellipse,.polygon(6),.slot] {
                guard let shape = tool.profile(from:zero,to:far),
                      tool == .point ? shape.standalonePoint == true : shape.closed else { throw fail(tool.hint) }
                primitives.profiles.append(shape)
            }
            let corner = SketchPick(kind:.vertex,contour:1,index:0)
            guard primitives.roundCorner(at:corner,drag:SketchUV(u:3,v:0)) != nil,
                  primitives.profiles[1].closed, primitives.profiles[1].chain.count == 5,
                  let mesh = committed.mesh, !primitives.projectedEdges(mesh).isEmpty else { throw fail("round or project") }
            let chord = SketchUV(u:20,v:0), middle = SketchUV(u:10,v:10)
            guard let arcSlot = SketchPrimitive.arcSlot.through(zero,chord,middle,widthPoint:SketchUV(u:10,v:13)),
                  arcSlot.closed, arcSlot.chain.count == 4,
                  arcSlot.chain.allSatisfy({ $0.through != nil }),
                  let threeCircle = SketchPrimitive.threeCircle.through(zero,chord,middle),
                  abs(threeCircle.radius-10) < 1e-9,
                  let threeRect = SketchPrimitive.threeRectangle.through(zero,far,middle),
                  threeRect.closed, abs(threeRect.to(1).u-18) < 1e-8,
                  let centered = SketchPrimitive.centerRectangle.profile(from:zero,to:far),
                  centered.start == SketchUV(u:-20,v:-10) else { throw fail("three-point geometry") }
            primitives.profiles += [arcSlot,threeCircle,threeRect,centered]
            let probe = try await session.applySketch(.put(primitives),previewOnly:true)
            guard let saved = probe.sketches.first(where: { $0.name == primitives.name }),
                  saved.profiles.count == 10, saved.profiles[0].standalonePoint == true,
                  saved.profiles[4].guideIsIncircle == false, saved.profiles[3].ellipse == SketchEllipse(x:20,y:10), saved.profiles[3].chain.isEmpty else { throw fail("primitive preview") }
            var extensionTest = Draft()
            extensionTest.addSegment(from:zero,to:SketchUV(u:5,v:0),through:nil)
            extensionTest.addSegment(from:SketchUV(u:20,v:-10),to:far,through:nil)
            guard extensionTest.extendLine(at:SketchPick(kind:.vertex,contour:0,index:1)),
                  extensionTest.profiles[0].end == SketchUV(u:20,v:0) else { throw fail("extend line") }
            guard let numericRect = Self.numericShape(numericBase, isCircle: false, x: 80, y: 50),
                  numericRect.ready, numericRect.profiles.count == 1,
                  numericRect.profiles[0].edgeCount == 4,
                  let numericCircle = Self.numericShape(numericBase, isCircle: true, x: 10, y: 0),
                  numericCircle.ready, numericCircle.profiles.count == 1,
                  numericCircle.profiles[0].isCircle,
                  abs(numericCircle.profiles[0].radius - 5) < 1e-9,
                  Self.numericShape(numericBase, isCircle: false, x: 0, y: 50) == nil else {
                throw fail("numeric shape insertion failed")
            }
            // UI-state loft path: select two closed sections on different
            // planes, show their order, preview, confirm beside the handle.
            failure = nil
            if draft != nil { completeSketch() }
            guard let topFace = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("loft self-check needs a visible top face")
            }
            startFace(PickID(UInt32(topFace.body), UInt32(topFace.element)))
            guard var topSection = draft, topSection.planeIndex == 3 else {
                throw fail("loft self-check could not start a face sketch")
            }
            let topCorners = [SketchUV(u: 40, v: 20), SketchUV(u: 60, v: 20),
                              SketchUV(u: 60, v: 30), SketchUV(u: 40, v: 30)]
            for i in topCorners.indices {
                topSection.addSegment(from: topCorners[i], to: topCorners[(i + 1) % 4], through: nil)
            }
            draft = topSection
            lastStableDraft = topSection
            persistStroke(topSection)
            guard await waitForIdle(), failure == nil, let storedTop = draft, storedTop.id != 0,
                  let topSnapshot = committed.sketches.first(where: { $0.id == storedTop.id }) else {
                throw fail("loft top section was not persisted: \(failure ?? "missing snapshot")")
            }
            completeSketch()
            guard committed.sketches.contains(where: { $0.id == firstID }) else {
                throw fail("loft base section missing")
            }
            guard let baseSnapshot = committed.sketches.first(where: { $0.id == firstID }) else {
                throw fail("loft base snapshot missing")
            }
            let bodiesBeforeLoft = committed.bodies.count
            startProfilePair()
            guard pairMode, pairPicks.isEmpty else { throw fail("loft mode did not start") }
            pairTap(baseSnapshot, 0, baseSnapshot.profiles[0].start)
            guard pairPicks.count == 1, pairPicks.first?.sketchID == baseSnapshot.id else {
                throw fail("loft first pick was not recorded")
            }
            pairTap(topSnapshot, 0, topSnapshot.profiles[0].start)
            guard pairPicks.count == 2, pairPicks[1].sketchID == topSnapshot.id else {
                throw fail("loft second pick was not recorded")
            }
            for _ in 0..<400 {
                if !pairBusy, pairPreview != nil { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard let loftCandidate = pairPreview, loftCandidate.volume > 0,
                  committed.bodies.count == bodiesBeforeLoft else {
                throw fail("loft preview failed: \(failure ?? "missing preview")")
            }
            commitProfilePair()
            for _ in 0..<400 {
                if !busy, committed.bodies.count == bodiesBeforeLoft + 1 { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard committed.bodies.count == bodiesBeforeLoft + 1,
                  committed.items.contains(where: { $0.operation == .loft }),
                  !pairMode else {
                throw fail("loft commit failed: \(failure ?? "state mismatch")")
            }
            runModel(ModelEdit(op: .undo))
            guard await waitForIdle(), committed.bodies.count == bodiesBeforeLoft,
                  abs(committed.volume - formedVolume) < 0.05 else {
                throw fail("loft undo failed: \(failure ?? "\(committed.volume)")")
            }
            // Exercise the same selection and preview state used by the Pencil callbacks.
            var crossSection = Draft()
            crossSection.name = "扫掠截面"
            crossSection.addCircle(center:SketchUV(u:0,v:0),radius:2)
            committed = try await session.applySketch(.put(crossSection))
            guard let section = committed.sketches.last else { throw fail("missing sweep section") }
            var route = Draft(plane:1)
            route.name = "扫掠路径"
            route.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
            committed = try await session.applySketch(.put(route))
            guard let path = committed.sketches.last else { throw fail("missing sweep path") }
            let unchanged = committed.revision
            startProfilePair(.sweep)
            pairTap(section,0,SketchUV(u:0,v:0))
            pairTap(path,0,SketchUV(u:5,v:0))
            clearProfilePairPicks()
            guard committed.revision == unchanged, pairPreview == nil, pairPicks.isEmpty else {
                throw fail("cancel sweep changed document")
            }
            pairTap(section,0,SketchUV(u:0,v:0))
            pairTap(path,0,SketchUV(u:5,v:0))
            for _ in 0..<600 {
                if !pairBusy { break }
                try await Task.sleep(nanoseconds:10_000_000)
            }
            guard let swept = pairPreview, abs(swept.volume-formedVolume-40*Double.pi)<0.05,
                  committed.revision == unchanged else { throw fail(failure ?? "sweep preview") }
            commitProfilePair()
            guard await waitForIdle(), committed.items.contains(where:{$0.operation == .sweep}),
                  !pairMode else { throw fail(failure ?? "sweep commit") }
            runModel(ModelEdit(op:.undo))
            guard await waitForIdle(), abs(committed.volume-formedVolume)<0.05 else { throw fail("sweep undo") }
            var splineBase = makeDraft(plane: 0)
            splineBase.name = "样条界面验证"
            splineBase.addCircle(center: SketchUV(u: 50, v: 0), radius: 5)
            committed = try await session.applySketch(.put(splineBase))
            guard let splineSnapshot = committed.sketches.last(where: { $0.name == "样条界面验证" }) else {
                throw fail("spline base missing")
            }
            draft = Draft(snapshot: splineSnapshot)
            lastStableDraft = draft
            try await Task.sleep(nanoseconds: 50_000_000)
            splineTool = true
            splineModeRaw = SketchSplineMode.fit.rawValue
            let fitAB: [SketchUV] = (0...12).map { i in
                let t = Double(i) / 12
                return SketchUV(u: -20 + 30 * t, v: 8 + 6 * sin(Double.pi * t))
            }
            splineStroke(fitAB, target: nil, atEnd: true)
            guard await waitForIdle(), failure == nil, let fitDraft = draft,
                  fitDraft.id == splineSnapshot.id, fitDraft.profiles.count == 2,
                  let fitSpline = fitDraft.profiles.last, fitSpline.isSpline(0),
                  fitSpline.splineMode(edge: 0) == .fit, fitSpline.usesSplineHandles(0),
                  let fitHandles = fitSpline.chain[0].splineHandles,
                  fitHandles.count == fitSpline.splineFullPoints(0).count * 2,
                  fitDraft.picks.isEmpty else {
                throw fail("fit freehand stroke " + (failure ?? "state"))
            }
            let fitStart = fitSpline.start
            let fitEnd = fitSpline.end
            let fitInitialCount = fitSpline.splineFullPoints(0).count
            let fitBC: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: fitEnd.u + 15 * t, v: fitEnd.v + 6 * sin(Double.pi * t) + 2 * t)
            }
            splineStroke(fitBC, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let extendedFit = draft,
                  extendedFit.picks.isEmpty, extendedFit.profiles.count == 2, let extended = extendedFit.profiles.last,
                  extended.splineMode(edge: 0) == .fit, extended.usesSplineHandles(0),
                  let extendedHandles = extended.chain[0].splineHandles,
                  extendedHandles.count == extended.splineFullPoints(0).count * 2,
                  extended.splineFullPoints(0).count > fitInitialCount,
                  extended.splineFullPoints(0).first == fitStart,
                  extended.splineFullPoints(0)[fitInitialCount - 1].distance(to: fitEnd) < 1e-6 else {
                throw fail("fit endpoint extension " + (failure ?? "state"))
            }
            let junction = fitInitialCount - 1
            guard extendedHandles[2 * junction].distance(to: fitEnd) > 0.05,
                  extendedHandles[2 * junction + 1].distance(to: fitEnd) > 0.05 else {
                throw fail("fit junction handles")
            }
            let fitC = extended.end
            let fitD = SketchUV(u: fitC.u + 12, v: fitC.v - 9)
            splineStroke([fitC, fitD], target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let fourFit = draft else {
                throw fail("fit ABCD state " + (failure ?? "no draft"))
            }
            let abcd = fourFit.profiles.count > 1 ? fourFit.profiles[1].splineFullPoints(0) : []
            let abcdHandles = fourFit.profiles.count > 1 ? fourFit.profiles[1].chain.first?.splineHandles?.count ?? -1 : -1
            let abcdVerify = fourFit.profiles.count > 1 && SketchSurface.verifySplineTargets(fourFit, contour: 1)
            guard fourFit.profiles.count == 2, abcd == [fitStart, fitEnd, fitC, fitD], abcdHandles == 8, abcdVerify else {
                throw fail("fit ABCD targets count=\(fourFit.profiles.count) points=\(abcd) handles=\(abcdHandles) verify=\(abcdVerify) failure=\(failure ?? "nil")")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.chain[0].splineHandles == extendedHandles else {
                throw fail("fit CD undo")
            }
            var selectedForDelete = extendedFit
            selectedForDelete.picks = []
            guard !canEraseSelection(selectedForDelete) else { throw fail("empty delete enabled") }
            selectedForDelete.picks = [SketchPick(kind: .edge, contour: 1, index: 0)]
            guard canEraseSelection(selectedForDelete) else { throw fail("selected delete disabled") }
            deleteSketchSelection(selectedForDelete)
            guard await waitForIdle(), failure == nil, draft?.profiles.count == 1,
                  draft?.profiles.first?.isCircle == true else { throw fail("spline toolbar delete") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 2,
                  draft?.profiles.last?.splineMode(edge: 0) == .fit else { throw fail("spline delete undo") }
            guard var movedFit = draft, movedFit.profiles.count == 2,
                  var movedHandles = movedFit.profiles[1].chain[0].splineHandles,
                  movedHandles.count > 2 * junction + 1 else { throw fail("fit handles missing") }
            let tip = SketchUV(u: fitEnd.u + 3, v: fitEnd.v + 4)
            guard moveFitArm(&movedHandles, slot: 2 * junction + 1, knot: fitEnd, to: tip) else {
                throw fail("linked fit handles")
            }
            movedFit.profiles[1].chain[0].splineHandles = movedHandles
            var handleCommand = SketchCommand.put(movedFit)
            handleCommand.action = "reshape"
            editActiveSketch(handleCommand, hint: "样条手柄已调整", clearPicks: false)
            guard await waitForIdle(), failure == nil,
                  draft?.profiles.last?.chain[0].splineHandles == movedHandles else {
                throw fail("fit handle reshape")
            }
            shortcut(false)
            guard await waitForIdle(),
                  draft?.profiles.last?.chain[0].splineHandles == extendedHandles else {
                throw fail("fit handle undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 2,
                  draft?.profiles.last?.splineFullPoints(0).count == fitInitialCount else {
                throw fail("fit extension undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 1, draft?.profiles.first?.isCircle == true else {
                throw fail("fit stroke undo")
            }

            // Control mode: the first stroke is a line. The first extension
            // generates A-B-C as a quadratic Bezier.
            splineModeRaw = SketchSplineMode.control.rawValue
            let controlAB: [SketchUV] = (0...10).map { i in
                let t = Double(i) / 10
                return SketchUV(u: -20 + 20 * t, v: -12 + 8 * sin(Double.pi * t))
            }
            splineStroke(controlAB, target: nil, atEnd: true)
            guard await waitForIdle(), failure == nil, let preliminary = draft,
                  preliminary.profiles.count == 2, let preSpline = preliminary.profiles.last,
                  preliminary.picks.isEmpty, preSpline.splineMode(edge: 0) == .control, !preSpline.usesSplineHandles(0) else {
                throw fail("control preliminary stroke " + (failure ?? "state"))
            }
            let controlA = preSpline.start
            let controlB = preSpline.end
            let preliminaryCount = preSpline.splineFullPoints(0).count
            let controlBC: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlB.u + 12 * t, v: controlB.v + 10 * t + 4 * sin(Double.pi * t))
            }
            let controlC = controlBC.last!
            splineStroke(controlBC, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let quadratic = draft,
                  quadratic.profiles.count == 2, let quad = quadratic.profiles.last,
                  quad.splineMode(edge: 0) == .control, !quad.usesSplineHandles(0),
                  (quad.chain[0].splineHandles ?? []).isEmpty,
                  quad.splineFullPoints(0).count == 3,
                  quad.splineFullPoints(0)[0] == controlA,
                  quad.splineFullPoints(0)[1] == controlB,
                  quad.splineFullPoints(0)[2] == controlC else {
                throw fail("control quadratic extension " + (failure ?? "state"))
            }
            // Existing control splines never switch mode: even if the tool mode
            // currently says fit, extending continues as a control Bezier.
            splineModeRaw = SketchSplineMode.fit.rawValue
            let controlCD: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlC.u - 10 * t, v: controlC.v + 10 * t + 3 * sin(Double.pi * t))
            }
            let controlD = controlCD.last!
            splineStroke(controlCD, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            splineModeRaw = SketchSplineMode.control.rawValue
            guard await waitForIdle(), failure == nil, let cubicDraft = draft,
                  let cubic = cubicDraft.profiles.last,
                  cubic.splineMode(edge: 0) == .control, !cubic.usesSplineHandles(0),
                  cubic.splineFullPoints(0).count == 4,
                  cubic.splineFullPoints(0).last == controlD,
                  SketchSurface.verifySplineTargets(cubicDraft, contour: 1) else {
                throw fail("control cubic extension " + (failure ?? "state"))
            }
            let controlDE: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlD.u - 14 * t, v: controlD.v - 12 * t + 5 * sin(Double.pi * t))
            }
            let controlE = controlDE.last!
            splineStroke(controlDE, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let quarticDraft = draft,
                  let quartic = quarticDraft.profiles.last,
                  quartic.splineMode(edge: 0) == .control,
                  quartic.splineFullPoints(0).count == 5,
                  quartic.splineFullPoints(0).last == controlE,
                  quartic.splineSamples(edge: 0, steps: 16).count > 30 else {
                throw fail("control quartic extension " + (failure ?? "state"))
            }
            let controlF = SketchUV(u: controlE.u - 8, v: controlE.v + 12)
            splineStroke([controlE, controlF], target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let multi = draft?.profiles.last,
                  multi.chain.first?.splineKind == "control4", multi.splineFullPoints(0).count == 6,
                  multi.splineSamples(edge: 0).count > 6 else { throw fail("control multi-span") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0) == quartic.splineFullPoints(0)
            else { throw fail("control multi-span undo") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == 4 else {
                throw fail("control extension undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == 3 else {
                throw fail("control cubic undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == preliminaryCount,
                  draft?.profiles.last?.usesSplineHandles(0) == false else {
                throw fail("control quadratic undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 1, draft?.profiles.first?.isCircle == true else {
                throw fail("control stroke undo")
            }
            // Unlike the existing-sketch checks above, start with no stored ID.
            for mode in [SketchSplineMode.fit, .control] {
                draft = makeDraft(plane: 0)
                lastStableDraft = draft
                try await Task.sleep(nanoseconds: 100_000_000)
                activateSpline(mode)
                let points = [SketchUV(u: -24, v: 0), SketchUV(u: -8, v: 12),
                              SketchUV(u: 8, v: -6), SketchUV(u: 24, v: 4)]
                let edge = SketchPick(kind: .edge, contour: 0, index: 0)
                for i in 1...3 {
                    splineStroke([points[i-1], points[i]], target: i == 1 ? nil : edge, atEnd: true)
                    guard await waitForIdle() else { throw fail("spline commit timeout") }
                    // Let SwiftUI deliver the draft ID change before the next stroke.
                    try await Task.sleep(nanoseconds: 100_000_000)
                    guard failure == nil, splineTool, splineModeKind == mode,
                          let saved = draft, saved.id > 0, saved.picks.isEmpty,
                          saved.profiles.count == 1, saved.profiles[0].splineMode(edge: 0) == mode,
                          saved.profiles[0].splineFullPoints(0) == Array(points.prefix(i+1)) else {
                        throw fail("new sketch \(mode.rawValue) stroke \(i) " + (failure ?? "tool or geometry"))
                    }
                }
            }
            splineTool = false
            writeUIFlowReport("PASS ui-flow sketches=\(committed.sketches.count) objects=copy/rename/visibility/delete " +
                              "numericFirst=ok emptyRecovery=ok firstStrokeUndo=ok entryOriginCentre=ok viewRealign=ok constraints=4 dimension=100->120 rebuild=ok undo=ok viewCube=ok numericShapes=ok primitives=ok polygonEdit=ok rectangleEdit=ok slotEdit=ok labelDrag=ok threePoint=ok ellipse=ok arcSlot=ok loft=ok sweep=ok spline=ok controlMultiSpan=ok newSplineContinuation=ok delete=ok", run: run)
        } catch {
            writeUIFlowReport("FAIL ui-flow \(error.localizedDescription)", run: run)
        }
    }

    /// General-modeling acceptance sample from a blank project: no wizard,
    /// no preset plate. The same UI state methods the rails use build the A
    /// sample with a freehand rectangle, face sketch circle, through cut,
    /// selected-edge fillet, measurement, undo/redo, save/reopen and export.
    private func generalModelingSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.GeneralModeling", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()

            // 1. Blank XY sketch: 80 x 50 freehand rectangle.
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready, rectangle.constraints.isEmpty else {
                throw fail("freehand rectangle was not closed")
            }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, let stored = draft, stored.id != 0 else {
                throw fail("persisting the blank sketch failed: \(failure ?? "no id")")
            }

            // 2. Finish the sketch (blank world + grid exists without a body),
            //    pick the projected closed region, then extrude. This is the
            //    Shapr3D-style route: no paused "continue editing" screen.
            exitSketch()
            guard draft == nil, regionSketchID == stored.id, pickableSketches.contains(where:{ $0.id == stored.id }) else {
                throw fail("finish sketch did not return to the 3D world")
            }
            guard let pickedRectangle = committed.sketches.first(where: { $0.id == stored.id }),
                  let pickedRectProfile = pickedRectangle.profiles.firstIndex(where: { $0.closed }) else {
                throw fail("finished rectangle region was not found")
            }
            regionSketch = pickedRectangle
            regionProfile = pickedRectProfile
            beginRegion(.extrude)
            guard let extrude = edit else { throw fail("extrude command was not prepared from region") }
            let frozenRevision = committed.revision
            let before = camera.project(.zero, mesh: worldMesh, viewport: canvasSize)
            edit?.amount = 0
            await Task.yield()
            edit?.amount = 8
            for _ in 0..<200 {
                if let preview, abs(preview.volume - 80 * 50 * 8) < 0.05 { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard let live = preview, abs(live.volume - 80 * 50 * 8) < 0.05,
                  viewportState.id == committed.id, committed.revision == frozenRevision else {
                throw fail("live extrusion preview changed the world or missed the latest distance")
            }
            cancelEditCommand()
            guard preview == nil, committed.revision == frozenRevision else { throw fail("cancel preview") }
            beginRegion(.extrude)
            runModel(extrude)
            cancelEditCommand()
            guard busy, edit != nil else { throw fail("cancel unlocked a model commit") }
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - 80 * 50 * 6) < 0.05 else {
                throw fail("blank sketch extrude failed: \(failure ?? "\(committed.volume)")")
            }

            if let mesh = committed.mesh {
                let after = camera.project(.zero, mesh: mesh, viewport: canvasSize)
                guard hypot(before.x - after.x, before.y - after.y) < 0.01 else {
                    throw fail("commit shifted the world")
                }
            }

            begin(.move)
            pointMove = true
            guard let corners = committed.mesh?.metrics.filter({ $0.kind == PickKind.vertex.rawValue }),
                  let first = corners.first, let last = corners.last else { throw fail("move references") }
            let source = PickID(UInt32(first.body),UInt32(first.element))
            pickMovePoint(source)
            pickMovePoint(source)
            guard pointMove, edit?.vector == .zero else { throw fail("accepted zero move") }
            pickMovePoint(PickID(UInt32(last.body),UInt32(last.element)))
            let expectedShift = SIMD3(last.x-first.x,last.y-first.y,last.z-first.z)
            guard !pointMove, edit?.vector == expectedShift else { throw fail("point displacement") }
            moveAxis(1,nil)
            moveAxis(1,4)
            guard edit?.vector == expectedShift + SIMD3(0,4,0) else { throw fail("axis displacement") }
            moveAxis(1,0)
            guard edit?.vector == expectedShift else { throw fail("axis cancel") }
            cancelEditCommand()

            // 3. Top-face sketch: pick the top planar face and draw the
            //    through-hole circle in the face's world-aligned plane.
            guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("no top face after extrude")
            }
            let body = UInt32(top.body)
            startFace(PickID(body, UInt32(top.element)))
            guard var hole = draft, hole.planeIndex == 3, hole.support.x == body else {
                throw fail("top-face sketch was not started")
            }
            hole.addCircle(center: SketchUV(u: 40, v: 25), radius: 5)
            draft = hole
            lastStableDraft = hole
            persistStroke(hole)
            guard await waitForIdle(), failure == nil, let storedHole = draft,
                  storedHole.id != 0, storedHole.ready, storedHole.planeIndex == 3 else {
                throw fail("face circle was not persisted: \(failure ?? "not ready")")
            }

            // 4. Through cut from the face sketch via the 3D region-selection
            //    path: exit the sketch, pick its projected closed region, then
            //    begin the through cut on that region.
            exitSketch()
            guard draft == nil, regionSketchID == storedHole.id else {
                throw fail("exit sketch did not enter 3D region selection")
            }
            guard let pickedHole = committed.sketches.first(where: { $0.id == storedHole.id }),
                  let pickedProfile = pickedHole.profiles.firstIndex(where: { $0.isCircle }) else {
                throw fail("exited sketch region was not found")
            }
            regionSketch = pickedHole
            regionProfile = pickedProfile
            beginRegion(.extrude)
            let baseRevision = committed.revision
            for distance in [2.0, -2.0] {
                changeDistance(distance)
                guard let test = edit, test.op == (distance < 0 ? .cut : .join),
                      test.body == Int32(body), inlineDistance else { throw fail("wrong extrusion direction") }
                let result = try await session.apply(test, revision: baseRevision, preview: true)
                guard abs(result.volume - (24000 + distance * 25 * Double.pi)) < 0.05,
                      committed.revision == baseRevision else { throw fail("signed extrusion volume") }
            }
            cancelEditCommand()
            beginRegion(.through)
            guard let cutCommand = edit, cutCommand.sketchId == storedHole.id else {
                throw fail("through command was not prepared from 3D region")
            }
            runModel(cutCommand)
            let expectedHole = 6 * (4000 - 25 * Double.pi)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - expectedHole) < 0.05 else {
                throw fail("through cut failed: \(failure ?? "\(committed.volume)")")
            }

            // 5. Select the four outer vertical edges from the scene and fillet.
            guard let cutMesh = committed.mesh,
                  let lines = cutMesh.buffers["segments"], let refs = cutMesh.buffers["edges"] else {
                throw fail("no scene buffers after cut")
            }
            var edgeIDs = Set<UInt32>()
            for i in 0..<(refs.count / 8) {
                func coord(_ j: Int) -> Float {
                    lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 24 + j * 4, as: Float.self) }
                }
                if (coord(0) == 0 || coord(0) == 80) && abs(coord(2) - coord(5)) > 5.99 {
                    edgeIDs.insert(refs.withUnsafeBytes {
                        $0.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                    })
                }
            }
            guard edgeIDs.count == 4 else { throw fail("expected four outer vertical edges, got \(edgeIDs.count)") }
            selection.kind = .edge
            selection.ids = [PickID(body,edgeIDs.min()!)]
            begin(.rotateEdge)
            guard var turn = edit, turn.op == .rotateEdge else { throw fail("edge rotation selection") }
            turn.amount = 90
            let turned = try await session.apply(turn,revision:committed.revision,preview:true)
            guard abs(turned.volume-expectedHole) < 0.05,
                  turned.items.contains(where: { $0.operation == .rotateEdge && abs($0.amount-90)<1e-6 })
            else { throw fail("edge rotation preview") }
            cancelEditCommand()
            selection.ids = edgeIDs.sorted().map { PickID(body, $0) }
            begin(.fillet)
            guard var fillet = edit, fillet.data.count == 4 else {
                throw fail("fillet command did not receive four edges")
            }
            fillet.amount = 3
            edit = fillet
            runModel(fillet)
            let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - expected) < 0.05 else {
                throw fail("four-edge fillet failed: \(failure ?? "\(committed.volume)")")
            }

            // 6. Measure thickness across top/bottom faces and the hole diameter.
            guard let finalMesh = committed.mesh,
                  let topFace = finalMesh.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }),
                  let bottomFace = finalMesh.metrics.first(where: { $0.kind == 0 && $0.nz < -0.99 }),
                  let holeEdge = finalMesh.metrics.first(where: { $0.kind == 1 && abs($0.diameter - 10) < 0.01 }) else {
                throw fail("final measurement metrics missing")
            }
            var span = Selection()
            span.kind = .face
            span.ids = [PickID(UInt32(topFace.body), UInt32(topFace.element)),
                        PickID(UInt32(bottomFace.body), UInt32(bottomFace.element))]
            guard finalMesh.measurement(span, digits: 3).contains("间距 6.000 mm") else {
                throw fail("thickness measurement failed: \(finalMesh.measurement(span, digits: 3))")
            }
            var diameter = Selection()
            diameter.kind = .edge
            diameter.ids = [PickID(UInt32(holeEdge.body), UInt32(holeEdge.element))]
            guard finalMesh.measurement(diameter, digits: 3).contains("直径 Ø10.000 mm") else {
                throw fail("hole diameter measurement failed: \(finalMesh.measurement(diameter, digits: 3))")
            }

            // 7. Undo/redo the fillet as a single step.
            runModel(ModelEdit(op: .undo))
            guard await waitForIdle(), failure == nil, abs(committed.volume - expectedHole) < 0.05 else {
                throw fail("fillet undo failed: \(failure ?? "\(committed.volume)")")
            }
            runModel(ModelEdit(op: .redo))
            guard await waitForIdle(), failure == nil, abs(committed.volume - expected) < 0.05 else {
                throw fail("fillet redo failed: \(failure ?? "\(committed.volume)")")
            }

            // 8. Save/reopen and verify the same geometry survives.
            let saved = try await session.save("通用建模A-\(run.uuidString.prefix(8))", diskRevision: nil)
            let (reopened, _) = try await PlateSession().load(saved)
            guard reopened.bodies.count == 1, abs(reopened.volume - expected) < 0.05 else {
                throw fail("general project reopen failed: \(reopened.volume)")
            }

            // 9. Export STEP and STL from the general project.
            let step = try await session.export("通用建模A", format: "step")
            let stl = try await session.export("通用建模A", format: "stl")
            let fm = FileManager.default
            guard fm.fileExists(atPath: step.path), fm.fileExists(atPath: stl.path),
                  ((try? Data(contentsOf: step))?.count ?? 0) > 0,
                  ((try? Data(contentsOf: stl))?.count ?? 0) > 0 else {
                throw fail("general project export artifacts missing")
            }
            // Stable paths for the host-side independent slicer readback.
            let qaSTL = fm.temporaryDirectory.appendingPathComponent("general-modeling-A.stl")
            let qaSTEP = fm.temporaryDirectory.appendingPathComponent("general-modeling-A.step")
            try? fm.removeItem(at: qaSTL)
            try? fm.removeItem(at: qaSTEP)
            try fm.copyItem(at: stl, to: qaSTL)
            try fm.copyItem(at: step, to: qaSTEP)

            // 10. C failure/restore: an over-large fillet must be refused with
            //     the committed history untouched.
            let beforeInvalid = committed
            let invalid = ModelEdit(op: .fillet, body: Int32(body), amount: 100,
                                    data: edgeIDs.sorted().map { Double($0) })
            runModel(invalid)
            guard await waitForIdle(), failure != nil,
                  committed.revision == beforeInvalid.revision,
                  committed.items.count == beforeInvalid.items.count,
                  abs(committed.volume - expected) < 0.05 else {
                throw fail("over-large fillet was not safely refused: \(failure ?? "no error")")
            }
            failure = nil

            // 11. A valid edit auto-checkpoints; a new session can recover and
            //     export the recovered state as after a force quit.
            guard let pullFace = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("no top face for C push-pull")
            }
            let push = ModelEdit(op: .pushPull, body: Int32(pullFace.body),
                                 face: Int32(pullFace.element), amount: 1)
            let saveStart = Date()
            runModel(push)
            let raisedExpected = expected * 7 / 6
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - raisedExpected) < 0.05 else {
                throw fail("C valid push-pull failed: \(failure ?? "\(committed.volume)")")
            }
            let autoSaveSeconds = Date().timeIntervalSince(saveStart)
            guard autoSaveSeconds < 5 else {
                throw fail("C auto-save exceeded 5 seconds: \(autoSaveSeconds)")
            }
            let snapshots = try await session.snapshots()
            guard let recovery = snapshots.first else { throw fail("C recovery snapshot missing") }
            let recoverySession = PlateSession()
            let (recovered, _) = try await recoverySession.load(recovery)
            guard recovered.bodies.count == 1, abs(recovered.volume - raisedExpected) < 0.05 else {
                throw fail("C recovery readback failed: \(recovered.volume)")
            }
            let recoveredStep = try await recoverySession.export("通用建模C-恢复", format: "step")
            guard fm.fileExists(atPath: recoveredStep.path),
                  ((try? Data(contentsOf: recoveredStep))?.count ?? 0) > 0 else {
                throw fail("C recovered export missing")
            }

            writeGeneralModelingReport(
                "PASS generalModeling freeBlank=1 extrude=1 liveExtrude=1 signedExtrude=1 pointMove=1 axisMove=1 rotateEdge=1 cancelPreview=1 fixedCamera=1 faceSketch=1 through=1 fillet=1 " +
                "measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 " +
                "invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 " +
                "autoSaveSeconds=\(String(format: "%.3f", autoSaveSeconds)) volume=\(expected)", run: run)
        } catch {
            writeGeneralModelingReport("FAIL generalModeling \(error.localizedDescription)", run: run)
        }
    }

    /// B sample: import an inch STEP plate (2 x 1 x 0.25 in), confirm mm
    /// dimensions, copy it, cut a through slot on the copy, hide the original,
    /// export only the new visible body and confirm the source file is read-only.
    private func stepImportSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.StepImport", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            guard let fixture = Bundle.main.url(forResource: "inch-plate", withExtension: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let sourceBefore = try Data(contentsOf: fixture)
            let plate = 50.8 * 25.4 * 6.35
            let importedState = try await session.importStep(from: fixture)
            committed = importedState
            guard importedState.bodies.count == 1,
                  abs(importedState.volume - plate) < 0.05,
                  let importedMesh = importedState.mesh,
                  let vertexData = importedMesh.buffers["vertices"] else {
                throw fail("inch STEP import failed: \(importedState.bodies.count), \(importedState.volume)")
            }
            var low = SIMD3<Double>(repeating: .infinity)
            var high = SIMD3<Double>(repeating: -.infinity)
            vertexData.withUnsafeBytes { raw in
                let values = raw.bindMemory(to: Float.self)
                for i in stride(from: 0, to: values.count, by: 3) {
                    let x = Double(values[i]), y = Double(values[i + 1]), z = Double(values[i + 2])
                    low.x = min(low.x, x); low.y = min(low.y, y); low.z = min(low.z, z)
                    high.x = max(high.x, x); high.y = max(high.y, y); high.z = max(high.z, z)
                }
            }
            guard abs((high.x - low.x) - 50.8) < 0.01,
                  abs((high.y - low.y) - 25.4) < 0.01,
                  abs((high.z - low.z) - 6.35) < 0.01 else {
                throw fail("inch unit conversion bounds wrong: \(high - low)")
            }
            guard try Data(contentsOf: fixture) == sourceBefore else {
                throw fail("source STEP file changed during import")
            }

            // Copy the original body 60 mm to the right and cut a 20 x 5 slot
            // through the copy only.
            runModel(ModelEdit(op: .copy, body: 1, vector: SIMD3(60, 0, 0)))
            guard await waitForIdle(), failure == nil, committed.bodies.count == 2,
                  abs(committed.volume - 2 * plate) < 0.05 else {
                throw fail("STEP body copy failed: \(failure ?? "\(committed.volume)")")
            }
            let copyBody = committed.bodies.map(\.body).max() ?? 0
            guard copyBody != 1,
                  let top = committed.mesh?.metrics.first(where: {
                      $0.kind == 0 && $0.nz > 0.99 && $0.body == UInt32(copyBody)
                  }) else {
                throw fail("copied body top face missing")
            }
            startFace(PickID(UInt32(top.body), UInt32(top.element)))
            guard var slot = draft, slot.planeIndex == 3 else {
                throw fail("slot face sketch was not started")
            }
            let corners = [SketchUV(u: 62, v: 2), SketchUV(u: 82, v: 2),
                           SketchUV(u: 82, v: 7), SketchUV(u: 62, v: 7),
                           SketchUV(u: 62, v: 2)]
            for (a, b) in zip(corners, corners.dropFirst()) {
                slot.addSegment(from: a, to: b, through: nil)
            }
            guard slot.ready else { throw fail("slot rectangle was not closed") }
            draft = slot
            lastStableDraft = slot
            persistStroke(slot)
            guard await waitForIdle(), failure == nil, let storedSlot = draft, storedSlot.id != 0 else {
                throw fail("slot sketch was not persisted: \(failure ?? "not ready")")
            }
            begin(.through)
            guard let cut = edit, cut.sketchId == storedSlot.id else {
                throw fail("slot through command was not prepared")
            }
            runModel(cut)
            let slotVolume = 20 * 5 * 6.35
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - (2 * plate - slotVolume)) < 0.05 else {
                throw fail("slot cut failed: \(failure ?? "\(committed.volume)")")
            }

            // Hide the original and export only the new visible body.
            runModel(ModelEdit(op: .visibility, body: 1))
            guard await waitForIdle(), failure == nil,
                  abs((committed.bodies.first(where: { $0.body == 1 })?.amount ?? 1)) < 0.5 else {
                throw fail("original body was not hidden")
            }
            let exported = try await session.export("B-新实体", format: "step")
            let qaB = FileManager.default.temporaryDirectory.appendingPathComponent("step-import-B.step")
            try? FileManager.default.removeItem(at: qaB)
            try FileManager.default.copyItem(at: exported, to: qaB)
            let check = PlateSession()
            let checkState = try await check.importStep(from: exported)
            guard checkState.bodies.count == 1,
                  abs(checkState.volume - (plate - slotVolume)) < 0.05 else {
                throw fail("only-new-body export failed: \(checkState.bodies.count), \(checkState.volume)")
            }
            guard try Data(contentsOf: fixture) == sourceBefore else {
                throw fail("source STEP file changed after export")
            }

            // A two-solid inch STEP expands into two independent bodies, with
            // each solid's placement and millimetre size preserved.
            guard let pairFixture = Bundle.main.url(forResource: "inch-pair", withExtension: "step") else {
                throw fail("bundled inch-pair.step missing")
            }
            let pairBefore = try Data(contentsOf: pairFixture)
            let pairSession = PlateSession()
            let pairState = try await pairSession.importStep(from: pairFixture)
            let secondPart = 25.4 * 12.7 * 6.35
            let pairVolume = plate + secondPart
            guard pairState.bodies.count == 2,
                  pairState.items.filter({ $0.feature == 0 }).count == 2,
                  pairState.mesh != nil,
                  abs(pairState.volume - pairVolume) < 0.05,
                  try Data(contentsOf: pairFixture) == pairBefore else {
                throw fail("two-solid STEP import failed: \(pairState.bodies.count), \(pairState.volume)")
            }
            writeStepImportReport(
                "PASS stepImport unitMM=1 bounds=1 sourceUnchanged=1 copy=1 slot=1 hidden=1 " +
                "onlyNewExport=1 exportBodies=1 multiImport=1 multiBodies=2 multiVolume=\(pairVolume) " +
                "volume=\(plate) newBody=\(plate - slotVolume)", run: run)
        } catch {
            writeStepImportReport("FAIL stepImport \(error.localizedDescription)", run: run)
        }
    }

    /// Runs in a fresh process after --verify-general-modeling has left a
    /// checkpoint on disk. Restores the recovery snapshot through the same
    /// loadProject path as the recovery menu and exports it.
    private func recoveryResumeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.CrashResume", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            committed = PlateState()
            session = PlateSession()
            file = nil
            diskRevision = nil
            free = true
            draft = nil
            lastStableDraft = nil
            edit = nil
            preview = nil
            busy = false
            failure = nil
            selection = Selection()
            let snapshots = try await session.snapshots()
            guard let recovery = snapshots.first else { throw fail("no recovery snapshot on disk") }
            try await loadProject(recovery)
            let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi) * 7 / 6
            guard committed.bodies.count == 1,
                  abs(committed.volume - expected) < 0.05,
                  file == nil, draft == nil else {
                throw fail("recovery load mismatch: \(committed.volume), bodies=\(committed.bodies.count)")
            }
            let exported = try await session.export("强退恢复-通用建模", format: "step")
            let check = try await PlateSession().importStep(from: exported)
            guard check.bodies.count == 1, abs(check.volume - expected) < 0.05 else {
                throw fail("recovery export readback failed: \(check.volume)")
            }
            writeCrashResumeReport(
                "PASS crashResume recovered=1 volume=\(expected) export=1", run: run)
        } catch {
            writeCrashResumeReport("FAIL crashResume \(error.localizedDescription)", run: run)
        }
    }

    /// One general extrude followed by 30 real push-pull commits, 30 undos
    /// and 30 redos. This checks history depth on the real document path; it
    /// is a synthetic depth test, not a 30-minute human editing session.
    private func undoDepthSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.UndoDepth", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready else { throw fail("undo-depth rectangle not closed") }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, draft?.id != 0 else {
                throw fail("undo-depth rectangle persist failed")
            }
            begin(.extrude)
            guard let extrude = edit else { throw fail("undo-depth extrude missing") }
            runModel(extrude)
            guard await waitForIdle(), failure == nil, abs(committed.volume - 24000) < 0.05 else {
                throw fail("undo-depth base extrude failed: \(failure ?? "\(committed.volume)")")
            }
            let editingStart = Date()
            for step in 1...30 {
                guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                    throw fail("undo-depth top face missing at edit \(step)")
                }
                let push = ModelEdit(op: .pushPull, body: Int32(top.body),
                                     face: Int32(top.element), amount: 1)
                runModel(push)
                let expected = 80 * 50 * (6 + Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth edit \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            let editsDone = Date()
            guard committed.canUndo else { throw fail("undo-depth has no undo after edits") }
            for step in 1...30 {
                runModel(ModelEdit(op: .undo))
                let expected = 80 * 50 * (36 - Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth undo \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            guard committed.canRedo else { throw fail("undo-depth has no redo after 30 undos") }
            for step in 1...30 {
                runModel(ModelEdit(op: .redo))
                let expected = 80 * 50 * (6 + Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth redo \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            let redoDone = Date()
            guard abs(committed.volume - 144000) < 0.1 else {
                throw fail("undo-depth final volume wrong: \(committed.volume)")
            }
            writeUndoDepthReport(
                "PASS undoDepth edits=30 undo=30 redo=30 volume=144000 " +
                "editSeconds=\(String(format: "%.2f", editsDone.timeIntervalSince(editingStart))) " +
                "undoRedoSeconds=\(String(format: "%.2f", redoDone.timeIntervalSince(editsDone)))", run: run)
        } catch {
            writeUndoDepthReport("FAIL undoDepth \(error.localizedDescription)", run: run)
        }
    }

    /// Q01-first probe: drive real SwiftUI camera updates on the 3D viewport
    /// and sample timestamps from actual MTKView draw calls. Uses the small
    /// imported inch plate, not a 100k-triangle model or real touch input.
    private func frameRateSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.FrameRate", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            guard let fixture = Bundle.main.url(forResource: "inch-plate", withExtension: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let importStart = Date()
            let state = try await session.importStep(from: fixture)
            let importSeconds = Date().timeIntervalSince(importStart)
            committed = state
            draft = nil
            lastStableDraft = nil
            camera = Camera()
            await frameRateAnimation()
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last,
                  last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls during 3 seconds")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            writeFrameRateReport(
                "PASS frameRate frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "seconds=\(String(format: "%.2f", last - first)) " +
                "importSeconds=\(String(format: "%.2f", importSeconds)) " +
                "bodies=\(committed.bodies.count) smallModel=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeFrameRateReport("FAIL frameRate \(error.localizedDescription)", run: run)
        }
    }

    /// Q01 first large-model probe: generate a ~100k-triangle closed sphere
    /// STL, import it as a mesh body, then measure actual MTKView draws while
    /// the synthetic camera rotates for the configured duration (default 60 s).
    private func frameRateLargeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.FrameRateLarge", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        var temporary: URL?
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            let duration = min(120, max(5, Double(ProcessInfo.processInfo.environment["RAD3D_FRAME_SECONDS"] ?? "") ?? 60))
            let generated = try makeHighPolySphereSTL(run: run)
            temporary = generated.url
            let importStart = Date()
            let state = try await session.importSTL(from: generated.url)
            let importSeconds = Date().timeIntervalSince(importStart)
            guard state.bodies.count == 1 else {
                throw fail("expected one imported mesh body, got \(state.bodies.count)")
            }
            let triangles = (state.mesh?.buffers["vertices"]?.count ?? 0) / 36
            guard triangles >= 99_000 else {
                throw fail("high-poly mesh lost triangles: \(triangles) (generated \(generated.triangles))")
            }
            committed = state
            camera = Camera()
            await frameRateAnimation(duration: duration)
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last,
                  last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls during \(Int(duration)) seconds")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            writeFrameRateReport(
                "PASS frameRateLarge triangles=\(triangles) generated=\(generated.triangles) " +
                "frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "seconds=\(String(format: "%.2f", last - first)) " +
                "importSeconds=\(String(format: "%.2f", importSeconds)) " +
                "bodies=1 target=100000 syntheticCamera=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeFrameRateReport("FAIL frameRateLarge \(error.localizedDescription)", run: run)
        }
        if let temporary { try? FileManager.default.removeItem(at: temporary) }
    }

    /// Binary STL UV sphere with exactly 2 * latitude * longitude triangles.
    /// The default 200 x 250 gives 100,000 triangles at radius 30 mm.
    private func makeHighPolySphereSTL(run: UUID, latitude: Int = 200,
                                      longitude: Int = 250,
                                      radius: Double = 30) throws -> (url: URL, triangles: Int) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("q01-sphere-\(run.uuidString).stl")
        let count = latitude * longitude * 2
        var data = Data(capacity: 84 + count * 50)
        data.append(Data(count: 80))
        var headerCount = UInt32(count)
        withUnsafeBytes(of: &headerCount) { data.append(contentsOf: $0) }
        func point(_ lat: Int, _ lon: Int) -> (Double, Double, Double) {
            let theta = Double(lat) / Double(latitude) * .pi
            let phi = Double(lon % longitude) / Double(longitude) * 2 * .pi
            return (radius * sin(theta) * cos(phi),
                    radius * sin(theta) * sin(phi),
                    radius * cos(theta))
        }
        func appendFloat(_ value: Double) {
            var f = Float(value)
            withUnsafeBytes(of: &f) { data.append(contentsOf: $0) }
        }
        for lat in 0..<latitude {
            for lon in 0..<longitude {
                let a = point(lat, lon)
                let b = point(lat + 1, lon)
                let c = point(lat + 1, lon + 1)
                let d = point(lat, lon + 1)
                for tri in [(a, b, c), (a, c, d)] {
                    let ux = tri.1.0 - tri.0.0, uy = tri.1.1 - tri.0.1, uz = tri.1.2 - tri.0.2
                    let vx = tri.2.0 - tri.0.0, vy = tri.2.1 - tri.0.1, vz = tri.2.2 - tri.0.2
                    let nx = uy * vz - uz * vy
                    let ny = uz * vx - ux * vz
                    let nz = ux * vy - uy * vx
                    let length = max(1e-12, sqrt(nx * nx + ny * ny + nz * nz))
                    appendFloat(nx / length)
                    appendFloat(ny / length)
                    appendFloat(nz / length)
                    for p in [tri.0, tri.1, tri.2] {
                        appendFloat(p.0); appendFloat(p.1); appendFloat(p.2)
                    }
                    data.append(contentsOf: [0, 0])
                }
            }
        }
        try data.write(to: url, options: .atomic)
        return (url, count)
    }

    /// Q02-first internal latency probe: 100 synthetic strokes through the
    /// same PencilArcTracker/PencilStroke/applySketch CPU path used by the
    /// sketch UI. It excludes UIKit touch delivery, SwiftUI/CA drawing and
    /// real Apple Pencil input, and does not measure through-cut visibility.
    private func inputLatencySelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.InputLatency", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            draft = nil
            lastStableDraft = nil
            let count = 100
            var updateSamples: [Double] = []
            var recognitionSamples: [Double] = []
            var commitSamples: [Double] = []
            var sketchId: Int32 = 0
            for i in 0..<count {
                let points: [CGPoint]
                if i % 2 == 0 {
                    let x = 20 + Double(i % 7)
                    let y = 24 + Double(i % 5) * 4
                    let dx = 45 + Double(i % 11)
                    let dy = Double(i % 9) - 4
                    points = (0..<60).map { k in
                        let t = Double(k) / 59
                        return CGPoint(x: x + t * dx,
                                       y: y + t * dy + sin(t * Double.pi * 2) * 0.8)
                    }
                } else {
                    let cx = 100 + Double(i % 5)
                    let cy = 80 + Double(i % 3)
                    let radius = 18 + Double(i % 6)
                    let start = Double(i % 4) * 0.4
                    points = (0..<60).map { k in
                        let t = Double(k) / 59
                        let angle = start + t * 1.3
                        return CGPoint(x: cx + radius * cos(angle) + sin(t * 20) * 0.3,
                                       y: cy + radius * sin(angle) + cos(t * 17) * 0.3)
                    }
                }
                let tracker = PencilArcTracker()
                var ink: [CGPoint] = []
                for point in points {
                    ink.append(point)
                    let sampleStart = Date()
                    tracker.update(ink, start: ink[0], tip: point)
                    updateSamples.append(Date().timeIntervalSince(sampleStart) * 1000)
                }
                let recognitionStart = Date()
                let shape = PencilStroke.recognize(points)
                recognitionSamples.append(Date().timeIntervalSince(recognitionStart) * 1000)
                var proposed = Draft(plane: 0)
                proposed.name = "输入延迟探针"
                proposed.id = sketchId
                var through: SketchUV?
                if let shape, case .arc(let fit) = shape {
                    through = SketchUV(u: Double(fit.through.x), v: Double(fit.through.y))
                }
                let first = points[0]
                let last = points[points.count - 1]
                proposed.addSegment(from: SketchUV(u: Double(first.x), v: Double(first.y)),
                                    to: SketchUV(u: Double(last.x), v: Double(last.y)),
                                    through: through)
                let commitStart = Date()
                let state = try await session.applySketch(.put(proposed))
                commitSamples.append(Date().timeIntervalSince(commitStart) * 1000)
                if sketchId == 0 { sketchId = state.sketches.last?.id ?? 0 }
            }
            guard updateSamples.count == count * 60,
                  recognitionSamples.count == count, commitSamples.count == count else {
                throw fail("unexpected latency sample counts")
            }
            writeInputLatencyReport(
                "PASS inputLatency strokes=\(count) previewSamples=\(updateSamples.count) " +
                "updateP50ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.50))) " +
                "updateP95ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.95))) " +
                "recognizeP50ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.50))) " +
                "recognizeP95ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.95))) " +
                "commitP50ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.50))) " +
                "commitP95ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.95))) " +
                "feedbackTargetMs=30 previewTargetMs=50 cutMeasured=0 syntheticOnly=1", run: run)
        } catch {
            writeInputLatencyReport("FAIL inputLatency \(error.localizedDescription)", run: run)
        }
    }

    private func probePercentile(_ values: [Double], _ quantile: Double) -> Double {
        let sorted = values.sorted()
        guard !sorted.isEmpty else { return 0 }
        return sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * quantile))]
    }

    @MainActor
    private func frameRateAnimation(duration: Double = 3.0) async {
        try? await Task.sleep(nanoseconds: 600_000_000)
        ViewportFrameProbe.begin()
        let start = Date()
        while Date().timeIntervalSince(start) < duration {
            // About 120 update attempts/s; the display link / main run loop may
            // coalesce these. Success is measured from actual draw timestamps.
            camera.yaw += 0.012
            try? await Task.sleep(nanoseconds: 8_333_333)
        }
        try? await Task.sleep(nanoseconds: 150_000_000)
        ViewportFrameProbe.active = false
    }

    /// Q05/Q06 first probes: in a fresh process, measure module-load to saved
    /// general project ready, then the isolated session.load time for that
    /// project. This is a small project, not the 100 MB Q06 workload.
    private func startupProbeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.StartupProbe", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            let projects = try await session.projects()
            guard let project = projects.first(where: { $0.lastPathComponent.hasPrefix("通用建模A-") }) ?? projects.first else {
                throw fail("no saved general project for startup probe")
            }
            let probe = PlateSession()
            let openStart = Date()
            let (state, _) = try await probe.load(project)
            let openSeconds = Date().timeIntervalSince(openStart)
            guard state.bodies.count == 1, abs(state.volume - 23482.407105255377) < 0.05 else {
                throw fail("startup probe project mismatch: \(state.volume)")
            }
            let initSeconds = Date().timeIntervalSince(rad3dProcessStamp)
            writeStartupProbeReport(
                "PASS startupProbe appInitSeconds=\(String(format: "%.2f", initSeconds)) " +
                "openSeconds=\(String(format: "%.3f", openSeconds)) volume=23482.407105 " +
                "project=\(project.lastPathComponent) smallProject=1", run: run)
        } catch {
            writeStartupProbeReport("FAIL startupProbe \(error.localizedDescription)", run: run)
        }
    }

    private func residentMemoryMB() -> Double {
        var info = mach_task_basic_info()
        var count = mach_msg_type_number_t(MemoryLayout<mach_task_basic_info>.size) / 4
        let result = withUnsafeMutablePointer(to: &info) { pointer in
            pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { integerPointer in
                task_info(mach_task_self_, task_flavor_t(MACH_TASK_BASIC_INFO), integerPointer, &count)
            }
        }
        return result == KERN_SUCCESS ? Double(info.resident_size) / 1_048_576 : 0
    }

    private func memoryFootprintMB() -> Double {
        var info = task_vm_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<natural_t>.size)
        let result = withUnsafeMutablePointer(to: &info) { pointer in
            pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { integerPointer in
                task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), integerPointer, &count)
            }
        }
        return result == KERN_SUCCESS ? Double(info.phys_footprint) / 1_048_576 : 0
    }

    /// Q03-first probe: build 12 independent plate bodies (12 × 524 mesh
    /// facets, not 120k triangles), sample resident memory before/after and
    /// run the real MTKView draw probe on the 12-body scene.
    private func memoryProbeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.MemoryProbe", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            guard let fixture = Bundle.main.url(forResource: "inch-plate", withExtension: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let plate = 50.8 * 25.4 * 6.35
            let baseline = residentMemoryMB()
            let state = try await session.importStep(from: fixture)
            committed = state
            draft = nil
            lastStableDraft = nil
            let afterImport = residentMemoryMB()
            var peak = afterImport
            for index in 1...11 {
                runModel(ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0)))
                guard await waitForIdle(), failure == nil, committed.bodies.count == index + 1,
                      abs(committed.volume - plate * Double(index + 1)) < 0.05 else {
                    throw fail("12-body copy \(index) failed: \(failure ?? "\(committed.bodies.count)")")
                }
                peak = max(peak, residentMemoryMB())
            }
            let after = residentMemoryMB()
            peak = max(peak, after)
            camera = Camera()
            await frameRateAnimation()
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last, last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls with 12 bodies")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            guard baseline > 0, after > 0, peak > 0 else { throw fail("resident memory unavailable") }
            writeMemoryProbeReport(
                "PASS memoryProbe bodies=12 volume=\(committed.volume) " +
                "residentBaselineMB=\(String(format: "%.1f", baseline)) " +
                "residentAfterImportMB=\(String(format: "%.1f", afterImport)) " +
                "residentPeakMB=\(String(format: "%.1f", peak)) " +
                "residentAfterMB=\(String(format: "%.1f", after)) " +
                "deltaFromBaselineMB=\(String(format: "%.1f", peak - baseline)) " +
                "frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "smallMeshes=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeMemoryProbeReport("FAIL memoryProbe \(error.localizedDescription)", run: run)
        }
    }

    /// Q04-first soak: 12 bodies, continuous pushpull +1/-1 edits for the
    /// configured duration, periodic resident-memory sampling, then last-30
    /// undo/redo verification. Default 1800 s; RAD3D_SOAK_SECONDS shortens it
    /// for a smoke run. Idle timer is disabled while the soak is active.
    private func soakSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.Soak", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        var idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
        do {
            let configured = Double(ProcessInfo.processInfo.environment["RAD3D_SOAK_SECONDS"] ?? "") ?? 1800
            let seconds = max(5, min(3600, configured))
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = PlateSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            guard let fixture = Bundle.main.url(forResource: "inch-plate", withExtension: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let plate = 50.8 * 25.4 * 6.35
            let state = try await session.importStep(from: fixture)
            committed = state
            draft = nil
            lastStableDraft = nil
            for index in 1...11 {
                runModel(ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0)))
                guard await waitForIdle(), failure == nil, committed.bodies.count == index + 1 else {
                    throw fail("soak copy \(index) failed: \(failure ?? "\(committed.bodies.count)")")
                }
            }
            let baseVolume = plate * 12
            guard abs(committed.volume - baseVolume) < 0.05 else {
                throw fail("soak baseline volume mismatch: \(committed.volume)")
            }
            let baseline = residentMemoryMB()
            let footprintBaseline = memoryFootprintMB()
            let historyBaseline = await session.historyStats()
            var peak = baseline
            var footprintPeak = footprintBaseline
            let memoryInterval = max(5.0, min(30.0, seconds / 6.0))
            var lastSample = Date()
            let started = Date()
            let deadline = started.addingTimeInterval(seconds)
            // Keep the test device awake; restore the prior setting afterwards.
            idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
            UIApplication.shared.isIdleTimerDisabled = true
            var cycles = 0
            var offset = 0
            var maxAutoSaveSeconds = 0.0
            let topArea = 50.8 * 25.4
            while Date() < deadline {
                guard cycles >= 0,
                      let top = committed.mesh?.metrics.first(where: {
                          $0.kind == 0 && $0.nz > 0.99 && $0.body == 1
                      }) else {
                    throw fail("soak top face missing at edit \(cycles)")
                }
                let sign = cycles % 2 == 0 ? 1.0 : -1.0
                let command = ModelEdit(op: .pushPull, body: Int32(top.body),
                                        face: Int32(top.element), amount: sign)
                let opStart = Date()
                runModel(command)
                let idle = await waitForIdle()
                let opSeconds = Date().timeIntervalSince(opStart)
                maxAutoSaveSeconds = max(maxAutoSaveSeconds, opSeconds)
                guard idle, failure == nil else {
                    throw fail("soak edit \(cycles) failed: \(failure ?? "timeout")")
                }
                offset += sign > 0 ? 1 : -1
                let expected = baseVolume + topArea * Double(offset)
                guard abs(committed.volume - expected) < 0.1 else {
                    throw fail("soak volume mismatch at edit \(cycles): \(committed.volume) vs \(expected)")
                }
                cycles += 1
                let now = Date()
                if now.timeIntervalSince(lastSample) >= memoryInterval || now >= deadline {
                    let mb = residentMemoryMB()
                    let footprint = memoryFootprintMB()
                    let history = await session.historyStats()
                    peak = max(peak, mb)
                    footprintPeak = max(footprintPeak, footprint)
                    lastSample = now
                    writeSoakProgress(
                        "progress elapsed=\(String(format: "%.0f", now.timeIntervalSince(started))) " +
                        "edits=\(cycles) residentMB=\(String(format: "%.1f", mb)) " +
                        "physFootprintMB=\(String(format: "%.1f", footprint)) " +
                        "historySteps=\(history.steps) historyBytes=\(history.bytes) " +
                        "maxAutoSaveSeconds=\(String(format: "%.3f", maxAutoSaveSeconds))", run: run)
                }
                let remaining = 2.0 - Date().timeIntervalSince(opStart)
                if remaining > 0 { try? await Task.sleep(nanoseconds: UInt64(remaining * 1_000_000_000)) }
            }
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            guard cycles >= 5 else { throw fail("too few soak edits: \(cycles)") }
            let endVolume = committed.volume
            let endMemory = residentMemoryMB()
            let endFootprint = memoryFootprintMB()
            let endHistory = await session.historyStats()
            peak = max(peak, endMemory)
            footprintPeak = max(footprintPeak, endFootprint)
            var undo30 = 0
            if cycles >= 30 {
                for _ in 1...30 {
                    runModel(ModelEdit(op: .undo))
                    guard await waitForIdle(), failure == nil else {
                        throw fail("soak undo-30 failed: \(failure ?? "timeout")")
                    }
                }
                guard committed.canRedo else { throw fail("soak no redo after 30 undos") }
                for _ in 1...30 {
                    runModel(ModelEdit(op: .redo))
                    guard await waitForIdle(), failure == nil else {
                        throw fail("soak redo-30 failed: \(failure ?? "timeout")")
                    }
                }
                guard abs(committed.volume - endVolume) < 0.1 else {
                    throw fail("soak redo-30 volume mismatch: \(committed.volume) vs \(endVolume)")
                }
                undo30 = 1
            }
            let elapsed = Date().timeIntervalSince(started)
            writeSoakReport(
                "PASS soak seconds=\(String(format: "%.1f", elapsed)) edits=\(cycles) " +
                "volume=\(String(format: "%.3f", committed.volume)) " +
                "residentBaselineMB=\(String(format: "%.1f", baseline)) " +
                "residentPeakMB=\(String(format: "%.1f", peak)) " +
                "residentEndMB=\(String(format: "%.1f", endMemory)) " +
                "physFootprintBaselineMB=\(String(format: "%.1f", footprintBaseline)) " +
                "physFootprintPeakMB=\(String(format: "%.1f", footprintPeak)) " +
                "physFootprintEndMB=\(String(format: "%.1f", endFootprint)) " +
                "historyBaselineSteps=\(historyBaseline.steps) historyEndSteps=\(endHistory.steps) " +
                "historyEndBytes=\(endHistory.bytes) " +
                "maxAutoSaveSeconds=\(String(format: "%.3f", maxAutoSaveSeconds)) " +
                "autoSaveUnder5=\(maxAutoSaveSeconds < 5 ? 1 : 0) " +
                "undo30=\(undo30) redo30=\(undo30) bodies=12 smallMeshes=1", run: run)
        } catch {
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            ViewportFrameProbe.active = false
            writeSoakReport("FAIL soak \(error.localizedDescription)", run: run)
        }
    }
#endif

    // MARK: Startup and self-check entry points

    private func startupTasks() async {
        do {
            projects = try await session.projects()
            recoveries = try await session.snapshots()
            trashedProjects = try await session.trashedProjects()
        }
        catch { failure = error.localizedDescription }
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        let process = ProcessInfo.processInfo
        if process.arguments.contains("--show-planes") { sketchPlaneMode = true }
        if process.arguments.contains("--show-plane-entry") {
            sketchPlaneMode = true
            Task { @MainActor in
                try? await Task.sleep(nanoseconds: 900_000_000)
                guard sketchPlaneMode else { return }
                sketchPlaneMode = false
                beginSketchEntry(plane: 0)
            }
            return
        }
        if process.arguments.contains("--show-live-arc") {
            draft = Draft(plane:0)
            lastStableDraft = draft
            return
        }
        if process.arguments.contains("--show-inspector") {
            var d = Draft(plane:0)
            d.name = "草图 01"
            let moved = process.arguments.contains("--moved-length")
            if moved {
                d.addSegment(from:SketchUV(u:-26,v:0),to:SketchUV(u:26,v:0),through:nil)
            } else {
                d.addSegment(from:SketchUV(u:15,v:9),to:SketchUV(u:45,v:9),through:SketchUV(u:30,v:39))
            }
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first { d.apply(sketch) }
                d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                if moved { d.labelOffsets[.edge(0,0,.length)] = SketchUV(u:6,v:18) }
                committed = state
                draft = d
                lastStableDraft = d
                if process.arguments.contains("--show-pad") {
                    try await Task.sleep(nanoseconds:350_000_000)
                    openMeasure(.radius,false,.zero)
                }
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-lifted-arc") {
            var d = Draft(plane:0)
            d.name = "圆弧回读"
            d.addSegment(from:SketchUV(u:5,v:20),to:SketchUV(u:55,v:20),through:SketchUV(u:30,v:45))
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first { d.apply(sketch) }
                committed = state
                draft = d
                lastStableDraft = d
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-ink") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            d.addSegment(from: SketchUV(u: 5, v: 3), to: SketchUV(u: 54, v: 40), through: nil)
            d.hint = "Apple Pencil 绘制"
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-slot") {
            guard var slot = SharedSlot.makeDraft(a:SketchUV(u:5,v:20), b:SketchUV(u:55,v:20),
                                                  width:18) else { return }
            slot.name = "腰形槽"
            slot.fitToContent()
            slot.hint = "腰形槽：共享直线 + 半圆轮廓"
            draft = slot
            lastStableDraft = slot
            return
        }
        if process.arguments.contains("--show-slot-handles") {
            var d = makeDraft(plane:0)
            let curved = process.arguments.contains("--arc")
            let a = SketchUV(u:0,v:0), b = SketchUV(u:60,v:0)
            let p = curved ? SketchPrimitive.arcSlot.through(a,b,SketchUV(u:30,v:20),widthPoint:SketchUV(u:30,v:26)) :
                SketchPrimitive.slot.profile(from:a,to:SketchUV(u:60,v:20),width:16)
            if let p {
                d.profiles = [p]
                d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                d.fitToContent(canvas:canvasSize)
                d.scale *= 0.74
                draft = d
                lastStableDraft = d
            }
            return
        }
        if process.arguments.contains("--show-rectangle") {
            var d = makeDraft(plane:0)
            if let p = SketchPrimitive.threeRectangle.through(SketchUV(u:0,v:0),SketchUV(u:60,v:25),SketchUV(u:-12,v:30)) {
                d.profiles = [p]
                d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                d.fitToContent(canvas:canvasSize)
                d.scale *= 0.72
                draft = d
                lastStableDraft = d
            }
            return
        }
        if process.arguments.contains("--show-polygon") {
            var d = makeDraft(plane:0)
            d.profiles = [
                SketchPrimitive.polygon(5).profile(from:SketchUV(u:0,v:0),to:SketchUV(u:19,v:12)),
                SketchPrimitive.polygon(6,incircle:true).profile(from:SketchUV(u:0,v:65),to:SketchUV(u:18,v:72))
            ].compactMap { $0 }
            d.picks = [SketchPick(kind:.edge,contour:1,index:0)]
            d.fitToContent(canvas:canvasSize)
            d.showDimensions = true
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-analytic") {
            var d = makeDraft(plane:0)
            let a = SketchUV(u:0,v:0), b = SketchUV(u:60,v:0)
            d.profiles = [
                SketchPrimitive.polygon(5).profile(from:SketchUV(u:5,v:80),to:SketchUV(u:25,v:80)),
                SketchPrimitive.polygon(6,incircle:true).profile(from:SketchUV(u:59,v:80),to:SketchUV(u:75,v:80)),
                SketchPrimitive.threeEllipse.through(SketchUV(u:5,v:38),SketchUV(u:25,v:48),SketchUV(u:0,v:48)),
                SketchPrimitive.threeCircle.through(SketchUV(u:44,v:38),SketchUV(u:74,v:38),SketchUV(u:59,v:53)),
                SketchPrimitive.arcSlot.through(a,b,SketchUV(u:30,v:-12),widthPoint:SketchUV(u:30,v:-18))
            ].compactMap { $0 }
            d.picks = [SketchPick(kind:.circle,contour:2,index:0)]
            d.fitToContent(canvas:canvasSize)
            d.showDimensions = false
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-primitives") {
            var d = makeDraft(plane:0)
            let examples: [(SketchPrimitive, Double, Double, Double, Double)] = [
                (.rectangle, 8,58,48,86), (.circle,79,72,92,72),
                (.ellipse,28,32,49,44), (.polygon(6),79,32,96,32),
                (.slot,21,0,79,0), (.point,55,51,55,51)]
            for (tool,x,y,u,v) in examples {
                if let profile = tool.profile(from:SketchUV(u:x,v:y),to:SketchUV(u:u,v:v)) {
                    d.profiles.append(profile)
                }
            }
            _ = d.roundCorner(at:SketchPick(kind:.vertex,contour:0,index:2),drag:SketchUV(u:40,v:86))
            d.fitToContent(canvas:canvasSize)
            d.showDimensions = false
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-axis") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 60, v: 0),
                          SketchUV(u: 60, v: 34), SketchUV(u: 0, v: 34)]
            for i in points.indices {
                d.addSegment(from: points[i], to: points[(i + 1) % 4], through: nil)
            }
            d.addCircle(center: SketchUV(u: 30, v: 17), radius: 9)
            d.fitToContent(canvas: canvasSize)
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-constraints") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            d.addSegment(from: SketchUV(u: 5, v: 8), to: SketchUV(u: 65, v: 8), through: nil, automatic: .horizontal)
            d.addSegment(from: SketchUV(u: 65, v: 8), to: SketchUV(u: 65, v: 42), through: nil, automatic: .vertical)
            d.addSegment(from: SketchUV(u: 65, v: 42), to: SketchUV(u: 5, v: 42), through: nil, automatic: .horizontal)
            d.addSegment(from: SketchUV(u: 5, v: 42), to: SketchUV(u: 5, v: 8), through: nil, automatic: .vertical)
            d.addCircle(center: SketchUV(u: 35, v: 25), radius: 9)
            d.constraints.append(SketchConstraint(id: d.nextConstraintID, kind: .length,
                                                   contour: 0, edge: 0, value: 60))
            d.picks = [SketchPick(kind: .edge, contour: 0, index: 2)]
            d.fitToContent(canvas: canvasSize)
            d.hint = "直线 / 弧自动识别"
            draft = d
            lastStableDraft = d
            if process.arguments.contains("--show-constraint-list") { showConstraintList = true }
            return
        }
        if process.arguments.contains("--show-sketch-rotated") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            let corners = [SketchUV(u: -30, v: -15), SketchUV(u: 30, v: -15),
                           SketchUV(u: 30, v: 15), SketchUV(u: -30, v: 15),
                           SketchUV(u: -30, v: -15)]
            for (a, b) in zip(corners, corners.dropFirst()) {
                d.addSegment(from: a, to: b, through: nil)
            }
            d.centerOnSketchOrigin()
            d.rotation = .pi / 6
            draft = d
            lastStableDraft = d
            return
        }
        if process.arguments.contains("--show-cylinder") {
            do {
                var circle = makeDraft(plane: 0)
                circle.addCircle(center: SketchUV(u: 0, v: 0), radius: 25)
                let state = try await session.applySketch(.put(circle))
                guard let sketch = state.sketches.first else { return }
                committed = try await session.apply(ModelEdit(op: .extrude, sketchId: sketch.id, amount: 35),
                                                     revision: state.revision)
                draft = nil
                camera = Camera(tilt: -1.10)
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-sketch-world") {
            do {
                var d = makeDraft(plane: 0)
                d.name = "草图 01"
                let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                              SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50), SketchUV(u: 0, v: 0)]
                for (a, b) in zip(points, points.dropFirst()) { d.addSegment(from: a, to: b, through: nil) }
                let state = try await session.applySketch(.put(d))
                committed = state
                draft = nil
                lastStableDraft = nil
                selection.ids.removeAll()
                if let sketch = state.sketches.first { regionSketchID = sketch.id }
                if process.arguments.contains("--show-sketch-world-selected"),
                   let sketch = state.sketches.first {
                    regionSketch = sketch
                    regionProfile = 0
                    if process.arguments.contains("--show-sketch-world-extrude") {
                        beginRegion(.extrude, sketch: sketch, profile: 0)
                    }
                }
                camera = Camera()
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-hidden-edges") {
            hiddenEdges = true
            visibleEdges = false
            surfaceStyle = .matte
        }
        if process.arguments.contains("--show-free") {
            do {
                committed = try await session.sample()
                draft = nil
                lastStableDraft = nil
                camera = Camera()
                if process.arguments.contains("--show-pull"),
                   let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) {
                    pullFace(ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 8), finished: true)
                }
                if process.arguments.contains("--show-library") { showLibrary = true }
                if process.arguments.contains("--show-projects") { showProjects = true }
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-workspace") {
            await uiFlowSelfCheck(UUID())
            failure = nil
            edit = nil
            preview = nil
            draft = nil
            lastStableDraft = nil
            camera = Camera()
            showLibrary = process.arguments.contains("--show-library")
            return
        }
        if process.arguments.contains("--verify-ui-flow") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await uiFlowSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-general-modeling") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await generalModelingSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-step-import") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await stepImportSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-crash-resume") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await recoveryResumeSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-undo-depth") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await undoDepthSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-frame-rate") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await frameRateSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-startup-probe") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await startupProbeSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-memory") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await memoryProbeSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-soak") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await soakSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-frame-rate-large") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await frameRateLargeSelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-input-latency") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await inputLatencySelfCheck(run)
            return
        }
        if process.arguments.contains("--verify-interop") {
            let env = process.environment
            let reportName = env["RAD3D_INTEROP_REPORT"] ?? "interop-report.txt"
            let report = reportName.hasPrefix("/") ? reportName : FileManager.default
                .temporaryDirectory.appendingPathComponent(reportName).path
            let text: String
            do { text = try InteropCheck.run() }
            catch { text = "FAIL \(error.localizedDescription)" }
            try? text.write(toFile: report, atomically: true, encoding: .utf8)
            return
        }
        if process.arguments.contains("--show-edges") { selection.kind = .edge }
        guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
        free = true; draft = nil; lastStableDraft = nil
        if process.arguments.contains("--verify-file-delivery") {
            let result = FileManager.default.temporaryDirectory
                .appendingPathComponent("file-delivery-\(run.uuidString).txt")
            do { try await session.verifyFileDelivery().write(to: result, atomically: true, encoding: .utf8) }
            catch { try? "FAIL \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8) }
            return
        }
        if process.arguments.contains("--verify-reopen") {
            let result = FileManager.default.temporaryDirectory.appendingPathComponent("reopen-\(run.uuidString).txt")
            do {
                guard let sample = projects.first(where: { $0.lastPathComponent == "自由建模验证.rad3d" }) else { throw CocoaError(.fileNoSuchFile) }
                let model = PlateSession()
                guard let copy = recoveries.first else { throw CocoaError(.fileNoSuchFile) }
                let (recovered,_) = try await model.load(copy)
                guard abs(recovered.volume-23482.407105255374)<1e-5 else { throw CocoaError(.fileReadCorruptFile) }
                guard let saved = projects.first(where: { $0.lastPathComponent == "推拉验证.rad3d" }) else {
                    throw CocoaError(.fileNoSuchFile)
                }
                let (tall,_) = try await model.load(saved)
                guard let feature = tall.items.last, feature.operation == .pushPull else { throw CocoaError(.fileReadCorruptFile) }
                let shorter = try await model.apply(ModelEdit(op:.update,face:feature.feature,amount:-1),revision:tall.revision)
                guard abs(shorter.volume-23482.407105255374*5/6)<1e-5 else { throw CocoaError(.coderInvalidValue) }
                let (snapshot,_) = try await model.load(sample)
                guard snapshot.items.count == 7, abs(snapshot.volume-23482.407105255374)<1e-5,
                      let last = snapshot.items.last else { throw CocoaError(.fileReadCorruptFile) }
                let changed = try await model.apply(ModelEdit(op:.update,face:last.feature,amount:2),revision:snapshot.revision)
                let resized = try await model.apply(ModelEdit(op:.diameter,face:2,amount:12),revision:changed.revision)
                let undone = try await model.apply(ModelEdit(op:.undo),revision:resized.revision)
                guard abs(undone.volume-changed.volume)<1e-5,
                      abs(changed.volume-resized.volume-66*Double.pi)<1e-5,
                      changed.volume > snapshot.volume else { throw CocoaError(.coderInvalidValue) }
                guard let project = projects.first(where: { $0.lastPathComponent == "安装板验证.rad3d" }) else { throw CocoaError(.fileNoSuchFile) }
                let (state, values) = try await session.load(project)
                guard state.stage == 3, abs(state.volume-23482.407105255374)<1e-5 else {
                    throw CocoaError(.fileReadCorruptFile)
                }
                file = project
                diskRevision = state.revision
                committed = state
                recipes = values
                inputs = []
                camera = Camera()
                for format in ["step", "stl"] {
                    let tmp = try await session.export("安装板验证", format: format)
                    try FileManager.default.moveItem(at: tmp, to: project.deletingPathExtension().appendingPathExtension(format))
                }
                try "PASS reopen STEP STL".write(to: result, atomically: true, encoding: .utf8)
            } catch {
                try? "FAIL \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8)
            }
            return
        }
        guard process.arguments.contains("--verify-kernel") else { return }
        let report: String
        do {
            busy = true
            defer { busy = false }
            for (index, values) in recipes.enumerated() {
                let cmd = PlateCommand(action: index+1, revision: UInt64(index),
                                       values: values.compactMap { Double($0) })
                let result = try await session.run(cmd, preview: false)
                if index == 2 {
                    committed = result
                    inputs = []
                    camera = Camera()
                }
            }
            report = try await session.verifyKernel()
        } catch { report = "FAIL \(error.localizedDescription)" }
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("kernel-\(run.uuidString).txt")
        do { try report.write(to: url, atomically: true, encoding: .utf8) }
        catch { failure = error.localizedDescription }
#endif
    }
}
#endif
