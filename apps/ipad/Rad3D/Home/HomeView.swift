// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI
import UIKit
import simd

#if !UI_PREVIEW

// MARK: - Home Navigation & Models

private let homeSelectionFill = Color(red: 0.05, green: 0.33, blue: 0.78)

enum HomeSection: Hashable, Identifiable {
    case recent
    case allProjects
    case recoveries
    case trash
    case folder(URL)

    var id: String {
        switch self {
        case .recent: return "recent"
        case .allProjects: return "all"
        case .recoveries: return "recoveries"
        case .trash: return "trash"
        case .folder(let url): return "folder:\(url.path)"
        }
    }

    var title: String {
        switch self {
        case .recent: return AppText.text("Recent")
        case .allProjects: return AppText.text("All projects")
        case .recoveries: return AppText.text("Recoveries")
        case .trash: return AppText.text("Trash")
        case .folder(let url): return url.lastPathComponent
        }
    }

    var systemImage: String {
        switch self {
        case .recent: return "clock"
        case .allProjects: return "square.grid.2x2"
        case .recoveries: return "clock.arrow.circlepath"
        case .trash: return "trash"
        case .folder: return "folder"
        }
    }
}

enum HomeSortOrder: String, CaseIterable, Identifiable {
    case modifiedNewest
    case nameAscending
    case sizeDescending

    var id: String { rawValue }

    var title: String {
        switch self {
        case .modifiedNewest: return AppText.text("Last modified")
        case .nameAscending: return AppText.text("Name")
        case .sizeDescending: return AppText.text("File size")
        }
    }
}

struct HomeFeatureHighlight: Identifiable {
    enum ArtworkKind {
        case release2026
        case solidModeling
        case pencilSketch
        case stepInterop
    }

    let id: String
    let title: String
    let subtitle: String
    let details: String
    let artwork: ArtworkKind

    static let all: [HomeFeatureHighlight] = [
        HomeFeatureHighlight(
            id: "release-2026",
            title: AppText.text("Coming in 2026"),
            subtitle: AppText.text("A new-generation cross-platform 3D CAD engine"),
            details: AppText.text("Built on a native B-Rep solid kernel and shared interaction engine, Rad3D brings smooth sketch constraints, direct push-pull solid modeling, and precise dimension editing to iPad."),
            artwork: .release2026
        ),
        HomeFeatureHighlight(
            id: "solid-modeling",
            title: AppText.text("3D solid modeling"),
            subtitle: AppText.text("Extrude, revolve, sweep, loft, and edit features"),
            details: AppText.text("Select profiles and faces in the 3D viewport for live push-pull previews, with fillets, chamfers, shelling, Boolean operations, and non-destructive history undo."),
            artwork: .solidModeling
        ),
        HomeFeatureHighlight(
            id: "pencil-sketch",
            title: AppText.text("Apple Pencil sketching"),
            subtitle: AppText.text("Stroke recognition, geometric constraints, and a floating calculator"),
            details: AppText.text("Pencil draws and selects while your fingers navigate the view. Automatic snapping, a geometric constraint solver, and an in-canvas floating calculator sit right beside dimensions."),
            artwork: .pencilSketch
        ),
        HomeFeatureHighlight(
            id: "step-interop",
            title: AppText.text("STEP / STL interchange"),
            subtitle: AppText.text("Standard project format import and export across platforms"),
            details: AppText.text("Open and save .rad3d projects, import and export standard STEP solids, and export STL meshes for 3D printing and desktop CAD workflows."),
            artwork: .stepInterop
        )
    ]
}

struct HomeActiveDraft {
    let title: String
    let modified: Date
    let mesh: SceneMesh?
    let sketches: [SketchSnapshot]
}

// MARK: - Lightweight Isometric Thumbnail Renderer

final class HomeThumbnailCache {
    static let shared = HomeThumbnailCache()

    private let cache = NSCache<NSString, UIImage>()
    private let queue = DispatchQueue(label: "org.rad3d.home.thumbnails", qos: .utility)

    private init() {
        cache.countLimit = 80
    }

    private func cacheKey(for url: URL, modified: Date?) -> NSString {
        let stamp = modified?.timeIntervalSince1970 ?? 0
        return "\(url.standardizedFileURL.path)#\(Int64(stamp * 1000))" as NSString
    }

    func cachedImage(for url: URL, modified: Date?) -> UIImage? {
        cache.object(forKey: cacheKey(for: url, modified: modified))
    }

    func renderThumbnail(for url: URL, modified: Date?, size: CGSize, completion: @escaping (UIImage?) -> Void) {
        let key = cacheKey(for: url, modified: modified)
        if let hit = cache.object(forKey: key) {
            completion(hit)
            return
        }
        queue.async { [weak self] in
            guard let self else { return }
            let image = Self.buildThumbnail(from: url, size: size)
            if let image {
                self.cache.setObject(image, forKey: key)
            }
            DispatchQueue.main.async {
                completion(image)
            }
        }
    }

    static func renderFromState(mesh: SceneMesh?, sketches: [SketchSnapshot], size: CGSize) -> UIImage? {
        if let mesh, let img = renderMeshThumbnail(buffers: mesh.buffers, size: size) {
            return img
        }
        if !sketches.isEmpty {
            return renderSketchThumbnail(sketches: sketches, size: size)
        }
        return nil
    }

    private static func buildThumbnail(from url: URL, size: CGSize) -> UIImage? {
        guard let opened = try? Rad3DCoreBridge().openProject(url.path) else { return nil }
        if opened.bodyCount() > 0, let buffers = try? opened.scene(),
           let img = renderMeshThumbnail(buffers: buffers, size: size) {
            return img
        }
        if let json = try? opened.sketchesJSON(),
           let data = json.data(using: .utf8),
           let sketches = try? JSONDecoder().decode([SketchSnapshot].self, from: data),
           !sketches.isEmpty {
            return renderSketchThumbnail(sketches: sketches, size: size)
        }
        return nil
    }

