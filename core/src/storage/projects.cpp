// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/projects.hpp>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rad3d::projects {
namespace {
constexpr std::size_t maxNameChars=120;
// APFS limits a single filename to 255 UTF-8 bytes (and may decompose Latin
// accents to NFD). 240 UTF-8 bytes still allows 80 CJK ideographs while keeping
// "<name>.rad3d" and its sidecars safely below the filesystem limit; longer
// names are rejected cleanly instead of failing mid-write or truncating silently.
constexpr std::size_t maxNameUtf8Bytes=240;

bool isTrimSpace(wchar_t c) {
    return c==L' ' || c==L'\t' || c==L'\r' || c==L'\n' || c==L'\f' || c==L'\v' ||
           c==0x00A0 || c==0x3000;
}

// Case-insensitive comparison used for project names and path components.
// CompareStringOrdinal gives Windows' own simple case folding; the fallback is
// ASCII-only case folding on other platforms.
int compareNames(const std::wstring& a,const std::wstring& b) {
#ifdef _WIN32
    if (a.size()<=0x7fffffffu && b.size()<=0x7fffffffu) {
        int result=CompareStringOrdinal(a.data(),static_cast<int>(a.size()),
                                        b.data(),static_cast<int>(b.size()),TRUE);
        if (result==CSTR_LESS_THAN) return -1;
        if (result==CSTR_EQUAL) return 0;
        if (result==CSTR_GREATER_THAN) return 1;
    }
#endif
    auto fold=[](wchar_t c) {
        return (c>=L'A' && c<=L'Z') ? static_cast<wchar_t>(c-L'A'+L'a') : c;
    };
    auto n=std::min(a.size(),b.size());
    for (std::size_t i=0;i<n;++i) {
        auto x=fold(a[i]),y=fold(b[i]);
        if (x!=y) return x<y ? -1 : 1;
    }
    if (a.size()==b.size()) return 0;
    return a.size()<b.size() ? -1 : 1;
}

bool sameName(const std::wstring& a,const std::wstring& b) {
    return compareNames(a,b)==0;
}

bool isReservedName(const std::wstring& name) {
    // Windows device names stay reserved when an extension or trailing spaces
    // are appended ("CON", "con.txt", "NUL .rad3d").
    std::wstring base;
    for (wchar_t c:name) {
        if (c==L'.') break;
        if (c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
        base.push_back(c);
    }
    while (!base.empty() && base.back()==L' ') base.pop_back();
    if (base==L"con" || base==L"prn" || base==L"aux" || base==L"nul") return true;
    if (base.size()==4 && (base.compare(0,3,L"com")==0 || base.compare(0,3,L"lpt")==0) &&
        base[3]>=L'1' && base[3]<=L'9')
        return true;
    return false;
}

// Encodes validated UTF-16 as UTF-8. Callers only pass names that already
// passed validName, so unpaired surrogates cannot reach this function.
std::string toUtf8(const std::wstring& text) {
    std::string out;
    out.reserve(text.size()*3);
    for (std::size_t i=0;i<text.size();++i) {
        std::uint32_t cp=static_cast<std::uint32_t>(text[i]);
#ifdef _WIN32
        if (cp>=0xD800u && cp<=0xDBFFu && i+1<text.size()) {
            cp=0x10000u+((cp-0xD800u)<<10)+(static_cast<std::uint32_t>(text[i+1])-0xDC00u);
            ++i;
        }
#endif
        if (cp<0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp<0x800u) {
            out.push_back(static_cast<char>(0xC0u|(cp>>6)));
            out.push_back(static_cast<char>(0x80u|(cp&0x3Fu)));
        } else if (cp<0x10000u) {
            out.push_back(static_cast<char>(0xE0u|(cp>>12)));
            out.push_back(static_cast<char>(0x80u|((cp>>6)&0x3Fu)));
            out.push_back(static_cast<char>(0x80u|(cp&0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u|(cp>>18)));
            out.push_back(static_cast<char>(0x80u|((cp>>12)&0x3Fu)));
            out.push_back(static_cast<char>(0x80u|((cp>>6)&0x3Fu)));
            out.push_back(static_cast<char>(0x80u|(cp&0x3Fu)));
        }
    }
    return out;
}

files::Path::string_type resolvedNative(const files::Path& path) {
    std::error_code error;
#ifdef _WIN32
    auto input=path.empty() ? files::Path(L".") : path;
#else
    auto input=path.empty() ? files::Path(".") : path;
#endif
    auto resolved=std::filesystem::weakly_canonical(input,error);
    if (error) {
        error.clear();
        resolved=std::filesystem::absolute(input,error);
        if (error) resolved=input;
        resolved=resolved.lexically_normal();
    }
    return resolved.native();
}

bool samePath(const files::Path& a,const files::Path& b) {
#ifdef _WIN32
    return sameName(resolvedNative(a),resolvedNative(b));
#else
    return resolvedNative(a)==resolvedNative(b);
#endif
}

bool isRegular(const files::Path& path) {
    std::error_code error;
    bool regular=std::filesystem::is_regular_file(path,error);
    return regular && !error;
}

bool pathExists(const files::Path& path) {
    std::error_code error;
    bool exists=std::filesystem::exists(path,error);
    if (error) throw std::runtime_error("Cannot inspect project folder");
    return exists;
}

bool pathExistsQuiet(const files::Path& path) {
    std::error_code error;
    return std::filesystem::exists(path,error) && !error;
}

bool isProjectFile(const files::Path& path) {
    return !path.filename().empty() && sameName(path.extension().wstring(),L".rad3d");
}

template<class F> void forEachChild(const files::Path& directory,F&& visit) {
    std::error_code error;
    std::filesystem::directory_iterator it(directory,error),end;
    if (error) return;
    for (; it!=end; it.increment(error)) {
        if (error) break;
        visit(it->path());
    }
}

int activeNameTaken(const files::Path& root,const std::wstring& name,
                    const files::Path* ignore=nullptr) {
    int found=0;
    forEachChild(root,[&](const files::Path& path) {
        if (found || !isRegular(path) || !isProjectFile(path)) return;
        if (ignore && samePath(path,*ignore)) return;
        if (sameName(path.stem().wstring(),name)) found=1;
    });
    return found;
}

std::wstring requireActiveSource(const files::Path& root,const files::Path& source,
                                 const char* action) {
    if (!isRegular(source))
        throw std::runtime_error(std::string(action)+": project file does not exist or is not a regular file");
    if (!isProjectFile(source))
        throw std::runtime_error(std::string(action)+": not an active project file");
    if (!samePath(source.parent_path(),root))
        throw std::runtime_error(std::string(action)+": project is outside the active library root");
    return source.stem().wstring();
}

void ensureNameAvailable(const files::Path& root,const std::wstring& name) {
    auto target=root/(name+L".rad3d");
    // A stale "<name>.rad3d.bak" without a main file is treated as a collision
    // too: a new project must never inherit an unrelated backup.
    // The same applies to an orphaned thumbnail sidecar.
    if (pathExists(target) || pathExists(backupFor(target)) || pathExists(thumbnailFor(target)) ||
        activeNameTaken(root,name))
        throw std::runtime_error("Project name already exists: "+toUtf8(name));
}

Document freshCopy(const Document& document) {
    for (int attempt=0;attempt<4;++attempt) {
        auto fresh=Document::restore(document.bodies(),document.nextBodyId(),
                                     document.sketches(),document.nextSketchId(),{},0,
                                     document.featureFloor(),document.elementFloor());
        if (document.hasFeatureHistory()) fresh.setFeatureHistory(document.featureHistory());
        if (!fresh.documentId().empty() && fresh.documentId()!=document.documentId()) return fresh;
    }
    throw std::runtime_error("Cannot allocate a new document identity");
}

std::int64_t unixNow() {
    auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return seconds<0 ? 0 : static_cast<std::int64_t>(seconds);
}

std::int64_t toUnix(std::filesystem::file_time_type writeTime) {
    auto fileNow=std::filesystem::file_time_type::clock::now();
    auto systemNow=std::chrono::system_clock::now();
    auto offset=std::chrono::duration_cast<std::chrono::system_clock::duration>(writeTime-fileNow);
    auto seconds=std::chrono::duration_cast<std::chrono::seconds>((systemNow+offset).time_since_epoch()).count();
    return seconds<0 ? 0 : static_cast<std::int64_t>(seconds);
}

std::string encodeSidecar(const std::wstring& name,std::int64_t deletedAt) {
    auto encoded=toUtf8(name);
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    writer.StartObject();
    writer.Key("name");
    writer.String(encoded.data(),static_cast<rapidjson::SizeType>(encoded.size()));
    writer.Key("deletedAt");
    writer.Int64(deletedAt);
    writer.EndObject();
    return std::string(buffer.GetString(),buffer.GetSize());
}

bool readSidecar(const files::Path& sidecar,std::wstring& name,std::int64_t& deletedAt) {
    constexpr std::uintmax_t limit=64u*1024u;
    std::error_code error;
    auto size=std::filesystem::file_size(sidecar,error);
    if (error || size==0 || size>limit) return false;
    std::ifstream in(sidecar,std::ios::binary);
    if (!in) return false;
    std::string text(static_cast<std::size_t>(size),'\0');
    in.read(text.data(),static_cast<std::streamsize>(text.size()));
    if (!in || static_cast<std::uintmax_t>(in.gcount())!=size) return false;
    rapidjson::Document json;
    json.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag>(
        text.data(),text.size());
    if (json.HasParseError() || !json.IsObject()) return false;
    auto nameIt=json.FindMember("name");
    auto timeIt=json.FindMember("deletedAt");
    if (nameIt==json.MemberEnd() || timeIt==json.MemberEnd()) return false;
    if (!nameIt->value.IsString() || nameIt->value.GetStringLength()==0) return false;
    if (!timeIt->value.IsInt64()) return false;
    std::string raw(nameIt->value.GetString(),nameIt->value.GetStringLength());
    if (raw.find('\0')!=std::string::npos) return false;
    try {
        auto decoded=files::Path(std::u8string(raw.begin(),raw.end())).wstring();
        name=normalizeName(decoded);
    } catch (...) {
        return false;
    }
    if (!validName(name)) return false;
    deletedAt=timeIt->value.GetInt64();
    return true;
}

void moveFile(const files::Path& from,const files::Path& to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(),to.c_str(),0)) {
        std::error_code error(static_cast<int>(GetLastError()),std::system_category());
        throw std::runtime_error("移动或重命名工程失败: "+error.message());
    }
#else
    std::error_code error;
    std::filesystem::rename(from,to,error);
    if (error) {
        if (error==std::errc::filename_too_long)
            throw std::runtime_error("移动或重命名工程失败: 文件名超出文件系统长度上限");
        throw std::runtime_error("移动或重命名工程失败: "+error.message());
    }
#endif
}

std::wstring makeTrashId(const files::Path& directory) {
    static std::atomic<std::uint64_t> sequence{0};
    auto millis=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    for (int attempt=0;attempt<256;++attempt) {
        std::uint64_t entropy=0;
        try {
            std::random_device random;
            entropy=(static_cast<std::uint64_t>(random())<<32)|static_cast<std::uint64_t>(random());
        } catch (...) {
            entropy=0;
        }
        auto seq=sequence.fetch_add(1)+1;
        auto salt=entropy^(seq*0x9e3779b97f4a7c15ULL)^
                  (static_cast<std::uint64_t>(millis)*0xbf58476d1ce4e5b9ULL);
        std::wostringstream out;
        out<<static_cast<long long>(millis)<<L'-'<<std::hex<<(salt&0xffffffffULL);
        if (attempt>0) out<<L'-'<<std::dec<<attempt;
        auto id=out.str();
        std::error_code error;
        auto main=directory/(id+L".rad3d");
        if (std::filesystem::exists(main,error) || error) continue;
        if (std::filesystem::exists(backupFor(main),error) || error) continue;
        if (std::filesystem::exists(thumbnailFor(main),error) || error) continue;
        if (std::filesystem::exists(directory/(id+L".json"),error) || error) continue;
        return id;
    }
    throw std::runtime_error("Cannot allocate a unique trash identifier");
}

// ---- R20 thumbnail sidecar helpers -------------------------------------
constexpr std::uint32_t maxThumbnailDimension=2048;
constexpr std::uintmax_t maxThumbnailBytes=16u*1024u*1024u;

std::uint16_t little16(const std::string& bytes,std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset])) |
        static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset+1])<<8));
}

