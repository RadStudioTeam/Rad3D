// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/document.hpp>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <stdexcept>

namespace rad3d::files {
using Path = std::filesystem::path;
struct UnsupportedVersion : std::runtime_error { using std::runtime_error::runtime_error; };
struct Baseline {
    std::string documentId;
    std::uint64_t revision=0;
    std::string saveId;
    bool operator==(const Baseline&) const = default;
};
std::optional<Baseline> baseline(const Document&);
void restoreBaseline(Document&,const std::optional<Baseline>&);
void saveDiagnosticCopy(const Document&,const Path&);
struct SaveOptions {
    // When set, an existing destination must carry this exact revision (and
    // document id when provided). A missing update destination is stale.
    std::optional<std::uint64_t> expectedRevision;
    std::optional<std::string> expectedDocumentId;
    bool mustNotExist=false;
    bool backup=true;
    // Optional plate recipe in mm: L,W,H[,X,Y,diameter[,radius]].
    std::vector<double> plate;
    bool checkpoint=false;
    std::optional<Baseline> expectedBaseline;
};
struct SaveReceipt {
    std::uint64_t revision=0;
    std::string documentId;
    bool backupWritten=false;
    std::string saveId;
};
struct FileInfo {
    bool exists=false;
    bool valid=false;
    int schemaVersion=0;
    std::string documentId;
    std::uint64_t revision=0;
    std::uintmax_t bytes=0;
    std::string error;
    std::string saveId;
    bool unsupported=false;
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
