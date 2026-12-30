// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import UIKit

extension SketchSurface {
    func updateSplineDrag(to point: CGPoint, finish: Bool) {
        guard let drag = splineDrag, let down = ink.first else { return }
        guard hypot(point.x - down.x, point.y - down.y) > 4 else {
            if finish {
                var selected = drag.source
                switch drag.target {
                case let .knot(ci, edge, index), let .control(ci, edge, index):
                    let profile = selected.profiles[ci]
                    if profile.splineMode(edge: edge) != nil {
                        selected.picks = [SketchPick(kind: .edge, contour: ci, index: edge)]
                        if index > 0 && index < profile.splineFullPoints(edge).count - 1 {
                            selected.splinePoint = index
                        }
                        model?.wrappedValue = selected
                    }
                case .handle: break
                }
            }
            moving?.wrappedValue = nil
            return
        }
        let ci = contourOf(drag.target)
        let edge = edgeOf(drag.target)
        var next = drag.source
        guard next.profiles.indices.contains(ci) else { return }
        var profile = next.profiles[ci]
        guard profile.chain.indices.contains(edge), profile.isSpline(edge) else { return }
        var segment = profile.chain[edge]
        // Keep the original pencil-to-handle offset. A free tangent must
        // never jump to the grid, a vertex, or the opposite control arm.
        let origin = unsnappedWorld(down), cursor = unsnappedWorld(point)
        let tip = SketchUV(u: drag.location.u + Double(cursor.x-origin.x),
                           v: drag.location.v + Double(cursor.y-origin.y))
        let oldFull = profile.splineFullPoints(edge)
        switch drag.target {
        case let .handle(_, _, index, isOut):
            guard var handles = segment.splineHandles, index >= 0, index < oldFull.count,
                  handles.count == oldFull.count * 2 else { return }
            let slot = 2 * index + (isOut ? 1 : 0)
            guard handles[slot] != tip else {
                if finish { moving?.wrappedValue = nil; splineDrag = nil }
                return
            }
            if profile.splineMode(edge: edge) == .fit {
                guard moveFitArm(&handles, slot: slot, knot: oldFull[index], to: tip) else {
                    moving?.wrappedValue = nil
                    return
                }
            } else {
                handles[slot] = tip
            }
            if profile.splineMode(edge: edge) == .fit, oldFull.count > 2 {
                guard var solution = FitSolution(oldFull, segment.splineHandles ?? []) else { return }
                solution.pins[index] = 1
                solution.arms = handles
                guard solution.run(oldFull) else { return }
                handles = solution.arms
            }
            segment.splineHandles = handles
        case let .control(_, _, index):
            guard oldFull.indices.contains(index), oldFull[index] != tip else { return }
            if index == 0 {
                profile.start = tip
            } else if index == oldFull.count - 1 {
                segment.end = tip
            } else {
                guard var interior = segment.spline, index - 1 < interior.count else { return }
                interior[index - 1] = tip
                segment.spline = interior
            }
        case let .knot(_, _, index):
            guard index >= 0, index < oldFull.count else { return }
            let old = oldFull[index]
            guard old != tip else {
                if finish { moving?.wrappedValue = nil; splineDrag = nil }
                return
            }
            var handles = segment.splineHandles ?? []
            if profile.usesSplineHandles(edge), handles.count == oldFull.count * 2 {
                let delta = SketchUV(u: tip.u - old.u, v: tip.v - old.v)
                // Moving an on-curve knot carries that knot's own handles.
                for slot in [2 * index, 2 * index + 1] {
                    handles[slot] = SketchUV(u: handles[slot].u + delta.u, v: handles[slot].v + delta.v)
                }
                if profile.splineMode(edge: edge) == .fit, oldFull.count > 2 {
                    guard var solution = FitSolution(oldFull, segment.splineHandles ?? []) else { return }
                    var points = oldFull
                    points[index] = tip
                    solution.arms = handles
                    guard solution.run(points) else { return }
                    handles = solution.arms
                }
                segment.splineHandles = handles
            }
            if index == 0 {
                profile.start = tip
            } else if index == oldFull.count - 1 {
                segment.end = tip
            } else {
                guard var interior = segment.spline, index - 1 < interior.count else { return }
                interior[index - 1] = tip
                segment.spline = interior
            }
        }
        // Reject folded knots/control points before showing or committing a preview.
        let updated = [profile.start] + (segment.spline ?? []) + [segment.end]
        for i in 1..<updated.count where updated[i].distance(to: updated[i - 1]) <= 1e-4 {
            return
        }
        profile.chain[edge] = segment
        next.profiles[ci] = profile
        if finish {
            var command = SketchCommand.put(next)
            command.action = "reshape"
            onMove?(command)
            moving?.wrappedValue = nil
            splineDrag = nil
        } else {
            moving?.wrappedValue = next
            setNeedsDisplay()
        }
    }

    func regionIndex(at p: SketchUV) -> Int? {
        regionContaining(p,profiles:d.profiles,parents:d.parents)
    }

    func clearAtBlank(_ point: CGPoint) {
        guard pick(at:point) == nil, mark(at:point) == nil else { return }
        if d.paused && regionIndex(at:SketchUV(unsnappedWorld(point))) != nil { return }
        if !d.picks.isEmpty || !d.hint.isEmpty {
            var next = d
            next.picks.removeAll()
            next.hint = ""
            model?.wrappedValue = next
        }
        selectedRegion = nil
        onRegionTap?(nil)
    }

    func handleFingerBlankTap(at point: CGPoint) {
        clearAtBlank(point)
        setNeedsDisplay()
    }

    @objc func tapBlank(_ gesture: UITapGestureRecognizer) {
        guard gesture.state == .ended, moving?.wrappedValue == nil, stroke == nil else { return }
        handleFingerBlankTap(at: gesture.location(in:self))
    }

