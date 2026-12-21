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
    var sketchId: Int32 = 0
    var amount = 6.0
    var vector = SIMD3<Double>.zero
    var data: [Double] = []
    var native: rad3d_edit {
        rad3d_edit(operation: op.rawValue, body: body, face: face, plane: plane, profile: profile,
                   axis: axis, copies: copies, amount: amount, x: vector.x, y: vector.y, z: vector.z)
    }
}

enum PencilStroke {
    struct ArcFit {
        let start: CGPoint
        let center: CGPoint
        let end: CGPoint
        let sweep: CGFloat
        var radius: CGFloat { hypot(start.x-center.x,start.y-center.y) }
        var angle: CGFloat { atan2(start.y-center.y,start.x-center.x) }
        var through: CGPoint {
            CGPoint(x:center.x+radius*cos(angle+sweep/2),y:center.y+radius*sin(angle+sweep/2))
        }
    }
    case line
    case arc(ArcFit)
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

        // Smooth the resampled path with two gentle [1,2,1]/4 passes. This
        // removes Pencil jitter without changing the pen-down / current-point
        // endpoints of the resulting two-point line.
        var smoothed = points
        for _ in 0..<2 {
            var next = smoothed
            for i in 1..<(smoothed.count-1) {
                next[i] = CGPoint(x: (smoothed[i-1].x + 2*smoothed[i].x + smoothed[i+1].x) / 4,
                                  y: (smoothed[i-1].y + 2*smoothed[i].y + smoothed[i+1].y) / 4)
            }
            smoothed = next
        }

        // Measure visible bend from the chord and compare with the residual
        // of a least-squares circle. A real arc fits the circle much better
        // than the chord; a shaky but straight line does not.
        let chordDenominator = max(1, chord)
        let deviations = smoothed.map { point in
            abs((point.x-a.x)*dy - (point.y-a.y)*dx) / chordDenominator
        }
        let maxDeviation = deviations.max() ?? 0
        let lineRMS = (deviations.reduce(0) { $0 + $1*$1 } / CGFloat(deviations.count)).squareRoot()
        let lineComparable = chord >= max(6, total*0.20)
        if lineComparable, maxDeviation <= max(3.0, chord*0.035) {
            return .line
        }

        // Least squares circle in centered coordinates, on the de-jittered
        // path. Only a coherent, low-residual fit is allowed to beat the line
        // fallback; everything else returns a line from start to end.
        let mx = smoothed.reduce(CGFloat.zero) { $0+$1.x }/49
        let my = smoothed.reduce(CGFloat.zero) { $0+$1.y }/49
        var xx: CGFloat = 0, yy: CGFloat = 0, xy: CGFloat = 0, xr: CGFloat = 0, yr: CGFloat = 0
        for p in smoothed {
            let x = p.x-mx, y = p.y-my, r = x*x+y*y
            xx += x*x; yy += y*y; xy += x*y; xr += x*r; yr += y*r
        }
        let det = 2*(xx*yy-xy*xy)
        if det > 0.001 {
            let c = CGPoint(x:mx+(xr*yy-yr*xy)/det,y:my+(yr*xx-xr*xy)/det)
            let radii = smoothed.map { hypot($0.x-c.x,$0.y-c.y) }
            let r = radii.reduce(0,+)/49
            let circleRMS = (radii.reduce(CGFloat.zero) { $0 + ($1-r)*($1-r) } / 49).squareRoot()
            if r >= 4 {
                let angles = smoothed.map { atan2($0.y-c.y,$0.x-c.x) }
                var sweep: CGFloat = 0, travel: CGFloat = 0
                for (u,v) in zip(angles,angles.dropFirst()) {
                    let step = atan2(sin(v-u),cos(v-u))
                    sweep += step; travel += abs(step)
                }
                let coherent = abs(sweep) > travel*0.78
                let betterThanLine = !lineComparable || circleRMS <= lineRMS*0.60
                if coherent, betterThanLine,
                   abs(sweep) >= 5.55, abs(sweep) <= 6.9,
                   chord < max(12, r*0.80), circleRMS <= max(3.5, r*0.16) {
                    return .circle(c,r)
                }
                // Use visible bend rather than a large absolute sweep: a
                // shallow but clearly curved 30-degree arc should work, while
                // a nearly straight wobble above fails the bend test.
                if coherent, betterThanLine,
                   abs(sweep) >= 0.25, abs(sweep) < 5.85,
                   circleRMS <= max(2.5, r*0.10) {
                    // Return all three points on the fitted circle, not raw
                    // endpoints plus a fitted midpoint. Raw endpoints can be
                    // off the circle by the fitting residual; three points
                    // that do not share one circle would make the reconstructed
                    // arc bulge in a visibly different place.
                    func point(_ angle: CGFloat) -> CGPoint {
                        CGPoint(x:c.x+r*cos(angle), y:c.y+r*sin(angle))
                    }
                    let startAngle = angles[0]
                    return .arc(ArcFit(start: point(startAngle),
                                       center: c, end: point(startAngle + sweep), sweep: sweep))
                }
            }
        }
        // Line is the default for the "直线 / 弧" tool.  The segment is
        // defined by the pen-down point and the current/end point, not by a
        // fitted circle or the average of the raw samples.
        return chord >= 3 ? .line : nil
    }
}

