import SwiftUI

@main
struct Rad3DApp: App {
    var body: some Scene { WindowGroup { ContentView() } }
}

#if !UI_PREVIEW
private struct ExportItem: Identifiable {
    let url: URL
    var id: URL { url }
}

private struct ExportPicker: UIViewControllerRepresentable {
    let item: ExportItem
    let finished: (Bool) -> Void

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let finished: (Bool) -> Void
        init(_ finished: @escaping (Bool) -> Void) { self.finished = finished }
        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            finished(!urls.isEmpty)
        }
        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) { finished(false) }
    }

    func makeCoordinator() -> Coordinator { Coordinator(finished) }
    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [item.url], asCopy: true)
        picker.delegate = context.coordinator
        return picker
    }
    func updateUIViewController(_ controller: UIDocumentPickerViewController, context: Context) {}
}

private struct PlateState {
    var stage = 0
    var revision: UInt64 = 0
    var canRedo = false
    var canUndo = false
    var mesh: SceneMesh?
    var volume = 0.0
    var dimensions = ""
    var items: [ModelItem] = []
    var bodies: [ModelItem] { items.filter { $0.feature == 0 } }
    let id = UUID()
}

private struct PlateCommand: Equatable {
    let action: Int
    let revision: UInt64
    let values: [Double]
}