std::uint32_t little32(const std::string& bytes,std::size_t offset) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+1]))<<8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+2]))<<16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+3]))<<24);
}

std::int32_t signed32(std::uint32_t raw) {
    if (raw<=0x7fffffffu) return static_cast<std::int32_t>(raw);
    return -static_cast<std::int32_t>(~raw)-1;
}

// Structural validation shared by writeThumbnail() and hasThumbnail(). Only
// uncompressed 24-bit BMPs with a BITMAPINFOHEADER-or-later header are accepted.
// The declared file size, pixel offset and padded pixel data must match the
// buffer exactly, so truncated files, trailing garbage and impossible
// dimensions are all rejected before any sidecar is written or reported.
bool validThumbnailBytes(const std::string& bytes) {
    if (bytes.size()<54 || bytes.size()>maxThumbnailBytes) return false;
    if (bytes[0]!='B' || bytes[1]!='M') return false;
    if (little32(bytes,2)!=bytes.size()) return false;
    if (little32(bytes,6)!=0) return false; // reserved fields
    const auto pixelOffset=little32(bytes,10);
    const auto headerSize=little32(bytes,14);
    if (headerSize<40 || pixelOffset<14u+headerSize || pixelOffset>bytes.size()) return false;
    const auto width=signed32(little32(bytes,18));
    const auto height=signed32(little32(bytes,22));
    if (width<1 || width>static_cast<std::int32_t>(maxThumbnailDimension) || height==0) return false;
    const std::int64_t rows=height<0 ? -static_cast<std::int64_t>(height) : static_cast<std::int64_t>(height);
    if (rows<1 || rows>static_cast<std::int64_t>(maxThumbnailDimension)) return false;
    if (little16(bytes,26)!=1) return false; // colour planes
    if (little16(bytes,28)!=24) return false; // 24 bits per pixel
    if (little32(bytes,30)!=0) return false; // BI_RGB (uncompressed)
    const std::uint64_t rowBytes=((static_cast<std::uint64_t>(width)*3u+3u)/4u)*4u;
    const std::uint64_t pixels=rowBytes*static_cast<std::uint64_t>(rows);
    if (pixels>maxThumbnailBytes) return false;
    if (static_cast<std::uint64_t>(pixelOffset)+pixels!=bytes.size()) return false;
    const auto imageSize=little32(bytes,34);
    if (imageSize!=0 && imageSize!=pixels) return false;
    return true;
}

