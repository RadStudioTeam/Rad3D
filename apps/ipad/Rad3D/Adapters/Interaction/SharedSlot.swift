// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import CoreGraphics

// Geometry-only slot primitive: two lines and two semicircular ends derived
// from a centreline and width. It produces ordinary SketchProfile data, so
// selection, measurement, motion, numeric edit, undo and persistence reuse
// the existing shared paths without a new device event branch.
enum SharedSlot {
    static func makeDraft(a: SketchUV, b: SketchUV, width: Double,
                          name: String = AppText.text("Slot")) -> Draft? {
        var config = rad_slot_config(a:rad_uv(u:a.u,v:a.v), b:rad_uv(u:b.u,v:b.v), width:width)
        var profile = rad_profile_view()
        var raw = [rad_segment_view](repeating:rad_segment_view(),count:4)
        guard rad_slot_profile_v1(&config,&profile,&raw) == 1 else { return nil }
        var draft = Draft()
        draft.name = name
        var chain: [SketchSegment] = []
        for index in 0..<4 {
            let segment = raw[index]
            chain.append(SketchSegment(
                end:SketchUV(u:segment.end.u,v:segment.end.v),
                through:(segment.flags & UInt32(RAD_SEGMENT_ARC)) != 0
                    ? SketchUV(u:segment.through.u,v:segment.through.v) : nil,
                restart:(segment.flags & UInt32(RAD_SEGMENT_RESTART)) != 0
                    ? SketchUV(u:segment.restart.u,v:segment.restart.v) : nil))
        }
        draft.profiles = [SketchProfile(
            start:SketchUV(u:profile.start.u,v:profile.start.v),
            radius:profile.radius, chain:chain)]
        return draft
    }
}
