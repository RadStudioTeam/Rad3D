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
