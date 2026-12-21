import SwiftUI
import simd

enum Operation: Int32, CaseIterable {
    case extrude, join, cut, through, revolve, fillet, chamfer, shell, move, copy, rotate, mirror, array
    case update, visibility, undo, redo, union, subtract, intersect, width, height, diameter, pushPull
    var label: String {
        ["拉伸","合并拉伸","定深切除","贯穿切除","旋转成型","圆角","倒角","抽壳","移动","复制","旋转","镜像","阵列",
         "修改特征","显隐","撤销","重做","并集","差集","交集","草图宽度","草图高度","草图直径","推拉面"][Int(rawValue)]
    }
    var boolean: Bool { rawValue >= 17 && rawValue <= 19 }
    var sketch: Bool { rawValue < 5 }
}

struct ModelItem: Identifiable {
    let feature, body: Int32
    let operation: Operation?
    let amount: Double
    var id: String { "\(feature)-\(body)-\(operation?.rawValue ?? -1)" }
    init(_ row: [NSNumber]) {
        feature = row[0].int32Value
        body = row[1].int32Value
        operation = Operation(rawValue: row[2].int32Value)
        amount = row[3].doubleValue
    }
}

struct ModelEdit: Equatable {
    var op: Operation
    var body: Int32 = 0
    var face: Int32 = 0
    var plane: Int32 = 0
    var profile: Int32 = 0
    var axis: Int32 = 2
    var copies: Int32 = 2
    var amount = 6.0
    var vector = SIMD3<Double>.zero
    var data: [Double] = []
    var native: rad3d_edit {
        rad3d_edit(operation: op.rawValue, body: body, face: face, plane: plane, profile: profile,
                   axis: axis, copies: copies, amount: amount, x: vector.x, y: vector.y, z: vector.z)
    }
}

enum ShapeTool: Int32, CaseIterable {
    case rectangle, circle, polygon, arc
    var label: String { ["矩形","圆","折线","三点弧"][Int(rawValue)] }
}

struct Draft {
    var tool = ShapeTool.rectangle
    var points: [CGPoint] = []
    var closed = false
    var snap = true
    var snapLabel = ""
    var anchor: CGPoint?
    var outline: [CGPoint] = []
    var center = CGPoint(x: 30,y: 20)
    var scale: CGFloat = 1
    var offset: CGSize = .zero
    var plane: Int32 = 0
    var support = PickID.zero

    init(plane: Int32 = 0, support: PickID = .zero, scene: SceneMesh? = nil) {
        self.plane = plane
        self.support = support
        guard let scene, let lines = scene.buffers["segments"] else { return }
        var n = [SIMD3<Double>(0,0,1), SIMD3(0,-1,0), SIMD3(1,0,0)][Int(min(plane,2))]
        var elevation = 0.0
        if plane == 3, let m = scene.metrics.first(where: {
            $0.kind == 0 && $0.body == support.x && $0.element == support.y
        }) {
            n = SIMD3(m.nx,m.ny,m.nz)
            elevation = dot(n,SIMD3(m.x,m.y,m.z))
        }
        let right = abs(n.x) < 0.99 ? SIMD3<Double>(1,0,0) : SIMD3<Double>(0,1,0)
        let up = normalize(cross(n,right)), u = cross(up,n)
        lines.withUnsafeBytes { raw in
            let f = raw.bindMemory(to: Float.self)
            for i in stride(from: 0, to: f.count, by: 6) {
                let a = SIMD3(Double(f[i]),Double(f[i+1]),Double(f[i+2]))
                let b = SIMD3(Double(f[i+3]),Double(f[i+4]),Double(f[i+5]))
                if plane == 3 && max(abs(dot(a,n)-elevation),abs(dot(b,n)-elevation)) > 0.0001 { continue }
                for p in [a,b] { outline.append(CGPoint(x: dot(p,u),y: dot(p,up))) }
            }
        }
        if let x = outline.map(\.x).min(), let y = outline.map(\.y).min(),
           let x2 = outline.map(\.x).max(), let y2 = outline.map(\.y).max() {
            center = CGPoint(x: (x+x2)/2,y: (y+y2)/2)
            scale = min(10, 88/max(1,max(x2-x,y2-y)))
        }
    }

