import SwiftUI
import simd

struct SketchInspector: View {
    let draft: Draft
    let edge: EdgeMeasurements
    let scaled: CGFloat
    let save: (DimensionKey,SketchUV) -> Void
    let open: (MeasureField,Bool,CGPoint) -> Void
    @State private var point: MeasureField?
    @State private var drag: (field:MeasureField, delta:CGSize)?

    private func project(_ p: SketchUV, _ size: CGSize) -> CGPoint {
        let k = max(0.001,min(size.width,size.height)/120*draft.scale)
        let x = (p.u-draft.center.x)*k, y = (draft.center.y-p.v)*k
        let a = draft.rotation
        return CGPoint(x:size.width/2+draft.offset.width+x*cos(a)-y*sin(a),
                       y:size.height/2+draft.offset.height+x*sin(a)+y*cos(a))
    }
    private func text(_ value: Double) -> String {
        value.formatted(.number.grouping(.never).precision(.fractionLength(0...4)))
    }
    private func markers(_ size: CGSize, _ boxes:[MeasureField:CGRect]) -> some View {
        Canvas { ctx,_ in
            let drawing = DimensionDrawing()
            let a = project(edge.a,size), b = project(edge.b,size)
            for f in edge.fields {
                guard let box = boxes[f] else { continue }
                let label = CGPoint(x:box.midX,y:box.midY)
                if let c = edge.center {
                    let center = project(c,size)
                    let start = atan2(a.y-center.y,a.x-center.x)
                    if f == .sweep {
                        drawing.angular(center,from:a,to:b,sweep:-edge.sweep,label:label)
                    } else if f == .radius {
                        let radius = edge.radius*min(size.width,size.height)/120*draft.scale
                        drawing.radial(center,radius:radius,label:box,start:start,
                                       sweep:edge.circle ? 2 * .pi : -edge.sweep)
                    } else {
                        drawing.leader(to:guide(f,size).0,from:label)
                    }
                } else if f == .length {
                    drawing.linear(a,b,label:box)
                } else {
                    drawing.leader(to:a,from:label)
                }
            }
            ctx.withCGContext { drawing.draw(in:$0) }
            for field in edge.points {
                let p = project(edge.point(field),size)
                let r = SketchStyle.Point.handleRadius
                let dot = Path(ellipseIn:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
                let color = Color(uiColor: SketchStyle.Point.helper)
                ctx.fill(dot, with: .color(color))
                ctx.stroke(dot,with:.color(Color(uiColor:SketchStyle.Point.ring)),lineWidth: SketchStyle.Point.vertexRingWidth)
            }
        }.allowsHitTesting(false)
    }

    private func guide(_ f: MeasureField,_ size: CGSize) -> (CGPoint,CGPoint) {
        let a = project(edge.a,size), b = project(edge.b,size)
        let mid = project(edge.point(.middle),size)
        if let center = edge.center {
            let c = project(center,size)
            let fraction = f == .radius ? 0.0 : f == .arcLength ? 0.8 : 0.5
            let p = project(edge.polar(fraction,r:edge.radius,turn:edge.sweep),size)
            let angle = edge.circle ? -Double.pi/4 : atan2(p.y-c.y,p.x-c.x)
            let r = edge.radius*min(size.width,size.height)/120*draft.scale
            func radial(_ extra: CGFloat) -> CGPoint {
                CGPoint(x:c.x+(r+extra)*cos(angle),y:c.y+(r+extra)*sin(angle))
            }
            return (f == .radius ? c : radial(f == .sweep ? 32 : 0),radial(f == .sweep ? 78 : 70))
        }
        let len = max(1,hypot(b.x-a.x,b.y-a.y))
        let dx = (b.y-a.y)/len, dy = (a.x-b.x)/len
        let base = f == .length ? mid : a
        let offset: CGFloat = f == .length ? 65 : -65
        return (base,CGPoint(x:base.x+dx*offset,y:base.y+dy*offset))
    }

    private func key(_ f:MeasureField) -> DimensionKey {
        .edge(edge.pick.contour,edge.pick.index,f)
    }

    private func reference(_ f:MeasureField,_ size:CGSize) -> CGPoint {
        if f == .radius, let c = edge.center { return project(c,size) }
        return guide(f,size).0
    }

    private func layout(_ size: CGSize) -> [MeasureField:CGRect] {
        let m = SketchStyle.Dimension.Metrics(size,scaled:scaled)
        let inset = m.railInset(size)
        let handles = edge.points.map { project(edge.point($0),size) }
        var used = handles.map { CGRect(x:$0.x-15,y:$0.y-15,width:30,height:30) }
        var boxes = [MeasureField:CGRect]()
        // Reserve moved labels before placing automatic ones.
        let fields = edge.fields.filter { draft.labelOffsets[key($0)] != nil } + edge.points +
            edge.fields.filter { draft.labelOffsets[key($0)] == nil }
        for f in fields {
            let isPoint = f.coordinate
            let w = min(max(80,size.width-2*inset),m.width(isPoint ? f.title : label(f),minimum:isPoint ? 54 : 78))
            let h = isPoint ? max(44,m.height-6) : m.height
            let extent = CGSize(width:w,height:h)
            let p = project(edge.point(f),size)
            let base = isPoint ? CGPoint(x:p.x,y:p.y+h/2+21) : guide(f,size).1
            let moved = draft.labelPoint(key(f),from:reference(f,size),canvas:size)
            var best = CGRect.zero
            var score = CGFloat.infinity
            for y in [0,-1,1,-2,2,-3,3,-4,4] {
                for x in [0,-1,1,-2,2] {
                    let dx = CGFloat(x)*(w+SketchStyle.Dimension.spacing)
                    let dy = CGFloat(y)*(h+SketchStyle.Dimension.spacing)
                    let cx = min(size.width-inset-w/2,max(inset+w/2,base.x+dx))
                    let pos = SketchStyle.Dimension.clamp(moved ?? CGPoint(x:cx,y:base.y+dy),extent:extent,canvas:size)
                    let rect = CGRect(x:pos.x-w/2,y:pos.y-h/2,width:w,height:h)
                    let distance = hypot(base.x-pos.x,base.y-pos.y)
                    if distance >= score { continue }
                    let penalty = used.contains { $0.intersects(rect.insetBy(dx:-5,dy:-5)) } ? CGFloat(10000) : 0
                    if distance+penalty < score { score = distance+penalty; best = rect }
                    if moved != nil || score == 0 { break }
                }
                if moved != nil || score == 0 { break }
            }
            boxes[f] = best
            used.append(best)
        }
        return boxes
    }

    private func preview(_ boxes:[MeasureField:CGRect],_ size:CGSize) -> [MeasureField:CGRect] {
        guard let drag, let box = boxes[drag.field] else { return boxes }
        var result = boxes
        let p = translatedLabel(CGPoint(x:box.midX,y:box.midY),drag.delta,box.size,size)
        result[drag.field] = box.offsetBy(dx:p.x-box.midX,dy:p.y-box.midY)
        return result
    }

    func location(_ field: MeasureField,_ size: CGSize) -> CGPoint {
        if let box = layout(size)[field] { return CGPoint(x:box.midX,y:box.midY) }
        return project(edge.point(field),size)
    }

    func keypad(_ anchor: CGPoint,_ size: CGSize) -> CGPoint {
        DimensionPad.position(anchor,in:size)
    }

    private func label(_ f: MeasureField) -> String {
        let prefix = f == .radius ? "R " : f == .arcLength ? AppText.text("Arc length ") : f == .direction ? "∠ " : ""
        return prefix+text(edge.value(f))+SketchStyle.canvasSuffix(f.degrees ? "°" : "mm")
    }

    var body: some View {
        GeometryReader { geo in
            let size = geo.size
            let m = SketchStyle.Dimension.Metrics(size,scaled:scaled)
            let boxes = layout(size)
            markers(size,preview(boxes,size))
            ForEach(edge.fields,id:\.self) { f in
                if let box = boxes[f] {
                    let base = CGPoint(x:box.midX,y:box.midY)
                    let delta = drag?.field == f ? drag?.delta : nil
                    MovableDimension(extent:box.size,point:translatedLabel(base,delta,box.size,size),
                        open:{ open(f,false,$0) },move:{ delta,finished in
                            drag = finished ? nil : delta.map { (f,$0) }
                            guard finished, let delta else { return }
                            let end = translatedLabel(base,delta,box.size,size)
                            let anchor = reference(f,size)
                            save(key(f),draft.labelVector(CGPoint(x:end.x-anchor.x,y:end.y-anchor.y),canvas:size))
                        }) {
                        Text(label(f)).font(.system(size:m.value,weight:.semibold).monospacedDigit())
                            .lineLimit(1).minimumScaleFactor(0.85)
                    }
                }
            }
            ForEach(edge.points,id:\.self) { f in
                if let box = boxes[f] {
                    Button { point = point == f ? nil : f } label: {
                        Text(f.rawValue).font(.system(size:m.caption,weight:.medium))
                            .frame(width:box.width,height:box.height)
                            .foregroundStyle(Color(uiColor:SketchStyle.Badge.foreground))
                            .background(Color(uiColor:SketchStyle.Badge.background),in:RoundedRectangle(cornerRadius:SketchStyle.Dimension.cornerRadius))
                            .contentShape(Rectangle())
                    }.buttonStyle(.plain).position(x:box.midX,y:box.midY)
                }
            }
            if let point {
                let p = project(edge.point(point),size)
                let anchor = CGPoint(x:min(size.width-110,max(110,p.x)),y:p.y>95 ? p.y-43 : p.y+60)
                HStack(spacing:8) {
                    ForEach([false,true],id:\.self) { y in
                        Button((y ? "Y " : "X ")+text(edge.value(point,y:y))) { open(point,y,anchor) }
                            .frame(minHeight:m.height)
                    }
                }.font(.system(size:m.value).monospacedDigit()).buttonStyle(.plain).padding(.horizontal,8)
                    .foregroundStyle(Color(uiColor:SketchStyle.Dimension.color))
                    .background(Color(uiColor:SketchStyle.Dimension.backdrop),in:RoundedRectangle(cornerRadius:SketchStyle.Dimension.cornerRadius)).position(anchor)
            }
        }
    }
}

struct DimensionPad: View {
    nonisolated static func position(_ anchor:CGPoint, in size:CGSize, railInset:CGFloat = 108) -> CGPoint {
        SketchFloatingLayout.padCenter(anchor:anchor,in:size,padSize:SketchStyle.Pad.positionEnvelope,
                                       avoid:SketchFloatingLayout.defaultRailAvoid(in:size),
                                       insets:SketchLayoutInsets(top:28,left:railInset,bottom:28,right:railInset))
    }

    nonisolated static func positionedCenter(anchor:CGPoint, in size:CGSize,
        padSize:CGSize = CGSize(width:SketchStyle.Pad.width,height:SketchStyle.Pad.height),
        avoid:[CGRect] = [], insets:SketchLayoutInsets = .default) -> CGPoint {
        SketchFloatingLayout.padCenter(anchor:anchor,in:size,padSize:padSize,avoid:avoid,insets:insets)
    }

    let title: String
    let unit: String
    @Binding var text: String
    let error: String?
    let cancel: () -> Void
    let accept: () -> Void
    var canAccept: Bool = true
    var rule: SketchPadRule = .unrestricted

    @State private var model = SketchPadModel()
    @State private var lastInternalText: String?

