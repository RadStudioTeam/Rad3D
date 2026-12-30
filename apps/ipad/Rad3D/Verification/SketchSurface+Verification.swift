// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import UIKit

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
extension SketchSurface {
    func replay(_ trace: DragReplay.Trace,_ source: Draft,shared: Bool,base: UInt64) -> DragReplay.Result? {
        var result = DragReplay.Result()
        var current = source
        var preview: Draft?
        model = Binding(get:{ current },set:{ current = $0 })
        moving = Binding(get:{ preview },set:{ preview = $0 })
        onMove = { result.commands.append($0) }
        revision = base
        sharedEnabled = shared
        sharedHitEnabled = shared
        for event in trace.events {
            switch event.phase {
            case "down":
                ink = [event.point]
                drag = dragTarget(event.point,time:event.time)
                guard let drag, (drag.shared != nil) == shared else { return nil }
            case "move":
                moveGeometry(to:event.point,finish:false,time:event.time)
                result.previews.append(preview?.profiles)
                result.snaps.append(dragSnap?.target)
            case "up":
                moveGeometry(to:event.point,finish:true,time:event.time)
                cancel()
            case "cancel": cancel()
            default: return nil
            }
        }
        guard drag == nil, preview == nil, current.profiles == source.profiles else { return nil }
        result.picks = current.picks
        return result
    }

