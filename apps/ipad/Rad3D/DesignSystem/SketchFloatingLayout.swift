// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation
import CoreGraphics

// MARK: - Calculator validation rules

/// Pure numeric validation shared by DimensionPad call sites.
/// `validate` returns a Chinese user-facing message or nil when valid.
struct SketchPadRule: Equatable {
    var allowNegative: Bool
    var allowZero: Bool
    var integerOnly: Bool
    var integerRange: ClosedRange<Int>?
    var minimumInclusive: Double?
    var maximumInclusive: Double?

    init(allowNegative: Bool = true,
         allowZero: Bool = true,
         integerOnly: Bool = false,
         integerRange: ClosedRange<Int>? = nil,
         minimumInclusive: Double? = nil,
         maximumInclusive: Double? = nil) {
        self.allowNegative = allowNegative
        self.allowZero = allowZero
        self.integerOnly = integerOnly
        self.integerRange = integerRange
        self.minimumInclusive = minimumInclusive
        self.maximumInclusive = maximumInclusive
    }

    /// Coordinates, directed distances and signed angles: finite, non-zero not required.
    static let unrestricted = SketchPadRule()
    /// Signed extrusion distances: zero has no extrusion effect, negatives are valid.
    static let nonZero = SketchPadRule(allowNegative: true, allowZero: false)
    /// Length, radius, diameter and positive scale: strictly greater than zero.
    static let positive = SketchPadRule(allowNegative: false, allowZero: false,
                                        minimumInclusive: 0)

    static func count(min: Int = 2, max: Int = 100) -> SketchPadRule {
        let lower = Swift.min(min, max), upper = Swift.max(min, max)
        return SketchPadRule(allowNegative: lower < 0,
                             allowZero: lower <= 0 && upper >= 0,
                             integerOnly: true,
                             integerRange: lower...upper)
    }

    private var integerMessage: String {
        if let integerRange {
            return AppText.format("Count must be an integer from %ld to %ld",
                                  integerRange.lowerBound, integerRange.upperBound)
        }
        return AppText.text("Enter a whole number")
    }

    func validate(_ value: Double) -> String? {
        guard value.isFinite else { return AppText.text("Enter a valid number") }
        if integerOnly || integerRange != nil {
            if value.rounded() != value { return integerMessage }
            if let integerRange, value < Double(integerRange.lowerBound) || value > Double(integerRange.upperBound) {
                return integerMessage
            }
            if !allowNegative && value < 0 { return AppText.text("Negative values are not allowed") }
            if !allowZero && value == 0 { return AppText.text("The value cannot be 0") }
            return nil
        }
        if let minimumInclusive, value < minimumInclusive {
            return minimumInclusive == 0 ? AppText.text("The value must be greater than 0") : AppText.text("The value is below the allowed minimum")
        }
        if let maximumInclusive, value > maximumInclusive { return AppText.text("The value exceeds the allowed range") }
        if !allowZero && value == 0 { return AppText.text("The value cannot be 0") }
        if !allowNegative && value < 0 { return AppText.text("Negative values are not allowed") }
        return nil
    }

    func validateExpressionResult(_ value: Double) -> String? {
        guard value.isFinite else { return AppText.text("The result is out of range") }
        return validate(value)
    }
}

// MARK: - Calculator state machine

/// Pure DimensionPad model. `expression` holds only completed operands and binary
/// operators (canonical symbols "+", "−", "×", "÷"); `entry` is the operand being typed.
///
/// Contracts:
/// - `reset(forText:)` opens with `freshOnOpen = true`: the first digit/dot replaces the
///   initial value, while an operator commits the initial value into the expression.
/// - After `OK`, `entry` holds the formatted result, `expression` is empty and the next
///   digit starts a new expression. Pressing `OK` once returns the final Double.
/// - Evaluation follows standard precedence (× ÷ before + −), left-associative within a
///   precedence level. Non-finite intermediate or final results fail with "结果超出范围".
/// - On division by zero (`12 ÷ 0`), `localError` becomes "不能除以 0" without destroying
///   `["12", "÷"]` and `entry == "0"`. Typing a digit/dot in an error state replaces the
///   offending `entry` (so `5` yields `12 ÷ 5 = 2.4`); `⌫` deletes from `entry` and clears
///   the resolved error; `C` clears everything. Error state never submits.
struct SketchPadModel: Equatable {
    private(set) var entry: String = ""
    private(set) var expression: [String] = []
    private(set) var localError: String?
    private var freshOnOpen: Bool = true
    private var freshResult: Bool = false