    private var canSubmitNow: Bool { model.canSubmit(rule:rule) && canAccept }
    private var displayedError: String? { model.localError ?? error }

    private func writeBinding(_ value:String) {
        lastInternalText = value
        if text != value { text = value }
    }

    private func enter(_ key:String) {
        let value = model.press(key,rule:rule)
        if key == "OK" {
            guard value != nil, canAccept else { return }
            writeBinding(model.entry)
            accept()
            return
        }
        if model.expression.isEmpty {
            writeBinding(model.entry)
        } else if let value {
            writeBinding(SketchPadModel.formatResult(value))
        }
    }

    private func keyBackground(_ key:String) -> Color {
        if key == "OK" {
            return Color(uiColor:SketchStyle.Pad.okBackground).opacity(canSubmitNow ? 1 : SketchStyle.Pad.disabledOpacity)
        }
        return Color(uiColor:SketchStyle.Pad.keyBackground)
    }

    private func keyLabel(_ key:String) -> String {
        key == "OK" ? AppText.text("Confirm value") :
            (["⌫":AppText.text("Backspace"), "±":AppText.text("Toggle sign"), "C":AppText.text("Clear"), ".":AppText.text("Decimal point"), "÷":AppText.text("Divide by"), "×":AppText.text("Multiply by"), "−":AppText.text("Subtract"), "+":AppText.text("Add [2]")][key] ?? key)
    }

    var body: some View {
        let keys = ["7","8","9","÷","⌫","4","5","6","×","C","1","2","3","−","±","0",".","+","OK"]
        VStack(spacing:SketchStyle.Pad.contentSpacing) {
            HStack(spacing:SketchStyle.Pad.spacing) {
                Text(title).font(.caption.bold()).foregroundStyle(Color(uiColor:SketchStyle.Pad.titleForeground)).lineLimit(1)
                Spacer(minLength:SketchStyle.Pad.spacing)
                HStack(spacing:SketchStyle.Pad.spacing) {
                    Text(model.displayText.isEmpty ? " " : model.displayText).monospacedDigit().lineLimit(1).minimumScaleFactor(0.55)
                    Text(unit).font(.caption)
                }
                .foregroundStyle(Color(uiColor:SketchStyle.Pad.readoutForeground))
                .padding(.horizontal,SketchStyle.Pad.spacing)
                .padding(.vertical,SketchStyle.Pad.spacing)
                .background(Color(uiColor:SketchStyle.Pad.entryBackground),
                            in:RoundedRectangle(cornerRadius:SketchStyle.Pad.keyCornerRadius))
                .accessibilityElement(children:.combine)
                .accessibilityLabel(AppText.format("Current value, %@", title))
                .accessibilityValue("\(model.displayText) \(unit)")
                Button(action:cancel) {
                    Image(systemName:"xmark.circle.fill")
                        .frame(width:SketchStyle.Pad.keyHeight,height:SketchStyle.Pad.keyHeight)
                }
                .accessibilityLabel(AppText.text("Cancel numeric input"))
            }
            .frame(minHeight:SketchStyle.Pad.headerHeight)

            Group {
                if let message = displayedError {
                    Text(message).font(.caption).foregroundStyle(Color(uiColor:SketchStyle.Pad.error))
                        .lineLimit(1).minimumScaleFactor(0.72)
                        .accessibilityLabel(AppText.text("Numeric input hint")).accessibilityValue(message)
                }
            }
            .frame(maxWidth:.infinity,minHeight:SketchStyle.Pad.errorHeight,maxHeight:SketchStyle.Pad.errorHeight)

            Grid(horizontalSpacing:SketchStyle.Pad.spacing,verticalSpacing:SketchStyle.Pad.spacing) {
                ForEach(0..<4,id:\.self) { row in
                    GridRow {
                        ForEach(0..<(row == 3 ? 4 : 5),id:\.self) { col in
                            let key = keys[row*5+col]
                            Button { enter(key) } label: {
                                Text(key == "OK" ? "✓" : key)
                                    .foregroundStyle(Color(uiColor:key == "OK" ? SketchStyle.Pad.okForeground : SketchStyle.Pad.keyForeground))
                                    .frame(maxWidth:.infinity,minHeight:SketchStyle.Pad.keyHeight).contentShape(Rectangle())
                            }
                                .background(keyBackground(key),in:RoundedRectangle(cornerRadius:SketchStyle.Pad.keyCornerRadius))
                                .disabled(key == "OK" && !canSubmitNow)
                                .accessibilityLabel(keyLabel(key))
                                .accessibilityHint(key == "OK" && !canSubmitNow ? AppText.text("Current input is invalid") : "")
                                .gridCellColumns(key == "OK" ? 2 : 1)
                        }
                    }
                }
            }.font(.system(size:SketchStyle.Pad.fontSize,weight:.medium))
        }
        .buttonStyle(.plain)
        .padding(.horizontal,SketchStyle.Pad.horizontalPadding)
        .padding(.vertical,SketchStyle.Pad.verticalPadding)
        .frame(width:SketchStyle.Pad.width,height:SketchStyle.Pad.height)
        .background(Color(uiColor:SketchStyle.Pad.background),in:RoundedRectangle(cornerRadius:SketchStyle.Pad.cornerRadius))
        .overlay(RoundedRectangle(cornerRadius:SketchStyle.Pad.cornerRadius)
            .stroke(Color(uiColor:SketchStyle.Pad.borderColor),lineWidth:SketchStyle.Pad.strokeWidth))
        .shadow(radius:SketchStyle.Pad.cornerRadius)
        .onAppear { model.reset(forText:text) }
        .onChange(of:title) { _ in model.reset(forText:text) }
        .onChange(of:text) { _ in
            if let last = lastInternalText {
                lastInternalText = nil
                if text == last { return }
            }
            model.syncExternalText(text)
        }
    }
}

// MARK: - Compact workspace chrome

struct RailLabel: View {
    let title: String
    let systemImage: String?
    var active = false
    var badge = 0

    var body: some View {
        ZStack(alignment: .topTrailing) {
            VStack(spacing: 2) {
                if let systemImage {
                    if let icon = ToolIcon(rawValue: systemImage) {
                        ToolIconView(icon: icon).frame(width: 20, height: 20)
                    } else {
                        Image(systemName: systemImage)
                            .font(.system(size: 17, weight: .semibold))
                            .frame(height: 19)
                    }
                }
                Text(title)
                    .font(.system(size: 10, weight: .semibold))
                    .lineLimit(1)
                    .minimumScaleFactor(0.72)
            }
            .frame(width: 50, height: 43)
            .foregroundStyle(active ? Color.white : Color.primary)
            .background(active ? Color.accentColor : Color.clear,
                        in: RoundedRectangle(cornerRadius: 9, style: .continuous))
            if badge > 0 {
                Text("\(badge)")
                    .font(.system(size: 9, weight: .bold))
                    .foregroundStyle(.white)
                    .padding(.horizontal, 4)
                    .padding(.vertical, 1)
                    .background(Color.orange, in: Capsule())
                    .offset(x: 1, y: -2)
            }
        }
        .contentShape(RoundedRectangle(cornerRadius: 9, style: .continuous))
    }
}

struct RailButton: View {
    let title: String
    let systemImage: String?
    var active = false
    var badge = 0
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            RailLabel(title: title, systemImage: systemImage, active: active, badge: badge)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
        .accessibilityAddTraits(active ? .isSelected : [])
    }
}

struct RelationIcon: View {
    let kind: SketchConstraintKind
    var body: some View {
        Canvas { ctx, size in
            ctx.translateBy(x: size.width/2-12, y: size.height/2-12)
            func line(_ points: [CGPoint]) {
                var path = Path()
                path.addLines(points)
                ctx.stroke(path,with:.foreground,style:StrokeStyle(lineWidth:1.7,lineCap:.round,lineJoin:.round))
            }
            func circle(_ x: CGFloat, _ y: CGFloat, _ r: CGFloat) {
                let path = Path(ellipseIn: CGRect(x:x-r,y:y-r,width:2*r,height:2*r))
                if r <= 2 { ctx.fill(path,with:.foreground) }
                else { ctx.stroke(path,with:.foreground,lineWidth:1.6) }
            }
            switch kind {
            case .parallel:
                line([.init(x:3,y:17),.init(x:17,y:3)])
                line([.init(x:7,y:21),.init(x:21,y:7)])
            case .perpendicular:
                line([.init(x:4,y:3),.init(x:4,y:20),.init(x:21,y:20)])
                line([.init(x:4,y:13),.init(x:11,y:13),.init(x:11,y:20)])
            case .tangent:
                circle(12,13,8); line([.init(x:2,y:5),.init(x:22,y:5)]); circle(12,5,2)
            case .coincident:
                line([.init(x:2,y:18),.init(x:10,y:10),.init(x:21,y:21)])
                line([.init(x:14,y:6),.init(x:18,y:2)]); circle(10,10,2)
            case .midpoint:
                line([.init(x:2,y:12),.init(x:22,y:12)])
                for x: CGFloat in [2,12,22] { circle(x,12,x == 12 ? 3 : 1.5) }
            case .concentric: circle(12,12,10); circle(12,12,5); circle(12,12,1.5)
            case .horizontal, .vertical:
                if kind == .vertical { ctx.translateBy(x:24,y:0); ctx.rotate(by:.degrees(90)) }
                line([.init(x:2,y:10),.init(x:22,y:10)])
                for i in [3,9,15] { line([.init(x:i,y:15),.init(x:i+4,y:15)]) }
            case .equalLength:
                for y: CGFloat in [8,16] { line([.init(x:3,y:y),.init(x:21,y:y)]) }
            case .symmetry:
                line([.init(x:12,y:2),.init(x:12,y:22)])
                for x: CGFloat in [2,22] {
                    line([.init(x:x,y:4),.init(x:(x+12)/2,y:12),.init(x:x,y:20),.init(x:x,y:4)])
                }
            default: break
            }
        }
    }
}

struct RailToggle: View {
    let title: String
    let systemImage: String
    let isOn: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            HStack(spacing: 5) {
                Image(systemName: systemImage).font(.system(size: 11, weight: .semibold))
                Text(title).font(.system(size: 11, weight: .semibold)).lineLimit(1)
            }
            .padding(.horizontal, 8)
            .frame(height: 28)
            .foregroundStyle(isOn ? Color.white : Color.secondary)
            .background(isOn ? Color.accentColor.opacity(0.85) : Color.white.opacity(0.06), in: Capsule())
            .overlay(Capsule().stroke(.white.opacity(0.10), lineWidth: 0.6))
        }
        .buttonStyle(.plain)
    }
}

// MARK: - Interactive view cube

private struct CubeFace: Identifiable {
    let direction: Direction
    let normal: SIMD3<Float>
    let vertices: [SIMD3<Float>]
    let label: String
    var id: Direction { direction }
}

struct ViewCube: View, Equatable {
    // Only yaw/tilt orient the cube. Keeping pan/zoom out of its stored inputs
    // lets SwiftUI skip redrawing the cube while the viewport camera pans.
    let yaw: Float
    let tilt: Float
    let selectsSketchView: Bool
    let light: Bool
    let onSelect: (Direction) -> Void

    // The callback's branch is selected by `selectsSketchView`; its actions read
    // stable state storage, so closure identity alone must not redraw the cube.
    static func == (lhs: ViewCube, rhs: ViewCube) -> Bool {
        lhs.yaw == rhs.yaw && lhs.tilt == rhs.tilt
            && lhs.selectsSketchView == rhs.selectsSketchView && lhs.light == rhs.light
    }

