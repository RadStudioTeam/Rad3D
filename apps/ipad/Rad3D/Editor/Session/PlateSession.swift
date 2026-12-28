import Foundation
import simd

#if !UI_PREVIEW
struct PlateState {
    var stage = 0
    var revision: UInt64 = 0
    var canRedo = false
    var canUndo = false
    var mesh: SceneMesh?
    var volume = 0.0
    var dimensions = ""
    var items: [ModelItem] = []
    var sketches: [SketchSnapshot] = [] {
        didSet { worldMesh = Self.computeWorldMesh(from: sketches) }
    }
    private(set) var worldMesh: SceneMesh
    var bodies: [ModelItem] { items.filter { $0.feature == 0 } }
    let id = UUID()

    init(stage: Int = 0, revision: UInt64 = 0, canRedo: Bool = false, canUndo: Bool = false,
         mesh: SceneMesh? = nil, volume: Double = 0.0, dimensions: String = "",
         items: [ModelItem] = [], sketches: [SketchSnapshot] = []) {
        self.stage = stage
        self.revision = revision
        self.canRedo = canRedo
        self.canUndo = canUndo
        self.mesh = mesh
        self.volume = volume
        self.dimensions = dimensions
        self.items = items
        self.sketches = sketches
        self.worldMesh = Self.computeWorldMesh(from: sketches)
    }

    static func computeWorldMesh(from sketches: [SketchSnapshot]) -> SceneMesh {
        var low = SIMD3<Double>(repeating: .infinity)
        var high = SIMD3<Double>(repeating: -.infinity)
        for sketch in sketches where sketch.visible {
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
}

struct PlateCommand: Equatable {
    let action: Int
    let revision: UInt64
    let values: [Double]
}

struct PreparedOpen {
    let systemSource: URL?
    let document: StagedDocument
    let session: PlateSession
    let state: PlateState
    let values: [[String]]
}

actor PlateSession {
    let storage: ProjectStorage
    private let sketchDecoder = JSONDecoder()
    private let sketchEncoder = JSONEncoder()
    private var cachedSketches: (json: String, snapshots: [SketchSnapshot])?
    var core = Rad3DCoreBridge()
    var dimensions = ""
    var pending: (PlateCommand, Rad3DCoreBridge, PlateState)?
    var candidate: (ModelEdit, Rad3DCoreBridge, PlateState)?
    private var recentCheckpoints: [ProjectStorage.Checkpoint] = []
    var recovery: (url: URL, revision: UInt64)? {
        didSet { if recovery == nil { recentCheckpoints.removeAll() } }
    }
    var checkpointSerial = 0

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    var simulateFullDisk = false
    func failNextCheckpoint() { simulateFullDisk = true }
#endif

    init(storage: ProjectStorage = .shared) {
        self.storage = storage
    }

    func discard() { pending = nil; candidate = nil }

    func sketchSnapshots(_ bridge: Rad3DCoreBridge) throws -> [SketchSnapshot] {
        let json = try bridge.sketchesJSON()
        if let cached = cachedSketches, cached.json == json {
            return cached.snapshots
        }
        let decoded = try sketchDecoder.decode([SketchSnapshot].self, from: Data(json.utf8))
        cachedSketches = (json, decoded)
        return decoded
    }

    func snapshot(_ next: Rad3DCoreBridge, lightweight: Bool = false) throws -> PlateState {
        let sketches = try sketchSnapshots(next)
        if lightweight {
            return PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                              sketches: sketches)
        }
        let items = try next.items().map(ModelItem.init)
        let visible = items.contains { $0.feature == 0 && $0.amount != 0 }
        return PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                          mesh: visible ? SceneMesh(revision: next.revision(), buffers: try next.scene()) : nil,
                          volume: try next.volume().doubleValue,
                          dimensions: AppText.format("%ld bodies", next.bodyCount()),
                          items: items, sketches: sketches)
    }

