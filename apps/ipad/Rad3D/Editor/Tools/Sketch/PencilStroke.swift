// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

enum PencilStroke {
    struct ArcFit {
        let start: CGPoint
        let center: CGPoint
        let end: CGPoint
        let sweep: CGFloat
        var radius: CGFloat { hypot(start.x-center.x,start.y-center.y) }
        var angle: CGFloat { atan2(start.y-center.y,start.x-center.x) }
        var through: CGPoint {
            CGPoint(x:center.x+radius*cos(angle+sweep/2),y:center.y+radius*sin(angle+sweep/2))
        }
    }
    case line
    case arc(ArcFit)
    case circle(CGPoint,CGFloat)

    // Recognition thresholds and fitting live in core/src/interaction/recognition.cpp.
    // Coordinates stay in the caller's raw view space (Swift y-down convention).
    static func recognize(_ raw: [CGPoint]) -> PencilStroke? {
        guard !raw.isEmpty else { return nil }
        let points = raw.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var stroke = rad_stroke()
        guard rad_recognize_stroke_v1(points,UInt32(points.count),&stroke) == 1 else { return nil }
        return convert(stroke)
    }

    static func convert(_ stroke: rad_stroke) -> PencilStroke? {
        switch stroke.kind {
        case UInt32(RAD_STROKE_LINE):
            return .line
        case UInt32(RAD_STROKE_ARC):
            return .arc(ArcFit(start:CGPoint(x:stroke.start.u,y:stroke.start.v),
                                center:CGPoint(x:stroke.center.u,y:stroke.center.v),
                                end:CGPoint(x:stroke.end.u,y:stroke.end.v),
                                sweep:CGFloat(stroke.sweep)))
        case UInt32(RAD_STROKE_CIRCLE):
            return .circle(CGPoint(x:stroke.center.u,y:stroke.center.v),CGFloat(stroke.radius))
        default:
            return nil
        }
    }
}

// Once curvature is established the pen controls geometry, not the classifier.
// The hysteresis and closing-circle transitions are owned by the shared
// rad_arc_tracker handle; this class only adapts CGPoint arrays to rad_uv.
final class PencilArcTracker {
    private var handle: OpaquePointer?
    private(set) var result: PencilStroke?

    init() {
        handle = rad_arc_tracker_create_v1()
    }

    deinit {
        if let handle { rad_arc_tracker_destroy_v1(handle) }
    }

    func update(_ ink: [CGPoint], start: CGPoint, tip: CGPoint) {
        guard let handle else { return }
        let points = ink.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var out = rad_stroke()
        let status = rad_arc_tracker_update_v1(
            handle,points,UInt32(points.count),
            rad_uv(u:Double(start.x),v:Double(start.y)),
            rad_uv(u:Double(tip.x),v:Double(tip.y)),&out)
        guard status == 1 else { return }
        result = PencilStroke.convert(out)
    }
}

extension PencilStroke {
    /// Runs the shared stroke recognizer on the complete stroke and keeps the
    /// recognizer's start/end anchors (for lines these already exclude a single
    /// isolated lift-off outlier sample that `recognize` drops internally).
    static func recognizeDetailed(_ raw: [CGPoint]) -> (stroke: PencilStroke, start: CGPoint, end: CGPoint)? {
        guard raw.count >= 2 else { return nil }
        let points = raw.map { rad_uv(u: Double($0.x), v: Double($0.y)) }
        var stroke = rad_stroke()
        guard rad_recognize_stroke_v1(points, UInt32(points.count), &stroke) == 1,
              let converted = convert(stroke) else { return nil }
        return (converted,
                CGPoint(x: stroke.start.u, y: stroke.start.v),
                CGPoint(x: stroke.end.u, y: stroke.end.v))
    }
}