    private let cubeFaces: [CubeFace] = [
        .init(direction: .right, normal: [1, 0, 0], vertices: [[1, -1, -1], [1, -1, 1], [1, 1, 1], [1, 1, -1]], label: AppText.text("Right")),
        .init(direction: .left, normal: [-1, 0, 0], vertices: [[-1, -1, -1], [-1, 1, -1], [-1, 1, 1], [-1, -1, 1]], label: AppText.text("Left")),
        .init(direction: .front, normal: [0, -1, 0], vertices: [[-1, -1, -1], [-1, -1, 1], [1, -1, 1], [1, -1, -1]], label: AppText.text("Front")),
        .init(direction: .back, normal: [0, 1, 0], vertices: [[-1, 1, -1], [1, 1, -1], [1, 1, 1], [-1, 1, 1]], label: AppText.text("Back")),
        .init(direction: .top, normal: [0, 0, 1], vertices: [[-1, -1, 1], [1, -1, 1], [1, 1, 1], [-1, 1, 1]], label: AppText.text("Top")),
        .init(direction: .bottom, normal: [0, 0, -1], vertices: [[-1, -1, -1], [-1, 1, -1], [1, 1, -1], [1, -1, -1]], label: AppText.text("Bottom"))
    ]

    private func rotate(_ p: SIMD3<Float>) -> SIMD3<Float> {
        let a = yaw, b = tilt
        let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
        return SIMD3(xy.x, cos(b) * xy.y - sin(b) * p.z, sin(b) * xy.y + cos(b) * p.z)
    }

    private func project(_ p: SIMD3<Float>, in size: CGSize) -> CGPoint {
        let view = rotate(p)
        let extent = min(size.width, size.height)
        return CGPoint(x: size.width / 2 + CGFloat(view.x) * extent * 0.285,
                       y: size.height / 2 - CGFloat(view.y) * extent * 0.285)
    }

    private struct ProjectedFace {
        let direction: Direction
        let label: String
        let points: [CGPoint]
        let center: CGPoint
        let depth: Float
        let shade: Double
    }

    private func visibleFaces(in size: CGSize) -> [ProjectedFace] {
        cubeFaces.compactMap { face in
            let normal = rotate(face.normal)
            guard normal.z > 0.02 else { return nil }
            let points = face.vertices.map { project($0, in: size) }
            let center = CGPoint(x: points.map(\.x).reduce(0, +) / CGFloat(points.count),
                                 y: points.map(\.y).reduce(0, +) / CGFloat(points.count))
            let base = light ? 0.70 : 0.14
            return ProjectedFace(direction: face.direction, label: face.label, points: points,
                                 center: center, depth: normal.z, shade: base + Double(normal.z) * 0.15)
        }.sorted { $0.depth < $1.depth }
    }

    var body: some View {
        GeometryReader { geometry in
            let faces = visibleFaces(in: geometry.size)
            ZStack {
                Canvas { context, _ in
                    let axes: [(SIMD3<Float>, Color, String)] = [([1,0,0],.red,"X"),([0,1,0],.green,"Y"),([0,0,1],.blue,"Z")]
                    for (axis, color, name) in axes {
                        let v = rotate(axis)
                        guard abs(v.z) < 0.98 else { continue }
                        let origin = CGPoint(x: geometry.size.width/2, y: geometry.size.height/2)
                        let end = CGPoint(x: origin.x + CGFloat(v.x)*38, y: origin.y - CGFloat(v.y)*38)
                        var line = Path()
                        line.move(to: origin); line.addLine(to: end)
                        context.stroke(line, with: .color(color), lineWidth: 1.5)
                        context.draw(Text(name).font(.system(size: 9, weight: .bold)).foregroundColor(color),
                                     at: CGPoint(x: origin.x + CGFloat(v.x)*43, y: origin.y - CGFloat(v.y)*43))
                    }
                    for face in faces {
                        var path = Path()
                        path.addLines(face.points)
                        path.closeSubpath()
                        context.fill(path, with: .color(Color(red: face.shade,
                                                              green: face.shade,
                                                              blue: face.shade + 0.02)))
                        context.stroke(path, with: .color(Color(uiColor: SketchStyle.Chrome.cubeStroke)), lineWidth: 0.8)
                        context.draw(Text(face.label).font(.system(size: face.depth > 0.96 ? 22 : 12, weight: .bold))
                            .foregroundColor(Color(uiColor: SketchStyle.Chrome.cubeText)),
                                     at: face.center)
                    }
                }
                .allowsHitTesting(false)
                // Transparent hit targets sit above the canvas so the cube
                // behaves like six normal view buttons including with Pencil.
                ForEach(faces, id: \.direction) { face in
                    Button { onSelect(face.direction) } label: {
                        Color.clear.contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .frame(width: 30, height: 23)
                    .position(face.center)
                    .accessibilityLabel(face.direction.title)
                    .accessibilityHint(AppText.format("Switch to %@", face.direction.title))
                }
            }
        }
        .frame(width: 94, height: 94)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(AppText.text("View cube"))
    }
}

// MARK: - Projected sketches after leaving sketch mode

struct SketchOverlay: View {
    let sketches: [SketchSnapshot]
    let camera: Camera
    let mesh: SceneMesh
    var selectedSketchID: Int32?
    var selectedProfile: Int?
    var showAxes = true
    var showHorizontalAxes = true
    var showConstructionPlanes = false
    var hoveredPlane: Int?
    var extrudeArrowOrigin: SIMD3<Double>?
    var extrudeArrowNormal: SIMD3<Double>?
    var extrudeArrowAmount = 0.0
    var pairPicks: [ProfilePairPick] = []
    var sweepMode = false
    var activeSketchPlane: SketchPlane? = nil
    var activeSketchBounds: (minU: Double, maxU: Double, minV: Double, maxV: Double)? = nil

    private func project(_ world: SIMD3<Double>, viewport: CGSize) -> CGPoint {
        camera.project(world, mesh: mesh, viewport: viewport)
    }

    /// An empty camera-following Canvas still invalidates and redraws whenever
    /// the camera changes. Only mount it when the overlay has visible content;
    /// keep this predicate in sync with the Canvas paint branches below.
    private var hasVisibleContent: Bool {
        showConstructionPlanes || activeSketchPlane != nil || showAxes
            || !pairPicks.isEmpty
            || (extrudeArrowOrigin != nil && extrudeArrowNormal != nil)
            || sketches.contains { $0.visible && !$0.profiles.isEmpty }
    }