    var ready: Bool { closed && !data.isEmpty }
    var data: [Double] {
        guard let a = points.first, let b = points.last, points.count >= 2 else { return [] }
        switch tool {
        case .rectangle: return [min(a.x,b.x),min(a.y,b.y),abs(a.x-b.x),abs(a.y-b.y)].map { Double($0) }
        case .circle: return [Double(a.x),Double(a.y),Double(2*hypot(a.x-b.x,a.y-b.y))]
        case .polygon,.arc: return points.flatMap { [Double($0.x),Double($0.y)] }
        }
    }
    mutating func reset(_ shape: ShapeTool) {
        tool = shape; points = []; closed = false; anchor = nil; snapLabel = ""
    }
    mutating func accept(_ a: CGPoint, _ b: CGPoint) {
        if closed { reset(tool) }
        switch tool {
        case .rectangle,.circle:
            guard a != b else { return }
            points = [a,b]; closed = true
        case .polygon,.arc:
            if points.isEmpty { points.append(a) }
            if b == points.first && points.count >= 3 && tool == .polygon { closed = true; return }
            if points.last != b { points.append(b) }
            if tool == .arc && points.count == 3 { closed = true }
        }
    }
}

struct EditFields: View {
    @Binding var cmd: ModelEdit
    let bodies: [ModelItem]
    private func number(_ label: String,_ value: Binding<Double>) -> some View {
        HStack {
            Text(label)
            TextField(label,value:value,format:.number.grouping(.never)).textFieldStyle(.roundedBorder).frame(width:90)
        }
    }
    var body: some View {
        Text(cmd.op == .pushPull ? (cmd.amount < 0 ? "切除" : "拉伸") : cmd.op.label).bold()
        if [.move,.copy,.array].contains(cmd.op) {
            number("X",$cmd.vector.x); number("Y",$cmd.vector.y); number("Z",$cmd.vector.z)
            if cmd.op == .array { Stepper("数量 \(cmd.copies)",value:$cmd.copies,in:2...50).fixedSize() }
        } else if cmd.op.boolean {
            Text("目标 \(cmd.body)")
            Picker("工具",selection:$cmd.face) {
                ForEach(bodies.filter { $0.body != cmd.body }) { b in Text("实体 \(b.body)").tag(b.body) }
            }
            Toggle("保留工具",isOn:Binding(get:{cmd.copies != 0},set:{cmd.copies = $0 ? 1 : 0})).toggleStyle(.button)
            Text("合并旧历史为基体，可撤销").foregroundStyle(.secondary)
        } else if cmd.op == .through {
            Button(cmd.amount > 0 ? "向内" : "反向") { cmd.amount.negate() }
        } else if cmd.op != .mirror {
            let angle = cmd.op == .rotate || cmd.op == .revolve
            number(angle ? "°" : "mm",$cmd.amount)
            Slider(value:Binding(get:{ min(angle ? 360 : 100,max(0.1,abs(cmd.amount))) },
                                 set:{ cmd.amount = cmd.amount < 0 ? -$0 : $0 }),
                   in:0.1...(angle ? 360 : 100),step:0.1).frame(width:145)
            if [.extrude,.join,.pushPull].contains(cmd.op) { Button("反向") { cmd.amount.negate() } }
        }
        if cmd.op == .rotate || cmd.op == .mirror {
            Picker("轴",selection:$cmd.axis) {
                ForEach(0..<3,id:\.self) { i in Text(["X","Y","Z"][i]).tag(Int32(i)) }
            }.pickerStyle(.segmented).frame(width:135)
        }
    }
}

struct SketchPad: UIViewRepresentable {
    @Binding var draft: Draft
    var pencilOnly: Bool
    var shortcut: (Bool) -> Void
    func makeUIView(context: Context) -> SketchSurface { SketchSurface() }
    func updateUIView(_ view: SketchSurface, context: Context) {
        view.model = $draft
        view.penOnly = pencilOnly
        view.shortcut = shortcut
        view.setNeedsDisplay()
    }
}

