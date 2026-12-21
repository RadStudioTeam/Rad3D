import SwiftUI
import simd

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

    private func project(_ world: SIMD3<Double>, viewport: CGSize) -> CGPoint {
        let p = (world - mesh.center) / mesh.radius
        let a = Double(camera.yaw), b = Double(camera.tilt)
        let xy = SIMD2(cos(a) * p.x - sin(a) * p.y, sin(a) * p.x + cos(a) * p.y)
        let viewY = cos(b) * xy.y - sin(b) * p.z
        let fit = 0.415 * Double(min(viewport.width, viewport.height)) * Double(camera.scale)
        return CGPoint(x: viewport.width / 2 + camera.offset.width + CGFloat(xy.x * fit),
                       y: viewport.height / 2 + camera.offset.height - CGFloat(viewY * fit))
    }

    var body: some View {
        GeometryReader { geometry in
            Canvas { context, size in
                for sketch in sketches where sketch.visible {
                    for profile in sketch.profiles {
                        var samples: [SketchUV] = []
                        if profile.isCircle {
                            samples = (0...36).map { i in
                                let angle = Double(i) / 36 * 2 * .pi
                                return SketchUV(u: profile.start.u + profile.radius * cos(angle),
                                                v: profile.start.v + profile.radius * sin(angle))
                            }
                        } else {
                            samples = [profile.start]
                            var polyline: [SketchUV] = [profile.start]
                            for edge in profile.chain.indices {
                                polyline.append(contentsOf: profile.isStraight(edge)
                                    ? [profile.to(edge)]
                                    : Array(profile.arcSamples(edge: edge, steps: 24).dropFirst()))
                            }
                            samples = polyline
                        }
                        guard samples.count > 1 else { continue }
                        var path = Path()
                        let points = samples.map { project(sketch.plane.world($0), viewport: size) }
                        path.move(to: points[0])
                        for point in points.dropFirst() { path.addLine(to: point) }
                        if profile.closed { path.closeSubpath() }
                        context.stroke(path,
                                       with: .color(Color(red: 0.38, green: 0.79, blue: 1.0).opacity(0.78)),
                                       style: StrokeStyle(lineWidth: 1.7, lineCap: .round, lineJoin: .round))
                    }
                }
            }
            .allowsHitTesting(false)
        }
    }
}