    @ViewBuilder private var content: some View {
        GeometryReader { geometry in
            Canvas { context, size in
                let axisLength = max(20, min(80, mesh.radius * 0.8))
                if showConstructionPlanes {
                    let e = max(24, min(60, mesh.radius * 0.75))
                    let planes: [(String, [SIMD3<Double>])] = [
                        ("XY", [SIMD3(-e,-e,0), SIMD3(e,-e,0), SIMD3(e,e,0), SIMD3(-e,e,0)]),
                        ("XZ", [SIMD3(-e,0,-e), SIMD3(e,0,-e), SIMD3(e,0,e), SIMD3(-e,0,e)]),
                        ("YZ", [SIMD3(0,-e,-e), SIMD3(0,e,-e), SIMD3(0,e,e), SIMD3(0,-e,e)])
                    ]
                    for (index, plane) in planes.enumerated() {
                        let (label, corners) = plane
                        let active = hoveredPlane == index
                        var path = Path()
                        let pts = corners.map { project($0, viewport: size) }
                        path.move(to: pts[0])
                        for point in pts.dropFirst() { path.addLine(to: point) }
                        path.closeSubpath()
                        let planeFill = Color(uiColor: active ? SketchStyle.Overlay3D.planeActiveFill : SketchStyle.Overlay3D.planeIdleFill)
                        let planeStroke = Color(uiColor: active ? SketchStyle.Overlay3D.planeActiveStroke : SketchStyle.Overlay3D.planeIdleStroke)
                        let planeText = Color(uiColor: active ? SketchStyle.Overlay3D.planeActiveText : SketchStyle.Overlay3D.planeIdleText)
                        let planeWidth: CGFloat = active ? SketchStyle.Overlay3D.planeActiveWidth : SketchStyle.Overlay3D.planeIdleWidth
                        let planeFont: CGFloat = active ? SketchStyle.Overlay3D.planeActiveFontSize : SketchStyle.Overlay3D.planeIdleFontSize
                        context.fill(path, with: .color(planeFill))
                        context.stroke(path, with: .color(planeStroke), style: StrokeStyle(lineWidth: planeWidth))
                        // Put the label near a free corner so the three
                        // origin-anchored plane labels do not overlap.
                        let corner = corners[2] * 0.92
                        context.draw(Text(label).font(.system(size: planeFont, weight: .semibold))
                            .foregroundColor(planeText),
                                     at: project(corner, viewport: size))
                    }
                }
                if let plane = activeSketchPlane {
                    let e = max(24.0, min(60.0, mesh.radius * 0.75))
                    let margin = max(8.0, e * 0.2)
                    let loU = min(-e, (activeSketchBounds?.minU ?? 0) - margin)
                    let hiU = max(e, (activeSketchBounds?.maxU ?? 0) + margin)
                    let loV = min(-e, (activeSketchBounds?.minV ?? 0) - margin)
                    let hiV = max(e, (activeSketchBounds?.maxV ?? 0) + margin)
                    let corners = [
                        plane.world(SketchUV(u: loU, v: loV)),
                        plane.world(SketchUV(u: hiU, v: loV)),
                        plane.world(SketchUV(u: hiU, v: hiV)),
                        plane.world(SketchUV(u: loU, v: hiV))
                    ].map { project($0, viewport: size) }
                    var quad = Path()
                    quad.move(to: corners[0])
                    for corner in corners.dropFirst() { quad.addLine(to: corner) }
                    quad.closeSubpath()
                    context.fill(quad, with: .color(Color(uiColor: SketchStyle.Overlay3D.planeIdleFill)))
                    context.stroke(quad, with: .color(Color(uiColor: SketchStyle.Overlay3D.planeActiveStroke)),
                                   style: StrokeStyle(lineWidth: SketchStyle.Overlay3D.planeIdleWidth))
                    let planeAxis = max(16.0, min(e, max(abs(hiU), abs(hiV)) * 0.5))
                    let origin = project(plane.originSIMD, viewport: size)
                    for (end, color) in [
                        (plane.world(SketchUV(u: planeAxis, v: 0)), Color(uiColor: SketchStyle.Overlay3D.axisX)),
                        (plane.world(SketchUV(u: 0, v: planeAxis)), Color(uiColor: SketchStyle.Overlay3D.axisY))
                    ] {
                        var axis = Path()
                        axis.move(to: origin)
                        axis.addLine(to: project(end, viewport: size))
                        context.stroke(axis, with: .color(color.opacity(SketchStyle.Line.axisAlpha)),
                                       style: StrokeStyle(lineWidth: SketchStyle.Line.axisWidth, lineCap: .round))
                    }
                }
                if showAxes {
                    var axes: [(SIMD3<Double>, Color, String)] = [
                        (SIMD3(0,0,axisLength), Color(uiColor: SketchStyle.Overlay3D.axisZ), "Z")
                    ]
                    if showHorizontalAxes {
                        axes += [(SIMD3(axisLength,0,0), Color(uiColor: SketchStyle.Overlay3D.axisX), "X"),
                                 (SIMD3(0,axisLength,0), Color(uiColor: SketchStyle.Overlay3D.axisY), "Y")]
                    }
                    for (end, color, _) in axes {
                        var path = Path()
                        let a = project(.zero, viewport: size)
                        let b = project(end, viewport: size)
                        path.move(to: a); path.addLine(to: b)
                        context.stroke(path, with: .color(color.opacity(SketchStyle.Overlay3D.axisAlpha)),
                                       style: StrokeStyle(lineWidth: SketchStyle.Overlay3D.axisWidth, lineCap: .round))
                    }
                }
                for sketch in sketches where sketch.visible {
                    var area = Path()
                    let definitionColor = Color(uiColor: SketchStyle.Geometry.color(for: sketch.definitionState))
                    for (pi, profile) in sketch.profiles.enumerated() {
                        let parent = sketch.parents.flatMap { $0.indices.contains(pi) ? $0[pi] : nil }
                        let primary = sketch.id == selectedSketchID && selectedProfile != nil &&
                            (pi == selectedProfile || parent == selectedProfile)
                        let loftIndex = pairPicks.firstIndex {
                            $0.sketchID == sketch.id && $0.profile == pi
                        }
                        let selected = primary || loftIndex != nil
                        let fit = 0.415 * Double(min(size.width, size.height)) * Double(camera.scale)
                        if profile.standalonePoint == true {
                            let pt = project(sketch.plane.world(profile.start), viewport: size)
                            let r = SketchStyle.Point.vertexRadius
                            context.fill(Path(ellipseIn: CGRect(x: pt.x - r, y: pt.y - r, width: 2 * r, height: 2 * r)),
                                         with: .color(selected ? Color(uiColor: SketchStyle.Geometry.selected) : definitionColor))
                            continue
                        }
                        let samples = profile.displayPoints(pointsPerMM: fit / mesh.radius)
                        guard samples.count > 1 else { continue }
                        var path = Path()
                        let lift = primary ? (extrudeArrowNormal ?? .zero) * extrudeArrowAmount : .zero
                        let points = samples.map { project(sketch.plane.world($0) + lift, viewport: size) }
                        path.move(to: points[0])
                        for point in points.dropFirst() { path.addLine(to: point) }
                        if profile.closed { path.closeSubpath() }
                        if sweepMode && loftIndex == 1 {
                            if let end = points.dropFirst().first(where:{ hypot($0.x-points[0].x,$0.y-points[0].y)>2 }) {
                                let angle = atan2(end.y-points[0].y,end.x-points[0].x)
                                let arrow = Text("➤").font(.title2.bold()).foregroundColor(Color(uiColor:SketchStyle.Geometry.selected))
                                context.drawLayer { layer in
                                    layer.translateBy(x:points[0].x,y:points[0].y)
                                    layer.rotate(by:.radians(Double(angle)))
                                    layer.draw(arrow,at:.zero,anchor:.leading)
                                }
                            }
                        } else if profile.closed && !profile.isConstruction {
                            if selected { area.addPath(path) }
                            else { context.fill(path, with: .color(Color(uiColor: SketchStyle.Geometry.fill).opacity(SketchStyle.Geometry.fillAlpha))) }
                        }
                        let baseColor = selected ? Color(uiColor:SketchStyle.Geometry.selected) : definitionColor
                        let strokeColor = profile.isConstruction ? baseColor.opacity(SketchStyle.Geometry.constructionAlpha) : baseColor
                        context.stroke(path, with: .color(strokeColor),
                                       style: StrokeStyle(lineWidth: SketchStyle.Geometry.width,
                                                          lineCap: .round, lineJoin: .round,
                                                          dash: profile.isConstruction ? SketchStyle.Line.dashConstruction : []))
                    }
                    context.fill(area,with:.color(Color(uiColor:SketchStyle.Geometry.selected).opacity(SketchStyle.Geometry.selectedFillAlpha)),style:FillStyle(eoFill:true))
                }
                for (order, pick) in pairPicks.enumerated() {
                    let point = project(pick.anchor, viewport: size)
                    let r = SketchStyle.PickBadge.radius
                    let rect = CGRect(x: point.x - r, y: point.y - r, width: 2*r, height: 2*r)
                    let badgeFill = Color(uiColor: order == 0 ? SketchStyle.PickBadge.first : SketchStyle.PickBadge.second)
                    context.fill(Path(ellipseIn: rect), with: .color(badgeFill))
                    context.stroke(Path(ellipseIn: rect),
                                   with: .color(Color(uiColor: SketchStyle.PickBadge.ring)),
                                   lineWidth: SketchStyle.PickBadge.ringWidth)
                    context.draw(Text("\(order + 1)").font(.system(size: SketchStyle.PickBadge.fontSize, weight: .bold))
                        .foregroundColor(Color(uiColor: SketchStyle.PickBadge.text)), at: point)
                }
                if let origin = extrudeArrowOrigin, let normal = extrudeArrowNormal {
                    let center = project(origin + normal * extrudeArrowAmount, viewport: size)
                    let drag = FaceDrag(id: .zero, origin: center, normal: normal, camera: camera,
                                        viewport: size, radius: Float(mesh.radius))
                    let axis = drag.axis
                    func point(_ along: Double, _ across: Double = 0) -> CGPoint {
                        CGPoint(x: center.x + along * axis.x - across * axis.y,
                                y: center.y + along * axis.y + across * axis.x)
                    }
                    let arrowColor = Color(uiColor: SketchStyle.PickBadge.extrudeArrow)
                    let haloColor = Color(uiColor: SketchStyle.PickBadge.extrudeArrowHalo).opacity(SketchStyle.PickBadge.extrudeArrowHaloAlpha)
                    var arrow = Path()
                    arrow.move(to: point(-17))
                    arrow.addLine(to: point(17))
                    for side in [-1.0, 1.0] {
                        arrow.move(to: point(8 * side, -9))
                        arrow.addLine(to: point(17 * side))
                        arrow.addLine(to: point(8 * side, 9))
                    }
                    context.stroke(arrow, with: .color(haloColor),
                                   style: StrokeStyle(lineWidth: SketchStyle.PickBadge.extrudeArrowOuterWidth, lineCap: .round, lineJoin: .round))
                    context.stroke(arrow, with: .color(arrowColor),
                                   style: StrokeStyle(lineWidth: SketchStyle.PickBadge.extrudeArrowWidth, lineCap: .round, lineJoin: .round))

                }
            }
            .allowsHitTesting(false)
        }
    }

    var body: some View {
        if hasVisibleContent { content }
    }
}

// MARK: - Plane-turn sketch entry

/// One-shot transition state for entering a sketch from a picked plane. The
/// source quad is the selected plane as projected in the 3D view; the overlay
/// folds its corners onto the screen rectangle, then scales up and fades out
/// to reveal the origin-centred sketch.
struct SketchPlaneEntryAnimation {
    enum Phase { case flip, reveal }
    let id = UUID()
    let from: [CGPoint]
    let aspect: CGFloat
    let startedAt: Date
    let phase: Phase
    static let flipDuration: Double = 0.36
    static let revealDuration: Double = 0.32
    static var totalDuration: Double { flipDuration + revealDuration }

    init(from: [CGPoint], aspect: CGFloat = 1, phase: Phase = .flip, startedAt: Date = Date()) {
        self.from = from
        self.aspect = aspect
        self.startedAt = startedAt
        self.phase = phase
    }

    /// Match the four source corners to the screen rectangle with the least
    /// travel. Trying both orientations avoids a spurious half-turn when the
    /// projected plane's winding is opposite to the screen quad's winding.
    static func screenTarget(from: [CGPoint], size: CGSize, aspect: CGFloat = 1) -> [CGPoint] {
        let longest = min(size.width, size.height) * 0.66
        let ratio = max(0.05, min(20, aspect))
        let width = ratio >= 1 ? longest : longest * ratio
        let height = ratio >= 1 ? longest / ratio : longest
        let cx = size.width / 2, cy = size.height / 2
        let rect = [CGPoint(x: cx - width / 2, y: cy - height / 2),
                    CGPoint(x: cx + width / 2, y: cy - height / 2),
                    CGPoint(x: cx + width / 2, y: cy + height / 2),
                    CGPoint(x: cx - width / 2, y: cy + height / 2)]
        guard from.count == 4 else { return rect }
        var best = rect
        var bestCost = CGFloat.greatestFiniteMagnitude
        for flipped in [false, true] {
            let base = flipped ? [rect[0], rect[3], rect[2], rect[1]] : rect
            for shift in 0..<4 {
                var candidate: [CGPoint] = []
                var cost: CGFloat = 0
                for i in 0..<4 {
                    let point = base[(shift + i) % 4]
                    candidate.append(point)
                    cost += hypot(from[i].x - point.x, from[i].y - point.y)
                }
                if cost < bestCost { bestCost = cost; best = candidate }
            }
        }
        return best
    }
}

struct SketchPlaneEntryOverlay: View {
    let entry: SketchPlaneEntryAnimation
    let size: CGSize

    private static func point(_ c: [CGPoint], _ u: CGFloat, _ v: CGFloat) -> CGPoint {
        let top = CGPoint(x: c[0].x + (c[1].x - c[0].x) * u,
                          y: c[0].y + (c[1].y - c[0].y) * u)
        let bottom = CGPoint(x: c[3].x + (c[2].x - c[3].x) * u,
                             y: c[3].y + (c[2].y - c[3].y) * u)
        return CGPoint(x: top.x + (bottom.x - top.x) * v,
                       y: top.y + (bottom.y - top.y) * v)
    }