bool readThumbnailFile(const files::Path& path,std::string& bytes) {
    bytes.clear();
    std::error_code error;
    if (!std::filesystem::is_regular_file(path,error) || error) return false;
    error.clear();
    const auto size=std::filesystem::file_size(path,error);
    if (error || size<54 || size>maxThumbnailBytes) return false;
    std::ifstream in(path,std::ios::binary);
    if (!in) return false;
    std::string data(static_cast<std::size_t>(size),'\0');
    in.read(data.data(),static_cast<std::streamsize>(data.size()));
    if (!in || static_cast<std::uintmax_t>(in.gcount())!=size) return false;
    if (!validThumbnailBytes(data)) return false;
    bytes=std::move(data);
    return true;
}
} // namespace

Library::Library(files::Path root)
    : folder(root.empty()?defaultRoot():std::move(root)) {}

files::Path Library::ensure() const {
    std::error_code error;
    std::filesystem::create_directories(folder,error);
    if (error) throw std::runtime_error("Cannot create project folder: "+error.message());
    error.clear();
    std::filesystem::create_directories(trashDir(folder),error);
    if (error) throw std::runtime_error("Cannot create trash folder: "+error.message());
    return folder;
}

std::vector<Project> Library::list() const {
    std::vector<Project> items;
    std::error_code error;
    if (!std::filesystem::is_directory(folder,error) || error) return items;
    forEachChild(folder,[&](const files::Path& entry) {
        try {
            if (!isRegular(entry) || !isProjectFile(entry)) return;
            auto path=folder/entry.filename();
            Project item;
            item.name=path.stem().wstring();
            item.path=path;
            auto info=files::inspect(path);
            item.valid=info.valid;
            item.schemaVersion=info.schemaVersion;
            item.revision=info.revision;
            item.bytes=info.bytes;
            item.error=info.error;
            std::error_code timeError;
            auto writeTime=std::filesystem::last_write_time(path,timeError);
            item.modifiedUnix=timeError ? 0 : toUnix(writeTime);
            auto backup=backupFor(path);
            if (!info.unsupported && !info.documentId.empty() && isRegular(backup) &&
                !std::filesystem::is_symlink(backup)) {
                try {
                    auto candidate=files::open(backup);
                    candidate.requireDeliverableHistory();
                    item.backupAvailable=candidate.documentId()==info.documentId;
                } catch (...) { item.backupAvailable=false; }
            }
            item.hasThumbnail=hasThumbnail(path);
            items.push_back(std::move(item));
        } catch (const std::exception&) {
            // Skip entries whose names/metadata cannot be represented safely.
        }
    });
    std::sort(items.begin(),items.end(),[](const Project& a,const Project& b) {
        if (a.modifiedUnix!=b.modifiedUnix) return a.modifiedUnix>b.modifiedUnix;
        int order=compareNames(a.name,b.name);
        if (order!=0) return order<0;
        return a.name<b.name;
    });
    return items;
}

