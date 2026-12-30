// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
import UIKit

enum SelfTestFixture {
    static func url(named name: String, ext: String) -> URL? {
        if let bundled = Bundle.main.url(forResource: name, withExtension: ext) {
            return bundled
        }
        let temporary = FileManager.default.temporaryDirectory
            .appendingPathComponent("\(name).\(ext)")
        if FileManager.default.fileExists(atPath: temporary.path) { return temporary }
        if let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first {
            let candidate = documents.appendingPathComponent("\(name).\(ext)")
            if FileManager.default.fileExists(atPath: candidate.path) { return candidate }
        }
        return nil
    }
}

struct DragReplay: Decodable {
    struct View: Decodable {
        let originInView: SketchUV
        let unitsPerMm, rotationRad: Double
    }
    struct Initial: Decodable {
        let revision: UInt64
        let profiles: [[SketchUV]]
        let selectedEdges: [[Int]]
        let snap: Bool
    }
    struct Sample: Decodable {
        let time: UInt64
        let phase: String
        let point: CGPoint
        init(time: UInt64, phase: String, point: CGPoint) {
            self.time = time
            self.phase = phase
            self.point = point
        }
        init(from decoder: Decoder) throws {
            var row = try decoder.unkeyedContainer()
            time = try row.decode(UInt64.self)
            guard try row.decode(Int.self) == 1, try row.decode(String.self) == "pen" else {
                throw CocoaError(.coderInvalidValue)
            }
            phase = try row.decode(String.self)
            point = CGPoint(x:try row.decode(Double.self),y:try row.decode(Double.self))
        }
    }
    struct Expected: Decodable {
        let previewSnapUV: SketchUV?
        let committedProfile0: [SketchUV]
        let undoDelta: Int
    }
    struct Trace: Decodable {
        let name: String
        let events: [Sample]
        let expect: Expected
    }
    struct Result: Equatable {
        var previews: [[SketchProfile]?] = []
        var snaps: [SketchUV?] = []
        var commands: [SketchCommand] = []
        var picks: [SketchPick] = []
        static func == (lhs: Result,rhs: Result) -> Bool {
            lhs.previews == rhs.previews && lhs.snaps == rhs.snaps &&
                lhs.commands.map(\.profiles) == rhs.commands.map(\.profiles) && lhs.picks == rhs.picks
        }
    }
    let format: String
    let transform: View
    let initial: Initial
    let cases: [Trace]

    static func load() throws -> DragReplay {
        guard let url = SelfTestFixture.url(named:"sketch-drag-v1",ext:"json") else {
            throw CocoaError(.fileNoSuchFile)
        }
        return try JSONDecoder().decode(Self.self,from:Data(contentsOf:url))
    }

    func draft() -> Draft {
        var d = Draft()
        d.name = "M1"
        d.snap = initial.snap
        d.center = .zero
        d.rotation = transform.rotationRad
        d.scale = transform.unitsPerMm/5
        d.offset = CGSize(width:transform.originInView.u-300,height:transform.originInView.v-300)
        for points in initial.profiles {
            for (a,b) in zip(points,points.dropFirst()) { d.addSegment(from:a,to:b,through:nil) }
        }
        d.picks = initial.selectedEdges.map { SketchPick(kind:.edge,contour:$0[0],index:$0[1]) }
        return d
    }

    @MainActor func compare(_ trace: Trace,_ source: Draft) -> (result: Result?, issue: String?) {
        let bounds = CGRect(x:0,y:0,width:600,height:600)
        guard let legacy = SketchSurface(frame:bounds).replay(trace,source,shared:false,base:initial.revision) else {
            return (nil, "legacy path produced no result")
        }
        guard let shared = SketchSurface(frame:bounds).replay(trace,source,shared:true,base:initial.revision) else {
            return (nil, "shared path produced no result")
        }
        guard Self.equivalent(legacy, shared) else {
            let mismatch = legacy.previews != shared.previews ? "previews" :
                legacy.snaps != shared.snaps ? "snaps" : "commands"
            return (nil, "legacy/shared \(mismatch) differ")
        }
        guard shared.commands.count == trace.expect.undoDelta else {
            return (nil, "commit count \(shared.commands.count), want \(trace.expect.undoDelta)")
        }
        guard (shared.snaps.last ?? nil) == trace.expect.previewSnapUV else {
            return (nil, "last snap \((shared.snaps.last ?? nil).map { "\($0)" } ?? "nil")")
        }
        let profiles = shared.commands.first?.profiles ?? source.profiles
        guard profiles[0].vertexCount == trace.expect.committedProfile0.count,
              profiles.dropFirst() == source.profiles.dropFirst() else {
            return (nil, "committed profiles changed")
        }
        for (i,p) in trace.expect.committedProfile0.enumerated() {
            guard profiles[0].vertex(i).distance(to:p)<1e-6 else {
                return (nil, "vertex \(i) at \(profiles[0].vertex(i)), want \(p)")
            }
        }
        return (shared, nil)
    }

