#pragma once
#include <rad3d/files.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace rad3d::recovery {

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
    // Loads the snapshot, falling back to its previous valid backup if needed.
    Document load(const Record& record) const;
    bool discard(const std::string& documentId) const;
private:
    files::Path folder;
};

files::Path defaultRoot();
bool validId(const std::string& id);

} // namespace rad3d::recovery
