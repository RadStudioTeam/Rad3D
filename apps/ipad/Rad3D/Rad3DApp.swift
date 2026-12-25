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
        let preference = AppThemePreference.parse(UserDefaults.standard.string(forKey: "appTheme"))
        let system: ColorScheme = UITraitCollection.current.userInterfaceStyle == .light ? .light : .dark
        SketchStyle.apply(preference.resolved(system: system))
    }
    var body: some Scene { WindowGroup { ContentView() } }
}

#if !UI_PREVIEW
private struct ExportItem: Identifiable {
    let url: URL
    var id: URL { url }
}


private enum PendingFileAction {
    case exportProject
    case importProject
    case importSTEP
    case newProject
    case openProject(URL)
    case renameProject(URL)
    case trashProject(URL)
}

private enum PendingProjectTransition {
    case open(URL?)
    case trashCurrent
}

private func isUserCancelledError(_ error: Error) -> Bool {
    if (error as? CocoaError)?.code == .userCancelled { return true }
    let ns = error as NSError
    return ns.domain == NSCocoaErrorDomain && ns.code == NSUserCancelledError
}

private func sameFilePath(_ a: URL?, _ b: URL?) -> Bool {
    guard let a, let b else { return false }
    return a.standardizedFileURL.resolvingSymlinksInPath().path
        == b.standardizedFileURL.resolvingSymlinksInPath().path
}

private struct ExportPicker: UIViewControllerRepresentable {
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

private struct PreparedOpen {
    let document: StagedDocument
    let session: PlateSession
    let state: PlateState
    let values: [[String]]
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

    private func snapshot(_ next: Rad3DCoreBridge, lightweight: Bool = false) throws -> PlateState {
        let sketches = try sketchSnapshots(next)
        if lightweight {
            return PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                              sketches: sketches)
        }
        let items = try next.items().map(ModelItem.init)
        let visible = items.contains { $0.feature == 0 && $0.amount != 0 }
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
                // Through cut ignores the extrusion extent and uses `reverse` for
                // direction, but the C entry point still rejects a zero extent.
                // CutDepth uses |amount| as depth along -normal (`reverse` toggles
                // direction), so an explicit .cut removes depth |amount| into the
                // target along -normal and never double-negates signed drags.
                let formAmount = edit.op == .through && abs(edit.amount) < 1e-7 ? 1.0 : edit.amount
                let formReverse = edit.op == .cut ? false : edit.amount < 0
                next = try core.formSketch(NSInteger(edit.sketchId), contour:edit.contour, operation: NSInteger(operation),
                                           form: edit.op == .revolve ? 1 : 0, amount: formAmount,
                                           reverse: formReverse, body: NSInteger(edit.body),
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
        try Task.checkCancellation()
        let state = try snapshot(next, lightweight: previewOnly)
        try Task.checkCancellation()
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
        let isVerifyRun = process.arguments.contains { $0.hasPrefix("--verify-") }
        if isVerifyRun, let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) {
            let testsFolder = folder.appendingPathComponent(".tests")
            folder = testsFolder.appendingPathComponent(run.uuidString)
            cleanStaleTestDirectoriesOnce(in: testsFolder, keeping: run)
        }
#endif
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private static var cleanedTestsOnce = false

    private func cleanStaleTestDirectoriesOnce(in testsFolder: URL, keeping current: UUID) {
        guard !Self.cleanedTestsOnce else { return }
        Self.cleanedTestsOnce = true
        let fm = FileManager.default
        guard let entries = try? fm.contentsOfDirectory(
            at: testsFolder, includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey]) else { return }
        let cutoff = Date().addingTimeInterval(-24 * 3600)
        for entry in entries {
            guard let values = try? entry.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey]),
                  values.isDirectory == true, values.isSymbolicLink != true,
                  let id = UUID(uuidString: entry.lastPathComponent), id != current,
                  let modified = values.contentModificationDate, modified < cutoff else { continue }
            try? fm.removeItem(at: entry)
        }
    }

    func projectDirectoryURL() throws -> URL { try directory() }
    func recoveryDirectoryURL() throws -> URL { try recoveryDirectory() }
#endif

    private var recovery: (url:URL, revision:UInt64)?
    private func recoveryDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".recovery")
        try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true)
        return folder
    }
    func historyStats() -> (steps: Int, bytes: UInt64) {
        (core.historySteps, core.historyBytes)
    }

    private func isPlainFile(_ url: URL) -> Bool {
        guard let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else { return false }
        return values.isDirectory == false && values.isSymbolicLink != true
    }

    /// Removes orphan `.rad3d.bak` companions only inside `.recovery`. Directories
    /// and symbolic links are never touched.
    private func cleanupRecoveryBackups(in folder: URL) {
        let fm = FileManager.default
        guard let entries = try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil) else { return }
        for entry in entries where entry.lastPathComponent.hasSuffix(".rad3d.bak") {
            if isPlainFile(entry) { try? fm.removeItem(at: entry) }
        }
    }

    private func pruneRecoverySnapshots(keeping current: URL, in folder: URL) throws {
        let list = try snapshots()
        guard list.count > 20 else { return }
        let fm = FileManager.default
        for item in list.dropFirst(20) where item.path != current.path {
            guard isPlainFile(item) else { continue }
            try? fm.removeItem(at: item)
            for suffix in [".bak", ".lock"] {
                let companion = URL(fileURLWithPath: item.path + suffix)
                if isPlainFile(companion) { try? fm.removeItem(at: companion) }
            }
        }
    }

    func currentRevision() -> UInt64 { core.revision() }
    func currentVolume() throws -> Double { try core.volume().doubleValue }
    func canRedoNow() -> Bool { core.canRedo }
    func canUndoNow() -> Bool { core.canUndo }
    func recoverySnapshotRevision() -> UInt64? { recovery?.revision }
    func recoverySnapshotURL() -> URL? { recovery?.url }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private var simulateFullDisk = false
    func failNextCheckpoint() { simulateFullDisk = true }
#endif
    private var checkpointSerial = 0

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func timedCheckpoint() throws -> (start: TimeInterval, end: TimeInterval, files: [URL]) {
        let start = ProcessInfo.processInfo.systemUptime
        let files = try checkpoint("自动保存", force: true)
        return (start, ProcessInfo.processInfo.systemUptime, files)
    }