    private static func renderMeshThumbnail(buffers: [String: Data], size: CGSize) -> UIImage? {
        guard let vertexData = buffers["vertices"], vertexData.count >= 36 else { return nil }
        let floats = vertexData.withUnsafeBytes { Array($0.bindMemory(to: Float.self)) }
        let triCount = floats.count / 9
        guard triCount > 0 else { return nil }

        // Isometric-like 3/4 front-top camera matching clean CAD product thumbnails.
        let yaw: Float = -0.62
        let pitch: Float = 0.52
        let cy = cos(yaw), sy = sin(yaw)
        let cp = cos(pitch), sp = sin(pitch)

        func project3D(_ x: Float, _ y: Float, _ z: Float) -> SIMD3<Float> {
            // Rotate around Z (yaw), then tilt by pitch so Z is up.
            let rx = x * cy - y * sy
            let ry = x * sy + y * cy
            let px = rx
            let py = ry * sp + z * cp
            let pz = ry * cp - z * sp
            return SIMD3<Float>(px, py, pz)
        }

        // Subsample extremely dense meshes so thumbnail generation stays instant.
        let strideStep = max(1, triCount / 2200)

        struct Tri {
            let a: SIMD2<Float>
            let b: SIMD2<Float>
            let c: SIMD2<Float>
            let depth: Float
            let shade: CGFloat
        }

        var minX: Float = .infinity, maxX: Float = -.infinity
        var minY: Float = .infinity, maxY: Float = -.infinity

        var rawTris: [(SIMD3<Float>, SIMD3<Float>, SIMD3<Float>, CGFloat)] = []
        rawTris.reserveCapacity(min(triCount, 2400))

        let lightDir = simd_normalize(SIMD3<Float>(0.38, 0.52, 0.76))
        let fillDir = simd_normalize(SIMD3<Float>(-0.55, -0.25, 0.45))

        for t in stride(from: 0, to: triCount, by: strideStep) {
            let base = t * 9
            let p0 = project3D(floats[base], floats[base + 1], floats[base + 2])
            let p1 = project3D(floats[base + 3], floats[base + 4], floats[base + 5])
            let p2 = project3D(floats[base + 6], floats[base + 7], floats[base + 8])

            let n = simd_cross(p1 - p0, p2 - p0)
            let len = simd_length(n)
            if len < 1e-7 { continue }
            let unitN = n / len
            let diffuse = max(0, simd_dot(unitN, lightDir))
            let fill = max(0, simd_dot(unitN, fillDir)) * 0.22
            let back = abs(simd_dot(unitN, SIMD3<Float>(0, 0, 1))) * 0.12
            let shade = CGFloat(min(0.92, max(0.24, 0.26 + diffuse * 0.54 + fill + back)))

            minX = min(minX, p0.x, p1.x, p2.x)
            maxX = max(maxX, p0.x, p1.x, p2.x)
            minY = min(minY, p0.y, p1.y, p2.y)
            maxY = max(maxY, p0.y, p1.y, p2.y)
            rawTris.append((p0, p1, p2, shade))
        }

        guard !rawTris.isEmpty, maxX > minX || maxY > minY else { return nil }

        let spanX = max(1e-4, maxX - minX)
        let spanY = max(1e-4, maxY - minY)
        let padding: CGFloat = 18
        let drawW = max(1, size.width - padding * 2)
        let drawH = max(1, size.height - padding * 2)
        let scale = min(Float(drawW) / spanX, Float(drawH) / spanY)
        let midX = (minX + maxX) * 0.5
        let midY = (minY + maxY) * 0.5
        let centerX = Float(size.width) * 0.5
        let centerY = Float(size.height) * 0.5

        var projected: [Tri] = rawTris.map { p0, p1, p2, shade in
            let a = SIMD2<Float>(centerX + (p0.x - midX) * scale, centerY - (p0.y - midY) * scale)
            let b = SIMD2<Float>(centerX + (p1.x - midX) * scale, centerY - (p1.y - midY) * scale)
            let c = SIMD2<Float>(centerX + (p2.x - midX) * scale, centerY - (p2.y - midY) * scale)
            let depth = (p0.z + p1.z + p2.z) / 3.0
            return Tri(a: a, b: b, c: c, depth: depth, shade: shade)
        }
        projected.sort { $0.depth < $1.depth }

        let format = UIGraphicsImageRendererFormat()
        format.scale = 2.0
        format.opaque = false
        let renderer = UIGraphicsImageRenderer(size: size, format: format)
        return renderer.image { ctx in
            let cg = ctx.cgContext
            cg.setLineJoin(.round)
            for tri in projected {
                cg.beginPath()
                cg.move(to: CGPoint(x: CGFloat(tri.a.x), y: CGFloat(tri.a.y)))
                cg.addLine(to: CGPoint(x: CGFloat(tri.b.x), y: CGFloat(tri.b.y)))
                cg.addLine(to: CGPoint(x: CGFloat(tri.c.x), y: CGFloat(tri.c.y)))
                cg.closePath()
                cg.setFillColor(UIColor(white: tri.shade, alpha: 1.0).cgColor)
                cg.setStrokeColor(UIColor(white: tri.shade, alpha: 0.7).cgColor)
                cg.setLineWidth(0.35)
                cg.drawPath(using: .fillStroke)
            }
        }
    }

