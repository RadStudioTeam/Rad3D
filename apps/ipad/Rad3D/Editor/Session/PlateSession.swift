// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
struct PlateCommand: Equatable {
    let action: Int
    let revision: UInt64
    let values: [Double]
}

/// The sample plate recipe has a separate command encoding and display values.
/// It never owns the live bridge or an independently reusable preview.
struct PlateRecipe {
    static let defaults = [["80","50","6"],["40","25","10"],["3"]]
    let dimensions: String
    let values: [[String]]

    init(_ p: [Double]) throws {
        if p.isEmpty {
            dimensions = ""
            values = Self.defaults
            return
        }
        guard p.count >= 3 else { throw CocoaError(.fileReadCorruptFile) }
        dimensions = p.prefix(3).map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
        let hole = p.count >= 6 ? Array(p[3...5]) : [p[0] / 2, p[1] / 2, min(10, min(p[0], p[1]) / 2)]
        values = [Array(p.prefix(3)), hole, [p.count == 7 ? p[6] : 3]].map { $0.map { String($0) } }
    }

    static func prepare(_ command: PlateCommand, in core: Rad3DCoreBridge,
                        dimensions: String) throws -> (Rad3DCoreBridge, String) {
        let v = command.values + [0, 0, 0]
        let next = try core.candidate(command.action, revision: command.revision, a: v[0], b: v[1], c: v[2])
        let size = command.action == 1
            ? command.values.map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
            : dimensions
        return (next, size)
    }
}
#endif
