// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd

enum MeasureField: String, CaseIterable {
    case length, radius, sweep, arcLength, direction
    case start, end, middle, center
    var title: String {
        switch self {
        case .length: return AppText.text("Length")
        case .radius: return AppText.text("Radius")
        case .sweep: return AppText.text("Central angle")
        case .arcLength: return AppText.text("Arc length")
        case .direction: return AppText.text("Direction angle")
        case .start: return AppText.text("Start point")
        case .end: return AppText.text("End point")
        case .middle: return AppText.text("Midpoint")
        case .center: return AppText.text("Center")
        }
    }
    var degrees: Bool { self == .sweep || self == .direction }
    var coordinate: Bool { [.start,.end,.middle,.center].contains(self) }
}

struct EdgeMeasurements {
    let pick: SketchPick
    let a,b: SketchUV
    let center: SketchUV?
    let sweep: Double
    let radius: Double
    let splineEdge: Bool
    let splineMiddle: SketchUV?
    let splineLength: Double
    let shared: rad_measure?
    var circle: Bool { pick.kind == .circle }
    var arc: Bool { center != nil && !circle }
    var sharedBacked: Bool { shared != nil }
    var span: Double { arc ? radius * abs(sweep) : splineEdge ? splineLength : a.distance(to: b) }
    var angle: Double { atan2(b.v-a.v,b.u-a.u) }
    var fields: [MeasureField] {
        circle ? [.radius] : arc ? [.radius,.sweep,.arcLength] : splineEdge ? [] : [.length,.direction]
    }
    var points: [MeasureField] {
        circle ? [.center] : arc ? [.start,.middle,.end,.center] : splineEdge ? [] : [.start,.middle,.end]
    }
    init?(_ d: Draft) {
        guard let pick = d.picks.last, d.profiles.indices.contains(pick.contour) else { return nil }
        let p = d.profiles[pick.contour]
        guard p.ellipse == nil else { return nil }
        self.pick = pick
        let isSpline = pick.kind == .edge && p.chain.indices.contains(pick.index) && p.isSpline(pick.index)
        self.splineEdge = isSpline
        if isSpline {
            let samples = p.splineSamples(edge: pick.index, steps: 24)
            self.splineMiddle = samples.isEmpty ? nil : samples[samples.count / 2]
            self.splineLength = zip(samples, samples.dropFirst()).reduce(0) { $0 + $1.0.distance(to: $1.1) }
        } else {
            self.splineMiddle = nil
            self.splineLength = 0
        }
        if let shared = SharedMeasure.measure(d,pick:pick) {
            self.shared = shared
            a = SketchUV(u:shared.a.u,v:shared.a.v)
            b = SketchUV(u:shared.b.u,v:shared.b.v)
            center = shared.kind == UInt32(RAD_MEASURE_LINE) ? nil :
                SketchUV(u:shared.center.u,v:shared.center.v)
            sweep = shared.sweep
            radius = shared.radius
            return
        }
        self.shared = nil
        if pick.kind == .circle && p.isCircle {
            a = p.start; b = p.start; center = p.start; radius = p.radius; sweep = 2 * .pi
            return
        }
        guard pick.kind == .edge, p.chain.indices.contains(pick.index) else { return nil }
        a = p.from(pick.index); b = p.to(pick.index)
        if isSpline { center = nil; sweep = 0; radius = 0; return }
        if let geometry = p.arcGeometry(edge:pick.index) {
            center = geometry.center; sweep = geometry.sweep; radius = geometry.radius
        } else {
            guard p.isStraight(pick.index) else { return nil }
            center = nil; sweep = 0; radius = 0
        }
    }
    func polar(_ fraction: Double, r: Double, turn: Double) -> SketchUV {
        let c = center ?? a
        let t = atan2(a.v-c.v,a.u-c.u) + turn*fraction
        return SketchUV(u:c.u+r*cos(t),v:c.v+r*sin(t))
    }
    func point(_ f: MeasureField) -> SketchUV {
        if let shared, let point = SharedMeasure.point(shared,field:f) { return point }
        switch f {
        case .start: return a
        case .end: return b
        case .center: return center ?? a
        case .middle where splineEdge: return splineMiddle ?? SketchUV(u:(a.u+b.u)/2,v:(a.v+b.v)/2)
        default: return arc ? polar(0.5,r:radius,turn:sweep) : SketchUV(u:(a.u+b.u)/2,v:(a.v+b.v)/2)
        }
    }
    func value(_ f: MeasureField, y: Bool = false) -> Double {
        if let shared, let value = SharedMeasure.value(shared,field:f,y:y) { return value }
        switch f {
        case .length: return splineEdge ? splineLength : a.distance(to:b)
        case .radius: return radius
        case .sweep: return abs(sweep)*180 / .pi
        case .arcLength: return radius*abs(sweep)
        case .direction: return angle*180 / .pi
        default: return y ? point(f).v : point(f).u
        }
    }
    func command(_ draft: Draft, field: MeasureField, y: Bool, value: Double) -> SketchCommand? {
        if shared != nil { return sharedCommand(draft,field:field,y:y,value:value) }
        return legacyCommand(draft,field:field,y:y,value:value)
    }