    static func verifySlotHandles() -> Bool {
        let a = SketchUV(u:-20,v:0), b = SketchUV(u:20,v:0)
        guard let straight = SketchPrimitive.slot.profile(from:a,to:b,width:12),
              let minor = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:12),widthPoint:SketchUV(u:0,v:18)),
              let major = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:-30),widthPoint:SketchUV(u:0,v:-36))
              else { return false }
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.id = 1
        sample.snap = false
        sample.rotation = 0.4
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        var broken = straight
        broken.chain[1].through?.u += 2
        guard SlotGuide(broken) == nil else { return false }
        for var p in [straight,minor,major] {
            p.construction = true
            guard let g = SlotGuide(p), abs(g.width-12) < 1e-6,
                  g.adjusting(p,width:0) == nil, g.adjusting(p,length:-1) == nil,
                  g.adjusting(p,degrees:g.degrees+360) == p,
                  let shortened = g.adjusting(p,length:24), let sg = SlotGuide(shortened),
                  abs(sg.length-24) < 1e-6, abs(sg.radius-g.radius) < 1e-6, shortened.isConstruction else { return false }
            if g.curved {
                guard g.adjusting(p,width:g.radius*2) == nil, g.adjusting(p,sweepDegrees:359) == nil,
                      g.adjusting(p,sweepDegrees:360) == nil, g.adjusting(p,radius:4) == nil,
                      let sized = g.adjusting(p,radius:35), let rg = SlotGuide(sized),
                      abs(rg.radius-35) < 1e-6, abs(rg.sweep-g.sweep) < 1e-6 else { return false }
            }
            sample.profiles = [p]
            sample.picks = [SketchPick(kind:.edge,contour:0,index:0)]
            let k = Double(view.scale)
            for h in g.handles {
                let expected: SketchProfile?
                switch h {
                case .center: expected = g.adjusting(p,center:SketchUV(u:6,v:7))
                case .width: expected = g.adjusting(p,width:16)
                case .start,.end: expected = g.adjusting(p,length:g.length*0.8)
                case .rotation: expected = g.adjusting(p,degrees:32)
                case .radius: expected = g.adjusting(p,radius:35)
                case .sweep: expected = g.adjusting(p,sweepDegrees:105)
                }
                guard let expected, let target = SlotGuide(expected) else { return false }
                let start = g.point(h,scale:k)
                guard g.hit(start,scale:k) == h else { return false }
                let pen = view.screenPointForVertex(target.point(h,scale:k).point)
                view.ink = [view.screenPointForVertex(start.point)]
                view.slotHandle = h
                var writes = [SketchCommand]()
                view.onMove = { writes.append($0) }
                view.moveSketchPoint(0,to:pen,finish:false)
                guard let preview = view.primitivePreview?.profiles.first, let actual = SlotGuide(preview),
                      sample.profiles == [p], writes.isEmpty, preview.isConstruction, preview.closed,
                      actual.center.distance(to:target.center) < 1e-6, abs(actual.width-target.width) < 1e-6,
                      abs(actual.length-target.length) < 1e-6, abs(actual.radius-target.radius) < 1e-6,
                      abs(actual.sweep-target.sweep) < 1e-6, abs(actual.angle-target.angle) < 1e-6 else { return false }
                view.moveSketchPoint(0,to:pen,finish:true)
                view.cancel()
                guard writes.count == 1, writes[0].action == "reshape", writes[0].profiles == [preview],
                      view.primitivePreview == nil else { return false }
            }
            var committed = false
            view.onMove = { _ in committed = true }
            view.slotHandle = .width
            view.ink = [view.screenPointForVertex(g.point(.width,scale:k).point)]
            view.moveSketchPoint(0,to:view.screenPointForVertex(g.center.point),finish:true)
            view.cancel()
            guard !committed, view.primitivePreview == nil else { return false }
        }
        return true
    }

    static func verifyLabels() -> Bool {
        let size = CGSize(width:820,height:1080)
        for y:CGFloat in [-72,85] {
            let tips = DimensionDrawing().linear(.zero,CGPoint(x:240,y:0),
                label:CGRect(x:100,y:y-24,width:80,height:48))
            guard tips.0 == CGPoint(x:0,y:y), tips.1 == CGPoint(x:240,y:y) else { return false }
        }
        let key = DimensionKey.shape(0)
        var sample = Draft()
        sample.id = 1
        sample.rotation = 0.59
        sample.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        sample.picks = []
        sample.showAllMeasurements = true
        let origin = CGPoint(x:325,y:240)
        let shift = CGPoint(x:122,y:-57)
        sample.labelOffsets[key] = sample.labelVector(shift,canvas:size)
        guard let point = sample.labelPoint(key,from:origin,canvas:size),
              hypot(point.x-origin.x-shift.x,point.y-origin.y-shift.y) < 1e-6 else { return false }
        for width:CGFloat in [375,540,820,1180] {
            let canvas = CGSize(width:width,height:720)
            let m = SketchStyle.Dimension.Metrics(canvas,scaled:24)
            let layout = SketchStyle.Dimension.Grid(canvas:canvas,metrics:m,widths:[98,116,105,118,127])
            guard layout.cell.height >= 48, layout.cell.width >= 88,
                  layout.size.width <= width-2*m.railInset(canvas)+0.1, layout.rows*layout.columns >= 5 else { return false }
        }
        let view = SketchSurface(frame:CGRect(origin:.zero,size:size))
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        sample.labelOffsets = [:]
        func paint() {
            _ = UIGraphicsImageRenderer(size:size).image { context in
                view.drawConstraints(ctx:context.cgContext,draft:sample)
            }
        }
        paint()
        guard let firstMark = view.marks.first, firstMark.frame.height >= 44 else { return false }

        var tapped: (Int, Int)?
        view.onDimensionTap = { tapped = ($0, $1) }
        let original = sample
        let tapDown = CGPoint(x:firstMark.frame.midX,y:firstMark.frame.midY)
        view.labelDrag = (firstMark,tapDown,nil)
        view.moveMark(CGPoint(x:tapDown.x+2,y:tapDown.y+1),finish:false)
        view.moveMark(CGPoint(x:tapDown.x+2,y:tapDown.y+1),finish:true)
        view.cancel()
        guard tapped?.0 == firstMark.contour, tapped?.1 == firstMark.edge, sample == original else { return false }
        view.onDimensionTap = nil

        paint()
        guard let previewMark = view.marks.first(where:{ $0.key == firstMark.key }) else { return false }
        let down = CGPoint(x:previewMark.frame.midX,y:previewMark.frame.midY)
        let end = CGPoint(x:down.x+120,y:down.y+70)
        view.labelDrag = (previewMark,down,nil)
        view.moveMark(end,finish:false)
        paint()
        guard sample == original,
              let liveMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(liveMark.frame.midX-end.x,liveMark.frame.midY-end.y) < 0.5,
              view.mark(at:end)?.key == firstMark.key else { return false }
        view.cancel()
        guard sample == original, view.labelDrag == nil else { return false }

        paint()
        guard let commitMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(commitMark.frame.midX-down.x,commitMark.frame.midY-down.y) < 1e-6 else { return false }
        view.labelDrag = (commitMark,down,nil)
        view.moveMark(end,finish:true)
        view.cancel()
        paint()
        guard sample.profiles == original.profiles, view.mark(at:down) == nil,
              view.mark(at:end)?.key == firstMark.key,
              let restored = sample.labelPoint(firstMark.key,from:commitMark.anchor,canvas:size),
              hypot(restored.x-end.x,restored.y-end.y) < 1e-6 else { return false }

        let p = view.pivot, a = sample.rotation
        let baseAnchor = view.screen(sample.profiles[0].midpoint(0))
        let dx = baseAnchor.x-p.x, dy = baseAnchor.y-p.y
        let expectedAnchor = CGPoint(x:p.x+dx*cos(a)-dy*sin(a),y:p.y+dx*sin(a)+dy*cos(a))
        guard let committedMark = view.marks.first(where:{ $0.key == firstMark.key }),
              hypot(committedMark.anchor.x-expectedAnchor.x,committedMark.anchor.y-expectedAnchor.y) < 1e-6 else { return false }

        var clean = Draft()
        clean.id = 2
        clean.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        clean.showAllMeasurements = false
        clean.picks = []
        sample = clean
        paint()
        guard view.marks.isEmpty else { return false }
        guard let cleanMid = clean.profiles.first?.midpoint(0) else { return false }
        let hiddenPoint = view.viewPoint(view.screen(cleanMid),rotation:clean.rotation)
        guard view.mark(at: hiddenPoint) == nil else { return false }
        clean.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
        sample = clean
        paint()
        guard let selectedEdge = EdgeMeasurements(clean) else { return false }
        let inspector = SketchInspector(draft:clean,edge:selectedEdge,scaled:24,save:{ _, _ in },open:{ _, _, _ in })
        let inspectorPoint = inspector.location(.length,size)
        guard view.marks.isEmpty,
              inspectorPoint.x >= 44, inspectorPoint.x <= size.width - 44,
              inspectorPoint.y >= 44, inspectorPoint.y <= size.height - 44 else { return false }
        clean.picks = []
        sample = clean
        paint()
        guard view.marks.isEmpty,
              view.mark(at: inspectorPoint) == nil,
              view.mark(at: CGPoint(x: size.width/2, y: size.height/2)) == nil else { return false }
        clean.showAllMeasurements = true
        sample = clean
        paint()
        guard let shownMark = view.marks.first,
              view.mark(at: CGPoint(x: shownMark.frame.midX, y: shownMark.frame.midY))?.key == shownMark.key else { return false }

        var rich = Draft()
        rich.id = 3
        rich.addSegment(from:SketchUV(u:-30,v:-15),to:SketchUV(u:30,v:-15),through:nil)
        rich.profiles.append(SketchProfile(start:SketchUV(u:20,v:25),radius:10))
        rich.constraints = [SketchConstraint(id:1,kind:.horizontal,contour:0,edge:0),
                            SketchConstraint(id:2,kind:.length,contour:0,edge:0,value:60)]
        rich.picks = []
        rich.showRelations = true
        rich.showDimensions = true
        rich.showAllMeasurements = true
        view.primitiveBadge = ("R 12.5",CGPoint(x:260,y:220))
        for angle:CGFloat in [0,0.73,-1.9,2.6] {
            rich.rotation = angle
            sample = rich
            view.maxBadgeTilt = 0
            _ = UIGraphicsImageRenderer(size:size).image { _ in view.draw(view.bounds) }
            guard view.maxBadgeTilt < 1e-6,
                  view.marks.contains(where:{ $0.key == DimensionKey.edge(0,0,.length) }),
                  view.marks.contains(where:{ $0.key == DimensionKey.edge(1,0,.radius) }),
                  let lengthMark = view.marks.first(where:{ $0.key == DimensionKey.edge(0,0,.length) }) else { return false }
            let baseMid = view.screen(rich.profiles[0].midpoint(0))
            let mdx = baseMid.x-p.x, mdy = baseMid.y-p.y
            let expectedMid = CGPoint(x:p.x+mdx*cos(angle)-mdy*sin(angle),y:p.y+mdx*sin(angle)+mdy*cos(angle))
            let union = view.marks.reduce(into: CGRect.null) { $0 = $0.union($1.frame) }
            let outside = CGPoint(x: union.maxX + 40, y: union.maxY + 40)
            guard hypot(lengthMark.anchor.x-expectedMid.x,lengthMark.anchor.y-expectedMid.y) < 1e-6,
                  view.mark(at: CGPoint(x: lengthMark.frame.midX, y: lengthMark.frame.midY)) != nil,
                  view.mark(at: outside) == nil else { return false }
        }
        view.primitiveBadge = nil
        guard verifyPointCoordinateLabels() else { return false }
        return true
    }

    static func verifySplineModeConversion() -> Bool {
        let a = SketchUV(u: -10, v: -4), b = SketchUV(u: 14, v: 8)
        let h1 = SketchUV(u: -2, v: 12), h2 = SketchUV(u: 8, v: -14)
        var d = Draft()
        d.profiles = [SketchProfile(start: a, chain: [SketchSegment(
            end: b, spline: [], splineKind: "fit",
            splineHandles: [a, h1, h2, b])])]
        let fitSamples = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard d.setSplineMode(.control, contour: 0, edge: 0),
              d.profiles[0].splineMode(edge: 0) == .control,
              d.profiles[0].chain[0].splineKind == "control",
              (d.profiles[0].chain[0].splineHandles ?? []).isEmpty,
              d.profiles[0].splineFullPoints(0).count == 4 else { return false }
        let controlSamples = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard fitSamples.count == controlSamples.count,
              zip(fitSamples, controlSamples).allSatisfy({ $0.distance(to: $1) < 1e-6 }) else { return false }
        guard d.setSplineMode(.fit, contour: 0, edge: 0),
              d.profiles[0].splineMode(edge: 0) == .fit,
              d.profiles[0].chain[0].splineKind == "fit",
              d.profiles[0].splineFullPoints(0).count == 2 else { return false }
        let roundTrip = d.profiles[0].splineSamples(edge: 0, steps: 32)
        guard fitSamples.count == roundTrip.count,
              zip(fitSamples, roundTrip).allSatisfy({ $0.distance(to: $1) < 1e-6 }) else { return false }

        var multi = Draft()
        guard let firstPick = multi.applySplineStroke(mode: .fit, stroke: [
            SketchUV(u: 0, v: 0), SketchUV(u: 12, v: 15),
            SketchUV(u: 26, v: -6), SketchUV(u: 40, v: 10)]),
              multi.applySplineStroke(mode: .fit, stroke: [
                SketchUV(u: 40, v: 10), SketchUV(u: 52, v: 24), SketchUV(u: 64, v: 4)],
              target: firstPick, atEnd: true) != nil,
              multi.profiles[0].splineFullPoints(0).count >= 3 else { return false }
        let before = multi.profiles[0].splineSamples(edge: 0, steps: 64)
        guard multi.setSplineMode(.control, contour: 0, edge: 0),
              multi.profiles[0].chain[0].splineKind == "control4",
              multi.profiles[0].splineMode(edge: 0) == .control else { return false }
        let after = multi.profiles[0].splineSamples(edge: 0, steps: 64)
        guard let f0 = before.first, let f1 = before.last, let a0 = after.first, let a1 = after.last,
              f0.distance(to: a0) < 1e-6, f1.distance(to: a1) < 1e-6 else { return false }
        guard multi.setSplineMode(.fit, contour: 0, edge: 0),
              multi.profiles[0].splineMode(edge: 0) == .fit,
              let back0 = multi.profiles[0].splineSamples(edge: 0, steps: 64).first,
              back0.distance(to: f0) < 1e-6 else { return false }
        return true
    }

    static func verifyBlankTap() -> Bool {
        let size = CGSize(width:820,height:1080)
        var d = Draft()
        d.addSegment(from:SketchUV(u:-20,v:0),to:SketchUV(u:20,v:0),through:nil)
        d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        d.hint = "已选直线"
        d.showDimensions = false
        let profileCount = d.profiles.count
        let view = SketchSurface(frame:CGRect(origin:.zero,size:size))
        view.model = Binding(get:{ d },set:{ d = $0 })
        view.primitive = .circle
        let firstTap = SketchUV(u:4,v:6)
        let baseA = SketchUV(u:4,v:6), baseB = SketchUV(u:18,v:9)
        view.firstTap = firstTap
        view.constructionBase = (baseA,baseB)
        view.selectedRegion = 2
        var regionEvents = [Int?]()
        view.onRegionTap = { regionEvents.append($0) }
        var strokeCount = 0, toolTapCount = 0
        view.onStroke = { _ in strokeCount += 1 }
        view.onToolTap = { _, _ in toolTapCount += 1 }

        let blank = CGPoint(x:36,y:42)
        guard view.pick(at:blank) == nil else { return false }
        view.handleFingerBlankTap(at:blank)
        guard d.picks.isEmpty, d.hint.isEmpty, d.profiles.count == profileCount,
              view.selectedRegion == nil, regionEvents.count == 1, regionEvents.last! == nil,
              view.firstTap == firstTap,
              view.constructionBase?.0 == baseA, view.constructionBase?.1 == baseB,
              view.primitive == .circle, strokeCount == 0, toolTapCount == 0 else { return false }

        d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let mid = view.screen(d.profiles[0].midpoint(0))
        view.clearAtBlank(mid)
        return d.picks.count == 1 && regionEvents.count == 1
    }

    static func verifyRectangleHandles() -> Bool {
        let zero = SketchUV(u:0,v:0), end = SketchUV(u:40,v:20)
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.id = 1
        sample.snap = false
        sample.rotation = 0.63
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        guard SketchStyle.canvasSuffix("mm").isEmpty, SketchStyle.canvasSuffix("°") == "°",
              let diagonal = SketchPrimitive.rectangle.profile(from:zero,to:end),
              let centered = SketchPrimitive.centerRectangle.profile(from:zero,to:end),
              let three = SketchPrimitive.threeRectangle.through(zero,end,SketchUV(u:12,v:-24)) else { return false }
        var skewed = diagonal
        skewed.chain[0].end.u += 3
        guard RectangleGuide(skewed) == nil else { return false }
        for p in [diagonal,centered,three] {
            guard let rect = RectangleGuide(p), rect.adjusting(p,length:0) == nil,
                  rect.adjusting(p,width:-1) == nil, rect.adjusting(p,degrees:rect.degrees+360) == p,
                  let resized = rect.adjusting(p,length:18,width:50,degrees:72),
                  let check = RectangleGuide(resized), abs(check.length-18) < 1e-7, abs(check.width-50) < 1e-7,
                  abs(check.degrees-72) < 1e-7, check.winding == rect.winding else { return false }
            sample.profiles = [p]
            sample.picks = [SketchPick(kind:.edge,contour:0,index:1)]
            let k = Double(view.scale)
            for handle in rect.handles {
                var writes = [SketchCommand]()
                view.onMove = { writes.append($0) }
                let down = rect.point(handle,scale:k)
                guard rect.hit(down,scale:k) == handle else { return false }
                view.rectangleHandle = handle
                view.ink = [view.screenPointForVertex(down.point)]
                let target: SketchUV
                switch handle {
                case .center: target = SketchUV(u:rect.center.u+7,v:rect.center.v-12)
                case .rotation: target = SketchUV(u:rect.center.u,v:rect.center.v+30)
                default: target = SketchUV(u:down.u+(down.u-rect.center.u)/2,v:down.v+(down.v-rect.center.v)/2)
                }
                let pen = view.screenPointForVertex(target.point)
                view.moveSketchPoint(0,to:pen,finish:false)
                guard let preview = view.primitivePreview?.profiles.first, let g = RectangleGuide(preview),
                      writes.isEmpty, sample.profiles == [p], g.winding == rect.winding,
                      g.center.distance(to:handle == .center ? target : rect.center) < 1e-7 else { return false }
                var l = rect.length, w = rect.width
                switch handle {
                case .side(let i): if i % 2 == 0 { w *= 1.5 } else { l *= 1.5 }
                case .corner: l *= 1.5; w *= 1.5
                default: break
                }
                guard abs(g.length-l) < 1e-7, abs(g.width-w) < 1e-7,
                      abs(g.degrees-(handle == .rotation ? 90 : rect.degrees)) < 1e-7 else { return false }
                view.moveSketchPoint(0,to:pen,finish:true)
                view.cancel()
                guard writes.count == 1, writes[0].profiles == [preview], view.primitivePreview == nil else { return false }
            }
            view.rectangleHandle = .side(1)
            view.ink = [view.screenPointForVertex(rect.point(.side(1),scale:k).point)]
            var committed = false
            view.onMove = { _ in committed = true }
            view.moveSketchPoint(0,to:view.screenPointForVertex(rect.center.point),finish:true)
            view.cancel()
            guard !committed, view.primitivePreview == nil, sample.profiles == [p] else { return false }
        }
        return true
    }

    static func verifyPrimitiveGestures() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720))
        var sample = Draft()
        sample.snap = false
        sample.id = 1
        view.model = Binding(get:{ sample },set:{ sample = $0 })
        var commits = 0
        view.onStroke = { sample = $0; commits += 1 }
        let a = CGPoint(x:250,y:210), b = CGPoint(x:420,y:210)
        view.primitive = .slot
        view.beginPrimitive(.slot,at:a)
        view.updatePrimitive(.slot,at:b,finish:true)
        view.cancel()
        guard commits == 0, view.constructionBase != nil else { return false }
        let width = CGPoint(x:350,y:240)
        view.beginPrimitive(.slot,at:width)
        view.updatePrimitive(.slot,at:width,finish:true)
        view.cancel()
        guard commits == 1, sample.profiles.first?.closed == true else { return false }
        view.primitive = .point
        let point = CGPoint(x:650,y:420)
        view.beginPrimitive(.point,at:point)
        view.updatePrimitive(.point,at:point,finish:true)
        view.cancel()
        guard commits == 2, view.pick(at:point) == SketchPick(kind:.vertex,contour:1,index:0) else { return false }
        view.primitive = .rectangle
        view.beginPrimitive(.rectangle,at:a)
        view.updatePrimitive(.rectangle,at:width,finish:false)
        guard view.primitivePreview?.profiles.count == 3 else { return false }
        view.cancel()
        guard commits == 2 && sample.profiles.count == 2 && view.primitivePreview == nil else { return false }
        func stroke(_ tool: SketchPrimitive, _ p: CGPoint, _ q: CGPoint) {
            view.primitive = tool
            view.beginPrimitive(tool,at:p)
            view.updatePrimitive(tool,at:q,finish:true)
            view.cancel()
        }
        stroke(.threeCircle,a,a)
        stroke(.threeCircle,b,b)
        stroke(.threeCircle,CGPoint(x:300,y:210),CGPoint(x:300,y:210))
        guard commits == 2, view.constructionBase != nil else { return false }
        stroke(.threeCircle,width,width)
        guard commits == 3, sample.profiles.last?.isCircle == true else { return false }
        stroke(.threeRectangle,a,b)
        stroke(.threeRectangle,width,width)
        guard commits == 4, sample.profiles.last?.closed == true else { return false }
        stroke(.arcSlot,a,b)
        stroke(.arcSlot,width,width)
        guard commits == 4, view.arcPoint != nil else { return false }
        stroke(.arcSlot,CGPoint(x:350,y:255),CGPoint(x:350,y:255))
        guard commits == 5, sample.profiles.last?.closed == true else { return false }
        stroke(.ellipse,point,CGPoint(x:720,y:450))
        guard commits == 6, let p = sample.profiles.last, let oval = p.ellipse,
              p.chain.isEmpty, p.closed else { return false }
        let boundary = oval.point(0.53,center:p.start)
        guard oval.distance(boundary,center:p.start) < 1e-8,
              view.pick(at:view.screen(boundary)) == SketchPick(kind:.circle,contour:5,index:0) else { return false }
        let end = CGPoint(x:310,y:130), side = CGPoint(x:290,y:240)
        stroke(.threeEllipse,a,a)
        stroke(.threeEllipse,end,end)
        stroke(.threeEllipse,a,a)
        guard commits == 6, view.constructionBase != nil else { return false }
        stroke(.threeEllipse,side,side)
        guard commits == 7, let e = sample.profiles.last?.ellipse,
              abs(e.x-2*e.y) < 1e-7, e.setting(.minor,to:e.x*3) == nil,
              let resized = e.setting(.major,to:80)?.setting(.minor,to:22)?.setting(.rotation,to:45),
              resized.x == 40, resized.y == 11, abs(resized.angle - .pi/4) < 1e-8 else { return false }
        let center = SketchUV(u:2,v:5), rim = SketchUV(u:5,v:9)
        for n in SketchPrimitive.polygonCounts {
            for inner in [false,true] {
                guard let poly = SketchPrimitive.polygon(n,incircle:inner).profile(from:center,to:rim),
                      let guide = poly.polygonGuide, guide.center.distance(to:center) < 1e-8,
                      abs(guide.radius-5) < 1e-8, poly.chain.count == n else { return false }
                let hit = inner ? SketchUV(u:(poly.start.u+poly.to(0).u)/2,v:(poly.start.v+poly.to(0).v)/2) : poly.start
                guard hit.distance(to:rim) < 1e-8,
                      guide.adjusting(poly,diameter:0) == nil,
                      guide.adjusting(poly,degrees:guide.degrees+360) == poly,
                      let changed = guide.adjusting(poly,center:rim,diameter:30,degrees:-45),
                      let check = changed.polygonGuide, check.inner == inner,
                      check.center.distance(to:rim) < 1e-8, abs(check.radius-15) < 1e-8,
                      abs(check.degrees+45) < 1e-8 else { return false }
                let bySide = guide.adjusting(poly, sideLength: 20)
                guard let bySide, let sideGuide = bySide.polygonGuide,
                      abs(sideGuide.sideLength - 20) < 1e-7 else { return false }
                sample.profiles = [poly]
                sample.rotation = 0.42
                sample.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                guard let dimTarget = sample.dimensionTarget, abs(dimTarget.value - 2*guide.radius) < 1e-8,
                      view.lengthDimensionGeometry(poly,edge:0) == nil else { return false }
                for handle in PolygonGuide.Handle.allCases {
                    var writes = [SketchCommand]()
                    view.onMove = { writes.append($0) }
                    let origin = guide.point(handle,scale:Double(view.scale))
                    view.polygonHandle = guide.hit(origin,scale:Double(view.scale))
                    view.ink = [view.screenPointForVertex(origin.point)]
                    let target = SketchUV(u:center.u-10,v:center.v)
                    let pen = view.screenPointForVertex(target.point)
                    view.moveSketchPoint(0,to:pen,finish:false)
                    guard writes.isEmpty, sample.profiles == [poly],
                          let preview = view.primitivePreview?.profiles.first,
                          let g = preview.polygonGuide else { return false }
                    let expected = handle == .center ? target : center
                    guard g.center.distance(to:expected) < 1e-7,
                          abs(g.radius-(handle == .diameter ? 10 : 5)) < 1e-7,
                          abs(cos(g.angle)-(handle == .rotation ? -1 : 0.6)) < 1e-7 else { return false }
                    view.moveSketchPoint(0,to:pen,finish:true)
                    view.cancel()
                    guard writes.count == 1, writes.first?.action == "reshape",
                          writes.first?.profiles == [preview], view.primitivePreview == nil else { return false }
                }
            }
        }
        guard SketchPrimitive.polygon(7).profile(from:center,to:rim) == nil else { return false }
        guard verifyPointAndVertexDrags() else { return false }
        guard verifySolverAssistedDrag() else { return false }
        guard verifyTrimLimitations() else { return false }
        guard verifyProjectionAndDrawing(), verifyInputOwnership(), verifyStrokeLiftProtection() else { return false }
        return true
    }

    func verifyLinePlacement() -> Bool {
        var sample = Draft()
        sample.id = 1
        sample.name = "端点吸附"
        sample.rotation = .pi/2
        sample.offset = CGSize(width:13,height:-9)
        sample.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:20,v:0),through:SketchUV(u:10,v:10))
        sample.addSegment(from:SketchUV(u:30,v:0),to:SketchUV(u:45,v:0),through:nil)
        sample.addCircle(center:SketchUV(u:10,v:30),radius:5)
        model = Binding(get:{ sample },set:{ sample = $0 })
        func rotated(_ x: CGFloat,_ y: CGFloat) -> CGPoint {
            let p = screen(CGPoint(x:x,y:y))
            return CGPoint(x:pivot.x-(p.y-pivot.y),y:pivot.y+(p.x-pivot.x))
        }
        var rectangle = Draft()
        let corners = [SketchUV(u:0,v:0),SketchUV(u:20,v:0),SketchUV(u:20,v:10),SketchUV(u:0,v:10)]
        for i in 0..<4 { rectangle.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil) }
        guard rectangle.profiles[0].chain.indices.filter(rectangle.profiles[0].liesOnAxis) == [0,3],
              !sample.profiles[0].liesOnAxis(0) else { return false }
        rectangle.picks = [SketchPick(kind:.edge,contour:0,index:1)]
        var offset = ProfileEdit(.offset)
        let chainKnob = offset.handles(rectangle,scale:scale,project:screen)?.knobs.first?.1
        offset.setSingle(true,draft:rectangle)
        guard offset.singleEdge, Double(offset.value) == -2, let prior = chainKnob,
              let singleKnob = offset.handles(rectangle,scale:scale,project:screen)?.knobs.first?.1,
              hypot(prior.x-singleKnob.x,prior.y-singleKnob.y)<1e-6 else { return false }
        let linePick = SketchPick(kind:.edge,contour:1,index:0)
        sample.picks = [linePick]
        var result: ProfileEdit?
        onHandle = { result = $0 }
        toolInput = ProfileEdit(.translate)
        // With grid snap on (gridStep == 2 at default 720pt canvas), handle drags
        // quantize to the active grid unit.
        startHandle(rotated(37.5+64/scale,0))
        moveHandle(rotated(40.5+64/scale,4))
        guard result?.u == "4.0", result?.v == "0" else { return false }
        cancel()
        sample.snap = false
        startHandle(rotated(37.5+64/scale,0))
        moveHandle(rotated(40.5+64/scale,4))
        guard result?.u == "3.0", result?.v == "0" else { return false }
        cancel()
        toolInput = ProfileEdit(.offset)
        startHandle(rotated(37.5,2))
        moveHandle(rotated(40.5,-1))
        guard result?.value == "-1.0" else { return false }
        cancel()
        startHandle(rotated(31,0))
        moveHandle(rotated(31,4))
        guard result?.value == "4.0", handleDrag?.original.value == "2" else { return false }
        cancel()
        sample.snap = true
        toolInput = ProfileEdit(.rotate)
        startHandle(rotated(62/scale,0))
        moveHandle(rotated(0,62/scale))
        guard result?.value == "180.0" else { return false }
        cancel()
        var mirror = ProfileEdit(.mirror)
        guard mirror.chooseAxis(sample,linePick), Double(mirror.value) == 0,
              Double(mirror.u) == 37.5, !mirror.chooseAxis(sample,SketchPick(kind:.edge,contour:0,index:0)),
              !mirror.chooseAxis(sample,SketchPick(kind:.circle,contour:2,index:0)) else { return false }
        onHandle = nil
        toolInput = nil
        sample.picks = []
        guard dragTarget(rotated(37,0)) == nil else { return false }
        selectSketch(screenPoint:rotated(10,10))
        guard dragTarget(rotated(0,0))?.motion?.handlePoint == SketchUV(u:0,v:0),
              dragTarget(rotated(20,0))?.motion?.handlePoint == SketchUV(u:20,v:0),
              dragTarget(rotated(10,0))?.resize == false,
              dragTarget(rotated(10,10))?.resize == true else { return false }
        var frame: Draft?
        var committed: SketchCommand?
        moving = Binding(get:{ frame },set:{ frame = $0 })
        onMove = { committed = $0 }
        // Live canvas always installs the solver preview. Circles carry an
        // automatic radius constraint, so this drag must still snap.
        onSolverMovePreview = { source, command in
            Rad3DCoreBridge.solveSketchPreviewIsolated(source, command: command)
        }
        drag = dragTarget(rotated(19,0))
        moveGeometry(to:rotated(29.5,0),finish:false)
        guard frame?.profiles[0].end == sample.profiles[1].start, dragSnap != nil else { return false }
        moveGeometry(to:rotated(28,3),finish:true)
        guard committed?.profiles == frame?.profiles else { return false }
        cancel()
        moving = nil; onMove = nil
        selectSketch(screenPoint:rotated(37,0))
        selectSketch(screenPoint:rotated(15,30))
        guard sample.picks.count == 3, dragTarget(rotated(10,10))?.resize == false,
              dragTarget(rotated(37,0))?.edge?.pick.contour == 1,
              dragTarget(rotated(10,30))?.edge?.circle == true,
              dragTarget(rotated(50,50)) == nil else { return false }
        selectSketch(screenPoint:rotated(37,0))
        guard sample.picks.count == 2, dragTarget(rotated(37,0)) == nil else { return false }
        guard clearsSelection(at: rotated(50,50)), !clearsSelection(at: rotated(37,0)) else { return false }
        let beforeBlank = sample.profiles
        clearAtBlank(rotated(37,0))
        guard sample.picks.count == 2 else { return false }
        clearAtBlank(rotated(50,50))
        clearAtBlank(rotated(50,50))
        guard sample.picks.isEmpty, sample.profiles == beforeBlank, !sample.paused else { return false }
        model = nil
        let a = CGPoint(x:7.21,y:13.72), b = CGPoint(x:48.61,y:21.38)
        let (start,end,kind) = lineGeometry(screen(a),screen(b))
        let (_,sloped,_) = lineGeometry(screen(a),screen(CGPoint(x:90.3,y:17.72)))
        let (_,origin,_) = lineGeometry(screen(a),screen(CGPoint(x:0.1,y:0.1)))
        guard gridStep == 2, start == CGPoint(x:8,y:14), end == CGPoint(x:48,y:22),
              kind == nil, sloped.y == 18, origin == .zero else { return false }
        sample = Draft()
        sample.scale = 10
        sample.snap = false
        model = Binding(get:{ sample },set:{ sample = $0 })
        defer { model = nil }
        guard gridStep == 0.2, SketchUV(world(screen(a))).distance(to: SketchUV(a)) < 1e-7 else { return false }
        sample.snap = true
        // Verify granular snap options: grid, sketch guide lines, sketch guide points, 3D guide points, distant edges.
        sample.snapOptions = SketchSnapOptions(grid: false, sketchGuideLines: false, sketchGuidePoints: false, guidePoints3D: false, distantEdges: false)
        guard SketchUV(world(screen(a))).distance(to: SketchUV(a)) < 1e-7 else { return false }
        sample.snapOptions.sketchGuideLines = true
        let axisAligned = world(screen(CGPoint(x: 15.3, y: 0.05)))
        guard abs(axisAligned.y) < 1e-6, liveSnapGuide != nil else { return false }
        sample.snapOptions.sketchGuideLines = false
        sample.distantOutline = [CGPoint(x: 30, y: 10), CGPoint(x: 30, y: 20)]
        let withoutDistant = world(screen(CGPoint(x: 30.05, y: 15.2)))
        guard abs(withoutDistant.x - 30.05) < 1e-6 else { return false }
        sample.snapOptions.distantEdges = true
        let withDistant = world(screen(CGPoint(x: 30.05, y: 15.2)))
        guard abs(withDistant.x - 30) < 1e-6, abs(withDistant.y - 15.2) < 1e-6 else { return false }
        sample.snapOptions = SketchSnapOptions()
        sample.distantOutline = []
        let aligned = screen(CGPoint(x: 18.1, y: 13.72))
        let constrained = lineGeometry(screen(a), aligned)
        sample.automaticRelations = false
        let unconstrained = lineGeometry(screen(a), aligned)
        guard constrained.2 == .horizontal, unconstrained.2 == nil,
              constrained.0 == unconstrained.0, constrained.1 == unconstrained.1 else { return false }
        sample.automaticRelations = true
        sample.id = 1
        sample.addCircle(center: SketchUV(u: 10, v: 10), radius: 3)
        sample.picks = [SketchPick(kind: .circle, contour: 0, index: 0)]
        guard let move = dragTarget(screen(CGPoint(x:10,y:10)))?.motion,
              let result = move.update(from: SketchUV(u:10,v:10), to: SketchUV(u:12.04,v:11.6),
                                       tolerance: Double(11/scale), previous:nil, gridStep:Double(gridStep))
        else { return false }
        return (result.snap?.target.distance(to: SketchUV(u:12,v:11.6)) ?? 1) < 1e-9 &&
            result.command.profiles?.first?.radius == 3
    }

    func verifySharedSelection() -> String? {
        var sample = Draft()
        sample.rotation = 0.37
        sample.scale = 1.4
        sample.offset = CGSize(width:-23,height:17)
        sample.center = CGPoint(x:30,y:10)
        sample.profiles = [
            SketchProfile(start:SketchUV(u:0,v:0),chain:[
                SketchSegment(end:SketchUV(u:20,v:0)),
                SketchSegment(end:SketchUV(u:20,v:20)),
                SketchSegment(end:SketchUV(u:0,v:0))]),
            SketchProfile(start:SketchUV(u:50,v:10),radius:5),
            SketchProfile(start:SketchUV(u:60,v:0),chain:[
                SketchSegment(end:SketchUV(u:70,v:0)),
                SketchSegment(end:SketchUV(u:90,v:0),through:SketchUV(u:80,v:10)),
                SketchSegment(end:SketchUV(u:100,v:0))]),
            SketchProfile(start:SketchUV(u:0,v:30),chain:[
                SketchSegment(end:SketchUV(u:10,v:30)),
                SketchSegment(end:SketchUV(u:40,v:40),restart:SketchUV(u:30,v:30))]),
            SketchProfile(start:SketchUV(u:130,v:50),ellipse:SketchEllipse(x:14,y:6,angle:0.45)),
            SketchProfile(start:SketchUV(u:-40,v:80),ellipse:SketchEllipse(x:5,y:11,angle:-0.7))
        ]
        model = Binding(get:{ sample },set:{ sample = $0 })
        let saved = sharedHitEnabled
        defer { sharedHitEnabled = saved; model = nil }
        func viewPoint(_ uv: SketchUV) -> CGPoint {
            let base = screen(uv)
            let dx = base.x-pivot.x, dy = base.y-pivot.y
            return CGPoint(x:pivot.x+dx*cos(sample.rotation)-dy*sin(sample.rotation),
                           y:pivot.y+dx*sin(sample.rotation)+dy*cos(sample.rotation))
        }
        var probes: [CGPoint] = []
        let worlds = [
            SketchUV(u:20,v:0), SketchUV(u:20.5,v:0.3), SketchUV(u:10,v:0),
            SketchUV(u:10,v:0.8), SketchUV(u:0,v:0), SketchUV(u:20,v:20),
            SketchUV(u:55,v:10), SketchUV(u:50,v:10), SketchUV(u:53,v:10),
            SketchUV(u:80,v:10), SketchUV(u:70,v:0), SketchUV(u:90,v:0),
            SketchUV(u:30,v:30), SketchUV(u:35,v:35), SketchUV(u:200,v:200),
            SketchUV(u:130,v:50), SketchUV(u:130+14*cos(0.45),v:50+14*sin(0.45)),
            SketchUV(u:130-6*sin(0.45),v:50+6*cos(0.45)), SketchUV(u:126,v:53),
            SketchUV(u:-40,v:80), SketchUV(u:-40+5*cos(-0.7),v:80+5*sin(-0.7)),
            SketchUV(u:-40-11*sin(-0.7),v:80+11*cos(-0.7))
        ]
        for world in worlds {
            let base = viewPoint(world)
            for dx in [-9,-4,0,4,9] {
                for dy in [-9,-4,0,4,9] {
                    probes.append(CGPoint(x:base.x+CGFloat(dx),y:base.y+CGFloat(dy)))
                }
            }
        }
        for x in stride(from:0.0,through:Double(bounds.width),by:37.0) {
            for y in stride(from:0.0,through:Double(bounds.height),by:41.0) {
                probes.append(CGPoint(x:x,y:y))
            }
        }
        for vertices in [true,false] {
            sharedHitEnabled = false
            let legacy = probes.map { pick(at:$0,vertices:vertices) }
            sharedHitEnabled = true
            for index in probes.indices {
                let sharedPick = pick(at:probes[index],vertices:vertices)
                if sharedPick != legacy[index] {
                    return "pick vertices=\(vertices) point=\(probes[index]) legacy=\(String(describing:legacy[index])) shared=\(String(describing:sharedPick))"
                }
            }
            if vertices {
                let kinds = Set(legacy.compactMap { $0?.kind })
                if !(kinds.contains(.vertex) && kinds.contains(.edge) && kinds.contains(.circle)) {
                    return "pick kinds \(kinds)"
                }
            }
        }
        let ellipseRim = viewPoint(SketchUV(u:130+14*cos(0.45),v:50+14*sin(0.45)))
        for enabled in [false,true] {
            sharedHitEnabled = enabled
            let centreHit = pick(at:viewPoint(SketchUV(u:130,v:50)),vertices:true)
            let rimHit = pick(at:ellipseRim,vertices:false)
            let secondRim = pick(at:viewPoint(SketchUV(u:-40+5*cos(-0.7),v:80+5*sin(-0.7))),vertices:false)
            let expectedCentre = SketchPick(kind:.circle,contour:4,index:0)
            let expectedSecond = SketchPick(kind:.circle,contour:5,index:0)
            if centreHit != expectedCentre || rimHit != expectedCentre || secondRim != expectedSecond {
                return "ellipse probe missed shared=\(enabled) centre=\(String(describing:centreHit)) rim=\(String(describing:rimHit)) second=\(String(describing:secondRim))"
            }
        }
        let taps = [
            viewPoint(SketchUV(u:20,v:0)), viewPoint(SketchUV(u:10,v:0)),
            viewPoint(SketchUV(u:80,v:10)), viewPoint(SketchUV(u:55,v:10)),
            viewPoint(SketchUV(u:20,v:0)), viewPoint(SketchUV(u:200,v:200))
        ]
        func selectionSequence(shared: Bool) -> ([[SketchPick]],[String])? {
            var current = sample
            current.picks = []
            model = Binding(get:{ current },set:{ current = $0 })
            sharedHitEnabled = shared
            var picks: [[SketchPick]] = []
            var hints: [String] = []
            for tap in taps {
                selectSketch(screenPoint:tap)
                picks.append(current.picks)
                hints.append(current.hint)
            }
            return (picks,hints)
        }
        guard let legacy = selectionSequence(shared:false),
              let shared = selectionSequence(shared:true) else { return "selection sequence nil" }
        if legacy.0 != shared.0 { return "picks legacy=\(legacy.0) shared=\(shared.0)" }
        if legacy.1 != shared.1 { return "hints differ" }
        if shared.0.map(\.count) != [1,2,3,4,3,0] { return "counts \(shared.0.map(\.count))" }
        guard shared.0[0].first?.kind == .vertex,
              shared.0[1].last?.kind == .edge,
              shared.0[2].last?.kind == .edge,
              shared.0[3].last?.kind == .circle,
              !shared.0[4].contains(shared.0[0][0]) else { return "selection kinds \(shared.0)" }
        return nil
    }

    func verifySharedMeasure() -> String? {
        var sample = Draft()
        sample.profiles = [
            SketchProfile(start:SketchUV(u:0,v:0),chain:[
                SketchSegment(end:SketchUV(u:20,v:0)),
                SketchSegment(end:SketchUV(u:20,v:20)),
                SketchSegment(end:SketchUV(u:0,v:0))]),
            SketchProfile(start:SketchUV(u:50,v:10),radius:5),
            SketchProfile(start:SketchUV(u:0,v:30),chain:[
                SketchSegment(end:SketchUV(u:10,v:30)),
                SketchSegment(end:SketchUV(u:40,v:40),restart:SketchUV(u:30,v:30))]),
            SketchProfile(start:SketchUV(u:60,v:0),chain:[
                SketchSegment(end:SketchUV(u:70,v:0)),
                SketchSegment(end:SketchUV(u:90,v:0),through:SketchUV(u:80,v:10)),
                SketchSegment(end:SketchUV(u:100,v:0))])
        ]
        func measured(_ pick: SketchPick, _ check: (EdgeMeasurements) -> String?) -> String? {
            sample.picks = [pick]
            guard let edge = EdgeMeasurements(sample) else { return "no measurement for \(pick)" }
            guard edge.sharedBacked else { return "legacy fallback for \(pick)" }
            return check(edge)
        }
        let lineIssue = measured(SketchPick(kind:.edge,contour:0,index:0)) { edge in
            guard edge.a == SketchUV(u:0,v:0), edge.b == SketchUV(u:20,v:0),
                  edge.center == nil, abs(edge.value(.length)-20) < 1e-9,
                  abs(edge.value(.direction)) < 1e-9,
                  edge.point(.middle) == SketchUV(u:10,v:0),
                  edge.point(.center) == SketchUV(u:0,v:0) else { return "line measure" }
            return nil
        }
        if let issue = lineIssue { return issue }
        let circleIssue = measured(SketchPick(kind:.circle,contour:1,index:0)) { edge in
            guard edge.circle, edge.center == SketchUV(u:50,v:10),
                  abs(edge.radius-5) < 1e-9, abs(edge.value(.sweep)-360) < 1e-9,
                  abs(edge.value(.arcLength)-10 * .pi) < 1e-9,
                  edge.point(.center) == SketchUV(u:50,v:10) else { return "circle measure" }
            return nil
        }
        if let issue = circleIssue { return issue }
        let arcIssue = measured(SketchPick(kind:.edge,contour:3,index:1)) { edge in
            let middle = edge.point(.middle)
            guard edge.arc, edge.center == SketchUV(u:80,v:0),
                  abs(edge.radius-10) < 1e-9, abs(edge.value(.sweep)-180) < 1e-9,
                  abs(edge.value(.arcLength)-10 * .pi) < 1e-9,
                  abs(middle.u-80) < 1e-9, abs(middle.v-10) < 1e-9
            else { return "arc measure" }
            return nil
        }
        if let issue = arcIssue { return issue }
        let restart = SketchPick(kind:.edge,contour:2,index:1)
        sample.picks = [restart]
        guard EdgeMeasurements(sample) == nil, SharedMeasure.measure(sample,pick:restart) == nil
        else { return "restart measure should be unavailable" }
        return nil
    }

    func verifySharedSlot() -> String? {
        guard var slot = SharedSlot.makeDraft(a:SketchUV(u:0,v:0), b:SketchUV(u:40,v:0), width:10),
              slot.profiles.count == 1, slot.profiles[0].closed,
              slot.profiles[0].chain.count == 4,
              slot.profiles[0].isStraight(0), slot.profiles[0].isStraight(2),
              !slot.profiles[0].isStraight(1), !slot.profiles[0].isStraight(3)
        else { return "slot profile" }
        slot.picks = [SketchPick(kind:.edge,contour:0,index:1)]
        guard let arc = EdgeMeasurements(slot), arc.sharedBacked, arc.arc,
              abs(arc.radius-5) < 1e-9 else { return "slot arc measurement" }
        slot.picks = (0..<4).map { SketchPick(kind:.edge,contour:0,index:$0) }
        guard let update = SharedSketchMotion(slot).update(
            from:SketchUV(u:0,v:5), to:SketchUV(u:6,v:2), tolerance:0),
              let profiles = update.command.profiles, profiles.count == 1,
              profiles[0].closed, profiles[0].start == SketchUV(u:6,v:2),
              profiles[0].chain[0].end == SketchUV(u:46,v:2),
              profiles[0].chain[1].through == SketchUV(u:51,v:-3),
              profiles[0].chain[2].end == SketchUV(u:6,v:-8),
              profiles[0].chain[3].end == SketchUV(u:6,v:2)
        else { return "slot group motion" }
        return nil
    }

    static func verifyPointCoordinateLabels() -> Bool {
        let pointUV = SketchUV(u:10, v:20)
        var base = Draft()
        base.id = 17
        base.snap = false
        base.showDimensions = true
        base.addSegment(from:SketchUV(u:-40, v:-35), to:SketchUV(u:-10, v:-35), through:nil)
        base.profiles.append(SketchProfile(start:pointUV, standalonePoint:true))
        let ci = base.profiles.count - 1
        let pick = SketchPick(kind:.vertex, contour:ci, index:0)

        var sample = base
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:820, height:1080))
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        func paint() {
            _ = UIGraphicsImageRenderer(size:view.bounds.size).image { _ in view.draw(view.bounds) }
        }
        for angle: CGFloat in [0, 0.62, -0.8] {
            sample.rotation = angle
            sample.picks = []
            paint()
            guard view.marks.isEmpty,
                  view.mark(at:view.screenPointForVertex(pointUV.point)) == nil else { return false }
        }
        for angle: CGFloat in [0, 0.59, -1.15, 2.3] {
            sample.rotation = angle
            sample.picks = [pick]
            paint()
            guard view.maxBadgeTilt < 1e-6,
                  let xMark = view.marks.first(where:{ $0.key == DimensionKey.coordinate(ci, 0, false) }),
                  let yMark = view.marks.first(where:{ $0.key == DimensionKey.coordinate(ci, 0, true) }),
                  !xMark.frame.intersects(yMark.frame) else { return false }
            let xCenter = CGPoint(x:xMark.frame.midX, y:xMark.frame.midY)
            let yCenter = CGPoint(x:yMark.frame.midX, y:yMark.frame.midY)
            guard view.mark(at:xCenter)?.key == DimensionKey.coordinate(ci, 0, false),
                  view.mark(at:yCenter)?.key == DimensionKey.coordinate(ci, 0, true),
                  view.dimensionPick(at:xCenter) == nil, view.dimensionPick(at:yCenter) == nil,
                  !view.clearsSelection(at:xCenter), !view.clearsSelection(at:yCenter),
                  view.openPointCoordinateMark(at:xCenter), view.pointPadHost != nil else { return false }
            view.cancelPointCoordinateEdit()
            guard view.pointPadHost == nil, sample.profiles == base.profiles else { return false }
        }

        guard base.pointCoordinateCommand(contour:ci, vertex:0, y:false, value:.infinity) == nil,
              base.pointCoordinateCommand(contour:ci, vertex:0, y:false, value:100001) == nil,
              base.pointCoordinateCommand(contour:ci, vertex:3, y:false, value:1) == nil,
              base.pointCoordinateCommand(contour:99, vertex:0, y:false, value:1) == nil,
              let yCommand = base.pointCoordinateCommand(contour:ci, vertex:0, y:true, value:-12.5),
              yCommand.u == 10, yCommand.v == -12.5, yCommand.action == "move" else { return false }

        for size in [CGSize(width:375, height:320), CGSize(width:1024, height:768)] {
            var current = base
            current.picks = [pick]
            let surface = SketchSurface(frame:CGRect(origin:.zero, size:size))
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            var writes = [SketchCommand]()
            surface.onMove = { writes.append($0) }
            let originalProfiles = current.profiles

            surface.beginPointCoordinateEdit(y:false)
            guard let firstHost = surface.pointPadHost,
                  firstHost.view.superview === surface, firstHost.view.isUserInteractionEnabled,
                  firstHost.view.frame.minX >= -1e-6, firstHost.view.frame.minY >= -1e-6,
                  firstHost.view.frame.maxX <= size.width + 1e-6,
                  firstHost.view.frame.maxY <= size.height + 1e-6,
                  surface.pointPadInitialText == "10" else { return false }

            // Switching X -> Y resets the input seed instead of reusing text.
            surface.beginPointCoordinateEdit(y:true)
            guard let secondHost = surface.pointPadHost, secondHost !== firstHost,
                  firstHost.view.superview == nil, surface.pointPadInitialText == "20" else { return false }
            surface.beginPointCoordinateEdit(y:false)
            guard surface.pointPadInitialText == "10" else { return false }

            for bad in ["abc", "", "nan", "inf", "100001", "-100001"] {
                guard !surface.submitPointCoordinateEdit(bad) else { return false }
            }
            guard writes.isEmpty, surface.pointPadHost != nil else { return false }
            guard surface.submitPointCoordinateEdit("35"), writes.count == 1,
                  surface.pointPadHost == nil, current.profiles == originalProfiles else { return false }
            let cmd = writes[0]
            guard cmd.action == "move", cmd.id == current.id, cmd.contour == ci, cmd.vertex == 0,
                  cmd.u == 35, cmd.v == 20, cmd.points == nil else { return false }

            surface.beginPointCoordinateEdit(y:true)
            guard surface.pointPadHost != nil else { return false }
            surface.cancelPointCoordinateEdit()
            guard surface.pointPadHost == nil, writes.count == 1,
                  current.profiles == originalProfiles else { return false }

            // External selection, revision and geometry changes close without commit.
            surface.beginPointCoordinateEdit(y:false)
            current.picks = []
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
            current.picks = [pick]
            surface.beginPointCoordinateEdit(y:false)
            surface.revision += 1
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
            surface.beginPointCoordinateEdit(y:false)
            current.profiles[ci].start.u = 33
            surface.model = Binding(get:{ current }, set:{ current = $0 })
            guard surface.pointPadHost == nil, writes.count == 1 else { return false }
        }
        return true
    }

    static func verifyPointAndVertexDrags() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        var sample = Draft()
        sample.id = 11
        sample.snap = false
        sample.center = CGPoint(x:30, y:20)
        sample.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:20, v:0), through:nil)
        sample.profiles.append(SketchProfile(start:SketchUV(u:30, v:20), standalonePoint:true))
        let pointPick = SketchPick(kind:.vertex, contour:1, index:0)
        let lineEndPick = SketchPick(kind:.vertex, contour:0, index:1)
        sample.picks = [pointPick]
        let original = sample.profiles
        var movingFrame: Draft?
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        view.moving = Binding(get:{ movingFrame }, set:{ movingFrame = $0 })
        var moves = [SketchCommand]()
        var strokes = 0
        view.onMove = { moves.append($0) }
        view.onStroke = { _ in strokes += 1 }

        let pointScreen = view.screenPointForVertex(SketchUV(u:30, v:20).point)
        let endScreen = view.screenPointForVertex(SketchUV(u:20, v:0).point)
        guard view.dragTarget(pointScreen)?.edge == nil, view.dragTarget(endScreen)?.edge == nil else { return false }

        // Single selected standalone point drag.
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        let movedScreen = CGPoint(x:pointScreen.x + 36, y:pointScreen.y - 24)
        view.moveGeometry(to:movedScreen, finish:false)
        guard let firstPreview = movingFrame, firstPreview.profiles != original,
              sample.profiles == original, moves.isEmpty, strokes == 0 else { return false }
        view.moveGeometry(to:movedScreen, finish:true)
        guard moves.count == 1, moves[0].action == "reshape",
              moves[0].profiles == firstPreview.profiles else { return false }
        view.cancel()
        guard movingFrame == nil, sample.profiles == original, strokes == 0 else { return false }

        // System-style cancel discards preview and never calls onMove.
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        view.moveGeometry(to:CGPoint(x:pointScreen.x + 60, y:pointScreen.y + 50), finish:false)
        guard movingFrame != nil, moves.count == 1 else { return false }
        view.cancel()
        guard movingFrame == nil, moves.count == 1, sample.profiles == original else { return false }

        // Tap below drag threshold toggles selection without writing geometry.
        sample.picks = [pointPick]
        view.drag = view.dragTarget(pointScreen)
        view.ink = [pointScreen]
        view.moveGeometry(to:CGPoint(x:pointScreen.x + 1, y:pointScreen.y + 1), finish:true)
        view.cancel()
        guard moves.count == 1, sample.profiles == original, strokes == 0 else { return false }

        // Selected line endpoint .vertex moves via vertex motion, not freehand ink.
        sample.picks = [lineEndPick]
        view.drag = view.dragTarget(endScreen)
        view.ink = [endScreen]
        let lineTip = CGPoint(x:endScreen.x + 12, y:endScreen.y - 30)
        view.moveGeometry(to:lineTip, finish:false)
        guard let linePreview = movingFrame, linePreview.profiles != original else { return false }
        view.moveGeometry(to:lineTip, finish:true)
        guard moves.count == 2, moves[1].profiles == linePreview.profiles,
              moves[1].profiles?[1] == original[1], strokes == 0 else { return false }
        view.cancel()

        // Multi-selected vertices translate together preserving relative offset.
        sample.picks = [pointPick, lineEndPick]
        view.drag = view.dragTarget(pointScreen)
        guard view.drag?.source.picks.count == 2, view.drag?.edge == nil else { return false }
        view.ink = [pointScreen]
        let groupTip = CGPoint(x:pointScreen.x - 30, y:pointScreen.y + 20)
        view.moveGeometry(to:groupTip, finish:false)
        guard let groupPreview = movingFrame else { return false }
        let d0a = groupPreview.profiles[0].vertex(1).distance(to: original[0].vertex(1))
        let d1a = groupPreview.profiles[1].vertex(0).distance(to: original[1].vertex(0))
        let p0 = groupPreview.profiles[0].vertex(1), p1 = groupPreview.profiles[1].vertex(0)
        let b0 = original[0].vertex(1), b1 = original[1].vertex(0)
        guard d0a > 1, abs(d0a - d1a) < 1e-6,
              (p0.u - b0.u).isFinite, abs((p0.u - b0.u) - (p1.u - b1.u)) < 1e-6,
              abs((p0.v - b0.v) - (p1.v - b1.v)) < 1e-6 else { return false }
        view.moveGeometry(to:groupTip, finish:true)
        guard moves.count == 3, moves[2].profiles == groupPreview.profiles else { return false }
        view.cancel()

        sample.picks = []
        guard view.dragTarget(pointScreen) == nil else { return false }
        return true
    }

    static func verifySolverAssistedDrag() -> Bool {
        do {
            func encoded(_ command: SketchCommand) throws -> String {
                let data = try JSONEncoder().encode(command)
                guard let text = String(data:data, encoding:.utf8) else { throw CocoaError(.coderInvalidValue) }
                return text
            }
            func snapshots(_ bridge: Rad3DCoreBridge) throws -> [SketchSnapshot] {
                let text = try bridge.sketchesJSON()
                return try JSONDecoder().decode([SketchSnapshot].self, from:Data(text.utf8))
            }
            func snapshot(_ bridge: Rad3DCoreBridge, id: Int32) throws -> SketchSnapshot {
                guard let found = try snapshots(bridge).first(where:{ $0.id == id }) else { throw CocoaError(.coderInvalidValue) }
                return found
            }
            func sameProfiles(_ a: [SketchProfile], _ b: [SketchProfile], tolerance: Double) -> Bool {
                guard a.count == b.count else { return false }
                for (pa, pb) in zip(a, b) {
                    guard pa.vertexCount == pb.vertexCount, pa.chain.count == pb.chain.count,
                          abs(pa.radius - pb.radius) <= tolerance else { return false }
                    for vi in 0..<pa.vertexCount where pa.vertex(vi).distance(to:pb.vertex(vi)) > tolerance { return false }
                    for i in pa.chain.indices {
                        switch (pa.chain[i].through, pb.chain[i].through) {
                        case (nil, nil): continue
                        case let (ma?, mb?): if ma.distance(to:mb) > tolerance { return false }
                        default: return false
                        }
                    }
                }
                return true
            }

            let root = Rad3DCoreBridge()
            var initial = Draft()
            initial.name = "约束拖动自检"
            initial.id = 0
            initial.snap = false
            initial.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:40, v:0), through:nil)
            initial.addSegment(from:SketchUV(u:0, v:20), to:SketchUV(u:40, v:20), through:nil)
            guard initial.profiles.count == 2 else { return false }
            var put = SketchCommand.put(initial)
            put.id = 0
            put.support = nil
            let s1 = try root.sketchCommand(encoded(put), revision:root.revision())
            let stored = try snapshots(s1)
            guard stored.count == 1 else { return false }
            var constrained = Draft(snapshot:stored[0])
            constrained.picks = [SketchPick(kind:.edge, contour:0, index:0),
                                 SketchPick(kind:.edge, contour:1, index:0)]
            guard let parallel = constrained.makeConstraint(.parallel) else { return false }
            let session = try s1.sketchCommand(encoded(.addConstraint(constrained.id, parallel)),
                                              revision:s1.revision())
            let sourceSnap = try snapshot(session, id:constrained.id)
            var source = Draft(snapshot:sourceSnap)
            source.snap = false
            source.picks = [SketchPick(kind:.vertex, contour:0, index:1)]
            guard source.needsSolverDrag, source.constraints.count == 1 else { return false }

            let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
            var bound = source
            view.model = Binding(get:{ bound }, set:{ bound = $0 })
            var movingFrame: Draft?
            view.moving = Binding(get:{ movingFrame }, set:{ movingFrame = $0 })
            view.revision = session.revision()
            var moves = [SketchCommand]()
            var strokes = 0
            view.onMove = { moves.append($0) }
            view.onStroke = { _ in strokes += 1 }

            let seedUV = source.profiles[0].vertex(1)
            let startScreen = view.screenPointForVertex(seedUV.point)
            let targetUV = SketchUV(u:seedUV.u + 9, v:seedUV.v + 7)
            let targetScreen = view.screenPointForVertex(targetUV.point)

            // Reproduce the old failure: local H/V-only motion yields a reshape
            // that violates parallel and is rejected by the core.
            let originUV = SketchUV(view.unsnappedWorld(startScreen))
            let tipUV = SketchUV(view.unsnappedWorld(targetScreen))
            guard let naive = SharedSketchMotion(source).update(from:originUV, to:tipUV, tolerance:0,
                                                                 previous:nil, gridStep:0) else { return false }
            if (try? session.sketchCommand(encoded(naive.command), revision:session.revision())) != nil { return false }

            let sourceJSON = try session.sketchesJSON()
            var refuseNext = false
            var lastTargetCommand: SketchCommand?
            view.onSolverMovePreview = { sourceDraft, command in
                if refuseNext { return nil }
                lastTargetCommand = command
                return session.solveSketchPreview(command, baseRevision:session.revision())
            }

            guard let target = view.dragTarget(startScreen), target.edge == nil else { return false }
            view.drag = target
            view.ink = [startScreen]
            view.moveGeometry(to:targetScreen, finish:false)
            guard let preview1 = movingFrame, preview1.profiles != source.profiles,
                  moves.isEmpty, strokes == 0 else { return false }
            let afterPreviewJSON = try session.sketchesJSON()
            guard afterPreviewJSON == sourceJSON else { return false }
            guard preview1.profiles[0].vertex(1).distance(to:targetUV) < 1e-4 else { return false }

            // Parallel residual of preview must hold and reshape candidate must pass check().
            let a0 = preview1.profiles[0].from(0), b0 = preview1.profiles[0].to(0)
            let a1 = preview1.profiles[1].from(0), b1 = preview1.profiles[1].to(0)
            let crossResidual = abs((b0.u - a0.u)*(b1.v - a1.v) - (b0.v - a0.v)*(b1.u - a1.u)) /
                max(1e-9, a0.distance(to:b0) * a1.distance(to:b1))
            guard crossResidual < 1e-6 else { return false }
            var directReshape = SketchCommand.put(preview1)
            directReshape.action = "reshape"
            guard (try? session.sketchCommand(encoded(directReshape),
                                             revision:session.revision())) != nil else { return false }

            // Isolated helper used by ContentView one-line closure gives same result.
            guard let lastTargetCommand,
                  let isolated = Rad3DCoreBridge.solveSketchPreviewIsolated(source, command:lastTargetCommand),
                  sameProfiles(isolated.profiles, preview1.profiles, tolerance:1e-5) else { return false }

            view.moveGeometry(to:targetScreen, finish:true)
            guard moves.count == 1, moves[0].action == "reshape", strokes == 0 else { return false }
            let afterLiftJSON = try session.sketchesJSON()
            guard afterLiftJSON == sourceJSON else { return false }
            view.cancel()
            guard movingFrame == nil, moves.count == 1 else { return false }

            // Committing captured command to the unchanged source session succeeds
            // and matches preview; one undo restores the exact pre-drag sketch.
            guard let committedSession = try? session.sketchCommand(encoded(moves[0]),
                                                                     revision:session.revision()) else { return false }
            let committedSnap = try snapshot(committedSession, id:source.id)
            guard sameProfiles(committedSnap.profiles, preview1.profiles, tolerance:1e-6) else { return false }
            do { _ = try committedSession.undo() } catch { return false }
            let undoneSnap = try snapshot(committedSession, id:source.id)
            guard undoneSnap.profiles == sourceSnap.profiles,
                  undoneSnap.constraints == sourceSnap.constraints else { return false }

            // Infeasible target -> solver returns nil: last valid preview stays on
            // screen, source session untouched, lift commits that valid preview.
            bound = source
            movingFrame = nil
            refuseNext = false
            guard let target2 = view.dragTarget(startScreen) else { return false }
            view.drag = target2
            let midScreen = view.screenPointForVertex(SketchUV(u:seedUV.u + 5, v:seedUV.v + 3).point)
            view.moveGeometry(to:midScreen, finish:false)
            guard let lastGood = movingFrame, lastGood.profiles != source.profiles,
                  moves.count == 1 else { return false }
            refuseNext = true
            let badScreen = view.screenPointForVertex(SketchUV(u:seedUV.u + 400, v:seedUV.v + 300).point)
            view.moveGeometry(to:badScreen, finish:false)
            guard moves.count == 1, movingFrame?.profiles == lastGood.profiles else { return false }
            view.moveGeometry(to:badScreen, finish:true)
            guard moves.count == 2, moves[1].profiles == lastGood.profiles else { return false }
            view.cancel()
            refuseNext = false
            guard movingFrame == nil else { return false }
            let finalSourceJSON = try session.sketchesJSON()
            guard finalSourceJSON == sourceJSON else { return false }

            var invalidMove = SketchCommand(action:"move", id:source.id)
            invalidMove.contour = 0; invalidMove.vertex = 99; invalidMove.u = 0; invalidMove.v = 0
            guard session.solveSketchPreview(invalidMove, baseRevision:session.revision()) == nil else { return false }

            // removeConstraint removes only on candidate success and restores DOF.
            guard let parallelID = sourceSnap.constraints.first(where:{ $0.kind == .parallel })?.id else { return false }
            let remove = SketchCommand.removeConstraint(source.id, constraint:parallelID)
            guard let removedSession = try? session.sketchCommand(encoded(remove),
                                                                  revision:session.revision()) else { return false }
            let removedSnap = try snapshot(removedSession, id:source.id)
            guard !removedSnap.constraints.contains(where:{ $0.id == parallelID }),
                  removedSnap.constraints.count == sourceSnap.constraints.count - 1,
                  let dofBefore = sourceSnap.remainingDof, let dofAfter = removedSnap.remainingDof,
                  dofAfter > dofBefore, !Draft(snapshot:removedSnap).needsSolverDrag else { return false }
            let badRemove = SketchCommand.removeConstraint(source.id, constraint:999999)
            if (try? session.sketchCommand(encoded(badRemove), revision:session.revision())) != nil { return false }
            let endJSON = try session.sketchesJSON()
            guard endJSON == sourceJSON else { return false }

            // Radius constraints force the solver drag path. Move snap must
            // still lock a circle center onto a nearby vertex.
            var snapped = Draft()
            snapped.id = 17
            snapped.name = "约束圆吸附"
            snapped.snap = true
            snapped.addSegment(from:SketchUV(u:25, v:12), to:SketchUV(u:40, v:12), through:nil)
            snapped.addCircle(center:SketchUV(u:10, v:20), radius:5)
            snapped.picks = [SketchPick(kind:.circle, contour:1, index:0)]
            guard snapped.needsSolverDrag else { return false }
            let snapView = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
            var snapBound = snapped
            var snapFrame: Draft?
            snapView.model = Binding(get:{ snapBound }, set:{ snapBound = $0 })
            snapView.moving = Binding(get:{ snapFrame }, set:{ snapFrame = $0 })
            snapView.revision = 1
            snapView.onSolverMovePreview = { sourceDraft, command in
                Rad3DCoreBridge.solveSketchPreviewIsolated(sourceDraft, command: command)
            }
            let centerScreen = snapView.screenPointForVertex(SketchUV(u:10, v:20).point)
            let nearScreen = snapView.screenPointForVertex(SketchUV(u:25.4, v:12.1).point)
            guard let snapDrag = snapView.dragTarget(centerScreen) else { return false }
            snapView.drag = snapDrag
            snapView.ink = [centerScreen]
            snapView.moveGeometry(to:nearScreen, finish:false)
            guard let snappedPreview = snapFrame,
                  snappedPreview.profiles[1].start == SketchUV(u:25, v:12),
                  abs(snappedPreview.profiles[1].radius - 5) < 1e-6,
                  snapView.dragSnap?.target == SketchUV(u:25, v:12) else { return false }
            snapView.cancel()

            snapBound.snap = false
            snapFrame = nil
            guard let freeDrag = snapView.dragTarget(centerScreen) else { return false }
            snapView.drag = freeDrag
            snapView.ink = [centerScreen]
            snapView.moveGeometry(to:nearScreen, finish:false)
            guard let freePreview = snapFrame,
                  freePreview.profiles[1].start.distance(to:SketchUV(u:25, v:12)) > 0.2,
                  snapView.dragSnap == nil else { return false }
            snapView.cancel()
            return true
        } catch {
            return false
        }
    }

    static func verifyTrimLimitations() -> Bool {
        var d = Draft()
        d.id = 23
        d.snap = false
        d.addSegment(from:SketchUV(u:-20, v:-20), to:SketchUV(u:20, v:-20), through:nil)
        guard let oval = SketchPrimitive.ellipse.profile(from:SketchUV(u:40, v:20),
                                                         to:SketchUV(u:50, v:26)) else { return false }
        d.profiles.append(oval)
        var fit = Draft()
        guard fit.applySplineStroke(mode:.fit, stroke:[SketchUV(u:0, v:40), SketchUV(u:10, v:48),
                                                       SketchUV(u:25, v:44), SketchUV(u:40, v:52)]) != nil else { return false }
        d.profiles.append(fit.profiles[0])
        var control = Draft()
        guard control.applySplineStroke(mode:.control, stroke:[SketchUV(u:60, v:40), SketchUV(u:72, v:55),
                                                               SketchUV(u:88, v:42), SketchUV(u:100, v:56)]) != nil else { return false }
        d.profiles.append(control.profiles[0])

        let ellipseWord = AppText.text("Ellipse").lowercased()
        let splineWord = AppText.text("Spline").lowercased()
        guard d.trimLimitation(contour:0) == nil,
              let ellipseReason = d.trimLimitation(contour:1), ellipseReason.lowercased().contains(ellipseWord),
              let fitReason = d.trimLimitation(contour:2), fitReason.lowercased().contains(splineWord),
              let controlReason = d.trimLimitation(contour:3), controlReason.lowercased().contains(splineWord),
              d.trimLimitation(contour:nil) == nil else { return false }

        var sample = d
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        var moves = 0, taps = 0, handles = 0
        view.onMove = { _ in moves += 1 }
        view.onToolTap = { _, _ in taps += 1 }
        view.onHandle = { _ in handles += 1 }
        let original = sample.profiles

        let targets: [(SketchUV, Int, String)] = [
            (SketchUV(u:50, v:20), 1, ellipseReason),
            (d.profiles[2].splineSamples(edge:0, steps:24)[12], 2, fitReason),
            (d.profiles[3].splineSamples(edge:0, steps:24)[12], 3, controlReason)
        ]
        for (worldPoint, expectedContour, expectedReason) in targets {
            let screen = view.screenPointForVertex(worldPoint.point)
            let beforeTaps = taps
            guard !view.applyTrim(ProfileEdit(.trim), at:screen),
                  sample.profiles == original, sample.hint == expectedReason,
                  moves == 0, handles == 0, taps == beforeTaps else { return false }
            var explicit = ProfileEdit(.trim)
            explicit.trimPick = SketchPick(kind:expectedContour == 1 ? .circle : .edge,
                                           contour:expectedContour, index:0)
            explicit.hit = worldPoint
            guard explicit.command(d) == nil, !view.applyTrim(explicit),
                  sample.profiles == original, moves == 0, handles == 0,
                  taps == beforeTaps else { return false }
        }

        // Stroke path crossing a spline is also refused before onHandle/onMove.
        let s0 = d.profiles[2].splineSamples(edge:0, steps:24)[12]
        var pathTrim = ProfileEdit(.trim)
        pathTrim.trimPath = [SketchUV(u:s0.u - 1, v:s0.v - 15), SketchUV(u:s0.u + 1, v:s0.v + 15)]
        guard d.trimLimitation(edit:pathTrim) != nil, pathTrim.command(d) == nil,
              !view.applyTrim(pathTrim), sample.profiles == original, moves == 0, handles == 0 else { return false }

        // Ordinary straight line is still allowed to enter normal trim flow.
        var lines = Draft()
        lines.id = 24
        lines.addSegment(from:SketchUV(u:0, v:0), to:SketchUV(u:40, v:0), through:nil)
        var lineSample = lines
        lineSample.picks = []
        let lineView = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        lineView.model = Binding(get:{ lineSample }, set:{ lineSample = $0 })
        var lineTaps = 0, lineMoves = 0
        lineView.onToolTap = { _, _ in lineTaps += 1 }
        lineView.onMove = { _ in lineMoves += 1 }
        guard lines.trimLimitation(contour:0) == nil else { return false }
        var pointTrim = ProfileEdit(.trim)
        pointTrim.trimPick = SketchPick(kind:.edge, contour:0, index:0)
        pointTrim.hit = SketchUV(u:10, v:0)
        guard let command = pointTrim.command(lines), command.action == "trim",
              lineView.applyTrim(pointTrim), lineTaps == 1, lineMoves == 0,
              lineSample.profiles == lines.profiles else { return false }
        lineTaps = 0
        let lineMid = lineView.screenPointForVertex(SketchUV(u:10, v:0).point)
        guard lineView.applyTrim(ProfileEdit(.trim), at:lineMid), lineTaps == 1, lineMoves == 0 else { return false }
        return true
    }

    static func verifyProjectionAndDrawing() -> Bool {
        let view = SketchSurface(frame: CGRect(x: 0, y: 0, width: 720, height: 540))
        var draft = Draft()
        draft.center = CGPoint(x: -4, y: 10)
        draft.offset = CGSize(width: 9, height: -6)
        draft.snap = false
        var writes = 0
        view.model = Binding(get: { draft }, set: { _ in writes += 1 })
        view.onStroke = { _ in writes += 1 }
        view.onMove = { _ in writes += 1 }
        let p = CGPoint(x: 6, y: 12)
        func close(_ a: CGPoint, _ b: CGPoint) -> Bool {
            hypot(a.x - b.x, a.y - b.y) < 1e-7
        }
        for angle in [CGFloat.zero, 0.52, -CGFloat.pi / 3, CGFloat.pi / 2] {
            for zoom in [CGFloat(0.2), 1, 10] {
                draft.rotation = angle
                draft.scale = zoom
                let transform = view.projection
                let screen = view.screenPointForVertex(p)
                if angle == .pi / 2, zoom == 1, !close(screen, CGPoint(x: 378, y: 309)) { return false }
                let anchor = draft.canvasAnchor(view.bounds.size, point: SketchUV(p))
                let delta = CGPoint(x: -33, y: 29)
                guard close(screen, anchor), close(view.unsnappedWorld(screen), p),
                      close(transform.offset(.zero, by: transform.vector(delta)), delta) else { return false }
                let shifted = SketchProjection(draft, bounds: view.bounds.offsetBy(dx: 11, dy: -17))
                guard close(shifted.project(p), CGPoint(x: screen.x + 11, y: screen.y - 17)) else { return false }
            }
        }
        view.ink = [CGPoint(x: 140, y: 80), CGPoint(x: 210, y: 160)]
        view.refreshStrokeFeedback()
        guard let line = view.previewLine else { return false }
        let points = view.ink
        view.tip = "test"
        for _ in 0..<2 {
            _ = UIGraphicsImageRenderer(size: view.bounds.size).image { _ in view.draw(view.bounds) }
        }
        guard let repeated = view.previewLine else { return false }
        guard writes == 0, points == view.ink, view.tip == "test",
              close(line.0, repeated.0), close(line.1, repeated.1) else { return false }
        view.cancel()
        draft = Draft()
        draft.snap = true
        let empty = draft
        guard let pick = draft.applySplineStroke(mode: .fit, stroke: [
            SketchUV(u: 0, v: 40), SketchUV(u: 10, v: 48),
            SketchUV(u: 25, v: 44), SketchUV(u: 40, v: 52)]) else { return false }
        view.splineMode = true
        view.document = ObjectIdentifier(view)
        guard view.input.begin(ObjectIdentifier(view), pencil: true, in: view.inputContext,
                               orbiting: false, navigating: false) else { return false }
        view.splineExtension = (pick, true)
        view.splineMoved = true
        view.ink = [CGPoint(x: 40, y: 52), CGPoint(x: 50, y: 36),
                    CGPoint(x: 60, y: 41), CGPoint(x: 70, y: 24)].map(view.screenPointForVertex)
        view.refreshSplineFeedback()
        guard view.visibleSpline != nil else { return false }
        view.tip = "preserve"
        let snap = view.liveSnapPoint
        for _ in 0..<2 {
            _ = UIGraphicsImageRenderer(size: view.bounds.size).image { _ in view.draw(view.bounds) }
        }
        guard view.tip == "preserve", view.liveSnapPoint == snap, writes == 0 else { return false }
        draft = empty
        view.document = ObjectIdentifier(view.input)
        _ = UIGraphicsImageRenderer(size: view.bounds.size).image { _ in view.draw(view.bounds) }
        return view.visibleSpline == nil && view.splineStrokePoints().isEmpty && writes == 0
    }

    static func verifyInputOwnership() -> Bool {
        let view = SketchSurface(frame: CGRect(x: 0, y: 0, width: 960, height: 720))
        var sample = Draft()
        view.model = Binding(get: { sample }, set: { sample = $0 })
        var writes = 0
        view.onStroke = { _ in writes += 1 }
        view.onMove = { _ in writes += 1 }
        let input = view.input
        let pen = ObjectIdentifier(view)
        let other = ObjectIdentifier(input)
        view.document = pen
        let initial = view.inputContext
        guard let pan = view.panGesture, let pinch = view.pinchGesture, let rotate = view.rotateGesture,
              !input.begin(pen, pencil: true, in: initial, orbiting: true, navigating: false),
              !input.begin(pen, pencil: true, in: initial, orbiting: false, navigating: true),
              !input.begin(other, pencil: false, in: initial, orbiting: false, navigating: false),
              input.begin(pen, pencil: true, in: initial, orbiting: false, navigating: false),
              !input.begin(other, pencil: true, in: initial, orbiting: false, navigating: false),
              !view.gestureRecognizerShouldBegin(pan), !view.gestureRecognizerShouldBegin(pinch),
              !view.gestureRecognizerShouldBegin(rotate), !input.owns(other, in: initial) else { return false }
        input.append(.zero, time: 1)
        input.append(CGPoint(x: 0.1, y: 0), time: 2)
        input.append(CGPoint(x: 80, y: 4), time: 1.5)
        input.append(CGPoint(x: 25, y: 0), time: 3)
        guard view.validateStroke(pen), input.ink.count == 2 else { return false }
        view.document = other
        guard !view.validateStroke(pen), !input.active, input.ink.isEmpty else { return false }
        for change in 0..<5 {
            guard input.begin(pen, pencil: true, in: view.inputContext, orbiting: false, navigating: false) else { return false }
            input.append(.zero, time: 1)
            input.append(CGPoint(x: 40, y: 20), time: 2)
            switch change {
            case 0: sample.rotation += 0.5
            case 1: view.revision += 1
            case 2: view.primitive = .circle
            case 3: view.bounds.size.width += 12
            default: view.interruptStroke()
            }
            guard !view.validateStroke(pen), !input.active, input.ink.isEmpty,
                  !view.completeFreehandStroke(tipPoint: .zero), writes == 0 else { return false }
        }
        view.primitive = .slot
        for change in 0..<3 {
            let a = CGPoint(x: 250, y: 210)
            view.beginPrimitive(.slot, at: a)
            view.updatePrimitive(.slot, at: CGPoint(x: 420, y: 210), finish: true)
            view.cancel()
            sample.offset.width += 4
            view.resetConstructionIfNeeded()
            guard view.constructionBase != nil else { return false }
            switch change {
            case 0: view.document = pen
            case 1: sample.id += 1
            default: view.revision += 1
            }
            view.resetConstructionIfNeeded()
            guard view.constructionBase == nil, view.firstTap == nil, view.arcPoint == nil else { return false }
        }
        return sample.profiles.isEmpty && writes == 0
    }

    static func verifyStrokeLiftProtection() -> Bool {
        let view = SketchSurface(frame:CGRect(x:0, y:0, width:960, height:720))
        var sample = Draft()
        view.model = Binding(get:{ sample }, set:{ sample = $0 })
        var strokes = 0, moves = 0
        view.onStroke = { _ in strokes += 1 }
        view.onMove = { _ in moves += 1 }
        let staleArc = PencilStroke.ArcFit(start:CGPoint(x:600, y:100), center:CGPoint(x:600, y:160),
                                           end:CGPoint(x:660, y:160), sweep:CGFloat.pi/2)

        // 9 backtracking traces: 3 directions x net chords 3.3 / 4.1 / 4.7 pt,
        // each with travel >= 9 pt. Shared recognizer and lift both refuse.
        func jitterTrace(chord: Double, angle: Double, origin: CGPoint) -> [CGPoint] {
            let dirX = cos(angle), dirY = sin(angle)
            var pts: [CGPoint] = []
            for i in 0...12 {
                let distance = 18.0 * Double(i)/12.0
                pts.append(CGPoint(x:origin.x + CGFloat(dirX*distance), y:origin.y + CGFloat(dirY*distance)))
            }
            for i in 1...12 {
                let distance = 18.0 + (chord - 18.0) * Double(i)/12.0
                pts.append(CGPoint(x:origin.x + CGFloat(dirX*distance), y:origin.y + CGFloat(dirY*distance)))
            }
            return pts
        }
        let origin = CGPoint(x:700, y:520)
        for angle in [0.0, Double.pi*2/3, -Double.pi*2/3] {
            for chord in [3.3, 4.1, 4.7] {
                let trace = jitterTrace(chord:chord, angle:angle, origin:origin)
                if let _ = PencilStroke.recognize(trace) { return false }
                guard let first = trace.first, let last = trace.last else { return false }
                sample = Draft()
                sample.id = 31
                sample.snap = false
                sample.addSegment(from:SketchUV(u:-80, v:-60), to:SketchUV(u:-60, v:-60), through:nil)
                sample.picks = [SketchPick(kind:.edge, contour:0, index:0)]
                let originalProfiles = sample.profiles
                guard view.pick(at:first) == nil else { return false }
                view.ink = Array(trace.dropLast())
                view.displayedCurve = .arc(staleArc) // stale arc cache must be ignored
                let beforeStrokes = strokes
                let committed = view.completeFreehandStroke(tipPoint:last)
                guard !committed, strokes == beforeStrokes, moves == 0,
                      sample.profiles == originalProfiles, sample.picks.isEmpty,
                      view.displayedCurve == nil else { return false }
                view.cancel()
            }
        }

        // Clean long line with an isolated lift sample jumping back near start.
        sample = Draft()
        sample.id = 32
        sample.snap = false
        sample.automaticRelations = false
        let lineStart = CGPoint(x:200, y:300), lineEnd = CGPoint(x:360, y:300)
        var cleanLine: [CGPoint] = []
        for i in 0...40 {
            cleanLine.append(CGPoint(x:lineStart.x + CGFloat(i)*4, y:lineStart.y))
        }
        let jumpBack = CGPoint(x:lineStart.x + 1, y:lineStart.y + 1)
        view.ink = cleanLine
        view.displayedCurve = .arc(staleArc)
        guard view.completeFreehandStroke(tipPoint:jumpBack) else { return false }
        let expectedStart = SketchUV(view.unsnappedWorld(lineStart))
        let expectedEnd = SketchUV(view.unsnappedWorld(lineEnd))
        let jumpUV = SketchUV(view.unsnappedWorld(jumpBack))
        guard strokes == 1, moves == 0, sample.profiles.count == 1 else { return false }
        let lineProfile = sample.profiles[0]
        guard lineProfile.chain.count == 1, lineProfile.isStraight(0),
              lineProfile.start.distance(to:expectedStart) < 1e-4,
              lineProfile.end.distance(to:expectedEnd) < 1e-4,
              lineProfile.end.distance(to:jumpUV) > 5,
              view.displayedCurve == nil else { return false }
        view.cancel()

        // Stale arc cache followed by shaky straight input commits a straight line.
        sample = Draft()
        sample.id = 33
        sample.snap = false
        sample.automaticRelations = false
        var shakyLine: [CGPoint] = []
        for i in 0...64 {
            let x = 120.0 + Double(i) * (160.0/64.0)
            let y = 500.0 + 1.1 * sin(Double(i)*1.7)
            shakyLine.append(CGPoint(x:CGFloat(x), y:CGFloat(y)))
        }
        guard case .line? = PencilStroke.recognize(shakyLine), let shakyTip = shakyLine.last else { return false }
        view.ink = shakyLine
        view.displayedCurve = .arc(staleArc)
        guard view.completeFreehandStroke(tipPoint:shakyTip) else { return false }
        let shakyExpectedStart = SketchUV(view.unsnappedWorld(shakyLine[0]))
        let shakyExpectedEnd = SketchUV(view.unsnappedWorld(shakyTip))
        guard strokes == 2, sample.profiles.count == 1, sample.profiles[0].isStraight(0),
              sample.profiles[0].chain[0].through == nil,
              sample.profiles[0].start.distance(to:shakyExpectedStart) < 1e-4,
              sample.profiles[0].end.distance(to:shakyExpectedEnd) < 1e-4,
              view.displayedCurve == nil else { return false }
        view.cancel()
        return strokes == 2 && moves == 0
    }
}

