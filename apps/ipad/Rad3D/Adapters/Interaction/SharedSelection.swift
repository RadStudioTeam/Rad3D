// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import CoreGraphics

// Read-only bridge from Draft geometry to core/src/interaction/selection. The
// platform still owns gestures; the shared layer owns hit priority, arc
// sampling and selection toggling. Returns nil when the C ABI rejects the
// view data, allowing the caller to fall back to the legacy Swift path.
enum SharedSelection {
    enum PickResult {
        case hit(SketchPick)
        case miss
    }

    private static let vertex = UInt32(RAD_HIT_VERTEX)
    private static let edge = UInt32(RAD_HIT_EDGE)
    private static let circle = UInt32(RAD_HIT_CIRCLE)

    static func geometry(_ d: Draft) -> ([rad_profile_view],[rad_segment_view]) {
        var profiles: [rad_profile_view] = []
        var segments: [rad_segment_view] = []
        profiles.reserveCapacity(d.profiles.count)
        for p in d.profiles {
            let first = UInt32(segments.count)
            profiles.append(rad_profile_view(
                start: rad_uv(u:p.start.u,v:p.start.v), radius:p.radius,
                first_segment:first, segment_count:UInt32(p.chain.count),
                ellipse_x:p.ellipse?.x ?? 0, ellipse_y:p.ellipse?.y ?? 0,
                ellipse_angle:p.ellipse?.angle ?? 0))
            for seg in p.chain {
                var flags: UInt32 = 0
                if seg.through != nil { flags |= UInt32(RAD_SEGMENT_ARC) }
                if seg.restart != nil { flags |= UInt32(RAD_SEGMENT_RESTART) }
                let through = seg.through ?? SketchUV(u:0,v:0)
                let restart = seg.restart ?? SketchUV(u:0,v:0)
                segments.append(rad_segment_view(
                    end:rad_uv(u:seg.end.u,v:seg.end.v),
                    through:rad_uv(u:through.u,v:through.v),
                    restart:rad_uv(u:restart.u,v:restart.v),
                    flags:flags, reserved:0))
            }
        }
        return (profiles,segments)
    }

    private static func config(_ d: Draft, pivot: CGPoint, scale: CGFloat,
                               vertices: Bool) -> rad_hit_config {
        let cosA = cos(d.rotation), sinA = sin(d.rotation)
        return rad_hit_config(
            size:UInt32(MemoryLayout<rad_hit_config>.size),
            include_vertices:vertices ? 1 : 0,
            origin_x:pivot.x-scale*(d.center.x*cosA+d.center.y*sinA),
            origin_y:pivot.y+scale*(d.center.y*cosA-d.center.x*sinA),
            scale:scale, rotation:d.rotation, tolerance:14, vertex_priority:7)
    }

    private static func swiftPick(_ raw: rad_pick) -> SketchPick? {
        let kind: SketchPickKind
        switch raw.kind {
        case vertex: kind = .vertex
        case edge: kind = .edge
        case circle: kind = .circle
        default: return nil
        }
        return SketchPick(kind:kind, contour:Int(raw.contour), index:Int(raw.index))
    }

    static func rawPick(_ pick: SketchPick) -> rad_pick {
        switch pick.kind {
        case .vertex: return rad_pick(kind:vertex, contour:UInt32(pick.contour), index:UInt32(pick.index))
        case .edge: return rad_pick(kind:edge, contour:UInt32(pick.contour), index:UInt32(pick.index))
        case .circle: return rad_pick(kind:circle, contour:UInt32(pick.contour), index:UInt32(pick.index))
        }
    }

    // Apply a same-shape output view returned by motion/edit C ABI back onto
    // a Draft copy. Profile and chain counts never change during a preview.
    static func apply(_ source: Draft, profiles: [rad_profile_view],
                      segments: [rad_segment_view]) -> Draft {
        var result = source
        for ci in result.profiles.indices where ci < profiles.count {
            let p = profiles[ci]
            result.profiles[ci].start = SketchUV(u:p.start.u,v:p.start.v)
            result.profiles[ci].radius = p.radius
            for i in result.profiles[ci].chain.indices {
                let absolute = Int(p.first_segment) + i
                guard absolute < segments.count else { continue }
                let s = segments[absolute]
                result.profiles[ci].chain[i].end = SketchUV(u:s.end.u,v:s.end.v)
                result.profiles[ci].chain[i].through =
                    (s.flags & UInt32(RAD_SEGMENT_ARC)) != 0
                    ? SketchUV(u:s.through.u,v:s.through.v) : nil
                result.profiles[ci].chain[i].restart =
                    (s.flags & UInt32(RAD_SEGMENT_RESTART)) != 0
                    ? SketchUV(u:s.restart.u,v:s.restart.v) : nil
            }
        }
        return result
    }

    static func pick(_ d: Draft, pivot: CGPoint, scale: CGFloat,
                     viewPoint: CGPoint, vertices: Bool) -> PickResult? {
        guard !d.hasSpline else { return nil }
        let (profiles,segments) = geometry(d)
        var cfg = config(d,pivot:pivot,scale:scale,vertices:vertices)
        var hit = rad_hit()
        let found = rad_pick_v1(
            &cfg, profiles, UInt32(profiles.count),
            segments, UInt32(segments.count),
            viewPoint.x, viewPoint.y, &hit)
        if found < 0 { return nil }
        if found == 0 { return .miss }
        guard let pick = swiftPick(hit.pick) else { return nil }
        return .hit(pick)
    }

    // Returns nil only when the shared toggle rejects the call; the caller
    // then runs the legacy Swift toggle. On success the ordered list matches
    // rad_selection_toggle_v1 semantics.
    static func toggle(_ picks: inout [SketchPick], hit: SketchPick?) -> Bool? {
        guard let hit else {
            picks.removeAll()
            return true
        }
        let capacity = UInt32(max(8, picks.count + 1))
        var raw = picks.map(rawPick)
        raw.append(contentsOf: repeatElement(rad_pick(kind:0,contour:0,index:0),
                                             count:Int(capacity)-raw.count))
        var count = UInt32(picks.count)
        var rawHit = rad_hit(pick:rawPick(hit), distance:0)
        let changed = raw.withUnsafeMutableBufferPointer { buffer in
            withUnsafePointer(to:&rawHit) { pointer in
                rad_selection_toggle_v1(buffer.baseAddress,&count,capacity,pointer)
            }
        }
        guard changed == 1, count <= capacity else { return nil }
        var updated: [SketchPick] = []
        updated.reserveCapacity(Int(count))
        for index in 0..<Int(count) {
            guard let pick = swiftPick(raw[index]) else { return nil }
            updated.append(pick)
        }
        picks = updated
        return true
    }
}
