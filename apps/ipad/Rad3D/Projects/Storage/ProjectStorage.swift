// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
/// Handles project directory listing, trash management, recovery cleanup, and
/// file-level mutations on its own actor so disk I/O never serializes behind
/// OCCT geometry operations on `DocumentSession`.
actor ProjectStorage {
    static let shared = ProjectStorage()

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    private static let staleCleanupLock = NSLock()
    private static var cleanedTestsOnce = false

    private static func cleanStaleTestDirectoriesOnce(in testsFolder: URL, keeping current: UUID) {
        staleCleanupLock.lock()
        let shouldClean = !cleanedTestsOnce
        cleanedTestsOnce = true
        staleCleanupLock.unlock()
        guard shouldClean else { return }
        let fm = FileManager.default
        guard let entries = try? fm.contentsOfDirectory(
            at: testsFolder,
            includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey]
        ) else { return }
        let cutoff = Date().addingTimeInterval(-24 * 3600)
        for entry in entries {
            guard let values = try? entry.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey, .contentModificationDateKey]),
                  values.isDirectory == true, values.isSymbolicLink != true,
                  let id = UUID(uuidString: entry.lastPathComponent), id != current,
                  let modified = values.contentModificationDate, modified < cutoff else { continue }
            try? fm.removeItem(at: entry)
        }
    }