    func sharedCommand(_ draft: Draft, field: MeasureField, y: Bool,
                               value: Double) -> SketchCommand? {
        if draft.id != 0, !splineEdge, !draft.hasSpline {
            if arc, field == .radius || field == .sweep || field == .arcLength {
                return SketchCommand.arcDimension(draft.id, contour: pick.contour, edge: pick.index,
                                                  field: field, value: value, currentRadius: radius)
            }
            if !arc, !circle, field == .direction {
                return SketchCommand.lineDirection(draft.id, contour: pick.contour, edge: pick.index, value: value)
            }
        }
        guard !splineEdge, !draft.hasSpline else { return nil }
        guard let code = SharedMeasure.fieldCode(field) else { return nil }
        let (sourceProfiles,sourceSegments) = SharedSelection.geometry(draft)
        var outProfiles = [rad_profile_view](repeating:rad_profile_view(),count:sourceProfiles.count)
        var outSegments = [rad_segment_view](repeating:rad_segment_view(),count:sourceSegments.count)
        var result = rad_edit_result()
        let status = rad_measure_edit_v1(
            sourceProfiles, UInt32(sourceProfiles.count), sourceSegments, UInt32(sourceSegments.count),
            SharedSelection.rawPick(pick), code, y ? 1 : 0, value,
            &outProfiles, &outSegments, &result)
        guard status == 1 else { return nil }
        if result.kind == UInt32(RAD_EDIT_DIMENSION) {
            return .dimension(draft.id,contour:Int(result.contour),edge:Int(result.index),
                              value:result.value)
        }
        guard result.kind == UInt32(RAD_EDIT_RESHAPE) else { return nil }
        let updated = SharedSelection.apply(draft,profiles:outProfiles,segments:outSegments)
        var command = SketchCommand.put(updated)
        command.action = "reshape"
        return command
    }

    func legacyCommand(_ draft: Draft, field: MeasureField, y: Bool,
                               value: Double) -> SketchCommand? {
        guard value.isFinite, abs(value)<=100000, value>0 || field.coordinate || field == .direction else { return nil }
        let ci = pick.contour, i = pick.index
        if field == .length || (circle && field == .radius) {
            return .dimension(draft.id,contour:ci,edge:i,value:value)
        }
        var p = draft.profiles[ci]
        var first = a, last = b
        if field.coordinate {
            let old = point(field)
            let du = y ? 0 : value-old.u, dv = y ? value-old.v : 0
            func moved(_ v: SketchUV) -> SketchUV { SketchUV(u:v.u+du,v:v.v+dv) }
            if field != .end { first = moved(a) }
            if field != .start { last = moved(b) }
            if arc && (field == .center || field == .middle) {
                p.chain[i].through = moved(point(.middle))
            }
        } else if field == .direction {
            let t = value * .pi/180, len = a.distance(to:b)
            last = SketchUV(u:a.u+len*cos(t),v:a.v+len*sin(t))
        } else {
            let r = field == .radius ? value : radius
            let magnitude = field == .sweep ? value * .pi/180 : field == .arcLength ? value/r : abs(sweep)
            guard magnitude > 0, magnitude < 2 * .pi else { return nil }
            let turn = sweep < 0 ? -magnitude : magnitude
            first = polar(0,r:r,turn:turn)
            last = polar(1,r:r,turn:turn)
            p.chain[i].through = polar(0.5,r:r,turn:turn)
        }
        return reshape(draft,p,first,last)
    }

    // Compute from the original geometry to avoid accumulating drag error.
    func dragged(_ draft: Draft, from origin: SketchUV, to tip: SketchUV, resize: Bool) -> SketchCommand? {
        if resize {
            guard arc, let center else { return nil }
            let r = radius + tip.distance(to:center) - origin.distance(to:center)
            return command(draft,field:.radius,y:false,value:max(0.05,r))
        }
        if let shared = SharedSketchMotion(draft).update(from:origin,to:tip,tolerance:0) {
            return shared.command
        }
        return SketchMotion(draft).update(from:origin,to:tip,tolerance:0)?.command
    }

