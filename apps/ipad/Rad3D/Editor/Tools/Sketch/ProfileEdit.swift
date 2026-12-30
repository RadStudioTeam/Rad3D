// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd

enum ProfileTool: String, CaseIterable {
    case translate, trim, offset, rotate, mirror, linearPattern, circularPattern

    var title: String {
        switch self {
        case .translate: return AppText.text("Translate")
        case .trim: return AppText.text("Trim")
        case .offset: return AppText.text("Offset")
        case .rotate: return AppText.text("Rotate")
        case .mirror: return AppText.text("Mirror")
        case .linearPattern: return AppText.text("Linear pattern [2]")
        case .circularPattern: return AppText.text("Circular pattern [2]")
        }
    }
}

struct ProfileEdit: Equatable {
    let tool: ProfileTool
    var u = "0"
    var v = "0"
    var value = "90"
    var count = 4
    var total = false
    var count2 = 1
    var u2 = "0"
    var v2 = "20"
    var total2 = false
    var editingSecond = false
    var linked = true
    var pattern: SketchPattern?
    var trimPath: [SketchUV] = []
    var singleEdge = false
    var copyOriginal = false
    var trimPick: SketchPick?
    var hit: SketchUV?

    init(_ tool: ProfileTool) {
        self.tool = tool
        if tool == .offset { value = "2" }
        if tool == .linearPattern { u = "20" }
    }

    init(pattern p:SketchPattern) {
        self.init(p.circular ? .circularPattern : .linearPattern)
        pattern = p
        u = String(p.u); v = String(p.v)
        u2 = String(p.u2); v2 = String(p.v2)
        value = String(p.angle)
        count = p.count; count2 = p.count2
        total = p.total; total2 = p.total2
    }

    // The active direction owns the visible fields and the draggable gizmo.
    mutating func selectDirection(_ second:Bool) {
        guard second != editingSecond, tool == .linearPattern else { return }
        if second && count2 == 1 {
            count2 = 2
            if let x = Double(u), let y = Double(v), x != 0 || y != 0 {
                let divisor = total ? Double(count-1) : 1
                u2 = String(-y/divisor)
                v2 = String(x/divisor)
            }
        }
        (u,u2) = (u2,u)
        (v,v2) = (v2,v)
        (count,count2) = (count2,count)
        (total,total2) = (total2,total)
        editingSecond = second
    }

    var rotationCenter: SketchUV? {
        guard tool == .rotate, let x = Double(u), let y = Double(v),
              x.isFinite, y.isFinite else { return nil }
        return SketchUV(u:x,v:y)
    }

    static func singleTarget(_ draft: Draft) -> SketchPick? {
        guard draft.picks.count == 1, let pick = draft.picks.first, pick.kind != .vertex else { return nil }
        return pick
    }

    mutating func setSingle(_ single: Bool, draft: Draft) {
        guard single != singleEdge, let pick = Self.singleTarget(draft),
              let chain = Self.frame(draft,pick), let edge = Self.frame(draft,pick,single:true) else { return }
        // Preserve the visible side even when the chain has opposite winding.
        if chain.normal.u*edge.normal.u + chain.normal.v*edge.normal.v < 0, let distance = Double(value) {
            value = String(-distance)
        }
        singleEdge = single
    }

    mutating func setTotal(_ enabled: Bool) {
        guard enabled != total, count > 1 else { return }
        let gaps = Double(count-1)
        if tool == .linearPattern {
            if let x = Double(u) { u = String(enabled ? x*gaps : x/gaps) }
            if let y = Double(v) { v = String(enabled ? y*gaps : y/gaps) }
        } else if tool == .circularPattern, let a = Double(value) {
            if enabled {
                let full = abs(abs(a)*Double(count)-360) < 1e-9
                value = String(full ? (a < 0 ? -360.0 : 360.0) : a*gaps)
            } else {
                value = String(a / (abs(abs(a)-360) < 1e-9 ? Double(count) : gaps))
            }
        }
        total = enabled
    }

