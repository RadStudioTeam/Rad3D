// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import UIKit

/// The three colour-coded sketch definition states. Fully defined is judged up
/// to a whole-sketch translation because all current constraints are
/// translation-invariant; see docs/sketch-style-tokens.md.
enum SketchDefinitionState: String {
    case underDefined
    case fullyDefined
    case error

    /// The single definition of the colour state. All current constraints are
    /// translation-invariant, so a fully dimensioned shape keeps exactly 2 global
    /// translation DOF. Analysis failure or over-constraint always maps to error.
    static func resolve(remainingDof: Int?, overConstrained: Bool?, analysisFailed: Bool? = nil) -> SketchDefinitionState {
        if analysisFailed == true || overConstrained == true { return .error }
        guard let remainingDof else { return .underDefined }
        return remainingDof == 2 ? .fullyDefined : .underDefined
    }
}

extension Notification.Name {
    static let rad3dAppearanceDidChange = Notification.Name("rad3dAppearanceDidChange")
}

/// Stored `appTheme` values. Missing or unknown keys follow the system.
enum AppThemePreference: String {
    case system
    case light
    case dark

    static func parse(_ raw: String?) -> AppThemePreference {
        switch raw {
        case AppThemePreference.light.rawValue: return .light
        case AppThemePreference.dark.rawValue: return .dark
        default: return .system
        }
    }

    /// Manual modes ignore later system changes. Follow-system returns nil so
    /// SwiftUI does not install a preferred colour scheme.
    var preferredColorScheme: ColorScheme? {
        switch self {
        case .system: return nil
        case .light: return .light
        case .dark: return .dark
        }
    }

    func resolved(system: ColorScheme) -> UIUserInterfaceStyle {
        switch self {
        case .light: return .light
        case .dark: return .dark
        case .system: return system == .light ? .light : .dark
        }
    }
}

/// Single source of truth for sketch canvas styling.
///
/// Values, roles and the state mapping are documented in
/// docs/sketch-style-tokens.md and the rules in
/// docs/06-interaction-rules.md. Keep drawing code on these tokens instead of
/// adding literal colours, widths or dash patterns at call sites.
enum SketchStyle {
    /// Resolved canvas appearance. The root view writes this before children draw.
    private(set) static var appearance: UIUserInterfaceStyle = .dark
    static var isLight: Bool { appearance == .light }

    /// Apply a complete light or dark palette. Unspecified styles are rejected
    /// so a partial theme cannot replace the previous complete set.
    @discardableResult
    static func apply(_ style: UIUserInterfaceStyle) -> Bool {
        guard style == .light || style == .dark else { return false }
        if appearance == style { return true }
        appearance = style
        NotificationCenter.default.post(name: .rad3dAppearanceDidChange, object: nil)
        return true
    }

    static func pick(_ dark: UIColor, _ light: UIColor) -> UIColor {
        isLight ? light : dark
    }

    static func pick(_ dark: CGFloat, _ light: CGFloat) -> CGFloat {
        isLight ? light : dark
    }

    static func resolved(_ color: UIColor) -> UIColor {
        color.resolvedColor(with: UITraitCollection(userInterfaceStyle: isLight ? .light : .dark))
    }

    static func rgb(_ color: UIColor) -> (CGFloat, CGFloat, CGFloat, CGFloat) {
        var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0, a: CGFloat = 0
        resolved(color).getRed(&r, green: &g, blue: &b, alpha: &a)
        return (r, g, b, a)
    }

    // MARK: Surface and reference line work

    enum Surface {
        static var canvas: UIColor { pick(UIColor(white: 0.075, alpha: 1), UIColor(red: 0.957, green: 0.949, blue: 0.925, alpha: 1)) }
        static var grid: UIColor { pick(UIColor(white: 1, alpha: 0.075), UIColor(white: 0, alpha: 0.10)) }
        static let gridWidth: CGFloat = 0.6
        static var reference: UIColor { pick(UIColor(white: 0.78, alpha: 0.30), UIColor(white: 0.18, alpha: 0.38)) }
        static let referenceWidth: CGFloat = 0.8
    }

    // MARK: Geometry: colour is definition state, never type

