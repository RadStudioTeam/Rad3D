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

enum PencilStroke {
    case line
    case arc(CGPoint)
    case circle(CGPoint,CGFloat)

    // Resample by travelled distance so a pause or a slow corner has no extra weight.
    static func recognize(_ raw: [CGPoint]) -> PencilStroke? {
        guard let a = raw.first, let b = raw.last else { return nil }
        let lengths = zip(raw,raw.dropFirst()).map { hypot($1.x-$0.x,$1.y-$0.y) }
        let total = lengths.reduce(0,+)
        guard total >= 9 else { return nil }
        var points = [CGPoint]()
        var j = 0, distance: CGFloat = 0
        for i in 0...48 {
            let target = total * CGFloat(i)/48
            while j+1 < lengths.count && distance+lengths[j] < target {
                distance += lengths[j]; j += 1
            }
            let t = min(1,(target-distance)/max(0.00001,lengths[j]))
            let p = raw[j], q = raw[j+1]
            points.append(CGPoint(x:p.x+(q.x-p.x)*t,y:p.y+(q.y-p.y)*t))
        }
        let dx = b.x-a.x, dy = b.y-a.y, chord = hypot(dx,dy)
        var deviation: CGFloat = 0
        for p in points {
            let cross = (p.x-a.x)*dy - (p.y-a.y)*dx
            deviation = max(deviation,abs(cross)/max(1,chord))
        }
        if chord >= total*0.86 && deviation <= max(3.5,chord*0.045) { return .line }

        // Least squares circle in centered coordinates.
        let mx = points.reduce(CGFloat.zero) { $0+$1.x }/49
        let my = points.reduce(CGFloat.zero) { $0+$1.y }/49
        var xx: CGFloat = 0, yy: CGFloat = 0, xy: CGFloat = 0, xr: CGFloat = 0, yr: CGFloat = 0
        for p in points {
            let x = p.x-mx, y = p.y-my, r = x*x+y*y
            xx += x*x; yy += y*y; xy += x*y; xr += x*r; yr += y*r
        }
        let det = 2*(xx*yy-xy*xy)
        guard det > 0.001 else { return nil }
        let c = CGPoint(x:mx+(xr*yy-yr*xy)/det,y:my+(yr*xx-xr*xy)/det)
        let radii = points.map { hypot($0.x-c.x,$0.y-c.y) }
        let r = radii.reduce(0,+)/49
        guard r >= 4, radii.allSatisfy({ abs($0-r) < max(3.5,r*0.19) }) else { return nil }
        let angles = points.map { atan2($0.y-c.y,$0.x-c.x) }
        var sweep: CGFloat = 0, travel: CGFloat = 0
        for (u,v) in zip(angles,angles.dropFirst()) {
            let step = atan2(sin(v-u),cos(v-u))
            sweep += step; travel += abs(step)
        }
        guard abs(sweep) > travel*0.87 else { return nil }
        if abs(sweep) > 5.75 && abs(sweep) < 6.85 && chord < max(7,r*0.48) { return .circle(c,r) }
        guard abs(sweep) > 0.32, abs(sweep) < 6, chord > 6 else { return nil }
        let mid = angles[0]+sweep/2
        return .arc(CGPoint(x:c.x+r*cos(mid),y:c.y+r*sin(mid)))
    }
}

enum ShapeTool: Int32 { case rectangle = 0, circle = 1, chain = 4 }

