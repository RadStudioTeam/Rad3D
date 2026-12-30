// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

/// Semantic glyphs for the domain tools. Every glyph is drawn on the same
/// 24 x 24 grid: line-only sketches, filled results/solids, one action mark.
/// Color and active styling come from the surrounding button.
enum ToolIcon: String {
    case extrude = "rad3d.icon.extrude"
    case pushPull = "rad3d.icon.pushPull"
    case project = "rad3d.icon.project"
    case shell = "rad3d.icon.shell"
    case offset = "rad3d.icon.offset"
    case fillet = "rad3d.icon.fillet"
    case chamfer = "rad3d.icon.chamfer"
    case sweep = "rad3d.icon.sweep"
    case constraint = "rad3d.icon.constraint"
    case arrayLinear = "rad3d.icon.arrayLinear"
    case arrayCircular = "rad3d.icon.arrayCircular"
    case offsetFace = "rad3d.icon.offsetFace"
}

struct ToolIconView: View {
    let icon: ToolIcon

    var body: some View {
        Canvas { context, size in
            let side = min(size.width, size.height)
            guard side > 0 else { return }
            context.translateBy(x: (size.width - side) / 2, y: (size.height - side) / 2)
            context.scaleBy(x: side / 24, y: side / 24)
            for mark in ToolIconMarks.marks(icon) {
                var layer = context
                layer.opacity = mark.opacity
                if mark.filled {
                    layer.fill(mark.path, with: .foreground)
                } else {
                    layer.stroke(mark.path, with: .foreground,
                                 style: StrokeStyle(lineWidth: mark.width,
                                                    lineCap: .round, lineJoin: .round))
                }
            }
        }
        .aspectRatio(1, contentMode: .fit)
        .accessibilityHidden(true)
    }
}

private struct ToolIconMark {
    let path: Path
    var filled = false
    var opacity: Double = 1
    var width: CGFloat = 1.8
}

private enum ToolIconMarks {
    private static func poly(_ points: [CGPoint], closed: Bool = false) -> Path {
        var path = Path()
        guard let first = points.first else { return path }
        path.move(to: first)
        for point in points.dropFirst() { path.addLine(to: point) }
        if closed { path.closeSubpath() }
        return path
    }

    private static func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> Path {
        Path(CGRect(x: x, y: y, width: w, height: h))
    }

    private static func circle(_ x: CGFloat, _ y: CGFloat, _ r: CGFloat) -> Path {
        Path(ellipseIn: CGRect(x: x - r, y: y - r, width: r * 2, height: r * 2))
    }

    /// Flat sketch profile at the lower left, a raised solid top and the lift
    /// arrow: extrude a face into a volume.
    private static func extrude() -> [ToolIconMark] {
        let top = rect(3.5, 4, 8, 7)
        let bottom = rect(3.5, 14, 8, 7)
        var shaft = Path()
        shaft.move(to: CGPoint(x: 17, y: 20.5))
        shaft.addLine(to: CGPoint(x: 17, y: 4.5))
        let head = poly([CGPoint(x: 13.5, y: 8), CGPoint(x: 17, y: 4.5),
                         CGPoint(x: 20.5, y: 8)])
        return [
            ToolIconMark(path: top, filled: true, opacity: 0.18),
            ToolIconMark(path: top),
            ToolIconMark(path: bottom),
            ToolIconMark(path: shaft, width: 2),
            ToolIconMark(path: head, width: 2)
        ]
    }

    /// A face plus normal arrow in both directions, distinct from the
    /// four-way translate glyph.
    private static func pushPull() -> [ToolIconMark] {
        let face = poly([CGPoint(x: 2.5, y: 14.5), CGPoint(x: 12, y: 18.5),
                         CGPoint(x: 21.5, y: 14.5), CGPoint(x: 12, y: 10.5)], closed: true)
        var shaft = Path()
        shaft.move(to: CGPoint(x: 12, y: 22))
        shaft.addLine(to: CGPoint(x: 12, y: 2))
        let top = poly([CGPoint(x: 8.7, y: 5.2), CGPoint(x: 12, y: 2),
                        CGPoint(x: 15.3, y: 5.2)])
        let bottom = poly([CGPoint(x: 8.7, y: 18.8), CGPoint(x: 12, y: 22),
                           CGPoint(x: 15.3, y: 18.8)])
        return [
            ToolIconMark(path: face, filled: true, opacity: 0.16),
            ToolIconMark(path: face),
            ToolIconMark(path: shaft, width: 2),
            ToolIconMark(path: top),
            ToolIconMark(path: bottom)
        ]
    }