    var body: some View {
        TimelineView(.animation) { timeline in
            Canvas { context, _ in
                let elapsed = timeline.date.timeIntervalSince(entry.startedAt)
                let flip = SketchPlaneEntryAnimation.flipDuration
                let reveal = SketchPlaneEntryAnimation.revealDuration
                guard elapsed >= 0,
                      entry.from.count == 4, size.width > 1, size.height > 1 else { return }
                let target = SketchPlaneEntryAnimation.screenTarget(from: entry.from, size: size,
                                                                    aspect: entry.aspect)
                var corners = target
                var fill = 0.0
                var strokeWidth = 0.0
                var grid = 0.0
                if entry.phase == .flip {
                    let raw = min(1, elapsed / flip)
                    let eased = raw * raw * (3 - 2 * raw)
                    corners = zip(entry.from, target).map { from, to in
                        CGPoint(x: from.x + (to.x - from.x) * eased,
                                y: from.y + (to.y - from.y) * eased)
                    }
                    fill = 0.38 + 0.56 * eased
                    strokeWidth = SketchStyle.Overlay3D.planeTurnFlipStartWidth -
                        SketchStyle.Overlay3D.planeTurnFlipWidthDrop * eased
                    grid = 0.34 * (1 - eased)
                } else {
                    let raw = min(1, elapsed / reveal)
                    if raw >= 1 { return }
                    let eased = 1 - (1 - raw) * (1 - raw)
                    let center = CGPoint(x: size.width / 2, y: size.height / 2)
                    let scale = 1 + 0.9 * eased
                    corners = target.map { p in
                        CGPoint(x: center.x + (p.x - center.x) * scale,
                                y: center.y + (p.y - center.y) * scale)
                    }
                    let fade = 1 - eased
                    fill = 0.94 * fade
                    strokeWidth = SketchStyle.Overlay3D.planeTurnRevealWidth * fade
                }
                var quad = Path()
                guard let first = corners.first else { return }
                quad.move(to: first)
                for point in corners.dropFirst() { quad.addLine(to: point) }
                quad.closeSubpath()
                context.fill(quad, with: .color(Color(uiColor:SketchStyle.Overlay3D.planeTurnFill).opacity(fill)))
                if grid > 0.001 {
                    var lines = Path()
                    for i in 1..<6 {
                        let t = CGFloat(i) / 6
                        let a = Self.point(corners, t, 0), b = Self.point(corners, t, 1)
                        lines.move(to: a); lines.addLine(to: b)
                        let c = Self.point(corners, 0, t), d = Self.point(corners, 1, t)
                        lines.move(to: c); lines.addLine(to: d)
                    }
                    context.stroke(lines, with: .color(Color(uiColor:SketchStyle.Overlay3D.planeTurnGridColor).opacity(grid)),
                                   style: StrokeStyle(lineWidth: SketchStyle.Overlay3D.planeTurnGridWidth, lineCap: .round))
                }
                if strokeWidth > 0.01 {
                    context.stroke(quad, with: .color(Color(uiColor:SketchStyle.Overlay3D.planeTurnStrokeColor)
                        .opacity(min(1, strokeWidth / SketchStyle.Overlay3D.planeTurnRevealWidth))),
                                   style: StrokeStyle(lineWidth: strokeWidth, lineJoin: .round))
                }
            }
        }
        .contentShape(Rectangle())
        .onTapGesture {}
    }
}

enum FloatingDimensionTone {
    case idle
    case stretch
    case cut
    case error
}

/// Refined capsule dimension pill anchored beside 3D drag handles (extrude,
/// push-pull, fillet, chamfer, split, move). All visual constants come from
/// `SketchStyle.FloatingBadge`.
struct FloatingDimensionPill: View {
    let title: String?
    let value: Double
    var unit: String = "mm"
    var tone: FloatingDimensionTone = .idle
    var signed = false

    private var borderColor: Color {
        switch tone {
        case .idle: return Color(uiColor: SketchStyle.FloatingBadge.idleBorder)
        case .stretch: return Color(uiColor: SketchStyle.FloatingBadge.stretchBorder)
        case .cut: return Color(uiColor: SketchStyle.FloatingBadge.cutBorder)
        case .error: return Color(uiColor: SketchStyle.FloatingBadge.errorBorder)
        }
    }

    private var dotColor: Color {
        switch tone {
        case .idle:
            return Color(uiColor: SketchStyle.FloatingBadge.stretchBorder)
                .opacity(SketchStyle.FloatingBadge.idleDotAlpha)
        case .stretch: return Color(uiColor: SketchStyle.FloatingBadge.stretchBorder)
        case .cut: return Color(uiColor: SketchStyle.FloatingBadge.cutBorder)
        case .error: return Color(uiColor: SketchStyle.FloatingBadge.errorBorder)
        }
    }

    var body: some View {
        HStack(spacing: SketchStyle.FloatingBadge.labelContentSpacing) {
            Circle()
                .fill(dotColor)
                .frame(width: SketchStyle.FloatingBadge.accentDotSize,
                       height: SketchStyle.FloatingBadge.accentDotSize)
            if let title, !title.isEmpty {
                Text(title)
                    .font(.system(size: SketchStyle.FloatingBadge.labelTitleFontSize, weight: .medium))
                    .foregroundStyle(Color(uiColor: SketchStyle.FloatingBadge.labelTitleForeground))
                    .lineLimit(1)
            }
            HStack(alignment: .firstTextBaseline, spacing: SketchStyle.FloatingBadge.labelUnitSpacing) {
                Text(SketchStyle.FloatingBadge.formatNumber(value, signed: signed))
                    .font(.system(size: SketchStyle.FloatingBadge.labelFontSize, weight: .semibold))
                    .monospacedDigit()
                    .foregroundStyle(Color(uiColor: SketchStyle.FloatingBadge.labelForeground))
                    .lineLimit(1)
                    .minimumScaleFactor(0.75)
                if !unit.isEmpty {
                    Text(unit)
                        .font(.system(size: SketchStyle.FloatingBadge.labelUnitFontSize, weight: .medium))
                        .foregroundStyle(Color(uiColor: SketchStyle.FloatingBadge.labelUnitForeground))
                        .lineLimit(1)
                }
            }
        }
        .padding(.horizontal, SketchStyle.FloatingBadge.labelHorizontalPadding)
        .frame(minWidth: SketchStyle.FloatingBadge.labelMinWidth,
               minHeight: SketchStyle.FloatingBadge.labelHeight)
        .fixedSize(horizontal: true, vertical: false)
        .background(Color(uiColor: SketchStyle.FloatingBadge.labelBackground), in: Capsule())
        .overlay(Capsule().stroke(borderColor, lineWidth: SketchStyle.FloatingBadge.borderWidth))
        .shadow(color: Color(uiColor: SketchStyle.FloatingBadge.shadowColor)
                    .opacity(SketchStyle.FloatingBadge.shadowOpacity),
                radius: SketchStyle.FloatingBadge.shadowRadius,
                y: SketchStyle.FloatingBadge.shadowY)
    }
}

// The label is a real hit target. Keep the keypad still while numeric
// previews move the face underneath it.
struct ExtrusionDimension: View {
    let anchor: CGPoint
    let size: CGSize
    let amount: Double
    let removing: Bool
    let error: String?
    let change: (Double) -> Void
    let accept: () -> Void
    let cancel: () -> Void
    var selectType: ((Operation) -> Void)? = nil
    var allowTargetOps = false
    var allowZeroAmount = false
    var openOnAppear = false
    var onOpenedPad: (() -> Void)? = nil
    @State private var editing = false
    @State private var original = 0.0
    @State private var text = ""

    private var avoidRects: [CGRect] {
        SketchFloatingLayout.defaultRailAvoid(in: size)
    }

    private var badge: CGPoint {
        SketchFloatingLayout.controlCenter(anchor:anchor,in:size,controlSize:barSize,avoid:avoidRects)
    }

    private var barSize: CGSize {
        let iconW = SketchStyle.FloatingBadge.iconSize
        let icons: CGFloat = selectType != nil ? 3 : 2
        let spacing = SketchStyle.Pad.spacing
        return CGSize(width: 116 + icons * iconW + (icons + 1) * spacing,
                      height: max(SketchStyle.FloatingBadge.labelHeight, iconW))
    }

    private var padGroupSize: CGSize {
        let menuExtra = selectType != nil ? SketchStyle.FloatingBadge.iconSize + SketchStyle.Pad.spacing : 0
        return CGSize(width:SketchStyle.Pad.width + menuExtra,height:SketchStyle.Pad.height)
    }

    private func open() {
        original = amount
        text = amount.formatted(.number.locale(Locale(identifier: "en_US_POSIX")).grouping(.never).precision(.fractionLength(0...6)))
        editing = true
    }

    private var amountAllowed: Bool {
        amount.isFinite && (allowZeroAmount || amount != 0)
    }

    private var padAmountAllowed: Bool {
        guard let value = Double(text), value.isFinite else { return false }
        return allowZeroAmount || value != 0
    }

    private func confirmPad() {
        guard padAmountAllowed, error == nil, let value = Double(text) else { return }
        change(value)
        editing = false
        accept()
    }

    private func cancelPad() {
        change(original)
        editing = false
    }

    private func changeType(_ op:Operation,_ action:(Operation) -> Void) {
        action(op)
        editing = false
    }

    private var pillTone: FloatingDimensionTone {
        if error != nil { return .error }
        if abs(amount) < 1e-9 && !removing { return .idle }
        return removing ? .cut : .stretch
    }

    private func iconButton(_ systemName: String, active: Bool = false, disabled: Bool = false) -> some View {
        Image(systemName: systemName).font(.system(size: SketchStyle.FloatingBadge.iconFontSize, weight: .semibold))
            .foregroundStyle(Color(uiColor: active ? SketchStyle.FloatingBadge.activeForeground : SketchStyle.FloatingBadge.iconForeground))
            .frame(width: SketchStyle.FloatingBadge.iconSize, height: SketchStyle.FloatingBadge.iconSize)
            .background(Color(uiColor: disabled ? SketchStyle.FloatingBadge.disabledBackground : (active ? SketchStyle.FloatingBadge.activeBackground : SketchStyle.FloatingBadge.iconBackground)),
                        in: Circle())
            .overlay(Circle().stroke(Color(uiColor: SketchStyle.FloatingBadge.stroke).opacity(SketchStyle.FloatingBadge.strokeAlpha), lineWidth: SketchStyle.FloatingBadge.strokeWidth))
            .shadow(color: Color(uiColor: SketchStyle.FloatingBadge.shadowColor)
                        .opacity(SketchStyle.FloatingBadge.shadowOpacity),
                    radius: SketchStyle.FloatingBadge.shadowRadius,
                    y: SketchStyle.FloatingBadge.shadowY)
    }

    @ViewBuilder private func typeMenu(_ selectType: @escaping (Operation) -> Void) -> some View {
        Menu {
            Button(AppText.text("Extrude")) { changeType(.extrude,selectType) }
            Button(AppText.text("Revolve")) { changeType(.revolve,selectType) }
            Button(AppText.text("Extrude and fuse")) { changeType(.join,selectType) }.disabled(!allowTargetOps)
            Button(AppText.text("Depth cut")) { changeType(.cut,selectType) }.disabled(!allowTargetOps)
            Button(AppText.text("Through cut")) { changeType(.through,selectType) }.disabled(!allowTargetOps)
        } label: {
            iconButton("cube")
        }
        .menuIndicator(.hidden)
        .accessibilityLabel(AppText.text("Form type"))
    }

    var body: some View {
        if editing {
            let valid = padAmountAllowed
            let groupCenter = SketchFloatingLayout.controlCenter(anchor:anchor,in:size,controlSize:padGroupSize,avoid:avoidRects)
            HStack(spacing:SketchStyle.Pad.spacing) {
                DimensionPad(title: removing ? AppText.text("Cut") : AppText.text("Extrude"), unit: "mm", text: Binding(
                    get: { text }, set: { input in
                        text = input
                        if let value = Double(input), value.isFinite { change(value) }
                    }), error: valid ? error : (allowZeroAmount ? AppText.text("Enter a valid distance") : AppText.text("Enter a non-zero distance")),
                    cancel: cancelPad, accept: confirmPad,
                    canAccept: valid && error == nil, rule: allowZeroAmount ? .unrestricted : .nonZero)
                if let selectType {
                    typeMenu(selectType)
                        .frame(maxHeight:.infinity,alignment:.top)
                        .padding(.top,SketchStyle.Pad.headerHeight)
                }
            }
            .buttonStyle(.plain)
            .position(groupCenter)
            .onChange(of:removing) { _ in editing = false }
        } else {
            HStack(spacing: SketchStyle.Pad.spacing) {
                Button(action: cancel) { iconButton("xmark") }
                    .accessibilityLabel(AppText.text("Cancel"))
                if let selectType {
                    typeMenu(selectType)
                }
                Button(action: open) {
                    FloatingDimensionPill(title: removing ? AppText.text("Cut") : AppText.text("Extrude"),
                                          value: amount,
                                          unit: "mm",
                                          tone: pillTone)
                }
                .accessibilityLabel(AppText.text("Edit distance"))
                .accessibilityValue(SketchStyle.FloatingBadge.formatDimension(amount, unit: "mm"))
                Button(action: accept) { iconButton("checkmark", active: true, disabled: !amountAllowed || error != nil) }
                    .disabled(!amountAllowed || error != nil).accessibilityLabel(AppText.text("Confirm"))
            }
            .buttonStyle(.plain).position(badge)
            .onAppear {
                if openOnAppear {
                    open()
                    onOpenedPad?()
                }
                #if targetEnvironment(simulator)
                if ProcessInfo.processInfo.arguments.contains("--show-extrude-keypad") { open() }
                #endif
            }
        }
    }
}

struct ProfileHandleControls: View {
    @Binding var input: ProfileEdit
    let draft: Draft
    let message: String?
    let ready: Bool
    let detach: () -> Void
    let cancel: () -> Void
    let apply: () -> Void