// Once curvature is established the pen controls geometry, not the classifier.
// Keeping the initial tangent leaves two degrees of freedom: radius and sweep.
struct PencilArcTracker {
    private var normal: CGPoint?
    private var sign: CGFloat = 1
    private var previous: PencilStroke.ArcFit?
    private var candidate: PencilStroke.ArcFit?
    private var closingReference: PencilStroke.ArcFit?
    private(set) var result: PencilStroke?

    mutating func update(_ ink: [CGPoint], start: CGPoint, tip: CGPoint) {
        guard ink.count >= 2 else { return }
        let dx = tip.x-start.x, dy = tip.y-start.y
        let chord = hypot(dx,dy)
        if normal == nil {
            let shape = PencilStroke.recognize(ink)
            guard case let .arc(fit)? = shape else {
                candidate = nil
                result = shape
                return
            }
            let bend = fit.radius*(1-cos(fit.sweep/2))
            result = .line
            // A single kink can fit a circle. Require visible bow across the
            // stroke and continued travel in the same turn before locking.
            guard bend >= max(8,chord*0.065), abs(fit.sweep) >= 0.52 else {
                candidate = nil
                return
            }
            guard let old = candidate, old.sweep.sign == fit.sweep.sign else {
                candidate = fit
                return
            }
            let advance = hypot(fit.end.x-old.end.x,fit.end.y-old.end.y)
            guard advance >= min(12,max(6,old.radius*0.09)) else { return }
            guard abs(fit.sweep) >= abs(old.sweep)-0.05,
                  abs(fit.radius-old.radius) <= old.radius*0.4 else {
                candidate = fit
                return
            }
            sign = fit.sweep < 0 ? -1 : 1
            normal = CGPoint(x:-cos(fit.angle),y:-sin(fit.angle))
        }
        guard let n = normal else { return }
        let inward = dx*n.x+dy*n.y
        let forward = sign*(dx*n.y-dy*n.x)
        // The tangent solution becomes ill-conditioned near a full turn.
        // Keep the last stable radius and solve the chord bisector instead.
        if let old = previous, abs(old.sweep) > 4.7, closingReference == nil { closingReference = old }
        if let ref = closingReference {
            let r = ref.radius
            if chord < min(14,max(5,r*0.18)) {
                result = .circle(ref.center,r)
                return
            }
            if chord < r*0.85 && forward < 0 {
                let h = sqrt(r*r-chord*chord/4) * sign/chord
                let center = CGPoint(x:start.x+dx/2+dy*h,y:start.y+dy/2-dx*h)
                let sweep = sign*(2*CGFloat.pi-2*asin(chord/(2*r)))
                result = .arc(.init(start:start,center:center,end:tip,sweep:sweep))
                return
            }
            closingReference = nil
        }
        guard chord > 3, inward > 0.001 else {
            result = chord > 3 ? .line : nil
            return
        }
        let sweep = sign*2*atan2(inward,forward)
        let radius = chord*chord/(2*inward)
        guard abs(sweep) > 0.06, radius >= 2, radius.isFinite else { result = .line; return }
        let center = CGPoint(x:start.x+radius*n.x,y:start.y+radius*n.y)
        let arc = PencilStroke.ArcFit(start:start,center:center,end:tip,sweep:sweep)
        previous = arc
        result = .arc(arc)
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
