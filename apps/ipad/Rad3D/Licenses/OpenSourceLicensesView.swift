// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

extension OpenSourceLicenses {
    /// MPL-2.0 正文来自仓库根目录 LICENSE，并由 CMake 复制到应用包根目录。
    /// 页面直接读取包内原文，避免 Swift 字符串转义导致许可证正文与源文件漂移。
    static let mplBody: String = {
        guard let url = Bundle.main.url(forResource: "LICENSE", withExtension: nil),
              let text = try? String(contentsOf: url, encoding: .utf8),
              !text.isEmpty else {
            return "Mozilla Public License Version 2.0\n\n"
                + AppText.text("Could not read the bundled LICENSE file. Reinstall the complete release package.")
        }
        return text
    }()

    struct Entry: Identifiable {
        let id: String
        let title: String
        let subtitle: String
        let body: String
    }

    static let entries: [Entry] = [
        Entry(id: "notices", title: AppText.text("Third-party notices and source code access"),
              subtitle: AppText.text("OCCT 8.0.2 · RapidJSON 1.1.0 · Copyright and source notes"),
              body: noticeBody + "\n" + (Bundle.main.object(forInfoDictionaryKey: "Rad3DSourceRevision") as? String ?? "—")),
        Entry(id: "mpl", title: "Rad3D · Mozilla Public License 2.0",
              subtitle: AppText.text("MPL-2.0 full license text (bundled LICENSE)"), body: mplBody),
        Entry(id: "occt-lgpl", title: "OCCT · GNU LGPL 2.1",
              subtitle: AppText.text("Open CASCADE Technology full license text"), body: lgplBody),
        Entry(id: "occt-exception", title: AppText.text("OCCT · Linking exception"),
              subtitle: AppText.text("Open CASCADE exception version 1.0 full text"), body: exceptionBody),
        Entry(id: "rapidjson", title: AppText.text("RapidJSON · License text"),
              subtitle: AppText.text("MIT License and third-party notices included upstream"), body: rapidjsonBody),
    ]

    static var pageText: String {
        ([prominentNotice] + entries.map(\.body)).joined(separator: "\n")
    }
}

struct OpenSourceLicensesView: View {
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Text(OpenSourceLicenses.prominentNotice)
                        .font(.callout.weight(.medium))
                        .foregroundStyle(.primary)
                        .fixedSize(horizontal: false, vertical: true)
                        .padding(.vertical, 4)
                } header: {
                    Text(AppText.text("Important notice"))
                } footer: {
                    Text(AppText.text("Tap an item below to read the corresponding license and notice text. Text can be selected and copied."))
                }
                Section(AppText.text("Licenses and notices")) {
                    ForEach(OpenSourceLicenses.entries) { entry in
                        NavigationLink {
                            OpenSourceLicenseDetail(entry: entry)
                        } label: {
                            VStack(alignment: .leading, spacing: 4) {
                                Text(entry.title).font(.body.weight(.semibold))
                                Text(entry.subtitle).font(.caption).foregroundStyle(.secondary)
                            }
                            .padding(.vertical, 3)
                        }
                    }
                }
            }
            .navigationTitle(AppText.text("Open source licenses"))
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button(AppText.text("Done")) { dismiss() }
                }
            }
        }
    }
}

private struct OpenSourceLicenseDetail: View {
    let entry: OpenSourceLicenses.Entry

    var body: some View {
        ScrollView {
            Text(entry.body)
                .font(.system(size: 13, design: .monospaced))
                .foregroundStyle(.primary)
                .frame(maxWidth: .infinity, alignment: .leading)
                .textSelection(.enabled)
                .padding(20)
        }
        .navigationTitle(entry.title)
        .navigationBarTitleDisplayMode(.inline)
    }
}