    private static func renderSketchThumbnail(sketches: [SketchSnapshot], size: CGSize) -> UIImage? {
        var polylines: [[SIMD2<Double>]] = []
        var minX = Double.infinity, maxX = -Double.infinity
        var minY = Double.infinity, maxY = -Double.infinity

        for sketch in sketches where sketch.visible {
            for profile in sketch.profiles {
                let pts = profile.samplePoints
                guard pts.count >= 2 else { continue }
                var line: [SIMD2<Double>] = []
                for uv in pts {
                    minX = min(minX, uv.u); maxX = max(maxX, uv.u)
                    minY = min(minY, uv.v); maxY = max(maxY, uv.v)
                    line.append(SIMD2<Double>(uv.u, uv.v))
                }
                polylines.append(line)
            }
        }
        guard !polylines.isEmpty, maxX > minX || maxY > minY else { return nil }

        let spanX = max(1e-4, maxX - minX)
        let spanY = max(1e-4, maxY - minY)
        let padding: CGFloat = 24
        let drawW = max(1, size.width - padding * 2)
        let drawH = max(1, size.height - padding * 2)
        let scale = min(Double(drawW) / spanX, Double(drawH) / spanY)
        let midX = (minX + maxX) * 0.5
        let midY = (minY + maxY) * 0.5
        let cx = Double(size.width) * 0.5
        let cy = Double(size.height) * 0.5

        let format = UIGraphicsImageRendererFormat()
        format.scale = 2.0
        format.opaque = false
        let renderer = UIGraphicsImageRenderer(size: size, format: format)
        return renderer.image { ctx in
            let cg = ctx.cgContext
            cg.setStrokeColor(UIColor(red: 0.34, green: 0.76, blue: 1.0, alpha: 0.92).cgColor)
            cg.setLineWidth(1.8)
            cg.setLineCap(.round)
            cg.setLineJoin(.round)
            for line in polylines {
                guard let first = line.first else { continue }
                cg.beginPath()
                cg.move(to: CGPoint(x: cx + (first.x - midX) * scale, y: cy - (first.y - midY) * scale))
                for p in line.dropFirst() {
                    cg.addLine(to: CGPoint(x: cx + (p.x - midX) * scale, y: cy - (p.y - midY) * scale))
                }
                cg.strokePath()
            }
        }
    }
}

// MARK: - Home View

struct HomeView: View {
    let projects: [URL]
    let folders: [URL]
    let recoveries: [URL]
    let trashedProjects: [URL]
    let currentFile: URL?
    let activeDraft: HomeActiveDraft?
    let canResumeWorkspace: Bool
    let busy: Bool
    let failure: String?
    let message: String
    @Binding var leftHand: Bool
    @Binding var appTheme: String
    let versionDisplay: String

    let onNewProject: () -> Void
    let onResumeWorkspace: () -> Void
    let onOpenProject: (URL) -> Void
    let onDuplicateProject: (URL) -> Void
    let onRenameProject: (URL) -> Void
    let onTrashProject: ([URL]) -> Void
    let onRestoreProject: ([URL]) -> Void
    let onDeleteTrashProject: (URL) -> Void
    let onEmptyTrash: () -> Void
    let onImportProject: () -> Void
    let onImportStep: () -> Void
    let onCreateFolder: (String) -> Void
    let onOpenLicenses: () -> Void
    let onRefresh: () -> Void

    @Environment(\.colorScheme) private var colorScheme

    @State private var showSidebar = false
    @State private var section: HomeSection = .recent
    @State private var history: [HomeSection] = [.recent]
    @State private var historyIndex = 0
    @State private var sortOrder: HomeSortOrder = .modifiedNewest
    @State private var isSelecting = false
    @State private var selectedURLs: Set<URL> = []
    @State private var activeHighlight: HomeFeatureHighlight?
    @State private var newFolderPrompt = false
    @State private var newFolderName = ""

    private var isDark: Bool { colorScheme == .dark }
    private var bgColor: Color { isDark ? .black : Color(uiColor: .systemGroupedBackground) }
    private var pillFill: Color { isDark ? Color(white: 0.13) : Color(uiColor: .secondarySystemGroupedBackground) }
    private var cardFill: Color { isDark ? Color(white: 0.115) : Color(uiColor: .secondarySystemGroupedBackground) }
    private var strokeColor: Color { isDark ? Color.white.opacity(0.11) : Color.black.opacity(0.08) }
    private var primaryText: Color { isDark ? .white : .primary }
    private var secondaryText: Color { isDark ? Color(white: 0.56) : .secondary }

    private var canGoBack: Bool { historyIndex > 0 }
    private var canGoForward: Bool { historyIndex < history.count - 1 || canResumeWorkspace }

    private var displayedProjects: [URL] {
        let base: [URL]
        switch section {
        case .recent, .allProjects:
            base = projects
        case .recoveries:
            base = recoveries
        case .trash:
            base = trashedProjects
        case .folder(let folderURL):
            base = folderProjects(in: folderURL)
        }
        return sortedProjects(base)
    }

    private func folderProjects(in folderURL: URL) -> [URL] {
        let fm = FileManager.default
        guard let entries = try? fm.contentsOfDirectory(
            at: folderURL,
            includingPropertiesForKeys: [.contentModificationDateKey, .fileSizeKey],
            options: .skipsHiddenFiles
        ) else { return [] }
        return entries.filter { $0.pathExtension.lowercased() == "rad3d" && !$0.hasDirectoryPath }
    }