final class SketchSurface: UIView, UIPencilInteractionDelegate, UIGestureRecognizerDelegate {
    var model: Binding<Draft>?
    var penOnly = false
    var shortcut: ((Bool) -> Void)?
    private weak var stroke: UITouch?
    private var start: CGPoint?
    private var end: CGPoint?
    private var tip = ""
    private var d: Draft { model?.wrappedValue ?? Draft() }
    private var scale: CGFloat { max(0.001,min(bounds.width,bounds.height)/120*d.scale) }
    private func screen(_ p: CGPoint) -> CGPoint {
        CGPoint(x: bounds.midX + d.offset.width + (p.x-d.center.x)*scale,
                y: bounds.midY + d.offset.height - (p.y-d.center.y)*scale)
    }
    private func world(_ touch: UITouch) -> CGPoint {
        let p = touch.preciseLocation(in: self)
        let o = screen(.zero)
        let q = CGPoint(x: (p.x-o.x)/scale,y: (o.y-p.y)/scale)
        tip = ""
        guard d.snap else { return q }
        var nearest = q, limit = 10/scale
        func test(_ v: CGPoint,_ label: String) {
            let dist = hypot(v.x-q.x,v.y-q.y)
            if dist < limit { nearest = v; limit = dist; tip = label }
        }
        test(.zero,"原点")
        if !d.outline.isEmpty { test(d.center,"中心") }
        for v in d.points { test(v,"端点") }
        let lines = d.outline
        for i in stride(from: 0,to: lines.count,by: 2) {
            let a = lines[i], b = lines[i+1]
            test(a,"端点"); test(b,"端点")
            test(CGPoint(x: (a.x+b.x)/2,y: (a.y+b.y)/2),"中点")
        }
        if !tip.isEmpty { return nearest }
        let unit: CGFloat = scale > 14 ? 1 : 5
        tip = "网格"
        return CGPoint(x: (q.x/unit).rounded()*unit,y: (q.y/unit).rounded()*unit)
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        contentMode = .redraw
        backgroundColor = .secondarySystemBackground
        let pen = UIPencilInteraction()
        pen.delegate = self
        addInteraction(pen)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(panCanvas))
        pan.minimumNumberOfTouches = 2
        pan.maximumNumberOfTouches = 2
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(zoom))
        for g in [pan,pinch] as [UIGestureRecognizer] {
            g.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
            g.delegate = self
            addGestureRecognizer(g)
        }
    }
    required init?(coder: NSCoder) { fatalError() }
    func pencilInteractionDidTap(_ interaction: UIPencilInteraction) { shortcut?(false) }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveTap tap: UIPencilInteraction.Tap) { shortcut?(false) }
    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveSqueeze squeeze: UIPencilInteraction.Squeeze) {
        if squeeze.phase == .ended { shortcut?(true) }
    }
    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        other.view === self
    }
    private func cancel() { stroke = nil; start = nil; end = nil; tip = ""; setNeedsDisplay() }
    @objc private func panCanvas(_ g: UIPanGestureRecognizer) {
        guard stroke?.type != .pencil else { g.setTranslation(.zero,in:self); return }
        cancel()
        let delta = g.translation(in: self)
        g.setTranslation(.zero,in: self)
        var m = d
        m.offset.width += delta.x; m.offset.height += delta.y
        model?.wrappedValue = m
    }
    @objc private func zoom(_ g: UIPinchGestureRecognizer) {
        guard stroke?.type != .pencil else { g.scale = 1; return }
        cancel()
        model?.wrappedValue.scale = min(100,max(0.01,d.scale*g.scale))
        g.scale = 1
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let pen = touches.first(where: { $0.type == .pencil }) {
            cancel(); stroke = pen
        } else if stroke?.type == .pencil || penOnly { return }
        else if (event?.touches(for: self)?.count ?? 1) > 1 { cancel(); return }
        else { stroke = touches.first }
        guard let stroke else { return }
        start = world(stroke); end = start
        setNeedsDisplay()
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        end = world(stroke)
        setNeedsDisplay()
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke), let start else { return }
        var m = d
        m.accept(start, world(stroke))
        model?.wrappedValue = m
        cancel()
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let stroke, touches.contains(stroke) { cancel() }
    }

    override func draw(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext(), bounds.width>0 else { return }
        let o = screen(.zero)
        let tick = (scale > 14 ? 1 : 5)*scale
        let spacing = tick * max(1,ceil(8/tick))
        ctx.setLineWidth(0.6)
        ctx.setStrokeColor(UIColor.separator.cgColor)
        for x in stride(from:o.x.truncatingRemainder(dividingBy: spacing),to:bounds.width,by:spacing) {
            ctx.move(to:CGPoint(x:x,y:0)); ctx.addLine(to:CGPoint(x:x,y:bounds.height))
        }
        for y in stride(from:o.y.truncatingRemainder(dividingBy: spacing),to:bounds.height,by:spacing) {
            ctx.move(to:CGPoint(x:0,y:y)); ctx.addLine(to:CGPoint(x:bounds.width,y:y))
        }
        ctx.strokePath()
        ctx.setLineWidth(1.4)
        ctx.setStrokeColor(UIColor.systemRed.cgColor)
        ctx.move(to:CGPoint(x:0,y:o.y)); ctx.addLine(to:CGPoint(x:bounds.width,y:o.y)); ctx.strokePath()
        ctx.setStrokeColor(UIColor.systemGreen.cgColor)
        ctx.move(to:CGPoint(x:o.x,y:0)); ctx.addLine(to:CGPoint(x:o.x,y:bounds.height)); ctx.strokePath()
        ctx.setStrokeColor(UIColor.secondaryLabel.cgColor)
        let lines = d.outline
        for i in stride(from:0,to:lines.count,by:2) {
            ctx.move(to:screen(lines[i])); ctx.addLine(to:screen(lines[i+1]))
        }
        ctx.strokePath()
        var m = d
        if let start, let end { m.accept(start,end) }
        let pts = m.points.map(screen)
        guard let a=pts.first, let b=pts.last else { return }
        let path = UIBezierPath()
        if m.tool == .rectangle {
            path.append(UIBezierPath(rect: CGRect(x:min(a.x,b.x),y:min(a.y,b.y),width:abs(a.x-b.x),height:abs(a.y-b.y))))
        } else if m.tool == .circle {
            path.addArc(withCenter:a,radius:hypot(b.x-a.x,b.y-a.y),startAngle:0,endAngle:2 * .pi,clockwise:true)
        } else if m.tool == .arc && pts.count == 3 {
            let u = CGPoint(x:pts[1].x-a.x,y:pts[1].y-a.y), v = CGPoint(x:b.x-a.x,y:b.y-a.y)
            let det = 2*(u.x*v.y-u.y*v.x)
            guard abs(det)>0.0001 else { return }
            let l=u.x*u.x+u.y*u.y, h=v.x*v.x+v.y*v.y
            let c=CGPoint(x:a.x+(l*v.y-h*u.y)/det,y:a.y+(h*u.x-l*v.x)/det)
            path.addArc(withCenter:c,radius:hypot(c.x-a.x,c.y-a.y),startAngle:atan2(a.y-c.y,a.x-c.x),
                        endAngle:atan2(b.y-c.y,b.x-c.x),clockwise:det>0)
        } else {
            path.move(to:a)
            for p in pts.dropFirst() { path.addLine(to:p) }
        }
        if m.closed { path.close(); UIColor.systemBlue.withAlphaComponent(0.16).setFill(); path.fill() }
        UIColor.systemBlue.setStroke(); UIColor.systemBlue.setFill()
        path.lineWidth=2.5; path.stroke()
        for p in pts { ctx.fillEllipse(in:CGRect(x:p.x-4,y:p.y-4,width:8,height:8)) }
        let label = String(format:"%@  %.2f, %.2f mm",tip,m.points.last!.x,m.points.last!.y)
        (label as NSString).draw(at: CGPoint(x:max(6,min(bounds.width-180,b.x+10)),y:max(6,b.y-28)),
                                 withAttributes:[.foregroundColor:UIColor.label,.font:UIFont.monospacedDigitSystemFont(ofSize:13,weight:.medium)])
    }
}