std::vector<TrashEntry> Library::trash() const {
    std::vector<TrashEntry> items;
    auto directory=trashDir(folder);
    std::error_code error;
    if (!std::filesystem::is_directory(directory,error) || error) return items;
    forEachChild(directory,[&](const files::Path& entry) {
        try {
            if (!isRegular(entry)) return;
            if (!sameName(entry.extension().wstring(),L".json")) return;
            std::wstring name;
            std::int64_t deletedAt=0;
            if (!readSidecar(entry,name,deletedAt)) return;
            auto projectPath=directory/(entry.stem().wstring()+L".rad3d");
            auto backupPath=backupFor(projectPath);
            bool mainExists=isRegular(projectPath);
            bool backupExists=isRegular(backupPath);
            if (!mainExists && !backupExists) return;
            TrashEntry item;
            item.name=name;
            item.path=projectPath;
            item.deletedUnix=deletedAt;
            item.bytes=0;
            std::error_code sizeError;
            auto payload=mainExists ? projectPath : backupPath;
            auto size=std::filesystem::file_size(payload,sizeError);
            if (!sizeError) item.bytes=size;
            item.backupAvailable=files::inspect(backupPath).valid;
            item.hasThumbnail=hasThumbnail(projectPath);
            items.push_back(std::move(item));
        } catch (const std::exception&) {
            // Ignore malformed individual trash sidecars/entries.
        }
    });
    std::sort(items.begin(),items.end(),[](const TrashEntry& a,const TrashEntry& b) {
        if (a.deletedUnix!=b.deletedUnix) return a.deletedUnix>b.deletedUnix;
        int order=compareNames(a.name,b.name);
        if (order!=0) return order<0;
        return a.path.wstring()<b.path.wstring();
    });
    return items;
}