    private static let posix = Locale(identifier: "en_US_POSIX")
    private static let operators: Set<String> = ["+", "−", "-", "×", "÷"]
    private static let maxEntryDigits = 14
    private static let maxExpressionTokens = 63

    var isError: Bool { localError != nil }

    /// Read-only prefix built from completed tokens, never concatenated with entry twice.
    var expressionPrefix: String {
        expression.map { Self.operators.contains($0) && $0 == "-" ? "−" : $0 }
            .joined(separator: " ")
    }

    var displayText: String {
        if expression.isEmpty { return entry }
        if entry.isEmpty { return expressionPrefix }
        return expressionPrefix + " " + entry
    }

    var entryText: String { entry }

    init(entry: String = "") {
        reset(forText: entry)
    }

    mutating func reset(forText text: String) {
        entry = text
        expression = []
        localError = nil
        freshOnOpen = true
        freshResult = false
    }

    mutating func syncExternalText(_ newText: String) {
        entry = newText
        expression = []
        localError = nil
        freshOnOpen = true
        freshResult = false
    }

    /// Locale-independent formatting: decimal point is always ".", at most 12 significant
    /// digits when within 1e-12 absolute error, otherwise Swift's exact round-trip text.
    static func formatResult(_ value: Double) -> String {
        guard value.isFinite else { return "" }
        let candidate = String(format: "%.12g", locale: posix, value)
        if let parsed = Double(candidate), parsed.isFinite,
           parsed == value || abs(parsed - value) <= 1e-12 {
            return candidate == "-0" ? "0" : candidate
        }
        var exact = String(value)
        if exact.hasSuffix(".0") && !exact.contains("e") && !exact.contains("E") {
            exact.removeLast(2)
        }
        return exact == "-0" ? "0" : exact
    }

    private enum EvalFailure {
        case incomplete
        case divisionByZero
        case nonFinite

        var message: String {
            switch self {
            case .incomplete: return AppText.text("Enter a complete expression")
            case .divisionByZero: return AppText.text("Cannot divide by 0")
            case .nonFinite: return AppText.text("The result is out of range")
            }
        }
    }

    private enum EvalResult {
        case value(Double)
        case failure(EvalFailure)
    }

    private static func normalizedOp(_ token: String) -> String {
        token == "-" ? "−" : token
    }

    /// Two-pass precedence evaluator over alternating operand/operator tokens.
    private static func evaluate(_ tokens: [String], dropTrailingOperator: Bool) -> EvalResult {
        var items = tokens
        if dropTrailingOperator, let last = items.last, operators.contains(last) {
            items.removeLast()
        }
        guard !items.isEmpty, items.count % 2 == 1 else { return .failure(.incomplete) }
        guard items.count <= maxExpressionTokens + 2 else { return .failure(.nonFinite) }

        var operands: [Double] = []
        var ops: [String] = []
        for (index, token) in items.enumerated() {
            if index % 2 == 0 {
                guard let value = Double(token), value.isFinite else { return .failure(.nonFinite) }
                operands.append(value)
            } else {
                guard operators.contains(token) else { return .failure(.incomplete) }
                ops.append(normalizedOp(token))
            }
        }

        var reducedValues: [Double] = [operands[0]]
        var reducedOps: [String] = []
        for i in 0..<ops.count {
            let op = ops[i]
            let rhs = operands[i + 1]
            if op == "×" || op == "÷" {
                if op == "÷" && rhs == 0 { return .failure(.divisionByZero) }
                let lhs = reducedValues[reducedValues.count - 1]
                let next = op == "×" ? lhs * rhs : lhs / rhs
                guard next.isFinite else { return .failure(.nonFinite) }
                reducedValues[reducedValues.count - 1] = next
            } else {
                reducedValues.append(rhs)
                reducedOps.append(op)
            }
        }

        var total = reducedValues[0]
        for i in 0..<reducedOps.count {
            let rhs = reducedValues[i + 1]
            total = reducedOps[i] == "+" ? total + rhs : total - rhs
            guard total.isFinite else { return .failure(.nonFinite) }
        }
        return .value(total)
    }

