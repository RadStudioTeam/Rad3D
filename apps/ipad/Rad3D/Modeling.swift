import SwiftUI
import simd

enum Operation: Int32, CaseIterable {
    case extrude, join, cut, through, revolve, fillet, chamfer, shell, move, copy, rotate, mirror, array
    case update, visibility, undo, redo, union, subtract, intersect, width, height, diameter, pushPull, circular, mirrorCopy, rotateEdge
    case loft, sweep, split, offsetFaces, scale, align
    var directSolid: Bool { [.split,.offsetFaces,.scale,.align].contains(self) }
    var label: String {
        ["拉伸","合并拉伸","定深切除","贯穿切除","旋转成型","圆角","倒角","抽壳","移动","复制","旋转","镜像","直线阵列",
         "修改特征","显隐","撤销","重做","并集","差集","交集","草图宽度","草图高度","草图直径","推拉面","圆周阵列","镜像副本","绕边旋转","放样","扫掠","分割","偏移","缩放","对齐"][Int(rawValue)]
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
    var contour = -1
    var sketchIdB: Int32 = 0
    var profileA: Int32 = 0
    var profileB: Int32 = 0
    var amount = 6.0
    var vector = SIMD3<Double>.zero
    var data: [Double] = []
    var tilted = false
    var azimuth = 45.0
    var inclination = 45.0
    var independent = false
    var factors = SIMD3<Double>(repeating:1)
    var splitNormal: SIMD3<Double> {
        if !tilted {
            var n = SIMD3<Double>.zero
            n[Int(axis)] = 1
            return n
        }
        let a = azimuth * .pi / 180, b = inclination * .pi / 180
        return SIMD3(cos(a)*sin(b),sin(a)*sin(b),cos(b))
    }
    var native: rad3d_edit {
        var vector = self.vector
        if op == .split && tilted { vector = splitNormal }
        if op == .scale && independent { vector = factors }
        return rad3d_edit(operation: op.rawValue, body: body, face: face, plane: plane, profile: profile,
                   axis: axis, copies: copies, amount: amount, x: vector.x, y: vector.y, z: vector.z)
    }
}

struct ProfilePairPick: Equatable, Identifiable {
    let sketchID: Int32
    let profile: Int
    let anchor: SIMD3<Double>
    var id: String { "\(sketchID)-\(profile)" }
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

    // Recognition thresholds and fitting live in core/interaction/recognition.cpp.
    // Coordinates stay in the caller's raw view space (Swift y-down convention).
    static func recognize(_ raw: [CGPoint]) -> PencilStroke? {
        guard !raw.isEmpty else { return nil }
        let points = raw.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var stroke = rad_stroke()
        guard rad_recognize_stroke_v1(points,UInt32(points.count),&stroke) == 1 else { return nil }
        return convert(stroke)
    }

    static func convert(_ stroke: rad_stroke) -> PencilStroke? {
        switch stroke.kind {
        case UInt32(RAD_STROKE_LINE):
            return .line
        case UInt32(RAD_STROKE_ARC):
            return .arc(ArcFit(start:CGPoint(x:stroke.start.u,y:stroke.start.v),
                                center:CGPoint(x:stroke.center.u,y:stroke.center.v),
                                end:CGPoint(x:stroke.end.u,y:stroke.end.v),
                                sweep:CGFloat(stroke.sweep)))
        case UInt32(RAD_STROKE_CIRCLE):
            return .circle(CGPoint(x:stroke.center.u,y:stroke.center.v),CGFloat(stroke.radius))
        default:
            return nil
        }
    }
}

// Once curvature is established the pen controls geometry, not the classifier.
// The hysteresis and closing-circle transitions are owned by the shared
// rad_arc_tracker handle; this class only adapts CGPoint arrays to rad_uv.
final class PencilArcTracker {
    private var handle: OpaquePointer?
    private(set) var result: PencilStroke?

    init() {
        handle = rad_arc_tracker_create_v1()
    }

    deinit {
        if let handle { rad_arc_tracker_destroy_v1(handle) }
    }

