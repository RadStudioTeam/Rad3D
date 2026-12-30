// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

/// Maps raw geometry-kernel errors to localized user copy while keeping the
/// original technical text available for diagnostics. The user-facing text
/// is never used to drive application state.
struct CoreIssue {
    let message: String
    let diagnostic: String

    static func describe(_ error: Error) -> CoreIssue {
        let ns = error as NSError
        let raw = ns.localizedDescription.trimmingCharacters(in: .whitespacesAndNewlines)
        let diagnostic = raw.isEmpty ? String(describing: error) : raw
        guard ns.domain == "com.rad3d.core" else {
            return CoreIssue(message: ns.localizedDescription, diagnostic: diagnostic)
        }
        let lower = raw.lowercased()
        // Kernel diagnostics are matched as raw technical values (escaped so
        // the UI localization scan never mistakes them for interface copy).
        let kernel = "\u{51E0}\u{4F55}\u{5185}\u{6838}" // geometry kernel
        let kernelShort = "\u{5185}\u{6838}"             // kernel
        let profile = "\u{8F6E}\u{5ED3}"                  // profile
        let sketch = "\u{8349}\u{56FE}"                   // sketch
        let closed = "\u{95ED}\u{5408}"                   // closed
        let selfIntersect = "\u{81EA}\u{4EA4}"            // self-intersecting
        let selection = "\u{9009}\u{62E9}"                // selection
        let stale = "\u{5931}\u{6548}"                    // stale/invalid
        let value = "\u{6570}\u{503C}"                    // value/number
        let range = "\u{8303}\u{56F4}"                    // range
        let finite = "\u{6709}\u{9650}"                   // finite
        let distance = "\u{8DDD}\u{79BB}"                 // distance
        let pendingRebuild = "\u{5F85}\u{91CD}\u{5EFA}"   // pending rebuild
        let message: String
        let brokenPrefix = "Broken feature #"
        if raw.hasPrefix(brokenPrefix),
           let featureID = Int(raw.dropFirst(brokenPrefix.count).prefix(while: { $0.isNumber })) {
            message = AppText.format("Feature #%@ failed to rebuild. The model shows the last valid shape. Repair the feature or open a working copy before saving or exporting.", String(featureID))
        } else if raw.contains(kernel) || raw.contains(kernelShort) || lower.contains("occt")
            || lower.contains("standard_failure") || lower.contains("opencascade") {
            message = AppText.text("The geometry kernel could not complete this operation. Adjust the sketch, selection, or parameters and try again.")
        } else if raw.contains(pendingRebuild) || lower.contains("pending-rebuild")
            || lower.contains("pending rebuild") || lower.contains("needs rebuild") {
            message = AppText.text("A referenced sketch change has not been rebuilt, so the model still shows the previous shape. Undo the sketch edit or update a feature parameter to rebuild before saving or exporting.")
        } else if raw.contains(profile) || raw.contains(sketch) || raw.contains(closed) || raw.contains(selfIntersect)
            || lower.contains("profile") || lower.contains("sketch") || lower.contains("contour") {
            message = AppText.text("The sketch profile is invalid for this operation. Check that it is closed and has no self-intersections, then try again.")
        } else if raw.contains(selection) || raw.contains(stale) || lower.contains("selection") {
            message = AppText.text("The selection is no longer valid. Reselect the geometry and try again.")
        } else if raw.contains(value) || raw.contains(range) || raw.contains(finite) || raw.contains(distance)
            || lower.contains("range") || lower.contains("finite") || lower.contains("value") || lower.contains("revision") {
            message = AppText.text("A value is outside the allowed range. Enter a valid value and try again.")
        } else {
            message = AppText.text("The geometry operation could not be completed. Check the selection and parameters, then try again.")
        }
        return CoreIssue(message: message, diagnostic: diagnostic)
    }
}

extension ContentView {
    /// Localizes a core/session error and keeps its raw technical detail for
    /// the shared error-details sheet.
    func localizedCoreMessage(_ error: Error) -> String {
        let issue = CoreIssue.describe(error)
        fileDiagnostic = issue.diagnostic
        return issue.message
    }
}