files::Path Library::create(const std::wstring& rawName,const Document& document) const {
    auto name=normalizeName(rawName);
    if (!validName(name)) throw std::invalid_argument("Invalid project name");
    document.requireDeliverableHistory();
    ensure();
    ensureNameAvailable(folder,name);
    auto target=folder/(name+L".rad3d");
    auto fresh=freshCopy(document);
    files::SaveOptions options;
    options.mustNotExist=true;
    options.backup=false;
    files::save(fresh,target,options);
    return target;
}

files::Path Library::copy(const files::Path& source,const std::wstring& rawName) const {
    auto name=normalizeName(rawName);
    if (!validName(name)) throw std::invalid_argument("Invalid project name");
    // Copy only the explicitly selected primary.
    auto opened=open(source);
    // A valid diagnostic archive is not a corrupted file. Do not substitute
    // an older backup or publish its stale geometry under a new identity.
    opened.requireDeliverableHistory();
    std::string thumbnail;
    const bool sourceHasThumbnail=readThumbnailFile(thumbnailFor(source),thumbnail);
    ensure();
    ensureNameAvailable(folder,name);
    auto target=folder/(name+L".rad3d");
    auto fresh=freshCopy(opened);
    files::SaveOptions options;
    options.mustNotExist=true;
    options.backup=false;
    files::save(fresh,target,options);
    if (sourceHasThumbnail) {
        try {
            writeThumbnail(target,thumbnail);
        } catch (const std::exception& error) {
            // The new project must not survive without the source thumbnail
            // when the source had a valid one: roll the copy back best-effort.
            std::error_code cleanup;
            std::filesystem::remove(thumbnailFor(target),cleanup);
            cleanup.clear();
            std::filesystem::remove(target,cleanup);
            throw std::runtime_error("Cannot copy project thumbnail: "+std::string(error.what()));
        }
    }
    return target;
}

files::Path Library::rename(const files::Path& source,const std::wstring& rawName) const {
    auto normalized=normalizeName(rawName);
    if (!validName(normalized)) throw std::invalid_argument("Invalid project name");
    auto sourceName=requireActiveSource(folder,source,"Rename project");
    auto target=folder/(normalized+L".rad3d");
    auto sourceBackup=backupFor(source);
    auto targetBackup=backupFor(target);
    auto sourceThumbnail=thumbnailFor(source);
    auto targetThumbnail=thumbnailFor(target);
    bool hasBackup=isRegular(sourceBackup);
    if (pathExistsQuiet(sourceBackup) && !hasBackup)
        throw std::runtime_error("Rename project: backup path is not a regular file");
    bool hasThumbnailFile=isRegular(sourceThumbnail);
    if (pathExistsQuiet(sourceThumbnail) && !hasThumbnailFile)
        throw std::runtime_error("Rename project: thumbnail path is not a regular file");

    if (sameName(sourceName,normalized)) {
        // Same name, possibly with different letter case: no-op or case-only
        // rename. The target may legitimately resolve to the source itself.
        if (pathExists(targetBackup) && !samePath(targetBackup,sourceBackup))
            throw std::runtime_error("Project name already exists: "+toUtf8(normalized));
        if (pathExists(targetThumbnail) && !samePath(targetThumbnail,sourceThumbnail))
            throw std::runtime_error("Project name already exists: "+toUtf8(normalized));
        if (activeNameTaken(folder,normalized,&source))
            throw std::runtime_error("Project name already exists: "+toUtf8(normalized));
        if (source.filename().wstring()==target.filename().wstring()) return target;
        moveFile(source,target);
        bool backupMoved=false, thumbnailMoved=false;
        try {
            if (hasBackup) {
                moveFile(sourceBackup,targetBackup);
                backupMoved=true;
            }
            if (hasThumbnailFile) {
                moveFile(sourceThumbnail,targetThumbnail);
                thumbnailMoved=true;
            }
        } catch (...) {
            if (thumbnailMoved) { try { moveFile(targetThumbnail,sourceThumbnail); } catch (...) {} }
            if (backupMoved) { try { moveFile(targetBackup,sourceBackup); } catch (...) {} }
            try { moveFile(target,source); } catch (...) {}
            throw;
        }
        return target;
    }

    if (pathExists(target) || pathExists(targetBackup) || pathExists(targetThumbnail) ||
        activeNameTaken(folder,normalized,&source))
        throw std::runtime_error("Project name already exists: "+toUtf8(normalized));
    moveFile(source,target);
    bool backupMoved=false, thumbnailMoved=false;
    try {
        if (hasBackup) {
            moveFile(sourceBackup,targetBackup);
            backupMoved=true;
        }
        if (hasThumbnailFile) {
            moveFile(sourceThumbnail,targetThumbnail);
            thumbnailMoved=true;
        }
    } catch (...) {
        if (thumbnailMoved) { try { moveFile(targetThumbnail,sourceThumbnail); } catch (...) {} }
        if (backupMoved) { try { moveFile(targetBackup,sourceBackup); } catch (...) {} }
        try { moveFile(target,source); } catch (...) {}
        throw;
    }
    return target;
}