private actor PlateSession {
    private var core = Rad3DCoreBridge()
    private var dimensions = ""
    private var pending: (PlateCommand, Rad3DCoreBridge, PlateState)?

    private var candidate: (ModelEdit, Rad3DCoreBridge, PlateState)?
    func discard() { pending = nil; candidate = nil }

    private func snapshot(_ next: Rad3DCoreBridge) throws -> PlateState {
        let items = try next.items().map(ModelItem.init)
        let visible = items.contains { $0.feature == 0 && $0.amount != 0 }
        return PlateState(revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                          mesh: visible ? SceneMesh(revision: next.revision(), buffers: try next.scene()) : nil,
                          volume: try next.volume().doubleValue, dimensions: "\(next.bodyCount()) 个实体", items: items)
    }

    func apply(_ edit: ModelEdit, revision: UInt64, preview: Bool = false) throws -> PlateState {
        try Task.checkCancellation()
        guard revision == core.revision() else { throw CocoaError(.fileWriteFileExists) }
        if candidate?.0 != edit {
            let next = try core.edit(edit.native, revision: revision, values: edit.data.map { NSNumber(value:$0) })
            candidate = (edit, next, try snapshot(next))
        }
        try Task.checkCancellation()
        guard let (_, next, state) = candidate else { throw CancellationError() }
        if !preview { core = next; discard() }
        return state
    }

    private func directory() throws -> URL {
        var folder = try FileManager.default.url(for: .applicationSupportDirectory, in: .userDomainMask,
                                                appropriateFor: nil, create: true).appendingPathComponent("Projects")
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        let process = ProcessInfo.processInfo
        if process.arguments.contains("--verify-kernel") || process.arguments.contains("--verify-reopen"),
           let token = process.environment["RAD3D_RUN_ID"], let run = UUID(uuidString: token) {
            folder.appendPathComponent(".tests/" + run.uuidString)
        }
#endif
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    private var recovery: (url:URL, revision:UInt64)?
    private func recoveryDirectory() throws -> URL {
        let folder = try directory().appendingPathComponent(".recovery")
        try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true)
        return folder
    }
    func snapshots() throws -> [URL] {
        let files = try FileManager.default.contentsOfDirectory(at:recoveryDirectory(),
            includingPropertiesForKeys:[.contentModificationDateKey])
        return files.filter { $0.pathExtension == "rad3d" }.sorted {
            let a = try? $0.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            let b = try? $1.resourceValues(forKeys:[.contentModificationDateKey]).contentModificationDate
            return (a ?? .distantPast) > (b ?? .distantPast)
        }
    }
    func checkpoint(_ title: String) throws -> [URL] {
        if core.bodyCount() > 0 {
            let stem = String(title.prefix(28)) + " · " + Date().formatted(.dateTime.month().day().hour().minute().second())
                .replacingOccurrences(of:"/",with:"-").replacingOccurrences(of:":",with:"-")
                + " " + String(UUID().uuidString.prefix(6))
            let url = try recovery?.url ?? recoveryDirectory().appendingPathComponent(stem).appendingPathExtension("rad3d")
            try core.saveProject(url.path,create:recovery == nil,revision:recovery?.revision ?? 0)
            recovery = (url,core.revision())
        }
        return try snapshots()
    }

    func projects() throws -> [URL] {
        try FileManager.default.contentsOfDirectory(at: directory(), includingPropertiesForKeys: nil,
                                                   options: .skipsHiddenFiles)
            .filter { $0.pathExtension == "rad3d" }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    func save(_ name: String, diskRevision: UInt64?) throws -> URL {
        var stem = name.trimmingCharacters(in: .whitespacesAndNewlines)
        if diskRevision == nil && stem.lowercased().hasSuffix(".rad3d") { stem.removeLast(6) }
        guard !stem.isEmpty, !stem.hasPrefix("."), !stem.hasSuffix("."), stem.utf8.count <= 220,
              stem.rangeOfCharacter(from: .controlCharacters.union(CharacterSet(charactersIn: "/\\:*?\"<>|"))) == nil else {
            throw NSError(domain: "Rad3D", code: 3, userInfo: [NSLocalizedDescriptionKey: "请输入有效的工程名称"])
        }
        let url = try directory().appendingPathComponent(stem).appendingPathExtension("rad3d")
        try core.saveProject(url.path, create: diskRevision == nil, revision: diskRevision ?? 0)
        return url
    }

    func load(_ url: URL) throws -> (PlateState, [[String]]) {
        let opened = try core.openProject(url.path)
        let p = opened.plateValues.map { $0.doubleValue }
        if p.isEmpty {
            let state = try snapshot(opened)
            core = opened
            recovery = nil
            discard()
            return (state, [["80","50","6"],["40","25","10"],["3"]])
        }
        guard p.count >= 3 else { throw CocoaError(.fileReadCorruptFile) }
        let size = p.prefix(3).map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
        let state = PlateState(stage: opened.stage, revision: opened.revision(),
                               mesh: SceneMesh(revision: opened.revision(), buffers: try opened.scene()),
                               volume: try opened.volume().doubleValue, dimensions: size)
        let hole = p.count >= 6 ? Array(p[3...5]) : [p[0]/2,p[1]/2,min(10,min(p[0],p[1])/2)]
        let params = [Array(p.prefix(3)),hole,[p.count == 7 ? p[6] : 3]].map { $0.map { String($0) } }
        core = opened
        recovery = nil
        dimensions = size
        pending = nil
        return (state, params)
    }

    func export(_ name: String, format: String) throws -> URL {
        let temp = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: false)
        let url = temp.appendingPathComponent(name).appendingPathExtension(format)
        do {
            try core.exportProject(url.path, format: format == "step" ? 1 : 2)
            return url
        } catch {
            try? FileManager.default.removeItem(at: temp)
            throw error
        }
    }

    func run(_ command: PlateCommand, preview: Bool) throws -> PlateState {
        guard core.revision() == command.revision else {
            throw NSError(domain: "Rad3D", code: 2, userInfo: [NSLocalizedDescriptionKey: "工程已更新，请重新确认"])
        }
        if pending?.0 != command {
            let v = command.values + [0,0,0]
            let next = try core.candidate(command.action, revision: command.revision, a: v[0], b: v[1], c: v[2])
            let size = command.action == 1
                ? command.values.map { $0.formatted(.number.precision(.fractionLength(0...8))) }.joined(separator: " × ") + " mm"
                : dimensions
            var state = PlateState(stage: next.stage, revision: next.revision(), canRedo: next.canRedo, canUndo: next.canUndo,
                                   volume: try next.volume().doubleValue, dimensions: size)
            if next.bodyCount() > 0 {
                state.mesh = SceneMesh(revision: state.revision, buffers: try next.scene())
            }
            pending = (command, next, state)
        }
        guard let (_, candidate, state) = pending else { throw CancellationError() }
        try Task.checkCancellation()
        if !preview {
            core = candidate
            dimensions = state.dimensions
            pending = nil
        }
        return state
    }

    #if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    func sample() throws -> PlateState {
        var sketch = Draft()
        let vertices = [CGPoint.zero,CGPoint(x:80,y:0),CGPoint(x:80,y:50),CGPoint(x:0,y:50),CGPoint.zero]
        for (a,b) in zip(vertices,vertices.dropFirst()) { sketch.append(a,b,via:nil) }
        guard sketch.tool == .rectangle else { throw CocoaError(.coderInvalidValue) }
        let block = ModelEdit(op:.extrude,data:sketch.data)
        let staged = try apply(block,revision:0,preview:true)
        let base = try apply(block,revision:0)
        guard staged.id == base.id, let scene = base.mesh,
              let top = scene.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.999 }) else { throw CocoaError(.coderInvalidValue) }
        let id = PickID(UInt32(top.body),UInt32(top.element))
        var circle = Draft(plane:3,support:id,scene:scene)
        circle.reset(.circle)
        circle.accept(circle.center,CGPoint(x:45,y:25))
        let hole = ModelEdit(op:.through,body:Int32(id.x),face:Int32(id.y),plane:3,profile:1,data:circle.data)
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

    func verifyKernel() async throws -> String {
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
        let trial = PlateSession()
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
        let reopened = PlateSession()
        let (state, _) = try await reopened.load(project)
        guard state.stage == 3, abs(state.volume-expected)<1e-5 else { return "FAIL reopen" }
        let line = (0...50).map { CGPoint(x:Double($0)*2,y:sin(Double($0))) }
        func trace(_ angle: Double) -> [CGPoint] {
            (0...80).map { i in
                let a = Double(i)*angle/80
                let r = 40 + sin(7*a)
                return CGPoint(x:r*cos(a),y:r*sin(a))
            }
        }
        guard case .line? = PencilStroke.recognize(line),
              case .circle? = PencilStroke.recognize(trace(-2 * .pi)),
              case .arc? = PencilStroke.recognize(trace(.pi)),
              PencilStroke.recognize([.zero,.zero]) == nil else { return "FAIL stroke recognition" }
        var chain = Draft()
        chain.append(.zero,CGPoint(x:10,y:0),via:CGPoint(x:5,y:5))
        guard !chain.ready else { return "FAIL open arc" }
        chain.append(CGPoint(x:10,y:0),.zero,via:nil)
        let mixed = try await PlateSession().apply(ModelEdit(op:.extrude,profile:4,amount:2,data:chain.data),revision:0)
        chain.undoStroke()
        guard !chain.ready, abs(mixed.volume-25*Double.pi)<1e-5 else { return "FAIL arc profile" }
        let model = PlateSession()
        let original = try await model.sample()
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
        return "PASS sessions=10 bodies=\(core.bodyCount()) volume_mm3=\(try core.volume().doubleValue) plate=ok files=ok free=ok pushPull=ok stroke=ok mixed=ok"
    }
    #endif
}
#endif