    @objc func tapRegion(_ gesture: UITapGestureRecognizer) {
        guard d.paused, gesture.state == .ended else { return }
        let point = gesture.location(in:self)
        guard let index = regionIndex(at:SketchUV(unsnappedWorld(point))) else {
            clearAtBlank(point)
            return
        }
        selectedRegion = index
        onRegionTap?(index)
        setNeedsDisplay()
    }

    func clearsSelection(at point: CGPoint) -> Bool {
        !d.picks.isEmpty && pick(at: point) == nil && mark(at: point) == nil
    }

    func startHandle(_ point:CGPoint) {
        guard let input = toolInput, var layout = input.handles(d,scale:scale,project:screen) else { return }
        let local = localPoint(point)
        var part = layout.hit(local)
        if part == nil, input.tool == .offset, let edge = pick(at:point,vertices:false),
           d.picks.contains(where: { $0.contour == edge.contour }),
           !input.singleEdge || ProfileEdit.singleTarget(d) == edge,
           let frame = ProfileEdit.frame(d,edge,single:input.singleEdge) {
            var normal = CGPoint(x:frame.normal.u,y:-frame.normal.v)
            let p = d.profiles[edge.contour]
            // Starting on the source edge measures from zero. A knob drag
            // instead continues from the last numeric or preview distance.
            let circleCenter = p.isCircle ? p.start : p.arcGeometry(edge:edge.index)?.center
            if let center = circleCenter {
                let c = screen(center)
                let len = hypot(local.x-c.x,local.y-c.y)
                guard len > 0 else { return }
                let outward = (frame.anchor.u-center.u)*frame.normal.u + (frame.anchor.v-center.v)*frame.normal.v
                let sign:CGFloat = outward < 0 ? -1 : 1
                normal = CGPoint(x:sign*(local.x-c.x)/len,y:sign*(local.y-c.y)/len)
            }
            var zero = input
            zero.value = "0"
            layout = SketchHandles(input:zero,center:local,scale:scale,normal:normal)
            part = .offset
        }
        guard let part else { return }
        handleDrag = (layout,part,local,input)
        setNeedsDisplay()
    }

    func moveHandle(_ point:CGPoint) {
        guard let drag = handleDrag, toolInput?.tool == drag.layout.input.tool else { return }
        let tip = localPoint(point)
        guard handleMoved || hypot(tip.x-drag.start.x,tip.y-drag.start.y) >= 3 else { return }
        handleMoved = true
        var next = drag.layout.update(drag.part, from: drag.start, to: tip, snapToGrid: d.snap && d.snapOptions.grid)
        if drag.part == .angle {
            guard hypot(tip.x-drag.layout.center.x,tip.y-drag.layout.center.y)>8 else { return }
            if let last = Double(handleValue?.value ?? ""), let angle = Double(next.value) {
                // Unwrap successive frames when crossing the ±180° seam.
                next.value = String(((angle + 360*((last-angle)/360).rounded())*1000).rounded()/1000)
            }
        }
        guard handleValue != next else { return }
        handleValue = next
        onHandle?(next)
        setNeedsDisplay()
    }

    func traceTrim(_ pen:UITouch, event:UIEvent?, finish:Bool) -> Bool {
        guard var input = trimStart, let first = ink.first else { return false }
        for sample in event?.coalescedTouches(for:pen) ?? [pen] {
            let p = sample.preciseLocation(in:self)
            let last = ink.last ?? first
            if hypot(p.x-last.x,p.y-last.y) >= (ink.count==1 ? 5 : 2) { ink.append(p) }
        }
        guard ink.count > 1 else { return false }
        setNeedsDisplay()
        if finish {
            input.trimPath = ink.map { SketchUV(unsnappedWorld($0)) }
            input.hit = nil
            input.trimPick = nil
            _ = applyTrim(input)
        } else if pen.timestamp-trimLastUpdate >= 0.07, d.trimLimitation(edit:input) == nil {
            trimLastUpdate = pen.timestamp
            input.trimPath = ink.map { SketchUV(unsnappedWorld($0)) }
            input.hit = nil
            input.trimPick = nil
            onHandle?(input)
        }
        return true
    }

    /// Single entry for trim tool input. Unsupported ellipse/spline targets are
    /// rejected with a canvas hint before any tool callback or document command.
    @discardableResult
    func applyTrim(_ input: ProfileEdit, at point: CGPoint? = nil) -> Bool {
        guard input.tool == .trim else { return false }
        var resolved = input
        if let point {
            resolved.trimPick = pick(at:point, vertices:false)
            resolved.hit = resolved.trimPick == nil ? nil : SketchUV(unsnappedWorld(point))
            resolved.trimPath = []
        }
        let hasTarget = resolved.trimPath.count >= 2 || resolved.trimPick != nil
        if hasTarget, let limitation = d.trimLimitation(edit:resolved) {
            var next = d
            next.hint = limitation
            model?.wrappedValue = next
            return false
        }
        guard resolved.command(d) != nil else {
            var next = d
            next.hint = AppText.text("Select a segment to trim, or drag across a line segment that has an intersection.")
            model?.wrappedValue = next
            return false
        }
        if resolved.trimPath.count >= 2 {
            onHandle?(resolved)
        } else if let target = resolved.trimPick, let hit = resolved.hit {
            onToolTap?(target, hit)
        }
        return true
    }

    // Selected splines win ties when endpoints coincide.
    func splineCandidates() -> [(contour: Int, edge: Int)] {
        var candidates = d.selectedSplineEdges
        let selected = candidates.count
        for (ci, profile) in d.profiles.enumerated() {
            for ei in profile.chain.indices where profile.splineMode(edge: ei) != nil {
                if !candidates.prefix(selected).contains(where: { $0.contour == ci && $0.edge == ei }) {
                    candidates.append((ci, ei))
                }
            }
        }
        return candidates
    }

