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

/// Single source of truth for sketch canvas styling.
///
/// Values, roles and the state mapping are documented in
/// docs/sketch-style-tokens.md and the rules in
/// docs/06-interaction-rules.md. Keep drawing code on these tokens instead of
/// adding literal colours, widths or dash patterns at call sites.
enum SketchStyle {
    // MARK: Surface and reference line work

    enum Surface {
        static let canvas = UIColor(white: 0.075, alpha: 1)
        static let grid = UIColor(white: 1, alpha: 0.075)
        static let gridWidth: CGFloat = 0.6
        static let reference = UIColor(white: 0.78, alpha: 0.30)
        static let referenceWidth: CGFloat = 0.8
    }

    // MARK: Geometry: colour is definition state, never type

    enum Geometry {
        static let width: CGFloat = 2.0
        static let underDefined = UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 1)
        static let fullyDefined = UIColor(red: 0.25, green: 0.84, blue: 0.52, alpha: 1)
        static let selected = UIColor.systemOrange
        static let error = UIColor.systemRed
        static let constructionAlpha: CGFloat = 0.64
        static let fill = UIColor(red: 0.18, green: 0.70, blue: 0.68, alpha: 1)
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
        static let helper = UIColor(red: 0.69, green: 0.59, blue: 1.0, alpha: 1)
        static let helperAlpha: CGFloat = 0.86
        static let axisX = UIColor(red: 1.0, green: 0.42, blue: 0.37, alpha: 1)
        static let axisY = UIColor(red: 0.26, green: 0.82, blue: 0.52, alpha: 1)
        static let axisAlpha: CGFloat = 0.42
        static let handleGuideAlpha: CGFloat = 0.85
        static let angleArcWidth: CGFloat = 1.5
        static let dashHelper: [CGFloat] = [5, 4]
        static let dashConstruction: [CGFloat] = [6, 4]
        static let dashTransform: [CGFloat] = [9, 5]
    }

    // MARK: Points and handles

    enum Point {
        static let helper = Line.helper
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
        static let ring = UIColor.white
        static let knobInk = UIColor.black
        static let transformRadius: CGFloat = 7
        static let transformRingRadius: CGFloat = 9
        static let rotationKnobRadius: CGFloat = 10.0
    }

    // MARK: Snap feedback

    enum Snap {
        static let color = UIColor(red: 0.20, green: 0.88, blue: 0.75, alpha: 1)
        static let haloAlpha: CGFloat = 0.22
        static let haloRadius: CGFloat = 19
        static let ringRadius: CGFloat = 11
        static let ringWidth: CGFloat = 2.5
        static let dotRadius: CGFloat = 4
    }

    // MARK: Dimension annotation (GB/T 4458.4 structure)

    enum Dimension {
        static let color = UIColor(red: 0.92, green: 0.90, blue: 0.85, alpha: 1)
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
        static let backdrop = UIColor(white: 0.075, alpha: 0.94)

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
        static let background = UIColor(white: 0.16, alpha: 0.96)
        static let foreground = UIColor(red: 0.92, green: 0.90, blue: 0.85, alpha: 1)
        static let fontSize: CGFloat = 11
        static let cornerRadius: CGFloat = 4
        static let padding = CGSize(width: 5, height: 2)
        static let offset: CGFloat = 13
    }

    // MARK: 3D world-overlay planes, axes, pick-order badges and extrude arrow

    enum Overlay3D {
        static let planeActiveFill = UIColor.systemBlue.withAlphaComponent(0.38)
        static let planeIdleFill = UIColor(white: 1, alpha: 0.075)
        static let planeActiveStroke = UIColor.cyan
        static let planeIdleStroke = UIColor(white: 1, alpha: 0.50)
        static let planeActiveText = UIColor.cyan
        static let planeIdleText = UIColor(white: 1, alpha: 0.85)
        static let planeActiveWidth: CGFloat = 2.8
        static let planeIdleWidth: CGFloat = 1.3
        static let planeActiveFontSize: CGFloat = 15
        static let planeIdleFontSize: CGFloat = 12
        static let axisZ = UIColor(red: 0.32, green: 0.58, blue: 1.0, alpha: 1)
        static let axisX = UIColor(red: 0.86, green: 0.37, blue: 0.32, alpha: 1)
        static let axisY = UIColor(red: 0.26, green: 0.65, blue: 0.45, alpha: 1)
        static let axisAlpha: CGFloat = 0.95
        static let axisWidth: CGFloat = 2.0
        // Base-plane fold-in transition overlay (entry feedback, not a 2D definition state).
        static let planeTurnFill = UIColor.systemBlue
        static let planeTurnGridColor = UIColor.white
        static let planeTurnStrokeColor = UIColor.cyan
        static let planeTurnGridWidth: CGFloat = 0.75
        static let planeTurnRevealWidth: CGFloat = 1.6
        static let planeTurnFlipStartWidth: CGFloat = 2.8
        static let planeTurnFlipWidthDrop: CGFloat = 1.2
    }

    /// Pick-order badges (1/2) and the extrude direction arrow in the 3D overlay.
    /// first/second distinguish pick order, not geometric definition state.
    enum PickBadge {
        static let first = UIColor(red: 0.13, green: 0.45, blue: 1.0, alpha: 1)
        static let second = UIColor(red: 0.95, green: 0.52, blue: 0.10, alpha: 1)
        static let ring = UIColor.white
        static let ringWidth: CGFloat = 2.0
        static let radius: CGFloat = 14
        static let fontSize: CGFloat = 15
        static let text = UIColor.white
        static let extrudeArrow = UIColor(red: 0.17, green: 0.43, blue: 1.0, alpha: 1)
        static let extrudeArrowHalo = UIColor.white
        static let extrudeArrowHaloAlpha: CGFloat = 0.88
        static let extrudeArrowOuterWidth: CGFloat = 8
        static let extrudeArrowWidth: CGFloat = 5
    }

    /// Floating icon buttons and distance labels anchored beside handles, picks
    /// or annotations on the canvas (never in screen corners or side panels).
    enum FloatingBadge {
        static let iconSize: CGFloat = 38
        static let iconFontSize: CGFloat = 15
        static let iconBackground = UIColor(white: 0.16, alpha: 0.96)
        static let iconForeground = UIColor(red: 0.92, green: 0.90, blue: 0.85, alpha: 1)
        static let activeBackground = UIColor.systemBlue
        static let activeForeground = UIColor.white
        static let disabledBackground = UIColor(white: 0.42, alpha: 0.92)
        static let stroke = UIColor.white
        static let strokeAlpha: CGFloat = 0.24
        static let strokeWidth: CGFloat = 1.0
        static let cornerRadius: CGFloat = 10
        static let capsuleStrokeAlpha: CGFloat = 0.16
        static let capsuleStrokeWidth: CGFloat = 0.6
        static let labelBackground = UIColor.white
        static let labelForeground = UIColor(white: 0.08, alpha: 1)
        static let labelFontSize: CGFloat = 14
        static let labelHeight: CGFloat = 40
        static let labelMaxWidth: CGFloat = 126
        static let stretchBorder = UIColor.systemBlue
        static let cutBorder = UIColor.systemOrange
        static let borderWidth: CGFloat = 1.5
    }

    enum SplitPreview {
        static let plane = UIColor(red: 0.24, green: 0.56, blue: 1.0, alpha: 1)
        static let error = UIColor.systemRed
        static let fillAlpha: CGFloat = 0.15
        static let width: CGFloat = 1.5
    }

    /// DimensionPad canvas calculator tokens. Error text borrows Geometry.error
    /// (validation feedback), not a geometry definition state.
    enum Pad {
        static let background = UIColor(white: 0.14, alpha: 1)
        static let keyBackground = UIColor(white: 1, alpha: 0.09)
        static let okBackground = FloatingBadge.activeBackground
        static let keyForeground = UIColor.white
        static let okForeground = FloatingBadge.activeForeground
        static let entryBackground = UIColor(white: 1, alpha: 0.16)
        static let titleForeground = Badge.foreground
        static let readoutForeground = Badge.foreground
        static let borderColor = UIColor(white: 1, alpha: 0.22)
        static let error = Geometry.error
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
        static let railActiveForeground = UIColor.black
        static let railIdleForeground = UIColor.white
        static let railActiveBackground = UIColor.white
        static let railIdleBackground = UIColor.clear
        static let railTriangleActive = UIColor(white: 0, alpha: 0.6)
        static let railTriangleIdle = UIColor(white: 1, alpha: 0.85)
        static let shadowColor = UIColor.black
        static let shadowOpacity: CGFloat = 0.12
        static let disabledOpacity: CGFloat = 0.45
        static let iconFontSize: CGFloat = 17
        static let titleFontSize: CGFloat = 9
        static let itemWidth: CGFloat = 44
        static let itemHeight: CGFloat = 44
        static let iconSize: CGFloat = 17
        static let cornerRadius: CGFloat = 8
        static let triangleSize: CGFloat = 8
    }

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