#if UI_PREVIEW
struct ContentView: View {
    var body: some View { Text("界面预览 · 未链接几何内核") }
}
#else
struct ContentView: View {
    @State private var session = PlateSession()
    @State private var committed = PlateState()
    @State private var preview: PlateState?
    @State private var selection = Selection()
    @State private var digits = 3
    @State private var grid = true
    @State private var failure: String?
    @State private var camera = Direction.top.camera
    @State private var panMode = false
    @State private var inputs = ["80", "50", "6"]
    @State private var recipes = [["80","50","6"], ["40","25","10"], ["3"]]
    @State private var busy = false
    @State private var previewTask: Task<Void, Never>?
    @State private var request = UUID()
    @FocusState private var field: Int?
    @State private var file: URL?
    @State private var diskRevision: UInt64?
    @State private var projects: [URL] = []
    @State private var recoveries: [URL] = []
    private func checkpoint() async {
        do { recoveries = try await session.checkpoint(title) }
        catch { message = "恢复副本写入失败，请手动保存"; failure = error.localizedDescription }
    }
    @State private var name = ""
    @State private var naming = false
    @State private var discardWarning = false
    @State private var destination: URL?
    @State private var exporting: ExportItem?
    @State private var message = ""
    @State private var free = true
    @State private var draft: Draft? = Draft()
    @State private var edit: ModelEdit?
    @State private var pulling = false
    @State private var dragCommand: ModelEdit?
    @State private var dragState: PlateState?
    @State private var dragTask: Task<Void,Never>?
    private var pullResult: PlateState? { pulling ? dragState : (edit?.op == .pushPull ? preview : nil) }
    private var viewportState: PlateState { edit?.op == .pushPull ? committed : shown }
    @State private var target: Int32 = 0
    @State private var palette = false
    @State private var numbers = false
    @State private var dims = ["0","0","80","50"]
    @AppStorage("pencilOnly") private var penOnly = false
    @AppStorage("leftHand") private var leftHand = false
    private var title: String { file?.deletingPathExtension().lastPathComponent ?? (free ? "未命名零件" : "传感器安装板") }
    private var empty: Bool { step == 0 && committed.bodies.isEmpty }
    private var dirty: Bool { committed.revision != (diskRevision ?? 0) }

    private func performFile(_ work: @escaping @MainActor () async throws -> Void) {
        guard !busy, preview == nil else { return }
        field = nil
        busy = true
        failure = nil
        Task { @MainActor in
            defer { busy = false }
            do { try await work() }
            catch { message = ""; failure = error.localizedDescription }
        }
    }

    private func save(_ filename: String, updating: Bool) {
        performFile {
            message = "保存中…"
            file = try await session.save(filename, diskRevision: updating ? diskRevision : nil)
            diskRevision = committed.revision
            message = ""
            if let file, !projects.contains(file) { projects.insert(file, at: 0) }
        }
    }

    private func switchProject(_ url: URL?) {
        performFile {
            let state: PlateState
            let values: [[String]]
            if let url {
                (state,values) = try await session.load(url)
            } else {
                session = PlateSession()
                state = PlateState()
                values = [["80","50","6"],["40","25","10"],["3"]]
            }
            free = state.stage == 0
            draft = url == nil ? Draft() : nil
            target = 0
            let recovering = url?.deletingLastPathComponent().lastPathComponent == ".recovery"
            file = recovering ? nil : url
            diskRevision = file == nil ? nil : state.revision
            committed = state
            selection = Selection()
            recipes = values
            inputs = state.stage < 3 ? values[state.stage] : []
            camera = url == nil ? Direction.top.camera : Camera()
            message = ""
        }
    }

    private func requestSwitch(_ url: URL?) {
        if dirty { destination = url; discardWarning = true }
        else { switchProject(url) }
    }