    enum Geometry {
        static let width: CGFloat = 2.0
        static var underDefined: UIColor { pick(UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 1), UIColor(red: 0.039, green: 0.416, blue: 0.620, alpha: 1)) }
        static var fullyDefined: UIColor { pick(UIColor(red: 0.25, green: 0.84, blue: 0.52, alpha: 1), UIColor(red: 0.047, green: 0.478, blue: 0.243, alpha: 1)) }
        static var selected: UIColor { pick(UIColor(red: 1.0, green: 0.624, blue: 0.039, alpha: 1), UIColor(red: 0.639, green: 0.278, blue: 0.0, alpha: 1)) }
        static var error: UIColor { pick(UIColor(red: 1.0, green: 0.271, blue: 0.227, alpha: 1), UIColor(red: 0.769, green: 0.118, blue: 0.118, alpha: 1)) }
        static let constructionAlpha: CGFloat = 0.64
        static var fill: UIColor { pick(UIColor(red: 0.18, green: 0.70, blue: 0.68, alpha: 1), UIColor(red: 0.08, green: 0.48, blue: 0.46, alpha: 1)) }
        static let fillAlpha: CGFloat = 0.10
        static let selectedFillAlpha: CGFloat = 0.26

        static func color(for state: SketchDefinitionState) -> UIColor {
            switch state {
            case .underDefined: return underDefined
            case .fullyDefined: return fullyDefined
            case .error: return error
            }
        }
    }

    // MARK: Auxiliary line work

    enum Line {
        static let previewWidth: CGFloat = 1.5
        static let guideWidth: CGFloat = 1.0
        static let axisWidth: CGFloat = 1.0
        static var helper: UIColor { pick(UIColor(red: 0.69, green: 0.59, blue: 1.0, alpha: 1), UIColor(red: 0.357, green: 0.247, blue: 0.749, alpha: 1)) }
        static let helperAlpha: CGFloat = 0.86
        static var axisX: UIColor { pick(UIColor(red: 1.0, green: 0.42, blue: 0.37, alpha: 1), UIColor(red: 0.769, green: 0.231, blue: 0.196, alpha: 1)) }
        static var axisY: UIColor { pick(UIColor(red: 0.26, green: 0.82, blue: 0.52, alpha: 1), UIColor(red: 0.122, green: 0.541, blue: 0.290, alpha: 1)) }
        static let axisAlpha: CGFloat = 0.42
        static let handleGuideAlpha: CGFloat = 0.85
        static let angleArcWidth: CGFloat = 1.5
        static let dashHelper: [CGFloat] = [5, 4]
        static let dashConstruction: [CGFloat] = [6, 4]
        static let dashTransform: [CGFloat] = [9, 5]
    }

    // MARK: Points and handles

    enum Point {
        static var helper: UIColor { Line.helper }
        static let vertexRadius: CGFloat = 3.2
        static let selectedVertexRadius: CGFloat = 5.0
        static let vertexRingWidth: CGFloat = 1.0
        static let centerRadius: CGFloat = 2.4
        static let ellipsePointRadius: CGFloat = 4.0
        static let midpointRadius: CGFloat = 2.2
        static let previewEndpointRadius: CGFloat = 4.0
        static let handleRadius: CGFloat = 3.8
        static let activeRadius: CGFloat = 8.0
        static let activeRingWidth: CGFloat = 1.5
        static var ring: UIColor { pick(UIColor.white, UIColor(white: 0.11, alpha: 1)) }
        static var knobInk: UIColor { pick(UIColor.black, UIColor(white: 0.12, alpha: 1)) }
        static let transformRadius: CGFloat = 7
        static let transformRingRadius: CGFloat = 9
        static let rotationKnobRadius: CGFloat = 10.0
    }

    // MARK: Snap feedback

    enum Snap {
        static var color: UIColor { pick(UIColor(red: 0.20, green: 0.88, blue: 0.75, alpha: 1), UIColor(red: 0.043, green: 0.498, blue: 0.439, alpha: 1)) }
        static let haloAlpha: CGFloat = 0.22
        static let haloRadius: CGFloat = 19
        static let ringRadius: CGFloat = 11
        static let ringWidth: CGFloat = 2.5
        static let dotRadius: CGFloat = 4
    }

    // MARK: Dimension annotation (GB/T 4458.4 structure)

    enum Dimension {
        static var color: UIColor { pick(UIColor(red: 0.92, green: 0.90, blue: 0.85, alpha: 1), UIColor(red: 0.165, green: 0.157, blue: 0.141, alpha: 1)) }
        static var selectedForeground: UIColor { UIColor.white }
        static let lineWidth: CGFloat = 1.0
        static let offset: CGFloat = 36
        static let extensionGap: CGFloat = 2
        static let extensionOvershoot: CGFloat = 5
        static let arrowLength: CGFloat = 7
        static let arrowHalfWidth: CGFloat = 3.5
        static let fontSize: CGFloat = 17
        static let cornerRadius: CGFloat = 8
        static let padding = CGSize(width: 10, height: 5)
        static let spacing: CGFloat = 10
        static var backdrop: UIColor { Surface.canvas.withAlphaComponent(0.94) }

        // All sizes are screen points. Zooming a sketch must not shrink tap targets.
        struct Metrics {
            let value: CGFloat
            var caption: CGFloat { max(14,value-3) }
            var height: CGFloat { max(48,ceil(value*1.3)+22) }
            var twoLines: CGFloat { max(60,ceil((caption+value)*1.3)+18) }

            init(_ canvas: CGSize, scaled: CGFloat) {
                let adjustment = min(2,max(-1,(min(canvas.width,canvas.height)-820)/135))
                value = min(26,max(16,(scaled+adjustment).rounded()))
            }

            func width(_ text: String, minimum: CGFloat = 60) -> CGFloat {
                let font = UIFont.monospacedDigitSystemFont(ofSize:value,weight:.semibold)
                let w = (text as NSString).size(withAttributes:[.font:font]).width
                return max(minimum,ceil(w)+2*padding.width)
            }

            func railInset(_ size: CGSize) -> CGFloat {
                min(136,max(56,(size.width-240)/2))
            }
        }

        static func clamp(_ point: CGPoint, extent: CGSize, canvas: CGSize) -> CGPoint {
            let x = min(canvas.width/2,extent.width/2+min(64,canvas.width*0.12))
            let y = min(canvas.height/2,extent.height/2+12)
            return CGPoint(x:max(x,min(canvas.width-x,point.x)),y:max(y,min(canvas.height-y,point.y)))
        }

        struct Grid {
            let columns: Int
            let rows: Int
            let cell: CGSize
            var size: CGSize {
                CGSize(width:CGFloat(columns)*(cell.width+spacing)-spacing,
                       height:CGFloat(rows)*(cell.height+spacing)-spacing)
            }

            init(canvas: CGSize, metrics: Metrics, widths: [CGFloat]) {
                let count = max(1,widths.count)
                let available = max(88,canvas.width-2*metrics.railInset(canvas))
                let desired = min(available,max(94,widths.max() ?? 0))
                let capacity = max(1,Int((available+spacing)/(desired+spacing)))
                rows = (count+capacity-1)/capacity
                columns = (count+rows-1)/rows
                cell = CGSize(width:desired,height:metrics.twoLines)
            }
        }
    }

    // MARK: Constraint badges

    enum Badge {
        static var background: UIColor { pick(UIColor(white: 0.16, alpha: 0.96), UIColor(red: 0.902, green: 0.886, blue: 0.847, alpha: 0.96)) }
        static var foreground: UIColor { pick(UIColor(red: 0.92, green: 0.90, blue: 0.85, alpha: 1), UIColor(red: 0.165, green: 0.157, blue: 0.141, alpha: 1)) }
        static let fontSize: CGFloat = 11
        static let cornerRadius: CGFloat = 4
        static let padding = CGSize(width: 5, height: 2)
        static let offset: CGFloat = 13
    }

    // MARK: 3D world-overlay planes, axes, pick-order badges and extrude arrow

    enum Overlay3D {
        static var planeActiveFill: UIColor { UIColor.systemBlue.withAlphaComponent(0.38) }
        static var planeIdleFill: UIColor { pick(UIColor(white: 1, alpha: 0.075), UIColor(white: 0, alpha: 0.08)) }
        static var planeActiveStroke: UIColor { pick(UIColor.cyan, UIColor(red: 0.00, green: 0.48, blue: 0.62, alpha: 1)) }
        static var planeIdleStroke: UIColor { pick(UIColor(white: 1, alpha: 0.50), UIColor(white: 0.12, alpha: 0.55)) }
        static var planeActiveText: UIColor { planeActiveStroke }
        static var planeIdleText: UIColor { pick(UIColor(white: 1, alpha: 0.85), UIColor(white: 0.12, alpha: 0.88)) }
        static let planeActiveWidth: CGFloat = 2.8
        static let planeIdleWidth: CGFloat = 1.3
        static let planeActiveFontSize: CGFloat = 15
        static let planeIdleFontSize: CGFloat = 12
        static var axisZ: UIColor { pick(UIColor(red: 0.32, green: 0.58, blue: 1.0, alpha: 1), UIColor(red: 0.16, green: 0.38, blue: 0.78, alpha: 1)) }
        static var axisX: UIColor { pick(UIColor(red: 0.86, green: 0.37, blue: 0.32, alpha: 1), UIColor(red: 0.72, green: 0.24, blue: 0.20, alpha: 1)) }
        static var axisY: UIColor { pick(UIColor(red: 0.26, green: 0.65, blue: 0.45, alpha: 1), UIColor(red: 0.14, green: 0.48, blue: 0.32, alpha: 1)) }
        static let axisAlpha: CGFloat = 0.95
        static let axisWidth: CGFloat = 2.0
        // Base-plane fold-in transition overlay (entry feedback, not a 2D definition state).
        static var planeTurnFill: UIColor { UIColor.systemBlue }
        static var planeTurnGridColor: UIColor { pick(UIColor.white, UIColor(white: 0.18, alpha: 1)) }
        static var planeTurnStrokeColor: UIColor { planeActiveStroke }
        static let planeTurnGridWidth: CGFloat = 0.75
        static let planeTurnRevealWidth: CGFloat = 1.6
        static let planeTurnFlipStartWidth: CGFloat = 2.8
        static let planeTurnFlipWidthDrop: CGFloat = 1.2
    }

    /// Pick-order badges (1/2) and the extrude direction arrow in the 3D overlay.
    /// first/second distinguish pick order, not geometric definition state.
    enum PickBadge {
        static var first: UIColor { pick(UIColor(red: 0.13, green: 0.45, blue: 1.0, alpha: 1), UIColor(red: 0.10, green: 0.34, blue: 0.78, alpha: 1)) }
        static var second: UIColor { pick(UIColor(red: 0.95, green: 0.52, blue: 0.10, alpha: 1), UIColor(red: 0.72, green: 0.36, blue: 0.04, alpha: 1)) }
        static var ring: UIColor { pick(UIColor.white, UIColor(white: 0.12, alpha: 1)) }
        static let ringWidth: CGFloat = 2.0
        static let radius: CGFloat = 14
        static let fontSize: CGFloat = 15
        static let text = UIColor.white
        static var extrudeArrow: UIColor { first }
        static var extrudeArrowHalo: UIColor { pick(UIColor.white, UIColor(white: 0.12, alpha: 1)) }
        static let extrudeArrowHaloAlpha: CGFloat = 0.88
        static let extrudeArrowOuterWidth: CGFloat = 8
        static let extrudeArrowWidth: CGFloat = 5
    }

    /// Floating icon buttons and distance labels anchored beside handles, picks
    /// or annotations on the canvas (never in screen corners or side panels).
    enum FloatingBadge {
        static let iconSize: CGFloat = 36
        static let iconFontSize: CGFloat = 15
        static var iconBackground: UIColor { pick(UIColor(red: 0.13, green: 0.145, blue: 0.17, alpha: 0.94), UIColor(red: 0.975, green: 0.972, blue: 0.962, alpha: 0.96)) }
        static var iconForeground: UIColor { pick(UIColor(white: 0.95, alpha: 1), UIColor(white: 0.14, alpha: 1)) }
        static let activeBackground = UIColor.systemBlue
        static let activeForeground = UIColor.white
        static var disabledBackground: UIColor { pick(UIColor(white: 0.34, alpha: 0.88), UIColor(white: 0.68, alpha: 0.90)) }
        static var stroke: UIColor { pick(UIColor.white, UIColor(white: 0.12, alpha: 1)) }
        static let strokeAlpha: CGFloat = 0.22
        static let strokeWidth: CGFloat = 1.0
        static let cornerRadius: CGFloat = 10
        static let capsuleStrokeAlpha: CGFloat = 0.16
        static let capsuleStrokeWidth: CGFloat = 0.6
        static var labelBackground: UIColor { pick(UIColor(red: 0.105, green: 0.12, blue: 0.145, alpha: 0.95), UIColor(red: 0.992, green: 0.992, blue: 0.988, alpha: 0.97)) }
        static var labelForeground: UIColor { pick(UIColor.white, UIColor(white: 0.09, alpha: 1)) }
        static var labelTitleForeground: UIColor { pick(UIColor(white: 1.0, alpha: 0.72), UIColor(white: 0.22, alpha: 0.78)) }
        static var labelUnitForeground: UIColor { pick(UIColor(white: 1.0, alpha: 0.56), UIColor(white: 0.26, alpha: 0.64)) }
        static let labelFontSize: CGFloat = 15
        static let labelTitleFontSize: CGFloat = 12
        static let labelUnitFontSize: CGFloat = 11.5
        static let labelHeight: CGFloat = 36
        static let labelMinWidth: CGFloat = 68
        static let labelMaxWidth: CGFloat = 156
        static let labelHorizontalPadding: CGFloat = 12
        static let labelContentSpacing: CGFloat = 6
        static let labelUnitSpacing: CGFloat = 1.5
        static let accentDotSize: CGFloat = 6
        static let idleDotAlpha: CGFloat = 0.78
        static var stretchBorder: UIColor { pick(UIColor(red: 0.24, green: 0.62, blue: 1.0, alpha: 0.95), UIColor(red: 0.04, green: 0.44, blue: 0.94, alpha: 0.92)) }
        static var cutBorder: UIColor { pick(UIColor(red: 1.0, green: 0.58, blue: 0.20, alpha: 0.95), UIColor(red: 0.85, green: 0.39, blue: 0.02, alpha: 0.92)) }
        static var idleBorder: UIColor { pick(UIColor(white: 1.0, alpha: 0.22), UIColor(white: 0.08, alpha: 0.16)) }
        static var errorBorder: UIColor { Geometry.error }
        static let borderWidth: CGFloat = 1.25
        static let shadowColor = UIColor.black
        static var shadowOpacity: CGFloat { appearance == .light ? 0.14 : 0.32 }
        static let shadowRadius: CGFloat = 8
        static let shadowY: CGFloat = 3

        static func formatNumber(_ value: Double, signed: Bool = false) -> String {
            let clean = abs(value) < 1e-9 ? 0.0 : value
            let formatted = clean.formatted(.number.locale(Locale(identifier: "en_US_POSIX")).grouping(.never).precision(.fractionLength(0...4)))
            if signed && clean > 0 { return "+" + formatted }
            return formatted
        }

        static func formatDimension(_ value: Double, unit: String = "mm", signed: Bool = false) -> String {
            formatNumber(value, signed: signed) + unit
        }

        static func attributedDimension(title: String?, value: Double, unit: String = "mm", signed: Bool = false) -> NSAttributedString {
            let result = NSMutableAttributedString()
            if let title, !title.isEmpty {
                result.append(NSAttributedString(string: title + "  ", attributes: [
                    .font: UIFont.systemFont(ofSize: labelTitleFontSize, weight: .medium),
                    .foregroundColor: labelTitleForeground
                ]))
            }
            result.append(NSAttributedString(string: formatNumber(value, signed: signed), attributes: [
                .font: UIFont.monospacedDigitSystemFont(ofSize: labelFontSize, weight: .semibold),
                .foregroundColor: labelForeground
            ]))
            if !unit.isEmpty {
                result.append(NSAttributedString(string: unit, attributes: [
                    .font: UIFont.systemFont(ofSize: labelUnitFontSize, weight: .medium),
                    .foregroundColor: labelUnitForeground
                ]))
            }
            return result
        }
    }

    enum SplitPreview {
        static var plane: UIColor { pick(UIColor(red: 0.24, green: 0.56, blue: 1.0, alpha: 1), UIColor(red: 0.12, green: 0.38, blue: 0.78, alpha: 1)) }
        static var error: UIColor { Geometry.error }
        static let fillAlpha: CGFloat = 0.15
        static let width: CGFloat = 1.5
    }

    /// DimensionPad canvas calculator tokens. Error text borrows Geometry.error
    /// (validation feedback), not a geometry definition state.
    enum Pad {
        static var background: UIColor { pick(UIColor(white: 0.14, alpha: 1), UIColor(red: 0.969, green: 0.961, blue: 0.941, alpha: 1)) }
        static var keyBackground: UIColor { pick(UIColor(white: 1, alpha: 0.09), UIColor(white: 0, alpha: 0.08)) }
        static let okBackground = FloatingBadge.activeBackground
        static var keyForeground: UIColor { pick(UIColor.white, UIColor(white: 0.11, alpha: 1)) }
        static let okForeground = FloatingBadge.activeForeground
        static var entryBackground: UIColor { pick(UIColor(white: 1, alpha: 0.16), UIColor(white: 0, alpha: 0.08)) }
        static var titleForeground: UIColor { Badge.foreground }
        static var readoutForeground: UIColor { Badge.foreground }
        static var borderColor: UIColor { pick(UIColor(white: 1, alpha: 0.22), UIColor(white: 0, alpha: 0.18)) }
        static var error: UIColor { Geometry.error }
        static let strokeWidth: CGFloat = 1
        static let cornerRadius: CGFloat = 16
        static let keyCornerRadius: CGFloat = 8
        static let width: CGFloat = 296
        static let height: CGFloat = 296
        static let keyHeight: CGFloat = 44
        static let headerHeight: CGFloat = 44
        static let errorHeight: CGFloat = 20
        static let spacing: CGFloat = 5
        static let contentSpacing: CGFloat = 6
        static let horizontalPadding: CGFloat = 10
        static let verticalPadding: CGFloat = 10
        static let disabledOpacity: CGFloat = 0.45
        static let fontSize: CGFloat = 21
        /// Envelope used only by the legacy static `position(_:in:railInset:)` wrapper.
        static let positionEnvelope = CGSize(width: 296, height: 240)
    }

    /// Neutral left-rail tool chrome tokens (never encode sketch definition state).
    enum Chrome {
        static var railBackground: UIColor { pick(UIColor(white: 0.17, alpha: 0.97), UIColor(red: 0.910, green: 0.902, blue: 0.882, alpha: 0.97)) }
        static var railStroke: UIColor { pick(UIColor(white: 1, alpha: 0.13), UIColor(white: 0, alpha: 0.14)) }
        static var railActiveForeground: UIColor { pick(UIColor.black, UIColor.white) }
        static var railIdleForeground: UIColor { pick(UIColor.white, UIColor(white: 0.11, alpha: 1)) }
        static var railActiveBackground: UIColor { pick(UIColor.white, UIColor(white: 0.12, alpha: 1)) }
        static let railIdleBackground = UIColor.clear
        static var railTriangleActive: UIColor { pick(UIColor(white: 0, alpha: 0.6), UIColor(white: 1, alpha: 0.75)) }
        static var railTriangleIdle: UIColor { pick(UIColor(white: 1, alpha: 0.85), UIColor(white: 0.11, alpha: 0.80)) }
        static var railDetailForeground: UIColor { pick(UIColor(white: 1, alpha: 0.72), UIColor(white: 0.25, alpha: 1)) }
        static var cubeFace: UIColor { pick(UIColor(white: 0.22, alpha: 1), UIColor(white: 0.78, alpha: 1)) }
        static var cubeText: UIColor { pick(UIColor.white, UIColor(white: 0.12, alpha: 1)) }
        static var cubeStroke: UIColor { pick(UIColor(white: 1, alpha: 0.35), UIColor(white: 0.12, alpha: 0.40)) }
        static let shadowColor = UIColor.black
        static let shadowOpacity: CGFloat = 0.12
        static let disabledOpacity: CGFloat = 0.45
        static let iconFontSize: CGFloat = 18
        static let iconSize: CGFloat = 20
        static let iconBox: CGFloat = 36
        static let titleFontSize: CGFloat = 13
        static let detailFontSize: CGFloat = 10
        static let railWidth: CGFloat = 44
        static let railSpacing: CGFloat = 7
        static let railLabelWidth: CGFloat = 74
        static let railItemWidth: CGFloat = railWidth + railSpacing + railLabelWidth
        /// The 44pt icon rail plus its adjacent label column. Canvas overlays
        /// and floating controls reserve this whole strip.
        static let railPanelWidth: CGFloat = 128
        static let railOuterPadding: CGFloat = 8
        static let topBarHeight: CGFloat = 40
        static let topBarClearance: CGFloat = topBarHeight + railOuterPadding * 2
        static let itemWidth: CGFloat = 44
        static let itemHeight: CGFloat = 44
        static let cornerRadius: CGFloat = 8
        static let triangleSize: CGFloat = 8
    }

    /// Metal viewport colours. Body materials stay on the user/style path;
    /// only the surrounding canvas, grid, axes and idle edges follow appearance.
    enum Viewport {
        static var canvas: UIColor { pick(UIColor(red: 0.075, green: 0.085, blue: 0.10, alpha: 1), UIColor(red: 0.933, green: 0.941, blue: 0.953, alpha: 1)) }
        static var grid: UIColor { pick(UIColor(red: 0.16, green: 0.20, blue: 0.25, alpha: 1), UIColor(red: 0.72, green: 0.75, blue: 0.78, alpha: 1)) }
        static var edge: UIColor { pick(UIColor(red: 0.06, green: 0.16, blue: 0.26, alpha: 1), UIColor(red: 0.18, green: 0.22, blue: 0.28, alpha: 1)) }
        static var hiddenEdge: UIColor { pick(UIColor(red: 0.42, green: 0.49, blue: 0.58, alpha: 1), UIColor(red: 0.42, green: 0.45, blue: 0.50, alpha: 1)) }
        static var axisX: UIColor { Overlay3D.axisX }
        static var axisY: UIColor { Overlay3D.axisY }
        static var selected: UIColor { Geometry.selected }
    }

    static func contrastRatio(_ a: UIColor, _ b: UIColor) -> CGFloat {
        func channel(_ value: CGFloat) -> CGFloat {
            value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4)
        }
        func luminance(_ color: UIColor) -> CGFloat {
            let (r, g, b, _) = rgb(color)
            return 0.2126 * channel(r) + 0.7152 * channel(g) + 0.0722 * channel(b)
        }
        let l1 = luminance(a), l2 = luminance(b)
        return (max(l1, l2) + 0.05) / (min(l1, l2) + 0.05)
    }

    /// Design targets: ordinary text 4.5:1, key graphics 3:1 against the canvas.
    static func contrastFailure() -> String? {
        let previous = appearance
        defer { _ = apply(previous) }
        for style in [UIUserInterfaceStyle.dark, .light] {
            guard apply(style) else { return "apply \(style.rawValue)" }
            let name = style == .light ? "light" : "dark"
            let canvas = Surface.canvas
            let graphics: [(String, UIColor)] = [
                ("underDefined", Geometry.underDefined), ("fullyDefined", Geometry.fullyDefined),
                ("selected", Geometry.selected), ("error", Geometry.error),
                ("helper", Line.helper), ("snap", Snap.color),
                ("axisX", Line.axisX), ("axisY", Line.axisY)
            ]
            for (role, color) in graphics {
                let ratio = contrastRatio(color, canvas)
                if ratio < 3 { return "\(name) \(role) \(String(format: "%.2f", ratio))" }
            }
            // Dark idle edges sit on shaded faces, matching the existing CAD
            // outline. Light edges must also stay readable against the canvas.
            if style == .light {
                let edge = contrastRatio(Viewport.edge, Viewport.canvas)
                if edge < 3 { return "light viewportEdge \(String(format: "%.2f", edge))" }
            }
            let textPairs: [(String, UIColor, UIColor)] = [
                ("dimension", Dimension.color, canvas),
                ("badge", Badge.foreground, Badge.background),
                ("pad", Pad.keyForeground, Pad.background),
                ("rail", Chrome.railIdleForeground, Chrome.railBackground),
                ("railDetail", Chrome.railDetailForeground, Chrome.railBackground),
                ("icon", FloatingBadge.iconForeground, FloatingBadge.iconBackground),
                ("floatingLabel", FloatingBadge.labelForeground, FloatingBadge.labelBackground)
            ]
            for (role, fg, bg) in textPairs {
                let ratio = contrastRatio(fg, bg)
                if ratio < 4.5 { return "\(name) \(role) \(String(format: "%.2f", ratio))" }
            }
        }
        let held = appearance
        if apply(.unspecified) || appearance != held { return "unspecified fallback" }
        return nil
    }

    static func verifyContrast() -> Bool { contrastFailure() == nil }

    /// Canvas labels follow GB/T 4458.4: millimetre values omit "mm".
    static let showsMillimetreSuffixOnCanvas = false

    static func canvasSuffix(_ unit: String) -> String {
        unit == "mm" ? (showsMillimetreSuffixOnCanvas ? " mm" : "") : unit
    }

    static func length(_ value: Double) -> String {
        String(format:"%.3f",value) + canvasSuffix("mm")
    }
}

