import SwiftUI
import simd
import UIKit

extension SketchSurface {
    // MARK: Drawing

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

    @discardableResult
    func drawBadge(_ text: String, at point: CGPoint, background: UIColor,
                           foreground: UIColor = SketchStyle.Badge.foreground,
                           fontSize: CGFloat = SketchStyle.Badge.fontSize,
                           pad: CGSize = SketchStyle.Badge.padding,
                           corner: CGFloat = SketchStyle.Badge.cornerRadius, minimum:CGSize = .zero) -> CGRect {
        if let ctm = UIGraphicsGetCurrentContext()?.ctm {
            maxBadgeTilt = max(maxBadgeTilt, abs(atan2(ctm.b, ctm.a)))
        }
        let attributes: [NSAttributedString.Key: Any] = [
            .font: UIFont.monospacedDigitSystemFont(ofSize: fontSize, weight: .semibold),
            .foregroundColor: foreground
        ]
        let string = NSAttributedString(string: text, attributes: attributes)
        let size = string.size()
        let width = max(minimum.width,size.width+2*pad.width), height = max(minimum.height,size.height+2*pad.height)
        let rect = CGRect(x:point.x-width/2,y:point.y-height/2,width:width,height:height)
        background.setFill()
        UIBezierPath(roundedRect: rect, cornerRadius: corner).fill()
        string.draw(at: CGPoint(x: point.x - size.width / 2, y: point.y - size.height / 2))
        return rect
    }

    /// Neutral feedback badge for transient tool hints.
    func drawHintBadge(_ text: String, at point: CGPoint) {
        drawBadge(text, at: point, background: SketchStyle.Badge.background,
                  foreground: SketchStyle.Badge.foreground)
    }

    /// Canvas measurement text: a canvas-coloured knockout rather than a
    /// persistent dark pill, and no millimetre suffix (GB/T 4458.4).
    var dimensionMetrics: SketchStyle.Dimension.Metrics {
        let font = UIFontMetrics(forTextStyle:.body).scaledValue(for:SketchStyle.Dimension.fontSize,compatibleWith:traitCollection)
        return SketchStyle.Dimension.Metrics(bounds.size,scaled:font)
    }

    func drawMeasureBadge(_ text: String, at point: CGPoint, selected: Bool = false) {
        drawBadge(text, at: point,
                  background: selected ? SketchStyle.Geometry.selected : SketchStyle.Dimension.backdrop,
                  foreground: selected ? SketchStyle.Dimension.selectedForeground : SketchStyle.Dimension.color,
                  fontSize: dimensionMetrics.value, pad:SketchStyle.Dimension.padding, corner:SketchStyle.Dimension.cornerRadius)
    }

