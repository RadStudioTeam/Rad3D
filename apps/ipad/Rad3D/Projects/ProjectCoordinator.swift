// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
/// Bind an operation to one open instance and one published snapshot.
/// Distinct openings of the same file can have identical revisions.
struct ProjectCoordinator {
    let source: DocumentSession
    private let snapshotID: UUID

    init(session: DocumentSession, state: PlateState) {
        source = session
        snapshotID = state.id
    }

    func matches(_ session: DocumentSession, _ state: PlateState) -> Bool {
        source === session && snapshotID == state.id
    }

    func validate(_ session: DocumentSession, _ state: PlateState) throws {
        guard matches(session, state) else { throw CancellationError() }
    }

    struct CheckpointReply {
        let owner: ProjectCoordinator
        let result: Result<(urls: [URL], revision: UInt64?), Error>
    }

    func checkpoint(_ title: String, force: Bool) async -> CheckpointReply {
        do {
            let urls = try await source.checkpoint(title, force: force)
            let revision = await source.recoverySnapshotRevision()
            return CheckpointReply(owner: self, result: .success((urls, revision)))
        } catch {
            return CheckpointReply(owner: self, result: .failure(error))
        }
    }

    struct Opened {
        let session: DocumentSession
        let state: PlateState
        let values: [[String]]
    }

    func prepare(_ url: URL?, step: Bool = false) async throws -> Opened {
        let next = DocumentSession(storage: source.storage)
        if let url, !step {
            let (state, values) = try await next.load(url)
            return Opened(session: next, state: state, values: values)
        }
        let state: PlateState
        if let url { state = try await next.importStep(from: url) }
        else { state = PlateState() }
        return Opened(session: next, state: state, values: PlateRecipe.defaults)
    }

    func prepare(_ document: StagedDocument, systemSource: URL?) async throws -> PreparedOpen {
        do {
            let opened = try await prepare(document.url, step: document.mode == .step)
            return PreparedOpen(owner: self, systemSource: systemSource, document: document, opened: opened)
        } catch is CancellationError { throw CancellationError() }
        catch { throw FileIssue.diagnostic(.invalidData, error) }
    }
}

/// Own the private copy until the user confirms or cancels the switch.
struct PreparedOpen {
    let owner: ProjectCoordinator
    let systemSource: URL?
    let document: StagedDocument
    let opened: ProjectCoordinator.Opened

    func publish() async throws -> URL? {
        guard document.mode == .project else { return nil }
        return try await opened.session.publishProject(document)
    }
}
#endif