    /// Live preview for the current completed tokens plus any complete numeric entry.
    var previewValue: Double? {
        guard localError == nil else { return nil }
        var tokens = expression
        if let value = Double(entry), value.isFinite, entry != "-" {
            tokens.append(entry)
        } else if !expression.isEmpty && !Self.operators.contains(expression.last ?? "") {
            // Only a completed expression without a trailing operator evaluates directly.
        } else if expression.isEmpty {
            return nil
        }
        switch Self.evaluate(tokens, dropTrailingOperator: true) {
        case .value(let value): return value.isFinite ? value : nil
        case .failure: return nil
        }
    }

    func canSubmit(rule: SketchPadRule) -> Bool {
        guard localError == nil else { return false }
        var tokens = expression
        if !entry.isEmpty && entry != "-" {
            guard let value = Double(entry), value.isFinite else { return false }
            tokens.append(entry)
        }
        guard !tokens.isEmpty else { return false }
        if let last = tokens.last, Self.operators.contains(last) { return false }
        switch Self.evaluate(tokens, dropTrailingOperator: false) {
        case .value(let value):
            return value.isFinite && rule.validate(value) == nil
        case .failure:
            return false
        }
    }

    private mutating func applyEvaluationError(_ failure: EvalFailure) {
        localError = failure.message
    }

    private func digitCount(_ string: String) -> Int {
        string.reduce(0) { $0 + ($1.isNumber ? 1 : 0) }
    }

    private mutating func recoverErrorIfNeeded(forDigit key: String) {
        guard localError != nil else { return }
        localError = nil
        if entry.isEmpty, !expression.isEmpty {
            if Self.operators.contains(expression.last ?? "") {
                expression.removeLast()
            }
            if let last = expression.last, !Self.operators.contains(last) {
                expression.removeLast()
            }
        }
        let hadMinusOnly = entry == "-"
        entry = key == "." ? (hadMinusOnly ? "-0." : "0.") : (hadMinusOnly ? "-" + key : key)
        freshOnOpen = false
        freshResult = false
    }

    private mutating func appendDigit(_ key: String, rule: SketchPadRule) {
        if localError != nil {
            recoverErrorIfNeeded(forDigit: key)
            return
        }
        if freshResult || freshOnOpen {
            expression = []
            entry = key == "." ? "0." : key
            freshResult = false
            freshOnOpen = false
            return
        }
        if key == "." {
            if entry.contains(".") { return }
            if entry.isEmpty || entry == "-" {
                entry += "0."
                return
            }
        } else if digitCount(entry) >= Self.maxEntryDigits {
            return
        }
        if entry == "0" && key != "." {
            entry = key
        } else if entry == "-0" && key != "." {
            entry = "-" + key
        } else {
            entry += key
        }
    }

    private mutating func toggleSign(rule: SketchPadRule) {
        if localError != nil {
            localError = nil
            guard !entry.isEmpty else { return }
        }
        freshOnOpen = false
        freshResult = false
        if entry.isEmpty {
            if rule.allowNegative { entry = "-" }
            return
        }
        if entry.hasPrefix("-") {
            entry = String(entry.dropFirst())
        } else if rule.allowNegative {
            entry = "-" + entry
        }
    }

    private mutating func backspace() {
        freshOnOpen = false
        freshResult = false
        if !entry.isEmpty {
            entry.removeLast()
            localError = nil
            return
        }
        if !expression.isEmpty {
            if let last = expression.last, Self.operators.contains(last) {
                expression.removeLast()
                // Restore the preceding operand into entry so editing continues naturally.
                if let prev = expression.last, !Self.operators.contains(prev) {
                    expression.removeLast()
                    entry = prev
                }
            } else if let prev = expression.last {
                expression.removeLast()
                entry = prev
            }
            localError = nil
        }
    }

    private mutating func pressOperator(_ op: String, rule: SketchPadRule) {
        let canonical = Self.normalizedOp(op)
        guard localError == nil else { return }

        if freshOnOpen {
            // Commit initial value as the first operand.
            guard let value = Double(entry), value.isFinite else {
                freshOnOpen = false
                return
            }
            _ = value
            if expression.isEmpty {
                expression = [entry, canonical]
            }
            entry = ""
            freshOnOpen = false
            return
        }
        freshResult = false

        if let value = Double(entry), entry != "-", value.isFinite {
            if expression.count <= Self.maxExpressionTokens - 2 {
                expression.append(entry)
                expression.append(canonical)
            }
            entry = ""
            return
        }

        if expression.isEmpty {
            // No valid operand and empty expression: ignore (or keep unary minus untouched).
            return
        }
        if Self.operators.contains(expression.last ?? "") {
            expression[expression.count - 1] = canonical
        } else {
            if expression.count <= Self.maxExpressionTokens - 2 {
                expression.append(canonical)
            }
        }
        entry = ""
    }