    private var fileMenu: some View {
        Menu {
            Button("新建工程") { requestSwitch(nil) }
            if !recoveries.isEmpty {
                Menu("恢复副本 · 打开后另存") {
                    ForEach(recoveries,id:\.self) { url in
                        Button(url.deletingPathExtension().lastPathComponent) { requestSwitch(url) }
                    }
                }
            }
            Menu("打开本地工程") {
                if projects.isEmpty { Text("尚无已保存工程") }
                ForEach(projects, id: \.self) { url in
                    Button(url.deletingPathExtension().lastPathComponent) { requestSwitch(url) }
                }
            }
            Divider()
            Button("保存") {
                if file == nil { name = title; naming = true }
                else { save(title, updating: true) }
            }.disabled(empty || !dirty)
            Button("另存为…") { name = title + " 副本"; naming = true }.disabled(empty)
            Divider()
            ForEach(["step","stl"], id: \.self) { format in
                Button(format == "step" ? "导出 STEP…" : "导出 STL（精细 · mm）…") {
                    performFile {
                        message = "正在生成并校验 \(format.uppercased())…"
                        exporting = ExportItem(url: try await session.export(title, format: format))
                        message = ""
                    }
                }.disabled(empty)
            }
        } label: { Label("文件", systemImage: "folder") }
        .disabled(pulling || busy || preview != nil || edit != nil || draft?.points.isEmpty == false)
        .alert("保存到本地工程", isPresented: $naming) {
            TextField("工程名称", text: $name)
            Button("取消", role: .cancel) {}
            Button("保存") { save(name, updating: false) }
        }
        .alert("放弃未保存的建模更改？", isPresented: $discardWarning) {
            Button("取消", role: .cancel) {}
            Button("放弃并继续", role: .destructive) { switchProject(destination) }
        }
        .sheet(item: $exporting) { item in
            ExportPicker(item: item) { success in
                message = success ? "已导出 " + item.url.lastPathComponent : ""
                exporting = nil
            }.onDisappear { try? FileManager.default.removeItem(at: item.url.deletingLastPathComponent()) }
        }
    }

    private var shown: PlateState { preview ?? committed }
    private var step: Int { committed.stage }
    private let titles = ["创建板坯", "贯穿切孔", "四角圆角", "建模完成"]
    private let labels = [["长度","宽度","厚度"], ["孔心 X","孔心 Y","直径"], ["半径 R"]]

    private func cancelPreview() {
        request = UUID()
        previewTask?.cancel()
        previewTask = nil
        busy = false
        preview = nil
        failure = nil
        selection.ids.removeAll()
        Task { await session.discard() }
    }

