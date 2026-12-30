// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import UIKit

// The adapter owns exactly one native gesture. Its borrowed point buffer
// is copied into a Swift candidate before the next event.
final class SharedDrag {
    enum Output {
        case tap, waiting, cancelled
        case preview(SketchCommand,SketchMotion.Snap?)
        case commit(SketchCommand)
    }
    private let handle: OpaquePointer
    private let source: Draft
    private let offsets: [Int]
    private let pivot: CGPoint
    private let scale: CGFloat
    private let revision: UInt64
    private var ended = false

    private static func sample(_ p: CGPoint,_ time: UInt64,_ phase: UInt32) -> rad_input {
        // UIKit already filters to the one captured UITouch in SketchSurface.
        rad_input(time_us:time,pointer_id:1,device:UInt32(RAD_PEN),phase:phase,x:p.x,y:p.y)
    }

    init?(_ d: Draft, revision: UInt64, pivot: CGPoint, scale: CGFloat, down: CGPoint, time: UInt64) {
        guard d.picks.count == 1, let picked = d.picks.first, picked.kind == .edge else { return nil }
        guard !d.hasSpline else { return nil }
        var points: [rad_uv] = [], edges: [rad_edge] = []
        var offsets: [Int] = [], edgeOffsets: [Int] = []
        for p in d.profiles {
            guard !p.isCircle, p.chain.allSatisfy({ $0.restart == nil && $0.through == nil }) else { return nil }
            let base = points.count
            offsets.append(base)
            edgeOffsets.append(edges.count)
            let count = p.vertexCount
            for i in 0..<count {
                let v = p.vertex(i)
                points.append(rad_uv(u:v.u,v:v.v))
            }
            for i in p.chain.indices {
                edges.append(rad_edge(a:UInt32(base+i),b:UInt32(base+(i+1)%count),link:0))
            }
        }
        for c in d.constraints {
            switch c.kind {
            case .horizontal,.vertical:
                edges[edgeOffsets[c.contour]+c.edge].link |= c.kind == .horizontal ? 2 : 1
            case .coincident:
                edges.append(rad_edge(a:UInt32(offsets[c.contour]+c.vertex),
                                      b:UInt32(offsets[c.contourB]+c.vertexB),link:3))
            default: return nil
            }
        }
        let cosA = cos(d.rotation), sinA = sin(d.rotation)
        var config = rad_drag_config(size:UInt32(MemoryLayout<rad_drag_config>.size),
            selected:UInt32(edgeOffsets[picked.contour]+picked.index),snap:(d.snap && d.snapOptions.sketchGuidePoints) ? 1 : 0,revision:revision,
            origin_x:pivot.x-scale*(d.center.x*cosA+d.center.y*sinA),
            origin_y:pivot.y+scale*(d.center.y*cosA-d.center.x*sinA),scale:scale,rotation:d.rotation)
        var start = Self.sample(down,time,UInt32(RAD_DOWN))
        guard let h = rad_drag_begin_v1(&config,points,UInt32(points.count),edges,UInt32(edges.count),&start)
        else { return nil }
        handle = h
        source = d
        self.offsets = offsets
        self.pivot = pivot
        self.scale = scale
        self.revision = revision
    }

    deinit { rad_drag_destroy_v1(handle) }

    func cancel() {
        guard !ended else { return }
        var event = Self.sample(.zero,0,UInt32(RAD_CANCEL))
        var frame = rad_drag_frame()
        rad_drag_feed_v1(handle,revision,&event,1,&frame)
        ended = true
    }

    func feed(_ point: CGPoint, time: UInt64, finish: Bool, revision: UInt64,
              current: Draft, pivot: CGPoint, scale: CGFloat) -> Output {
        guard !ended, pivot == self.pivot, scale == self.scale, current.rotation == source.rotation,
              current.center == source.center, current.snap == source.snap,
              current.snapOptions == source.snapOptions,
              current.constraints == source.constraints else { cancel(); return .cancelled }
        var event = Self.sample(point,time,UInt32(finish ? RAD_UP : RAD_MOVE))
        var frame = rad_drag_frame()
        guard rad_drag_feed_v1(handle,revision,&event,1,&frame) == 1 else { cancel(); return .cancelled }
        ended = finish || frame.status == RAD_ABORT
        if frame.status == RAD_TAP { return .tap }
        if frame.status == RAD_WAIT { return .waiting }
        guard let points = frame.points else { return .cancelled }
        var updated = source
        func uv(_ p: rad_uv) -> SketchUV { SketchUV(u:p.u,v:p.v) }
        for (ci,p) in source.profiles.enumerated() {
            let base = offsets[ci], count = p.vertexCount
            updated.profiles[ci].start = uv(points[base])
            for i in p.chain.indices {
                updated.profiles[ci].chain[i].end = uv(points[base+(i+1)%count])
            }
        }
        var command = SketchCommand.put(updated)
        command.action = "reshape"
        if frame.status == RAD_COMMIT { return .commit(command) }
        let snap = frame.snapped == 0 ? nil : SketchMotion.Snap(source:uv(frame.source),target:uv(frame.target))
        return .preview(command,snap)
    }
}