TrashEntry Library::recycle(const files::Path& source) const {
    auto name=normalizeName(requireActiveSource(folder,source,"Recycle project"));
    if (!validName(name))
        throw std::runtime_error("Recycle project: project name is not valid");
    auto directory=trashDir(folder);
    std::error_code error;
    std::filesystem::create_directories(directory,error);
    if (error) throw std::runtime_error("Cannot create trash folder: "+error.message());
    auto id=makeTrashId(directory);
    auto trashed=directory/(id+L".rad3d");
    auto trashedBackup=backupFor(trashed);
    auto trashedThumbnail=thumbnailFor(trashed);
    auto sidecar=directory/(id+L".json");
    auto sourceBackup=backupFor(source);
    auto sourceThumbnail=thumbnailFor(source);
    bool hasBackup=isRegular(sourceBackup);
    if (pathExistsQuiet(sourceBackup) && !hasBackup)
        throw std::runtime_error("Recycle project: backup path is not a regular file");
    bool hasThumbnailFile=isRegular(sourceThumbnail);
    if (pathExistsQuiet(sourceThumbnail) && !hasThumbnailFile)
        throw std::runtime_error("Recycle project: thumbnail path is not a regular file");
    auto deletedAt=unixNow();
    moveFile(source,trashed);
    bool backupMoved=false, thumbnailMoved=false;
    try {
        if (hasBackup) {
            moveFile(sourceBackup,trashedBackup);
            backupMoved=true;
        }
        if (hasThumbnailFile) {
            moveFile(sourceThumbnail,trashedThumbnail);
            thumbnailMoved=true;
        }
        files::writeAtomic(sidecar,encodeSidecar(name,deletedAt));
    } catch (...) {
        if (thumbnailMoved) {
            try { moveFile(trashedThumbnail,sourceThumbnail); } catch (...) {}
        }
        if (backupMoved) {
            try { moveFile(trashedBackup,sourceBackup); } catch (...) {}
        }
        std::error_code cleanup;
        std::filesystem::remove(sidecar,cleanup);
        try { moveFile(trashed,source); } catch (...) {}
        throw;
    }
    TrashEntry entry;
    entry.name=name;
    entry.path=trashed;
    entry.deletedUnix=deletedAt;
    auto size=std::filesystem::file_size(trashed,error);
    entry.bytes=error ? 0 : size;
    entry.backupAvailable=files::inspect(trashedBackup).valid;
    entry.hasThumbnail=hasThumbnail(trashed);
    return entry;
}

