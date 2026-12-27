#pragma once
#include <rad3d/document.hpp>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace rad3d::files {
using Path = std::filesystem::path;
struct SaveOptions {
    // When set, an existing destination must carry this exact revision (and
    // document id when provided). A missing destination may be recreated.
    std::optional<std::uint64_t> expectedRevision;
    std::optional<std::string> expectedDocumentId;
    bool mustNotExist=false;
    bool backup=true;
    // Optional plate recipe in mm: L,W,H[,X,Y,diameter[,radius]].
    std::vector<double> plate;
};
struct SaveReceipt {
    std::uint64_t revision=0;
    std::string documentId;
    bool backupWritten=false;
};
struct FileInfo {
    bool exists=false;
    bool valid=false;
    int schemaVersion=0;
    std::string documentId;
    std::uint64_t revision=0;
    std::uintmax_t bytes=0;
    std::string error;
};
SaveReceipt save(const Document&,const Path&,const SaveOptions& = {});
FileInfo inspect(const Path&);
// Atomic same-directory replacement of a small metadata/text file.
void writeAtomic(const Path&,const std::string& bytes);
// Atomically commits an already-written same-directory staging file into
// target after fsyncing its contents and syncing the parent directory.
void commitStagedFile(const Path& staged,const Path& target);
Document open(const Path&,int* version=nullptr,std::vector<double>* plate=nullptr);
int importFile(Document&,const Path&,double stlScale=1);
// id == 0 exports visible objects.
void exportFile(const Document&,const Path&,int id=0,bool fine=true);
// R20: export visible bodies (exact and reference meshes) with colors and
// materials as a 3MF package. Throws when no visible body exists.
void export3mf(const Document&,const Path&);
}
