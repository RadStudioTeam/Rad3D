// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

/// Model millimetres use y-up. UIKit points use y-down. Paths are built
/// unrotated, while touch targets and floating labels use the rotated view.
struct SketchProjection: Equatable {
    let center, pivot: CGPoint
    let scale, rotation: CGFloat

    init(_ draft: Draft, bounds: CGRect) {
        center = draft.center
        pivot = CGPoint(x: bounds.midX + draft.offset.width, y: bounds.midY + draft.offset.height)
        scale = max(0.001, min(bounds.width, bounds.height) / 120 * draft.scale)
        rotation = draft.rotation
    }

    init(_ draft: Draft, size: CGSize) {
        self.init(draft, bounds: CGRect(origin: .zero, size: size))
    }

    func base(_ point: CGPoint) -> CGPoint {
        CGPoint(x: pivot.x + (point.x - center.x) * scale,
                y: pivot.y - (point.y - center.y) * scale)
    }

    func rotate(_ point: CGPoint, by angle: CGFloat) -> CGPoint {
        let x = point.x - pivot.x, y = point.y - pivot.y
        let c = cos(angle), s = sin(angle)
        return CGPoint(x: pivot.x + x*c - y*s, y: pivot.y + x*s + y*c)
    }

    func project(_ point: CGPoint) -> CGPoint { rotate(base(point), by: rotation) }

    func world(_ point: CGPoint) -> CGPoint {
        let p = rotate(point, by: -rotation)
        return CGPoint(x: center.x + (p.x - pivot.x) / scale, y: center.y - (p.y - pivot.y) / scale)
    }

    func vector(_ delta: CGPoint) -> SketchUV {
        let c = cos(rotation), s = sin(rotation)
        return SketchUV(u: (c*delta.x + s*delta.y)/scale, v: (s*delta.x - c*delta.y)/scale)
    }

    func offset(_ anchor: CGPoint, by delta: SketchUV) -> CGPoint {
        let c = cos(rotation), s = sin(rotation)
        return CGPoint(x: anchor.x + scale*(delta.u*c + delta.v*s),
                       y: anchor.y + scale*(delta.u*s - delta.v*c))
    }
}
