// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

#if !UI_PREVIEW
enum HistoryTool {
    static func feature(_ item: ModelItem) -> ModelEdit? {
        guard item.feature != 0, let op = item.operation else { return nil }
        switch op {
        case .width, .height, .diameter:
            return ModelEdit(op: op, face: item.feature, amount: item.amount)
        case .extrude, .join, .cut, .chamfer, .fillet, .pushPull:
            return ModelEdit(op: .update, face: item.feature, amount: item.amount)
        default: return nil
        }
    }

    static func sketchID(_ active: Draft, redo: Bool) -> Int32? {
        let id = redo ? (active.firstStrokeRedoID ?? active.id) : active.id
        return id != 0 && (redo || !active.profiles.isEmpty) ? id : nil
    }
}

extension ContentView {
    func editFeature(_ item: ModelItem, from source: ProjectCoordinator) {
        guard !busy, !saving, source.matches(session, committed),
              let command = HistoryTool.feature(item) else { return }
        releaseModelPreviews()
        showLibrary = false
        edit = command
    }

    func stepHistory(redo: Bool, active: Draft?) {
        guard !busy, !saving, redo ? committed.canRedo : committed.canUndo else { return }
        let sketchID = active.flatMap { HistoryTool.sketchID($0, redo: redo) }
        guard active == nil || sketchID != nil else { return }
        let source = editor.origin
        let previousMesh = committed.mesh ?? worldMesh
        releaseModelPreviews()
        edit = nil
        busy = true
        failure = nil
        message = ""
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await editor.history(redo: redo, from: source)
                if var updated = active, let sketchID {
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
                } else {
                    if draft == nil, let next = state.mesh {
                        camera.reframe(from: previousMesh, to: next, viewport: canvasSize)
                    }
                    clearSelectionAndResidualModes(clearEdgeTool: true)
                    regionSketchID = nil
                }
                await checkpoint(force: active == nil)
            } catch {
                guard source.matches(session, committed) else { return }
                failure = localizedCoreMessage(error)
            }
        }
    }
}
#endif