    private func sortedProjects(_ list: [URL]) -> [URL] {
        switch sortOrder {
        case .modifiedNewest:
            return list.sorted { a, b in
                let da = (try? a.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
                let db = (try? b.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
                if da != db { return da > db }
                return a.lastPathComponent.localizedStandardCompare(b.lastPathComponent) == .orderedAscending
            }
        case .nameAscending:
            return list.sorted {
                $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending
            }
        case .sizeDescending:
            return list.sorted { a, b in
                let sa = (try? a.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
                let sb = (try? b.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
                if sa != sb { return sa > sb }
                return a.lastPathComponent.localizedStandardCompare(b.lastPathComponent) == .orderedAscending
            }
        }
    }

    private func navigate(to target: HomeSection) {
        guard target != section else { return }
        if historyIndex < history.count - 1 {
            history.removeSubrange((historyIndex + 1)...)
        }
        history.append(target)
        historyIndex = history.count - 1
        section = target
        isSelecting = false
        selectedURLs.removeAll()
    }

    private func goBack() {
        guard canGoBack else { return }
        historyIndex -= 1
        section = history[historyIndex]
        isSelecting = false
        selectedURLs.removeAll()
    }

    private func goForward() {
        if historyIndex < history.count - 1 {
            historyIndex += 1
            section = history[historyIndex]
            isSelecting = false
            selectedURLs.removeAll()
        } else if canResumeWorkspace {
            onResumeWorkspace()
        }
    }

    private func isSamePath(_ a: URL?, _ b: URL) -> Bool {
        guard let a else { return false }
        return a.standardizedFileURL.resolvingSymlinksInPath().path
            == b.standardizedFileURL.resolvingSymlinksInPath().path
    }

    var body: some View {
        HStack(spacing: 0) {
            if showSidebar {
                sidebarView
                    .frame(width: 248)
                    .transition(.move(edge: .leading))
                Divider().overlay(strokeColor)
            }
            VStack(spacing: 0) {
                topBar
                ScrollView(.vertical, showsIndicators: true) {
                    VStack(alignment: .leading, spacing: 30) {
                        if let failure, !failure.isEmpty {
                            HStack(spacing: 8) {
                                Image(systemName: "exclamationmark.triangle.fill")
                                    .foregroundStyle(.orange)
                                Text(failure)
                                    .font(.footnote)
                                    .foregroundStyle(primaryText)
                                Spacer()
                            }
                            .padding(.horizontal, 14)
                            .padding(.vertical, 10)
                            .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(pillFill))
                            .padding(.horizontal, 28)
                        } else if !message.isEmpty {
                            HStack(spacing: 8) {
                                Image(systemName: "info.circle.fill")
                                    .foregroundStyle(.blue)
                                Text(message)
                                    .font(.footnote)
                                    .foregroundStyle(primaryText)
                                Spacer()
                            }
                            .padding(.horizontal, 14)
                            .padding(.vertical, 10)
                            .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(pillFill))
                            .padding(.horizontal, 28)
                        }

                        if section == .recent {
                            whatsNewSection
                        }

                        projectsSection
                            .padding(.horizontal, 28)
                    }
                    .padding(.top, 14)
                    .padding(.bottom, 44)
                }
            }
        }
        .background(bgColor.ignoresSafeArea())
        .animation(.easeInOut(duration: 0.2), value: showSidebar)
        .sheet(item: $activeHighlight) { item in
            featureDetailSheet(item)
        }
        .alert(AppText.text("New folder"), isPresented: $newFolderPrompt) {
            TextField(AppText.text("Folder name"), text: $newFolderName)
            Button(AppText.text("Cancel"), role: .cancel) { newFolderName = "" }
            Button(AppText.text("Create")) {
                let trimmed = newFolderName.trimmingCharacters(in: .whitespacesAndNewlines)
                newFolderName = ""
                if !trimmed.isEmpty { onCreateFolder(trimmed) }
            }
        } message: {
            Text(AppText.text("Create a new folder in the local projects directory."))
        }
        .onAppear { onRefresh() }
        .onChange(of: section == .trash ? trashedProjects : projects) { available in
            guard isSelecting, !selectedURLs.isEmpty else { return }
            selectedURLs.formIntersection(available)
            if selectedURLs.isEmpty { isSelecting = false }
        }
    }

    // MARK: - Top Navigation Bar

    private var topBar: some View {
        HStack(spacing: 12) {
            // Sidebar toggle
            Button {
                showSidebar.toggle()
            } label: {
                Image(systemName: "sidebar.left")
                    .font(.system(size: 16, weight: .medium))
                    .foregroundStyle(primaryText)
                    .frame(width: 38, height: 38)
                    .background(Circle().fill(pillFill))
                    .overlay(Circle().stroke(strokeColor, lineWidth: 0.8))
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier("home.sidebar")

            // Back / Forward capsule
            HStack(spacing: 0) {
                Button(action: goBack) {
                    Image(systemName: "chevron.left")
                        .font(.system(size: 15, weight: .medium))
                        .foregroundStyle(canGoBack ? primaryText : secondaryText.opacity(0.5))
                        .frame(width: 38, height: 38)
                }
                .disabled(!canGoBack)
                .buttonStyle(.plain)

                Button(action: goForward) {
                    Image(systemName: "chevron.right")
                        .font(.system(size: 15, weight: .medium))
                        .foregroundStyle(canGoForward ? primaryText : secondaryText.opacity(0.5))
                        .frame(width: 38, height: 38)
                }
                .disabled(!canGoForward)
                .buttonStyle(.plain)
            }
            .background(Capsule().fill(pillFill))
            .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))

            // Current Section Title
            Text(section.title)
                .font(.system(size: 18, weight: .semibold))
                .foregroundStyle(primaryText)
                .padding(.leading, 4)

            if busy {
                ProgressView()
                    .controlSize(.small)
                    .padding(.leading, 4)
            }

            Spacer()

            // Selection mode batch controls or Select pill
            if isSelecting {
                HStack(spacing: 10) {
                    if !selectedURLs.isEmpty {
                        if section == .trash {
                            Button(AppText.format("Restore (%ld)", selectedURLs.count)) {
                                onRestoreProject(selectedURLs.sorted { $0.path < $1.path })
                            }
                            .font(.system(size: 14, weight: .medium))
                            .foregroundStyle(.blue)
                            .padding(.horizontal, 14)
                            .frame(height: 36)
                            .background(Capsule().fill(pillFill))
                            .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))
                        } else if section != .recoveries {
                            Button(AppText.format("Move to trash (%ld)", selectedURLs.count), role: .destructive) {
                                onTrashProject(selectedURLs.sorted { $0.path < $1.path })
                            }
                            .font(.system(size: 14, weight: .medium))
                            .foregroundStyle(.red)
                            .padding(.horizontal, 14)
                            .frame(height: 36)
                            .background(Capsule().fill(pillFill))
                            .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))
                        }
                    }

                    Button(AppText.text("Done")) {
                        isSelecting = false
                        selectedURLs.removeAll()
                    }
                    .font(.system(size: 14, weight: .semibold))
                    .foregroundStyle(primaryText)
                    .padding(.horizontal, 16)
                    .frame(height: 36)
                    .background(Capsule().fill(pillFill))
                    .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))
                    .buttonStyle(.plain)
                }
            } else {
                let selectable = !displayedProjects.isEmpty && section != .recoveries
                Button {
                    isSelecting = true
                    selectedURLs.removeAll()
                } label: {
                    Text(AppText.text("Select"))
                        .font(.system(size: 14, weight: .medium))
                        .foregroundStyle(selectable ? primaryText : secondaryText.opacity(0.45))
                        .padding(.horizontal, 16)
                        .frame(height: 36)
                        .background(Capsule().fill(pillFill))
                        .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))
                }
                .disabled(!selectable || busy)
                .buttonStyle(.plain)
                .accessibilityIdentifier("home.select")
            }

            // Right Action Pill (+, Import, New Folder, Sort)
            HStack(spacing: 4) {
                Button(action: onNewProject) {
                    Image(systemName: "plus")
                        .font(.system(size: 17, weight: .medium))
                        .foregroundStyle(primaryText)
                        .frame(width: 40, height: 38)
                }
                .disabled(busy)
                .buttonStyle(.plain)
                .accessibilityIdentifier("home.newProject")

                Menu {
                    Button {
                        onImportProject()
                    } label: {
                        Label(AppText.text("Import project (.rad3d)"), systemImage: "doc.badge.plus")
                    }
                    Button {
                        onImportStep()
                    } label: {
                        Label(AppText.text("Import STEP (.step / .stp)"), systemImage: "cube.transparent")
                    }
                } label: {
                    Image(systemName: "square.and.arrow.down")
                        .font(.system(size: 16, weight: .medium))
                        .foregroundStyle(primaryText)
                        .frame(width: 40, height: 38)
                }
                .disabled(busy)
                .accessibilityIdentifier("home.import")

                Button {
                    newFolderName = ""
                    newFolderPrompt = true
                } label: {
                    Image(systemName: "folder.badge.plus")
                        .font(.system(size: 16, weight: .medium))
                        .foregroundStyle(primaryText)
                        .frame(width: 40, height: 38)
                }
                .disabled(busy)
                .buttonStyle(.plain)
                .accessibilityIdentifier("home.newFolder")

                Menu {
                    ForEach(HomeSortOrder.allCases) { order in
                        Button {
                            sortOrder = order
                        } label: {
                            HStack {
                                Text(order.title)
                                if sortOrder == order {
                                    Image(systemName: "checkmark")
                                }
                            }
                        }
                    }
                } label: {
                    Image(systemName: "arrow.up.arrow.down")
                        .font(.system(size: 15, weight: .medium))
                        .foregroundStyle(primaryText)
                        .frame(width: 40, height: 38)
                }
                .accessibilityIdentifier("home.sort")
            }
            .padding(.horizontal, 6)
            .background(Capsule().fill(pillFill))
            .overlay(Capsule().stroke(strokeColor, lineWidth: 0.8))
        }
        .padding(.horizontal, 20)
        .padding(.top, 10)
        .padding(.bottom, 10)
    }

    // MARK: - Sidebar

    private var sidebarView: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 10) {
                Image(systemName: "cube.fill")
                    .font(.system(size: 18, weight: .semibold))
                    .foregroundStyle(.blue)
                Text("Rad3D")
                    .font(.system(size: 19, weight: .bold))
                    .foregroundStyle(primaryText)
                Spacer()
            }
            .padding(.horizontal, 18)
            .padding(.top, 18)
            .padding(.bottom, 14)

            ScrollView {
                VStack(alignment: .leading, spacing: 4) {
                    sidebarRow(.recent, badge: nil)
                    sidebarRow(.allProjects, badge: projects.isEmpty ? nil : projects.count)
                    if !recoveries.isEmpty {
                        sidebarRow(.recoveries, badge: recoveries.count)
                    }
                    sidebarRow(.trash, badge: trashedProjects.isEmpty ? nil : trashedProjects.count)

                    if !folders.isEmpty {
                        Text(AppText.text("Folders"))
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(secondaryText)
                            .padding(.horizontal, 14)
                            .padding(.top, 14)
                            .padding(.bottom, 4)

                        ForEach(folders, id: \.self) { folder in
                            sidebarRow(.folder(folder), badge: nil)
                        }
                    }
                }
                .padding(.horizontal, 10)
            }

            Spacer()
            Divider().overlay(strokeColor)

            VStack(alignment: .leading, spacing: 10) {
                Menu {
                    Toggle(AppText.text("Left-handed tool layout"), isOn: $leftHand)
                    Picker(AppText.text("Appearance"), selection: Binding(
                        get: { AppThemePreference.parse(appTheme).rawValue },
                        set: { appTheme = AppThemePreference.parse($0).rawValue }
                    )) {
                        Text(AppText.text("System")).tag(AppThemePreference.system.rawValue)
                        Text(AppText.text("Light")).tag(AppThemePreference.light.rawValue)
                        Text(AppText.text("Dark")).tag(AppThemePreference.dark.rawValue)
                    }
                    Divider()
                    Button(AppText.text("Open source licenses…")) { onOpenLicenses() }
                } label: {
                    HStack(spacing: 10) {
                        Image(systemName: "gearshape")
                            .font(.system(size: 15))
                        Text(AppText.text("Preferences"))
                            .font(.system(size: 14, weight: .medium))
                        Spacer()
                    }
                    .foregroundStyle(primaryText)
                    .padding(.horizontal, 12)
                    .padding(.vertical, 8)
                }

                Text(versionDisplay)
                    .font(.caption2)
                    .foregroundStyle(secondaryText)
                    .padding(.horizontal, 12)
            }
            .padding(.vertical, 12)
        }
        .background(isDark ? Color(white: 0.06) : Color(uiColor: .secondarySystemGroupedBackground))
    }

    private func sidebarRow(_ item: HomeSection, badge: Int?) -> some View {
        let active = section == item
        return Button {
            navigate(to: item)
        } label: {
            HStack(spacing: 10) {
                Image(systemName: item.systemImage)
                    .font(.system(size: 15, weight: .medium))
                    .frame(width: 22)
                Text(item.title)
                    .font(.system(size: 15, weight: active ? .semibold : .regular))
                    .lineLimit(1)
                Spacer()
                if let badge {
                    Text("\(badge)")
                        .font(.caption)
                        .foregroundStyle(active ? Color.white : secondaryText)
                }
            }
            .foregroundStyle(active ? .white : primaryText)
            .padding(.horizontal, 12)
            .padding(.vertical, 9)
            .background(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(active ? homeSelectionFill : Color.clear)
            )
        }
        .buttonStyle(.plain)
    }

    // MARK: - Section 1: What's New

    private var whatsNewSection: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(AppText.text("What's new"))
                .font(.system(size: 21, weight: .bold))
                .foregroundStyle(primaryText)
                .padding(.horizontal, 28)

            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 16) {
                    ForEach(HomeFeatureHighlight.all) { item in
                        Button {
                            activeHighlight = item
                        } label: {
                            HomeFeatureCardView(item: item)
                        }
                        .buttonStyle(.plain)
                    }
                }
                .padding(.horizontal, 28)
                .padding(.vertical, 2)
            }
        }
    }

    private func featureDetailSheet(_ item: HomeFeatureHighlight) -> some View {
        NavigationStack {
            VStack(alignment: .leading, spacing: 20) {
                HomeFeatureCardView(item: item, expanded: true)
                    .frame(height: 220)
                    .clipShape(RoundedRectangle(cornerRadius: 18, style: .continuous))

                VStack(alignment: .leading, spacing: 8) {
                    Text(item.title)
                        .font(.title2.bold())
                    Text(item.subtitle)
                        .font(.headline)
                        .foregroundStyle(.secondary)
                    Text(item.details)
                        .font(.body)
                        .foregroundStyle(.secondary)
                        .padding(.top, 4)
                }

                Spacer()

                Button {
                    activeHighlight = nil
                    onNewProject()
                } label: {
                    Text(AppText.text("Try a new project"))
                        .font(.headline)
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 12)
                }
                .buttonStyle(.borderedProminent)
            }
            .padding(24)
            .navigationTitle(AppText.text("Feature details"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(AppText.text("Close")) { activeHighlight = nil }
                }
            }
        }
    }

    // MARK: - Section 2: Recent Projects

    private var projectsSection: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack {
                Text(section == .recent ? AppText.text("Recent projects") : section.title)
                    .font(.system(size: 21, weight: .bold))
                    .foregroundStyle(primaryText)
                Spacer()
                if section == .trash && !trashedProjects.isEmpty {
                    Button(AppText.text("Empty trash"), role: .destructive) {
                        onEmptyTrash()
                    }
                    .font(.subheadline.weight(.medium))
                }
            }

            let showDraftCard = (section == .recent || section == .allProjects) && activeDraft != nil
            let hasAnyItems = showDraftCard || !displayedProjects.isEmpty

            if !hasAnyItems {
                emptyProjectsView
            } else {
                LazyVGrid(
                    columns: [GridItem(.adaptive(minimum: 215, maximum: 265), spacing: 20)],
                    alignment: .leading,
                    spacing: 24
                ) {
                    if let draft = activeDraft, showDraftCard {
                        HomeDraftCardView(
                            draft: draft,
                            cardFill: cardFill,
                            strokeColor: strokeColor,
                            primaryText: primaryText,
                            secondaryText: secondaryText,
                            onTap: onResumeWorkspace
                        )
                    }

                    ForEach(displayedProjects, id: \.self) { url in
                        let isCurrent = isSamePath(currentFile, url)
                        let selected = selectedURLs.contains(url)
                        HomeProjectCardView(
                            url: url,
                            isCurrent: isCurrent,
                            isSelecting: isSelecting,
                            isSelected: selected,
                            section: section,
                            cardFill: cardFill,
                            strokeColor: strokeColor,
                            primaryText: primaryText,
                            secondaryText: secondaryText,
                            onTap: {
                                if isSelecting {
                                    if selected { selectedURLs.remove(url) }
                                    else { selectedURLs.insert(url) }
                                } else if section == .trash {
                                    onRestoreProject([url])
                                } else {
                                    onOpenProject(url)
                                }
                            },
                            onDuplicate: { onDuplicateProject(url) },
                            onRename: { onRenameProject(url) },
                            onTrash: { onTrashProject([url]) },
                            onRestore: { onRestoreProject([url]) },
                            onDeletePermanently: { onDeleteTrashProject(url) }
                        )
                    }
                }
            }
        }
    }

    private var emptyProjectsView: some View {
        VStack(alignment: .leading, spacing: 14) {
            if section == .recent || section == .allProjects {
                Button(action: onNewProject) {
                    VStack(spacing: 10) {
                        RoundedRectangle(cornerRadius: 14, style: .continuous)
                            .fill(cardFill)
                            .overlay(
                                RoundedRectangle(cornerRadius: 14, style: .continuous)
                                    .stroke(strokeColor, lineWidth: 1)
                            )
                            .overlay(
                                VStack(spacing: 8) {
                                    Image(systemName: "plus")
                                        .font(.system(size: 28, weight: .light))
                                        .foregroundStyle(secondaryText)
                                    Text(AppText.text("New project"))
                                        .font(.subheadline)
                                        .foregroundStyle(secondaryText)
                                }
                            )
                            .frame(width: 230, height: 174)

                        Text(AppText.text("Untitled project"))
                            .font(.subheadline)
                            .foregroundStyle(secondaryText)
                    }
                }
                .buttonStyle(.plain)
            } else {
                Text(section == .trash ? AppText.text("Trash is empty") : AppText.text("No projects yet"))
                    .font(.subheadline)
                    .foregroundStyle(secondaryText)
                    .padding(.vertical, 24)
            }
        }
    }
}

