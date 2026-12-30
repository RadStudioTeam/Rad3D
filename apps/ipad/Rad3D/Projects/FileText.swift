// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

/// UI only. Project names, geometry, persisted identifiers and test flags are never translated.
enum FileText: String, CaseIterable {
    case menu
    case untitled
    case newProject
    case manage
    case manageMenu
    case currentProject
    case savedProjects
    case noProjects
    case current
    case open
    case more
    case duplicate
    case renameMenu
    case rename
    case renameTitle
    case renameNote
    case trash
    case moveTrash
    case trashTitle
    case trashNote
    case restore
    case restoreName
    case deleteMenu
    case deleteTitle
    case deleteItem
    case deleteNote
    case emptyMenu
    case emptyTitle
    case emptyTrash
    case emptyNote
    case emptied
    case recovery
    case recoveryMenu
    case recover
    case close
    case cancel
    case save
    case saveAs
    case copyName
    case saveLocal
    case name
    case retry
    case saveFiles
    case importProject
    case importStep
    case exportStep
    case exportSTL
    case stepTitle
    case stepChoice
    case stepNote
    case discardTitle
    case discard
    case discardNote
    case saveContinue
    case saving
    case saved
    case unsaved
    case autoFailed
    case autoSaved
    case autoRetry
    case changed
    case busy
    case finishEdit
    case strokeBusy
    case invalidName
    case duplicateName
    case invalidType
    case projectType
    case stepType
    case unreadable
    case noSpace
    case invalidData
    case failed
    case opening
    case opened
    case stepOpened
    case added
    case copied
    case renamed
    case restored
    case trashed
    case trashedCurrent
    case deleted
    case chooseDestination
    case prepareCopy
    case preparing
    case savedFiles
    case exported
    case unverified
    case trashDirty
    case details
    case blank
    case summary
    case plane

    var text: String {
        Bundle.main.localizedString(forKey: "file." + rawValue, value: nil, table: "Files")
    }

    func format(_ arguments: CVarArg...) -> String {
        String(format: text, locale: Locale(identifier: "en_US_POSIX"), arguments: arguments)
    }
}

enum FileIssue: LocalizedError {
    case message(FileText)
    case diagnostic(FileText, Error)

    var errorDescription: String? {
        switch self {
        case .message(let key), .diagnostic(let key, _): return key.text
        }
    }

    static func describe(_ error: Error) -> String {
        if let issue = error as? FileIssue { return issue.localizedDescription }
        if let code = (error as? CocoaError)?.code {
            switch code {
            case .fileWriteOutOfSpace: return FileText.noSpace.text
            case .fileWriteFileExists: return FileText.duplicateName.text
            case .fileReadCorruptFile: return FileText.invalidData.text
            case .fileReadNoPermission, .fileReadNoSuchFile, .fileNoSuchFile: return FileText.unreadable.text
            default: break
            }
        }
        return FileText.failed.text
    }
}
