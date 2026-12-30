// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
extension PlateView {
    func verifyPicking() {
        let process = ProcessInfo.processInfo
        guard !checked, let testScene, process.arguments.contains("--verify-kernel"),
              let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) else { return }
        checked = true
        let radius = CGFloat(centerRadius.w)
        let unit = 0.415 * min(bounds.width, bounds.height) / radius
        let top = Direction.top.camera
        let bottom = Direction.bottom.camera
        func hit(_ x: CGFloat, _ edge: Bool, _ c: Camera) -> UInt32 {
            let p = CGPoint(x: bounds.midX + x*unit*c.scale + c.offset.width,
                            y: bounds.midY + c.offset.height)
            return pick(p, edge: edge, from: c).y
        }
        let face = hit(20,false,top), back = hit(20,false,bottom)
        let rim = hit(5,true,top), lower = hit(5,true,bottom)
        let moved = Camera(yaw: 0, tilt: 0, scale: 1.5, offset: CGSize(width: -32,height: 44))
        let directions = Direction.allCases.map { hit(10,false,$0.camera) }
        func vertexAt(_ x: CGFloat) -> PickID {
            let p = CGPoint(x: bounds.midX + x*unit, y: bounds.midY + 25*unit)
            return pick(p, edge: false, vertex: true, from: top)
        }
        let a = vertexAt(-37), b = vertexAt(37)
        var sample = Selection(kind: .vertex, multiple: true)
        sample.tap(a)
        sample.tap(b)
        let span = testScene.measurement(sample,digits: 3)
        sample.tap(a)
        let toggled = sample.ids == [b]
        sample.kind = .face
        sample.tap(PickID(1,face))
        sample.tap(PickID(1,back))
        let gap = testScene.measurement(sample,digits: 3)
        sample.kind = .edge
        sample.tap(PickID(1,rim))
        let diameter = testScene.measurement(sample,digits: 3)
        func mm(_ value: Double) -> String {
            value.formatted(.number.precision(.fractionLength(3))) + " mm"
        }
        let drag = FaceDrag(id:PickID(1,face),origin:.zero,normal:SIMD3(0,0,1),
                            camera:top,viewport:bounds.size,radius:centerRadius.w)
        let sideDrag = FaceDrag(id:PickID(1,face),origin:.zero,normal:SIMD3(-1,0,0),
                                camera:moved,viewport:bounds.size,radius:centerRadius.w)
        let savedRadius = centerRadius.w
        centerRadius.w = 50
        prepareExtrusion(at:.zero,normal:SIMD3(0,0,1),camera:top)
        let displaced = CGPoint(x:0,y:-50)
        let distanceBefore = extrudeDrag?.distance(to:displaced)
        centerRadius.w = 100
        let frozen = (distanceBefore ?? 0) > 0 && extrudeDrag?.distance(to:displaced) == distanceBefore
        centerRadius.w = savedRadius
        extrudeDrag = nil
        let zoomInCam = Camera(yaw: top.yaw, tilt: top.tilt, scale: 4, offset: .zero)
        let zoomDeepCam = Camera(yaw: top.yaw, tilt: top.tilt, scale: 20, offset: .zero)
        let zoomOutCam = Camera(yaw: top.yaw, tilt: top.tilt, scale: 0.25, offset: .zero)
        let stepDeep = zoomDeepCam.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size)
        let stepIn = zoomInCam.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size)
        let stepMid = top.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size)
        let stepOut = zoomOutCam.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size)
        let snapped = drag.gridDistance(to: CGPoint(x: 0, y: -unit * CGFloat(stepMid * 1.4)))
        let adaptiveGridOK = stepDeep < stepIn && stepIn < stepMid && stepMid < stepOut && abs(snapped - stepMid) < 1e-6
        let projectionOK = frozen && adaptiveGridOK && drag.distance(to:CGPoint(x:0,y:-unit*5)) == 5 &&
            drag.distance(to:CGPoint(x:0,y:unit*5)) == -5 &&
            sideDrag.distance(to:CGPoint(x:-unit*6,y:0)) == 4 &&
            sideDrag.distance(to:CGPoint(x:0,y:unit*10)) == 0
        var navigation = Direction.front.camera
        navigation.drag(CGPoint(x: 10, y: 20), fingers: 1)
        let rotated = navigation
        navigation.drag(CGPoint(x: -32, y: 44), fingers: 2)
        let anchor = CGSize(width: 8, height: 14)
        navigation.zoom(2, around: anchor)
        let enlarged = navigation.scale == 2 && navigation.offset == CGSize(width: -72, height: 74)
        navigation.zoom(0.5, around: anchor)
        let navigationOK = rotated.yaw > 0 && rotated.tilt > Direction.front.camera.tilt &&
            rotated.offset == .zero && rotated.scale == 1 && enlarged &&
            navigation.yaw == rotated.yaw && navigation.tilt == rotated.tilt &&
            navigation.offset == moved.offset && navigation.scale == 1
        var edgeMulti = Selection()
        edgeMulti.kind = .edge
        edgeMulti.tap(PickID(1, rim))
        edgeMulti.tap(PickID(1, lower))
        let edgeMultiOK = edgeMulti.ids.count == 2 && edgeMulti.multiple
        edgeMulti.kind = .face
        let edgeResetOK = !edgeMulti.multiple && edgeMulti.ids.isEmpty
        var bodySel = Selection(kind: .body)
        bodySel.tap(PickID(1, 0))
        let bodyMeasure = testScene.measurement(bodySel, digits: 3)
        let bodyHighlights = bodySel.highlightIDs
        let bodyMisses = testScene.measurementMisses
        let bodyMeasureAgain = testScene.measurement(bodySel, digits: 3)
        let bodyOK = bodyMeasure.contains("80.000 × 50.000 × 6.000 mm") &&
            bodyMeasure.contains("mm³") &&
            bodyHighlights == [PickID(1, 0)] &&
            bodyMeasureAgain == bodyMeasure && testScene.measurementMisses == bodyMisses
        let facePoint = CGPoint(x: bounds.midX + 20 * unit * top.scale + top.offset.width,
                                y: bounds.midY + top.offset.height)
        let edgePoint = CGPoint(x: bounds.midX + (-5) * unit * top.scale + top.offset.width,
                                y: bounds.midY + top.offset.height)
        let vertexPoint = CGPoint(x: bounds.midX - 37 * unit, y: bounds.midY + 25 * unit)
        let sf = smartPick(facePoint, from: top).1, se = smartPick(edgePoint, from: top).1, sv = smartPick(vertexPoint, from: top).1
        var taps = Selection()
        let tapRules = [vertexPoint,edgePoint,facePoint].allSatisfy { point in
            let hit = smartPick(point,from:top)
            taps.canvasTap(hit,pencil:true)
            guard taps.kind == hit.1, taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:false)
            guard taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:false,twice:true)
            guard taps.kind == hit.1, taps.ids == [hit.0] else { return false }
            taps.canvasTap(hit,pencil:true,twice:true)
            guard taps.kind == .body, taps.ids == [PickID(hit.0.x,0)] else { return false }
            taps.canvasTap((.zero,.face),pencil:false)
            guard taps.ids.isEmpty else { return false }
            taps.canvasTap(hit,pencil:true)
            taps.canvasTap((.zero,.face),pencil:true)
            return taps.ids.isEmpty
        }
        let smartOK = tapRules && sf == .face && se == .edge && sv == .vertex
        let smartDebug = "\(sf.label),\(se.label),\(sv.label)"
        let square = SketchProfile(start: SketchUV(u: -10, v: 10), chain: [
            SketchSegment(end: SketchUV(u: 10, v: 10)),
            SketchSegment(end: SketchUV(u: 10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: 10))
        ])
        let testRegion = SketchSnapshot(id: 77, name: "region-test", visible: true,
                                        plane: SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0]),
                                        profiles: [square])
        var ring = testRegion
        ring.profiles = [SketchProfile(start:SketchUV(u:0,v:0),radius:3),square]
        ring.parents = [1,-1]
        sketchRegions = [ring]
        let rc = camera?.wrappedValue ?? Camera()
        let cc = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let relative = (SIMD3<Double>(0, 0, 0) - cc) / Double(centerRadius.w)
        let px = cos(Double(rc.yaw)) * relative.x - sin(Double(rc.yaw)) * relative.y
        let py = sin(Double(rc.yaw)) * relative.x + cos(Double(rc.yaw)) * relative.y
        let viewY = cos(Double(rc.tilt)) * py - sin(Double(rc.tilt)) * relative.z
        let regionFit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(rc.scale)
        let regionPoint = CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(px * regionFit),
                                  y: bounds.height / 2 + rc.offset.height - CGFloat(viewY * regionFit))
        let regionOK = hitSketchRegion(at: regionPoint)?.1 == 0 && hitSketchRegion(at: CGPoint(x: 3, y: 3)) == nil
        let bandRel = (SIMD3<Double>(7, 0, 0) - cc) / Double(centerRadius.w)
        let bandX = cos(Double(rc.yaw)) * bandRel.x - sin(Double(rc.yaw)) * bandRel.y
        let bandY = sin(Double(rc.yaw)) * bandRel.x + cos(Double(rc.yaw)) * bandRel.y
        let bandViewY = cos(Double(rc.tilt)) * bandY - sin(Double(rc.tilt)) * bandRel.z
        let bandPoint = CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(bandX * regionFit),
                                y: bounds.height / 2 + rc.offset.height - CGFloat(bandViewY * regionFit))
        let bandOK = hitSketchRegion(at: bandPoint)?.1 == 1
        var constructionOnly = testRegion
        constructionOnly.id = 82
        constructionOnly.profiles[0].construction = true
        sketchRegions = [constructionOnly]
        let constructionHitOK = hitSketchRegion(at: regionPoint) == nil
        var front = testRegion
        front.id = 79
        let yaw = Double(rc.yaw), tilt = Double(rc.tilt)
        front.plane.origin = [sin(yaw)*sin(tilt),cos(yaw)*sin(tilt),cos(tilt)]
        sketchRegions = [front,ring]
        let nearestOK = hitSketchRegion(at:regionPoint)?.0.id == front.id
        front.visible = false
        var coplanar = testRegion
        coplanar.id = 80
        sketchRegions = [ring,coplanar,front]
        let overlapOK = hitSketchRegion(at:regionPoint)?.0.id == ring.id
        var path = testRegion
        path.id = 78
        path.profiles = [SketchProfile(start:SketchUV(u:-10,v:0),chain:[SketchSegment(end:SketchUV(u:10,v:0))])]
        let openHitOK: Bool
        sketchRegions = [path]
        openHitOK = hitSketchRegion(at: regionPoint) == nil && hitSketchRegion(at: bandPoint) == nil
        sweepSection = ProfilePairPick(sketchID:ring.id,profile:0,anchor:.zero)
        sketchRegions = [ring,path]
        let pathOK = hitSketchRegion(at:regionPoint)?.0.id == path.id
        sweepSection = nil
        sketchRegions = []
        let pe = max(24.0, min(60.0, Double(centerRadius.w) * 0.75))
        func projectWorld(_ world: SIMD3<Double>) -> CGPoint {
            let rel = (world - cc) / Double(centerRadius.w)
            let qx = cos(Double(rc.yaw)) * rel.x - sin(Double(rc.yaw)) * rel.y
            let qy = sin(Double(rc.yaw)) * rel.x + cos(Double(rc.yaw)) * rel.y
            let vy = cos(Double(rc.tilt)) * qy - sin(Double(rc.tilt)) * rel.z
            return CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(qx * regionFit),
                           y: bounds.height / 2 + rc.offset.height - CGFloat(vy * regionFit))
        }
        let hp0 = hitConstructionPlane(at: projectWorld(SIMD3(-pe * 0.8, -pe * 0.8, 0)))
        let hp1 = hitConstructionPlane(at: projectWorld(SIMD3(pe * 0.8, 0, pe * 0.8)))
        let hp2 = hitConstructionPlane(at: projectWorld(SIMD3(0, pe * 0.8, pe * 0.8)))
        let hoverPoints = [SIMD3(-pe*0.8,-pe*0.8,0), SIMD3(pe*0.8,0,pe*0.8), SIMD3(0,pe*0.8,pe*0.8)]
        let hoverOK = hoverPoints.enumerated().allSatisfy { index, point in
            let target = planeTarget(at:projectWorld(point))
            showPlaneHover(target)
            return target == .base(index) && hoveredPlane == index && !hoveredFace && hoverID == .zero
        }
        // A visible planar solid face directly over the XY construction plane
        // must win over the occluded XY datum plane, as must visible side faces.
        let topOverXYPoint = projectWorld(SIMD3(pe * 0.8, pe * 0.8, 6))
        let topOverXYTarget = planeTarget(at: topOverXYPoint)
        showPlaneHover(topOverXYTarget)
        let topOverXYOK = topOverXYTarget == .face(PickID(1, face)) &&
            hoveredPlane == nil && hoveredFace && hoverID == PickID(1, face)
        let sideFacePoint = projectWorld(SIMD3(80, 25, 3))
        let sideFaceTarget = planeTarget(at: sideFacePoint)
        let sideFaceOK: Bool
        if case .face(let sid) = sideFaceTarget {
            sideFaceOK = sid.x == 1 && sid.y != 0 && sid.y != face
        } else {
            sideFaceOK = false
        }
        showPlaneHover(nil)
        let planeOK = hp0 == 0 && hp1 == 1 && hp2 == 2 && hoverOK && topOverXYOK && sideFaceOK &&
            hoveredPlane == nil && !hoveredFace
        let planeDebug = "\(hp0 ?? -1),\(hp1 ?? -1),\(hp2 ?? -1) top=\(topOverXYOK) side=\(sideFaceOK) e=\(pe)"
        // The finger tap path must reach the same plane selection as Pencil for
        // both exposed datum planes and solid planar faces.
        let savedPlane = onSketchPlane, savedFace = onSketchFace
        let savedPickPlanes = pickSketchPlanes
        var directPlaneIndex: Int?
        var directFaceID: PickID?
        onSketchPlane = { directPlaneIndex = $0 }
        onSketchFace = { directFaceID = $0 }
        pickSketchPlanes = true
        handleDirectTap(at: projectWorld(SIMD3(-pe * 0.8, -pe * 0.8, 0)))
        handleDirectTap(at: topOverXYPoint)
        let directPlaneOK = directPlaneIndex == 0 && directFaceID == PickID(1, face)
        pickSketchPlanes = savedPickPlanes
        onSketchPlane = savedPlane
        onSketchFace = savedFace
        // The plane-turn transition uses the actual face rectangle as its
        // source quad; the board's top face is 80 x 50 mm.
        let topPlane = SketchPlane(origin: [0, 0, 6], normal: [0, 0, 1], right: [1, 0, 0])
        var faceQuadOK = false
        if let quad = testScene.faceQuadCorners(body: 1, face: face, plane: topPlane), quad.count == 4 {
            let us = quad.map { simd_dot($0 - topPlane.originSIMD, topPlane.rightSIMD) }
            let vs = quad.map { simd_dot($0 - topPlane.originSIMD, topPlane.upSIMD) }
            let uSpan = (us.max() ?? 0) - (us.min() ?? 0)
            let vSpan = (vs.max() ?? 0) - (vs.min() ?? 0)
            faceQuadOK = abs(uSpan - 80) < 0.5 && abs(vSpan - 50) < 0.5
        }
        let handles = MoveHandles(center:CGPoint(x:bounds.midX,y:bounds.midY), camera:top, size:bounds.size, radius:Double(radius))
        let tilted = MoveHandles(center:handles.center,camera:top,size:bounds.size,radius:Double(radius),
                                 normal:simd_normalize(SIMD3<Double>(1,2,3)))
        let normalOK = tilted.knobs.count == 1 && tilted.hit(tilted.knobs[0].point)?.index == 3
        let axisOK = normalOK && handles.knobs.count == 2 && handles.knobs.allSatisfy { handles.hit($0.point)?.index == $0.index }
            && handles.hit(handles.center) == nil
        // Pencil preview selection: with an extrusion preview on screen, Pencil
        // tap on another face still reselects via smartPick and blank clears
        // selection without going through the finger handleDirectTap branch.
        var previewPencilOK = false
        if let buf = device?.makeBuffer(length:16,options:.storageModeShared), selection != nil {
            let savedBuffers = previewBuffers
            let savedHandles = moveHandles
            let savedMate = onMateFace
            let savedMovePoint = onMovePoint
            let savedPickPlanes = pickSketchPlanes
            let savedPickingPair = pickingPair
            let savedClear = onClearSelection
            let savedSelection = selection?.wrappedValue
            let savedCamera = camera?.wrappedValue
            let savedRegions = sketchRegions
            let savedSection = sweepSection
            let savedPickingEdgesOuter = pickingEdges
            let savedDedicatedOuter = dedicatedEdgeTool

            previewBuffers = (UUID(),buf,buf,buf)
            moveHandles = nil
            onMateFace = nil
            onMovePoint = nil
            pickSketchPlanes = false
            pickingPair = false
            pickingEdges = false
            dedicatedEdgeTool = false
            sketchRegions = []
            sweepSection = nil
            camera?.wrappedValue = top
            var clearCalls = 0
            onClearSelection = { clearCalls += 1 }

            let expectedHit = smartPick(facePoint, from: top)
            selection?.wrappedValue.multiple = false
            selection?.wrappedValue.kind = .face
            selection?.wrappedValue.ids = [PickID(1, back)]
            handlePencilTap(at: facePoint)
            let expectedAfterAdd: [PickID] = expectedHit.1 == .face
                ? [PickID(1, back), expectedHit.0]
                : [expectedHit.0]
            let multiSelected = expectedHit.0 != .zero &&
                selection?.wrappedValue.kind == expectedHit.1 &&
                selection?.wrappedValue.ids == expectedAfterAdd && clearCalls == 0
            // Re-tapping the newly selected face deselects it while preserving the rest.
            handlePencilTap(at: facePoint)
            let expectedAfterToggle: [PickID] = expectedHit.1 == .face ? [PickID(1, back)] : []
            let reselected = multiSelected && selection?.wrappedValue.ids == expectedAfterToggle && clearCalls == 0

            let candidates = [CGPoint(x:4,y:4),CGPoint(x:bounds.maxX-4,y:4),
                              CGPoint(x:4,y:bounds.maxY-4),CGPoint(x:bounds.maxX-4,y:bounds.maxY-4),
                              CGPoint(x:-30,y:-30)]
            let blankPoint = candidates.first { smartPick($0,from:top).0 == .zero } ?? CGPoint(x:-30,y:-30)
            handlePencilTap(at: blankPoint)
            let clearedBlank = smartPick(blankPoint,from:top).0 == .zero &&
                selection?.wrappedValue.ids.isEmpty == true && clearCalls == 1

            let savedPickingEdges = pickingEdges
            pickingEdges = true
            selection?.wrappedValue.kind = .edge
            handlePencilTap(at:edgePoint)
            handlePencilTap(at:facePoint)
            handleDirectTap(at:edgePoint)
            let keptEdge = selection?.wrappedValue.ids == [PickID(1,rim)] && clearCalls == 1
            handlePencilTap(at:edgePoint)
            let toggledEdge = selection?.wrappedValue.ids.isEmpty == true
            handlePencilTap(at:edgePoint)
            handlePencilTap(at:blankPoint)
            let clearedEdge = selection?.wrappedValue.ids.isEmpty == true && clearCalls == 2
            pickingEdges = savedPickingEdges
            previewBuffers = savedBuffers
            moveHandles = savedHandles
            onMateFace = savedMate
            onMovePoint = savedMovePoint
            pickSketchPlanes = savedPickPlanes
            pickingPair = savedPickingPair
            onClearSelection = savedClear
            if let savedSelection { selection?.wrappedValue = savedSelection }
            sketchRegions = savedRegions
            sweepSection = savedSection
            if let savedCamera { camera?.wrappedValue = savedCamera }
            pickingEdges = savedPickingEdgesOuter
            dedicatedEdgeTool = savedDedicatedOuter
            previewPencilOK = reselected && clearedBlank && keptEdge && toggledEdge && clearedEdge
        }
        let v2 = verifySelectionPolicyV2()
        let valid = axisOK && navigationOK && projectionOK && toggled &&
            span == AppText.format("Distance %@ mm", String(mm(74).dropLast(3))) &&
            gap.contains(mm(6)) && gap.contains("mm²") &&
            diameter.contains("Ø" + mm(10)) &&
            !directions.contains(0) && Set(directions).count == 6 &&
            face != 0 && back != 0 && face != back && rim != 0 && lower != 0 &&
            rim != lower && hit(-5,true,top) == rim && hit(5,true,moved) == rim &&
            hit(0,false,top) == 0 && hit(20,true,top) == 0 && hit(60,false,top) == 0 &&
            edgeMultiOK && edgeResetOK && bodyOK && smartOK && regionOK && bandOK && constructionHitOK &&
            openHitOK && nearestOK && overlapOK && pathOK && planeOK && directPlaneOK && faceQuadOK &&
            previewPencilOK && v2.allSatisfied
        let policyFlags = " policyV2=\(v2.policyV2) bodyTapZero=\(v2.bodyTapZero) doubleTapBody=\(v2.doubleTapBody)" +
            " noBlankSketchOnBlank=\(v2.noBlankSketchOnBlank) fingerGeometryIgnore=\(v2.fingerGeometryIgnore)" +
            " edgeToolPersist=\(v2.edgeToolPersist) crossBodyGuard=\(v2.crossBodyGuard)" +
            " regionMultiReset=\(v2.regionMultiReset) planePickStep=\(v2.planePickStep)" +
            " gestureMutex=\(v2.gestureMutex) smartPriority=\(v2.smartPriority)" +
            (v2.debugDetail.isEmpty ? "" : " " + v2.debugDetail)
        let report = (valid ? "PASS" : "FAIL") + " faces=\(directions) rims=\(rim),\(lower) \(span) \(gap) \(diameter) projection=\(projectionOK) frozen=\(frozen) moveAxes=\(axisOK) navigation=\(navigationOK) edgeMulti=\(edgeMultiOK) edgeReset=\(edgeResetOK) body=\(bodyOK) tapRules=\(tapRules) smartPick=\(smartOK) smartKinds=\(smartDebug) sweepPath=\(pathOK) region3d=\(regionOK) depth=\(nearestOK) overlap=\(overlapOK) planeHover=\(hoverOK) planeHit=\(planeOK) planeKinds=\(planeDebug) directPlane=\(directPlaneOK) faceQuad=\(faceQuadOK) previewPencil=\(previewPencilOK) bodyMeasure=\(bodyMeasure)" + policyFlags
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("pick-\(run.uuidString).txt")
        try? report.write(to: url, atomically: true, encoding: .utf8)
        if valid {
            let ref = SIMD2<UInt32>(1, edgeMode ? rim : face)
            DispatchQueue.main.async {
                self.selection?.wrappedValue.tap(ref)
                if process.arguments.contains("--show-measure") {
                    self.selection?.wrappedValue.multiple = true
                    self.selection?.wrappedValue.tap(PickID(1,back))
                }
            }
        }
    }

    struct PolicyV2Flags {
        var policyV2 = false
        var bodyTapZero = false
        var doubleTapBody = false
        var noBlankSketchOnBlank = false
        var fingerGeometryIgnore = false
        var edgeToolPersist = false
        var crossBodyGuard = false
        var regionMultiReset = false
        var planePickStep = false
        var gestureMutex = false
        var smartPriority = false
        var debugDetail = ""
        var allSatisfied: Bool {
            policyV2 && bodyTapZero && doubleTapBody && noBlankSketchOnBlank &&
                fingerGeometryIgnore && edgeToolPersist && crossBodyGuard &&
                regionMultiReset && planePickStep && gestureMutex && smartPriority
        }
    }

    /// Pure Viewport/policy self-checks driving the same production entry points
    /// (`processSelectionEvent`, `applyResolvedSelection`, `handlePencilTap`,
    /// `handleDirectTap`, `Selection.applyPolicy`). Restores all mutated state
    /// and closures before returning so the host document is never touched.
    func verifySelectionPolicyV2() -> PolicyV2Flags {
        var flags = PolicyV2Flags()
        let savedSelection = selection?.wrappedValue
        let savedCamera = camera?.wrappedValue
        let savedRegions = sketchRegions
        let savedSection = sweepSection
        let savedPickingEdges = pickingEdges
        let savedDedicated = dedicatedEdgeTool
        let savedPlanePick = pickSketchPlanes
        let savedPair = pickingPair
        let savedHandles = moveHandles
        let savedBuffers = previewBuffers
        let savedAllowPull = allowPull
        let savedExtrudeEnabled = extrudeDragEnabled
        let savedClear = onClearSelection
        let savedRegionTap = onRegionTap
        let savedRegionMiss = onRegionMiss
        let savedBlankPen = onBlankPen
        let savedSketchPlane = onSketchPlane
        let savedSketchFace = onSketchFace
        let savedPull = onPull
        let savedInvalidEdge = onInvalidEdgeBody
        let savedNotice = onSelectionNotice
        let savedChange = onSelectionChange
        let savedMate = onMateFace
        let savedMovePoint = onMovePoint
        let savedCrossActive = crossBodyNoticeActive
        let savedInput = viewportInput
        let savedHoverID = hoverID

        defer {
            if let savedSelection { selection?.wrappedValue = savedSelection }
            if let savedCamera { camera?.wrappedValue = savedCamera }
            sketchRegions = savedRegions
            sweepSection = savedSection
            pickingEdges = savedPickingEdges
            dedicatedEdgeTool = savedDedicated
            pickSketchPlanes = savedPlanePick
            pickingPair = savedPair
            moveHandles = savedHandles
            previewBuffers = savedBuffers
            allowPull = savedAllowPull
            extrudeDragEnabled = savedExtrudeEnabled
            onClearSelection = savedClear
            onRegionTap = savedRegionTap
            onRegionMiss = savedRegionMiss
            onBlankPen = savedBlankPen
            onSketchPlane = savedSketchPlane
            onSketchFace = savedSketchFace
            onPull = savedPull
            onInvalidEdgeBody = savedInvalidEdge
            onSelectionNotice = savedNotice
            onSelectionChange = savedChange
            onMateFace = savedMate
            onMovePoint = savedMovePoint
            crossBodyNoticeActive = savedCrossActive
            viewportInput = savedInput
            hoverID = savedHoverID
            setNeedsDisplay()
        }

        guard selection != nil else { return flags }

        var clearCalls = 0
        var blankPenCalls = 0
        var regionTapCount = 0
        var regionTapProfiles: [Int] = []
        var regionTapSketchIDs: [Int32] = []
        var planeIndexCalls: [Int] = []
        var planeFaceCalls: [PickID] = []
        var pullCalls = 0
        var notices: [String?] = []
        var invalidEdgeCalls = 0
        var changeCalls = 0

        onClearSelection = { clearCalls += 1 }
        onBlankPen = { blankPenCalls += 1 }
        onRegionTap = { sketch, index, _ in
            regionTapCount += 1
            regionTapProfiles.append(index)
            regionTapSketchIDs.append(sketch.id)
        }
        onRegionMiss = { }
        onSketchPlane = { planeIndexCalls.append($0) }
        onSketchFace = { planeFaceCalls.append($0) }
        onPull = { _, _ in pullCalls += 1 }
        onInvalidEdgeBody = { invalidEdgeCalls += 1 }
        onSelectionNotice = { notices.append($0) }
        onSelectionChange = { _ in changeCalls += 1 }
        onMateFace = nil
        onMovePoint = nil

        func sketchCallbackCount() -> Int { planeIndexCalls.count + planeFaceCalls.count }
        // Guaranteed blank point (misses edge, vertex and face GPU picks).
        var blankCandidates: [CGPoint] = []
        for x in stride(from: CGFloat(10), through: max(20, bounds.width - 10), by: 24) {
            for y in stride(from: CGFloat(10), through: max(20, bounds.height - 10), by: 24) {
                blankCandidates.append(CGPoint(x: x, y: y))
            }
        }
        blankCandidates.append(contentsOf: [CGPoint(x: -40, y: -40), CGPoint(x: bounds.maxX + 40, y: bounds.maxY + 40)])
        let verifiedBlankPoint = blankCandidates.first {
            resolveSelectionHit(at: $0, planePick: false, edgeTool: false, regionPick: false).cKind == RAD_SEL3D_NONE
        } ?? CGPoint(x: -40, y: -40)
        func resetModes() {
            pickingEdges = false
            dedicatedEdgeTool = false
            pickSketchPlanes = false
            pickingPair = false
            sketchRegions = []
            sweepSection = nil
            moveHandles = nil
            previewBuffers = nil
            allowPull = false
            extrudeDragEnabled = false
            dragging = nil
            crossBodyNoticeActive = false
            hoverID = .zero
        }
        func setSelection(_ kind: PickKind, _ multiple: Bool, _ ids: [PickID]) {
            selection?.wrappedValue.kind = kind
            selection?.wrappedValue.multiple = multiple
            selection?.wrappedValue.ids = ids
        }
        func tapElement(_ id: PickID, _ cKind: UInt32, pointer: UInt32 = RAD_POINTER3D_PEN,
                        event: UInt32 = RAD_EVT3D_TAP, edgeTool: Bool = false,
                        regionPick: Bool = false, planePick: Bool = false) -> rad_selection3d_output? {
            applyResolvedSelection(at: CGPoint(x: 10, y: 10), hit: .element(id, cKind),
                                   pointer: pointer, event: event,
                                   edgeTool: edgeTool, regionPick: regionPick, planePick: planePick)
        }
        let pen = RAD_POINTER3D_PEN, finger = RAD_POINTER3D_FINGER
        let tapEvt = RAD_EVT3D_TAP, doubleEvt = RAD_EVT3D_DOUBLE_TAP

        // 1. Shared policy entry, explicit PickKind <-> RAD_SEL3D_* mapping,
        //    didSet-safe assignment order, multi-select residue clearing.
        let mappingOK = Selection.cKind(.face) == RAD_SEL3D_FACE &&
            Selection.cKind(.edge) == RAD_SEL3D_EDGE &&
            Selection.cKind(.vertex) == RAD_SEL3D_VERTEX &&
            Selection.cKind(.body) == RAD_SEL3D_BODY &&
            Selection.pickKind(forCKind: RAD_SEL3D_FACE) == .face &&
            Selection.pickKind(forCKind: RAD_SEL3D_EDGE) == .edge &&
            Selection.pickKind(forCKind: RAD_SEL3D_VERTEX) == .vertex &&
            Selection.pickKind(forCKind: RAD_SEL3D_BODY) == .body &&
            Selection.pickKind(forCKind: RAD_SEL3D_NONE) == nil &&
            Selection.pickKind(forCKind: RAD_SEL3D_REGION) == nil &&
            UInt32(PickKind.face.rawValue) != RAD_SEL3D_FACE
        var pure = Selection()
        for e in [UInt32(11), 12, 13, 14] {
            _ = pure.applyPolicy(hitKind: RAD_SEL3D_EDGE, hitBody: 0, hitElement: e,
                                 pointer: pen, event: tapEvt, edgeTool: false)
        }
        let pureEdgeAccum = pure.ids.count == 4 && pure.multiple && pure.kind == .edge &&
            pure.ids.allSatisfy { $0.x == 0 }
        pure.ids = [PickID(0, 14)]
        pure.multiple = false
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_EDGE, hitBody: 0, hitElement: 15,
                             pointer: pen, event: tapEvt, edgeTool: false)
        let pureExternalMultipleOff = pure.ids == [PickID(0, 14), PickID(0, 15)]
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_FACE, hitBody: 0, hitElement: 77,
                             pointer: pen, event: tapEvt, edgeTool: false)
        let pureFaceReplacesEdges = pure.kind == .face && pure.ids == [PickID(0, 77)] && !pure.multiple
        _ = pure.applyPolicy(hitKind: RAD_SEL3D_NONE, pointer: finger, event: tapEvt, edgeTool: false)
        let pureBlankClearsMultiple = pure.ids.isEmpty && !pure.multiple
        var legacyTap = Selection()
        legacyTap.canvasTap((PickID(0, 9), .edge), pencil: true)
        legacyTap.canvasTap((PickID(0, 10), .edge), pencil: true)
        legacyTap.canvasTap((.zero, .face), pencil: false)
        let legacyWrapperOK = legacyTap.ids.isEmpty && !legacyTap.multiple
        // History/model revision must be untouched at Viewport layer.
        let modelRevisionBefore = currentScene?.revision
        flags.policyV2 = mappingOK && pureEdgeAccum && pureExternalMultipleOff &&
            pureFaceReplacesEdges && pureBlankClearsMultiple && legacyWrapperOK

        // 2. Body 0 (element 0 for BODY, non-zero for face/edge) is never blank.
        resetModes()
        _ = tapElement(PickID(0, 0), RAD_SEL3D_BODY)
        let bodyZeroTap = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)] && selection?.wrappedValue.multiple == false
        _ = tapElement(PickID(0, 42), RAD_SEL3D_FACE, event: doubleEvt)
        let bodyZeroFaceDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)]
        _ = tapElement(PickID(0, 7), RAD_SEL3D_EDGE, event: doubleEvt)
        let bodyZeroEdgeDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(0, 0)]
        _ = tapElement(PickID(0, 42), RAD_SEL3D_FACE)
        let bodyZeroFaceSingle = selection?.wrappedValue.kind == .face &&
            selection?.wrappedValue.ids == [PickID(0, 42)]
        flags.bodyTapZero = bodyZeroTap && bodyZeroFaceDouble && bodyZeroEdgeDouble &&
            bodyZeroFaceSingle && blankPenCalls == 0

        // 3. Double tap selects body from edge/face/vertex, never toggles off,
        //    never fires blank-sketch/pull/sketch callbacks, and a stray single
        //    tap followed by double tap still ends on whole-body selection.
        resetModes()
        setSelection(.face, false, [])
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let dtEdge = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let dtRepeat = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 33), RAD_SEL3D_FACE, event: doubleEvt)
        let dtFace = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        _ = tapElement(PickID(5, 34), RAD_SEL3D_VERTEX, event: doubleEvt)
        let dtVertex = selection?.wrappedValue.kind == .body && selection?.wrappedValue.ids == [PickID(5, 0)]
        setSelection(.face, false, [])
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE) // simulated early single tap
        let straySingleBefore = selection?.wrappedValue.ids == [PickID(5, 31)]
        _ = tapElement(PickID(5, 31), RAD_SEL3D_EDGE, event: doubleEvt)
        let strayThenDouble = selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(5, 0)] && selection?.wrappedValue.multiple == false

        // Screen-level single+double through processSelectionEvent at real GPU points.
        let rcTop = Direction.top.camera
        camera?.wrappedValue = rcTop
        let unitTop = 0.415 * min(bounds.width, bounds.height) / CGFloat(centerRadius.w)
        let scrFace = CGPoint(x: bounds.midX + 20 * unitTop + rcTop.offset.width,
                              y: bounds.midY + rcTop.offset.height)
        let scrEdge = CGPoint(x: bounds.midX - 5 * unitTop + rcTop.offset.width,
                              y: bounds.midY + rcTop.offset.height)
        processSelectionEvent(at: scrFace, pointer: pen, event: doubleEvt)
        let screenFaceDouble = selection?.wrappedValue.kind == .body &&
            (selection?.wrappedValue.ids.first?.y == 0) &&
            selection?.wrappedValue.ids.isEmpty == false
        let scrEdgeHit = smartPick(scrEdge, from: rcTop)
        handlePencilTap(at: scrEdge)
        let screenSingle = scrEdgeHit.0.y != 0 && selection?.wrappedValue.ids.isEmpty == false
        processSelectionEvent(at: scrEdge, pointer: pen, event: doubleEvt)
        let screenDouble = scrEdgeHit.0.y != 0 &&
            selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(scrEdgeHit.0.x, 0)]
        let noSideEffectsOnSelect = blankPenCalls == 0 && pullCalls == 0 &&
            sketchCallbackCount() == 0 && currentScene?.revision == modelRevisionBefore
        flags.doubleTapBody = dtEdge && dtRepeat && dtFace && dtVertex && straySingleBefore &&
            strayThenDouble && screenFaceDouble && screenSingle && screenDouble && noSideEffectsOnSelect

        // 4. Finger taps on geometry never change selection; finger & pen on
        //    blank clear ids, multiple and local highlight without creating
        //    sketches or touching model callbacks.
        resetModes()
        setSelection(.edge, true, [PickID(5, 41), PickID(5, 42)])
        let beforeFinger = selection?.wrappedValue
        for (id, ck) in [(PickID(5, 51), RAD_SEL3D_FACE), (PickID(5, 41), RAD_SEL3D_EDGE),
                         (PickID(5, 61), RAD_SEL3D_VERTEX)] {
            _ = tapElement(id, ck, pointer: finger, event: tapEvt)
            _ = tapElement(id, ck, pointer: finger, event: doubleEvt)
        }
        _ = applyResolvedSelection(at: CGPoint(x: 5, y: 5),
                                   hit: ResolvedHit(id: PickID(9, 0), cKind: RAD_SEL3D_REGION),
                                   pointer: finger, event: tapEvt,
                                   edgeTool: false, regionPick: false, planePick: false)
        handleDirectTap(at: scrEdge)
        let fingerIgnored = selection?.wrappedValue.ids == beforeFinger?.ids &&
            selection?.wrappedValue.kind == beforeFinger?.kind &&
            selection?.wrappedValue.multiple == beforeFinger?.multiple &&
            clearCalls == 0
        let clearBeforeFingerBlank = clearCalls
        hoverID = PickID(5, 41)
        processSelectionEvent(at: verifiedBlankPoint, pointer: finger, event: tapEvt)
        let fingerBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false && clearCalls == clearBeforeFingerBlank + 1 &&
            hoverID == .zero
        setSelection(.edge, true, [PickID(5, 41), PickID(5, 42)])
        hoverID = PickID(5, 42)
        processSelectionEvent(at: verifiedBlankPoint, pointer: pen, event: tapEvt)
        let penBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false
        setSelection(.face, true, [PickID(5, 52), PickID(5, 53)])
        _ = tapElement(.zero, RAD_SEL3D_NONE, pointer: pen, event: doubleEvt)
        let penDoubleBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false
        // Also verify with an external clear callback that resets selection to default.
        onClearSelection = {
            clearCalls += 1
            setSelection(.face, false, [])
        }
        setSelection(.vertex, true, [PickID(5, 61), PickID(5, 62)])
        _ = tapElement(.zero, RAD_SEL3D_NONE, pointer: finger, event: tapEvt)
        let externalClearConsistent = selection?.wrappedValue.kind == .face &&
            selection?.wrappedValue.multiple == false && selection?.wrappedValue.ids.isEmpty == true
        flags.fingerGeometryIgnore = fingerIgnored
        flags.noBlankSketchOnBlank = fingerBlankCleared && penBlankCleared &&
            penDoubleBlankCleared && externalClearConsistent &&
            blankPenCalls == 0 && sketchCallbackCount() == 0 && pullCalls == 0 &&
            allowsBlankWorldPenSketch == false && blankPen?.isEnabled == false &&
            currentScene?.revision == modelRevisionBefore
        flags.debugDetail = "nbSub=\(fingerBlankCleared ? 1 : 0)\(penBlankCleared ? 1 : 0)\(penDoubleBlankCleared ? 1 : 0)\(externalClearConsistent ? 1 : 0) nbSide=\(blankPenCalls),\(sketchCallbackCount()),\(pullCalls),\(allowsBlankWorldPenSketch ? 1 : 0),\(blankPen?.isEnabled == true ? 1 : 0)"

        // 5. Dedicated edge tool: accumulate 4, toggle one off (3), survive
        //    external multiple=false, keep tool on face/vertex taps, ignore
        //    double tap, reject cross-body edges with notice and clear notice on
        //    next valid same-body edge.
        resetModes()
        pickingEdges = true
        setSelection(.edge, true, [])
        for e in [UInt32(101), 102, 103, 104] {
            _ = tapElement(PickID(5, e), RAD_SEL3D_EDGE, edgeTool: true)
        }
        let accum4 = selection?.wrappedValue.ids.count == 4 && selection?.wrappedValue.multiple == true &&
            selection?.wrappedValue.kind == .edge
        _ = tapElement(PickID(5, 102), RAD_SEL3D_EDGE, edgeTool: true)
        let removedOne = selection?.wrappedValue.ids.count == 3 &&
            selection?.wrappedValue.ids.contains(PickID(5, 102)) == false
        // Note: Selection.multiple = false itself truncates ids to suffix(1);
        // seed one known edge, clear multiple, then tap a new edge and verify
        // it appends instead of replacing the existing edge.
        selection?.wrappedValue.ids = [PickID(5, 104)]
        selection?.wrappedValue.multiple = false
        _ = tapElement(PickID(5, 105), RAD_SEL3D_EDGE, edgeTool: true)
        let accumDespiteExternalFalse = selection?.wrappedValue.ids == [PickID(5, 104), PickID(5, 105)]
        let keptEdgeIDs = selection?.wrappedValue.ids ?? []
        let clearBeforeMiss = clearCalls
        _ = tapElement(PickID(5, 201), RAD_SEL3D_FACE, edgeTool: true)
        let faceMissKept = selection?.wrappedValue.ids == keptEdgeIDs && pickingEdges == true &&
            selection?.wrappedValue.kind == .edge && clearCalls == clearBeforeMiss
        _ = tapElement(PickID(5, 202), RAD_SEL3D_VERTEX, edgeTool: true)
        let vertexMissKept = selection?.wrappedValue.ids == keptEdgeIDs && pickingEdges == true
        _ = tapElement(PickID(5, 104), RAD_SEL3D_EDGE, event: doubleEvt, edgeTool: true)
        let edgeToolDoubleIgnored = selection?.wrappedValue.ids == keptEdgeIDs &&
            selection?.wrappedValue.ids.contains(PickID(5, 104)) == true
        _ = tapElement(PickID(5, 201), RAD_SEL3D_FACE, event: doubleEvt, edgeTool: true)
        let edgeToolFaceDoubleIgnored = selection?.wrappedValue.ids == keptEdgeIDs
        flags.edgeToolPersist = accum4 && removedOne && accumDespiteExternalFalse &&
            faceMissKept && vertexMissKept && edgeToolDoubleIgnored && edgeToolFaceDoubleIgnored

        let invalidBeforeCross = invalidEdgeCalls
        let idsBeforeCross = selection?.wrappedValue.ids
        _ = tapElement(PickID(8, 301), RAD_SEL3D_EDGE, edgeTool: true) // different body (8 != 5)
        let crossRejected = selection?.wrappedValue.ids == idsBeforeCross &&
            invalidEdgeCalls == invalidBeforeCross + 1 &&
            (notices.last ?? nil)?.contains(AppText.text("Fillets and chamfers can select edges from only one body")) == true && crossBodyNoticeActive
        let noticeCountAfterReject = notices.count
        _ = tapElement(PickID(5, 106), RAD_SEL3D_EDGE, edgeTool: true)
        let nextSameBodyOK = selection?.wrappedValue.ids.count == keptEdgeIDs.count + 1 &&
            selection?.wrappedValue.ids.contains(PickID(5, 106)) == true &&
            keptEdgeIDs.allSatisfy { selection?.wrappedValue.ids.contains($0) == true } &&
            notices.count == noticeCountAfterReject + 1 &&
            (notices.last ?? nil) == nil && !crossBodyNoticeActive &&
            pickingEdges == true
        // Blank CLEAR inside edge tool keeps local edge tool alive and kind .edge.
        _ = tapElement(.zero, RAD_SEL3D_NONE, edgeTool: true)
        let edgeToolBlankKeepsTool = selection?.wrappedValue.ids.isEmpty == true &&
            selection?.wrappedValue.multiple == false &&
            selection?.wrappedValue.kind == .edge && pickingEdges == true
        // dedicatedEdgeTool parameter drives the same edge_tool policy path.
        pickingEdges = false
        dedicatedEdgeTool = true
        _ = tapElement(PickID(5, 111), RAD_SEL3D_EDGE, edgeTool: dedicatedEdgeTool || pickingEdges)
        _ = tapElement(PickID(5, 112), RAD_SEL3D_EDGE, edgeTool: dedicatedEdgeTool || pickingEdges)
        let dedicatedParamWorks = selection?.wrappedValue.ids.count == 2 &&
            selection?.wrappedValue.ids.contains(PickID(5, 111)) == true &&
            selection?.wrappedValue.kind == .edge
        flags.crossBodyGuard = crossRejected && nextSameBodyOK &&
            edgeToolBlankKeepsTool && dedicatedParamWorks

        // 6. Region pick: residual multiple=true is reset, profile index 0
        //    (element == 0) is valid, region callback fires exactly once via
        //    the real screen path; outside geometry still smart-selects, and
        //    double tap selects the underlying whole body.
        resetModes()
        camera?.wrappedValue = rcTop
        let square = SketchProfile(start: SketchUV(u: -10, v: 10), chain: [
            SketchSegment(end: SketchUV(u: 10, v: 10)),
            SketchSegment(end: SketchUV(u: 10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: -10)),
            SketchSegment(end: SketchUV(u: -10, v: 10))
        ])
        let snap = SketchSnapshot(id: 91, name: "v2-region", visible: true,
                                  plane: SketchPlane(origin: [0, 0, 0], normal: [0, 0, 1], right: [1, 0, 0]),
                                  profiles: [square])
        sketchRegions = [snap]
        let rc = camera?.wrappedValue ?? rcTop
        let cc = SIMD3<Double>(Double(centerRadius.x), Double(centerRadius.y), Double(centerRadius.z))
        let fit = 0.415 * Double(min(bounds.width, bounds.height)) * Double(rc.scale)
        func projectWorld(_ world: SIMD3<Double>) -> CGPoint {
            let rel = (world - cc) / Double(centerRadius.w)
            let qx = cos(Double(rc.yaw)) * rel.x - sin(Double(rc.yaw)) * rel.y
            let qy = sin(Double(rc.yaw)) * rel.x + cos(Double(rc.yaw)) * rel.y
            let vy = cos(Double(rc.tilt)) * qy - sin(Double(rc.tilt)) * rel.z
            return CGPoint(x: bounds.width / 2 + rc.offset.width + CGFloat(qx * fit),
                           y: bounds.height / 2 + rc.offset.height - CGFloat(vy * fit))
        }
        let regionScreenPoint = projectWorld(snap.plane.world(SketchUV(u: 2, v: 3)))
        // Screen point that hits solid face/edge but lies outside the test region.
        let nonRegionFacePoint = blankCandidates.first {
            smartPick($0).0.y != 0 && hitSketchRegion(at: $0) == nil
        } ?? CGPoint(x: bounds.midX + 20 * unitTop, y: bounds.midY)
        let regionBlankPoint = blankCandidates.first {
            resolveSelectionHit(at: $0, planePick: false, edgeTool: false, regionPick: true).cKind == RAD_SEL3D_NONE
        }
        setSelection(.edge, true, [PickID(5, 501), PickID(5, 502)])
        let regionHitsOnScreen = hitSketchRegion(at: regionScreenPoint)?.1 == 0 &&
            hitSketchRegion(at: regionScreenPoint)?.0.id == 91
        handlePencilTap(at: regionScreenPoint)
        let regionSelectedOnce = regionTapCount == 1 && regionTapProfiles == [0] &&
            regionTapSketchIDs == [91] && selection?.wrappedValue.multiple == false &&
            selection?.wrappedValue.ids.isEmpty == true
        // Non-region solid geometry while region_pick still follows normal
        // vertex/edge/face selection and never gets swallowed or cleared.
        setSelection(.edge, false, [PickID(5, 601)])
        let nonRegionSmart = smartPick(nonRegionFacePoint)
        let nonRegionIsSolid = nonRegionSmart.0.y != 0 && hitSketchRegion(at: nonRegionFacePoint) == nil
        handlePencilTap(at: nonRegionFacePoint)
        let regionNonGeomSelected = nonRegionIsSolid && regionTapCount == 1 &&
            selection?.wrappedValue.ids == [nonRegionSmart.0]
        // Double tap on a projected region must select the underlying whole
        // body, not fire the region callback or keep the old selection.
        let regionUnderlying = smartPick(regionScreenPoint)
        setSelection(.face, false, [PickID(5, 602)])
        _ = processSelectionEvent(at: regionScreenPoint, pointer: pen, event: doubleEvt)
        let regionDoubleSelectsBody = regionUnderlying.0.y != 0 && regionTapCount == 1 &&
            selection?.wrappedValue.kind == .body &&
            selection?.wrappedValue.ids == [PickID(regionUnderlying.0.x, 0)]
        // Explicit region hit with sketch/body id 0 AND profile 0 still selects (not blank).
        if let region = hitSketchRegion(at: regionScreenPoint) {
            _ = applyResolvedSelection(at: regionScreenPoint,
                                       hit: ResolvedHit(id: .zero, cKind: RAD_SEL3D_REGION, region: region),
                                       pointer: pen, event: tapEvt,
                                       edgeTool: false, regionPick: true, planePick: false)
        }
        let regionZeroIdsOK = regionTapCount == 2 && selection?.wrappedValue.multiple == false
        let regionBlankCleared: Bool
        if let regionBlankPoint {
            handlePencilTap(at: regionBlankPoint)
            regionBlankCleared = selection?.wrappedValue.ids.isEmpty == true &&
                selection?.wrappedValue.multiple == false && regionTapCount == 2
        } else {
            regionBlankCleared = false
        }
        flags.regionMultiReset = regionHitsOnScreen && regionSelectedOnce && nonRegionIsSolid &&
            regionNonGeomSelected && regionDoubleSelectsBody && regionZeroIdsOK && regionBlankCleared &&
            sketchCallbackCount() == 0 && blankPenCalls == 0

        // 7. Plane pick step: both finger and Pencil route to plane/face callbacks
        //    via policy KEEP_TOOL_SELECTION without mutating existing selection.
        resetModes()
        sketchRegions = []
        pickSketchPlanes = true
        let pe = max(24.0, min(60.0, Double(centerRadius.w) * 0.75))
        let planeScreenPoint = projectWorld(SIMD3<Double>(-pe * 0.8, -pe * 0.8, 0))
        let faceScreenPoint = projectWorld(SIMD3<Double>(pe * 0.8, pe * 0.8, 6))
        let presetIDs = [PickID(5, 701), PickID(5, 702)]
        setSelection(.edge, true, presetIDs)
        handleDirectTap(at: planeScreenPoint)
        let fingerPlaneOK = planeIndexCalls.last == 0 && planeIndexCalls.count == 1 &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        handlePencilTap(at: planeScreenPoint)
        let penPlaneOK = planeIndexCalls.last == 0 && planeIndexCalls.count == 2 &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        handleDirectTap(at: faceScreenPoint)
        let fingerFaceOK = planeFaceCalls.count == 1 && planeFaceCalls.last?.x == 1 && planeFaceCalls.last?.y != 0 &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        handlePencilTap(at: faceScreenPoint)
        let penFaceOK = planeFaceCalls.count == 2 && planeFaceCalls.last == planeFaceCalls.first &&
            selection?.wrappedValue.ids == presetIDs && selection?.wrappedValue.multiple == true
        var purePlane = Selection(kind: .edge, multiple: true, ids: presetIDs)
        let purePlaneOut = purePlane.applyPolicy(hitKind: RAD_SEL3D_FACE, hitBody: 5, hitElement: 709,
                                                 pointer: finger, event: tapEvt, edgeTool: false, planePick: true)
        let purePlaneKept = purePlaneOut?.action == RAD_ACT3D_KEEP_TOOL_SELECTION &&
            purePlane.ids == presetIDs && purePlane.multiple
        flags.planePickStep = fingerPlaneOK && penPlaneOK && fingerFaceOK && penFaceOK && purePlaneKept

        // 8. Gesture separation, acyclic failure graph, double-tap window and
        //    model-drag vs camera mutual exclusion.
        let pencilTypes = [NSNumber(value: UITouch.TouchType.pencil.rawValue)]
        let fingerTypes = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
        // Topological check of failureRequirements (edges from -> to).
        var adjacency: [String: [String]] = [:]
        var nodes = Set<String>()
        for edge in failureRequirements {
            adjacency[edge.from, default: []].append(edge.to)
            nodes.insert(edge.from)
            nodes.insert(edge.to)
        }
        var visiting = Set<String>(), visited = Set<String>()
        func hasCycle(_ node: String) -> Bool {
            if visiting.contains(node) { return true }
            if visited.contains(node) { return false }
            visiting.insert(node)
            for next in adjacency[node] ?? [] where hasCycle(next) { return true }
            visiting.remove(node)
            visited.insert(node)
            return false
        }
        let acyclic = !nodes.contains(where: { hasCycle($0) })
        let depsOK = acyclic && failureRequirements.count == 1 &&
            failureRequirements.first?.from == "pen" && failureRequirements.first?.to == "twice"
        let typesOK = penTap?.allowedTouchTypes == pencilTypes &&
            doubleTap?.allowedTouchTypes == pencilTypes &&
            penTap?.delegate != nil && doubleTap?.delegate != nil &&
            cameraPan?.allowedTouchTypes == fingerTypes &&
            cameraPinch?.allowedTouchTypes == fingerTypes &&
            fingerTap?.allowedTouchTypes == fingerTypes &&
            cameraPan?.delegate != nil && cameraPinch?.delegate != nil && fingerTap?.delegate != nil &&
            (facePan as? ThresholdPanGestureRecognizer)?.minimumDistance ?? 0 >= 5 &&
            (extrudePan as? ThresholdPanGestureRecognizer)?.minimumDistance ?? 0 >= 5
        resetModes()
        allowPull = true
        setSelection(.face, false, [PickID(5, 801)])
        let pullPoint = CGPoint(x: bounds.midX + 30, y: bounds.midY)
        penDown = pullPoint
        // Double-tap second contact inside 0.35s / 24pt blocks pull shouldBegin.
        viewportInput = ViewportInput()
        let pointer = ObjectIdentifier(self)
        let near = CGPoint(x: pullPoint.x + 3, y: pullPoint.y - 2)
        viewportInput.begin(pointer, at: near, navigating: false)
        viewportInput.end(pointer, at: near, time: CACurrentMediaTime())
        let pullBlockedInWindow = facePan.map { !gestureRecognizerShouldBegin($0) } ?? false
        // Pause beyond 0.35s allows normal single pull.
        viewportInput.begin(pointer, at: near, navigating: false)
        viewportInput.end(pointer, at: near, time: CACurrentMediaTime() - 1)
        let pullAllowedAfterPause = facePan.map { gestureRecognizerShouldBegin($0) } ?? false
        // Active model drag blocks camera pan/pinch begin and simultaneous.
        let savedDragging = dragging
        dragging = FaceDrag(id: PickID(5, 801), origin: pullPoint, normal: SIMD3(0, 0, 1),
                            camera: rcTop, viewport: bounds.size, radius: centerRadius.w)
        let modelActive = isPencilModelDragActive
        let camPanBlocked = cameraPan.map { !gestureRecognizerShouldBegin($0) } ?? false
        let camPinchBlocked = cameraPinch.map { !gestureRecognizerShouldBegin($0) } ?? false
        let pullBlockedDuringOtherDrag = facePan.map { !gestureRecognizerShouldBegin($0) } ?? false
        let noSimulWithCamera: Bool = {
            guard let cp = cameraPan, let cz = cameraPinch else { return false }
            return !gestureRecognizer(cp, shouldRecognizeSimultaneouslyWith: cz)
        }()
        let lifecycleOK = verifyViewportLifecycle()
        dragging = savedDragging
        viewportInput = savedInput
        flags.gestureMutex = lifecycleOK && depsOK && typesOK && pullBlockedInWindow && pullAllowedAfterPause &&
            modelActive && camPanBlocked && camPinchBlocked && pullBlockedDuringOtherDrag &&
            noSimulWithCamera
        flags.debugDetail += " gmSub=\(depsOK ? 1 : 0)\(typesOK ? 1 : 0)\(pullBlockedInWindow ? 1 : 0)\(pullAllowedAfterPause ? 1 : 0)\(modelActive ? 1 : 0)\(camPanBlocked ? 1 : 0)\(camPinchBlocked ? 1 : 0)\(pullBlockedDuringOtherDrag ? 1 : 0)\(noSimulWithCamera ? 1 : 0)"

        // 9. Smart pick priority: pure candidates + real GPU overlapping crops.
        var lowerReads = 0
        func lower() -> PickID {
            lowerReads += 1
            return PickID(0, 5)
        }
        let pVertex = Selection.smartPriority(vertex: PickID(0, 9), edge: lower(), face: lower())
        let pEdge = Selection.smartPriority(vertex: .zero, edge: PickID(0, 5), face: PickID(0, 3))
        let pFace = Selection.smartPriority(vertex: .zero, edge: .zero, face: PickID(0, 3))
        let pBlank = Selection.smartPriority(vertex: .zero, edge: .zero, face: .zero)
        let purePriorityOK = pVertex?.kind == .vertex && pVertex?.cKind == RAD_SEL3D_VERTEX &&
            pEdge?.kind == .edge && pEdge?.cKind == RAD_SEL3D_EDGE &&
            pFace?.kind == .face && pFace?.cKind == RAD_SEL3D_FACE && pBlank == nil
        // Real GPU probes (same probes as smartOK); smartOK separately proves
        // vertex/edge/face kinds on the board. Overlap booleans confirm lower
        // tiers are present when available so priority is not vacuous.
        let vc = CGPoint(x: bounds.midX - 37 * unitTop, y: bounds.midY + 25 * unitTop)
        let vertexPointHit = smartPick(vc, from: rcTop)
        let gpuPriorityOK = vertexPointHit.1 == .vertex && smartPick(scrEdge, from: rcTop).1 == .edge
        flags.smartPriority = lowerReads == 0 && purePriorityOK && gpuPriorityOK

        flags.policyV2 = flags.policyV2 && modelRevisionBefore == currentScene?.revision
        return flags
    }
}