// MARK: - Feature Highlight Card Artwork

private struct HomeFeatureCardView: View {
    let item: HomeFeatureHighlight
    var expanded: Bool = false

    var body: some View {
        ZStack(alignment: .topLeading) {
            artworkBackground

            VStack(alignment: .leading, spacing: 4) {
                Text(item.title)
                    .font(.system(size: 16, weight: .semibold))
                    .foregroundStyle(.white)
                    .lineLimit(2)
                    .multilineTextAlignment(.leading)
            }
            .padding(16)
        }
        .frame(width: expanded ? nil : 196, height: expanded ? nil : 254)
        .frame(maxWidth: expanded ? .infinity : nil)
        .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 16, style: .continuous)
                .stroke(Color.white.opacity(0.12), lineWidth: 0.8)
        )
    }

    @ViewBuilder
    private var artworkBackground: some View {
        switch item.artwork {
        case .release2026:
            ZStack {
                LinearGradient(
                    colors: [Color(red: 0.04, green: 0.14, blue: 0.62), Color(red: 0.06, green: 0.24, blue: 0.88)],
                    startPoint: .topLeading,
                    endPoint: .bottomTrailing
                )
                Canvas { ctx, size in
                    let center = CGPoint(x: size.width * 0.72, y: size.height * 0.68)
                    for i in 0..<24 {
                        let angle = Double(i) * (.pi * 2.0 / 24.0)
                        var path = Path()
                        let r1: CGFloat = min(size.width, size.height) * 0.30
                        let r2: CGFloat = max(size.width, size.height) * 0.95
                        path.move(to: CGPoint(x: center.x + cos(angle) * r1, y: center.y + sin(angle) * r1))
                        path.addLine(to: CGPoint(x: center.x + cos(angle - 0.14) * r2, y: center.y + sin(angle - 0.14) * r2))
                        path.addLine(to: CGPoint(x: center.x + cos(angle + 0.06) * r2, y: center.y + sin(angle + 0.06) * r2))
                        path.closeSubpath()
                        let alpha = 0.14 + 0.22 * abs(sin(angle * 2))
                        ctx.fill(path, with: .color(Color(red: 0.01, green: 0.05, blue: 0.30).opacity(alpha)))
                    }
                    let hole = CGRect(x: center.x - 58, y: center.y - 58, width: 116, height: 116)
                    ctx.fill(Path(ellipseIn: hole), with: .color(Color(red: 0.08, green: 0.28, blue: 0.92).opacity(0.65)))
                }
            }

        case .solidModeling:
            ZStack {
                LinearGradient(
                    colors: [Color(white: 0.24), Color(white: 0.14)],
                    startPoint: .top,
                    endPoint: .bottom
                )
                Canvas { ctx, size in
                    var bodyPath = Path()
                    bodyPath.move(to: CGPoint(x: -10, y: size.height * 0.78))
                    bodyPath.addQuadCurve(
                        to: CGPoint(x: size.width * 0.74, y: size.height * 0.24),
                        control: CGPoint(x: size.width * 0.26, y: size.height * 0.56)
                    )
                    bodyPath.addQuadCurve(
                        to: CGPoint(x: size.width * 1.08, y: size.height * 0.42),
                        control: CGPoint(x: size.width * 0.96, y: size.height * 0.14)
                    )
                    bodyPath.addLine(to: CGPoint(x: size.width * 1.08, y: size.height * 1.05))
                    bodyPath.addLine(to: CGPoint(x: -10, y: size.height * 1.05))
                    bodyPath.closeSubpath()
                    ctx.fill(bodyPath, with: .linearGradient(
                        Gradient(colors: [Color(white: 0.42), Color(white: 0.08), Color(white: 0.26)]),
                        startPoint: CGPoint(x: size.width * 0.65, y: size.height * 0.2),
                        endPoint: CGPoint(x: size.width * 0.2, y: size.height)
                    ))
                    ctx.stroke(bodyPath, with: .color(Color.white.opacity(0.35)), lineWidth: 1.5)
                }
            }

        case .pencilSketch:
            ZStack {
                LinearGradient(
                    colors: [Color(white: 0.28), Color(white: 0.20)],
                    startPoint: .topLeading,
                    endPoint: .bottomTrailing
                )
                // Stylized Apple Pencil tip at upper right
                Canvas { ctx, size in
                    var shaft = Path()
                    shaft.move(to: CGPoint(x: size.width * 0.46, y: size.height * 0.34))
                    shaft.addLine(to: CGPoint(x: size.width * 0.62, y: size.height * 0.38))
                    shaft.addLine(to: CGPoint(x: size.width * 1.08, y: size.height * 0.68))
                    shaft.addLine(to: CGPoint(x: size.width * 0.94, y: size.height * 0.84))
                    shaft.addLine(to: CGPoint(x: size.width * 0.52, y: size.height * 0.48))
                    shaft.closeSubpath()
                    ctx.fill(shaft, with: .linearGradient(
                        Gradient(colors: [Color(white: 0.96), Color(white: 0.78)]),
                        startPoint: CGPoint(x: size.width * 0.5, y: size.height * 0.34),
                        endPoint: CGPoint(x: size.width, y: size.height * 0.8)
                    ))
                }
                // 2x2 CAD sketch tool icon tiles at bottom-left
                VStack {
                    Spacer()
                    HStack {
                        VStack(spacing: 8) {
                            HStack(spacing: 8) {
                                sketchTileIcon("circle.circle")
                                sketchTileIcon("viewfinder.circle")
                            }
                            HStack(spacing: 8) {
                                sketchTileIcon("cylinder.split.1x2")
                                sketchTileIcon("scope")
                            }
                        }
                        Spacer()
                    }
                    .padding(14)
                }
            }

        case .stepInterop:
            ZStack {
                LinearGradient(
                    colors: [Color(white: 0.26), Color(white: 0.16)],
                    startPoint: .top,
                    endPoint: .bottom
                )
                Canvas { ctx, size in
                    let cx = size.width * 0.62
                    let cy = size.height * 0.64
                    for i in 0..<5 {
                        let r = CGFloat(24 + i * 16)
                        let rect = CGRect(x: cx - r, y: cy - r * 1.15, width: r * 2, height: r * 2.3)
                        ctx.stroke(
                            Path(ellipseIn: rect),
                            with: .color(Color.white.opacity(0.14 + Double(i) * 0.05)),
                            lineWidth: i == 4 ? 1.8 : 1.1
                        )
                    }
                    let inner = CGRect(x: cx - 34, y: cy - 38, width: 68, height: 76)
                    ctx.fill(Path(ellipseIn: inner), with: .color(Color(white: 0.10)))
                    ctx.stroke(Path(ellipseIn: inner), with: .color(Color.white.opacity(0.28)), lineWidth: 1.4)
                }
            }
        }
    }

    private func sketchTileIcon(_ systemName: String) -> some View {
        RoundedRectangle(cornerRadius: 10, style: .continuous)
            .fill(Color.white.opacity(0.95))
            .frame(width: 40, height: 40)
            .overlay(
                Image(systemName: systemName)
                    .font(.system(size: 18, weight: .medium))
                    .foregroundStyle(Color(white: 0.14))
            )
    }
}

