// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

// Cross-platform .rad3d interchange check. It uses only the shared C ABI via
// the Objective-C++ bridge and is launched with --verify-interop, so it does
// not depend on the editing UI or the simulator's project directory. The
// same fixture is opened on Android by the M4 JNI interop probe.
enum InteropCheck {
    private static let blank = (length: 80.0, width: 50.0, height: 6.0)
    private static let bore = (x: 40.0, y: 25.0, diameter: 10.0)
    private static let fillet = 3.0

    // Simulator scripts pass absolute paths; physical-device acceptance passes
    // names in the app's sandbox and transfers them via devicectl appDataContainer.
    private static func resolve(_ path: String) -> String {
        if path.isEmpty || path.hasPrefix("/") { return path }
        return FileManager.default.temporaryDirectory.appendingPathComponent(path).path
    }

    private static func summary(_ verb: String, _ bridge: Rad3DCoreBridge) throws -> String {
        let volume = try bridge.volume().doubleValue
        let text = String(format: "%.6f", locale: Locale(identifier: "en_US_POSIX"), volume)
        return "PASS \(verb) stage=\(bridge.stage) body=\(bridge.bodyCount()) volume=\(text) revision=\(bridge.revision())"
    }

    private static func nextPlateAction(for stage: Int) -> (action: Int, a: Double, b: Double, c: Double)? {
        switch stage {
        case 1: return (2, bore.x, bore.y, bore.diameter)
        case 2: return (3, fillet, 0, 0)
        default: return nil
        }
    }

    static func run() throws -> String {
        let env = ProcessInfo.processInfo.environment
        let action = env["RAD3D_INTEROP_ACTION"] ?? "verify"
        let input = resolve(env["RAD3D_INTEROP_IN"] ?? "")
        let output = resolve(env["RAD3D_INTEROP_OUT"] ?? "")
        switch action {
        case "create-sweep":
            guard !output.isEmpty else { throw CocoaError(.fileNoSuchFile) }
            let core = Rad3DCoreBridge()
            let section = try core.sketchCommand(
                #"{"action":"put","id":0,"name":"section","visible":true,"plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":2,"chain":[]}],"constraints":[]}"#,
                revision:core.revision())
            let path = try section.sketchCommand(
                #"{"action":"put","id":0,"name":"path","visible":true,"plane":{"origin":[0,0,0],"normal":[0,-1,0],"right":[1,0,0]},"profiles":[{"start":[0,0],"radius":0,"chain":[{"end":[10,0]}]}],"constraints":[]}"#,
                revision:section.revision())
            let result = try path.sweep(fromSketch:1,profile:0,sketch:2,profile:0,revision:path.revision())
            try result.saveProject(output,create:true,revision:0)
            return try summary("ipad sweep",result)
        case "verify-sweep":
            let opened = try Rad3DCoreBridge().openProject(input)
            guard abs(try opened.volume().doubleValue-40*Double.pi)<1e-4 else { throw CocoaError(.fileReadCorruptFile) }
            let changed = try opened.sketchCommand(
                #"{"action":"dimension","id":1,"contour":0,"edge":0,"value":3}"#,revision:opened.revision())
            guard abs(try changed.volume().doubleValue-90*Double.pi)<1e-4 else { throw CocoaError(.fileReadCorruptFile) }
            return try summary("ipad sweep rebuild",changed)
        case "create":
            guard !output.isEmpty else { throw CocoaError(.fileNoSuchFile) }
            let core = Rad3DCoreBridge()
            let next = try core.candidate(1, revision: 0, a: blank.length, b: blank.width,
                                          c: blank.height)
            try next.saveProject(output, create: true, revision: 0)
            return try summary("ipad create", next)
        case "edit":
            guard !input.isEmpty, !output.isEmpty else { throw CocoaError(.fileNoSuchFile) }
            let opened = try Rad3DCoreBridge().openProject(input)
            guard let nextStep = nextPlateAction(for: opened.stage) else {
                throw CocoaError(.coderInvalidValue)
            }
            let next = try opened.candidate(nextStep.action, revision: opened.revision(),
                                            a: nextStep.a, b: nextStep.b, c: nextStep.c)
            try next.saveProject(output, create: true, revision: 0)
            return try summary("ipad edit", next)
        case "resave":
            guard !input.isEmpty, !output.isEmpty else { throw CocoaError(.fileNoSuchFile) }
            let opened = try Rad3DCoreBridge().openProject(input)
            try opened.saveProject(output, create: true, revision: 0)
            return try summary("ipad resave", opened)
        default:
            guard !input.isEmpty else { throw CocoaError(.fileNoSuchFile) }
            let opened = try Rad3DCoreBridge().openProject(input)
            return try summary("ipad verify", opened)
        }
    }
}
