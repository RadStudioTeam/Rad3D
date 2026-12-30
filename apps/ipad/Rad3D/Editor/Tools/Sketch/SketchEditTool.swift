// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
/// SwiftUI owns the task lifetime. Only the current draft can hand its
/// candidate to the writer, even across reopenings at the same revision.
@MainActor
struct SketchEditTool {
    enum Kind { case profile, dimension }
    let kind: Kind
    let owner: ProjectCoordinator
    let revision: UInt64
    let ticket: PreviewCoordinator.Ticket

    init(_ kind: Kind, in store: EditorStore) {
        self.kind = kind
        owner = store.origin
        revision = store.state.revision
        ticket = store.previews.begin(.sketch, in: store.session)
    }

    func current(in store: EditorStore) -> Bool {
        owner.matches(store.session, store.state) && store.previews.accepts(ticket)
    }

    func preview(_ command: SketchCommand, in store: EditorStore) async throws -> PlateState {
        guard current(in: store) else { throw CancellationError() }
        let result = try await owner.source.applySketch(command, previewOnly: true,
                                                       baseRevision: revision, ticket: ticket.id)
        try Task.checkCancellation()
        guard current(in: store) else {
            await owner.source.discard(ticket: ticket.id)
            throw CancellationError()
        }
        return result
    }

    func take(in store: EditorStore) -> Bool {
        guard current(in: store) else { return false }
        store.previews.cancel(.sketch, accepting: true)
        return true
    }
}

extension ContentView {
    func cancelSketchPreview(_ kind: SketchEditTool.Kind) {
        guard sketchTool?.kind == kind else { return }
        editor.previews.cancel(.sketch)
        sketchTool = nil
    }
}
#endif