    private func execute(_ action: Int, asPreview: Bool = false) {
        guard !busy else { return }
        field = nil
        failure = nil
        let submitted = inputs
        message = ""
        let values = action > 3 ? [] : submitted.compactMap {
            Double($0.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: "."))
        }
        guard action > 3 || (values.count == submitted.count && values.allSatisfy({ $0.isFinite && $0 > 0 })) else {
            failure = "请输入大于 0 的毫米数值"
            return
        }
        let command = PlateCommand(action: action, revision: committed.revision, values: values)
        let token = UUID()
        request = token
        busy = true
        let task = Task { @MainActor in
            defer {
                if request == token { busy = false; previewTask = nil }
            }
            do {
                let result = try await session.run(command, preview: asPreview)
                guard request == token else { return }
                selection.ids.removeAll()
                if asPreview {
                    preview = result
                } else {
                    if action <= 3 { recipes[action-1] = submitted }
                    if action == 1 {
                        recipes[1] = [String(values[0]/2), String(values[1]/2),
                                      String(min(10, min(values[0], values[1])/2))]
                    }
                    committed = result
                    preview = nil
                    inputs = result.stage < 3 ? recipes[result.stage] : []
                    await checkpoint()
                }
            } catch {
                if request == token { failure = error.localizedDescription }
            }
        }
        if asPreview { previewTask = task }
    }

    private var parameters: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text(step == 3 ? "✓ 建模完成" : "步骤 \(step+1)/3 · \(titles[step])").font(.headline)
                if busy { ProgressView() }
                if preview != nil { Text("预览中 · 未提交").foregroundStyle(.orange) }
                Spacer()
                Button { execute(4) } label: { Label("撤销", systemImage: "arrow.uturn.backward") }
                    .disabled(busy || !committed.canUndo || preview != nil)
                Button { execute(5) } label: { Label("重做", systemImage: "arrow.uturn.forward") }
                    .disabled(busy || !committed.canRedo || preview != nil)
            }
            if step < 3 {
                let names = labels[step]
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(alignment: .bottom, spacing: 12) {
                        ForEach(inputs.indices, id: \.self) { index in
                            VStack(alignment: .leading) {
                                Text(names[index] + " (mm)").font(.caption).foregroundStyle(.secondary)
                                TextField(names[index], text: Binding(
                                    get: { inputs.indices.contains(index) ? inputs[index] : "" },
                                    set: { value in
                                        guard !busy, inputs.indices.contains(index) else { return }
                                        if preview != nil { cancelPreview() }
                                        failure = nil
                                        inputs[index] = value
                                    }))
                                    .keyboardType(.decimalPad).textFieldStyle(.roundedBorder)
                                    .focused($field, equals: index).frame(width: 104).disabled(busy)
                            }
                        }
                        Button("取消") {
                            field = nil
                            cancelPreview()
                            inputs = recipes[step]
                        }.disabled(busy && previewTask == nil)
                        Button("预览") { execute(step+1, asPreview: true) }.disabled(busy || preview != nil)
                        Button("确认" + titles[step]) { execute(step+1) }
                            .buttonStyle(.borderedProminent).disabled(busy)
                    }.buttonStyle(.bordered)
                }.id(step)
            } else {
                Text(committed.canUndo ? "板坯、贯穿孔与四角圆角已提交。撤销可返回上一步修改参数。" : "工程已重开，可测量或导出 STEP / STL。")
                    .font(.subheadline).foregroundStyle(.secondary)
            }
            if let failure { Text(failure).foregroundStyle(.red).font(.subheadline) }
        }.padding()
    }

    private var currentBody: Int32 {
        if let id = selection.ids.last { return Int32(id.x) }
        let visible = committed.bodies.filter { $0.amount != 0 }
        return visible.first(where: { $0.body == target })?.body ?? visible.last?.body ?? 0
    }

    private func startFace(_ id: PickID) {
        guard free, !busy, !pulling, edit == nil else { return }
        guard let m = committed.mesh?.metrics.first(where: { $0.kind == 0 && $0.body == id.x && $0.element == id.y }),
              m.nx*m.nx + m.ny*m.ny + m.nz*m.nz > 0.99 else { failure = "请选取一个平面"; return }
        target = Int32(id.x)
        draft = Draft(plane: 3, support: id, scene: committed.mesh)
        failure = nil
    }

    private func shortcut(_ squeeze: Bool) {
        guard !busy, !pulling, edit == nil else { return }
        if squeeze && free { palette = true }
        else if let active = draft {
            if !active.paused { draft?.undoStroke() }
        } else { selection.kind = selection.kind == .face ? .edge : .face }
    }

    private var settings: some View {
        Menu {
            Toggle("三维视图仅用 Apple Pencil 点选", isOn: $penOnly)
            Toggle("左手工具布局", isOn: $leftHand)
            if empty && !committed.canRedo && draft?.points.isEmpty != false {
                Button(free ? "使用安装板向导" : "自由建模") {
                    free.toggle(); draft = free ? Draft() : nil; failure = nil
                }
            }
        } label: { Label("输入", systemImage: penOnly ? "pencil.tip.crop.circle.fill" : "pencil.tip.crop.circle") }
        .disabled(pulling || busy || edit != nil || preview != nil)
    }

    private func pullFace(_ command: ModelEdit?, finished: Bool) {
        guard free, !busy, edit == nil else { return }
        if finished {
            dragTask?.cancel()
            dragTask = nil
            dragState = nil
            dragCommand = nil
            pulling = false
            failure = nil
            if let command {
                selection.ids = []
                target = command.body
                edit = command
            } else { Task { await session.discard() } }
            return
        }
        if !pulling { failure = nil }
        pulling = true
        if command?.amount.sign != dragCommand?.amount.sign { dragState = nil }
        dragCommand = command
        guard dragTask == nil else { return }
        // Only one OCCT job at a time. Consume the newest distance, skip intermediate samples.
        dragTask = Task { @MainActor in
            var previous: ModelEdit?
            while !Task.isCancelled && pulling {
                let latest = dragCommand
                if let latest, latest != previous {
                    do {
                        let result = try await session.apply(latest,revision:committed.revision,preview:true)
                        guard !Task.isCancelled, pulling else { return }
                        if let now = dragCommand, now.amount.sign == latest.amount.sign { dragState = result }
                    } catch {
                        if !Task.isCancelled { dragState = nil }
                    }
                }
                previous = latest
                try? await Task.sleep(nanoseconds:32_000_000)
            }
        }
    }

    private func runModel(_ command: ModelEdit, testing: Bool = false) {
        guard !busy else { return }
        busy = true; failure = nil; message = ""
        Task { @MainActor in
            defer { busy = false }
            do {
                let state = try await session.apply(command, revision: committed.revision, preview: testing)
                if testing { preview = state; return }
                committed = state
                if command.op == .extrude || command.op == .revolve { target = state.bodies.last?.body ?? 0 }
                selection.ids = []
                preview = nil; draft = nil; edit = nil
                await checkpoint()
            } catch { failure = error.localizedDescription }
        }
    }

    private func begin(_ op: Operation) {
        failure = nil
        var cmd = ModelEdit(op: op, body: currentBody)
        if let d = draft {
            if d.plane == 3 { cmd.body = Int32(d.support.x); cmd.face = Int32(d.support.y) }
            cmd.plane = d.plane; cmd.profile = d.tool.rawValue; cmd.data = d.data
            if op == .revolve { cmd.amount = 360 }
            camera = Camera()
        } else {
            cmd.amount = op == .rotate ? 45 : 1
            if [.move,.copy,.array].contains(op) { cmd.vector.x = 20 }
            if [.fillet,.chamfer,.shell].contains(op) {
                guard selection.ids.allSatisfy({ $0.x == UInt32(cmd.body) }) else { failure = "请选择同一实体上的元素"; return }
                cmd.data = selection.ids.map { Double($0.y) }.sorted()
            }
            if op.boolean {
                cmd.face = committed.bodies.first { $0.body != cmd.body }?.body ?? 0
                cmd.copies = 0
            }
        }
        edit = cmd
    }

    private var planes: some View {
        Menu("新建草图") {
            if selection.kind == .face, let id = selection.ids.last {
                Button("在所选面上绘制") { startFace(id) }
            }
            ForEach(0..<3, id: \.self) { i in
                Button(["XY 顶面","XZ 前面","YZ 侧面"][i]) {
                    draft = Draft(plane: Int32(i), scene: committed.mesh); failure = nil
                }
            }
        }
    }

    private var tree: some View {
        Menu("对象与历史") {
            Section("当前实体 \(currentBody)") {
                ForEach(committed.bodies) { item in
                    Menu("实体 \(item.body)" + (item.amount == 0 ? " · 隐藏" : "")) {
                        Button("设为当前实体") { selection.ids = []; target = item.body }.disabled(item.amount == 0)
                        Button(item.amount == 0 ? "显示" : "隐藏") { runModel(ModelEdit(op:.visibility,body:item.body)) }
                    }
                }
            }
            Section("特征 · 点按修改") {
                ForEach(committed.items.filter { $0.feature != 0 }) { item in
                    if let op = item.operation {
                        let editable = [Operation.extrude,.join,.cut,.chamfer,.fillet,.width,.height,.diameter,.pushPull].contains(op)
                        Button("\(item.feature)  \(op.label)" + (editable ? "  \(item.amount.formatted()) mm" : "")) {
                            edit = ModelEdit(op:[Operation.width,.height,.diameter].contains(op) ? op : .update, face:item.feature, amount:item.amount)
                        }.disabled(!editable)
                    }
                }
            }
        }
    }

    @ViewBuilder private var tools: some View {
        Button { runModel(ModelEdit(op:.undo)) } label: { Image(systemName:"arrow.uturn.backward") }.disabled(!committed.canUndo)
        Button { runModel(ModelEdit(op:.redo)) } label: { Image(systemName:"arrow.uturn.forward") }.disabled(!committed.canRedo)
        planes
        if !empty { tree }
        if currentBody > 0 {
            if selection.kind == .face, selection.ids.count == 1 {
                Button("面上草图") { if let id = selection.ids.first { startFace(id) } }
                Button("推拉面") {
                    if let id = selection.ids.first {
                        pullFace(ModelEdit(op:.pushPull,body:Int32(id.x),face:Int32(id.y),amount:1),finished:true)
                    }
                }
                Button("抽壳") { begin(.shell) }
            }
            if selection.kind == .edge && !selection.ids.isEmpty {
                Button("圆角") { begin(.fillet) }
                Button("倒角") { begin(.chamfer) }
            }
            Menu("变换 · 实体 \(currentBody)") {
                ForEach([Operation.move,.copy,.rotate,.mirror,.array],id:\.self) { op in
                    Button(op.label) { begin(op) }
                }
            }
            if committed.bodies.count > 1 {
                Menu("布尔") {
                    ForEach([Operation.union,.subtract,.intersect],id:\.self) { op in Button(op.label) { begin(op) } }
                }
            }
        }
    }

    private func askDimensions(_ d: Draft) {
        let defaults: [Double] = d.tool == .circle ? [d.center.x,d.center.y,10] : [0,0,80,50]
        dims = (d.ready ? d.data : defaults).map { String($0) }
        numbers = true
    }
    private func applyDimensions() {
        let a = dims.compactMap { Double($0.replacingOccurrences(of:",", with:".")) }
        guard a.count == dims.count, a.allSatisfy({ $0.isFinite && abs($0) <= 100000 }),
              a.dropFirst(2).allSatisfy({ $0 > 0 }) else { failure = "请输入有效坐标和正尺寸"; return }
        let p = CGPoint(x:a[0],y:a[1])
        let q = a.count == 3 ? CGPoint(x:a[0]+a[2]/2,y:a[1]) : CGPoint(x:a[0]+a[2],y:a[1]+a[3])
        draft?.accept(p,q); failure = nil
    }

    private func sketchWorkspace(_ d: Draft, _ binding: Binding<Draft>) -> some View {
        SketchPad(draft:binding,shortcut:shortcut)
            .overlay(alignment:.top) {
                Text(d.paused ? "建模" : "直线 / 弧 · 自动")
                    .font(.subheadline.bold()).padding(.horizontal,16).padding(.vertical,9)
                    .background(.regularMaterial,in:Capsule()).padding(12).allowsHitTesting(false)
            }
            .overlay(alignment:leftHand ? .topTrailing : .topLeading) {
                VStack(alignment:.leading,spacing:12) {
                    Button { draft?.paused.toggle() } label: {
                        Label(d.paused ? "继续草图" : "退出草图",systemImage:d.paused ? "pencil" : "xmark")
                    }
                    if d.points.isEmpty { planes }
                    if d.ready {
                        Button("拉伸") { begin(.extrude) }.buttonStyle(.borderedProminent).tint(.blue)
                        if currentBody > 0 {
                            Button("贯穿切除") { begin(.through) }
                            Button("定深切除") { begin(.cut) }
                            Button("合并") { begin(.join) }
                        }
                        Button("旋转成型") { begin(.revolve) }
                    }
                    if d.paused {
                        Button("放弃草图",role:.destructive) { draft = nil; failure = nil }
                    }
                }.padding(12)
            }
            .overlay(alignment:leftHand ? .topLeading : .topTrailing) {
                VStack(spacing:12) {
                    Button(["XY","XZ","YZ","面"][Int(d.plane)]) {
                        draft?.rotation = 0; draft?.offset = .zero; draft?.scale = 1
                    }
                    if !d.paused {
                        Toggle("吸附",isOn:Binding(get:{d.snap},set:{draft?.snap = $0})).toggleStyle(.button)
                        if d.ready && d.tool != .chain { Button("尺寸") { askDimensions(d) } }
                        if !d.points.isEmpty { Button("重绘") { draft?.reset() } }
                    }
                }.padding(12)
            }
            .overlay(alignment:leftHand ? .bottomTrailing : .bottomLeading) {
                if !d.paused {
                    Button { draft?.undoStroke() } label: { Image(systemName:"arrow.uturn.backward").frame(width:30,height:32) }
                        .accessibilityLabel("撤销一笔").disabled(d.points.isEmpty).padding(12)
                }
            }
            .overlay(alignment:.bottom) {
                Text(failure ?? (d.paused ? "草图保留在当前画布" : d.ready ? "已闭合 · 可拉伸或切除" :
                    (d.hint.isEmpty ? "Apple Pencil 绘制 · 单指平移 · 双指旋转或缩放" : d.hint)))
                    .font(.footnote).padding(10).background(.thinMaterial,in:Capsule())
                    .padding(.horizontal,80).padding(.bottom,12).allowsHitTesting(false)
            }
            .buttonStyle(.bordered).tint(.white).environment(\.colorScheme,.dark)
    }

    private var modeling: some View {
        VStack(spacing:0) {
        if draft == nil || edit != nil {
        VStack(spacing: 4) {
            if let failure { Text(failure).foregroundStyle(.red).font(.subheadline) }
            if preview != nil { Text("预览中 · 尚未提交").font(.caption.bold()).foregroundStyle(.orange) }
            ScrollView(.horizontal, showsIndicators:false) {
                HStack(spacing:12) {
                    if let active = edit {
                        let binding = Binding(get:{ edit ?? active },set:{ if edit != nil { edit = $0 } })
                        EditFields(cmd:binding, bodies:committed.bodies)
                        Button("取消") { cancelPreview(); edit = nil }
                        Button("预览") { if let edit { runModel(edit,testing:true) } }
                        Button("确认") { if let edit { runModel(edit) } }.buttonStyle(.borderedProminent)
                    } else { tools }
                    if busy { ProgressView() }
                }.buttonStyle(.bordered).padding(.horizontal).frame(height:56)
            }.frame(height:56)
        }.padding(.vertical,6).disabled(busy || pulling)
        }
        }
        .onChange(of:edit) { _ in preview = nil }
        .task(id:edit) {
            guard let active = edit else { return }
            do {
                if active.op != .pushPull { try await Task.sleep(nanoseconds:220_000_000) }
                guard !busy, edit == active, preview == nil else { return }
                let state = try await session.apply(active,revision:committed.revision,preview:true)
                guard !Task.isCancelled, edit == active, !busy else { return }
                failure = nil; preview = state
            } catch {
                if !Task.isCancelled && edit == active && !busy { failure = error.localizedDescription }
            }
        }
        .alert("草图尺寸 · mm",isPresented:$numbers) {
            TextField("X",text:$dims[0])
            TextField("Y",text:$dims[1])
            TextField(dims.count == 3 ? "直径" : "宽度",text:$dims[2])
            if dims.count == 4 { TextField("高度",text:Binding(get:{ dims.last ?? "" },set:{ if dims.count == 4 { dims[3] = $0 } })) }
            Button("确定") { applyDimensions() }
            Button("取消",role:.cancel) {}
        }
        .confirmationDialog("Apple Pencil 快捷操作",isPresented:$palette) {
            if let d = draft {
                if d.ready { Button("拉伸") { begin(.extrude) } }
                if d.ready && (d.tool == .circle || d.tool == .rectangle) { Button("尺寸") { askDimensions(d) } }
                Button("重绘", role:.destructive) { draft?.reset() }
            } else {
                Button("选面") { selection.kind = .face }
                Button("选边") { selection.kind = .edge }
                Button("复位视图") { camera = Camera() }
            }
        }
    }

    private func selectionTools(_ scene: SceneMesh) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Picker("选择类型", selection: $selection.kind) {
                    ForEach(PickKind.allCases, id: \.self) { kind in
                        Text("选" + kind.label).tag(kind)
                    }
                }.pickerStyle(.segmented).frame(width: 192)
                Toggle("多选", isOn: $selection.multiple).toggleStyle(.button)
            }
            if !selection.ids.isEmpty {
                VStack(alignment: .leading, spacing: 8) {
                    HStack {
                        Text("已选 \(selection.ids.count) 个\(selection.kind.label)")
                        Menu("精度 \(digits) 位") {
                            ForEach(2...4, id: \.self) { d in
                                Button("\(d) 位小数") { digits = d }
                            }
                        }
                        Button("清空") { selection.ids.removeAll() }
                    }
                    Text(selection.ids.prefix(4).map { "实体 \($0.x) · \(selection.kind.label) \($0.y)" }
                        .joined(separator: "，") + (selection.ids.count > 4 ? "…" : ""))
                        .foregroundStyle(.secondary)
                    Text(scene.measurement(selection, digits: digits)).monospacedDigit().bold()
                }.font(.subheadline).padding(12).frame(maxWidth: 310, alignment: .leading)
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
            }
        }.padding()
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 14) {
                fileMenu
                settings
                VStack(alignment: .leading) {
                    Text(title).font(.headline).lineLimit(1)
                    Text(shown.dimensions.isEmpty ? "新建工程 · XY 平面" : shown.dimensions)
                        .font(.subheadline).foregroundStyle(.secondary)
                }
                Spacer()
                Text(message.isEmpty ? (dirty ? "未保存" : (file == nil ? "" : "已保存")) : message)
                    .font(.caption).foregroundStyle(.secondary).lineLimit(2)
                if shown.stage > 0 || !shown.bodies.isEmpty {
                    Text("体积 \(shown.volume.formatted(.number.precision(.fractionLength(3)))) mm³")
                        .font(.subheadline).monospacedDigit()
                }
            }.padding()
            Divider()
            ZStack {
                if let active = draft, edit == nil {
                    let binding = Binding(get:{ draft ?? active },set:{ if draft != nil { draft = $0 } })
                    sketchWorkspace(active,binding)
                } else if let mesh = viewportState.mesh {
                    Viewport(mesh: mesh, grid: grid, selection: $selection,
                             camera: $camera, panMode: panMode, pencilOnly: penOnly,
                             onPlane: startFace, onShortcut: shortcut,
                             allowPull: free && !busy && edit == nil, onPull: pullFace,
                             pullPreview:pullResult?.mesh, pullPreviewID:pullResult?.id,
                             onFailure: { failure = $0 })
                        .id(viewportState.id)
                        .overlay(alignment:.bottom) {
                            if free && selection.kind == .face && !selection.multiple && edit == nil && !pulling {
                                Text("用笔拖动平面推拉 · 正视时上拉下切")
                                    .font(.footnote).padding(9).background(.thinMaterial,in:Capsule()).padding(10)
                                    .allowsHitTesting(false)
                            }
                        }
                        .overlay(alignment: leftHand ? .topLeading : .topTrailing) {
                            AxisIndicator(camera: camera).allowsHitTesting(false)
                        }
                        .overlay(alignment: leftHand ? .topTrailing : .topLeading) {
                            if edit == nil { selectionTools(mesh).disabled(pulling) }
                        }
                } else {
                    ZStack {
                        Color(uiColor: .secondarySystemBackground)
                        VStack(spacing: 12) {
                            Image(systemName: "square.dashed").font(.largeTitle).foregroundStyle(.blue)
                            Text(free ? (empty ? "新建草图" : "实体已隐藏") : "从板坯开始").font(.title2.bold())
                            Text(free ? (edit != nil ? "点击预览查看实体" : "从下方选择草图平面或查看对象列表") : "输入长、宽和厚度，然后预览或确认创建。").foregroundStyle(.secondary)
                        }
                    }
                }
            }.frame(maxWidth: .infinity, maxHeight: .infinity)
            Divider()
            if free { modeling } else { parameters }
            if draft == nil || edit != nil {
            Divider()
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 16) {
                    Picker("拖动模式", selection: $panMode) {
                        Text("旋转").tag(false)
                        Text("平移").tag(true)
                    }.pickerStyle(.segmented).frame(width: 150)
                    Button { camera.zoom(0.8) } label: { Image(systemName: "minus.magnifyingglass") }
                        .accessibilityLabel("缩小")
                    Text(camera.scale, format: .percent.precision(.fractionLength(0)))
                        .monospacedDigit().frame(width: 68)
                    Button { camera.zoom(1.25) } label: { Image(systemName: "plus.magnifyingglass") }
                        .accessibilityLabel("放大")
                    Divider().frame(height: 28)
                    Menu("六向视图") {
                        ForEach(Direction.allCases, id: \.self) { direction in
                            Button(direction.rawValue) { camera = direction.camera }
                        }
                    }
                    Toggle("XY 网格 · 10 mm", isOn: $grid).toggleStyle(.button)
                    Button("复位") { camera = Camera() }
                }.buttonStyle(.bordered).padding(.horizontal).frame(height: 68)
            }.frame(height: 68).disabled(pulling)
            }
        }.toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("完成") { field = nil }
            }
        }.task {
            do { projects = try await session.projects(); recoveries = try await session.snapshots() }
            catch { failure = error.localizedDescription }
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
            let process = ProcessInfo.processInfo
            if process.arguments.contains("--show-ink") {
                draft?.append(CGPoint(x:5,y:3),CGPoint(x:54,y:40),via:nil)
                return
            }
            if process.arguments.contains("--show-free") {
                do {
                    committed = try await session.sample(); draft = nil; camera = Camera()
                    if process.arguments.contains("--show-pull"),
                       let top = committed.mesh?.metrics.first(where:{ $0.kind == 0 && $0.nz > 0.99 }) {
                        pullFace(ModelEdit(op:.pushPull,body:Int32(top.body),face:Int32(top.element),amount:8),finished:true)
                    }
                }
                catch { failure = error.localizedDescription }
                return
            }
            if process.arguments.contains("--show-edges") { selection.kind = .edge }
            guard let token = process.environment["RAD3D_RUN_ID"],
                  let run = UUID(uuidString: token) else { return }
            free = false; draft = nil
            if process.arguments.contains("--verify-reopen") {
                let result = FileManager.default.temporaryDirectory.appendingPathComponent("reopen-\(run.uuidString).txt")
                do {
                    guard let sample = projects.first(where: { $0.lastPathComponent == "自由建模验证.rad3d" }) else { throw CocoaError(.fileNoSuchFile) }
                    let model = PlateSession()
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
            }
            catch { report = "FAIL \(error.localizedDescription)" }
            let url = FileManager.default.temporaryDirectory
                .appendingPathComponent("kernel-\(run.uuidString).txt")
            do { try report.write(to: url, atomically: true, encoding: .utf8) }
            catch { failure = error.localizedDescription }
#endif
        }
    }
}
#endif