files::Path Library::restore(const files::Path& trashPath,const std::wstring& newName) const {
    auto directory=trashDir(folder);
    auto mainPath=trashPath;
    // Accept either the payload path returned by recycle()/trash() or its
    // JSON sidecar; both identify the same entry.
    if (sameName(trashPath.extension().wstring(),L".json")) {
        auto stem=trashPath.stem().wstring();
        if (stem.empty()) throw std::runtime_error("Invalid trash entry");
        mainPath=trashPath.parent_path()/(stem+L".rad3d");
    }
    if (!sameName(mainPath.extension().wstring(),L".rad3d") || mainPath.stem().empty())
        throw std::runtime_error("Invalid trash entry");
    if (!samePath(mainPath.parent_path(),directory))
        throw std::runtime_error("Invalid trash entry: not in the library trash");
    auto sidecarPath=directory/(mainPath.stem().wstring()+L".json");
    std::wstring recorded;
    std::int64_t deletedAt=0;
    if (!readSidecar(sidecarPath,recorded,deletedAt))
        throw std::runtime_error("Invalid trash entry: missing or unreadable metadata");
    auto display=normalizeName(recorded);
    if (!newName.empty()) {
        display=normalizeName(newName);
        if (!validName(display)) throw std::invalid_argument("Invalid project name");
    }
    if (!validName(display))
        throw std::runtime_error("Invalid trash entry: recorded project name is not valid");
    auto trashedBackup=backupFor(mainPath);
    auto trashedThumbnail=thumbnailFor(mainPath);
    bool hasMain=isRegular(mainPath);
    bool hasBackup=isRegular(trashedBackup);
    if (!hasMain && !hasBackup)
        throw std::runtime_error("Invalid trash entry: project files are missing");
    bool hasThumbnailFile=isRegular(trashedThumbnail);
    if (pathExistsQuiet(trashedThumbnail) && !hasThumbnailFile)
        throw std::runtime_error("Invalid trash entry: thumbnail path is not a regular file");

    ensure();
    auto target=folder/(display+L".rad3d");
    auto targetBackup=backupFor(target);
    auto targetThumbnail=thumbnailFor(target);
    if (pathExists(target) || pathExists(targetBackup) || pathExists(targetThumbnail) ||
        activeNameTaken(folder,display))
        throw std::runtime_error("Project name already exists: "+toUtf8(display));

    if (hasMain) {
        moveFile(mainPath,target);
        bool backupMoved=false, thumbnailMoved=false;
        try {
            if (hasBackup) {
                moveFile(trashedBackup,targetBackup);
                backupMoved=true;
            }
            if (hasThumbnailFile) {
                moveFile(trashedThumbnail,targetThumbnail);
                thumbnailMoved=true;
            }
        } catch (...) {
            if (thumbnailMoved) { try { moveFile(targetThumbnail,trashedThumbnail); } catch (...) {} }
            if (backupMoved) { try { moveFile(targetBackup,trashedBackup); } catch (...) {} }
            try { moveFile(target,mainPath); } catch (...) {}
            throw;
        }
    } else {
        // Only the backup survived: promote it so the restored project is usable.
        moveFile(trashedBackup,target);
        if (hasThumbnailFile) {
            try {
                moveFile(trashedThumbnail,targetThumbnail);
            } catch (...) {
                try { moveFile(target,trashedBackup); } catch (...) {}
                throw;
            }
        }
    }
    std::error_code cleanup;
    std::filesystem::remove(sidecarPath,cleanup);
    return target;
}

Document Library::open(const files::Path& source,int* version,bool* usedBackup) const {
    if (version) *version=0;
    if (usedBackup) *usedBackup=false;
    return files::open(source,version);
}

void Library::permanentDelete(const files::Path& trashPath) const {
    if (trashPath.empty())
        throw std::invalid_argument("Permanent delete: empty trash path");
    const auto directory=trashDir(folder);
    auto mainPath=trashPath;
    if (sameName(trashPath.extension().wstring(),L".json")) {
        const auto stem=trashPath.stem().wstring();
        if (stem.empty() || stem==L"." || stem==L".." || stem.find(L'/')!=std::wstring::npos ||
            stem.find(L'\\')!=std::wstring::npos)
            throw std::runtime_error("Invalid trash entry for permanent delete");
        mainPath=trashPath.parent_path()/(stem+L".rad3d");
    }
    if (!sameName(mainPath.extension().wstring(),L".rad3d") || mainPath.stem().empty())
        throw std::runtime_error("Invalid trash entry for permanent delete");
    if (mainPath.filename().wstring()!=mainPath.stem().wstring()+L".rad3d" &&
        compareNames(mainPath.filename().wstring(),mainPath.stem().wstring()+L".rad3d")!=0)
        throw std::runtime_error("Invalid trash entry filename");
    // Canonical parent must be the trash directory itself, never the active
    // library root, a parent directory or a symlink pointing elsewhere.
    if (!samePath(mainPath.parent_path(),directory) || samePath(mainPath.parent_path(),folder))
        throw std::runtime_error("Permanent delete refused: path is not inside the library trash");
    std::error_code ec;
    if (std::filesystem::is_directory(mainPath,ec) || ec)
        throw std::runtime_error("Permanent delete refused: target is not a regular project file");
    ec.clear();
    if (!std::filesystem::is_regular_file(mainPath,ec) || ec)
        throw std::runtime_error("Permanent delete refused: trashed project file does not exist");
    ec.clear();
    std::filesystem::remove(mainPath,ec);
    if (ec) throw std::runtime_error("永久删除回收站工程失败: "+ec.message());
    auto removeQuiet=[](const files::Path& target) {
        std::error_code cleanup;
        if (!std::filesystem::is_directory(target,cleanup))
            std::filesystem::remove(target,cleanup);
    };
    removeQuiet(backupFor(mainPath));
    removeQuiet(thumbnailFor(mainPath));
    removeQuiet(directory/(mainPath.stem().wstring()+L".json"));
}