// Exercise the same view-space arbitration as Pencil input in --verify-ui-flow.
extension SketchSurface {
    static func verifySplineTargets(_ draft: Draft, contour: Int) -> Bool {
        let view = SketchSurface(frame: CGRect(x: 0, y: 0, width: 900, height: 600))
        var source = draft
        source.rotation = 0.47
        source.offset = CGSize(width: 31, height: -23)
        let edge = SketchPick(kind: .edge, contour: contour, index: 0)
        guard source.picks.isEmpty else { return false }
        view.model = .constant(source)
        let profile = source.profiles[contour]
        let points = profile.splineFullPoints(0)
        guard points.count == 4 else { return false }
        // A shallow arch with a lift-off hook must stay above its chord and
        // progress forward, even when the two endpoint samples are noisy.
        let arch = [SketchUV(u: 0,v: 0), SketchUV(u: -0.4,v: -0.2),
                    SketchUV(u: 5,v: 3), SketchUV(u: 10,v: 4), SketchUV(u: 15,v: 3),
                    SketchUV(u: 20.4,v: -0.2), SketchUV(u: 20,v: 0)]
        let curve = splineCurveSamples([arch.first!, arch.last!], handles: firstFitHandles(arch), kind: .fit)
        guard curve.count > 2, abs(curve[curve.count/2].v - 4) < 0.6,
              curve.allSatisfy({ $0.v >= -1e-8 }),
              zip(curve, curve.dropFirst()).allSatisfy({ $0.u < $1.u }) else { return false }
        // Render a small patch at each unselected interior point. Compare
        // its centre with a reference pixel in the same colour space.
        for point in points.dropFirst().dropLast() {
            let p = view.screenPointForVertex(point.point)
            guard let ctx = CGContext(data: nil, width: 12, height: 12, bitsPerComponent: 8,
                                      bytesPerRow: 48, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue),
                  let data = ctx.data else { return false }
            UIGraphicsPushContext(ctx)
            ctx.saveGState()
            ctx.translateBy(x: 6 - p.x, y: 6 - p.y)
            view.draw(view.bounds)
            ctx.restoreGState()
            ctx.setFillColor(SketchStyle.Geometry.color(for: source.definitionState).cgColor)
            ctx.fill(CGRect(x: 0, y: 0, width: 1, height: 1))
            UIGraphicsPopContext()
            let pixels = data.assumingMemoryBound(to: UInt32.self)
            guard pixels[5 * 12 + 6] == pixels[11 * 12] else { return false }
        }
        func hover(_ point: SketchUV) -> SplineDrag? {
            view.splineEditTarget(at: view.screenPointForVertex(point.point), includeHidden: true)
        }
        for i in points.indices {
            let label = (i == 0 || i == 3) ? AppText.text("Endpoint") : (profile.usesSplineHandles(0) ? AppText.text("Fit point") : AppText.text("Control point"))
            guard let target = hover(points[i]), view.splineLabel(target) == label else { return false }
        }
        if let handles = profile.chain[0].splineHandles, profile.usesSplineHandles(0) {
            for i in 1...2 {
                let slot = i * 2 + 1
                let knot = points[i]
                let arm = handles[slot]
                let r = knot.distance(to: arm)
                guard let handle = hover(arm), view.splineLabel(handle) == AppText.text("Tangent handle"),
                      let aligned = alignedArm(at: knot, opposite: handles[slot-1], length: r),
                      arm.distance(to: aligned) < 1e-7, view.alignedFit(handle) == nil else { return false }
                for active in [slot-1, slot] {
                    let other = active ^ 1
                    let length = handles[other].distance(to: knot)
                    let tip = SketchUV(u: knot.u + 3, v: knot.v + 4)
                    var pair = handles
                    guard moveFitArm(&pair, slot: active, knot: knot, to: tip),
                          pair[active] == tip,
                          abs(pair[other].u - knot.u + 0.6 * length) < 1e-7,
                          abs(pair[other].v - knot.v + 0.8 * length) < 1e-7,
                          handles.indices.allSatisfy({ $0 / 2 == i || pair[$0] == handles[$0] }),
                          !moveFitArm(&pair, slot: active, knot: knot, to: knot) else { return false }
                }
                var bent = source
                var moved = handles
                moved[slot] = SketchUV(u: knot.u - (arm.v-knot.v), v: knot.v + (arm.u-knot.u))
                guard var custom = FitSolution(points, handles),
                      moveFitArm(&moved, slot: slot, knot: knot, to: moved[slot]) else { return false }
                custom.pins[i] = 1
                custom.arms = moved
                guard custom.run(points) else { return false }
                bent.profiles[contour].chain[0].splineHandles = custom.arms
                view.model = .constant(bent)
                for location in [knot, moved[slot]] {
                    guard let target = hover(location), let restored = view.alignedFit(target),
                          let result = restored.profiles[contour].chain[0].splineHandles,
                          result[slot].distance(to: arm) < 1e-7,
                          handles.indices.allSatisfy({ result[$0].distance(to: handles[$0]) < 1e-7 }) else { return false }
                }
                view.model = .constant(source)
            }
        }
        guard view.d.picks.isEmpty else { return false }
        func hit(_ uv: SketchUV) -> SplineEditTarget? {
            view.cancel()
            view.beginSpline(at: view.screenPointForVertex(uv.point))
            return view.splineDrag?.target
        }
        for i in [0, 3] {
            guard hit(points[i]) == nil, view.splineExtension?.pick == edge,
                  view.splineExtension?.atEnd == (i == 3) else { return false }
        }
        guard hit(SketchUV(u: -45, v: -38)) == nil, view.splineExtension == nil else { return false }
        source.picks = [edge]
        view.model = .constant(source)
        let samples = profile.splineSamples(edge: 0, steps: 128)
        let cursor = view.screenPointForVertex(samples[samples.count/2].point)
        guard var inserted = view.insertingPoint(at: cursor), let added = inserted.splinePoint,
              inserted.profiles[contour].splineFullPoints(0).count == 5,
              inserted.removeSplinePoint(added),
              inserted.profiles[contour].splineFullPoints(0) == points else { return false }
        var changes: [SketchCommand] = []
        view.onMove = { changes.append($0) }
        for i in [0, 3] {
            let down = view.screenPointForVertex(points[i].point)
            guard hit(points[i]) != nil, view.splineExtension == nil else { return false }
            view.updateSplineDrag(to: down, finish: true)
            guard changes.isEmpty, hit(points[i]) != nil else { return false }
            let destination = CGPoint(x: down.x + 48, y: down.y - 36)
            view.updateSplineDrag(to: destination, finish: false)
            guard changes.isEmpty else { return false }
            view.cancel()
            guard changes.isEmpty, hit(points[i]) != nil else { return false }
            view.updateSplineDrag(to: destination, finish: true)
            guard changes.count == 1, changes[0].action == "reshape",
                  let moved = changes[0].profiles?[contour] else { return false }
            let after = moved.splineFullPoints(0)
            guard after.count == points.count, after[i] != points[i],
                  points.indices.allSatisfy({ $0 == i || after[$0] == points[$0] }) else { return false }
            if profile.usesSplineHandles(0) {
                guard let arms = moved.chain[0].splineHandles, let auto = FitSolution(after, arms),
                      auto.pins.allSatisfy({ $0 == 0 }) else { return false }
            }
            changes.removeAll()
        }
        var trimmed = source
        guard trimmed.removeSplinePoint(1),
              trimmed.profiles[contour].splineFullPoints(0) == [points[0], points[2], points[3]],
              !profile.usesSplineHandles(0) || trimmed.profiles[contour].chain[0].splineHandles?.count == 6
        else { return false }
        for i in 1...2 {
            if profile.usesSplineHandles(0) {
                guard case let .knot(_, _, index)? = hit(points[i]), index == i,
                      let handles = profile.chain[0].splineHandles else { return false }
                for slot in (2*i)...(2*i+1) {
                    guard case let .handle(_, _, knot, outgoing)? = hit(handles[slot]),
                          knot == i, outgoing == (slot % 2 == 1) else { return false }
                }
            } else {
                guard case let .control(_, _, index)? = hit(points[i]), index == i else { return false }
            }
        }
        return true
    }