    private func evaluateCurrentForPreview() -> EvalResult {
        var tokens = expression
        if !entry.isEmpty && entry != "-" {
            guard let value = Double(entry), value.isFinite else { return .failure(.incomplete) }
            tokens.append(entry)
        }
        return Self.evaluate(tokens, dropTrailingOperator: true)
    }

    /// Handles one key press and returns the current finite preview value (or the final
    /// value for a valid `OK`). The caller performs external commit (`accept`) only once
    /// for a non-nil `OK` result.
    @discardableResult
    mutating func press(_ key: String, rule: SketchPadRule) -> Double? {
        switch key {
        case "C":
            entry = ""
            expression = []
            localError = nil
            freshOnOpen = false
            freshResult = false
            return nil

        case "⌫":
            backspace()

        case "OK":
            guard localError == nil else { return nil }
            var tokens = expression
            if !entry.isEmpty && entry != "-" {
                tokens.append(entry)
            } else if tokens.isEmpty || Self.operators.contains(tokens.last ?? "") {
                localError = AppText.text("Enter a complete expression")
                return nil
            }
            switch Self.evaluate(tokens, dropTrailingOperator: false) {
            case .value(let value):
                if let message = rule.validateExpressionResult(value) {
                    localError = message
                    return nil
                }
                let formatted = Self.formatResult(value)
                entry = formatted
                expression = []
                localError = nil
                freshOnOpen = false
                freshResult = true
                return value
            case .failure(let failure):
                localError = failure.message
                return nil
            }

        case "±":
            toggleSign(rule: rule)

        case "+", "−", "-", "×", "÷":
            pressOperator(key, rule: rule)

        case "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", ".":
            appendDigit(key, rule: rule)

        default:
            return previewValue
        }

        // Post-key live evaluation: surface division-by-zero / overflow immediately while
        // keeping the user's expression intact for the documented recovery gestures.
        if localError == nil {
            switch evaluateCurrentForPreview() {
            case .value(let value):
                return value.isFinite ? value : nil
            case .failure(let failure):
                if failure != .incomplete { applyEvaluationError(failure) }
                return nil
            }
        }
        return nil
    }
}

// MARK: - Floating layout

struct SketchLayoutInsets: Equatable {
    var top: CGFloat
    var left: CGFloat
    var bottom: CGFloat
    var right: CGFloat

    init(top: CGFloat = 72, left: CGFloat = 12, bottom: CGFloat = 24, right: CGFloat = 12) {
        self.top = top
        self.left = left
        self.bottom = bottom
        self.right = right
    }

    static let `default` = SketchLayoutInsets()
}

enum SketchFloatingLayout {
    private static let avoidWeight: CGFloat = 1_000_000
    private static let anchorWeight: CGFloat = 10_000_000
    private static let anchorHalfExtent: CGFloat = 28

    static func frame(center: CGPoint, size: CGSize) -> CGRect {
        CGRect(x: center.x - size.width / 2, y: center.y - size.height / 2,
               width: size.width, height: size.height)
    }

    static func safeRect(in canvas: CGSize, insets: SketchLayoutInsets) -> CGRect {
        let width = max(0, canvas.width)
        let height = max(0, canvas.height)
        let left = min(width, max(0, insets.left))
        let right = min(width - left, max(0, insets.right))
        let top = min(height, max(0, insets.top))
        let bottom = min(height - top, max(0, insets.bottom))
        return CGRect(x: left, y: top, width: max(0, width - left - right),
                      height: max(0, height - top - bottom))
    }

    private static func finite(_ value: CGFloat, fallback: CGFloat) -> CGFloat {
        value.isFinite ? value : fallback
    }

