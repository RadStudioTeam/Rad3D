// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import simd
import Darwin
import UIKit

#if !UI_PREVIEW
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
// The second tick after mounting bounds a refresh opportunity.
@MainActor
final class ProgressDisplayProbe: NSObject {
    private var first = true
    static func start() {
        let link = CADisplayLink(target: ProgressDisplayProbe(), selector: #selector(tick(_:)))
        link.add(to: .main, forMode: .common)
    }
    @objc private func tick(_ link: CADisplayLink) {
        if first { first = false; return }
        link.invalidate()
        if ViewportFrameProbe.trackFeedback {
            ViewportFrameProbe.feedbackFrame = ProcessInfo.processInfo.systemUptime
        }
    }
}

@MainActor
private final class MainLoopProbe {
    private var last = ProcessInfo.processInfo.systemUptime
    private(set) var maxGap = 0.0
    func sample() {
        let now = ProcessInfo.processInfo.systemUptime
        maxGap = max(maxGap, now - last)
        last = now
    }
    func run() async {
        while !Task.isCancelled {
            try? await Task.sleep(nanoseconds: 16_000_000)
            sample()
        }
    }
}

extension ContentView {
    /// Q01-first probe: drive real SwiftUI camera updates on the 3D viewport
    /// and sample timestamps from actual MTKView draw calls. Uses the small
    /// imported inch plate, not a 100k-triangle model or real touch input.
    func frameRateSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.FrameRate", code: 1,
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
            let importStart = Date()
            let state = try await session.importStep(from: fixture)
            let importSeconds = Date().timeIntervalSince(importStart)
            committed = state
            draft = nil
            lastStableDraft = nil
            camera = Camera()
            await frameRateAnimation()
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last,
                  last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls during 3 seconds")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            writeFrameRateReport(
                "PASS frameRate frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "seconds=\(String(format: "%.2f", last - first)) " +
                "importSeconds=\(String(format: "%.2f", importSeconds)) " +
                "bodies=\(committed.bodies.count) smallModel=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeFrameRateReport("FAIL frameRate \(error.localizedDescription)", run: run)
        }
    }

    /// Q01 first large-model probe: generate a ~100k-triangle closed sphere
    /// STL, import it as a mesh body, then measure actual MTKView draws while
    /// the synthetic camera rotates for the configured duration (default 60 s).
    func frameRateLargeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.FrameRateLarge", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        var temporary: URL?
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
            draft = nil
            lastStableDraft = nil
            let duration = min(120, max(5, Double(ProcessInfo.processInfo.environment["RAD3D_FRAME_SECONDS"] ?? "") ?? 60))
            let generated = try makeHighPolySphereSTL(run: run)
            temporary = generated.url
            let importStart = Date()
            let state = try await session.importSTL(from: generated.url)
            let importSeconds = Date().timeIntervalSince(importStart)
            guard state.bodies.count == 1 else {
                throw fail("expected one imported mesh body, got \(state.bodies.count)")
            }
            let triangles = (state.mesh?.buffers["vertices"]?.count ?? 0) / 36
            guard triangles >= 99_000 else {
                throw fail("high-poly mesh lost triangles: \(triangles) (generated \(generated.triangles))")
            }
            committed = state
            camera = Camera()
            await frameRateAnimation(duration: duration)
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last,
                  last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls during \(Int(duration)) seconds")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            writeFrameRateReport(
                "PASS frameRateLarge triangles=\(triangles) generated=\(generated.triangles) " +
                "frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "seconds=\(String(format: "%.2f", last - first)) " +
                "importSeconds=\(String(format: "%.2f", importSeconds)) " +
                "bodies=1 target=100000 syntheticCamera=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeFrameRateReport("FAIL frameRateLarge \(error.localizedDescription)", run: run)
        }
        if let temporary { try? FileManager.default.removeItem(at: temporary) }
    }

    /// Binary STL UV sphere with exactly 2 * latitude * longitude triangles.
    /// The default 200 x 250 gives 100,000 triangles at radius 30 mm.
    func makeHighPolySphereSTL(run: UUID, latitude: Int = 200,
                                      longitude: Int = 250,
                                      radius: Double = 30) throws -> (url: URL, triangles: Int) {
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("q01-sphere-\(run.uuidString).stl")
        let count = latitude * longitude * 2
        var data = Data(capacity: 84 + count * 50)
        data.append(Data(count: 80))
        var headerCount = UInt32(count)
        withUnsafeBytes(of: &headerCount) { data.append(contentsOf: $0) }
        func point(_ lat: Int, _ lon: Int) -> (Double, Double, Double) {
            let theta = Double(lat) / Double(latitude) * .pi
            let phi = Double(lon % longitude) / Double(longitude) * 2 * .pi
            return (radius * sin(theta) * cos(phi),
                    radius * sin(theta) * sin(phi),
                    radius * cos(theta))
        }
        func appendFloat(_ value: Double) {
            var f = Float(value)
            withUnsafeBytes(of: &f) { data.append(contentsOf: $0) }
        }
        for lat in 0..<latitude {
            for lon in 0..<longitude {
                let a = point(lat, lon)
                let b = point(lat + 1, lon)
                let c = point(lat + 1, lon + 1)
                let d = point(lat, lon + 1)
                for tri in [(a, b, c), (a, c, d)] {
                    let ux = tri.1.0 - tri.0.0, uy = tri.1.1 - tri.0.1, uz = tri.1.2 - tri.0.2
                    let vx = tri.2.0 - tri.0.0, vy = tri.2.1 - tri.0.1, vz = tri.2.2 - tri.0.2
                    let nx = uy * vz - uz * vy
                    let ny = uz * vx - ux * vz
                    let nz = ux * vy - uy * vx
                    let length = max(1e-12, sqrt(nx * nx + ny * ny + nz * nz))
                    appendFloat(nx / length)
                    appendFloat(ny / length)
                    appendFloat(nz / length)
                    for p in [tri.0, tri.1, tri.2] {
                        appendFloat(p.0); appendFloat(p.1); appendFloat(p.2)
                    }
                    data.append(contentsOf: [0, 0])
                }
            }
        }
        try data.write(to: url, options: .atomic)
        return (url, count)
    }

    /// Q02-first internal latency probe: 100 synthetic strokes through the
    /// same PencilArcTracker/PencilStroke/applySketch CPU path used by the
    /// sketch UI. It excludes UIKit touch delivery, SwiftUI/CA drawing and
    /// real Apple Pencil input, and does not measure through-cut visibility.
    func inputLatencySelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.InputLatency", code: 1,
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
            draft = nil
            lastStableDraft = nil
            let count = 100
            var updateSamples: [Double] = []
            var recognitionSamples: [Double] = []
            var commitSamples: [Double] = []
            var sketchId: Int32 = 0
            for i in 0..<count {
                let points: [CGPoint]
                if i % 2 == 0 {
                    let x = 20 + Double(i % 7)
                    let y = 24 + Double(i % 5) * 4
                    let dx = 45 + Double(i % 11)
                    let dy = Double(i % 9) - 4
                    points = (0..<60).map { k in
                        let t = Double(k) / 59
                        return CGPoint(x: x + t * dx,
                                       y: y + t * dy + sin(t * Double.pi * 2) * 0.8)
                    }
                } else {
                    let cx = 100 + Double(i % 5)
                    let cy = 80 + Double(i % 3)
                    let radius = 18 + Double(i % 6)
                    let start = Double(i % 4) * 0.4
                    points = (0..<60).map { k in
                        let t = Double(k) / 59
                        let angle = start + t * 1.3
                        return CGPoint(x: cx + radius * cos(angle) + sin(t * 20) * 0.3,
                                       y: cy + radius * sin(angle) + cos(t * 17) * 0.3)
                    }
                }
                let tracker = PencilArcTracker()
                var ink: [CGPoint] = []
                for point in points {
                    ink.append(point)
                    let sampleStart = Date()
                    tracker.update(ink, start: ink[0], tip: point)
                    updateSamples.append(Date().timeIntervalSince(sampleStart) * 1000)
                }
                let recognitionStart = Date()
                let shape = PencilStroke.recognize(points)
                recognitionSamples.append(Date().timeIntervalSince(recognitionStart) * 1000)
                var proposed = Draft(plane: 0)
                proposed.name = "输入延迟探针"
                proposed.id = sketchId
                var through: SketchUV?
                if let shape, case .arc(let fit) = shape {
                    through = SketchUV(u: Double(fit.through.x), v: Double(fit.through.y))
                }
                let first = points[0]
                let last = points[points.count - 1]
                proposed.addSegment(from: SketchUV(u: Double(first.x), v: Double(first.y)),
                                    to: SketchUV(u: Double(last.x), v: Double(last.y)),
                                    through: through)
                let commitStart = Date()
                let state = try await session.applySketch(.put(proposed))
                commitSamples.append(Date().timeIntervalSince(commitStart) * 1000)
                if sketchId == 0 { sketchId = state.sketches.last?.id ?? 0 }
            }
            guard updateSamples.count == count * 60,
                  recognitionSamples.count == count, commitSamples.count == count else {
                throw fail("unexpected latency sample counts")
            }
            let prefixBody =
                "PASS inputLatency strokes=\(count) previewSamples=\(updateSamples.count) " +
                "updateP50ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.50))) " +
                "updateP95ms=\(String(format: "%.2f", probePercentile(updateSamples, 0.95))) " +
                "recognizeP50ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.50))) " +
                "recognizeP95ms=\(String(format: "%.2f", probePercentile(recognitionSamples, 0.95))) " +
                "commitP50ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.50))) " +
                "commitP95ms=\(String(format: "%.2f", probePercentile(commitSamples, 0.95))) " +
                "feedbackTargetMs=30 previewTargetMs=50 cutMeasured=1 syntheticOnly=1"

            // IPAD-015 end-to-end probes (kept separate from the CPU-only metrics
            // above). Boundary: CPU timestamp immediately before applying the
            // input/commit to the first subsequent real MTKView draw submission
            // (PlateView.draw after cmd.commit()/present). This includes OCCT
            // preview/commit CPU time where applicable, SwiftUI state update and
            // Metal buffer upload/draw submission, but NOT display scanout photon
            // latency and NOT UIKit touch-IC delivery (inputSource=synthetic-event).
            let targetN = 100
            let maxAttempts = 150
            func nearestRank(_ values: [Double], _ p: Double) -> Double {
                let sorted = values.sorted()
                guard !sorted.isEmpty else { return 0 }
                let idx = max(0, min(sorted.count - 1, Int(ceil(p * Double(sorted.count))) - 1))
                return sorted[idx]
            }
            func f3(_ value: Double) -> String { String(format: "%.3f", value) }
            func waitDraw(after seq: UInt64, meshID: UUID?, previewID: UUID? = nil,
                          timeoutSeconds: TimeInterval = 2.0) async -> TimeInterval? {
                let deadline = DispatchTime.now().uptimeNanoseconds + UInt64(timeoutSeconds * 1_000_000_000)
                while DispatchTime.now().uptimeNanoseconds < deadline {
                    if let hit = ViewportFrameProbe.firstDraw(after: seq, meshID: meshID, previewID: previewID) {
                        return hit.stamp
                    }
                    try? await Task.sleep(nanoseconds: 500_000)
                }
                return nil
            }

            free = true
            showLibrary = false
            showConstraintList = false
            showOpenSourceLicenses = false
            sketchPlaneMode = false
            edit = nil
            preview = nil
            previewedEdit = nil
            pairPreview = nil
            draft = nil
            lastStableDraft = nil
            busy = false
            failure = nil
            selection = Selection()
            session = DocumentSession()
            let basePlate = ModelEdit(op: .extrude, amount: 6, data: [0, 0, 80, 50])
            let baseState = try await session.apply(basePlate, revision: 0)
            guard abs(baseState.volume - 24000) < 0.05 else {
                throw fail("E2E base plate volume wrong: \(baseState.volume)")
            }
            committed = baseState
            camera = Camera()
            ViewportFrameProbe.begin()
            defer { ViewportFrameProbe.active = false }

            // Warm-up: prove the real 3D Metal viewport is mounted and drawing.
            let warmSeq = ViewportFrameProbe.drawCount
            camera.yaw += 0.05
            guard await waitDraw(after: warmSeq, meshID: nil) != nil else {
                throw fail("MTKView did not draw during E2E viewport warm-up")
            }
            try? await Task.sleep(nanoseconds: 150_000_000)

            // A. Synthetic input event -> next real MTKView draw submission.
            var inputSamples: [Double] = []
            var inputAttempts = 0
            while inputSamples.count < targetN && inputAttempts < maxAttempts {
                inputAttempts += 1
                // startSeq and t0 are captured in one synchronous MainActor turn,
                // so any draw with seq > startSeq was submitted after this input.
                let startSeq = ViewportFrameProbe.drawCount
                let t0 = Date().timeIntervalSinceReferenceDate
                camera.offset = CGSize(width: CGFloat((inputAttempts % 21) - 10) * 1.5,
                                       height: CGFloat(inputAttempts % 13) * 1.2)
                if let stamp = await waitDraw(after: startSeq, meshID: nil) {
                    let ms = (stamp - t0) * 1000
                    if ms >= 0 { inputSamples.append(ms) }
                }
            }
            guard inputSamples.count >= targetN else {
                throw fail("inputFrame collected only \(inputSamples.count) valid samples")
            }

            // B. Continuous pushPull drag preview -> preview mesh draw frame.
            guard let baseTop = baseState.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.nz > 0.99 && $0.z > 5.5
            }) else { throw fail("base top face missing for drag preview") }
            let baseRevForPreview = await session.currentRevision()
            let formalVolBefore = try await session.currentVolume()
            let formalStepsBefore = (await session.historyStats()).steps
            let committedRevBefore = committed.revision
            edit = nil
            preview = nil
            camera.offset = .zero
            var dragSamples: [Double] = []
            var dragAttempts = 0
            while dragSamples.count < targetN && dragAttempts < maxAttempts {
                dragAttempts += 1
                // Unique positive extension per attempt so candidate cache never
                // serves a repeated command and geometry stays well within limits.
                let amount = 0.5 + Double(dragAttempts % 50) * 0.05 + Double(dragAttempts / 50) * 0.01
                let cmd = ModelEdit(op: .pushPull, body: Int32(baseTop.body),
                                    face: Int32(baseTop.element), amount: amount)
                let startSeq = ViewportFrameProbe.drawCount
                let t0 = Date().timeIntervalSinceReferenceDate
                do {
                    let result = try await session.apply(cmd, revision: baseRevForPreview, preview: true)
                    // edit stays nil so onChange(of: edit) never cancels/races us;
                    // shown = preview and viewportState.id becomes result.id.
                    preview = result
                    if let stamp = await waitDraw(after: startSeq, meshID: result.id, previewID: nil) {
                        let ms = (stamp - t0) * 1000
                        if ms >= 0 { dragSamples.append(ms) }
                    }
                } catch {
                    try? await Task.sleep(nanoseconds: 20_000_000)
                }
            }
            preview = nil
            previewedEdit = nil
            edit = nil
            await session.discard()
            let formalVolAfter = try await session.currentVolume()
            let formalRevAfter = await session.currentRevision()
            let formalStepsAfter = (await session.historyStats()).steps
            guard abs(formalVolAfter - formalVolBefore) < 1e-6,
                  formalRevAfter == baseRevForPreview,
                  formalStepsAfter == formalStepsBefore,
                  committed.revision == committedRevBefore,
                  abs(committed.volume - formalVolBefore) < 1e-6 else {
                throw fail("drag preview mutated formal document")
            }
            guard dragSamples.count >= targetN else {
                throw fail("dragPreview collected only \(dragSamples.count) valid samples")
            }

            // C. Through-cut formal commit -> new model mesh drawn. Each sample
            // cuts an identical clean 80x50x6 base plate and undoes back to base
            // (undo excluded from timing), so OCCT boolean cost is not skewed by
            // accumulating 100 holes.
            let baseVolume = baseState.volume
            guard let cutTop = baseState.mesh?.metrics.first(where: {
                $0.kind == 0 && $0.nz > 0.99 && $0.z > 5.5
            }) else { throw fail("base top face missing for cut") }
            var cutSamples: [Double] = []
            var cutAttempts = 0
            var lastCutIssue = "none"
            while cutSamples.count < targetN && cutAttempts < maxAttempts {
                cutAttempts += 1
                let cx = 24.0 + Double(cutAttempts % 8) * 4.0
                let cy = 16.0 + Double((cutAttempts / 8) % 7) * 3.0
                let cutCmd = ModelEdit(op: .through, body: Int32(cutTop.body), face: Int32(cutTop.element),
                                       plane: 3, profile: 1, data: [cx, cy, 8])
                do {
                    let revNow = await session.currentRevision()
                    let volNow = try await session.currentVolume()
                    guard abs(volNow - baseVolume) < 1e-4 else {
                        throw fail("pre-cut base volume drifted: \(volNow) vs \(baseVolume)")
                    }
                    let startSeq = ViewportFrameProbe.drawCount
                    let t0 = Date().timeIntervalSinceReferenceDate
                    let cutState = try await session.apply(cutCmd, revision: revNow)
                    // Show the committed state directly (no extra checkpoint I/O
                    // inside the measured interval).
                    preview = nil
                    edit = nil
                    draft = nil
                    committed = cutState
                    let stamp = await waitDraw(after: startSeq, meshID: cutState.id, previewID: nil)
                    let postCommitVol = try await session.currentVolume()
                    let cutValid = abs(postCommitVol - cutState.volume) < 1e-4 &&
                        cutState.volume < baseVolume - 200 && cutState.volume > baseVolume - 400
                    if let stamp, cutValid {
                        let ms = (stamp - t0) * 1000
                        if ms >= 0 { cutSamples.append(ms) }
                    } else if !cutValid {
                        lastCutIssue = "cut volume unexpected: \(cutState.volume)"
                    } else {
                        lastCutIssue = "draw timeout"
                    }
                    // Restore clean base via real undo (not timed).
                    let undoRev = await session.currentRevision()
                    let undone = try await session.apply(ModelEdit(op: .undo), revision: undoRev)
                    guard abs(undone.volume - baseVolume) < 1e-4 else {
                        throw fail("cut undo volume mismatch: \(undone.volume) vs \(baseVolume)")
                    }
                    committed = undone
                } catch let error as NSError where error.domain == "Rad3D.InputLatency" {
                    throw error
                } catch {
                    lastCutIssue = error.localizedDescription
                    // Best-effort recovery back to the clean base if a commit failed midway.
                    let recoveredVol = (try? await session.currentVolume()) ?? Double.nan
                    if !recoveredVol.isFinite || abs(recoveredVol - baseVolume) > 1e-4 {
                        for _ in 0..<4 {
                            guard await session.canUndoNow() else { break }
                            let r = await session.currentRevision()
                            guard let u = try? await session.apply(ModelEdit(op: .undo), revision: r) else { break }
                            committed = u
                            let v = (try? await session.currentVolume()) ?? Double.nan
                            if v.isFinite, abs(v - baseVolume) < 1e-4 { break }
                        }
                    }
                    let checkVol = (try? await session.currentVolume()) ?? Double.nan
                    if !checkVol.isFinite || abs(checkVol - baseVolume) > 1e-4 {
                        let fresh = DocumentSession()
                        if let freshBase = try? await fresh.apply(basePlate, revision: 0) {
                            session = fresh
                            committed = freshBase
                        }
                    }
                    try? await Task.sleep(nanoseconds: 50_000_000)
                }
            }
            preview = nil
            edit = nil
            // Prepare offscreen. Time the editor's confirmation and undo through
            // the first draw of the matching published mesh, without retries.
            let hole = ModelEdit(op: .through, body: Int32(cutTop.body), face: Int32(cutTop.element),
                                 plane: 3, profile: 1, data: [40, 25, 10])
            var confirmations = [Double]()
            var undos = [Double]()
            for _ in 0..<targetN {
                let source = editor.origin
                let candidate = try await session.apply(hole, revision: committed.revision, preview: true)
                let seq = ViewportFrameProbe.drawCount
                let start = Date().timeIntervalSinceReferenceDate
                let cut = try await editor.execute(hole, from: source, previewID: candidate.id)
                guard cut.id == candidate.id, committed.id == cut.id,
                      abs(cut.volume - baseVolume + 150 * Double.pi) < 0.001,
                      let drawn = await waitDraw(after: seq, meshID: cut.id), drawn >= start else {
                    throw fail("confirmation geometry or draw mismatch")
                }
                confirmations.append((drawn - start) * 1000)
                let undoSource = editor.origin
                let undoSeq = ViewportFrameProbe.drawCount
                let undoStart = Date().timeIntervalSinceReferenceDate
                let restored = try await editor.history(redo: false, from: undoSource)
                guard restored.id == committed.id, abs(restored.volume - baseVolume) < 0.001,
                      let shown = await waitDraw(after: undoSeq, meshID: restored.id), shown >= undoStart else {
                    throw fail("undo geometry or draw mismatch")
                }
                undos.append((shown - undoStart) * 1000)
            }
            func distribution(_ name: String, _ values: [Double]) -> String {
                "\(name)N=\(values.count) \(name)P50Ms=\(f3(nearestRank(values, 0.50))) " +
                "\(name)P95Ms=\(f3(nearestRank(values, 0.95))) \(name)MaxMs=\(f3(values.max() ?? 0)) "
            }
            let extra = distribution("editVisible", confirmations) + distribution("undoVisible", undos)
            guard confirmations.count >= 100, undos.count >= 100,
                  nearestRank(confirmations, 0.95) <= 300, nearestRank(undos, 0.95) <= 500 else {
                throw fail(extra)
            }
            ViewportFrameProbe.active = false
            guard cutSamples.count >= targetN else {
                throw fail("cutVisible collected only \(cutSamples.count) samples (last issue: \(lastCutIssue))")
            }

            let inputP50 = nearestRank(inputSamples, 0.50)
            let inputP95 = nearestRank(inputSamples, 0.95)
            let dragP50 = nearestRank(dragSamples, 0.50)
            let dragP95 = nearestRank(dragSamples, 0.95)
            let cutP50 = nearestRank(cutSamples, 0.50)
            let cutP95 = nearestRank(cutSamples, 0.95)
            let inputP95Ok = inputP95 <= 30.0 ? 1 : 0
            let dragP95Ok = dragP95 <= 50.0 ? 1 : 0
            let cutP95Ok = cutP95 <= 300.0 ? 1 : 0
            let e2eSamples100 = inputSamples.count >= 100 && dragSamples.count >= 100 && cutSamples.count >= 100 ? 1 : 0
            guard inputP95Ok == 1, dragP95Ok == 1, cutP95Ok == 1, e2eSamples100 == 1 else {
                writeInputLatencyReport(
                    "FAIL inputLatency thresholds inputP95Ms=\(f3(inputP95)) dragPreviewP95Ms=\(f3(dragP95)) " +
                    "cutVisibleP95Ms=\(f3(cutP95)) inputP95Ok=\(inputP95Ok) dragP95Ok=\(dragP95Ok) " +
                    "cutP95Ok=\(cutP95Ok) e2eSamples100=\(e2eSamples100)", run: run)
                return
            }
            writeInputLatencyReport(
                prefixBody + " " + extra + "editP95Ok=1 undoP95Ok=1 " +
                "inputFrameN=\(inputSamples.count) inputFrameP50Ms=\(f3(inputP50)) " +
                "inputFrameP95Ms=\(f3(inputP95)) inputFrameMaxMs=\(f3(inputSamples.max() ?? 0)) " +
                "dragPreviewN=\(dragSamples.count) dragPreviewP50Ms=\(f3(dragP50)) " +
                "dragPreviewP95Ms=\(f3(dragP95)) dragPreviewMaxMs=\(f3(dragSamples.max() ?? 0)) " +
                "cutVisibleN=\(cutSamples.count) cutVisibleP50Ms=\(f3(cutP50)) " +
                "cutVisibleP95Ms=\(f3(cutP95)) cutVisibleMaxMs=\(f3(cutSamples.max() ?? 0)) " +
                "inputP95Ok=\(inputP95Ok) dragP95Ok=\(dragP95Ok) cutP95Ok=\(cutP95Ok) e2eSamples100=\(e2eSamples100) " +
                "e2eBoundary=cpuToDrawFrame cutVisibleBoundary=drawFrame inputSource=synthetic-event percentileRule=nearestRank",
                run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeInputLatencyReport("FAIL inputLatency \(error.localizedDescription)", run: run)
        }
    }

    func probePercentile(_ values: [Double], _ quantile: Double) -> Double {
        let sorted = values.sorted()
        guard !sorted.isEmpty else { return 0 }
        return sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * quantile))]
    }

    @MainActor
    func frameRateAnimation(duration: Double = 3.0) async {
        try? await Task.sleep(nanoseconds: 600_000_000)
        ViewportFrameProbe.begin()
        let start = Date()
        while Date().timeIntervalSince(start) < duration {
            // About 120 update attempts/s; the display link / main run loop may
            // coalesce these. Success is measured from actual draw timestamps.
            camera.yaw += 0.012
            try? await Task.sleep(nanoseconds: 8_333_333)
        }
        try? await Task.sleep(nanoseconds: 150_000_000)
        ViewportFrameProbe.active = false
    }

    /// Q05/Q06 first probes: in a fresh process, measure module-load to saved
    /// general project ready, then the isolated session.load time for that
    /// project. This is a small project, not the 100 MB Q06 workload.
    func startupProbeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.StartupProbe", code: 1,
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
            draft = nil
            lastStableDraft = nil
            let projects = try await session.projects()
            guard let project = projects.first(where: { $0.lastPathComponent.hasPrefix("通用建模A-") }) ?? projects.first else {
                throw fail("no saved general project for startup probe")
            }
            let probe = DocumentSession()
            let openStart = Date()
            let (state, _) = try await probe.load(project)
            let openSeconds = Date().timeIntervalSince(openStart)
            guard state.bodies.count == 1, abs(state.volume - 23482.407105255377) < 0.05 else {
                throw fail("startup probe project mismatch: \(state.volume)")
            }
            let initSeconds = Date().timeIntervalSince(rad3dProcessStamp)
            writeStartupProbeReport(
                "PASS startupProbe appInitSeconds=\(String(format: "%.2f", initSeconds)) " +
                "openSeconds=\(String(format: "%.3f", openSeconds)) volume=23482.407105 " +
                "project=\(project.lastPathComponent) smallProject=1", run: run)
        } catch {
            writeStartupProbeReport("FAIL startupProbe \(error.localizedDescription)", run: run)
        }
    }

    func residentMemoryMB() -> Double {
        var info = mach_task_basic_info()
        var count = mach_msg_type_number_t(MemoryLayout<mach_task_basic_info>.size) / 4
        let result = withUnsafeMutablePointer(to: &info) { pointer in
            pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { integerPointer in
                task_info(mach_task_self_, task_flavor_t(MACH_TASK_BASIC_INFO), integerPointer, &count)
            }
        }
        return result == KERN_SUCCESS ? Double(info.resident_size) / 1_048_576 : 0
    }

    func memoryFootprintMB() -> Double {
        var info = task_vm_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<natural_t>.size)
        let result = withUnsafeMutablePointer(to: &info) { pointer in
            pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { integerPointer in
                task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), integerPointer, &count)
            }
        }
        return result == KERN_SUCCESS ? Double(info.phys_footprint) / 1_048_576 : 0
    }

    /// Q03-first probe: build 12 independent plate bodies (12 × 524 mesh
    /// facets, not 120k triangles), sample resident memory before/after and
    /// run the real MTKView draw probe on the 12-body scene.
    func memoryProbeSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.MemoryProbe", code: 1,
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
            let plate = 50.8 * 25.4 * 6.35
            let baseline = residentMemoryMB()
            let state = try await session.importStep(from: fixture)
            committed = state
            draft = nil
            lastStableDraft = nil
            let afterImport = residentMemoryMB()
            var peak = afterImport
            for index in 1...11 {
                guard await selfCheckPreviewAndCommit(ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0))),
                      failure == nil, committed.bodies.count == index + 1,
                      abs(committed.volume - plate * Double(index + 1)) < 0.05 else {
                    throw fail("12-body copy \(index) failed: \(failure ?? "\(committed.bodies.count)")")
                }
                peak = max(peak, residentMemoryMB())
            }
            let after = residentMemoryMB()
            peak = max(peak, after)
            camera = Camera()
            await frameRateAnimation()
            let stamps = ViewportFrameProbe.finish()
            guard stamps.count >= 10, let first = stamps.first, let last = stamps.last, last > first else {
                throw fail("only \(stamps.count) actual MTKView draw calls with 12 bodies")
            }
            let intervals = zip(stamps, stamps.dropFirst()).map { ($1 - $0) * 1000 }
            let sorted = intervals.sorted()
            let fps = Double(stamps.count - 1) / (last - first)
            let p50 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.50))]
            let p95 = sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * 0.95))]
            guard baseline > 0, after > 0, peak > 0 else { throw fail("resident memory unavailable") }
            writeMemoryProbeReport(
                "PASS memoryProbe bodies=12 volume=\(committed.volume) " +
                "residentBaselineMB=\(String(format: "%.1f", baseline)) " +
                "residentAfterImportMB=\(String(format: "%.1f", afterImport)) " +
                "residentPeakMB=\(String(format: "%.1f", peak)) " +
                "residentAfterMB=\(String(format: "%.1f", after)) " +
                "deltaFromBaselineMB=\(String(format: "%.1f", peak - baseline)) " +
                "frames=\(stamps.count) fps=\(String(format: "%.1f", fps)) " +
                "p50ms=\(String(format: "%.1f", p50)) p95ms=\(String(format: "%.1f", p95)) " +
                "smallMeshes=1", run: run)
        } catch {
            ViewportFrameProbe.active = false
            writeMemoryProbeReport("FAIL memoryProbe \(error.localizedDescription)", run: run)
        }
    }

    /// Q04-first soak: 12 bodies, continuous pushpull +1/-1 edits for the
    /// configured duration, periodic resident-memory sampling, then last-30
    /// undo/redo verification. Default 1800 s; RAD3D_SOAK_SECONDS shortens it
    /// for a smoke run. Idle timer is disabled while the soak is active.
    func soakSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.Soak", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        func cleanMessage(_ text: String) -> String {
            text.replacingOccurrences(of: "\n", with: " ").replacingOccurrences(of: "\r", with: " ")
        }
        func f1s(_ v: Double) -> String { String(format: "%.1f", v.isFinite ? v : 0) }
        func f2(_ v: Double) -> String { String(format: "%.2f", v.isFinite ? v : 0) }
        func f3(_ v: Double) -> String { String(format: "%.3f", v.isFinite ? v : 0) }
        let idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
        ViewportFrameProbe.active = false
        defer {
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            ViewportFrameProbe.active = false
        }
        do {
            var configured = Double(ProcessInfo.processInfo.environment["RAD3D_SOAK_SECONDS"] ?? "") ?? 1800
            if !configured.isFinite { configured = 1800 }
            let duration = min(3600, max(5, configured))
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            previewedEdit = nil
            committed = PlateState()
            session = DocumentSession()
            let workSession = session
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            guard let fixture = SelfTestFixture.url(named: "inch-plate", ext: "step") else {
                throw fail("bundled inch-plate.step missing")
            }
            let plate = 50.8 * 25.4 * 6.35
            let imported = try await workSession.importStep(from: fixture)
            var cursor = imported
            for index in 1...11 {
                let rev = await workSession.currentRevision()
                cursor = try await workSession.apply(
                    ModelEdit(op: .copy, body: 1, vector: SIMD3(Double(index) * 60, 0, 0)), revision: rev)
            }
            committed = cursor
            let baseVolume = plate * 12
            guard cursor.bodies.count == 12, abs(cursor.volume - baseVolume) < 0.05 else {
                throw fail("soak baseline volume mismatch: \(cursor.volume)")
            }
            UIApplication.shared.isIdleTimerDisabled = true
            let baseline = residentMemoryMB()
            let footprintBaseline = memoryFootprintMB()
            let historyBaseline = await workSession.historyStats()
            var peak = baseline
            var footprintPeak = footprintBaseline
            var lastSample = Date()
            let started = Date()
            // Keep the test device awake; restored by defer on every exit.
            var cycles = 0
            var offset = 0
            var checkpoints = 0
            var recoveryChecks = 0
            var maxAutoSaveSeconds = 0.0
            var maxAutoSaveWriteSeconds = 0.0
            var maxCommitToSaveStartSeconds = 0.0
            var lastCheckpoint = Date().addingTimeInterval(-10)
            var pendingCommitDone: Date?
            var lastSnapshotPath = ""
            var lastSavedVolume = cursor.volume
            var lastSavedBodies = cursor.bodies.count
            var lastSavedURL: URL?
            let topArea = 50.8 * 25.4
            while Date().timeIntervalSince(started) < duration {
                guard let top = committed.mesh?.metrics.first(where: {
                    $0.kind == 0 && $0.nz > 0.99 && $0.body == 1
                }) else { throw fail("soak top face missing at edit \(cycles)") }
                let sign = cycles % 2 == 0 ? 1.0 : -1.0
                let command = ModelEdit(op: .pushPull, body: Int32(top.body),
                                        face: Int32(top.element), amount: sign)
                let rev = await workSession.currentRevision()
                let st = try await workSession.apply(command, revision: rev)
                committed = st
                edit = nil
                preview = nil
                let commitDone = Date()
                if pendingCommitDone == nil { pendingCommitDone = commitDone }
                offset += sign > 0 ? 1 : -1
                let expected = baseVolume + topArea * Double(offset)
                guard abs(st.volume - expected) < 0.1 else {
                    throw fail("soak volume mismatch at edit \(cycles): \(st.volume) vs \(expected)")
                }
                cycles += 1
                let sampleNow = Date()
                peak = max(peak, residentMemoryMB())
                footprintPeak = max(footprintPeak, memoryFootprintMB())
                // Throttle real forced checkpoints to roughly one write per 0.6 s.
                if sampleNow.timeIntervalSince(lastCheckpoint) >= 0.6 {
                    let saveStart = Date()
                    let commitToStart = pendingCommitDone.map { saveStart.timeIntervalSince($0) } ?? 0
                    maxCommitToSaveStartSeconds = max(maxCommitToSaveStartSeconds, commitToStart)
                    let writeStart = Date()
                    let snaps = try await workSession.checkpoint("自动保存", force: true)
                    let writeSeconds = Date().timeIntervalSince(writeStart)
                    maxAutoSaveWriteSeconds = max(maxAutoSaveWriteSeconds, writeSeconds)
                    let totalAutoSave = max(writeSeconds, commitToStart + writeSeconds)
                    maxAutoSaveSeconds = max(maxAutoSaveSeconds, totalAutoSave)
                    guard let newest = snaps.first, newest.path != lastSnapshotPath else {
                        throw fail("forced checkpoint did not write a fresh recovery file")
                    }
                    guard snaps.count <= 20 else {
                        throw fail("recovery snapshot count unbounded: \(snaps.count)")
                    }
                    lastSnapshotPath = newest.path
                    lastSavedVolume = st.volume
                    lastSavedBodies = st.bodies.count
                    lastSavedURL = newest
                    lastCheckpoint = Date()
                    pendingCommitDone = nil
                    checkpoints += 1
                    // Periodic independent readback of the on-disk recovery copy.
                    if checkpoints % 50 == 0 {
                        let rs = DocumentSession()
                        let (recovered, _) = try await rs.load(newest)
                        guard abs(recovered.volume - lastSavedVolume) < 0.05,
                              recovered.bodies.count == lastSavedBodies else {
                            throw fail("recovery readback mismatch at checkpoint \(checkpoints): \(recovered.volume) vs \(lastSavedVolume)")
                        }
                        recoveryChecks += 1
                    }
                }
                let now = Date()
                if now.timeIntervalSince(lastSample) >= 5 {
                    let mb = residentMemoryMB()
                    let footprint = memoryFootprintMB()
                    let history = await workSession.historyStats()
                    peak = max(peak, mb)
                    footprintPeak = max(footprintPeak, footprint)
                    lastSample = now
                    writeSoakProgress(
                        "progress elapsed=\(f1s(now.timeIntervalSince(started))) edits=\(cycles) " +
                        "residentMB=\(f1s(mb)) physFootprintMB=\(f1s(footprint)) " +
                        "historySteps=\(history.steps) historyBytes=\(history.bytes) " +
                        "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) " +
                        "maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds))", run: run)
                }
                let remaining = 0.3 - Date().timeIntervalSince(commitDone)
                if remaining > 0 { try? await Task.sleep(nanoseconds: UInt64(remaining * 1_000_000_000)) }
            }
            if let lastURL = lastSavedURL {
                let rs = DocumentSession()
                let (recovered, _) = try await rs.load(lastURL)
                guard abs(recovered.volume - lastSavedVolume) < 0.05,
                      recovered.bodies.count == lastSavedBodies else {
                    throw fail("final recovery readback mismatch: \(recovered.volume) vs \(lastSavedVolume)")
                }
                let snaps = try await workSession.snapshots()
                guard snaps.count <= 20 else { throw fail("final snapshot count unbounded") }
                recoveryChecks += 1
            }
            // Real 30-step volume ladder then exact 30 undo / 30 redo verification.
            var ladder: [Double] = [committed.volume]
            cursor = committed
            for step in 1...30 {
                guard let top = cursor.mesh?.metrics.first(where: {
                    $0.kind == 0 && $0.nz > 0.99 && $0.body == 1
                }) else { throw fail("soak ladder top face missing at \(step)") }
                cursor = try await workSession.apply(
                    ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 1),
                    revision: cursor.revision)
                committed = cursor
                ladder.append(cursor.volume)
            }
            guard ladder.count == 31 else { throw fail("ladder size mismatch") }
            var undo30 = 0
            var redo30 = 0
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .undo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[30 - step]) < 0.05 else {
                    throw fail("soak undo \(step) volume mismatch: \(cursor.volume) vs \(ladder[30 - step])")
                }
            }
            guard await workSession.canRedoNow() else { throw fail("soak no redo after 30 undos") }
            undo30 = 1
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .redo), revision: cursor.revision)
                committed = cursor
                guard abs(cursor.volume - ladder[step]) < 0.05 else {
                    throw fail("soak redo \(step) volume mismatch: \(cursor.volume) vs \(ladder[step])")
                }
            }
            redo30 = 1
            let endVolume = committed.volume
            let endMemory = residentMemoryMB()
            let endFootprint = memoryFootprintMB()
            let endHistory = await workSession.historyStats()
            peak = max(peak, endMemory)
            footprintPeak = max(footprintPeak, endFootprint)
            let autoSaveUnder5 = (maxAutoSaveSeconds < 5 && maxAutoSaveWriteSeconds < 5 &&
                                  maxCommitToSaveStartSeconds < 5) ? 1 : 0
            let elapsed = Date().timeIntervalSince(started)
            guard autoSaveUnder5 == 1, undo30 == 1, redo30 == 1, elapsed >= duration else {
                throw fail("soak final gates failed: autoSaveUnder5=\(autoSaveUnder5) maxAutoSave=\(f3(maxAutoSaveSeconds)) elapsed=\(f3(elapsed)) duration=\(f3(duration))")
            }
            writeSoakReport(
                "PASS soak seconds=\(f2(elapsed)) edits=\(cycles) " +
                "volume=\(f3(endVolume)) " +
                "residentBaselineMB=\(f2(baseline)) residentPeakMB=\(f2(peak)) residentEndMB=\(f2(endMemory)) " +
                "physFootprintBaselineMB=\(f2(footprintBaseline)) physFootprintPeakMB=\(f2(footprintPeak)) physFootprintEndMB=\(f2(endFootprint)) " +
                "historyBaselineSteps=\(historyBaseline.steps) historyEndSteps=\(endHistory.steps) " +
                "historyBaselineBytes=\(historyBaseline.bytes) historyEndBytes=\(endHistory.bytes) " +
                "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds)) " +
                "maxCommitToSaveStartSeconds=\(f3(maxCommitToSaveStartSeconds)) " +
                "autoSaveUnder5=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) " +
                "checkpoints=\(checkpoints) recoveryChecks=\(recoveryChecks) bodies=12 smallMeshes=1", run: run)
        } catch {
            writeSoakReport("FAIL soak \(cleanMessage(error.localizedDescription))", run: run)
        }
    }

    /// IPAD-016 mixed modeling soak: rotates sketch/dimension/constraint,
    /// pushPull/extrude/cut/through, fillet/chamfer/shell (with preview precheck),
    /// multi-body copy/visibility, exact undo/redo, slot save + independent load,
    /// STEP/STL export with STEP readback, expected rejections, simulated
    /// lifecycle notifications and forced real checkpoints. Reports only to
    /// tmp/mixed-soak-<uuid>.txt; progress goes to tmp/soak-progress-<uuid>.txt.
    func mixedSoakSelfCheck(_ run: UUID) async {
        func fail(_ message: String) -> NSError {
            NSError(domain: "Rad3D.MixedSoak", code: 1,
                    userInfo: [NSLocalizedDescriptionKey: message])
        }
        func cleanMessage(_ text: String) -> String {
            text.replacingOccurrences(of: "\n", with: " ").replacingOccurrences(of: "\r", with: " ")
        }
        func f1(_ v: Double) -> String { String(format: "%.1f", v.isFinite ? v : 0) }
        func f2(_ v: Double) -> String { String(format: "%.2f", v.isFinite ? v : 0) }
        func f3(_ v: Double) -> String { String(format: "%.3f", v.isFinite ? v : 0) }
        func topFace(_ state: PlateState, _ bodyID: Int32) -> Rad3DMetric? {
            state.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 && $0.body == UInt32(bodyID) })
        }
        func commitEdit(_ s: DocumentSession, _ cmd: ModelEdit) async throws -> PlateState {
            let rev = await s.currentRevision()
            return try await s.apply(cmd, revision: rev)
        }
        func undoBack(_ s: DocumentSession, _ targetVolume: Double, _ targetBodies: Int) async throws -> PlateState {
            var cursor: PlateState? = nil
            for _ in 0..<10 {
                let r = await s.currentRevision()
                let next = try await s.apply(ModelEdit(op: .undo), revision: r)
                cursor = next
                if abs(next.volume - targetVolume) < 0.05 && next.bodies.count == targetBodies {
                    return next
                }
            }
            let got = cursor?.volume ?? -1
            throw NSError(domain: "Rad3D.MixedSoak", code: 2,
                          userInfo: [NSLocalizedDescriptionKey: "undoBack failed target=\(targetVolume) got=\(got)"])
        }
        func fileSize(_ url: URL) -> UInt64 {
            let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
            return (attrs?[.size] as? NSNumber)?.uint64Value ?? 0
        }
        func exportRoundTrip(_ s: DocumentSession, _ expectedVolume: Double, _ expectedBodies: Int) async throws -> Bool {
            let fm = FileManager.default
            var dirs: [URL] = []
            defer { for d in dirs { try? fm.removeItem(at: d) } }
            let stepURL = try await s.export("mixed-soak-model", format: "step")
            dirs.append(stepURL.deletingLastPathComponent())
            let stlURL = try await s.export("mixed-soak-model", format: "stl")
            dirs.append(stlURL.deletingLastPathComponent())
            guard fileSize(stepURL) > 1000, fileSize(stlURL) > 1000 else {
                throw fail("exported STEP/STL file empty")
            }
            let importer = DocumentSession()
            let imported = try await importer.importStep(from: stepURL)
            guard imported.bodies.count == expectedBodies,
                  abs(imported.volume - expectedVolume) < max(0.5, expectedVolume * 1e-4) else {
                throw fail("STEP readback mismatch: volume \(imported.volume) vs \(expectedVolume), bodies \(imported.bodies.count) vs \(expectedBodies)")
            }
            return true
        }

        let mixedReportURL = FileManager.default.temporaryDirectory
            .appendingPathComponent("mixed-soak-\(run.uuidString).txt")
        func writeMixedReport(_ text: String) {
            try? text.write(to: mixedReportURL, atomically: true, encoding: .utf8)
        }

        let idleWasDisabled = UIApplication.shared.isIdleTimerDisabled
        ViewportFrameProbe.active = false
        UIApplication.shared.isIdleTimerDisabled = true
        defer {
            UIApplication.shared.isIdleTimerDisabled = idleWasDisabled
            ViewportFrameProbe.active = false
        }

        do {
            var configured = Double(ProcessInfo.processInfo.environment["RAD3D_SOAK_SECONDS"] ?? "") ?? 1800
            if !configured.isFinite { configured = 1800 }
            let duration = min(3600, max(5, configured))
            free = true
            showLibrary = false
            showConstraintList = false
            edit = nil
            preview = nil
            previewedEdit = nil
            committed = PlateState()
            session = DocumentSession()
            let workSession = session
            busy = false
            failure = nil
            target = 0
            selection = Selection()
            draft = nil
            lastStableDraft = nil
            let slotRoot = FileManager.default.temporaryDirectory
                .appendingPathComponent("mixed-slots-" + UUID().uuidString)
            try FileManager.default.createDirectory(at: slotRoot, withIntermediateDirectories: false)
            defer { try? FileManager.default.removeItem(at: slotRoot) }
            var slots = [URL?](repeating: nil, count: 4)

            // Fixed base topology: main plate body + one parametric sketch extrusion body.
            var committedState = try await commitEdit(workSession, ModelEdit(op: .extrude, amount: 6, data: [0, 0, 80, 50]))
            guard let mainBody = committedState.bodies.first?.body, abs(committedState.volume - 24000) < 0.05 else {
                throw fail("mixed base plate build failed")
            }
            let mainBodyID = mainBody
            let arrayStart = ProcessInfo.processInfo.systemUptime
            let arrayHistory = await workSession.historyStats()
            do {
                let pattern = ModelEdit(op: .array, body: mainBodyID, copies: 100, vector: SIMD3(90, 0, 0))
                let proposal = try await workSession.apply(pattern, revision: committedState.revision, preview: true)
                guard proposal.bodies.count == 100, abs(proposal.volume - 2_400_000) < 0.05,
                      proposal.mesh != nil else { throw fail("array preview invalid") }
                await workSession.discard()
            }
            let arrayMs = (ProcessInfo.processInfo.systemUptime - arrayStart) * 1000
            guard await workSession.historyStats() == arrayHistory,
                  await workSession.currentRevision() == committedState.revision,
                  abs(try await workSession.currentVolume() - 24000) < 0.05 else {
                throw fail("discarded pattern modified document")
            }
            var paramDraft = Draft(plane: 0)
            paramDraft.name = "soak-param-rect"
            let rectPts = [SketchUV(u: 300, v: 300), SketchUV(u: 320, v: 300), SketchUV(u: 320, v: 314),
                           SketchUV(u: 300, v: 314), SketchUV(u: 300, v: 300)]
            for (a, b) in zip(rectPts, rectPts.dropFirst()) {
                paramDraft.addSegment(from: a, to: b, through: nil)
            }
            guard paramDraft.ready else { throw fail("param rectangle draft not closed") }
            committedState = try await workSession.applySketch(.put(paramDraft), baseRevision: await workSession.currentRevision())
            guard let paramSketch = committedState.sketches.first(where: { $0.name == "soak-param-rect" })?.id else {
                throw fail("param sketch missing after put")
            }
            let paramSketchID = paramSketch
            let bodiesBeforeParam = committedState.bodies.count
            committedState = try await commitEdit(workSession,
                ModelEdit(op: .extrude, sketchId: paramSketchID, contour: 0, amount: 4))
            guard committedState.bodies.count == bodiesBeforeParam + 1,
                  let paramBody = committedState.bodies.first(where: { $0.body != mainBodyID })?.body else {
                throw fail("param sketch extrusion body missing")
            }
            let paramBodyID = paramBody
            var auxDraft = Draft(plane: 0)
            auxDraft.name = "soak-aux-circle"
            auxDraft.addCircle(center: SketchUV(u: -120, v: 120), radius: 6)
            committedState = try await workSession.applySketch(.put(auxDraft), baseRevision: await workSession.currentRevision())
            guard let auxSketch = committedState.sketches.first(where: { $0.name == "soak-aux-circle" })?.id else {
                throw fail("aux circle sketch missing")
            }
            let auxSketchID = auxSketch
            let baseBodiesCount = committedState.bodies.count
            committed = committedState
            target = mainBodyID
            try await Task.sleep(nanoseconds: 100_000_000)
            committedState = committed
            guard committed.bodies.count == baseBodiesCount else { throw fail("base bodies changed after warm-up") }

            let baseline = residentMemoryMB()
            let footprintBaseline = memoryFootprintMB()
            let historyBaseline = await workSession.historyStats()
            var residentPeak = baseline
            var footprintPeak = footprintBaseline
            var memorySamples: [(t: TimeInterval, footprint: Double, resident: Double)] = []

            // Wall-clock jumps and host sleep must not count as editing time.
            let started = ProcessInfo.processInfo.systemUptime
            var lastRecoveryCheck = started
            var lastSlotSave = started
            var lastExport = started
            var lastReject = started
            var lastLifecycle = started
            var lastMemory = started
            var lastProgress = started

            var cycles = 0
            var edits = 0
            var paramWidth = 20.0
            var pullOffset = 0.0
            var paramPullOffset = 0.0
            var auxRadius = 6.0
            var reopenCursor = 0
            var rejectCursor = 0
            var reopens = 0
            var exportReadbacks = 0
            var expectedRejects = 0
            var lifecycleNotifications = 0
            var recoveryChecks = 0
            var checkpoints = 0
            var maxAutoSaveSeconds = 0.0
            var maxAutoSaveWriteSeconds = 0.0
            var maxCommitToSaveStartSeconds = 0.0
            var lastSavedVolume = committedState.volume
            var lastSavedBodies = committedState.bodies.count
            var lastSavedURL: URL?

            // Save each verified result before the next independent command.
            // In particular, a history rebuild must not delay a constraint save.
            var peakSteps = historyBaseline.steps
            var peakBytes = historyBaseline.bytes
            func sampleHistory() async {
                let history = await workSession.historyStats()
                peakSteps = max(peakSteps, history.steps)
                peakBytes = max(peakBytes, history.bytes)
            }
            func saveCommitted() async throws {
                let commitDone = ProcessInfo.processInfo.systemUptime
                let (start, end, snaps) = try await workSession.timedCheckpoint()
                let commitToStart = start - commitDone
                let writeSeconds = end - start
                maxCommitToSaveStartSeconds = max(maxCommitToSaveStartSeconds, commitToStart)
                maxAutoSaveWriteSeconds = max(maxAutoSaveWriteSeconds, writeSeconds)
                maxAutoSaveSeconds = max(maxAutoSaveSeconds, writeSeconds, commitToStart + writeSeconds)
                guard let newest = snaps.first, snaps.count <= 20 else {
                    throw fail("mixed checkpoint missing or snapshots unbounded: \(snaps.count)")
                }
                lastSavedVolume = committed.volume
                lastSavedBodies = committed.bodies.count
                lastSavedURL = newest
                await sampleHistory()
                checkpoints += 1
            }

            let probe = MainLoopProbe()
            let heartbeat = Task { @MainActor in await probe.run() }
            defer { heartbeat.cancel(); busy = false }
            ViewportFrameProbe.uploadMs = 0
            var thermal = ProcessInfo.processInfo.thermalState.rawValue
            var recoveryMs = 0.0
            var slotPeaks = Array(repeating: 0.0, count: 12)
            var feedbackMs = 0.0
            var feedbackCount = 0
            var maxEditGroupSeconds = 0.0
            while ProcessInfo.processInfo.systemUptime - started < duration {
                let groupStart = ProcessInfo.processInfo.systemUptime
                let poolSlot = cycles % 12
                ViewportFrameProbe.feedbackAt = nil
                busy = true
                switch poolSlot {
                case 0, 10:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let delta = pullOffset >= 0.25 ? -0.5 : 0.5
                    pullOffset += delta
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: delta))
                    committed = st
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore,
                          abs(st.volume - (volBefore + top.size * delta)) < max(0.1, top.size * 0.002) else {
                        throw fail("pushPull volume mismatch slot \(poolSlot): \(st.volume) vs \(volBefore)")
                    }

                case 1:
                    // Driving dimension on the sketch referenced by an extrusion body.
                    guard let paramTop = topFace(committed, paramBodyID) else {
                        throw fail("param body missing before dimension")
                    }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let prevW = paramWidth
                    let nextW = prevW > 20 ? 18.0 : 22.0
                    // Slot 11 also pushes the param extrusion thickness by ±0.3,
                    // so expected area delta is width change × 14 mm × live thickness.
                    let expectedDelta = (nextW - prevW) * 14.0 * Double(paramTop.z)
                    let r = await workSession.currentRevision()
                    let st = try await workSession.applySketch(.dimension(paramSketchID, contour: 0, edge: 0, value: nextW),
                                                               baseRevision: r)
                    committed = st
                    paramWidth = nextW
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore, st.bodies.contains(where: { $0.body == paramBodyID }),
                          abs((st.volume - volBefore) - expectedDelta) < max(0.05, abs(expectedDelta) * 0.002) else {
                        throw fail("dimension rebuild lost or mis-sized param body: delta=\(st.volume - volBefore), expected=\(expectedDelta), thickness=\(paramTop.z), width \(prevW)->\(nextW)")
                    }

                case 2:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing for through") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let cx = 24.0 + Double(cycles % 8) * 4.0
                    let cy = 16.0 + Double((cycles / 8) % 7) * 3.0
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .through, body: mainBodyID, face: Int32(top.element), plane: 3, profile: 1, data: [cx, cy, 8]))
                    committed = st
                    edits += 1
                    // Built-in profile 1 receives diameter 8 mm (radius 4 mm); the
                    // full cut removes π·4²·thickness, not the older >500 mm³ guess.
                    let expectedRemoved = Double.pi * 4.0 * 4.0 * top.z
                    let removed = volBefore - st.volume
                    guard abs(removed - expectedRemoved) < max(0.5, expectedRemoved * 0.01),
                          st.bodies.count == bodiesBefore else {
                        throw fail("through cut removed \(removed) mm³, expected \(expectedRemoved) mm³: \(st.volume) from \(volBefore)")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                case 3:
                    guard let top = topFace(committed, mainBodyID) else { throw fail("main top face missing for blind cut") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let cx = 28.0 + Double(cycles % 6) * 4.0
                    let cy = 20.0 + Double((cycles / 6) % 4) * 3.0
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .cut, body: mainBodyID, face: Int32(top.element), plane: 3, profile: 1, amount: 2.5, data: [cx, cy, 10]))
                    committed = st
                    edits += 1
                    guard st.volume < volBefore - 100, st.volume > volBefore - 400, st.bodies.count == bodiesBefore else {
                        throw fail("blind cut volume out of range: \(st.volume) from \(volBefore)")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                case 4, 5:
                    // Fillet (4) / chamfer (5) with preview precheck on live edge IDs.
                    let op: Operation = poolSlot == 4 ? .fillet : .chamfer
                    let edges = (committed.mesh?.metrics ?? []).filter { $0.kind == 1 && $0.body == UInt32(mainBodyID) }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    var chosen: ModelEdit?
                    if !edges.isEmpty {
                        await workSession.discard()
                        for offset in 0..<min(8, edges.count) {
                            let e = edges[(cycles + offset * 3) % edges.count]
                            let candidateCmd = ModelEdit(op: op, body: mainBodyID, amount: 0.8, data: [Double(e.element)])
                            let r = await workSession.currentRevision()
                            if let pv = try? await workSession.apply(candidateCmd, revision: r, preview: true),
                               abs(pv.volume - volBefore) > 1e-3, pv.bodies.count == bodiesBefore {
                                chosen = candidateCmd
                                break
                            }
                        }
                        await workSession.discard()
                    }
                    if let chosen {
                        let st = try await commitEdit(workSession, chosen)
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        guard st.bodies.count == bodiesBefore, abs(st.volume - volBefore) > 1e-3 else {
                            throw fail("\(op) commit changed topology unexpectedly")
                        }
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    } else {
                        // Topology-dependent target not valid right now: fall back to a real pushPull.
                        guard let top = topFace(committed, mainBodyID) else { throw fail("fallback top missing") }
                        let st = try await commitEdit(workSession,
                            ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 0.2))
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    }

                case 6:
                    // Shell on a dynamically chosen face, preview prechecked, then reverted.
                    let faces = (committed.mesh?.metrics ?? []).filter { $0.kind == 0 && $0.body == UInt32(mainBodyID) }
                        .sorted { abs($0.nz) > abs($1.nz) }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    var shellCmd: ModelEdit?
                    if !faces.isEmpty {
                        await workSession.discard()
                        for f in faces.prefix(4) {
                            let candidateCmd = ModelEdit(op: .shell, body: mainBodyID, amount: 0.8, data: [Double(f.element)])
                            let r = await workSession.currentRevision()
                            if let pv = try? await workSession.apply(candidateCmd, revision: r, preview: true),
                               pv.volume < volBefore - 10, pv.bodies.count == bodiesBefore {
                                shellCmd = candidateCmd
                                break
                            }
                        }
                        await workSession.discard()
                    }
                    if let shellCmd {
                        let st = try await commitEdit(workSession, shellCmd)
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        guard st.volume < volBefore - 10 else { throw fail("shell commit did not thin body") }
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    } else {
                        guard let top = topFace(committed, mainBodyID) else { throw fail("shell fallback top missing") }
                        let st = try await commitEdit(workSession,
                            ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 0.2))
                        committed = st
                        edits += 1
                        try await saveCommitted()
                        committed = try await undoBack(workSession, volBefore, bodiesBefore)
                        try await saveCommitted()
                    }

                case 7:
                    // Sketch constraint add/remove and in-place sketch edit + rebuild.
                    let currentSketch = committed.sketches.first(where: { $0.id == paramSketchID })
                    let existingHeightConstraint = currentSketch?.constraints.first(where: {
                        $0.kind == .length && $0.contour == 0 && $0.edge == 1
                    })
                    if let existing = existingHeightConstraint {
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(.removeConstraint(paramSketchID, constraint: existing.id), baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == paramSketchID })?.constraints.contains(where: { $0.id == existing.id }) == false else {
                            throw fail("constraint remove did not take effect")
                        }
                    } else {
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(
                            .addConstraint(paramSketchID, SketchConstraint(id: 0, kind: .length, contour: 0, edge: 1, value: 14)),
                            baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == paramSketchID })?.constraints.contains(where: {
                            $0.kind == .length && $0.contour == 0 && $0.edge == 1
                        }) == true else { throw fail("constraint add did not take effect") }
                    }
                    edits += 1
                    try await saveCommitted()
                    if (cycles / 12).isMultiple(of: 2) {
                        var d = Draft(plane: 0)
                        d.id = auxSketchID
                        d.name = "soak-aux-circle"
                        auxRadius = auxRadius > 5.6 ? 5.5 : 6.0
                        d.addCircle(center: SketchUV(u: -120, v: 120), radius: auxRadius)
                        let r = await workSession.currentRevision()
                        let st = try await workSession.applySketch(.put(d), baseRevision: r)
                        committed = st
                        guard st.sketches.first(where: { $0.id == auxSketchID })?.profiles.first?.radius ?? 0 > 5 else {
                            throw fail("aux circle put edit lost")
                        }
                        edits += 1
                    } else {
                        let r = await workSession.currentRevision()
                        committed = try await workSession.applySketch(.rebuild(paramSketchID), baseRevision: r)
                        guard committed.bodies.contains(where: { $0.body == paramBodyID }) else {
                            throw fail("sketch rebuild dropped param body")
                        }
                    }

                    try await saveCommitted()

                case 8:
                    // Multi-body copy, visibility toggle off/on, then revert to baseline body set.
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let knownIDs = Set(committed.bodies.map { $0.body })
                    let copied = try await commitEdit(workSession,
                        ModelEdit(op: .copy, body: mainBodyID, vector: SIMD3(-140, 0, 0)))
                    committed = copied
                    edits += 1
                    try await saveCommitted()
                    guard copied.bodies.count == bodiesBefore + 1,
                          let newBodyID = copied.bodies.first(where: { !knownIDs.contains($0.body) })?.body else {
                        throw fail("copy did not create one distinct new body")
                    }
                    let hidden = try await commitEdit(workSession, ModelEdit(op: .visibility, body: newBodyID))
                    committed = hidden
                    try await saveCommitted()
                    guard abs(hidden.bodies.first(where: { $0.body == newBodyID })?.amount ?? 1) < 0.5 else {
                        throw fail("visibility toggle did not hide copied body")
                    }
                    let shown = try await commitEdit(workSession, ModelEdit(op: .visibility, body: newBodyID))
                    committed = shown
                    try await saveCommitted()
                    guard abs(shown.bodies.first(where: { $0.body == newBodyID })?.amount ?? 0) > 0.5 else {
                        throw fail("visibility toggle did not restore copied body")
                    }
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()
                    guard Set(committed.bodies.map { $0.body }) == knownIDs else {
                        throw fail("copy undo did not restore original body IDs")
                    }

                case 9:
                    // Inline extrusion of a new separate body, then undo back.
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let st = try await commitEdit(workSession, ModelEdit(op: .extrude, amount: 3, data: [300, -100, 10, 8]))
                    committed = st
                    edits += 1
                    guard st.bodies.count == bodiesBefore + 1, st.volume > volBefore + 150 else {
                        throw fail("separate body extrude failed")
                    }
                    try await saveCommitted()
                    committed = try await undoBack(workSession, volBefore, bodiesBefore)
                    try await saveCommitted()

                default:
                    // Secondary body pushPull keeps multi-body parametric edits active.
                    guard let top = topFace(committed, paramBodyID) else { throw fail("param top missing for pushPull") }
                    let volBefore = committed.volume
                    let bodiesBefore = committed.bodies.count
                    let delta = paramPullOffset >= 0.2 ? -0.3 : 0.3
                    paramPullOffset += delta
                    let st = try await commitEdit(workSession,
                        ModelEdit(op: .pushPull, body: paramBodyID, face: Int32(top.element), amount: delta))
                    committed = st
                    edits += 1
                    try await saveCommitted()
                    guard st.bodies.count == bodiesBefore,
                          abs(st.volume - (volBefore + top.size * delta)) < max(0.1, top.size * 0.01) else {
                        throw fail("param body pushPull volume mismatch: \(st.volume) vs \(volBefore)")
                    }
                }
                preview = nil
                edit = nil
                cycles += 1

                let now = ProcessInfo.processInfo.systemUptime
                busy = false
                let elapsedGroup = now - groupStart
                if let appeared = ViewportFrameProbe.feedbackAt, appeared >= groupStart {
                    feedbackMs = max(feedbackMs, (appeared - groupStart) * 1000)
                    feedbackCount += 1
                } else if elapsedGroup >= 0.2 {
                    throw fail("missing progress slot=\(poolSlot) seconds=\(elapsedGroup)")
                }
                thermal = max(thermal, ProcessInfo.processInfo.thermalState.rawValue)
                slotPeaks[poolSlot] = max(slotPeaks[poolSlot], elapsedGroup)
                maxEditGroupSeconds = max(maxEditGroupSeconds, elapsedGroup)
                // Recovery spot check against the exact last checkpoint state.
                if now - lastRecoveryCheck >= 8, let savedURL = lastSavedURL {
                    let snaps = try await workSession.snapshots()
                    guard snaps.count <= 20, snaps.contains(where: { $0.path == savedURL.path }) else {
                        throw fail("recovery snapshots missing or unbounded: \(snaps.count)")
                    }
                    let rs = DocumentSession()
                    let (recovered, _) = try await rs.load(savedURL)
                    guard abs(recovered.volume - lastSavedVolume) < 0.05,
                          recovered.bodies.count == lastSavedBodies else {
                        throw fail("mixed recovery readback mismatch: \(recovered.volume) vs \(lastSavedVolume)")
                    }
                    recoveryMs = max(recoveryMs, (ProcessInfo.processInfo.systemUptime - now) * 1000)
                    recoveryChecks += 1
                    lastRecoveryCheck = now
                }

                // Rotate four verified snapshots. Retire a slot only after its successor reopens.
                if now - lastSlotSave >= 4 {
                    let slotIndex = reopenCursor % 4
                    reopenCursor += 1
                    let savedVol = try await workSession.currentVolume()
                    let savedBodies = committed.bodies.count
                    let folder = slotRoot.appendingPathComponent(String(reopenCursor))
                    try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
                    let slotURL = folder.appendingPathComponent("mixed-slot-\(slotIndex).rad3d")
                    let (expectedID, expectedRevision) = try await workSession.writeSoakSlot(slotURL)
                    let rs = DocumentSession()
                    let (reopened, _) = try await rs.load(slotURL)
                    let undoEmpty = await rs.canUndoNow() == false
                    guard await rs.documentID() == expectedID, await rs.currentRevision() == expectedRevision else {
                        throw fail("slot identity or revision changed")
                    }
                    guard abs(reopened.volume - savedVol) < 0.05, reopened.bodies.count == savedBodies, undoEmpty else {
                        throw fail("slot \(slotIndex) reopen mismatch: vol \(reopened.volume)/\(savedVol) bodies \(reopened.bodies.count)/\(savedBodies) undoEmpty=\(undoEmpty)")
                    }
                    if let previous = slots[slotIndex] { try FileManager.default.removeItem(at: previous) }
                    slots[slotIndex] = folder
                    reopens += 1
                    lastSlotSave = now
                }

                // STEP/STL export + independent STEP readback.
                if now - lastExport >= 9 {
                    for item in committed.bodies where item.amount == 0 {
                        committed = try await commitEdit(workSession, ModelEdit(op: .visibility, body: item.body))
                    }
                    let volNow = try await workSession.currentVolume()
                    let bodyCountNow = committed.bodies.count
                    _ = try await exportRoundTrip(workSession, volNow, bodyCountNow)
                    exportReadbacks += 1
                    lastExport = now
                }

                // Expected failures must be refused without touching formal geometry/history.
                if now - lastReject >= 5 {
                    guard let top = topFace(committed, mainBodyID) else { throw fail("reject top face missing") }
                    let volBefore = try await workSession.currentVolume()
                    let revBefore = await workSession.currentRevision()
                    let stepsBefore = await workSession.historyStats().steps
                    let badCmd: ModelEdit
                    switch rejectCursor % 3 {
                    case 0:
                        let edgeID = (committed.mesh?.metrics ?? []).first(where: { $0.kind == 1 && $0.body == UInt32(mainBodyID) })?.element ?? top.element
                        badCmd = ModelEdit(op: .fillet, body: mainBodyID, amount: 500, data: [Double(edgeID)])
                    case 1:
                        badCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: -500)
                    default:
                        badCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: Double.nan)
                    }
                    rejectCursor += 1
                    var rejected = false
                    do {
                        _ = try await workSession.apply(badCmd, revision: revBefore, preview: true)
                    } catch {
                        rejected = true
                    }
                    await workSession.discard()
                    let volAfter = try await workSession.currentVolume()
                    let revAfter = await workSession.currentRevision()
                    let stepsAfter = await workSession.historyStats().steps
                    guard rejected, abs(volAfter - volBefore) < 1e-6, revAfter == revBefore, stepsAfter == stepsBefore else {
                        throw fail("expected rejection failed: rejected=\(rejected) volDelta=\(volAfter - volBefore) revDelta=\(revAfter - revBefore) stepDelta=\(stepsAfter - stepsBefore)")
                    }
                    expectedRejects += 1
                    lastReject = now
                }

                // Simulated background/foreground notifications: preview must not auto-commit.
                if now - lastLifecycle >= 15 {
                    guard let top = topFace(committed, mainBodyID) else { throw fail("lifecycle top face missing") }
                    let volBefore = try await workSession.currentVolume()
                    let revBefore = await workSession.currentRevision()
                    let stepsBefore = await workSession.historyStats().steps
                    let pvCmd = ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 3)
                    let pv = try await workSession.apply(pvCmd, revision: revBefore, preview: true)
                    preview = pv
                    let center = NotificationCenter.default
                    center.post(name: UIApplication.willResignActiveNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.didEnterBackgroundNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.willEnterForegroundNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 25_000_000)
                    center.post(name: UIApplication.didBecomeActiveNotification, object: nil)
                    try? await Task.sleep(nanoseconds: 80_000_000)
                    lifecycleNotifications += 4
                    let volAfter = try await workSession.currentVolume()
                    let revAfter = await workSession.currentRevision()
                    let stepsAfter = await workSession.historyStats().steps
                    guard abs(volAfter - volBefore) < 1e-6, revAfter == revBefore, stepsAfter == stepsBefore,
                          preview?.id == pv.id else {
                        throw fail("lifecycle notification committed or dropped preview")
                    }
                    preview = nil
                    await workSession.discard()
                    lastLifecycle = now
                }

                // Periodic memory sampling and ~4 s progress snapshot.
                if now - lastMemory >= 2 {
                    let mb = residentMemoryMB()
                    let fp = memoryFootprintMB()
                    residentPeak = max(residentPeak, mb)
                    footprintPeak = max(footprintPeak, fp)
                    memorySamples.append((now - started, fp, mb))
                    lastMemory = now
                }
                if now - lastProgress >= 4 {
                    let h = await workSession.historyStats()
                    writeSoakProgress(
                        "elapsed=\(f1(now - started)) cycles=\(cycles) residentMB=\(f1(residentMemoryMB())) " +
                        "footprintMB=\(f1(memoryFootprintMB())) maxAutoSave=\(f3(maxAutoSaveSeconds)) ops=\(edits) " +
                        "maxGroup=\(f3(maxEditGroupSeconds)) maxWait=\(f3(maxCommitToSaveStartSeconds)) maxWrite=\(f3(maxAutoSaveWriteSeconds)) " +
                        "historySteps=\(h.steps) reopens=\(reopens) expectedRejects=\(expectedRejects)", run: run)
                    lastProgress = now
                }

                try? await Task.sleep(nanoseconds: 20_000_000)
            }

            preview = nil
            edit = nil
            await workSession.discard()
            guard committed.bodies.count == baseBodiesCount,
                  committed.bodies.allSatisfy({ $0.amount != 0 }) else {
                throw fail("end-of-loop body set or visibility drifted: \(committed.bodies.count) vs \(baseBodiesCount)")
            }

            // Exercise the actual command handler, including publication and checkpoint.
            let prior = committed
            ViewportFrameProbe.feedbackFrame = nil
            ViewportFrameProbe.trackFeedback = true
            defer { ViewportFrameProbe.trackFeedback = false }
            let requestTime = ProcessInfo.processInfo.systemUptime
            modifySketchObject(.rebuild(paramSketchID))
            while busy {
                try await Task.sleep(nanoseconds: 5_000_000)
            }
            ViewportFrameProbe.trackFeedback = false
            let actualMs = (ProcessInfo.processInfo.systemUptime - requestTime) * 1000
            guard failure == nil, !recoveryFailed, committed.revision > prior.revision,
                  abs(committed.volume - prior.volume) < 0.05,
                  let frame = ViewportFrameProbe.feedbackFrame, frame >= requestTime else {
                throw fail("editor rebuild or progress missing duration=\(actualMs) error=\(failure ?? "-")")
            }
            let responseMs = (frame - requestTime) * 1000
            guard responseMs <= 200 else { throw fail("editor feedback ms=\(responseMs)") }
            await sampleHistory()

            // Final 30-step pushPull ladder + exact 30 undo / 30 redo verification.
            var cursor = committed
            var ladder: [Double] = [cursor.volume]
            for step in 1...30 {
                guard let top = topFace(cursor, mainBodyID) else { throw fail("final ladder top missing") }
                cursor = try await workSession.apply(
                    ModelEdit(op: .pushPull, body: mainBodyID, face: Int32(top.element), amount: 1),
                    revision: cursor.revision)
                committed = cursor
                await sampleHistory()
                ladder.append(cursor.volume)
                guard abs(ladder[step] - ladder[step - 1] - top.size) < max(0.1, top.size * 0.01) else {
                    throw fail("ladder step \(step) delta mismatch")
                }
            }
            var undo30 = 0
            var redo30 = 0
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .undo), revision: cursor.revision)
                committed = cursor
                await sampleHistory()
                guard abs(cursor.volume - ladder[30 - step]) < 0.05 else {
                    throw fail("mixed undo \(step) volume mismatch: \(cursor.volume) vs \(ladder[30 - step])")
                }
            }
            guard await workSession.canRedoNow() else { throw fail("no redo available after 30 undos") }
            undo30 = 1
            for step in 1...30 {
                cursor = try await workSession.apply(ModelEdit(op: .redo), revision: cursor.revision)
                committed = cursor
                await sampleHistory()
                guard abs(cursor.volume - ladder[step]) < 0.05 else {
                    throw fail("mixed redo \(step) volume mismatch: \(cursor.volume) vs \(ladder[step])")
                }
            }
            redo30 = 1

            // Final forced checkpoint and recovery verification.
            let finalSnaps = try await workSession.checkpoint("最终恢复", force: true)
            guard let finalSnap = finalSnaps.first, finalSnaps.count <= 20 else {
                throw fail("final checkpoint failed or unbounded")
            }
            let lastCommitToSave = maxCommitToSaveStartSeconds
            let fs = DocumentSession()
            let (finalRecovered, _) = try await fs.load(finalSnap)
            guard abs(finalRecovered.volume - cursor.volume) < 0.05,
                  finalRecovered.bodies.count == cursor.bodies.count else {
                throw fail("final recovery snapshot readback mismatch")
            }

            let endMemory = residentMemoryMB()
            let endFootprint = memoryFootprintMB()
            residentPeak = max(residentPeak, endMemory)
            footprintPeak = max(footprintPeak, endFootprint)
            let elapsed = ProcessInfo.processInfo.systemUptime - started
            memorySamples.append((elapsed, endFootprint, endMemory))
            let historyEnd = await workSession.historyStats()

            // Memory plateau: last-25% time window mean vs 25%-50% time window mean.
            func meanFootprint(_ values: [Double]) -> Double {
                guard !values.isEmpty else { return 0 }
                return values.reduce(0, +) / Double(values.count)
            }
            let lateWindow = memorySamples.filter { $0.t >= 0.75 * elapsed }.map { $0.footprint }
            let midWindow = memorySamples.filter { $0.t >= 0.25 * elapsed && $0.t < 0.50 * elapsed }.map { $0.footprint }
            let quarterCount = max(1, memorySamples.count / 4)
            let lateMean = lateWindow.isEmpty
                ? meanFootprint(memorySamples.suffix(quarterCount).map { $0.footprint })
                : meanFootprint(lateWindow)
            let midMean = midWindow.isEmpty
                ? meanFootprint(memorySamples.prefix(quarterCount).map { $0.footprint })
                : meanFootprint(midWindow)
            let plateauLimit = max(40.0, midMean * 0.25)
            let footprintPlateauOk = (lateMean - midMean) <= plateauLimit ? 1 : 0
            let memoryEndDeltaMB = endFootprint - footprintBaseline
            let autoSaveUnder5 = (maxAutoSaveSeconds < 5 && maxAutoSaveWriteSeconds < 5 && lastCommitToSave < 5) ? 1 : 0

            guard autoSaveUnder5 == 1, undo30 == 1, redo30 == 1, footprintPlateauOk == 1,
                  elapsed >= duration, edits > 0, reopens > 0, exportReadbacks > 0,
                  expectedRejects >= 3, lifecycleNotifications >= 4, checkpoints > 0, recoveryChecks > 0 else {
                throw fail("final gates not met: maxWait=\(f3(maxCommitToSaveStartSeconds)) maxWrite=\(f3(maxAutoSaveWriteSeconds)) maxTotal=\(f3(maxAutoSaveSeconds)) autoSave=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) footprintPlateau=\(footprintPlateauOk) elapsed=\(f2(elapsed))/\(f2(duration)) reopens=\(reopens) exports=\(exportReadbacks) rejects=\(expectedRejects) lifecycle=\(lifecycleNotifications) recoveryChecks=\(recoveryChecks)")
            }

            probe.sample()
            let stages = await workSession.peakStageTimes()
            let peaks = slotPeaks.map(f3).joined(separator: ",")
            let timing = "arrayMs=\(f3(arrayMs)) editorMs=\(f3(actualMs)) editorFeedbackMs=\(f3(responseMs)) "
            let diagnostics = timing + "\(stages) uploadMs=\(f3(ViewportFrameProbe.uploadMs)) slotSeconds=\(peaks) " +
                "maxMainGapMs=\(f3(probe.maxGap * 1000)) feedbackMs=\(f3(feedbackMs)) feedbackN=\(feedbackCount) " +
                "thermalPeak=\(thermal) recoveryMs=\(f3(recoveryMs)) peakSteps=\(peakSteps) peakBytes=\(peakBytes) "
            guard probe.maxGap <= 1, feedbackCount > 0, feedbackMs <= 200,
                  peakSteps <= 50, peakBytes <= 128 * 1024 * 1024 else { throw fail(diagnostics) }
            writeMixedReport(
                "PASS mixedSoak seconds=\(f2(elapsed)) clock=uptime edits=\(edits) cycles=\(cycles) maxGroup=\(f3(maxEditGroupSeconds)) " + diagnostics +
                "autoSaveUnder5=\(autoSaveUnder5) undo30=\(undo30) redo30=\(redo30) " +
                "residentBaselineMB=\(f2(baseline)) residentPeakMB=\(f2(residentPeak)) residentEndMB=\(f2(endMemory)) " +
                "physFootprintBaselineMB=\(f2(footprintBaseline)) physFootprintPeakMB=\(f2(footprintPeak)) physFootprintEndMB=\(f2(endFootprint)) " +
                "historyBaselineSteps=\(historyBaseline.steps) historyBaselineBytes=\(historyBaseline.bytes) historyEndSteps=\(historyEnd.steps) historyEndBytes=\(historyEnd.bytes) " +
                "maxAutoSaveSeconds=\(f3(maxAutoSaveSeconds)) maxAutoSaveWriteSeconds=\(f3(maxAutoSaveWriteSeconds)) maxCommitToSaveStartSeconds=\(f3(lastCommitToSave)) " +
                "expectedRejects=\(expectedRejects) reopens=\(reopens) exportReadbacks=\(exportReadbacks) " +
                "lifecycleNotifications=\(lifecycleNotifications) lifecycle=simulated-notifications " +
                "memoryEndDeltaMB=\(f2(memoryEndDeltaMB)) footprintPlateauOk=\(footprintPlateauOk) " +
                "footprintMidMeanMB=\(f2(midMean)) footprintLateMeanMB=\(f2(lateMean)) " +
                "checkpoints=\(checkpoints) recoveryChecks=\(recoveryChecks) bodies=\(committed.bodies.count)")
        } catch {
            writeMixedReport("FAIL mixedSoak \(cleanMessage(error.localizedDescription))")
        }
    }
}
#endif
#endif