    private static let bounds = CGRect(x:0,y:0,width:600,height:600)

    private static func line(_ a: SketchUV, _ b: SketchUV) -> SketchProfile {
        SketchProfile(start:a, radius:0, chain:[SketchSegment(end:b, through:nil, restart:nil)])
    }

    private static func draft(_ name: String) -> Draft {
        var d = Draft()
        d.id = 1
        d.name = name
        d.center = .zero
        d.offset = CGSize(width:-200, height:0)
        return d
    }

    private static func trace(_ name: String, _ events: [(UInt64, String, CGPoint)]) -> Trace {
        Trace(name:name, events:events.map { Sample(time:$0.0, phase:$0.1, point:$0.2) },
              expect:Expected(previewSnapUV:nil, committedProfile0:[], undoDelta:0))
    }

    @MainActor private static func compare(_ name: String, _ source: Draft,
                                           _ events: [(UInt64, String, CGPoint)], revision: UInt64)
        -> (result: Result?, issue: String?) {
        let trace = trace(name, events)
        guard let legacy = SketchSurface(frame:bounds).replay(trace, source, shared:false, base:revision) else {
            return (nil, "legacy path produced no result")
        }
        guard let shared = SketchSurface(frame:bounds).replay(trace, source, shared:true, base:revision) else {
            return (nil, "shared path produced no result")
        }
        guard equivalent(legacy, shared) else { return (nil, "legacy/shared result differs") }
        return (shared, nil)
    }

    private static func equivalent(_ a: SketchUV?, _ b: SketchUV?) -> Bool {
        switch (a,b) {
        case (nil,nil): return true
        case let (a?,b?): return a.distance(to:b) < 1e-6
        default: return false
        }
    }

    private static func equivalent(_ a: SketchProfile, _ b: SketchProfile) -> Bool {
        guard abs(a.radius-b.radius) < 1e-9, a.start.distance(to:b.start) < 1e-6,
              a.chain.count == b.chain.count else { return false }
        for (x,y) in zip(a.chain,b.chain) {
            guard x.end.distance(to:y.end) < 1e-6, equivalent(x.through,y.through),
                  equivalent(x.restart,y.restart) else { return false }
        }
        return true
    }

    private static func equivalent(_ a: [SketchProfile]?, _ b: [SketchProfile]?) -> Bool {
        switch (a,b) {
        case (nil,nil): return true
        case let (a?,b?):
            return a.count == b.count && zip(a,b).allSatisfy { equivalent($0,$1) }
        default: return false
        }
    }

    private static func equivalent(_ a: Result, _ b: Result) -> Bool {
        guard a.picks == b.picks, a.previews.count == b.previews.count,
              a.snaps.count == b.snaps.count, a.commands.count == b.commands.count else { return false }
        for (x,y) in zip(a.previews,b.previews) where !equivalent(x,y) { return false }
        for (x,y) in zip(a.snaps,b.snaps) where !equivalent(x,y) { return false }
        for (x,y) in zip(a.commands,b.commands) where !equivalent(x.profiles,y.profiles) { return false }
        return true
    }

    private static func near(_ a: SketchUV, _ b: SketchUV) -> Bool {
        a.distance(to:b) < 1e-6
    }