    /// A solid face drops to a flat 2D outline on the sketch plane.
    private static func project() -> [ToolIconMark] {
        let top = poly([CGPoint(x: 4, y: 5), CGPoint(x: 12, y: 2),
                        CGPoint(x: 20, y: 5), CGPoint(x: 12, y: 8)], closed: true)
        let bottom = rect(4, 16, 16, 5)
        var shaft = Path()
        shaft.move(to: CGPoint(x: 12, y: 8.4))
        shaft.addLine(to: CGPoint(x: 12, y: 15))
        let head = poly([CGPoint(x: 9.5, y: 12.4), CGPoint(x: 12, y: 15),
                         CGPoint(x: 14.5, y: 12.4)])
        return [
            ToolIconMark(path: top, filled: true, opacity: 0.16),
            ToolIconMark(path: top),
            ToolIconMark(path: bottom, opacity: 0.55),
            ToolIconMark(path: shaft),
            ToolIconMark(path: head)
        ]
    }

    /// An open box with a visible inner wall: the wall thickness of shell.
    private static func shell() -> [ToolIconMark] {
        let outer = poly([CGPoint(x: 4, y: 8.5), CGPoint(x: 4, y: 21),
                          CGPoint(x: 20, y: 21), CGPoint(x: 20, y: 8.5)])
        let inner = poly([CGPoint(x: 8, y: 12), CGPoint(x: 8, y: 17),
                          CGPoint(x: 16, y: 17), CGPoint(x: 16, y: 12)])
        let rimL = poly([CGPoint(x: 4, y: 8.5), CGPoint(x: 8, y: 12)])
        let rimR = poly([CGPoint(x: 20, y: 8.5), CGPoint(x: 16, y: 12)])
        return [ToolIconMark(path: outer), ToolIconMark(path: inner),
                ToolIconMark(path: rimL), ToolIconMark(path: rimR)]
    }

    /// Original contour (light) and its outward parallel (solid) with an
    /// outward arrow: offset is not duplicate.
    private static func offset() -> [ToolIconMark] {
        var base = Path()
        base.move(to: CGPoint(x: 3, y: 18))
        base.addQuadCurve(to: CGPoint(x: 21, y: 18), control: CGPoint(x: 12, y: 9))
        var result = Path()
        result.move(to: CGPoint(x: 3, y: 13))
        result.addQuadCurve(to: CGPoint(x: 21, y: 13), control: CGPoint(x: 12, y: 4))
        var shaft = Path()
        shaft.move(to: CGPoint(x: 12, y: 13.4))
        shaft.addLine(to: CGPoint(x: 12, y: 8.8))
        let head = poly([CGPoint(x: 9.5, y: 11.2), CGPoint(x: 12, y: 8.6),
                         CGPoint(x: 14.5, y: 11.2)])
        return [ToolIconMark(path: base, opacity: 0.42), ToolIconMark(path: result),
                ToolIconMark(path: shaft), ToolIconMark(path: head)]
    }

    /// Right-angle corner replaced by a quarter arc; the original corner is
    /// kept as a light guide. The 3D fillet reuses this same glyph.
    private static func fillet() -> [ToolIconMark] {
        var corner = Path()
        corner.move(to: CGPoint(x: 4, y: 21))
        corner.addLine(to: CGPoint(x: 4, y: 12))
        corner.addQuadCurve(to: CGPoint(x: 12, y: 4), control: CGPoint(x: 4, y: 4))
        corner.addLine(to: CGPoint(x: 21, y: 4))
        let guide = poly([CGPoint(x: 4, y: 12), CGPoint(x: 4, y: 4),
                          CGPoint(x: 12, y: 4)])
        return [ToolIconMark(path: guide, opacity: 0.32, width: 1.4),
                ToolIconMark(path: corner)]
    }

    /// Same corner with a 45-degree bevel and a light guide back to the
    /// original square corner.
    private static func chamfer() -> [ToolIconMark] {
        let corner = poly([CGPoint(x: 4, y: 21), CGPoint(x: 4, y: 12),
                           CGPoint(x: 12, y: 4), CGPoint(x: 21, y: 4)])
        let guide = poly([CGPoint(x: 4, y: 12), CGPoint(x: 4, y: 4),
                          CGPoint(x: 12, y: 4)])
        return [ToolIconMark(path: guide, opacity: 0.32, width: 1.4),
                ToolIconMark(path: corner)]
    }

    /// Cross-section circle following a curved path with a direction arrow.
    private static func sweep() -> [ToolIconMark] {
        var path = Path()
        path.move(to: CGPoint(x: 8.1, y: 16.5))
        path.addCurve(to: CGPoint(x: 20, y: 5.5),
                      control1: CGPoint(x: 12.5, y: 17.5),
                      control2: CGPoint(x: 16.5, y: 13.5))
        let head = poly([CGPoint(x: 16.9, y: 7.1), CGPoint(x: 20, y: 5.5),
                         CGPoint(x: 18.4, y: 9.3)])
        return [ToolIconMark(path: circle(5.5, 16.5, 2.6)),
                ToolIconMark(path: path, width: 1.9),
                ToolIconMark(path: head)]
    }

