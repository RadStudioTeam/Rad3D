// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import UIKit

#if !UI_PREVIEW
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
extension ContentView {
    func waitForIdle(_ timeout: TimeInterval = 12) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if !busy && !saving && !strokeDrainerRunning { return true }
            try? await Task.sleep(nanoseconds: 40_000_000)
        }
        return !busy && !saving && !strokeDrainerRunning
    }

    /// Exercises the production open path, including the pre-confirmation state.
    func verifyDocumentRouting() async throws -> String {
        func fail(_ reason: String) -> NSError {
            NSError(domain: "Rad3D.DocumentRouting", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: reason])
        }
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try fm.createDirectory(at: root, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: root) }
        guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
            throw fail("STEP fixture missing")
        }
        let language = Bundle.main.preferredLocalizations.first ?? ""
        let chinese = language.hasPrefix("zh")
        guard FileText.menu.text == (chinese ? "文件" : "File"),
              FileText.autoFailed.text == (chinese ? "自动保存失败" : "Autosave failed"),
              FileText.allCases.allSatisfy({ !$0.text.isEmpty && !$0.text.hasPrefix("file.") }),
              FileText.details.text == (chinese ? "错误详情" : "Error details"),
              AppText.text("Recent") == (chinese ? "最近" : "Recent"),
              AppText.format("Restore (%ld)", 2) == (chinese ? "恢复(2)" : "Restore (2)")
        else { throw fail("incomplete catalog: " + language) }
        let rawKernel = "几何内核异常：BRep_API: command not done"
        let mappedKernel = CoreIssue.describe(NSError(domain: "com.rad3d.core", code: 1,
                                                      userInfo: [NSLocalizedDescriptionKey: rawKernel]))
        guard mappedKernel.diagnostic == rawKernel,
              mappedKernel.message == (chinese
                                        ? "几何内核未能完成此操作，请调整草图、选择或参数后重试。"
                                        : "The geometry kernel could not complete this operation. Adjust the sketch, selection, or parameters and try again.") else {
            throw fail("core error localization")
        }

        let sourceSession = DocumentSession()
        let sample = try await sourceSession.apply(
            ModelEdit(op: .extrude, amount: 12.5, data: [100, 100, 10, 8]), revision: 0)
        let project = root.appendingPathComponent("中文 Part.RAD3D")
        _ = try await sourceSession.save(to: project, diskRevision: nil)
        try fm.setAttributes([.posixPermissions: 0o400], ofItemAtPath: project.path)
        let original = try Data(contentsOf: project)
        let step = root.appendingPathComponent("副本.STP")
        try fm.copyItem(at: fixture, to: step)
        let bad = root.appendingPathComponent("bad.rad3d")
        try Data("broken".utf8).write(to: bad)
        let disguised = root.appendingPathComponent("fake.step")
        try original.write(to: disguised)
        let directory = root.appendingPathComponent("folder.rad3d")
        try fm.createDirectory(at: directory, withIntermediateDirectories: false)
        guard (try? ImportMode.resolve(project, expected: .step, reported: nil)) == nil,
              (try? ImportMode.resolve(project, expected: nil, reported: .png)) == nil,
              (try? ImportMode.resolve(root.appendingPathComponent("sample.stl"), expected: nil, reported: nil)) == nil,
              try ImportMode.resolve(step, expected: nil, reported: .data) == .step else {
            throw fail("type resolution")
        }

        // Cold launch queues one URL. Duplicate delivery cannot publish twice.
        let count = try await session.projects().count
        startupReady = false
        receiveDocument(project)
        receiveDocument(project)
        receiveDocument(step)
        guard message == FileText.busy.text, queuedDocument == project, file == nil else { throw fail("cold queue") }
        startupReady = true
        drainDocument()
        receiveDocument(project)
        guard await waitForIdle(60), failure == nil, let local = file, local != project,
              abs(committed.volume - sample.volume) < 0.001, !dirty,
              try await session.projects().count == count + 1 else {
            throw fail("project open " + (failure ?? "state"))
        }
        let firstOpen = committed.id
        showHome = true
        receiveDocument(project)
        guard await waitForIdle(), failure == nil, !showHome, file == local, committed.id == firstOpen,
              try await session.projects().count == count + 1 else {
            throw fail("late duplicate delivery")
        }
        guard local.deletingPathExtension().lastPathComponent == "中文 Part",
              FileText.summary.format(1, 2) == (chinese ? "1 个实体 · 2 个草图" : "Bodies: 1 · Sketches: 2")
        else { throw fail("name or parameter formatting") }
        for rejected in [bad, disguised, directory, root.appendingPathComponent("missing.step")] {
            let previous = committed.id
            receiveDocument(rejected)
            guard await waitForIdle(), failure != nil, file == local, committed.id == previous,
                  try await session.projects().count == count + 1 else { throw fail("failed open changed state") }
        }
        failure = nil
        edit = ModelEdit(op: .move, body: 1)
        receiveDocument(project)
        guard !busy, edit != nil, file == local else { throw fail("active edit guard") }
        cancelEditCommand()
        let box = try await session.apply(ModelEdit(op: .extrude, amount: 2, data: [150, 100, 10, 8]),
                                          revision: committed.revision)
        committed = box
        let oldSteps = await session.historyStats().steps
        receiveDocument(step, picker: .step)
        guard await waitForIdle(), failure == nil, !discardWarning, file == local,
              committed.bodies.count == box.bodies.count + 1,
              await session.historyStats().steps == oldSteps + 1 else { throw fail("STEP append " + (failure ?? "state")) }
        committed = try await session.apply(ModelEdit(op: .undo), revision: committed.revision)
        guard abs(committed.volume - box.volume) < 0.01, dirty else { throw fail("append undo") }

        receiveDocument(project, picker: .project)
        guard await waitForIdle(), incoming != nil, discardWarning,
              let staged = incoming?.document.url,
              try await session.projects().count == count + 1 else { throw fail("premature copy") }
        discardWarning = false
        cancelIncoming()
        guard !fm.fileExists(atPath: staged.path) else { throw fail("cancel leaked staging file") }
        guard file == local, dirty, try await session.projects().count == count + 1 else {
            throw fail("cancel modified project or library")
        }

        busy = true
        receiveDocument(step)
        guard queuedDocument == step, incoming == nil else { throw fail("busy queue") }
        busy = false
        drainDocument()
        guard await waitForIdle(), discardWarning else { throw fail("STEP switch warning") }
        discardWarning = false
        continueIncoming(saveFirst: true)
        guard await waitForIdle(), failure == nil, file == nil, dirty, committed.bodies.count == 1,
              abs(committed.volume - 50.8 * 25.4 * 6.35) < 0.05,
              abs(try await DocumentSession().load(local).0.volume - box.volume) < 0.01 else {
            throw fail("STEP new project " + (failure ?? "state"))
        }

        receiveDocument(project)
        guard await waitForIdle(), discardWarning else { throw fail("missing save prompt") }
        name = local.deletingPathExtension().lastPathComponent
        discardWarning = false
        continueIncoming(saveFirst: true)
        guard await waitForIdle() else { throw fail("save failure still busy") }
        guard failure == FileText.duplicateName.text else {
            throw fail("duplicate save response " + (failure ?? "nil"))
        }
        guard file == nil, dirty, try await session.projects().count == count + 1 else {
            throw fail("save failure switched project")
        }
        receiveDocument(project)
        guard await waitForIdle(), discardWarning else { throw fail("retry prompt") }
        discardWarning = false
        continueIncoming(saveFirst: false)
        guard await waitForIdle(), failure == nil, file != nil, file != local,
              try await session.projects().count == count + 2,
              try Data(contentsOf: project) == original, try Data(contentsOf: fixture) == Data(contentsOf: step),
              await session.historyStats().steps == 0 else { throw fail("collision or source modified") }

        // A provider can deliver changed bytes at the same URL. Only replace
        // the generated routing fixture, then exercise an explicit picker copy.
        let duplicate = file
        try Data(contentsOf: local).write(to: project, options: .atomic)
        receiveDocument(project)
        guard await waitForIdle(), failure == nil, file != duplicate,
              abs(committed.volume - box.volume) < 0.01,
              try await session.projects().count == count + 3 else { throw fail("changed system delivery") }
        let changed = file
        receiveDocument(project, picker: .project)
        guard await waitForIdle(), failure == nil, file != changed,
              try await session.projects().count == count + 4 else { throw fail("explicit duplicate import") }

        await session.failNextCheckpoint()
        await checkpoint(force: true)
        guard recoveryFailed, saveStatus == FileText.autoFailed.text else { throw fail("disk failure") }
        failure = "unrelated"
        await checkpoint(force: true)
        guard !recoveryFailed, failure == "unrelated" else { throw fail("retry erased unrelated error") }
        // Reopen the same revision. An in-flight task may still hold the previous actor.
        let previous = session
        let oldState = committed
        let pendingOwner = ProjectCoordinator(session: session, state: committed)
        try pendingOwner.validate(session, committed)
        let revision = committed.revision
        // Hold real callbacks until an independently opened instance is active.
        let saved = await pendingOwner.checkpoint(title, force: true)
        await previous.failNextCheckpoint()
        let failed = await pendingOwner.checkpoint(title, force: true)
        guard case .success(let checkpoint) = saved.result, checkpoint.revision == revision,
              case .failure(let diskError) = failed.result,
              (diskError as? CocoaError)?.code == .fileWriteOutOfSpace else { throw fail("checkpoint setup") }
        try await loadProject(local)
        guard session !== previous, committed.revision == revision else { throw fail("open instance reused") }
        guard !pendingOwner.matches(session, committed),
              !pendingOwner.matches(session, oldState),
              !pendingOwner.matches(previous, committed) else { throw fail("stale checkpoint accepted") }
        let currentList = recoveries
        receiveCheckpoint(failed)
        guard !recoveryFailed else { throw fail("stale checkpoint failure") }
        receiveCheckpoint(saved)
        guard recoveryRevision == nil, recoveries == currentList else { throw fail("stale checkpoint success") }
        let live = session
        let stateID = committed.id
        let damaged = root.appendingPathComponent("invalid.rad3d")
        let bytes = Data("invalid".utf8)
        try bytes.write(to: damaged)
        do {
            try await loadProject(damaged)
            throw fail("accepted corrupt project")
        } catch where (error as NSError).domain != "Rad3D.DocumentRouting" {}
        guard live === session, committed.id == stateID, file == local,
              try Data(contentsOf: damaged) == bytes else { throw fail("open failure changed workspace") }
        try await loadProject(nil)
        guard live !== session, file == nil, committed.revision == 0, committed.bodies.isEmpty else {
            throw fail("new project retained previous instance")
        }
        return "PASS documentRouting language=\(language) cold=1 dedup=1 readOnly=1 cancel=1 saveFirst=1 saveFailure=1 appendUndo=1 sourceUnchanged=1 recovery=1 lateDuplicate=1 changedSource=1 explicitCopy=1 isolatedOpen=1 lateCheckpoint=1"
    }

    func writeUIFlowReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("ui-flow-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeGeneralModelingReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("general-modeling-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeStepImportReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("step-import-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeCrashResumeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("crash-resume-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeUndoDepthReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("undo-depth-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeFrameRateReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("frame-rate-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeInputLatencyReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("input-latency-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeStartupProbeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("startup-probe-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeMemoryProbeReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("memory-probe-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeSoakReport(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("soak-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    func writeSoakProgress(_ text: String, run: UUID) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("soak-progress-\(run.uuidString).txt")
        try? text.write(to: url, atomically: true, encoding: .utf8)
    }

    // Exercises the same ContentView state transitions used by the rails and
    // object sheet: persist a Pencil-recognized contour, constrain it, drive a
    // dimension, form a solid, manage another sketch object, and edit the
    // referenced sketch back through the parametric rebuild.
    func verifySlotHistory(_ base: Draft) async throws -> Bool {
        let probe = DocumentSession()
        var sample = base
        let a = SketchUV(u:-30,v:0), b = SketchUV(u:30,v:0)
        guard let line = SketchPrimitive.slot.profile(from:SketchUV(u:0,v:-90),to:SketchUV(u:50,v:-90),width:12),
              let arc = SketchPrimitive.arcSlot.through(a,b,SketchUV(u:0,v:20),widthPoint:SketchUV(u:0,v:26))
              else { return false }
        sample.profiles = [line,arc]
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first else { return false }
        sample.apply(snapshot)
        guard let straight = SlotGuide(line)?.adjusting(line,width:16,length:65,degrees:15),
              let curved = SlotGuide(arc)?.adjusting(arc,width:8,degrees:72,radius:40,sweepDegrees:140) else { return false }
        sample.profiles = [straight,curved]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles else { return false }
        let url = try await probe.save("槽编辑验证",diskRevision:nil)
        let restored = try await DocumentSession().load(url).0
        guard let profiles = restored.sketches.first?.profiles, profiles.count == 2,
              let s = SlotGuide(profiles[0]), let c = SlotGuide(profiles[1]) else { return false }
        return abs(s.length-65) < 1e-6 && abs(s.width-16) < 1e-6 && abs(s.degrees-15) < 1e-6 &&
            abs(c.radius-40) < 1e-6 && abs(c.width-8) < 1e-6 && abs(c.sweepDegrees-140) < 1e-6 &&
            abs(c.degrees-72) < 1e-6
    }

    func verifyRectangleHistory(_ base: Draft) async throws -> Bool {
        let probe = DocumentSession()
        guard var sample = Self.numericShape(base,isCircle:false,x:80,y:50) else { return false }
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first, let p = snapshot.profiles.first,
              let updated = RectangleGuide(p)?.adjusting(p,center:SketchUV(u:18,v:19),length:33,width:66,degrees:-25)
              else { return false }
        sample.apply(snapshot)
        sample.profiles = [updated]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles,
              let result = redo.sketches.first?.profiles.first, let g = RectangleGuide(result) else { return false }
        return abs(g.degrees+25) < 1e-7 && abs(g.length-33) < 1e-7 && abs(g.width-66) < 1e-7 &&
            g.center.distance(to:SketchUV(u:18,v:19)) < 1e-7
    }

    func verifyPolygonHistory(_ base: Draft) async throws -> Bool {
        let probe = DocumentSession()
        var sample = base
        let origin = SketchUV(u:0,v:0), rim = SketchUV(u:10,v:0)
        guard let poly = SketchPrimitive.polygon(6,incircle:true).profile(from:origin,to:rim) else { return false }
        sample.profiles = [poly]
        let before = try await probe.applySketch(.put(sample))
        guard let snapshot = before.sketches.first else { return false }
        sample.apply(snapshot)
        guard let p = sample.profiles.first,
              let updated = p.polygonGuide?.adjusting(p,center:rim,diameter:30,degrees:25) else { return false }
        sample.profiles = [updated]
        var command = SketchCommand.put(sample)
        command.action = "reshape"
        let changed = try await probe.applySketch(command,baseRevision:before.revision)
        let undo = try await probe.apply(ModelEdit(op:.undo),revision:changed.revision)
        let redo = try await probe.apply(ModelEdit(op:.redo),revision:undo.revision)
        guard undo.sketches.first?.profiles == snapshot.profiles,
              redo.sketches.first?.profiles == changed.sketches.first?.profiles,
              let g = redo.sketches.first?.profiles.first?.polygonGuide else { return false }
        return g.inner && abs(g.degrees-25) < 1e-7 && abs(g.radius-15) < 1e-7 && g.center.distance(to:rim) < 1e-7
    }

    func verifyPreviewClearSelectionKeepsCommand() -> Bool {
        guard !busy else { return false }
        let savedEdit = edit
        let savedSelection = selection
        let savedPalette = palette
        let savedPendingEdge = pendingEdgeTool
        let savedRegion = selectedRegion
        let savedRegionSketch = regionSketch
        let savedRegionProfile = regionProfile
        let savedPairTool = pairTool
        let savedPairPicks = pairPicks
        let savedPairPreview = pairPreview
        let savedPairTask = editor.previews.pair
        let savedPairBusy = pairBusy
        let savedPreview = preview
        let savedFailure = failure

        defer {
            edit = savedEdit
            selection = savedSelection
            palette = savedPalette
            pendingEdgeTool = savedPendingEdge
            selectedRegion = savedRegion
            regionSketch = savedRegionSketch
            regionProfile = savedRegionProfile
            pairTool = savedPairTool
            pairPicks = savedPairPicks
            pairPreview = savedPairPreview
            editor.previews.pair = savedPairTask
            pairBusy = savedPairBusy
            preview = savedPreview
            failure = savedFailure
        }

        pairTool = nil
        pairPicks = []
        edit = ModelEdit(op: .extrude)
        preview = savedPreview ?? PlateState()
        selection.kind = .edge
        selection.multiple = true
        selection.ids = [PickID(1, 2)]
        palette = true
        pendingEdgeTool = .fillet
        selectedRegion = 0
        regionSketch = nil
        clearCanvasSelectionState()
        // Blank clear removes ids/multi-select/region residual, keeps dedicated
        // edge tool and keeps uncommitted edit/preview.
        guard edit != nil, selection.ids.isEmpty, !selection.multiple, !palette,
              pendingEdgeTool == .fillet, selection.kind == .edge,
              selectedRegion == nil, regionSketch == nil, preview != nil else { return false }

        clearSelectionAndResidualModes(clearEdgeTool: true)
        guard pendingEdgeTool == nil, selection.kind == .face, !selection.multiple, selection.ids.isEmpty else { return false }
        pairTool = .loft
        pairPicks = [ProfilePairPick(sketchID: 1, profile: 0, anchor: .zero)]
        selection.ids = [PickID(1, 3)]
        clearCanvasSelectionState()
        guard pairTool == .loft, pairPicks.isEmpty, selection.ids.isEmpty, edit != nil else { return false }
        return true
    }

    func verifyStrokePersistenceQueue() async -> Bool {
        guard !busy, !strokeDrainerRunning else { return false }
        let savedSession = session
        let savedCommitted = committed
        let savedDraft = draft
        let savedStable = lastStableDraft
        let savedPreview = preview
        let savedEdit = edit
        let savedFailure = failure
        let savedRecoveries = recoveries
        let savedPending = pendingStroke
        let savedPaths = Set(savedRecoveries.map(\.path))

        func restore() async {
            pendingStroke = nil
            let deadline = Date().addingTimeInterval(3)
            while strokeDrainerRunning && Date() < deadline {
                try? await Task.sleep(nanoseconds: 10_000_000)
            }
            strokeDrainerRunning = false
            busy = false
            let tempSession = session
            let leftovers = (try? await tempSession.snapshots()) ?? []
            for url in leftovers where !savedPaths.contains(url.path) {
                try? FileManager.default.removeItem(at: url)
            }
            session = savedSession
            committed = savedCommitted
            draft = savedDraft
            lastStableDraft = savedStable
            preview = savedPreview
            edit = savedEdit
            failure = savedFailure
            recoveries = savedRecoveries
            pendingStroke = savedPending
        }

        func sameProfiles(_ a: [SketchProfile]?, _ b: [SketchProfile]) -> Bool {
            guard let a, a.count == b.count else { return false }
            for (x, y) in zip(a, b) {
                guard x.edgeCount == y.edgeCount,
                      abs(x.start.u - y.start.u) < 1e-6, abs(x.start.v - y.start.v) < 1e-6,
                      abs(x.end.u - y.end.u) < 1e-6, abs(x.end.v - y.end.v) < 1e-6 else { return false }
            }
            return true
        }

        session = DocumentSession()
        committed = PlateState()
        draft = nil
        lastStableDraft = nil
        preview = nil
        edit = nil
        failure = nil
        pendingStroke = nil

        var base = makeDraft(plane: 0, sketches: [])
        base.name = "笔画队列验证"
        base.addSegment(from: SketchUV(u: 0, v: 0), to: SketchUV(u: 30, v: 0), through: nil)
        draft = base
        lastStableDraft = base
        persistStroke(base)
        guard await waitForIdle(), failure == nil, let baseDraft = draft, baseDraft.id > 0 else {
            await restore()
            return false
        }
        let baseID = baseDraft.id
        let baseRevision = committed.revision

        var d1 = baseDraft
        d1.addSegment(from: SketchUV(u: 0, v: 20), to: SketchUV(u: 30, v: 20), through: nil)
        var d2 = d1
        d2.addSegment(from: SketchUV(u: 0, v: 40), to: SketchUV(u: 30, v: 40), through: nil)
        let stepsBeforeCoalesce = await session.historyStats().steps
        draft = d1
        persistStroke(d1)
        draft = d2
        persistStroke(d2)
        guard busy, strokeDrainerRunning, committed.revision == baseRevision,
              await waitForIdle(), failure == nil else {
            await restore()
            return false
        }
        let stepsAfterCoalesce = await session.historyStats().steps
        guard committed.revision == baseRevision + 1,
              stepsAfterCoalesce == stepsBeforeCoalesce + 1,
              sameProfiles(draft?.profiles, d2.profiles),
              sameProfiles(lastStableDraft?.profiles, d2.profiles),
              draft?.id == baseID, pendingStroke == nil else {
            await restore()
            return false
        }

        var d3 = d2
        d3.addSegment(from: SketchUV(u: 0, v: 60), to: SketchUV(u: 30, v: 60), through: nil)
        var d4 = d3
        d4.addSegment(from: SketchUV(u: 0, v: 80), to: SketchUV(u: 30, v: 80), through: nil)
        let revisionBeforeD3 = committed.revision
        let stepsBeforeD3 = await session.historyStats().steps
        draft = d3
        persistStroke(d3)
        await Task.yield()
        guard busy, strokeDrainerRunning, pendingStroke == nil else {
            await restore()
            return false
        }
        draft = d4
        persistStroke(d4)
        guard await waitForIdle(), failure == nil else {
            await restore()
            return false
        }
        let stepsAfterD4 = await session.historyStats().steps
        let storedD4 = committed.sketches.first(where: { $0.id == baseID })
        guard committed.revision == revisionBeforeD3 + 2,
              stepsAfterD4 == stepsBeforeD3 + 2,
              sameProfiles(draft?.profiles, d4.profiles),
              sameProfiles(lastStableDraft?.profiles, d4.profiles),
              storedD4?.profiles.count == d4.profiles.count,
              pendingStroke == nil else {
            await restore()
            return false
        }

        let revisionBeforeExternal = committed.revision
        busy = true
        var d5 = d4
        d5.addSegment(from: SketchUV(u: 0, v: 100), to: SketchUV(u: 30, v: 100), through: nil)
        draft = d5
        persistStroke(d5)
        try? await Task.sleep(nanoseconds: 60_000_000)
        guard strokeDrainerRunning, pendingStroke != nil,
              committed.revision == revisionBeforeExternal else {
            busy = false
            await restore()
            return false
        }
        busy = false
        guard await waitForIdle(), failure == nil,
              committed.revision == revisionBeforeExternal + 1,
              sameProfiles(draft?.profiles, d5.profiles) else {
            await restore()
            return false
        }

        let revisionBeforeFail = committed.revision
        var bad = d5
        bad.name = "   "
        bad.addSegment(from: SketchUV(u: 0, v: 120), to: SketchUV(u: 30, v: 120), through: nil)
        draft = bad
        persistStroke(bad)
        guard await waitForIdle() else {
            await restore()
            return false
        }
        let rolledBack = failure != nil && !busy && !strokeDrainerRunning &&
            pendingStroke == nil && committed.revision == revisionBeforeFail &&
            draft?.id == baseID && sameProfiles(draft?.profiles, d5.profiles) &&
            sameProfiles(lastStableDraft?.profiles, d5.profiles)

        await restore()
        return rolledBack
    }

    // MARK: - Beta state/session integration self-check helpers

    func waitForModelPreview(_ command: ModelEdit, timeout: TimeInterval = 8) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if let task = editor.previews.model { await task.value }
            if edit == command, failure == nil, preview != nil, previewedEdit == command, editor.previews.model == nil {
                return true
            }
            if edit == command, failure != nil, preview == nil, previewedEdit == nil, editor.previews.model == nil {
                return false
            }
            try? await Task.sleep(nanoseconds: 20_000_000)
        }
        return false
    }

    func selfCheckPreviewAndCommit(_ command: ModelEdit) async -> Bool {
        guard !busy, !saving else { return false }
        failure = nil
        modelNumber = nil
        let beforeRevision = committed.revision
        edit = command
        updateModelPreview(command)
        guard await waitForModelPreview(command) else { return false }
        runModel(command)
        guard await waitForIdle() else { return false }
        return committed.revision != beforeRevision && edit == nil && failure == nil
    }

    func calculatorModelSelfCheck() -> Bool {
        let any = SketchPadRule.unrestricted
        var precedence = SketchPadModel()
        for key in ["2", "+", "3", "×", "4"] { _ = precedence.press(key, rule: any) }
        guard precedence.previewValue == 14, precedence.canSubmit(rule: any),
              precedence.press("OK", rule: any) == 14, precedence.entryText == "14" else {
            return false
        }
        var leftAssoc = SketchPadModel()
        for key in ["1", "0", "−", "3", "−", "2"] { _ = leftAssoc.press(key, rule: any) }
        guard leftAssoc.press("OK", rule: any) == 5 else { return false }
        var sign = SketchPadModel(entry: "12")
        _ = sign.press("±", rule: any)
        guard sign.entryText == "-12" else { return false }
        _ = sign.press("⌫", rule: any)
        guard sign.entryText == "-1" else { return false }
        var restore = SketchPadModel()
        for key in ["1", "2", "+"] { _ = restore.press(key, rule: any) }
        _ = restore.press("⌫", rule: any)
        guard restore.entryText == "12", restore.expression.isEmpty else { return false }
        var dividedByZero = SketchPadModel()
        for key in ["1", "2", "÷", "0"] { _ = dividedByZero.press(key, rule: any) }
        guard dividedByZero.localError == AppText.text("Cannot divide by 0"),
              !dividedByZero.canSubmit(rule: any),
              dividedByZero.press("OK", rule: any) == nil else { return false }
        _ = dividedByZero.press("5", rule: any)
        guard let recovered = dividedByZero.previewValue, abs(recovered - 2.4) < 1e-9,
              dividedByZero.canSubmit(rule: any) else { return false }
        var incomplete = SketchPadModel()
        for key in ["1", "+"] { _ = incomplete.press(key, rule: any) }
        guard !incomplete.canSubmit(rule: any),
              incomplete.press("OK", rule: any) == nil,
              incomplete.localError == AppText.text("Enter a complete expression") else { return false }
        var empty = SketchPadModel()
        guard !empty.canSubmit(rule: any), empty.press("OK", rule: any) == nil,
              empty.localError == AppText.text("Enter a complete expression") else { return false }
        guard any.validate(.nan) != nil, any.validate(.infinity) != nil,
              SketchPadRule.positive.validate(0) != nil,
              SketchPadRule.nonZero.validate(0) != nil,
              SketchPadRule.count().validate(2.5) != nil,
              SketchPadRule.count().validate(1) != nil,
              SketchPadRule.count().validate(101) != nil,
              SketchPadRule.count().validate(2) == nil,
              SketchPadRule.count().validate(100) == nil,
              SketchPadModel(entry: "nan").canSubmit(rule: any) == false,
              SketchPadModel(entry: "2.5").canSubmit(rule: .count()) == false else { return false }
        return true
    }

    /// State/session integration checks (not human Pencil acceptance). Runs on
    /// temporary sessions/state and restores original session, state and disk
    /// recovery/project directories before returning so subsequent Bambu/Gmsh
    /// independent readback and crash-resume see the original sample unchanged.
    private func verifyEditorPublication() async throws {
        let store = EditorStore()
        let command = ModelEdit(op: .extrude, amount: 6, data: [0,0,80,50])
        let source = store.origin
        let candidate = try await source.source.apply(command, revision: 0, preview: true)
        store.install(DocumentSession(), state: PlateState())
        let current = store.origin
        do {
            _ = try await store.execute(command, from: source, previewID: candidate.id)
            throw CocoaError(.coderInvalidValue)
        } catch is CancellationError {}
        guard await source.source.currentRevision() == 0, await store.session.currentRevision() == 0 else {
            throw CocoaError(.coderInvalidValue)
        }
        let old = store.previews.begin(.model, in: store.session)
        let delayed = try await store.session.apply(command, revision: 0, preview: true, ticket: old.id)
        let fresh = store.previews.begin(.model, in: store.session)
        let next = try await store.session.apply(command, revision: 0, preview: true, ticket: fresh.id)
        await store.session.discard(ticket: old.id)
        guard !store.previews.accepts(old), store.previews.accepts(fresh), delayed.id != next.id else {
            throw CocoaError(.coderInvalidValue)
        }
        let accepted = try await store.execute(command, from: current, previewID: next.id)
        do {
            _ = try await store.execute(command, from: current, previewID: next.id)
            throw CocoaError(.coderInvalidValue)
        } catch is CancellationError {}
        guard accepted.id == next.id, store.state.id == accepted.id,
              await store.session.historyStats().steps == 1 else { throw CocoaError(.coderInvalidValue) }
    }

    private func verifyExtrusionRoundTrip(_ rectangle: Draft) async throws {
        let store = EditorStore()
        var input = rectangle
        input.id = 0
        let start = try await store.sketch(.put(input), from: store.origin)
        guard let sketch = start.sketches.first else { throw CocoaError(.coderInvalidValue) }
        let cmd = try ExtrusionTool.fromDraft(Draft(snapshot: sketch), operation: .extrude, region: nil, body: 0)
        let preview = try await store.session.apply(cmd, revision: start.revision, preview: true)
        let made = try await store.execute(cmd, from: store.origin, previewID: preview.id)
        guard let feature = made.items.first(where: { $0.operation == .extrude }),
              var update = HistoryTool.feature(feature) else { throw CocoaError(.coderInvalidValue) }
        update.amount = 9
        let old = store.origin
        let ticket = store.previews.begin(.model, in: store.session)
        let shown = try await store.session.apply(update, revision: made.revision, preview: true, ticket: ticket.id)
        let undone = try await store.history(redo: false, from: store.origin)
        let redone = try await store.history(redo: true, from: store.origin)
        guard !store.previews.accepts(ticket) else { throw CocoaError(.coderInvalidValue) }
        do {
            _ = try await store.execute(update, from: old, previewID: shown.id)
            throw CocoaError(.coderInvalidValue)
        } catch is CancellationError {}
        do {
            _ = try await store.execute(update, from: store.origin, previewID: shown.id)
            throw CocoaError(.coderInvalidValue)
        } catch is CancellationError {}
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".rad3d")
        defer { try? FileManager.default.removeItem(at: url) }
        _ = try await store.session.save(to: url, diskRevision: nil)
        let reopened = try await DocumentSession().load(url).0
        guard made.id == preview.id, undone.bodies.isEmpty, undone.canRedo,
              abs(redone.volume - 24000) < 0.05, abs(reopened.volume - redone.volume) < 0.05,
              reopened.items.contains(where: { $0.operation == .extrude }) else {
            throw CocoaError(.coderInvalidValue)
        }
        let changed = try await store.session.apply(update, revision: redone.revision, preview: true)
        let edited = try await store.execute(update, from: store.origin, previewID: changed.id)
        let previous = try await store.history(redo: false, from: store.origin)
        update.amount = 8
        let fork = try await store.session.apply(update, revision: previous.revision, preview: true)
        let branched = try await store.execute(update, from: store.origin, previewID: fork.id)
        guard abs(edited.volume - 36000) < 0.05, previous.canRedo, abs(previous.volume - 24000) < 0.05,
              !branched.canRedo, abs(branched.volume - 32000) < 0.05 else { throw CocoaError(.coderInvalidValue) }
        do {
            _ = try await store.history(redo: true, from: store.origin)
            throw CocoaError(.coderInvalidValue)
        } catch is CancellationError {}
        let branchURL = url.deletingPathExtension().appendingPathExtension("branch.rad3d")
        defer { try? FileManager.default.removeItem(at: branchURL) }
        _ = try await store.session.save(to: branchURL, diskRevision: nil)
        let loaded = try await DocumentSession().load(branchURL).0
        guard store.state.id == branched.id, abs(loaded.volume - 32000) < 0.05,
              loaded.items.contains(where: { $0.feature == feature.feature && $0.amount == 8 }) else {
            throw CocoaError(.coderInvalidValue)
        }
    }

    private func verifyRotationTools(_ rectangle: Draft) async throws {
        let store = EditorStore()
        let sketch = try await store.sketch(.put(rectangle), from: store.origin)
        guard let profile = sketch.sketches.first else { throw CocoaError(.coderInvalidValue) }
        var cmd = try ExtrusionTool.fromDraft(Draft(snapshot: profile), operation: .revolve, region: nil, body: 0)
        guard cmd.amount == 360, previewable(cmd) != nil else { throw CocoaError(.coderInvalidValue) }
        for value in [0.0, 361, -361, Double.nan] {
            cmd.amount = value
            guard previewable(cmd) == nil else { throw CocoaError(.coderInvalidValue) }
        }
        cmd.amount = 180
        let half = try await store.session.apply(cmd, revision: sketch.revision, preview: true)
        let made = try await store.execute(cmd, from: store.origin, previewID: half.id)
        let expected = 80.0 * 50 * 50 * Double.pi / 2
        guard abs(made.volume - expected) < 0.05, let item = made.bodies.first else {
            throw CocoaError(.coderInvalidValue)
        }
        var turn = ModelEdit(op: .rotate, body: item.body, axis: 3, amount: -90)
        guard previewable(turn) == nil else { throw CocoaError(.coderInvalidValue) }
        turn.axis = 2
        let moved = try await store.session.apply(turn, revision: made.revision, preview: true)
        let accepted = try await store.execute(turn, from: store.origin, previewID: moved.id)
        let undone = try await store.history(redo: false, from: store.origin)
        let initial = try await store.history(redo: false, from: store.origin)
        let redone = try await store.history(redo: true, from: store.origin)
        guard let before = made.mesh?.bodyBounds(item.body),
              let after = accepted.mesh?.bodyBounds(item.body),
              let back = undone.mesh?.bodyBounds(item.body),
              let restored = redone.mesh?.bodyBounds(item.body),
              abs(before.center.x - 40) < 0.01,
              abs(after.center.y + 40) < 0.01, abs(after.center.x) < 0.01,
              abs(after.half.y - before.half.x) < 0.01, abs(after.half.x - before.half.y) < 0.01,
              simd_distance(back.center, before.center) < 0.01,
              simd_distance(restored.center, before.center) < 0.01,
              accepted.id == moved.id, abs(accepted.volume - expected) < 0.05,
              abs(undone.volume - expected) < 0.05, initial.bodies.isEmpty,
              abs(redone.volume - expected) < 0.05 else { throw CocoaError(.coderInvalidValue) }
    }

    func verifyBetaPreviewAndHistory() async throws -> String {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.BetaPreview", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        guard calculatorModelSelfCheck() else { throw fail("calculator model precedence/sign/backspace/invalid-input regression") }
        let fm = FileManager.default
        let savedSession = session
        let savedCommitted = committed
        let savedDraft = draft
        let savedStable = lastStableDraft
        let savedSelection = selection
        let savedFile = file
        let savedDiskRevision = diskRevision
        let savedBaselineState = savedBaseline
        let savedCamera = camera
        let savedRecoveryRevision = recoveryRevision
        let savedRecoveryFailed = recoveryFailed
        let savedLastSaveFailed = lastSaveFailed
        let savedMessage = message
        let savedFailure = failure
        let recDir = try await savedSession.recoveryDirectoryURL()
        let projDir = try await savedSession.projectDirectoryURL()
        let priorRecPaths = Set(((try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil)) ?? []).map(\.path))
        let priorProjPaths = Set(((try? fm.contentsOfDirectory(at: projDir, includingPropertiesForKeys: nil)) ?? []).map(\.path))

        func cleanNewDiskFiles() {
            if let entries = try? fm.contentsOfDirectory(at: recDir, includingPropertiesForKeys: nil) {
                for entry in entries where !priorRecPaths.contains(entry.path) {
                    guard entry.lastPathComponent.hasSuffix(".rad3d") || entry.lastPathComponent.hasSuffix(".rad3d.bak") ||
                          entry.lastPathComponent.hasSuffix(".lock") else { continue }
                    if let values = try? entry.resourceValues(forKeys: [.isDirectoryKey]), values.isDirectory == true { continue }
                    try? fm.removeItem(at: entry)
                }
            }
            if let entries = try? fm.contentsOfDirectory(at: projDir, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles]) {
                for entry in entries where !priorProjPaths.contains(entry.path) {
                    guard entry.pathExtension == "rad3d", !entry.hasDirectoryPath else { continue }
                    try? fm.removeItem(at: entry)
                    try? fm.removeItem(at: URL(fileURLWithPath: entry.path + ".bak"))
                    try? fm.removeItem(at: URL(fileURLWithPath: entry.path + ".lock"))
                }
            }
        }

        func restore() async {
            editor.previews.model?.cancel()
            editor.previews.model = nil
            editor.previews.pair?.cancel()
            editor.previews.pair = nil
            editor.previews.drag?.cancel()
            editor.previews.drag = nil
            let active = session
            await active.discard()
            pendingStroke = nil
            busy = false
            saving = false
            strokeDrainerRunning = false
            resetTransientEditingState()
            session = savedSession
            await savedSession.discard()
            committed = savedCommitted
            draft = savedDraft
            lastStableDraft = savedStable
            selection = savedSelection
            file = savedFile
            diskRevision = savedDiskRevision
            savedBaseline = savedBaselineState
            camera = savedCamera
            recoveryRevision = savedRecoveryRevision
            recoveryFailed = savedRecoveryFailed
            lastSaveFailed = savedLastSaveFailed
            message = savedMessage
            failure = savedFailure
            cleanNewDiskFiles()
        }
        defer { cleanNewDiskFiles() }

        do {
            // A. Save status machine, manual save failure retention, recovery retry, undo-clean dirty.
            session = DocumentSession()
            committed = PlateState()
            file = nil; diskRevision = nil; savedBaseline = nil
            recoveryRevision = nil; recoveryFailed = false; lastSaveFailed = false
            edit = nil; preview = nil; previewedEdit = nil; draft = nil; lastStableDraft = nil
            pendingStroke = nil; failure = nil; message = ""; saving = false; busy = false
            guard !dirty, saveStatus.isEmpty else { throw fail("blank status not clean") }
            let box0 = try await session.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            committed = box0
            guard dirty, saveStatus == FileText.unsaved.text else { throw fail("unsaved status after first commit") }
            await checkpoint(force: true)
            guard !recoveryFailed, recoveryRevision == committed.revision, saveStatus == FileText.autoSaved.text else {
                throw fail("auto-saved status missing")
            }
            saving = true
            let savingLabel = saveStatus
            saving = false
            guard savingLabel == FileText.saving.text else { throw fail("saving status label") }
            await session.failNextCheckpoint()
            await checkpoint(force: true)
            guard recoveryFailed, saveStatus == FileText.autoFailed.text else { throw fail("checkpoint failure state") }
            retryCheckpoint()
            for _ in 0..<100 where recoveryFailed {
                try await Task.sleep(nanoseconds: 30_000_000)
            }
            guard !recoveryFailed, saveStatus == FileText.autoSaved.text else { throw fail("checkpoint retry UI did not recover") }

            save("beta-UI保存-\(UUID().uuidString.prefix(8))", updating: false)
            guard await waitForIdle(), failure == nil, let savedURL = file, !dirty, saveStatus == FileText.saved.text else {
                throw fail("manual save did not reach saved status: \(failure ?? "none")")
            }
            guard let extFeature = committed.items.first(where: { $0.operation == .extrude })?.feature else {
                throw fail("feature for update missing")
            }
            let modified = try await session.apply(ModelEdit(op: .update, face: extFeature, amount: 9), revision: committed.revision)
            committed = modified
            guard dirty, saveStatus != FileText.saved.text else { throw fail("post-save edit not dirty") }
            let undone = try await session.apply(ModelEdit(op: .undo), revision: modified.revision)
            committed = undone
            guard committed.revision != (diskRevision ?? 0), !dirty, saveStatus == FileText.saved.text else {
                throw fail("undo back to saved geometry still reported dirty")
            }
            // Real C++ stale-revision write failure: file, baseline and status must not be faked.
            let correctDiskRevision = diskRevision
            let baselineBeforeFail = savedBaseline
            diskRevision = (correctDiskRevision ?? committed.revision) &+ 99
            save(title, updating: true)
            guard await waitForIdle(), failure != nil, file == savedURL, saveStatus != FileText.saved.text,
                  savedBaseline?.volume == baselineBeforeFail?.volume,
                  savedBaseline?.sketches == baselineBeforeFail?.sketches else {
                throw fail("failed manual save overwrote file/status")
            }
            let (onDiskAfterFail, _) = try await DocumentSession().load(savedURL)
            guard abs(onDiskAfterFail.volume - committed.volume) < 1e-5 else {
                throw fail("failed manual save altered on-disk file")
            }
            diskRevision = correctDiskRevision
            failure = nil
            lastSaveFailed = false
            guard !dirty, saveStatus == FileText.saved.text else { throw fail("restore clean diskRevision failed") }

            try await verifyEditorPublication()

            // B. 50 rapid parameter changes settle on last input; cancel writes nothing.
            session = DocumentSession()
            committed = try await session.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            file = nil; savedBaseline = nil; draft = nil; lastStableDraft = nil
            edit = nil; preview = nil; previewedEdit = nil; failure = nil
            guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("top face missing")
            }
            let baseCmd = ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 1)
            // A same-target Pencil drag must keep the last visible mesh while
            // sampling the newest amount after the one in-flight kernel job.
            // Clearing the preview or cancelling that job on every frame is the
            // flicker / not-following-hand regression this guard covers.
            var seedCmd = baseCmd
            seedCmd.amount = 0.5
            edit = seedCmd
            updateModelPreview(seedCmd)
            guard await waitForModelPreview(seedCmd), preview != nil,
                  previewedEdit == seedCmd else { throw fail("seed drag preview missing") }
            let originalID = committed.id
            releaseModelPreviews()
            guard preview == nil, editor.previews.model == nil, committed.id == originalID,
                  !modelConfirmEnabled(seedCmd) else { throw fail("memory warning retained preview") }
            updateModelPreview(seedCmd)
            guard await waitForModelPreview(seedCmd) else { throw fail("memory warning retry") }
            let seedPreviewID = preview?.id
            var inFlightCmd = seedCmd
            inFlightCmd.amount = 0.75
            edit = inFlightCmd
            updateModelPreview(inFlightCmd)
            let dragGeneration = editor.previews.generation
            guard editor.previews.model != nil, preview?.id == seedPreviewID,
                  previewedEdit == seedCmd else {
                throw fail("same-target drag cleared the visible preview")
            }
            var newerCmd = inFlightCmd
            newerCmd.amount = 1.0
            edit = newerCmd
            updateModelPreview(newerCmd)
            guard editor.previews.model != nil, editor.previews.generation == dragGeneration,
                  preview?.id == seedPreviewID, previewedEdit == seedCmd else {
                throw fail("same-target drag restarted the in-flight preview job")
            }
            for i in 1...50 {
                var c = baseCmd
                c.amount = Double(i) * 0.5
                edit = c
                updateModelPreview(c)
            }
            guard let lastCmd = edit else { throw fail("last rapid command missing") }
            let ref = DocumentSession()
            let refBase = try await ref.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: 0)
            let expectedLast = try await ref.apply(lastCmd, revision: refBase.revision, preview: true)
            guard await waitForModelPreview(lastCmd), let p50 = preview,
                  abs(p50.volume - expectedLast.volume) < 1e-3 else {
                throw fail("50 rapid previews settled on stale value: \(preview?.volume ?? -1) vs \(expectedLast.volume)")
            }
            let stepsBeforeCancel = await session.historyStats().steps
            let volumeBeforeCancel = committed.volume
            let revisionBeforeCancel = committed.revision
            cancelEditCommand()
            let stepsAfterCancel = await session.historyStats().steps
            guard preview == nil, previewedEdit == nil, edit == nil,
                  committed.revision == revisionBeforeCancel, abs(committed.volume - volumeBeforeCancel) < 1e-9,
                  stepsAfterCancel == stepsBeforeCancel else {
                throw fail("cancel after rapid preview altered formal state")
            }

            // C. In-flight cancel and tool switch cannot resurrect old previews.
            edit = baseCmd
            updateModelPreview(baseCmd)
            let stale1 = editor.previews.model
            releaseModelPreviews()
            cancelEditCommand()
            if let stale1 { _ = await stale1.value }
            try await Task.sleep(nanoseconds: 250_000_000)
            guard preview == nil, previewedEdit == nil, committed.revision == revisionBeforeCancel else {
                throw fail("cancelled preview resurrected")
            }
            edit = baseCmd
            updateModelPreview(baseCmd)
            let stale2 = editor.previews.model
            begin(.rotate)
            guard let rotateCmd = edit, rotateCmd.op == .rotate else { throw fail("tool switch to rotate failed") }
            updateModelPreview(rotateCmd)
            if let stale2 { _ = await stale2.value }
            guard await waitForModelPreview(rotateCmd), previewedEdit?.op == .rotate,
                  abs(committed.volume - volumeBeforeCancel) < 1e-6 else {
                throw fail("old preview overwrote tool switch preview")
            }
            cancelEditCommand()
            guard preview == nil, previewedEdit == nil, edit == nil else { throw fail("rotate cancel left preview") }

            // D. Invalid preview confirm guard; .through at zero; valid commit +1 undo.
            guard let mesh = committed.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"] else {
                throw fail("box mesh buffers missing")
            }
            var verticalEdges = Set<UInt32>()
            for i in 0..<(refs.count / 8) {
                func coord(_ j: Int) -> Float { lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 24 + j * 4, as: Float.self) } }
                if abs(coord(2) - coord(5)) > 5.99 {
                    verticalEdges.insert(refs.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self) })
                }
            }
            guard verticalEdges.count >= 4 else { throw fail("vertical edges missing") }
            let badFillet = ModelEdit(op: .fillet, body: Int32(top.body), amount: 100,
                                      data: verticalEdges.sorted().map { Double($0) })
            edit = badFillet
            updateModelPreview(badFillet)
            _ = await waitForModelPreview(badFillet)
            let badSteps = await session.historyStats().steps
            runModel(badFillet)
            let badStepsAfterRun = await session.historyStats().steps
            guard preview == nil, previewedEdit == nil, failure != nil, edit == badFillet,
                  !modelConfirmEnabled(badFillet), !busy,
                  badStepsAfterRun == badSteps,
                  abs(committed.volume - volumeBeforeCancel) < 1e-5 else {
                throw fail("invalid preview was confirmable or committed")
            }
            cancelEditCommand()
            guard edit == nil else { throw fail("cancel after invalid preview failed") }
            let goodPush = ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 2)
            edit = goodPush
            updateModelPreview(goodPush)
            guard await waitForModelPreview(goodPush), modelConfirmEnabled(goodPush) else {
                throw fail("valid push preview after failure not confirmable")
            }
            let beforeGoodSteps = await session.historyStats().steps
            runModel(goodPush)
            let goodIdle = await waitForIdle()
            let afterGoodSteps = await session.historyStats().steps
            guard goodIdle, failure == nil, afterGoodSteps == beforeGoodSteps + 1,
                  abs(committed.volume - (volumeBeforeCancel + 40 * 30 * 2)) < 1e-3 else {
                throw fail("valid push did not commit with exactly one undo")
            }

            let volumeBeforeThrough = committed.volume
            let boxHeight = volumeBeforeThrough / (40.0 * 30.0)
            guard boxHeight > 1 else { throw fail("unexpected box height before through") }
            var circle = Draft()
            circle.name = "贯穿零距离验证"
            circle.plane = SketchPlane(origin: [0, 0, boxHeight], normal: [0, 0, 1], right: [1, 0, 0])
            circle.addCircle(center: SketchUV(u: 12, v: 10), radius: 3)
            let circleState = try await session.applySketch(.put(circle))
            guard let circleSnap = circleState.sketches.first(where: { $0.name == circle.name }) else {
                throw fail("through circle sketch missing")
            }
            committed = circleState
            let stepsBeforeThrough = await session.historyStats().steps
            let throughZero = ModelEdit(op: .through, body: Int32(top.body), sketchId: circleSnap.id, contour: 0, amount: 0)
            regionSketch = circleSnap
            regionProfile = 0
            edit = throughZero
            updateModelPreview(throughZero)
            guard await waitForModelPreview(throughZero), modelConfirmEnabled(throughZero), throughZero.amount == 0 else {
                throw fail("through amount=0 preview/confirm blocked: \(failure ?? "none")")
            }
            runModel(throughZero)
            let throughIdle = await waitForIdle()
            let afterThroughSteps = await session.historyStats().steps
            guard throughIdle, failure == nil,
                  abs(committed.volume - (volumeBeforeThrough - 9 * Double.pi * boxHeight)) < 1e-3,
                  afterThroughSteps == stepsBeforeThrough + 1 else {
                throw fail("through amount=0 commit volume/history wrong: \(committed.volume)")
            }

            // E. Calculator stays open on amount preview changes, closes on target change.
            guard modelEditTargetKey(baseCmd) != nil else { throw fail("target key nil") }
            var amountChanged = baseCmd
            amountChanged.amount = 4.5
            guard modelEditTargetKey(baseCmd) == modelEditTargetKey(amountChanged) else { throw fail("amount changed target key") }
            var bodyChanged = baseCmd
            bodyChanged.body += 1
            guard modelEditTargetKey(baseCmd) != modelEditTargetKey(bodyChanged) else { throw fail("body did not change target key") }
            edit = baseCmd
            updateModelPreview(baseCmd)
            guard await waitForModelPreview(baseCmd) else { throw fail("base push preview for pad failed") }
            modelBuffer = "2"
            modelNumber = ModelNumber(title: "距离", unit: "mm", key: \.amount)
            try await Task.sleep(nanoseconds: 80_000_000)
            guard modelNumber != nil else { throw fail("modelNumber closed immediately on open") }
            edit?.amount = 2.5
            updateModelPreview(edit)
            try await Task.sleep(nanoseconds: 120_000_000)
            guard modelNumber != nil else { throw fail("modelNumber closed on parameter preview change") }
            edit?.axis = 1
            try await Task.sleep(nanoseconds: 100_000_000)
            guard modelNumber == nil else { throw fail("modelNumber did not close on target change") }
            cancelEditCommand()

            // F. Independent session: redo branch invalidation and 30 mixed undo/redo.
            let h = DocumentSession()
            let hBase = try await h.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 20, 20]), revision: 0)
            guard let hFeature = hBase.items.first(where: { $0.operation == .extrude })?.feature else { throw fail("h feature") }
            let hA = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 8), revision: hBase.revision)
            let hB = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 10), revision: hA.revision)
            let hUndo = try await h.apply(ModelEdit(op: .undo), revision: hB.revision)
            let canRedoBranch = await h.canRedoNow()
            guard abs(hUndo.volume - hA.volume) < 1e-5, canRedoBranch else { throw fail("branch undo did not enable redo") }
            let hC = try await h.apply(ModelEdit(op: .update, face: hFeature, amount: 12), revision: hUndo.revision)
            let canRedoAfterC = await h.canRedoNow()
            guard !canRedoAfterC else { throw fail("new edit after undo kept redo branch") }
            do { _ = try await h.apply(ModelEdit(op: .redo), revision: hC.revision) } catch { }
            let canRedoAfterAttempt = await h.canRedoNow()
            let volumeAfterRedoAttempt = try await h.currentVolume()
            guard !canRedoAfterAttempt, abs(volumeAfterRedoAttempt - hC.volume) < 1e-6 else {
                throw fail("redo after branch cleared changed C geometry")
            }

            let m = DocumentSession()
            let mStartSteps = await m.historyStats().steps
            var volumes: [Double] = [0]
            var mLast = PlateState()
            var feature1ID: Int32 = 0
            var mRev: UInt64 = 0
            for k in 1...30 {
                let next: PlateState
                if k == 1 {
                    var d = Draft(); d.name = "混合圆1"; d.addCircle(center: SketchUV(u: 50, v: 0), radius: 8)
                    next = try await m.applySketch(.put(d), baseRevision: mRev)
                    feature1ID = next.sketches.first(where: { $0.name == "混合圆1" })?.id ?? 0
                } else if k == 2 {
                    next = try await m.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 40, 30]), revision: mRev)
                } else if k == 3 {
                    var d = Draft(); d.name = "混合圆2"; d.addCircle(center: SketchUV(u: 80, v: 0), radius: 4)
                    next = try await m.applySketch(.put(d), baseRevision: mRev)
                } else if k % 2 == 0 {
                    guard let topM = mLast.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                        throw fail("mixed pushPull top missing at k=\(k)")
                    }
                    next = try await m.apply(ModelEdit(op: .pushPull, body: Int32(topM.body), face: Int32(topM.element), amount: 0.25), revision: mRev)
                } else {
                    next = try await m.applySketch(.dimension(feature1ID, contour: 0, edge: 0, value: 6.0 + Double(k) * 0.2), baseRevision: mRev)
                }
                mRev = next.revision
                mLast = next
                volumes.append(next.volume)
                let stepsNow = await m.historyStats().steps
                guard stepsNow == mStartSteps + k, feature1ID != 0 || k == 1 else {
                    throw fail("mixed commit \(k) history steps mismatch: \(stepsNow)")
                }
            }
            guard volumes.count == 31 else { throw fail("mixed volume log count") }
            var cursor = mLast
            // historySteps() is past.size()+future.size(), so total stack depth
            // stays mStartSteps+30 across undo/redo; verify undo/redo availability flags.
            for step in 1...30 {
                cursor = try await m.apply(ModelEdit(op: .undo), revision: cursor.revision)
                let expectedV = volumes[30 - step]
                let stepsNow = await m.historyStats().steps
                let canU = await m.canUndoNow(), canR = await m.canRedoNow()
                guard abs(cursor.volume - expectedV) < 0.01, stepsNow == mStartSteps + 30,
                      canR, canU == (step < 30) else {
                    throw fail("mixed undo \(step) mismatch: \(cursor.volume) vs \(expectedV), steps \(stepsNow), canU=\(canU), canR=\(canR)")
                }
            }
            for step in 1...30 {
                cursor = try await m.apply(ModelEdit(op: .redo), revision: cursor.revision)
                let stepsNow = await m.historyStats().steps
                let canU = await m.canUndoNow(), canR = await m.canRedoNow()
                guard stepsNow == mStartSteps + 30, canU, canR == (step < 30) else {
                    throw fail("mixed redo \(step) stack/canUndo mismatch: steps \(stepsNow), canU=\(canU), canR=\(canR)")
                }
                let expectedV = volumes[step]
                guard abs(cursor.volume - expectedV) < 0.01 else {
                    throw fail("mixed redo \(step) mismatch: \(cursor.volume) vs \(expectedV)")
                }
            }
            guard abs(cursor.volume - volumes[30]) < 0.01 else { throw fail("final redo volume mismatch") }

            // G. Preview is never written to manual save or recovery; lifecycle notifications do not commit.
            let ps = DocumentSession()
            let psBase = try await ps.apply(ModelEdit(op: .extrude, amount: 6, data: [0, 0, 25, 20]), revision: 0)
            guard let psTop = psBase.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else { throw fail("ps top") }
            let psPreviewCmd = ModelEdit(op: .pushPull, body: Int32(psTop.body), face: Int32(psTop.element), amount: 5)
            let psPreviewState = try await ps.apply(psPreviewCmd, revision: psBase.revision, preview: true)
            guard psPreviewState.volume > psBase.volume + 100 else { throw fail("ps preview not larger") }
            let psSaveFile = projDir.appendingPathComponent("beta-preview-not-saved-\(UUID().uuidString.prefix(8)).rad3d")
            _ = try await ps.save(to: psSaveFile, diskRevision: nil)
            let (psReopened, _) = try await DocumentSession().load(psSaveFile)
            guard abs(psReopened.volume - psBase.volume) < 1e-5 else { throw fail("preview leaked into manual save") }
            let psSnaps = try await ps.checkpoint("beta-preview-not-recovery", force: true)
            guard let psSnap = psSnaps.first else { throw fail("ps checkpoint missing") }
            let (psRecovered, _) = try await DocumentSession().load(psSnap)
            guard abs(psRecovered.volume - psBase.volume) < 1e-5 else { throw fail("preview leaked into recovery snapshot") }
            session = ps
            committed = psBase
            edit = psPreviewCmd
            updateModelPreview(psPreviewCmd)
            guard await waitForModelPreview(psPreviewCmd) else { throw fail("UI preview for lifecycle check missing") }
            let oldPreviewID = preview?.id
            file = nil
            recoveringProject = false
            save(psSaveFile.deletingPathExtension().lastPathComponent, updating: false)
            guard await waitForIdle(), failure == FileText.duplicateName.text, preview?.id == oldPreviewID else {
                throw fail("failed save discarded preview")
            }
            save("preview-refresh-" + UUID().uuidString, updating: false)
            guard await waitForIdle(), failure == nil, await waitForModelPreview(psPreviewCmd),
                  preview?.id != oldPreviewID, committed.id == psBase.id else {
                throw fail("saved model preview not refreshed")
            }
            let psSteps = await ps.historyStats().steps
            NotificationCenter.default.post(name: UIApplication.didEnterBackgroundNotification, object: nil)
            NotificationCenter.default.post(name: UIApplication.willEnterForegroundNotification, object: nil)
            try await Task.sleep(nanoseconds: 80_000_000)
            let psVolumeAfterLifecycle = try await ps.currentVolume()
            let psStepsAfterLifecycle = await ps.historyStats().steps
            guard edit != nil, preview != nil, committed.revision == psBase.revision,
                  abs(psVolumeAfterLifecycle - psBase.volume) < 1e-6,
                  psStepsAfterLifecycle == psSteps else {
                throw fail("background/foreground committed preview")
            }
            cancelEditCommand()

            // H. Loading another project clears every transient residual and undo stack.
            let targetSaver = DocumentSession()
            let targetBuilt = try await targetSaver.apply(ModelEdit(op: .extrude, amount: 4, data: [0, 0, 12, 10]), revision: 0)
            let targetURL = projDir.appendingPathComponent("beta-switch-target-\(UUID().uuidString.prefix(8)).rad3d")
            _ = try await targetSaver.save(to: targetURL, diskRevision: nil)
            pairTool = .loft
            pairPicks = [ProfilePairPick(sketchID: 1, profile: 0, anchor: .zero)]
            pairPreview = PlateState(volume: 999)
            selection.kind = .face
            selection.multiple = true
            selection.ids = [PickID(1, 2)]
            pendingEdgeTool = .fillet
            selectedRegion = 0
            edit = psPreviewCmd
            preview = PlateState(volume: 123)
            modelNumber = ModelNumber(title: "测试", unit: "mm", key: \.amount)
            dimensionPrompt = true
            try await loadProject(targetURL)
            let loadedCanUndo = await session.canUndoNow()
            let loadedSteps = await session.historyStats().steps
            guard edit == nil, preview == nil, previewedEdit == nil, pairPreview == nil, pairTool == nil,
                  pairPicks.isEmpty, selection.ids.isEmpty, !selection.multiple, pendingEdgeTool == nil,
                  regionSketch == nil, selectedRegion == nil, modelNumber == nil, !dimensionPrompt,
                  draft == nil, sameFilePath(file, targetURL), committed.bodies.count == 1,
                  abs(committed.volume - targetBuilt.volume) < 1e-5,
                  !dirty, saveStatus == FileText.saved.text,
                  !loadedCanUndo, loadedSteps == 0 else {
                throw fail("loadProject left transient residual or undo history")
            }

            // One confirmation covers all selected projects, including the active edit.
            let siblings = (0..<2).map { projDir.appendingPathComponent("batch-\($0)-\(UUID()).rad3d") }
            for url in siblings { try fm.copyItem(at: targetURL, to: url) }
            let batch = [siblings[0], targetURL, siblings[1]]
            edit = psPreviewCmd
            beginTrashProjects(batch)
            guard trashNeedsDiscard, projectTrashTargets == batch else { throw fail("batch discard warning") }
            commitTrashProject(discardCurrent: false)
            guard edit != nil, batch.allSatisfy({ fm.fileExists(atPath: $0.path) }) else {
                throw fail("batch without discard consent changed projects")
            }
            beginTrashProjects(batch)
            commitTrashProject(discardCurrent: true)
            guard await waitForIdle(), failure == nil, file == nil, empty, edit == nil,
                  batch.allSatisfy({ !fm.fileExists(atPath: $0.path) }) else { throw fail("batch trash") }
            let names = Set(batch.map(\.lastPathComponent))
            let moved = trashedProjects.filter { names.contains($0.lastPathComponent) }
            guard moved.count == 3 else { throw fail("batch trash list") }
            restoreProjects(moved)
            guard await waitForIdle(), failure == nil, batch.allSatisfy({ fm.fileExists(atPath: $0.path) })
                else { throw fail("batch restore") }
            let missing = projDir.appendingPathComponent("missing-\(UUID()).rad3d")
            beginTrashProjects([siblings[0], missing, siblings[1]])
            commitTrashProject(discardCurrent: false)
            guard await waitForIdle(), failure?.contains(missing.lastPathComponent) == true,
                  siblings.allSatisfy({ !fm.fileExists(atPath: $0.path) }) else { throw fail("partial batch") }
            restoreProjects(trashedProjects.filter { names.contains($0.lastPathComponent) })
            guard await waitForIdle(), failure == nil, siblings.allSatisfy({ fm.fileExists(atPath: $0.path) })
                else { throw fail("partial batch recovery") }
            try await loadProject(targetURL)

            // I. Camera yaw/tilt stable across exitSketch/region extrusion; blank keeps sketch & history.
            var sk = Draft()
            sk.name = "相机与空白验证"
            let corners = [SketchUV(u: 0, v: 0), SketchUV(u: 25, v: 0), SketchUV(u: 25, v: 18), SketchUV(u: 0, v: 18), SketchUV(u: 0, v: 0)]
            for (a, b) in zip(corners, corners.dropFirst()) { sk.addSegment(from: a, to: b, through: nil) }
            let skState = try await session.applySketch(.put(sk))
            committed = skState
            guard let skSnap = skState.sketches.first(where: { $0.name == sk.name }) else { throw fail("camera sketch missing") }
            draft = Draft(snapshot: skSnap)
            lastStableDraft = draft
            camera.yaw = 0.42; camera.tilt = -0.77
            let yaw0 = camera.yaw, tilt0 = camera.tilt
            exitSketch()
            guard draft == nil, camera.yaw == yaw0, camera.tilt == tilt0 else { throw fail("exitSketch reset camera or missed draft exit") }
            draft = Draft(snapshot: skSnap)
            draft?.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            lastStableDraft = draft
            selection.multiple = true
            selection.ids = [PickID(3, 4)]
            let blankRev = committed.revision
            let blankSteps = await session.historyStats().steps
            clearCanvasSelectionState()
            clearSketchBlankSelection()
            let blankStepsAfter = await session.historyStats().steps
            guard draft != nil, draft?.picks.isEmpty == true, selection.ids.isEmpty, !selection.multiple,
                  committed.revision == blankRev, blankStepsAfter == blankSteps else {
                throw fail("blank clear exited sketch or wrote history")
            }
            exitSketch()
            regionSketch = skSnap
            regionSketchID = skSnap.id
            regionProfile = 0
            beginRegion(.extrude, sketch: skSnap)
            changeDistance(4)
            let regionPreviewCmd = edit ?? ModelEdit(op: .extrude)
            guard await waitForModelPreview(regionPreviewCmd), camera.yaw == yaw0, camera.tilt == tilt0 else {
                throw fail("region extrusion preview changed camera direction: \(failure ?? "none")")
            }
            cancelEditCommand()

            // J. Cross-body / empty fillet guards and real constraint removal/undo/failure paths.
            draft = nil; lastStableDraft = nil
            pendingEdgeTool = .fillet
            selection.kind = .edge
            selection.ids = [PickID(1, 10), PickID(2, 11)]
            let guardSteps = await session.historyStats().steps
            let guardVolume = committed.volume
            begin(.fillet)
            let guardStepsAfter = await session.historyStats().steps
            guard edit == nil, failure != nil, pendingEdgeTool == .fillet,
                  committed.volume == guardVolume, guardStepsAfter == guardSteps else {
                throw fail("cross-body fillet was not refused atomically")
            }
            selection.ids = []
            begin(.chamfer)
            guard edit == nil, failure != nil, pendingEdgeTool == .fillet else { throw fail("empty edge chamfer enabled") }
            pendingEdgeTool = nil
            failure = nil
            clearSelectionAndResidualModes(clearEdgeTool: true)

            let cs = DocumentSession()
            var rect = Draft()
            rect.name = "约束删除集成"
            let rp = [SketchUV(u: 0, v: 0), SketchUV(u: 40, v: 0), SketchUV(u: 40, v: 20), SketchUV(u: 0, v: 20), SketchUV(u: 0, v: 0)]
            for (a, b) in zip(rp, rp.dropFirst()) { rect.addSegment(from: a, to: b, through: nil) }
            let rectPut = try await cs.applySketch(.put(rect))
            guard let rectSnap0 = rectPut.sketches.first else { throw fail("constraint rect missing") }
            let withC = try await cs.applySketch(
                .addConstraint(rectSnap0.id, SketchConstraint(id: 0, kind: .length, contour: 0, edge: 0, value: 40)),
                baseRevision: rectPut.revision)
            guard let withCSnap = withC.sketches.first(where: { $0.id == rectSnap0.id }),
                  let cid = withCSnap.constraints.first(where: { $0.kind == .length })?.id else {
                throw fail("length constraint missing")
            }
            session = cs
            committed = withC
            draft = Draft(snapshot: withCSnap)
            lastStableDraft = draft
            showConstraintList = true
            failure = nil
            let cStepsBefore = await cs.historyStats().steps
            let cIdsBefore = Set(withCSnap.constraints.map(\.id))
            removeConstraint(SketchConstraint(id: cid, kind: .length, contour: 0, edge: 0, value: 40))
            let removeIdle = await waitForIdle()
            let cStepsAfterRemove = await cs.historyStats().steps
            guard removeIdle, failure == nil, showConstraintList,
                  draft?.constraints.contains(where: { $0.id == cid }) == false,
                  cStepsAfterRemove == cStepsBefore + 1 else {
                throw fail("removeConstraint did not remove once or closed panel: \(failure ?? "none")")
            }
            undoSketch()
            guard await waitForIdle(), failure == nil,
                  draft?.constraints.contains(where: { $0.id == cid }) == true else {
                throw fail("undo did not restore removed constraint")
            }
            let cStepsAfterUndo = await cs.historyStats().steps
            let badConstraint = SketchConstraint(id: 999_999, kind: .length, contour: 0, edge: 0, value: 40)
            removeConstraint(badConstraint)
            let badRemoveIdle = await waitForIdle()
            let cStepsAfterBad = await cs.historyStats().steps
            guard badRemoveIdle, failure != nil,
                  Set(draft?.constraints.map(\.id) ?? []) == cIdsBefore,
                  cStepsAfterBad == cStepsAfterUndo else {
                throw fail("failed constraint removal altered sketch or hid failure")
            }
            failure = nil
            var conflictProbe = draft ?? Draft()
            conflictProbe.overConstrained = true
            conflictProbe.analysisFailed = false
            conflictProbe.violated = [Int(cid)]
            let conflictSummary = constraintConflictSummary(conflictProbe)
            guard conflictSummary.contains(AppText.text("Constraints").lowercased()), conflictSummary.contains("#\(cid)"),
                  constraintViolationIDs(conflictProbe).contains(cid) else {
                throw fail("conflict summary or localization missing core violated id")
            }
            conflictProbe.overConstrained = false
            conflictProbe.analysisFailed = true
            let allIDs = conflictProbe.constraints.map { "#\($0.id)" }.joined(separator: ", ")
            let analysisText = AppText.format("Constraint analysis failed. The core could not finish solving constraints. Current constraints: %@. Remove recently added constraints one by one to recover.", allIDs)
            guard constraintConflictSummary(conflictProbe) == analysisText else { throw fail("analysis failure summary empty") }

            // Rail short titles (all <=2 Han characters, non-empty).
            let railTitles = ["线弧","样条","点","矩形","圆","椭圆","多角","槽","投影","修剪","偏移","延伸","圆角",
                              "平移","旋转","镜像","阵列","构造","普通","对象","删除","撤销","重做","继续","完成","退出",
                              "平面","标注","拉伸","成型","取消","放样","扫掠","分割","缩放","对齐","草图","推拉","抽壳",
                              "变换","布尔","吸附","网格","视图","显示","适配","约束","添加","更多","线阵","环阵"]
            let chineseTitles = (Bundle.main.preferredLocalizations.first ?? "").hasPrefix("zh")
            guard railTitles.allSatisfy({ !$0.isEmpty && $0.count <= 2 }),
                  ProfileTool.allCases.allSatisfy({ let t = profileRailTitle($0); return !t.isEmpty && (!chineseTitles || t.count <= 2) }),
                  !versionDisplay.isEmpty, versionDisplay.hasPrefix("Rad3D Beta ") else {
                throw fail("rail short title or version display contract failed")
            }
        } catch {
            await restore()
            throw error
        }
        await restore()
        // Verify the original C recovery snapshot is still first and loadable.
        let afterRecoveries = try await savedSession.snapshots()
        guard let first = afterRecoveries.first else { throw fail("original recovery missing after restore") }
        let (checkOriginal, _) = try await DocumentSession().load(first)
        let expectedOriginal = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi) * 7 / 6
        guard abs(checkOriginal.volume - expectedOriginal) < 0.05 else {
            throw fail("original C recovery changed: \(checkOriginal.volume)")
        }

        return "betaPreview50=1 editorPublication=1 memoryRetry=1 saveRefresh=1 ticketRetry=1 previewCancel=1 toolSwitchPreview=1 confirmGuard=1 throughZero=1 modelPadStaysOpen=1 calculatorModel=1 redoBranch=1 undo30Mixed=1 previewNotSaved=1 backgroundSafe=1 switchClean=1 undoStackReset=1 cameraStable=1 blankKeepsSketch=1 edgeGuard=1 cutStaysCut=1 saveStatusMachine=1 manualSaveFailKeep=1 undoCleanDirty=1 recoveryRetryUI=1 constraintRemove=1 constraintFailureKeep=1 constraintNote=1 titlesShort=1 versionText=1"
    }

    /// T4 delivery guard: a referenced-sketch edit that has not been rebuilt
    /// must never be published as the current STEP/STL result. Exercises the
    /// shared C ABI through the iOS bridge and the ContentView export entry,
    /// then rebuilds through a feature parameter update and verifies readback.
    func pendingRebuildSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.PendingRebuild", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        let fm = FileManager.default
        let temp = fm.temporaryDirectory.appendingPathComponent("pending-rebuild-" + run.uuidString)
        let report = fm.temporaryDirectory.appendingPathComponent("pending-rebuild-" + run.uuidString + ".txt")
        let recoveryDir = try? ProjectStorage.recoveryDirectory()
        let priorRecovery = Set(recoveryDir.flatMap { try? fm.contentsOfDirectory(atPath: $0.path) } ?? [])
        defer {
            try? fm.removeItem(at: temp)
            if let recoveryDir {
                for name in ((try? fm.contentsOfDirectory(atPath: recoveryDir.path)) ?? [])
                    where !priorRecovery.contains(name) {
                    try? fm.removeItem(at: recoveryDir.appendingPathComponent(name))
                }
            }
            exporting = nil
            resetTransientEditingState()
        }
        do {
            try fm.createDirectory(at: temp, withIntermediateDirectories: true)
            let coreDir = temp.appendingPathComponent("core")
            try fm.createDirectory(at: coreDir, withIntermediateDirectories: true)
            let stepTarget = coreDir.appendingPathComponent("target.step")
            let stlTarget = coreDir.appendingPathComponent("target.stl")
            let freshStep = coreDir.appendingPathComponent("fresh.step")
            let freshStl = coreDir.appendingPathComponent("fresh.stl")
            let existingProject = coreDir.appendingPathComponent("existing.rad3d")
            let projectSentinel = Data("EXISTING-PROJECT-SENTINEL".utf8)
            try projectSentinel.write(to: existingProject)

            let brokenDetail = "Broken feature #37: repair and rebuild before saving or exporting"
            let broken = CoreIssue.describe(NSError(domain: "com.rad3d.core", code: 1,
                userInfo: [NSLocalizedDescriptionKey: brokenDetail]))
            guard broken.message.contains("#37"), broken.message != brokenDetail,
                  broken.diagnostic == brokenDetail else {
                throw fail("broken feature guidance lost the feature number or diagnostic")
            }

            // Shared C ABI through the iOS bridge: committed control first.
            let seed = Rad3DCoreBridge()
            let seedEdit = ModelEdit(op: .extrude, amount: 10, data: [0, 0, 40, 30])
            let committedCore = try seed.edit(seedEdit.native, revision: 0,
                                              values: seedEdit.data.map { NSNumber(value: $0) })
            guard abs(try committedCore.volume().doubleValue - 12000) < 0.01 else {
                throw fail("core committed fixture volume")
            }
            let dependencyJSON = try committedCore.dependenciesJSON()
            guard let dependency = try JSONSerialization.jsonObject(
                    with: Data(dependencyJSON.utf8)) as? [String: Any],
                  dependency["hasFeatureHistory"] as? Bool == true,
                  let dependencyNodes = dependency["nodes"] as? [[String: Any]],
                  dependencyNodes.count == 3,
                  let dependencyEdges = dependency["edges"] as? [[String: Any]],
                  dependencyEdges.count == 2 else {
                throw fail("iPad dependency graph C ABI mismatch")
            }
            let affected = try committedCore.affectedFeaturesJSON(forKind: 2, id: 1)
            guard affected == "[1]" else {
                throw fail("iPad affected-features C ABI mismatch: \(affected)")
            }
            try committedCore.exportProject(stepTarget.path, format: 1)
            try committedCore.exportProject(stlTarget.path, format: 2)
            let committedStep = try Data(contentsOf: stepTarget)
            let committedStl = try Data(contentsOf: stlTarget)
            guard !committedStep.isEmpty, !committedStl.isEmpty else {
                throw fail("core committed export empty")
            }
            guard let rows = try JSONSerialization.jsonObject(
                with: Data(try committedCore.sketchesJSON().utf8)) as? [[String: Any]],
                let sid = (rows.first?["id"] as? NSNumber)?.intValue, sid > 0 else {
                throw fail("core sketch id missing")
            }
            let pendingJSON = """
            {"action":"put","id":\(sid),"name":"rect","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[60,0]},{"end":[60,30]},{"end":[0,30]},{"end":[0,0]}]}],"constraints":[]}
            """
            let pendingCore = try committedCore.sketchCommand(pendingJSON, revision: committedCore.revision())
            guard abs(try pendingCore.volume().doubleValue - 12000) < 0.01 else {
                throw fail("core pending session did not keep old body")
            }
            let pendingRevision = pendingCore.revision()
            let pendingSteps = pendingCore.historySteps
            let pendingBodies = pendingCore.bodyCount()

            // Save and both export formats refuse an existing target and leave
            // its bytes, the session state, and the history untouched.
            var saveRefused = false
            var saveMessage = ""
            do {
                try pendingCore.saveProject(existingProject.path, create: false,
                                            revision: committedCore.revision())
            } catch {
                saveRefused = true
                saveMessage = (error as NSError).localizedDescription
            }
            guard saveRefused, saveMessage.contains("重建"),
                  try Data(contentsOf: existingProject) == projectSentinel else {
                throw fail("core pending save guard failed")
            }
            for step in [true, false] {
                let target = step ? stepTarget : stlTarget
                let original = step ? committedStep : committedStl
                var refused = false
                var message = ""
                do {
                    try pendingCore.exportProject(target.path, format: step ? 1 : 2)
                } catch {
                    refused = true
                    message = (error as NSError).localizedDescription
                }
                guard refused, message.contains("重建"),
                      try Data(contentsOf: target) == original else {
                    throw fail("core pending \(step ? "STEP" : "STL") guard or bytes failed")
                }
                guard pendingCore.revision() == pendingRevision,
                      pendingCore.historySteps == pendingSteps, pendingCore.bodyCount() == pendingBodies,
                      abs(try pendingCore.volume().doubleValue - 12000) < 0.01 else {
                    throw fail("core pending refusal mutated session state")
                }
            }
            for step in [true, false] {
                let target = step ? freshStep : freshStl
                var refused = false
                var message = ""
                do {
                    try pendingCore.exportProject(target.path, format: step ? 1 : 2)
                } catch {
                    refused = true
                    message = (error as NSError).localizedDescription
                }
                guard refused, message.contains("重建"), !fm.fileExists(atPath: target.path) else {
                    throw fail("core pending \(step ? "STEP" : "STL") fresh target guard failed")
                }
            }

            // Explicit rebuild publishes the edited 60x30 sketch (18000 mm^3)
            // in one additional history step; targets and fresh paths update.
            let rebuiltCore = try pendingCore.sketchCommand(
                "{\"action\":\"rebuild\",\"id\":\(sid)}", revision: pendingCore.revision())
            guard abs(try rebuiltCore.volume().doubleValue - 18000) < 0.01,
                  rebuiltCore.historySteps == pendingSteps + 1,
                  abs(try pendingCore.volume().doubleValue - 12000) < 0.01 else {
                throw fail("core explicit rebuild state mismatch")
            }
            try rebuiltCore.exportProject(stepTarget.path, format: 1)
            try rebuiltCore.exportProject(stlTarget.path, format: 2)
            guard try Data(contentsOf: stepTarget) != committedStep,
                  try Data(contentsOf: stlTarget) != committedStl else {
                throw fail("core rebuilt export bytes unchanged")
            }
            let stepRead = try Rad3DCoreBridge().importSTEP(stepTarget.path, revision: 0)
            let stlRead = try Rad3DCoreBridge().importSTL(stlTarget.path, revision: 0)
            guard abs(try stepRead.volume().doubleValue - 18000) < 0.05,
                  abs(try stlRead.volume().doubleValue - 18000) < 1.0 else {
                throw fail("core rebuilt readback volume mismatch")
            }
            try rebuiltCore.exportProject(freshStep.path, format: 1)
            try rebuiltCore.exportProject(freshStl.path, format: 2)
            guard fm.fileExists(atPath: freshStep.path), fm.fileExists(atPath: freshStl.path) else {
                throw fail("core rebuilt fresh exports missing")
            }

            // UI entry: a real Pencil-style stroke commit on a referenced
            // sketch stages needsRebuild while the old body stays visible.
            session = DocumentSession()
            committed = PlateState()
            file = nil; savedBaseline = nil; diskRevision = nil
            draft = nil; lastStableDraft = nil; pendingStroke = nil
            edit = nil; preview = nil; previewedEdit = nil; validatedEdit = nil; validatedSolid = nil
            failure = nil; message = ""; exporting = nil; fileDiagnostic = nil
            busy = false; saving = false; recoveryFailed = false; lastSaveFailed = false
            free = true
            let base = try await session.apply(ModelEdit(op: .extrude, amount: 10,
                                                         data: [0, 0, 40, 30]), revision: 0)
            committed = base
            guard abs(base.volume - 12000) < 0.01,
                  let referenced = base.sketches.first(where: { $0.feature > 0 }) else {
                throw fail("ui referenced sketch fixture missing")
            }
            editSketch(referenced)
            guard let documentDraft = draft, documentDraft.id == referenced.id,
                  documentDraft.profiles.count == 1,
                  documentDraft.profiles[0].chain.count == 4 else {
                throw fail("ui draft for referenced sketch missing")
            }
            var widened = documentDraft
            widened.profiles[0].chain[0].end.u = 60
            widened.profiles[0].chain[1].end.u = 60
            draft = widened
            persistStroke(widened)
            guard await waitForIdle(), failure == nil,
                  let updatedSketch = committed.sketches.first(where: { $0.id == referenced.id }),
                  abs(updatedSketch.profiles[0].chain[0].end.u - 60) < 1e-6,
                  abs(committed.volume - 12000) < 0.01,
                  abs(try await session.currentVolume() - 12000) < 0.01 else {
                throw fail("ui pending stroke state mismatch: \(failure ?? "no failure")")
            }
            // Auto-save must also fail closed without creating a recovery file
            // from the stale/edited mix.
            if let recoveryDir {
                let afterPending = Set((try? fm.contentsOfDirectory(atPath: recoveryDir.path)) ?? [])
                guard recoveryFailed, afterPending == priorRecovery else {
                    throw fail("ui pending checkpoint did not fail closed")
                }
            }

            // Both UI export menu entries refuse before presenting a picker
            // and surface the localized rebuild message while keeping the
            // diagnostic in fileDiagnostic.
            let expectedFailure = AppText.text("A referenced sketch change has not been rebuilt, so the model still shows the previous shape. Undo the sketch edit or update a feature parameter to rebuild before saving or exporting.")
            for format in ["step", "stl"] {
                failure = nil; message = ""; exporting = nil
                exportModelToFiles(format: format)
                guard await waitForIdle(), failure == expectedFailure, exporting == nil,
                      message.isEmpty, fileDiagnostic?.contains("重建") == true else {
                    throw fail("ui pending \(format) export was not refused with localized copy: \(failure ?? "nil")")
                }
            }
            for format in ["step", "stl"] {
                var refused = false
                do {
                    _ = try await session.export("blocked-\(format)", format: format)
                } catch {
                    refused = (error as NSError).localizedDescription.contains("重建")
                }
                guard refused else { throw fail("ui session pending \(format) export succeeded") }
            }
            guard try Data(contentsOf: existingProject) == projectSentinel else {
                throw fail("ui pending export touched sentinel project")
            }

            // Recovery through the UI feature parameter path rebuilds from the
            // edited sketch (18000 mm^3) and restores successful export/readback.
            guard let feature = committed.items.first(where: { $0.operation == .extrude && $0.feature > 0 }) else {
                throw fail("ui extrude feature missing for rebuild recovery")
            }
            editFeature(feature, from: editor.origin)
            guard edit != nil else { throw fail("ui editFeature did not prepare update") }
            edit?.amount = 10
            guard let recoveryCommand = edit else { throw fail("ui recovery command missing") }
            updateModelPreview(recoveryCommand)
            guard await waitForModelPreview(recoveryCommand), failure == nil else {
                throw fail("ui recovery preview failed: \(failure ?? "no failure")")
            }
            guard modelConfirmEnabled(recoveryCommand) else {
                throw fail("ui recovery preview was not confirmable")
            }
            runModel(recoveryCommand)
            guard await waitForIdle(), failure == nil, edit == nil,
                  abs(committed.volume - 18000) < 0.01 else {
                throw fail("ui recovery rebuild did not reach 18000 mm^3: \(failure ?? "\(committed.volume)")")
            }
            completeSketch()
            let recoveredStep = try await session.export("pending-recovered", format: "step")
            let recoveredStl = try await session.export("pending-recovered", format: "stl")
            defer {
                try? fm.removeItem(at: recoveredStep.deletingLastPathComponent())
                try? fm.removeItem(at: recoveredStl.deletingLastPathComponent())
            }
            let recoveredStepState = try await DocumentSession().importStep(from: recoveredStep)
            let recoveredStlState = try await DocumentSession().importSTL(from: recoveredStl)
            guard abs(recoveredStepState.volume - 18000) < 0.05,
                  abs(recoveredStlState.volume - 18000) < 1.0 else {
                throw fail("ui recovered export readback mismatch")
            }

            // P1.1 mobile repair path: open a diagnostic archive whose valid
            // fillet body carries a broken feature #2, confirm delivery is
            // refused with the feature number, then repair it through the
            // normal feature-parameter preview/confirm UI path and re-export.
            guard let brokenFixture = SelfTestFixture.url(named: "arch-p1.1-broken", ext: "rad3d") else {
                throw fail("P1.1 broken diagnostic fixture missing")
            }
            let brokenSession = DocumentSession()
            let (brokenState, _) = try await brokenSession.load(brokenFixture)
            session = brokenSession
            committed = brokenState
            file = nil; diskRevision = nil; savedBaseline = nil
            draft = nil; lastStableDraft = nil; pendingStroke = nil
            edit = nil; preview = nil; previewedEdit = nil; validatedEdit = nil; validatedSolid = nil
            failure = nil; message = ""; exporting = nil; fileDiagnostic = nil
            busy = false; saving = false; recoveryFailed = false; lastSaveFailed = false
            free = true
            let brokenVolume = committed.volume
            guard abs(brokenVolume - (4000 - 10 * (4 - Double.pi))) < 0.05,
                  let brokenFeature = committed.items.first(where: { $0.feature == 2 && $0.operation == .fillet }) else {
                throw fail("P1.1 broken diagnostic fixture state mismatch")
            }
            exportModelToFiles(format: "step")
            let brokenExpected = AppText.format("Feature #%@ failed to rebuild. The model shows the last valid shape. Repair the feature or open a working copy before saving or exporting.", "2")
            guard await waitForIdle(), exporting == nil, failure == brokenExpected,
                  fileDiagnostic?.hasPrefix("Broken feature #2") == true else {
                throw fail("P1.1 broken export was not refused with feature number: \(failure ?? "nil")")
            }
            failure = nil
            editFeature(brokenFeature, from: editor.origin)
            guard edit != nil else { throw fail("P1.1 broken feature edit did not prepare an update") }
            edit?.amount = 2
            guard let repairCommand = edit else { throw fail("P1.1 repair command missing") }
            updateModelPreview(repairCommand)
            guard await waitForModelPreview(repairCommand), failure == nil,
                  modelConfirmEnabled(repairCommand) else {
                throw fail("P1.1 broken feature repair preview failed: \(failure ?? "no failure")")
            }
            runModel(repairCommand)
            guard await waitForIdle(), failure == nil, edit == nil,
                  abs(committed.volume - brokenVolume) < 0.05 else {
                throw fail("P1.1 broken feature repair did not restore the last valid model: \(failure ?? "\(committed.volume)")")
            }
            let repairedStep = try await session.export("broken-repaired", format: "step")
            let repairedReadback = try await DocumentSession().importStep(from: repairedStep)
            try? fm.removeItem(at: repairedStep.deletingLastPathComponent())
            guard abs(repairedReadback.volume - brokenVolume) < 0.05 else {
                throw fail("P1.1 repaired export readback mismatch")
            }

            try "PASS pendingRebuild step=1 stl=1 existingTarget=1 freshTarget=1 save=1 rebuild=1 readback=1 dependencyGraph=1 uiExport=1 uiRecovery=1 recoveryGuard=1 brokenRepair=1\n"
                .write(to: report, atomically: true, encoding: .utf8)
        } catch {
            try? "FAIL pendingRebuild \(error.localizedDescription)\n"
                .write(to: report, atomically: true, encoding: .utf8)
        }
    }

    func uiFlowSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.UIFlow", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = DocumentSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()

            for circle in [true,false] {
                let blank = makeDraft(plane:0)
                draft = blank
                lastStableDraft = blank
                startNumericShape(circle:circle)
                numericShapeX = "20"
                numericShapeY = "12"
                insertNumericShape()
                guard lastStableDraft?.id == 0, await waitForIdle(), failure == nil,
                      let saved = draft, saved.id != 0, saved.ready,
                      saved.profiles.first?.isCircle == circle, let url = recoveries.first else {
                    throw fail("numeric first shape or recovery missing")
                }
                let nonEmptySketches = committed.sketches
                let (restored,_) = try await DocumentSession().load(url)
                guard restored.bodies.isEmpty, restored.sketches == nonEmptySketches else {
                    throw fail("sketch-only recovery changed the sketch")
                }
                undoSketch()
                // Empty document must keep the previous non-empty recovery copy.
                guard await waitForIdle(), failure == nil, committed.sketches.isEmpty,
                      FileManager.default.fileExists(atPath:url.path) else {
                    throw fail("empty undo deleted last non-empty recovery")
                }
                let (keptRecovery, _) = try await DocumentSession().load(url)
                guard keptRecovery.sketches == nonEmptySketches else {
                    throw fail("retained non-empty recovery content changed")
                }
                await checkpoint(force: true)
                guard await waitForIdle(), failure == nil, recoveryFailed == false else {
                    throw fail("checkpoint on empty after undo failed")
                }
            }
            session = DocumentSession()
            committed = PlateState()
            numericCircle = false
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready, rectangle.constraints.isEmpty else {
                throw fail("freehand rectangle was not closed")
            }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, let stored = draft, stored.id != 0 else {
                throw fail("persisting the drawn sketch failed: \(failure ?? "no id")")
            }

            let firstID = stored.id
            // Single-finger 3D sketch inspection while staying in sketch mode,
            // followed by top "正视草图" / ViewCube reset without writing history.
            let revBefore3D = committed.revision
            let stepsBefore3D = await session.historyStats().steps
            let savedScale = stored.scale
            let savedOffset = stored.offset
            let savedProfiles = stored.profiles
            draft?.rotation = .pi / 6
            draft?.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            let pickedDraft = draft!
            handleSketchOrbit3D(state: .began, delta: CGPoint(x: 36, y: -28), active: pickedDraft)
            guard sketchInspect3D, sketch3DOrbitingFrom2D,
                  sketchViewCubeCamera == sketch3DCamera,
                  sketch3DSnapshots(for: pickedDraft).contains(where: { $0.id == firstID }) else {
                throw fail("single-finger 3D sketch inspection did not start")
            }
            let camAfterBegan = sketch3DCamera
            handleSketchOrbit3D(state: .changed, delta: CGPoint(x: 24, y: -18), active: pickedDraft)
            guard sketch3DCamera.yaw != camAfterBegan.yaw,
                  sketch3DCamera.tilt != camAfterBegan.tilt else {
                throw fail("single-finger 3D sketch inspection did not orbit camera")
            }
            handleSketchOrbit3D(state: .ended, delta: .zero, active: pickedDraft)
            guard sketchInspect3D, !sketch3DOrbitingFrom2D else {
                throw fail("ending initiating drag should stay in 3D inspection view")
            }
            resetSketchToPlanarView()
            let stepsAfter3D = await session.historyStats().steps
            guard !sketchInspect3D, !sketch3DOrbitingFrom2D,
                  draft?.id == firstID, draft?.rotation == 0,
                  draft?.scale == savedScale, draft?.offset == savedOffset,
                  draft?.profiles == savedProfiles,
                  draft?.picks == [SketchPick(kind: .edge, contour: 0, index: 0)],
                  committed.revision == revBefore3D,
                  stepsAfter3D == stepsBefore3D else {
                throw fail("resetting 3D sketch inspection altered sketch state or history")
            }

            newSketch(plane:1)
            guard let centered = draft, centered.center == .zero, centered.offset == .zero,
                  centered.rotation == 0 else { throw fail("new sketch origin was not centred") }
            guard abs(sketchViewCubeCamera.tilt + .pi / 2) < 1e-4 else {
                throw fail("XZ sketch ViewCube did not align to front plane")
            }
            beginSketch3DInspection(for: centered, initialDelta: CGPoint(x: 30, y: 20))
            guard sketchInspect3D,
                  sketch3DSnapshots(for: centered).contains(where: { $0.id == 0 && $0.plane == centered.plane }) else {
                throw fail("unsaved sketch was missing in 3D inspection snapshot")
            }
            resetSketchToPlanarView()
            guard !sketchInspect3D, draft?.id == 0, draft?.planeIndex == 1 else {
                throw fail("resetting unsaved 3D sketch inspection lost blank draft")
            }
            draft?.rotation = .pi / 2
            guard draft?.isViewRotated == true else { throw fail("rotated view did not ask for realign") }
            resetSketchViewRotation()
            guard draft?.rotation == 0, draft?.center == .zero, draft?.offset == .zero,
                  draft?.profiles.isEmpty == true else { throw fail("view realign changed the sketch view") }
            let beforeBlank = committed.revision
            shortcut(false)
            guard !busy, failure == nil, committed.revision == beforeBlank, var line = draft,
                  line.id == 0 else { throw fail("blank Pencil undo crossed sketch boundary") }
            line.scale = 2
            line.offset = CGSize(width:12,height:34)
            line.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
            draft = line
            persistStroke(line)
            guard await waitForIdle(), let lineID = draft?.id, lineID != 0 else { throw fail("first stroke") }
            shortcut(false)
            guard await waitForIdle(), failure == nil, let blank = draft, blank.id == 0,
                  blank.firstStrokeRedoID == lineID, blank.profiles.isEmpty, blank.planeIndex == 1,
                  blank.scale == line.scale, blank.offset == line.offset, committed.canRedo,
                  committed.sketches.map({ $0.id }) == [firstID] else { throw fail("first stroke undo exited sketch") }
            let boundary = committed.revision
            shortcut(false)
            guard !busy, committed.revision == boundary, draft == blank else { throw fail("repeated blank undo") }
            undoSketch(redo:true)
            guard await waitForIdle(), draft?.id == lineID, draft?.profiles.count == 1 else { throw fail("first stroke redo") }
            shortcut(false)
            guard await waitForIdle(), let original = committed.sketches.first(where:{$0.id == firstID}) else {
                throw fail("lost earlier sketch")
            }
            editSketch(original)
            for (edge, kind) in [(0, SketchConstraintKind.horizontal), (1, .vertical),
                                 (2, .horizontal), (3, .vertical)] {
                draft?.picks = [SketchPick(kind: .edge, contour: 0, index: edge)]
                guard draft?.canAdd(kind) == true else { throw fail("\(kind.label) should be enabled") }
                addConstraint(kind)
                guard await waitForIdle(), failure == nil, draft?.constraints.count == edge + 1 else {
                    throw fail("adding \(kind.label) failed: \(failure ?? "count mismatch")")
                }
            }

            // Direct dimension-label tap path (the sketch surface resolves the
            // label hit and calls this same method).
            dimensionTapped(contour: 0, edge: 0)
            guard dimensionPrompt, let requested = pendingDimension else {
                throw fail("dimension prompt was not prepared")
            }
            dimensionText = "100"
            let stepsBeforeDebounce = await session.historyStats().steps
            applyDimension()
            let debounceIdle = await waitForIdle()
            let stepsAfterDebounce = await session.historyStats().steps
            guard debounceIdle, stepsAfterDebounce == stepsBeforeDebounce else {
                throw fail("dimension committed before preview settled")
            }
            await previewMeasure()
            guard measureCanAccept else { throw fail("dimension preview did not validate 100") }
            applyDimension()
            dimensionPrompt = false
            pendingDimension = nil
            guard await waitForIdle(), failure == nil,
                  let sized = draft,
                  sized.constraints.contains(where: { $0.kind == .length && abs($0.value - 100) < 1e-6 }),
                  abs(sized.profiles[0].from(0).distance(to: sized.profiles[0].to(0)) - 100) < 1e-5 else {
                throw fail("dimension \(requested.title) did not drive the rectangle")
            }

            selectView(.front)
            guard abs(camera.tilt - Direction.front.camera.tilt) < 1e-6 else {
                throw fail("view cube direction did not update the camera")
            }
            selectView(.top)
            begin(.extrude)
            guard let command = edit, await waitForModelPreview(command) else { throw fail("extrude command was not previewed") }
            runModel(command)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  let firstSketch = committed.sketches.first(where: { $0.id == firstID }),
                  firstSketch.feature > 0, firstSketch.visible else {
                throw fail("constrained sketch did not form the solid: \(failure ?? "missing feature")")
            }
            let formedVolume = committed.volume
            guard abs(formedVolume - 100 * 50 * 6) < 0.05 else {
                throw fail("unexpected formed volume \(formedVolume)")
            }

            newSketch(plane: 0)
            guard var second = draft, second.id == 0 else { throw fail("second sketch was not created") }
            second.addCircle(center: SketchUV(u: 30, v: 25), radius: 8)
            draft = second
            lastStableDraft = second
            persistStroke(second)
            guard await waitForIdle(), failure == nil, let savedSecond = draft, savedSecond.id != 0,
                  committed.sketches.count == 2 else {
                throw fail("second sketch object was not persisted")
            }

            modifySketchObject(.copy(savedSecond.id))
            guard await waitForIdle(), failure == nil, committed.sketches.count == 3,
                  let copy = committed.sketches.max(by: { $0.id < $1.id }) else {
                throw fail("sketch copy failed")
            }
            modifySketchObject(.rename(copy.id, "辅助草图"))
            guard await waitForIdle(), failure == nil,
                  committed.sketches.contains(where: { $0.id == copy.id && $0.name == "辅助草图" }) else {
                throw fail("sketch rename failed")
            }
            showLibrary = true
            guard !fileDialogPresented, !sketchOverlayOpen, !canvasToolsOpen else {
                throw fail("object tooltip must stay non-modal and non-interrupting")
            }
            if let copyNow = committed.sketches.first(where: { $0.id == copy.id }) {
                toggleSketchVisibility(copyNow)
            }
            guard await waitForIdle(), failure == nil, showLibrary,
                  committed.sketches.first(where: { $0.id == copy.id })?.visible == false else {
                throw fail("sketch visibility failed or closed object tooltip")
            }
            clearCanvasSelectionState()
            guard showLibrary else {
                throw fail("blank canvas clear unexpectedly closed object tooltip")
            }
            if let copyNow = committed.sketches.first(where: { $0.id == copy.id }) {
                deleteSketch(copyNow)
            }
            guard await waitForIdle(), failure == nil, showLibrary,
                  !committed.sketches.contains(where: { $0.id == copy.id }) else {
                throw fail("unreferenced sketch delete failed or closed object tooltip")
            }

            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            guard draft?.id == firstID, !showLibrary else {
                throw fail("object tooltip did not reopen sketch and dismiss")
            }
            showLibrary = true
            guard !sketchOverlayOpen, !canvasToolsOpen else {
                throw fail("object tooltip blocked sketch canvas interaction")
            }
            clearSketchBlankSelection()
            guard showLibrary else {
                throw fail("sketch blank clear unexpectedly closed object tooltip")
            }
            dismissCanvasTools()
            guard !showLibrary else {
                throw fail("dismissCanvasTools did not close object tooltip")
            }
            exitSketch()
            // With a solid present, leaving the sketch now goes straight to the
            // 3D region-selection state (the just-exited sketch is the candidate).
            guard draft == nil, regionSketchID == firstID else {
                throw fail("exit sketch did not enter 3D region selection")
            }
            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            guard draft?.paused == false else { throw fail("reopen sketch after 3D region exit failed") }
            completeSketch()
            guard draft == nil else { throw fail("finish sketch did not return to 3D") }

            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                editSketch(firstNow)
            }
            draft?.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            guard let target = draft?.dimensionTarget else { throw fail("dimension target missing") }
            dimensionTapped(contour: target.contour, edge: target.edge)
            guard dimensionPrompt else { throw fail("dimension tap did not open prompt") }
            let padTheme = appTheme
            let padCamera = camera
            let padRevision = committed.revision
            let padSelection = selection
            let padPicks = draft?.picks
            let padSteps = await session.historyStats().steps
            draft?.snap = true
            dimensionText = "100"
            appTheme = AppThemePreference.light.rawValue
            syncAppearance()
            appTheme = AppThemePreference.dark.rawValue
            syncAppearance()
            guard dimensionPrompt, dimensionText == "100", draft?.snap == true,
                  camera.yaw == padCamera.yaw, camera.tilt == padCamera.tilt,
                  committed.revision == padRevision, selection.ids == padSelection.ids,
                  draft?.picks == padPicks, await session.historyStats().steps == padSteps,
                  SketchStyle.appearance == .dark else {
                throw fail("appearance switch changed calculator, snap, camera or history")
            }
            appTheme = padTheme
            syncAppearance()
            dimensionText = "120"
            applyDimension()
            guard dimensionPrompt else { throw fail("second dimension skipped preview guard") }
            var validated120 = false
            for _ in 0..<4 where !validated120 {
                await previewMeasure()
                validated120 = measureCanAccept
                if !validated120, dimensionError != nil || !dimensionPrompt { break }
            }
            guard validated120, measureCanAccept else {
                throw fail("dimension preview did not validate 120 err=\(dimensionError ?? "nil") " +
                           "dimPrompt=\(dimensionPrompt) hasPending=\(pendingDimension != nil) " +
                           "closeStack=\(Self.dimCloseStack)")
            }
            applyDimension()
            pendingDimension = nil
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - 120 * 50 * 6) < 0.05 else {
                throw fail("editing a referenced dimension did not rebuild: \(failure ?? "\(committed.volume)")")
            }
            undoSketch()
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - formedVolume) < 0.05 else {
                throw fail("sketch undo did not restore the solid")
            }
            if let firstNow = committed.sketches.first(where: { $0.id == firstID }) {
                failure = nil
                deleteSketch(firstNow)
            }
            guard failure != nil else { throw fail("referenced sketch delete must be refused") }
            let numericBase = makeDraft(plane: 0)
            guard SketchSurface.verifyPrimitiveGestures() else { throw fail("primitive gestures") }
            guard SketchSurface.verifySlotHandles() else { throw fail("slot handles") }
            guard try await verifySlotHistory(numericBase) else { throw fail("slot history") }
            guard SketchSurface.verifyLabels() else { throw fail("dimension labels") }
            guard SketchSurface.verifySplineModeConversion() else { throw fail("spline mode conversion") }
            do {
                let savedDraft = draft
                let savedSplineTool = splineTool
                let savedSplineMode = splineModeRaw
                let savedPrimitive = primitive
                var splineDraft = Draft(plane: 0)
                _ = splineDraft.applySplineStroke(mode: .fit, stroke: [
                    SketchUV(u: -20, v: -5), SketchUV(u: -6, v: 12),
                    SketchUV(u: 8, v: -10), SketchUV(u: 22, v: 4)])
                splineDraft.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                draft = splineDraft
                splineModeRaw = SketchSplineMode.fit.rawValue
                activateSpline(.control)
                let keptPicks = draft?.picks == splineDraft.picks
                convertSelectedSplines(to: .control)
                let converted = draft.map {
                    $0.profiles[0].splineMode(edge: 0) == .control && $0.picks == splineDraft.picks
                } ?? false
                draft = savedDraft
                splineTool = savedSplineTool
                splineModeRaw = savedSplineMode
                primitive = savedPrimitive
                guard keptPicks, converted else { throw fail("spline mode conversion selection") }
            }
            guard SketchSurface.verifyBlankTap() else { throw fail("blank tap selection") }
            guard LabelInputSelfTest.run() else { throw fail("label input pencil filter") }
            guard verifyPreviewClearSelectionKeepsCommand() else { throw fail("preview blank selection clear") }
            guard await verifyStrokePersistenceQueue() else { throw fail("stroke persistence queue") }
            guard SketchSurface.verifyRectangleHandles() else { throw fail("rectangle handles") }
            guard try await verifyRectangleHistory(numericBase) else { throw fail("rectangle history") }
            guard try await verifyPolygonHistory(numericBase) else { throw fail("polygon history") }
            var primitives = numericBase
            let zero = SketchUV(u:0,v:0), far = SketchUV(u:20,v:10)
            for tool in [SketchPrimitive.point,.rectangle,.circle,.ellipse,.polygon(6),.slot] {
                guard let shape = tool.profile(from:zero,to:far),
                      tool == .point ? shape.standalonePoint == true : shape.closed else { throw fail(tool.hint) }
                primitives.profiles.append(shape)
            }
            let corner = SketchPick(kind:.vertex,contour:1,index:0)
            guard primitives.roundCorner(at:corner,drag:SketchUV(u:3,v:0)) != nil,
                  primitives.profiles[1].closed, primitives.profiles[1].chain.count == 5,
                  let mesh = committed.mesh, !primitives.projectedEdges(mesh).isEmpty else { throw fail("round or project") }
            let chord = SketchUV(u:20,v:0), middle = SketchUV(u:10,v:10)
            guard let arcSlot = SketchPrimitive.arcSlot.through(zero,chord,middle,widthPoint:SketchUV(u:10,v:13)),
                  arcSlot.closed, arcSlot.chain.count == 4,
                  arcSlot.chain.allSatisfy({ $0.through != nil }),
                  let threeCircle = SketchPrimitive.threeCircle.through(zero,chord,middle),
                  abs(threeCircle.radius-10) < 1e-9,
                  let threeRect = SketchPrimitive.threeRectangle.through(zero,far,middle),
                  threeRect.closed, abs(threeRect.to(1).u-18) < 1e-8,
                  let centered = SketchPrimitive.centerRectangle.profile(from:zero,to:far),
                  centered.start == SketchUV(u:-20,v:-10) else { throw fail("three-point geometry") }
            primitives.profiles += [arcSlot,threeCircle,threeRect,centered]
            let probe = try await session.applySketch(.put(primitives),previewOnly:true)
            guard let saved = probe.sketches.first(where: { $0.name == primitives.name }),
                  saved.profiles.count == 10, saved.profiles[0].standalonePoint == true,
                  saved.profiles[4].guideIsIncircle == false, saved.profiles[3].ellipse == SketchEllipse(x:20,y:10), saved.profiles[3].chain.isEmpty else { throw fail("primitive preview") }
            var extensionTest = Draft()
            extensionTest.name = "共享延伸自检"
            extensionTest.addSegment(from:zero,to:SketchUV(u:5,v:0),through:nil)
            extensionTest.addSegment(from:SketchUV(u:20,v:-10),to:far,through:nil)
            let extSession = DocumentSession()
            let extPut = try await extSession.applySketch(.put(extensionTest))
            guard let extSnap = extPut.sketches.first(where: { $0.name == extensionTest.name }),
                  let extCmd = Draft(snapshot: extSnap).extendCommand(
                      at: SketchPick(kind: .vertex, contour: 0, index: 1)) else {
                throw fail("shared extend command build")
            }
            let extDone = try await extSession.applySketch(extCmd)
            guard let extDoneSnap = extDone.sketches.first(where: { $0.id == extSnap.id }),
                  abs(Draft(snapshot: extDoneSnap).profiles[0].end.u - 20) < 1e-5,
                  abs(Draft(snapshot: extDoneSnap).profiles[0].end.v) < 1e-5 else {
                throw fail("shared extend end endpoint")
            }
            let extUndone = try await extSession.apply(ModelEdit(op: .undo), revision: extDone.revision)
            guard let extUndoSnap = extUndone.sketches.first(where: { $0.id == extSnap.id }),
                  abs(Draft(snapshot: extUndoSnap).profiles[0].end.u - 5) < 1e-5 else {
                throw fail("shared extend one-undo restore")
            }
            guard let numericRect = Self.numericShape(numericBase, isCircle: false, x: 80, y: 50),
                  numericRect.ready, numericRect.profiles.count == 1,
                  numericRect.profiles[0].edgeCount == 4,
                  let numericCircle = Self.numericShape(numericBase, isCircle: true, x: 10, y: 0),
                  numericCircle.ready, numericCircle.profiles.count == 1,
                  numericCircle.profiles[0].isCircle,
                  abs(numericCircle.profiles[0].radius - 5) < 1e-9,
                  Self.numericShape(numericBase, isCircle: false, x: 0, y: 50) == nil else {
                throw fail("numeric shape insertion failed")
            }
            // UI-state loft path: select two closed sections on different
            // planes, show their order, preview, confirm beside the handle.
            failure = nil
            if draft != nil { completeSketch() }
            guard let topFace = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("loft self-check needs a visible top face")
            }
            startFace(PickID(UInt32(topFace.body), UInt32(topFace.element)))
            guard var topSection = draft, topSection.planeIndex == 3 else {
                throw fail("loft self-check could not start a face sketch")
            }
            let topCorners = [SketchUV(u: 40, v: 20), SketchUV(u: 60, v: 20),
                              SketchUV(u: 60, v: 30), SketchUV(u: 40, v: 30)]
            for i in topCorners.indices {
                topSection.addSegment(from: topCorners[i], to: topCorners[(i + 1) % 4], through: nil)
            }
            draft = topSection
            lastStableDraft = topSection
            persistStroke(topSection)
            guard await waitForIdle(), failure == nil, let storedTop = draft, storedTop.id != 0,
                  let topSnapshot = committed.sketches.first(where: { $0.id == storedTop.id }) else {
                throw fail("loft top section was not persisted: \(failure ?? "missing snapshot")")
            }
            completeSketch()
            guard committed.sketches.contains(where: { $0.id == firstID }) else {
                throw fail("loft base section missing")
            }
            guard let baseSnapshot = committed.sketches.first(where: { $0.id == firstID }) else {
                throw fail("loft base snapshot missing")
            }
            let bodiesBeforeLoft = committed.bodies.count
            startProfilePair()
            guard pairMode, pairPicks.isEmpty else { throw fail("loft mode did not start") }
            pairTap(baseSnapshot, 0, baseSnapshot.profiles[0].start)
            guard pairPicks.count == 1, pairPicks.first?.sketchID == baseSnapshot.id else {
                throw fail("loft first pick was not recorded")
            }
            pairTap(topSnapshot, 0, topSnapshot.profiles[0].start)
            guard pairPicks.count == 2, pairPicks[1].sketchID == topSnapshot.id else {
                throw fail("loft second pick was not recorded")
            }
            for _ in 0..<400 {
                if !pairBusy, pairPreview != nil { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard let loftCandidate = pairPreview, loftCandidate.volume > 0,
                  committed.bodies.count == bodiesBeforeLoft else {
                throw fail("loft preview failed: \(failure ?? "missing preview")")
            }
            let pairFile = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".rad3d")
            defer { try? FileManager.default.removeItem(at: pairFile) }
            _ = try await session.save(to: pairFile, diskRevision: nil)
            refreshSavedPreview()
            guard pairPreview == nil else { throw fail("old loft still confirmable") }
            await editor.previews.pair?.value
            guard let refreshed = pairPreview, refreshed.id != loftCandidate.id,
                  abs(refreshed.volume - loftCandidate.volume) < 1e-5 else {
                throw fail("loft save preview refresh")
            }
            commitProfilePair()
            for _ in 0..<400 {
                if !busy, committed.bodies.count == bodiesBeforeLoft + 1 { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard committed.bodies.count == bodiesBeforeLoft + 1,
                  committed.items.contains(where: { $0.operation == .loft }),
                  !pairMode else {
                throw fail("loft commit failed: \(failure ?? "state mismatch")")
            }
            runModel(ModelEdit(op: .undo))
            guard await waitForIdle(), committed.bodies.count == bodiesBeforeLoft,
                  abs(committed.volume - formedVolume) < 0.05 else {
                throw fail("loft undo failed: \(failure ?? "\(committed.volume)")")
            }
            // Exercise the same selection and preview state used by the Pencil callbacks.
            var crossSection = Draft()
            crossSection.name = "扫掠截面"
            crossSection.addCircle(center:SketchUV(u:0,v:0),radius:2)
            committed = try await session.applySketch(.put(crossSection))
            guard let section = committed.sketches.last else { throw fail("missing sweep section") }
            var route = Draft(plane:1)
            route.name = "扫掠路径"
            route.addSegment(from:SketchUV(u:0,v:0),to:SketchUV(u:10,v:0),through:nil)
            committed = try await session.applySketch(.put(route))
            guard let path = committed.sketches.last else { throw fail("missing sweep path") }
            let unchanged = committed.revision
            startProfilePair(.sweep)
            pairTap(section,0,SketchUV(u:0,v:0))
            pairTap(path,0,SketchUV(u:5,v:0))
            clearProfilePairPicks()
            guard committed.revision == unchanged, pairPreview == nil, pairPicks.isEmpty else {
                throw fail("cancel sweep changed document")
            }
            pairTap(section,0,SketchUV(u:0,v:0))
            pairTap(path,0,SketchUV(u:5,v:0))
            for _ in 0..<600 {
                if !pairBusy { break }
                try await Task.sleep(nanoseconds:10_000_000)
            }
            guard let swept = pairPreview, abs(swept.volume-formedVolume-40*Double.pi)<0.05,
                  committed.revision == unchanged else { throw fail(failure ?? "sweep preview") }
            commitProfilePair()
            guard await waitForIdle(), committed.items.contains(where:{$0.operation == .sweep}),
                  !pairMode else { throw fail(failure ?? "sweep commit") }
            runModel(ModelEdit(op:.undo))
            guard await waitForIdle(), abs(committed.volume-formedVolume)<0.05 else { throw fail("sweep undo") }
            var splineBase = makeDraft(plane: 0)
            splineBase.name = "样条界面验证"
            splineBase.addCircle(center: SketchUV(u: 50, v: 0), radius: 5)
            committed = try await session.applySketch(.put(splineBase))
            guard let splineSnapshot = committed.sketches.last(where: { $0.name == "样条界面验证" }) else {
                throw fail("spline base missing")
            }
            draft = Draft(snapshot: splineSnapshot)
            lastStableDraft = draft
            try await Task.sleep(nanoseconds: 50_000_000)
            splineTool = true
            splineModeRaw = SketchSplineMode.fit.rawValue
            let fitAB: [SketchUV] = (0...12).map { i in
                let t = Double(i) / 12
                return SketchUV(u: -20 + 30 * t, v: 8 + 6 * sin(Double.pi * t))
            }
            splineStroke(fitAB, target: nil, atEnd: true)
            guard await waitForIdle(), failure == nil, let fitDraft = draft,
                  fitDraft.id == splineSnapshot.id, fitDraft.profiles.count == 2,
                  let fitSpline = fitDraft.profiles.last, fitSpline.isSpline(0),
                  fitSpline.splineMode(edge: 0) == .fit, fitSpline.usesSplineHandles(0),
                  let fitHandles = fitSpline.chain[0].splineHandles,
                  fitHandles.count == fitSpline.splineFullPoints(0).count * 2,
                  fitDraft.picks.isEmpty else {
                throw fail("fit freehand stroke " + (failure ?? "state"))
            }
            let fitStart = fitSpline.start
            let fitEnd = fitSpline.end
            let fitInitialCount = fitSpline.splineFullPoints(0).count
            let fitBC: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: fitEnd.u + 15 * t, v: fitEnd.v + 6 * sin(Double.pi * t) + 2 * t)
            }
            splineStroke(fitBC, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let extendedFit = draft,
                  extendedFit.picks.isEmpty, extendedFit.profiles.count == 2, let extended = extendedFit.profiles.last,
                  extended.splineMode(edge: 0) == .fit, extended.usesSplineHandles(0),
                  let extendedHandles = extended.chain[0].splineHandles,
                  extendedHandles.count == extended.splineFullPoints(0).count * 2,
                  extended.splineFullPoints(0).count > fitInitialCount,
                  extended.splineFullPoints(0).first == fitStart,
                  extended.splineFullPoints(0)[fitInitialCount - 1].distance(to: fitEnd) < 1e-6 else {
                throw fail("fit endpoint extension " + (failure ?? "state"))
            }
            let junction = fitInitialCount - 1
            guard extendedHandles[2 * junction].distance(to: fitEnd) > 0.05,
                  extendedHandles[2 * junction + 1].distance(to: fitEnd) > 0.05 else {
                throw fail("fit junction handles")
            }
            let fitC = extended.end
            let fitD = SketchUV(u: fitC.u + 12, v: fitC.v - 9)
            splineStroke([fitC, fitD], target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let fourFit = draft else {
                throw fail("fit ABCD state " + (failure ?? "no draft"))
            }
            let abcd = fourFit.profiles.count > 1 ? fourFit.profiles[1].splineFullPoints(0) : []
            let abcdHandles = fourFit.profiles.count > 1 ? fourFit.profiles[1].chain.first?.splineHandles?.count ?? -1 : -1
            let abcdVerify = fourFit.profiles.count > 1 && SketchSurface.verifySplineTargets(fourFit, contour: 1)
            guard fourFit.profiles.count == 2, abcd == [fitStart, fitEnd, fitC, fitD], abcdHandles == 8, abcdVerify else {
                throw fail("fit ABCD targets count=\(fourFit.profiles.count) points=\(abcd) handles=\(abcdHandles) verify=\(abcdVerify) failure=\(failure ?? "nil")")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.chain[0].splineHandles == extendedHandles else {
                throw fail("fit CD undo")
            }
            var selectedForDelete = extendedFit
            selectedForDelete.picks = []
            guard !canEraseSelection(selectedForDelete) else { throw fail("empty delete enabled") }
            selectedForDelete.picks = [SketchPick(kind: .edge, contour: 1, index: 0)]
            guard canEraseSelection(selectedForDelete) else { throw fail("selected delete disabled") }
            deleteSketchSelection(selectedForDelete)
            guard await waitForIdle(), failure == nil, draft?.profiles.count == 1,
                  draft?.profiles.first?.isCircle == true else { throw fail("spline toolbar delete") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 2,
                  draft?.profiles.last?.splineMode(edge: 0) == .fit else { throw fail("spline delete undo") }
            guard var movedFit = draft, movedFit.profiles.count == 2,
                  var movedHandles = movedFit.profiles[1].chain[0].splineHandles,
                  movedHandles.count > 2 * junction + 1 else { throw fail("fit handles missing") }
            let tip = SketchUV(u: fitEnd.u + 3, v: fitEnd.v + 4)
            guard moveFitArm(&movedHandles, slot: 2 * junction + 1, knot: fitEnd, to: tip) else {
                throw fail("linked fit handles")
            }
            movedFit.profiles[1].chain[0].splineHandles = movedHandles
            var handleCommand = SketchCommand.put(movedFit)
            handleCommand.action = "reshape"
            editActiveSketch(handleCommand, hint: "样条手柄已调整", clearPicks: false)
            guard await waitForIdle(), failure == nil,
                  draft?.profiles.last?.chain[0].splineHandles == movedHandles else {
                throw fail("fit handle reshape")
            }
            shortcut(false)
            guard await waitForIdle(),
                  draft?.profiles.last?.chain[0].splineHandles == extendedHandles else {
                throw fail("fit handle undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 2,
                  draft?.profiles.last?.splineFullPoints(0).count == fitInitialCount else {
                throw fail("fit extension undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 1, draft?.profiles.first?.isCircle == true else {
                throw fail("fit stroke undo")
            }

            // Control mode: the first stroke is a line. The first extension
            // generates A-B-C as a quadratic Bezier.
            splineModeRaw = SketchSplineMode.control.rawValue
            let controlAB: [SketchUV] = (0...10).map { i in
                let t = Double(i) / 10
                return SketchUV(u: -20 + 20 * t, v: -12 + 8 * sin(Double.pi * t))
            }
            splineStroke(controlAB, target: nil, atEnd: true)
            guard await waitForIdle(), failure == nil, let preliminary = draft,
                  preliminary.profiles.count == 2, let preSpline = preliminary.profiles.last,
                  preliminary.picks.isEmpty, preSpline.splineMode(edge: 0) == .control, !preSpline.usesSplineHandles(0) else {
                throw fail("control preliminary stroke " + (failure ?? "state"))
            }
            let controlA = preSpline.start
            let controlB = preSpline.end
            let preliminaryCount = preSpline.splineFullPoints(0).count
            let controlBC: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlB.u + 12 * t, v: controlB.v + 10 * t + 4 * sin(Double.pi * t))
            }
            let controlC = controlBC.last!
            splineStroke(controlBC, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let quadratic = draft,
                  quadratic.profiles.count == 2, let quad = quadratic.profiles.last,
                  quad.splineMode(edge: 0) == .control, !quad.usesSplineHandles(0),
                  (quad.chain[0].splineHandles ?? []).isEmpty,
                  quad.splineFullPoints(0).count == 3,
                  quad.splineFullPoints(0)[0] == controlA,
                  quad.splineFullPoints(0)[1] == controlB,
                  quad.splineFullPoints(0)[2] == controlC else {
                throw fail("control quadratic extension " + (failure ?? "state"))
            }
            // Existing control splines never switch mode: even if the tool mode
            // currently says fit, extending continues as a control Bezier.
            splineModeRaw = SketchSplineMode.fit.rawValue
            let controlCD: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlC.u - 10 * t, v: controlC.v + 10 * t + 3 * sin(Double.pi * t))
            }
            let controlD = controlCD.last!
            splineStroke(controlCD, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            splineModeRaw = SketchSplineMode.control.rawValue
            guard await waitForIdle(), failure == nil, let cubicDraft = draft,
                  let cubic = cubicDraft.profiles.last,
                  cubic.splineMode(edge: 0) == .control, !cubic.usesSplineHandles(0),
                  cubic.splineFullPoints(0).count == 4,
                  cubic.splineFullPoints(0).last == controlD,
                  SketchSurface.verifySplineTargets(cubicDraft, contour: 1) else {
                throw fail("control cubic extension " + (failure ?? "state"))
            }
            let controlDE: [SketchUV] = (0...8).map { i in
                let t = Double(i) / 8
                return SketchUV(u: controlD.u - 14 * t, v: controlD.v - 12 * t + 5 * sin(Double.pi * t))
            }
            let controlE = controlDE.last!
            splineStroke(controlDE, target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let quarticDraft = draft,
                  let quartic = quarticDraft.profiles.last,
                  quartic.splineMode(edge: 0) == .control,
                  quartic.splineFullPoints(0).count == 5,
                  quartic.splineFullPoints(0).last == controlE,
                  quartic.splineSamples(edge: 0, steps: 16).count > 30 else {
                throw fail("control quartic extension " + (failure ?? "state"))
            }
            let controlF = SketchUV(u: controlE.u - 8, v: controlE.v + 12)
            splineStroke([controlE, controlF], target: SketchPick(kind: .edge, contour: 1, index: 0), atEnd: true)
            guard await waitForIdle(), failure == nil, let multi = draft?.profiles.last,
                  multi.chain.first?.splineKind == "control4", multi.splineFullPoints(0).count == 6,
                  multi.splineSamples(edge: 0).count > 6 else { throw fail("control multi-span") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0) == quartic.splineFullPoints(0)
            else { throw fail("control multi-span undo") }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == 4 else {
                throw fail("control extension undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == 3 else {
                throw fail("control cubic undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.last?.splineFullPoints(0).count == preliminaryCount,
                  draft?.profiles.last?.usesSplineHandles(0) == false else {
                throw fail("control quadratic undo")
            }
            shortcut(false)
            guard await waitForIdle(), draft?.profiles.count == 1, draft?.profiles.first?.isCircle == true else {
                throw fail("control stroke undo")
            }
            // Unlike the existing-sketch checks above, start with no stored ID.
            for mode in [SketchSplineMode.fit, .control] {
                draft = makeDraft(plane: 0)
                lastStableDraft = draft
                try await Task.sleep(nanoseconds: 100_000_000)
                activateSpline(mode)
                let points = [SketchUV(u: -24, v: 0), SketchUV(u: -8, v: 12),
                              SketchUV(u: 8, v: -6), SketchUV(u: 24, v: 4)]
                let edge = SketchPick(kind: .edge, contour: 0, index: 0)
                for i in 1...3 {
                    splineStroke([points[i-1], points[i]], target: i == 1 ? nil : edge, atEnd: true)
                    guard await waitForIdle() else { throw fail("spline commit timeout") }
                    // Let SwiftUI deliver the draft ID change before the next stroke.
                    try await Task.sleep(nanoseconds: 100_000_000)
                    guard failure == nil, splineTool, splineModeKind == mode,
                          let saved = draft, saved.id > 0, saved.picks.isEmpty,
                          saved.profiles.count == 1, saved.profiles[0].splineMode(edge: 0) == mode,
                          saved.profiles[0].splineFullPoints(0) == Array(points.prefix(i+1)) else {
                        throw fail("new sketch \(mode.rawValue) stroke \(i) " + (failure ?? "tool or geometry"))
                    }
                }
            }
            splineTool = false
            let previewSession = DocumentSession()
            let solidBase = try await previewSession.sample()
            var rectDraft = Draft()
            rectDraft.name = "轻量预览验证"
            rectDraft.addSegment(from: SketchUV(u: 0, v: 0), to: SketchUV(u: 30, v: 0), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 30, v: 0), to: SketchUV(u: 30, v: 18), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 30, v: 18), to: SketchUV(u: 0, v: 18), through: nil)
            rectDraft.addSegment(from: SketchUV(u: 0, v: 18), to: SketchUV(u: 0, v: 0), through: nil)
            let rectBase = try await previewSession.applySketch(.put(rectDraft), baseRevision: solidBase.revision)
            guard let rectSnap = rectBase.sketches.first(where: { $0.name == "轻量预览验证" }),
                  rectBase.mesh != nil, !rectBase.bodies.isEmpty else {
                throw fail("lightweight preview setup")
            }
            var workDraft = Draft(snapshot: rectSnap)
            workDraft.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
            var moveInput = ProfileEdit(.translate)
            moveInput.u = "4"
            guard let moveCommand = moveInput.command(workDraft) else { throw fail("lightweight preview command") }
            let lightPreview = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                     baseRevision: rectBase.revision)
            let committedMove = try await previewSession.applySketch(moveCommand, baseRevision: rectBase.revision)
            guard lightPreview.mesh == nil, lightPreview.items.isEmpty, lightPreview.volume == 0,
                  lightPreview.revision == committedMove.revision,
                  lightPreview.sketches == committedMove.sketches else {
                throw fail("lightweight preview did not match committed result")
            }
            let expectedNext = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                    baseRevision: committedMove.revision)
            let cancelledPreview = Task { () -> Bool in
                try? await Task.sleep(nanoseconds: 50_000_000)
                do {
                    _ = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                             baseRevision: committedMove.revision)
                    return false
                } catch is CancellationError {
                    return true
                } catch {
                    return false
                }
            }
            cancelledPreview.cancel()
            guard await cancelledPreview.value else { throw fail("cancelled preview did not cancel") }
            let afterCancelPreview = try await previewSession.applySketch(moveCommand, previewOnly: true,
                                                                         baseRevision: committedMove.revision)
            let committedAfterCancel = try await previewSession.applySketch(moveCommand,
                                                                           baseRevision: committedMove.revision)
            guard afterCancelPreview.revision == expectedNext.revision,
                  afterCancelPreview.sketches == expectedNext.sketches,
                  committedAfterCancel.revision == expectedNext.revision,
                  committedAfterCancel.sketches == expectedNext.sketches else {
                throw fail("cancelled preview altered session state")
            }
            let licenseText = OpenSourceLicenses.pageText
            for needle in ["Open CASCADE Technology", "Open CASCADE SAS", "8.0.2",
                           "GNU Lesser General Public License", "GNU LESSER GENERAL PUBLIC LICENSE",
                           "Open CASCADE exception (version 1.0)",
                           "https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/83f9abe9477af36e4ca218e1468068aed052779f",
                           "Copyright (C) 2015 THL A29 Limited, a Tencent company, and Milo Yip.",
                           "Permission is hereby granted, free of charge",
                           "Mozilla Public License Version 2.0",
                           "Exhibit A"] {
                guard licenseText.contains(needle) else { throw fail("open source license missing: " + needle) }
            }
            writeUIFlowReport("PASS ui-flow sketches=\(committed.sketches.count) objects=copy/rename/visibility/delete " +
                              "numericFirst=ok emptyRecovery=ok firstStrokeUndo=ok entryOriginCentre=ok viewRealign=ok constraints=4 dimension=100->120 rebuild=ok undo=ok viewCube=ok numericShapes=ok primitives=ok polygonEdit=ok rectangleEdit=ok slotEdit=ok labelDrag=ok blankTap=ok labelInput=ok previewClear=ok strokeQueue=ok threePoint=ok ellipse=ok arcSlot=ok loft=ok sweep=ok spline=ok controlMultiSpan=ok newSplineContinuation=ok delete=ok " +
                              "betaMeasureDebounce=1 betaEmptyRecoveryKeep=1 betaBlankClearState=1 appearance=1", run: run)
        } catch {
            writeUIFlowReport("FAIL ui-flow \(error.localizedDescription)", run: run)
        }
    }

    /// General-modeling acceptance sample from a blank project: no wizard,
    /// no preset plate. The same UI state methods the rails use build the A
    /// sample with a freehand rectangle, face sketch circle, through cut,
    /// selected-edge fillet, measurement, undo/redo, save/reopen and export.
    func generalModelingSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.GeneralModeling", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = DocumentSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()

            // 1. Blank XY sketch: 80 x 50 freehand rectangle.
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready, rectangle.constraints.isEmpty else {
                throw fail("freehand rectangle was not closed")
            }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, let stored = draft, stored.id != 0 else {
                throw fail("persisting the blank sketch failed: \(failure ?? "no id")")
            }

            // 2. Finish the sketch (blank world + grid exists without a body),
            //    pick the projected closed region, then extrude. This is the
            //    Shapr3D-style route: no paused "continue editing" screen.
            exitSketch()
            guard draft == nil, regionSketchID == stored.id, pickableSketches.contains(where:{ $0.id == stored.id }) else {
                throw fail("finish sketch did not return to the 3D world")
            }
            guard let pickedRectangle = committed.sketches.first(where: { $0.id == stored.id }),
                  let pickedRectProfile = pickedRectangle.profiles.firstIndex(where: { $0.closed }) else {
                throw fail("finished rectangle region was not found")
            }
            regionSketch = pickedRectangle
            regionProfile = pickedRectProfile
            try await verifyRotationTools(rectangle)
            let beforeTurn = committed.id
            beginRegion(.revolve)
            guard let fullTurn = edit, fullTurn.amount == 360,
                  await waitForModelPreview(fullTurn), let cylinder = preview,
                  abs(cylinder.volume - 200000 * Double.pi) < 0.05 else { throw fail("revolve cylinder") }
            cancelEditCommand()
            guard committed.id == beforeTurn, preview == nil else { throw fail("revolve cancellation") }
            beginRegion(.extrude)
            guard let extrude = edit else { throw fail("extrude command was not prepared from region") }
            let frozenRevision = committed.revision
            let before = camera.project(.zero, mesh: worldMesh, viewport: canvasSize)
            let initialSteps = await session.historyStats().steps
            var invalidExtent = extrude
            invalidExtent.amount = .infinity
            guard previewable(invalidExtent) == nil else { throw fail("infinite extrusion") }
            invalidExtent.amount = 0
            edit = invalidExtent
            updateModelPreview(invalidExtent)
            guard preview == nil, !modelConfirmEnabled(invalidExtent) else { throw fail("zero extrusion") }
            changeDistance(-6)
            guard let reversed = edit, reversed.amount == -6, reversed.op == .extrude else {
                throw fail("negative distance input")
            }
            updateModelPreview(reversed)
            guard await waitForModelPreview(reversed), let negative = preview,
                  abs(negative.volume - 24000) < 0.05,
                  negative.mesh?.metrics.contains(where: { $0.kind == 0 && $0.nz < -0.99 && abs($0.z + 6) < 0.01 }) == true,
                  committed.revision == frozenRevision, await session.historyStats().steps == initialSteps else {
                throw fail("negative extrusion preview")
            }
            edit?.amount = 0
            await Task.yield()
            edit?.amount = 8
            for _ in 0..<200 {
                if let preview, abs(preview.volume - 80 * 50 * 8) < 0.05 { break }
                try await Task.sleep(nanoseconds: 10_000_000)
            }
            guard let live = preview, abs(live.volume - 80 * 50 * 8) < 0.05,
                  viewportState.id == committed.id, committed.revision == frozenRevision else {
                throw fail("live extrusion preview changed the world or missed the latest distance")
            }
            cancelEditCommand()
            guard preview == nil, committed.revision == frozenRevision else { throw fail("cancel preview") }
            beginRegion(.extrude)
            guard let commitExtrude = edit, commitExtrude.sketchId == extrude.sketchId else {
                throw fail("second extrude command mismatch")
            }
            updateModelPreview(commitExtrude)
            guard await waitForModelPreview(commitExtrude) else { throw fail("extrude preview before commit missing") }
            let shownID = preview?.id
            runModel(commitExtrude)
            runModel(commitExtrude)
            cancelEditCommand()
            guard busy, edit != nil else { throw fail("cancel unlocked a model commit") }
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - 80 * 50 * 6) < 0.05 else {
                throw fail("blank sketch extrude failed: \(failure ?? "\(committed.volume)")")
            }

            guard committed.id == shownID, committed.revision == frozenRevision + 1,
                  await session.historyStats().steps == initialSteps + 1 else {
                throw fail("extrusion did not consume its exact preview once")
            }
            try await verifyExtrusionRoundTrip(rectangle)

            if let mesh = committed.mesh {
                let after = camera.project(.zero, mesh: mesh, viewport: canvasSize)
                guard hypot(before.x - after.x, before.y - after.y) < 0.01 else {
                    throw fail("commit shifted the world")
                }
            }

            begin(.move)
            pointMove = true
            guard let corners = committed.mesh?.metrics.filter({ $0.kind == PickKind.vertex.rawValue }),
                  let first = corners.first, let last = corners.last else { throw fail("move references") }
            let source = PickID(UInt32(first.body),UInt32(first.element))
            pickMovePoint(source)
            pickMovePoint(source)
            guard pointMove, edit?.vector == .zero else { throw fail("accepted zero move") }
            pickMovePoint(PickID(UInt32(last.body),UInt32(last.element)))
            let expectedShift = SIMD3(last.x-first.x,last.y-first.y,last.z-first.z)
            guard !pointMove, edit?.vector == expectedShift else { throw fail("point displacement") }
            moveAxis(1,nil)
            moveAxis(1,4)
            guard edit?.vector == expectedShift + SIMD3(0,4,0) else { throw fail("axis displacement") }
            moveAxis(1,0)
            guard edit?.vector == expectedShift else { throw fail("axis cancel") }
            cancelEditCommand()

            // 3. Top-face & side-face sketch via the real Sketch rail entry:
            //    selecting any planar solid face and tapping "草图" must enter
            //    sketch directly on that face (without being hijacked by XY/XZ/YZ).
            guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("no top face after extrude")
            }
            let body = UInt32(top.body)
            if let side = committed.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.body == body && abs($0.nx) > 0.99
            }) {
                let sideID = PickID(body, UInt32(side.element))
                selection.kind = .face
                selection.multiple = false
                selection.ids = [sideID]
                triggerSketchTool()
                for _ in 0..<40 where draft == nil {
                    try await Task.sleep(nanoseconds: 25_000_000)
                }
                guard let sideDraft = draft, sideDraft.planeIndex == 3, sideDraft.support == sideID,
                      !sketchPlaneMode else {
                    throw fail("side-face sketch entry via Sketch tool failed")
                }
                completeSketch()
            }
            let topID = PickID(body, UInt32(top.element))
            selection.kind = .face
            selection.multiple = false
            selection.ids = [topID]
            triggerSketchTool()
            for _ in 0..<40 where draft == nil {
                try await Task.sleep(nanoseconds: 25_000_000)
            }
            guard var hole = draft, hole.planeIndex == 3, hole.support == topID, !sketchPlaneMode else {
                throw fail("top-face sketch was not started via Sketch tool")
            }
            hole.addCircle(center: SketchUV(u: 40, v: 25), radius: 5)
            draft = hole
            lastStableDraft = hole
            persistStroke(hole)
            guard await waitForIdle(), failure == nil, let storedHole = draft,
                  storedHole.id != 0, storedHole.ready, storedHole.planeIndex == 3 else {
                throw fail("face circle was not persisted: \(failure ?? "not ready")")
            }

            // 4. Through cut from the face sketch via the 3D region-selection
            //    path: exit the sketch, pick its projected closed region, then
            //    begin the through cut on that region.
            exitSketch()
            guard draft == nil, regionSketchID == storedHole.id else {
                throw fail("exit sketch did not enter 3D region selection")
            }
            guard let pickedHole = committed.sketches.first(where: { $0.id == storedHole.id }),
                  let pickedProfile = pickedHole.profiles.firstIndex(where: { $0.isCircle }) else {
                throw fail("exited sketch region was not found")
            }
            regionSketch = pickedHole
            regionProfile = pickedProfile
            beginRegion(.cut)
            let baseRevision = committed.revision
            let yawBeforeEdit = camera.yaw, tiltBeforeEdit = camera.tilt
            // Explicit region .cut keeps .cut and removes depth |amount| along
            // -normal into the target regardless of signed slider direction.
            for distance in [2.0, -2.0] {
                changeDistance(distance)
                guard let test = edit, test.op == .cut,
                      test.body == Int32(body), inlineDistance else { throw fail("cut op changed") }
                let result = try await session.apply(test, revision: baseRevision, preview: true)
                guard abs(result.volume - (24000 - 2 * 25 * Double.pi)) < 0.05,
                      committed.revision == baseRevision else { throw fail("cut preview volume") }
            }
            // Face-anchored signed extrusion (IPAD-003): negative direction cuts
            // into the face, positive direction joins material.
            edit = ModelEdit(op: .join, body: Int32(body), face: Int32(top.element),
                             sketchId: pickedHole.id, contour: pickedProfile, amount: 2)
            for distance in [2.0, -2.0] {
                changeDistance(distance)
                guard let test = edit, test.op == (distance < 0 ? .cut : .join),
                      test.body == Int32(body), inlineDistance else { throw fail("signed extrusion direction") }
                let result = try await session.apply(test, revision: baseRevision, preview: true)
                guard abs(result.volume - (24000 + distance * 25 * Double.pi)) < 0.05,
                      committed.revision == baseRevision else { throw fail("signed extrusion volume") }
            }
            edit = ModelEdit(op: .join, body: Int32(body), sketchId: pickedHole.id,
                             contour: pickedProfile, amount: 2)
            setRegionOp(.join)
            changeDistance(2)
            guard let joinTest = edit, joinTest.op == .join else { throw fail("join op not preserved") }
            let joinPreview = try await session.apply(joinTest, revision: baseRevision, preview: true)
            guard abs(joinPreview.volume - (24000 + 2 * 25 * Double.pi)) < 0.05 else { throw fail("join preview volume") }
            cancelEditCommand()
            guard camera.yaw == yawBeforeEdit, camera.tilt == tiltBeforeEdit else { throw fail("extrude preview reset camera") }
            beginRegion(.through)
            guard let cutCommand = edit, cutCommand.op == .through,
                  cutCommand.sketchId == storedHole.id, cutCommand.contour == pickedProfile,
                  cutCommand.body == Int32(body) else {
                throw fail("through command was not prepared: \(failure ?? "wrong target")")
            }
            // As with the extrusion and fillet probes, drive preview directly.
            // SwiftUI may coalesce the preceding cancel and region changes.
            updateModelPreview(cutCommand)
            guard await waitForModelPreview(cutCommand), committed.revision == baseRevision else {
                throw fail("through preview failed: \(failure ?? "timeout or revision change")")
            }
            runModel(cutCommand)
            let expectedHole = 6 * (4000 - 25 * Double.pi)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - expectedHole) < 0.05 else {
                throw fail("through cut failed: \(failure ?? "\(committed.volume)")")
            }
            if let curved = committed.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.body == body && ($0.nx * $0.nx + $0.ny * $0.ny + $0.nz * $0.nz) < 0.01
            }) {
                let curvedID = PickID(body, UInt32(curved.element))
                selection.kind = .face
                selection.multiple = false
                selection.ids = [curvedID]
                triggerSketchTool()
                guard draft == nil, sketchPlaneMode, failure != nil else {
                    throw fail("curved face should fall back to plane selection with guidance")
                }
                sketchPlaneMode = false
                failure = nil
                selection.ids = []
            }

            // 5. Select the four outer vertical edges from the scene and fillet.
            guard let cutMesh = committed.mesh,
                  let lines = cutMesh.buffers["segments"], let refs = cutMesh.buffers["edges"] else {
                throw fail("no scene buffers after cut")
            }
            var edgeIDs = Set<UInt32>()
            for i in 0..<(refs.count / 8) {
                func coord(_ j: Int) -> Float {
                    lines.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: i * 24 + j * 4, as: Float.self) }
                }
                if (coord(0) == 0 || coord(0) == 80) && abs(coord(2) - coord(5)) > 5.99 {
                    edgeIDs.insert(refs.withUnsafeBytes {
                        $0.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                    })
                }
            }
            guard edgeIDs.count == 4 else { throw fail("expected four outer vertical edges, got \(edgeIDs.count)") }
            selection.kind = .edge
            selection.ids = [PickID(body,edgeIDs.min()!)]
            begin(.rotateEdge)
            guard var turn = edit, turn.op == .rotateEdge else { throw fail("edge rotation selection") }
            turn.amount = 90
            edit = turn
            updateModelPreview(turn)
            guard await waitForModelPreview(turn), let turned = preview,
                  abs(turned.volume-expectedHole) < 0.05,
                  turned.items.contains(where: { $0.operation == .rotateEdge && abs($0.amount-90)<1e-6 })
            else { throw fail("edge rotation preview") }
            var missing = selection
            missing.ids = []
            syncSelectionToEdit(missing)
            guard preview == nil, !modelConfirmEnabled(turn), edit?.data.isEmpty == true else {
                throw fail("edge rotation lost axis")
            }
            cancelEditCommand()
            startEdgeTool(.fillet)
            for edge in edgeIDs.sorted() { selection.canvasTap((PickID(body, edge), .edge), pencil:true) }
            guard selection.ids.count == 4, selection.multiple else { throw fail("edge multi-select") }
            begin(.fillet)
            guard var fillet = edit, fillet.data.count == 4 else {
                throw fail("fillet command did not receive four edges")
            }
            fillet.amount = 3
            let beforeDrag = await session.historyStats().steps
            for operation in [Operation.chamfer, .fillet] {
                var valid = fillet
                valid.op = operation
                edit = valid
                updateModelPreview(valid)
                guard await waitForModelPreview(valid) else { throw fail("edge preview missing") }
                edgeDragging = true
                var oversized = valid
                oversized.amount = 100
                edit = oversized
                updateModelPreview(oversized)
                await editor.previews.model?.value
                guard failure != nil, previewedEdit == valid, preview != nil else {
                    throw fail("invalid drag did not retain last valid edge preview")
                }
                edit = valid
                updateModelPreview(valid)
                finishEdgeDrag()
                guard await waitForModelPreview(valid), await session.historyStats().steps == beforeDrag else {
                    throw fail("edge snap-back stayed invalid or changed history")
                }
            }
            let filletTheme = appTheme
            let filletCamera = camera
            let filletRevision = committed.revision
            let filletSelection = selection.ids
            let filletSteps = await session.historyStats().steps
            let filletPreviewVolume = preview?.volume
            appTheme = AppThemePreference.light.rawValue
            syncAppearance()
            guard preview != nil, edit?.amount == 3, committed.revision == filletRevision,
                  camera.yaw == filletCamera.yaw, camera.tilt == filletCamera.tilt,
                  selection.ids == filletSelection, await session.historyStats().steps == filletSteps,
                  preview?.volume == filletPreviewVolume, SketchStyle.appearance == .light else {
                throw fail("appearance switch changed fillet preview, camera or history")
            }
            appTheme = filletTheme
            syncAppearance()
            runModel(fillet)
            let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi)
            guard await waitForIdle(), failure == nil, committed.bodies.count == 1,
                  abs(committed.volume - expected) < 0.05 else {
                throw fail("four-edge fillet failed: \(failure ?? "\(committed.volume)")")
            }

            // 6. Measure thickness across top/bottom faces and the hole diameter.
            guard let finalMesh = committed.mesh,
                  let topFace = finalMesh.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }),
                  let bottomFace = finalMesh.metrics.first(where: { $0.kind == 0 && $0.nz < -0.99 }),
                  let holeEdge = finalMesh.metrics.first(where: { $0.kind == 1 && abs($0.diameter - 10) < 0.01 }) else {
                throw fail("final measurement metrics missing")
            }
            let cap = faceCommand(ModelEdit(op: .pushPull, body: Int32(body),
                                            face: Int32(topFace.element), amount: 2))
            let bottom = faceCommand(ModelEdit(op: .pushPull, body: Int32(body),
                                               face: Int32(bottomFace.element), amount: 2))
            guard cap.capFeature != 0, cap.amount == 8, cap.faceDisplacement == 2,
                  bottom.capFeature == 0 else { throw fail("extrusion cap selection") }
            let resized = try await session.apply(cap, revision: committed.revision, preview: true)
            guard resized.items.count == committed.items.count,
                  resized.items.contains(where: { $0.feature == cap.capFeature && $0.operation == .extrude && $0.amount == 8 }),
                  abs(resized.volume - expected * 8 / 6) < 0.05 else {
                throw fail("resize filleted extrusion through face handle")
            }
            await session.discard()
            var span = Selection()
            span.kind = .face
            span.ids = [PickID(UInt32(topFace.body), UInt32(topFace.element)),
                        PickID(UInt32(bottomFace.body), UInt32(bottomFace.element))]
            guard finalMesh.measurement(span, digits: 3).contains("6.000 mm") else {
                throw fail("thickness measurement failed: \(finalMesh.measurement(span, digits: 3))")
            }
            var diameter = Selection()
            diameter.kind = .edge
            diameter.ids = [PickID(UInt32(holeEdge.body), UInt32(holeEdge.element))]
            guard finalMesh.measurement(diameter, digits: 3).contains("Ø10.000 mm") else {
                throw fail("hole diameter measurement failed: \(finalMesh.measurement(diameter, digits: 3))")
            }

            // 7. Undo/redo the fillet as a single step.
            runModel(ModelEdit(op: .undo))
            guard await waitForIdle(), failure == nil, abs(committed.volume - expectedHole) < 0.05 else {
                throw fail("fillet undo failed: \(failure ?? "\(committed.volume)")")
            }
            runModel(ModelEdit(op: .redo))
            guard await waitForIdle(), failure == nil, abs(committed.volume - expected) < 0.05 else {
                throw fail("fillet redo failed: \(failure ?? "\(committed.volume)")")
            }

            // 8. Save/reopen and verify the same geometry survives.
            let saved = try await session.save("通用建模A-\(run.uuidString.prefix(8))", diskRevision: nil)
            let deliveryA = DocumentSession()
            let (reopened, _) = try await deliveryA.load(saved)
            guard reopened.bodies.count == 1, abs(reopened.volume - expected) < 0.05 else {
                throw fail("general project reopen failed: \(reopened.volume)")
            }

            // 9. Export STEP and STL from the general project.
            let step = try await deliveryA.export("通用建模A", format: "step")
            let stl = try await deliveryA.export("通用建模A", format: "stl")
            let roundStep = try await DocumentSession().importStep(from: step)
            let roundMesh = try await DocumentSession().importSTL(from: stl)
            guard roundStep.bodies.count == 1, abs(roundStep.volume - expected) < 0.05,
                  roundMesh.bodies.count == 1, abs(roundMesh.volume - expected) < expected * 0.002 else {
                throw fail("A delivery readback")
            }
            let fm = FileManager.default
            guard fm.fileExists(atPath: step.path), fm.fileExists(atPath: stl.path),
                  ((try? Data(contentsOf: step))?.count ?? 0) > 0,
                  ((try? Data(contentsOf: stl))?.count ?? 0) > 0 else {
                throw fail("general project export artifacts missing")
            }
            // Stable paths for the host-side independent slicer readback.
            let qaSTL = fm.temporaryDirectory.appendingPathComponent("general-modeling-A.stl")
            let qaSTEP = fm.temporaryDirectory.appendingPathComponent("general-modeling-A.step")
            try? fm.removeItem(at: qaSTL)
            try? fm.removeItem(at: qaSTEP)
            try fm.copyItem(at: stl, to: qaSTL)
            try fm.copyItem(at: step, to: qaSTEP)

            // 10. C failure/restore: an over-large fillet must be refused with
            //     the committed history untouched.
            let beforeInvalid = committed
            let invalid = ModelEdit(op: .fillet, body: Int32(body), amount: 100,
                                    data: edgeIDs.sorted().map { Double($0) })
            edit = invalid
            updateModelPreview(invalid)
            _ = await waitForModelPreview(invalid)
            let stepsBeforeInvalid = await session.historyStats().steps
            runModel(invalid)
            let invalidIdle = await waitForIdle()
            let stepsAfterInvalidRun = await session.historyStats().steps
            guard invalidIdle, failure != nil,
                  committed.revision == beforeInvalid.revision,
                  committed.items.count == beforeInvalid.items.count,
                  abs(committed.volume - expected) < 0.05,
                  stepsAfterInvalidRun == stepsBeforeInvalid,
                  edit == invalid else {
                throw fail("over-large fillet was not safely refused: \(failure ?? "no error")")
            }
            cancelEditCommand()
            failure = nil

            // 11. A valid edit auto-checkpoints; a new session can recover and
            //     export the recovered state as after a force quit.
            guard let pullFace = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                throw fail("no top face for C push-pull")
            }
            let push = ModelEdit(op: .pushPull, body: Int32(pullFace.body),
                                 face: Int32(pullFace.element), amount: 1)
            let saveStart = Date()
            edit = push
            updateModelPreview(push)
            guard await waitForModelPreview(push) else { throw fail("C push preview missing") }
            runModel(push)
            let raisedExpected = expected * 7 / 6
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - raisedExpected) < 0.05 else {
                throw fail("C valid push-pull failed: \(failure ?? "\(committed.volume)")")
            }
            let autoSaveSeconds = Date().timeIntervalSince(saveStart)
            guard autoSaveSeconds < 5 else {
                throw fail("C auto-save exceeded 5 seconds: \(autoSaveSeconds)")
            }
            let snapshots = try await session.snapshots()
            guard let recovery = snapshots.first else { throw fail("C recovery snapshot missing") }
            let recoverySession = DocumentSession()
            let (recovered, _) = try await recoverySession.load(recovery)
            guard recovered.bodies.count == 1, abs(recovered.volume - raisedExpected) < 0.05 else {
                throw fail("C recovery readback failed: \(recovered.volume)")
            }
            let recoveredStep = try await recoverySession.export("通用建模C-恢复", format: "step")
            guard fm.fileExists(atPath: recoveredStep.path),
                  ((try? Data(contentsOf: recoveredStep))?.count ?? 0) > 0 else {
                throw fail("C recovered export missing")
            }

            let betaModelSuffix: String
            do {
                betaModelSuffix = try await verifyBetaPreviewAndHistory()
            } catch {
                writeGeneralModelingReport("FAIL generalModeling beta integration: \(error.localizedDescription)", run: run)
                return
            }
            writeGeneralModelingReport(
                "PASS generalModeling freeBlank=1 extrude=1 liveExtrude=1 signedExtrude=1 exactExtrude=1 extrusionRoundTrip=1 historyBranch=1 pointMove=1 axisMove=1 rotateEdge=1 revolveHistory=1 axisClear=1 cancelPreview=1 fixedCamera=1 faceSketch=1 through=1 fillet=1 " +
                "measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 " +
                "invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 " +
                "autoSaveSeconds=\(String(format: "%.3f", autoSaveSeconds)) volume=\(expected) " + betaModelSuffix, run: run)
        } catch {
            writeGeneralModelingReport("FAIL generalModeling \(error.localizedDescription)", run: run)
        }
    }

    /// B sample: import an inch STEP plate (2 x 1 x 0.25 in), confirm mm
    /// dimensions, copy it, cut a through slot on the copy, hide the original,
    /// export only the new visible body and confirm the source file is read-only.
    func stepImportSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.StepImport", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = DocumentSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let sourceBefore = try Data(contentsOf: fixture)
            let plate = 50.8 * 25.4 * 6.35
            let importedState = try await session.importStep(from: fixture)
            committed = importedState
            guard importedState.bodies.count == 1,
                  abs(importedState.volume - plate) < 0.05,
                  let importedMesh = importedState.mesh,
                  let vertexData = importedMesh.buffers["vertices"] else {
                throw fail("inch STEP import failed: \(importedState.bodies.count), \(importedState.volume)")
            }
            var low = SIMD3<Double>(repeating: .infinity)
            var high = SIMD3<Double>(repeating: -.infinity)
            vertexData.withUnsafeBytes { raw in
                let values = raw.bindMemory(to: Float.self)
                for i in stride(from: 0, to: values.count, by: 3) {
                    let x = Double(values[i]), y = Double(values[i + 1]), z = Double(values[i + 2])
                    low.x = min(low.x, x); low.y = min(low.y, y); low.z = min(low.z, z)
                    high.x = max(high.x, x); high.y = max(high.y, y); high.z = max(high.z, z)
                }
            }
            guard abs((high.x - low.x) - 50.8) < 0.01,
                  abs((high.y - low.y) - 25.4) < 0.01,
                  abs((high.z - low.z) - 6.35) < 0.01 else {
                throw fail("inch unit conversion bounds wrong: \(high - low)")
            }
            guard try Data(contentsOf: fixture) == sourceBefore else {
                throw fail("source STEP file changed during import")
            }

            // Copy the original body 60 mm to the right and cut a 20 x 5 slot
            // through the copy only.
            guard await selfCheckPreviewAndCommit(ModelEdit(op: .copy, body: 1, vector: SIMD3(60, 0, 0))),
                  failure == nil, committed.bodies.count == 2,
                  abs(committed.volume - 2 * plate) < 0.05 else {
                throw fail("STEP body copy failed: \(failure ?? "\(committed.volume)")")
            }
            let copyBody = committed.bodies.map(\.body).max() ?? 0
            guard copyBody != 1,
                  let top = committed.mesh?.metrics.first(where: {
                      $0.kind == 0 && $0.nz > 0.99 && $0.body == UInt32(copyBody)
                  }) else {
                throw fail("copied body top face missing")
            }
            startFace(PickID(UInt32(top.body), UInt32(top.element)))
            guard var slot = draft, slot.planeIndex == 3 else {
                throw fail("slot face sketch was not started")
            }
            let corners = [SketchUV(u: 62, v: 2), SketchUV(u: 82, v: 2),
                           SketchUV(u: 82, v: 7), SketchUV(u: 62, v: 7),
                           SketchUV(u: 62, v: 2)]
            for (a, b) in zip(corners, corners.dropFirst()) {
                slot.addSegment(from: a, to: b, through: nil)
            }
            guard slot.ready else { throw fail("slot rectangle was not closed") }
            draft = slot
            lastStableDraft = slot
            persistStroke(slot)
            guard await waitForIdle(), failure == nil, let storedSlot = draft, storedSlot.id != 0 else {
                throw fail("slot sketch was not persisted: \(failure ?? "not ready")")
            }
            begin(.through)
            guard let cut = edit, cut.sketchId == storedSlot.id else {
                throw fail("slot through command was not prepared")
            }
            guard await selfCheckPreviewAndCommit(cut) else { throw fail("slot through preview/commit failed") }
            let slotVolume = 20 * 5 * 6.35
            guard await waitForIdle(), failure == nil,
                  abs(committed.volume - (2 * plate - slotVolume)) < 0.05 else {
                throw fail("slot cut failed: \(failure ?? "\(committed.volume)")")
            }

            // Hide the original and export only the new visible body.
            runModel(ModelEdit(op: .visibility, body: 1))
            guard await waitForIdle(), failure == nil,
                  abs((committed.bodies.first(where: { $0.body == 1 })?.amount ?? 1)) < 0.5 else {
                throw fail("original body was not hidden")
            }
            let savedB = try await session.save("B-" + run.uuidString, diskRevision: nil)
            let deliveryB = DocumentSession()
            let (reopenedB, _) = try await deliveryB.load(savedB)
            guard reopenedB.bodies.count == 2, abs(reopenedB.volume - (2 * plate - slotVolume)) < 0.05,
                  abs((reopenedB.bodies.first(where: { $0.body == 1 })?.amount ?? 1)) < 0.5 else {
                throw fail("B round-trip visibility or volume")
            }
            let exported = try await deliveryB.export("B-新实体", format: "step")
            let meshB = try await deliveryB.export("B-新实体", format: "stl")
            let roundMesh = try await DocumentSession().importSTL(from: meshB)
            guard roundMesh.bodies.count == 1, abs(roundMesh.volume - (plate - slotVolume)) < 0.05 else {
                throw fail("B mesh readback")
            }
            let qaMesh = FileManager.default.temporaryDirectory.appendingPathComponent("step-import-B.stl")
            try? FileManager.default.removeItem(at: qaMesh)
            try FileManager.default.copyItem(at: meshB, to: qaMesh)
            let qaB = FileManager.default.temporaryDirectory.appendingPathComponent("step-import-B.step")
            try? FileManager.default.removeItem(at: qaB)
            try FileManager.default.copyItem(at: exported, to: qaB)
            let check = DocumentSession()
            let checkState = try await check.importStep(from: exported)
            guard checkState.bodies.count == 1,
                  abs(checkState.volume - (plate - slotVolume)) < 0.05 else {
                throw fail("only-new-body export failed: \(checkState.bodies.count), \(checkState.volume)")
            }
            guard try Data(contentsOf: fixture) == sourceBefore else {
                throw fail("source STEP file changed after export")
            }

            // A two-solid inch STEP expands into two independent bodies, with
            // each solid's placement and millimetre size preserved.
            guard let pairFixture = SelfTestFixture.url(named: "inch-pair", ext: "step") else {
                throw fail("bundled inch-pair.step missing")
            }
            let pairBefore = try Data(contentsOf: pairFixture)
            let pairSession = DocumentSession()
            let pairState = try await pairSession.importStep(from: pairFixture)
            let secondPart = 25.4 * 12.7 * 6.35
            let pairVolume = plate + secondPart
            guard pairState.bodies.count == 2,
                  pairState.items.filter({ $0.feature == 0 }).count == 2,
                  pairState.mesh != nil,
                  abs(pairState.volume - pairVolume) < 0.05,
                  try Data(contentsOf: pairFixture) == pairBefore else {
                throw fail("two-solid STEP import failed: \(pairState.bodies.count), \(pairState.volume)")
            }
            writeStepImportReport(
                "PASS stepImport roundTrip=1 stl=1 unitMM=1 bounds=1 sourceUnchanged=1 copy=1 slot=1 hidden=1 " +
                "onlyNewExport=1 exportBodies=1 multiImport=1 multiBodies=2 multiVolume=\(pairVolume) " +
                "volume=\(plate) newBody=\(plate - slotVolume)", run: run)
        } catch {
            writeStepImportReport("FAIL stepImport \(error.localizedDescription)", run: run)
        }
    }

    /// Runs in a fresh process after --verify-general-modeling has left a
    /// checkpoint on disk. Restores the recovery snapshot through the same
    /// loadProject path as the recovery menu and exports it.
    func recoveryResumeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.CrashResume", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            committed = PlateState()
            session = DocumentSession()
            file = nil
            diskRevision = nil
            free = true
            draft = nil
            lastStableDraft = nil
            edit = nil
            preview = nil
            busy = false
            failure = nil
            selection = Selection()
            let snapshots = try await session.snapshots()
            guard let recovery = snapshots.first else { throw fail("no recovery snapshot on disk") }
            try await loadProject(recovery)
            let expected = 6 * (4000 - (4 - Double.pi) * 9 - 25 * Double.pi) * 7 / 6
            guard committed.bodies.count == 1,
                  abs(committed.volume - expected) < 0.05,
                  file == nil, draft == nil else {
                throw fail("recovery load mismatch: \(committed.volume), bodies=\(committed.bodies.count)")
            }
            let exported = try await session.export("强退恢复-通用建模", format: "step")
            let check = try await DocumentSession().importStep(from: exported)
            guard check.bodies.count == 1, abs(check.volume - expected) < 0.05 else {
                throw fail("recovery export readback failed: \(check.volume)")
            }
            let root = try ProjectStorage.directory()
            guard root.lastPathComponent == run.uuidString,
                  root.deletingLastPathComponent().lastPathComponent == ".tests" else { throw fail("test isolation") }
            let pair = try ProjectStorage.Checkpoint(recovery)
            let original = try Data(contentsOf: recovery)
            let metadata = try Data(contentsOf: pair.sidecar)
            let source = await session.documentID()
            let restored = try await session.saveAs("Recovered-" + UUID().uuidString,
                                                    sourceID: source, revision: committed.revision)
            let trial = DocumentSession()
            let (opened, _) = try await trial.load(restored)
            let identity = await trial.documentID()
            guard identity != source, identity == (await session.documentID()),
                  abs(opened.volume - expected) < 0.05 else { throw fail("independent save") }

            let other = DocumentSession()
            let sample = try await other.apply(ModelEdit(op: .extrude, amount: 12.5,
                                                        data: [100, 100, 10, 8]), revision: 0)
            let folder = root.appendingPathComponent(UUID().uuidString)
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
            let twin = folder.appendingPathComponent(restored.lastPathComponent)
            _ = try await other.save(to: twin, diskRevision: nil)
            let otherID = await other.documentID()
            guard otherID != identity else { throw fail("duplicate identity") }
            var aliasMatches = 0
            for _ in 0..<3 {
                for (url, id, volume) in [(restored, identity, expected), (twin, otherID, sample.volume)] {
                    let baseline = try Data(contentsOf: url)
                    try await loadProject(url)
                    let loaded = committed
                    guard file == url, await session.documentID() == id, abs(loaded.volume - volume) < 0.05,
                          let top = loaded.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                        throw fail("switch identity or geometry")
                    }
                    let push = ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 1)
                    let changed = try await session.apply(push, revision: loaded.revision)
                    committed = changed
                    guard abs(changed.volume - volume) > 0.05 else { throw fail("resume edit") }
                    await checkpoint()
                    guard !recoveryFailed, recoveryRevision == changed.revision,
                          let first = await session.recoverySnapshotURL() else { throw fail("missing checkpoint") }
                    let checkpoint = try ProjectStorage.Checkpoint(first)
                    guard checkpoint.metadata.documentId == id, checkpoint.intact() else { throw fail("pair identity") }
                    try FileManager.default.removeItem(at: checkpoint.sidecar)
                    await self.checkpoint()
                    guard !recoveryFailed, let second = await session.recoverySnapshotURL(), second != first,
                          try ProjectStorage.Checkpoint(second).intact(),
                          FileManager.default.fileExists(atPath: first.path) else { throw fail("stale cache") }
                    preview = changed
                    NotificationCenter.default.post(name: UIApplication.didReceiveMemoryWarningNotification, object: nil)
                    await Task.yield()
                    guard preview == nil, committed.id == changed.id else { throw fail("memory warning") }
                    handleDocumentPhase(.background)
                    guard returnedFromBackground else { throw fail("background") }
                    handleDocumentPhase(.active)
                    guard showHome, !returnedFromBackground else { throw fail("resume lifecycle") }
                    guard file == url else { throw fail("resume project URL") }
                    guard await session.documentID() == id else { throw fail("resume identity") }
                    guard recoveryRevision == changed.revision else { throw fail("resume revision") }
                    guard let listed = recoveries.first(where: { sameFilePath($0, second) }) else {
                        throw fail("resume missing from list of \(recoveries.count)")
                    }
                    let listedPair = try ProjectStorage.Checkpoint(listed)
                    guard listedPair.metadata.documentId == id,
                          UInt64(listedPair.metadata.revision) == changed.revision,
                          listedPair.intact() else { throw fail("resume checkpoint mismatch") }
                    if listed != second { aliasMatches += 1 }
                    let undone = try await session.apply(ModelEdit(op: .undo), revision: changed.revision)
                    committed = undone
                    guard abs(undone.volume - volume) < 0.05, await session.canRedoNow(),
                          try Data(contentsOf: url) == baseline else { throw fail("switch undo or baseline") }
                }
            }
            guard try Data(contentsOf: recovery) == original, try Data(contentsOf: pair.sidecar) == metadata else {
                throw fail("recovery source changed")
            }
            writeCrashResumeReport(
                "PASS crashResume recovered=1 volume=\(expected) export=1 saveAs=1 reopen=1 edit=1 switches=6 aliases=\(aliasMatches)", run: run)
        } catch {
            writeCrashResumeReport("FAIL crashResume \(error.localizedDescription)", run: run)
        }
    }

    /// One general extrude followed by 30 real push-pull commits, 30 undos
    /// and 30 redos. This checks history depth on the real document path; it
    /// is a synthetic depth test, not a 30-minute human editing session.
    func undoDepthSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.UndoDepth", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        do {
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            committed = PlateState()
            session = DocumentSession()
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            var rectangle = makeDraft(plane: 0)
            let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                          SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50),
                          SketchUV(u: 0, v: 0)]
            for (a, b) in zip(points, points.dropFirst()) {
                rectangle.addSegment(from: a, to: b, through: nil)
            }
            guard rectangle.ready else { throw fail("undo-depth rectangle not closed") }
            draft = rectangle
            lastStableDraft = rectangle
            persistStroke(rectangle)
            guard await waitForIdle(), failure == nil, draft?.id != 0 else {
                throw fail("undo-depth rectangle persist failed")
            }
            begin(.extrude)
            guard let extrude = edit else { throw fail("undo-depth extrude missing") }
            guard await selfCheckPreviewAndCommit(extrude),
                  failure == nil, abs(committed.volume - 24000) < 0.05 else {
                throw fail("undo-depth base extrude failed: \(failure ?? "\(committed.volume)")")
            }
            let editingStart = Date()
            for step in 1...30 {
                guard let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) else {
                    throw fail("undo-depth top face missing at edit \(step)")
                }
                let push = ModelEdit(op: .pushPull, body: Int32(top.body),
                                     face: Int32(top.element), amount: 1)
                guard await selfCheckPreviewAndCommit(push) else {
                    throw fail("undo-depth push preview/commit failed at \(step): \(failure ?? "none")")
                }
                let expected = 80 * 50 * (6 + Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth edit \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            let editsDone = Date()
            guard committed.canUndo else { throw fail("undo-depth has no undo after edits") }
            for step in 1...30 {
                runModel(ModelEdit(op: .undo))
                let expected = 80 * 50 * (36 - Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth undo \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            guard committed.canRedo else { throw fail("undo-depth has no redo after 30 undos") }
            for step in 1...30 {
                runModel(ModelEdit(op: .redo))
                let expected = 80 * 50 * (6 + Double(step))
                guard await waitForIdle(), failure == nil,
                      abs(committed.volume - expected) < 0.1 else {
                    throw fail("undo-depth redo \(step) failed: \(failure ?? "\(committed.volume)")")
                }
            }
            let redoDone = Date()
            guard abs(committed.volume - 144000) < 0.1 else {
                throw fail("undo-depth final volume wrong: \(committed.volume)")
            }
            writeUndoDepthReport(
                "PASS undoDepth edits=30 undo=30 redo=30 volume=144000 " +
                "editSeconds=\(String(format: "%.2f", editsDone.timeIntervalSince(editingStart))) " +
                "undoRedoSeconds=\(String(format: "%.2f", redoDone.timeIntervalSince(editsDone)))", run: run)
        } catch {
            writeUndoDepthReport("FAIL undoDepth \(error.localizedDescription)", run: run)
        }
    }

}
#endif
#endif