    // Adapter-level cases that are not part of the versioned JSON example.
    // They exercise supported topology and constraints through the same
    // SketchSurface methods as Pencil input.
    @MainActor static func verifyAdapter(revision: UInt64) -> String? {
        var equal = draft("equal")
        equal.snap = false
        equal.profiles = [line(SketchUV(u:0,v:0), SketchUV(u:20,v:0)),
                          line(SketchUV(u:20,v:0), SketchUV(u:20,v:20))]
        equal.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let equalTrace: [(UInt64,String,CGPoint)] = [
            (0,"down",CGPoint(x:200,y:300)),
            (10000,"move",CGPoint(x:225,y:290)),
            (20000,"up",CGPoint(x:225,y:290))
        ]
        let equalCheck = compare("equal-vertices", equal, equalTrace, revision:revision)
        guard let equalResult = equalCheck.result else { return "equal-vertices: \(equalCheck.issue ?? "mismatch")" }
        guard let equalProfiles = equalResult.commands.first?.profiles, equalProfiles.count == 2,
              near(equalProfiles[0].chain[0].end, SketchUV(u:25,v:2)),
              near(equalProfiles[1].start, SketchUV(u:25,v:2)),
              near(equalProfiles[1].chain[0].end, SketchUV(u:20,v:20)),
              equalResult.snaps.allSatisfy({ $0 == nil }) else {
            return "equal-vertices: geometry or snap"
        }

        var corner = draft("corner")
        corner.snap = false
        corner.profiles = [SketchProfile(start:SketchUV(u:0,v:0), radius:0, chain:[
            SketchSegment(end:SketchUV(u:20,v:0), through:nil, restart:nil),
            SketchSegment(end:SketchUV(u:20,v:20), through:nil, restart:nil),
            SketchSegment(end:SketchUV(u:0,v:0), through:nil, restart:nil)
        ])]
        corner.constraints = [
            SketchConstraint(id:1, kind:.horizontal, contour:0, edge:0),
            SketchConstraint(id:2, kind:.vertical, contour:0, edge:1)
        ]
        corner.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let cornerTrace: [(UInt64,String,CGPoint)] = [
            (0,"down",CGPoint(x:200,y:300)),
            (10000,"move",CGPoint(x:228,y:241)),
            (20000,"up",CGPoint(x:228,y:241))
        ]
        let cornerCheck = compare("axis-constraints", corner, cornerTrace, revision:revision)
        guard let cornerResult = cornerCheck.result else {
            return "axis-constraints: \(cornerCheck.issue ?? "mismatch")"
        }
        guard let constrained = cornerResult.commands.first?.profiles?.first, constrained.closed,
              near(constrained.start, SketchUV(u:0,v:0)),
              near(constrained.chain[0].end, SketchUV(u:25.6,v:0)),
              near(constrained.chain[1].end, SketchUV(u:25.6,v:20)) else {
            return "axis-constraints: geometry"
        }

        var tap = draft("tap")
        tap.profiles = [line(SketchUV(u:0,v:0), SketchUV(u:20,v:0))]
        tap.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let tapTrace: [(UInt64,String,CGPoint)] = [
            (0,"down",CGPoint(x:200,y:300)),
            (10000,"move",CGPoint(x:201,y:302)),
            (20000,"up",CGPoint(x:201,y:302))
        ]
        let tapCheck = compare("tap-selection", tap, tapTrace, revision:revision)
        guard let tapResult = tapCheck.result else { return "tap-selection: \(tapCheck.issue ?? "mismatch")" }
        guard tapResult.commands.isEmpty, tapResult.picks.count == 2,
              tapResult.picks.contains(SketchPick(kind:.vertex,contour:0,index:1)) else {
            return "tap-selection: commands or selection"
        }

        var rotated = draft("rotated")
        rotated.snap = false
        rotated.rotation = .pi / 2
        rotated.scale = 2
        rotated.offset = CGSize(width:-200, height:0)
        rotated.profiles = [line(SketchUV(u:0,v:0), SketchUV(u:20,v:0))]
        rotated.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let rotatedTrace: [(UInt64,String,CGPoint)] = [
            (0,"down",viewPoint(SketchUV(u:20,v:0), rotated)),
            (10000,"move",viewPoint(SketchUV(u:24,v:7), rotated)),
            (20000,"up",viewPoint(SketchUV(u:24,v:7), rotated))
        ]
        let rotatedCheck = compare("rotated-view", rotated, rotatedTrace, revision:revision)
        guard let rotatedResult = rotatedCheck.result else {
            return "rotated-view: \(rotatedCheck.issue ?? "mismatch")"
        }
        guard let rotatedProfiles = rotatedResult.commands.first?.profiles,
              near(rotatedProfiles[0].chain[0].end, SketchUV(u:24,v:7)) else {
            return "rotated-view: geometry"
        }

        // Unsupported geometry must leave the existing Swift drag as the only
        // active path; forcing the shared path must not capture the gesture.
        var fallback = draft("fallback")
        fallback.profiles = [line(SketchUV(u:0,v:0), SketchUV(u:20,v:0))]
        fallback.profiles.append(SketchProfile(start:SketchUV(u:50,v:50), radius:5, chain:[]))
        fallback.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        let fallbackTrace = trace("fallback", tapTrace)
        guard SketchSurface(frame:bounds).replay(fallbackTrace, fallback, shared:false, base:revision) != nil,
              SketchSurface(frame:bounds).replay(fallbackTrace, fallback, shared:true, base:revision) == nil else {
            return "fallback: unsupported geometry captured"
        }
        return nil
    }

    private static func viewPoint(_ world: SketchUV, _ draft: Draft) -> CGPoint {
        let unitScale = min(bounds.width, bounds.height) / 120 * draft.scale
        let pivot = CGPoint(x:bounds.midX + draft.offset.width, y:bounds.midY + draft.offset.height)
        let dx = (world.u - Double(draft.center.x)) * Double(unitScale)
        let dy = -(world.v - Double(draft.center.y)) * Double(unitScale)
        let angle = Double(draft.rotation)
        let c = cos(angle), s = sin(angle)
        return CGPoint(x:pivot.x + dx * c - dy * s, y:pivot.y + dx * s + dy * c)
    }
}
#endif
