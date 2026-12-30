// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

/// Fixed UI text for the iPad app. Project, sketch, body, and material names
/// are user data and must never be passed through this helper.
enum AppText {
    private static let cache = NSCache<NSString, NSString>()

    static func text(_ key: String) -> String {
        if let cached = cache.object(forKey: key as NSString) {
            return cached as String
        }
        let value = Bundle.main.localizedString(forKey: key, value: key, table: "UI")
        cache.setObject(value as NSString, forKey: key as NSString)
        return value
    }

    static func format(_ key: String, _ arguments: CVarArg...) -> String {
        String(format: text(key), locale: Locale(identifier: "en_US_POSIX"), arguments: arguments)
    }
}