    func update(_ ink: [CGPoint], start: CGPoint, tip: CGPoint) {
        guard let handle else { return }
        let points = ink.map { rad_uv(u:Double($0.x),v:Double($0.y)) }
        var out = rad_stroke()
        let status = rad_arc_tracker_update_v1(
            handle,points,UInt32(points.count),
            rad_uv(u:Double(start.x),v:Double(start.y)),
            rad_uv(u:Double(tip.x),v:Double(tip.y)),&out)
        guard status == 1 else { return }
        result = PencilStroke.convert(out)
    }
}

struct EditFields: View {
    @Binding var cmd: ModelEdit
    let bodies: [ModelItem]
    let open: (String, String, Double, (WritableKeyPath<ModelEdit,Double>)?) -> Void
    private func number(_ label:String,_ key:WritableKeyPath<ModelEdit,Double>) -> some View {
        let value = cmd[keyPath:key]
        let angle = label.contains("°")
        return Button {
            open(label == "°" || label == "mm" ? cmd.op.label : label,angle ? "°" : "mm",value,key)
        } label: {
            Text(label+"  "+value.formatted(.number.grouping(.never).precision(.fractionLength(0...4))))
                .monospacedDigit().frame(minWidth:120,minHeight:32)
        }.buttonStyle(.bordered)
    }
    private var quantity: some View {
        Button("数量 \(cmd.copies)") { open("数量","",Double(cmd.copies),nil) }.buttonStyle(.bordered)
    }
    var body: some View {
        Text(cmd.op == .pushPull ? (cmd.amount < 0 ? "切除" : "拉伸") : cmd.op.label).bold()
        if [.move,.copy,.array].contains(cmd.op) {
            number("X",\.vector.x); number("Y",\.vector.y); number("Z",\.vector.z)
            if cmd.op == .array { quantity }
        } else if cmd.op == .circular {
            quantity
            number("间隔 °",\.amount)
            Button("整圆均布") { cmd.amount = (cmd.amount < 0 ? -360.0 : 360.0) / Double(cmd.copies) }
            Button("反向") { cmd.amount.negate() }
        } else if cmd.op.boolean {
            Text("目标 \(cmd.body)")
            Picker("工具",selection:$cmd.face) {
                ForEach(bodies.filter { $0.body != cmd.body }) { b in Text("实体 \(b.body)").tag(b.body) }
            }
            Toggle("保留工具",isOn:Binding(get:{cmd.copies != 0},set:{cmd.copies = $0 ? 1 : 0})).toggleStyle(.button)
            Text("合并旧历史为基体，可撤销").foregroundStyle(.secondary)
        } else if cmd.op == .through {
            Button(cmd.amount > 0 ? "向内" : "反向") { cmd.amount.negate() }
        } else if cmd.op != .mirror && cmd.op != .mirrorCopy {
            let angle = [.rotate,.revolve,.rotateEdge].contains(cmd.op)
            number(angle ? "°" : "mm",\.amount)
            Slider(value:Binding(get:{ min(angle ? 360 : 100,max(0.1,abs(cmd.amount))) },
                                 set:{ cmd.amount = cmd.amount < 0 ? -$0 : $0 }),
                   in:0.1...(angle ? 360 : 100),step:0.1).frame(width:145)
            if [.extrude,.join,.pushPull,.rotateEdge,.rotate].contains(cmd.op) { Button("反向") { cmd.amount.negate() } }
        }
        if cmd.op == .mirror || cmd.op == .mirrorCopy {
            Toggle("保留原件", isOn: Binding(get: { cmd.op == .mirrorCopy },
                set: { cmd.op = $0 ? .mirrorCopy : .mirror })).toggleStyle(.button)
        }
        if [.rotate, .circular, .mirror, .mirrorCopy].contains(cmd.op) {
            Text(cmd.op == .mirror || cmd.op == .mirrorCopy ? "平面法线" : "旋转轴")
            Picker("轴",selection:$cmd.axis) {
                ForEach(0..<3,id:\.self) { i in Text(["X","Y","Z"][i]).tag(Int32(i)) }
            }.pickerStyle(.segmented).frame(width:135)
            Text("经过点 (mm)")
            number("X",\.vector.x); number("Y",\.vector.y); number("Z",\.vector.z)
        }
    }
}