// MARK: - Project & Active Draft Cards

private func formatHomeTimestamp(_ date: Date?) -> String {
    guard let date else { return "—" }
    let cal = Calendar.current
    if cal.isDateInToday(date) {
        return date.formatted(.dateTime.hour(.twoDigits(amPM: .omitted)).minute(.twoDigits))
    }
    if cal.isDate(date, equalTo: Date(), toGranularity: .year) {
        return date.formatted(.dateTime.month().day().hour(.twoDigits(amPM: .omitted)).minute(.twoDigits))
    }
    return date.formatted(.dateTime.year().month().day())
}

private struct HomeDraftCardView: View {
    let draft: HomeActiveDraft
    let cardFill: Color
    let strokeColor: Color
    let primaryText: Color
    let secondaryText: Color
    let onTap: () -> Void

    @State private var thumbnail: UIImage?

    var body: some View {
        Button(action: onTap) {
            VStack(spacing: 8) {
                ZStack(alignment: .topTrailing) {
                    RoundedRectangle(cornerRadius: 14, style: .continuous)
                        .fill(cardFill)
                        .overlay(
                            RoundedRectangle(cornerRadius: 14, style: .continuous)
                                .stroke(strokeColor, lineWidth: 1)
                        )

                    if let thumbnail {
                        Image(uiImage: thumbnail)
                            .resizable()
                            .aspectRatio(contentMode: .fit)
                            .padding(8)
                    }

                    Text(AppText.text("Current"))
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(.white)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 3)
                        .background(Capsule().fill(homeSelectionFill))
                        .padding(10)
                }
                .aspectRatio(1.25, contentMode: .fit)

                VStack(spacing: 3) {
                    Text(draft.title.isEmpty ? AppText.text("Untitled project") : draft.title)
                        .font(.system(size: 14, weight: .medium))
                        .foregroundStyle(primaryText.opacity(0.85))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    Text(formatHomeTimestamp(draft.modified))
                        .font(.system(size: 12))
                        .foregroundStyle(secondaryText)
                }
            }
        }
        .buttonStyle(.plain)
        .onAppear {
            thumbnail = HomeThumbnailCache.renderFromState(
                mesh: draft.mesh,
                sketches: draft.sketches,
                size: CGSize(width: 240, height: 192)
            )
        }
    }
}