    func reshape(_ draft: Draft,_ profile: SketchProfile,_ first: SketchUV,_ last: SketchUV) -> SketchCommand {
        var d = draft, p = profile
        let ci = pick.contour, i = pick.index
        if circle { p.start = first }
        else {
            let closed = p.closed
            if i == 0 {
                p.start = first
                if closed { p.chain[p.chain.count-1].end = first }
            } else { p.chain[i-1].end = first }
            p.chain[i].end = last
            if closed && i == p.chain.count-1 { p.start = last }
        }
        d.profiles[ci] = p
        var command = SketchCommand.put(d)
        command.action = "reshape"
        return command
    }
}

// Build connectivity once at Pencil down. A closed chain's last end and
// first point refer to one vertex. A restart has its own start position.
struct SketchMotion {
    struct Snap {
        let source: SketchUV
        let target: SketchUV
    }
    let draft: Draft
    let starts: [SketchUV]
    let targets: [SketchUV]
    let xNodes, yNodes: Set<SketchPick>
    let segments: [(Int,Int,SketchPick,SketchPick)]
    let circles: [Int]
    let handlePoint: SketchUV?

    static func linked(_ seeds: Set<SketchPick>, _ pairs: [(SketchPick,SketchPick)],
                               fixed: SketchPick?) -> Set<SketchPick> {
        var graph: [SketchPick:[SketchPick]] = [:]
        for (a,b) in pairs {
            graph[a,default:[]].append(b)
            graph[b,default:[]].append(a)
        }
        var result = seeds, queue = Array(seeds)
        while let p = queue.popLast() {
            for other in graph[p] ?? [] where result.insert(other).inserted { queue.append(other) }
        }
        if let fixed, result.contains(fixed) { return [] }
        return result
    }

    init(_ d: Draft, handle: SketchPick? = nil, end: Bool = false) {
        draft = d
        if let handle {
            let profile = d.profiles[handle.contour]
            handlePoint = end ? profile.to(handle.index) : profile.from(handle.index)
        } else { handlePoint = nil }
        var seeds = Set<SketchPick>(), fixed: SketchPick?
        var nodes: [SketchPick:SketchUV] = [:]
        var shared: [SketchUV:SketchPick] = [:]
        var both: [(SketchPick,SketchPick)] = [], x = both, y = both
        var edges: [(Int,Int,SketchPick,SketchPick)] = []
        var centers: [Int] = []
        let selection = Set(d.picks)
        func vertex(_ ci: Int,_ i: Int) -> SketchPick {
            SketchPick(kind:.vertex,contour:ci,index:i)
        }
        for (ci,p) in d.profiles.enumerated() {
            let closed = p.closed
            func record(_ key: SketchPick,_ point: SketchUV) {
                nodes[key] = point
                if !p.isCircle {
                    if let existing = shared[point] { both.append((existing,key)) }
                    else { shared[point] = key }
                }
            }
            for i in 0..<p.vertexCount {
                let key = vertex(ci,i)
                record(key,p.vertex(i))
                if handle == nil && selection.contains(key) { seeds.insert(key) }
            }
            if p.isCircle {
                centers.append(ci)
                if handle == nil && selection.contains(SketchPick(kind:.circle,contour:ci,index:0)) {
                    seeds.insert(vertex(ci,0))
                }
            }
            for i in p.chain.indices {
                let pick = SketchPick(kind:.edge,contour:ci,index:i)
                let a = p.chain[i].restart == nil ? vertex(ci,i) : pick
                if let restart = p.chain[i].restart { record(a,restart) }
                let b = vertex(ci,closed && i+1 == p.chain.count ? 0 : i+1)
                edges.append((ci,i,a,b))
                if handle == pick {
                    seeds.insert(end ? b : a)
                    fixed = end ? a : b
                } else if handle == nil && selection.contains(pick) {
                    seeds.insert(a); seeds.insert(b)
                }
            }
        }
        for c in d.constraints {
            switch c.kind {
            case .coincident:
                both.append((vertex(c.contour,c.vertex),vertex(c.contourB,c.vertexB)))
            case .horizontal,.vertical:
                let p = d.profiles[c.contour]
                let j = p.closed && c.edge+1 == p.chain.count ? 0 : c.edge+1
                let pair = (vertex(c.contour,c.edge),vertex(c.contour,j))
                if c.kind == .horizontal { y.append(pair) } else { x.append(pair) }
            default: break
            }
        }
        let u = Self.linked(seeds,both+x,fixed:fixed)
        let v = Self.linked(seeds,both+y,fixed:fixed)
        xNodes = u; yNodes = v
        let moving = u.union(v)
        segments = edges.filter { moving.contains($0.2) || moving.contains($0.3) }
        circles = centers.filter { moving.contains(vertex($0,0)) }
        starts = seeds.compactMap { d.profiles[$0.contour].isCircle ? nil : nodes[$0] }
        targets = d.snap ? shared.compactMap { moving.contains($0.value) ? nil : $0.key } : []
    }

