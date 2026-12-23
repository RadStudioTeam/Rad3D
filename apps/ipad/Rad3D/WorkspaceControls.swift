import SwiftUI
import simd

struct SketchInspector: View {
    let draft: Draft
    let edge: EdgeMeasurements
    let open: (MeasureField,Bool,CGPoint) -> Void
    @State private var point: MeasureField?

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
    func markers(_ size: CGSize) -> some View {
        Canvas { ctx,_ in
            if edge.arc, let c = edge.center {
                let center = project(c,size)
                var rays = Path()
                for endpoint in [edge.a,edge.b] {
                    let p = project(endpoint,size)
                    let d = max(1,hypot(p.x-center.x,p.y-center.y))
                    rays.move(to:center)
                    rays.addLine(to:CGPoint(x:p.x+32*(p.x-center.x)/d,y:p.y+32*(p.y-center.y)/d))
                }
                let r = edge.radius*min(size.width,size.height)/120*draft.scale+32
                var ring = Path()
                let start = atan2(edge.a.v-c.v,edge.a.u-c.u)
                for i in 0...96 {
                    let t = draft.rotation-start-edge.sweep*Double(i)/96
                    let p = CGPoint(x:center.x+r*cos(t),y:center.y+r*sin(t))
                    if i == 0 { ring.move(to:p) } else { ring.addLine(to:p) }
                }
                ctx.stroke(rays,with:.color(.white.opacity(0.65)),style:StrokeStyle(lineWidth:1,dash:[4,3]))
                ctx.stroke(ring,with:.color(.white.opacity(0.85)),lineWidth:1)
            }
            for f in edge.fields {
                let line = guide(f,size)
                var path = Path()
                path.move(to:line.0)
                path.addLine(to:line.1)
                path.addLine(to:location(f,size))
                ctx.stroke(path,with:.color(.white.opacity(0.72)),lineWidth:1)
            }
            for field in edge.points {
                let p = project(edge.point(field),size)
                let dot = Path(ellipseIn:CGRect(x:p.x-4,y:p.y-4,width:8,height:8))
                ctx.fill(dot,with:.color(field == .middle ? .purple : field == .center ? .orange : .blue))
                ctx.stroke(dot,with:.color(.white),lineWidth:1)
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

    // Keep each target off the handles and previously placed dimensions.
    func location(_ field: MeasureField,_ size: CGSize) -> CGPoint {
        let handles = edge.points.map { project(edge.point($0),size) }
        var used = handles.map { CGRect(x:$0.x-15,y:$0.y-16,width:30,height:50) }
        for f in edge.fields {
            let base = guide(f,size).1
            var candidate = base
            for delta in [0,-42,42,-84,84,-126,126,-168,168] {
                let inset = min(size.width/2,135)
                candidate = CGPoint(x:min(size.width-inset,max(inset,base.x)),
                                    y:min(size.height-45,max(45,base.y+CGFloat(delta))))
                let box = CGRect(x:candidate.x-62,y:candidate.y-19,width:124,height:38)
                if !used.contains(where:{ $0.intersects(box) }) {
                    used.append(box)
                    break
                }
            }
            if f == field { return candidate }
        }
        return project(edge.point(field),size)
    }

    func keypad(_ anchor: CGPoint,_ size: CGSize) -> CGPoint {
        DimensionPad.position(anchor,in:size)
    }

    private func label(_ f: MeasureField) -> String {
        let prefix = f == .radius ? "R " : f == .arcLength ? "弧长 " : f == .direction ? "∠ " : ""
        return prefix+text(edge.value(f))+(f.degrees ? "°" : " mm")
    }

    var body: some View {
        GeometryReader { geo in
            let size = geo.size
            markers(size)
            ForEach(edge.fields,id:\.self) { f in
                let anchor = location(f,size)
                Button { open(f,false,anchor) } label: {
                    Text(label(f)).font(.system(size:15,weight:.medium).monospacedDigit())
                        .lineLimit(1).minimumScaleFactor(0.7).padding(.horizontal,5).padding(.vertical,3)
                        .background(Color(white:0.085),in:RoundedRectangle(cornerRadius:5))
                        .frame(width:124,height:38).contentShape(Rectangle())
                }.buttonStyle(.plain).foregroundStyle(.white).position(anchor)
            }
            ForEach(edge.points,id:\.self) { f in
                let p = project(edge.point(f),size)
                Button(f.rawValue) { point = point == f ? nil : f }
                    .font(.caption2.bold()).buttonStyle(.plain).foregroundStyle(.white)
                    .padding(4).background(Color.black.opacity(0.45),in:Capsule())
                    .position(x:p.x,y:p.y+24)
            }
            if let point {
                let p = project(edge.point(point),size)
                let anchor = CGPoint(x:min(size.width-110,max(110,p.x)),y:p.y>95 ? p.y-43 : p.y+60)
                HStack(spacing:8) {
                    ForEach([false,true],id:\.self) { y in
                        Button((y ? "Y " : "X ")+text(edge.value(point,y:y))) { open(point,y,anchor) }
                            .frame(minHeight:36)
                    }
                }.font(.callout.monospacedDigit()).buttonStyle(.plain).padding(.horizontal,8)
                    .background(.ultraThickMaterial,in:RoundedRectangle(cornerRadius:8)).position(anchor)
            }
        }
    }
}

struct DimensionPad: View {
    nonisolated static func position(_ anchor:CGPoint, in size:CGSize, railInset:CGFloat = 108) -> CGPoint {
        let x = min(size.width,max(0,anchor.x)), y = min(size.height,max(0,anchor.y))
        let candidates = [CGPoint(x:x,y:y+174),CGPoint(x:x,y:y-174),
                          CGPoint(x:x+213,y:y),CGPoint(x:x-213,y:y)]
        let w = min(156+railInset,size.width/2), h = min(154,size.height/2)
        let origin = candidates.first { $0.y >= h && $0.y <= size.height-h && $0.x >= w && $0.x <= size.width-w }
            ?? (y < size.height/2 ? candidates[0] : candidates[1])
        return CGPoint(x:min(size.width-w,max(w,origin.x)),y:min(size.height-h,max(h,origin.y)))
    }

    let title: String
    let unit: String
    @Binding var text: String
    let error: String?
    let cancel: () -> Void
    let accept: () -> Void
    @State private var fresh = true
    @State private var operand: Double?
    @State private var op = ""
    @State private var accumulator = ""
    private func enter(_ key: String) {
        if ["+","−","×","÷"].contains(key) {
            if operand != nil && !fresh { finish() }
            guard let value = Double(text), value.isFinite else { return }
            operand = value; op = key; accumulator = text+key
            fresh = true
            return
        }
        if op != "" && fresh { text = "" }
        var next = fresh ? "" : text
        switch key {
        case "⌫": next = String(text.dropLast())
        case "±": next = text.hasPrefix("-") ? String(text.dropFirst()) : "-"+text
        case "C": next = ""; op = ""; operand = nil; accumulator = ""
        case ".": if !next.contains(".") { next += next.isEmpty ? "0." : "." }
        default: if next.count < 14 { next += key }
        }
        fresh = false; text = next
    }
    private func finish() {
        if let a = operand, let b = Double(text), !fresh {
            if op == "÷" && b == 0 { text = ""; fresh = true; return }
            let v = op == "+" ? a+b : op == "−" ? a-b : op == "×" ? a*b : a/b
            guard v.isFinite else { text = ""; fresh = true; return }
            text = String(v); op = ""; accumulator = ""; operand = nil; fresh = true
        } else if operand == nil { accept() }
    }
    var body: some View {
        VStack(spacing:6) {
            HStack {
                Text(title).font(.caption.bold())
                Spacer()
                Text(accumulator+(fresh && operand != nil ? "" : text)).monospacedDigit().lineLimit(1).minimumScaleFactor(0.55)
                    .background(fresh ? Color.blue.opacity(0.45) : .clear)
                Text(unit).font(.caption)
                Button(action:cancel) { Image(systemName:"xmark.circle.fill").frame(width:30,height:34) }
            }
            if let error { Text(error).font(.caption).foregroundStyle(.orange).lineLimit(2) }
            let keys = ["7","8","9","÷","⌫","4","5","6","×","C","1","2","3","−","±","0",".","+","OK"]
            Grid(horizontalSpacing:5,verticalSpacing:5) {
                ForEach(0..<4,id:\.self) { row in
                    GridRow {
                        ForEach(0..<(row == 3 ? 4 : 5),id:\.self) { col in
                            let key = keys[row*5+col]
                            Button {
                                if key == "OK" { finish() } else { enter(key) }
                            } label: {
                                Text(key == "OK" ? (operand == nil ? "✓" : "=") : key)
                                    .frame(maxWidth:.infinity,minHeight:44).contentShape(Rectangle())
                            }
                                .background(key == "OK" ? Color.blue : Color.white.opacity(0.09),in:RoundedRectangle(cornerRadius:8))
                                .gridCellColumns(key == "OK" ? 2 : 1)
                        }
                    }
                }
            }.font(.title3.weight(.medium))
        }.buttonStyle(.plain).padding(10).frame(width:296)
            .background(Color(white:0.14),in:RoundedRectangle(cornerRadius:16))
            .overlay(RoundedRectangle(cornerRadius:16).stroke(.white.opacity(0.22))).shadow(radius:12)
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
                    Image(systemName: systemImage)
                        .font(.system(size: 17, weight: .semibold))
                        .frame(height: 19)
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

struct RailPanel<Content: View>: View {
    @ViewBuilder let content: () -> Content
    var body: some View {
        VStack(spacing: 3, content: content)
            .padding(5)
            .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 15, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 15, style: .continuous)
                .stroke(.white.opacity(0.17), lineWidth: 0.8))
            .shadow(color: .black.opacity(0.24), radius: 12, y: 5)
    }
}

struct ConstraintRailButton: View {
    let kind: SketchConstraintKind
    let enabled: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Text(kind.symbol)
                    .font(.system(size: 16, weight: .bold))
                    .frame(width: 22)
                Text(kind.label)
                    .font(.system(size: 11, weight: .semibold))
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 7)
            .frame(width: 70, height: 27)
            .foregroundStyle(enabled ? Color.primary : Color.secondary.opacity(0.5))
            .background(Color.white.opacity(enabled ? 0.07 : 0.025),
                        in: RoundedRectangle(cornerRadius: 7, style: .continuous))
        }
        .buttonStyle(.plain)
        .disabled(!enabled)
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

struct ViewCube: View {
    let camera: Camera
    let onSelect: (Direction) -> Void

    private let cubeFaces: [CubeFace] = [
        .init(direction: .right, normal: [1, 0, 0], vertices: [[1, -1, -1], [1, -1, 1], [1, 1, 1], [1, 1, -1]], label: "右"),
        .init(direction: .left, normal: [-1, 0, 0], vertices: [[-1, -1, -1], [-1, 1, -1], [-1, 1, 1], [-1, -1, 1]], label: "左"),
        .init(direction: .front, normal: [0, -1, 0], vertices: [[-1, -1, -1], [-1, -1, 1], [1, -1, 1], [1, -1, -1]], label: "前"),
        .init(direction: .back, normal: [0, 1, 0], vertices: [[-1, 1, -1], [1, 1, -1], [1, 1, 1], [-1, 1, 1]], label: "后"),
        .init(direction: .top, normal: [0, 0, 1], vertices: [[-1, -1, 1], [1, -1, 1], [1, 1, 1], [-1, 1, 1]], label: "顶"),
        .init(direction: .bottom, normal: [0, 0, -1], vertices: [[-1, -1, -1], [-1, 1, -1], [1, 1, -1], [1, -1, -1]], label: "底")
    ]

    private func rotate(_ p: SIMD3<Float>) -> SIMD3<Float> {
        let a = camera.yaw, b = camera.tilt
        let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
        return SIMD3(xy.x, cos(b) * xy.y - sin(b) * p.z, sin(b) * xy.y + cos(b) * p.z)
    }

    private func project(_ p: SIMD3<Float>, in size: CGSize) -> CGPoint {
        let view = rotate(p)
        let extent = min(size.width, size.height)
        return CGPoint(x: size.width / 2 + CGFloat(view.x) * extent * 0.33,
                       y: size.height / 2 - CGFloat(view.y) * extent * 0.33)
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
            return ProjectedFace(direction: face.direction, label: face.label, points: points,
                                 center: center, depth: normal.z, shade: 0.22 + Double(normal.z) * 0.20)
        }.sorted { $0.depth < $1.depth }
    }

    var body: some View {
        GeometryReader { geometry in
            let faces = visibleFaces(in: geometry.size)
            ZStack {
                Canvas { context, _ in
                    for face in faces {
                        var path = Path()
                        path.addLines(face.points)
                        path.closeSubpath()
                        context.fill(path, with: .color(Color(red: face.shade,
                                                              green: face.shade + 0.09,
                                                              blue: face.shade + 0.18)))
                        context.stroke(path, with: .color(.white.opacity(0.35)), lineWidth: 0.8)
                        context.draw(Text(face.label).font(.system(size: 11, weight: .bold)).foregroundColor(.white),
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
                    .accessibilityLabel(face.direction.rawValue)
                    .accessibilityHint("切换到\(face.direction.rawValue)")
                }
            }
        }
        .frame(width: 72, height: 72)
        .accessibilityElement(children: .contain)
        .accessibilityLabel("视角立方体")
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

    private func project(_ world: SIMD3<Double>, viewport: CGSize) -> CGPoint {
        camera.project(world, mesh: mesh, viewport: viewport)
    }

    var body: some View {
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
                        context.fill(path, with: .color(active ? Color.blue.opacity(0.38) : Color.white.opacity(0.075)))
                        context.stroke(path, with: .color(active ? Color.cyan : Color.white.opacity(0.50)),
                                       style: StrokeStyle(lineWidth: active ? 2.8 : 1.3))
                        // Put the label near a free corner so the three
                        // origin-anchored plane labels do not overlap.
                        let corner = corners[2] * 0.92
                        context.draw(Text(label).font(.system(size: active ? 15 : 12, weight: .semibold))
                            .foregroundColor(active ? Color.cyan : Color.white.opacity(0.85)),
                                     at: project(corner, viewport: size))
                    }
                }
                if showAxes {
                    var axes: [(SIMD3<Double>, Color, String)] = [
                        (SIMD3(0,0,axisLength), Color(red: 0.32, green: 0.58, blue: 1.0), "Z")
                    ]
                    if showHorizontalAxes {
                        axes += [(SIMD3(axisLength,0,0), Color(red: 0.86, green: 0.37, blue: 0.32), "X"),
                                 (SIMD3(0,axisLength,0), Color(red: 0.26, green: 0.65, blue: 0.45), "Y")]
                    }
                    for (end, color, _) in axes {
                        var path = Path()
                        let a = project(.zero, viewport: size)
                        let b = project(end, viewport: size)
                        path.move(to: a); path.addLine(to: b)
                        context.stroke(path, with: .color(color.opacity(0.95)),
                                       style: StrokeStyle(lineWidth: 2.0, lineCap: .round))
                    }
                }
                for sketch in sketches where sketch.visible {
                    var area = Path()
                    for (pi, profile) in sketch.profiles.enumerated() {
                        let parent = sketch.parents.flatMap { $0.indices.contains(pi) ? $0[pi] : nil }
                        let primary = sketch.id == selectedSketchID && selectedProfile != nil &&
                            (pi == selectedProfile || parent == selectedProfile)
                        let loftIndex = pairPicks.firstIndex {
                            $0.sketchID == sketch.id && $0.profile == pi
                        }
                        let selected = primary || loftIndex != nil
                        let fit = 0.415 * Double(min(size.width, size.height)) * Double(camera.scale)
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
                                let arrow = Text("➤").font(.title2.bold()).foregroundColor(.orange)
                                context.drawLayer { layer in
                                    layer.translateBy(x:points[0].x,y:points[0].y)
                                    layer.rotate(by:.radians(Double(angle)))
                                    layer.draw(arrow,at:.zero,anchor:.leading)
                                }
                            }
                        } else if profile.closed {
                            if selected { area.addPath(path) }
                            else { context.fill(path,with:.color(Color(red:0.38,green:0.79,blue:1).opacity(0.11))) }
                        }
                        context.stroke(path,
                                       with: .color(selected ? Color.blue : Color(red: 0.38, green: 0.79, blue: 1.0).opacity(0.78)),
                                       style: StrokeStyle(lineWidth: selected ? 3.0 : 1.7, lineCap: .round, lineJoin: .round))
                    }
                    context.fill(area,with:.color(.orange.opacity(0.28)),style:FillStyle(eoFill:true))
                }
                for (order, pick) in pairPicks.enumerated() {
                    let point = project(pick.anchor, viewport: size)
                    let rect = CGRect(x: point.x - 14, y: point.y - 14, width: 28, height: 28)
                    context.fill(Path(ellipseIn: rect),
                                 with: .color(order == 0
                                    ? Color(red: 0.13, green: 0.45, blue: 1.0)
                                    : Color(red: 0.95, green: 0.52, blue: 0.10)))
                    context.stroke(Path(ellipseIn: rect), with: .color(.white), lineWidth: 2)
                    context.draw(Text("\(order + 1)").font(.system(size: 15, weight: .bold))
                        .foregroundColor(.white), at: point)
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
                    let blue = Color(red: 0.17, green: 0.43, blue: 1)
                    var arrow = Path()
                    arrow.move(to: point(-17))
                    arrow.addLine(to: point(17))
                    for side in [-1.0, 1.0] {
                        arrow.move(to: point(8 * side, -9))
                        arrow.addLine(to: point(17 * side))
                        arrow.addLine(to: point(8 * side, 9))
                    }
                    context.stroke(arrow, with: .color(.white.opacity(0.88)),
                                   style: StrokeStyle(lineWidth: 8, lineCap: .round, lineJoin: .round))
                    context.stroke(arrow, with: .color(blue),
                                   style: StrokeStyle(lineWidth: 5, lineCap: .round, lineJoin: .round))

                }
            }
            .allowsHitTesting(false)
        }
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
    @State private var keypad: CGPoint?
    @State private var original = 0.0
    @State private var text = ""

    private var badge: CGPoint {
        let y = anchor.y > 88 ? anchor.y - 58 : anchor.y + 58
        return CGPoint(x: max(110, min(size.width - 110, anchor.x)),
                       y: max(30, min(size.height - 30, y)))
    }

    private func open() {
        original = amount
        text = amount.formatted(.number.locale(Locale(identifier: "en_US_POSIX")).grouping(.never).precision(.fractionLength(0...6)))
        let above = badge.y >= 310
        let below = size.height - badge.y >= 310
        let y = above ? badge.y - 162 : badge.y + 162
        let x = above || below ? badge.x : (anchor.x < size.width / 2 ? anchor.x + 190 : anchor.x - 190)
        keypad = CGPoint(x: max(152, min(size.width - 152, x)),
                         y: max(148, min(size.height - 148, y)))
    }

    var body: some View {
        if let keypad {
            DimensionPad(title: removing ? "切除" : "拉伸", unit: "mm", text: Binding(
                get: { text }, set: { input in
                    text = input
                    if let value = Double(input), value.isFinite { change(value) }
                }), error: Double(text).map({ $0.isFinite && $0 != 0 }) == true ? error : "请输入非零距离",
                cancel: { change(original); self.keypad = nil },
                accept: {
                    guard let value = Double(text), value.isFinite, value != 0 else { return }
                    change(value)
                    accept()
                })
                .position(keypad)
        } else {
            HStack(spacing: 4) {
                Button(action: cancel) {
                    Image(systemName: "xmark").frame(width: 40, height: 40)
                        .background(.regularMaterial, in: Circle())
                }.accessibilityLabel("取消")
                Button(action: open) {
                    Text((removing ? "切除 " : "拉伸 ") + amount.formatted(.number.precision(.fractionLength(0...4))) + " mm")
                        .font(.system(size: 14, weight: .semibold)).monospacedDigit()
                        .lineLimit(1).minimumScaleFactor(0.65).foregroundStyle(.black)
                        .padding(.horizontal, 8).frame(maxWidth: 126, minHeight: 40)
                        .background(.white, in: RoundedRectangle(cornerRadius: 10))
                        .overlay(RoundedRectangle(cornerRadius: 10).stroke(removing ? Color.orange : Color.blue, lineWidth: 2))
                }
                Button(action: accept) {
                    Image(systemName: "checkmark").foregroundStyle(.white).frame(width: 40, height: 40)
                        .background(amount == 0 ? Color.gray : Color.blue, in: Circle())
                }.disabled(amount == 0).accessibilityLabel("确认")
            }
            .buttonStyle(.plain).position(badge)
            #if targetEnvironment(simulator)
            .onAppear {
                if ProcessInfo.processInfo.arguments.contains("--show-extrude-keypad") { open() }
            }
            #endif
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
            .foregroundStyle(active ? Color.white : Color.primary)
            .frame(width:34,height:34)
            .background(active ? AnyShapeStyle(Color.blue) : AnyShapeStyle(.regularMaterial),in:RoundedRectangle(cornerRadius:10))
            .overlay(RoundedRectangle(cornerRadius:10).stroke(active ? Color.blue : Color.secondary.opacity(0.3)))
            .shadow(color:.black.opacity(0.12),radius:2,y:1)
            .frame(width:44,height:44).contentShape(Rectangle()).accessibilityLabel(title)
    }

    @ViewBuilder private var patternOptions: some View {
        if input.tool == .linearPattern {
            Menu {
                Button("方向 1") { input.selectDirection(false) }
                Button(input.count2 == 1 ? "添加方向 2" : "方向 2") { input.selectDirection(true) }
                if input.count2 > 1 {
                    Button("移除方向 2") {
                        input.selectDirection(false)
                        input.count2 = 1
                        input.total2 = false
                    }
                }
            } label: { icon(input.editingSecond ? "2.circle" : "1.circle","编辑阵列方向") }
        }
        Menu {
            Button(input.tool == .linearPattern ? "间距" : "间隔角") { input.setTotal(false) }
            Button(input.tool == .linearPattern ? "总位移" : "总角度") { input.setTotal(true) }
            if input.tool == .circularPattern {
                Button("均布一周") {
                    input.total = true
                    input.value = (Double(input.value) ?? 0) < 0 ? "-360" : "360"
                }
            }
        } label: { icon(input.total ? "arrow.left.and.right" : "arrow.right","阵列定义",input.total) }
        if let pattern = input.pattern {
            Menu {
                Button("解除阵列 #\(pattern.id) 关联",role:.destructive,action:detach)
            } label: { icon("link","关联阵列",true) }
        } else {
            Button { input.linked.toggle() } label: { icon("link","关联原件",input.linked) }
        }
    }

    @ViewBuilder private var options: some View {
        switch input.tool {
        case .offset:
            Menu {
                Picker("偏移范围",selection:Binding(get:{ input.singleEdge },set:{ input.setSingle($0,draft:draft) })) {
                    Label("整链",systemImage:"link").tag(false)
                    Label("单边",systemImage:"line.diagonal").tag(true)
                }
            } label: { icon(input.singleEdge ? "line.diagonal" : "link","偏移范围") }
            .disabled(ProfileEdit.singleTarget(draft) == nil)
        case .translate,.rotate:
            Button { input.copyOriginal.toggle() } label: { icon("plus.square.on.square","复制",input.copyOriginal) }
        case .linearPattern,.circularPattern: patternOptions
        default: EmptyView()
        }
    }

    private enum Field: String { case u = "U", v = "V", distance = "偏移", angle = "角度", count = "数量" }
    @State private var field: Field?
    @State private var buffer = ""
    private func chip(_ item:Field, _ value:String) -> some View {
        Button {
            buffer = value
            field = item
        } label: {
            let number = Double(value)?.formatted(.number.grouping(.never).precision(.fractionLength(0...4))) ?? "—"
            Text(item.rawValue+" "+number+(item == .angle ? "°" : item == .count ? "" : " mm"))
                .monospacedDigit().lineLimit(1).minimumScaleFactor(0.6)
                .padding(.horizontal,8).frame(minHeight:38)
                .background(.regularMaterial,in:RoundedRectangle(cornerRadius:9))
                .overlay(RoundedRectangle(cornerRadius:9).stroke(Color.blue,lineWidth:2))
        }.buttonStyle(.plain)
    }

    private func confirm(_ item:Field) {
        guard let n = Double(buffer), n.isFinite else { return }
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

    private var invalid: String? {
        guard let n = Double(buffer), n.isFinite else { return "请输入有效数值" }
        if field == .count && (!(2...100).contains(n) || n.rounded() != n) { return "数量须为 2 至 100 的整数" }
        return nil
    }

    private var actions: some View {
        HStack(spacing:0) {
            options
            Button(action:cancel) { icon("xmark","取消") }
            Button(action:apply) { icon("checkmark","应用",ready) }.disabled(!ready)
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
                DimensionPad(title:field.rawValue,unit:field == .count ? "" : field == .angle ? "°" : "mm",
                             text:$buffer,error:invalid,cancel:{ self.field = nil },accept:{ confirm(field) })
                    .position(DimensionPad.position(knob,in:size))
            } else {
                controls
                    .onGeometryChange(for:CGSize.self) { $0.size } action: { extent = $0 }
                    .position(Self.position(knob,in:size,extent:extent,gap:gap))
            }
        }.onChange(of:input) { _ in field = nil }
    }
}

struct ToolRailItem: View {
    let title:String
    let systemImage:String
    var active = false
    var more = false

    var body: some View {
        HStack(spacing:6) {
            Image(systemName:systemImage)
                .font(.system(size:18,weight:.medium))
                .frame(width:36,height:36)
                .foregroundStyle(active ? Color.white : Color.primary)
                .background(active ? Color.accentColor : Color.secondary.opacity(0.10),in:RoundedRectangle(cornerRadius:9))
                .overlay(alignment:.bottomTrailing) {
                    if more {
                        Path { path in
                            path.move(to:CGPoint(x:0,y:7))
                            path.addLine(to:CGPoint(x:7,y:0))
                            path.addLine(to:CGPoint(x:7,y:7))
                            path.closeSubpath()
                        }.fill(.secondary).frame(width:7,height:7).padding(3)
                    }
                }
            Text(title).font(.system(size:13,weight:.medium)).lineLimit(1)
            Spacer(minLength:0)
        }.frame(width:76,height:44).contentShape(Rectangle())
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
