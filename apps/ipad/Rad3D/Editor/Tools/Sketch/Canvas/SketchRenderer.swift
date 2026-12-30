// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import UIKit
import simd

/// Stateless path generation and grid drawing. No draft bindings, input,
/// pending commands or session references reach this renderer.
struct SketchRenderer {
    let projection: SketchProjection
    private var scale: CGFloat { projection.scale }
    private func screen(_ p: SketchUV) -> CGPoint { projection.base(p.point) }

    // Bound the screen-space sagitta from the second differences of a
    // coarse pass. Picking and rendering use the same refinement.
    func displaySamples(_ profile: SketchProfile, _ edge: Int) -> [SketchUV] {
        let coarse = profile.splineSamples(edge: edge, steps: 24)
        guard coarse.count > 2 else { return coarse }
        var bend = 0.0
        for i in 1..<(coarse.count-1) {
            let diff = coarse[i-1].simd - 2.0 * coarse[i].simd + coarse[i+1].simd
            bend = max(bend, simd_length(diff))
        }
        let factor = sqrt(bend * Double(scale) / (8 * 0.15))
        guard factor > 1 else { return coarse }
        let base = profile.splineMode(edge: edge) == .control ? coarse.count-1 : 24
        let steps = Int(min(256, ceil(Double(base) * factor)))
        return steps > base ? profile.splineSamples(edge: edge, steps: steps) : coarse
    }

    func appendEdge(_ profile: SketchProfile, _ index: Int, to path: UIBezierPath) {
        if profile.isSpline(index) {
            let points = profile.splineFullPoints(index)
            if let arms = profile.chain[index].splineHandles, arms.count == 2*points.count {
                for i in 1..<points.count {
                    path.addCurve(to: screen(points[i]), controlPoint1: screen(arms[2*i-1]),
                                  controlPoint2: screen(arms[2*i]))
                }
            } else {
                for point in displaySamples(profile, index).dropFirst() {
                    path.addLine(to: screen(point))
                }
            }
        } else if let arc = profile.arcGeometry(edge: index) {
            path.addArc(withCenter: screen(arc.center), radius: CGFloat(arc.radius) * scale,
                        startAngle: -arc.start, endAngle: -(arc.start + arc.sweep), clockwise: arc.sweep < 0)
        } else { path.addLine(to: screen(profile.to(index))) }
    }

    func profilePath(_ profile: SketchProfile) -> UIBezierPath {
        let path = UIBezierPath()
        if let ellipse = profile.ellipse {
            let center = screen(profile.start)
            let x = CGFloat(ellipse.x)*scale, y = CGFloat(ellipse.y)*scale
            let oval = UIBezierPath(ovalIn:CGRect(x:-x,y:-y,width:2*x,height:2*y))
            oval.apply(CGAffineTransform(translationX:center.x,y:center.y).rotated(by:-ellipse.angle))
            return oval
        }
        if profile.isCircle {
            path.addArc(withCenter: screen(profile.start), radius: CGFloat(profile.radius) * scale,
                        startAngle: 0, endAngle: 2 * .pi, clockwise: true)
            return path
        }
        guard !profile.chain.isEmpty else { return path }
        path.move(to: screen(profile.start))
        for edge in profile.chain.indices { appendEdge(profile, edge, to: path) }
        if profile.closed { path.close() }
        return path
    }

    func drawGridAndAxes(in ctx: CGContext, showGrid: Bool) {
        let o = projection.base(.zero)
        let area = ctx.boundingBoxOfClipPath

        let spacing = Draft.gridInterval(scale) * scale
        if showGrid {
            ctx.setLineWidth(SketchStyle.Surface.gridWidth)
            ctx.setStrokeColor(SketchStyle.Surface.grid.cgColor)
            for x in stride(from: area.minX + (o.x - area.minX).truncatingRemainder(dividingBy: spacing),
                            to: area.maxX, by: spacing) {
                ctx.move(to: CGPoint(x: x, y: area.minY)); ctx.addLine(to: CGPoint(x: x, y: area.maxY))
            }
            for y in stride(from: area.minY + (o.y - area.minY).truncatingRemainder(dividingBy: spacing),
                            to: area.maxY, by: spacing) {
                ctx.move(to: CGPoint(x: area.minX, y: y)); ctx.addLine(to: CGPoint(x: area.maxX, y: y))
            }
            ctx.strokePath()
        }
        ctx.setLineWidth(SketchStyle.Line.axisWidth)
        ctx.setStrokeColor(SketchStyle.Line.axisX.withAlphaComponent(SketchStyle.Line.axisAlpha).cgColor)
        ctx.move(to: CGPoint(x: area.minX, y: o.y)); ctx.addLine(to: CGPoint(x: area.maxX, y: o.y)); ctx.strokePath()
        ctx.setStrokeColor(SketchStyle.Line.axisY.withAlphaComponent(SketchStyle.Line.axisAlpha).cgColor)
        ctx.move(to: CGPoint(x: o.x, y: area.minY)); ctx.addLine(to: CGPoint(x: o.x, y: area.maxY)); ctx.strokePath()
    }
}
