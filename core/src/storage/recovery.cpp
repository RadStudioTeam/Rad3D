#include <rad3d/recovery.hpp>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rad3d::recovery {
namespace {
constexpr std::size_t maxSidecarBytes = 1024u * 1024u;
constexpr wchar_t fallbackTitle[] = L"恢复候选";
constexpr wchar_t snapshotSuffix[] = L".rad3d";
constexpr wchar_t backupSuffix[] = L".bak";
constexpr wchar_t lockSuffix[] = L".lock";
constexpr wchar_t sidecarSuffix[] = L".json";

// Document ids are restricted to ASCII letters, digits, '-' and '_' by validId,
// so pressing one into a file name can never escape the recovery folder.
std::wstring widenId(const std::string& id) {
    return std::wstring(id.begin(), id.end());
}

std::int64_t nowUnix() {
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

// Wall-clock fallback for snapshots whose sidecar is missing or unreadable.
// Returns 0 instead of guessing if the file clock cannot be converted.
std::int64_t fileTimeUnix(const files::Path& path) {
    std::error_code ec;
    auto stamp = std::filesystem::last_write_time(path, ec);
    if (ec) return 0;
#ifdef _WIN32
    auto system = std::chrono::clock_cast<std::chrono::system_clock>(stamp);
#else
    auto system = std::filesystem::file_time_type::clock::to_sys(stamp);
#endif
    auto seconds = std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
    return seconds > 0 ? static_cast<std::int64_t>(seconds) : 0;
}

// Sidecar strings are UTF-8 JSON strings. Invalid encodings, embedded NULs and
// unpaired surrogates are treated as absent instead of failing the whole list().
std::optional<std::wstring> decodeUtf8(std::string_view bytes) {
    if (bytes.empty() || bytes.find('\0') != std::string_view::npos) return std::nullopt;
    try {
        auto text = files::Path(std::u8string(bytes.begin(), bytes.end())).wstring();
        if (text.empty()) return std::nullopt;
        return text;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::string encodeUtf8(const std::wstring& text) {
    auto bytes = files::Path(text).u8string();
    return std::string(bytes.begin(), bytes.end());
}

files::Path backupPathFor(const files::Path& snapshot) {
    auto backup = snapshot;
    backup += backupSuffix;
    return backup;
}

files::Path lockPathFor(const files::Path& snapshot) {
    auto lock = snapshot;
    lock += lockSuffix;
    return lock;
}

files::Path snapshotPathFor(const files::Path& folder, const std::string& id) {
    return folder / (widenId(id) + snapshotSuffix);
}

files::Path sidecarPathFor(const files::Path& folder, const std::string& id) {
    return folder / (widenId(id) + sidecarSuffix);
}

struct Sidecar {
    std::wstring title;
    files::Path originalPath;
    std::optional<std::int64_t> savedUnix;
};

Sidecar readSidecar(const files::Path& path) {
    Sidecar result;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return result;
    auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > maxSidecarBytes) return result;
    std::string bytes(static_cast<std::size_t>(size), '\0');
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) return result;
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!in || static_cast<std::size_t>(in.gcount()) != bytes.size()) return result;
    }
    rapidjson::Document json;
    json.Parse<rapidjson::kParseValidateEncodingFlag | rapidjson::kParseIterativeFlag>(bytes.data(), bytes.size());
    if (json.HasParseError() || !json.IsObject()) return result;
    if (auto it = json.FindMember("title"); it != json.MemberEnd() && it->value.IsString()) {
        auto decoded = decodeUtf8(std::string_view(it->value.GetString(), it->value.GetStringLength()));
        if (decoded) result.title = std::move(*decoded);
    }
    if (auto it = json.FindMember("originalPath"); it != json.MemberEnd() && it->value.IsString()) {
        auto decoded = decodeUtf8(std::string_view(it->value.GetString(), it->value.GetStringLength()));
        if (decoded) result.originalPath = files::Path(*decoded);
    }
    if (auto it = json.FindMember("savedUnix"); it != json.MemberEnd() && it->value.IsInt64()) {
        result.savedUnix = it->value.GetInt64();
    }
    return result;
}