    func command(_ draft: Draft) -> SketchCommand? {
        if tool == .rotate && rotationCenter == nil { return nil }
        var cmd = SketchCommand(action:tool.rawValue, id:draft.id)
        if editingSecond {
            var canonical = self
            canonical.selectDirection(false)
            return canonical.command(draft)
        }
        if tool == .trim {
            guard draft.trimLimitation(edit:self) == nil else { return nil }
            if trimPath.count >= 2 { cmd.path = trimPath; return cmd }
            guard let pick = trimPick, let hit, pick.kind != .vertex else { return nil }
            cmd.contours = [pick.contour]
            cmd.edge = pick.kind == .circle ? 0 : pick.index
            cmd.u = hit.u
            cmd.v = hit.v
            return cmd
        }
        guard !draft.picks.isEmpty, let x = Double(u), let y = Double(v),
              let amount = Double(value), x.isFinite, y.isFinite, amount.isFinite else { return nil }
        if tool == .translate && !copyOriginal {
            if let shared = SharedSketchMotion.translation(draft,u:x,v:y) { return shared }
            guard draft.hasSpline else { return nil }
            return SketchMotion(draft).update(from:SketchUV(u:0,v:0),to:SketchUV(u:x,v:y),
                                              tolerance:0)?.command
        }
        if tool == .offset && singleEdge {
            guard let pick = Self.singleTarget(draft) else { return nil }
            cmd.action = "offsetEdge"
            cmd.edge = pick.kind == .circle ? 0 : pick.index
        }
        if tool == .linearPattern || tool == .circularPattern {
            cmd.total = total
            cmd.linked = linked
            cmd.patternId = pattern?.id
            if tool == .linearPattern && count2 > 1 {
                guard let a = Double(u2), let b = Double(v2), a.isFinite, b.isFinite else { return nil }
                cmd.count2 = count2
                cmd.u2 = a
                cmd.v2 = b
                cmd.total2 = total2
            }
        }
        if copyOriginal && (tool == .translate || tool == .rotate) {
            cmd.action = tool == .translate ? "linearPattern" : "circularPattern"
            cmd.count = 2
        }
        cmd.contours = pattern?.sources ?? Set(draft.picks.map { $0.contour }).sorted()
        cmd.u = x
        cmd.v = y
        cmd.value = amount
        if cmd.count == nil { cmd.count = count }
        return cmd
    }
}

// Screen layout is in unrotated canvas points. Pencil input goes through
// localPoint before hit testing, just like the dimensions and sketch edges.
struct SketchHandles {
    enum Part { case u, v, free, angle, offset }
    let input: ProfileEdit
    let center: CGPoint
    let scale: CGFloat
    let normal: CGPoint
    var direction: CGPoint {
        let r = (Double(input.value) ?? 0) * .pi / 180
        return CGPoint(x:cos(r),y:-sin(r))
    }
    func point(_ vector: CGPoint, _ distance: CGFloat) -> CGPoint {
        CGPoint(x:center.x + vector.x*distance, y:center.y + vector.y*distance)
    }
    var knobs: [(Part,CGPoint)] {
        switch input.tool {
        case .translate, .linearPattern:
            return [(.free,center),(.u,CGPoint(x:center.x+64,y:center.y)),
                    (.v,CGPoint(x:center.x,y:center.y-64))]
        case .rotate, .circularPattern:
            return [(.angle,point(direction,62)),(.free,center)]
        case .offset:
            return [(.offset,point(normal,CGFloat(Double(input.value) ?? 0)*scale))]
        default: return []
        }
    }
    func hit(_ p:CGPoint) -> Part? {
        for (part,q) in knobs where hypot(q.x-p.x,q.y-p.y) <= 19 { return part }
        if input.tool == .rotate || input.tool == .circularPattern,
           abs(hypot(p.x-center.x,p.y-center.y)-62) < 11 { return .angle }
        return nil
    }
    func update(_ part:Part, from start:CGPoint, to tip:CGPoint, snapToGrid: Bool = true) -> ProfileEdit {
        var next = input
        let x = (tip.x-start.x)/scale, y = (start.y-tip.y)/scale
        let gridStep = Double(Draft.gridInterval(scale))
        func snapped(_ n:Double) -> String {
            let q = snapToGrid ? Camera.snapToGrid(n, step: gridStep) : n
            return String((q*1000).rounded()/1000)
        }
        func number(_ n:Double) -> String { String((n*1000).rounded()/1000) }
        switch part {
        case .u, .v, .free:
            if part != .v { next.u = snapped((Double(input.u) ?? 0)+x) }
            if part != .u { next.v = snapped((Double(input.v) ?? 0)+y) }
        case .offset:
            let delta = normal.x*x - normal.y*y
            next.value = snapped((Double(input.value) ?? 0)+delta)
        case .angle:
            guard hypot(tip.x-center.x,tip.y-center.y)>8 else { return input }
            let a = atan2(center.y-start.y,start.x-center.x)
            let b = atan2(center.y-tip.y,tip.x-center.x)
            next.value = number((Double(input.value) ?? 0)+atan2(sin(b-a),cos(b-a))*180/Double.pi)
        }
        return next
    }