    func splineEndpointTarget(at point: CGPoint) -> (pick: SketchPick, atEnd: Bool, distance: CGFloat)? {
        let candidates = splineCandidates()
        var best: (CGFloat, SketchPick, Bool)?
        for (ci, ei) in candidates {
            guard d.profiles.indices.contains(ci) else { continue }
            let profile = d.profiles[ci]
            guard profile.chain.indices.contains(ei), profile.splineMode(edge: ei) != nil else { continue }
            for (uv, atEnd) in [(profile.from(ei), false), (profile.to(ei), true)] {
                let target = screenPointForVertex(uv.point)
                let distance = hypot(target.x - point.x, target.y - point.y)
                if distance <= 18, best == nil || distance < best!.0 {
                    best = (distance, SketchPick(kind: .edge, contour: ci, index: ei), atEnd)
                }
            }
        }
        guard let best else { return nil }
        return (best.1, best.2, best.0)
    }

    @objc func hoverSpline(_ gesture: UIHoverGestureRecognizer) {
        let active = gesture.state == .began || gesture.state == .changed
        guard splineMode || splineHover != nil else { return }
        splineHover = active && stroke == nil && splineMode ? gesture.location(in: self) : nil
        setNeedsDisplay()
    }

    func splineLabel(_ hit: SplineDrag) -> String {
        switch hit.target {
        case .handle: return AppText.text("Tangent handle")
        case let .knot(ci, edge, i), let .control(ci, edge, i):
            let profile = hit.source.profiles[ci]
            if i == 0 || i == profile.splineFullPoints(edge).count - 1 { return AppText.text("Endpoint") }
            return profile.splineMode(edge: edge) == .control ? AppText.text("Control point") : AppText.text("Fit point")
        }
    }

    func alignedFit(_ hit: SplineDrag) -> Draft? {
        let index: Int
        switch hit.target {
        case let .knot(_, _, i), let .handle(_, _, i, _): index = i
        case .control: return nil
        }
        let ci = contourOf(hit.target), edge = edgeOf(hit.target)
        var next = hit.source
        let profile = next.profiles[ci]
        let points = profile.splineFullPoints(edge)
        guard profile.splineMode(edge: edge) == .fit,
              let handles = profile.chain[edge].splineHandles,
              var solution = FitSolution(points, handles) else { return nil }
        if points.count == 2 { solution.pins[1-index] = 1 }
        solution.pins[index] = 0
        guard solution.run(points), zip(solution.arms, handles).contains(where: { $0.distance(to: $1) > 1e-7 }) else { return nil }
        next.profiles[ci].chain[edge].splineHandles = solution.arms
        next.picks = [SketchPick(kind: .edge, contour: ci, index: edge)]
        return next
    }

    // Project a hold onto the rendered span. Keep insertion separate from
    // point/handle hits and only propose changes to the selected curve.
    func insertingPoint(at cursor: CGPoint) -> Draft? {
        guard d.picks.count == 1, let hit = d.selectedSplineEdges.first else { return nil }
        let ci = hit.contour, edge = hit.edge
        let profile = d.profiles[ci]
        guard let mode = profile.splineMode(edge: edge) else { return nil }
        var points = profile.splineFullPoints(edge)
        var segment = profile.chain[edge]
        let limit = mode == .control && segment.splineKind != "control4" ? 25 : 65
        guard points.count < limit else { return nil }
        let path = displaySamples(profile, edge)
        let q = SketchUV(unsnappedWorld(cursor))
        var best = 10 / Double(scale), parameter = 0.0
        var projected: SketchUV?
        for i in 1..<path.count {
            let a = path[i-1], b = path[i]
            let v = b.simd - a.simd
            let t = min(1, max(0, simd_dot(q.simd - a.simd, v) / max(1e-18, simd_length_squared(v))))
            let p = SketchUV(u: a.u + t*v.x, v: a.v + t*v.y)
            let distance = p.distance(to: q)
            if distance < best {
                best = distance
                projected = p
                parameter = (Double(i-1)+t)/Double(path.count-1)
            }
        }
        guard let point = projected, parameter > 0, parameter < 1,
              points.allSatisfy({ $0.distance(to: point) > 1e-5 }) else { return nil }
        let index = min(points.count-1, 1 + Int(parameter * Double(points.count-1)))
        if mode == .fit {
            guard var solution = FitSolution(points, segment.splineHandles ?? []) else { return nil }
            solution.insert(point, at: index)
            points.insert(point, at: index)
            guard solution.run(points) else { return nil }
            segment.splineHandles = solution.arms
        } else {
            points.insert(point, at: index)
            segment.splineHandles = []
        }
        segment.spline = Array(points.dropFirst().dropLast())
        var next = d
        next.profiles[ci].chain[edge] = segment
        next.splinePoint = index
        return next
    }


    func scheduleHold(_ next: Draft?, label: String) {
        guard let next, let stroke else { return }
        let pointer = ObjectIdentifier(stroke)
        let source = d
        let startRevision = revision, startMode = splineKind
        splineHold = Task { @MainActor [weak self] in
            do { try await Task.sleep(nanoseconds: 500_000_000) } catch { return }
            guard let self, !Task.isCancelled, self.input.owns(pointer, in: self.inputContext),
                  self.splineMode, self.revision == startRevision,
                  self.splineKind == startMode, self.d == source, !self.toolActive, !self.editing else { return }
            self.holdPreview = (next, startRevision, startMode, label)
            self.moving?.wrappedValue = next
            self.setNeedsDisplay()
        }
    }

    // Use the same snapped endpoints for preview and commit. Distribute
    // their offsets along the stroke instead of introducing two sharp kinks.
    func splineStrokePoints() -> [SketchUV] {
        guard input.matches(inputContext) else { return [] }
        var points = ink.map { SketchUV(unsnappedWorld($0)) }
        guard points.count > 1 else { return points }
        let start: SketchUV
        if let target = splineExtension {
            guard d.profiles.indices.contains(target.pick.contour) else { return [] }
            let profile = d.profiles[target.pick.contour]
            guard profile.chain.indices.contains(target.pick.index),
                  profile.splineMode(edge: target.pick.index) != nil else { return [] }
            start = target.atEnd ? profile.to(target.pick.index) : profile.from(target.pick.index)
        } else {
            start = d.snap ? SketchUV(world(ink.first!)) : points[0]
        }
        let end = d.snap ? SketchUV(world(ink.last!)) : points.last!
        if splineExtension == nil && splineKind == .fit {
            let a = points.first!, b = points.last!
            let samples = resampleSplineStroke(points, spans: 24)
            points = samples.enumerated().map { i, p in
                let t = Double(i) / 24
                return SketchUV(u: p.u + (1-t)*(start.u-a.u) + t*(end.u-b.u),
                                v: p.v + (1-t)*(start.v-a.v) + t*(end.v-b.v))
            }
        }
        points[0] = start
        points[points.count-1] = end
        return points
    }