struct Draft {
    var tool = ShapeTool.rectangle
    var points: [CGPoint] = []
    var paused = false
    var closed = false
    var snap = true
    var mids: [CGPoint?] = []
    var corners: [CGPoint] = []
    var rotation: CGFloat = 0
    var hint = ""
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
        case .chain:
            var result = [Double(a.x),Double(a.y)]
            for (mid,end) in zip(mids,points.dropFirst()) {
                result += [mid == nil ? 0 : 1,Double(mid?.x ?? 0),Double(mid?.y ?? 0),Double(end.x),Double(end.y)]
            }
            return result
        }
    }
    mutating func reset(_ shape: ShapeTool = .chain) {
        tool = shape; points = []; mids = []; closed = false; hint = ""
    }
    mutating func accept(_ a: CGPoint, _ b: CGPoint) {
        guard a != b else { return }
        reset(tool)
        points = [a,b]; closed = true
    }
    mutating func undoStroke() {
        guard !mids.isEmpty else { reset(); return }
        if tool == .rectangle { points = corners }
        tool = .chain
        mids.removeLast(); points.removeLast(); closed = false; hint = ""
        if mids.isEmpty { reset() }
    }
    mutating func append(_ a: CGPoint,_ b: CGPoint,via mid: CGPoint?) {
        guard a != b, !closed else { return }
        tool = .chain
        if points.isEmpty { points.append(a) }
        guard points.last == a else { return }
        if b == points.first && mids.count == 1 && mids[0] == nil && mid == nil { return }
        points.append(b); mids.append(mid)
        hint = mid == nil ? "直线" : "圆弧"
        closed = b == points.first
        if closed && points.count == 5 && mids.allSatisfy({ $0 == nil }) {
            let c = points[2]
            let u = CGPoint(x:a.x,y:a.y)
            let p = points[0], q = points[1]
            if (q.x == c.x && q.y == p.y && u.x == p.x && u.y == c.y) ||
               (q.y == c.y && q.x == p.x && u.y == p.y && u.x == c.x) {
                corners = points; points = [p,c]; tool = .rectangle
            }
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
    var shortcut: (Bool) -> Void
    func makeUIView(context: Context) -> SketchSurface { SketchSurface() }
    func updateUIView(_ view: SketchSurface, context: Context) {
        view.model = $draft
        view.shortcut = shortcut
        view.setNeedsDisplay()
    }
}

final class SketchSurface: UIView, UIPencilInteractionDelegate, UIGestureRecognizerDelegate {
    var model: Binding<Draft>?
    var shortcut: ((Bool) -> Void)?
    private weak var stroke: UITouch?
    private var ink: [CGPoint] = []
    private var tip = ""
    private var d: Draft { model?.wrappedValue ?? Draft() }
    private var scale: CGFloat { max(0.001,min(bounds.width,bounds.height)/120*d.scale) }
    private func screen(_ p: CGPoint) -> CGPoint {
        CGPoint(x: bounds.midX + d.offset.width + (p.x-d.center.x)*scale,
                y: bounds.midY + d.offset.height - (p.y-d.center.y)*scale)
    }
    private func world(_ p: CGPoint,snap: Bool = true) -> CGPoint {
        let o = screen(.zero)
        let q = CGPoint(x: (p.x-o.x)/scale,y: (o.y-p.y)/scale)
        tip = ""
        guard snap && d.snap else { return q }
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
        overrideUserInterfaceStyle = .dark
        contentMode = .redraw
        backgroundColor = UIColor(white:0.105,alpha:1)
        let pen = UIPencilInteraction()
        pen.delegate = self
        addInteraction(pen)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(panCanvas))
        pan.minimumNumberOfTouches = 1
        pan.maximumNumberOfTouches = 2
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(zoom))
        let turn = UIRotationGestureRecognizer(target:self,action:#selector(rotateCanvas))
        for g in [pan,pinch,turn] as [UIGestureRecognizer] {
            g.allowedTouchTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
            g.cancelsTouchesInView = false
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
    private func cancel() { stroke = nil; ink.removeAll(keepingCapacity:true); tip = ""; setNeedsDisplay() }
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
    @objc private func rotateCanvas(_ g: UIRotationGestureRecognizer) {
        defer { g.rotation = 0 }
        guard stroke == nil else { return }
        var m = d
        m.rotation += g.rotation
        model?.wrappedValue = m
    }
    private func collect(_ pen: UITouch, _ event: UIEvent?) {
        for touch in event?.coalescedTouches(for:pen) ?? [pen] {
            let p = touch.preciseLocation(in:self)
            let q = CGPoint(x:p.x-bounds.midX-d.offset.width,y:p.y-bounds.midY-d.offset.height)
                .applying(CGAffineTransform(rotationAngle:-d.rotation))
            let sample = CGPoint(x:q.x+bounds.midX+d.offset.width,y:q.y+bounds.midY+d.offset.height)
            if let last = ink.last, hypot(last.x-sample.x,last.y-sample.y)<0.5 { continue }
            ink.append(sample)
        }
        setNeedsDisplay()
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !d.paused, let pen = touches.first(where:{ $0.type == .pencil }), stroke == nil else { return }
        cancel(); stroke = pen; collect(pen,event)
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        collect(stroke,event)
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke) else { return }
        collect(stroke,event)
        defer { cancel() }
        var m = d
        defer { model?.wrappedValue = m }
        guard !m.closed else { m.hint = "已闭合，请先完成建模或撤销"; return }
        guard let first = ink.first, let last = ink.last, let shape = PencilStroke.recognize(ink) else {
            m.hint = "未识别，请一笔画一段"; return
        }
        if case let .circle(center,r) = shape {
            guard m.points.isEmpty else { m.hint = "请先闭合当前轮廓"; return }
            let c = world(center)
            m.reset(.circle); m.accept(c,CGPoint(x:c.x+r/scale,y:c.y))
            return
        }
        var a = world(first), b = world(last)
        if let tail = m.points.last {
            let t = screen(tail)
            if hypot(last.x-t.x,last.y-t.y) < hypot(first.x-t.x,first.y-t.y) { swap(&a,&b) }
            guard a == tail || hypot(a.x-tail.x,a.y-tail.y)*scale < 24 else {
                m.hint = "请从蓝色端点接着画"; return
            }
            a = tail
        }
        if let start = m.points.first, hypot(b.x-start.x,b.y-start.y)*scale < 14 { b = start }
        var mid: CGPoint?
        if case let .arc(p) = shape { mid = world(p,snap:false) }
        if mid == nil && m.snap && b != m.points.first {
            if abs(b.x-a.x) < abs(b.y-a.y)*0.08 { b.x = a.x }
            if abs(b.y-a.y) < abs(b.x-a.x)*0.08 { b.y = a.y }
        }
        if a == b { m.hint = "两端吸附到了同一点，请放大或关闭吸附"; return }
        m.append(a,b,via:mid)
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let stroke, touches.contains(stroke) { cancel() }
    }

    override func draw(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext(), bounds.width>0 else { return }
        let o = screen(.zero)
        let pivot = CGPoint(x:bounds.midX+d.offset.width,y:bounds.midY+d.offset.height)
        ctx.translateBy(x:pivot.x,y:pivot.y)
        ctx.rotate(by:d.rotation)
        ctx.translateBy(x:-pivot.x,y:-pivot.y)
        let area = ctx.boundingBoxOfClipPath
        let tick = (scale > 14 ? 1 : 5)*scale
        let spacing = tick * max(1,ceil(8/tick))
        ctx.setLineWidth(0.6)
        ctx.setStrokeColor(UIColor.separator.cgColor)
        if !d.paused {
        for x in stride(from:area.minX+(o.x-area.minX).truncatingRemainder(dividingBy:spacing),to:area.maxX,by:spacing) {
            ctx.move(to:CGPoint(x:x,y:area.minY)); ctx.addLine(to:CGPoint(x:x,y:area.maxY))
        }
        for y in stride(from:area.minY+(o.y-area.minY).truncatingRemainder(dividingBy:spacing),to:area.maxY,by:spacing) {
            ctx.move(to:CGPoint(x:area.minX,y:y)); ctx.addLine(to:CGPoint(x:area.maxX,y:y))
        }
        ctx.strokePath()
        }
        ctx.setLineWidth(1.4)
        ctx.setStrokeColor(UIColor.systemRed.cgColor)
        ctx.move(to:CGPoint(x:area.minX,y:o.y)); ctx.addLine(to:CGPoint(x:area.maxX,y:o.y)); ctx.strokePath()
        ctx.setStrokeColor(UIColor.systemGreen.cgColor)
        ctx.move(to:CGPoint(x:o.x,y:area.minY)); ctx.addLine(to:CGPoint(x:o.x,y:area.maxY)); ctx.strokePath()
        ctx.setFillColor(UIColor.systemGreen.cgColor)
        ctx.fillEllipse(in:CGRect(x:o.x-4,y:o.y-4,width:8,height:8))
        ctx.setStrokeColor(UIColor.secondaryLabel.cgColor)
        let lines = d.outline
        for i in stride(from:0,to:lines.count,by:2) {
            ctx.move(to:screen(lines[i])); ctx.addLine(to:screen(lines[i+1]))
        }
        ctx.strokePath()
        if ink.count > 1 {
            ctx.setStrokeColor(UIColor.systemBlue.cgColor)
            ctx.setLineWidth(2.5); ctx.setLineCap(.round)
            ctx.addLines(between:ink); ctx.strokePath()
        }
        let m = d
        let pts = m.points.map(screen)
        guard let a=pts.first, let b=pts.last else { return }
        let path = UIBezierPath()
        if m.tool == .rectangle {
            path.append(UIBezierPath(rect: CGRect(x:min(a.x,b.x),y:min(a.y,b.y),width:abs(a.x-b.x),height:abs(a.y-b.y))))
        } else if m.tool == .circle {
            path.addArc(withCenter:a,radius:hypot(b.x-a.x,b.y-a.y),startAngle:0,endAngle:2 * .pi,clockwise:true)
        } else {
            path.move(to:a)
            for (i,mid) in m.mids.enumerated() {
                let start = pts[i], end = pts[i+1]
                guard let mid else { path.addLine(to:end); continue }
                let p = screen(mid)
                let u = CGPoint(x:p.x-start.x,y:p.y-start.y), v = CGPoint(x:end.x-start.x,y:end.y-start.y)
                let det = 2*(u.x*v.y-u.y*v.x)
                guard abs(det)>0.0001 else { path.addLine(to:end); continue }
                let l=u.x*u.x+u.y*u.y, h=v.x*v.x+v.y*v.y
                let c=CGPoint(x:start.x+(l*v.y-h*u.y)/det,y:start.y+(h*u.x-l*v.x)/det)
                path.addArc(withCenter:c,radius:hypot(c.x-start.x,c.y-start.y),
                            startAngle:atan2(start.y-c.y,start.x-c.x),endAngle:atan2(end.y-c.y,end.x-c.x),clockwise:det>0)
            }
        }
        if m.closed { path.close(); UIColor.systemBlue.withAlphaComponent(0.16).setFill(); path.fill() }
        UIColor.systemBlue.setStroke(); UIColor.systemBlue.setFill()
        path.lineWidth=2.5; path.stroke()
        guard !m.paused else { return }
        for p in pts { ctx.fillEllipse(in:CGRect(x:p.x-4,y:p.y-4,width:8,height:8)) }
        if m.tool == .chain {
            ctx.setFillColor(UIColor.systemPurple.cgColor)
            for i in m.mids.indices where m.mids[i] == nil {
                let v = pts[i], w = pts[i+1]
                ctx.fillEllipse(in:CGRect(x:(v.x+w.x)/2-3,y:(v.y+w.y)/2-3,width:6,height:6))
            }
        }
        if !m.closed { ctx.fillEllipse(in:CGRect(x:b.x-7,y:b.y-7,width:14,height:14)) }
    }
}
