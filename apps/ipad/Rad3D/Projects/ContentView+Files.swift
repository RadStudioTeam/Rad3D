// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import UniformTypeIdentifiers
import UIKit

#if !UI_PREVIEW
extension ContentView {
    func performFile(allowPreview: Bool = false, savingOperation: Bool = false,
                             _ work: @escaping @MainActor () async throws -> Void) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        if !allowPreview && (preview != nil || pairPreview != nil || edit != nil) {
            message = FileText.finishEdit.text
            return
        }
        field = nil
        busy = true
        if savingOperation { saving = true }
        fileDiagnostic = nil
        failure = nil
        Task { @MainActor in
            defer {
                busy = false
                if savingOperation {
                    saving = false
                    if !lastSaveFailed { refreshSavedPreview() }
                }
            }
            do { try await work() }
            catch {
                message = ""
                failure = FileIssue.describe(error)
                if case FileIssue.diagnostic(_, let cause) = error {
                    fileDiagnostic = cause.localizedDescription
                } else if !(error is FileIssue) {
                    fileDiagnostic = error.localizedDescription
                }
            }
        }
    }

    func checkpoint(force: Bool = false) async {
        let owner = ProjectCoordinator(session: session, state: committed)
        receiveCheckpoint(await owner.checkpoint(title, force: force))
    }

    func receiveCheckpoint(_ reply: ProjectCoordinator.CheckpointReply) {
        guard reply.owner.matches(session, committed) else { return }
        switch reply.result {
        case .success(let saved):
            recoveries = saved.urls
            recoveryRevision = saved.revision
            recoveryFailed = false
        case .failure:
            recoveryFailed = true
            message = ""
        }
    }

    func retryCheckpoint() {
        guard !saving else { return }
        Task { @MainActor in await checkpoint(force: true) }
    }

    func save(_ filename: String, updating: Bool, independent: Bool = false) {
        performFile(allowPreview: true, savingOperation: true) {
            try await saveCurrent(filename, updating: updating, independent: independent)
        }
    }

    // A successful save changes the core baseline. Never confirm a snapshot
    // from before the write, even when the visible revision did not change.
    func refreshSavedPreview() {
        let active = edit
        let pair = pairMode
        let pull = pulling ? dragCommand : nil
        editor.previews.cancelAll()
        sketchTool = nil
        sketchBaseline = UUID()
        preview = nil
        previewedEdit = nil
        validatedSolid = nil
        pairPreview = nil
        pairBusy = false
        dragState = nil
        if pair { updatePairPreview() }
        else if let active { updateModelPreview(active) }
        else if let pull { pullFace(pull, finished: false) }
    }

    func saveCurrent(_ filename: String, updating: Bool, independent: Bool = false) async throws {
        do {
            let startState = committed
            let source = session
            let sourceID = await source.documentID()
            let startRevision = await source.currentRevision()
            guard source === session, startState.id == committed.id else { throw CancellationError() }
            message = FileText.saving.text
            let url: URL
            let fork = independent || recoveringProject
            if fork {
                guard !strokeDrainerRunning, pendingStroke == nil else { throw CancellationError() }
                url = try await source.saveAs(filename, sourceID: sourceID, revision: startState.revision)
            } else if updating, let file, let diskRevision {
                url = try await session.save(to: file, diskRevision: diskRevision)
            } else {
                url = try await session.save(filename, diskRevision: nil)
            }
            let latestRevision = await source.currentRevision()
            guard source === session, startState.id == committed.id else { throw CancellationError() }
            if fork {
                recoveringProject = false
                recoveryRevision = nil
                resetTransientEditingState()
            }
            // Update disk association only after the atomic write succeeded.
            // `savedBaseline` records exactly what was written so later commits
            // (if any happened concurrently) still show as unsaved.
            file = url
            savedBaseline = startState
            diskRevision = startState.revision
            recoveryFailed = false
            lastSaveFailed = false
            let unchangedDuringSave = latestRevision == startState.revision &&
                startRevision == startState.revision && committed.revision == startState.revision
            message = unchangedDuringSave ? "" : FileText.changed.text
            if !projects.contains(where: { sameFilePath($0, url) }) { projects.insert(url, at: 0) }
        } catch {
            lastSaveFailed = true
            throw error
        }
    }

    func loadProject(_ url: URL?, enterWorkspace: Bool = true) async throws {
        if strokeDrainerRunning {
            pendingStroke = nil
            let deadline = Date().addingTimeInterval(3)
            while strokeDrainerRunning && Date() < deadline {
                try await Task.sleep(nanoseconds: 20_000_000)
            }
        }
        guard !strokeDrainerRunning else { throw FileIssue.message(.busy) }
        let owner = ProjectCoordinator(session: session, state: committed)
        let opened = try await owner.prepare(url)
        try Task.checkCancellation()
        try owner.validate(session, committed)
        editor.install(opened.session, state: opened.state)
        adoptProject(opened.state, values: opened.values, url: url, enterWorkspace: enterWorkspace)
    }

    func adoptProject(_ state: PlateState, values: [[String]], url: URL?, enterWorkspace: Bool = true) {
        lastSystemProject = nil
        resetTransientEditingState()
        draft = nil
        lastStableDraft = nil
        target = 0
        free = true
        // New projects open in the blank 3D world (grid/axes), not in an
        // implicit XY sketch. Start a sketch from the left Sketch menu.
        let recovering = url.map(ProjectStorage.isCheckpoint) ?? false
        recoveringProject = recovering
        file = recovering ? nil : url
        diskRevision = file == nil ? nil : state.revision
        savedBaseline = file == nil ? nil : state
        recoveryRevision = recovering ? state.revision : nil
        recoveryFailed = false
        lastSaveFailed = false
        recipes = values
        inputs = state.stage < 3 ? values[state.stage] : []
        camera = Camera()
        showLibrary = false
        showConstraintList = false
        cancelSketchPlaneEntry()
        // A saved project that contains only sketches should still expose its
        // closed profiles for selection in the 3D world.
        regionSketchID = (url != nil && state.bodies.isEmpty)
            ? state.sketches.last(where: { $0.visible })?.id : nil
        hasEnteredWorkspace = true
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if enterWorkspace && !ProcessInfo.processInfo.arguments.contains("--show-home") {
            showHome = false
        }
#else
        if enterWorkspace { showHome = false }
#endif
        failure = nil
        message = ""
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        publishDocumentHostState()
#endif
    }

    func switchProject(_ url: URL?) {
        performFile(allowPreview: true) { try await loadProject(url) }
    }

    var hasActiveFileEdit: Bool {
        pulling || strokeDrainerRunning || hasUnpersistedDraft || edit != nil || preview != nil ||
        pairMode || pairPreview != nil || profileEdit != nil || pendingDimension != nil ||
        movingSketch != nil || shapeField != nil || numericShapePrompt || modelNumber != nil
    }

    var fileDialogPresented: Bool {
        showProjects || showOpenSourceLicenses || showingFileDiagnostic || naming || discardWarning ||
        importingFile || exporting != nil || stepImportNotice || projectRenamePrompt ||
        projectTrashPrompt || renamePrompt
    }

    /// At most one system request can wait for startup or a running operation.
    func receiveDocument(_ source: URL, picker: ImportMode? = nil) {
        if queuedDocument == source || openingSource == source { return }
        guard queuedDocument == nil, openingSource == nil, pendingTransition == nil else {
            message = FileText.busy.text
            return
        }
        if picker == nil && (!startupReady || busy || saving) {
            queuedDocument = source
            return
        }
        guard !busy, !saving, !fileDialogPresented else {
            message = FileText.busy.text
            return
        }
        guard !hasActiveFileEdit else {
            message = FileText.finishEdit.text
            return
        }
        let owner = ProjectCoordinator(session: session, state: committed)
        openingSource = source
        performFile {
            defer { if incoming == nil { openingSource = nil } }
            message = FileText.opening.text
            let staged: StagedDocument
            do {
                staged = try await Task.detached(priority: .userInitiated) {
                    try StagedDocument.read(source, expected: picker)
                }.value
            } catch {
                if isUserCancelledError(error) { message = ""; return }
                if error is FileIssue || (error as? CocoaError)?.code == .fileWriteOutOfSpace { throw error }
                throw FileIssue.diagnostic(.unreadable, error)
            }
            defer { if incoming == nil { staged.removeCopy() } }
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            try owner.validate(session, committed)
            // A second system delivery can arrive after the first import
            // completed. Compare the two private files, never a provider URL.
            if picker == nil, staged.mode == .project, hasEnteredWorkspace, !dirty,
               let last = lastSystemProject, last.state == committed.id,
               last.url.standardizedFileURL == source.standardizedFileURL, let local = file {
                let incomingCopy = staged.url
                let identical = await Task.detached(priority: .userInitiated) {
                    FileManager.default.contentsEqual(atPath: local.path, andPath: incomingCopy.path)
                }.value
                guard committed.id == last.state, file == local, !hasActiveFileEdit else {
                    throw CancellationError()
                }
                if identical && !dirty {
                    resumeWorkspaceFromHome()
                    message = FileText.opened.format(local.lastPathComponent)
                    return
                }
            }
            if picker == .step {
                try await appendStep(staged.url)
                return
            }
            let prepared = try await owner.prepare(staged, systemSource: picker == nil ? source : nil)
            try Task.checkCancellation()
            try owner.validate(session, committed)
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            if dirty {
                incoming = prepared
                name = title
                message = ""
                discardWarning = true
            } else {
                try await installDocument(prepared)
            }
        }
    }

    func drainDocument() {
        guard startupReady, !busy, !saving, let source = queuedDocument else { return }
        queuedDocument = nil
        receiveDocument(source)
    }

    func cancelIncoming() {
        incoming?.document.removeCopy()
        incoming = nil
        openingSource = nil
    }

    func continueIncoming(saveFirst: Bool) {
        guard let prepared = incoming else { return }
        incoming = nil
        performFile(savingOperation: saveFirst) {
            defer {
                prepared.document.removeCopy()
                openingSource = nil
            }
            guard !hasActiveFileEdit else { throw FileIssue.message(.finishEdit) }
            try prepared.owner.validate(session, committed)
            if saveFirst {
                try await saveCurrent(file == nil ? name : title, updating: file != nil)
                guard !dirty else { throw FileIssue.message(.changed) }
            }
            try await installDocument(prepared)
        }
    }

    func installDocument(_ prepared: PreparedOpen) async throws {
        // A successful move transfers ownership to the library. If the workspace
        // changed during publication, retain the imported file but do not adopt it.
        try Task.checkCancellation()
        try prepared.owner.validate(session, committed)
        let local = try await prepared.publish()
        try prepared.owner.validate(session, committed)
        editor.install(prepared.opened.session, state: prepared.opened.state)
        adoptProject(prepared.opened.state, values: prepared.opened.values, url: local)
        if let local {
            if let source = prepared.systemSource { lastSystemProject = (source, committed.id) }
            projects.insert(local, at: 0)
            message = FileText.opened.format(local.lastPathComponent)
        } else {
            target = committed.bodies.last?.body ?? 0
            message = FileText.stepOpened.text
            await checkpoint(force: true)
        }
    }

    func appendStep(_ url: URL) async throws {
        let before = committed.bodies.count
        let state: PlateState
        do { state = try await editor.appendStep(url) }
        catch { throw FileIssue.diagnostic(.invalidData, error) }
        lastSystemProject = nil
        resetTransientEditingState()
        draft = nil
        lastStableDraft = nil
        target = state.bodies.last?.body ?? 0
        free = true
        showLibrary = false
        showConstraintList = false
        hasEnteredWorkspace = true
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        if !ProcessInfo.processInfo.arguments.contains("--show-home") {
            showHome = false
        }
#else
        showHome = false
#endif
        failure = nil
        message = FileText.added.format(max(0, state.bodies.count - before), state.bodies.count)
        await checkpoint(force: true)
    }

    func refreshProjectLists() async throws {
        projects = try await session.projects()
        projectFolders = try await session.folders()
        recoveries = try await session.snapshots()
        trashedProjects = try await session.trashedProjects()
    }

    var activeHomeDraft: HomeActiveDraft? {
        guard hasEnteredWorkspace, file == nil, !empty else { return nil }
        return HomeActiveDraft(
            title: AppText.text("Untitled project"),
            modified: Date(),
            mesh: committed.mesh,
            sketches: committed.sketches
        )
    }

    func openHome() {
        showHome = true
#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
        publishDocumentHostState()
#endif
        Task { @MainActor in
            try? await refreshProjectLists()
        }
    }

    func newProjectFromHome() {
        if !hasEnteredWorkspace || (file == nil && empty && !dirty) {
            hasEnteredWorkspace = true
            showHome = false
        } else {
            requestSwitch(nil)
        }
    }

    func openProjectFromHome(_ url: URL) {
        if hasEnteredWorkspace && sameFilePath(file, url) {
            showHome = false
        } else {
            requestSwitch(url)
        }
    }

    func resumeWorkspaceFromHome() {
        hasEnteredWorkspace = true
        showHome = false
    }

    func createFolderFromHome(_ raw: String) {
        performFile {
            _ = try await session.createFolder(named: raw)
            try await refreshProjectLists()
        }
    }

    func copyProject(_ url: URL) {
        performFile {
            let copy = try await session.copyProject(url)
            try await refreshProjectLists()
            message = FileText.copied.format(copy.lastPathComponent)
        }
    }

    func beginRenameProject(_ url: URL) {
        projectRenameTarget = url
        projectRenameText = url.deletingPathExtension().lastPathComponent
        projectRenamePrompt = true
    }

    func commitProjectRename() {
        guard let target = projectRenameTarget else { projectRenamePrompt = false; return }
        let newName = projectRenameText
        projectRenamePrompt = false
        projectRenameTarget = nil
        performFile {
            let wasCurrent = sameFilePath(file, target)
            let renamed = try await session.renameProject(target, to: newName)
            if wasCurrent { file = renamed }
            try await refreshProjectLists()
            message = FileText.renamed.format(renamed.lastPathComponent)
        }
    }

    var trashNeedsDiscard: Bool {
        projectTrashTargets.contains { sameFilePath(file, $0) } &&
            (dirty || hasActiveFileEdit || pendingStroke != nil)
    }

    var trashConfirmation: String {
        let names = projectTrashTargets.prefix(3).map(\.lastPathComponent).joined(separator: "\n")
        let suffix = projectTrashTargets.count > 3 ? "\n…" : ""
        let warning = trashNeedsDiscard ? "\n" + FileText.discardNote.text : ""
        return "\(FileText.moveTrash.text) (\(projectTrashTargets.count))\n\(names)\(suffix)\n\(FileText.trashNote.text)\(warning)"
    }

    func beginTrashProjects(_ urls: [URL]) {
        guard !urls.isEmpty, !projectTrashPrompt, !busy, !saving, !strokeDrainerRunning else { return }
        projectTrashTargets = urls
        projectTrashPrompt = true
    }

    func commitTrashProject(discardCurrent: Bool) {
        let targets = projectTrashTargets
        let needsDiscard = trashNeedsDiscard
        projectTrashPrompt = false
        projectTrashTargets = []
        guard !targets.isEmpty, !strokeDrainerRunning else { return }
        guard !needsDiscard || discardCurrent else {
            failure = FileText.trashDirty.text
            return
        }
        performFile(allowPreview: needsDiscard) {
            try await applyProjectBatch(targets, restoring: false)
        }
    }

    func restoreProject(_ url: URL) { restoreProjects([url]) }

    func restoreProjects(_ urls: [URL]) {
        performFile { try await applyProjectBatch(urls, restoring: true) }
    }

    // Hold one performFile lock across the batch, including the list refresh.
    func applyProjectBatch(_ urls: [URL], restoring: Bool) async throws {
        var errors: [String] = []
        var closedCurrent = false
        for url in urls {
            do {
                if restoring {
                    let restored = try await session.restoreProject(url)
                    message = FileText.restored.format(restored.lastPathComponent)
                } else {
                    _ = try await session.moveProjectToTrash(url)
                    if sameFilePath(file, url) {
                        try await loadProject(nil, enterWorkspace: false)
                        closedCurrent = true
                    }
                }
            } catch {
                errors.append(url.lastPathComponent + " · " + FileIssue.describe(error))
            }
        }
        try await refreshProjectLists()
        if !restoring { message = closedCurrent ? FileText.trashedCurrent.text : FileText.trashed.text }
        if !errors.isEmpty {
            message = ""
            failure = errors.joined(separator: "\n")
        }
    }

    func requestSwitch(_ url: URL?) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        if strokeDrainerRunning {
            message = FileText.strokeBusy.text
            return
        }
        if dirty || edit != nil || preview != nil || pairMode || pendingStroke != nil {
            destination = url
            pendingTransition = .open(url)
            discardWarning = true
        } else {
            switchProject(url)
        }
    }

    func closeProjectsAnd(_ action: PendingFileAction) {
        if showProjects {
            pendingFileAction = action
            showProjects = false
        } else {
            executePendingFileAction(action)
        }
    }

    /// Called by `.sheet(onDismiss:)`, i.e. after dismissal has completed, so no
    /// blind sleep is needed and pickers/alerts cannot be covered by the sheet.
    func drainPendingFileAction() {
        guard let action = pendingFileAction else { return }
        pendingFileAction = nil
        executePendingFileAction(action)
    }

    func executePendingFileAction(_ action: PendingFileAction) {
        switch action {
        case .exportProject: exportProjectToFiles()
        case .importProject: importMode = .project; importingFile = true
        case .importSTEP: stepImportNotice = true
        case .newProject: requestSwitch(nil)
        case .openProject(let url): requestSwitch(url)
        case .renameProject(let url): beginRenameProject(url)
        case .trashProject(let url): beginTrashProjects([url])
        }
    }

    func projectModified(_ url: URL) -> String {
        let values = try? url.resourceValues(forKeys: [.contentModificationDateKey, .fileSizeKey])
        let date = values?.contentModificationDate?.formatted(.dateTime.month().day().hour().minute()) ?? "—"
        if let bytes = values?.fileSize {
            return date + " · " + ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file)
        }
        return date
    }

    var projectBrowser: some View {
        NavigationStack {
            List {
                if let file {
                    Section(FileText.currentProject.text) {
                        VStack(alignment: .leading, spacing: 3) {
                            Text(file.deletingPathExtension().lastPathComponent).font(.headline)
                            Text(projectModified(file)).font(.caption).foregroundStyle(.secondary)
                        }
                    }
                }
                if let failure { Text(failure).foregroundStyle(.red) }
                Section(FileText.savedProjects.text) {
                    if projects.isEmpty {
                        Text(FileText.noProjects.text).foregroundStyle(.secondary)
                    }
                    ForEach(projects, id: \.self) { url in
                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.headline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                if sameFilePath(file, url) {
                                    Text(FileText.current.text).font(.caption).foregroundStyle(.secondary)
                                }
                                Button(FileText.open.text) { closeProjectsAnd(.openProject(url)) }
                                    .buttonStyle(.borderedProminent)
                                Menu(FileText.more.text) {
                                    Button(FileText.duplicate.text) { copyProject(url) }.disabled(busy || saving)
                                    Button(FileText.renameMenu.text) { closeProjectsAnd(.renameProject(url)) }
                                    Button(FileText.moveTrash.text, role: .destructive) { closeProjectsAnd(.trashProject(url)) }
                                }
                            }
                        }
                    }
                }
                if !recoveries.isEmpty {
                    Section(FileText.recovery.text) {
                        ForEach(recoveries, id: \.self) { url in
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.subheadline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button(FileText.recover.text) { closeProjectsAnd(.openProject(url)) }
                            }
                        }
                    }
                }
                if !trashedProjects.isEmpty {
                    Section {
                        ForEach(trashedProjects, id: \.self) { url in
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(url.deletingPathExtension().lastPathComponent).font(.subheadline)
                                    Text(projectModified(url)).font(.caption).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button(FileText.restore.text) { restoreProject(url) }
                                Menu(FileText.more.text) {
                                    Button(FileText.deleteMenu.text, role: .destructive) {
                                        projectDeleteTarget = url
                                        projectDeletePrompt = true
                                    }
                                }
                            }
                        }
                    } header: {
                        HStack {
                            Text(FileText.trash.text)
                            Spacer()
                            Button(FileText.emptyMenu.text, role: .destructive) { projectEmptyTrashPrompt = true }
                                .font(.caption)
                        }
                    }
                }
                Section(FileText.more.text) {
                    Button(FileText.importProject.text) {
                        closeProjectsAnd(.importProject)
                    }
                    Button(FileText.saveFiles.text) {
                        closeProjectsAnd(.exportProject)
                    }.disabled(empty || busy || saving)
                }
            }
            .navigationTitle(FileText.manage.text)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(FileText.close.text) { showProjects = false }
                }
                ToolbarItem(placement: .primaryAction) {
                    Button(FileText.newProject.text) { closeProjectsAnd(.newProject) }
                }
            }
            .disabled(busy || saving)
            .overlay { if busy || saving { ProgressView() } }
            .task {
                do { try await refreshProjectLists() }
                catch { failure = FileIssue.describe(error) }
            }
            .confirmationDialog(FileText.deleteTitle.text, isPresented: $projectDeletePrompt,
                                presenting: projectDeleteTarget) { url in
                Button(FileText.deleteItem.text, role: .destructive) {
                    projectDeleteTarget = nil
                    performFile {
                        try await session.permanentlyDeleteTrash(url)
                        try await refreshProjectLists()
                        message = FileText.deleted.format(url.lastPathComponent)
                    }
                }
                Button(FileText.cancel.text, role: .cancel) { projectDeleteTarget = nil }
            } message: { url in
                Text(FileText.deleteNote.format(url.deletingPathExtension().lastPathComponent))
            }
            .confirmationDialog(FileText.emptyTitle.text, isPresented: $projectEmptyTrashPrompt) {
                Button(FileText.emptyTrash.text, role: .destructive) {
                    performFile {
                        try await session.emptyTrash()
                        try await refreshProjectLists()
                        message = FileText.emptied.text
                    }
                }
                Button(FileText.cancel.text, role: .cancel) {}
            } message: {
                Text(FileText.emptyNote.text)
            }
        }
    }

    func prepareFileExport(message preparing: String,
                                   make: @escaping @MainActor () async throws -> URL) {
        guard !busy, !saving else {
            message = FileText.busy.text
            return
        }
        field = nil
        busy = true
        failure = nil
        message = preparing
        Task { @MainActor in
            do {
                let url = try await make()
                // Present on the root view only after `busy` has been released.
                busy = false
                exporting = ExportItem(url: url)
                message = FileText.chooseDestination.text
            } catch {
                busy = false
                message = ""
                if (error as NSError).domain == "com.rad3d.core" {
                    failure = localizedCoreMessage(error)
                } else {
                    failure = FileIssue.describe(error)
                }
            }
        }
    }

    func exportProjectToFiles() {
        guard edit == nil, preview == nil, pairPreview == nil else {
            message = FileText.finishEdit.text
            return
        }
        prepareFileExport(message: FileText.prepareCopy.text) {
            try await session.exportProjectCopy(named: title)
        }
    }

    func exportModelToFiles(format: String) {
        prepareFileExport(message: FileText.preparing.format(format.uppercased())) {
            try await session.export(title, format: format)
        }
    }

    func cleanupTemporaryExport(_ sourceURL: URL) {
        let fm = FileManager.default
        let tempRoot = fm.temporaryDirectory.standardizedFileURL.resolvingSymlinksInPath().path
        let folder = sourceURL.deletingLastPathComponent()
        let folderPath = folder.standardizedFileURL.resolvingSymlinksInPath().path
        guard folderPath != tempRoot,
              folder.deletingLastPathComponent().standardizedFileURL.resolvingSymlinksInPath().path == tempRoot else { return }
        try? fm.removeItem(at: folder)
    }

    func verifyExportedDestination(_ url: URL, ext: String) async -> Bool {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isDirectoryKey, .fileSizeKey]),
              values.isDirectory == false, (values.fileSize ?? 0) > 0,
              let data = try? Data(contentsOf: url, options: [.mappedIfSafe]), !data.isEmpty else { return false }
        do {
            if ext == "rad3d" {
                _ = try Rad3DCoreBridge().openProject(url.path)
                return true
            }
            if ext == "step" {
                let state = try await DocumentSession().importStep(from: url)
                return !state.bodies.isEmpty && state.volume > 0
            }
            if ext == "stl" {
                let state = try await DocumentSession().importSTL(from: url)
                return !state.bodies.isEmpty
            }
            return false
        } catch {
            return false
        }
    }

    func finishExportToFiles(item: ExportItem, result: Result<[URL], Error>) async {
        let ext = item.url.pathExtension.lowercased()
        switch result {
        case .success(let urls):
            guard !urls.isEmpty else {
                cleanupTemporaryExport(item.url)
                message = ""
                return
            }
            var verified = false
            for url in urls {
                if await verifyExportedDestination(url, ext: ext) {
                    verified = true
                    break
                }
            }
            cleanupTemporaryExport(item.url)
            if verified {
                failure = nil
                // Export writes a standalone copy; live file association and
                // unsaved state against the app-local file are unchanged.
                message = ext == "rad3d" ? FileText.savedFiles.text : FileText.exported.text
            } else {
                message = ""
                failure = FileText.unverified.text
            }
        case .failure(let error):
            cleanupTemporaryExport(item.url)
            message = ""
            if !isUserCancelledError(error) {
                failure = FileIssue.describe(error)
            }
        }
    }

    func fileImporterResult(_ result: Result<[URL], Error>) {
        switch result {
        case .success(let urls):
            importingFile = false
            if let url = urls.first { receiveDocument(url, picker: importMode) }
        case .failure(let error):
            if !isUserCancelledError(error) { failure = FileIssue.describe(error) }
        }
    }

    var fileMenu: some View {
        Menu {
            if fileDiagnostic != nil, failure != nil {
                Button(FileText.details.text) { showingFileDiagnostic = true }
            }
            Button(FileText.newProject.text) { requestSwitch(nil) }.disabled(busy || saving)
            if !recoveries.isEmpty {
                Menu(FileText.recoveryMenu.text) {
                    ForEach(recoveries, id: \.self) { url in
                        Button(url.deletingPathExtension().lastPathComponent) { requestSwitch(url) }
                    }
                }.disabled(busy || saving)
            }
            Button(FileText.manageMenu.text) { showProjects = true }.disabled(busy || saving)
            if !trashedProjects.isEmpty {
                Menu(FileText.trash.text) {
                    ForEach(trashedProjects, id: \.self) { url in
                        Button(FileText.restoreName.format(url.deletingPathExtension().lastPathComponent)) {
                            restoreProject(url)
                        }
                    }
                }.disabled(busy || saving)
            }
            Divider()
            Button(FileText.save.text) {
                if file == nil { savingIndependentCopy = false; name = title; naming = true }
                else { save(title, updating: true) }
            }.disabled(busy || saving || empty || (file != nil && !dirty))
            Button(FileText.saveAs.text) { savingIndependentCopy = true; name = FileText.copyName.format(title); naming = true }.disabled(busy || saving || empty)
            if recoveryFailed {
                Button(FileText.retry.text) { retryCheckpoint() }.disabled(saving)
            }
            Button(FileText.saveFiles.text) { exportProjectToFiles() }.disabled(busy || saving || empty)
            Button(FileText.importProject.text) { importMode = .project; importingFile = true }.disabled(busy || saving)
            Button(FileText.importStep.text) { stepImportNotice = true }.disabled(busy || saving)
            Divider()
            ForEach(["step","stl"], id: \.self) { format in
                Button(format == "step" ? FileText.exportStep.text : FileText.exportSTL.text) {
                    exportModelToFiles(format: format)
                }.disabled(busy || saving || empty || !hasBody)
            }
        } label: {
            Image(systemName: "folder")
                .font(.system(size: 16, weight: .medium))
                .foregroundStyle(Color(uiColor: SketchStyle.Chrome.railIdleForeground))
                .frame(width: 34, height: 34)
                .contentShape(Rectangle())
        }
        .accessibilityLabel(FileText.menu.text)
        .accessibilityIdentifier("file.menu")
        .disabled(pulling || busy || saving || preview != nil || edit != nil)
    }

    var shown: PlateState { preview ?? pairPreview ?? committed }

    func isInlineDistanceOp(_ op: Operation) -> Bool {
        [.extrude, .cut, .join, .pushPull, .through].contains(op)
    }

    func syncSelectionToEdit(_ sel: Selection) {
        guard let cmd = edit, !busy, !saving, !pointMove else { return }
        guard !(cmd.op == .align && cmd.data.isEmpty) else { return }
        var updated = cmd
        if (cmd.op == .fillet || cmd.op == .chamfer) && sel.kind == .edge {
            let sameBody = sel.ids.filter { $0.x == UInt32(cmd.body) }
            guard sameBody.count == sel.ids.count else {
                failure = AppText.text("Fillets and chamfers can select edges from only one body")
                return
            }
            updated.data = sameBody.map { Double($0.y) }.sorted()
        } else if (cmd.op == .shell || cmd.op == .offsetFaces) && sel.kind == .face {
            let sameBody = sel.ids.filter { $0.x == UInt32(cmd.body) }
            guard !sameBody.isEmpty, sameBody.count == sel.ids.count else { return }
            updated.data = sameBody.map { Double($0.y) }.sorted()
            if cmd.op == .offsetFaces { updated.face = Int32(sameBody[0].y) }
        } else if cmd.op == .rotateEdge {
            if !RotationTool.selectAxis(sel, for: &updated) {
                updated.data = []
                resetModelPreviewState(clearPair: false)
            }
        } else {
            return
        }
        edit = updated
    }

    /// A preview command that is safe to run. Moving a zero vector and an
    /// unanchored align cannot preview; a zero inline distance is also invalid.
    func previewable(_ command: ModelEdit?) -> ModelEdit? {
        guard let command, !busy, !saving, ExtrusionTool.validExtent(command), RotationTool.valid(command),
              command.repairInput == nil || command.repairChoice != nil,
              !(command.op == .align && command.data.isEmpty),
              !(command.op == .move && command.vector == .zero) else { return nil }
        if isInlineDistanceOp(command.op), command.op != .through, command.amount == 0 { return nil }
        if (command.op == .fillet || command.op == .chamfer), command.amount <= 0 { return nil }
        return command
    }

    /// True when two commands describe the same operation target. Only the
    /// live drag parameters (distance, vector, factors, tilt) may differ: a
    /// Pencil drag must keep refining one target, while changing the operation
    /// or its picked geometry must never keep an old target's preview visible.
    func samePreviewTarget(_ a: ModelEdit, _ b: ModelEdit) -> Bool {
        let sameOp = a.op == b.op ||
            ((a.op == .fillet || a.op == .chamfer) && (b.op == .fillet || b.op == .chamfer))
        return sameOp && a.repairChoice == b.repairChoice && a.body == b.body && a.face == b.face && a.plane == b.plane &&
            a.profile == b.profile && a.axis == b.axis && a.copies == b.copies &&
            a.sketchId == b.sketchId && a.contour == b.contour &&
            a.sketchIdB == b.sketchIdB && a.profileA == b.profileA && a.profileB == b.profileB &&
            a.data == b.data && a.tilted == b.tilted && a.independent == b.independent
    }

#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST
    /// Exposes the post-open workspace state to the simulator document-host
    /// test without adding any release-build test hooks.
    func publishDocumentHostState() {
        guard ProcessInfo.processInfo.arguments.contains("--verify-document-host"),
              let run = ProcessInfo.processInfo.environment["RAD3D_RUN_ID"], !run.isEmpty else { return }
        let state = [
            "home=\(showHome ? 1 : 0)",
            "title=\(title)",
            "file=\(file?.lastPathComponent ?? "")",
            "bodies=\(committed.bodies.count)",
            "canUndo=\(committed.canUndo ? 1 : 0)",
            "canRedo=\(committed.canRedo ? 1 : 0)",
        ].joined(separator: "\n") + "\n"
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("document-host-\(run).txt")
        try? state.write(to: url, atomically: true, encoding: .utf8)
    }
#endif

}
#endif