    func refreshSplineFeedback() {
        splineFeedback = nil
        guard splineMoved, splineMode, ink.count > 1, input.matches(inputContext) else { return }
        var next = d
        let points = splineStrokePoints()
        guard let pick = next.applySplineStroke(mode: splineKind, stroke: points,
                                               target: splineExtension?.pick,
                                               atEnd: splineExtension?.atEnd ?? true) else { return }
        next.picks = []
        splineFeedback = (next, pick)
    }

    func beginSpline(at point: CGPoint) {
        ink = [point]
        let endpoint = splineEndpointTarget(at: point)
        // Selected endpoints move. Only an unselected endpoint starts a new span.
        if let edit = splineEditTarget(at: point),
           edit.distance <= (endpoint?.distance ?? .infinity) {
            splineDrag = edit
            scheduleHold(alignedFit(edit), label: AppText.text("Automatic tangent restored"))
            return
        }
        // Hidden geometry can be held, but never captures a freehand stroke.
        if endpoint == nil, d.picks.isEmpty, let hidden = splineEditTarget(at: point, allowEndpoints: false, includeHidden: true),
           hidden.distance <= 10 {
            scheduleHold(alignedFit(hidden), label: AppText.text("Automatic tangent restored"))
        } else if endpoint == nil {
            scheduleHold(insertingPoint(at: point), label: AppText.text("Lift Pencil to insert a point"))
        }
        splineDownPoint = point
        splineMoved = false
        splineExtension = endpoint.map { ($0.pick, $0.atEnd) }
        setNeedsDisplay()
    }

    func resetConstruction() {
        constructionOwner = nil
        constructionBase = nil
        firstTap = nil
        arcPoint = nil
        constructionPreview = nil
    }

    var constructionKey: SketchEditor.Construction? {
        guard let primitive, !d.paused, !toolActive, !splineMode else { return nil }
        return .init(document: document, revision: revision, sketch: d.id, plane: d.plane, tool: primitive)
    }

    func resetConstructionIfNeeded() {
        if constructionOwner != constructionKey { resetConstruction() }
    }

    func beginPrimitive(_ tool: SketchPrimitive, at point: CGPoint) {
        resetConstructionIfNeeded()
        constructionOwner = constructionKey
        ink = [point]
        gestureRevision = revision
        primitiveAnchor = SketchUV(world(point))
        if tool == .extend || tool == .fillet { primitiveHit = pick(at:point) }
        updatePrimitive(tool, at:point, finish:false)
    }

