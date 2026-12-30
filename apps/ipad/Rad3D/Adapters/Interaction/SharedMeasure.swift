// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import CoreGraphics

// Read-only bridge for EdgeMeasurements: the selected edge/circle geometry,
// measurement values and annotation anchor points come from the shared C ABI.
enum SharedMeasure {
    static func measure(_ d: Draft, pick: SketchPick) -> rad_measure? {
        guard !d.hasSpline else { return nil }
        let (profiles,segments) = SharedSelection.geometry(d)
        var result = rad_measure()
        let status = rad_measure_v1(
            profiles, UInt32(profiles.count), segments, UInt32(segments.count),
            SharedSelection.rawPick(pick), &result)
        return status == 1 ? result : nil
    }

    static func fieldCode(_ f: MeasureField) -> UInt32? {
        switch f {
        case .length: return UInt32(RAD_MEASURE_LENGTH)
        case .radius: return UInt32(RAD_MEASURE_RADIUS)
        case .sweep: return UInt32(RAD_MEASURE_SWEEP)
        case .arcLength: return UInt32(RAD_MEASURE_ARC_LENGTH)
        case .direction: return UInt32(RAD_MEASURE_DIRECTION)
        case .start: return UInt32(RAD_MEASURE_START)
        case .end: return UInt32(RAD_MEASURE_END)
        case .middle: return UInt32(RAD_MEASURE_MIDDLE)
        case .center: return UInt32(RAD_MEASURE_CENTER)
        }
    }

    static func point(_ measure: rad_measure, field: MeasureField) -> SketchUV? {
        guard let code = fieldCode(field) else { return nil }
        var point = rad_uv()
        var copy = measure
        guard rad_measure_point_v1(&copy, code, &point) == 1 else { return nil }
        return SketchUV(u:point.u, v:point.v)
    }

    static func value(_ measure: rad_measure, field: MeasureField, y: Bool) -> Double? {
        guard let code = fieldCode(field) else { return nil }
        var value = 0.0
        var copy = measure
        guard rad_measure_value_v1(&copy, code, y ? 1 : 0, &value) == 1 else { return nil }
        return value
    }
}