std::string encodeSidecar(const Document& document, const std::string& id, const files::Path& originalPath,
                          const std::wstring& title, std::int64_t savedUnix) {
    auto titleBytes = encodeUtf8(title);
    auto pathBytes = originalPath.u8string();
    std::string pathText(pathBytes.begin(), pathBytes.end());
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    writer.StartObject();
    writer.Key("documentId");
    writer.String(id.data(), static_cast<rapidjson::SizeType>(id.size()));
    writer.Key("title");
    writer.String(titleBytes.data(), static_cast<rapidjson::SizeType>(titleBytes.size()));
    writer.Key("originalPath");
    writer.String(pathText.data(), static_cast<rapidjson::SizeType>(pathText.size()));
    writer.Key("revision");
    writer.Uint64(document.revision());
    writer.Key("savedUnix");
    writer.Int64(savedUnix);
    writer.EndObject();
    return std::string(buffer.GetString(), buffer.GetSize());
}

std::wstring describe(const std::string& ascii) {
    return std::wstring(ascii.begin(), ascii.end());
}
}

files::Path defaultRoot() {
#ifdef _WIN32
    std::wstring base;
    DWORD needed = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1) {
        base.resize(needed);
        DWORD written = GetEnvironmentVariableW(L"LOCALAPPDATA", base.data(), needed);
        if (written > 0 && written < needed) {
            base.resize(written);
            if (!base.empty()) return files::Path(base) / L"Rad3D" / L"recovery";
        }
    }
#else
    if (const char* base = std::getenv("LOCALAPPDATA"); base && *base)
        return files::Path(base) / "Rad3D" / "recovery";
#endif
    std::error_code ec;
    auto temp = std::filesystem::temp_directory_path(ec);
    if (ec || temp.empty()) temp = files::Path(L".");
    return temp / L"Rad3D" / L"recovery";
}

bool validId(const std::string& id) {
    if (id.empty() || id.size() > 128) return false;
    return std::ranges::all_of(id, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
    });
}

Store::Store(files::Path root) : folder(root.empty() ? defaultRoot() : std::move(root)) {}

files::Path Store::ensure() const {
    std::error_code ec;
    if (std::filesystem::is_directory(folder, ec) && !ec) return folder;
    ec.clear();
    std::filesystem::create_directories(folder, ec);
    if (ec || !std::filesystem::is_directory(folder, ec))
        throw std::runtime_error("Cannot create recovery directory");
    return folder;
}

Record Store::save(const Document& document, const files::Path& originalPath, const std::wstring& title) const {
    const auto& id = document.documentId();
    if (!validId(id)) throw std::invalid_argument("Invalid recovery document id");
    auto target = ensure();
    auto snapshot = snapshotPathFor(target, id);
    auto backup = backupPathFor(snapshot);
    if (!originalPath.empty()) {
        std::error_code absError;
        auto absOriginal = std::filesystem::weakly_canonical(originalPath, absError);
        if (absError) { absError.clear(); absOriginal = std::filesystem::absolute(originalPath, absError).lexically_normal(); }
        auto absSnapshot = std::filesystem::weakly_canonical(snapshot, absError);
        if (absError) { absError.clear(); absSnapshot = std::filesystem::absolute(snapshot, absError).lexically_normal(); }
        if (!absError && absOriginal == absSnapshot)
            throw std::invalid_argument("Recovery snapshot must never overwrite the manual project file");
    }

    // files::save copies the previous primary into <snapshot>.bak before it
    // replaces it. When that previous primary is already unreadable, copying it
    // would destroy the last good backup, so drop the unusable primary (and an
    // equally unusable backup) first. files::save then sees no conflicting
    // destination and an existing valid backup simply stays in place.
    if (auto current = files::inspect(snapshot); current.exists && !current.valid) {
        std::error_code ec;
        std::filesystem::remove(snapshot, ec);
        if (!files::inspect(backup).valid) std::filesystem::remove(backup, ec);
    }

    files::SaveOptions options;
    options.backup = true;
    try {
        auto receipt = files::save(document, snapshot, options);
        if (receipt.documentId != id || receipt.revision != document.revision())
            throw std::runtime_error("Recovery snapshot verification failed");
        // An unknown/empty title is still shown as a usable candidate, both in the
        // sidecar and in the returned record.
        const std::wstring effectiveTitle = title.empty() ? std::wstring(fallbackTitle) : title;
        auto savedUnix = nowUnix();
        auto sidecar = sidecarPathFor(target, id);
        auto bytes = encodeSidecar(document, id, originalPath, effectiveTitle, savedUnix);
        files::writeAtomic(sidecar, bytes);

        Record record;
        record.documentId = id;
        record.title = effectiveTitle;
        record.originalPath = originalPath;
        record.snapshotPath = snapshot;
        record.revision = document.revision();
        record.savedUnix = savedUnix;
        record.valid = true;
        record.backupAvailable = files::inspect(backup).valid;
        return record;
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("写入自动恢复副本失败: ") + error.what());
    } catch (...) {
        throw std::runtime_error("写入自动恢复副本失败: 未知异常");
    }
}