    @State private var extent = CGSize(width:240,height:130)

    nonisolated static func position(_ knob:CGPoint,in size:CGSize,extent:CGSize,gap:CGFloat) -> CGPoint {
        let w = min(size.width/2,extent.width/2+116)
        let h = min(size.height/2,extent.height/2+8)
        let x = min(size.width-w,max(w,knob.x))
        let offset = gap+extent.height/2
        let below = knob.y+offset
        let above = knob.y-offset
        let y = below <= size.height-h || (above < h && knob.y < size.height/2) ? below : above
        return CGPoint(x:x,y:min(size.height-h,max(h,y)))
    }

    private func icon(_ name:String,_ title:String,_ active:Bool = false) -> some View {
        Image(systemName:name).font(.system(size:16,weight:.semibold))
            .foregroundStyle(Color(uiColor:active ? SketchStyle.FloatingBadge.activeForeground : SketchStyle.FloatingBadge.iconForeground))
            .frame(width:34,height:34)
            .background(active ? AnyShapeStyle(Color(uiColor:SketchStyle.Geometry.selected)) : AnyShapeStyle(.regularMaterial),in:RoundedRectangle(cornerRadius:10))
            .overlay(RoundedRectangle(cornerRadius:10).stroke(active ? Color(uiColor:SketchStyle.Geometry.selected) : Color.secondary.opacity(0.3)))
            .shadow(color:Color(uiColor:SketchStyle.Chrome.shadowColor).opacity(SketchStyle.Chrome.shadowOpacity),radius:2,y:1)
            .frame(width:SketchStyle.Chrome.itemWidth,height:SketchStyle.Chrome.itemHeight).contentShape(Rectangle()).accessibilityLabel(title)
    }

    @ViewBuilder private var patternOptions: some View {
        if input.tool == .linearPattern {
            Menu {
                Button(AppText.text("Direction 1")) { input.selectDirection(false) }
                Button(input.count2 == 1 ? AppText.text("Add direction 2") : AppText.text("Direction 2")) { input.selectDirection(true) }
                if input.count2 > 1 {
                    Button(AppText.text("Remove direction 2")) {
                        input.selectDirection(false)
                        input.count2 = 1
                        input.total2 = false
                    }
                }
            } label: { icon(input.editingSecond ? "2.circle" : "1.circle",AppText.text("Edit pattern direction")) }
        }
        Menu {
            Button(input.tool == .linearPattern ? AppText.text("Spacing [2]") : AppText.text("Step angle")) { input.setTotal(false) }
            Button(input.tool == .linearPattern ? AppText.text("Total displacement") : AppText.text("Total angle")) { input.setTotal(true) }
            if input.tool == .circularPattern {
                Button(AppText.text("Evenly around circle")) {
                    input.total = true
                    input.value = (Double(input.value) ?? 0) < 0 ? "-360" : "360"
                }
            }
        } label: { icon(input.total ? "arrow.left.and.right" : "arrow.right",AppText.text("Pattern definition"),input.total) }
        if let pattern = input.pattern {
            Menu {
                Button(AppText.format("Detach pattern #%ld", pattern.id),role:.destructive,action:detach)
            } label: { icon("link",AppText.text("Linked pattern"),true) }
        } else {
            Button { input.linked.toggle() } label: { icon("link",AppText.text("Linked original"),input.linked) }
        }
    }

    @ViewBuilder private var options: some View {
        switch input.tool {
        case .offset:
            Menu {
                Picker(AppText.text("Offset scope"),selection:Binding(get:{ input.singleEdge },set:{ input.setSingle($0,draft:draft) })) {
                    Label(AppText.text("Whole chain"),systemImage:"link").tag(false)
                    Label(AppText.text("Single edge"),systemImage:"line.diagonal").tag(true)
                }
            } label: { icon(input.singleEdge ? "line.diagonal" : "link",AppText.text("Offset scope")) }
            .disabled(ProfileEdit.singleTarget(draft) == nil)
        case .translate,.rotate:
            Button { input.copyOriginal.toggle() } label: { icon("plus.square.on.square",AppText.text("Copy"),input.copyOriginal) }
        case .linearPattern,.circularPattern: patternOptions
        default: EmptyView()
        }
    }

    private enum Field: String {
        case u = "U", v = "V", distance = "distance", angle = "angle", count = "count"
        var title: String {
            switch self {
            case .u: return "U"
            case .v: return "V"
            case .distance: return AppText.text("Offset")
            case .angle: return AppText.text("Angle")
            case .count: return AppText.text("Count")
            }
        }
        var spokenName: String {
            switch self {
            case .u: return AppText.text("U coordinate")
            case .v: return AppText.text("V coordinate")
            case .distance: return AppText.text("Offset distance")
            case .angle: return AppText.text("Angle")
            case .count: return AppText.text("Pattern count")
            }
        }
        var rule: SketchPadRule {
            switch self {
            case .count: return .count(min:2,max:100)
            // Offset direction and rotation sense may be negative; u/v are signed coordinates.
            case .u, .v, .distance, .angle: return .unrestricted
            }
        }
    }
    @State private var field: Field?
    @State private var buffer = ""
    @ScaledMetric(relativeTo:.body) private var scaled = SketchStyle.Dimension.fontSize

    private var editSignature: String {
        let patternKey = input.pattern.map { "\($0.id):\($0.sources.sorted())" } ?? "-"
        let picks = draft.picks.map { "\($0.contour):\($0.index):\(String(describing:$0.kind))" }.joined(separator:",")
        return [input.tool.rawValue,patternKey,picks,input.u,input.v,input.value,String(input.count),
                String(input.count2),input.u2,input.v2,String(input.total),String(input.total2),
                String(input.editingSecond),String(input.singleEdge),String(input.linked),
                String(describing:input.trimPick),String(describing:input.hit)].joined(separator:"|")
    }

    private func chip(_ item:Field, _ value:String) -> some View {
        Button {
            buffer = value
            field = item
        } label: {
            let number = Double(value)?.formatted(.number.grouping(.never).precision(.fractionLength(0...4))) ?? "—"
            Text(item.title+" "+number+SketchStyle.canvasSuffix(item == .angle ? "°" : item == .count ? "" : "mm"))
                .monospacedDigit().lineLimit(1).minimumScaleFactor(0.82)
                .padding(.horizontal,10).frame(minWidth:68,minHeight:max(48,min(64,scaled*2.8)))
                .font(.system(size:min(26,max(16,scaled)),weight:.semibold))
                .foregroundStyle(Color(uiColor:SketchStyle.Dimension.color))
                .background(Color(uiColor:SketchStyle.Dimension.backdrop),in:RoundedRectangle(cornerRadius:SketchStyle.Dimension.cornerRadius))
        }
        .buttonStyle(.plain)
        .accessibilityLabel(AppText.format("%@, current value %@", item.spokenName, numberText(value)))
        .accessibilityHint(AppText.text("Open numeric keypad"))
    }

    private func numberText(_ value:String) -> String {
        Double(value)?.formatted(.number.grouping(.never).precision(.fractionLength(0...4))) ?? value
    }

    private func confirm(_ item:Field) {
        guard field == item, invalid == nil, let n = Double(buffer), n.isFinite else { return }
        switch item {
        case .u: input.u = buffer
        case .v: input.v = buffer
        case .distance,.angle: input.value = buffer
        case .count:
            guard let count = Int(exactly:n), (2...100).contains(count) else { return }
            input.count = count
        }
        field = nil
    }

    private func cancelField() {
        field = nil
    }

    private var invalid: String? {
        guard let field else { return nil }
        guard let n = Double(buffer) else { return AppText.text("Enter a valid number") }
        return field.rule.validate(n)
    }

    private var actions: some View {
        HStack(spacing:0) {
            options
            Button(action:cancel) { icon("xmark",AppText.text("Cancel")) }
            Button(action:apply) { icon("checkmark",AppText.text("Apply"),ready && field == nil) }
                .disabled(!ready || field != nil)
                .accessibilityHint(field != nil ? AppText.text("Confirm the value first") : "")
        }.buttonStyle(.plain)
    }

    private var controls: some View {
        VStack(spacing:1) {
            if input.tool == .offset {
                HStack(spacing:2) { chip(.distance,input.value); actions }
            } else {
                if input.tool != .trim {
                    HStack(spacing:4) { chip(.u,input.u); chip(.v,input.v) }
                    HStack(spacing:4) {
                        if [.rotate,.mirror,.circularPattern].contains(input.tool) { chip(.angle,input.value) }
                        if [.linearPattern,.circularPattern].contains(input.tool) { chip(.count,String(input.count)) }
                    }
                }
                actions
            }
            if let message {
                Text(message).font(.caption).lineLimit(3).padding(5)
                    .background(.regularMaterial,in:RoundedRectangle(cornerRadius:7))
                    .allowsHitTesting(false)
            }
        }.font(.callout).frame(maxWidth:272)
    }

    var body: some View {
        GeometryReader { geo in
            let size = geo.size
            let knob = draft.canvasAnchor(size,tool:input)
            let gap:CGFloat = [.offset,.trim,.mirror].contains(input.tool) ? 32 : 84
            if let field {
                let sideWidth = SketchStyle.Chrome.itemWidth + SketchStyle.Pad.contentSpacing
                let groupSize = CGSize(width:SketchStyle.Pad.width + sideWidth + SketchStyle.Pad.spacing,
                                       height:SketchStyle.Pad.height)
                let center = SketchFloatingLayout.controlCenter(anchor:knob,in:size,controlSize:groupSize,
                    avoid:SketchFloatingLayout.defaultRailAvoid(in:size))
                HStack(alignment:.top,spacing:SketchStyle.Pad.spacing) {
                    DimensionPad(title:field.title,unit:field == .count ? "" : field == .angle ? "°" : "mm",
                                 text:$buffer,error:invalid,cancel:cancelField,accept:{ confirm(field) },
                                 canAccept:invalid == nil,rule:field.rule)
                        .id(field)
                    VStack(spacing:0) {
                        options
                        Button(action:cancel) { icon("xmark",AppText.text("Cancel")) }
                        Button(action:apply) { icon("checkmark",AppText.text("Apply"),false) }
                            .disabled(true).accessibilityHint(AppText.text("Confirm the value first"))
                    }
                    .buttonStyle(.plain)
                    .frame(width:sideWidth)
                }
                .position(center)
            } else {
                controls
                    .onGeometryChange(for:CGSize.self) { $0.size } action: { extent = $0 }
                    .position(Self.position(knob,in:size,extent:extent,gap:gap))
            }
        }.onChange(of:editSignature) { _ in
            if field != nil { field = nil; buffer = "" }
        }
    }
}

private enum RailHeightKey: EnvironmentKey {
    static let defaultValue: CGFloat = 44
}

private enum RailLabelFirstKey: EnvironmentKey {
    static let defaultValue = false
}

extension EnvironmentValues {
    var railHeight: CGFloat {
        get { self[RailHeightKey.self] }
        set { self[RailHeightKey.self] = newValue }
    }

