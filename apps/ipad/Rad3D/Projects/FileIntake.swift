// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation
import UniformTypeIdentifiers

enum ImportMode {
    case project, step

    var contentTypes: [UTType] {
        switch self {
        case .project: return [UTType(exportedAs: "org.rad3d.project")]
        case .step:
            // Providers may use their own registered STEP identifiers.
            var types = [UTType(importedAs: "org.rad3d.step")]
            for ext in ["step", "stp"] {
                for type in UTType.types(tag: ext, tagClass: .filenameExtension, conformingTo: .data)
                    where !type.isDynamic && !types.contains(type) {
                    types.append(type)
                }
            }
            return types
        }
    }

    static func resolve(_ url: URL, expected: ImportMode?, reported: UTType?) throws -> ImportMode {
        guard url.isFileURL else { throw FileIssue.message(.invalidType) }
        let mode: ImportMode
        switch url.pathExtension.lowercased() {
        case "rad3d": mode = .project
        case "stp", "step": mode = .step
        default: throw FileIssue.message(.invalidType)
        }
        if let expected, expected != mode {
            throw FileIssue.message(expected == .project ? .projectType : .stepType)
        }
        if let reported, !reported.isDynamic,
           ![UTType.item, .data, .content].contains(reported),
           !mode.contentTypes.contains(where: { reported.conforms(to: $0) }) {
            throw FileIssue.message(.invalidType)
        }
        return mode
    }
}

/// Owns only the app's private copy. Provider access never spans a confirmation dialog.
final class StagedDocument {
    let url: URL
    let mode: ImportMode
    private let folder: URL

    private init(url: URL, mode: ImportMode, folder: URL) {
        self.url = url
        self.mode = mode
        self.folder = folder
    }

    // SwiftUI can retain a previous @State value across a dismissal animation.
    func removeCopy() { try? FileManager.default.removeItem(at: folder) }
    deinit { removeCopy() }

    static func read(_ source: URL, expected: ImportMode?) throws -> StagedDocument {
        let mode = try ImportMode.resolve(source, expected: expected, reported: nil)
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        let fm = FileManager.default
        let folder = fm.temporaryDirectory.appendingPathComponent("open-" + UUID().uuidString, isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: false)
        let staged = StagedDocument(url: folder.appendingPathComponent(source.lastPathComponent),
                                    mode: mode, folder: folder)
        var coordinationError: NSError?
        var result: Result<Void, Error> = .failure(FileIssue.message(.unreadable))
        NSFileCoordinator().coordinate(readingItemAt: source, options: [], error: &coordinationError) { readable in
            result = Result {
                let info = try readable.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey, .contentTypeKey])
                guard info.isRegularFile == true, info.isSymbolicLink != true else {
                    throw FileIssue.message(.invalidType)
                }
                _ = try ImportMode.resolve(source, expected: mode, reported: info.contentType)
                try fm.copyItem(at: readable, to: staged.url)
                // A read-only provider must still yield an editable local project.
                try fm.setAttributes([.posixPermissions: 0o600], ofItemAtPath: staged.url.path)
            }
        }
        if let coordinationError { throw coordinationError }
        try result.get()
        return staged
    }
}