    func draw(_ ctx: CGContext, active: Part?) {
        ctx.saveGState()
        defer { ctx.restoreGState() }
        ctx.setLineCap(.round)
        func line(_ a:CGPoint,_ b:CGPoint,_ color:UIColor,_ width:CGFloat = SketchStyle.Line.guideWidth) {
            ctx.setStrokeColor(color.cgColor)
            ctx.setLineWidth(width)
            ctx.move(to:a); ctx.addLine(to:b); ctx.strokePath()
        }
        func disk(_ p:CGPoint,_ r:CGFloat,_ color:UIColor) {
            ctx.setFillColor(color.cgColor)
            ctx.fillEllipse(in:CGRect(x:p.x-r,y:p.y-r,width:2*r,height:2*r))
        }
        func arrow(_ p:CGPoint,_ d:CGPoint,_ color:UIColor) {
            for side:CGFloat in [-1,1] {
                line(p,CGPoint(x:p.x-9*d.x+side*6*d.y,y:p.y-9*d.y-side*6*d.x),color,SketchStyle.Line.previewWidth)
            }
        }
        if input.tool == .mirror {
            ctx.setLineDash(phase: 0, lengths: SketchStyle.Line.dashTransform)
            let span = hypot(ctx.boundingBoxOfClipPath.width,ctx.boundingBoxOfClipPath.height)
                + hypot(center.x,center.y)
            line(point(direction,-span),point(direction,span),SketchStyle.Geometry.selected)
            disk(center,SketchStyle.Point.selectedVertexRadius,SketchStyle.Geometry.selected)
            ctx.setLineDash(phase:0,lengths:[])
        }
        for (part,q) in knobs {
            let color:UIColor = active == part ? SketchStyle.Geometry.selected : SketchStyle.Line.helper
            switch part {
            case .angle:
                ctx.setStrokeColor(color.withAlphaComponent(SketchStyle.Line.handleGuideAlpha).cgColor)
                ctx.setLineWidth(SketchStyle.Line.angleArcWidth)
                ctx.strokeEllipse(in:CGRect(x:center.x-62,y:center.y-62,width:124,height:124))
                line(center,q,color)
            case .offset:
                line(center,q,color.withAlphaComponent(0.7))
                let a = point(normal,-26), b = point(normal,26)
                let lo = CGPoint(x:q.x+a.x-center.x,y:q.y+a.y-center.y)
                let hi = CGPoint(x:q.x+b.x-center.x,y:q.y+b.y-center.y)
                line(lo,hi,color,SketchStyle.Line.previewWidth)
                arrow(lo,CGPoint(x:-normal.x,y:-normal.y),color)
                arrow(hi,normal,color)
            case .u, .v:
                let axis:UIColor = active == part ? SketchStyle.Geometry.selected
                    : (part == .u ? SketchStyle.Line.axisX : SketchStyle.Line.axisY)
                let dir = part == .u ? CGPoint(x:1,y:0) : CGPoint(x:0,y:-1)
                line(point(dir,10),q,axis,SketchStyle.Line.previewWidth)
                arrow(q,dir,axis)
                continue
            case .free: break
            }
            disk(q,SketchStyle.Point.transformRingRadius,SketchStyle.Point.ring)
            disk(q,SketchStyle.Point.transformRadius,color)
            if part == .free { disk(q,SketchStyle.Point.vertexRadius,SketchStyle.Point.ring) }
        }
    }
}


extension ProfileEdit {
    static func frame(_ draft:Draft, _ pick:SketchPick, single:Bool = false) -> rad_tool_frame? {
        guard draft.profiles.indices.contains(pick.contour), pick.index >= 0 else { return nil }
        var source = Draft()
        let profile = draft.profiles[pick.contour]
        if pick.kind == .edge, profile.chain.indices.contains(pick.index),
           profile.isSpline(pick.index) { return nil }
        var edge = pick.kind == .edge ? pick.index : 0
        if single && !profile.isCircle {
            guard pick.kind == .edge, profile.chain.indices.contains(edge) else { return nil }
            var segment = profile.chain[edge]
            segment.restart = nil
            source.profiles = [SketchProfile(start:profile.from(edge),chain:[segment])]
            edge = 0
        } else {
            source.profiles = [profile]
        }
        let (profiles,segments) = SharedSelection.geometry(source)
        var p = profiles[0]
        var result = rad_tool_frame()
        guard rad_tool_frame_v1(&p,segments,UInt32(segments.count),UInt32(edge),&result) == 1 else { return nil }
        return result
    }

    mutating func chooseAxis(_ draft:Draft, _ pick:SketchPick) -> Bool {
        guard tool == .mirror, pick.kind == .edge, let frame = Self.frame(draft,pick),
              frame.straight != 0 else { return false }
        u = String(frame.anchor.u)
        v = String(frame.anchor.v)
        value = String(frame.angle_degrees)
        return true
    }

    func handles(_ draft:Draft, scale:CGFloat, project:(SketchUV)->CGPoint) -> SketchHandles? {
        let source = pattern?.sources.first.map { SketchPick(kind:.edge,contour:$0,index:0) }
        guard tool != .trim, let selected = source ?? draft.picks.last,
              let frame = Self.frame(draft,selected,single:singleEdge),
              let x = Double(u), let y = Double(v), let amount = Double(value),
              x.isFinite, y.isFinite, amount.isFinite else { return nil }
        var anchor = SketchUV(u:x,v:y)
        switch tool {
        case .translate, .linearPattern, .offset:
            let p = draft.profiles[selected.contour]
            var base = SketchUV(u:frame.anchor.u,v:frame.anchor.v)
            if selected.kind == .vertex, selected.index < p.vertexCount { base = p.vertex(selected.index) }
            if (p.isCircle || p.ellipse != nil) && tool != .offset { base = p.start }
            anchor = tool == .offset ? base : SketchUV(u:base.u+x,v:base.v+y)
        default: break
        }
        return SketchHandles(input:self,center:project(anchor),scale:scale,
                             normal:CGPoint(x:frame.normal.u,y:-frame.normal.v))
    }
}