#endif

    static func directory() throws -> URL {
        var folder = try FileManager.default.url(
            for: .applicationSupportDirectory, in: .userDomainMask,
            appropriateFor: nil, create: true
        ).appendingPathComponent("Projects")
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

    static func isCheckpoint(_ url: URL) -> Bool {
        guard let folder = try? directory().appendingPathComponent(".recovery") else { return false }
        return url.deletingLastPathComponent().standardizedFileURL.path == folder.standardizedFileURL.path
    }

    static func recoveryDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".recovery")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        guard try folder.resourceValues(forKeys: [.isSymbolicLinkKey]).isSymbolicLink != true else {
            throw CocoaError(.fileWriteNoPermission)
        }
        return folder
    }

    static func trashDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".trash")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    static func validatedProjectStem(_ raw: String) throws -> String {
        var stem = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if stem.lowercased().hasSuffix(".rad3d") { stem.removeLast(6) }
        guard !stem.isEmpty, !stem.hasPrefix("."), !stem.hasSuffix("."), stem.utf8.count <= 220,
              stem.rangeOfCharacter(from: .controlCharacters.union(CharacterSet(charactersIn: "/\\:*?\"<>|"))) == nil else {
            throw FileIssue.message(.invalidName)
        }
        return stem
    }

    static func projectStem(_ raw: String) -> String {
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

    static func isPlainFile(_ url: URL) -> Bool {
        guard let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else { return false }
        return values.isDirectory == false && values.isSymbolicLink != true
    }

    // Only rotate pairs observed at publication within one live editing session.
    // Neither filenames nor directory timestamps prove ownership or succession.
    struct Checkpoint: Sendable {
        struct Baseline: Decodable, Equatable {
            let documentId, revision, saveId: String
        }
        struct Metadata: Decodable, Equatable {
            let documentId, revision, saveId: String
            let savedBaseline: Baseline?
        }
        let url: URL
        let metadata: Metadata
        var sidecar: URL { url.deletingPathExtension().appendingPathExtension("json") }

        init(_ url: URL) throws {
            let json = url.deletingPathExtension().appendingPathExtension("json")
            guard ProjectStorage.isCheckpoint(url), ProjectStorage.isPlainFile(json),
                  (try json.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? Int.max) <= 1_048_576 else {
                throw CocoaError(.fileReadCorruptFile)
            }
            self.url = url
            metadata = try JSONDecoder().decode(Metadata.self, from: Data(contentsOf: json))
        }

        func continues(_ older: Self) -> Bool {
            guard let revision = UInt64(metadata.revision), let previous = UInt64(older.metadata.revision) else { return false }
            return metadata.documentId == older.metadata.documentId && metadata.savedBaseline == older.metadata.savedBaseline
                && metadata.saveId != older.metadata.saveId && revision >= previous
        }

        func intact() -> Bool {
            guard ProjectStorage.isPlainFile(url), (try? Self(url).metadata) == metadata else { return false }
            return (try? Rad3DCoreBridge().openCheckpoint(url.path).documentID) == metadata.documentId
        }
    }

    func finishCheckpoint(_ current: Checkpoint, replacing old: Checkpoint?) throws -> [URL] {
        let fm = FileManager.default
        if let old, current.continues(old), current.url != old.url,
           !fm.fileExists(atPath: old.url.path + ".bak"), current.intact(), old.intact() {
            try fm.removeItem(at: old.url)
            try fm.removeItem(at: old.sidecar)
        }
        return try snapshots()
    }

    func snapshots() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(
            at: Self.recoveryDirectory(),
            includingPropertiesForKeys: [.contentModificationDateKey, .isDirectoryKey, .isSymbolicLinkKey]
        )
        // Keep orphaned snapshots available for rescue, behind complete pairs.
        let sidecars = Set(files.filter { $0.pathExtension == "json" && Self.isPlainFile($0) }
            .map { $0.deletingPathExtension().lastPathComponent })
        return files.filter { url in
            url.pathExtension == "rad3d" && Self.isPlainFile(url)
        }.sorted {
            let paired = sidecars.contains($0.deletingPathExtension().lastPathComponent)
            if paired != sidecars.contains($1.deletingPathExtension().lastPathComponent) { return paired }
            let a = try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate
            let b = try? $1.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate
            if (a ?? .distantPast) != (b ?? .distantPast) { return (a ?? .distantPast) > (b ?? .distantPast) }
            return $0.lastPathComponent > $1.lastPathComponent
        }
    }

    func projects() throws -> [URL] {
        try FileManager.default.contentsOfDirectory(at: Self.directory(), includingPropertiesForKeys: nil,
                                                   options: .skipsHiddenFiles)
            .filter { $0.pathExtension == "rad3d" && !$0.hasDirectoryPath }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    func folders() throws -> [URL] {
        let entries = try FileManager.default.contentsOfDirectory(
            at: Self.directory(),
            includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey],
            options: .skipsHiddenFiles
        )
        return entries.filter { url in
            guard let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else {
                return false
            }
            return values.isDirectory == true && values.isSymbolicLink != true
        }.sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    func createFolder(named raw: String) throws -> URL {
        let name = Self.projectStem(raw)
        let target = try Self.directory().appendingPathComponent(name, isDirectory: true)
        if FileManager.default.fileExists(atPath: target.path) {
            throw FileIssue.message(.duplicateName)
        }
        try FileManager.default.createDirectory(at: target, withIntermediateDirectories: false)
        return target
    }

    func trashedProjects() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(
            at: Self.trashDirectory(),
            includingPropertiesForKeys: nil,
            options: .skipsHiddenFiles
        )
        return files.filter { $0.pathExtension == "rad3d" }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    // Called only after the candidate session has decoded this exact snapshot.
    func publishProject(_ document: StagedDocument) throws -> URL {
        guard document.mode == .project else { throw FileIssue.message(.projectType) }
        let base = Self.projectStem(document.url.deletingPathExtension().lastPathComponent)
        let folder = try Self.directory()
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

    /// Copies an existing project into a uniquely named sibling. The source
    /// file is not modified and the live project association stays untouched.
    func copyProject(_ url: URL) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let base = Self.projectStem(url.deletingPathExtension().lastPathComponent) + "-副本"
        var destination = try Self.directory().appendingPathComponent(base).appendingPathExtension("rad3d")
        var suffix = 2
        while fm.fileExists(atPath: destination.path) {
            destination = try Self.directory().appendingPathComponent("\(base)\(suffix)")
                .appendingPathExtension("rad3d")
            suffix += 1
        }
        let source = try Rad3DCoreBridge().openProject(url.path)
        _ = try source.saveIndependentProject(destination.path)
        return destination
    }

    /// Renames a project file in place. An existing sibling name is rejected
    /// rather than overwritten; the caller updates `file` if it was open.
    func renameProject(_ url: URL, to raw: String) throws -> URL {
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path), url.pathExtension.lowercased() == "rad3d" else {
            throw CocoaError(.fileNoSuchFile)
        }
        let stem = try Self.validatedProjectStem(raw)
        let destination = try Self.directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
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
        let trash = try Self.trashDirectory()
        let base = Self.projectStem(url.deletingPathExtension().lastPathComponent)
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
        let base = Self.projectStem(url.deletingPathExtension().lastPathComponent)
        var destination = try Self.directory().appendingPathComponent(base).appendingPathExtension("rad3d")
        var suffix = 2
        while fm.fileExists(atPath: destination.path) {
            destination = try Self.directory().appendingPathComponent("\(base)-已恢复\(suffix)")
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
              sameFilePath(url.deletingLastPathComponent(), try Self.trashDirectory()) else {
            throw CocoaError(.fileNoSuchFile)
        }
        try fm.removeItem(at: url)
    }

    func emptyTrash() throws {
        for url in try trashedProjects() { try permanentlyDeleteTrash(url) }
    }
}
#endif