    func updatePrimitive(_ tool: SketchPrimitive, at point: CGPoint, finish: Bool) {
        defer { setNeedsDisplay() }
        primitivePreview = nil
        constructionPreview = nil
        primitiveBadge = nil
        guard let start = primitiveAnchor, let down = ink.first, revision == gestureRevision else { return }
        var next = d
        let raw = SketchUV(unsnappedWorld(point))
        let end = SketchUV(world(point))
        let travel = hypot(point.x-down.x,point.y-down.y)
        var issue = tool.hint
        var valid = false
        switch tool {
        case .project:
            if let profile = d.nearestProjection(projectionEdges, at:raw, tolerance:Double(14/scale)),
               !d.profiles.contains(profile) {
                next.profiles.append(profile)
                valid = true
            } else { issue = AppText.text("Select a purple edge that has not been projected yet") }
        case .extend:
            if let hit = primitiveHit, let command = d.extendCommand(at: hit) {
                if finish {
                    primitiveHit = nil
                    primitiveBadge = nil
                    primitivePreview = nil
                    onMove?(command)
                } else {
                    primitiveBadge = (AppText.text("Extend to the line ahead"), point)
                    model?.wrappedValue.hint = AppText.text("Tap the open line's endpoint, then lift Pencil to extend it to the nearest line ahead.")
                }
            } else {
                issue = AppText.text("Tap the open line's endpoint; there must be a line boundary ahead to intersect.")
                if finish { model?.wrappedValue.hint = issue }
            }
            return
        case .fillet:
            if let hit = primitiveHit, travel >= 4,
               let r = next.roundCorner(at: hit, drag: raw, gridStep: (d.snap && d.snapOptions.grid) ? Double(gridStep) : 0) {
                next.hint = AppText.format("Fillet R %@", SketchStyle.length(r))
                primitiveBadge = (next.hint, point)
                valid = true
            } else { issue = AppText.text("Drag from the shared vertex of adjacent lines; check dimension constraints and patterns.") }
        case .threeRectangle, .threeCircle, .threeEllipse, .arcSlot:
            if let (a,b) = constructionBase {
                let third = arcPoint ?? end
                let width = arcPoint == nil ? nil : end
                if let profile = tool.through(a,b,third,widthPoint:width) {
                    if tool == .arcSlot && arcPoint == nil {
                        if finish {
                            arcPoint = third
                            model?.wrappedValue.hint = AppText.text("Tap or drag to set the arc slot width")
                        } else { constructionPreview = profile }
                        return
                    }
                    if let oval = profile.ellipse {
                        primitiveBadge = (AppText.format("Minor axis %@", SketchStyle.length(oval.value(.minor))),point)
                    } else if tool == .threeCircle {
                        primitiveBadge = ("R " + SketchStyle.length(profile.radius),point)
                    } else if tool == .threeRectangle {
                        primitiveBadge = (AppText.format("Height %@", SketchStyle.length(profile.to(0).distance(to:profile.to(1)))),point)
                    } else {
                        primitiveBadge = (AppText.format("Slot width %@", SketchStyle.length(profile.to(0).distance(to:profile.to(1)))),point)
                    }
                    next.profiles.append(profile)
                    valid = true
                    if finish { resetConstruction() }
                } else {
                    if tool == .threeEllipse { issue = AppText.text("The minor axis must be greater than zero and no longer than the major axis.") }
                    else { issue = arcPoint == nil ? AppText.text("The third point cannot be collinear with the first two points.") : AppText.text("Adjust the slot width so the inner arc does not disappear and the ends do not overlap.") }
                }
            } else {
                let first = firstTap ?? start
                if firstTap == nil && travel < 4 {
                    if finish {
                        firstTap = first
                        model?.wrappedValue.hint = tool == .threeEllipse ? AppText.text("Specify the major axis endpoint") : AppText.text("Specify the second point")
                    }
                    return
                }
                guard first.distance(to:end) > 1e-5 else { return }
                if finish {
                    constructionBase = (first,end)
                    firstTap = nil
                    model?.wrappedValue.hint = tool == .threeEllipse ? AppText.text("Specify the minor axis length in the perpendicular direction") : tool == .threeRectangle ? AppText.text("Drag to either side of the base edge to set the height") :
                        tool == .threeCircle ? AppText.text("Specify the third point on the circle") : AppText.text("Specify a point on the center arc")
                } else {
                    constructionPreview = SketchProfile(start:first,chain:[SketchSegment(end:end)])
                    if tool == .threeEllipse { primitiveBadge = (AppText.format("Major axis %@", SketchStyle.length(2*first.distance(to:end))),point) }
                }
                return
            }
        case .slot:
            if let (a,b) = constructionBase {
                let width = 2 * abs((end.u-a.u)*(b.v-a.v)-(end.v-a.v)*(b.u-a.u))/a.distance(to:b)
                if let profile = tool.profile(from:a,to:b,width:width), width > 1e-5 {
                    next.profiles.append(profile)
                    valid = true
                    primitiveBadge = (AppText.format("Slot width %@", SketchStyle.length(width)), point)
                    if finish { constructionBase = nil }
                } else { issue = AppText.text("Tap outside the center line to set the slot width") }
            } else if travel >= 4, let profile = tool.profile(from:start,to:end) {
                if finish {
                    constructionBase = (start,end)
                    model?.wrappedValue.hint = AppText.text("Tap or drag to set the slot width")
                    return
                }
                next.profiles.append(profile)
                valid = true
            }
        default:
            if (travel >= 4 || tool == .point), let profile = tool.profile(from:start,to:end),
               !d.profiles.contains(profile) {
                if let guide = profile.polygonGuide {
                    primitiveBadge = (guide.diameterTitle+" "+SketchStyle.length(2*guide.radius),point)
                }
                next.profiles.append(profile)
                valid = true
            }
        }
        guard valid else {
            if finish { model?.wrappedValue.hint = issue }
            return
        }
        next.picks = []
        next.activeContour = nil
        if tool != .fillet { next.hint = tool.hint }
        if finish {
            if tool == .extend || tool == .fillet {
                var command = SketchCommand.put(next)
                command.action = "reshape"
                onMove?(command)
            } else { onStroke?(next) }
        } else { primitivePreview = next }
    }