extension PlateView {
    private func verifyViewportLifecycle() -> Bool {
        guard let cameraPan, let cameraPinch, let facePan, let extrudePan, let penTap else { return false }
        let saved = (onPull, onExtrudeCancel, axisDragStarted, activeKnob, extrudeDrag, inputSnapshot)
        defer { (onPull, onExtrudeCancel, axisDragStarted, activeKnob, extrudeDrag, inputSnapshot) = saved }
        var pulls = 0, axes = 0
        onPull = { edit, final in if edit == nil && final { pulls += 1 } }
        onExtrudeCancel = { axes += 1 }
        activeKnob = nil
        axisDragStarted = false
        cancelViewportInput(restore: true)
        cancelViewportInput(restore: true)
        guard pulls == 1, axes == 0, dragging == nil else { return false }
        axisDragStarted = true
        cancelViewportInput(restore: true)
        cancelViewportInput(restore: true)
        let pen = ObjectIdentifier(self)
        let away = CGPoint(x: 7, y: 0)
        viewportInput.begin(pen, at: .zero, navigating: true)
        guard !viewportInput.tracking, !canBeginGesture(facePan, navigating: true),
              !canBeginGesture(extrudePan, navigating: true),
              !canBeginGesture(penTap, navigating: true) else { return false }
        viewportInput.begin(pen, at: .zero, navigating: false)
        viewportInput.cancel(ObjectIdentifier(cameraPan))
        guard viewportInput.tracking, !gestureRecognizerShouldBegin(cameraPan),
              !gestureRecognizerShouldBegin(cameraPinch) else { return false }
        viewportInput.end(pen, at: away, time: 1)
        guard !viewportInput.protectsTap(at: away, time: 1) else { return false }
        viewportInput.begin(pen, at: .zero, navigating: false)
        viewportInput.move(pen, to: away)
        viewportInput.end(pen, at: .zero, time: 2)
        guard !viewportInput.protectsTap(at: .zero, time: 2) else { return false }
        viewportInput.begin(pen, at: .zero, navigating: false)
        viewportInput.end(pen, at: .zero, time: 3)
        guard viewportInput.protectsTap(at: away, time: 3.3),
              !viewportInput.protectsTap(at: CGPoint(x: 24, y: 0), time: 3),
              !viewportInput.protectsTap(at: .zero, time: 3.4) else { return false }
        axisDragStarted = true
        dragTouches = 2
        cameraPinch.scale = 1.5
        cameraPan.setTranslation(away, in: self)
        bindInput(to: UUID())
        guard dragTouches == 0, cameraPinch.scale == 1, cameraPan.translation(in: self) == .zero,
              cameraPan.isEnabled, cameraPinch.isEnabled else { return false }
        return !viewportInput.protectsTap(at: .zero, time: 3) && !axisDragStarted && pulls == 1 && axes == 1
    }
}
#endif