    /// Checks the view-only entry state used after tapping a sketch plane:
    /// the origin is centred without discarding the pan/zoom reset, and the
    /// view-realign affordance only reports genuinely rotated canvases.
    static func verifySketchEntryView() -> Bool {
        var draft = Draft()
        draft.outline = [CGPoint(x: -20, y: -10), CGPoint(x: 100, y: 60)]
        draft.center = CGPoint(x: 30, y: 20)
        draft.offset = CGSize(width: 12, height: -8)
        draft.rotation = 0.4
        draft.centerOnSketchOrigin()
        guard draft.center == .zero, draft.offset == .zero, draft.rotation == 0,
              abs(draft.scale - 88.0 / 200.0) < 1e-9 else { return false }

        var blank = Draft()
        blank.center = CGPoint(x: 30, y: 20)
        blank.centerOnSketchOrigin()
        guard blank.center == .zero, blank.scale == 1 else { return false }

        var view = draft
        view.rotation = .pi / 2
        guard view.isViewRotated,
              abs(view.normalizedViewRotation - .pi / 2) < 1e-9 else { return false }
        let scale = view.scale, center = view.center, offset = view.offset
        view.realignView()
        guard view.rotation == 0, view.scale == scale, view.center == center,
              view.offset == offset, !view.isViewRotated else { return false }
        view.rotation = 2 * .pi
        guard !view.isViewRotated else { return false }
        view.rotation = -3 * .pi / 2
        guard abs(view.normalizedViewRotation - .pi / 2) < 1e-9 else { return false }

        // The plane-turn transition lands on a centred, screen-aligned
        // rectangle independent of the source's winding or starting corner.
        let area = CGSize(width: 800, height: 600)
        let quad = [CGPoint(x: 120, y: 90), CGPoint(x: 620, y: 180),
                    CGPoint(x: 560, y: 520), CGPoint(x: 80, y: 470)]
        let aligned = SketchPlaneEntryAnimation.screenTarget(from: quad, size: area)
        let xs = aligned.map(\.x), ys = aligned.map(\.y)
        guard aligned.count == 4,
              aligned.allSatisfy({ $0.x >= 0 && $0.x <= area.width && $0.y >= 0 && $0.y <= area.height }),
              abs(xs.max()! - xs.min()! - 396) < 1e-9,
              abs(ys.max()! - ys.min()! - 396) < 1e-9,
              abs((xs.max()! + xs.min()!) / 2 - area.width / 2) < 1e-9,
              abs((ys.max()! + ys.min()!) / 2 - area.height / 2) < 1e-9 else { return false }
        let wide = SketchPlaneEntryAnimation.screenTarget(from: quad, size: area, aspect: 2)
        let wx = wide.map(\.x).max()! - wide.map(\.x).min()!
        let wy = wide.map(\.y).max()! - wide.map(\.y).min()!
        guard abs(wx / wy - 2) < 1e-9 else { return false }
        guard SketchPlaneEntryAnimation.screenTarget(from: aligned, size: area) == aligned else { return false }
        guard SketchPlaneEntryAnimation.totalDuration > 0.5 else { return false }

        // 3D sketch inspection camera alignment across cardinal and oblique planes.
        let normals: [SIMD3<Double>] = [
            SIMD3(0, 0, 1), SIMD3(0, 0, -1),
            SIMD3(0, -1, 0), SIMD3(0, 1, 0),
            SIMD3(1, 0, 0), SIMD3(-1, 0, 0),
            simd_normalize(SIMD3(1.0, -1.0, 1.0))
        ]
        for n in normals {
            let right = abs(n.x) < 0.99 ? SIMD3<Double>(1, 0, 0) : SIMD3<Double>(0, 1, 0)
            let up = simd_normalize(simd_cross(n, right))
            let u = simd_normalize(simd_cross(up, n))
            let plane = SketchPlane(origin: [0, 0, 0], normal: n.array, right: u.array)
            let cam = Camera.facingSketchPlane(plane)
            let rotated = cam.rotate(n)
            guard abs(rotated.x) < 1e-5, abs(rotated.y) < 1e-5, abs(rotated.z - 1) < 1e-5 else {
                return false
            }
        }
        let xyPlane = SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0])
        let rolledCam = Camera.facingSketchPlane(xyPlane, roll: .pi / 6)
        guard abs(rolledCam.yaw + Float.pi / 6) < 1e-5, abs(rolledCam.tilt) < 1e-5 else {
            return false
        }
        var alignedDraft = Draft(plane: 0)
        alignedDraft.center = CGPoint(x: 15, y: -10)
        alignedDraft.offset = CGSize(width: 24, height: -18)
        alignedDraft.scale = 1.5
        let testMesh = SceneMesh(center: .zero, radius: 50)
        let matchedCam = Camera.matchingSketchDraft(alignedDraft, mesh: testMesh, viewport: area)
        let worldCenter = alignedDraft.plane.world(SketchUV(u: 15, v: -10))
        let projectedCenter = matchedCam.project(worldCenter, mesh: testMesh, viewport: area)
        guard abs(projectedCenter.x - (area.width / 2 + 24)) < 1e-3,
              abs(projectedCenter.y - (area.height / 2 - 18)) < 1e-3 else { return false }
        let expectedPPM = Double(min(area.width, area.height) / 120 * alignedDraft.scale)
        guard abs(matchedCam.pointsPerMM(radius: testMesh.radius, viewport: area) - expectedPPM) < 1e-3 else {
            return false
        }

        // Single-finger 3D orbit recognizer separates cleanly from 2-finger pan/pinch/rotate.
        let surface = SketchSurface(frame: CGRect(origin: .zero, size: area))
        guard let orbit = surface.orbit3DGesture,
              let pan = surface.panGesture,
              let pinch = surface.pinchGesture,
              let rotate = surface.rotateGesture,
              let blank = surface.blankTapGesture else { return false }
        let directOnly = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
        guard orbit.allowedTouchTypes == directOnly,
              orbit.minimumNumberOfTouches == 1,
              orbit.maximumNumberOfTouches == 1,
              orbit.minimumDistance >= 8,
              pan.minimumNumberOfTouches == 2,
              pan.maximumNumberOfTouches == 2,
              !surface.gestureRecognizer(orbit, shouldRecognizeSimultaneouslyWith: pan),
              !surface.gestureRecognizer(orbit, shouldRecognizeSimultaneouslyWith: pinch),
              !surface.gestureRecognizer(orbit, shouldRecognizeSimultaneouslyWith: rotate),
              !surface.gestureRecognizer(orbit, shouldRecognizeSimultaneouslyWith: blank),
              surface.gestureRecognizer(pan, shouldRecognizeSimultaneouslyWith: pinch) else {
            return false
        }
        surface.onOrbit3D = { _, _ in }
        surface.allowsOrbit3D = false
        guard !surface.gestureRecognizerShouldBegin(orbit) else { return false }
        surface.allowsOrbit3D = true
        surface.editing = true
        guard !surface.gestureRecognizerShouldBegin(orbit) else { return false }
        return true
    }
}
#endif