// Both the inspector and persistent dimensions use the live badge rectangle.
struct DimensionDrawing {
    private typealias Style = SketchStyle.Dimension
    private let lines = CGMutablePath()
    private let heads = CGMutablePath()

    private func line(_ a:CGPoint,_ b:CGPoint) {
        lines.move(to:a)
        lines.addLine(to:b)
    }

    private func arrow(_ tip:CGPoint,_ angle:CGFloat) {
        let x = cos(angle), y = sin(angle)
        let base = CGPoint(x:tip.x-x*Style.arrowLength,y:tip.y-y*Style.arrowLength)
        heads.move(to:tip)
        for side in [-Style.arrowHalfWidth, Style.arrowHalfWidth] {
            heads.addLine(to:CGPoint(x:base.x-y*side,y:base.y+x*side))
        }
        heads.closeSubpath()
    }

    func leader(to tip:CGPoint,from label:CGPoint) {
        line(label,tip)
        arrow(tip,atan2(tip.y-label.y,tip.x-label.x))
    }

    @discardableResult
    func linear(_ a:CGPoint,_ b:CGPoint,label:CGRect) -> (CGPoint,CGPoint) {
        let angle = atan2(b.y-a.y,b.x-a.x)
        let x = cos(angle), y = sin(angle)
        let length = hypot(b.x-a.x,b.y-a.y)
        let along = (label.midX-a.x)*x+(label.midY-a.y)*y
        var offset = (label.midY-a.y)*x-(label.midX-a.x)*y
        let sign:CGFloat = offset < 0 ? -1 : 1
        func point(_ u:CGFloat,_ v:CGFloat) -> CGPoint {
            CGPoint(x:a.x+x*u-y*v,y:a.y+y*u+x*v)
        }
        // Keep both tips clear even when the number crosses a witness line.
        let clearance = label.insetBy(dx:-Style.arrowLength,dy:-Style.arrowLength)
        if clearance.contains(point(0,offset)) || clearance.contains(point(length,offset)) {
            offset += sign*(abs(y)*label.width/2+abs(x)*label.height/2+Style.arrowLength)
            line(CGPoint(x:label.midX,y:label.midY),point(along,offset))
        }
        for u in [CGFloat.zero,length] {
            line(point(u,sign*Style.extensionGap),point(u,offset+sign*Style.extensionOvershoot))
        }
        let start = point(0,offset), end = point(length,offset)
        let outside = length < 3*Style.arrowLength
        let extra = outside ? 2*Style.arrowLength : 0
        line(point(min(-extra,along),offset),point(max(length+extra,along),offset))
        arrow(start,outside ? angle : angle + .pi)
        arrow(end,outside ? angle + .pi : angle)
        return (start,end)
    }