    func moveSketchPoint(_ index: Int, to point: CGPoint, finish: Bool) {
        guard gestureRevision == revision, let down = ink.first, d.profiles.indices.contains(index) else { return }
        if hypot(point.x-down.x,point.y-down.y) < 4 {
            primitivePreview = nil
            if rectangleHandle != nil || slotHandle != nil { moving?.wrappedValue = nil; primitiveBadge = nil }
            if let slotHandle {
                if finish && slotHandle == .center && pick(at:down) != nil { selectSketch(screenPoint:down) }
                setNeedsDisplay()
                return
            }
            if finish && polygonHandle == nil && rectangleHandle != .rotation && rectangleHandle != .center {
                selectSketch(screenPoint:down)
            }
        } else {
            var next = d
            let raw = slotHandle != nil || polygonHandle == .rotation || polygonHandle == .diameter ||
                (rectangleHandle != nil && rectangleHandle != .center)
            let target = SketchUV(raw ? unsnappedWorld(point) : world(point))
            if let handle = slotHandle {
                let profile = d.profiles[index]
                guard let slot = SlotGuide(profile) else { return }
                let k = Double(scale)
                let origin = slot.point(handle,scale:k)
                let start = SketchUV(unsnappedWorld(down))
                // Preserve the Pencil offset for edge translations and small handles.
                var q = SketchUV(u:origin.u+(target.u-start.u),v:origin.v+(target.v-start.v))
                if handle == .center && d.snap {
                    q = SketchUV(world(screenPointForVertex(q.point)))
                }
                guard let result = slot.dragging(handle,to:q,profile:profile,scale:k),
                      let updated = SlotGuide(result) else {
                    primitivePreview = nil
                    moving?.wrappedValue = nil
                    primitiveBadge = (slot.curved ? AppText.text("Keep the inner arc and prevent the ends from overlapping") : AppText.text("Slot width and center distance must be greater than zero."),point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
                switch handle {
                case .center: primitiveBadge = nil
                case .width: primitiveBadge = (AppText.format("Slot width %@", SketchStyle.length(updated.width)),point)
                case .rotation: primitiveBadge = (String(format:AppText.text("Rotate %.3f°"),updated.degrees),point)
                case .start,.end: primitiveBadge = (AppText.format(updated.curved ? "Center arc length %@" : "Center distance %@",
                                                                   SketchStyle.length(updated.length)),point)
                case .radius: primitiveBadge = ("R "+SketchStyle.length(updated.radius),point)
                case .sweep: primitiveBadge = (String(format:AppText.text("Central angle %.3f°"),updated.sweepDegrees),point)
                }
                if !finish { moving?.wrappedValue = next }
            } else if let handle = rectangleHandle {
                let profile = d.profiles[index]
                guard let rect = RectangleGuide(profile),
                      let result = rect.dragging(handle,to:target,profile:profile),
                      let adjusted = RectangleGuide(result) else {
                    primitivePreview = nil
                    moving?.wrappedValue = nil
                    primitiveBadge = (AppText.text("Keep the width and height greater than zero."),point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
                switch handle {
                case .center: primitiveBadge = nil
                case .rotation: primitiveBadge = (String(format:AppText.text("Rotate %.3f°"),adjusted.degrees),point)
                case .corner, .side:
                    primitiveBadge = (SketchStyle.length(adjusted.length)+" × "+SketchStyle.length(adjusted.width),point)
                }
                if !finish { moving?.wrappedValue = next }
            } else if let handle = polygonHandle {
                let profile = d.profiles[index]
                guard let g = profile.polygonGuide else { return }
                let result: SketchProfile?
                switch handle {
                case .center:
                    result = g.adjusting(profile,center:target)
                case .diameter:
                    let diameter = 2*g.center.distance(to:target)
                    result = g.adjusting(profile,diameter:diameter)
                    primitiveBadge = (g.diameterTitle+" "+SketchStyle.length(diameter),point)
                case .rotation:
                    let angle = atan2(target.v-g.center.v,target.u-g.center.u)*180 / .pi
                    result = target.distance(to:g.center) > 1e-5 ? g.adjusting(profile,degrees:angle) : nil
                    primitiveBadge = (String(format:AppText.text("Rotate %.3f°"),angle),point)
                }
                guard let result else {
                    primitivePreview = nil
                    primitiveBadge = (AppText.text("Move the handle away from the center."),point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index] = result
                if !finish { moving?.wrappedValue = next }
            } else if let axis = ellipseAxis, let oval = d.profiles[index].ellipse {
                let center = d.profiles[index].start
                let field: EllipseField
                let number: Double
                if axis == 2 {
                    let q = SketchUV(unsnappedWorld(point))
                    guard q.distance(to:center) > 1e-5 else { return }
                    field = .rotation
                    number = atan2(q.v-center.v,q.u-center.u)*180 / .pi
                } else {
                    let local = oval.local(target,center:center)
                    field = (axis == 0) == (oval.x >= oval.y) ? .major : .minor
                    number = 2*abs(axis == 0 ? local.u : local.v)
                }
                guard let adjusted = oval.setting(field,to:number) else {
                    primitivePreview = nil
                    primitiveBadge = (AppText.text("Keep major axis ≥ minor axis > 0."),point)
                    setNeedsDisplay()
                    return
                }
                next.profiles[index].ellipse = adjusted
                primitiveBadge = (field.title + String(format:" %.3f",number) + SketchStyle.canvasSuffix(field.unit),point)
            } else { next.profiles[index].start = target }
            if finish {
                guard next.profiles != d.profiles else { return }
                var command = SketchCommand.put(next)
                command.action = "reshape"
                onMove?(command)
            } else { primitivePreview = next }
        }
        setNeedsDisplay()
    }

    func handleTouchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !isOrbit3DActive, !isTwoFingerNavActive, !d.paused, let pen = touches.first(where: { $0.type == .pencil }), stroke == nil else { return }
        if pointPadHost != nil {
            cancel()
            return
        }
        cancel()
        resetConstructionIfNeeded()
        guard input.begin(ObjectIdentifier(pen), pencil: pen.type == .pencil, in: inputContext,
                          orbiting: isOrbit3DActive, navigating: isTwoFingerNavActive) else { return }
        stroke = pen
        let point = pen.preciseLocation(in:self)
        if !toolActive, !splineMode, primitive == nil || primitive?.isSlot == true,
           constructionBase == nil, firstTap == nil, d.picks.count == 1, let choice = d.picks.first,
           d.profiles.indices.contains(choice.contour), let slot = SlotGuide(d.profiles[choice.contour]) {
            var handle = slot.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale))
            if handle == nil, pick(at:point)?.contour == choice.contour { handle = .center }
            if let handle {
                slotHandle = handle
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isRectangle == true,
           constructionBase == nil, firstTap == nil, d.picks.count == 1, let choice = d.picks.first,
           d.profiles.indices.contains(choice.contour), let rect = RectangleGuide(d.profiles[choice.contour]) {
            var handle = rect.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale))
            if handle == nil, let edge = pick(at:point,vertices:false), edge.kind == .edge, edge.contour == choice.contour {
                handle = .side(edge.index)
            }
            if let handle {
                rectangleHandle = handle
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isPolygon == true,
           d.picks.count == 1, let choice = d.picks.first, d.profiles.indices.contains(choice.contour),
           let guide = d.profiles[choice.contour].polygonGuide,
           let handle = guide.hit(SketchUV(unsnappedWorld(point)),scale:Double(scale)) {
            polygonHandle = handle
            movingPoint = choice.contour
            gestureRevision = revision
            ink = [point]
            return
        }
        if !toolActive, !splineMode, primitive == nil || primitive?.isEllipse == true, d.picks.count == 1, let choice = d.picks.first, choice.kind == .circle,
           let oval = d.profiles[choice.contour].ellipse {
            let center = d.profiles[choice.contour].start
            let q = SketchUV(unsnappedWorld(point))
            var limit = min(14 / Double(scale),q.distance(to:center))
            for i in 0..<4 {
                let dist = q.distance(to:oval.point(Double(i)*0.5 * .pi,center:center))
                if dist < limit { ellipseAxis = i % 2; limit = dist }
            }
            if q.distance(to:oval.rotationHandle(center:center,scale:Double(scale))) < limit { ellipseAxis = 2 }
            if ellipseAxis != nil || q.distance(to:center) < 14 / Double(scale) {
                movingPoint = choice.contour
                gestureRevision = revision
                ink = [point]
                return
            }
        }
        if !toolActive, !splineMode, toolInput == nil, primitive == nil, !editing {
            // Coordinate badges beat label dragging, selection and blank clear.
            if openPointCoordinateMark(at:point) {
                stroke = nil
                input.reset()
                return
            }
            if let hit = mark(at:point) {
                labelDrag = (hit,point,nil)
                gestureRevision = revision
                return
            }
        }
        if let primitive {
            if primitive.isSlot, constructionBase == nil, firstTap == nil,
               let hit = pick(at:point), SlotGuide(d.profiles[hit.contour]) != nil {
                var next = d
                next.picks = [hit]
                next.hint = AppText.text("Drag the center to move the slot; drag the purple handles or tap values to adjust.")
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isRectangle, constructionBase == nil, firstTap == nil,
               let hit = pick(at:point), RectangleGuide(d.profiles[hit.contour]) != nil {
                var next = d
                next.picks = [hit]
                next.hint = AppText.text("Drag the center, edges, or corners; tap values for precise adjustment.")
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isPolygon, let hit = pick(at:point), d.profiles[hit.contour].polygonGuide != nil {
                var next = d
                next.picks = [hit]
                next.hint = AppText.text("Drag the center to move the circle; tap diameter or angle values for precise adjustment.")
                model?.wrappedValue = next
                cancel()
                return
            }
            if primitive.isEllipse, constructionBase == nil, firstTap == nil, let hit = pick(at:point), d.profiles[hit.contour].ellipse != nil {
                var next = d
                next.picks = [hit]
                next.hint = AppText.text("Drag the axis ends or rotation handles; tap values for precise adjustment.")
                model?.wrappedValue = next
                cancel()
                return
            }
            beginPrimitive(primitive, at:point)
            return
        }
        if splineMode {
            beginSpline(at: point)
            return
        }
        if toolActive {
            ink = [point]
            if toolInput?.tool == .trim { trimStart = toolInput; trimLastUpdate = 0 }
            else { startHandle(point) }
            return
        }
        if let target = splineEditTarget(at: point) {
            ink = [point]
            splineDrag = target
            return
        }
        // Selected vertices and standalone points resolve to a Drag here and
        // must never initialize freehand stroke/tracker buffers.
        drag = dragTarget(point,time:UInt64(pen.timestamp*1_000_000))
        clearingSelection = drag == nil && clearsSelection(at: point)
        if clearingSelection { ink = [point]; return }
        if drag != nil { ink = [point] } else { collect(pen,event) }
    }
    func handleTouchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke), validateStroke(ObjectIdentifier(stroke)) else { return }
        if labelDrag != nil {
            moveMark(stroke.preciseLocation(in:self),finish:false)
            return
        }
        if let movingPoint { moveSketchPoint(movingPoint, to:stroke.preciseLocation(in:self),finish:false); return }
        if let primitive { updatePrimitive(primitive, at:stroke.preciseLocation(in:self), finish:false); return }
        if holdPreview != nil { return }
        if let down = ink.first, splineHold != nil {
            let p = stroke.preciseLocation(in: self)
            if hypot(p.x - down.x, p.y - down.y) > 4 {
                splineHold?.cancel()
                splineHold = nil
            }
        }
        if splineDrag != nil {
            updateSplineDrag(to: stroke.preciseLocation(in:self), finish: false)
            return
        }
        if splineMode {
            let point = stroke.preciseLocation(in:self)
            for touch in event?.coalescedTouches(for: stroke) ?? [stroke] {
                let sample = touch.preciseLocation(in: self)
                if let last = ink.last, hypot(last.x-sample.x, last.y-sample.y) >= 0.5 { ink.append(sample) }
            }
            if let down = splineDownPoint, hypot(point.x - down.x, point.y - down.y) > 4 { splineMoved = true }
            refreshSplineFeedback()
            setNeedsDisplay()
            return
        }
        if toolActive {
            if trimStart != nil { _ = traceTrim(stroke,event:event,finish:false) }
            else { moveHandle(stroke.preciseLocation(in:self)) }
            return
        }
        guard !clearingSelection else { return }
        if drag != nil {
            moveGeometry(to:stroke.preciseLocation(in:self),finish:false,time:UInt64(stroke.timestamp*1_000_000))
        } else { collect(stroke,event) }
    }
    func handleTouchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let stroke, touches.contains(stroke), validateStroke(ObjectIdentifier(stroke)) else { return }
        if labelDrag != nil {
            moveMark(stroke.preciseLocation(in:self),finish:true)
            cancel()
            return
        }
        if let movingPoint {
            moveSketchPoint(movingPoint,to:stroke.preciseLocation(in:self),finish:true)
            cancel()
            return
        }
        if let primitive {
            updatePrimitive(primitive, at:stroke.preciseLocation(in:self), finish:true)
            cancel()
            return
        }
        if let reset = holdPreview {
            defer { cancel() }
            guard revision == reset.revision, splineKind == reset.mode else { return }
            let next = reset.preview
            guard splineMode, !toolActive, !editing, !d.paused, next.id == d.id else { return }
            var command = SketchCommand.put(next)
            command.action = "reshape"
            onMove?(command)
            return
        }
        if splineDrag != nil {
            updateSplineDrag(to: stroke.preciseLocation(in:self), finish: true)
            cancel()
            return
        }
        if splineMode {
            let point = stroke.preciseLocation(in:self)
            defer { cancel() }
            if let last = ink.last, hypot(last.x - point.x, last.y - point.y) >= 0.5 { ink.append(point) }
            guard !ink.isEmpty else { return }
            if let down = splineDownPoint, hypot(point.x - down.x, point.y - down.y) > 4 { splineMoved = true }
            if !splineMoved || ink.count < 2 {
                // A blank tap ends the current spline; there is no closure or
                // modal confirm/cancel step. The tool stays ready for a new stroke.
                var next = d
                let nearby = splineEditTarget(at: point, includeHidden: true)
                let hovered = nearby.flatMap { hit -> SketchPick? in
                    guard hit.distance <= 10 else { return nil }
                    return SketchPick(kind: .edge, contour: contourOf(hit.target), index: edgeOf(hit.target))
                }
                if let hit = splineExtension?.pick ?? hovered ?? pick(at: point, vertices: false),
                   hit.kind == .edge, next.profiles[hit.contour].isSpline(hit.index) {
                    next.picks = [hit]
                    next.hint = AppText.text("Drag an endpoint to move it; tap empty space to deselect, then continue from an endpoint.")
                } else if !next.picks.isEmpty {
                    next.picks.removeAll()
                    next.hint = AppText.text("Spline finished · start a new stroke on empty space to add another spline")
                }
                model?.wrappedValue = next
                return
            }
            let target = splineExtension
            let uv = splineStrokePoints()
            guard let first = uv.first, let last = uv.last else { return }
            if target != nil, first.distance(to: last) <= 1e-5 {
                var next = d
                next.hint = AppText.text("The continuation stroke is too short. Drag a curve from an endpoint.")
                model?.wrappedValue = next
                return
            }
            onSplineStroke?(uv, target?.pick, target?.atEnd ?? true)
            return
        }
        if toolActive {
            if traceTrim(stroke,event:event,finish:true) { cancel(); return }
            if handleDrag != nil {
                moveHandle(stroke.preciseLocation(in:self))
            } else if let first = ink.first {
                if toolInput?.tool == .trim {
                    _ = applyTrim(toolInput ?? ProfileEdit(.trim), at:first)
                } else {
                    onToolTap?(pick(at:first, vertices:false), SketchUV(unsnappedWorld(first)))
                }
            }
            cancel()
            return
        }
        if clearingSelection {
            if let first = ink.first { clearAtBlank(first) }
            cancel()
            return
        }
        let tipPoint = stroke.preciseLocation(in:self)
        if drag != nil {
            moveGeometry(to:tipPoint,finish:true,time:UInt64(stroke.timestamp*1_000_000))
            cancel()
            return
        }
        defer { cancel() }
        _ = completeFreehandStroke(tipPoint:tipPoint)
    }

    /// Lift-off for the unified line/arc tool. Always runs the shared recognizer
    /// on the complete final `ink` (including the lift sample) and never uses the
    /// previous frame's `displayedCurve` cache or a raw-endpoint fallback line.
    @discardableResult
    func completeFreehandStroke(tipPoint: CGPoint) -> Bool {
        defer { displayedCurve = nil }
        guard let result = input.lift(at: tipPoint) else { return false }
        switch result {
        case .tap(let point):
            if pick(at: point) == nil && mark(at: point) == nil { clearAtBlank(point) }
            else { selectSketch(screenPoint: point) }
            return false
        case .rejected(let first):
            clearAtBlank(first)
            return false
        case let .geometry(stroke, start, end):
            return commitRecognized(stroke, from: start, to: end)
        }
    }

    private func commitRecognized(_ stroke: PencilStroke, from rawStart: CGPoint, to rawEnd: CGPoint) -> Bool {
        var m = d
        switch stroke {
        case .circle(let center, let radius):
            let cg = world(center, snap:false)
            let r = Double(radius / scale)
            guard r > 0.05 else {
                m.hint = AppText.text("The circle is too small. Zoom in and draw it again.")
                model?.wrappedValue = m
                return false
            }
            m.picks.removeAll()
            m.addCircle(center:SketchUV(cg), radius:r)
            m.hint = AppText.text("Circle · R") + r.formatted(.number.precision(.fractionLength(0...2)))
            model?.wrappedValue = m
            onStroke?(m)
            return true
        case .arc(let fit):
            m.picks.removeAll()
            let start = unsnappedWorld(fit.start)
            let through = unsnappedWorld(fit.through)
            let end = unsnappedWorld(fit.end)
            guard Double(hypot(end.x - start.x, end.y - start.y)) * Double(scale) > 2 else {
                m.hint = AppText.text("The arc stroke is too short. Zoom in and draw it again.")
                model?.wrappedValue = m
                return false
            }
            m.addSegment(from:SketchUV(start), to:SketchUV(end), through:SketchUV(through))
            m.hint = String(format:AppText.text("Arc · R %.2f · %.1f°"), Double(fit.radius)/Double(scale),
                            Double(abs(fit.sweep))*180/Double.pi)
            model?.wrappedValue = m
            onStroke?(m)
            return true
        case .line:
            // Endpoints come from shared recognition (isolated tail outliers
            // already excluded); view-to-mm conversion happens exactly once.
            let (a, b, automatic) = lineGeometry(rawStart, rawEnd)
            m.picks.removeAll()
            let start = SketchUV(a), end = SketchUV(b)
            guard start.distance(to:end) > 1e-5 else {
                m.hint = AppText.text("Both ends snapped to the same point. Zoom in and draw it again.")
                model?.wrappedValue = m
                return false
            }
            if let automatic {
                m.hint = (automatic == .horizontal ? AppText.text("Horizontal line") : AppText.text("Vertical line")) + AppText.text(" · Auto-constrained")
            } else {
                m.hint = AppText.text("Line")
            }
            m.addSegment(from:start, to:end, through:nil, automatic:automatic)
            if m.activeContour == nil { m.hint += AppText.text(" · Profile closed") }
            model?.wrappedValue = m
            onStroke?(m)
            return true
        }
    }
    func validateStroke(_ pointer: ObjectIdentifier) -> Bool {
        guard input.owns(pointer, in: inputContext) else {
            resetConstruction()
            cancel()
            return false
        }
        return true
    }

    @objc func interruptStroke() {
        guard input.active else { return }
        resetConstruction()
        if let stroke, input.owns(ObjectIdentifier(stroke), in: inputContext) {
            if let trimStart { onHandle?(trimStart) }
            if let drag = handleDrag, handleMoved { onHandle?(drag.original) }
        }
        cancel()
    }

    func handleTouchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let stroke, touches.contains(stroke) { interruptStroke() }
    }
}
