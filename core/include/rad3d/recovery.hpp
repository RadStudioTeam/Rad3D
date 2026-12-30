// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/files.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace rad3d::recovery {

void saveCheckpoint(const Document&,const files::Path&,const std::vector<double>& plate={});
Document openCheckpoint(const files::Path&,const files::Path& original={},bool independent=false,
                        std::vector<double>* plate=nullptr);

struct Record {
    std::string documentId;
    std::wstring title;
    files::Path originalPath;
    files::Path snapshotPath;
    std::uint64_t revision=0;
    std::int64_t savedUnix=0;
    bool valid=false;
    bool backupAvailable=false;
    std::wstring error;
    std::string saveId;
};

// Autosave snapshots live outside manual project files. A snapshot is written
// atomically with a previous valid backup, then a small JSON sidecar records
// the original path/title/time. A process termination after save() leaves a
// candidate that a new Store can list and load.
class Store {
public:
    explicit Store(files::Path root={});
    const files::Path& root() const { return folder; }
    files::Path ensure() const;
    Record save(const Document& document,const files::Path& originalPath,const std::wstring& title) const;
    std::vector<Record> list() const;
    // Requires a matching checkpoint and sidecar. Never promotes a backup.
    Document load(const Record& record) const;
    bool discard(const std::string& documentId,const std::string& expectedSaveId={}) const;
private:
    files::Path folder;
};

files::Path defaultRoot();
bool validId(const std::string& id);

} // namespace rad3d::recovery
