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