    func apply(_ edit: ModelEdit, revision: UInt64, preview: Bool = false) throws -> PlateState {
        try Task.checkCancellation()
        guard revision == core.revision() else { throw CocoaError(.fileWriteFileExists) }
        if candidate?.0 != edit {
            let next: Rad3DCoreBridge
            if let input = edit.repairInput {
                candidate = nil
                guard preview, let choice = edit.repairChoice, input.eligible.contains(choice) else {
                    throw CocoaError(.coderInvalidValue)
                }
                var selection = choice.selection
                selection.value = edit.amount
                let json = String(decoding: try JSONEncoder().encode(selection), as: UTF8.self)
                next = try core.rebindPreview(json, revision: revision)
            } else if edit.op == .sweep {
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
                    userInfo: [NSLocalizedDescriptionKey: AppText.text("This operation cannot use a sketch object")])
                }
                // Through cut ignores the extrusion extent and uses `reverse` for
                // direction, but the C entry point still rejects a zero extent.
                // CutDepth uses |amount| as depth along -normal (`reverse` toggles
                // direction), so an explicit .cut removes depth |amount| into the
                // target along -normal and never double-negates signed drags.
                let formAmount = edit.op == .through && abs(edit.amount) < 1e-7 ? 1.0 : edit.amount
                let formReverse = edit.op == .cut ? false : edit.amount < 0
                next = try core.formSketch(NSInteger(edit.sketchId), contour: edit.contour, operation: NSInteger(operation),
                                           form: edit.op == .revolve ? 1 : 0, amount: formAmount,
                                           reverse: formReverse, body: NSInteger(edit.body),
                                           revision: revision)
            } else {
                next = try core.edit(edit.native, revision: revision, values: edit.data.map { NSNumber(value: $0) })
            }
            candidate = (edit, next, try snapshot(next))
        }
        try Task.checkCancellation()
        guard let (_, next, state) = candidate else { throw CancellationError() }
        if !preview {
            if edit.repairInput != nil {
                defer { discard() }
                try core.applyRebind(next)
            } else { core = next; discard() }
        }
        return state
    }

    func repairInputs() throws -> [ReferenceDiagnosis.Input] {
        let report = try JSONDecoder().decode(ReferenceDiagnosis.self, from: Data(core.referenceDiagnosis().utf8))
        guard report.version == 1 else { throw CocoaError(.coderInvalidValue) }
        return report.inputs
    }

    func applySketch(_ command: SketchCommand, previewOnly: Bool = false, baseRevision: UInt64? = nil) throws -> PlateState {
        try Task.checkCancellation()
        let data = try sketchEncoder.encode(command)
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

    func dependenciesJSON() throws -> String {
        try core.dependenciesJSON()
    }
    func affectedFeaturesJSON(kind: Int, id: Int) throws -> String {
        try core.affectedFeaturesJSON(forKind: kind, id: id)
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func projectDirectoryURL() throws -> URL { try ProjectStorage.directory() }
    func recoveryDirectoryURL() throws -> URL { try ProjectStorage.recoveryDirectory() }

    func timedCheckpoint() async throws -> (start: TimeInterval, end: TimeInterval, files: [URL]) {
        let start = ProcessInfo.processInfo.systemUptime
        let files = try await checkpoint("自动保存", force: true)
        return (start, ProcessInfo.processInfo.systemUptime, files)
    }

    nonisolated func importProject(from source: URL) async throws -> URL {
        let staged = try StagedDocument.read(source, expected: .project)
        _ = try Rad3DCoreBridge().openProject(staged.url.path)
        return try await storage.publishProject(staged)
    }
#endif

    func historyStats() -> (steps: Int, bytes: UInt64) {
        (core.historySteps, core.historyBytes)
    }

    func currentRevision() -> UInt64 { core.revision() }
    func currentVolume() throws -> Double { try core.volume().doubleValue }
    func canRedoNow() -> Bool { core.canRedo }
    func canUndoNow() -> Bool { core.canUndo }
    func recoverySnapshotRevision() -> UInt64? { recovery?.revision }
    func recoverySnapshotURL() -> URL? { recovery?.url }

    // MARK: Nonisolated storage delegation (runs on ProjectStorage actor)

    nonisolated func snapshots() async throws -> [URL] { try await storage.snapshots() }
    nonisolated func projects() async throws -> [URL] { try await storage.projects() }
    nonisolated func folders() async throws -> [URL] { try await storage.folders() }
    nonisolated func createFolder(named raw: String) async throws -> URL { try await storage.createFolder(named: raw) }
    nonisolated func trashedProjects() async throws -> [URL] { try await storage.trashedProjects() }
    nonisolated func publishProject(_ document: StagedDocument) async throws -> URL { try await storage.publishProject(document) }
    nonisolated func copyProject(_ url: URL) async throws -> URL { try await storage.copyProject(url) }
    nonisolated func renameProject(_ url: URL, to raw: String) async throws -> URL { try await storage.renameProject(url, to: raw) }
    nonisolated func moveProjectToTrash(_ url: URL) async throws -> URL { try await storage.moveProjectToTrash(url) }
    nonisolated func restoreProject(_ url: URL) async throws -> URL { try await storage.restoreProject(url) }
    nonisolated func permanentlyDeleteTrash(_ url: URL) async throws { try await storage.permanentlyDeleteTrash(url) }
    nonisolated func emptyTrash() async throws { try await storage.emptyTrash() }

    /// Writes an immutable recovery snapshot without overwriting a manual
    /// project file. Empty documents keep the last non-empty recovery copy.
    /// At most 20 newest snapshots are retained and `.bak` companions are removed
    /// only after a successful save; failed writes leave previous copies intact.
    @discardableResult
    func checkpoint(_ title: String, force: Bool = false) async throws -> [URL] {
        let fm = FileManager.default
        let folder = try ProjectStorage.recoveryDirectory()
        if let previous = recovery, !fm.fileExists(atPath: previous.url.path) { recovery = nil }
        if !force, let previous = recovery, previous.revision == core.revision() {
            return try await storage.snapshots()
        }
        // A body already proves the document is nonempty. Avoid serializing
        // and decoding all sketches on each solid-model checkpoint.
        if core.bodyCount() == 0, try sketchSnapshots(core).isEmpty {
            return try await storage.snapshots()
        }
        checkpointSerial &+= 1
        let datePart = Date().formatted(.dateTime.month().day().hour().minute().second())
            .replacingOccurrences(of: "/", with: "-").replacingOccurrences(of: ":", with: "-")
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
        try core.saveCheckpoint(url.path)
        recovery = (url, core.revision())
        let current = try ProjectStorage.Checkpoint(url)
        if let last = recentCheckpoints.last, !current.continues(last) {
            recentCheckpoints.removeAll()
        }
        recentCheckpoints.append(current)
        let expired = recentCheckpoints.count > 20 ? recentCheckpoints.removeFirst() : nil
        return try await storage.finishCheckpoint(current, replacing: expired)
    }

    func documentID() -> String { core.documentID }

    func saveAs(_ name: String, sourceID: String, revision: UInt64) throws -> URL {
        guard core.documentID == sourceID, core.revision() == revision else { throw CancellationError() }
        let stem = try ProjectStorage.validatedProjectStem(name)
        let url = try ProjectStorage.directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        // Publish and adopt in the same actor turn. A failed write leaves every
        // part of the live session, including recovery and previews, intact.
        core = try core.saveIndependentProject(url.path)
        recovery = nil
        discard()
        return url
    }

    func save(_ name: String, diskRevision: UInt64?) throws -> URL {
        let stem = try ProjectStorage.validatedProjectStem(name)
        let url = try ProjectStorage.directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        return try save(to: url, diskRevision: diskRevision)
    }

    func save(to url: URL, diskRevision: UInt64?) throws -> URL {
        guard url.pathExtension.lowercased() == "rad3d" else {
            throw NSError(domain: "Rad3D", code: 3, userInfo: [NSLocalizedDescriptionKey: AppText.text("Project file extension must be .rad3d")])
        }
        if diskRevision == nil && FileManager.default.fileExists(atPath: url.path) {
            throw FileIssue.message(.duplicateName)
        }
        try core.saveProject(url.path, create: diskRevision == nil, revision: diskRevision ?? 0)
        recentCheckpoints.removeAll()
        return url
    }

    /// Writes a self-contained project snapshot to a temporary file suitable
    /// for UIDocumentPicker export. The live project and its file association
    /// are unchanged; a cancelled or failed picker leaves the original intact.
    func exportProjectCopy(named name: String) throws -> URL {
        let folder = FileManager.default.temporaryDirectory
            .appendingPathComponent("rad3d-export-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
        let url = folder.appendingPathComponent(ProjectStorage.projectStem(name)).appendingPathExtension("rad3d")
        do {
            _ = try core.saveIndependentProject(url.path)
            return url
        } catch {
            try? FileManager.default.removeItem(at: folder)
            throw error
        }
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
                          userInfo: [NSLocalizedDescriptionKey: AppText.text("Choose a .step or .stp file")])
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
                          userInfo: [NSLocalizedDescriptionKey: AppText.text("Choose a .stl file")])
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
                               dimensions: AppText.format("%ld bodies (STL mesh)", next.bodyCount()),
                               items: items, sketches: sketches)
        core = next
        recovery = nil
        discard()
        return state
    }

    func meshVolume(_ mesh: SceneMesh) -> Double {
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

    func load(_ url: URL) throws -> (PlateState, [[String]]) {
        let opened = try ProjectStorage.isCheckpoint(url)
            ? core.openCheckpoint(url.path) : core.openProject(url.path)
        let p = opened.plateValues.map { $0.doubleValue }
        if p.isEmpty {
            let state = try snapshot(opened)
            core = opened
            recovery = nil
            discard()
            return (state, [["80", "50", "6"], ["40", "25", "10"], ["3"]])
        }
        guard p.count >= 3 else { throw CocoaError(.fileReadCorruptFile) }
        let size = p.prefix(3).map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
        var state = try snapshot(opened)
        state.stage = opened.stage
        state.dimensions = size
        let hole = p.count >= 6 ? Array(p[3...5]) : [p[0] / 2, p[1] / 2, min(10, min(p[0], p[1]) / 2)]
        let params = [Array(p.prefix(3)), hole, [p.count == 7 ? p[6] : 3]].map { $0.map { String($0) } }
        core = opened
        recovery = nil
        dimensions = size
        discard()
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
            throw NSError(domain: "Rad3D", code: 2, userInfo: [NSLocalizedDescriptionKey: AppText.text("The project was updated. Confirm again.")])
        }
        if pending?.0 != command {
            let v = command.values + [0, 0, 0]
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
}
#endif