    func radial(_ center:CGPoint,radius:CGFloat,label:CGRect,start:CGFloat = 0,sweep:CGFloat = 2 * .pi) {
        let target = CGPoint(x:label.midX,y:label.midY)
        let angle = atan2(target.y-center.y,target.x-center.x)
        let sign:CGFloat = sweep < 0 ? -1 : 1
        let turn = 2*CGFloat.pi
        let t = ((angle-start)*sign+turn).truncatingRemainder(dividingBy:turn)
        let span = abs(sweep)
        let closest = t <= span ? t : (t-span < turn-t ? span : 0)
        func tip(_ u:CGFloat) -> CGPoint {
            CGPoint(x:center.x+radius*cos(start+sign*u),y:center.y+radius*sin(start+sign*u))
        }
        let margin = label.insetBy(dx:-Style.arrowLength,dy:-Style.arrowLength)
        let step = turn/48
        var u = closest
        search: for index in 0...48 {
            let delta = CGFloat(index)*step
            for candidate in [closest+delta,closest-delta] {
                if candidate >= 0 && candidate <= span && !margin.contains(tip(candidate)) {
                    u = candidate
                    break search
                }
            }
        }
        let p = tip(u)
        line(center,p)
        line(p,target)
        arrow(p,start+sign*u)
    }