std::vector<Record> Store::list() const {
    std::vector<Record> records;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec) || ec) return records;

    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError) || entryError) continue;
        auto path = it->path();
        auto extensionBytes = path.extension().u8string();
        std::string extension(extensionBytes.begin(), extensionBytes.end());
        std::ranges::transform(extension, extension.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (extension != ".rad3d") continue;
        auto stemBytes = path.stem().u8string();
        std::string id(stemBytes.begin(), stemBytes.end());

        try {
            Record record;
            record.documentId = id;
            record.snapshotPath = path;
            auto sidecar = readSidecar(sidecarPathFor(folder, id));
            record.title = sidecar.title.empty() ? std::wstring(fallbackTitle) : std::move(sidecar.title);
            record.originalPath = std::move(sidecar.originalPath);
            record.savedUnix = sidecar.savedUnix.value_or(fileTimeUnix(path));

            auto primary = files::inspect(path);
            auto backup = files::inspect(backupPathFor(path));
            record.backupAvailable = backup.valid;
            if (primary.valid) {
                record.valid = true;
                record.revision = primary.revision;
            } else if (backup.valid) {
                record.valid = true;
                record.revision = backup.revision;
            } else {
                record.valid = false;
                record.revision = 0;
                record.backupAvailable = false;
                record.error = primary.error.empty() ? std::wstring(L"Invalid recovery snapshot") : describe(primary.error);
            }
            records.push_back(std::move(record));
        } catch (const std::exception&) {
            // A single unreadable entry never aborts the recovery list.
        }
    }
    std::sort(records.begin(), records.end(), [](const Record& a, const Record& b) {
        if (a.savedUnix != b.savedUnix) return a.savedUnix > b.savedUnix;
        return a.documentId < b.documentId;
    });
    return records;
}

Document Store::load(const Record& record) const {
    std::string id = record.documentId;
    auto primary = record.snapshotPath;
    if (id.empty() && !primary.empty()) {
        auto stemBytes = primary.stem().u8string();
        id.assign(stemBytes.begin(), stemBytes.end());
    }
    if (!validId(id)) throw std::invalid_argument("Invalid recovery document id");
    if (primary.empty()) primary = snapshotPathFor(folder, id);
    {
        std::error_code ec1, ec2;
        auto canonicalFolder = std::filesystem::weakly_canonical(folder, ec1);
        auto canonicalParent = std::filesystem::weakly_canonical(primary.parent_path(), ec2);
        if (ec1 || ec2 || canonicalFolder != canonicalParent)
            throw std::invalid_argument("Recovery record snapshot path is outside the recovery store");
    }
    auto backup = backupPathFor(primary);

    std::string problem;
    auto attempt = [&](const files::Path& path, Document& loaded) {
        try {
            Document candidate = files::open(path);
            if (candidate.documentId() != id) {
                if (problem.empty()) problem = "Recovery snapshot belongs to a different document";
                return false;
            }
            loaded = std::move(candidate);
            return true;
        } catch (const std::exception& error) {
            if (problem.empty()) problem = error.what();
            return false;
        } catch (...) {
            if (problem.empty()) problem = "Unknown snapshot parse error";
            return false;
        }
    };

    Document loaded;
    if (attempt(primary, loaded)) return loaded;
    if (attempt(backup, loaded)) return loaded;
    throw std::runtime_error("Cannot load recovery snapshot '" + id + "': " +
                             (problem.empty() ? std::string("invalid or missing snapshot") : problem));
}

bool Store::discard(const std::string& documentId) const {
    if (!validId(documentId)) return false;
    try {
        auto snapshot = snapshotPathFor(folder, documentId);
        files::Path targets[] = {
            snapshot,
            backupPathFor(snapshot),
            lockPathFor(snapshot),
            sidecarPathFor(folder, documentId),
        };
        bool removed = false;
        for (const auto& target : targets) {
            std::error_code ec;
            if (std::filesystem::remove(target, ec) && !ec) removed = true;
        }
        return removed;
    } catch (...) {
        return false;
    }
}
}