    /// True when this rail sits on the right side of the canvas and its
    /// labels must therefore be placed to the left of the 44pt icon column.
    var railLabelFirst: Bool {
        get { self[RailLabelFirstKey.self] }
        set { self[RailLabelFirstKey.self] = newValue }
    }
}

struct ToolRailItem: View {
    @Environment(\.isEnabled) private var enabled
    @Environment(\.railLabelFirst) private var labelFirst
    let title:String
    let systemImage:String
    var active = false
    var more = false
    var detail = ""

    private var iconColumn: some View {
        Group {
            if let icon = ToolIcon(rawValue: systemImage) {
                ToolIconView(icon: icon).frame(width: SketchStyle.Chrome.iconSize, height: SketchStyle.Chrome.iconSize)
            } else {
                Image(systemName: systemImage).font(.system(size: SketchStyle.Chrome.iconFontSize, weight: .medium))
            }
        }
        .frame(width: SketchStyle.Chrome.iconBox, height: SketchStyle.Chrome.iconBox)
        .foregroundStyle(Color(uiColor: active ? SketchStyle.Chrome.railActiveForeground
                                               : SketchStyle.Chrome.railIdleForeground))
        .background(Color(uiColor: active ? SketchStyle.Chrome.railActiveBackground
                                          : SketchStyle.Chrome.railIdleBackground),
                    in: RoundedRectangle(cornerRadius: SketchStyle.Chrome.cornerRadius))
        .overlay(alignment: .bottomTrailing) {
            if more {
                Path { path in
                    path.move(to: CGPoint(x: 0, y: SketchStyle.Chrome.triangleSize))
                    path.addLine(to: CGPoint(x: SketchStyle.Chrome.triangleSize, y: 0))
                    path.addLine(to: CGPoint(x: SketchStyle.Chrome.triangleSize, y: SketchStyle.Chrome.triangleSize))
                    path.closeSubpath()
                }
                .fill(Color(uiColor: active ? SketchStyle.Chrome.railTriangleActive
                                            : SketchStyle.Chrome.railTriangleIdle))
                .frame(width: SketchStyle.Chrome.triangleSize, height: SketchStyle.Chrome.triangleSize)
                .padding(3)
            }
        }
        .frame(width: SketchStyle.Chrome.railWidth, height: SketchStyle.Chrome.itemHeight)
    }

    private var labelColumn: some View {
        VStack(alignment: labelFirst ? .trailing : .leading, spacing: 1) {
            Text(title)
                .font(.system(size: SketchStyle.Chrome.titleFontSize, weight: .semibold))
            if !detail.isEmpty {
                Text(detail)
                    .font(.system(size: SketchStyle.Chrome.detailFontSize, weight: .medium))
                    .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railDetailForeground))
            }
        }
        .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
        .lineLimit(1).minimumScaleFactor(0.8)
        .frame(width: SketchStyle.Chrome.railLabelWidth, alignment: labelFirst ? .trailing : .leading)
    }

    var body: some View {
        HStack(spacing: SketchStyle.Chrome.railSpacing) {
            if labelFirst {
                labelColumn
                iconColumn
            } else {
                iconColumn
                labelColumn
            }
        }
        .frame(width: SketchStyle.Chrome.railItemWidth, height: SketchStyle.Chrome.itemHeight, alignment: .leading)
        .opacity(enabled ? 1 : SketchStyle.Chrome.disabledOpacity)
        .contentShape(Rectangle())
        .accessibilityLabel(title)
        .accessibilityValue(more ? AppText.text("Has submenu") : (active ? AppText.text("Selected") : AppText.text("Not selected")))
    }
}

struct SketchToolRow: View {
    let title:String
    let systemImage:String
    var active = false
    let action:()->Void

    var body: some View {
        Button(action:action) {
            ToolRailItem(title:title,systemImage:systemImage,active:active)
        }.buttonStyle(.plain).accessibilityLabel(title)
    }
}

enum ShapeField: Hashable {
    case ellipse(EllipseField), diameter, sideLength, angle, length, width, slotRadius, slotSweep

    var unit: String {
        switch self {
        case .ellipse(let field): return field.unit
        case .diameter, .sideLength, .length, .width, .slotRadius: return "mm"
        case .angle, .slotSweep: return "°"
        }
    }
}

struct ShapeInspector: View {
    @State private var drag: CGSize?

    private func groupAnchor(_ size:CGSize) -> CGPoint {
        let p = SlotGuide(profile)?.center ?? RectangleGuide(profile)?.center
            ?? profile.polygonGuide?.center ?? profile.start
        return draft.canvasAnchor(size,point:p)
    }

    private func groupLeader(_ size:CGSize,_ center:CGPoint) -> some View {
        Canvas { ctx,_ in
            let k = max(0.001,min(size.width,size.height)/120*draft.scale)
            let points = profile.displayPoints(pointsPerMM:k).map { draft.canvasAnchor(size,point:$0) }
            guard let first = points.first else { return }
            var nearest = first
            var distance = CGFloat.infinity
            for (a,b) in zip(points,points.dropFirst()+[first]) {
                let x = b.x-a.x, y = b.y-a.y
                let t = min(1,max(0,((center.x-a.x)*x+(center.y-a.y)*y)/max(0.001,x*x+y*y)))
                let p = CGPoint(x:a.x+t*x,y:a.y+t*y)
                let d = hypot(center.x-p.x,center.y-p.y)
                if d < distance { distance = d; nearest = p }
            }
            let drawing = DimensionDrawing()
            drawing.leader(to:nearest,from:center)
            ctx.withCGContext { drawing.draw(in:$0) }
        }.allowsHitTesting(false)
    }

    let draft: Draft
    let contour: Int
    let save: (DimensionKey,SketchUV) -> Void
    @ScaledMetric(relativeTo:.body) private var scaled = SketchStyle.Dimension.fontSize
    let profile: SketchProfile
    @Binding var field: ShapeField?
    let commit: (SketchProfile) -> Void
    @State private var text = ""

    private struct Measure: Identifiable {
        let id: ShapeField
        let title: String
        let value: Double
    }

    private var measures: [Measure] {
        if let slot = SlotGuide(profile) {
            var fields = [Measure(id:.width,title:AppText.text("Slot width"),value:slot.width),
                          Measure(id:.length,title:slot.curved ? AppText.text("Center arc length") : AppText.text("Center distance"),value:slot.length),
                          Measure(id:.angle,title:AppText.text("Rotate"),value:slot.degrees)]
            if slot.curved {
                fields.append(Measure(id:.slotRadius,title:AppText.text("Center radius"),value:slot.radius))
                fields.append(Measure(id:.slotSweep,title:AppText.text("Central angle"),value:slot.sweepDegrees))
            }
            return fields
        }
        if let g = profile.polygonGuide {
            return [Measure(id:.diameter,title:g.diameterTitle,value:2*g.radius),
                    Measure(id:.sideLength,title:AppText.text("Side length"),value:g.sideLength),
                    Measure(id:.angle,title:AppText.text("Rotate"),value:g.degrees)]
        }
        if let rect = RectangleGuide(profile) {
            return [Measure(id:.length,title:AppText.text("Length"),value:rect.length),
                    Measure(id:.width,title:AppText.text("Width"),value:rect.width),
                    Measure(id:.angle,title:AppText.text("Rotate"),value:rect.degrees)]
        }
        guard let oval = profile.ellipse else { return [] }
        return EllipseField.allCases.map { Measure(id:.ellipse($0),title:$0.title,value:oval.value($0)) }
    }

    private func adjusted(_ field: ShapeField, _ value: Double) -> SketchProfile? {
        switch field {
        case .ellipse(let f):
            guard let oval = profile.ellipse?.setting(f,to:value) else { return nil }
            var result = profile
            result.ellipse = oval
            return result
        case .diameter: return profile.polygonGuide?.adjusting(profile,diameter:value)
        case .sideLength: return profile.polygonGuide?.adjusting(profile,sideLength:value)
        case .slotRadius: return SlotGuide(profile)?.adjusting(profile,radius:value)
        case .slotSweep: return SlotGuide(profile)?.adjusting(profile,sweepDegrees:value)
        case .length:
            if let slot = SlotGuide(profile) { return slot.adjusting(profile,length:value) }
            return RectangleGuide(profile)?.adjusting(profile,length:value)
        case .width:
            if let slot = SlotGuide(profile) { return slot.adjusting(profile,width:value) }
            return RectangleGuide(profile)?.adjusting(profile,width:value)
        case .angle:
            if let slot = SlotGuide(profile) { return slot.adjusting(profile,degrees:value) }
            if let rect = RectangleGuide(profile) { return rect.adjusting(profile,degrees:value) }
            return profile.polygonGuide?.adjusting(profile,degrees:value)
        }
    }

    private func reference(_ m:Measure, _ size:CGSize) -> CGPoint {
        let k = max(0.001,min(size.width,size.height)/120*draft.scale)
        let p: SketchUV
        if let slot = SlotGuide(profile) {
            let h: SlotGuide.Handle
            switch m.id {
            case .angle: h = .rotation
            case .length: h = .end
            case .slotRadius: h = .radius
            case .slotSweep: h = .sweep
            default: h = .width
            }
            p = slot.point(h,scale:k)
        } else if let rect = RectangleGuide(profile) {
            p = rect.point(m.id == .angle ? .rotation : .side(m.id == .length ? 1 : 2),scale:k)
        } else if let g = profile.polygonGuide {
            p = m.id == .sideLength ? profile.midpoint(0) : g.point(m.id == .angle ? .rotation : .diameter,scale:k)
        } else if let oval = profile.ellipse {
            let major = oval.x >= oval.y ? 0.0 : Double.pi/2
            p = m.id == .ellipse(.rotation) ? oval.rotationHandle(center:profile.start,scale:k) :
                oval.point(major+(m.id == .ellipse(.minor) ? .pi/2 : 0),center:profile.start)
        } else { p = profile.start }
        return draft.canvasAnchor(size,point:p)
    }

    private func location(_ size: CGSize, _ extent:CGSize, _ items:[Measure]) -> CGPoint {
        let k = max(0.001,min(size.width,size.height)/120*draft.scale)
        var points = profile.displayPoints(pointsPerMM:k).map { draft.canvasAnchor(size,point:$0) }
        points += items.map { reference($0,size) }
        if let slot = SlotGuide(profile) { points.append(draft.canvasAnchor(size,point:slot.center)) }
        let box = points.reduce(CGRect.null) { $0.union(CGRect(origin:$1,size:.zero)) }
        let gap = extent.height/2+22
        let inset = min(size.width/2,extent.width/2+SketchStyle.Dimension.Metrics(size,scaled:scaled).railInset(size))
        let x = min(size.width-inset,max(inset,box.midX))
        let y = box.maxY+gap+extent.height/2 < size.height-44 || size.height-box.maxY >= box.minY
            ? box.maxY+gap : box.minY-gap
        return SketchStyle.Dimension.clamp(CGPoint(x:x,y:y),extent:extent,canvas:size)
    }

