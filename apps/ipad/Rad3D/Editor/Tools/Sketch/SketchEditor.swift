// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

/// One contact owns its input until lift or cancellation. The canvas supplies
/// only actual samples in view points. Recognition remains in the shared core.
final class SketchEditor {
    struct Context: Equatable {
        let document: ObjectIdentifier?
        let revision: UInt64
        let sketch: Int32
        let plane: SketchPlane
        let bounds: CGRect
        let center: CGPoint
        let offset: CGSize
        let scale, rotation: CGFloat
        let primitive: SketchPrimitive?
        let tool: ProfileTool?
        let spline: SketchSplineMode?
        let editing, paused, toolActive: Bool
    }

    /// Multi-contact primitives keep world anchors across camera navigation only.
    struct Construction: Equatable {
        let document: ObjectIdentifier?
        let revision: UInt64
        let sketch: Int32
        let plane: SketchPlane
        let tool: SketchPrimitive
    }

    enum Lift {
        case tap(CGPoint)
        case rejected(CGPoint)
        case geometry(stroke: PencilStroke, start: CGPoint, end: CGPoint)
    }

    private var contact: (pointer: ObjectIdentifier, context: Context)?
    private var lastTime: TimeInterval?
    private var anchorStart: CGPoint?
    private(set) var tracker = PencilArcTracker()
    var ink: [CGPoint] = []

    var active: Bool { contact != nil }

    func begin(_ pointer: ObjectIdentifier, pencil: Bool, in context: Context,
               orbiting: Bool, navigating: Bool) -> Bool {
        guard pencil, !orbiting, !navigating, !context.paused, !active else { return false }
        contact = (pointer, context)
        return true
    }

    func matches(_ context: Context) -> Bool { contact?.context == context }

    func owns(_ pointer: ObjectIdentifier, in context: Context) -> Bool {
        contact?.pointer == pointer && matches(context)
    }

    func append(_ point: CGPoint, time: TimeInterval) {
        guard active, time.isFinite, point.x.isFinite, point.y.isFinite,
              lastTime.map({ time >= $0 }) ?? true else { return }
        lastTime = time
        if let last = ink.last, hypot(last.x - point.x, last.y - point.y) < 0.5 { return }
        ink.append(point)
    }

    func track(anchor: (CGPoint) -> CGPoint) {
        guard let first = ink.first, let last = ink.last else { return }
        if anchorStart == nil { anchorStart = anchor(first) }
        let start = anchorStart ?? first
        let end = anchor(last)
        tracker.update(ink, start: start, tip: end == start ? last : end)
    }

    func lift(at tip: CGPoint) -> Lift? {
        guard let first = ink.first, let last = ink.last, tip.x.isFinite, tip.y.isFinite else { return nil }
        defer { ink.removeAll(keepingCapacity: true) }
        if hypot(tip.x-first.x, tip.y-first.y) < 4,
           ink.allSatisfy({ hypot($0.x-first.x, $0.y-first.y) < 4 }) { return .tap(first) }
        if hypot(tip.x-last.x, tip.y-last.y) >= 0.5 { ink.append(tip) }
        guard let result = PencilStroke.recognizeDetailed(ink) else { return .rejected(first) }
        return .geometry(stroke: result.stroke, start: result.start, end: result.end)
    }

    func reset() {
        contact = nil
        lastTime = nil
        anchorStart = nil
        tracker = PencilArcTracker()
        ink.removeAll(keepingCapacity: true)
    }
}