    func angular(_ center:CGPoint,from a:CGPoint,to b:CGPoint,sweep:CGFloat,label:CGPoint) {
        let start = atan2(a.y-center.y,a.x-center.x)
        let radius = max(2*Style.arrowLength,hypot(label.x-center.x,label.y-center.y))
        let sign:CGFloat = sweep < 0 ? -1 : 1
        lines.move(to:CGPoint(x:center.x+radius*cos(start),y:center.y+radius*sin(start)))
        lines.addArc(center:center,radius:radius,startAngle:start,endAngle:start+sweep,clockwise:sweep < 0)
        let t = ((atan2(label.y-center.y,label.x-center.x)-start)*sign+2 * .pi)
            .truncatingRemainder(dividingBy:2 * .pi)
        for first in [true,false] {
            let angle = first ? start : start+sweep
            let tip = CGPoint(x:center.x+radius*cos(angle),y:center.y+radius*sin(angle))
            line(first ? a : b,tip)
            arrow(tip,angle+(first ? -sign : sign)*CGFloat.pi/2)
            if t > abs(sweep), first == (2 * .pi-t < t-abs(sweep)) { line(tip,label) }
        }
    }

    func draw(in ctx:CGContext) {
        ctx.saveGState()
        ctx.setLineDash(phase:0,lengths:[])
        ctx.setStrokeColor(Style.color.cgColor)
        ctx.setFillColor(Style.color.cgColor)
        ctx.setLineWidth(Style.lineWidth)
        ctx.addPath(lines)
        ctx.strokePath()
        ctx.addPath(heads)
        ctx.fillPath()
        ctx.restoreGState()
    }
}