#endif

    func snapshots() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(
            at: recoveryDirectory(),
            includingPropertiesForKeys: [.contentModificationDateKey, .isDirectoryKey, .isSymbolicLinkKey])
        return files.filter { url in
            guard url.pathExtension == "rad3d", isPlainFile(url) else { return false }
            return true
        }.sorted {
            let a = try? $0.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            let b = try? $1.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            if (a ?? .distantPast) != (b ?? .distantPast) { return (a ?? .distantPast) > (b ?? .distantPast) }
            return $0.lastPathComponent > $1.lastPathComponent
        }
    }

    /// Writes an immutable recovery snapshot without overwriting a manual
    /// project file. Empty documents keep the last non-empty recovery copy.
    /// At most 20 newest snapshots are retained and `.bak` companions are removed
    /// only after a successful save; failed writes leave previous copies intact.
    @discardableResult
    func checkpoint(_ title: String, force: Bool = false) throws -> [URL] {
        let fm = FileManager.default
        let folder = try recoveryDirectory()
        if let previous = recovery, !fm.fileExists(atPath: previous.url.path) { recovery = nil }
        if !force, let previous = recovery, previous.revision == core.revision() {
            cleanupRecoveryBackups(in: folder)
            return try snapshots()
        }
        // A body already proves the document is nonempty. Avoid serializing
        // and decoding all sketches on each solid-model checkpoint.
        if core.bodyCount() == 0, try sketchSnapshots(core).isEmpty {
            cleanupRecoveryBackups(in: folder)
            return try snapshots()
        }
        checkpointSerial &+= 1
        let datePart = Date().formatted(.dateTime.month().day().hour().minute().second())
            .replacingOccurrences(of:"/",with:"-").replacingOccurrences(of:":",with:"-")
        let cleanTitle = title.replacingOccurrences(of: "/", with: "-").replacingOccurrences(of: ":", with: "-")
        let serialText = String(format: "%06d", checkpointSerial)
        let shortID = String(UUID().uuidString.prefix(8))
        let stem = String(cleanTitle.prefix(20)) + " · " + datePart + " " + serialText + "-" + shortID
        let url = folder.appendingPathComponent(stem).appendingPathExtension("rad3d")
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if simulateFullDisk {
            simulateFullDisk = false
            throw CocoaError(.fileWriteOutOfSpace)
        }
#endif
        // New unique path: `files::save` atomically renames a complete temp file
        // into place. Until it returns, `recovery` and all older copies stay valid.
        try core.saveProject(url.path, create: true, revision: 0)
        recovery = (url, core.revision())
        cleanupRecoveryBackups(in: folder)
        try pruneRecoverySnapshots(keeping: url, in: folder)
        return try snapshots()
    }

    func projects() throws -> [URL] {
        try FileManager.default.contentsOfDirectory(at: directory(), includingPropertiesForKeys: nil,
                                                   options: .skipsHiddenFiles)
            .filter { $0.pathExtension == "rad3d" && !$0.hasDirectoryPath }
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
            throw FileIssue.message(.invalidName)
        }
        return stem
    }

    func save(_ name: String, diskRevision: UInt64?) throws -> URL {
        let stem = try validatedProjectStem(name)
        let url = try directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        return try save(to: url, diskRevision: diskRevision)
    }

    func save(to url: URL, diskRevision: UInt64?) throws -> URL {
        guard url.pathExtension.lowercased() == "rad3d" else {
            throw NSError(domain: "Rad3D", code: 3, userInfo: [NSLocalizedDescriptionKey: "工程文件扩展名须为 .rad3d"])
        }
        if diskRevision == nil && FileManager.default.fileExists(atPath: url.path) {
            throw FileIssue.message(.duplicateName)
        }
        try core.saveProject(url.path, create: diskRevision == nil, revision: diskRevision ?? 0)
        return url
    }

    private func projectStem(_ raw: String) -> String {
        let invalid = CharacterSet.controlCharacters.union(CharacterSet(charactersIn: "/\\:*?\"<>|"))
        var stem = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            .components(separatedBy: invalid).filter { !$0.isEmpty }.joined(separator: "-")
        stem = stem.trimmingCharacters(in: CharacterSet(charactersIn: "."))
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

    // Called only after the candidate session has decoded this exact snapshot.
    func publishProject(_ document: StagedDocument) throws -> URL {
        guard document.mode == .project else { throw FileIssue.message(.projectType) }
        let base = projectStem(document.url.deletingPathExtension().lastPathComponent)
        let folder = try directory()
        var index = 1
        while true {
            let stem = index == 1 ? base : "\(base)-\(index)"
            let destination = folder.appendingPathComponent(stem).appendingPathExtension("rad3d")
            do {
                // Both paths are private to this app; never replace a sibling.
                try FileManager.default.moveItem(at: document.url, to: destination)
                return destination
            } catch CocoaError.fileWriteFileExists {
                index += 1
            }
        }
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func importProject(from source: URL) throws -> URL {
        let staged = try StagedDocument.read(source, expected: .project)
        _ = try Rad3DCoreBridge().openProject(staged.url.path)
        return try publishProject(staged)
    }
#endif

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
            throw FileIssue.message(.duplicateName)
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
        let relations: [SketchConstraint] = [
            SketchConstraint(id: 0, kind: .horizontal, contour: 0, edge: 0),
            SketchConstraint(id: 0, kind: .horizontal, contour: 0, edge: 2),
            SketchConstraint(id: 0, kind: .vertical, contour: 0, edge: 1),
            SketchConstraint(id: 0, kind: .vertical, contour: 0, edge: 3),
            SketchConstraint(id: 0, kind: .length, contour: 0, edge: 0, value: 30),
            SketchConstraint(id: 0, kind: .length, contour: 0, edge: 1, value: 20),
        ]
        var fullyState = undone
        for item in relations {
            fullyState = try await probe.applySketch(.addConstraint(snapshot.id, item), baseRevision: fullyState.revision)
        }
        guard let fully = fullyState.sketches.first(where: { $0.id == snapshot.id }),
              fully.remainingDof == 2, fully.overConstrained == false, fully.analysisFailed != true,
              fully.definitionState == .fullyDefined else {
            await probe.discard()
            return false
        }
        var synthetic = snapshot
        synthetic.remainingDof = 1
        synthetic.overConstrained = false
        synthetic.analysisFailed = nil
        guard synthetic.definitionState == .underDefined else { await probe.discard(); return false }
        synthetic.remainingDof = 2
        guard synthetic.definitionState == .fullyDefined else { await probe.discard(); return false }
        synthetic.remainingDof = nil
        guard synthetic.definitionState == .underDefined else { await probe.discard(); return false }
        synthetic.remainingDof = 2
        synthetic.overConstrained = true
        guard synthetic.definitionState == .error else { await probe.discard(); return false }
        synthetic.overConstrained = false
        synthetic.analysisFailed = true
        guard synthetic.definitionState == .error else { await probe.discard(); return false }
        await probe.discard()
        return true
    }

    /// Appearance contract: stored light/dark prefs stay, unknown values follow
    /// the system, both palettes meet contrast targets, and switching appearance
    /// does not rebuild geometry. Colour application is checked separately from
    /// screenshots.
    private func appearanceFailure() -> String? {
        if AppThemePreference.parse(nil) != .system { return "nil preference" }
        if AppThemePreference.parse("light") != .light { return "light preference" }
        if AppThemePreference.parse("dark") != .dark { return "dark preference" }
        if AppThemePreference.parse("sepia") != .system { return "unknown preference" }
        if AppThemePreference.system.preferredColorScheme != nil { return "system override" }
        if AppThemePreference.light.resolved(system: .dark) != .light { return "manual light" }
        if AppThemePreference.dark.resolved(system: .light) != .dark { return "manual dark" }
        if AppThemePreference.system.resolved(system: .light) != .light { return "follow system" }
        if let contrast = SketchStyle.contrastFailure() { return contrast }
        let previous = SketchStyle.appearance
        defer { SketchStyle.apply(previous) }
        guard SketchStyle.apply(.light) else { return "apply light" }
        let (lr, _, _, _) = SketchStyle.rgb(SketchStyle.Surface.canvas)
        guard SketchStyle.apply(.dark) else { return "apply dark" }
        let (dr, _, _, _) = SketchStyle.rgb(SketchStyle.Surface.canvas)
        if lr <= 0.9 { return "light canvas \(lr)" }
        if dr >= 0.2 { return "dark canvas \(dr)" }
        if SketchStyle.apply(.unspecified) { return "accepted unspecified" }
        if SketchStyle.appearance != .dark { return "fallback appearance" }
        return nil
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
        if let reason = appearanceFailure() { return "FAIL appearance " + reason }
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
            let tracker = PencilArcTracker()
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
            let tracker = PencilArcTracker()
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
        let (importedState, _) = try await PlateSession().load(imported)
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

        let previousBytes = try Data(contentsOf: recovery)
        let afterUndo = try await trial.run(PlateCommand(action:4, revision:done.revision, values:[]), preview:false)
        await trial.failNextCheckpoint()
        do {
            _ = try await trial.checkpoint("交付恢复")
            return "FAIL delivery disk full reported success"
        } catch CocoaError.fileWriteOutOfSpace { }
        guard try Data(contentsOf:recovery) == previousBytes else { return "FAIL delivery lost recovery" }
        let retriedList = try await trial.checkpoint("交付恢复")
        guard let retriedURL = retriedList.first else { return "FAIL delivery retry snapshot missing" }
        let (retried, _) = try await PlateSession().load(retriedURL)
        guard retried.stage == afterUndo.stage, abs(retried.volume-afterUndo.volume) < 1e-5 else {
            return "FAIL delivery retry"
        }
        _ = try await trial.run(PlateCommand(action:5, revision:afterUndo.revision, values:[]), preview:false)
        _ = try await trial.checkpoint("交付恢复")

        // Export artifacts are non-empty; reopen/export validation remains in verifyKernel.
        let step = try await trial.export("交付验收", format: "step")
        let stl = try await trial.export("交付验收", format: "stl")
        let stepBytes = (try? Data(contentsOf: step))?.count ?? 0
        let stlBytes = (try? Data(contentsOf: stl))?.count ?? 0
        guard fm.fileExists(atPath: step.path), fm.fileExists(atPath: stl.path),
              stepBytes > 0, stlBytes > 0 else {
            return "FAIL delivery export artifacts"
        }
        let betaSuffix: String
        do {
            betaSuffix = try await verifyBetaSaveAndProjects()
        } catch {
            return "FAIL fileDelivery betaSave/Projects100: " + error.localizedDescription
        }
        return "PASS fileDelivery export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 deleteTrash=1 emptyTrash=1 invalid=1 overwrite=1 stale=1 readonly=1 fullDiskRetry=1 recovery=1 step=1 stl=1 " + betaSuffix
    }

    /// Session-level integration checks for IPAD-005/006/014. Uses independent
    /// PlateSession instances and only touches this run's isolated `.tests/<id>`.
    private func verifyBetaSaveAndProjects() async throws -> String {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.BetaSave", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        let fm = FileManager.default
        let projDir = try directory()
        let recDir = try recoveryDirectory()
        let priorRecovery = Set(((try? snapshots()) ?? []).map(\.path))
        var trackedFiles = [URL]()
        var failDirs = [URL]()
        defer {
            for url in trackedFiles {
                try? fm.removeItem(at: url)
                try? fm.removeItem(at: URL(fileURLWithPath: url.path + ".bak"))
                try? fm.removeItem(at: URL(fileURLWithPath: url.path + ".lock"))
            }
            if let entries = try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil) {
                for entry in entries {
                    guard entry.pathExtension == "rad3d" || entry.lastPathComponent.hasSuffix(".rad3d.bak") ||
                          entry.lastPathComponent.hasSuffix(".rad3d.lock") else { continue }
                    let basePath: String
                    if entry.pathExtension == "rad3d" { basePath = entry.path }
                    else if entry.lastPathComponent.hasSuffix(".rad3d.bak") { basePath = String(entry.path.dropLast(4)) }
                    else { basePath = String(entry.path.dropLast(5)) }
                    if !priorRecovery.contains(basePath) { try? fm.removeItem(at: entry) }
                }
            }
            for dir in failDirs {
                try? fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: dir.path)
                try? fm.removeItem(at: dir)
            }
        }

        // 1. Sketch-only project with a normal contour and a construction contour.
        var sketch = Draft()
        sketch.name = "仅草图恢复"
        let outer = [SketchUV(u: 0, v: 0), SketchUV(u: 30, v: 0), SketchUV(u: 30, v: 20), SketchUV(u: 0, v: 20), SketchUV(u: 0, v: 0)]
        for (a, b) in zip(outer, outer.dropFirst()) { sketch.addSegment(from: a, to: b, through: nil) }
        sketch.addCircle(center: SketchUV(u: 60, v: 10), radius: 6)
        guard sketch.profiles.count == 2 else { throw fail("sketch fixture profile count") }
        sketch.profiles[1].construction = true
        let sketchSession = PlateSession()
        let storedSketch = try await sketchSession.applySketch(.put(sketch))
        let sketchFile = try await sketchSession.save("beta-仅草图-\(UUID().uuidString.prefix(6))", diskRevision: nil)
        trackedFiles.append(sketchFile)
        let (loadedSketch, _) = try await PlateSession().load(sketchFile)
        guard loadedSketch.bodies.isEmpty, loadedSketch.sketches.count == storedSketch.sketches.count,
              loadedSketch.sketches.count == 1,
              let aProfiles = loadedSketch.sketches.first?.profiles, aProfiles.count == 2,
              aProfiles[0].isConstruction == false, aProfiles[1].isConstruction == true,
              aProfiles[0].chain.count == sketch.profiles[0].chain.count else {
            throw fail("sketch-only construction/profile roundtrip")
        }
        for index in 0..<aProfiles[0].vertexCount {
            let p0 = storedSketch.sketches[0].profiles[0].vertex(index)
            let p1 = aProfiles[0].vertex(index)
            guard abs(p0.u - p1.u) < 1e-6, abs(p0.v - p1.v) < 1e-6 else { throw fail("sketch vertex drift") }
        }
        guard let loadedID = loadedSketch.sketches.first?.id else { throw fail("loaded sketch id") }
        let editSession = PlateSession()
        let (editBase, _) = try await editSession.load(sketchFile)
        let continued = try await editSession.apply(
            ModelEdit(op: .extrude, sketchId: loadedID, contour: 0, amount: 5),
            revision: editBase.revision)
        guard abs(continued.volume - 30 * 20 * 5) < 1e-4 else { throw fail("loaded sketch cannot form") }

        // 2. Real C++ write failure against read-only directory preserves old file bytes; retry succeeds.
        let failDir = projDir.appendingPathComponent("beta-ro-" + UUID().uuidString)
        try fm.createDirectory(at: failDir, withIntermediateDirectories: false)
        failDirs.append(failDir)
        let pFile = failDir.appendingPathComponent("P.rad3d")
        trackedFiles.append(pFile)
        let sa = PlateSession()
        let stateA = try await sa.apply(ModelEdit(op: .extrude, amount: 5, data: [0, 0, 20, 20]), revision: 0)
        _ = try await sa.save(to: pFile, diskRevision: nil)
        let bytesA = try Data(contentsOf: pFile)
        let vA = stateA.volume
        guard let featureID = stateA.items.first(where: { $0.operation == .extrude })?.feature else {
            throw fail("extrude feature id missing")
        }
        let stateB = try await sa.apply(ModelEdit(op: .update, face: featureID, amount: 12), revision: stateA.revision)
        let vB = stateB.volume
        guard abs(vB - vA) > 1, stateB.revision != stateA.revision else { throw fail("state B did not change") }
        try fm.setAttributes([.posixPermissions: 0o555], ofItemAtPath: failDir.path)
        var writeFailed = false
        do { _ = try await sa.save(to: pFile, diskRevision: stateA.revision) }
        catch { writeFailed = true }
        try fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: failDir.path)
        guard writeFailed else { throw fail("read-only directory save unexpectedly succeeded") }
        guard try Data(contentsOf: pFile) == bytesA else { throw fail("failed save modified old file bytes") }
        let (stillA, _) = try await PlateSession().load(pFile)
        guard abs(stillA.volume - vA) < 1e-5 else { throw fail("old file geometry changed after failed save") }
        _ = try await sa.save(to: pFile, diskRevision: stateA.revision)
        let bytesB = try Data(contentsOf: pFile)
        let (loadedB, _) = try await PlateSession().load(pFile)
        guard abs(loadedB.volume - vB) < 1e-5 else { throw fail("retry save did not persist vB") }
        // Fresh session (not reopened) for further edits so undo stack stays meaningful.
        let live = PlateSession()
        let live0 = try await live.apply(ModelEdit(op: .extrude, amount: 5, data: [0, 0, 20, 20]), revision: 0)
        guard let liveFeature = live0.items.first(where: { $0.operation == .extrude })?.feature else {
            throw fail("live feature missing")
        }

        // 3. Auto-save fault injection, failure preservation and forced retry bypassing short circuit.
        _ = try await live.checkpoint("beta-cp")
        guard let cp0URL = await live.recoverySnapshotURL() else {
            throw fail("initial checkpoint missing")
        }
        var cursor = live0
        let c1 = try await live.apply(ModelEdit(op: .update, face: liveFeature, amount: 7), revision: cursor.revision)
        cursor = c1
        let beforeFailedCP = try Data(contentsOf: cp0URL)
        await live.failNextCheckpoint()
        var cpThrew = false
        do { _ = try await live.checkpoint("beta-cp") } catch { cpThrew = true }
        guard cpThrew else { throw fail("injected checkpoint did not throw") }
        guard try Data(contentsOf: cp0URL) == beforeFailedCP else { throw fail("failed checkpoint altered previous copy") }
        guard let retryList = try? await live.checkpoint("beta-cp", force: true),
              let retryURL = retryList.first else { throw fail("checkpoint retry failed") }
        let (fromRetry, _) = try await PlateSession().load(retryURL)
        guard abs(fromRetry.volume - cursor.volume) < 1e-5 else { throw fail("checkpoint retry volume mismatch") }
        guard let forceList = try? await live.checkpoint("beta-cp", force: true),
              let forceURL = forceList.first, forceURL.path != retryURL.path else {
            throw fail("forced checkpoint did not bypass same-revision short circuit")
        }
        guard try Data(contentsOf: pFile) == bytesB else { throw fail("recovery writes touched manual file P") }

        // 4. Bounded 20, orphan .bak cleanup, symlink/dir safety and empty-document preservation.
        try Data("orphan".utf8).write(to: recDir.appendingPathComponent("orphan.rad3d.bak"))
        let decoyDir = recDir.appendingPathComponent("decoy-\(UUID().uuidString.prefix(6)).rad3d")
        try fm.createDirectory(at: decoyDir, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: decoyDir) }
        for i in 0..<24 {
            let next = try await live.apply(
                ModelEdit(op: .update, face: liveFeature, amount: 14.0 + Double(i) * 0.25), revision: cursor.revision)
            cursor = next
            _ = try await live.checkpoint("beta-bounded")
        }
        let bounded = try await live.snapshots()
        let remainingBak = (try fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil)).filter {
            $0.lastPathComponent.hasSuffix(".rad3d.bak") && isPlainFile($0)
        }
        guard bounded.count <= 20, bounded.count >= 20, remainingBak.isEmpty,
              fm.fileExists(atPath: decoyDir.path),
              bounded.allSatisfy({ fm.fileExists(atPath: $0.path) && $0.path != decoyDir.path }) else {
            throw fail("bounded retention or bak cleanup failed: count=\(bounded.count) bak=\(remainingBak.count)")
        }

        let se = PlateSession()
        var oneSketch = Draft()
        oneSketch.name = "空文档保留测试"
        oneSketch.addCircle(center: SketchUV(u: 0, v: 0), radius: 7)
        let seState = try await se.applySketch(.put(oneSketch))
        guard !seState.sketches.isEmpty else { throw fail("se sketch missing") }
        _ = try await se.checkpoint("beta-se-nonempty")
        guard let seURL = await se.recoverySnapshotURL() else { throw fail("se recovery url nil") }
        let undoneToEmpty = try await se.apply(ModelEdit(op: .undo), revision: seState.revision)
        guard undoneToEmpty.sketches.isEmpty, undoneToEmpty.bodies.isEmpty else { throw fail("se not empty after undo") }
        _ = try await se.checkpoint("beta-se-empty")
        guard fm.fileExists(atPath: seURL.path) else { throw fail("empty checkpoint deleted last good recovery") }
        let (seLoaded, _) = try await PlateSession().load(seURL)
        guard seLoaded.sketches == seState.sketches else { throw fail("retained non-empty recovery changed") }

        // 5. Undo boundaries: failed operation & preview add 0 steps, valid commit adds exactly 1.
        let sh = PlateSession()
        let h0 = try await sh.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 30, 30]), revision: 0)
        let steps0 = await sh.historyStats().steps
        guard let edgeMetric = h0.mesh?.metrics.first(where: { $0.kind == 1 && $0.body == UInt32(h0.bodies.first?.body ?? 1) }) else {
            throw fail("edge metric missing")
        }
        let bad = ModelEdit(op: .fillet, body: Int32(edgeMetric.body), amount: 100, data: [Double(edgeMetric.element)])
        var rejectedBad = false
        do { _ = try await sh.apply(bad, revision: h0.revision) } catch { rejectedBad = true }
        guard rejectedBad else { throw fail("oversize fillet 100 was accepted") }
        let stepsAfterBad = await sh.historyStats().steps
        guard stepsAfterBad == steps0, abs(try await sh.currentVolume() - h0.volume) < 1e-6 else {
            throw fail("failed operation changed history or volume")
        }
        guard let topFace = h0.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else { throw fail("top face") }
        let good = ModelEdit(op: .pushPull, body: Int32(topFace.body), face: Int32(topFace.element), amount: 2)
        _ = try await sh.apply(good, revision: h0.revision, preview: true)
        let stepsAfterPreview = await sh.historyStats().steps
        guard stepsAfterPreview == steps0, abs(try await sh.currentVolume() - h0.volume) < 1e-6 else {
            throw fail("preview wrote formal history")
        }
        await sh.discard()
        let committedGood = try await sh.apply(good, revision: h0.revision)
        let stepsAfterGood = await sh.historyStats().steps
        guard stepsAfterGood == steps0 + 1, committedGood.volume > h0.volume else { throw fail("valid commit undo step != 1") }

        // 6. 100 projects management: list, metadata, copy/rename collision, trash/restore, permanent delete guard.
        let beforeProjects = try await PlateSession().projects()
        let beforeProjectPaths = Set(beforeProjects.map { $0.standardizedFileURL.resolvingSymlinksInPath().path })
        let trashBefore = try await live.trashedProjects()
        guard trashBefore.isEmpty else { throw fail("trash not empty before 100-project test") }
        let maker = PlateSession()
        _ = try await maker.apply(ModelEdit(op: .extrude, data: [0, 0, 8, 8]), revision: 0)
        let longChinese = String(repeating: "长名称工程", count: 12)
        var created: [URL] = []
        let createStart = Date()
        for i in 0..<100 {
            let stem = i % 10 == 0 ? "\(longChinese)-\(i)-\(runStamp())" : "工程-\(i)-\(runStamp())"
            let url = projDir.appendingPathComponent(stem).appendingPathExtension("rad3d")
            _ = try await maker.save(to: url, diskRevision: nil)
            created.append(url)
            trackedFiles.append(url)
        }
        let createMs = Date().timeIntervalSince(createStart) * 1000
        guard createMs < 20_000 else { throw fail("100 project creation exceeded 20s: \(createMs)") }
        let listStart = Date()
        let listed = try await live.projects()
        let listMs = Date().timeIntervalSince(listStart) * 1000
        guard listed.count == beforeProjects.count + 100,
              created.allSatisfy({ url in listed.contains(where: { sameFilePath($0, url) }) }) else {
            throw fail("100 project list mismatch: \(listed.count) vs \(beforeProjects.count + 100)")
        }
        for url in created {
            let values = try url.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey])
            guard (values.fileSize ?? 0) > 0, values.contentModificationDate != nil else {
                throw fail("100 project metadata missing")
            }
        }
        let sample = created[1]
        let sampleBytes = try Data(contentsOf: sample)
        let copy1 = try await live.copyProject(sample)
        trackedFiles.append(copy1)
        let copy2 = try await live.copyProject(sample)
        trackedFiles.append(copy2)
        guard copy1.path != copy2.path, copy1.path != sample.path, copy2.path != sample.path,
              try Data(contentsOf: copy1) == sampleBytes, try Data(contentsOf: copy2) == sampleBytes else {
            throw fail("copy collision protection failed")
        }
        var renameBlocked = false
        do { _ = try await live.renameProject(copy2, to: sample.deletingPathExtension().lastPathComponent) }
        catch { renameBlocked = true }
        guard renameBlocked, fm.fileExists(atPath: copy2.path), try Data(contentsOf: copy1) == sampleBytes else {
            throw fail("rename collision overwrote target")
        }
        let renamed = try await live.renameProject(copy2, to: "改名验证-\(UUID().uuidString.prefix(8))")
        trackedFiles.append(renamed)
        guard !fm.fileExists(atPath: copy2.path), fm.fileExists(atPath: renamed.path),
              try Data(contentsOf: renamed) == sampleBytes else { throw fail("rename move failed") }
        var nonTrashDeleteBlocked = false
        do { try await live.permanentlyDeleteTrash(sample) } catch { nonTrashDeleteBlocked = true }
        guard nonTrashDeleteBlocked, fm.fileExists(atPath: sample.path) else { throw fail("non-trash permanent delete guard failed") }
        let trashedSample = try await live.moveProjectToTrash(sample)
        let trashedBytes = try Data(contentsOf: trashedSample)
        guard trashedBytes == sampleBytes, !fm.fileExists(atPath: sample.path) else { throw fail("move to trash failed") }
        let restoredSample = try await live.restoreProject(trashedSample)
        guard !fm.fileExists(atPath: trashedSample.path), sameFilePath(restoredSample, sample),
              try Data(contentsOf: restoredSample) == sampleBytes else { throw fail("restore bytes or path mismatch") }
        // Over-180-byte stems are normalized by projectStem on trash; verify
        // byte-exact recovery and non-collision without demanding original stem.
        let longSample = created[0]
        let longSampleBytes = try Data(contentsOf: longSample)
        let longTrashed = try await live.moveProjectToTrash(longSample)
        guard !fm.fileExists(atPath: longSample.path), try Data(contentsOf: longTrashed) == longSampleBytes else {
            throw fail("long-name move to trash lost bytes")
        }
        let longRestored = try await live.restoreProject(longTrashed)
        guard !fm.fileExists(atPath: longTrashed.path), fm.fileExists(atPath: longRestored.path),
              longRestored.pathExtension.lowercased() == "rad3d",
              try Data(contentsOf: longRestored) == longSampleBytes else {
            throw fail("long-name restore lost bytes")
        }
        let deleteCopy = try await live.copyProject(sample)
        let deleteTrashed = try await live.moveProjectToTrash(deleteCopy)
        try await live.permanentlyDeleteTrash(deleteTrashed)
        guard !fm.fileExists(atPath: deleteTrashed.path) else { throw fail("permanent trash delete failed") }
        let emptyCopy = try await live.copyProject(sample)
        trackedFiles.append(emptyCopy)
        let emptyTrashed = try await live.moveProjectToTrash(emptyCopy)
        try await live.emptyTrash()
        guard (try await live.trashedProjects()).isEmpty, !fm.fileExists(atPath: emptyTrashed.path) else {
            throw fail("emptyTrash failed")
        }
        // Remove the 100 files now and confirm the list returns to baseline.
        for url in [copy1, renamed, longRestored] where fm.fileExists(atPath: url.path) { try? fm.removeItem(at: url) }
        for url in created where fm.fileExists(atPath: url.path) { try fm.removeItem(at: url) }
        let afterCleanupList = try await live.projects()
        guard Set(afterCleanupList.map { $0.standardizedFileURL.resolvingSymlinksInPath().path }) == beforeProjectPaths,
              (try await live.trashedProjects()).isEmpty else {
            throw fail("beta project cleanup left extra projects or trash entries")
        }

        return "betaSave=1 betaSketchReopen=1 betaRetry=1 recoveryBounded=1 bakClean=1 recoveryKeepEmpty=1 historyBoundary=1 betaProjects100=1 projects100Count=100 projects100Ms=\(Int(createMs)) projects100ListMs=\(String(format: "%.1f", listMs))"
    }

    private func runStamp() -> String { String(UUID().uuidString.prefix(8)) }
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
    @State private var saving = false
    @State private var previewTask: Task<Void, Never>?
    @State private var previewGeneration: UInt64 = 0
    @State private var previewedEdit: ModelEdit?
    @FocusState private var field: Int?
    @State private var file: URL?
    @State private var diskRevision: UInt64?
    @State private var savedBaseline: PlateState?
    @State private var recoveryRevision: UInt64?
    @State private var recoveryFailed = false
    @State private var lastSaveFailed = false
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
    @State private var pendingTransition: PendingProjectTransition?
    @State private var pendingFileAction: PendingFileAction?
    @State private var exporting: ExportItem?
    @State private var startupReady = false
    @State private var queuedDocument: URL?
    @State private var openingSource: URL?
    @State private var incoming: PreparedOpen?
    @State private var fileDiagnostic: String?
    @State private var showingFileDiagnostic = false
    @State private var importingFile = false
    @State private var importMode: ImportMode = .project
    @State private var stepImportNotice = false
    @State private var message = ""
    @State private var free = true
    @State private var draft: Draft?
    @State private var lastStableDraft: Draft?
    @State private var pendingStroke: Draft?
    @State private var strokeDrainerRunning = false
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
        var positiveOnly = false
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
    @State private var showOpenSourceLicenses = false
    @State private var showConstraintList = false
    @State private var dimensionPrompt = false
    @State private var pendingDimension: DimensionPrompt?
    @State private var dimensionText = ""
    @State private var movingSketch: Draft?
    @State private var dimensionPreview: SketchSnapshot?
    @State private var dimensionPreviewedKey: String?
    @State private var dimensionError: String?
    @State private var renamePrompt = false
    @State private var renameTarget: Int32?
    @State private var renameText = ""
    @AppStorage("leftHand") private var leftHand = false
    @AppStorage("appTheme") private var appTheme = AppThemePreference.system.rawValue
    @Environment(\.colorScheme) private var systemColorScheme

    private var themePreference: AppThemePreference { AppThemePreference.parse(appTheme) }
    private var preferredScheme: ColorScheme? { themePreference.preferredColorScheme }
    private var resolvedAppearance: UIUserInterfaceStyle { themePreference.resolved(system: systemColorScheme) }

    @discardableResult
    private func syncAppearance() -> Bool {
        SketchStyle.apply(resolvedAppearance)
    }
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
        guard free, !busy, draft == nil, edit == nil, !sketchPlaneMode else { return [] }
        // Loft/sweep explicitly select two visible sketch profiles; ordinary 3D
        // work only exposes the sketch just exited as a region candidate.
        if pairMode { return committed.sketches.filter { $0.visible } }
        guard pendingEdgeTool == nil, !selection.multiple, let candidate = regionSketchID else {
            return []
        }
        return committed.sketches.filter { $0.visible && $0.id == candidate }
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
    private var title: String { file?.deletingPathExtension().lastPathComponent ?? FileText.untitled.text }
    private var empty: Bool { committed.bodies.isEmpty && committed.sketches.isEmpty }
    private var hasBody: Bool { !committed.bodies.isEmpty }
    private var visibleBodies: [ModelItem] { committed.bodies.filter { $0.amount != 0 } }

    private func sameDocumentContent(_ a: PlateState, _ b: PlateState) -> Bool {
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

    private var hasUnpersistedDraft: Bool {
        if pendingStroke != nil { return true }
        guard let d = draft, !d.profiles.isEmpty else { return false }
        if d.id == 0 { return true }
        if let stable = lastStableDraft, d.profiles != stable.profiles { return true }
        return false
    }

    /// Content-based unsaved state: undoing back to the last saved geometry is
    /// clean even though `Document::undo` advances `revision`.
    private var dirty: Bool {
        if hasUnpersistedDraft { return true }
        if file == nil { return !empty }
        if let savedBaseline { return !sameDocumentContent(committed, savedBaseline) }
        return committed.revision != (diskRevision ?? 0)
    }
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

    private func performFile(allowPreview: Bool = false, savingOperation: Bool = false,
                             _ work: @escaping @MainActor () async throws -> Void) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        if !allowPreview && (preview != nil || pairPreview != nil || edit != nil) {
            message = FileText.finishEdit.text
            return
        }
        field = nil
        busy = true
        if savingOperation { saving = true }
        fileDiagnostic = nil
        failure = nil
        Task { @MainActor in
            defer {
                busy = false
                if savingOperation { saving = false }
            }
            do { try await work() }
            catch {
                message = ""
                failure = FileIssue.describe(error)
                if case FileIssue.diagnostic(_, let cause) = error {
                    fileDiagnostic = cause.localizedDescription
                } else if !(error is FileIssue) {
                    fileDiagnostic = error.localizedDescription
                }
            }
        }
    }

    private func checkpoint(force: Bool = false) async {
        do {
            let list = try await session.checkpoint(title, force: force)
            recoveries = list
            recoveryRevision = await session.recoverySnapshotRevision()
            recoveryFailed = false
        } catch {
            recoveryFailed = true
            message = ""
        }
    }

    private func retryCheckpoint() {
        guard !saving else { return }
        Task { @MainActor in await checkpoint(force: true) }
    }

    private func save(_ filename: String, updating: Bool) {
        performFile(allowPreview: true, savingOperation: true) {
            try await saveCurrent(filename, updating: updating)
        }
    }

    private func saveCurrent(_ filename: String, updating: Bool) async throws {
        do {
            let startState = committed
            let startRevision = await session.currentRevision()
            message = FileText.saving.text
            let url: URL
            if updating, let file, let diskRevision {
                url = try await session.save(to: file, diskRevision: diskRevision)
            } else {
                url = try await session.save(filename, diskRevision: nil)
            }
            let latestRevision = await session.currentRevision()
            // Update disk association only after the atomic write succeeded.
            // `savedBaseline` records exactly what was written so later commits
            // (if any happened concurrently) still show as unsaved.
            file = url
            savedBaseline = startState
            diskRevision = startState.revision
            recoveryFailed = false
            lastSaveFailed = false
            let unchangedDuringSave = latestRevision == startState.revision &&
                startRevision == startState.revision && committed.revision == startState.revision
            message = unchangedDuringSave ? "" : FileText.changed.text
            if !projects.contains(where: { sameFilePath($0, url) }) { projects.insert(url, at: 0) }
        } catch {
            lastSaveFailed = true
            throw error
        }
    }

    private func loadProject(_ url: URL?) async throws {
        if strokeDrainerRunning {
            pendingStroke = nil
            let deadline = Date().addingTimeInterval(3)
            while strokeDrainerRunning && Date() < deadline {
                try await Task.sleep(nanoseconds: 20_000_000)
            }
        }
        let state: PlateState
        let values: [[String]]
        if let url {
            (state, values) = try await session.load(url)
        } else {
            session = PlateSession()
            state = PlateState()
            values = [["80","50","6"],["40","25","10"],["3"]]
        }
        adoptProject(state, values: values, url: url)
    }

    private func adoptProject(_ state: PlateState, values: [[String]], url: URL?) {
        committed = state
        resetTransientEditingState()
        draft = nil
        lastStableDraft = nil
        target = 0
        free = true
        // New projects open in the blank 3D world (grid/axes), not in an
        // implicit XY sketch. Start a sketch from the left Sketch menu.
        let recovering = url?.deletingLastPathComponent().lastPathComponent == ".recovery"
        file = recovering ? nil : url
        diskRevision = file == nil ? nil : state.revision
        savedBaseline = file == nil ? nil : state
        recoveryRevision = recovering ? state.revision : nil
        recoveryFailed = false
        lastSaveFailed = false
        recipes = values
        inputs = state.stage < 3 ? values[state.stage] : []
        camera = Camera()
        showLibrary = false
        showConstraintList = false
        cancelSketchPlaneEntry()
        // A saved project that contains only sketches should still expose its
        // closed profiles for selection in the 3D world.
        regionSketchID = (url != nil && state.bodies.isEmpty)
            ? state.sketches.last(where: { $0.visible })?.id : nil
        failure = nil
        message = ""
    }

    private func switchProject(_ url: URL?) {
        performFile(allowPreview: true) { try await loadProject(url) }
    }

    private var hasActiveFileEdit: Bool {
        pulling || strokeDrainerRunning || hasUnpersistedDraft || edit != nil || preview != nil ||
        pairMode || pairPreview != nil || profileEdit != nil || pendingDimension != nil ||
        movingSketch != nil || shapeField != nil || numericShapePrompt || modelNumber != nil
    }

    private var fileDialogPresented: Bool {
        showProjects || showLibrary || showOpenSourceLicenses || showingFileDiagnostic || naming || discardWarning ||
        importingFile || exporting != nil || stepImportNotice || projectRenamePrompt ||
        projectTrashPrompt || renamePrompt
    }

    /// At most one system request can wait for startup or a running operation.
    private func receiveDocument(_ source: URL, picker: ImportMode? = nil) {
        if queuedDocument == source || openingSource == source { return }
        guard queuedDocument == nil, openingSource == nil, pendingTransition == nil else {
            message = FileText.busy.text
            return
        }
        if picker == nil && (!startupReady || busy || saving) {
            queuedDocument = source
            return
        }
        guard !busy, !saving, !fileDialogPresented else {
            message = FileText.busy.text
            return
        }
        guard !hasActiveFileEdit else {
            message = FileText.finishEdit.text
            return
        }
        openingSource = source
        performFile {
            defer { if incoming == nil { openingSource = nil } }
            message = FileText.opening.text
            let staged: StagedDocument
            do {
                staged = try await Task.detached(priority: .userInitiated) {
                    try StagedDocument.read(source, expected: picker)
                }.value
            } catch {
                if isUserCancelledError(error) { message = ""; return }
                if error is FileIssue || (error as? CocoaError)?.code == .fileWriteOutOfSpace { throw error }
                throw FileIssue.diagnostic(.unreadable, error)
            }
            defer { if incoming == nil { staged.removeCopy() } }
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            if picker == .step {
                try await appendStep(staged.url)
                return
            }
            let candidate = PlateSession()
            let state: PlateState
            let values: [[String]]
            do {
                switch staged.mode {
                case .project:
                    (state, values) = try await candidate.load(staged.url)
                case .step:
                    state = try await candidate.importStep(from: staged.url)
                    values = [["80","50","6"],["40","25","10"],["3"]]
                }
            } catch { throw FileIssue.diagnostic(.invalidData, error) }
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            let prepared = PreparedOpen(document: staged, session: candidate, state: state, values: values)
            if dirty {
                incoming = prepared
                name = title
                message = ""
                discardWarning = true
            } else {
                try await installDocument(prepared)
            }
        }
    }

    private func drainDocument() {
        guard startupReady, !busy, !saving, let source = queuedDocument else { return }
        queuedDocument = nil
        receiveDocument(source)
    }

    private func cancelIncoming() {
        incoming?.document.removeCopy()
        incoming = nil
        openingSource = nil
    }

    private func continueIncoming(saveFirst: Bool) {
        guard let prepared = incoming else { return }
        incoming = nil
        performFile(savingOperation: saveFirst) {
            defer {
                prepared.document.removeCopy()
                openingSource = nil
            }
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            if saveFirst {
                try await saveCurrent(file == nil ? name : title, updating: file != nil)
                guard !dirty else { throw FileIssue.message(.changed) }
            }
            try await installDocument(prepared)
        }
    }

    private func installDocument(_ prepared: PreparedOpen) async throws {
        // The staged bytes have already produced a complete snapshot. No throwing
        // load or directory refresh is left after publishing the private copy.
        let local: URL?
        if prepared.document.mode == .project {
            local = try await prepared.session.publishProject(prepared.document)
        } else {
            local = nil
        }
        session = prepared.session
        adoptProject(prepared.state, values: prepared.values, url: local)
        if let local {
            projects.insert(local, at: 0)
            message = FileText.opened.format(local.lastPathComponent)
        } else {
            target = committed.bodies.last?.body ?? 0
            message = FileText.stepOpened.text
            await checkpoint(force: true)
        }
    }

    private func appendStep(_ url: URL) async throws {
        let before = committed.bodies.count
        let state: PlateState
        do { state = try await session.importStep(from: url) }
        catch { throw FileIssue.diagnostic(.invalidData, error) }
        committed = state
        resetTransientEditingState()
        draft = nil
        lastStableDraft = nil
        target = state.bodies.last?.body ?? 0
        free = true
        showLibrary = false
        showConstraintList = false
        failure = nil
        message = FileText.added.format(max(0, state.bodies.count - before), state.bodies.count)
        await checkpoint(force: true)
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
            message = FileText.copied.format(copy.lastPathComponent)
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
            message = FileText.renamed.format(renamed.lastPathComponent)
        }
    }

    private func beginTrashProject(_ url: URL) {
        if sameFilePath(file, url) && (dirty || edit != nil || preview != nil || pendingStroke != nil) {
            projectTrashTarget = url
            pendingTransition = .trashCurrent
            discardWarning = true
            return
        }
        projectTrashTarget = url
        projectTrashPrompt = true
    }

    private func commitTrashProject(discardCurrent: Bool = false) {
        guard let target = projectTrashTarget else { projectTrashPrompt = false; return }
        projectTrashPrompt = false
        projectTrashTarget = nil
        let wasCurrent = sameFilePath(file, target)
        if wasCurrent && dirty && !discardCurrent {
            failure = FileText.trashDirty.text
            return
        }
        performFile(allowPreview: discardCurrent) {
            _ = try await session.moveProjectToTrash(target)
            if wasCurrent { try await loadProject(nil) }
            try await refreshProjectLists()
            message = wasCurrent ? FileText.trashedCurrent.text : FileText.trashed.text
        }
    }

    private func restoreProject(_ url: URL) {
        performFile {
            let restored = try await session.restoreProject(url)
            try await refreshProjectLists()
            message = FileText.restored.format(restored.lastPathComponent)
        }
    }

    private func requestSwitch(_ url: URL?) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        if strokeDrainerRunning {
            message = FileText.strokeBusy.text
            return
        }
        if dirty || edit != nil || preview != nil || pairMode || pendingStroke != nil {
            destination = url
            pendingTransition = .open(url)
            discardWarning = true
        } else {
            switchProject(url)
        }
    }

    private func closeProjectsAnd(_ action: PendingFileAction) {
        if showProjects {
            pendingFileAction = action
            showProjects = false
        } else {
            executePendingFileAction(action)
        }
    }

    /// Called by `.sheet(onDismiss:)`, i.e. after dismissal has completed, so no
    /// blind sleep is needed and pickers/alerts cannot be covered by the sheet.
    private func drainPendingFileAction() {
        guard let action = pendingFileAction else { return }
        pendingFileAction = nil
        executePendingFileAction(action)
    }

    private func executePendingFileAction(_ action: PendingFileAction) {
        switch action {
        case .exportProject: exportProjectToFiles()
        case .importProject: importMode = .project; importingFile = true
        case .importSTEP: stepImportNotice = true
        case .newProject: requestSwitch(nil)
        case .openProject(let url): requestSwitch(url)
        case .renameProject(let url): beginRenameProject(url)
        case .trashProject(let url): beginTrashProject(url)
        }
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
                    Section(FileText.currentProject.text) {
                        VStack(alignment: .leading, spacing: 3) {
                            Text(file.deletingPathExtension().lastPathComponent).font(.headline)
                            Text(projectModified(file)).font(.caption).foregroundStyle(.secondary)
                        }
                    }
                }
                if let failure { Text(failure).foregroundStyle(.red) }
                Section(FileText.savedProjects.text) {
                    if projects.isEmpty {
                        Text(FileText.noProjects.text).foregroundStyle(.secondary)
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
                                    Text(FileText.current.text).font(.caption).foregroundStyle(.secondary)
                                }
                                Button(FileText.open.text) { closeProjectsAnd(.openProject(url)) }
                                    .buttonStyle(.borderedProminent)
                                Menu(FileText.more.text) {
                                    Button(FileText.duplicate.text) { copyProject(url) }.disabled(busy || saving)
                                    Button(FileText.renameMenu.text) { closeProjectsAnd(.renameProject(url)) }
                                    Button(FileText.moveTrash.text, role: .destructive) { closeProjectsAnd(.trashProject(url)) }
                                }
                            }
                        }
                    }
                }
                if !recoveries.isEmpty {
                    Section(FileText.recovery.text) {
                        ForEach(recoveries, id: \.self) { url in
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.subheadline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button(FileText.recover.text) { closeProjectsAnd(.openProject(url)) }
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
                                Button(FileText.restore.text) { restoreProject(url) }
                                Menu(FileText.more.text) {
                                    Button(FileText.deleteMenu.text, role: .destructive) {
                                        projectDeleteTarget = url
                                        projectDeletePrompt = true
                                    }
                                }
                            }
                        }
                    } header: {
                        HStack {
                            Text(FileText.trash.text)
                            Spacer()
                            Button(FileText.emptyMenu.text, role: .destructive) { projectEmptyTrashPrompt = true }
                                .font(.caption)
                        }
                    }
                }
                Section(FileText.more.text) {
                    Button(FileText.importProject.text) {
                        closeProjectsAnd(.importProject)
                    }
                    Button(FileText.saveFiles.text) {
                        closeProjectsAnd(.exportProject)
                    }.disabled(empty || busy || saving)
                }
            }
            .navigationTitle(FileText.manage.text)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(FileText.close.text) { showProjects = false }
                }
                ToolbarItem(placement: .primaryAction) {
                    Button(FileText.newProject.text) { closeProjectsAnd(.newProject) }
                }
            }
            .disabled(busy || saving)
            .overlay { if busy || saving { ProgressView() } }
            .task {
                do { try await refreshProjectLists() }
                catch { failure = FileIssue.describe(error) }
            }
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
    }

    private func prepareFileExport(message preparing: String,
                                   make: @escaping @MainActor () async throws -> URL) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        field = nil
        busy = true
        failure = nil
        message = preparing
        Task { @MainActor in
            do {
                let url = try await make()
                // Present on the root view only after `busy` has been released.
                busy = false
                exporting = ExportItem(url: url)
                message = FileText.chooseDestination.text
            } catch {
                busy = false
                message = ""
                failure = FileIssue.describe(error)
            }
        }
    }

    private func exportProjectToFiles() {
        guard edit == nil, preview == nil, pairPreview == nil else {
            message = FileText.finishEdit.text
            return
        }
        prepareFileExport(message: FileText.prepareCopy.text) {
            try await session.exportProjectCopy(named: title)
        }
    }

    private func exportModelToFiles(format: String) {
        prepareFileExport(message: FileText.preparing.format(format.uppercased())) {
            try await session.export(title, format: format)
        }
    }

    private func cleanupTemporaryExport(_ sourceURL: URL) {
        let fm = FileManager.default
        let tempRoot = fm.temporaryDirectory.standardizedFileURL.resolvingSymlinksInPath().path
        let folder = sourceURL.deletingLastPathComponent()
        let folderPath = folder.standardizedFileURL.resolvingSymlinksInPath().path
        guard folderPath != tempRoot,
              folder.deletingLastPathComponent().standardizedFileURL.resolvingSymlinksInPath().path == tempRoot else { return }
        try? fm.removeItem(at: folder)
    }

    private func verifyExportedDestination(_ url: URL, ext: String) async -> Bool {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isDirectoryKey, .fileSizeKey]),
              values.isDirectory == false, (values.fileSize ?? 0) > 0,
              let data = try? Data(contentsOf: url, options: [.mappedIfSafe]), !data.isEmpty else { return false }
        do {
            if ext == "rad3d" {
                _ = try Rad3DCoreBridge().openProject(url.path)
                return true
            }
            if ext == "step" {
                let state = try await PlateSession().importStep(from: url)
                return !state.bodies.isEmpty && state.volume > 0
            }
            if ext == "stl" {
                let state = try await PlateSession().importSTL(from: url)
                return !state.bodies.isEmpty
            }
            return false
        } catch {
            return false
        }
    }

    private func finishExportToFiles(item: ExportItem, result: Result<[URL], Error>) async {
        let ext = item.url.pathExtension.lowercased()
        switch result {
        case .success(let urls):
            guard !urls.isEmpty else {
                cleanupTemporaryExport(item.url)
                message = ""
                return
            }
            var verified = false
            for url in urls {
                if await verifyExportedDestination(url, ext: ext) {
                    verified = true
                    break
                }
            }
            cleanupTemporaryExport(item.url)
            if verified {
                failure = nil
                // Export writes a standalone copy; live file association and
                // unsaved state against the app-local file are unchanged.
                message = ext == "rad3d" ? FileText.savedFiles.text : FileText.exported.text
            } else {
                message = ""
                failure = FileText.unverified.text
            }
        case .failure(let error):
            cleanupTemporaryExport(item.url)
            message = ""
            if !isUserCancelledError(error) {
                failure = FileIssue.describe(error)
            }
        }
    }

    private func fileImporterResult(_ result: Result<[URL], Error>) {
        switch result {
        case .success(let urls):
            importingFile = false
            if let url = urls.first { receiveDocument(url, picker: importMode) }
        case .failure(let error):
            if !isUserCancelledError(error) { failure = FileIssue.describe(error) }
        }
    }

    private var fileMenu: some View {
        Menu {
            if fileDiagnostic != nil, failure != nil {
                Button(FileText.details.text) { showingFileDiagnostic = true }
            }
            Button(FileText.newProject.text) { requestSwitch(nil) }.disabled(busy || saving)
            if !recoveries.isEmpty {
                Menu(FileText.recoveryMenu.text) {
                    ForEach(recoveries, id: \.self) { url in
                        Button(url.deletingPathExtension().lastPathComponent) { requestSwitch(url) }
                    }
                }.disabled(busy || saving)
            }
            Button(FileText.manageMenu.text) { showProjects = true }.disabled(busy || saving)
            if !trashedProjects.isEmpty {
                Menu(FileText.trash.text) {
                    ForEach(trashedProjects, id: \.self) { url in
                        Button(FileText.restoreName.format(url.deletingPathExtension().lastPathComponent)) {
                            restoreProject(url)
                        }
                    }
                }.disabled(busy || saving)
            }
            Divider()
            Button(FileText.save.text) {
                if file == nil { name = title; naming = true }
                else { save(title, updating: true) }
            }.disabled(busy || saving || empty || (file != nil && !dirty))
            Button(FileText.saveAs.text) { name = FileText.copyName.format(title); naming = true }.disabled(busy || saving || empty)
            if recoveryFailed {
                Button(FileText.retry.text) { retryCheckpoint() }.disabled(saving)
            }
            Button(FileText.saveFiles.text) { exportProjectToFiles() }.disabled(busy || saving || empty)
            Button(FileText.importProject.text) { importMode = .project; importingFile = true }.disabled(busy || saving)
            Button(FileText.importStep.text) { stepImportNotice = true }.disabled(busy || saving)
            Divider()
            ForEach(["step","stl"], id: \.self) { format in
                Button(format == "step" ? FileText.exportStep.text : FileText.exportSTL.text) {
                    exportModelToFiles(format: format)
                }.disabled(busy || saving || empty || !hasBody)
            }
        } label: { Label(FileText.menu.text, systemImage: "folder") }
        .accessibilityIdentifier("file.menu")
        .disabled(pulling || busy || saving || preview != nil || edit != nil)
    }

    private var shown: PlateState { preview ?? pairPreview ?? committed }

    private func isInlineDistanceOp(_ op: Operation) -> Bool {
        [.extrude, .cut, .join, .pushPull, .through].contains(op)
    }

    private func syncSelectionToEdit(_ sel: Selection) {
        guard let cmd = edit, !busy, !saving, !pointMove else { return }
        guard !(cmd.op == .align && cmd.data.isEmpty) else { return }
        var updated = cmd
        if (cmd.op == .fillet || cmd.op == .chamfer) && sel.kind == .edge {
            let sameBody = sel.ids.filter { $0.x == UInt32(cmd.body) }
            guard sameBody.count == sel.ids.count else {
                failure = "圆角和倒角只能选择同一实体的边"
                return
            }
            updated.data = sameBody.map { Double($0.y) }.sorted()
        } else if (cmd.op == .shell || cmd.op == .offsetFaces) && sel.kind == .face {
            let sameBody = sel.ids.filter { $0.x == UInt32(cmd.body) }
            guard !sameBody.isEmpty, sameBody.count == sel.ids.count else { return }
            updated.data = sameBody.map { Double($0.y) }.sorted()
            if cmd.op == .offsetFaces { updated.face = Int32(sameBody[0].y) }
        } else if cmd.op == .rotateEdge && sel.kind == .edge && sel.ids.count == 1 {
            guard let edge = sel.ids.first else { return }
            updated.body = Int32(edge.x)
            updated.data = [Double(edge.y)]
        } else {
            return
        }
        edit = updated
    }

    /// Cancels any in-flight model preview and starts a generation-tagged job.
    /// Results are applied only if generation, full command, formal session
    /// revision and UI revision all still match when the job finishes.
    private func updateModelPreview(_ command: ModelEdit?) {
        previewTask?.cancel()
        previewTask = nil
        previewGeneration &+= 1
        let generation = previewGeneration
        preview = nil
        previewedEdit = nil
        validatedSolid = nil
        let zeroDisallowed = command.map { isInlineDistanceOp($0.op) && $0.op != .through && $0.amount == 0 } ?? false
        guard let command, !(command.op == .align && command.data.isEmpty), !busy, !saving,
              !(command.op == .move && command.vector == .zero), !zeroDisallowed else { return }
        let baseRevision = committed.revision
        previewTask = Task { @MainActor in
            defer { if generation == previewGeneration { previewTask = nil } }
            do {
                let result = try await session.apply(command, revision: baseRevision, preview: true)
                let formalRevision = await session.currentRevision()
                guard !Task.isCancelled, generation == previewGeneration, !busy, !saving,
                      edit == command, committed.revision == baseRevision, formalRevision == baseRevision else { return }
                preview = result
                previewedEdit = command
                if command.op.directSolid { validatedSolid = command }
                failure = nil
            } catch is CancellationError {
                return
            } catch {
                guard !Task.isCancelled, generation == previewGeneration, !busy,
                      edit == command, committed.revision == baseRevision else { return }
                preview = nil
                previewedEdit = nil
                validatedSolid = nil
                failure = error.localizedDescription
            }
        }
    }

    private func cancelEditCommand() {
        // Only the task that acquired busy may release it.
        guard !busy else { return }
        resetModelPreviewState(clearPair: true)
        dimensionPreview = nil
        dimensionPreviewedKey = nil
        profilePreview = nil
        failure = nil
        modelNumber = nil
        selection.multiple = false
        selection.ids = []
        edit = nil
        Task { await session.discard() }
    }

    private func clearSelectionAndResidualModes(clearEdgeTool: Bool = true) {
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
    private func clearCanvasSelectionState() {
        guard !busy else { return }
        if pairMode { clearProfilePairPicks() }
        clearSelectionAndResidualModes(clearEdgeTool: false)
    }

    /// A normal geometry selection leaves the just-exited sketch's region
    /// candidate behind. Blank taps still clear only the selection, so the
    /// region candidate survives until another geometry object is selected.
    private func dismissRegionCandidateForGeometrySelection() {
        guard edit == nil else { return }
        regionSketchID = nil
        regionSketch = nil
        regionPoint = nil
        regionProfile = 0
        selectedRegion = nil
        regionSupport = .zero
    }

    private func clearSketchBlankSelection() {
        guard !busy else { return }
        draft?.picks.removeAll()
        draft?.hint = ""
        selectedRegion = nil
        shapeField = nil
        closeDimension()
        closeProfileEdit()
    }

    private func resetModelPreviewState(clearPair: Bool = true) {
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
    nonisolated(unsafe) private static var dimCloseStack = ""
#endif
    private func resetTransientEditingState() {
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

    private var currentBody: Int32 {
        if let id = selection.ids.last { return Int32(id.x) }
        let visible = committed.bodies.filter { $0.amount != 0 }
        return visible.first(where: { $0.body == target })?.body ?? visible.last?.body ?? 0
    }

    // MARK: Sketch objects and persistence

    private func newSketch(plane: Int32, support: PickID = .zero) {
        guard free, !busy, !saving, !pulling, edit == nil else { return }
        dismissCanvasTools()
        cancelSketchPlaneEntry()
        if pairMode { stopProfilePair(clearFailure: false) }
        splineTool = false
        var fresh = makeDraft(plane: plane, support: support)
        fresh.centerOnSketchOrigin()
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        sketchPlaneMode = false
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
        guard !busy, !saving, !pulling, edit == nil else { return }
        dismissCanvasTools()
        resetModelPreviewState(clearPair: true)
        draft = Draft(snapshot: snapshot, scene: committed.mesh)
        draft?.snap = snapDefault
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

    private func persistStroke(_ proposed: Draft) {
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

    private func commitStroke(_ proposed: Draft) async {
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
            failure = error.localizedDescription
            pendingStroke = nil
            let sameDraft = draft.map {
                $0.id == proposed.id || (proposed.id == 0 && $0.id == 0 && $0.name == proposed.name)
            } ?? false
            if sameDraft, let stable = lastStableDraft { draft = stable }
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
        let fullTitle = target != nil ? "删除草图" : (active?.splinePoint != nil ? "删除样条点" : "删除")
        return railGroup(alignment: .leading) {
            SketchToolRow(title: "删除", systemImage: "trash") {
                if let active, canErase { deleteSketchSelection(active) }
                else if let target { deleteSketch(target) }
            }.disabled(busy || sketchOverlayOpen || (!canErase && target == nil))
                .accessibilityLabel(fullTitle)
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
        failure = nil
    }

    private func convertSelectedSplines(to mode: SketchSplineMode) {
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
        editActiveSketch(command, hint: mode == .fit ? "已切换为拟合样条" : "已切换为控制样条", clearPicks: false)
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
        dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil; failure = nil; dimensionPrompt = true
    }

    private func closeDimension() {
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        Self.dimCloseStack = Thread.callStackSymbols.prefix(7).joined(separator: " < ")
#endif
        dimensionPrompt = false; pendingDimension = nil; dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil
    }

    private func measurePreviewKey(_ text: String? = nil) -> String {
        guard let t = pendingDimension else { return "none" }
        return "\(draft?.id ?? 0)|\(committed.revision)|\(t.contour)|\(t.edge)|\(t.field.rawValue)|\(t.y ? 1 : 0)|\(text ?? dimensionText)"
    }

    private func measurePadRule(for field: MeasureField) -> SketchPadRule {
        switch field {
        case .length, .radius, .arcLength, .sweep: return .positive
        default: return .unrestricted
        }
    }

    private func measureCommand() -> SketchCommand? {
        guard let d = draft, let t = pendingDimension, let e = EdgeMeasurements(d),
              e.pick.contour == t.contour, e.pick.index == t.edge,
              let value = Double(dimensionText), value.isFinite,
              measurePadRule(for: t.field).validate(value) == nil else { return nil }
        return e.command(d,field:t.field,y:t.y,value:value)
    }

    private var measureCanAccept: Bool {
        dimensionError == nil && dimensionPreview != nil && dimensionPreviewedKey == measurePreviewKey()
            && measureCommand() != nil
    }

    private func previewMeasure() async {
        let text = dimensionText
        let key = measurePreviewKey(text)
        let revision = committed.revision
        dimensionPreview = nil; dimensionPreviewedKey = nil; dimensionError = nil
        guard let d = draft, let command = measureCommand() else {
            dimensionError = "请输入有效数值"; return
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
            if nextPreview == nil { dimensionError = "无法生成该尺寸预览" }
        } catch {
            if !Task.isCancelled, dimensionText == text {
                dimensionPreview = nil
                dimensionPreviewedKey = nil
                dimensionError = error.localizedDescription
            }
        }
    }

    private func applyDimension() {
        guard !busy, measureCanAccept else { return }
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

    private static func numberText(_ value: Double) -> String {
        let text = value.formatted(.number.precision(.fractionLength(0...3)))
        return text.replacingOccurrences(of: ",", with: "")
    }

    private func removeConstraint(_ constraint: SketchConstraint) {
        guard let d = draft, !busy, d.id != 0 else { return }
        editActiveSketch(.removeConstraint(d.id, constraint: constraint.id),
                         hint: "已移除约束 #\(constraint.id)", clearPicks: false)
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
                    pendingStroke = nil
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
                selection.multiple = false
                selection.ids = []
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
        dismissCanvasTools()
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
        pendingStroke = nil
        selectedRegion = nil
        regionSketch = nil
        regionSketchID = nil
        regionProfile = 0
        sketchPlaneMode = false
        selection.multiple = false
        selection.ids = []
        dismissCanvasTools()
        failure = nil
    }

    private func shortcut(_ squeeze: Bool) {
        guard !sketchOverlayOpen else { return }
        guard !busy, !pulling, edit == nil else { return }
        if squeeze && free { palette = true }
        else if draft != nil { undoSketch() }
        else { clearSelectionAndResidualModes(clearEdgeTool: false) }
    }

    // MARK: Modeling commands

    private func runModel(_ command: ModelEdit) {
        guard !busy, !saving else { return }
        // Undo/redo/visibility are immediate history/object commands; all other
        // model edits must confirm a matching valid preview of this command.
        let directCommand = command.op == .undo || command.op == .redo || command.op == .visibility
        if !directCommand {
            guard edit == command, modelConfirmEnabled(command) else {
                if failure == nil { failure = "预览尚未就绪或参数无效，请调整后再确认" }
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
        modelIcon(name, active: active)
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
        selection.multiple = false
        selection.ids = []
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
                guard !Task.isCancelled, pairMode, pairPicks == picks, pairCommand == command,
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
                selection.multiple = false
                selection.ids = []
                await checkpoint(force: true)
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
        .overlay(Capsule().stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.capsuleStrokeAlpha),
                                  lineWidth: SketchStyle.FloatingBadge.capsuleStrokeWidth))
        .buttonStyle(.plain)
        .position(anchor)
    }

    private var inlineDistance: Bool {
        guard let edit else { return false }
        return isInlineDistanceOp(edit.op)
    }

    private func changeDistance(_ distance: Double) {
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
        guard currentBody > 0, !busy, !saving else { failure = "请先选择实体"; return }
        clearRegionForPair()
        pendingEdgeTool = op
        selection.kind = .edge
        selection.multiple = true
        selection.ids = []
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
        guard !busy, !saving else { return }
        if draft == nil, op == .fillet || op == .chamfer {
            let bodies = Set(selection.ids.map { $0.x })
            guard selection.kind == .edge, !selection.ids.isEmpty, bodies.count == 1,
                  let bodyValue = bodies.first, bodyValue > 0, UInt32(currentBody) == bodyValue,
                  visibleBodies.contains(where: { $0.body == Int32(bodyValue) }) else {
                failure = selection.kind != .edge || selection.ids.isEmpty
                    ? "请先选择同一实体上的边，再使用" + op.label
                    : "圆角和倒角只能选择同一实体的边"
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
            if op == .fillet || op == .chamfer {
                guard selection.kind == .edge, !selection.ids.isEmpty,
                      Set(selection.ids.map { $0.x }).count == 1,
                      selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else {
                    failure = "圆角和倒角只能选择同一实体的边"
                    return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op == .shell {
                guard selection.kind == .face, !selection.ids.isEmpty,
                      selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else {
                    failure = "请先选择同一实体上的面进行抽壳"; return
                }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op.boolean {
                guard let other = visibleBodies.first(where: { $0.body != cmd.body }) else {
                    failure = "布尔运算至少需要两个可见实体（隐藏实体不参与）"
                    return
                }
                cmd.face = other.body
                cmd.copies = 0
            }
        }
        pendingEdgeTool = nil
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

    private func editFeature(_ item: ModelItem) {
        guard let op = item.operation, !busy, !saving,
              [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op) else { return }
        resetModelPreviewState(clearPair: true)
        showLibrary = false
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
                let baseRevision = committed.revision
                let result = try await session.applySketch(command, previewOnly:true, baseRevision:baseRevision)
                guard !Task.isCancelled, profileEdit == input, committed.revision == baseRevision,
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

    /// Short (<=2 Han characters) rail titles; full names stay in menus and
    /// accessibility labels.
    private func profileRailTitle(_ tool: ProfileTool) -> String {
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

    private func trimToolLimitation(_ tool: ProfileTool, _ active: Draft) -> String? {
        guard tool == .trim else { return nil }
        let contour = active.picks.count == 1 ? active.picks.first?.contour : nil
        return active.trimLimitation(contour: contour)
    }

    private func sketchAction(_ tool:ProfileTool, _ symbol:String, _ active:Draft) -> some View {
        SketchToolRow(title:profileRailTitle(tool),systemImage:symbol,active:profileEdit?.tool == tool) {
            activateSketchTool(ProfileEdit(tool))
        }.disabled(busy || dimensionPrompt || active.id == 0 || active.isEmpty ||
                   (tool != .trim && active.picks.isEmpty) || trimToolLimitation(tool, active) != nil)
            .accessibilityLabel(tool.title)
            .accessibilityHint(trimToolLimitation(tool, active) ?? tool.title)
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

    private func primitiveButton(_ tool: SketchPrimitive, _ title: String, _ icon: String) -> some View {
        SketchToolRow(title:title, systemImage:icon, active:primitive == tool) {
            activatePrimitive(tool)
        }.disabled(busy)
    }

    /// One non-overlapping 44x44 menu label per rule: full-size hit target,
    /// bottom-right secondary-option triangle, no 20x20 transparent overlay.
    @ViewBuilder private func variant<Options: View>(_ title:String, _ icon:String, _ detail:String,
        label:String? = nil, active:Bool, @ViewBuilder options:() -> Options) -> some View {
        Menu {
            options()
        } label: {
            ToolRailItem(title: title, systemImage: icon, active: active, more: true)
        }
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .frame(width: 44, height: 44)
        .contentShape(Rectangle())
        .accessibilityLabel(label ?? title)
        .accessibilityHint(detail)
    }

    @ViewBuilder private func sketchActions(_ active:Draft) -> some View {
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
                label:patternMode.title,
                active:profileEdit?.tool == .linearPattern || profileEdit?.tool == .circularPattern) {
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
        return SketchToolRow(title: on ? "普通" : "构造", systemImage: "square.dashed", active: on) {
            toggleConstruction(active)
        }.disabled(busy || dimensionPrompt || active.id == 0 || targets.isEmpty)
            .accessibilityLabel(on ? "普通线" : "构造线")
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

    private func railHistory(_ active: Draft?) -> some View {
        railGroup(alignment:.leading) {
            SketchToolRow(title:"对象", systemImage:"square.stack.3d.up") {
                dismissCanvasTools()
                showLibrary = true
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

    private var leftRail: some View {
        GeometryReader { geo in
            let compact = showingSketch && draft?.paused == false && geo.size.height < 680
            ScrollView(.vertical, showsIndicators: false) {
                VStack(alignment: .leading, spacing: 6) {
                    if showingSketch, let active = draft {
                        railHistory(active)
                        railGroup(alignment: .leading) {
                            if active.paused {
                                SketchToolRow(title: "继续", systemImage: "pencil.tip", active: true) { resumeSketch() }
                                SketchToolRow(title: "完成", systemImage: "checkmark") { completeSketch() }
                            } else {
                                SketchToolRow(title: "退出", systemImage: "checkmark") { dismissCanvasTools(); exitSketch() }
                            }
                            if active.isEmpty {
                                Menu { sketchPlaneButtons } label: {
                                    ToolRailItem(title: "平面", systemImage: "square.on.square", active: true, more: true)
                                }.accessibilityHint(active.planeLabel).disabled(sketchOverlayOpen)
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
                    } else if free && edit == nil {
                        railHistory(nil)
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
                                if pairMode { stopProfilePair() }
                                if !sketchPlaneMode { hoveredSketchPlane = nil }
                                sketchPlaneMode = true
                                pendingEdgeTool = nil
                                failure = nil
                                message = ""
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
                                    SketchToolRow(title: "圆角", systemImage: ToolIcon.fillet.rawValue) { begin(.fillet) }
                                    SketchToolRow(title: "倒角", systemImage: ToolIcon.chamfer.rawValue) { begin(.chamfer) }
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
        .frame(width: 44)
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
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

    private func railLabel(_ title: String, symbol: String, detail: String = "", active: Bool = false,
                           more: Bool = false) -> some View {
        ToolRailItem(title: title, systemImage: symbol, active: active, more: more)
            .accessibilityHint(detail)
    }

    // Bound SwiftUI metadata depth at the group boundary. Expanding both
    // rails into the canvas type overflows the device stack in Debug builds.
    private func railGroup<Rows: View>(alignment: Alignment = .trailing, @ViewBuilder rows: () -> Rows) -> AnyView {
        AnyView(VStack(spacing:0, content:rows)
            .background(alignment:alignment) {
                RoundedRectangle(cornerRadius:12,style:.continuous)
                    .fill(Color(uiColor: SketchStyle.Chrome.railBackground))
                    .overlay(RoundedRectangle(cornerRadius:12).stroke(Color(uiColor: SketchStyle.Chrome.railStroke),lineWidth:0.8))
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
                railLabel("吸附", symbol: "scope", detail: snap ? "开" : "关", active: snap)
            }
            Button { grid.toggle() } label: {
                railLabel("网格", symbol: "grid", detail: railGridText, active: grid)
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
            } label: { railLabel("视图", symbol: "cube", more: true) }
        }
    }

    private var displaySettings: some View {
        railGroup {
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

    private func relationSettings(_ active: Draft) -> some View {
        railGroup {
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

    private var rightRail: some View {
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
            .frame(width: 44)
            .frame(maxHeight: 640)
        }
        .frame(width: 96, alignment: .trailing)
        .buttonStyle(.plain).menuIndicator(.hidden)
        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
        .disabled(busy)
    }

    // MARK: Edit bar and canvas overlays

    private func pickMateFace(_ hit: PickID) {
        guard var cmd = edit, cmd.op == .align, cmd.face > 0, cmd.data.isEmpty, !busy else { return }
        guard Int32(hit.x) != cmd.body else { failure = "请选择另一个实体的平面"; return }
        failure = nil
        cmd.data = [Double(hit.x),Double(cmd.face),Double(hit.y)]
        edit = cmd
    }

    private func solidBodyAnchor(_ cmd: ModelEdit,_ mesh: SceneMesh) -> CGPoint {
        if let solidBounds { return camera.project(solidBounds.center,mesh:mesh,viewport:canvasSize) }
        let points = mesh.metrics.filter { $0.kind == 0 && $0.body == cmd.body }
        let center = points.isEmpty ? mesh.center :
            points.reduce(SIMD3<Double>.zero) { $0 + SIMD3($1.x,$1.y,$1.z) } / Double(points.count)
        return camera.project(center,mesh:mesh,viewport:canvasSize)
    }

    // MARK: - Canvas floating model and tool controls

    private func modelIcon(_ name: String, active: Bool = false, disabled: Bool = false) -> some View {
        Group {
            if let icon = ToolIcon(rawValue: name) {
                ToolIconView(icon: icon).frame(width: 22, height: 22)
            } else {
                Image(systemName: name)
                    .font(.system(size: SketchStyle.FloatingBadge.iconFontSize, weight: .semibold))
            }
        }
        .foregroundStyle(Color(uiColor: active ? SketchStyle.FloatingBadge.activeForeground : SketchStyle.FloatingBadge.iconForeground))
        .frame(width: SketchStyle.FloatingBadge.iconSize, height: SketchStyle.FloatingBadge.iconSize)
        .background(Color(uiColor: disabled ? SketchStyle.FloatingBadge.disabledBackground : (active ? SketchStyle.FloatingBadge.activeBackground : SketchStyle.FloatingBadge.iconBackground)),
                    in: RoundedRectangle(cornerRadius: SketchStyle.FloatingBadge.cornerRadius))
        .overlay(RoundedRectangle(cornerRadius: SketchStyle.FloatingBadge.cornerRadius)
            .stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.strokeAlpha),
                    lineWidth: SketchStyle.FloatingBadge.strokeWidth))
    }

    private func floatingBarPosition(anchor: CGPoint, width: CGFloat = 320, in size: CGSize) -> CGPoint {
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

    private func modelControlAnchor(_ cmd: ModelEdit, _ mesh: SceneMesh) -> CGPoint {
        if cmd.sketchId != 0 && !cmd.op.directSolid { return distanceAnchor(cmd, mesh: mesh) }
        return moveAxes(mesh)?.center ?? solidBodyAnchor(cmd, mesh)
    }

    private func modelNumberButton(_ title: String, _ unit: String, _ value: Double,
                                   _ key: WritableKeyPath<ModelEdit, Double>? = nil,
                                   positiveOnly: Bool = false) -> some View {
        Button {
            modelBuffer = value.formatted(.number.locale(Locale(identifier: "en_US_POSIX")).grouping(.never).precision(.fractionLength(0...6)))
            modelNumber = ModelNumber(title: title, unit: unit, key: key, positiveOnly: positiveOnly)
        } label: {
            Text(title + " " + value.formatted(.number.grouping(.never).precision(.fractionLength(0...4))) + SketchStyle.canvasSuffix(unit))
                .font(.system(size: SketchStyle.FloatingBadge.labelFontSize, weight: .medium)).monospacedDigit()
                .foregroundStyle(Color(uiColor: SketchStyle.FloatingBadge.iconForeground))
                .padding(.horizontal, 8)
                .frame(minHeight: SketchStyle.FloatingBadge.iconSize)
                .background(Color(uiColor: SketchStyle.FloatingBadge.iconBackground),
                            in: RoundedRectangle(cornerRadius: SketchStyle.FloatingBadge.cornerRadius))
                .overlay(RoundedRectangle(cornerRadius: SketchStyle.FloatingBadge.cornerRadius)
                    .stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.strokeAlpha),
                            lineWidth: SketchStyle.FloatingBadge.strokeWidth))
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
    }

    private func modelControlToggle(_ title: String, _ on: Bool, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: on ? "checkmark.square" : "square")
                Text(title)
            }
        }
    }

    @ViewBuilder private func modelParameterItems(_ cmd: ModelEdit) -> some View {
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

    private func modelParameterMenu(_ cmd: ModelEdit) -> some View {
        Menu {
            modelParameterItems(cmd)
        } label: {
            modelIcon("slider.horizontal.3")
        }
        .accessibilityLabel("参数与选项")
    }

    private func modelConfirmEnabled(_ cmd: ModelEdit) -> Bool {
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

    private func modelFloatingControls(_ cmd: ModelEdit) -> some View {
        let mesh = viewportState.mesh ?? worldMesh
        let pos = floatingBarPosition(anchor: modelControlAnchor(cmd, mesh), width: 360, in: canvasSize)
        let ok = modelConfirmEnabled(cmd)
        return HStack(spacing: 6) {
            Button(action: cancelEditCommand) { modelIcon("xmark") }
                .accessibilityLabel("取消")
            Button { runModel(cmd) } label: { modelIcon("checkmark", active: ok, disabled: !ok) }
                .disabled(!ok || busy)
                .accessibilityLabel("确认")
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
            modelParameterMenu(cmd)
            if !(cmd.op.directSolid && cmd.independent) {
                if [.move, .copy, .array].contains(cmd.op), !(cmd.op == .move && pointMove) {
                    modelNumberButton("ΔX", "mm", cmd.vector.x, \.vector.x)
                } else if cmd.op == .circular {
                    modelNumberButton("数量", "", Double(cmd.copies), nil)
                } else if !cmd.op.boolean && cmd.op != .through && cmd.op != .mirror && cmd.op != .mirrorCopy {
                    let angle = [.rotate, .revolve, .rotateEdge].contains(cmd.op)
                    let unit = cmd.op.directSolid && cmd.op == .scale ? "×" : (angle ? "°" : "mm")
                    modelNumberButton(cmd.op.label, unit, cmd.amount, \.amount)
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
        }
        .buttonStyle(.plain)
        .menuIndicator(.hidden)
        .disabled(busy)
        .position(pos)
    }

    private func modelPadValueNeedsPositive(_ target: ModelNumber, _ command: ModelEdit) -> Bool {
        target.positiveOnly || [.width, .height, .diameter].contains(command.op)
    }

    private func modelPadValueValid(_ target: ModelNumber, _ command: ModelEdit, _ n: Double) -> Bool {
        guard n.isFinite, abs(n) <= 100000 else { return false }
        if target.key == nil { return (2...50).contains(n) && n.rounded() == n }
        return !modelPadValueNeedsPositive(target, command) || n > 0
    }

    private func modelPadRule(_ target: ModelNumber, _ command: ModelEdit) -> SketchPadRule {
        if target.key == nil { return .count(min: 2, max: 50) }
        if modelPadValueNeedsPositive(target, command) { return .positive }
        return .unrestricted
    }

    private func modelCalculator(_ target: ModelNumber, _ command: ModelEdit) -> some View {
        let mesh = viewportState.mesh ?? worldMesh
        let anchor = modelControlAnchor(command, mesh)
        let n = Double(modelBuffer) ?? .nan
        let valid = modelPadValueValid(target, command, n)
        let ready = valid && failure == nil && preview != nil && previewedEdit == command
        return DimensionPad(title: target.title, unit: target.unit, text: $modelBuffer,
                            error: valid ? nil : (target.key == nil ? "数量须为 2 至 50 的整数" : (modelPadValueNeedsPositive(target, command) ? "数值须大于 0" : "请输入有效数值")),
                            cancel: { modelNumber = nil },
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

    private func splitPlane(_ cmd: ModelEdit, _ center: SIMD3<Double>, _ half: SIMD3<Double>, _ mesh: SceneMesh) -> some View {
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

    private func setExtrusionType(_ op: Operation) {
        guard edit != nil, !busy else { return }
        modelNumber = nil
        setRegionOp(op)
    }

    @ViewBuilder private func sketchPlaneToolControls() -> some View {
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
            } label: {
                modelIcon("xmark")
            }
            .buttonStyle(.plain)
            .accessibilityLabel("取消草图平面选择")
            .position(pos)
        }
    }

    @ViewBuilder private func edgeToolControls() -> some View {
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
            let screen = camera.project(anchorWorld, mesh: mesh, viewport: canvasSize)
            let pos = floatingBarPosition(anchor: CGPoint(x: screen.x, y: screen.y - 12), width: 160, in: canvasSize)
            let ready = selection.kind == .edge && !selection.ids.isEmpty &&
                Set(selection.ids.map { $0.x }).count == 1 && currentBody > 0 && !busy
            HStack(spacing: 6) {
                Button { clearSelectionAndResidualModes(clearEdgeTool: true) } label: { modelIcon("xmark") }
                    .accessibilityLabel("取消" + pending.label + "工具")
                Menu {
                    Button("圆角") { pendingEdgeTool = .fillet }
                    Button("倒角") { pendingEdgeTool = .chamfer }
                } label: {
                    modelIcon(pending == .fillet ? ToolIcon.fillet.rawValue : ToolIcon.chamfer.rawValue, active: true)
                }
                .accessibilityLabel("切换圆角/倒角")
                Button { begin(pending) } label: { modelIcon("checkmark", active: ready, disabled: !ready) }
                    .disabled(!ready)
                    .accessibilityLabel("确认" + pending.label)
            }
            .buttonStyle(.plain)
            .menuIndicator(.hidden)
            .position(pos)
        }
    }

    @ViewBuilder private func splineModeControls(_ active: Draft) -> some View {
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
        if free && selection.kind == .face && !selection.multiple && edit == nil && !pulling,
           viewportState.mesh != nil {
            return "用笔拖动平面推拉 · 正视时向上拉伸、向下切除"
        }
        if free, draft == nil, edit == nil, viewportState.mesh == nil {
            return empty ? "空白世界 · 点「草图」选择基准面绘制（Pencil 绘图，手指导航）" : "实体已隐藏 · 在「对象」中显示实体"
        }
        return nil
    }

    private var saveStatus: String {
        if saving { return FileText.saving.text }
        if recoveryFailed { return FileText.autoFailed.text }
        if empty && !hasUnpersistedDraft { return "" }
        if file != nil && !dirty && !lastSaveFailed { return FileText.saved.text }
        if let recoveryRevision, recoveryRevision == committed.revision, !empty {
            return FileText.autoSaved.text
        }
        return FileText.unsaved.text
    }

    private var versionDisplay: String {
        let info = Bundle.main.infoDictionary
        let short = info?["CFBundleShortVersionString"] as? String ?? "0.0.1"
        let build = info?["CFBundleVersion"] as? String ?? "1"
        return "Rad3D Beta \(short) (\(build))"
    }

    /// Target identity of a ModelEdit, excluding numeric values edited by the
    /// calculator so live parameter previews never close the open pad.
    private func modelEditTargetKey(_ e: ModelEdit?) -> String? {
        guard let e else { return nil }
        let dataKey = e.data.map { String(format: "%.4f", $0) }.joined(separator: ",")
        return [String(e.op.rawValue), String(e.body), String(e.face), String(e.plane),
                String(e.profile), String(e.axis), String(e.sketchId), String(e.contour),
                String(e.sketchIdB), String(e.profileA), String(e.profileB),
                e.tilted ? "1" : "0", e.independent ? "1" : "0", dataKey].joined(separator: "|")
    }

    private var headerDetail: String {
        if !free && !shown.dimensions.isEmpty { return shown.dimensions }
        if let active = draft, edit == nil {
            return FileText.plane.format(active.name, active.planeLabel)
        }
        if committed.bodies.isEmpty && committed.sketches.isEmpty { return FileText.blank.text }
        let bodyCount = committed.bodies.filter { $0.amount != 0 }.count
        return FileText.summary.format(bodyCount, committed.sketches.count)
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
                        Button("清空") { clearSelectionAndResidualModes(clearEdgeTool: true) }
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
                            Button("设为当前") { selection.multiple = false; selection.ids = []; target = item.body }
                                .buttonStyle(.bordered).controlSize(.small)
                            Button { runModel(ModelEdit(op: .visibility, body: item.body)) } label: {
                                Image(systemName: item.amount == 0 ? "eye.slash" : "eye")
                            }.buttonStyle(.borderless)
                                .accessibilityLabel(item.amount == 0 ? "显示实体" : "隐藏实体")
                                .accessibilityValue("实体 \(item.body)")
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
        .onAppear { syncAppearance() }
        .onChange(of: appTheme) { _ in syncAppearance() }
        .onChange(of: systemColorScheme) { _ in syncAppearance() }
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
        resetModelPreviewState(clearPair: false)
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
                         cancel:{ numericShapePrompt = false },
                         accept:{
                guard valid else { return }
                if numericCircle || enteringHeight { insertNumericShape() }
                else { enteringHeight = true }
            }, canAccept:valid, rule:.positive).id(enteringHeight).position(DimensionPad.position(origin,in:geo.size))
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
                    draft?.picks.removeAll()
                    clearSelectionAndResidualModes(clearEdgeTool: true)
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

    private func constraintConflictSummary(_ active: Draft) -> String {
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

    private func constraintViolationIDs(_ active: Draft) -> Set<Int32> {
        Set((active.violated ?? []).compactMap { Int32(exactly: $0) })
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

    // Split the canvas into type-erased layers. A single ZStack of the sketch
    // pad, viewport, rails and floating editors overflows the device Debug stack
    // while instantiating ContentView.canvas.
    private var canvas: some View {
        canvasRoot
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

    private var canvasRoot: some View {
        ZStack {
            AnyView(canvasPrimary)
            AnyView(canvasRails)
            AnyView(canvasEditors)
        }
    }

    private var canvasPrimary: some View {
        ZStack {
            if let active = draft, edit == nil {
                let binding = Binding<Draft>(get: { draft ?? active }, set: { if draft != nil { draft = $0 } })
                SketchPad(draft: binding, selectedRegion: $selectedRegion, shortcut: shortcut, onStroke: persistStroke,
                          onDimensionTap: dimensionTapped, preview:profileEdit != nil ? profilePreview : dimensionPreview, moving:$movingSketch,
                          onMove:{ editActiveSketch($0,hint:"几何已更新",clearPicks:false) },
                          editing:dimensionPrompt,revision:committed.revision,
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
                          }, primitive: primitive, projectionEdges: projectionEdges, showGrid: grid, splineMode: splineTool, splineKind: splineModeKind, onSplineStroke: splineStroke,
                          onSolverMovePreview: { source, command in
                              Rad3DCoreBridge.solveSketchPreviewIsolated(source, command: command)
                          })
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
        }
    }

    private var canvasRails: some View {
        ZStack {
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
                    .padding(.horizontal, 104)
            } else if edit != nil && !canvasToolsOpen {
                AnyView(rightRail)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: leftHand ? .topLeading : .topTrailing)
                    .padding(8)
                selectionToolsCard
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                    .padding(.top, 8)
                    .padding(.horizontal, 104)
            }
        }
    }

    private var canvasEditors: some View {
        ZStack {
            if numericShapePrompt, let active = draft {
                shapePad(active).disabled(busy)
            } else if canvasToolsOpen {
                canvasTooltip
                    .background(.regularMaterial, in:RoundedRectangle(cornerRadius:16))
                    .disabled(busy)
                    .frame(maxWidth:.infinity, maxHeight:.infinity, alignment:leftHand ? .topLeading : .topTrailing)
                    .padding(.horizontal,showingSketch && canvasSize.width > 540 ? 60 : 12)
                    .padding(.vertical,12)
            } else if let input = profileEdit, let active = draft {
                profilePanel(input, active).id(input.tool.rawValue + String(input.pattern?.id ?? -1))
            }
            if let active = draft, edit == nil, profileEdit == nil, !canvasToolsOpen { measureOverlay(movingSketch ?? active) }
            if inlineDistance, let cmd = edit {
                ExtrusionDimension(anchor: distanceAnchor(cmd, mesh: committed.mesh ?? worldMesh),
                    size: canvasSize, amount: cmd.amount,
                    removing: cmd.op == .cut || cmd.op == .through || (cmd.op == .pushPull && cmd.amount < 0),
                    error: failure, change: changeDistance,
                    accept: { if let edit, modelConfirmEnabled(edit) { runModel(edit) } },
                    cancel: cancelEditCommand,
                    selectType: cmd.sketchId != 0 ? setExtrusionType : nil,
                    allowTargetOps: currentBody > 0,
                    allowZeroAmount: cmd.op == .through)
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
            if let cmd = edit, !inlineDistance {
                if let modelNumber {
                    modelCalculator(modelNumber, cmd)
                } else {
                    modelFloatingControls(cmd)
                }
            }
            if edit == nil {
                sketchPlaneToolControls()
                edgeToolControls()
                if let active = draft, !active.paused, !pairMode, profileEdit == nil, !canvasToolsOpen,
                   !sketchPlaneMode, !active.selectedSplineEdges.isEmpty {
                    splineModeControls(active)
                }
            }
        }
    }

    @ViewBuilder private var selectionToolsCard: some View {
        if !showingSketch, edit == nil, let scene = viewportState.mesh {
            selectionTools(scene)
        }
    }

    var body: some View {
        let _ = syncAppearance()
        AnyView(workspaceRoot)
        .preferredColorScheme(preferredScheme)
        .onAppear { syncAppearance() }
        .onChange(of: appTheme) { _ in syncAppearance() }
        .onChange(of: systemColorScheme) { _ in
            if themePreference == .system { syncAppearance() }
        }
        .toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("完成") { field = nil }
            }
        }
        .sheet(isPresented: $showLibrary) { objectLibrary }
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
            Button(FileText.save.text) { save(name, updating: false) }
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
                case .trashCurrent:
                    commitTrashProject(discardCurrent: true)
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
            Button(FileText.cancel.text, role: .cancel) { projectTrashTarget = nil }
            Button(FileText.moveTrash.text, role: .destructive) { commitTrashProject() }
        } message: {
            Text(FileText.trashNote.text)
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
        .onOpenURL { receiveDocument($0) }
        .onChange(of: busy) { _ in drainDocument() }
        .onChange(of: saving) { _ in drainDocument() }
        .task {
            await startupTasks()
            startupReady = true
            drainDocument()
        }
    }

    private var workspaceRoot: some View {
        VStack(spacing: 0) {
            workspaceHeader
            Divider()
            canvas
                .onGeometryChange(for: CGSize.self) { $0.size } action: { canvasSize = $0 }
        }
    }

    private var workspaceHeader: some View {
        HStack(spacing: 14) {
            fileMenu
            settings
            VStack(alignment: .leading) {
                HStack(spacing: 6) {
                    Text(title).font(.headline).lineLimit(1).truncationMode(.middle)
                    if !saveStatus.isEmpty {
                        Text(saveStatus).font(.caption).lineLimit(1)
                            .foregroundStyle(recoveryFailed ? Color.red : Color.secondary)
                            .layoutPriority(1)
                    }
                }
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
    }

    private var settings: some View {
        Menu {
            Toggle("左手工具布局", isOn: $leftHand)
            Picker("外观", selection: Binding(
                get: { themePreference.rawValue },
                set: { appTheme = AppThemePreference.parse($0).rawValue })) {
                Text("跟随系统").tag(AppThemePreference.system.rawValue)
                Text("亮色").tag(AppThemePreference.light.rawValue)
                Text("暗色").tag(AppThemePreference.dark.rawValue)
            }
            Divider()
            Text(versionDisplay).font(.caption).foregroundStyle(.secondary)
            Button("开源许可…") { showOpenSourceLicenses = true }
        } label: { Label("输入", systemImage: "pencil.tip.crop.circle") }
        .disabled(pulling || busy || saving || edit != nil || preview != nil)
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private func waitForIdle(_ timeout: TimeInterval = 12) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if !busy && !saving && !strokeDrainerRunning { return true }
            try? await Task.sleep(nanoseconds: 40_000_000)
        }
        return !busy && !saving && !strokeDrainerRunning
    }

    /// Exercises the production open path, including the pre-confirmation state.
    private func verifyDocumentRouting() async throws -> String {
        func fail(_ reason: String) -> NSError {
            NSError(domain: "Rad3D.DocumentRouting", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: reason])
        }
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try fm.createDirectory(at: root, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: root) }
        guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
            throw fail("STEP fixture missing")
        }
        let language = Bundle.main.preferredLocalizations.first ?? ""
        let chinese = language.hasPrefix("zh")
        guard FileText.menu.text == (chinese ? "文件" : "File"),
              FileText.autoFailed.text == (chinese ? "自动保存失败" : "Autosave failed"),
              FileText.allCases.allSatisfy({ !$0.text.isEmpty && !$0.text.hasPrefix("file.") })
        else { throw fail("incomplete catalog: " + language) }

        let sourceSession = PlateSession()
        let sample = try await sourceSession.apply(
            ModelEdit(op: .extrude, amount: 12.5, data: [100, 100, 10, 8]), revision: 0)
        let project = root.appendingPathComponent("中文 Part.RAD3D")
        _ = try await sourceSession.save(to: project, diskRevision: nil)
        try fm.setAttributes([.posixPermissions: 0o400], ofItemAtPath: project.path)
        let original = try Data(contentsOf: project)
        let step = root.appendingPathComponent("副本.STP")
        try fm.copyItem(at: fixture, to: step)
        let bad = root.appendingPathComponent("bad.rad3d")
        try Data("broken".utf8).write(to: bad)
        let disguised = root.appendingPathComponent("fake.step")
        try original.write(to: disguised)
        let directory = root.appendingPathComponent("folder.rad3d")
        try fm.createDirectory(at: directory, withIntermediateDirectories: false)
        guard (try? ImportMode.resolve(project, expected: .step, reported: nil)) == nil,
              (try? ImportMode.resolve(project, expected: nil, reported: .png)) == nil,
              (try? ImportMode.resolve(root.appendingPathComponent("sample.stl"), expected: nil, reported: nil)) == nil,
              try ImportMode.resolve(step, expected: nil, reported: .data) == .step else {
            throw fail("type resolution")
        }

        // Cold launch queues one URL. Duplicate delivery cannot publish twice.
        let count = try await session.projects().count
        startupReady = false
        receiveDocument(project)
        receiveDocument(project)
        receiveDocument(step)
        guard message == FileText.busy.text, queuedDocument == project, file == nil else { throw fail("cold queue") }
        startupReady = true
        drainDocument()
        receiveDocument(project)
        guard await waitForIdle(60), failure == nil, let local = file, local != project,
              abs(committed.volume - sample.volume) < 0.001, !dirty,
              try await session.projects().count == count + 1 else {
            throw fail("project open " + (failure ?? "state"))
        }
        guard local.deletingPathExtension().lastPathComponent == "中文 Part",
              FileText.summary.format(1, 2) == (chinese ? "1 个实体 · 2 个草图" : "Bodies: 1 · Sketches: 2")
        else { throw fail("name or parameter formatting") }
        for rejected in [bad, disguised, directory, root.appendingPathComponent("missing.step")] {
            let previous = committed.id
            receiveDocument(rejected)
            guard await waitForIdle(), failure != nil, file == local, committed.id == previous,
                  try await session.projects().count == count + 1 else { throw fail("failed open changed state") }
        }
        failure = nil
        edit = ModelEdit(op: .move, body: 1)
        receiveDocument(project)
        guard !busy, edit != nil, file == local else { throw fail("active edit guard") }
        cancelEditCommand()
        let box = try await session.apply(ModelEdit(op: .extrude, amount: 2, data: [150, 100, 10, 8]),
                                          revision: committed.revision)
        committed = box
        let oldSteps = await session.historyStats().steps
        receiveDocument(step, picker: .step)
        guard await waitForIdle(), failure == nil, !discardWarning, file == local,
              committed.bodies.count == box.bodies.count + 1,
              await session.historyStats().steps == oldSteps + 1 else { throw fail("STEP append " + (failure ?? "state")) }
        committed = try await session.apply(ModelEdit(op: .undo), revision: committed.revision)
        guard abs(committed.volume - box.volume) < 0.01, dirty else { throw fail("append undo") }

        receiveDocument(project, picker: .project)
        guard await waitForIdle(), incoming != nil, discardWarning,
              let staged = incoming?.document.url,
              try await session.projects().count == count + 1 else { throw fail("premature copy") }
        discardWarning = false
        cancelIncoming()
        guard !fm.fileExists(atPath: staged.path) else { throw fail("cancel leaked staging file") }
        guard file == local, dirty, try await session.projects().count == count + 1 else {
            throw fail("cancel modified project or library")
        }

        busy = true
        receiveDocument(step)
        guard queuedDocument == step, incoming == nil else { throw fail("busy queue") }
        busy = false
        drainDocument()
        guard await waitForIdle(), discardWarning else { throw fail("STEP switch warning") }
        discardWarning = false
        continueIncoming(saveFirst: true)
        guard await waitForIdle(), failure == nil, file == nil, dirty, committed.bodies.count == 1,
              abs(committed.volume - 50.8 * 25.4 * 6.35) < 0.05,
              abs(try await PlateSession().load(local).0.volume - box.volume) < 0.01 else {
            throw fail("STEP new project " + (failure ?? "state"))
        }

        receiveDocument(project)
        guard await waitForIdle(), discardWarning else { throw fail("missing save prompt") }
        name = local.deletingPathExtension().lastPathComponent
        discardWarning = false
        continueIncoming(saveFirst: true)
        guard await waitForIdle(), failure == FileText.duplicateName.text, file == nil, dirty,
              try await session.projects().count == count + 1 else { throw fail("save failure switched project") }
        receiveDocument(project)
        guard await waitForIdle(), discardWarning else { throw fail("retry prompt") }
        discardWarning = false
        continueIncoming(saveFirst: false)
        guard await waitForIdle(), failure == nil, file != nil, file != local,
              try await session.projects().count == count + 2,
              try Data(contentsOf: project) == original, try Data(contentsOf: fixture) == Data(contentsOf: step),
              await session.historyStats().steps == 0 else { throw fail("collision or source modified") }

        await session.failNextCheckpoint()
        await checkpoint(force: true)
        guard recoveryFailed, saveStatus == FileText.autoFailed.text else { throw fail("disk failure") }
        failure = "unrelated"
        await checkpoint(force: true)
        guard !recoveryFailed, failure == "unrelated" else { throw fail("retry erased unrelated error") }
        return "PASS documentRouting language=\(language) cold=1 dedup=1 readOnly=1 cancel=1 saveFirst=1 saveFailure=1 appendUndo=1 sourceUnchanged=1 recovery=1"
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

    private func verifyPreviewClearSelectionKeepsCommand() -> Bool {
        guard !busy else { return false }
        let savedEdit = edit
        let savedSelection = selection
        let savedPalette = palette
        let savedPendingEdge = pendingEdgeTool
        let savedRegion = selectedRegion
        let savedRegionSketch = regionSketch
        let savedRegionProfile = regionProfile
        let savedPairTool = pairTool
        let savedPairPicks = pairPicks
        let savedPairPreview = pairPreview
        let savedPairTask = pairTask
        let savedPairBusy = pairBusy
        let savedPreview = preview
        let savedFailure = failure

        defer {
            edit = savedEdit
            selection = savedSelection
            palette = savedPalette
            pendingEdgeTool = savedPendingEdge
            selectedRegion = savedRegion
            regionSketch = savedRegionSketch
            regionProfile = savedRegionProfile
            pairTool = savedPairTool
            pairPicks = savedPairPicks
            pairPreview = savedPairPreview
            pairTask = savedPairTask
            pairBusy = savedPairBusy
            preview = savedPreview
            failure = savedFailure
        }

        pairTool = nil
        pairPicks = []
        edit = ModelEdit(op: .extrude)
        preview = savedPreview ?? PlateState()
        selection.kind = .edge
        selection.multiple = true
        selection.ids = [PickID(1, 2)]
        palette = true
        pendingEdgeTool = .fillet
        selectedRegion = 0
        regionSketch = nil
        clearCanvasSelectionState()
        // Blank clear removes ids/multi-select/region residual, keeps dedicated
        // edge tool and keeps uncommitted edit/preview.
        guard edit != nil, selection.ids.isEmpty, !selection.multiple, !palette,
              pendingEdgeTool == .fillet, selection.kind == .edge,
              selectedRegion == nil, regionSketch == nil, preview != nil else { return false }

        clearSelectionAndResidualModes(clearEdgeTool: true)
        guard pendingEdgeTool == nil, selection.kind == .face, !selection.multiple, selection.ids.isEmpty else { return false }
        pairTool = .loft
        pairPicks = [ProfilePairPick(sketchID: 1, profile: 0, anchor: .zero)]
        selection.ids = [PickID(1, 3)]
        clearCanvasSelectionState()
        guard pairTool == .loft, pairPicks.isEmpty, selection.ids.isEmpty, edit != nil else { return false }
        return true
    }

    private func verifyStrokePersistenceQueue() async -> Bool {
        guard !busy, !strokeDrainerRunning else { return false }
        let savedSession = session
        let savedCommitted = committed
        let savedDraft = draft
        let savedStable = lastStableDraft
        let savedPreview = preview
        let savedEdit = edit
        let savedFailure = failure
        let savedRecoveries = recoveries
        let savedPending = pendingStroke
        let savedPaths = Set(savedRecoveries.map(\.path))

        func restore() async {
            pendingStroke = nil
            let deadline = Date().addingTimeInterval(3)
            while strokeDrainerRunning && Date() < deadline {
                try? await Task.sleep(nanoseconds: 10_000_000)
            }
            strokeDrainerRunning = false
            busy = false
            let tempSession = session
            let leftovers = (try? await tempSession.snapshots()) ?? []
            for url in leftovers where !savedPaths.contains(url.path) {
                try? FileManager.default.removeItem(at: url)
            }
            session = savedSession
            committed = savedCommitted
            draft = savedDraft
            lastStableDraft = savedStable
            preview = savedPreview
            edit = savedEdit
            failure = savedFailure
            recoveries = savedRecoveries
            pendingStroke = savedPending
        }

        func sameProfiles(_ a: [SketchProfile]?, _ b: [SketchProfile]) -> Bool {
            guard let a, a.count == b.count else { return false }
            for (x, y) in zip(a, b) {
                guard x.edgeCount == y.edgeCount,
                      abs(x.start.u - y.start.u) < 1e-6, abs(x.start.v - y.start.v) < 1e-6,
                      abs(x.end.u - y.end.u) < 1e-6, abs(x.end.v - y.end.v) < 1e-6 else { return false }
            }
            return true
        }

        session = PlateSession()
        committed = PlateState()
        draft = nil
        lastStableDraft = nil
        preview = nil
        edit = nil
        failure = nil
        pendingStroke = nil

        var base = makeDraft(plane: 0, sketches: [])
        base.name = "笔画队列验证"
        base.addSegment(from: SketchUV(u: 0, v: 0), to: SketchUV(u: 30, v: 0), through: nil)
        draft = base
        lastStableDraft = base
        persistStroke(base)
        guard await waitForIdle(), failure == nil, let baseDraft = draft, baseDraft.id > 0 else {
            await restore()
            return false
        }
        let baseID = baseDraft.id
        let baseRevision = committed.revision

        var d1 = baseDraft
        d1.addSegment(from: SketchUV(u: 0, v: 20), to: SketchUV(u: 30, v: 20), through: nil)
        var d2 = d1
        d2.addSegment(from: SketchUV(u: 0, v: 40), to: SketchUV(u: 30, v: 40), through: nil)
        let stepsBeforeCoalesce = await session.historyStats().steps
        draft = d1
        persistStroke(d1)
        draft = d2
        persistStroke(d2)
        guard busy, strokeDrainerRunning, committed.revision == baseRevision,
              await waitForIdle(), failure == nil else {
            await restore()
            return false
        }
        let stepsAfterCoalesce = await session.historyStats().steps
        guard committed.revision == baseRevision + 1,
              stepsAfterCoalesce == stepsBeforeCoalesce + 1,
              sameProfiles(draft?.profiles, d2.profiles),
              sameProfiles(lastStableDraft?.profiles, d2.profiles),
              draft?.id == baseID, pendingStroke == nil else {
            await restore()
            return false
        }

        var d3 = d2
        d3.addSegment(from: SketchUV(u: 0, v: 60), to: SketchUV(u: 30, v: 60), through: nil)
        var d4 = d3
        d4.addSegment(from: SketchUV(u: 0, v: 80), to: SketchUV(u: 30, v: 80), through: nil)
        let revisionBeforeD3 = committed.revision
        let stepsBeforeD3 = await session.historyStats().steps
        draft = d3
        persistStroke(d3)
        await Task.yield()
        guard busy, strokeDrainerRunning, pendingStroke == nil else {
            await restore()
            return false
        }
        draft = d4
        persistStroke(d4)
        guard await waitForIdle(), failure == nil else {
            await restore()
            return false
        }
        let stepsAfterD4 = await session.historyStats().steps
        let storedD4 = committed.sketches.first(where: { $0.id == baseID })
        guard committed.revision == revisionBeforeD3 + 2,
              stepsAfterD4 == stepsBeforeD3 + 2,
              sameProfiles(draft?.profiles, d4.profiles),
              sameProfiles(lastStableDraft?.profiles, d4.profiles),
              storedD4?.profiles.count == d4.profiles.count,
              pendingStroke == nil else {
            await restore()
            return false
        }

        let revisionBeforeExternal = committed.revision
        busy = true
        var d5 = d4
        d5.addSegment(from: SketchUV(u: 0, v: 100), to: SketchUV(u: 30, v: 100), through: nil)
        draft = d5
        persistStroke(d5)
        try? await Task.sleep(nanoseconds: 60_000_000)
        guard strokeDrainerRunning, pendingStroke != nil,
              committed.revision == revisionBeforeExternal else {
            busy = false
            await restore()
            return false
        }
        busy = false
        guard await waitForIdle(), failure == nil,
              committed.revision == revisionBeforeExternal + 1,
              sameProfiles(draft?.profiles, d5.profiles) else {
            await restore()
            return false
        }

        let revisionBeforeFail = committed.revision
        var bad = d5
        bad.name = "   "
        bad.addSegment(from: SketchUV(u: 0, v: 120), to: SketchUV(u: 30, v: 120), through: nil)
        draft = bad
        persistStroke(bad)
        guard await waitForIdle() else {
            await restore()
            return false
        }
        let rolledBack = failure != nil && !busy && !strokeDrainerRunning &&
            pendingStroke == nil && committed.revision == revisionBeforeFail &&
            draft?.id == baseID && sameProfiles(draft?.profiles, d5.profiles) &&
            sameProfiles(lastStableDraft?.profiles, d5.profiles)

        await restore()
        return rolledBack
    }

    // MARK: - Beta state/session integration self-check helpers

    private func waitForModelPreview(_ command: ModelEdit, timeout: TimeInterval = 8) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if let task = previewTask { await task.value }
            if edit == command, failure == nil, preview != nil, previewedEdit == command, previewTask == nil {
                return true
            }
            if edit == command, failure != nil, preview == nil, previewedEdit == nil, previewTask == nil {
                return false
            }
            try? await Task.sleep(nanoseconds: 20_000_000)
        }
        return false
    }

    private func selfCheckPreviewAndCommit(_ command: ModelEdit) async -> Bool {
        guard !busy, !saving else { return false }
        failure = nil
        modelNumber = nil
        let beforeRevision = committed.revision
        edit = command
        updateModelPreview(command)
        guard await waitForModelPreview(command) else { return false }
        runModel(command)
        guard await waitForIdle() else { return false }
        return committed.revision != beforeRevision && edit == nil && failure == nil
    }

    private func calculatorModelSelfCheck() -> Bool {
        let any = SketchPadRule.unrestricted
        var precedence = SketchPadModel()
        for key in ["2", "+", "3", "×", "4"] { _ = precedence.press(key, rule: any) }
        guard precedence.previewValue == 14, precedence.canSubmit(rule: any),
              precedence.press("OK", rule: any) == 14, precedence.entryText == "14" else {
            return false
        }
        var leftAssoc = SketchPadModel()
        for key in ["1", "0", "−", "3", "−", "2"] { _ = leftAssoc.press(key, rule: any) }
        guard leftAssoc.press("OK", rule: any) == 5 else { return false }
        var sign = SketchPadModel(entry: "12")
        _ = sign.press("±", rule: any)
        guard sign.entryText == "-12" else { return false }
        _ = sign.press("⌫", rule: any)
        guard sign.entryText == "-1" else { return false }
        var restore = SketchPadModel()
        for key in ["1", "2", "+"] { _ = restore.press(key, rule: any) }
        _ = restore.press("⌫", rule: any)
        guard restore.entryText == "12", restore.expression.isEmpty else { return false }
        var dividedByZero = SketchPadModel()
        for key in ["1", "2", "÷", "0"] { _ = dividedByZero.press(key, rule: any) }
        guard dividedByZero.localError == "不能除以 0",
              !dividedByZero.canSubmit(rule: any),
              dividedByZero.press("OK", rule: any) == nil else { return false }
        _ = dividedByZero.press("5", rule: any)
        guard let recovered = dividedByZero.previewValue, abs(recovered - 2.4) < 1e-9,
              dividedByZero.canSubmit(rule: any) else { return false }
        var incomplete = SketchPadModel()
        for key in ["1", "+"] { _ = incomplete.press(key, rule: any) }
        guard !incomplete.canSubmit(rule: any),
              incomplete.press("OK", rule: any) == nil,
              incomplete.localError == "请输入完整算式" else { return false }
        var empty = SketchPadModel()
        guard !empty.canSubmit(rule: any), empty.press("OK", rule: any) == nil,
              empty.localError == "请输入完整算式" else { return false }
        guard any.validate(.nan) != nil, any.validate(.infinity) != nil,
              SketchPadRule.positive.validate(0) != nil,
              SketchPadRule.nonZero.validate(0) != nil,
              SketchPadRule.count().validate(2.5) != nil,
              SketchPadRule.count().validate(1) != nil,
              SketchPadRule.count().validate(101) != nil,
              SketchPadRule.count().validate(2) == nil,
              SketchPadRule.count().validate(100) == nil,
              SketchPadModel(entry: "nan").canSubmit(rule: any) == false,
              SketchPadModel(entry: "2.5").canSubmit(rule: .count()) == false else { return false }
        return true
    }

    /// State/session integration checks (not human Pencil acceptance). Runs on
    /// temporary sessions/state and restores original session, state and disk
    /// recovery/project directories before returning so subsequent Bambu/Gmsh
    /// independent readback and crash-resume see the original sample unchanged.
    private func verifyBetaPreviewAndHistory() async throws -> String {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.BetaPreview", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        guard calculatorModelSelfCheck() else { throw fail("calculator model precedence/sign/backspace/invalid-input regression") }
        let fm = FileManager.default
        let savedSession = session
        let savedCommitted = committed
        let savedDraft = draft
        let savedStable = lastStableDraft
        let savedSelection = selection
        let savedFile = file
        let savedDiskRevision = diskRevision
        let savedBaselineState = savedBaseline
        let savedCamera = camera
        let savedRecoveryRevision = recoveryRevision
        let savedRecoveryFailed = recoveryFailed
        let savedLastSaveFailed = lastSaveFailed
        let savedMessage = message
        let savedFailure = failure
        let recDir = try await savedSession.recoveryDirectoryURL()
        let projDir = try await savedSession.projectDirectoryURL()
        let priorRecPaths = Set(((try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil)) ?? []).map(\.path))
        let priorProjPaths = Set(((try? fm.contentsOfDirectory(at: projDir, includingPropertiesForKeys: nil)) ?? []).map(\.path))

        func cleanNewDiskFiles() {
            if let entries = try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil) {
                for entry in entries where !priorRecPaths.contains(entry.path) {
                    guard entry.lastPathComponent.hasSuffix(".rad3d") || entry.lastPathComponent.hasSuffix(".rad3d.bak") ||
                          entry.lastPathComponent.hasSuffix(".lock") else { continue }
                    if let values = try? entry.resourceValues(forKeys: [.isDirectoryKey]), values.isDirectory == true { continue }
                    try? fm.removeItem(at: entry)
                }
            }
            if let entries = try? fm.contentsOfDirectory(at: projDir, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles]) {
                for entry in entries where !priorProjPaths.contains(entry.path) {
                    guard entry.pathExtension == "rad3d", !entry.hasDirectoryPath else { continue }
                    try? fm.removeItem(at: entry)
                    try? fm.removeItem(at: URL(fileURLWithPath: entry.path + ".bak"))
                    try? fm.removeItem(at: URL(fileURLWithPath: entry.path + ".lock"))
                }
            }
        }

        func restore() async {
            previewTask?.cancel()
            previewTask = nil
            pairTask?.cancel()
            pairTask = nil
            dragTask?.cancel()
            dragTask = nil
            let active = session
            await active.discard()
            pendingStroke = nil
            busy = false
            saving = false
            strokeDrainerRunning = false
            resetTransientEditingState()
            session = savedSession
            await savedSession.discard()
            committed = savedCommitted
            draft = savedDraft
            lastStableDraft = savedStable
            selection = savedSelection
            file = savedFile
            diskRevision = savedDiskRevision
            savedBaseline = savedBaselineState
            camera = savedCamera
            recoveryRevision = savedRecoveryRevision
            recoveryFailed = savedRecoveryFailed
            lastSaveFailed = savedLastSaveFailed
            message = savedMessage
            failure = savedFailure
            cleanNewDiskFiles()
        }
        defer { cleanNewDiskFiles() }

        do {
            // A. Save status machine, manual save failure retention, recovery retry, undo-clean dirty.
            session = PlateSession()
            committed = PlateState()
            file = nil; diskRevision = nil; savedBaseline = nil
            recoveryRevision = nil; recoveryFailed = false; lastSaveFailed = false
            edit = nil; preview = nil; previewedEdit = nil; draft = nil; lastStableDraft = nil
            pendingStroke = nil; failure = nil; message = ""; saving = false; busy = false
            guard !dirty, saveStatus.isEmpty else { throw fail("blank status not clean") }
            let box0 = try await session.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            committed = box0
            guard dirty, saveStatus == FileText.unsaved.text else { throw fail("unsaved status after first commit") }
            await checkpoint(force: true)
            guard !recoveryFailed, recoveryRevision == committed.revision, saveStatus == FileText.autoSaved.text else {
                throw fail("auto-saved status missing")
            }
            saving = true
            let savingLabel = saveStatus
            saving = false
            guard savingLabel == FileText.saving.text else { throw fail("saving status label") }
            await session.failNextCheckpoint()
            await checkpoint(force: true)
            guard recoveryFailed, saveStatus == FileText.autoFailed.text else { throw fail("checkpoint failure state") }
            retryCheckpoint()
            for _ in 0..<100 where recoveryFailed {
                try await Task.sleep(nanoseconds: 30_000_000)
            }
            guard !recoveryFailed, saveStatus == FileText.autoSaved.text else { throw fail("checkpoint retry UI did not recover") }

            save("beta-UI保存-\(UUID().uuidString.prefix(8))", updating: false)
            guard await waitForIdle(), failure == nil, let savedURL = file, !dirty, saveStatus == FileText.saved.text else {
                throw fail("manual save did not reach saved status: \(failure ?? "none")")
            }
            guard let extFeature = committed.items.first(where: { $0.operation == .extrude })?.feature else {
                throw fail("feature for update missing")
            }
            let modified = try await session.apply(ModelEdit(op: .update, face: extFeature, amount: 9), revision: committed.revision)
            committed = modified
            guard dirty, saveStatus != FileText.saved.text else { throw fail("post-save edit not dirty") }
            let undone = try await session.apply(ModelEdit(op: .undo), revision: modified.revision)
            committed = undone
            guard committed.revision != (diskRevision ?? 0), !dirty, saveStatus == FileText.saved.text else {
                throw fail("undo back to saved geometry still reported dirty")
            }
            // Real C++ stale-revision write failure: file, baseline and status must not be faked.
            let correctDiskRevision = diskRevision
            let baselineBeforeFail = savedBaseline
            diskRevision = (correctDiskRevision ?? committed.revision) &+ 99
            save(title, updating: true)
            guard await waitForIdle(), failure != nil, file == savedURL, saveStatus != FileText.saved.text,
                  savedBaseline?.volume == baselineBeforeFail?.volume,
                  savedBaseline?.sketches == baselineBeforeFail?.sketches else {
                throw fail("failed manual save overwrote file/status")
            }
            let (onDiskAfterFail, _) = try await PlateSession().load(savedURL)
            guard abs(onDiskAfterFail.volume - committed.volume) < 1e-5 else {
                throw fail("failed manual save altered on-disk file")
            }
            diskRevision = correctDiskRevision
            failure = nil
            lastSaveFailed = false
            guard !dirty, saveStatus == FileText.saved.text else { throw fail("restore clean diskRevision failed") }

            // B. 50 rapid parameter changes settle on last input; cancel writes nothing.
            session = PlateSession()
            committed = try await session.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            file = nil; savedBaseline = nil; draft = nil; lastStableDraft = nil
            edit = nil; preview = nil; previewedEdit = nil; failure = nil
            guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("top face missing")
            }
            let baseCmd = ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 1)
            for i in 1...50 {
                var c = baseCmd
                c.amount = Double(i) * 0.5
                edit = c
                updateModelPreview(c)
            }
            guard let lastCmd = edit else { throw fail("last rapid command missing") }
            let ref = PlateSession()
            let refBase = try await ref.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            let expectedLast = try await ref.apply(lastCmd, revision: refBase.revision, preview: true)
            guard await waitForModelPreview(lastCmd), let p50 = preview,
                  abs(p50.volume - expectedLast.volume) < 1e-3 else {
                throw fail("50 rapid previews settled on stale value: \(preview?.volume ?? -1) vs \(expectedLast.volume)")
            }
            let stepsBeforeCancel = await session.historyStats().steps
            let volumeBeforeCancel = committed.volume
            let revisionBeforeCancel = committed.revision
            cancelEditCommand()
            let stepsAfterCancel = await session.historyStats().steps
            guard preview == nil, previewedEdit == nil, edit == nil,
                  committed.revision == revisionBeforeCancel, abs(committed.volume - volumeBeforeCancel) < 1e-9,
                  stepsAfterCancel == stepsBeforeCancel else {
                throw fail("cancel after rapid preview altered formal state")
            }

            // C. In-flight cancel and tool switch cannot resurrect old previews.
            edit = baseCmd
            updateModelPreview(baseCmd)
            let stale1 = previewTask
            cancelEditCommand()
            if let stale1 { _ = await stale1.value }
            try await Task.sleep(nanoseconds: 250_000_000)
            guard preview == nil, previewedEdit == nil, committed.revision == revisionBeforeCancel else {
                throw fail("cancelled preview resurrected")
            }
            edit = baseCmd
            updateModelPreview(baseCmd)
            let stale2 = previewTask
            begin(.rotate)
            guard let rotateCmd = edit, rotateCmd.op == .rotate else { throw fail("tool switch to rotate failed") }
            updateModelPreview(rotateCmd)
            if let stale2 { _ = await stale2.value }
            guard await waitForModelPreview(rotateCmd), previewedEdit?.op == .rotate,
                  abs(committed.volume - volumeBeforeCancel) < 1e-6 else {
                throw fail("old preview overwrote tool switch preview")
            }
            cancelEditCommand()
            guard preview == nil, previewedEdit == nil, edit == nil else { throw fail("rotate cancel left preview") }

            // D. Invalid preview confirm guard; .through at zero; valid commit +1 undo.
            guard let mesh = committed.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"] else {
                throw fail("box mesh buffers missing")
            }
            var verticalEdges = Set<UInt32>()
            for i in 0..<(refs.count / 8) {
                func coord(_ j: Int) -> Float { lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 24 + j * 4, as: Float.self) } }
                if abs(coord(2) - coord(5)) > 5.99 {
                    verticalEdges.insert(refs.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self) })
                }
            }
            guard verticalEdges.count >= 4 else { throw fail("vertical edges missing") }
            let badFillet = ModelEdit(op: .fillet, body: Int32(top.body), amount: 100,
                                      data: verticalEdges.sorted().map { Double($0) })
            edit = badFillet
            updateModelPreview(badFillet)
            _ = await waitForModelPreview(badFillet)
            let badSteps = await session.historyStats().steps
            runModel(badFillet)
            let badStepsAfterRun = await session.historyStats().steps
            guard preview == nil, previewedEdit == nil, failure != nil, edit == badFillet,
                  !modelConfirmEnabled(badFillet), !busy,
                  badStepsAfterRun == badSteps,
                  abs(committed.volume - volumeBeforeCancel) < 1e-5 else {
                throw fail("invalid preview was confirmable or committed")
            }
            cancelEditCommand()
            guard edit == nil else { throw fail("cancel after invalid preview failed") }
            let goodPush = ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 2)
            edit = goodPush
            updateModelPreview(goodPush)
            guard await waitForModelPreview(goodPush), modelConfirmEnabled(goodPush) else {
                throw fail("valid push preview after failure not confirmable")
            }
            let beforeGoodSteps = await session.historyStats().steps
            runModel(goodPush)
            let goodIdle = await waitForIdle()
            let afterGoodSteps = await session.historyStats().steps
            guard goodIdle, failure == nil, afterGoodSteps == beforeGoodSteps + 1,
                  abs(committed.volume - (volumeBeforeCancel + 40 * 30 * 2)) < 1e-3 else {
                throw fail("valid push did not commit with exactly one undo")
            }

            let volumeBeforeThrough = committed.volume
            let boxHeight = volumeBeforeThrough / (40.0 * 30.0)
            guard boxHeight > 1 else { throw fail("unexpected box height before through") }
            var circle = Draft()
            circle.name = "贯穿零距离验证"
            circle.plane = SketchPlane(origin: [0, 0, boxHeight], normal: [0, 0, 1], right: [1, 0, 0])
            circle.addCircle(center: SketchUV(u: 12, v: 10), radius: 3)
            let circleState = try await session.applySketch(.put(circle))
            guard let circleSnap = circleState.sketches.first(where: { $0.name == circle.name }) else {
                throw fail("through circle sketch missing")
            }
            committed = circleState
            let stepsBeforeThrough = await session.historyStats().steps
            let throughZero = ModelEdit(op: .through, body: Int32(top.body), sketchId: circleSnap.id, contour: 0, amount: 0)
            regionSketch = circleSnap
            regionProfile = 0
            edit = throughZero
            updateModelPreview(throughZero)
            guard await waitForModelPreview(throughZero), modelConfirmEnabled(throughZero), throughZero.amount == 0 else {
                throw fail("through amount=0 preview/confirm blocked: \(failure ?? "none")")
            }
            runModel(throughZero)
            let throughIdle = await waitForIdle()
            let afterThroughSteps = await session.historyStats().steps
            guard throughIdle, failure == nil,
                  abs(committed.volume - (volumeBeforeThrough - 9 * Double.pi * boxHeight)) < 1e-3,
                  afterThroughSteps == stepsBeforeThrough + 1 else {
                throw fail("through amount=0 commit volume/history wrong: \(committed.volume)")
            }

            // E. Calculator stays open on amount preview changes, closes on target change.
            guard modelEditTargetKey(baseCmd) != nil else { throw fail("target key nil") }
            var amountChanged = baseCmd
            amountChanged.amount = 4.5
            guard modelEditTargetKey(baseCmd) == modelEditTargetKey(amountChanged) else { throw fail("amount changed target key") }
            var bodyChanged = baseCmd
            bodyChanged.body += 1
            guard modelEditTargetKey(baseCmd) != modelEditTargetKey(bodyChanged) else { throw fail("body did not change target key") }
            edit = baseCmd
            updateModelPreview(baseCmd)
            guard await waitForModelPreview(baseCmd) else { throw fail("base push preview for pad failed") }
            modelBuffer = "2"
            modelNumber = ModelNumber(title: "距离", unit: "mm", key: \.amount)
            try await Task.sleep(nanoseconds: 80_000_000)
            guard modelNumber != nil else { throw fail("modelNumber closed immediately on open") }
            edit?.amount = 2.5
            updateModelPreview(edit)
            try await Task.sleep(nanoseconds: 120_000_000)
            guard modelNumber != nil else { throw fail("modelNumber closed on parameter preview change") }
            edit?.axis = 1
            try await Task.sleep(nanoseconds: 100_000_000)
            guard modelNumber == nil else { throw fail("modelNumber did not close on target change") }
            cancelEditCommand()

            // F. Independent session: redo branch invalidation and 30 mixed undo/redo.
            let h = PlateSession()
            let hBase = try await h.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 20, 20]), revision: 0)
            guard let hFeature = hBase.items.first(where: { $0.operation == .extrude })?.feature else { throw fail("h feature") }
            let hA = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 8), revision: hBase.revision)
            let hB = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 10), revision: hA.revision)
            let hUndo = try await h.apply(ModelEdit(op: .undo), revision: hB.revision)
            let canRedoBranch = await h.canRedoNow()
            guard abs(hUndo.volume - hA.volume) < 1e-5, canRedoBranch else { throw fail("branch undo did not enable redo") }
            let hC = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 12), revision: hUndo.revision)
            let canRedoAfterC = await h.canRedoNow()
            guard !canRedoAfterC else { throw fail("new edit after undo kept redo branch") }
            do { _ = try await h.apply(ModelEdit(op: .redo), revision: hC.revision) } catch { }
            let canRedoAfterAttempt = await h.canRedoNow()
            let volumeAfterRedoAttempt = try await h.currentVolume()
            guard !canRedoAfterAttempt, abs(volumeAfterRedoAttempt - hC.volume) < 1e-6 else {
                throw fail("redo after branch cleared changed C geometry")
            }

            let m = PlateSession()
            let mStartSteps = await m.historyStats().steps
            var volumes: [Double] = [0]
            var mLast = PlateState()
            var feature1ID: Int32 = 0
            var mRev: UInt64 = 0
            for k in 1...30 {
                let next: PlateState
                if k == 1 {
                    var d = Draft(); d.name = "混合圆1"; d.addCircle(center: SketchUV(u: 50, v: 0), radius: 8)
                    next = try await m.applySketch(.put(d), baseRevision: mRev)
                    feature1ID = next.sketches.first(where: { $0.name == "混合圆1" })?.id ?? 0
                } else if k == 2 {
                    next = try await m.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: mRev)
                } else if k == 3 {
                    var d = Draft(); d.name = "混合圆2"; d.addCircle(center: SketchUV(u: 80, v: 0), radius: 4)
                    next = try await m.applySketch(.put(d), baseRevision: mRev)
                } else if k % 2 == 0 {
                    guard let topM = mLast.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                        throw fail("mixed pushPull top missing at k=\(k)")
                    }
                    next = try await m.apply(ModelEdit(op: .pushPull, body: Int32(topM.body), face: Int32(topM.element), amount: 0.25), revision: mRev)
                } else {
                    next = try await m.applySketch(.dimension(feature1ID, contour: 0, edge: 0, value: 6.0 + Double(k) * 0.2), baseRevision: mRev)
                }
                mRev = next.revision
                mLast = next
                volumes.append(next.volume)
                let stepsNow = await m.historyStats().steps
                guard stepsNow == mStartSteps + k, feature1ID != 0 || k == 1 else {
                    throw fail("mixed commit \(k) history steps mismatch: \(stepsNow)")
                }
            }
            guard volumes.count == 31 else { throw fail("mixed volume log count") }
            var cursor = mLast
            // historySteps() is past.size()+future.size(), so total stack depth
            // stays mStartSteps+30 across undo/redo; verify undo/redo availability flags.
            for step in 1...30 {
                cursor = try await m.apply(ModelEdit(op: .undo), revision: cursor.revision)
                let expectedV = volumes[30 - step]
                let stepsNow = await m.historyStats().steps
                let canU = await m.canUndoNow(), canR = await m.canRedoNow()
                guard abs(cursor.volume - expectedV) < 0.01, stepsNow == mStartSteps + 30,
                      canR, canU == (step < 30) else {
                    throw fail("mixed undo \(step) mismatch: \(cursor.volume) vs \(expectedV), steps \(stepsNow), canU=\(canU), canR=\(canR)")
                }
            }
            for step in 1...30 {
                cursor = try await m.apply(ModelEdit(op: .redo), revision: cursor.revision)
                let stepsNow = await m.historyStats().steps
                let canU = await m.canUndoNow(), canR = await m.canRedoNow()
                guard stepsNow == mStartSteps + 30, canU, canR == (step < 30) else {
                    throw fail("mixed redo \(step) stack/canUndo mismatch: steps \(stepsNow), canU=\(canU), canR=\(canR)")
                }
                let expectedV = volumes[step]
                guard abs(cursor.volume - expectedV) < 0.01 else {
                    throw fail("mixed redo \(step) mismatch: \(cursor.volume) vs \(expectedV)")
                }
            }
            guard abs(cursor.volume - volumes[30]) < 0.01 else { throw fail("final redo volume mismatch") }

            // G. Preview is never written to manual save or recovery; lifecycle notifications do not commit.
            let ps = PlateSession()
            let psBase = try await ps.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 25, 20]), revision: 0)
            guard let psTop = psBase.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else { throw fail("ps top") }
            let psPreviewCmd = ModelEdit(op: .pushPull, body: Int32(psTop.body), face: Int32(psTop.element), amount: 5)
            let psPreviewState = try await ps.apply(psPreviewCmd, revision: psBase.revision, preview: true)
            guard psPreviewState.volume > psBase.volume + 100 else { throw fail("ps preview not larger") }
            let psSaveFile = projDir.appendingPathComponent("beta-preview-not-saved-\(UUID().uuidString.prefix(8)).rad3d")
            _ = try await ps.save(to: psSaveFile, diskRevision: nil)
            let (psReopened, _) = try await PlateSession().load(psSaveFile)
            guard abs(psReopened.volume - psBase.volume) < 1e-5 else { throw fail("preview leaked into manual save") }
            let psSnaps = try await ps.checkpoint("beta-preview-not-recovery", force: true)
            guard let psSnap = psSnaps.first else { throw fail("ps checkpoint missing") }
            let (psRecovered, _) = try await PlateSession().load(psSnap)
            guard abs(psRecovered.volume - psBase.volume) < 1e-5 else { throw fail("preview leaked into recovery snapshot") }
            session = ps
            committed = psBase
            edit = psPreviewCmd
            updateModelPreview(psPreviewCmd)
            guard await waitForModelPreview(psPreviewCmd) else { throw fail("UI preview for lifecycle check missing") }
            let psSteps = await ps.historyStats().steps
            NotificationCenter.default.post(name: UIApplication.didEnterBackgroundNotification, object: nil)
            NotificationCenter.default.post(name: UIApplication.willEnterForegroundNotification, object: nil)
            try await Task.sleep(nanoseconds: 80_000_000)
            let psVolumeAfterLifecycle = try await ps.currentVolume()
            let psStepsAfterLifecycle = await ps.historyStats().steps
            guard edit != nil, preview != nil, committed.revision == psBase.revision,
                  abs(psVolumeAfterLifecycle - psBase.volume) < 1e-6,
                  psStepsAfterLifecycle == psSteps else {
                throw fail("background/foreground committed preview")
            }
            cancelEditCommand()

            // H. Loading another project clears every transient residual and undo stack.
            let targetSaver = PlateSession()
            let targetBuilt = try await targetSaver.apply(ModelEdit(op: .extrude, amount: 4, data: [0, 0, 12, 10]), revision: 0)
            let targetURL = projDir.appendingPathComponent("beta-switch-target-\(UUID().uuidString.prefix(8)).rad3d")
            _ = try await targetSaver.save(to: targetURL, diskRevision: nil)
            pairTool = .loft
            pairPicks = [ProfilePairPick(sketchID: 1, profile: 0, anchor: .zero)]
            pairPreview = PlateState(volume: 999)
            selection.kind = .face
            selection.multiple = true
            selection.ids = [PickID(1, 2)]
            pendingEdgeTool = .fillet
            selectedRegion = 0
            edit = psPreviewCmd
            preview = PlateState(volume: 123)
            modelNumber = ModelNumber(title: "测试", unit: "mm", key: \.amount)
            dimensionPrompt = true
            try await loadProject(targetURL)
            let loadedCanUndo = await session.canUndoNow()
            let loadedSteps = await session.historyStats().steps
            guard edit == nil, preview == nil, previewedEdit == nil, pairPreview == nil, pairTool == nil,
                  pairPicks.isEmpty, selection.ids.isEmpty, !selection.multiple, pendingEdgeTool == nil,
                  regionSketch == nil, selectedRegion == nil, modelNumber == nil, !dimensionPrompt,
                  draft == nil, sameFilePath(file, targetURL), committed.bodies.count == 1,
                  abs(committed.volume - targetBuilt.volume) < 1e-5,
                  !dirty, saveStatus == FileText.saved.text,
                  !loadedCanUndo, loadedSteps == 0 else {
                throw fail("loadProject left transient residual or undo history")
            }

            // I. Camera yaw/tilt stable across exitSketch/region extrusion; blank keeps sketch & history.
            var sk = Draft()
            sk.name = "相机与空白验证"
            let corners = [SketchUV(u: 0, v: 0), SketchUV(u: 25, v: 0), SketchUV(u: 25, v: 18), SketchUV(u: 0, v: 18), SketchUV(u: 0, v: 0)]
            for (a, b) in zip(corners, corners.dropFirst()) { sk.addSegment(from: a, to: b, through: nil) }
            let skState = try await session.applySketch(.put(sk))
            committed = skState
            guard let skSnap = skState.sketches.first(where: { $0.name == sk.name }) else { throw fail("camera sketch missing") }
            draft = Draft(snapshot: skSnap)
            lastStableDraft = draft
            camera.yaw = 0.42; camera.tilt = -0.77
            let yaw0 = camera.yaw, tilt0 = camera.tilt
            exitSketch()
            guard draft == nil, camera.yaw == yaw0, camera.tilt == tilt0 else { throw fail("exitSketch reset camera or missed draft exit") }
            draft = Draft(snapshot: skSnap)
            draft?.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            lastStableDraft = draft
            selection.multiple = true
            selection.ids = [PickID(3, 4)]
            let blankRev = committed.revision
            let blankSteps = await session.historyStats().steps
            clearCanvasSelectionState()
            clearSketchBlankSelection()
            let blankStepsAfter = await session.historyStats().steps
            guard draft != nil, draft?.picks.isEmpty == true, selection.ids.isEmpty, !selection.multiple,
                  committed.revision == blankRev, blankStepsAfter == blankSteps else {
                throw fail("blank clear exited sketch or wrote history")
            }
            exitSketch()
            regionSketch = skSnap
            regionSketchID = skSnap.id
            regionProfile = 0
            beginRegion(.extrude, sketch: skSnap)
            changeDistance(4)
            let regionPreviewCmd = edit ?? ModelEdit(op: .extrude)
            guard await waitForModelPreview(regionPreviewCmd), camera.yaw == yaw0, camera.tilt == tilt0 else {
                throw fail("region extrusion preview changed camera direction: \(failure ?? "none")")
            }
            cancelEditCommand()

            // J. Cross-body / empty fillet guards and real constraint removal/undo/failure paths.
            draft = nil; lastStableDraft = nil
            pendingEdgeTool = .fillet
            selection.kind = .edge
            selection.ids = [PickID(1, 10), PickID(2, 11)]
            let guardSteps = await session.historyStats().steps
            let guardVolume = committed.volume
            begin(.fillet)
            let guardStepsAfter = await session.historyStats().steps
            guard edit == nil, failure != nil, pendingEdgeTool == .fillet,
                  committed.volume == guardVolume, guardStepsAfter == guardSteps else {
                throw fail("cross-body fillet was not refused atomically")
            }
            selection.ids = []
            begin(.chamfer)
            guard edit == nil, failure != nil, pendingEdgeTool == .fillet else { throw fail("empty edge chamfer enabled") }
            pendingEdgeTool = nil
            failure = nil
            clearSelectionAndResidualModes(clearEdgeTool: true)

            let cs = PlateSession()
            var rect = Draft()
            rect.name = "约束删除集成"
            let rp = [SketchUV(u: 0, v: 0), SketchUV(u: 40, v: 0), SketchUV(u: 40, v: 20), SketchUV(u: 0, v: 20), SketchUV(u: 0, v: 0)]
            for (a, b) in zip(rp, rp.dropFirst()) { rect.addSegment(from: a, to: b, through: nil) }
            let rectPut = try await cs.applySketch(.put(rect))
            guard let rectSnap0 = rectPut.sketches.first else { throw fail("constraint rect missing") }
            let withC = try await cs.applySketch(
                .addConstraint(rectSnap0.id, SketchConstraint(id: 0, kind: .length, contour: 0, edge: 0, value: 40)),
                baseRevision: rectPut.revision)
            guard let withCSnap = withC.sketches.first(where: { $0.id == rectSnap0.id }),
                  let cid = withCSnap.constraints.first(where: { $0.kind == .length })?.id else {
                throw fail("length constraint missing")
            }
            session = cs
            committed = withC
            draft = Draft(snapshot: withCSnap)
            lastStableDraft = draft
            showConstraintList = true
            failure = nil
            let cStepsBefore = await cs.historyStats().steps
            let cIdsBefore = Set(withCSnap.constraints.map(\.id))
            removeConstraint(SketchConstraint(id: cid, kind: .length, contour: 0, edge: 0, value: 40))
            let removeIdle = await waitForIdle()
            let cStepsAfterRemove = await cs.historyStats().steps
            guard removeIdle, failure == nil, showConstraintList,
                  draft?.constraints.contains(where: { $0.id == cid }) == false,
                  cStepsAfterRemove == cStepsBefore + 1 else {
                throw fail("removeConstraint did not remove once or closed panel: \(failure ?? "none")")
            }
            undoSketch()
            guard await waitForIdle(), failure == nil,
                  draft?.constraints.contains(where: { $0.id == cid }) == true else {
                throw fail("undo did not restore removed constraint")
            }
            let cStepsAfterUndo = await cs.historyStats().steps
            let badConstraint = SketchConstraint(id: 999_999, kind: .length, contour: 0, edge: 0, value: 40)
            removeConstraint(badConstraint)
            let badRemoveIdle = await waitForIdle()
            let cStepsAfterBad = await cs.historyStats().steps
            guard badRemoveIdle, failure != nil,
                  Set(draft?.constraints.map(\.id) ?? []) == cIdsBefore,
                  cStepsAfterBad == cStepsAfterUndo else {
                throw fail("failed constraint removal altered sketch or hid failure")
            }
            failure = nil
            var conflictProbe = draft ?? Draft()
            conflictProbe.overConstrained = true
            conflictProbe.analysisFailed = false
            conflictProbe.violated = [Int(cid)]
            let conflictSummary = constraintConflictSummary(conflictProbe)
            guard conflictSummary.contains("约束"), conflictSummary.contains("#\(cid)"),
                  constraintViolationIDs(conflictProbe).contains(cid) else {
                throw fail("conflict summary or localization missing core violated id")
            }
            conflictProbe.overConstrained = false
            conflictProbe.analysisFailed = true
            guard constraintConflictSummary(conflictProbe).contains("分析失败") else { throw fail("analysis failure summary empty") }

            // Rail short titles (all <=2 Han characters, non-empty).
            let railTitles = ["线弧","样条","点","矩形","圆","椭圆","多角","槽","投影","修剪","偏移","延伸","圆角",
                              "平移","旋转","镜像","阵列","构造","普通","对象","删除","撤销","重做","继续","完成","退出",
                              "平面","标注","拉伸","成型","取消","放样","扫掠","分割","缩放","对齐","草图","推拉","抽壳",
                              "变换","布尔","吸附","网格","视图","显示","适配","约束","添加","更多","线阵","环阵"]
            guard railTitles.allSatisfy({ !$0.isEmpty && $0.count <= 2 }),
                  ProfileTool.allCases.allSatisfy({ let t = profileRailTitle($0); return !t.isEmpty && t.count <= 2 }),
                  !versionDisplay.isEmpty, versionDisplay.hasPrefix("Rad3D Beta ") else {
                throw fail("rail short title or version display contract failed")
            }
        } catch {
            await restore()
            throw error
        }
        await restore()
        // Verify the original C recovery snapshot is still first and loadable.
        let afterRecoveries = try await savedSession.snapshots()
        guard let first = afterRecoveries.first else { throw fail("original recovery missing after restore") }
        let (checkOriginal, _) = try await PlateSession().load(first)
        let expectedOriginal = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi) * 7 / 6
        guard abs(checkOriginal.volume - expectedOriginal) < 0.05 else {
            throw fail("original C recovery changed: \(checkOriginal.volume)")
        }

        return "betaPreview50=1 previewCancel=1 toolSwitchPreview=1 confirmGuard=1 throughZero=1 modelPadStaysOpen=1 calculatorModel=1 redoBranch=1 undo30Mixed=1 previewNotSaved=1 backgroundSafe=1 switchClean=1 undoStackReset=1 cameraStable=1 blankKeepsSketch=1 edgeGuard=1 cutStaysCut=1 saveStatusMachine=1 manualSaveFailKeep=1 undoCleanDirty=1 recoveryRetryUI=1 constraintRemove=1 constraintFailureKeep=1 constraintNote=1 titlesShort=1 versionText=1"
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
                let nonEmptySketches = committed.sketches
                let (restored,_) = try await PlateSession().load(url)
                guard restored.bodies.isEmpty, restored.sketches == nonEmptySketches else {
                    throw fail("sketch-only recovery changed the sketch")
                }
                undoSketch()
                // Empty document must keep the previous non-empty recovery copy.
                guard await waitForIdle(), failure == nil, committed.sketches.isEmpty,
                      FileManager.default.fileExists(atPath:url.path) else {
                    throw fail("empty undo deleted last non-empty recovery")
                }
                let (keptRecovery, _) = try await PlateSession().load(url)
                guard keptRecovery.sketches == nonEmptySketches else {
                    throw fail("retained non-empty recovery content changed")
                }
                await checkpoint(force: true)
                guard await waitForIdle(), failure == nil, recoveryFailed == false else {
                    throw fail("checkpoint on empty after undo failed")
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
            let stepsBeforeDebounce = await session.historyStats().steps
            applyDimension()
            let debounceIdle = await waitForIdle()
            let stepsAfterDebounce = await session.historyStats().steps
            guard debounceIdle, stepsAfterDebounce == stepsBeforeDebounce else {
                throw fail("dimension committed before preview settled")
            }
            await previewMeasure()
            guard measureCanAccept else { throw fail("dimension preview did not validate 100") }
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
            guard let command = edit, await waitForModelPreview(command) else { throw fail("extrude command was not previewed") }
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
            dimensionTapped(contour: target.contour, edge: target.edge)
            guard dimensionPrompt else { throw fail("dimension tap did not open prompt") }
            let padTheme = appTheme
            let padCamera = camera
            let padRevision = committed.revision
            let padSelection = selection
            let padPicks = draft?.picks
            let padSteps = await session.historyStats().steps
            draft?.snap = true
            dimensionText = "100"
            appTheme = AppThemePreference.light.rawValue
            syncAppearance()
            appTheme = AppThemePreference.dark.rawValue
            syncAppearance()
            guard dimensionPrompt, dimensionText == "100", draft?.snap == true,
                  camera.yaw == padCamera.yaw, camera.tilt == padCamera.tilt,
                  committed.revision == padRevision, selection.ids == padSelection.ids,
                  draft?.picks == padPicks, await session.historyStats().steps == padSteps,
                  SketchStyle.appearance == .dark else {
                throw fail("appearance switch changed calculator, snap, camera or history")
            }
            appTheme = padTheme
            syncAppearance()
            dimensionText = "120"
            applyDimension()
            guard dimensionPrompt else { throw fail("second dimension skipped preview guard") }
            var validated120 = false
            for _ in 0..<4 where !validated120 {
                await previewMeasure()
                validated120 = measureCanAccept
                if !validated120, dimensionError != nil || !dimensionPrompt { break }
            }
            guard validated120, measureCanAccept else {
                throw fail("dimension preview did not validate 120 err=\(dimensionError ?? "nil") " +
                           "dimPrompt=\(dimensionPrompt) hasPending=\(pendingDimension != nil) " +
                           "closeStack=\(Self.dimCloseStack)")
            }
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
            guard SketchSurface.verifySplineModeConversion() else { throw fail("spline mode conversion") }
            do {
                let savedDraft = draft
                let savedSplineTool = splineTool
                let savedSplineMode = splineModeRaw
                let savedPrimitive = primitive
                var splineDraft = Draft(plane: 0)
                _ = splineDraft.applySplineStroke(mode: .fit, stroke: [
                    SketchUV(u: -20, v: -5), SketchUV(u: -6, v: 12),
                    SketchUV(u: 8, v: -10), SketchUV(u: 22, v: 4)])
                splineDraft.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                draft = splineDraft
                splineModeRaw = SketchSplineMode.fit.rawValue
                activateSpline(.control)
                let keptPicks = draft?.picks == splineDraft.picks
                convertSelectedSplines(to: .control)
                let converted = draft.map {
                    $0.profiles[0].splineMode(edge: 0) == .control && $0.picks == splineDraft.picks
                } ?? false
                draft = savedDraft
                splineTool = savedSplineTool
                splineModeRaw = savedSplineMode
                primitive = savedPrimitive
                guard keptPicks, converted else { throw fail("spline mode conversion selection") }
            }
            guard SketchSurface.verifyBlankTap() else { throw fail("blank tap selection") }
            guard LabelInputSelfTest.run() else { throw fail("label input pencil filter") }
            guard verifyPreviewClearSelectionKeepsCommand() else { throw fail("preview blank selection clear") }
            guard await verifyStrokePersistenceQueue() else { throw fail("stroke persistence queue") }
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
            extensionTest.name = "共享延伸自检"
            extensionTest.addSegment(from:zero,to:SketchUV(u:5,v:0),through:nil)
            extensionTest.addSegment(from:SketchUV(u:20,v:-10),to:far,through:nil)
            let extSession = PlateSession()
            let extPut = try await extSession.applySketch(.put(extensionTest))
            guard let extSnap = extPut.sketches.first(where: { $0.name == extensionTest.name }),
                  let extCmd = Draft(snapshot: extSnap).extendCommand(
                      at: SketchPick(kind: .vertex, contour: 0, index: 1)) else {
                throw fail("shared extend command build")
            }
            let extDone = try await extSession.applySketch(extCmd)
            guard let extDoneSnap = extDone.sketches.first(where: { $0.id == extSnap.id }),
                  abs(Draft(snapshot: extDoneSnap).profiles[0].end.u - 20) < 1e-5,
                  abs(Draft(snapshot: extDoneSnap).profiles[0].end.v) < 1e-5 else {
                throw fail("shared extend end endpoint")
            }
            let extUndone = try await extSession.apply(ModelEdit(op: .undo), revision: extDone.revision)
            guard let extUndoSnap = extUndone.sketches.first(where: { $0.id == extSnap.id }),
                  abs(Draft(snapshot: extUndoSnap).profiles[0].end.u - 5) < 1e-5 else {
                throw fail("shared extend one-undo restore")
            }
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
            let previewSession = PlateSession()
            let solidBase = try await previewSession.sample()
            var rectDraft = Draft()
            rectDraft.name = "轻量预览验证"
            rectDraft.addSegment(from: SketchUV(u: 0, v: 0), to: SketchUV(u: 30, v: 0), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 30, v: 0), to: SketchUV(u: 30, v: 18), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 30, v: 18), to: SketchUV(u: 0, v: 18), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 0, v: 18), to: SketchUV(u: 0, v: 0), through: nil)
            let rectBase = try await previewSession.applySketch(.put(rectDraft), baseRevision: solidBase.revision)
            guard let rectSnap = rectBase.sketches.first(where: { $0.name == "轻量预览验证" }),
                  rectBase.mesh != nil, !rectBase.bodies.isEmpty else {
                throw fail("lightweight preview setup")
            }
            var workDraft = Draft(snapshot: rectSnap)
            workDraft.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            var moveInput = ProfileEdit(.translate)
            moveInput.u = "4"
            guard let moveCommand = moveInput.command(workDraft) else { throw fail("lightweight preview command") }
            let lightPreview = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                     baseRevision: rectBase.revision)
            let committedMove = try await previewSession.applySketch(moveCommand, baseRevision: rectBase.revision)
            guard lightPreview.mesh == nil, lightPreview.items.isEmpty, lightPreview.volume == 0,
                  lightPreview.revision == committedMove.revision,
                  lightPreview.sketches == committedMove.sketches else {
                throw fail("lightweight preview did not match committed result")
            }
            let expectedNext = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                    baseRevision: committedMove.revision)
            let cancelledPreview = Task { () -> Bool in
                try? await Task.sleep(nanoseconds: 50_000_000)
                do {
                    _ = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                             baseRevision: committedMove.revision)
                    return false
                } catch is CancellationError {
                    return true
                } catch {
                    return false
                }
            }
            cancelledPreview.cancel()
            guard await cancelledPreview.value else { throw fail("cancelled preview did not cancel") }
            let afterCancelPreview = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                         baseRevision: committedMove.revision)
            let committedAfterCancel = try await previewSession.applySketch(moveCommand,
                                                                           baseRevision: committedMove.revision)
            guard afterCancelPreview.revision == expectedNext.revision,
                  afterCancelPreview.sketches == expectedNext.sketches,
                  committedAfterCancel.revision == expectedNext.revision,
                  committedAfterCancel.sketches == expectedNext.sketches else {
                throw fail("cancelled preview altered session state")
            }
            let licenseText = OpenSourceLicenses.pageText
            for needle in ["Open CASCADE Technology", "Open CASCADE SAS", "8.0.2",
                           "GNU Lesser General Public License", "GNU LESSER GENERAL PUBLIC LICENSE",
                           "Open CASCADE exception (version 1.0)",
                           "https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/83f9abe9477af36e4ca218e1468068aed052779f",
                           "Copyright (C) 2015 THL A29 Limited, a Tencent company, and Milo Yip.",
                           "Permission is hereby granted, free of charge",
                           "Mozilla Public License Version 2.0",
                           "Exhibit A"] {
                guard licenseText.contains(needle) else { throw fail("open source license missing: " + needle) }
            }
            writeUIFlowReport("PASS ui-flow sketches=\(committed.sketches.count) objects=copy/rename/visibility/delete " +
                              "numericFirst=ok emptyRecovery=ok firstStrokeUndo=ok entryOriginCentre=ok viewRealign=ok constraints=4 dimension=100->120 rebuild=ok undo=ok viewCube=ok numericShapes=ok primitives=ok polygonEdit=ok rectangleEdit=ok slotEdit=ok labelDrag=ok blankTap=ok labelInput=ok previewClear=ok strokeQueue=ok threePoint=ok ellipse=ok arcSlot=ok loft=ok sweep=ok spline=ok controlMultiSpan=ok newSplineContinuation=ok delete=ok " +
                              "betaMeasureDebounce=1 betaEmptyRecoveryKeep=1 betaBlankClearState=1 appearance=1", run: run)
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
            guard let commitExtrude = edit, commitExtrude.sketchId == extrude.sketchId else {
                throw fail("second extrude command mismatch")
            }
            updateModelPreview(commitExtrude)
            guard await waitForModelPreview(commitExtrude) else { throw fail("extrude preview before commit missing") }
            runModel(commitExtrude)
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
            beginRegion(.cut)
            let baseRevision = committed.revision
            let yawBeforeEdit = camera.yaw, tiltBeforeEdit = camera.tilt
            // Explicit region .cut keeps .cut and removes depth |amount| along
            // -normal into the target regardless of signed slider direction.
            for distance in [2.0, -2.0] {
                changeDistance(distance)
                guard let test = edit, test.op == .cut,
                      test.body == Int32(body), inlineDistance else { throw fail("cut op changed") }
                let result = try await session.apply(test, revision: baseRevision, preview: true)
                guard abs(result.volume - (24000 - 2 * 25 * Double.pi)) < 0.05,
                      committed.revision == baseRevision else { throw fail("cut preview volume") }
            }
            // Face-anchored signed extrusion (IPAD-003): negative direction cuts
            // into the face, positive direction joins material.
            edit = ModelEdit(op: .join, body: Int32(body), face: Int32(top.element),
                             sketchId: pickedHole.id, contour: pickedProfile, amount: 2)
            for distance in [2.0, -2.0] {
                changeDistance(distance)
                guard let test = edit, test.op == (distance < 0 ? .cut : .join),
                      test.body == Int32(body), inlineDistance else { throw fail("signed extrusion direction") }
                let result = try await session.apply(test, revision: baseRevision, preview: true)
                guard abs(result.volume - (24000 + distance * 25 * Double.pi)) < 0.05,
                      committed.revision == baseRevision else { throw fail("signed extrusion volume") }
            }
            edit = ModelEdit(op: .join, body: Int32(body), sketchId: pickedHole.id,
                             contour: pickedProfile, amount: 2)
            setRegionOp(.join)
            changeDistance(2)
            guard let joinTest = edit, joinTest.op == .join else { throw fail("join op not preserved") }
            let joinPreview = try await session.apply(joinTest, revision: baseRevision, preview: true)
            guard abs(joinPreview.volume - (24000 + 2 * 25 * Double.pi)) < 0.05 else { throw fail("join preview volume") }
            cancelEditCommand()
            guard camera.yaw == yawBeforeEdit, camera.tilt == tiltBeforeEdit else { throw fail("extrude preview reset camera") }
            beginRegion(.through)
            guard let cutCommand = edit, cutCommand.op == .through,
                  cutCommand.sketchId == storedHole.id, cutCommand.contour == pickedProfile,
                  cutCommand.body == Int32(body) else {
                throw fail("through command was not prepared: \(failure ?? "wrong target")")
            }
            // As with the extrusion and fillet probes, drive preview directly.
            // SwiftUI may coalesce the preceding cancel and region changes.
            updateModelPreview(cutCommand)
            guard await waitForModelPreview(cutCommand), committed.revision == baseRevision else {
                throw fail("through preview failed: \(failure ?? "timeout or revision change")")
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
            startEdgeTool(.fillet)
            for edge in edgeIDs.sorted() { selection.canvasTap((PickID(body, edge), .edge), pencil:true) }
            guard selection.ids.count == 4, selection.multiple else { throw fail("edge multi-select") }
            begin(.fillet)
            guard var fillet = edit, fillet.data.count == 4 else {
                throw fail("fillet command did not receive four edges")
            }
            fillet.amount = 3
            edit = fillet
            updateModelPreview(fillet)
            guard await waitForModelPreview(fillet) else { throw fail("fillet preview missing before commit") }
            let filletTheme = appTheme
            let filletCamera = camera
            let filletRevision = committed.revision
            let filletSelection = selection.ids
            let filletSteps = await session.historyStats().steps
            let filletPreviewVolume = preview?.volume
            appTheme = AppThemePreference.light.rawValue
            syncAppearance()
            guard preview != nil, edit?.amount == 3, committed.revision == filletRevision,
                  camera.yaw == filletCamera.yaw, camera.tilt == filletCamera.tilt,
                  selection.ids == filletSelection, await session.historyStats().steps == filletSteps,
                  preview?.volume == filletPreviewVolume, SketchStyle.appearance == .light else {
                throw fail("appearance switch changed fillet preview, camera or history")
            }
            appTheme = filletTheme
            syncAppearance()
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
            edit = invalid
            updateModelPreview(invalid)
            _ = await waitForModelPreview(invalid)
            let stepsBeforeInvalid = await session.historyStats().steps
            runModel(invalid)
            let invalidIdle = await waitForIdle()
            let stepsAfterInvalidRun = await session.historyStats().steps
            guard invalidIdle, failure != nil,
                  committed.revision == beforeInvalid.revision,
                  committed.items.count == beforeInvalid.items.count,
                  abs(committed.volume - expected) < 0.05,
                  stepsAfterInvalidRun == stepsBeforeInvalid,
                  edit == invalid else {
                throw fail("over-large fillet was not safely refused: \(failure ?? "no error")")
            }
            cancelEditCommand()
            failure = nil

            // 11. A valid edit auto-checkpoints; a new session can recover and
            //     export the recovered state as after a force quit.
            guard let pullFace = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("no top face for C push-pull")
            }
            let push = ModelEdit(op: .pushPull, body: Int32(pullFace.body),
                                 face: Int32(pullFace.element), amount: 1)
            let saveStart = Date()
            edit = push
            updateModelPreview(push)
            guard await waitForModelPreview(push) else { throw fail("C push preview missing") }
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

            let betaModelSuffix: String
            do {
                betaModelSuffix = try await verifyBetaPreviewAndHistory()
            } catch {
                writeGeneralModelingReport("FAIL generalModeling beta integration: \(error.localizedDescription)", run: run)
                return
            }
            writeGeneralModelingReport(
                "PASS generalModeling freeBlank=1 extrude=1 liveExtrude=1 signedExtrude=1 pointMove=1 axisMove=1 rotateEdge=1 cancelPreview=1 fixedCamera=1 faceSketch=1 through=1 fillet=1 " +
                "measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 " +
                "invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 " +
                "autoSaveSeconds=\(String(format: "%.3f", autoSaveSeconds)) volume=\(expected) " + betaModelSuffix, run: run)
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
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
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
            guard await selfCheckPreviewAndCommit(ModelEdit(op: .copy, body: 1, vector: SIMD3(60, 0, 0))),
                  failure == nil, committed.bodies.count == 2,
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
            guard await selfCheckPreviewAndCommit(cut) else { throw fail("slot through preview/commit failed") }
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
            guard let pairFixture = SelfTestFixture.url(named: "inch-pair", ext: "step") else {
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
            guard await selfCheckPreviewAndCommit(extrude),
                  failure == nil, abs(committed.volume - 24000) < 0.05 else {
                throw fail("undo-depth base extrude failed: \(failure ?? "\(committed.volume)")")
            }
            let editingStart = Date()
            for step in 1...30 {
                guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                    throw fail("undo-depth top face missing at edit \(step)")
                }
                let push = ModelEdit(op: .pushPull, body: Int32(top.body),
                                     face: Int32(top.element), amount: 1)
                guard await selfCheckPreviewAndCommit(push) else {
                    throw fail("undo-depth push preview/commit failed at \(step): \(failure ?? "none")")
                }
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
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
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
            let prefixBody =
                "PASS inputLatency strokes=\(count) previewSamples=\(updateSamples.count) " +
                "updateP50ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.50))) " +
                "updateP95ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.95))) " +
                "recognizeP50ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.50))) " +
                "recognizeP95ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.95))) " +
                "commitP50ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.50))) " +
                "commitP95ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.95))) " +
                "feedbackTargetMs=30 previewTargetMs=50 cutMeasured=1 syntheticOnly=1"

            // IPAD-015 end-to-end probes (kept separate from the CPU-only metrics
            // above). Boundary: CPU timestamp immediately before applying the
            // input/commit to the first subsequent real MTKView draw submission
            // (PlateView.draw after cmd.commit()/present). This includes OCCT
            // preview/commit CPU time where applicable, SwiftUI state update and
            // Metal buffer upload/draw submission, but NOT display scanout photon
            // latency and NOT UIKit touch-IC delivery (inputSource=synthetic-event).
            let targetN = 100
            let maxAttempts = 150
            func nearestRank(_ values: [Double], _ p: Double) -> Double {
                let sorted = values.sorted()
                guard !sorted.isEmpty else { return 0 }
                let idx = max(0, min(sorted.count - 1, Int(ceil(p * Double(sorted.count))) - 1))
                return sorted[idx]
            }
            func f3(_ value: Double) -> String { String(format: "%.3f", value) }
            func waitDraw(after seq: UInt64, meshID: UUID?, previewID: UUID? = nil,
                          timeoutSeconds: TimeInterval = 2.0) async -> TimeInterval? {
                let deadline = DispatchTime.now().uptimeNanoseconds + UInt64(timeoutSeconds * 1_000_000_000)
                while DispatchTime.now().uptimeNanoseconds < deadline {
                    if let hit = ViewportFrameProbe.firstDraw(after: seq, meshID: meshID, previewID: previewID) {
                        return hit.stamp
                    }
                    try? await Task.sleep(nanoseconds: 500_000)
                }
                return nil
            }

            free = true
            showLibrary = false
            showConstraintList = false
            showOpenSourceLicenses = false
            sketchPlaneMode = false
            edit = nil
            preview = nil
            previewedEdit = nil
            pairPreview = nil
            draft = nil
            lastStableDraft = nil
            busy = false
            failure = nil
            selection = Selection()
            session = PlateSession()
            let basePlate = ModelEdit(op: .extrude, amount: 6, data: [0, 0, 80, 50])
            let baseState = try await session.apply(basePlate, revision: 0)
            guard abs(baseState.volume - 24000) < 0.05 else {
                throw fail("E2E base plate volume wrong: \(baseState.volume)")
            }
            committed = baseState
            camera = Camera()
            ViewportFrameProbe.begin()
            defer { ViewportFrameProbe.active = false }

            // Warm-up: prove the real 3D Metal viewport is mounted and drawing.
            let warmSeq = ViewportFrameProbe.drawCount
            camera.yaw += 0.05
            guard await waitDraw(after: warmSeq, meshID: nil) != nil else {
                throw fail("MTKView did not draw during E2E viewport warm-up")
            }
            try? await Task.sleep(nanoseconds: 150_000_000)

            // A. Synthetic input event -> next real MTKView draw submission.
            var inputSamples: [Double] = []
            var inputAttempts = 0
            while inputSamples.count < targetN && inputAttempts < maxAttempts {
                inputAttempts += 1
                // startSeq and t0 are captured in one synchronous MainActor turn,
                // so any draw with seq > startSeq was submitted after this input.
                let startSeq = ViewportFrameProbe.drawCount
                let t0 = Date().timeIntervalSinceReferenceDate
                camera.offset = CGSize(width: CGFloat((inputAttempts % 21) - 10) * 1.5,
                                       height: CGFloat(inputAttempts % 13) * 1.2)
                if let stamp = await waitDraw(after: startSeq, meshID: nil) {
                    let ms = (stamp - t0) * 1000
                    if ms >= 0 { inputSamples.append(ms) }
                }
            }
            guard inputSamples.count >= targetN else {
                throw fail("inputFrame collected only \(inputSamples.count) valid samples")
            }

            // B. Continuous pushPull drag preview -> preview mesh draw frame.
            guard let baseTop = baseState.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.nz > 0.99 && $0.z > 5.5
            }) else { throw fail("base top face missing for drag preview") }
            let baseRevForPreview = await session.currentRevision()
            let formalVolBefore = try await session.currentVolume()
            let formalStepsBefore = (await session.historyStats()).steps
            let committedRevBefore = committed.revision
            edit = nil
            preview = nil
            camera.offset = .zero
            var dragSamples: [Double] = []
            var dragAttempts = 0
            while dragSamples.count < targetN && dragAttempts < maxAttempts {
                dragAttempts += 1
                // Unique positive extension per attempt so candidate cache never
                // serves a repeated command and geometry stays well within limits.
                let amount = 0.5 + Double(dragAttempts % 50) * 0.05 + Double(dragAttempts / 50) * 0.01
                let cmd = ModelEdit(op: .pushPull, body: Int32(baseTop.body),
                                    face: Int32(baseTop.element), amount: amount)
                let startSeq = ViewportFrameProbe.drawCount
                let t0 = Date().timeIntervalSinceReferenceDate
                do {
                    let result = try await session.apply(cmd, revision: baseRevForPreview, preview: true)
                    // edit stays nil so onChange(of: edit) never cancels/races us;
                    // shown = preview and viewportState.id becomes result.id.
                    preview = result
                    if let stamp = await waitDraw(after: startSeq, meshID: result.id, previewID: nil) {
                        let ms = (stamp - t0) * 1000
                        if ms >= 0 { dragSamples.append(ms) }
                    }
                } catch {
                    try? await Task.sleep(nanoseconds: 20_000_000)
                }
            }
            preview = nil
            previewedEdit = nil
            edit = nil
            await session.discard()
            let formalVolAfter = try await session.currentVolume()
            let formalRevAfter = await session.currentRevision()
            let formalStepsAfter = (await session.historyStats()).steps
            guard abs(formalVolAfter - formalVolBefore) < 1e-6,
                  formalRevAfter == baseRevForPreview,
                  formalStepsAfter == formalStepsBefore,
                  committed.revision == committedRevBefore,
                  abs(committed.volume - formalVolBefore) < 1e-6 else {
                throw fail("drag preview mutated formal document")
            }
            guard dragSamples.count >= targetN else {
                throw fail("dragPreview collected only \(dragSamples.count) valid samples")
            }

            // C. Through-cut formal commit -> new model mesh drawn. Each sample
            // cuts an identical clean 80x50x6 base plate and undoes back to base
            // (undo excluded from timing), so OCCT boolean cost is not skewed by
            // accumulating 100 holes.
            let baseVolume = baseState.volume
            guard let cutTop = baseState.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.nz > 0.99 && $0.z > 5.5
            }) else { throw fail("base top face missing for cut") }
            var cutSamples: [Double] = []
            var cutAttempts = 0
            var lastCutIssue = "none"
            while cutSamples.count < targetN && cutAttempts < maxAttempts {
                cutAttempts += 1
                let cx = 24.0 + Double(cutAttempts % 8) * 4.0
                let cy = 16.0 + Double((cutAttempts / 8) % 7) * 3.0
                let cutCmd = ModelEdit(op: .through, body: Int32(cutTop.body), face: Int32(cutTop.element),
                                       plane: 3, profile: 1, data: [cx, cy, 8])
                do {
                    let revNow = await session.currentRevision()
                    let volNow = try await session.currentVolume()
                    guard abs(volNow - baseVolume) < 1e-4 else {
                        throw fail("pre-cut base volume drifted: \(volNow) vs \(baseVolume)")
                    }
                    let startSeq = ViewportFrameProbe.drawCount
                    let t0 = Date().timeIntervalSinceReferenceDate
                    let cutState = try await session.apply(cutCmd, revision: revNow)
                    // Show the committed state directly (no extra checkpoint I/O
                    // inside the measured interval).
                    preview = nil
                    edit = nil
                    draft = nil
                    committed = cutState
                    let stamp = await waitDraw(after: startSeq, meshID: cutState.id, previewID: nil)
                    let postCommitVol = try await session.currentVolume()
                    let cutValid = abs(postCommitVol - cutState.volume) < 1e-4 &&
                        cutState.volume < baseVolume - 200 && cutState.volume > baseVolume - 400
                    if let stamp, cutValid {
                        let ms = (stamp - t0) * 1000
                        if ms >= 0 { cutSamples.append(ms) }
                    } else if !cutValid {
                        lastCutIssue = "cut volume unexpected: \(cutState.volume)"
                    } else {
                        lastCutIssue = "draw timeout"
                    }
                    // Restore clean base via real undo (not timed).
                    let undoRev = await session.currentRevision()
                    let undone = try await session.apply(ModelEdit(op: .undo), revision: undoRev)
                    guard abs(undone.volume - baseVolume) < 1e-4 else {
                        throw fail("cut undo volume mismatch: \(undone.volume) vs \(baseVolume)")
                    }
                    committed = undone
                } catch let error as NSError where error.domain == "Rad3D.InputLatency" {
                    throw error
                } catch {
                    lastCutIssue = error.localizedDescription
                    // Best-effort recovery back to the clean base if a commit failed midway.
                    let recoveredVol = (try? await session.currentVolume()) ?? Double.nan
                    if !recoveredVol.isFinite || abs(recoveredVol - baseVolume) > 1e-4 {
                        for _ in 0..<4 {
                            guard await session.canUndoNow() else { break }
                            let r = await session.currentRevision()
                            guard let u = try? await session.apply(ModelEdit(op: .undo), revision: r) else { break }
                            committed = u
                            let v = (try? await session.currentVolume()) ?? Double.nan
                            if v.isFinite, abs(v - baseVolume) < 1e-4 { break }
                        }
                    }
                    let checkVol = (try? await session.currentVolume()) ?? Double.nan
                    if !checkVol.isFinite || abs(checkVol - baseVolume) > 1e-4 {
                        let fresh = PlateSession()
                        if let freshBase = try? await fresh.apply(basePlate, revision: 0) {
                            session = fresh
                            committed = freshBase
                        }
                    }
                    try? await Task.sleep(nanoseconds: 50_000_000)
                }
            }
            preview = nil
            edit = nil
            ViewportFrameProbe.active = false
            guard cutSamples.count >= targetN else {
                throw fail("cutVisible collected only \(cutSamples.count) samples (last issue: \(lastCutIssue))")
            }

            let inputP50 = nearestRank(inputSamples, 0.50)
            let inputP95 = nearestRank(inputSamples, 0.95)
            let dragP50 = nearestRank(dragSamples, 0.50)
            let dragP95 = nearestRank(dragSamples, 0.95)
            let cutP50 = nearestRank(cutSamples, 0.50)
            let cutP95 = nearestRank(cutSamples, 0.95)
            let inputP95Ok = inputP95 <= 30.0 ? 1 : 0
            let dragP95Ok = dragP95 <= 50.0 ? 1 : 0
            let cutP95Ok = cutP95 <= 300.0 ? 1 : 0
            let e2eSamples100 = inputSamples.count >= 100 && dragSamples.count >= 100 && cutSamples.count >= 100 ? 1 : 0
            guard inputP95Ok == 1, dragP95Ok == 1, cutP95Ok == 1, e2eSamples100 == 1 else {
                writeInputLatencyReport(
                    "FAIL inputLatency thresholds inputP95Ms=\(f3(inputP95)) dragPreviewP95Ms=\(f3(dragP95)) " +
                    "cutVisibleP95Ms=\(f3(cutP95)) inputP95Ok=\(inputP95Ok) dragP95Ok=\(dragP95Ok) " +
                    "cutP95Ok=\(cutP95Ok) e2eSamples100=\(e2eSamples100)", run: run)
                return
            }
            writeInputLatencyReport(
                prefixBody + " " +
                "inputFrameN=\(inputSamples.count) inputFrameP50Ms=\(f3(inputP50)) " +
                "inputFrameP95Ms=\(f3(inputP95)) inputFrameMaxMs=\(f3(inputSamples.max() ?? 0)) " +
                "dragPreviewN=\(dragSamples.count) dragPreviewP50Ms=\(f3(dragP50)) " +
                "dragPreviewP95Ms=\(f3(dragP95)) dragPreviewMaxMs=\(f3(dragSamples.max() ?? 0)) " +
                "cutVisibleN=\(cutSamples.count) cutVisibleP50Ms=\(f3(cutP50)) " +
                "cutVisibleP95Ms=\(f3(cutP95)) cutVisibleMaxMs=\(f3(cutSamples.max() ?? 0)) " +
                "inputP95Ok=\(inputP95Ok) dragP95Ok=\(dragP95Ok) cutP95Ok=\(cutP95Ok) e2eSamples100=\(e2eSamples100) " +
                "e2eBoundary=cpuToDrawFrame cutVisibleBoundary=drawFrame inputSource=synthetic-event percentileRule=nearestRank",
                run: run)
        } catch {
            ViewportFrameProbe.active = false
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
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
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
                guard await selfCheckPreviewAndCommit(ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0))),
                      failure == nil, committed.bodies.count == index + 1,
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
        func cleanMessage(_ text: String) -> String {
            text.replacingOccurrences(of: "\n", with: " ").replacingOccurrences(of: "\r", with: " ")
        }
        func f1s(_ v: Double) -> String { String(format: "%.1f", v.isFinite ? v : 0) }
        func f2(_ v: Double) -> String { String(format: "%.2f", v.isFinite ? v : 0) }
        func f3(_ v: Double) -> String { String(format: "%.3f", v.isFinite ? v : 0) }
        let idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
        ViewportFrameProbe.active = false
        defer {
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            ViewportFrameProbe.active = false
        }
        do {
            var configured = Double(ProcessInfo.processInfo.environment["RAD3D_SOAK_SECONDS"] ?? "") ?? 1800
            if !configured.isFinite { configured = 1800 }
            let duration = min(3600, max(5, configured))
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            previewedEdit = nil
            committed = PlateState()
            session = PlateSession()
            let workSession = session
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let plate = 50.8 * 25.4 * 6.35
            let imported = try await workSession.importStep(from: fixture)
            var cursor = imported
            for index in 1...11 {
                let rev = await workSession.currentRevision()
                cursor = try await workSession.apply(
                    ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0)), revision: rev)
            }
            committed = cursor
            let baseVolume = plate * 12
            guard cursor.bodies.count == 12, abs(cursor.volume - baseVolume) < 0.05 else {
                throw fail("soak baseline volume mismatch: \(cursor.volume)")
            }
            UIApplication.shared.isIdleTimerDisabled = true
            let baseline = residentMemoryMB()
            let footprintBaseline = memoryFootprintMB()
            let historyBaseline = await workSession.historyStats()
            var peak = baseline
            var footprintPeak = footprintBaseline
            var lastSample = Date()
            let started = Date()
            // Keep the test device awake; restored by defer on every exit.
            var cycles = 0
            var offset = 0
            var checkpoints = 0
            var recoveryChecks = 0
            var maxAutoSaveSeconds = 0.0
            var maxAutoSaveWriteSeconds = 0.0
            var maxCommitToSaveStartSeconds = 0.0
            var lastCheckpoint = Date().addingTimeInterval(-10)
            var pendingCommitDone: Date?
            var lastSnapshotPath = ""
            var lastSavedVolume = cursor.volume
            var lastSavedBodies = cursor.bodies.count
            var lastSavedURL: URL?
            let topArea = 50.8 * 25.4
            while Date().timeIntervalSince(started) < duration {
                guard let top = committed.mesh?.metrics.first(where: {
                    $0.kind == 0 && $0.nz > 0.99 && $0.body == 1
                }) else { throw fail("soak top face missing at edit \(cycles)") }
                let sign = cycles % 2 == 0 ? 1.0 : -1.0
                let command = ModelEdit(op: .pushPull, body: Int32(top.body),
                                        face: Int32(top.element), amount: sign)
                let rev = await workSession.currentRevision()
                let st = try await workSession.apply(command, revision: rev)
                committed = st
                edit = nil
                preview = nil
                let commitDone = Date()
                if pendingCommitDone == nil { pendingCommitDone = commitDone }
                offset += sign > 0 ? 1 : -1
                let expected = baseVolume + topArea * Double(offset)
                guard abs(st.volume - expected) < 0.1 else {
                    throw fail("soak volume mismatch at edit \(cycles): \(st.volume) vs \(expected)")
                }
                cycles += 1
                let sampleNow = Date()
                peak = max(peak, residentMemoryMB())
                footprintPeak = max(footprintPeak, memoryFootprintMB())
                // Throttle real forced checkpoints to roughly one write per 0.6 s.
                if sampleNow.timeIntervalSince(lastCheckpoint) >= 0.6 {
                    let saveStart = Date()
                    let commitToStart = pendingCommitDone.map { saveStart.timeIntervalSince($0) } ?? 0
                    maxCommitToSaveStartSeconds = max(maxCommitToSaveStartSeconds, commitToStart)
                    let writeStart = Date()
                    let snaps = try await workSession.checkpoint("自动保存", force: true)
                    let writeSeconds = Date().timeIntervalSince(writeStart)
                    maxAutoSaveWriteSeconds = max(maxAutoSaveWriteSeconds, writeSeconds)
                    let totalAutoSave = max(writeSeconds, commitToStart + writeSeconds)
                    maxAutoSaveSeconds = max(maxAutoSaveSeconds, totalAutoSave)
                    guard let newest = snaps.first, newest.path != lastSnapshotPath else {
                        throw fail("forced checkpoint did not write a fresh recovery file")
                    }
                    guard snaps.count <= 20 else {
                        throw fail("recovery snapshot count unbounded: \(snaps.count)")
                    }
                    lastSnapshotPath = newest.path
                    lastSavedVolume = st.volume
                    lastSavedBodies = st.bodies.count
                    lastSavedURL = newest
                    lastCheckpoint = Date()
                    pendingCommitDone = nil
                    checkpoints += 1
                    // Periodic independent readback of the on-disk recovery copy.
                    if checkpoints % 50 == 0 {
                        let rs = PlateSession()
                        let (recovered, _) = try await rs.load(newest)
                        guard abs(recovered.volume - lastSavedVolume) < 0.05,
                              recovered.bodies.count == lastSavedBodies else {
                            throw fail("recovery readback mismatch at checkpoint \(checkpoints): \(recovered.volume) vs \(lastSavedVolume)")
                        }
                        recoveryChecks += 1
                    }
                }
                let now = Date()
                if now.timeIntervalSince(lastSample) >= 5 {
                    let mb = residentMemoryMB()
                    let footprint = memoryFootprintMB()
                    let history = await workSession.historyStats()
                    peak = max(peak, mb)
                    footprintPeak = max(footprintPeak, footprint)
                    lastSample = now
                    writeSoakProgress(
                        "progress elapsed=\(f1s(now.timeIntervalSince(started))) edits=\(cycles) " +
                        "residentMB=\(f1s(mb)) physFootprintMB=\(f1s(footprint)) " +
                        "historySteps=\(history.steps) historyBytes=\(history.bytes) " +
                        "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) " +
                        "maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds))", run: run)
                }
                let remaining = 0.3 - Date().timeIntervalSince(commitDone)
                if remaining > 0 { try? await Task.sleep(nanoseconds: UInt64(remaining * 1_000_000_000)) }
            }
            if let lastURL = lastSavedURL {
                let rs = PlateSession()
                let (recovered, _) = try await rs.load(lastURL)
                guard abs(recovered.volume - lastSavedVolume) < 0.05,
                      recovered.bodies.count == lastSavedBodies else {
                    throw fail("final recovery readback mismatch: \(recovered.volume) vs \(lastSavedVolume)")
                }
                let snaps = try await workSession.snapshots()
                guard snaps.count <= 20 else { throw fail("final snapshot count unbounded") }
                recoveryChecks += 1
            }
            // Real 30-step volume ladder then exact 30 undo / 30 redo verification.
            var ladder: [Double] = [committed.volume]
            cursor = committed
            for step in 1...30 {
                guard let top = cursor.mesh?.metrics.first(where: {
                    $0.kind == 0 && $0.nz > 0.99 && $0.body == 1
                }) else { throw fail("soak ladder top face missing at \(step)") }
                cursor = try await workSession.apply(
                    ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 1),
                    revision: cursor.revision)
                committed = cursor
                ladder.append(cursor.volume)
            }
            guard ladder.count == 31 else { throw fail("ladder size mismatch") }
            var undo30 = 0
            var redo30 = 0
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .undo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[30 - step]) < 0.05 else {
                    throw fail("soak undo \(step) volume mismatch: \(cursor.volume) vs \(ladder[30 - step])")
                }
            }
            guard await workSession.canRedoNow() else { throw fail("soak no redo after 30 undos") }
            undo30 = 1
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .redo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[step]) < 0.05 else {
                    throw fail("soak redo \(step) volume mismatch: \(cursor.volume) vs \(ladder[step])")
                }
            }
            redo30 = 1
            let endVolume = committed.volume
            let endMemory = residentMemoryMB()
            let endFootprint = memoryFootprintMB()
            let endHistory = await workSession.historyStats()
            peak = max(peak, endMemory)
            footprintPeak = max(footprintPeak, endFootprint)
            let autoSaveUnder5 = (maxAutoSaveSeconds < 5 && maxAutoSaveWriteSeconds < 5 &&
                                  maxCommitToSaveStartSeconds < 5) ? 1 : 0
            let elapsed = Date().timeIntervalSince(started)
            guard autoSaveUnder5 == 1, undo30 == 1, redo30 == 1, elapsed >= duration else {
                throw fail("soak final gates failed: autoSaveUnder5=\(autoSaveUnder5) maxAutoSave=\(f3(maxAutoSaveSeconds)) elapsed=\(f3(elapsed)) duration=\(f3(duration))")
            }
            writeSoakReport(
                "PASS soak seconds=\(f2(elapsed)) edits=\(cycles) " +
                "volume=\(f3(endVolume)) " +
                "residentBaselineMB=\(f2(baseline)) residentPeakMB=\(f2(peak)) residentEndMB=\(f2(endMemory)) " +
                "physFootprintBaselineMB=\(f2(footprintBaseline)) physFootprintPeakMB=\(f2(footprintPeak)) physFootprintEndMB=\(f2(endFootprint)) " +
                "historyBaselineSteps=\(historyBaseline.steps) historyEndSteps=\(endHistory.steps) " +
                "historyBaselineBytes=\(historyBaseline.bytes) historyEndBytes=\(endHistory.bytes) " +
                "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds)) " +
                "maxCommitToSaveStartSeconds=\(f3(maxCommitToSaveStartSeconds)) " +
                "autoSaveUnder5=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) " +
                "checkpoints=\(checkpoints) recoveryChecks=\(recoveryChecks) bodies=12 smallMeshes=1", run: run)
        } catch {
            writeSoakReport("FAIL soak \(cleanMessage(error.localizedDescription))", run: run)
        }
    }

    /// IPAD-016 mixed modeling soak: rotates sketch/dimension/constraint,
    /// pushPull/extrude/cut/through, fillet/chamfer/shell (with preview precheck),
    /// multi-body copy/visibility, exact undo/redo, slot save + independent load,
    /// STEP/STL export with STEP readback, expected rejections, simulated
    /// lifecycle notifications and forced real checkpoints. Reports only to
    /// tmp/mixed-soak-<uuid>.txt; progress goes to tmp/soak-progress-<uuid>.txt.
    private func mixedSoakSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.MixedSoak", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        func cleanMessage(_ text: String) -> String {
            text.replacingOccurrences(of: "\n", with: " ").replacingOccurrences(of: "\r", with: " ")
        }
        func f1(_ v: Double) -> String { String(format: "%.1f", v.isFinite ? v : 0) }
        func f2(_ v: Double) -> String { String(format: "%.2f", v.isFinite ? v : 0) }
        func f3(_ v: Double) -> String { String(format: "%.3f", v.isFinite ? v : 0) }
        func topFace(_ state: PlateState, _ bodyID: Int32) -> Rad3DMetric? {
            state.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 && $0.body == UInt32(bodyID) })
        }
        func commitEdit(_ s: PlateSession, _ cmd: ModelEdit) async throws -> PlateState {
            let rev = await s.currentRevision()
            return try await s.apply(cmd, revision: rev)
        }
        func undoBack(_ s: PlateSession, _ targetVolume: Double, _ targetBodies: Int) async throws -> PlateState {
            var cursor: PlateState? = nil
            for _ in 0..<10 {
                let r = await s.currentRevision()
                let next = try await s.apply(ModelEdit(op: .undo), revision: r)
                cursor = next
                if abs(next.volume - targetVolume) < 0.05 && next.bodies.count == targetBodies {
                    return next
                }
            }
            let got = cursor?.volume ?? -1
            throw NSError(domain: "Rad3D.MixedSoak", code: 2,
                          userInfo: [NSLocalizedDescriptionKey: "undoBack failed target=\(targetVolume) got=\(got)"])
        }
        func fileSize(_ url: URL) -> UInt64 {
            let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
            return (attrs?[.size] as? NSNumber)?.uint64Value ?? 0
        }
        func exportRoundTrip(_ s: PlateSession, _ expectedVolume: Double, _ expectedBodies: Int) async throws -> Bool {
            let fm = FileManager.default
            var dirs: [URL] = []
            defer { for d in dirs { try? fm.removeItem(at: d) } }
            let stepURL = try await s.export("mixed-soak-model", format: "step")
            dirs.append(stepURL.deletingLastPathComponent())
            let stlURL = try await s.export("mixed-soak-model", format: "stl")
            dirs.append(stlURL.deletingLastPathComponent())
            guard fileSize(stepURL) > 1000, fileSize(stlURL) > 1000 else {
                throw fail("exported STEP/STL file empty")
            }
            let importer = PlateSession()
            let imported = try await importer.importStep(from: stepURL)
            guard imported.bodies.count == expectedBodies,
                  abs(imported.volume - expectedVolume) < max(0.5, expectedVolume * 1e-4) else {
                throw fail("STEP readback mismatch: volume \(imported.volume) vs \(expectedVolume), bodies \(imported.bodies.count) vs \(expectedBodies)")
            }
            return true
        }

        let mixedReportURL = FileManager.default.temporaryDirectory
            .appendingPathComponent("mixed-soak-\(run.uuidString).txt")
        func writeMixedReport(_ text: String) {
            try? text.write(to: mixedReportURL, atomically: true, encoding: .utf8)
        }

        let idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
        ViewportFrameProbe.active = false
        UIApplication.shared.isIdleTimerDisabled = true
        defer {
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            ViewportFrameProbe.active = false
        }

        do {
            var configured = Double(ProcessInfo.processInfo.environment["RAD3D_SOAK_SECONDS"] ?? "") ?? 1800
            if !configured.isFinite { configured = 1800 }
            let duration = min(3600, max(5, configured))
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            previewedEdit = nil
            committed = PlateState()
            session = PlateSession()
            let workSession = session
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            let projectDir = try await workSession.projectDirectoryURL()
            let slotURLs = (0..<4).map { projectDir.appendingPathComponent("mixed-slot-\($0).rad3d") }
            var slotDiskRevisions: [UInt64?] = [nil, nil, nil, nil]

            // Fixed base topology: main plate body + one parametric sketch extrusion body.
            var committedState = try await commitEdit(workSession, ModelEdit(op: .extrude, amount: 6, data: [0, 0, 80, 50]))
            guard let mainBody = committedState.bodies.first?.body, abs(committedState.volume - 24000) < 0.05 else {
                throw fail("mixed base plate build failed")
            }
            let mainBodyID = mainBody
            var paramDraft = Draft(plane: 0)
            paramDraft.name = "soak-param-rect"
            let rectPts = [SketchUV(u: 300, v: 300), SketchUV(u: 320, v: 300), SketchUV(u: 320, v: 314),
                           SketchUV(u: 300, v: 314), SketchUV(u: 300, v: 300)]
            for (a, b) in zip(rectPts, rectPts.dropFirst()) {
                paramDraft.addSegment(from: a, to: b, through: nil)
            }
            guard paramDraft.ready else { throw fail("param rectangle draft not closed") }
            committedState = try await workSession.applySketch(.put(paramDraft), baseRevision: await workSession.currentRevision())
            guard let paramSketch = committedState.sketches.first(where: { $0.name == "soak-param-rect" })?.id else {
                throw fail("param sketch missing after put")
            }
            let paramSketchID = paramSketch
            let bodiesBeforeParam = committedState.bodies.count
            committedState = try await commitEdit(workSession,
                ModelEdit(op: .extrude, sketchId: paramSketchID, contour: 0, amount: 4))
            guard committedState.bodies.count == bodiesBeforeParam + 1,
                  let paramBody = committedState.bodies.first(where: { $0.body != mainBodyID })?.body else {
                throw fail("param sketch extrusion body missing")
            }
            let paramBodyID = paramBody
            var auxDraft = Draft(plane: 0)
            auxDraft.name = "soak-aux-circle"
            auxDraft.addCircle(center: SketchUV(u: -120, v: 120), radius: 6)
            committedState = try await workSession.applySketch(.put(auxDraft), baseRevision: await workSession.currentRevision())
            guard let auxSketch = committedState.sketches.first(where: { $0.name == "soak-aux-circle" })?.id else {
                throw fail("aux circle sketch missing")
            }
            let auxSketchID = auxSketch
            let baseBodiesCount = committedState.bodies.count
            committed = committedState
            target = mainBodyID
            try await Task.sleep(nanoseconds: 100_000_000)
            committedState = committed
            guard committed.bodies.count == baseBodiesCount else { throw fail("base bodies changed after warm-up") }

            let baseline = residentMemoryMB()
            let footprintBaseline = memoryFootprintMB()
            let historyBaseline = await workSession.historyStats()
            var residentPeak = baseline
            var footprintPeak = footprintBaseline
            var memorySamples: [(t: TimeInterval, footprint: Double, resident: Double)] = []

            // Wall-clock jumps and host sleep must not count as editing time.
            let started = ProcessInfo.processInfo.systemUptime
            var lastRecoveryCheck = started
            var lastSlotSave = started
            var lastExport = started
            var lastReject = started
            var lastLifecycle = started
            var lastMemory = started
            var lastProgress = started

            var cycles = 0
            var edits = 0
            var paramWidth = 20.0
            var pullOffset = 0.0
            var paramPullOffset = 0.0
            var auxRadius = 6.0
            var reopenCursor = 0
            var rejectCursor = 0
            var reopens = 0
            var exportReadbacks = 0
            var expectedRejects = 0
            var lifecycleNotifications = 0
            var recoveryChecks = 0
            var checkpoints = 0
            var maxAutoSaveSeconds = 0.0
            var maxAutoSaveWriteSeconds = 0.0
            var maxCommitToSaveStartSeconds = 0.0
            var lastSavedVolume = committedState.volume
            var lastSavedBodies = committedState.bodies.count
            var lastSavedURL: URL?

            // Save each verified result before the next independent command.
            // In particular, a history rebuild must not delay a constraint save.
            func saveCommitted() async throws {
                let commitDone = ProcessInfo.processInfo.systemUptime
                let (start, end, snaps) = try await workSession.timedCheckpoint()
                let commitToStart = start - commitDone
                let writeSeconds = end - start
                maxCommitToSaveStartSeconds = max(maxCommitToSaveStartSeconds, commitToStart)
                maxAutoSaveWriteSeconds = max(maxAutoSaveWriteSeconds, writeSeconds)
                maxAutoSaveSeconds = max(maxAutoSaveSeconds, writeSeconds, commitToStart + writeSeconds)
                guard let newest = snaps.first, snaps.count <= 20 else {
                    throw fail("mixed checkpoint missing or snapshots unbounded: \(snaps.count)")
                }
                lastSavedVolume = committed.volume
                lastSavedBodies = committed.bodies.count
                lastSavedURL = newest
                checkpoints += 1
            }

            var maxEditGroupSeconds = 0.0
            while ProcessInfo.processInfo.systemUptime - started < duration {
                let groupStart = ProcessInfo.processInfo.systemUptime
                let poolSlot = cycles % 12
                switch poolSlot {
                case 0, 10:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let delta = pullOffset >= 0.25 ? -0.5 : 0.5
                    pullOffset += delta
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: delta))
                    committed = st
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore,
                          abs(st.volume - (volBefore + top.size * delta)) < max(0.1, top.size * 0.002) else {
                        throw fail("pushPull volume mismatch slot \(poolSlot): \(st.volume) vs \(volBefore)")
                    }

                case 1:
                    // Driving dimension on the sketch referenced by an extrusion body.
                    guard let paramTop = topFace(committed, paramBodyID) else {
                        throw fail("param body missing before dimension")
                    }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let prevW = paramWidth
                    let nextW = prevW > 20 ? 18.0 : 22.0
                    // Slot 11 also pushes the param extrusion thickness by ±0.3,
                    // so expected area delta is width change × 14 mm × live thickness.
                    let expectedDelta = (nextW - prevW) * 14.0 * Double(paramTop.z)
                    let r = await workSession.currentRevision()
                    let st = try await workSession.applySketch(.dimension(paramSketchID, contour: 0, edge: 0, value: nextW),
                                                               baseRevision: r)
                    committed = st
                    paramWidth = nextW
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore, st.bodies.contains(where: { $0.body == paramBodyID }),
                          abs((st.volume - volBefore) - expectedDelta) < max(0.05, abs(expectedDelta) * 0.002) else {
                        throw fail("dimension rebuild lost or mis-sized param body: delta=\(st.volume - volBefore), expected=\(expectedDelta), thickness=\(paramTop.z), width \(prevW)->\(nextW)")
                    }

                case 2:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing for through") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let cx = 24.0 + Double(cycles % 8) * 4.0
                    let cy = 16.0 + Double((cycles / 8) % 7) * 3.0
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .through, body: mainBodyID, face: Int32(top.element), plane: 3, profile: 1, data: [cx, cy, 8]))
                    committed = st
                    edits += 1
                    // Built-in profile 1 receives diameter 8 mm (radius 4 mm); the
                    // full cut removes π·4²·thickness, not the older >500 mm³ guess.
                    let expectedRemoved = Double.pi * 4.0 * 4.0 * top.z
                    let removed = volBefore - st.volume
                    guard abs(removed - expectedRemoved) < max(0.5, expectedRemoved * 0.01),
                          st.bodies.count == bodiesBefore else {
                        throw fail("through cut removed \(removed) mm³, expected \(expectedRemoved) mm³: \(st.volume) from \(volBefore)")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                case 3:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing for blind cut") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let cx = 28.0 + Double(cycles % 6) * 4.0
                    let cy = 20.0 + Double((cycles / 6) % 4) * 3.0
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .cut, body: mainBodyID, face: Int32(top.element), plane: 3, profile: 1, amount: 2.5, data: [cx, cy, 10]))
                    committed = st
                    edits += 1
                    guard st.volume < volBefore - 100, st.volume > volBefore - 400, st.bodies.count == bodiesBefore else {
                        throw fail("blind cut volume out of range: \(st.volume) from \(volBefore)")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                case 4, 5:
                    // Fillet (4) / chamfer (5) with preview precheck on live edge IDs.
                    let op: Operation = poolSlot == 4 ? .fillet : .chamfer
                    let edges = (committed.mesh?.metrics ?? []).filter { $0.kind == 1 && $0.body == UInt32(mainBodyID) }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    var chosen: ModelEdit?
                    if !edges.isEmpty {
                        await workSession.discard()
                        for offset in 0..<min(8, edges.count) {
                            let e = edges[(cycles + offset * 3) % edges.count]
                            let candidateCmd = ModelEdit(op: op, body: mainBodyID, amount: 0.8, data: [Double(e.element)])
                            let r = await workSession.currentRevision()
                            if let pv = try? await workSession.apply(candidateCmd, revision: r, preview: true),
                               abs(pv.volume - volBefore) > 1e-3, pv.bodies.count == bodiesBefore {
                                chosen = candidateCmd
                                break
                            }
                        }
                        await workSession.discard()
                    }
                    if let chosen {
                        let st = try await commitEdit(workSession, chosen)
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        guard st.bodies.count == bodiesBefore, abs(st.volume - volBefore) > 1e-3 else {
                            throw fail("\(op) commit changed topology unexpectedly")
                        }
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    } else {
                        // Topology-dependent target not valid right now: fall back to a real pushPull.
                        guard let top = topFace(committed, mainBodyID) else { throw fail("fallback top missing") }
                        let st = try await commitEdit(workSession,
                            ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 0.2))
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    }

                case 6:
                    // Shell on a dynamically chosen face, preview prechecked, then reverted.
                    let faces = (committed.mesh?.metrics ?? []).filter { $0.kind == 0 && $0.body == UInt32(mainBodyID) }
                        .sorted { abs($0.nz) > abs($1.nz) }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    var shellCmd: ModelEdit?
                    if !faces.isEmpty {
                        await workSession.discard()
                        for f in faces.prefix(4) {
                            let candidateCmd = ModelEdit(op: .shell, body: mainBodyID, amount: 0.8, data: [Double(f.element)])
                            let r = await workSession.currentRevision()
                            if let pv = try? await workSession.apply(candidateCmd, revision: r, preview: true),
                               pv.volume < volBefore - 10, pv.bodies.count == bodiesBefore {
                                shellCmd = candidateCmd
                                break
                            }
                        }
                        await workSession.discard()
                    }
                    if let shellCmd {
                        let st = try await commitEdit(workSession, shellCmd)
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        guard st.volume < volBefore - 10 else { throw fail("shell commit did not thin body") }
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    } else {
                        guard let top = topFace(committed, mainBodyID) else { throw fail("shell fallback top missing") }
                        let st = try await commitEdit(workSession,
                            ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 0.2))
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    }

                case 7:
                    // Sketch constraint add/remove and in-place sketch edit + rebuild.
                    let currentSketch = committed.sketches.first(where: { $0.id == paramSketchID })
                    let existingHeightConstraint = currentSketch?.constraints.first(where: {
                        $0.kind == .length && $0.contour == 0 && $0.edge == 1
                    })
                    if let existing = existingHeightConstraint {
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(.removeConstraint(paramSketchID, constraint: existing.id), baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == paramSketchID })?.constraints.contains(where: { $0.id == existing.id }) == false else {
                            throw fail("constraint remove did not take effect")
                        }
                    } else {
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(
                            .addConstraint(paramSketchID, SketchConstraint(id: 0, kind: .length, contour: 0, edge: 1, value: 14)),
                            baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == paramSketchID })?.constraints.contains(where: {
                            $0.kind == .length && $0.contour == 0 && $0.edge == 1
                        }) == true else { throw fail("constraint add did not take effect") }
                    }
                    edits += 1
                    try await saveCommitted()
                    if (cycles / 12).isMultiple(of: 2) {
                        var d = Draft(plane: 0)
                        d.id = auxSketchID
                        d.name = "soak-aux-circle"
                        auxRadius = auxRadius > 5.6 ? 5.5 : 6.0
                        d.addCircle(center: SketchUV(u: -120, v: 120), radius: auxRadius)
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(.put(d), baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == auxSketchID })?.profiles.first?.radius ?? 0 > 5 else {
                            throw fail("aux circle put edit lost")
                        }
                        edits += 1
                    } else {
                        let r = await workSession.currentRevision()
                        committed = try await workSession.applySketch(.rebuild(paramSketchID), baseRevision: r)
                        guard committed.bodies.contains(where: { $0.body == paramBodyID }) else {
                            throw fail("sketch rebuild dropped param body")
                        }
                    }

                    try await saveCommitted()

                case 8:
                    // Multi-body copy, visibility toggle off/on, then revert to baseline body set.
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let knownIDs = Set(committed.bodies.map { $0.body })
                    let copied = try await commitEdit(workSession,
                        ModelEdit(op: .copy, body: mainBodyID, vector: SIMD3(-140, 0, 0)))
                    committed = copied
                    edits += 1
                    try await saveCommitted()
                    guard copied.bodies.count == bodiesBefore + 1,
                          let newBodyID = copied.bodies.first(where: { !knownIDs.contains($0.body) })?.body else {
                        throw fail("copy did not create one distinct new body")
                    }
                    let hidden = try await commitEdit(workSession, ModelEdit(op: .visibility, body: newBodyID))
                    committed = hidden
                    try await saveCommitted()
                    guard abs(hidden.bodies.first(where: { $0.body == newBodyID })?.amount ?? 1) < 0.5 else {
                        throw fail("visibility toggle did not hide copied body")
                    }
                    let shown = try await commitEdit(workSession, ModelEdit(op: .visibility, body: newBodyID))
                    committed = shown
                    try await saveCommitted()
                    guard abs(shown.bodies.first(where: { $0.body == newBodyID })?.amount ?? 0) > 0.5 else {
                        throw fail("visibility toggle did not restore copied body")
                    }
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()
                    guard Set(committed.bodies.map { $0.body }) == knownIDs else {
                        throw fail("copy undo did not restore original body IDs")
                    }

                case 9:
                    // Inline extrusion of a new separate body, then undo back.
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let st = try await commitEdit(workSession, ModelEdit(op: .extrude, amount: 3, data: [300, -100, 10, 8]))
                    committed = st
                    edits += 1
                    guard st.bodies.count == bodiesBefore + 1, st.volume > volBefore + 150 else {
                        throw fail("separate body extrude failed")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                default:
                    // Secondary body pushPull keeps multi-body parametric edits active.
                    guard let top = topFace(committed, paramBodyID) else { throw fail("param top missing for pushPull") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let delta = paramPullOffset >= 0.2 ? -0.3 : 0.3
                    paramPullOffset += delta
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .pushPull, body: paramBodyID, face: Int32(top.element), amount: delta))
                    committed = st
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore,
                          abs(st.volume - (volBefore + top.size * delta)) < max(0.1, top.size * 0.01) else {
                        throw fail("param body pushPull volume mismatch: \(st.volume) vs \(volBefore)")
                    }
                }
                preview = nil
                edit = nil
                cycles += 1

                let now = ProcessInfo.processInfo.systemUptime
                maxEditGroupSeconds = max(maxEditGroupSeconds, ProcessInfo.processInfo.systemUptime - groupStart)
                // Recovery spot check against the exact last checkpoint state.
                if now - lastRecoveryCheck >= 8, let savedURL = lastSavedURL {
                    let snaps = try await workSession.snapshots()
                    guard snaps.count <= 20, snaps.contains(where: { $0.path == savedURL.path }) else {
                        throw fail("recovery snapshots missing or unbounded: \(snaps.count)")
                    }
                    let rs = PlateSession()
                    let (recovered, _) = try await rs.load(savedURL)
                    guard abs(recovered.volume - lastSavedVolume) < 0.05,
                          recovered.bodies.count == lastSavedBodies else {
                        throw fail("mixed recovery readback mismatch: \(recovered.volume) vs \(lastSavedVolume)")
                    }
                    recoveryChecks += 1
                    lastRecoveryCheck = now
                }

                // Fixed 4-slot save with proper diskRevision + independent reopen verification.
                if now - lastSlotSave >= 4 {
                    let slotIndex = reopenCursor % 4
                    reopenCursor += 1
                    let savedVol = try await workSession.currentVolume()
                    let savedBodies = committed.bodies.count
                    let slotURL = try await workSession.save(to: slotURLs[slotIndex], diskRevision: slotDiskRevisions[slotIndex])
                    slotDiskRevisions[slotIndex] = await workSession.currentRevision()
                    let rs = PlateSession()
                    let (reopened, _) = try await rs.load(slotURL)
                    let undoEmpty = await rs.canUndoNow() == false
                    guard abs(reopened.volume - savedVol) < 0.05, reopened.bodies.count == savedBodies, undoEmpty else {
                        throw fail("slot \(slotIndex) reopen mismatch: vol \(reopened.volume)/\(savedVol) bodies \(reopened.bodies.count)/\(savedBodies) undoEmpty=\(undoEmpty)")
                    }
                    reopens += 1
                    lastSlotSave = now
                }

                // STEP/STL export + independent STEP readback.
                if now - lastExport >= 9 {
                    for item in committed.bodies where item.amount == 0 {
                        committed = try await commitEdit(workSession, ModelEdit(op: .visibility, body: item.body))
                    }
                    let volNow = try await workSession.currentVolume()
                    let bodyCountNow = committed.bodies.count
                    _ = try await exportRoundTrip(workSession, volNow, bodyCountNow)
                    exportReadbacks += 1
                    lastExport = now
                }

                // Expected failures must be refused without touching formal geometry/history.
                if now - lastReject >= 5 {
                    guard let top = topFace(committed, mainBodyID) else { throw fail("reject top face missing") }
                    let volBefore = try await workSession.currentVolume()
                    let revBefore = await workSession.currentRevision()
                    let stepsBefore = await workSession.historyStats().steps
                    let badCmd: ModelEdit
                    switch rejectCursor % 3 {
                    case 0:
                        let edgeID = (committed.mesh?.metrics ?? []).first(where: { $0.kind == 1 && $0.body == UInt32(mainBodyID) })?.element ?? top.element
                        badCmd = ModelEdit(op: .fillet, body: mainBodyID, amount: 500, data: [Double(edgeID)])
                    case 1:
                        badCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: -500)
                    default:
                        badCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: Double.nan)
                    }
                    rejectCursor += 1
                    var rejected = false
                    do {
                        _ = try await workSession.apply(badCmd, revision: revBefore, preview: true)
                    } catch {
                        rejected = true
                    }
                    await workSession.discard()
                    let volAfter = try await workSession.currentVolume()
                    let revAfter = await workSession.currentRevision()
                    let stepsAfter = await workSession.historyStats().steps
                    guard rejected, abs(volAfter - volBefore) < 1e-6, revAfter == revBefore, stepsAfter == stepsBefore else {
                        throw fail("expected rejection failed: rejected=\(rejected) volDelta=\(volAfter - volBefore) revDelta=\(revAfter - revBefore) stepDelta=\(stepsAfter - stepsBefore)")
                    }
                    expectedRejects += 1
                    lastReject = now
                }

                // Simulated background/foreground notifications: preview must not auto-commit.
                if now - lastLifecycle >= 15 {
                    guard let top = topFace(committed, mainBodyID) else { throw fail("lifecycle top face missing") }
                    let volBefore = try await workSession.currentVolume()
                    let revBefore = await workSession.currentRevision()
                    let stepsBefore = await workSession.historyStats().steps
                    let pvCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 3)
                    let pv = try await workSession.apply(pvCmd, revision: revBefore, preview: true)
                    preview = pv
                    let center = NotificationCenter.default
                    center.post(name: UIApplication.willResignActiveNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.didEnterBackgroundNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.willEnterForegroundNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.didBecomeActiveNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 80_000_000)
                    lifecycleNotifications += 4
                    let volAfter = try await workSession.currentVolume()
                    let revAfter = await workSession.currentRevision()
                    let stepsAfter = await workSession.historyStats().steps
                    guard abs(volAfter - volBefore) < 1e-6, revAfter == revBefore, stepsAfter == stepsBefore,
                          preview?.id == pv.id else {
                        throw fail("lifecycle notification committed or dropped preview")
                    }
                    preview = nil
                    await workSession.discard()
                    lastLifecycle = now
                }

                // Periodic memory sampling and ~4 s progress snapshot.
                if now - lastMemory >= 2 {
                    let mb = residentMemoryMB()
                    let fp = memoryFootprintMB()
                    residentPeak = max(residentPeak, mb)
                    footprintPeak = max(footprintPeak, fp)
                    memorySamples.append((now - started, fp, mb))
                    lastMemory = now
                }
                if now - lastProgress >= 4 {
                    let h = await workSession.historyStats()
                    writeSoakProgress(
                        "elapsed=\(f1(now - started)) cycles=\(cycles) residentMB=\(f1(residentMemoryMB())) " +
                        "footprintMB=\(f1(memoryFootprintMB())) maxAutoSave=\(f3(maxAutoSaveSeconds)) ops=\(edits) " +
                        "maxGroup=\(f3(maxEditGroupSeconds)) maxWait=\(f3(maxCommitToSaveStartSeconds)) maxWrite=\(f3(maxAutoSaveWriteSeconds)) " +
                        "historySteps=\(h.steps) reopens=\(reopens) expectedRejects=\(expectedRejects)", run: run)
                    lastProgress = now
                }

                try? await Task.sleep(nanoseconds: 20_000_000)
            }

            preview = nil
            edit = nil
            await workSession.discard()
            guard committed.bodies.count == baseBodiesCount,
                  committed.bodies.allSatisfy({ $0.amount != 0 }) else {
                throw fail("end-of-loop body set or visibility drifted: \(committed.bodies.count) vs \(baseBodiesCount)")
            }

            // Final 30-step pushPull ladder + exact 30 undo / 30 redo verification.
            var cursor = committed
            var ladder: [Double] = [cursor.volume]
            for step in 1...30 {
                guard let top = topFace(cursor, mainBodyID) else { throw fail("final ladder top missing") }
                cursor = try await workSession.apply(
                    ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 1),
                    revision: cursor.revision)
                committed = cursor
                ladder.append(cursor.volume)
                guard abs(ladder[step] - ladder[step - 1] - top.size) < max(0.1, top.size * 0.01) else {
                    throw fail("ladder step \(step) delta mismatch")
                }
            }
            var undo30 = 0
            var redo30 = 0
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .undo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[30 - step]) < 0.05 else {
                    throw fail("mixed undo \(step) volume mismatch: \(cursor.volume) vs \(ladder[30 - step])")
                }
            }
            guard await workSession.canRedoNow() else { throw fail("no redo available after 30 undos") }
            undo30 = 1
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .redo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[step]) < 0.05 else {
                    throw fail("mixed redo \(step) volume mismatch: \(cursor.volume) vs \(ladder[step])")
                }
            }
            redo30 = 1

            // Final forced checkpoint and recovery verification.
            let finalSnaps = try await workSession.checkpoint("最终恢复", force: true)
            guard let finalSnap = finalSnaps.first, finalSnaps.count <= 20 else {
                throw fail("final checkpoint failed or unbounded")
            }
            let lastCommitToSave = maxCommitToSaveStartSeconds
            let fs = PlateSession()
            let (finalRecovered, _) = try await fs.load(finalSnap)
            guard abs(finalRecovered.volume - cursor.volume) < 0.05,
                  finalRecovered.bodies.count == cursor.bodies.count else {
                throw fail("final recovery snapshot readback mismatch")
            }

            let endMemory = residentMemoryMB()
            let endFootprint = memoryFootprintMB()
            residentPeak = max(residentPeak, endMemory)
            footprintPeak = max(footprintPeak, endFootprint)
            let elapsed = ProcessInfo.processInfo.systemUptime - started
            memorySamples.append((elapsed, endFootprint, endMemory))
            let historyEnd = await workSession.historyStats()

            // Memory plateau: last-25% time window mean vs 25%-50% time window mean.
            func meanFootprint(_ values: [Double]) -> Double {
                guard !values.isEmpty else { return 0 }
                return values.reduce(0, +) / Double(values.count)
            }
            let lateWindow = memorySamples.filter { $0.t >= 0.75 * elapsed }.map { $0.footprint }
            let midWindow = memorySamples.filter { $0.t >= 0.25 * elapsed && $0.t < 0.50 * elapsed }.map { $0.footprint }
            let quarterCount = max(1, memorySamples.count / 4)
            let lateMean = lateWindow.isEmpty
                ? meanFootprint(memorySamples.suffix(quarterCount).map { $0.footprint })
                : meanFootprint(lateWindow)
            let midMean = midWindow.isEmpty
                ? meanFootprint(memorySamples.prefix(quarterCount).map { $0.footprint })
                : meanFootprint(midWindow)
            let plateauLimit = max(40.0, midMean * 0.25)
            let footprintPlateauOk = (lateMean - midMean) <= plateauLimit ? 1 : 0
            let memoryEndDeltaMB = endFootprint - footprintBaseline
            let autoSaveUnder5 = (maxAutoSaveSeconds < 5 && maxAutoSaveWriteSeconds < 5 && lastCommitToSave < 5) ? 1 : 0

            guard autoSaveUnder5 == 1, undo30 == 1, redo30 == 1, footprintPlateauOk == 1,
                  elapsed >= duration, edits > 0, reopens > 0, exportReadbacks > 0,
                  expectedRejects >= 3, lifecycleNotifications >= 4, checkpoints > 0, recoveryChecks > 0 else {
                throw fail("final gates not met: maxWait=\(f3(maxCommitToSaveStartSeconds)) maxWrite=\(f3(maxAutoSaveWriteSeconds)) maxTotal=\(f3(maxAutoSaveSeconds)) autoSave=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) footprintPlateau=\(footprintPlateauOk) elapsed=\(f2(elapsed))/\(f2(duration)) reopens=\(reopens) exports=\(exportReadbacks) rejects=\(expectedRejects) lifecycle=\(lifecycleNotifications) recoveryChecks=\(recoveryChecks)")
            }

            writeMixedReport(
                "PASS mixedSoak seconds=\(f2(elapsed)) clock=uptime edits=\(edits) cycles=\(cycles) maxGroup=\(f3(maxEditGroupSeconds)) " +
                "autoSaveUnder5=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) " +
                "residentBaselineMB=\(f2(baseline)) residentPeakMB=\(f2(residentPeak)) residentEndMB=\(f2(endMemory)) " +
                "physFootprintBaselineMB=\(f2(footprintBaseline)) physFootprintPeakMB=\(f2(footprintPeak)) physFootprintEndMB=\(f2(endFootprint)) " +
                "historyBaselineSteps=\(historyBaseline.steps) historyEndSteps=\(historyEnd.steps) historyEndBytes=\(historyEnd.bytes) " +
                "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds)) maxCommitToSaveStartSeconds=\(f3(lastCommitToSave)) " +
                "expectedRejects=\(expectedRejects) reopens=\(reopens) exportReadbacks=\(exportReadbacks) " +
                "lifecycleNotifications=\(lifecycleNotifications) lifecycle=simulated-notifications " +
                "memoryEndDeltaMB=\(f2(memoryEndDeltaMB)) footprintPlateauOk=\(footprintPlateauOk) " +
                "footprintMidMeanMB=\(f2(midMean)) footprintLateMeanMB=\(f2(lateMean)) " +
                "checkpoints=\(checkpoints) recoveryChecks=\(recoveryChecks) bodies=\(committed.bodies.count)")
        } catch {
            writeMixedReport("FAIL mixedSoak \(cleanMessage(error.localizedDescription))")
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
        if process.arguments.contains("--show-open-source-licenses") {
            showOpenSourceLicenses = true
            return
        }
        if process.arguments.contains("--show-pattern-icon") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            d.addSegment(from: SketchUV(u: 5, v: 8), to: SketchUV(u: 65, v: 8), through: nil)
            d.addSegment(from: SketchUV(u: 65, v: 8), to: SketchUV(u: 65, v: 42), through: nil)
            d.addSegment(from: SketchUV(u: 65, v: 42), to: SketchUV(u: 5, v: 42), through: nil)
            d.addSegment(from: SketchUV(u: 5, v: 42), to: SketchUV(u: 5, v: 8), through: nil)
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first { d.apply(sketch) }
                d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                d.fitToContent(canvas: canvasSize)
                committed = state
                draft = d
                lastStableDraft = d
                patternMode = .circularPattern
                if process.arguments.contains("--activate-pattern") {
                    try? await Task.sleep(nanoseconds: 300_000_000)
                    profileEdit = ProfileEdit(.circularPattern)
                }
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-ellipse-pad") {
            var d = Draft(plane: 0)
            d.name = "草图 01"
            if let oval = SketchPrimitive.ellipse.profile(from: SketchUV(u: 30, v: 25),
                                                         to: SketchUV(u: 39.1875, v: 31.25)) {
                d.profiles = [oval]
                d.profiles[0].ellipse = SketchEllipse(x: 9.1875, y: 6.25, angle: 0)
                d.profiles[0].start = SketchUV(u: 30, v: 25)
            }
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first { d.apply(sketch) }
                d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                d.fitToContent(canvas: canvasSize)
                committed = state
                draft = d
                lastStableDraft = d
                try? await Task.sleep(nanoseconds: 300_000_000)
                shapeField = .ellipse(.major)
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-planes") { sketchPlaneMode = true }
        if process.arguments.contains("--show-edge-tool") {
            do {
                committed = try await session.sample()
                draft = nil
                lastStableDraft = nil
                camera = Camera(tilt: -0.95)
                if let firstBody = committed.bodies.first(where: { $0.amount != 0 }) {
                    target = firstBody.body
                    var edgeIDs = [PickID]()
                    if let mesh = committed.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"],
                       lines.count % 24 == 0, refs.count == lines.count / 3 {
                        refs.withUnsafeBytes { raw in
                            for i in 0..<(lines.count / 24) {
                                let body = raw.loadUnaligned(fromByteOffset: i * 8, as: UInt32.self)
                                let element = raw.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                                guard body == UInt32(firstBody.body) else { continue }
                                let id = PickID(body, element)
                                if !edgeIDs.contains(id) { edgeIDs.append(id) }
                            }
                        }
                    }
                    selection.kind = .edge
                    selection.multiple = true
                    selection.ids = Array(edgeIDs.prefix(3))
                    pendingEdgeTool = .fillet
                }
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-model-move") || process.arguments.contains("--show-model-pad") {
            do {
                committed = try await session.sample()
                draft = nil
                lastStableDraft = nil
                camera = Camera(tilt: -0.95)
                if let firstBody = committed.bodies.first(where: { $0.amount != 0 }) {
                    target = firstBody.body
                    selection.kind = .body
                    selection.multiple = false
                    selection.ids = [PickID(UInt32(firstBody.body), 0)]
                    var cmd = ModelEdit(op: .move, body: firstBody.body)
                    cmd.vector = SIMD3<Double>(12, 0, 0)
                    edit = cmd
                    if process.arguments.contains("--show-model-pad") {
                        try await Task.sleep(nanoseconds: 450_000_000)
                        modelBuffer = "12.5"
                        modelNumber = ModelNumber(title: "X", unit: "mm", key: \.vector.x)
                    }
                }
            } catch { failure = error.localizedDescription }
            return
        }
        if process.arguments.contains("--show-selected-spline") {
            var d = Draft(plane: 0)
            d.name = "样条模式验证"
            _ = d.applySplineStroke(mode: .fit, stroke: [
                SketchUV(u: -30, v: -12), SketchUV(u: -10, v: 16),
                SketchUV(u: 14, v: -10), SketchUV(u: 34, v: 12)])
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first { d.apply(sketch) }
                d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                d.fitToContent(canvas: canvasSize)
                d.scale *= 0.8
                committed = state
                draft = d
                lastStableDraft = d
            } catch { failure = error.localizedDescription }
            return
        }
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
        if process.arguments.contains("--show-rotated-dimensions") {
            var d = Draft(plane: 0)
            d.name = "旋转标注验证"
            d.addSegment(from: SketchUV(u: -42, v: -24), to: SketchUV(u: 18, v: -24),
                         through: nil, automatic: .horizontal)
            d.constraints.append(SketchConstraint(id: d.nextConstraintID, kind: .length,
                                                  contour: 0, edge: 0, value: 60))
            d.addCircle(center: SketchUV(u: 32, v: 20), radius: 11)
            d.addSegment(from: SketchUV(u: -40, v: 22), to: SketchUV(u: -12, v: 40), through: nil)
            do {
                let state = try await session.applySketch(.put(d))
                if let sketch = state.sketches.first(where: { $0.name == d.name }) {
                    d.apply(sketch)
                }
                d.fitToContent(canvas: canvasSize)
                d.rotation = 0.52
                d.showRelations = true
                d.showDimensions = true
                d.showAllMeasurements = true
                d.labelOffsets[DimensionKey.edge(0, 0, .length)] =
                    d.labelVector(CGPoint(x: 30, y: -72), canvas: canvasSize)
                d.labelOffsets[DimensionKey.edge(1, 0, .radius)] =
                    d.labelVector(CGPoint(x: 64, y: 36), canvas: canvasSize)
                committed = state
                draft = d
                lastStableDraft = d
            } catch { failure = error.localizedDescription }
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
            if process.arguments.contains("--show-constraint-list") {
                try? await Task.sleep(nanoseconds: 300_000_000)
                showConstraintList = true
            }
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
        if process.arguments.contains("--verify-mixed-soak") {
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            await mixedSoakSelfCheck(run)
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
        if process.arguments.contains("--verify-document-routing") {
            let result = FileManager.default.temporaryDirectory
                .appendingPathComponent("document-routing-\(run.uuidString).txt")
            do { try await verifyDocumentRouting().write(to: result, atomically: true, encoding: .utf8) }
            catch { try? "FAIL documentRouting \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8) }
            return
        }
        if process.arguments.contains("--verify-file-delivery") {
            let result = FileManager.default.temporaryDirectory
                .appendingPathComponent("file-delivery-\(run.uuidString).txt")
            do { try await session.verifyFileDelivery().write(to: result, atomically: true, encoding: .utf8) }
            catch { try? "FAIL fileDelivery \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8) }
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
