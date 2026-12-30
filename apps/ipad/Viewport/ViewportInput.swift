// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import UIKit

/// A light Pencil contact suppresses pull admission during the second tap.
/// This measures raw pen travel, independent of UIKit's tap callback timing.
struct ViewportInput {
    private var pen: ObjectIdentifier?
    private var origin = CGPoint.zero
    private var moved = false
    private var previous: (point: CGPoint, time: TimeInterval)?
    var tracking: Bool { pen != nil }

    mutating func begin(_ pointer: ObjectIdentifier, at point: CGPoint, navigating: Bool) {
        guard !tracking, !navigating else { return }
        pen = pointer
        origin = point
        moved = false
    }

    mutating func move(_ pointer: ObjectIdentifier, to point: CGPoint) {
        guard pen == pointer else { return }
        if hypot(point.x - origin.x, point.y - origin.y) > 6 { moved = true }
    }

    mutating func end(_ pointer: ObjectIdentifier, at point: CGPoint, time: TimeInterval) {
        guard pen == pointer else { return }
        move(pointer, to: point)
        previous = moved ? nil : (point, time)
        pen = nil
    }

    mutating func cancel(_ pointer: ObjectIdentifier) {
        guard pen == pointer else { return }
        self = ViewportInput()
    }

    func protectsTap(at point: CGPoint, time: TimeInterval) -> Bool {
        guard let previous else { return false }
        let elapsed = time - previous.time
        return elapsed >= 0 && elapsed < 0.35 &&
            hypot(point.x - previous.point.x, point.y - previous.point.y) < 24
    }
}
