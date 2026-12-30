// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/files.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace rad3d::projects {

struct Project {
    std::wstring name;
    files::Path path;
    int schemaVersion=0;
    std::uint64_t revision=0;
    std::uintmax_t bytes=0;
    std::int64_t modifiedUnix=0;
    bool valid=false;
    bool backupAvailable=false;
    // R20: a valid, non-empty thumbnail sidecar exists beside the project.
    bool hasThumbnail=false;
    std::string error;
};
struct TrashEntry {
    std::wstring name;
    files::Path path;
    std::int64_t deletedUnix=0;
    std::uintmax_t bytes=0;
    bool backupAvailable=false;
    // R20: the trashed project's thumbnail sidecar was carried along.
    bool hasThumbnail=false;
};

// Local project library (R01). The folder is the source of truth: active
// projects are *.rad3d in the root, deleted projects live in root/trash with
// a JSON sidecar recording the original display name. Names are case-insensitive.
class Library {
public:
    explicit Library(files::Path root={});
    const files::Path& root() const { return folder; }
    files::Path ensure() const;
    std::vector<Project> list() const;
    std::vector<TrashEntry> trash() const;
    // Creates a new project with a fresh document identity; throws if the name exists.
    files::Path create(const std::wstring& name,const Document& document) const;
    // Copies geometry/sketches into a new project with an independent identity.
    // Corrupt sources are rejected. The source file (and its backup) is never modified. A valid thumbnail sidecar
    // is copied byte-for-byte; a missing or invalid one is not inherited. If the
    // sidecar cannot be written the new project is removed and the call throws.
    files::Path copy(const files::Path& source,const std::wstring& newName) const;
    // Renames the project, its optional backup and its optional thumbnail
    // sidecar together; a stale sidecar at the target name counts as a conflict.
    files::Path rename(const files::Path& source,const std::wstring& newName) const;
    // Moves the project, its optional backup and its optional thumbnail sidecar
    // into the trash directory under one shared unique id.
    TrashEntry recycle(const files::Path& source) const;
    // Restores to the library root. When newName is empty the recorded name is used.
    // The trashed backup and thumbnail sidecar follow the project to the target name.
    files::Path restore(const files::Path& trashPath,const std::wstring& newName={}) const;
    // Opens only the primary. A backup must be explicitly selected as an independent copy.
    Document open(const files::Path& source,int* version=nullptr,bool* usedBackup=nullptr) const;
    // Permanently deletes one entry that must live directly inside trashDir(root)
    // (either its .rad3d payload or .json sidecar path). Removes the payload,
    // .bak, .thumb.bmp and sidecar metadata. Throws std::invalid_argument or
    // std::runtime_error for paths outside the trash folder (including active
    // projects) and leaves such files untouched.
    void permanentDelete(const files::Path& trashPath) const;
    // Permanently empties trashDir(root) payloads and their sidecars without
    // modifying any active project file in root.
    void emptyTrash() const;
private:
    files::Path folder;
};

files::Path defaultDataRoot();
files::Path defaultRoot();
bool validName(const std::wstring& name);
std::wstring normalizeName(const std::wstring& name);
files::Path backupFor(const files::Path& path);
files::Path trashDir(const files::Path& root);

// R20 project thumbnails are BMP sidecars stored beside the project file:
//   <project>.rad3d.thumb.bmp   (thumbnailFor(project) appends ".thumb.bmp")
// They are never embedded in the v7 archive and do not affect open/list/
// inspect/save semantics; an absent, empty or corrupt sidecar simply means
// "no thumbnail". The canonical payload is a 24-bit uncompressed
// BITMAPINFOHEADER BMP (54-byte header, BGR rows padded to 4 bytes, bottom-up
// unless the height is negative). The viewer writes 240x160 thumbnails.
files::Path thumbnailFor(const files::Path& projectPath);
// True when the sidecar exists as a regular file, is non-empty and passes the
// same structural BMP validation as writeThumbnail (magic "BM", exact declared
// and pixel-data size, 1..2048 pixels per side, 24 bits per pixel, BI_RGB).
bool hasThumbnail(const files::Path& projectPath);
// Validates a 24-bit uncompressed BMP and atomically writes it to
// thumbnailFor(projectPath) via files::writeAtomic. projectPath must name a
// ".rad3d" project file. Throws std::invalid_argument when the path or BMP
// bytes are invalid and std::runtime_error when the sidecar cannot be
// committed; an existing sidecar is left intact on failure.
void writeThumbnail(const files::Path& projectPath,const std::string& bmpBytes);

} // namespace rad3d::projects
