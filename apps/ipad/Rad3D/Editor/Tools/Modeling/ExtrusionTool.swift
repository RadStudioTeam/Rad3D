// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

#if !UI_PREVIEW
/// Convert a selection or a draft into tool input. Geometry and candidate
/// ownership stay with the document. Support is only used for the picked sketch.
enum ExtrusionTool {
    struct InvalidInput: LocalizedError {
        let message: String
        var errorDescription: String? { message }
    }

    static func fromDraft(_ d: Draft, operation op: Operation, region selectedRegion: Int?,
                          body: Int32) throws -> ModelEdit {
        var cmd = ModelEdit(op: op, body: body)
        guard d.id != 0 else { throw InvalidInput(message: AppText.text("Draw a sketch with Apple Pencil first")) }
        guard d.ready else { throw InvalidInput(message: AppText.text("Close all sketch profiles first")) }
        let formable = d.profiles.indices.filter {
            d.profiles[$0].closed && !d.profiles[$0].isConstruction
        }
        if d.paused {
            guard let region = selectedRegion, formable.contains(region) else {
                throw InvalidInput(message: AppText.text("Select a closed region first, then choose Extrude/Cut"))
            }
            cmd.contour = region
        } else if formable.isEmpty {
            throw InvalidInput(message: AppText.text("There is no normal closed profile to form"))
        } else if formable.count > 1 {
            throw InvalidInput(message: AppText.text("Exit the sketch, then select the region to form"))
        } else { cmd.contour = formable[0] }
        cmd.sketchId = d.id
        if d.planeIndex == 3, d.support.x != 0 {
            cmd.body = Int32(d.support.x)
            cmd.face = Int32(d.support.y)
        }
        RotationTool.initialize(&cmd)
        return cmd
    }

    static func fromRegion(_ sketch: SketchSnapshot, profile: Int, operation op: Operation,
                           body: Int32, support: PickID) -> ModelEdit {
        var cmd = ModelEdit(op: op, body: body)
        cmd.sketchId = sketch.id
        cmd.contour = profile
        RotationTool.initialize(&cmd)
        if op == .extrude, support.x != 0 {
            cmd.body = Int32(support.x)
            cmd.face = Int32(support.y)
            cmd.op = .join
        }
        return cmd
    }

    static func adjust(_ cmd: inout ModelEdit, distance: Double) {
        guard distance.isFinite else { return }
        // Face-anchored extrusion/join/cut arrows follow the signed direction:
        // outward along the face normal adds material (.join), inward cuts into
        // the body (.cut, IPAD-003). Explicit region .cut/.through/.pushPull keep
        // the user's chosen op; core validates direction and refuses air cuts.
        if cmd.face != 0, cmd.op == .join || cmd.op == .cut || cmd.op == .extrude {
            cmd.op = distance < 0 ? .cut : .join
        }
        cmd.amount = distance
    }

    static func validExtent(_ command: ModelEdit) -> Bool {
        guard command.amount.isFinite else { return false }
        switch command.op {
        case .extrude, .join, .cut: return command.amount != 0
        default: return true
        }
    }
}

extension ContentView {
    func beginRegion(_ op: Operation, sketch explicitSketch: SketchSnapshot? = nil,
                             profile explicitProfile: Int? = nil, point: SketchUV? = nil) {
        guard !busy, !saving else { return }
        if pairMode { stopProfilePair(clearFailure: false) }
        guard let sketch = explicitSketch ?? regionSketch else {
            failure = AppText.text("Select a closed sketch region first")
            return
        }
        let profile = explicitProfile ?? regionProfile
        guard sketch.profiles.indices.contains(profile), sketch.profiles[profile].closed,
              !sketch.profiles[profile].isConstruction else {
            failure = AppText.text("This region is not closed and cannot be formed")
            return
        }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = AppText.text("There is no body to cut or fuse. Extrude a body first.")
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
        let support = regionSketchID == sketch.id ? regionSupport : .zero
        edit = ExtrusionTool.fromRegion(sketch, profile: profile, operation: op, body: currentBody, support: support)
    }

    func changeDistance(_ distance: Double) {
        guard var command = edit, inlineDistance, !busy, !saving else { return }
        ExtrusionTool.adjust(&command, distance: distance)
        edit = command
    }

    func setRegionOp(_ op: Operation) {
        guard !busy, !saving, var cmd = edit, cmd.sketchId != 0 else { return }
        if [.join, .cut, .through].contains(op) && currentBody <= 0 {
            failure = AppText.text("There is no body to cut or fuse. Extrude a body first.")
            return
        }
        cmd.op = op
        RotationTool.initialize(&cmd)
        failure = nil
        edit = cmd
    }
}
#endif
