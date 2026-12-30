// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
/// Revolve uses the sketch U axis. Body rotation uses a world axis through
/// a point, or one selected edge. The kernel verifies the actual geometry.
enum RotationTool {
    static func initialize(_ command: inout ModelEdit) {
        switch command.op {
        case .rotate, .rotateEdge: command.amount = 45
        case .revolve: command.amount = 360
        default: break
        }
    }

    static func selectAxis(_ selection: Selection, for command: inout ModelEdit) -> Bool {
        guard command.op == .rotateEdge, selection.kind == .edge,
              selection.ids.count == 1, let edge = selection.ids.first,
              let body = Int32(exactly: edge.x), body > 0,
              let index = Int32(exactly: edge.y), index > 0 else { return false }
        command.body = body
        command.data = [Double(index)]
        return true
    }

    static func valid(_ command: ModelEdit) -> Bool {
        switch command.op {
        case .revolve:
            return command.sketchId > 0 && command.contour >= 0 &&
                command.amount != 0 && abs(command.amount) <= 360
        case .rotate:
            let point = command.vector
            return command.body > 0 && (0...2).contains(command.axis) &&
                command.amount.isFinite && command.amount != 0 &&
                point.x.isFinite && point.y.isFinite && point.z.isFinite
        case .rotateEdge:
            guard command.body > 0, command.amount.isFinite, command.amount != 0,
                  command.data.count == 1, let value = command.data.first,
                  let edge = Int32(exactly: value) else { return false }
            return edge > 0
        default: return true
        }
    }
}
#endif
