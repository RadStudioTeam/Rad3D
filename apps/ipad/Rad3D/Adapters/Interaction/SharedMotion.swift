// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

// Stateless C++ port of SketchMotion. A value is cheap to construct once at
// pointer down; each update takes the immutable source geometry and returns a
// same-shape candidate. Snap hysteresis stays in the caller's previous Snap.
struct SharedSketchMotion {
    let handlePoint: SketchUV?
    private let source: Draft
    private let profiles: [rad_profile_view]
    private let segments: [rad_segment_view]
    private let selection: [rad_pick]
    private let constraints: [rad_motion_constraint]
    private let handle: SketchPick?
    private let handleEnd: Bool

    static func translation(_ draft: Draft, u: Double, v: Double) -> SketchCommand? {
        guard !draft.picks.isEmpty, u.isFinite, v.isFinite, u != 0 || v != 0,
              let result = SharedSketchMotion(draft).update(from: SketchUV(u:0,v:0),
                  to: SketchUV(u:u,v:v), tolerance:0),
              let profiles = result.command.profiles, profiles != draft.profiles else { return nil }
        return result.command
    }

    init(_ draft: Draft, handle: SketchPick? = nil, end: Bool = false) {
        source = draft
        self.handle = handle
        handleEnd = end
        let (p,s) = SharedSelection.geometry(draft)
        profiles = p
        segments = s
        selection = draft.picks.map(SharedSelection.rawPick)
        var list: [rad_motion_constraint] = []
        for c in draft.constraints {
            switch c.kind {
            case .coincident:
                list.append(rad_motion_constraint(
                    kind:UInt32(RAD_MOTION_COINCIDENT), contour:UInt32(c.contour),
                    vertex:UInt32(c.vertex), contour_b:UInt32(c.contourB),
                    vertex_b:UInt32(c.vertexB), edge:0, reserved:0))
            case .horizontal, .vertical:
                list.append(rad_motion_constraint(
                    kind:UInt32(c.kind == .horizontal ? RAD_MOTION_HORIZONTAL : RAD_MOTION_VERTICAL),
                    contour:UInt32(c.contour), vertex:0, contour_b:0, vertex_b:0,
                    edge:UInt32(c.edge), reserved:0))
            default: break
            }
        }
        constraints = list
        if let handle, draft.profiles.indices.contains(handle.contour) {
            let p = draft.profiles[handle.contour]
            handlePoint = end ? p.to(handle.index) : p.from(handle.index)
        } else {
            handlePoint = nil
        }
    }

    func update(from origin: SketchUV, to tip: SketchUV, tolerance: Double,
                previous: SketchMotion.Snap? = nil, gridStep: Double = 0) -> (command: SketchCommand, snap: SketchMotion.Snap?)? {
        guard !source.hasSpline else { return nil }
        var config = rad_motion_config()
        config.size = UInt32(MemoryLayout<rad_motion_config>.size)
        config.snap = (source.snap && source.snapOptions.sketchGuidePoints) ? 1 : 0
        config.origin = rad_uv(u:origin.u,v:origin.v)
        config.tip = rad_uv(u:tip.u,v:tip.v)
        config.tolerance = tolerance
        if let handle {
            config.has_handle = 1
            config.handle = SharedSelection.rawPick(handle)
            config.handle_end = handleEnd ? 1 : 0
        }
        if let previous {
            config.has_previous_snap = 1
            config.previous_source = rad_uv(u:previous.source.u,v:previous.source.v)
            config.previous_target = rad_uv(u:previous.target.u,v:previous.target.v)
        }
        var outProfiles = [rad_profile_view](repeating:rad_profile_view(),count:profiles.count)
        var outSegments = [rad_segment_view](repeating:rad_segment_view(),count:segments.count)
        var frame = rad_motion_frame()
        let status = rad_motion_update_v2(
            &config, gridStep, profiles, UInt32(profiles.count), segments, UInt32(segments.count),
            selection, UInt32(selection.count), constraints, UInt32(constraints.count),
            &outProfiles, &outSegments, &frame)
        guard status == 1 else { return nil }
        let updated = SharedSelection.apply(source,profiles:outProfiles,segments:outSegments)
        var command = SketchCommand.put(updated)
        command.action = "reshape"
        let snap = frame.snapped == 0 ? nil :
            SketchMotion.Snap(source:SketchUV(u:frame.source.u,v:frame.source.v),
                               target:SketchUV(u:frame.target.u,v:frame.target.v))
        return (command,snap)
    }
}

enum SketchMotionDriver {
    case legacy(SketchMotion)
    case shared(SharedSketchMotion)

    var handlePoint: SketchUV? {
        switch self {
        case .legacy(let motion): return motion.handlePoint
        case .shared(let motion): return motion.handlePoint
        }
    }

    func update(from origin: SketchUV, to tip: SketchUV, tolerance: Double,
                previous: SketchMotion.Snap?, gridStep: Double = 0) -> (command: SketchCommand, snap: SketchMotion.Snap?)? {
        switch self {
        case .legacy(let motion):
            return motion.update(from:origin,to:tip,tolerance:tolerance,previous:previous)
        case .shared(let motion):
            return motion.update(from:origin,to:tip,tolerance:tolerance,previous:previous,gridStep:gridStep)
        }
    }
}