    func renderCanvas(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext(), bounds.width > 0, bounds.height > 0 else { return }
        var draft = primitivePreview ?? moving?.wrappedValue ?? d
        if let preview, preview.id == draft.id { draft.apply(preview) }
        maxBadgeTilt = 0
        var previewLengthBadge: (String, CGPoint)? = nil
        var handleValueBadge: (String, CGPoint)? = nil
        let o = screen(.zero)
        ctx.saveGState()
        ctx.translateBy(x: pivot.x, y: pivot.y)
        ctx.rotate(by: draft.rotation)
        ctx.translateBy(x: -pivot.x, y: -pivot.y)
        let area = ctx.boundingBoxOfClipPath

        let spacing = gridStep * scale
        if !draft.paused && showGrid {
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

        // Reference silhouettes from the solid, shown while a sketch is active.
        if !draft.paused, !draft.outline.isEmpty {
            ctx.setStrokeColor(SketchStyle.Surface.reference.cgColor)
            ctx.setLineWidth(SketchStyle.Surface.referenceWidth)
            for i in stride(from: 0, to: draft.outline.count, by: 2) where i + 1 < draft.outline.count {
                ctx.move(to: screen(draft.outline[i])); ctx.addLine(to: screen(draft.outline[i + 1]))
            }
            ctx.strokePath()
        }

        if primitive == .project || constructionBase != nil || constructionPreview != nil || firstTap != nil {
            ctx.saveGState()
            ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
            ctx.setLineWidth(SketchStyle.Line.previewWidth)
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
            if primitive == .project {
                for source in projectionEdges { ctx.addPath(profilePath(source).cgPath) }
            }
            if let preview = constructionPreview {
                ctx.addPath(profilePath(preview).cgPath)
            } else if let (a,b) = constructionBase {
                if let m = arcPoint {
                    ctx.addPath(profilePath(SketchProfile(start:a,chain:[SketchSegment(end:b,through:m)])).cgPath)
                } else {
                    ctx.move(to:screen(a))
                    ctx.addLine(to:screen(b))
                }
            }
            ctx.setFillColor(SketchStyle.Line.helper.cgColor)
            for uv in [firstTap,constructionBase?.0,constructionBase?.1,arcPoint].compactMap({ $0 }) {
                let p = screen(uv)
                let r = SketchStyle.Point.previewEndpointRadius
                ctx.fillEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
            }
            ctx.strokePath()
            ctx.restoreGState()
        }
        // Stroke each edge once. Colour reports definition state (or selection),
        // never geometry type. Construction is the same geometry, dashed.
        let geometryColor = SketchStyle.Geometry.color(for: draft.definitionState)
        var previewing = false
        func strokeSketch(_ path: UIBezierPath, color: UIColor, construction: Bool = false) {
            ctx.saveGState()
            ctx.setLineJoin(.round)
            ctx.setLineCap(.round)
            ctx.setLineWidth(previewing ? SketchStyle.Line.previewWidth : SketchStyle.Geometry.width)
            ctx.setStrokeColor(color.cgColor)
            if construction { ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashConstruction) }
            ctx.addPath(path.cgPath)
            ctx.strokePath()
            ctx.restoreGState()
        }
        let selectedEdges = Set(draft.picks.filter { $0.kind == .edge || $0.kind == .circle })
        let selectedContours = Set(selectedEdges.map(\.contour))
        let selectedSlot: (index:Int, guide:SlotGuide)? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), let slot = SlotGuide(draft.profiles[i]) else { return nil }
            return (i,slot)
        }()
        let selectedRectangle: Int? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), RectangleGuide(draft.profiles[i]) != nil else { return nil }
            return i
        }()
        let selectedPolygon: Int? = {
            guard draft.picks.count == 1, let i = draft.picks.first?.contour,
                  draft.profiles.indices.contains(i), draft.profiles[i].polygonGuide != nil else { return nil }
            return i
        }()
        // Replace the old contour only in this frame. On lift the exact
        // same operation is sent once to the document.
        if splineMode, !draft.paused, ink.count > 1, splineMoved {
            if let pick = draft.applySplineStroke(mode: splineKind, stroke: splineStrokePoints(),
                                                  target: splineExtension?.pick, atEnd: splineExtension?.atEnd ?? true) {
                draft.picks = []
                if draft.profiles[pick.contour].splineMode(edge: pick.index) == .control {
                    let polygon = draft.profiles[pick.contour].splineFullPoints(pick.index)
                    ctx.saveGState()
                    ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                    ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                    ctx.setLineWidth(SketchStyle.Line.guideWidth)
                    ctx.addLines(between: polygon.map { screen($0) })
                    ctx.strokePath()
                    ctx.restoreGState()
                }
            }
        }
        // Sketch geometry. Closed profiles get a subtle translucent fill; the
        // region picked after leaving sketch mode is highlighted for extrusion.
        for (ci, profile) in draft.profiles.enumerated() {
            previewing = primitivePreview != nil && (!d.profiles.indices.contains(ci) || d.profiles[ci] != profile)
            if !draft.paused, let guide = profile.polygonGuide,
               draft.showGuidePoints || selectedPolygon == ci {
                let c = screen(guide.center), r = CGFloat(guide.radius)*scale
                ctx.saveGState()
                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                ctx.strokeEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                ctx.setFillColor(SketchStyle.Line.helper.cgColor)
                ctx.fillEllipse(in:CGRect(x:c.x-SketchStyle.Point.centerRadius,y:c.y-SketchStyle.Point.centerRadius,
                                          width:2*SketchStyle.Point.centerRadius,height:2*SketchStyle.Point.centerRadius))
                ctx.restoreGState()
            }
            let path = profilePath(profile)
            let picked = selectedRegion == ci && profile.closed && !profile.isConstruction
            if profile.closed && !profile.isConstruction && (!draft.paused || picked) {
                let fillColor = SketchStyle.Geometry.fill
                (picked ? fillColor.withAlphaComponent(SketchStyle.Geometry.selectedFillAlpha)
                        : fillColor.withAlphaComponent(SketchStyle.Geometry.fillAlpha)).setFill()
                if picked, let parents = draft.parents {
                    let area = UIBezierPath(cgPath:path.cgPath)
                    for i in parents.indices where parents[i] == ci && draft.profiles.indices.contains(i) {
                        area.append(profilePath(draft.profiles[i]))
                    }
                    area.usesEvenOddFillRule = true
                    area.fill()
                } else { path.fill() }
            }
            let isSelected = selectedSlot?.index == ci || selectedRectangle == ci || selectedPolygon == ci || picked || selectedContours.contains(ci)
            if profile.isConstruction {
                strokeSketch(path, color: isSelected ? SketchStyle.Geometry.selected
                            : geometryColor.withAlphaComponent(SketchStyle.Geometry.constructionAlpha),
                            construction: true)
            } else if isSelected || profile.isCircle || profile.ellipse != nil || !selectedContours.contains(ci) {
                strokeSketch(path, color: isSelected ? SketchStyle.Geometry.selected : geometryColor)
            } else {
                let normal = UIBezierPath(), selected = UIBezierPath()
                for edge in profile.chain.indices {
                    let pick = SketchPick(kind: .edge, contour: ci, index: edge)
                    let part = selectedEdges.contains(pick) ? selected : normal
                    part.move(to: screen(profile.from(edge)))
                    appendEdge(profile, edge, to: part)
                }
                strokeSketch(normal, color: geometryColor)
                strokeSketch(selected, color: SketchStyle.Geometry.selected)
            }
        }

        func rotationKnob(from origin: CGPoint, to p: CGPoint) {
            ctx.move(to:origin)
            ctx.addLine(to:p)
            ctx.strokePath()
            ctx.setLineDash(phase:0,lengths:[])
            ctx.setFillColor(SketchStyle.Line.helper.cgColor)
            let knob = SketchStyle.Point.rotationKnobRadius
            ctx.fillEllipse(in:CGRect(x:p.x-knob,y:p.y-knob,width:2*knob,height:2*knob))
            ctx.setStrokeColor(SketchStyle.Point.knobInk.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            ctx.addArc(center:p,radius:knob/2,startAngle:0,endAngle:1.6 * .pi,clockwise:false)
            ctx.strokePath()
            ctx.move(to:CGPoint(x:p.x-2,y:p.y-6))
            ctx.addLine(to:CGPoint(x:p.x+2,y:p.y-5))
            ctx.addLine(to:CGPoint(x:p.x+1,y:p.y-2))
        }

        // Endpoint / center handles and straight-edge midpoints.
        let selectedSplines = draft.selectedSplineEdges
        for (ci, profile) in draft.profiles.enumerated() {
            if ci == selectedRectangle || ci == selectedSlot?.index { continue }
            if let ellipse = profile.ellipse {
                let chosen = selectedContours.contains(ci)
                if chosen || (primitive == .threeEllipse && primitivePreview != nil && ci == draft.profiles.count-1) {
                    ctx.saveGState()
                    ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                    ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.handleGuideAlpha).cgColor)
                    ctx.setLineWidth(SketchStyle.Line.guideWidth)
                    for t in [0.0, Double.pi/2] {
                        ctx.move(to:screen(ellipse.point(t,center:profile.start)))
                        ctx.addLine(to:screen(ellipse.point(t + .pi,center:profile.start)))
                    }
                    if chosen && draft.picks.count == 1 {
                        let p = screen(ellipse.rotationHandle(center:profile.start,scale:Double(scale)))
                        rotationKnob(from:screen(profile.start),to:p)
                    }
                    ctx.strokePath()
                    ctx.restoreGState()
                }
                if chosen || draft.showGuidePoints {
                    ctx.setFillColor((chosen ? SketchStyle.Geometry.selected : geometryColor).cgColor)
                    let pts = chosen ? [profile.start] + (0..<4).map { ellipse.point(Double($0)*0.5 * .pi,center:profile.start) } : [profile.start]
                    let r = SketchStyle.Point.ellipsePointRadius
                    for uv in pts {
                        let c = screen(uv)
                        ctx.fillEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                    }
                }
                continue
            }
            if profile.isCircle {
                if draft.showGuidePoints || selectedContours.contains(ci) {
                    let c = screen(profile.start)
                    ctx.setFillColor(geometryColor.cgColor)
                    let r = SketchStyle.Point.centerRadius
                    ctx.fillEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: 2*r, height: 2*r))
                }
                continue
            }
            for vi in 0..<profile.vertexCount {
                let p = screen(profile.vertex(vi))
                let selected = draft.picks.contains(SketchPick(kind: .vertex, contour: ci, index: vi))
                ctx.setFillColor((selected ? SketchStyle.Geometry.selected : geometryColor).cgColor)
                let r = selected ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.vertexRadius
                ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                ctx.strokeEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2))
            }
            for edge in profile.chain.indices {
                if let arc = profile.arcGeometry(edge:edge) {
                    if draft.showGuidePoints || selectedContours.contains(ci) {
                        let c = screen(arc.center)
                        ctx.setFillColor(geometryColor.cgColor)
                        let r = SketchStyle.Point.centerRadius
                        ctx.fillEllipse(in:CGRect(x:c.x-r,y:c.y-r,width:2*r,height:2*r))
                    }
                    continue
                }
                if profile.isSpline(edge) {
                    let selected = selectedSplines.contains {
                        $0.contour == ci && $0.edge == edge
                    }
                    let full = profile.splineFullPoints(edge)
                    func dot(_ p: CGPoint, _ color: UIColor, _ radius: CGFloat) {
                        ctx.setFillColor(color.cgColor)
                        ctx.fillEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                  width: radius * 2, height: radius * 2))
                        ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                        ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                        ctx.strokeEllipse(in: CGRect(x: p.x - radius, y: p.y - radius,
                                                    width: radius * 2, height: radius * 2))
                    }
                    // Points stay visible in sketch editing. Only a selection
                    // exposes tangent arms or the control polygon.
                    if !selected {
                        if !draft.paused {
                            for point in full.dropFirst().dropLast() {
                                dot(screen(point), geometryColor, SketchStyle.Point.vertexRadius)
                            }
                        }
                        continue
                    }
                    if profile.usesSplineHandles(edge), let handles = profile.chain[edge].splineHandles,
                       handles.count == full.count * 2 {
                        // Tangent handles: two extended rods at interior knots,
                        // one at each endpoint. Interior pairs share a tangent.
                        for i in full.indices where draft.splinePoint == nil || draft.splinePoint == i {
                            let knot = screen(full[i])
                            if i > 0 {
                                let handle = screen(handles[2 * i])
                                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, SketchStyle.Line.helper, SketchStyle.Point.handleRadius)
                            }
                            if i < full.count - 1 {
                                let handle = screen(handles[2 * i + 1])
                                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                                ctx.move(to: knot); ctx.addLine(to: handle); ctx.strokePath()
                                dot(handle, SketchStyle.Line.helper, SketchStyle.Point.handleRadius)
                            }
                        }
                        // On-curve knots (endpoints already drawn as vertices).
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), SketchStyle.Geometry.selected,
                                draft.splinePoint == i ? SketchStyle.Point.selectedVertexRadius + 1
                                                       : SketchStyle.Point.selectedVertexRadius)
                        }
                    } else if profile.splineMode(edge: edge) == .control {
                        // Bezier control polygon: dashed rods plus off-curve
                        // control points; the two endpoints stay on the curve.
                        ctx.saveGState()
                        ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                        ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                        ctx.setLineWidth(SketchStyle.Line.guideWidth)
                        ctx.move(to: screen(full[0]))
                        for point in full.dropFirst() { ctx.addLine(to: screen(point)) }
                        ctx.strokePath()
                        ctx.restoreGState()
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), SketchStyle.Geometry.selected,
                                draft.splinePoint == i ? SketchStyle.Point.selectedVertexRadius + 1
                                                       : SketchStyle.Point.selectedVertexRadius)
                        }
                    } else if full.count > 2 {
                        // Legacy interpolating spline: interior knots.
                        for i in 1..<(full.count - 1) {
                            dot(screen(full[i]), geometryColor, SketchStyle.Point.vertexRadius)
                        }
                    }
                    continue
                }
                if draft.showGuidePoints {
                    let p = screen(profile.midpoint(edge))
                    ctx.setFillColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                    let r = SketchStyle.Point.midpointRadius
                    ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
                }
            }
        }
        if let active = draft.activeContour, draft.profiles.indices.contains(active), !draft.profiles[active].closed {
            let p = screen(draft.profiles[active].end)
            let r = SketchStyle.Point.activeRadius
            ctx.setStrokeColor(geometryColor.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            ctx.strokeEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
        }

        if let slot = selectedSlot?.guide {
            ctx.saveGState()
            let k = Double(scale)
            func position(_ handle: SlotGuide.Handle) -> CGPoint {
                screen(slot.point(handle,scale:k))
            }
            let center = position(.center)
            ctx.setLineDash(phase:0,lengths:SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            if slot.curved {
                ctx.move(to:position(.start))
                ctx.addLine(to:center)
                ctx.addLine(to:position(.sweep))
                ctx.move(to:position(.start))
                ctx.addArc(center:center,radius:slot.radius*k,startAngle:-slot.angle+slot.sweep/2,
                           endAngle:-slot.angle-slot.sweep/2,clockwise:slot.sweep > 0)
            } else {
                ctx.move(to:position(.start))
                ctx.addLine(to:position(.end))
                ctx.move(to:center)
                ctx.addLine(to:position(.width))
            }
            rotationKnob(from:slot.curved ? center : position(.end),to:position(.rotation))
            ctx.strokePath()
            ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
            ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
            for handle in slot.handles where handle != .rotation {
                let p = position(handle)
                let r = handle == .center ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.handleRadius
                let dot = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                ctx.setFillColor((handle == .center ? SketchStyle.Geometry.selected : SketchStyle.Line.helper).cgColor)
                ctx.fillEllipse(in:dot)
                ctx.strokeEllipse(in:dot)
            }
            ctx.restoreGState()
        } else if let i = selectedRectangle, let rect = RectangleGuide(draft.profiles[i]) {
            ctx.saveGState()
            ctx.setLineDash(phase:0,lengths:SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            let k = Double(scale)
            for side in [0,1] {
                ctx.move(to:screen(rect.point(.side(side),scale:k)))
                ctx.addLine(to:screen(rect.point(.side(side+2),scale:k)))
            }
            rotationKnob(from:screen(rect.point(.side(1),scale:k)),to:screen(rect.point(.rotation,scale:k)))
            ctx.strokePath()
            for handle in rect.handles where handle != .rotation {
                let p = screen(rect.point(handle,scale:k))
                let r = handle == .center ? SketchStyle.Point.selectedVertexRadius : SketchStyle.Point.handleRadius
                let dot = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                let color: UIColor
                if case .side = handle { color = SketchStyle.Line.helper }
                else { color = SketchStyle.Geometry.selected }
                ctx.setFillColor(color.cgColor)
                ctx.fillEllipse(in:dot)
                ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.strokeEllipse(in:dot)
            }
            ctx.restoreGState()
        } else if let i = selectedPolygon, let guide = draft.profiles[i].polygonGuide {
            let center = screen(guide.center)
            let rim = screen(guide.point(.diameter,scale:Double(scale)))
            ctx.saveGState()
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
            ctx.setLineWidth(SketchStyle.Line.guideWidth)
            ctx.setStrokeColor(SketchStyle.Line.helper.cgColor)
            rotationKnob(from:center,to:screen(guide.point(.rotation,scale:Double(scale))))
            ctx.strokePath()
            let r = SketchStyle.Point.selectedVertexRadius
            ctx.setLineWidth(SketchStyle.Point.vertexRingWidth)
            for p in [center,rim] {
                ctx.setFillColor((p == center ? SketchStyle.Geometry.selected : SketchStyle.Line.helper).cgColor)
                let rect = CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r)
                ctx.fillEllipse(in:rect)
                ctx.setStrokeColor(SketchStyle.Point.ring.cgColor)
                ctx.strokeEllipse(in:rect)
            }
            ctx.restoreGState()
        } else if draft.picks.count == 1, let selected = EdgeMeasurements(draft), !selected.circle {
            ctx.saveGState()
            ctx.setStrokeColor(SketchStyle.Geometry.selected.cgColor)
            ctx.setLineWidth(SketchStyle.Point.activeRingWidth)
            let r = SketchStyle.Point.activeRadius
            for endpoint in [selected.a,selected.b] {
                let p = screen(endpoint)
                ctx.strokeEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
            }
            ctx.restoreGState()
        }
        let drawSnapOverlay = { [self] in
            if draft.showSnapHints, let (guideStart, guideEnd) = self.liveSnapGuide, !self.ink.isEmpty {
                let a = self.screen(guideStart), b = self.screen(guideEnd)
                ctx.saveGState()
                ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
                ctx.setLineWidth(SketchStyle.Line.guideWidth)
                ctx.setStrokeColor(SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha).cgColor)
                ctx.move(to: a); ctx.addLine(to: b); ctx.strokePath()
                ctx.restoreGState()
            }
            let activeSnapPoint: CGPoint? = {
                guard draft.showSnapHints else { return nil }
                if let snap = self.dragSnap { return snap.target.point }
                if !self.ink.isEmpty, let live = self.liveSnapPoint, !self.tip.isEmpty { return live }
                return nil
            }()
            if let snapTarget = activeSnapPoint {
                let p = self.screen(snapTarget)
                ctx.saveGState()
                let snapColor = SketchStyle.Snap.color
                let halo = SketchStyle.Snap.haloRadius
                let ring = SketchStyle.Snap.ringRadius
                let dot = SketchStyle.Snap.dotRadius
                ctx.setStrokeColor(snapColor.cgColor)
                ctx.setFillColor(snapColor.withAlphaComponent(SketchStyle.Snap.haloAlpha).cgColor)
                ctx.fillEllipse(in: CGRect(x:p.x-halo,y:p.y-halo,width:2*halo,height:2*halo))
                ctx.setLineWidth(SketchStyle.Snap.ringWidth)
                ctx.strokeEllipse(in:CGRect(x:p.x-ring,y:p.y-ring,width:2*ring,height:2*ring))
                ctx.setFillColor(snapColor.cgColor)
                ctx.fillEllipse(in:CGRect(x:p.x-dot,y:p.y-dot,width:2*dot,height:2*dot))
                ctx.restoreGState()
            }
        }
        let drawFloatingLabels = { [self] (includePrimitive: Bool) in
            self.drawConstraints(ctx: ctx, draft: draft)
            if draft.showSnapHints, !self.ink.isEmpty, !self.tip.isEmpty, let live = self.liveSnapPoint {
                let viewPos = self.viewPoint(self.screen(live), rotation: draft.rotation)
                self.drawMeasureBadge(self.tip, at: CGPoint(x: viewPos.x, y: viewPos.y - 26))
            }
            if includePrimitive, let (text, point) = primitiveBadge {
                self.drawMeasureBadge(text, at: CGPoint(x: point.x, y: point.y - 40))
            }
            if let (text, point) = previewLengthBadge {
                self.drawMeasureBadge(text, at: point)
            }
            if let (text, point) = handleValueBadge {
                self.drawMeasureBadge(text, at: point)
            }
        }
#if targetEnvironment(simulator)
        if ProcessInfo.processInfo.arguments.contains("--show-live-arc"), ink.isEmpty {
            ctx.restoreGState()
            let r = min(bounds.width,bounds.height)*0.21
            let center = CGPoint(x:bounds.midX,y:bounds.midY)
            let sample = PencilArcTracker()
            var points: [CGPoint] = []
            for i in 0...80 {
                let angle = CGFloat(i)*CGFloat.pi/96 - .pi
                let p = CGPoint(x:center.x+r*cos(angle),y:center.y+r*sin(angle))
                points.append(p)
                sample.update(points,start:points[0],tip:p)
            }
            if case let .arc(arc)? = sample.result { drawArcGuide(arc,in:ctx) }
            drawConstraints(ctx: ctx, draft: draft)
            return
        }
#endif
        displayedCurve = nil
        if primitive == nil, !splineMode, trimStart == nil, ink.count > 1, let first = ink.first, let last = ink.last {
            if case let .arc(arc)? = tracker.result {
                displayedCurve = .arc(arc)
                ctx.restoreGState()
                drawArcGuide(arc,in:ctx)
                drawFloatingLabels(true)
                return
            } else if case let .circle(center,r)? = tracker.result {
                displayedCurve = .circle(center,r)
                ctx.restoreGState()
                let circle = PencilStroke.ArcFit(start:CGPoint(x:center.x+r,y:center.y),center:center,
                                                end:CGPoint(x:center.x+r,y:center.y),sweep:2 * .pi)
                drawArcGuide(circle,in:ctx)
                drawFloatingLabels(true)
                return
            } else {
                // "直线 / 弧" defaults to a true two-point line: pen-down start
                // and current pen point as the live end.  The dimension updates
                // continuously until lift-off.
                let (a,b,_) = lineGeometry(first,last)
                let start = screen(a), end = screen(b)
                let pixelLength = hypot(end.x - start.x, end.y - start.y)
                if pixelLength >= 3 {
                    let color = geometryColor
                    ctx.setStrokeColor(color.cgColor)
                    ctx.setLineWidth(SketchStyle.Line.previewWidth); ctx.setLineCap(.round)
                    ctx.move(to: start); ctx.addLine(to: end); ctx.strokePath()
                    ctx.setFillColor(SketchStyle.Geometry.selected.cgColor)
                    let r = SketchStyle.Point.previewEndpointRadius
                    for p in [start, end] {
                        ctx.fillEllipse(in: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
                    }
                    let dx = end.x - start.x, dy = end.y - start.y
                    let normal = CGPoint(x: -dy / max(1, pixelLength), y: dx / max(1, pixelLength))
                    let length = hypot(b.x - a.x, b.y - a.y)
                    let text = Double(length).formatted(.number.precision(.fractionLength(0...2)))
                    let labelBase = CGPoint(x: (start.x + end.x) / 2 + normal.x * 20,
                                            y: (start.y + end.y) / 2 + normal.y * 20)
                    previewLengthBadge = (text, viewPoint(labelBase, rotation: draft.rotation))
                } else {
                    ctx.setStrokeColor(geometryColor.cgColor)
                    ctx.setLineWidth(SketchStyle.Line.previewWidth); ctx.setLineCap(.round)
                    ctx.addLines(between: ink.map(localPoint)); ctx.strokePath()
                }
            }
        }
        if trimStart != nil && ink.count > 1 {
            ctx.setLineWidth(SketchStyle.Line.previewWidth)
            ctx.setStrokeColor(SketchStyle.Geometry.selected.cgColor)
            ctx.addLines(between:ink.map(localPoint))
            ctx.strokePath()
        }
        if let drag = handleDrag, let value = handleValue {
            var layout = drag.layout
            if drag.part == .offset {
                layout = SketchHandles(input:value,center:layout.center,scale:scale,normal:layout.normal)
            } else if let next = value.handles(d,scale:scale,project:screen) { layout = next }
            layout.draw(ctx,active:drag.part)
            if let knob = layout.knobs.first(where:{ $0.0 == drag.part }) {
                let text: String
                switch drag.part {
                case .offset: text = value.value
                case .angle: text = value.value + "°"
                case .u: text = "U " + value.u
                case .v: text = "V " + value.v
                case .free: text = value.u + " / " + value.v
                }
                handleValueBadge = (text, viewPoint(CGPoint(x: knob.1.x, y: knob.1.y - 42), rotation: draft.rotation))
            }
        } else {
            toolInput?.handles(d,scale:scale,project:screen)?.draw(ctx,active:handleDrag?.part)
        }
        drawSnapOverlay()
        ctx.restoreGState()
        // Draw labels in view coordinates so rotation never tilts the text.
        drawFloatingLabels(true)
        if splineMode, let cursor = splineHover,
           let hit = splineEditTarget(at: cursor, includeHidden: true) {
            let p = screenPointForVertex(hit.location.point)
            let radius = SketchStyle.Point.activeRadius
            let ring = UIBezierPath(ovalIn:CGRect(x:p.x-radius,y:p.y-radius,width:2*radius,height:2*radius))
            SketchStyle.Snap.color.setFill()
            ring.fill()
            SketchStyle.Point.ring.setStroke()
            ring.lineWidth = SketchStyle.Point.vertexRingWidth
            ring.stroke()
            drawHintBadge(splineLabel(hit), at: splineBadgePosition(p))
        } else if let holdPreview, let down = ink.first {
            drawHintBadge(holdPreview.label, at: splineBadgePosition(down))
        }
    }

    func splineBadgePosition(_ p: CGPoint) -> CGPoint {
        CGPoint(x: min(max(p.x, 45), bounds.width - 45), y: p.y < 44 ? p.y + 30 : p.y - 30)
    }

    func drawArcGuide(_ arc: PencilStroke.ArcFit, in ctx: CGContext) {
        let c = arc.center, r = arc.radius
        let geometry = SketchStyle.Geometry.color(for: d.definitionState)
        let helper = SketchStyle.Line.helper.withAlphaComponent(SketchStyle.Line.helperAlpha)
        ctx.saveGState()
        ctx.translateBy(x: pivot.x, y: pivot.y)
        ctx.rotate(by: d.rotation)
        ctx.translateBy(x: -pivot.x, y: -pivot.y)
        ctx.setLineCap(.round)
        ctx.setStrokeColor(helper.cgColor)
        ctx.setLineWidth(SketchStyle.Line.guideWidth)
        ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashHelper)
        ctx.move(to:arc.start); ctx.addLine(to:c); ctx.addLine(to:arc.end); ctx.strokePath()
        ctx.setLineDash(phase:0,lengths:[])
        if r > 30 {
            let anglePath = UIBezierPath(arcCenter:c,radius:min(28,r*0.32),startAngle:arc.angle,
                                         endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
            helper.setStroke(); anglePath.lineWidth = SketchStyle.Line.angleArcWidth; anglePath.stroke()
        }
        let path = UIBezierPath(arcCenter:c,radius:r,startAngle:arc.angle,
                                endAngle:arc.angle+arc.sweep,clockwise:arc.sweep>0)
        geometry.setStroke(); path.lineWidth = SketchStyle.Line.previewWidth; path.stroke()
        ctx.setStrokeColor(helper.cgColor)
        ctx.move(to:CGPoint(x:c.x-9,y:c.y)); ctx.addLine(to:CGPoint(x:c.x+9,y:c.y))
        ctx.move(to:CGPoint(x:c.x,y:c.y-9)); ctx.addLine(to:CGPoint(x:c.x,y:c.y+9)); ctx.strokePath()
        let rp = SketchStyle.Point.handleRadius
        for (p,color) in [(arc.start,geometry),(c,SketchStyle.Line.helper),(arc.end,SketchStyle.Snap.color)] {
            let ring = CGRect(x:p.x-rp,y:p.y-rp,width:2*rp,height:2*rp)
            ctx.setFillColor(color.cgColor); ctx.fillEllipse(in:ring)
            ctx.setStrokeColor(SketchStyle.Point.ring.cgColor); ctx.strokeEllipse(in:ring)
        }
        ctx.restoreGState()
        let text = String(format:"R %.2f   %.1f°",r/scale,abs(arc.sweep)*180/CGFloat.pi)
        let middle = viewPoint(arc.through, rotation: d.rotation)
        let y = middle.y < 85 ? middle.y+50 : middle.y-50
        drawMeasureBadge(text, at: CGPoint(x:max(96,min(bounds.width-96,middle.x)),y:max(24,min(bounds.height-24,y))))
    }

    func drawConstraints(ctx: CGContext, draft d: Draft) {
        // Painted outside the rotated context: geometry endpoints and anchors
        // are mapped to view space while text stays upright on screen.
        marks.removeAll(keepingCapacity:true)
        func toView(_ base: CGPoint) -> CGPoint { viewPoint(base, rotation: d.rotation) }
        for c in d.constraints where d.showRelations && c.kind != .length && c.kind != .radius {
            guard d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            if p.isCircle || c.kind == .coincident {
                let base = screen(p.isCircle ? p.start : p.vertex(c.vertex))
                let point = CGPoint(x:base.x+SketchStyle.Badge.offset,y:base.y-SketchStyle.Badge.offset)
                drawBadge(c.kind.symbol, at: toView(point), background: SketchStyle.Badge.background)
                continue
            }
            guard c.edge < p.edgeCount, p.isStraight(c.edge) else { continue }
            let a = screen(p.from(c.edge)), b = screen(p.to(c.edge))
            let mid = CGPoint(x: (a.x + b.x) / 2, y: (a.y + b.y) / 2)
            let len = max(1, hypot(b.x - a.x, b.y - a.y))
            let n = CGPoint(x: -(b.y - a.y) / len, y: (b.x - a.x) / len)
            drawBadge(c.kind.symbol, at: toView(CGPoint(x: mid.x - n.x * SketchStyle.Badge.offset,
                                                       y: mid.y - n.y * SketchStyle.Badge.offset)),
                      background: SketchStyle.Badge.background)
        }
        guard d.showDimensions else { return }
        let ink = SketchStyle.Dimension.color

        func inspecting(_ ci: Int, _ i: Int) -> Bool {
            d.picks.contains { $0.kind != .vertex && $0.contour == ci && $0.index == i }
        }

        let metrics = dimensionMetrics
        func dimension(_ text:String, _ ci:Int, _ i:Int, at base:CGPoint) {
            let p = d.profiles[ci]
            let key = DimensionKey.edge(ci,i,p.isCircle ? .radius : .length)
            let anchor = toView(screen(p.isCircle ? p.start : p.midpoint(i)))
            let extent = CGSize(width:metrics.width(text),height:metrics.height)
            let stored = d.labelPoint(key, from: anchor, canvas: bounds.size)
            let dragged = labelDrag?.mark.key == key ? labelDrag?.center : nil
            let baseView = toView(base)
            var target = dragged ?? stored ?? baseView
            func box(_ point:CGPoint) -> CGRect {
                CGRect(x:point.x-extent.width/2,y:point.y-extent.height/2,width:extent.width,height:extent.height)
            }
            if dragged == nil && stored == nil {
                for step in [0,1,-1,2,-2,3,-3] {
                    let q = CGPoint(x:baseView.x,y:baseView.y+CGFloat(step)*(extent.height+SketchStyle.Dimension.spacing))
                    if !marks.contains(where:{ $0.frame.intersects(box(q).insetBy(dx:-4,dy:-4)) }) {
                        target = q
                        break
                    }
                }
            }
            let rect = box(target)
            let drawing = DimensionDrawing()
            if p.isCircle {
                drawing.radial(anchor,radius:CGFloat(p.radius)*scale,label:rect)
            } else {
                drawing.linear(toView(screen(p.from(i))),toView(screen(p.to(i))),label:rect)
            }
            drawing.draw(in:ctx)
            let frame = drawBadge(text,at:target,background:SketchStyle.Dimension.backdrop,foreground:ink,
                                  fontSize:metrics.value,pad:SketchStyle.Dimension.padding,corner:SketchStyle.Dimension.cornerRadius,
                                  minimum:extent)
            marks.append(Mark(contour:ci,edge:i,key:key,anchor:anchor,frame:frame))
        }

        // Driving and free dimensions share the same placement and arrows.
        for c in d.constraints {
            guard d.profiles.indices.contains(c.contour) else { continue }
            let p = d.profiles[c.contour]
            if inspecting(c.contour,c.edge) { continue }
            if c.kind == .radius, p.isCircle {
                guard let g = radiusDimensionGeometry(p) else { continue }
                dimension("R" + c.value.formatted(.number.precision(.fractionLength(0...2))), c.contour,c.edge,at:g.label)
            } else if c.kind == .length, c.edge < p.edgeCount, p.isStraight(c.edge) {
                guard let g = lengthDimensionGeometry(p, edge: c.edge) else { continue }
                dimension(c.value.formatted(.number.precision(.fractionLength(0...2))), c.contour,c.edge,at:g.label)
            }
        }

        // Free read-outs are not driving constraints. They appear for the
        // selected item, or for every item when "show all measurements" is on.
        // Driving dimensions above always remain visible.
        for (ci, p) in d.profiles.enumerated() {
            if p.isCircle {
                let selected = d.picks.contains(SketchPick(kind: .circle, contour: ci, index: 0))
                guard d.showAllMeasurements || selected else { continue }
                guard !inspecting(ci,0), d.dimensionValue(contour: ci, edge: 0) == nil,
                      let g = radiusDimensionGeometry(p) else { continue }
                dimension("R" + p.radius.formatted(.number.precision(.fractionLength(0...2))),ci,0,at:g.label)
            } else {
                for edge in p.chain.indices where p.isStraight(edge) {
                    let selected = d.picks.contains(SketchPick(kind: .edge, contour: ci, index: edge))
                    guard d.showAllMeasurements || selected else { continue }
                    guard !inspecting(ci,edge), d.dimensionValue(contour: ci, edge: edge) == nil,
                          let g = lengthDimensionGeometry(p, edge: edge) else { continue }
                    let value = p.from(edge).distance(to: p.to(edge))
                    dimension(value.formatted(.number.precision(.fractionLength(0...2))),ci,edge,at:g.label)
                }
            }
        }
        drawPointCoordinateBadges(d, metrics:metrics)
    }
}
