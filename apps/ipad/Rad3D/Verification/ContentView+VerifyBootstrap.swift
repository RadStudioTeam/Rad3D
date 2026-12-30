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
    func verifyRebindFlow(_ input: ReferenceDiagnosis.Input, stopAtPreview: Bool) async throws {
        func fail(_ step: String) -> Error {
            NSError(domain: "Rebind", code: 1, userInfo: [NSLocalizedDescriptionKey: step + " " + (failure ?? "")])
        }
        guard let mesh = committed.mesh, input.feature == 2, input.eligible.count == 12 else {
            throw fail("diagnosis")
        }
        let base = committed
        camera = Camera()
        beginRepair(input)
        guard edit?.repairInput == input, preview == nil else { throw fail("enter") }
        let chosen = input.eligible[5]
        func screen() -> CGPoint { camera.project(chosen.point, mesh: mesh, viewport: canvasSize) }
        camera.scale = 0.01
        pickRepairOption(screen())
        guard edit?.repairChoice == nil, preview == nil else { throw fail("ambiguous") }
        camera.scale = 1
        pickRepairOption(screen())
        guard edit?.repairChoice == chosen else { throw fail("choice") }
        edit?.amount = 0.5
        guard let first = edit else { throw fail("prepare") }
        updateModelPreview(first)
        guard await waitForModelPreview(first), modelConfirmEnabled(first), committed.id == base.id else {
            throw fail("preview")
        }
        if stopAtPreview { return }
        cancelEditCommand()
        guard edit == nil, preview == nil, committed.id == base.id else { throw fail("cancel") }
        await session.discard()
        beginRepair(input)
        pickRepairOption(screen())
        edit?.amount = 0.5
        guard let command = edit, command.repairChoice == chosen else { throw fail("retry") }
        updateModelPreview(command)
        guard await waitForModelPreview(command), modelConfirmEnabled(command) else { throw fail("retry preview") }
        let expected = preview?.volume
        runModel(command)
        guard await waitForIdle(), edit == nil, failure == nil, committed.revision == base.revision + 1,
              committed.volume == expected, abs(committed.volume - base.volume) > 0.1 else { throw fail("confirm") }
        let file = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".rad3d")
        defer { try? FileManager.default.removeItem(at: file) }
        _ = try await session.save(to: file, diskRevision: nil)
        let (opened, _) = try await DocumentSession().load(file)
        guard abs(opened.volume - committed.volume) < 0.001 else { throw fail("reopen") }
        runModel(ModelEdit(op: .undo))
        guard await waitForIdle(), abs(committed.volume - base.volume) < 0.001,
              try await session.repairInputs().first?.feature == 2 else { throw fail("undo") }
        runModel(ModelEdit(op: .redo))
        guard await waitForIdle(), committed.volume == expected else { throw fail("redo") }
    }

    func runVerificationStartupTasks() async {
            let process = ProcessInfo.processInfo
            if process.arguments.contains("--theme-light") {
                appTheme = AppThemePreference.light.rawValue
            } else if process.arguments.contains("--theme-dark") {
                appTheme = AppThemePreference.dark.rawValue
            }
            if process.arguments.contains("--show-open-source-licenses") {
                showOpenSourceLicenses = true
                return
            }
            if process.arguments.contains("--show-pattern-icon") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                d.addSegment(from: SketchUV(u: 5, v: 8), to: SketchUV(u: 65, v: 8), through: nil)
                d.addSegment(from: SketchUV(u: 65, v: 8), to: SketchUV(u: 65, v: 42), through: nil)
                d.addSegment(from: SketchUV(u: 65, v: 42), to: SketchUV(u: 5, v: 42), through: nil)
                d.addSegment(from: SketchUV(u: 5, v: 42), to: SketchUV(u: 5, v: 8), through: nil)
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first { d.apply(sketch) }
                    d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                    d.fitToContent(canvas: canvasSize)
                    committed = state
                    draft = d
                    lastStableDraft = d
                    patternMode = .circularPattern
                    if process.arguments.contains("--activate-pattern") {
                        try? await Task.sleep(nanoseconds: 300_000_000)
                        profileEdit = ProfileEdit(.circularPattern)
                    }
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-ellipse-pad") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                if let oval = SketchPrimitive.ellipse.profile(from: SketchUV(u: 30, v: 25),
                                                             to: SketchUV(u: 39.1875, v: 31.25)) {
                    d.profiles = [oval]
                    d.profiles[0].ellipse = SketchEllipse(x: 9.1875, y: 6.25, angle: 0)
                    d.profiles[0].start = SketchUV(u: 30, v: 25)
                }
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first { d.apply(sketch) }
                    d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                    d.fitToContent(canvas: canvasSize)
                    committed = state
                    draft = d
                    lastStableDraft = d
                    try? await Task.sleep(nanoseconds: 300_000_000)
                    shapeField = .ellipse(.major)
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-planes") { sketchPlaneMode = true }
            if process.arguments.contains("--show-edge-tool") {
                do {
                    committed = try await session.sample()
                    draft = nil
                    lastStableDraft = nil
                    camera = Camera(tilt: -0.95)
                    if let firstBody = committed.bodies.first(where: { $0.amount != 0 }) {
                        target = firstBody.body
                        var edgeIDs = [PickID]()
                        if let mesh = committed.mesh, let lines = mesh.buffers["segments"], let refs = mesh.buffers["edges"],
                           lines.count % 24 == 0, refs.count == lines.count / 3 {
                            refs.withUnsafeBytes { raw in
                                for i in 0..<(lines.count / 24) {
                                    let body = raw.loadUnaligned(fromByteOffset: i * 8, as: UInt32.self)
                                    let element = raw.loadUnaligned(fromByteOffset: i * 8 + 4, as: UInt32.self)
                                    guard body == UInt32(firstBody.body) else { continue }
                                    let id = PickID(body, element)
                                    if !edgeIDs.contains(id) { edgeIDs.append(id) }
                                }
                            }
                        }
                        selection.kind = .edge
                        selection.multiple = true
                        selection.ids = Array(edgeIDs.prefix(process.arguments.contains("--idle") ? 1 : 3))
                        if process.arguments.contains("--fillet") {
                            var cmd = ModelEdit(op: .fillet, body: firstBody.body, amount: 3)
                            cmd.data = selection.ids.map { Double($0.y) }.sorted()
                            edit = cmd
                        } else if !process.arguments.contains("--idle") {
                            pendingEdgeTool = .fillet
                        }
                    }
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-model-move") || process.arguments.contains("--show-model-pad") {
                do {
                    committed = try await session.sample()
                    draft = nil
                    lastStableDraft = nil
                    camera = Camera(tilt: -0.95)
                    if let firstBody = committed.bodies.first(where: { $0.amount != 0 }) {
                        target = firstBody.body
                        selection.kind = .body
                        selection.multiple = false
                        selection.ids = [PickID(UInt32(firstBody.body), 0)]
                        var cmd = ModelEdit(op: .move, body: firstBody.body)
                        cmd.vector = SIMD3<Double>(12, 0, 0)
                        edit = cmd
                        if process.arguments.contains("--show-model-pad") {
                            try await Task.sleep(nanoseconds: 450_000_000)
                            modelBuffer = "12.5"
                            modelNumber = ModelNumber(title: "X", unit: "mm", key: \.vector.x)
                        }
                    }
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-selected-spline") {
                var d = Draft(plane: 0)
                d.name = "样条模式验证"
                _ = d.applySplineStroke(mode: .fit, stroke: [
                    SketchUV(u: -30, v: -12), SketchUV(u: -10, v: 16),
                    SketchUV(u: 14, v: -10), SketchUV(u: 34, v: 12)])
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first { d.apply(sketch) }
                    d.picks = [SketchPick(kind: .edge, contour: 0, index: 0)]
                    d.fitToContent(canvas: canvasSize)
                    d.scale *= 0.8
                    committed = state
                    draft = d
                    lastStableDraft = d
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-sketch-3d") {
                do {
                    committed = try await session.sample()
                    let topFace = committed.mesh?.metrics.first(where: {
                        $0.kind == 0 && $0.nz > 0.99
                    })
                    let support = topFace.map { PickID($0.body, $0.element) } ?? .zero
                    var d = makeDraft(plane: topFace != nil ? 3 : 0, support: support)
                    d.addSegment(from: SketchUV(u: -22, v: -14), to: SketchUV(u: 22, v: -14), through: nil)
                    d.addSegment(from: SketchUV(u: 22, v: -14), to: SketchUV(u: 22, v: 14), through: nil)
                    d.addSegment(from: SketchUV(u: 22, v: 14), to: SketchUV(u: -22, v: 14), through: nil)
                    d.addSegment(from: SketchUV(u: -22, v: 14), to: SketchUV(u: -22, v: -14), through: nil)
                    d.addCircle(center: SketchUV(u: 0, v: 0), radius: 7)
                    let state = try await session.applySketch(.put(d))
                    committed = state
                    if let snapshot = state.sketches.last { d.apply(snapshot) }
                    draft = d
                    lastStableDraft = d
                    try? await Task.sleep(nanoseconds: 250_000_000)
                    beginSketch3DInspection(for: d, initialDelta: CGPoint(x: -55, y: -95))
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-plane-entry") {
                sketchPlaneMode = true
                Task { @MainActor in
                    try? await Task.sleep(nanoseconds: 900_000_000)
                    guard sketchPlaneMode else { return }
                    sketchPlaneMode = false
                    beginSketchEntry(plane: 0)
                }
                return
            }
            if process.arguments.contains("--show-rotated-dimensions") {
                var d = Draft(plane: 0)
                d.name = "旋转标注验证"
                d.addSegment(from: SketchUV(u: -42, v: -24), to: SketchUV(u: 18, v: -24),
                             through: nil, automatic: .horizontal)
                d.constraints.append(SketchConstraint(id: d.nextConstraintID, kind: .length,
                                                      contour: 0, edge: 0, value: 60))
                d.addCircle(center: SketchUV(u: 32, v: 20), radius: 11)
                d.addSegment(from: SketchUV(u: -40, v: 22), to: SketchUV(u: -12, v: 40), through: nil)
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first(where: { $0.name == d.name }) {
                        d.apply(sketch)
                    }
                    d.fitToContent(canvas: canvasSize)
                    d.rotation = 0.52
                    d.showRelations = true
                    d.showDimensions = true
                    d.showAllMeasurements = true
                    d.labelOffsets[DimensionKey.edge(0, 0, .length)] =
                        d.labelVector(CGPoint(x: 30, y: -72), canvas: canvasSize)
                    d.labelOffsets[DimensionKey.edge(1, 0, .radius)] =
                        d.labelVector(CGPoint(x: 64, y: 36), canvas: canvasSize)
                    committed = state
                    draft = d
                    lastStableDraft = d
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-live-arc") {
                draft = Draft(plane:0)
                lastStableDraft = draft
                return
            }
            if process.arguments.contains("--show-inspector") {
                var d = Draft(plane:0)
                d.name = "草图 01"
                let moved = process.arguments.contains("--moved-length")
                if moved {
                    d.addSegment(from:SketchUV(u:-26,v:0),to:SketchUV(u:26,v:0),through:nil)
                } else {
                    d.addSegment(from:SketchUV(u:15,v:9),to:SketchUV(u:45,v:9),through:SketchUV(u:30,v:39))
                }
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first { d.apply(sketch) }
                    d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                    if moved { d.labelOffsets[.edge(0,0,.length)] = SketchUV(u:6,v:18) }
                    committed = state
                    draft = d
                    lastStableDraft = d
                    if process.arguments.contains("--show-pad") {
                        try await Task.sleep(nanoseconds:350_000_000)
                        openMeasure(.radius,false,.zero)
                    }
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-lifted-arc") {
                var d = Draft(plane:0)
                d.name = "圆弧回读"
                d.addSegment(from:SketchUV(u:5,v:20),to:SketchUV(u:55,v:20),through:SketchUV(u:30,v:45))
                do {
                    let state = try await session.applySketch(.put(d))
                    if let sketch = state.sketches.first { d.apply(sketch) }
                    committed = state
                    draft = d
                    lastStableDraft = d
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-ink") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                d.addSegment(from: SketchUV(u: 5, v: 3), to: SketchUV(u: 54, v: 40), through: nil)
                d.hint = "Apple Pencil 绘制"
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-slot") {
                guard var slot = SharedSlot.makeDraft(a:SketchUV(u:5,v:20), b:SketchUV(u:55,v:20),
                                                      width:18) else { return }
                slot.name = "腰形槽"
                slot.fitToContent()
                slot.hint = "腰形槽：共享直线 + 半圆轮廓"
                draft = slot
                lastStableDraft = slot
                return
            }
            if process.arguments.contains("--show-slot-handles") {
                var d = makeDraft(plane:0)
                let curved = process.arguments.contains("--arc")
                let a = SketchUV(u:0,v:0), b = SketchUV(u:60,v:0)
                let p = curved ? SketchPrimitive.arcSlot.through(a,b,SketchUV(u:30,v:20),widthPoint:SketchUV(u:30,v:26)) :
                    SketchPrimitive.slot.profile(from:a,to:SketchUV(u:60,v:20),width:16)
                if let p {
                    d.profiles = [p]
                    d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                    d.fitToContent(canvas:canvasSize)
                    d.scale *= 0.74
                    draft = d
                    lastStableDraft = d
                }
                return
            }
            if process.arguments.contains("--show-rectangle") {
                var d = makeDraft(plane:0)
                if let p = SketchPrimitive.threeRectangle.through(SketchUV(u:0,v:0),SketchUV(u:60,v:25),SketchUV(u:-12,v:30)) {
                    d.profiles = [p]
                    d.picks = [SketchPick(kind:.edge,contour:0,index:0)]
                    d.fitToContent(canvas:canvasSize)
                    d.scale *= 0.72
                    draft = d
                    lastStableDraft = d
                }
                return
            }
            if process.arguments.contains("--show-polygon") {
                var d = makeDraft(plane:0)
                d.profiles = [
                    SketchPrimitive.polygon(5).profile(from:SketchUV(u:0,v:0),to:SketchUV(u:19,v:12)),
                    SketchPrimitive.polygon(6,incircle:true).profile(from:SketchUV(u:0,v:65),to:SketchUV(u:18,v:72))
                ].compactMap { $0 }
                d.picks = [SketchPick(kind:.edge,contour:1,index:0)]
                d.fitToContent(canvas:canvasSize)
                d.showDimensions = true
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-analytic") {
                var d = makeDraft(plane:0)
                let a = SketchUV(u:0,v:0), b = SketchUV(u:60,v:0)
                d.profiles = [
                    SketchPrimitive.polygon(5).profile(from:SketchUV(u:5,v:80),to:SketchUV(u:25,v:80)),
                    SketchPrimitive.polygon(6,incircle:true).profile(from:SketchUV(u:59,v:80),to:SketchUV(u:75,v:80)),
                    SketchPrimitive.threeEllipse.through(SketchUV(u:5,v:38),SketchUV(u:25,v:48),SketchUV(u:0,v:48)),
                    SketchPrimitive.threeCircle.through(SketchUV(u:44,v:38),SketchUV(u:74,v:38),SketchUV(u:59,v:53)),
                    SketchPrimitive.arcSlot.through(a,b,SketchUV(u:30,v:-12),widthPoint:SketchUV(u:30,v:-18))
                ].compactMap { $0 }
                d.picks = [SketchPick(kind:.circle,contour:2,index:0)]
                d.fitToContent(canvas:canvasSize)
                d.showDimensions = false
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-primitives") {
                var d = makeDraft(plane:0)
                let examples: [(SketchPrimitive, Double, Double, Double, Double)] = [
                    (.rectangle, 8,58,48,86), (.circle,79,72,92,72),
                    (.ellipse,28,32,49,44), (.polygon(6),79,32,96,32),
                    (.slot,21,0,79,0), (.point,55,51,55,51)]
                for (tool,x,y,u,v) in examples {
                    if let profile = tool.profile(from:SketchUV(u:x,v:y),to:SketchUV(u:u,v:v)) {
                        d.profiles.append(profile)
                    }
                }
                _ = d.roundCorner(at:SketchPick(kind:.vertex,contour:0,index:2),drag:SketchUV(u:40,v:86))
                d.fitToContent(canvas:canvasSize)
                d.showDimensions = false
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-axis") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                let points = [SketchUV(u: 0, v: 0), SketchUV(u: 60, v: 0),
                              SketchUV(u: 60, v: 34), SketchUV(u: 0, v: 34)]
                for i in points.indices {
                    d.addSegment(from: points[i], to: points[(i + 1) % 4], through: nil)
                }
                d.addCircle(center: SketchUV(u: 30, v: 17), radius: 9)
                d.fitToContent(canvas: canvasSize)
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-constraints") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                d.addSegment(from: SketchUV(u: 5, v: 8), to: SketchUV(u: 65, v: 8), through: nil, automatic: .horizontal)
                d.addSegment(from: SketchUV(u: 65, v: 8), to: SketchUV(u: 65, v: 42), through: nil, automatic: .vertical)
                d.addSegment(from: SketchUV(u: 65, v: 42), to: SketchUV(u: 5, v: 42), through: nil, automatic: .horizontal)
                d.addSegment(from: SketchUV(u: 5, v: 42), to: SketchUV(u: 5, v: 8), through: nil, automatic: .vertical)
                d.addCircle(center: SketchUV(u: 35, v: 25), radius: 9)
                d.constraints.append(SketchConstraint(id: d.nextConstraintID, kind: .length,
                                                       contour: 0, edge: 0, value: 60))
                d.picks = [SketchPick(kind: .edge, contour: 0, index: 2)]
                d.fitToContent(canvas: canvasSize)
                d.hint = "直线 / 弧自动识别"
                draft = d
                lastStableDraft = d
                if process.arguments.contains("--show-constraint-list") {
                    try? await Task.sleep(nanoseconds: 300_000_000)
                    showConstraintList = true
                }
                return
            }
            if process.arguments.contains("--show-sketch-rotated") {
                var d = Draft(plane: 0)
                d.name = "草图 01"
                let corners = [SketchUV(u: -30, v: -15), SketchUV(u: 30, v: -15),
                               SketchUV(u: 30, v: 15), SketchUV(u: -30, v: 15),
                               SketchUV(u: -30, v: -15)]
                for (a, b) in zip(corners, corners.dropFirst()) {
                    d.addSegment(from: a, to: b, through: nil)
                }
                d.centerOnSketchOrigin()
                d.rotation = .pi / 6
                draft = d
                lastStableDraft = d
                return
            }
            if process.arguments.contains("--show-cylinder") {
                do {
                    var circle = makeDraft(plane: 0)
                    circle.addCircle(center: SketchUV(u: 0, v: 0), radius: 25)
                    let state = try await session.applySketch(.put(circle))
                    guard let sketch = state.sketches.first else { return }
                    committed = try await session.apply(ModelEdit(op: .extrude, sketchId: sketch.id, amount: 35),
                                                         revision: state.revision)
                    draft = nil
                    camera = Camera(tilt: -1.10)
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-sketch-world") {
                do {
                    var d = makeDraft(plane: 0)
                    d.name = "草图 01"
                    let points = [SketchUV(u: 0, v: 0), SketchUV(u: 80, v: 0),
                                  SketchUV(u: 80, v: 50), SketchUV(u: 0, v: 50), SketchUV(u: 0, v: 0)]
                    for (a, b) in zip(points, points.dropFirst()) { d.addSegment(from: a, to: b, through: nil) }
                    let state = try await session.applySketch(.put(d))
                    committed = state
                    draft = nil
                    lastStableDraft = nil
                    selection.ids.removeAll()
                    if let sketch = state.sketches.first { regionSketchID = sketch.id }
                    if process.arguments.contains("--show-sketch-world-selected"),
                       let sketch = state.sketches.first {
                        regionSketch = sketch
                        regionProfile = 0
                        if process.arguments.contains("--show-sketch-world-extrude") {
                            beginRegion(.extrude, sketch: sketch, profile: 0)
                            if process.arguments.contains("--zero") { edit?.amount = 0 }
                        }
                    }
                    camera = Camera()
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-hidden-edges") {
                hiddenEdges = true
                visibleEdges = false
                surfaceStyle = .matte
            }
            if process.arguments.contains("--show-free") {
                do {
                    committed = try await session.sample()
                    draft = nil
                    lastStableDraft = nil
                    camera = Camera()
                    if process.arguments.contains("--show-pull"),
                       let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) {
                        pullFace(ModelEdit(op: .pushPull, body: Int32(top.body), face: Int32(top.element), amount: 8), finished: true)
                    }
                    if process.arguments.contains("--show-face-idle"),
                       let top = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.nz > 0.99 }) {
                        selection.kind = .face
                        selection.multiple = false
                        selection.ids = [PickID(top.body, top.element)]
                    }
                    if process.arguments.contains("--show-library") { showLibrary = true }
                    if process.arguments.contains("--show-projects") { showProjects = true }
                } catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-workspace") {
                await uiFlowSelfCheck(UUID())
                failure = nil
                edit = nil
                preview = nil
                draft = nil
                lastStableDraft = nil
                camera = Camera()
                showLibrary = process.arguments.contains("--show-library")
                return
            }
            if process.arguments.contains("--verify-ui-flow") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await uiFlowSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-general-modeling") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await generalModelingSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-step-import") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await stepImportSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-crash-resume") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await recoveryResumeSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-undo-depth") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await undoDepthSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-frame-rate") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await frameRateSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-startup-probe") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await startupProbeSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-memory") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await memoryProbeSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-soak") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await soakSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-mixed-soak") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await mixedSoakSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-frame-rate-large") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await frameRateLargeSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-input-latency") {
                guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
                await inputLatencySelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-interop") {
                let env = process.environment
                let reportName = env["RAD3D_INTEROP_REPORT"] ?? "interop-report.txt"
                let report = reportName.hasPrefix("/") ? reportName : FileManager.default
                    .temporaryDirectory.appendingPathComponent(reportName).path
                let text: String
                do { text = try InteropCheck.run() }
                catch { text = "FAIL \(error.localizedDescription)" }
                try? text.write(toFile: report, atomically: true, encoding: .utf8)
                return
            }
            if process.arguments.contains("--show-edges") { selection.kind = .edge }
            guard let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
            free = true; draft = nil; lastStableDraft = nil
            if process.arguments.contains("--verify-document-routing") {
                let result = FileManager.default.temporaryDirectory
                    .appendingPathComponent("document-routing-\(run.uuidString).txt")
                do { try await verifyDocumentRouting().write(to: result, atomically: true, encoding: .utf8) }
                catch { try? "FAIL documentRouting \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8) }
                return
            }
            if process.arguments.contains("--verify-file-delivery") {
                let result = FileManager.default.temporaryDirectory
                    .appendingPathComponent("file-delivery-\(run.uuidString).txt")
                do { try await session.verifyFileDelivery().write(to: result, atomically: true, encoding: .utf8) }
                catch { try? "FAIL fileDelivery \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8) }
                return
            }
            if process.arguments.contains("--verify-reference-diagnostic") {
                let report = FileManager.default.temporaryDirectory
                    .appendingPathComponent("reference-diagnostic-\(run.uuidString).txt")
                do {
                    guard let url = SelfTestFixture.url(named: "arch-p1.1-broken", ext: "rad3d") else {
                        throw CocoaError(.fileNoSuchFile)
                    }
                    let source = DocumentSession()
                    let (state, values) = try await source.load(url)
                    editor.install(source, state: state)
                    adoptProject(state, values: values, url: nil)
                    showLibrary = true
                    for _ in 0..<100 {
                        if dependencySummary?.failedID == 2 && !repairInputs.isEmpty { break }
                        try await Task.sleep(nanoseconds: 50_000_000)
                    }
                    guard showLibrary, dependencySummary?.failedID == 2, let input = repairInputs.first else {
                        throw CocoaError(.coderInvalidValue)
                    }
                    if process.arguments.contains("--verify-rebind") {
                        let previewOnly = process.arguments.contains("--show-rebind-preview")
                        try await verifyRebindFlow(input, stopAtPreview: previewOnly)
                        let text = previewOnly ? "PASS preview" : "PASS rebind cancel=1 ambiguous=1 confirm=1 reopen=1 undo=1 redo=1"
                        try text.write(to: report, atomically: true, encoding: .utf8)
                        return
                    }
                    try "PASS referenceDiagnostic feature=2".write(to: report, atomically: true, encoding: .utf8)
                } catch {
                    try? "FAIL referenceDiagnostic \(error.localizedDescription)"
                        .write(to: report, atomically: true, encoding: .utf8)
                }
                return
            }
            if process.arguments.contains("--verify-pending-rebuild") {
                await pendingRebuildSelfCheck(run)
                return
            }
            if process.arguments.contains("--verify-reopen") {
                let result = FileManager.default.temporaryDirectory.appendingPathComponent("reopen-\(run.uuidString).txt")
                do {
                    guard let sample = projects.first(where: { $0.lastPathComponent == "自由建模验证.rad3d" }) else { throw CocoaError(.fileNoSuchFile) }
                    let model = DocumentSession()
                    guard let copy = recoveries.first else { throw CocoaError(.fileNoSuchFile) }
                    let (recovered,_) = try await model.load(copy)
                    guard abs(recovered.volume-23482.407105255374)<1e-5 else { throw CocoaError(.fileReadCorruptFile) }
                    guard let saved = projects.first(where: { $0.lastPathComponent == "推拉验证.rad3d" }) else {
                        throw CocoaError(.fileNoSuchFile)
                    }
                    let (tall,_) = try await model.load(saved)
                    guard let feature = tall.items.last, feature.operation == .pushPull else { throw CocoaError(.fileReadCorruptFile) }
                    let shorter = try await model.apply(ModelEdit(op:.update,face:feature.feature,amount:-1),revision:tall.revision)
                    guard abs(shorter.volume-23482.407105255374*5/6)<1e-5 else { throw CocoaError(.coderInvalidValue) }
                    let (snapshot,_) = try await model.load(sample)
                    guard snapshot.items.count == 7, abs(snapshot.volume-23482.407105255374)<1e-5,
                          let last = snapshot.items.last else { throw CocoaError(.fileReadCorruptFile) }
                    let changed = try await model.apply(ModelEdit(op:.update,face:last.feature,amount:2),revision:snapshot.revision)
                    let resized = try await model.apply(ModelEdit(op:.diameter,face:2,amount:12),revision:changed.revision)
                    let undone = try await model.apply(ModelEdit(op:.undo),revision:resized.revision)
                    guard abs(undone.volume-changed.volume)<1e-5,
                          abs(changed.volume-resized.volume-66*Double.pi)<1e-5,
                          changed.volume > snapshot.volume else { throw CocoaError(.coderInvalidValue) }
                    guard let project = projects.first(where: { $0.lastPathComponent == "安装板验证.rad3d" }) else { throw CocoaError(.fileNoSuchFile) }
                    let (state, values) = try await session.load(project)
                    guard state.stage == 3, abs(state.volume-23482.407105255374)<1e-5 else {
                        throw CocoaError(.fileReadCorruptFile)
                    }
                    file = project
                    diskRevision = state.revision
                    committed = state
                    guard !empty, hasBody, state.mesh != nil else { throw CocoaError(.fileReadCorruptFile) }
                    recipes = values
                    inputs = []
                    camera = Camera()
                    for format in ["step", "stl"] {
                        let tmp = try await session.export("安装板验证", format: format)
                        try FileManager.default.moveItem(at: tmp, to: project.deletingPathExtension().appendingPathExtension(format))
                    }
                    try "PASS reopen STEP STL".write(to: result, atomically: true, encoding: .utf8)
                } catch {
                    try? "FAIL \(error.localizedDescription)".write(to: result, atomically: true, encoding: .utf8)
                }
                return
            }
            guard process.arguments.contains("--verify-kernel") else { return }
            let report: String
            do {
                busy = true
                defer { busy = false }
                for (index, values) in recipes.enumerated() {
                    let cmd = PlateCommand(action: index+1, revision: UInt64(index),
                                           values: values.compactMap { Double($0) })
                    let result = try await session.run(cmd, preview: false)
                    if index == 2 {
                        committed = result
                        inputs = []
                        camera = Camera()
                    }
                }
                report = try await session.verifyKernel()
            } catch { report = "FAIL \(error.localizedDescription)" }
            let url = FileManager.default.temporaryDirectory
                .appendingPathComponent("kernel-\(run.uuidString).txt")
            do { try report.write(to: url, atomically: true, encoding: .utf8) }
            catch { failure = error.localizedDescription }
    }
}
#endif
#endif