    private func number(_ m:Measure) -> String {
        m.value.formatted(.number.grouping(.never).precision(.fractionLength(0...3)))+SketchStyle.canvasSuffix(m.id.unit)
    }

    private func inputText(_ value:Double) -> String {
        var text = String(format:"%.9f",locale:Locale(identifier:"en_US_POSIX"),value)
        while text.last == "0" { text.removeLast() }
        if text.last == "." { text.removeLast() }
        return text == "-0" ? "0" : text
    }

    private func cell(_ index:Int, _ count:Int, _ grid:SketchStyle.Dimension.Grid, _ origin:CGPoint) -> CGPoint {
        let row = index/grid.columns
        let inRow = min(grid.columns,count-row*grid.columns)
        let dx = CGFloat(index%grid.columns)-CGFloat(inRow-1)/2
        let dy = CGFloat(row)-CGFloat(grid.rows-1)/2
        return CGPoint(x:origin.x+dx*(grid.cell.width+SketchStyle.Dimension.spacing),
                       y:origin.y+dy*(grid.cell.height+SketchStyle.Dimension.spacing))
    }

    var body: some View {
        GeometryReader { geo in
            let items = measures
            let metrics = SketchStyle.Dimension.Metrics(geo.size,scaled:scaled)
            let widths = items.map { max(metrics.width(number($0)),metrics.width($0.title)) }
            let grid = SketchStyle.Dimension.Grid(canvas:geo.size,metrics:metrics,widths:widths)
            let key = DimensionKey.shape(contour)
            let origin = groupAnchor(geo.size)
            let saved = draft.labelPoint(key,from:origin,canvas:geo.size) ?? location(geo.size,grid.size,items)
            let base = translatedLabel(saved,nil,grid.size,geo.size)
            let center = translatedLabel(base,drag,grid.size,geo.size)
            if let index = items.firstIndex(where:{ $0.id == field }) {
                let m = items[index]
                let anchor = cell(index,items.count,grid,center)
                let result = Double(text).flatMap { adjusted(m.id,$0) }
                let error = SlotGuide(profile)?.curved == true ? AppText.text("Slot width must be less than the diameter, the central angle must be between 0° and 360°, and the ends must not overlap.") :
                    m.id.unit == "°" ? AppText.text("Enter a valid angle") :
                    profile.ellipse != nil ? AppText.text("Major axis ≥ minor axis > 0") : AppText.text("Enter a valid positive size")
                DimensionPad(title:m.title,unit:m.id.unit,text:$text,
                             error:result == nil ? error : nil, cancel:{ field = nil },
                             accept:{
                                 guard let value = Double(text), let updated = adjusted(m.id,value) else { return }
                                 field = nil
                                 if abs(value-m.value) > 1e-9 && updated != profile { commit(updated) }
                             },
                             canAccept:result != nil, rule:m.id.unit == "°" ? .unrestricted : .positive)
                    .id(m.id).onAppear { text = inputText(m.value) }
                    .position(DimensionPad.position(anchor,in:geo.size,railInset:136))
            } else {
                groupLeader(geo.size,center)
                ForEach(Array(items.enumerated()),id:\.element.id) { pair in
                    let i = pair.offset
                    let m = pair.element
                    MovableDimension(extent:grid.cell,point:cell(i,items.count,grid,center),
                        open:{ _ in text = inputText(m.value); field = m.id },move:{ delta,finished in
                            drag = finished ? nil : delta
                            guard finished, let delta else { return }
                            let end = translatedLabel(base,delta,grid.size,geo.size)
                            save(key,draft.labelVector(CGPoint(x:end.x-origin.x,y:end.y-origin.y),canvas:geo.size))
                        }) {
                        VStack(spacing:3) {
                            Text(m.title).font(.system(size:metrics.caption))
                            Text(number(m)).font(.system(size:metrics.value,weight:.semibold).monospacedDigit())
                        }.lineLimit(1).minimumScaleFactor(0.85)
                    }
                }
            }
        }
    }
}

// Use window coordinates so moving the label under the Pencil cannot feed
// back into the translation. A cancelled drag never changes the saved offset.
private struct LabelInput: UIViewRepresentable {
    let activate: () -> Void
    let move: (CGSize?,Bool) -> Void

    final class Target: UIView {
        var input: LabelInput?
        private var activeID: ObjectIdentifier?
        private var down: CGPoint?
        private var dragging = false

        static func acceptsTouchTypes(_ types: [UITouch.TouchType]) -> Bool {
            types.isEmpty || types.contains(.pencil)
        }

        override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
            if let touches = event?.allTouches,
               !Self.acceptsTouchTypes(touches.map(\.type)) {
                return nil
            }
            return super.hitTest(point, with: event)
        }

        func touchBegan(type: UITouch.TouchType, id: ObjectIdentifier, at point: CGPoint) {
            guard type == .pencil, activeID == nil else { return }
            activeID = id
            down = point
            dragging = false
        }

        func touchMoved(type: UITouch.TouchType, id: ObjectIdentifier, at point: CGPoint) {
            guard type == .pencil, activeID == id, let down else { return }
            let delta = CGSize(width:point.x-down.x,height:point.y-down.y)
            dragging = dragging || hypot(delta.width,delta.height) >= 5
            if dragging { input?.move(delta,false) }
        }

        func touchEnded(type: UITouch.TouchType, id: ObjectIdentifier, at point: CGPoint) {
            guard type == .pencil, activeID == id, let down else { return }
            let wasDragging = dragging
            activeID = nil
            self.down = nil
            dragging = false
            let delta = CGSize(width:point.x-down.x,height:point.y-down.y)
            if !wasDragging && hypot(delta.width,delta.height) < 5 {
                input?.activate()
            } else {
                input?.move(delta,true)
            }
        }

        func touchCancelled(id: ObjectIdentifier) {
            guard activeID == id else { return }
            activeID = nil
            down = nil
            dragging = false
            input?.move(nil,false)
        }

        override func touchesBegan(_ touches:Set<UITouch>,with event:UIEvent?) {
            guard let touch = touches.first(where:{ $0.type == .pencil }) else {
                super.touchesBegan(touches,with:event)
                return
            }
            touchBegan(type:touch.type,id:ObjectIdentifier(touch),at:touch.preciseLocation(in:window))
        }
        override func touchesMoved(_ touches:Set<UITouch>,with event:UIEvent?) {
            for touch in touches where touch.type == .pencil {
                touchMoved(type:touch.type,id:ObjectIdentifier(touch),at:touch.preciseLocation(in:window))
            }
        }
        override func touchesEnded(_ touches:Set<UITouch>,with event:UIEvent?) {
            for touch in touches where touch.type == .pencil {
                touchEnded(type:touch.type,id:ObjectIdentifier(touch),at:touch.preciseLocation(in:window))
            }
        }
        override func touchesCancelled(_ touches:Set<UITouch>,with event:UIEvent?) {
            for touch in touches where touch.type == .pencil {
                touchCancelled(id:ObjectIdentifier(touch))
            }
        }
    }
    func makeUIView(context:Context) -> Target { Target() }
    func updateUIView(_ view:Target,context:Context) { view.input = self }
}

enum LabelInputSelfTest {
    static func run() -> Bool {
        var activations = 0
        var moves = [(CGSize?,Bool)]()
        let config = LabelInput(activate:{ activations += 1 },move:{ moves.append(($0,$1)) })
        let target = LabelInput.Target(frame:CGRect(x:0,y:0,width:120,height:48))
        target.input = config
        let pencilToken = NSObject(), fingerToken = NSObject()
        let pencilID = ObjectIdentifier(pencilToken), fingerID = ObjectIdentifier(fingerToken)
        let p0 = CGPoint(x:50,y:20)

        target.touchBegan(type:.direct,id:fingerID,at:p0)
        target.touchMoved(type:.direct,id:fingerID,at:CGPoint(x:90,y:20))
        target.touchEnded(type:.direct,id:fingerID,at:CGPoint(x:90,y:20))
        target.touchBegan(type:.direct,id:fingerID,at:p0)
        target.touchEnded(type:.direct,id:fingerID,at:p0)
        target.touchCancelled(id:fingerID)
        guard activations == 0, moves.isEmpty else { return false }

        target.touchBegan(type:.pencil,id:pencilID,at:p0)
        target.touchEnded(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+2,y:p0.y+1))
        guard activations == 1, moves.isEmpty else { return false }

        target.touchBegan(type:.pencil,id:pencilID,at:p0)
        target.touchMoved(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+2,y:p0.y))
        guard moves.isEmpty else { return false }
        target.touchMoved(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+20,y:p0.y+10))
        guard moves.count == 1, moves[0].0 == CGSize(width:20,height:10), moves[0].1 == false else { return false }

        target.touchBegan(type:.direct,id:fingerID,at:p0)
        target.touchMoved(type:.direct,id:fingerID,at:CGPoint(x:200,y:200))
        target.touchEnded(type:.direct,id:fingerID,at:CGPoint(x:200,y:200))
        target.touchCancelled(id:fingerID)
        guard moves.count == 1, activations == 1 else { return false }
        target.touchEnded(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+30,y:p0.y+15))
        guard moves.count == 2, moves[1].0 == CGSize(width:30,height:15), moves[1].1 == true,
              activations == 1 else { return false }

        target.touchBegan(type:.pencil,id:pencilID,at:p0)
        target.touchMoved(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+40,y:p0.y))
        target.touchCancelled(id:pencilID)
        let afterCancel = moves.count
        target.touchEnded(type:.pencil,id:pencilID,at:CGPoint(x:p0.x+40,y:p0.y))
        guard moves.count == afterCancel, moves.last?.0 == nil, moves.last?.1 == false,
              activations == 1 else { return false }

        guard LabelInput.Target.acceptsTouchTypes([]),
              LabelInput.Target.acceptsTouchTypes([.pencil]),
              !LabelInput.Target.acceptsTouchTypes([.direct]),
              !LabelInput.Target.acceptsTouchTypes([.direct,.direct]),
              LabelInput.Target.acceptsTouchTypes([.pencil,.direct]),
              target.hitTest(CGPoint(x:10,y:10),with:nil) === target else { return false }
        return true
    }
}

private func translatedLabel(_ base:CGPoint,_ delta:CGSize?,_ extent:CGSize,_ canvas:CGSize) -> CGPoint {
    SketchStyle.Dimension.clamp(CGPoint(x:base.x+(delta?.width ?? 0),y:base.y+(delta?.height ?? 0)),
                                extent:extent,canvas:canvas)
}

private struct MovableDimension<Content: View>: View {
    let extent: CGSize
    let point: CGPoint
    let open: (CGPoint) -> Void
    let move: (CGSize?,Bool) -> Void
    @ViewBuilder let content: () -> Content

    var body: some View {
        content()
            .frame(width:extent.width,height:extent.height)
            .foregroundStyle(Color(uiColor:SketchStyle.Dimension.color))
            .background(Color(uiColor:SketchStyle.Dimension.backdrop),in:RoundedRectangle(cornerRadius:SketchStyle.Dimension.cornerRadius))
            .contentShape(Rectangle())
            .overlay {
                LabelInput(activate:{ open(point) },move:move)
            }
            .accessibilityElement(children:.combine).accessibilityAddTraits(.isButton)
            .accessibilityAction { open(point) }
            .position(point)
            .zIndex(1)
    }
}