    func update(from origin: SketchUV, to tip: SketchUV, tolerance: Double,
                previous: Snap? = nil) -> (command: SketchCommand, snap: Snap?)? {
        // Endpoints follow the tip. A body drag keeps the grab offset.
        let anchor = handlePoint ?? origin
        var du = xNodes.isEmpty ? 0 : tip.u-anchor.u
        var dv = yNodes.isEmpty ? 0 : tip.v-anchor.v
        var snap: Snap?
        var limit = tolerance
        func candidate(_ a: SketchUV,_ b: SketchUV) {
            if xNodes.isEmpty && abs(b.u-a.u)>1e-8 { return }
            if yNodes.isEmpty && abs(b.v-a.v)>1e-8 { return }
            let dist = hypot(b.u-a.u-du,b.v-a.v-dv)
            guard dist < limit else { return }
            limit = dist
            snap = Snap(source:a,target:b)
        }
        if let previous {
            limit = tolerance*1.45
            candidate(previous.source,previous.target)
            limit = tolerance
        }
        if snap == nil && tolerance > 0 {
            for a in starts {
                for b in targets where abs(b.u-a.u-du) < limit { candidate(a,b) }
            }
        }
        func moved(_ p: SketchUV,_ key: SketchPick) -> SketchUV {
            if let snap, p == snap.source { return snap.target }
            return SketchUV(u:p.u+(xNodes.contains(key) ? du : 0),v:p.v+(yNodes.contains(key) ? dv : 0))
        }
        if let hit = snap {
            du = hit.target.u-hit.source.u; dv = hit.target.v-hit.source.v
            // Never magnetize an edge to zero length.
            for (ci,i,a,b) in segments {
                let p = draft.profiles[ci]
                if moved(p.from(i),a).distance(to:moved(p.to(i),b)) < 1e-7 {
                    return update(from:origin,to:tip,tolerance:0)
                }
            }
        }
        var result = draft
        for ci in circles {
            result.profiles[ci].start = moved(draft.profiles[ci].start,SketchPick(kind:.vertex,contour:ci,index:0))
        }
        for (ci,p) in draft.profiles.enumerated() where p.standalonePoint == true {
            // Vertex-only profiles have no segments for the loop below to write
            // their position back through; project vertex 0 from the same motion.
            let key = SketchPick(kind:.vertex, contour:ci, index:0)
            result.profiles[ci].start = moved(p.start, key)
        }
        for (ci,i,a,b) in segments {
            let p = draft.profiles[ci]
            let old = p.from(i), last = p.to(i)
            let first = moved(old,a), end = moved(last,b)
            guard first.distance(to:end)>1e-7 else { return nil }
            if i == 0 { result.profiles[ci].start = first }
            if p.chain[i].restart != nil { result.profiles[ci].chain[i].restart = first }
            result.profiles[ci].chain[i].end = end
            if let mid = p.chain[i].through {
                // Carry the through point in the chord's frame so even a
                // major arc keeps its signed angle when either end moves.
                let x = last.u-old.u, y = last.v-old.v
                let dx = end.u-first.u, dy = end.v-first.v
                let den = x*x+y*y
                guard den > 1e-14 else { return nil }
                let c = (dx*x+dy*y)/den, s = (dy*x-dx*y)/den
                result.profiles[ci].chain[i].through = SketchUV(
                    u:first.u+c*(mid.u-old.u)-s*(mid.v-old.v),
                    v:first.v+s*(mid.u-old.u)+c*(mid.v-old.v))
            }
            if p.isSpline(i) {
                // A spline is one edge: carry its interior knots with whichever
                // endpoint moved (or with the whole-edge translation).
                let endDx = end.u-last.u, endDy = end.v-last.v
                let startDx = first.u-old.u, startDy = first.v-old.v
                let useStart = abs(endDx) + abs(endDy) < 1e-12 && abs(startDx) + abs(startDy) > 1e-12
                let dx = useStart ? startDx : endDx, dy = useStart ? startDy : endDy
                if let knots = p.chain[i].spline, !knots.isEmpty {
                    result.profiles[ci].chain[i].spline = knots.map {
                        SketchUV(u:$0.u+dx, v:$0.v+dy)
                    }
                }
                if let handles = p.chain[i].splineHandles, !handles.isEmpty {
                    result.profiles[ci].chain[i].splineHandles = handles.map {
                        SketchUV(u:$0.u+dx, v:$0.v+dy)
                    }
                }
            }
        }
        var command = SketchCommand.put(result)
        command.action = "reshape"
        return (command,snap)
    }
}