private struct HomeProjectCardView: View {
    let url: URL
    let isCurrent: Bool
    let isSelecting: Bool
    let isSelected: Bool
    let section: HomeSection
    let cardFill: Color
    let strokeColor: Color
    let primaryText: Color
    let secondaryText: Color

    let onTap: () -> Void
    let onDuplicate: () -> Void
    let onRename: () -> Void
    let onTrash: () -> Void
    let onRestore: () -> Void
    let onDeletePermanently: () -> Void

    @State private var thumbnail: UIImage?

    private var modifiedDate: Date? {
        try? url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate
    }

    private var displayName: String {
        let stem = url.deletingPathExtension().lastPathComponent
        return stem.isEmpty ? AppText.text("Untitled project") : stem
    }

    var body: some View {
        Button(action: onTap) {
            VStack(spacing: 8) {
                ZStack(alignment: .topTrailing) {
                    RoundedRectangle(cornerRadius: 14, style: .continuous)
                        .fill(cardFill)
                        .overlay(
                            RoundedRectangle(cornerRadius: 14, style: .continuous)
                                .stroke(isSelected ? homeSelectionFill : strokeColor, lineWidth: isSelected ? 2 : 1)
                        )

                    if let thumbnail {
                        Image(uiImage: thumbnail)
                            .resizable()
                            .aspectRatio(contentMode: .fit)
                            .padding(8)
                    }

                    if isSelecting {
                        Image(systemName: isSelected ? "checkmark.circle.fill" : "circle")
                            .font(.system(size: 20))
                            .foregroundStyle(isSelected ? homeSelectionFill : secondaryText)
                            .padding(10)
                    } else if isCurrent {
                        Text(AppText.text("Current"))
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundStyle(.white)
                            .padding(.horizontal, 8)
                            .padding(.vertical, 3)
                            .background(Capsule().fill(homeSelectionFill))
                            .padding(10)
                    }
                }
                .aspectRatio(1.25, contentMode: .fit)

                VStack(spacing: 3) {
                    Text(displayName)
                        .font(.system(size: 14, weight: .medium))
                        .foregroundStyle(primaryText.opacity(0.85))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    Text(formatHomeTimestamp(modifiedDate))
                        .font(.system(size: 12))
                        .foregroundStyle(secondaryText)
                }
            }
        }
        .buttonStyle(.plain)
        .contextMenu {
            if section == .trash {
                Button {
                    onRestore()
                } label: {
                    Label(AppText.text("Restore"), systemImage: "arrow.uturn.backward")
                }
                Button(role: .destructive) {
                    onDeletePermanently()
                } label: {
                    Label(AppText.text("Delete permanently"), systemImage: "trash")
                }
            } else if section == .recoveries {
                Button {
                    onTap()
                } label: {
                    Label(AppText.text("Restore this version"), systemImage: "clock.arrow.circlepath")
                }
            } else {
                Button {
                    onTap()
                } label: {
                    Label(AppText.text("Open"), systemImage: "arrow.up.right.square")
                }
                Button {
                    onDuplicate()
                } label: {
                    Label(AppText.text("Copy"), systemImage: "plus.square.on.square")
                }
                Button {
                    onRename()
                } label: {
                    Label(AppText.text("Rename"), systemImage: "pencil")
                }
                Divider()
                Button(role: .destructive) {
                    onTrash()
                } label: {
                    Label(AppText.text("Move to trash"), systemImage: "trash")
                }
            }
        }
        .task(id: modifiedDate) {
            let mod = modifiedDate
            if let hit = HomeThumbnailCache.shared.cachedImage(for: url, modified: mod) {
                thumbnail = hit
                return
            }
            HomeThumbnailCache.shared.renderThumbnail(
                for: url,
                modified: mod,
                size: CGSize(width: 240, height: 192)
            ) { img in
                thumbnail = img
            }
        }
    }
}

#endif
