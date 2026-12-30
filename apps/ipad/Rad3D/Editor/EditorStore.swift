// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

#if !UI_PREVIEW
/// Publishes the actor and its visible snapshot together, on the main actor.
/// The session owns all geometry and undo state. Tools own their drafts.
@MainActor
final class EditorStore: ObservableObject {
    private struct Workspace {
        let session: DocumentSession
        let state: PlateState
    }
    @Published private var workspace = Workspace(session: DocumentSession(), state: PlateState())
    let previews = PreviewCoordinator()
    var session: DocumentSession { workspace.session }
    var state: PlateState { workspace.state }
    var origin: ProjectCoordinator { ProjectCoordinator(session: session, state: state) }

    func install(_ session: DocumentSession, state: PlateState) {
        previews.cancelAll()
        workspace = Workspace(session: session, state: state)
    }

    private func publish(_ next: PlateState, from source: ProjectCoordinator) throws -> PlateState {
        try source.validate(session, state)
        install(source.source, state: next)
        return next
    }

    func history(redo: Bool, from source: ProjectCoordinator) async throws -> PlateState {
        try source.validate(session, state)
        guard redo ? state.canRedo : state.canUndo else { throw CancellationError() }
        previews.cancelAll()
        let command = ModelEdit(op: redo ? .redo : .undo)
        let next = try await source.source.apply(command, revision: state.revision)
        return try publish(next, from: source)
    }

    func execute(_ command: ModelEdit, from source: ProjectCoordinator, previewID: UUID?) async throws -> PlateState {
        try source.validate(session, state)
        let revision = state.revision
        let next: PlateState
        if let previewID {
            next = try await source.source.confirm(command, revision: revision, snapshotID: previewID)
        } else {
            guard command.op == .visibility else { throw CancellationError() }
            next = try await source.source.apply(command, revision: revision)
        }
        return try publish(next, from: source)
    }

    func sketch(_ command: SketchCommand, from source: ProjectCoordinator, proposal: SketchEditTool? = nil) async throws -> PlateState {
        try source.validate(session, state)
        let next: PlateState
        if let proposal {
            try proposal.owner.validate(session, state)
            next = try await source.source.confirmSketch(command, revision: proposal.revision, ticket: proposal.ticket.id)
        } else {
            next = try await source.source.applySketch(command, baseRevision: state.revision)
        }
        return try publish(next, from: source)
    }

    func appendStep(_ url: URL) async throws -> PlateState {
        let source = origin
        let next = try await source.source.importStep(from: url)
        return try publish(next, from: source)
    }
}
#endif