    /// Clamps a rect center to `safe` when `size` fits inside `safe`; otherwise clamps to
    /// the canvas itself (never inverts min > max or produces NaN on tiny windows).
    private static func clampCenter(_ p: CGPoint, size: CGSize, safe: CGRect, canvas: CGSize) -> CGPoint {
        let cw = max(0, canvas.width), ch = max(0, canvas.height)
        let w = max(0, size.width), h = max(0, size.height)

        func axis(_ v: CGFloat, loSafe: CGFloat, hiSafe: CGFloat,
                  loCanvas: CGFloat, hiCanvas: CGFloat, centerCanvas: CGFloat) -> CGFloat {
            let value = finite(v, fallback: centerCanvas)
            if loSafe <= hiSafe { return min(hiSafe, max(loSafe, value)) }
            if loCanvas <= hiCanvas { return min(hiCanvas, max(loCanvas, value)) }
            return centerCanvas
        }

        let minXSafe = safe.minX + w / 2, maxXSafe = safe.maxX - w / 2
        let minYSafe = safe.minY + h / 2, maxYSafe = safe.maxY - h / 2
        let minXCanvas = w / 2, maxXCanvas = max(w / 2, cw - w / 2)
        let minYCanvas = h / 2, maxYCanvas = max(h / 2, ch - h / 2)
        let fallbackX = min(maxXCanvas, max(minXCanvas, safe.midX))
        let fallbackY = min(maxYCanvas, max(minYCanvas, safe.midY))

        let x = axis(minXSafe <= maxXSafe ? p.x : fallbackX, loSafe: minXSafe, hiSafe: maxXSafe,
                     loCanvas: minXCanvas, hiCanvas: maxXCanvas, centerCanvas: cw / 2)
        let y = axis(minYSafe <= maxYSafe ? p.y : fallbackY, loSafe: minYSafe, hiSafe: maxYSafe,
                     loCanvas: minYCanvas, hiCanvas: maxYCanvas, centerCanvas: ch / 2)
        return CGPoint(x: x.isFinite ? x : cw / 2, y: y.isFinite ? y : ch / 2)
    }

    private static func overlapArea(_ a: CGRect, _ b: CGRect) -> CGFloat {
        let intersection = a.intersection(b)
        guard !intersection.isNull, !intersection.isEmpty else { return 0 }
        return intersection.width * intersection.height
    }

    private static func score(center: CGPoint, size: CGSize, anchor: CGPoint,
                              avoid: [CGRect]) -> CGFloat {
        let rect = frame(center: center, size: size)
        let anchorRect = CGRect(x: anchor.x - anchorHalfExtent, y: anchor.y - anchorHalfExtent,
                                width: anchorHalfExtent * 2, height: anchorHalfExtent * 2)
        var obstacleArea: CGFloat = 0
        for box in avoid where !box.isNull && !box.isEmpty {
            obstacleArea += overlapArea(rect, box)
        }
        let anchorArea = overlapArea(rect, anchorRect)
        let distance = hypot(center.x - anchor.x, center.y - anchor.y)
        return obstacleArea * avoidWeight + anchorArea * anchorWeight + distance
    }

