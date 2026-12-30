// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation
import simd
import UIKit

#if !UI_PREVIEW
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
extension DocumentSession {
    // Save a real independent project, then exercise a guarded overwrite
    // against its own baseline. Never change the editing session's receipt.
    func writeSoakSlot(_ url: URL) throws -> (String, UInt64) {
        let revision = core.revision()
        let copy = try core.saveIndependentProject(url.path)
        guard copy.documentID != core.documentID, copy.revision() == revision else {
            throw CocoaError(.fileWriteUnknown)
        }
        try copy.saveProject(url.path, create: false, revision: revision)
        return (copy.documentID, revision)
    }

    func sample() throws -> PlateState {
        let block = ModelEdit(op:.extrude,data:[0,0,80,50])
        let staged = try apply(block,revision:0,preview:true)
        let base = try apply(block,revision:0)
        guard staged.id == base.id, let scene = base.mesh,
              let top = scene.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.999 }) else { throw CocoaError(.coderInvalidValue) }
        let id = PickID(UInt32(top.body),UInt32(top.element))
        let hole = ModelEdit(op:.through,body:Int32(id.x),face:Int32(id.y),plane:3,
                             profile:1,data:[40,25,10])
        let cut = try apply(hole,revision:base.revision)
        guard let mesh = cut.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"]
            else { throw CocoaError(.coderInvalidValue) }
        var edges = Set<Double>()
        for i in 0..<(refs.count/8) {
            func coord(_ j:Int) -> Float { lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset:i*24+j*4,as:Float.self) } }
            if (coord(0) == 0 || coord(0) == 80) && abs(coord(2)-coord(5))>5.99 {
                edges.insert(Double(refs.withUnsafeBytes { $0.loadUnaligned(fromByteOffset:i*8+4,as:UInt32.self) }))
            }
        }
        guard edges.count == 4 else { throw CocoaError(.coderInvalidValue) }
        let round = ModelEdit(op:.fillet,body:Int32(id.x),amount:3,data:edges.sorted())
        let final = try apply(round,revision:cut.revision)
        let back = try apply(ModelEdit(op:.undo),revision:final.revision)
        let restored = try apply(ModelEdit(op:.redo),revision:back.revision)
        guard abs(back.volume-cut.volume)<1e-5, abs(restored.volume-23482.407105255374)<1e-5,
              restored.items.count == 7 else { throw CocoaError(.coderInvalidValue) }
        return restored
    }

    @MainActor
    private static func verifySketchReview(_ command: SketchCommand, original: DocumentSession,
                                            base: PlateState, draft: Draft) async throws -> Bool {
        let store = EditorStore()
        store.install(original, state: base)
        let expired = SketchEditTool(.profile, in: store)
        _ = try await expired.preview(command, in: store)
        let other = DocumentSession()
        var fresh = draft
        fresh.id = 0
        let opened = try await other.applySketch(.put(fresh))
        store.install(other, state: opened)
        guard opened.revision == base.revision, !expired.take(in: store) else { return false }
        let source = store.origin
        do {
            _ = try await store.sketch(command, from: source, proposal: expired)
            return false
        } catch is CancellationError {}
        let steps = await other.historyStats().steps
        let stale = SketchEditTool(.profile, in: store)
        _ = try await stale.preview(command, in: store)
        let invalid = SketchEditTool(.profile, in: store)
        _ = try await invalid.preview(command, in: store)
        guard !stale.take(in: store), invalid.take(in: store) else { return false }
        do {
            _ = try await store.sketch(.put(fresh), from: source, proposal: invalid)
            return false
        } catch is CancellationError {}
        let valid = SketchEditTool(.profile, in: store)
        let shown = try await valid.preview(command, in: store)
        guard await other.historyStats().steps == steps, valid.take(in: store), !valid.take(in: store) else { return false }
        let saved = try await store.sketch(command, from: source, proposal: valid)
        guard shown.sketches.first?.profiles.first?.start.u == -7,
              saved.sketches.first?.profiles.first?.start.u == -7,
              await other.historyStats().steps == steps + 1 else { return false }
        do {
            _ = try await other.confirmSketch(command, revision: opened.revision, ticket: valid.ticket.id)
            return false
        } catch is CancellationError {}
        return await original.historyStats().steps == steps
    }

    func verifyProfileTools() async throws -> Bool {
        var d = Draft()
        let size = CGSize(width:800,height:600)
        var rotated = Draft()
        rotated.center = CGPoint(x:10,y:0)
        rotated.scale = 1
        rotated.rotation = .pi/2
        rotated.offset = .zero
        var trace = ProfileEdit(.trim)
        trace.trimPath = [SketchUV(u:0,v:0),SketchUV(u:10,v:0)]
        let tail = rotated.canvasAnchor(size,tool:trace)
        guard abs(tail.x-400)<0.001, abs(tail.y-300)<0.001 else { return false }
        let origin = rotated.canvasAnchor(size)
        guard abs(origin.x-400)<0.001, abs(origin.y-250)<0.001 else { return false }
        for point in [origin,.zero,CGPoint(x:800,y:600),CGPoint(x:780,y:300)] {
            let tools = ProfileHandleControls.position(point,in:size,extent:CGSize(width:240,height:126),gap:32)
            guard (228...572).contains(tools.x), (63...537).contains(tools.y),
                  abs(tools.y-point.y) >= 95 else { return false }
            let pad = DimensionPad.position(point,in:size)
            guard (256...544).contains(pad.x), (148...452).contains(pad.y),
                  abs(point.x-pad.x)>148 || abs(point.y-pad.y)>148 else { return false }
        }
        let cells = DocumentSession()
        var circles = Draft()
        circles.name = "同心圆选区"
        circles.addCircle(center:SketchUV(u:0,v:0),radius:5)
        circles.addCircle(center:SketchUV(u:0,v:0),radius:10)
        let baseCells = try await cells.applySketch(.put(circles))
        guard let sk = baseCells.sketches.first, sk.parents == [1,-1],
              pickedContour([0,1],parents:sk.parents) == 0 else { return false }
        var cmd = ModelEdit(op:.extrude,sketchId:sk.id,contour:1,amount:10)
        let annulus = try await cells.apply(cmd,revision:baseCells.revision,preview:true)
        cmd.contour = 0
        let disk = try await cells.apply(cmd,revision:baseCells.revision)
        guard abs(annulus.volume-750*Double.pi)<1e-5, abs(disk.volume-250*Double.pi)<1e-5 else { return false }
        d.name = "轮廓工具"
        d.addSegment(from:SketchUV(u:-10,v:0), to:SketchUV(u:10,v:0), through:nil)
        d.addCircle(center:SketchUV(u:0,v:0), radius:5)
        let trial = DocumentSession()
        let base = try await trial.applySketch(.put(d))
        guard let snapshot = base.sketches.first else { return false }
        d.apply(snapshot)
        let edge = SketchPick(kind:.edge, contour:0, index:0)
        var emptySketch = Draft()
        emptySketch.id = 1
        emptySketch.picks = [edge]
        guard !emptySketch.canStartPattern, !d.canStartPattern else { return false }
        d.picks = [edge]
        guard d.canStartPattern else { return false }
        var offset = ProfileEdit(.offset)
        let firstKnob = d.canvasAnchor(size,tool:offset)
        offset.value = "8"
        let movedKnob = d.canvasAnchor(size,tool:offset)
        guard abs(hypot(movedKnob.x-firstKnob.x,movedKnob.y-firstKnob.y)-30*d.scale)<0.001 else { return false }
        for tool in ProfileTool.allCases {
            var input = ProfileEdit(tool)
            input.trimPick = edge
            input.hit = SketchUV(u:0,v:0)
            if tool == .mirror || tool == .circularPattern { input.u = "30" }
            if tool == .translate { input.u = "3" }
            guard let cmd = input.command(d) else { return false }
            let preview = try await trial.applySketch(cmd, previewOnly:true, baseRevision:base.revision)
            if tool == .translate {
                guard preview.sketches.first?.profiles.first?.start.u == -7,
                      try await Self.verifySketchReview(cmd, original: trial, base: base, draft: d) else { return false }
                continue
            }
            if tool == .rotate {
                guard let profiles = preview.sketches.first?.profiles, profiles.count == 2,
                      profiles[0].start.distance(to:SketchUV(u:0,v:-10)) < 1e-7 else { return false }
                continue
            }
            let expected = tool == .linearPattern || tool == .circularPattern ? 5 : 3
            guard preview.sketches.first?.profiles.count == expected else { return false }
        }
        for tool in [ProfileTool.translate, .rotate, .linearPattern, .circularPattern, .offset] {
            var input = ProfileEdit(tool)
            switch tool {
            case .translate: input.copyOriginal = true; input.u = "24"
            case .rotate: input.copyOriginal = true
            case .linearPattern:
                input.setTotal(true)
                guard Double(input.u) == 60 else { return false }
                input.count = 5
            case .circularPattern:
                input.u = "30"
                input.setTotal(true)
                guard Double(input.value) == 360 else { return false }
                input.count = 6
            case .offset: input.setSingle(true,draft:d)
            default: return false
            }
            guard let cmd = input.command(d) else { return false }
            let state = try await trial.applySketch(cmd,previewOnly:true,baseRevision:base.revision)
            guard let profiles = state.sketches.first?.profiles, profiles.first == d.profiles.first,
                  let last = profiles.last else { return false }
            switch tool {
            case .translate: guard profiles.count == 3, last.start.u == 14 else { return false }
            case .rotate: guard profiles.count == 3, abs(last.start.v+10)<1e-7 else { return false }
            case .linearPattern: guard profiles.count == 6, last.start.u == 50 else { return false }
            case .circularPattern: guard profiles.count == 7, abs(last.start.u-10)<1e-7 else { return false }
            case .offset: guard cmd.action == "offsetEdge", last.start.v == 2 else { return false }
            default: return false
            }
        }
        var sweep = ProfileEdit(.trim)
        sweep.trimPath = [SketchUV(u:0,v:-2),SketchUV(u:0,v:2)]
        guard let cut = sweep.command(d) else { return false }
        let swept = try await trial.applySketch(cut,previewOnly:true,baseRevision:base.revision)
        guard swept.sketches.first?.profiles.count == 3 else { return false }
        let other = DocumentSession()
        var array = ProfileEdit(.linearPattern)
        array.selectDirection(true)
        array.count = 3
        array.u = "3"
        array.v = "12"
        var fresh = Draft(snapshot:snapshot)
        fresh.id = 0
        let original = try await other.applySketch(.put(fresh))
        guard let newSnapshot = original.sketches.first else { return false }
        var work = Draft(snapshot:newSnapshot)
        work.picks = [edge]
        guard let create = array.command(work) else { return false }
        let made = try await other.applySketch(create)
        guard made.sketches.first?.profiles.count == 13 else { return false }
        let path = try await other.exportProjectCopy(named:"阵列回读")
        defer { try? FileManager.default.removeItem(at:path.deletingLastPathComponent()) }
        let reopened = DocumentSession()
        let (loaded,_) = try await reopened.load(path)
        guard let persisted = loaded.sketches.first, let record = persisted.patterns?.first,
              record.count2 == 3, record.u2 == 3 else { return false }
        work.apply(persisted)
        var continuation = work
        let end = continuation.profiles[record.first].end
        continuation.activeContour = record.first
        continuation.addSegment(from:end,to:SketchUV(u:end.u,v:end.v+5),through:nil)
        guard continuation.profiles.count == 14, continuation.profiles[record.first].chain.count == 1 else { return false }
        work.picks = [SketchPick(kind:.edge,contour:2,index:0)]
        var revised = ProfileEdit(pattern:record)
        revised.count = 2
        guard work.selectedPatterns.count == 1, let edit = revised.command(work) else { return false }
        let resized = try await reopened.applySketch(edit)
        guard resized.sketches.first?.profiles.count == 7 else { return false }
        let back = try await reopened.apply(ModelEdit(op:.undo),revision:resized.revision)
        guard back.sketches.first == persisted else { return false }
        var trim = ProfileEdit(.trim)
        trim.trimPick = edge
        trim.hit = SketchUV(u:0,v:0)
        guard let cmd = trim.command(d) else { return false }
        let changed = try await trial.applySketch(cmd, baseRevision:base.revision)
        let restored = try await trial.apply(ModelEdit(op:.undo), revision:changed.revision)
        return restored.sketches.first == snapshot
    }

    /// Sketch style token contract: the derived DOF fields decode into the
    /// definition-state cue, and a construction flag round-trips as data while
    /// keeping the contour unformable. This is a state-level check, not a
    /// screenshot/colour comparison.
    func verifySketchStyleRules() async throws -> Bool {
        let probe = DocumentSession()
        var rect = Draft()
        rect.name = "样式规则验证"
        let points = [SketchUV(u: 0, v: 0), SketchUV(u: 30, v: 0),
                      SketchUV(u: 30, v: 20), SketchUV(u: 0, v: 20),
                      SketchUV(u: 0, v: 0)]
        for (a, b) in zip(points, points.dropFirst()) {
            rect.addSegment(from: a, to: b, through: nil)
        }
        guard rect.ready, rect.constraints.isEmpty else { return false }
        var state = try await probe.applySketch(.put(rect))
        let snapshot = state.sketches.first(where: { $0.name == rect.name })
        guard let snapshot, snapshot.remainingDof == 8, snapshot.overConstrained == false,
              snapshot.definitionState == .underDefined else { return false }
        var marked = Draft(snapshot: snapshot)
        marked.profiles[0].construction = true
        var command = SketchCommand.put(marked)
        command.action = "reshape"
        state = try await probe.applySketch(command, baseRevision: state.revision)
        guard let constructed = state.sketches.first(where: { $0.id == snapshot.id }),
              constructed.profiles.first?.isConstruction == true else { return false }
        var refused = false
        do {
            _ = try await probe.apply(ModelEdit(op: .extrude, sketchId: snapshot.id, amount: 2),
                                      revision: state.revision)
        } catch { refused = true }
        guard refused else { return false }
        let undone = try await probe.apply(ModelEdit(op: .undo), revision: state.revision)
        guard undone.sketches.first(where: { $0.id == snapshot.id })?.profiles.first?.isConstruction != true else {
            return false
        }
        let relations: [SketchConstraint] = [
            SketchConstraint(id: 0, kind: .horizontal, contour: 0, edge: 0),
            SketchConstraint(id: 0, kind: .horizontal, contour: 0, edge: 2),
            SketchConstraint(id: 0, kind: .vertical, contour: 0, edge: 1),
            SketchConstraint(id: 0, kind: .vertical, contour: 0, edge: 3),
            SketchConstraint(id: 0, kind: .length, contour: 0, edge: 0, value: 30),
            SketchConstraint(id: 0, kind: .length, contour: 0, edge: 1, value: 20),
        ]
        var fullyState = undone
        for item in relations {
            fullyState = try await probe.applySketch(.addConstraint(snapshot.id, item), baseRevision: fullyState.revision)
        }
        guard let fully = fullyState.sketches.first(where: { $0.id == snapshot.id }),
              fully.remainingDof == 2, fully.overConstrained == false, fully.analysisFailed != true,
              fully.definitionState == .fullyDefined else {
            await probe.discard()
            return false
        }
        var synthetic = snapshot
        synthetic.remainingDof = 1
        synthetic.overConstrained = false
        synthetic.analysisFailed = nil
        guard synthetic.definitionState == .underDefined else { await probe.discard(); return false }
        synthetic.remainingDof = 2
        guard synthetic.definitionState == .fullyDefined else { await probe.discard(); return false }
        synthetic.remainingDof = nil
        guard synthetic.definitionState == .underDefined else { await probe.discard(); return false }
        synthetic.remainingDof = 2
        synthetic.overConstrained = true
        guard synthetic.definitionState == .error else { await probe.discard(); return false }
        synthetic.overConstrained = false
        synthetic.analysisFailed = true
        guard synthetic.definitionState == .error else { await probe.discard(); return false }
        await probe.discard()
        return true
    }

    /// Appearance contract: stored light/dark prefs stay, unknown values follow
    /// the system, both palettes meet contrast targets, and switching appearance
    /// does not rebuild geometry. Colour application is checked separately from
    /// screenshots.
    func appearanceFailure() -> String? {
        if AppThemePreference.parse(nil) != .system { return "nil preference" }
        if AppThemePreference.parse("light") != .light { return "light preference" }
        if AppThemePreference.parse("dark") != .dark { return "dark preference" }
        if AppThemePreference.parse("sepia") != .system { return "unknown preference" }
        if AppThemePreference.system.preferredColorScheme != nil { return "system override" }
        if AppThemePreference.light.resolved(system: .dark) != .light { return "manual light" }
        if AppThemePreference.dark.resolved(system: .light) != .dark { return "manual dark" }
        if AppThemePreference.system.resolved(system: .light) != .light { return "follow system" }
        if let contrast = SketchStyle.contrastFailure() { return contrast }
        let previous = SketchStyle.appearance
        defer { SketchStyle.apply(previous) }
        guard SketchStyle.apply(.light) else { return "apply light" }
        let (lr, _, _, _) = SketchStyle.rgb(SketchStyle.Surface.canvas)
        guard SketchStyle.apply(.dark) else { return "apply dark" }
        let (dr, _, _, _) = SketchStyle.rgb(SketchStyle.Surface.canvas)
        if lr <= 0.9 { return "light canvas \(lr)" }
        if dr >= 0.2 { return "dark canvas \(dr)" }
        if SketchStyle.apply(.unspecified) { return "accepted unspecified" }
        if SketchStyle.appearance != .dark { return "fallback appearance" }
        return nil
    }

    func verifySketchSupportPlane() async throws -> Bool {
        let session = DocumentSession()
        var base = Draft()
        base.name = "支撑面底座"
        let corners = [SketchUV(u:0,v:0),SketchUV(u:40,v:0),SketchUV(u:40,v:30),SketchUV(u:0,v:30)]
        for i in corners.indices {
            base.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil)
        }
        let storedBase = try await session.applySketch(.put(base))
        guard let baseSnapshot = storedBase.sketches.first,
              baseSnapshot.support?.kind == "datum", baseSnapshot.support?.plane == 0 else { return false }
        let raised = try await session.apply(
            ModelEdit(op:.extrude, sketchId:baseSnapshot.id, contour:0, amount:10),
            revision:storedBase.revision)
        guard abs(raised.volume-12000)<1e-5,
              let top = raised.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 && $0.z > 9.9 })
        else { return false }
        let faceID = PickID(UInt32(top.body), UInt32(top.element))
        var hole = Draft(plane:3, support:faceID, scene:raised.mesh)
        hole.name = "顶面圆槽"
        hole.addCircle(center:SketchUV(u:20,v:15), radius:5)
        guard abs(hole.plane.origin[2]-10)<1e-5, hole.supportPayload?.kind == "face" else { return false }
        let storedHole = try await session.applySketch(.put(hole))
        guard let holeSnapshot = storedHole.sketches.first(where:{ $0.id != baseSnapshot.id }),
              let holeInfo = holeSnapshot.support, holeInfo.kind == "face",
              holeInfo.body == Int(top.body), holeInfo.face == Int(top.element),
              abs(holeSnapshot.plane.origin[2]-10)<1e-5,
              let restored = Optional(Draft(snapshot:holeSnapshot)),
              restored.planeIndex == 3, restored.support == faceID else { return false }
        let pocketed = try await session.apply(
            ModelEdit(op:.cut, body:Int32(top.body), sketchId:holeSnapshot.id, contour:0, amount:4),
            revision:storedHole.revision)
        let initial = 12000-25*Double.pi*4
        guard abs(pocketed.volume-initial)<1e-4,
              let cutSketch = pocketed.sketches.first(where:{ $0.id == holeSnapshot.id }),
              cutSketch.support?.kind == "face",
              abs(cutSketch.plane.origin[2]-10)<1e-5,
              let feature = pocketed.items.first(where:{ $0.operation == .extrude }) else { return false }
        let taller = try await session.apply(
            ModelEdit(op:.update, face:feature.feature, amount:20), revision:pocketed.revision)
        let moved = 40.0*30.0*20.0-25*Double.pi*4
        guard abs(taller.volume-moved)<1e-4,
              let movedSketch = taller.sketches.first(where:{ $0.id == holeSnapshot.id }),
              movedSketch.support?.kind == "face",
              abs(movedSketch.plane.origin[2]-20)<1e-5,
              let movedTop = taller.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 && $0.z > 19.9 }),
              abs(movedTop.z-20)<1e-5 else { return false }
        let undone = try await session.apply(ModelEdit(op:.undo), revision:taller.revision)
        guard abs(undone.volume-initial)<1e-4,
              abs((undone.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-10)<1e-5
        else { return false }
        let redone = try await session.apply(ModelEdit(op:.redo), revision:undone.revision)
        guard abs(redone.volume-moved)<1e-4,
              abs((redone.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-20)<1e-5
        else { return false }
        let url = try await session.save("支撑面验证", diskRevision:nil)
        let reopened = DocumentSession()
        let (loaded,_) = try await reopened.load(url)
        guard abs(loaded.volume-moved)<1e-4,
              let loadedSketch = loaded.sketches.first(where:{ $0.id == holeSnapshot.id }),
              loadedSketch.support?.kind == "face", loadedSketch.support?.body == Int(top.body),
              abs(loadedSketch.plane.origin[2]-20)<1e-5,
              let loadedExtrude = loaded.items.first(where:{ $0.operation == .extrude }) else { return false }
        let final = try await reopened.apply(
            ModelEdit(op:.update, face:loadedExtrude.feature, amount:30), revision:loaded.revision)
        guard abs(final.volume-(40.0*30.0*30.0-25*Double.pi*4))<1e-4,
              abs((final.sketches.first(where:{ $0.id == holeSnapshot.id })?.plane.origin[2] ?? 0)-30)<1e-5
        else { return false }
        return true
    }

    func verifyAdvancedSolids() async throws -> Bool {
        let session = DocumentSession()
        func apply(_ cmd: ModelEdit,revision: UInt64,preview: Bool = false) async throws -> PlateState {
            do { return try await session.apply(cmd,revision:revision,preview:preview) }
            catch { throw NSError(domain:"Rad3D",code:1,userInfo:[NSLocalizedDescriptionKey:cmd.op.label + " " + error.localizedDescription]) }
        }
        let box = try await apply(ModelEdit(op:.extrude,amount:10,data:[0,0,10,10]),revision:0)
        guard let a = box.bodies.first?.body else { return false }
        let split = ModelEdit(op:.split,body:a,amount:0,tilted:true,azimuth:35,inclination:60)
        let preview = try await apply(split,revision:box.revision,preview:true)
        let halves = try await apply(split,revision:box.revision)
        guard preview.bodies.count == 2, abs(halves.volume-1000)<0.001,
              let b = halves.bodies.first(where:{$0.body != a})?.body,
              let faces = halves.mesh?.metrics,
              let source = faces.first(where:{$0.kind == 0 && $0.body == a && $0.nx < -0.99}),
              let target = faces.first(where:{$0.kind == 0 && $0.body == b && $0.nz > 0.99}) else { return false }
        let mate = ModelEdit(op:.align,body:a,amount:0,
                             data:[Double(b),Double(source.element),Double(target.element)])
        let joined = try await apply(mate,revision:halves.revision)
        let scale = ModelEdit(op:.scale,body:b,independent:true,factors:SIMD3(2,3,0.5))
        let scaled = try await apply(scale,revision:joined.revision)
        guard abs(scaled.volume-2000)<0.01 else { return false }
        let round = ModelEdit(op:.extrude,profile:1,amount:10,data:[40,25,10])
        let cylinder = try await apply(round,revision:scaled.revision)
        guard let c = cylinder.bodies.first(where:{$0.body != a && $0.body != b})?.body,
              let side = cylinder.mesh?.metrics.first(where:{$0.kind == 0 && $0.body == c && abs($0.nz)<0.1})
        else { return false }
        let offset = ModelEdit(op:.offsetFaces,body:c,amount:1,data:[Double(side.element)])
        let result = try await apply(offset,revision:cylinder.revision)
        guard abs(result.volume-cylinder.volume-110*Double.pi)<0.01 else { return false }
        let url = try await session.exportProjectCopy(named:"斜切贴合回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let (loaded,_) = try await DocumentSession().load(url)
        return loaded.bodies.count == 3 && abs(loaded.volume-result.volume)<0.01
    }

    func verifyDirectSolids() async throws -> Bool {
        let session = DocumentSession()
        let box = try await session.apply(ModelEdit(op:.extrude,data:[0,0,80,50]),revision:0)
        guard let a = box.bodies.first?.body else { return false }
        let split = ModelEdit(op:.split,body:a,amount:0)
        let preview = try await session.apply(split,revision:box.revision,preview:true)
        let parts = try await session.apply(split,revision:box.revision)
        guard preview.bodies.count == 2, abs(parts.volume-box.volume)<1e-4,
              let b = parts.bodies.first(where:{$0.body != a})?.body else { return false }
        guard let mesh = parts.mesh else { return false }
        let faces = mesh.metrics.filter { $0.kind == 0 && $0.body == a && ($0.nx > 0.9 || $0.ny > 0.9) }
        guard faces.count == 2 else { return false }
        let enlarged = try await session.apply(ModelEdit(op:.offsetFaces,body:a,amount:1,
            data:faces.map { Double($0.element) }),revision:parts.revision)
        let scaled = try await session.apply(ModelEdit(op:.scale,body:b,amount:2),revision:enlarged.revision)
        let aligned = try await session.apply(ModelEdit(op:.align,body:b,axis:0,amount:0,data:[Double(a)]),revision:scaled.revision)
        let url = try await session.exportProjectCopy(named:"分割回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let (loaded,_) = try await DocumentSession().load(url)
        return loaded.bodies.count == 2 && loaded.items.filter { $0.operation?.directSolid == true }.count == 4 &&
            abs(loaded.volume-aligned.volume)<1e-4 && enlarged.volume > parts.volume && scaled.volume > enlarged.volume
    }

    func verifySweep() async throws -> Bool {
        let session = DocumentSession()
        var section = Draft()
        section.name = "截面"
        section.addCircle(center:SketchUV(u:0,v:0),radius:2)
        let a = try await session.applySketch(.put(section))
        var path = Draft(plane:1)
        path.name = "路径"
        path.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
        let b = try await session.applySketch(.put(path))
        guard let first = a.sketches.first, let last = b.sketches.first(where:{$0.id != first.id}) else { return false }
        let command = ModelEdit(op:.sweep,sketchId:first.id,sketchIdB:last.id,profileA:0,profileB:0)
        let preview = try await session.apply(command,revision:b.revision,preview:true)
        let made = try await session.apply(command,revision:b.revision)
        guard abs(preview.volume-40*Double.pi)<1e-4, made.items.contains(where:{$0.operation == .sweep}) else { return false }
        let url = try await session.exportProjectCopy(named:"扫掠回读")
        defer { try? FileManager.default.removeItem(at:url.deletingLastPathComponent()) }
        let reopened = DocumentSession()
        let (loaded,_) = try await reopened.load(url)
        guard loaded.items.contains(where:{$0.operation == .sweep}) else { return false }
        var extended = Draft(snapshot:last)
        extended.profiles[0].chain[0].end = SketchUV(u:20,v:0)
        let changed = try await reopened.applySketch(.put(extended))
        let undone = try await reopened.apply(ModelEdit(op:.undo),revision:changed.revision)
        return abs(changed.volume-80*Double.pi)<1e-4 && abs(undone.volume-40*Double.pi)<1e-4
    }

    func verifyLoft() async throws -> String? {
        func squareDraft(_ name: String, width: Double, z: Double = 0) -> Draft {
            var d = Draft()
            d.name = name
            if z != 0 {
                d.planeIndex = 3
                d.plane = SketchPlane(origin: [0, 0, z], normal: [0, 0, 1], right: [1, 0, 0])
            }
            let corners = [SketchUV(u: 0, v: 0), SketchUV(u: width, v: 0),
                           SketchUV(u: width, v: 10), SketchUV(u: 0, v: 10)]
            for i in corners.indices {
                d.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
            }
            return d
        }
        let session = DocumentSession()
        let storedA = try await session.applySketch(.put(squareDraft("放样截面 A", width: 10)))
        guard let sa = storedA.sketches.first else { return "guard 1" }
        let storedB = try await session.applySketch(.put(squareDraft("放样截面 B", width: 10, z: 10)))
        guard let sb = storedB.sketches.first(where: { $0.id != sa.id }) else { return "guard 2" }
        let cmd = ModelEdit(op: .loft, sketchId: sa.id, sketchIdB: sb.id, profileA: 0, profileB: 0)
        let preview = try await session.apply(cmd, revision: storedB.revision, preview: true)
        guard abs(preview.volume - 1000) < 1e-4, storedB.bodies.isEmpty else { return "guard 3" }
        let made = try await session.apply(cmd, revision: storedB.revision)
        guard made.bodies.count == 1, abs(made.volume - 1000) < 1e-4,
              made.items.contains(where: { $0.operation == .loft }) else { return "guard 4" }
        var wide = Draft(snapshot: sa)
        wide.profiles = []; wide.constraints = []; wide.patterns = []; wide.picks = []
        let corners = [SketchUV(u: 0, v: 0), SketchUV(u: 20, v: 0),
                       SketchUV(u: 20, v: 10), SketchUV(u: 0, v: 10)]
        for i in corners.indices {
            wide.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
        }
        let widened = try await session.applySketch(.put(wide))
        guard abs(widened.volume - 1500) < 1e-4 else { return "guard 5" }
        let undone = try await session.apply(ModelEdit(op: .undo), revision: widened.revision)
        guard abs(undone.volume - 1000) < 1e-4 else { return "guard 6" }
        let url = try await session.save("放样验证", diskRevision: nil)
        let reopened = DocumentSession()
        let (loaded, _) = try await reopened.load(url)
        guard abs(loaded.volume - 1000) < 1e-4,
              loaded.items.contains(where: { $0.operation == .loft }),
              let loadedA = loaded.sketches.first(where: { $0.id == sa.id }) else { return "guard 7" }
        var again = Draft(snapshot: loadedA)
        again.profiles = []; again.constraints = []; again.patterns = []; again.picks = []
        for i in corners.indices {
            again.addSegment(from: corners[i], to: corners[(i + 1) % 4], through: nil)
        }
        let final = try await reopened.applySketch(.put(again))
        guard abs(final.volume - 1500) < 1e-4 else { return "guard 8" }
        var rejected = false
        do {
            _ = try await reopened.apply(
                ModelEdit(op: .loft, sketchId: sa.id, sketchIdB: sa.id, profileA: 0, profileB: 0),
                revision: final.revision, preview: true)
        } catch { rejected = true }
        guard rejected, abs(final.volume - 1500) < 1e-4 else { return "guard 9" }
        return nil
    }

    func verifySplineAndDelete() async throws -> String? {
        // A closed freehand-like spline loop must form a region and extrude,
        // survive undo/redo and a save/reopen with its interior knots.
        var draft = Draft()
        draft.name = "样条验证"
        let radius = 10.0
        let start = SketchUV(u: radius, v: 0)
        var knots: [SketchUV] = []
        for i in 1..<8 {
            let angle = Double(i) * Double.pi / 4
            knots.append(SketchUV(u: radius * cos(angle), v: radius * sin(angle)))
        }
        guard draft.addSpline(from: start, to: start, knots: knots) != nil,
              draft.profiles.count == 1, draft.profiles[0].closed,
              draft.profiles[0].isSpline(0), draft.profiles[0].chain[0].spline?.count == 7,
              draft.profiles[0].splineSamples(edge: 0, steps: 12).count > 20 else {
            return "spline draft"
        }
        let session = DocumentSession()
        let stored = try await session.applySketch(.put(draft))
        guard let snapshot = stored.sketches.first, snapshot.id != 0,
              abs(stored.volume) < 1e-9 else { return "spline store" }
        let command = ModelEdit(op: .extrude, sketchId: snapshot.id, contour: 0, amount: 10)
        let preview = try await session.apply(command, revision: stored.revision, preview: true)
        guard preview.bodies.count == 1, stored.bodies.isEmpty,
              preview.volume > 2950, preview.volume < 3300 else {
            return "spline preview bodies=\(preview.bodies.count) volume=\(preview.volume)"
        }
        let formed = try await session.apply(command, revision: stored.revision)
        guard formed.bodies.count == 1, formed.volume > 2950, formed.volume < 3300 else {
            return "spline form"
        }
        let undone = try await session.apply(ModelEdit(op: .undo), revision: formed.revision)
        guard undone.bodies.isEmpty, abs(undone.volume) < 1e-9 else { return "spline undo" }
        let redone = try await session.apply(ModelEdit(op: .redo), revision: undone.revision)
        guard abs(redone.volume - formed.volume) < 1e-4 else { return "spline redo" }
        let url = try await session.save("样条验证", diskRevision: nil)
        let reopened = DocumentSession()
        let (loaded, _) = try await reopened.load(url)
        guard abs(loaded.volume - formed.volume) < 1e-4,
              loaded.sketches.contains(where: { $0.profiles.first?.chain.first?.spline?.count == 7 }) else {
            return "spline reopen"
        }

        // Deleting a selected line and circle leaves the spline chain intact,
        // in the same snapshot/undo/redo transaction.
        let eraseSession = DocumentSession()
        var shapes = Draft()
        shapes.name = "删除验证"
        shapes.addSegment(from: SketchUV(u: 0, v: 20), to: SketchUV(u: 20, v: 20), through: nil)
        shapes.addSpline(from: SketchUV(u: 20, v: 20), to: SketchUV(u: 30, v: 35),
                         knots: [SketchUV(u: 23, v: 31), SketchUV(u: 27, v: 34)])
        shapes.addSegment(from: SketchUV(u: 30, v: 35), to: SketchUV(u: 0, v: 20), through: nil)
        shapes.addCircle(center: SketchUV(u: 50, v: 0), radius: 5)
        guard shapes.profiles.count == 2, shapes.profiles[0].closed,
              shapes.profiles[0].chain.count == 3, shapes.profiles[0].isSpline(1),
              shapes.profiles[1].isCircle else { return "erase fixture" }
        let eraseStored = try await eraseSession.applySketch(.put(shapes))
        guard let eraseSnapshot = eraseStored.sketches.first else { return "erase store" }
        let before = eraseStored.sketches
        let eraseCommand = SketchCommand.erase(eraseSnapshot.id, picks: [
            SketchPick(kind: .edge, contour: 0, index: 0),
            SketchPick(kind: .circle, contour: 1, index: 0)])
        let erased = try await eraseSession.applySketch(eraseCommand, baseRevision: eraseStored.revision)
        guard let after = erased.sketches.first(where: { $0.id == eraseSnapshot.id }),
              after.profiles.count == 1, after.profiles[0].chain.count == 2,
              !after.profiles[0].closed, after.profiles[0].isSpline(0),
              after.profiles[0].chain[0].spline?.count == 2,
              after.constraints.isEmpty else { return "erase result" }
        let restored = try await eraseSession.apply(ModelEdit(op: .undo), revision: erased.revision)
        guard restored.sketches == before else { return "erase undo" }
        let redoneErase = try await eraseSession.apply(ModelEdit(op: .redo), revision: restored.revision)
        guard redoneErase.sketches == erased.sketches else { return "erase redo" }
        let eraseURL = try await eraseSession.save("删除验证", diskRevision: nil)
        let (eraseLoaded, _) = try await DocumentSession().load(eraseURL)
        guard eraseLoaded.sketches == erased.sketches else { return "erase reopen" }
        do {
            _ = try await eraseSession.applySketch(
                .erase(eraseSnapshot.id, picks: [SketchPick(kind: .vertex, contour: 0, index: 0)]),
                baseRevision: redoneErase.revision)
            return "vertex delete accepted"
        } catch {}
        return nil
    }

    func verifySketchDrags() async throws -> Bool {
        var sketch = Draft()
        sketch.name = "直接拖动"
        sketch.addSegment(from:SketchUV(u:15,v:9),to:SketchUV(u:45,v:9),through:SketchUV(u:30,v:39))
        sketch.addSegment(from:SketchUV(u:50,v:3),to:SketchUV(u:65,v:8),through:nil)
        sketch.addCircle(center:SketchUV(u:80,v:40),radius:6)
        let trial = DocumentSession()
        let initial = try await trial.applySketch(.put(sketch))
        guard let snapshot = initial.sketches.first else { return false }
        sketch.apply(snapshot)
        sketch.picks = [SketchPick(kind:.circle,contour:2,index:0)]
        guard let shift = SharedSketchMotion.translation(sketch,u:-15.1,v:-31.9),
              let movedCircle = shift.profiles?.last,
              movedCircle.start.distance(to:SketchUV(u:64.9,v:8.1)) < 1e-8,
              movedCircle.radius == 6, SharedSketchMotion.translation(sketch,u:0,v:0) == nil
        else { return false }
        for index in 0...2 {
            sketch.picks = [SketchPick(kind:index == 2 ? .circle : .edge,contour:index,index:0)]
            guard let e = EdgeMeasurements(sketch) else { return false }
            let origin = e.center ?? e.point(.middle)
            let tip = SketchUV(u:origin.u+5,v:origin.v-3)
            guard let cmd = e.dragged(sketch,from:origin,to:tip,resize:false) else { return false }
            let moved = try await trial.applySketch(cmd)
            guard let result = moved.sketches.first else { return false }
            var copy = sketch
            copy.apply(result)
            guard let m = EdgeMeasurements(copy), abs(m.radius-e.radius)<1e-6, abs(m.sweep-e.sweep)<1e-6,
                  abs(m.a.u-e.a.u-5)<1e-6, abs(m.a.v-e.a.v+3)<1e-6,
                  abs(m.b.u-e.b.u-5)<1e-6, abs(m.b.v-e.b.v+3)<1e-6 else { return false }
            let restored = try await trial.apply(ModelEdit(op:.undo),revision:moved.revision)
            guard restored.sketches == initial.sketches else { return false }
            if e.arc {
                for delta in [-5.0,8.0] {
                    let r = e.radius+delta
                    let end = e.polar(0.5,r:r,turn:e.sweep)
                    guard let resize = e.dragged(sketch,from:e.point(.middle),to:end,resize:true) else { return false }
                    let changed = try await trial.applySketch(resize)
                    guard let shape = changed.sketches.first else { return false }
                    copy.apply(shape)
                    guard let fit = EdgeMeasurements(copy), let center = fit.center,
                          center.distance(to:origin)<1e-6, abs(fit.sweep-e.sweep)<1e-6,
                          fit.a.distance(to:e.polar(0,r:r,turn:e.sweep))<1e-6,
                          fit.b.distance(to:e.polar(1,r:r,turn:e.sweep))<1e-6 else { return false }
                    let back = try await trial.apply(ModelEdit(op:.undo),revision:changed.revision)
                    guard back.sketches == initial.sketches else { return false }
                }
            }
        }
        // A shared corner must move only once, even across a closed seam.
        var group = Draft()
        group.name = "多选移动"
        let corners = [SketchUV(u:0,v:0),SketchUV(u:20,v:0),SketchUV(u:20,v:20),SketchUV(u:0,v:20)]
        for i in corners.indices {
            group.addSegment(from:corners[i],to:corners[(i+1)%4],through:nil)
        }
        group.addSegment(from:SketchUV(u:40,v:0),to:SketchUV(u:60,v:0),through:SketchUV(u:50,v:10))
        group.addCircle(center:SketchUV(u:85,v:20),radius:7)
        let session = DocumentSession()
        let before = try await session.applySketch(.put(group))
        guard let original = before.sketches.first else { return false }
        group.apply(original)
        group.picks = corners.indices.map { SketchPick(kind:.edge,contour:0,index:$0) }
        group.picks.append(SketchPick(kind:.edge,contour:1,index:0))
        group.picks.append(SketchPick(kind:.circle,contour:2,index:0))
        guard let hit = EdgeMeasurements(group),
              let command = hit.dragged(group,from:corners[0],to:SketchUV(u:-8,v:11),resize:false) else { return false }
        let after = try await session.applySketch(command)
        guard let moved = after.sketches.first, moved.profiles.count == 3,
              moved.profiles[0].closed, moved.profiles[2].radius == 7,
              moved.profiles[1].chain[0].through == SketchUV(u:42,v:21) else { return false }
        for (a,b) in zip(original.profiles,moved.profiles) {
            for i in 0..<a.vertexCount {
                guard b.vertex(i) == SketchUV(u:a.vertex(i).u-8,v:a.vertex(i).v+11) else { return false }
            }
        }
        let undo = try await session.apply(ModelEdit(op:.undo),revision:after.revision)
        return undo.sketches == before.sketches
    }

    func verifyEndpointDrags() async throws -> Bool {
        var sketch = Draft()
        sketch.name = "共享端点吸附"
        let a = SketchUV(u:0,v:0), joint = SketchUV(u:20,v:0), b = SketchUV(u:40,v:0)
        let target = SketchUV(u:25,v:12), near = SketchUV(u:25.6,v:11.8)
        sketch.addSegment(from:a,to:joint,through:nil)
        sketch.addSegment(from:joint,to:b,through:SketchUV(u:30,v:20))
        sketch.addSegment(from:target,to:SketchUV(u:28,v:15),through:nil)
        sketch.addSegment(from:joint,to:SketchUV(u:20,v:-15),through:nil)
        sketch.constraints.append(SketchConstraint(id:sketch.nextConstraintID,kind:.coincident,
                                                  contour:0,vertex:1,contourB:2,vertexB:0))
        let trial = DocumentSession()
        let initial = try await trial.applySketch(.put(sketch))
        guard let saved = initial.sketches.first else { return false }
        sketch.apply(saved)
        let line = SketchPick(kind:.edge,contour:0,index:0)
        let arc = SketchPick(kind:.edge,contour:0,index:1)
        guard let original = sketch.profiles[0].arcGeometry(edge:1) else { return false }
        for pick in [line,arc] {
            sketch.picks = [pick]
            let move = SketchMotion(sketch,handle:pick,end:pick == line)
            guard let update = move.update(from:joint,to:near,tolerance:1),
                  update.snap?.target == target,
                  move.update(from:joint,to:SketchUV(u:26.2,v:12),tolerance:1,previous:update.snap)?.snap != nil,
                  move.update(from:joint,to:SketchUV(u:27,v:12),tolerance:1,previous:update.snap)?.snap == nil
            else { return false }
            let state = try await trial.applySketch(update.command)
            guard let result = state.sketches.first, result.profiles == update.command.profiles,
                  result.profiles[0].start == a, result.profiles[0].end == b,
                  result.profiles[0].to(0) == target, result.profiles[0].from(1) == target,
                  result.profiles[2].start == target,
                  let fit = result.profiles[0].arcGeometry(edge:1),
                  abs(fit.sweep-original.sweep)<1e-7 else { return false }
            let undo = try await trial.apply(ModelEdit(op:.undo),revision:state.revision)
            guard undo.sketches == initial.sketches else { return false }
        }
        sketch.picks = [line]
        let slide = SketchMotion(sketch)
        guard let moved = slide.update(from:joint,to:near,tolerance:1), moved.snap?.target == target,
              let profiles = moved.command.profiles, profiles[0].start == SketchUV(u:5,v:12),
              profiles[0].to(0) == target, profiles[2].start == target else { return false }
        sketch.picks = [line,arc]
        guard let group = SketchMotion(sketch).update(from:joint,to:near,tolerance:1),
              group.snap?.target == target, let shifted = group.command.profiles,
              shifted[0].start == SketchUV(u:5,v:12), shifted[0].end == SketchUV(u:45,v:12),
              shifted[0].chain[1].through == SketchUV(u:35,v:32),
              shifted[1] == sketch.profiles[1] else { return false }
        sketch.picks = [line]
        sketch.snap = false
        guard let free = SketchMotion(sketch,handle:line,end:true).update(from:joint,to:near,tolerance:1),
              free.snap == nil, free.command.profiles?[0].to(0).distance(to:near) ?? 1 < 1e-7 else { return false }

        var corners = Draft()
        corners.addSegment(from:a,to:joint,through:nil,automatic:.horizontal)
        corners.addSegment(from:joint,to:SketchUV(u:20,v:20),through:nil,automatic:.vertical)
        corners.addSegment(from:SketchUV(u:20,v:20),to:a,through:nil)
        corners.picks = [line]
        let adjust = SketchMotion(corners,handle:line,end:true)
        guard let aligned = adjust.update(from:joint,to:near,tolerance:1)?.command.profiles?.first,
              aligned.to(0).v == 0, aligned.to(1).u == aligned.to(0).u, aligned.closed,
              let seam = SketchMotion(corners,handle:line).update(from:a,to:near,tolerance:1)?.command.profiles?.first,
              seam.closed, seam.start == seam.end, seam.start.u == near.u else { return false }
        return true
    }

    func verifySharedReplay() async throws -> String? {
        let fixture = try DragReplay.load()
        guard fixture.format == "rad3d.interaction.example.v1", !fixture.cases.isEmpty else { return "format" }
        if let issue = await DragReplay.verifyAdapter(revision: fixture.initial.revision) {
            return "adapter \(issue)"
        }
        let trial = DocumentSession()
        // Project persistence requires a body. Keep it independent of the replay sketch.
        let body = try await trial.apply(ModelEdit(op:.extrude,data:[0,0,80,50]),revision:0)
        let bodySketchIds = Set(body.sketches.map(\.id))
        var draft = fixture.draft()
        let initial = try await trial.applySketch(.put(draft))
        guard let saved = initial.sketches.first(where: { !bodySketchIds.contains($0.id) }) else { return "create" }
        draft.apply(saved)
        var revision = initial.revision
        for trace in fixture.cases {
            let comparison = await fixture.compare(trace,draft)
            guard let replay = comparison.result else { return trace.name+": "+(comparison.issue ?? "mismatch") }
            guard let cmd = replay.commands.first else { continue }
            if trace.name == "shared-endpoint" {
                var rejected = false
                do { _ = try await trial.applySketch(cmd,baseRevision:revision &- 1) }
                catch { rejected = true }
                guard rejected else { return "stale revision accepted" }
            }
            let state = try await trial.applySketch(cmd,baseRevision:revision)
            guard state.sketches.first(where: { $0.id == saved.id })?.profiles == cmd.profiles
            else { return trace.name+" commit" }
            if trace.name == "shared-endpoint" {
                let url = try await trial.save("M1-replay",diskRevision:nil)
                let (loaded,_) = try await DocumentSession().load(url)
                guard loaded.sketches == state.sketches else { return "reopen" }
            }
            let undo = try await trial.apply(ModelEdit(op:.undo),revision:state.revision)
            guard undo.sketches == initial.sketches else { return trace.name+" undo" }
            revision = undo.revision
        }
        return nil
    }

    func verifyKernel() async throws -> String {
        if let reason = try await verifySharedReplay() { return "FAIL M1 replay " + reason }
        guard try await verifyEndpointDrags() else { return "FAIL endpoint snap" }
        guard try await verifyProfileTools() else { return "FAIL profile tools" }
        guard try await verifySketchStyleRules() else { return "FAIL sketch style rules" }
        if let reason = appearanceFailure() { return "FAIL appearance " + reason }
        guard try await verifySketchSupportPlane() else { return "FAIL sketch support plane" }
        guard try await verifyAdvancedSolids() else { return "FAIL advancedSolids" }
        guard try await verifyDirectSolids() else { return "FAIL directSolids" }
        guard try await verifySweep() else { return "FAIL sweep" }
        if let reason = try await verifyLoft() { return "FAIL loft " + reason }
        if let reason = try await verifySplineAndDelete() { return "FAIL spline/delete " + reason }
        guard try await verifySketchDrags() else { return "FAIL sketch drag" }
        let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
        for _ in 0..<10 {
            let probe = Rad3DCoreBridge()
            try probe.createMountingPlate()
            let volume = try probe.volume().doubleValue
            guard probe.bodyCount() == 1, abs(volume - expected) < 1e-5 else {
                return "FAIL plate: \(probe.bodyCount()), \(volume)"
            }
            try probe.undo()
            guard probe.bodyCount() == 0 else { return "FAIL undo" }
            try probe.redo()
            let restored = try probe.volume().doubleValue
            guard probe.bodyCount() == 1, abs(restored - expected) < 1e-5 else {
                return "FAIL redo"
            }
        }
        let trial = DocumentSession()
        let blank = PlateCommand(action: 1, revision: 0, values: [80,50,6])
        _ = try await trial.run(blank, preview: true)
        await trial.discard()
        _ = try await trial.run(blank, preview: false)
        _ = try await trial.run(PlateCommand(action: 2, revision: 1, values: [40,25,10]), preview: false)
        let fillet = PlateCommand(action: 3, revision: 2, values: [3])
        let staged = try await trial.run(fillet, preview: true)
        let finished = try await trial.run(fillet, preview: false)
        let undone = try await trial.run(PlateCommand(action: 4, revision: 3, values: []), preview: false)
        let redone = try await trial.run(PlateCommand(action: 5, revision: 4, values: []), preview: false)
        guard staged.id == finished.id, undone.stage == 2, undone.canRedo,
              redone.stage == 3, abs(redone.volume-expected)<1e-5,
              core.stage == 3, abs(try core.volume().doubleValue-expected)<1e-5 else { return "FAIL modeling" }
        let project = try await trial.save("安装板验证", diskRevision: nil)
        let reopened = DocumentSession()
        let (state, _) = try await reopened.load(project)
        guard state.stage == 3, abs(state.volume-expected)<1e-5 else { return "FAIL reopen" }
        let freePlacement = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifyLinePlacement()
        }
        guard freePlacement else { return "FAIL line forced onto grid" }
        let sharedSelection = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedSelection()
        }
        if let issue = sharedSelection { return "FAIL shared selection " + issue }
        let sharedMeasure = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedMeasure()
        }
        if let issue = sharedMeasure { return "FAIL shared measure " + issue }
        let sharedSlot = await MainActor.run {
            SketchSurface(frame:CGRect(x:0,y:0,width:960,height:720)).verifySharedSlot()
        }
        if let issue = sharedSlot { return "FAIL shared slot " + issue }
        let sketchEntryView = await MainActor.run { SketchSurface.verifySketchEntryView() }
        guard sketchEntryView else { return "FAIL sketch entry view" }
        for mode in 0...3 {
            let tracker = PencilArcTracker()
            var path = [CGPoint]()
            for i in 0...100 {
                let x = CGFloat(i)*2
                let noise: CGFloat
                switch mode {
                case 0: noise = 3*sin(x*0.37)
                case 1: noise = 7*exp(-pow((x-40)/8,2))
                case 2: noise = 6*sin(x*CGFloat.pi/120)
                default: noise = i == 35 ? 12 : 0
                }
                let p = CGPoint(x:x,y:x*0.3+noise)
                path.append(p)
                tracker.update(path,start:path[0],tip:p)
                if case .arc? = tracker.result { return "FAIL false arc mode \(mode) sample \(i)" }
            }
            guard case .line? = tracker.result else { return "FAIL shaky line" }
        }
        let line = (0...50).map { CGPoint(x:Double($0)*2,y:sin(Double($0))) }
        func trace(_ angle: Double) -> [CGPoint] {
            (0...80).map { i in
                let a = Double(i)*angle/80
                let r = 40 + sin(7*a)
                return CGPoint(x:r*cos(a),y:r*sin(a))
            }
        }
        func arcTrace(_ angle: Double) -> [CGPoint] {
            (0...80).map { i in
                let a = Double(i)*angle/80
                return CGPoint(x:40*cos(a),y:40*sin(a))
            }
        }
        let noisyArc = (0...80).map { i -> CGPoint in
            let a = Double(i)*1.2/80
            let radius = 40 + 1.5*sin(Double(i)*2.7) + 1.2*sin(Double(i)*4.1)
            return CGPoint(x: radius*cos(a) + 1.3*sin(Double(i)*3.1),
                           y: radius*sin(a) + 1.3*cos(Double(i)*2.3))
        }
        guard case .line? = PencilStroke.recognize(line),
              case .line? = PencilStroke.recognize(arcTrace(0.6)),
              case .circle? = PencilStroke.recognize(trace(-2 * .pi)),
              case .arc? = PencilStroke.recognize(arcTrace(1.2)),
              case .arc? = PencilStroke.recognize(noisyArc),
              case .arc? = PencilStroke.recognize(trace(.pi)),
              PencilStroke.recognize([.zero,.zero]) == nil else { return "FAIL stroke recognition" }
        guard case let .arc(fitted)? = PencilStroke.recognize(arcTrace(1.2)) else {
            return "FAIL arc fit"
        }
        let arcStart = CGPoint(x: 40, y: 0)
        let arcEnd = CGPoint(x: 40*cos(1.2), y: 40*sin(1.2))
        let arcThrough = CGPoint(x: 40*cos(0.6), y: 40*sin(0.6))
        guard hypot(fitted.start.x-arcStart.x, fitted.start.y-arcStart.y) < 0.05,
              hypot(fitted.end.x-arcEnd.x, fitted.end.y-arcEnd.y) < 0.05,
              hypot(fitted.through.x-arcThrough.x, fitted.through.y-arcThrough.y) < 0.05 else {
            return "FAIL arc geometry"
        }
        for direction: CGFloat in [-1,1] {
            let tracker = PencilArcTracker()
            var points = [CGPoint]()
            for i in 0...72 {
                let angle = direction * CGFloat(i) * .pi/36
                let p = CGPoint(x:90*cos(angle),y:90*sin(angle))
                points.append(p)
                tracker.update(points,start:points[0],tip:p)
                if [18,36,54,68].contains(i) {
                    guard case let .arc(live)? = tracker.result, live.start == points[0], live.end == p,
                          abs(live.radius-90)<1, abs(live.sweep-angle)<0.03 else { return "FAIL tracking at \(i)" }
                }
                if i == 18 {
                    let adjust = PencilArcTracker()
                    for j in 0...i {
                        adjust.update(Array(points.prefix(j+1)), start:points[0], tip:points[j])
                    }
                    let moved = CGPoint(x:30,y:60*direction)
                    adjust.update(points+[moved],start:points[0],tip:moved)
                    guard case let .arc(smaller)? = adjust.result, smaller.end == moved,
                          abs(smaller.radius-60)<1 else { return "FAIL adjusting radius" }
                    let back = CGPoint(x:72,y:30*direction)
                    adjust.update(points+[moved,back],start:points[0],tip:back)
                    guard case let .arc(shorter)? = adjust.result, shorter.end == back,
                          abs(shorter.sweep)<abs(smaller.sweep) else { return "FAIL reverse drag" }
                }
            }
            guard case .circle? = tracker.result else { return "FAIL closing circle" }
        }
        // Exercise the actual persisted profile and the sampler used by the
        // canvas, hit testing and 3D overlay. A center at zero hides sign errors.
        var strokes = Draft()
        strokes.name = "圆弧抬笔回读"
        let turns: [CGFloat] = [0.7,-1.5,.pi,4.8,-5.6]
        var previews = [PencilStroke.ArcFit]()
        for (i,turn) in turns.enumerated() {
            let center = CGPoint(x:75+CGFloat(i)*40,y:-32)
            let end = CGPoint(x:center.x+14*cos(turn),y:center.y+14*sin(turn))
            let arc = PencilStroke.ArcFit(start:CGPoint(x:center.x+14,y:center.y),
                                         center:center,end:end,sweep:turn)
            previews.append(arc)
            strokes.addSegment(from:SketchUV(arc.start),to:SketchUV(arc.end),through:SketchUV(arc.through))
        }
        let measureSession = DocumentSession()
        let roundTrip = try await measureSession.applySketch(.put(strokes))
        guard let saved = roundTrip.sketches.first, saved.profiles.count == turns.count else {
            return "FAIL arc count after lift"
        }
        strokes.apply(saved)
        for (profile,arc) in zip(strokes.profiles,previews) {
            let path = profile.arcSamples(edge:0,steps:32)
            guard path.count == 33, !profile.isStraight(0) else { return "FAIL arc lost after lift" }
            for (i,p) in path.enumerated() {
                let theta = Double(arc.sweep)*Double(i)/32
                let expected = SketchUV(u:Double(arc.center.x)+14*cos(theta),v:Double(arc.center.y)+14*sin(theta))
                guard p.distance(to:expected)<1e-6 else { return "FAIL arc after lift vertex \(i)" }
            }
        }
        let baseline = roundTrip
        guard let initial = baseline.sketches.first else { return "FAIL inspector source" }
        var selected = Draft(snapshot:initial)
        selected.picks = [SketchPick(kind:.edge,contour:4,index:0)]
        for (field,value) in [(MeasureField.radius,20.0),(.sweep,252.7585),(.arcLength,55),(.center,80),(.middle,81),(.start,75),(.end,87)] {
            guard let e = EdgeMeasurements(selected),
                  let command = e.command(selected,field:field,y:false,value:value) else { return "FAIL inspector command" }
            let candidate = try await measureSession.applySketch(command,previewOnly:true)
            let updated = try await measureSession.applySketch(command)
            guard let snapshot = updated.sketches.first, candidate.revision == updated.revision,
                  candidate.sketches == updated.sketches else { return "FAIL preview changed history" }
            selected.apply(snapshot)
            guard let result = EdgeMeasurements(selected), abs(result.value(field)-value)<1e-5,
                  result.arc else { return "FAIL inspector edit " + field.rawValue }
        }
        guard let arcEdge = EdgeMeasurements(selected),
              arcEdge.command(selected,field:.sweep,y:false,value:360) == nil,
              arcEdge.command(selected,field:.radius,y:false,value:0) == nil else { return "FAIL invalid arc" }
        var segment = Draft()
        segment.name = "直线参数"
        segment.addSegment(from:SketchUV(u:1,v:2),to:SketchUV(u:15,v:6),through:nil)
        let lineSession = DocumentSession()
        let initialLine = try await lineSession.applySketch(.put(segment))
        guard let lineSnapshot = initialLine.sketches.first else { return "FAIL inspector line" }
        segment.apply(lineSnapshot)
        segment.picks = [SketchPick(kind:.edge,contour:0,index:0)]
        for (field,value) in [(MeasureField.direction,-32.5),(.middle,-5),(.length,25)] {
            guard let e = EdgeMeasurements(segment),
                  let command = e.command(segment,field:field,y:true,value:value) else { return "FAIL line command" }
            let state = try await lineSession.applySketch(command)
            guard let snapshot = state.sketches.first else { return "FAIL line update" }
            segment.apply(snapshot)
            guard let result = EdgeMeasurements(segment), abs(result.value(field,y:true)-value)<1e-5 else {
                return "FAIL line edit " + field.rawValue
            }
        }
        var chain = Draft()
        chain.name = "弧测试"
        chain.addSegment(from: SketchUV(u:0,v:0), to: SketchUV(u:10,v:0), through: SketchUV(u:5,v:5))
        guard !chain.ready else { return "FAIL open arc" }
        chain.addSegment(from: SketchUV(u:10,v:0), to: SketchUV(u:0,v:0), through: nil)
        guard chain.ready, chain.profiles.first != nil else { return "FAIL arc profile" }
        let arcSession = DocumentSession()
        let storedArc = try await arcSession.applySketch(SketchCommand.put(chain))
        guard let storedArcID = storedArc.sketches.last?.id else { return "FAIL arc storage" }
        let mixed = try await arcSession.apply(
            ModelEdit(op:.extrude,sketchId:storedArcID,amount:2), revision: storedArc.revision)
        guard abs(mixed.volume-25*Double.pi)<1e-5 else { return "FAIL arc profile" }
        let constraintSession = DocumentSession()
        var constrained = Draft()
        constrained.name = "约束验证"
        let rect = [SketchUV(u:0,v:0), SketchUV(u:80,v:0), SketchUV(u:80,v:50),
                    SketchUV(u:0,v:50), SketchUV(u:0,v:0)]
        let auto: [SketchConstraintKind] = [.horizontal, .vertical, .horizontal, .vertical]
        for (index, (a, b)) in zip(rect, rect.dropFirst()).enumerated() {
            constrained.addSegment(from: a, to: b, through: nil, automatic: auto[index])
        }
        guard constrained.ready, constrained.profiles.count == 1,
              constrained.constraints.count == 4 else { return "FAIL sketch constraints" }
        let storedConstraints = try await constraintSession.applySketch(SketchCommand.put(constrained))
        guard let constrainedID = storedConstraints.sketches.last?.id else { return "FAIL sketch storage" }
        let sized = try await constraintSession.applySketch(
            .dimension(constrainedID, contour: 0, edge: 0, value: 100))
        guard let sizedSketch = sized.sketches.first(where: { $0.id == constrainedID }),
              sizedSketch.constraints.contains(where: { $0.kind == .length && $0.value == 100 }),
              abs(sizedSketch.profiles[0].from(0).u - 0) < 1e-6,
              abs(sizedSketch.profiles[0].from(2).u - 100) < 1e-6 else { return "FAIL sketch dimension" }
        let built = try await constraintSession.apply(
            ModelEdit(op:.extrude, sketchId: constrainedID, amount: 2), revision: sized.revision)
        guard abs(built.volume - 100*50*2) < 1e-4,
              built.sketches.first(where: { $0.id == constrainedID })?.visible == true else {
            return "FAIL constrained extrude"
        }
        let resized = try await constraintSession.applySketch(
            .dimension(constrainedID, contour: 0, edge: 0, value: 120))
        guard abs(resized.volume - 120*50*2) < 1e-4 else { return "FAIL sketch rebuild" }
        let resizedUndo = try await constraintSession.apply(
            ModelEdit(op:.undo), revision: resized.revision)
        guard abs(resizedUndo.volume - 100*50*2) < 1e-4 else { return "FAIL sketch undo" }
        let model = DocumentSession()
        let original = try await model.sample()
        let ring = ModelEdit(op:.circular, body:1, axis:2, copies:4, amount:90, vector:SIMD3(-10,0,0))
        let pattern = try await model.apply(ring,revision:original.revision,preview:true)
        guard pattern.bodies.count == 4, abs(pattern.volume - original.volume*4) < 1e-4,
              pattern.items.contains(where: { $0.operation == .circular && abs($0.amount-90)<1e-6 })
        else { return "FAIL circular pattern" }
        await model.discard()
        let copies = try await model.checkpoint("自由建模验证")
        guard copies.count == 1 else { return "FAIL recovery" }
        _ = try await model.save("自由建模验证", diskRevision:nil)
        guard let top = original.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 }) else { return "FAIL top" }
        let pull = ModelEdit(op:.pushPull,body:Int32(top.body),face:Int32(top.element),amount:2)
        var inward = pull
        inward.amount = -1
        let testCut = try await model.apply(inward,revision:original.revision,preview:true)
        await model.discard()
        let proposal = try await model.apply(pull,revision:original.revision,preview:true)
        let taller = try await model.apply(pull,revision:original.revision)
        guard abs(testCut.volume-expected*5/6)<1e-5, proposal.id == taller.id,
              abs(taller.volume-expected*8/6)<1e-5 else { return "FAIL push/pull" }
        _ = try await model.save("推拉验证",diskRevision:nil)
        return "PASS sessions=10 bodies=\(core.bodyCount()) volume_mm3=\(try core.volume().doubleValue) plate=ok files=ok free=ok pushPull=ok circular=ok translate=ok stroke=ok freeLine=ok jitter=ok liveArc=ok arcLift=ok inspector=ok drag=ok groupMove=ok endpointSnap=ok replay=ok mixed=ok sketch=ok profileTools=ok selectedCell=ok supportPlane=ok loft=ok sweep=ok spline=ok delete=ok directSolids=ok advancedSolids=ok calculatorAnchor=ok handleControls=ok patternAvailability=ok sketchHandles=ok sketchOptions=ok patternReopen=ok trimStroke=ok"
    }

    /// Automated file-delivery and failure-injection checks that do not need
    /// the system document picker UI. They exercise the same temp-copy /
    /// readback / import-copy / overwrite / stale-write code the picker uses.
    private func verifySessionOwnership(in folder: URL) async throws {
        let doc = DocumentSession()
        let block = ModelEdit(op: .extrude, amount: 6, data: [0,0,80,50])
        let recipe = PlateCommand(action: 1, revision: 0, values: [80,50,6])
        func reject(_ id: UUID, revision: UInt64) async throws {
            do {
                _ = try await doc.confirm(block, revision: revision, snapshotID: id)
                throw CocoaError(.coderInvalidValue)
            } catch is CancellationError {}
        }
        let old = try await doc.apply(block, revision: 0, preview: true)
        let firstPlate = try await doc.run(recipe, preview: true)
        try await reject(old.id, revision: 0)
        let second = try await doc.apply(block, revision: 0, preview: true)
        let secondPlate = try await doc.run(recipe, preview: true)
        guard firstPlate.id != secondPlate.id, old.id != second.id,
              await doc.currentRevision() == 0, await doc.historyStats().steps == 0 else {
            throw CocoaError(.coderInvalidValue)
        }
        let current = try await doc.apply(block, revision: 0, preview: true)
        try await reject(second.id, revision: 0)
        let committed = try await doc.confirm(block, revision: 0, snapshotID: current.id)
        try await reject(current.id, revision: 0)
        guard committed.id == current.id, committed.revision == 1,
              await doc.historyStats().steps == 1 else { throw CocoaError(.coderInvalidValue) }
        let pending = try await doc.apply(block, revision: 1, preview: true)
        let file = folder.appendingPathComponent("ownership.rad3d")
        _ = try await doc.save(to: file, diskRevision: nil)
        try await reject(pending.id, revision: 1)
        let undone = try await doc.apply(ModelEdit(op: .undo), revision: 1)
        let cancelled = try await doc.apply(block, revision: undone.revision, preview: true)
        await doc.discard()
        try await reject(cancelled.id, revision: undone.revision)
        guard await doc.canRedoNow(), await doc.currentRevision() == undone.revision,
              try await DocumentSession().load(file).0.bodies.count == 1 else {
            throw CocoaError(.coderInvalidValue)
        }
    }

    func verifyFileDelivery() async throws -> String {
        let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
        let fm = FileManager.default
        let temp = fm.temporaryDirectory.appendingPathComponent("rad3d-delivery-" + UUID().uuidString)
        try fm.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: temp) }
        try await verifySessionOwnership(in: temp)
        let trial = DocumentSession()
        _ = try await trial.run(PlateCommand(action: 1, revision: 0, values: [80, 50, 6]), preview: false)
        _ = try await trial.run(PlateCommand(action: 2, revision: 1, values: [40, 25, 10]), preview: false)
        let done = try await trial.run(PlateCommand(action: 3, revision: 2, values: [3]), preview: false)
        guard done.stage == 3, abs(done.volume - expected) < 1e-5 else { return "FAIL delivery model" }

        // App-local project, then a standalone snapshot for a Files export.
        let local = try await trial.save("交付源", diskRevision: nil)
        let sourceID = await trial.documentID()
        let copy = try await trial.exportProjectCopy(named: "交付源")
        guard fm.fileExists(atPath: copy.path),
              copy.deletingLastPathComponent() != local.deletingLastPathComponent(),
              let copyBytes = try? Data(contentsOf: copy), !copyBytes.isEmpty else {
            return "FAIL delivery export copy"
        }
        let opened = try Rad3DCoreBridge().openProject(copy.path)
        guard !sourceID.isEmpty, opened.documentID != sourceID, await trial.documentID() == sourceID,
              opened.stage == 3, opened.bodyCount() == 1,
              abs(try opened.volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery external readback"
        }

        // Long CJK names stay within a safe UTF-8 file-name budget.
        let longName = String(repeating: "长", count: 100)
        let longCopy = try await trial.exportProjectCopy(named: longName)
        let longImported = try await trial.importProject(from: longCopy)
        guard fm.fileExists(atPath: longCopy.path), fm.fileExists(atPath: longImported.path),
              longCopy.lastPathComponent.utf8.count <= 220,
              abs(try Rad3DCoreBridge().openProject(longImported.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery long Chinese name"
        }

        // Import the external copy twice: no overwrite, same geometry.
        let beforeImports = try await trial.projects().count
        let imported = try await trial.importProject(from: copy)
        guard imported != local, fm.fileExists(atPath: imported.path) else { return "FAIL delivery import" }
        let importedAgain = try await trial.importProject(from: copy)
        guard importedAgain != imported, fm.fileExists(atPath: importedAgain.path),
              try await trial.projects().count == beforeImports + 2 else {
            return "FAIL delivery import collision"
        }
        let (importedState, _) = try await DocumentSession().load(imported)
        guard importedState.stage == 3, abs(importedState.volume - expected) < 1e-5 else {
            return "FAIL delivery import readback"
        }

        // R01 project management: copy, rename, trash and restore without
        // overwriting or losing geometry.
        let copied = try await trial.copyProject(local)
        let duplicateID = try Rad3DCoreBridge().openProject(copied.path).documentID
        guard duplicateID != sourceID, duplicateID != opened.documentID,
              copied != local, fm.fileExists(atPath: copied.path),
              fm.fileExists(atPath: local.path),
              abs(try Rad3DCoreBridge().openProject(copied.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project copy"
        }
        let renamed = try await trial.renameProject(copied, to: "交付源 改名")
        guard !fm.fileExists(atPath: copied.path), fm.fileExists(atPath: renamed.path),
              abs(try Rad3DCoreBridge().openProject(renamed.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project rename"
        }
        var renameCollisionRefused = false
        do { _ = try await trial.renameProject(renamed, to: "交付源") } catch { renameCollisionRefused = true }
        guard renameCollisionRefused, fm.fileExists(atPath: renamed.path) else {
            return "FAIL delivery rename collision guard"
        }
        let trashed = try await trial.moveProjectToTrash(renamed)
        let trashList = try await trial.trashedProjects()
        let activeList = try await trial.projects()
        guard !fm.fileExists(atPath: renamed.path), fm.fileExists(atPath: trashed.path),
              trashList.contains(where: { sameFilePath($0, trashed) }),
              !activeList.contains(where: { sameFilePath($0, trashed) }) else {
            return "FAIL delivery project trash"
        }
        let restored = try await trial.restoreProject(trashed)
        let restoredTrashList = try await trial.trashedProjects()
        let restoredActiveList = try await trial.projects()
        guard fm.fileExists(atPath: restored.path),
              !restoredTrashList.contains(where: { sameFilePath($0, trashed) }),
              restoredActiveList.contains(where: { sameFilePath($0, restored) }),
              abs(try Rad3DCoreBridge().openProject(restored.path).volume().doubleValue - expected) < 1e-5 else {
            return "FAIL delivery project restore"
        }
        let deleteCopy = try await trial.copyProject(restored)
        let deleteTrash = try await trial.moveProjectToTrash(deleteCopy)
        try await trial.permanentlyDeleteTrash(deleteTrash)
        guard !fm.fileExists(atPath: deleteTrash.path),
              !(try await trial.trashedProjects()).contains(where: { sameFilePath($0, deleteTrash) }) else {
            return "FAIL delivery permanent trash delete"
        }
        let emptyCopy = try await trial.copyProject(restored)
        let emptyTrashFile = try await trial.moveProjectToTrash(emptyCopy)
        try await trial.emptyTrash()
        guard (try await trial.trashedProjects()).isEmpty,
              !fm.fileExists(atPath: emptyTrashFile.path) else {
            return "FAIL delivery empty trash"
        }

        // Invalid files are rejected before being copied into Projects.
        let invalid = temp.appendingPathComponent("not-a-project.rad3d")
        try Data("not a rad3d project".utf8).write(to: invalid)
        let beforeInvalid = try await trial.projects().count
        do {
            _ = try await trial.importProject(from: invalid)
            return "FAIL delivery invalid import accepted"
        } catch {}
        guard try await trial.projects().count == beforeInvalid else {
            return "FAIL delivery invalid import wrote a file"
        }

        // Existing-file and stale-revision writes must fail without touching bytes.
        let originalBytes = try Data(contentsOf: copy)
        var refusedExisting = false
        do { try opened.saveProject(copy.path, create: true, revision: 0) } catch { refusedExisting = true }
        guard refusedExisting, try Data(contentsOf: copy) == originalBytes else {
            return "FAIL delivery existing-file guard"
        }
        let stalePath = temp.appendingPathComponent("stale.rad3d")
        let blank = Rad3DCoreBridge()
        let staged = try blank.candidate(1, revision: 0, a: 80, b: 50, c: 6)
        try staged.saveProject(stalePath.path, create: true, revision: 0)
        let staleBytes = try Data(contentsOf: stalePath)
        let nextStage = try staged.candidate(2, revision: staged.revision(), a: 40, b: 25, c: 10)
        var refusedStale = false
        do { try nextStage.saveProject(stalePath.path, create: false, revision: 0) } catch { refusedStale = true }
        guard refusedStale, try Data(contentsOf: stalePath) == staleBytes else {
            return "FAIL delivery stale-revision guard"
        }

        // A generator failure must surface as an error, never a success state.
        let readOnly = temp.appendingPathComponent("readonly")
        try fm.createDirectory(at: readOnly, withIntermediateDirectories: true)
        try fm.setAttributes([.posixPermissions: 0o555], ofItemAtPath: readOnly.path)
        defer { try? fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: readOnly.path) }
        let denied = readOnly.appendingPathComponent("denied.rad3d")
        var refusedDisk = false
        do { try opened.saveProject(denied.path, create: true, revision: 0) } catch { refusedDisk = true }
        guard refusedDisk, !fm.fileExists(atPath: denied.path) else {
            return "FAIL delivery read-only guard"
        }

        // A recovery copy is independently readable and matches the committed model.
        let snapshots = try await trial.checkpoint("交付恢复")
        guard let recovery = snapshots.first else { return "FAIL delivery recovery checkpoint" }
        let (recovered, _) = try await DocumentSession().load(recovery)
        guard recovered.stage == 3, abs(recovered.volume - expected) < 1e-5 else {
            return "FAIL delivery recovery readback"
        }

        let restoredFork = DocumentSession()
        _ = try await restoredFork.load(recovery)
        let localBytes = try Data(contentsOf: local)
        guard await restoredFork.documentID() == sourceID else { return "FAIL recovery identity" }
        do {
            _ = try await restoredFork.saveAs("交付源", sourceID: sourceID, revision: recovered.revision)
            return "FAIL duplicate destination"
        } catch { }
        guard await restoredFork.documentID() == sourceID else { return "FAIL save-as switched on failure" }
        let forkURL = try await restoredFork.saveAs("交付新工程", sourceID: sourceID, revision: recovered.revision)
        let forkID = await restoredFork.documentID()
        guard forkID != sourceID, try Rad3DCoreBridge().openProject(forkURL.path).documentID == forkID,
              try Data(contentsOf: local) == localBytes else { return "FAIL save-as identity" }
        _ = try await restoredFork.save(to: forkURL, diskRevision: recovered.revision)
        let liveFork = try await trial.saveAs("交付编辑验证", sourceID: sourceID, revision: done.revision)
        guard await trial.recoverySnapshotURL() == nil else { return "FAIL save-as recovery isolation" }
        let previousBytes = try Data(contentsOf: recovery)
        let afterUndo = try await trial.run(PlateCommand(action:4, revision:done.revision, values:[]), preview:false)
        _ = try await trial.save(to: liveFork, diskRevision: done.revision)
        let reopenedFork = try Rad3DCoreBridge().openProject(liveFork.path)
        guard reopenedFork.stage == afterUndo.stage, reopenedFork.documentID != sourceID,
              reopenedFork.revision() == afterUndo.revision, try Data(contentsOf: local) == localBytes else {
            return "FAIL save-as subsequent edit"
        }
        await trial.failNextCheckpoint()
        do {
            _ = try await trial.checkpoint("交付恢复")
            return "FAIL delivery disk full reported success"
        } catch CocoaError.fileWriteOutOfSpace { }
        guard try Data(contentsOf:recovery) == previousBytes else { return "FAIL delivery lost recovery" }
        let retriedList = try await trial.checkpoint("交付恢复")
        guard let retriedURL = retriedList.first else { return "FAIL delivery retry snapshot missing" }
        let (retried, _) = try await DocumentSession().load(retriedURL)
        guard retried.stage == afterUndo.stage, abs(retried.volume-afterUndo.volume) < 1e-5 else {
            return "FAIL delivery retry"
        }
        _ = try await trial.run(PlateCommand(action:5, revision:afterUndo.revision, values:[]), preview:false)
        _ = try await trial.checkpoint("交付恢复")

        // Export artifacts are non-empty; reopen/export validation remains in verifyKernel.
        let step = try await trial.export("交付验收", format: "step")
        let stl = try await trial.export("交付验收", format: "stl")
        let stepBytes = (try? Data(contentsOf: step))?.count ?? 0
        let stlBytes = (try? Data(contentsOf: stl))?.count ?? 0
        guard fm.fileExists(atPath: step.path), fm.fileExists(atPath: stl.path),
              stepBytes > 0, stlBytes > 0 else {
            return "FAIL delivery export artifacts"
        }
        let betaSuffix: String
        do {
            betaSuffix = try await verifyBetaSaveAndProjects()
        } catch {
            return "FAIL fileDelivery betaSave/Projects100: " + error.localizedDescription
        }
        return "PASS fileDelivery sessionOwnership=1 export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 deleteTrash=1 emptyTrash=1 invalid=1 overwrite=1 stale=1 readonly=1 fullDiskRetry=1 recovery=1 step=1 stl=1 " + betaSuffix
    }

    /// Session-level integration checks for IPAD-005/006/014. Uses independent
    /// DocumentSession instances and only touches this run's isolated `.tests/<id>`.
    func verifyBetaSaveAndProjects() async throws -> String {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.BetaSave", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        let fm = FileManager.default
        let projDir = try ProjectStorage.directory()
        let recDir = try ProjectStorage.recoveryDirectory()
        let priorRecovery = Set(((try? await snapshots()) ?? []).map(\.path))
        var trackedFiles = [URL]()
        var failDirs = [URL]()
        defer {
            for url in trackedFiles {
                try? fm.removeItem(at: url)
                try? fm.removeItem(at: URL(fileURLWithPath: url.path + ".bak"))
                try? fm.removeItem(at: URL(fileURLWithPath: url.path + ".lock"))
            }
            if let entries = try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil) {
                for entry in entries {
                    guard entry.pathExtension == "rad3d" || entry.lastPathComponent.hasSuffix(".rad3d.bak") ||
                          entry.lastPathComponent.hasSuffix(".rad3d.lock") else { continue }
                    let basePath: String
                    if entry.pathExtension == "rad3d" { basePath = entry.path }
                    else if entry.lastPathComponent.hasSuffix(".rad3d.bak") { basePath = String(entry.path.dropLast(4)) }
                    else { basePath = String(entry.path.dropLast(5)) }
                    if !priorRecovery.contains(basePath) {
                        if entry.pathExtension == "rad3d" {
                            try? fm.removeItem(at: entry.deletingPathExtension().appendingPathExtension("json"))
                        }
                        try? fm.removeItem(at: entry)
                    }
                }
            }
            for dir in failDirs {
                try? fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: dir.path)
                try? fm.removeItem(at: dir)
            }
        }

        // 1. Sketch-only project with a normal contour and a construction contour.
        var sketch = Draft()
        sketch.name = "仅草图恢复"
        let outer = [SketchUV(u: 0, v: 0), SketchUV(u: 30, v: 0), SketchUV(u: 30, v: 20), SketchUV(u: 0, v: 20), SketchUV(u: 0, v: 0)]
        for (a, b) in zip(outer, outer.dropFirst()) { sketch.addSegment(from: a, to: b, through: nil) }
        sketch.addCircle(center: SketchUV(u: 60, v: 10), radius: 6)
        guard sketch.profiles.count == 2 else { throw fail("sketch fixture profile count") }
        sketch.profiles[1].construction = true
        let sketchSession = DocumentSession()
        let storedSketch = try await sketchSession.applySketch(.put(sketch))
        let sketchFile = try await sketchSession.save("beta-仅草图-\(UUID().uuidString.prefix(6))", diskRevision: nil)
        trackedFiles.append(sketchFile)
        let (loadedSketch, _) = try await DocumentSession().load(sketchFile)
        guard loadedSketch.bodies.isEmpty, loadedSketch.sketches.count == storedSketch.sketches.count,
              loadedSketch.sketches.count == 1,
              let aProfiles = loadedSketch.sketches.first?.profiles, aProfiles.count == 2,
              aProfiles[0].isConstruction == false, aProfiles[1].isConstruction == true,
              aProfiles[0].chain.count == sketch.profiles[0].chain.count else {
            throw fail("sketch-only construction/profile roundtrip")
        }
        for index in 0..<aProfiles[0].vertexCount {
            let p0 = storedSketch.sketches[0].profiles[0].vertex(index)
            let p1 = aProfiles[0].vertex(index)
            guard abs(p0.u - p1.u) < 1e-6, abs(p0.v - p1.v) < 1e-6 else { throw fail("sketch vertex drift") }
        }
        guard let loadedID = loadedSketch.sketches.first?.id else { throw fail("loaded sketch id") }
        let editSession = DocumentSession()
        let (editBase, _) = try await editSession.load(sketchFile)
        let continued = try await editSession.apply(
            ModelEdit(op: .extrude, sketchId: loadedID, contour: 0, amount: 5),
            revision: editBase.revision)
        guard abs(continued.volume - 30 * 20 * 5) < 1e-4 else { throw fail("loaded sketch cannot form") }

        // 2. Real C++ write failure against read-only directory preserves old file bytes; retry succeeds.
        let failDir = projDir.appendingPathComponent("beta-ro-" + UUID().uuidString)
        try fm.createDirectory(at: failDir, withIntermediateDirectories: false)
        failDirs.append(failDir)
        let pFile = failDir.appendingPathComponent("P.rad3d")
        trackedFiles.append(pFile)
        let sa = DocumentSession()
        let stateA = try await sa.apply(ModelEdit(op: .extrude, amount: 5, data: [0, 0, 20, 20]), revision: 0)
        _ = try await sa.save(to: pFile, diskRevision: nil)
        let bytesA = try Data(contentsOf: pFile)
        let vA = stateA.volume
        guard let featureID = stateA.items.first(where: { $0.operation == .extrude })?.feature else {
            throw fail("extrude feature id missing")
        }
        let stateB = try await sa.apply(ModelEdit(op: .update, face: featureID, amount: 12), revision: stateA.revision)
        let vB = stateB.volume
        guard abs(vB - vA) > 1, stateB.revision != stateA.revision else { throw fail("state B did not change") }
        try fm.setAttributes([.posixPermissions: 0o555], ofItemAtPath: failDir.path)
        var writeFailed = false
        do { _ = try await sa.save(to: pFile, diskRevision: stateA.revision) }
        catch { writeFailed = true }
        try fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: failDir.path)
        guard writeFailed else { throw fail("read-only directory save unexpectedly succeeded") }
        guard try Data(contentsOf: pFile) == bytesA else { throw fail("failed save modified old file bytes") }
        let (stillA, _) = try await DocumentSession().load(pFile)
        guard abs(stillA.volume - vA) < 1e-5 else { throw fail("old file geometry changed after failed save") }
        _ = try await sa.save(to: pFile, diskRevision: stateA.revision)
        let bytesB = try Data(contentsOf: pFile)
        let (loadedB, _) = try await DocumentSession().load(pFile)
        guard abs(loadedB.volume - vB) < 1e-5 else { throw fail("retry save did not persist vB") }
        // Fresh session (not reopened) for further edits so undo stack stays meaningful.
        let live = DocumentSession()
        let live0 = try await live.apply(ModelEdit(op: .extrude, amount: 5, data: [0, 0, 20, 20]), revision: 0)
        guard let liveFeature = live0.items.first(where: { $0.operation == .extrude })?.feature else {
            throw fail("live feature missing")
        }

        // 3. Auto-save fault injection, failure preservation and forced retry bypassing short circuit.
        _ = try await live.checkpoint("beta-cp")
        guard let cp0URL = await live.recoverySnapshotURL() else {
            throw fail("initial checkpoint missing")
        }
        var cursor = live0
        let c1 = try await live.apply(ModelEdit(op: .update, face: liveFeature, amount: 7), revision: cursor.revision)
        cursor = c1
        let beforeFailedCP = try Data(contentsOf: cp0URL)
        await live.failNextCheckpoint()
        var cpThrew = false
        do { _ = try await live.checkpoint("beta-cp") } catch { cpThrew = true }
        guard cpThrew else { throw fail("injected checkpoint did not throw") }
        guard try Data(contentsOf: cp0URL) == beforeFailedCP else { throw fail("failed checkpoint altered previous copy") }
        guard let retryList = try? await live.checkpoint("beta-cp", force: true),
              let retryURL = retryList.first else { throw fail("checkpoint retry failed") }
        let (fromRetry, _) = try await DocumentSession().load(retryURL)
        guard abs(fromRetry.volume - cursor.volume) < 1e-5 else { throw fail("checkpoint retry volume mismatch") }
        guard let forceList = try? await live.checkpoint("beta-cp", force: true),
              let forceURL = forceList.first, forceURL.path != retryURL.path else {
            throw fail("forced checkpoint did not bypass same-revision short circuit")
        }
        guard try Data(contentsOf: pFile) == bytesB else { throw fail("recovery writes touched manual file P") }

        // 4. Bounded 20, orphan .bak preservation, symlink/dir safety and empty-document preservation.
        let orphan = recDir.appendingPathComponent(UUID().uuidString + ".rad3d.bak")
        try Data("orphan".utf8).write(to: orphan)
        defer { try? fm.removeItem(at: orphan) }
        let decoyDir = recDir.appendingPathComponent("decoy-\(UUID().uuidString.prefix(6)).rad3d")
        try fm.createDirectory(at: decoyDir, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: decoyDir) }
        for i in 0..<24 {
            let next = try await live.apply(
                ModelEdit(op: .update, face: liveFeature, amount: 14.0 + Double(i) * 0.25), revision: cursor.revision)
            cursor = next
            _ = try await live.checkpoint("beta-bounded")
        }
        let bounded = try await live.snapshots()
        let remainingBak = (try fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil)).filter {
            $0.lastPathComponent.hasSuffix(".rad3d.bak") && ProjectStorage.isPlainFile($0)
        }
        let managed = bounded.filter { $0.lastPathComponent.hasPrefix("beta-bounded") }
        guard managed.count == 20, Set(bounded.map(\.path)).isSuperset(of: priorRecovery) else {
            throw fail("checkpoint rotation managed=\(managed.count) total=\(bounded.count)")
        }
        guard remainingBak.contains(where: { $0.lastPathComponent == orphan.lastPathComponent }),
              try Data(contentsOf: orphan) == Data("orphan".utf8) else {
            throw fail("unowned backup changed")
        }
        guard fm.fileExists(atPath: decoyDir.path),
              bounded.allSatisfy({ fm.fileExists(atPath: $0.path) && $0.lastPathComponent != decoyDir.lastPathComponent }) else {
            throw fail("checkpoint directory safety")
        }
        for url in managed {
            guard try ProjectStorage.Checkpoint(url).intact() else { throw fail("invalid retained pair") }
        }

        let se = DocumentSession()
        var oneSketch = Draft()
        oneSketch.name = "空文档保留测试"
        oneSketch.addCircle(center: SketchUV(u: 0, v: 0), radius: 7)
        let seState = try await se.applySketch(.put(oneSketch))
        guard !seState.sketches.isEmpty else { throw fail("se sketch missing") }
        _ = try await se.checkpoint("beta-se-nonempty")
        guard let seURL = await se.recoverySnapshotURL() else { throw fail("se recovery url nil") }
        let undoneToEmpty = try await se.apply(ModelEdit(op: .undo), revision: seState.revision)
        guard undoneToEmpty.sketches.isEmpty, undoneToEmpty.bodies.isEmpty else { throw fail("se not empty after undo") }
        _ = try await se.checkpoint("beta-se-empty")
        guard fm.fileExists(atPath: seURL.path) else { throw fail("empty checkpoint deleted last good recovery") }
        let (seLoaded, _) = try await DocumentSession().load(seURL)
        guard seLoaded.sketches == seState.sketches else { throw fail("retained non-empty recovery changed") }

        // 5. Undo boundaries: failed operation & preview add 0 steps, valid commit adds exactly 1.
        let sh = DocumentSession()
        let h0 = try await sh.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 30, 30]), revision: 0)
        let steps0 = await sh.historyStats().steps
        guard let edgeMetric = h0.mesh?.metrics.first(where: { $0.kind == 1 && $0.body == UInt32(h0.bodies.first?.body ?? 1) }) else {
            throw fail("edge metric missing")
        }
        let bad = ModelEdit(op: .fillet, body: Int32(edgeMetric.body), amount: 100, data: [Double(edgeMetric.element)])
        var rejectedBad = false
        do { _ = try await sh.apply(bad, revision: h0.revision) } catch { rejectedBad = true }
        guard rejectedBad else { throw fail("oversize fillet 100 was accepted") }
        let stepsAfterBad = await sh.historyStats().steps
        guard stepsAfterBad == steps0, abs(try await sh.currentVolume() - h0.volume) < 1e-6 else {
            throw fail("failed operation changed history or volume")
        }
        guard let topFace = h0.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else { throw fail("top face") }
        let good = ModelEdit(op: .pushPull, body: Int32(topFace.body), face: Int32(topFace.element), amount: 2)
        _ = try await sh.apply(good, revision: h0.revision, preview: true)
        let stepsAfterPreview = await sh.historyStats().steps
        guard stepsAfterPreview == steps0, abs(try await sh.currentVolume() - h0.volume) < 1e-6 else {
            throw fail("preview wrote formal history")
        }
        await sh.discard()
        let committedGood = try await sh.apply(good, revision: h0.revision)
        let stepsAfterGood = await sh.historyStats().steps
        guard stepsAfterGood == steps0 + 1, committedGood.volume > h0.volume else { throw fail("valid commit undo step != 1") }

        // 6. 100 projects management: list, metadata, copy/rename collision, trash/restore, permanent delete guard.
        let beforeProjects = try await DocumentSession().projects()
        let beforeProjectPaths = Set(beforeProjects.map { $0.standardizedFileURL.resolvingSymlinksInPath().path })
        let trashBefore = try await live.trashedProjects()
        guard trashBefore.isEmpty else { throw fail("trash not empty before 100-project test") }
        let maker = DocumentSession()
        _ = try await maker.apply(ModelEdit(op: .extrude, data: [0, 0, 8, 8]), revision: 0)
        let longChinese = String(repeating: "长名称工程", count: 12)
        var created: [URL] = []
        let createStart = Date()
        for i in 0..<100 {
            let stem = i % 10 == 0 ? "\(longChinese)-\(i)-\(runStamp())" : "工程-\(i)-\(runStamp())"
            let url = projDir.appendingPathComponent(stem).appendingPathExtension("rad3d")
            _ = try await maker.save(to: url, diskRevision: nil)
            created.append(url)
            trackedFiles.append(url)
        }
        let createMs = Date().timeIntervalSince(createStart) * 1000
        guard createMs < 20_000 else { throw fail("100 project creation exceeded 20s: \(createMs)") }
        let listStart = Date()
        let listed = try await live.projects()
        let listMs = Date().timeIntervalSince(listStart) * 1000
        guard listed.count == beforeProjects.count + 100,
              created.allSatisfy({ url in listed.contains(where: { sameFilePath($0, url) }) }) else {
            throw fail("100 project list mismatch: \(listed.count) vs \(beforeProjects.count + 100)")
        }
        for url in created {
            let values = try url.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey])
            guard (values.fileSize ?? 0) > 0, values.contentModificationDate != nil else {
                throw fail("100 project metadata missing")
            }
        }
        let sample = created[1]
        let sampleBytes = try Data(contentsOf: sample)
        let copy1 = try await live.copyProject(sample)
        trackedFiles.append(copy1)
        let copy2 = try await live.copyProject(sample)
        trackedFiles.append(copy2)
        let firstBytes = try Data(contentsOf: copy1)
        let secondBytes = try Data(contentsOf: copy2)
        let identities = try [sample, copy1, copy2].map { try Rad3DCoreBridge().openProject($0.path).documentID }
        guard Set(identities).count == 3, !identities.contains(""),
              try Data(contentsOf: sample) == sampleBytes,
              copy1.path != copy2.path, copy1.path != sample.path, copy2.path != sample.path,
              !firstBytes.isEmpty, !secondBytes.isEmpty else {
            throw fail("copy collision protection failed")
        }
        var renameBlocked = false
        do { _ = try await live.renameProject(copy2, to: sample.deletingPathExtension().lastPathComponent) }
        catch { renameBlocked = true }
        guard renameBlocked, fm.fileExists(atPath: copy2.path), try Data(contentsOf: copy1) == firstBytes else {
            throw fail("rename collision overwrote target")
        }
        let renamed = try await live.renameProject(copy2, to: "改名验证-\(UUID().uuidString.prefix(8))")
        trackedFiles.append(renamed)
        guard !fm.fileExists(atPath: copy2.path), fm.fileExists(atPath: renamed.path),
              try Data(contentsOf: renamed) == secondBytes else { throw fail("rename move failed") }
        var nonTrashDeleteBlocked = false
        do { try await live.permanentlyDeleteTrash(sample) } catch { nonTrashDeleteBlocked = true }
        guard nonTrashDeleteBlocked, fm.fileExists(atPath: sample.path) else { throw fail("non-trash permanent delete guard failed") }
        let trashedSample = try await live.moveProjectToTrash(sample)
        let trashedBytes = try Data(contentsOf: trashedSample)
        guard trashedBytes == sampleBytes, !fm.fileExists(atPath: sample.path) else { throw fail("move to trash failed") }
        let restoredSample = try await live.restoreProject(trashedSample)
        guard !fm.fileExists(atPath: trashedSample.path), sameFilePath(restoredSample, sample),
              try Data(contentsOf: restoredSample) == sampleBytes else { throw fail("restore bytes or path mismatch") }
        // Over-180-byte stems are normalized by projectStem on trash; verify
        // byte-exact recovery and non-collision without demanding original stem.
        let longSample = created[0]
        let longSampleBytes = try Data(contentsOf: longSample)
        let longTrashed = try await live.moveProjectToTrash(longSample)
        guard !fm.fileExists(atPath: longSample.path), try Data(contentsOf: longTrashed) == longSampleBytes else {
            throw fail("long-name move to trash lost bytes")
        }
        let longRestored = try await live.restoreProject(longTrashed)
        guard !fm.fileExists(atPath: longTrashed.path), fm.fileExists(atPath: longRestored.path),
              longRestored.pathExtension.lowercased() == "rad3d",
              try Data(contentsOf: longRestored) == longSampleBytes else {
            throw fail("long-name restore lost bytes")
        }
        let deleteCopy = try await live.copyProject(sample)
        let deleteTrashed = try await live.moveProjectToTrash(deleteCopy)
        try await live.permanentlyDeleteTrash(deleteTrashed)
        guard !fm.fileExists(atPath: deleteTrashed.path) else { throw fail("permanent trash delete failed") }
        let emptyCopy = try await live.copyProject(sample)
        trackedFiles.append(emptyCopy)
        let emptyTrashed = try await live.moveProjectToTrash(emptyCopy)
        try await live.emptyTrash()
        guard (try await live.trashedProjects()).isEmpty, !fm.fileExists(atPath: emptyTrashed.path) else {
            throw fail("emptyTrash failed")
        }
        // Remove the 100 files now and confirm the list returns to baseline.
        for url in [copy1, renamed, longRestored] where fm.fileExists(atPath: url.path) { try? fm.removeItem(at: url) }
        for url in created where fm.fileExists(atPath: url.path) { try fm.removeItem(at: url) }
        let afterCleanupList = try await live.projects()
        guard Set(afterCleanupList.map { $0.standardizedFileURL.resolvingSymlinksInPath().path }) == beforeProjectPaths,
              (try await live.trashedProjects()).isEmpty else {
            throw fail("beta project cleanup left extra projects or trash entries")
        }

        return "betaSave=1 betaSketchReopen=1 betaRetry=1 recoveryBounded=1 bakClean=1 recoveryKeepEmpty=1 historyBoundary=1 betaProjects100=1 projects100Count=100 projects100Ms=\(Int(createMs)) projects100ListMs=\(String(format: "%.1f", listMs))"
    }

    func runStamp() -> String { String(UUID().uuidString.prefix(8)) }
}
#endif
#endif