    /// Two lines tied by a small lock: relation settings, not app settings.
    private static func constraint() -> [ToolIconMark] {
        let line1 = poly([CGPoint(x: 3.5, y: 4.7), CGPoint(x: 11.5, y: 4.7)])
        let line2 = poly([CGPoint(x: 3.5, y: 8.3), CGPoint(x: 11.5, y: 8.3)])
        let body = rect(12.7, 13.4, 8.3, 7.4)
        var shackle = Path()
        shackle.move(to: CGPoint(x: 13.85, y: 13.4))
        shackle.addLine(to: CGPoint(x: 13.85, y: 11.2))
        shackle.addCurve(to: CGPoint(x: 19.85, y: 11.2),
                         control1: CGPoint(x: 13.85, y: 7.2),
                         control2: CGPoint(x: 19.85, y: 7.2))
        shackle.addLine(to: CGPoint(x: 19.85, y: 13.4))
        return [ToolIconMark(path: line1), ToolIconMark(path: line2),
                ToolIconMark(path: body, filled: true, opacity: 0.16),
                ToolIconMark(path: body), ToolIconMark(path: shackle),
                ToolIconMark(path: circle(16.85, 17.1, 0.7), filled: true)]
    }

    /// Three repeated outlines marching along an axis.
    private static func arrayLinear() -> [ToolIconMark] {
        var marks = [ToolIconMark]()
        for x: CGFloat in [3.5, 9.5, 15.5] {
            marks.append(ToolIconMark(path: rect(x, 15, 4.5, 4.5)))
        }
        var shaft = Path()
        shaft.move(to: CGPoint(x: 3.5, y: 8.5))
        shaft.addLine(to: CGPoint(x: 20.5, y: 8.5))
        let head = poly([CGPoint(x: 17.2, y: 5.8), CGPoint(x: 20.5, y: 8.5),
                         CGPoint(x: 17.2, y: 11.2)])
        marks.append(ToolIconMark(path: shaft, width: 2))
        marks.append(ToolIconMark(path: head, width: 2))
        return marks
    }

    /// The same repeated elements distributed on a ring around a centre.
    private static func arrayCircular() -> [ToolIconMark] {
        let ring = circle(12, 12, 7.2)
        let dots = [CGPoint(x: 12, y: 4.8), CGPoint(x: 18.2, y: 15.6),
                    CGPoint(x: 5.8, y: 15.6)]
        var marks = [ToolIconMark(path: ring, opacity: 0.42, width: 1.5)]
        for dot in dots {
            marks.append(ToolIconMark(path: circle(dot.x, dot.y, 1.85), filled: true))
        }
        marks.append(ToolIconMark(path: circle(12, 12, 2.1), opacity: 0.85, width: 1.1))
        return marks
    }

    /// Two parallel faces with a normal arrow: offset a solid face.
    private static func offsetFace() -> [ToolIconMark] {
        let upper = poly([CGPoint(x: 3, y: 6), CGPoint(x: 13, y: 6),
                          CGPoint(x: 18, y: 10), CGPoint(x: 8, y: 10)], closed: true)
        let lower = poly([CGPoint(x: 3, y: 12), CGPoint(x: 13, y: 12),
                          CGPoint(x: 18, y: 16), CGPoint(x: 8, y: 16)], closed: true)
        var shaft = Path()
        shaft.move(to: CGPoint(x: 19.2, y: 17.3))
        shaft.addLine(to: CGPoint(x: 19.2, y: 7.2))
        let head = poly([CGPoint(x: 16.6, y: 9.8), CGPoint(x: 19.2, y: 7.2),
                         CGPoint(x: 21.8, y: 9.8)])
        return [ToolIconMark(path: upper, filled: true, opacity: 0.28),
                ToolIconMark(path: upper), ToolIconMark(path: lower),
                ToolIconMark(path: shaft), ToolIconMark(path: head)]
    }

    static func marks(_ icon: ToolIcon) -> [ToolIconMark] {
        switch icon {
        case .extrude: return extrude()
        case .pushPull: return pushPull()
        case .project: return project()
        case .shell: return shell()
        case .offset: return offset()
        case .fillet: return fillet()
        case .chamfer: return chamfer()
        case .sweep: return sweep()
        case .constraint: return constraint()
        case .arrayLinear: return arrayLinear()
        case .arrayCircular: return arrayCircular()
        case .offsetFace: return offsetFace()
        }
    }
}