    private static func bestCenter(anchor: CGPoint, in canvas: CGSize, itemSize: CGSize,
                                   avoid: [CGRect], insets: SketchLayoutInsets,
                                   gap: CGFloat) -> CGPoint {
        let cw = max(0, canvas.width), ch = max(0, canvas.height)
        let safeAnchor = CGPoint(x: min(cw, max(0, finite(anchor.x, fallback: cw / 2))),
                                 y: min(ch, max(0, finite(anchor.y, fallback: ch / 2))))
        let safe = safeRect(in: CGSize(width: cw, height: ch), insets: insets)
        let hw = max(0, itemSize.width) / 2, hh = max(0, itemSize.height) / 2
        let clearance = anchorHalfExtent + max(0, gap)
        let stepX = hw + clearance, stepY = hh + clearance
        let diagX = hw * 0.72 + clearance, diagY = hh * 0.72 + clearance

        var candidates: [CGPoint] = [
            CGPoint(x: safeAnchor.x, y: safeAnchor.y + stepY),
            CGPoint(x: safeAnchor.x, y: safeAnchor.y - stepY),
            CGPoint(x: safeAnchor.x + stepX, y: safeAnchor.y),
            CGPoint(x: safeAnchor.x - stepX, y: safeAnchor.y),
            CGPoint(x: safeAnchor.x + diagX, y: safeAnchor.y + diagY),
            CGPoint(x: safeAnchor.x - diagX, y: safeAnchor.y + diagY),
            CGPoint(x: safeAnchor.x + diagX, y: safeAnchor.y - diagY),
            CGPoint(x: safeAnchor.x - diagX, y: safeAnchor.y - diagY),
            CGPoint(x: safeAnchor.x + hw + clearance, y: safeAnchor.y + hh + clearance),
            CGPoint(x: safeAnchor.x - hw - clearance, y: safeAnchor.y + hh + clearance),
            CGPoint(x: safeAnchor.x + hw + clearance, y: safeAnchor.y - hh - clearance),
            CGPoint(x: safeAnchor.x - hw - clearance, y: safeAnchor.y - hh - clearance)
        ]

        // Supplement with safe-rect corners, side midpoints and an interior lattice so
        // crowded layouts still find deterministic zero-overlap slots when one exists.
        let corners: [(CGFloat, CGFloat)] = [
            (safe.minX + hw, safe.minY + hh),
            (safe.maxX - hw, safe.minY + hh),
            (safe.minX + hw, safe.maxY - hh),
            (safe.maxX - hw, safe.maxY - hh),
            (safe.midX, safe.minY + hh),
            (safe.midX, safe.maxY - hh),
            (safe.minX + hw, safe.midY),
            (safe.maxX - hw, safe.midY)
        ]
        for (x, y) in corners { candidates.append(CGPoint(x: x, y: y)) }

        let bestOfBasic = candidates.reduce(into: (point: safeAnchor, score: CGFloat.infinity)) { acc, raw in
            let c = clampCenter(raw, size: itemSize, safe: safe, canvas: CGSize(width: cw, height: ch))
            let s = score(center: c, size: itemSize, anchor: safeAnchor, avoid: avoid)
            if s < acc.score { acc = (c, s) }
        }

        if bestOfBasic.score > 0 {
            // Coarse lattice over valid centers. Deterministic order and strict `<` tie-break.
            let columns = 24, rows = 20
            for row in 0...rows {
                for col in 0...columns {
                    let tx = CGFloat(col) / CGFloat(columns), ty = CGFloat(row) / CGFloat(rows)
                    let raw = CGPoint(x: safe.minX + tx * safe.width, y: safe.minY + ty * safe.height)
                    let c = clampCenter(raw, size: itemSize, safe: safe, canvas: CGSize(width: cw, height: ch))
                    candidates.append(c)
                }
            }
        }

        var best = safeAnchor
        var bestScore = CGFloat.infinity
        for raw in candidates {
            let c = clampCenter(raw, size: itemSize, safe: safe, canvas: CGSize(width: cw, height: ch))
            let s = score(center: c, size: itemSize, anchor: safeAnchor, avoid: avoid)
            if s < bestScore {
                bestScore = s
                best = c
            }
        }
        return best
    }

    static func padCenter(anchor: CGPoint, in canvas: CGSize, padSize: CGSize,
                          avoid: [CGRect] = [], insets: SketchLayoutInsets = .default,
                          gap: CGFloat = 16) -> CGPoint {
        bestCenter(anchor: anchor, in: canvas, itemSize: padSize, avoid: avoid, insets: insets, gap: gap)
    }

    static func controlCenter(anchor: CGPoint, in canvas: CGSize, controlSize: CGSize,
                              avoid: [CGRect] = [], insets: SketchLayoutInsets = .default,
                              gap: CGFloat = 12) -> CGPoint {
        bestCenter(anchor: anchor, in: canvas, itemSize: controlSize, avoid: avoid, insets: insets, gap: gap)
    }

    /// Conservative rail/corner avoid boxes for callers that do not yet pass measured rects.
    /// Layout direction is explicit (`leftHanded`), never a hard-coded assumption about
    /// which side the primary tool rail occupies.
    static func defaultRailAvoid(in canvas: CGSize, leftHanded: Bool = false) -> [CGRect] {
        // Both rails keep their 44pt icon column; tool names are rendered just
        // outside that rail. Reserve the full labelled strip on both sides so
        // floating controls never cover the text regardless of handedness.
        let width = SketchStyle.Chrome.railPanelWidth + SketchStyle.Chrome.railOuterPadding
        return [
            CGRect(x: 0, y: 0, width: width, height: max(0, canvas.height)),
            CGRect(x: max(0, canvas.width - width), y: 0, width: width, height: max(0, canvas.height))
        ]
    }
}