void Library::emptyTrash() const {
    const auto directory=trashDir(folder);
    std::error_code ec;
    if (!std::filesystem::is_directory(directory,ec) || ec) return;
    std::vector<files::Path> payloads;
    forEachChild(directory,[&](const files::Path& entry) {
        std::error_code entryError;
        if (!std::filesystem::is_regular_file(entry,entryError) || entryError) return;
        if (sameName(entry.extension().wstring(),L".rad3d"))
            payloads.push_back(directory/entry.filename());
    });
    for (const auto& path:payloads) permanentDelete(path);
    // Also clear orphaned sidecars left directly in trash without a payload.
    forEachChild(directory,[&](const files::Path& entry) {
        std::error_code entryError;
        if (!std::filesystem::is_regular_file(entry,entryError) || entryError) return;
        if (!sameName(entry.extension().wstring(),L".json")) return;
        const auto sidecarPath=directory/entry.filename();
        if (!samePath(sidecarPath.parent_path(),directory)) return;
        std::error_code cleanup;
        std::filesystem::remove(sidecarPath,cleanup);
    });
}

files::Path defaultDataRoot() {
#ifdef _WIN32
    DWORD required=GetEnvironmentVariableW(L"LOCALAPPDATA",nullptr,0);
    if (required>1) {
        std::wstring value(required,L'\0');
        DWORD written=GetEnvironmentVariableW(L"LOCALAPPDATA",value.data(),required);
        if (written>0 && written<required) {
            value.resize(written);
            return files::Path(value)/L"Rad3D";
        }
    }
#else
    if (const char* local=std::getenv("LOCALAPPDATA"); local && *local)
        return files::Path(std::string(local))/L"Rad3D";
#endif
    return std::filesystem::temp_directory_path()/L"Rad3D";
}

files::Path defaultRoot() { return defaultDataRoot()/L"projects"; }

files::Path backupFor(const files::Path& path) {
    auto backup=path;
    backup+=L".bak";
    return backup;
}

files::Path trashDir(const files::Path& root) { return root/L"trash"; }

files::Path thumbnailFor(const files::Path& projectPath) {
    auto thumbnail=projectPath;
    thumbnail+=L".thumb.bmp";
    return thumbnail;
}

bool hasThumbnail(const files::Path& projectPath) {
    std::string bytes;
    return readThumbnailFile(thumbnailFor(projectPath),bytes);
}

void writeThumbnail(const files::Path& projectPath,const std::string& bmpBytes) {
    if (!isProjectFile(projectPath))
        throw std::invalid_argument("Invalid project path for thumbnail");
    if (!validThumbnailBytes(bmpBytes))
        throw std::invalid_argument("Invalid thumbnail BMP data");
    files::writeAtomic(thumbnailFor(projectPath),bmpBytes);
}

bool validName(const std::wstring& raw) {
    auto name=normalizeName(raw);
    if (name.empty() || name==L"." || name==L"..") return false;
    if (name.back()==L'.' || name.back()==L' ') return false;
    std::size_t characters=0;
    for (std::size_t i=0;i<name.size();++i) {
        wchar_t c=name[i];
        if (c==L'\0') return false;
#ifdef _WIN32
        if (c>=0xD800 && c<=0xDBFF) {
            if (i+1>=name.size() || name[i+1]<0xDC00 || name[i+1]>0xDFFF) return false;
            ++i;
            if (++characters>maxNameChars) return false;
            continue;
        }
        if (c>=0xDC00 && c<=0xDFFF) return false;
#else
        if ((c>=0xD800 && c<=0xDFFF) || static_cast<std::uint32_t>(c)>0x10FFFFu) return false;
#endif
        std::uint32_t cp=static_cast<std::uint32_t>(c);
        if (cp<0x20u || cp==0x7Fu || (cp>=0x80u && cp<=0x9Fu)) return false;
        switch (c) {
        case L'<': case L'>': case L':': case L'"': case L'/': case L'\\':
        case L'|': case L'?': case L'*':
            return false;
        default:
            break;
        }
        if (++characters>maxNameChars) return false;
    }
    if (characters==0 || isReservedName(name)) return false;
    if (toUtf8(name).size()>maxNameUtf8Bytes) return false;
    return true;
}

std::wstring normalizeName(const std::wstring& raw) {
    auto trim=[](const std::wstring& text) {
        std::size_t begin=0,end=text.size();
        while (begin<end && isTrimSpace(text[begin])) ++begin;
        while (end>begin && isTrimSpace(text[end-1])) --end;
        return text.substr(begin,end-begin);
    };
    constexpr wchar_t suffix[]=L".rad3d";
    constexpr std::size_t suffixLength=6;
    auto name=trim(raw);
    for (;;) {
        if (name.size()<suffixLength) break;
        bool matches=true;
        for (std::size_t i=0;i<suffixLength;++i) {
            wchar_t c=name[name.size()-suffixLength+i];
            if (c>=L'A' && c<=L'Z') c=static_cast<wchar_t>(c-L'A'+L'a');
            if (c!=suffix[i]) {
                matches=false;
                break;
            }
        }
        if (!matches) break;
        name=trim(name.substr(0,name.size()-suffixLength));
    }
    return name;
}

} // namespace rad3d::projects
