// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/i18n.hpp>

#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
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
#else
#include <unistd.h>
#endif

namespace rad3d::i18n {
namespace {

constexpr std::size_t maxSettingsBytes = 64;

// All mutable module state lives in one function-local static. Registrars in
// other translation units may call registerEntries() before main(); the
// construct-on-first-use state has no static initialization order dependency.
struct State {
    std::mutex mutex;
    Language language = Language::Chinese;
    // Values are individually heap-allocated and never moved: replacing a
    // translation retires the old allocation instead of freeing it, so every
    // pointer returned by T(const wchar_t*) stays valid for the process.
    std::unordered_map<std::wstring, std::unique_ptr<const std::wstring>> entries;
    std::vector<std::unique_ptr<const std::wstring>> retired;
    std::unordered_set<std::wstring> missingSet;
    std::vector<std::wstring> missing;
    std::string lastWarning;
};

State& state() {
    static State instance;
    return instance;
}

bool validLanguage(Language language) {
    return language == Language::Chinese || language == Language::English;
}

bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string_view trimAscii(std::string_view text) {
    while (!text.empty() && isAsciiSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && isAsciiSpace(text.back())) text.remove_suffix(1);
    return text;
}

std::string trimCopy(std::string_view text) {
    return std::string(trimAscii(text));
}

std::string lowerAscii(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char c : text)
        result.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    return result;
}

bool isAsciiAlnum(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

[[noreturn]] void throwInvalidTag(std::string_view tag) {
    throw std::invalid_argument("Unsupported language tag \"" + std::string(tag) +
                                "\" (expected zh, zh-CN, zh-Hans, en, en-US, ...)");
}

#ifdef _WIN32
std::wstring readEnvWide(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring value(static_cast<std::size_t>(needed), L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) return {};
    value.resize(written);
    return value;
}

std::string wideToUtf8(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(INT_MAX)) return {};
    const int size = static_cast<int>(text.size());
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string result(static_cast<std::size_t>(needed), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), needed, nullptr, nullptr) <= 0)
        return {};
    return result;
}

// Environment values are returned as UTF-8 text.
std::string readEnvironment(const wchar_t* name) {
    return wideToUtf8(readEnvWide(name));
}

unsigned long currentProcessId() {
    return static_cast<unsigned long>(GetCurrentProcessId());
}
#else
std::string narrowAscii(std::wstring_view text) {
    std::string result;
    result.reserve(text.size());
    for (const wchar_t c : text) result.push_back(c >= 0 && c < 0x80 ? static_cast<char>(c) : '?');
    return result;
}

std::string readEnvironment(const wchar_t* name) {
    const std::string key = narrowAscii(name);
    const char* value = std::getenv(key.c_str());
    return value == nullptr ? std::string{} : std::string(value);
}

unsigned long currentProcessId() {
    return static_cast<unsigned long>(::getpid());
}
#endif

std::uint64_t nextStagingSerial() {
    static std::atomic<std::uint64_t> serial{0};
    return serial.fetch_add(1, std::memory_order_relaxed);
}

void appendWarning(std::string& warning, std::string text) {
    if (!warning.empty()) warning.push_back(' ');
    warning += std::move(text);
}

} // namespace

// ---------------------------------------------------------------------------
// Language state and tags
// ---------------------------------------------------------------------------

Language language() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.language;
}

void setLanguage(Language value) {
    if (!validLanguage(value)) throw std::invalid_argument("Unsupported language value");
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.language = value;
}

Language parseLanguage(std::string_view tag) {
    const std::string_view trimmed = trimAscii(tag);
    if (trimmed.empty()) throwInvalidTag(tag);

    // Work on a lower-case copy with '_' normalized to '-'.
    std::string normalized = lowerAscii(trimmed);
    for (char& c : normalized)
        if (c == '_') c = '-';
    const std::string_view text(normalized);
    const std::size_t firstDash = text.find('-');
    const std::string_view primary = text.substr(0, firstDash);
    const bool hasSubtags = firstDash != std::string_view::npos;

    if (primary == "zh") {
        if (!hasSubtags) return Language::Chinese;
        const std::string_view rest = text.substr(firstDash + 1);
        if (rest == "cn" || rest == "hans" || rest == "hans-cn") return Language::Chinese;
        throwInvalidTag(tag);
    }
    if (primary == "en") {
        if (!hasSubtags) return Language::English;
        std::size_t position = firstDash + 1;
        if (position >= text.size()) throwInvalidTag(tag);
        while (true) {
            const std::size_t nextDash = text.find('-', position);
            const std::string_view subtag =
                text.substr(position, nextDash == std::string_view::npos ? std::string_view::npos : nextDash - position);
            if (subtag.empty() || subtag.size() > 8) throwInvalidTag(tag);
            for (const char c : subtag)
                if (!isAsciiAlnum(c)) throwInvalidTag(tag);
            if (nextDash == std::string_view::npos) break;
            position = nextDash + 1;
        }
        return Language::English;
    }
    throwInvalidTag(tag);
}

const char* languageTag(Language value) {
    switch (value) {
    case Language::Chinese: return "zh-CN";
    case Language::English: return "en";
    }
    throw std::invalid_argument("Unsupported language value");
}

const wchar_t* languageName(Language value) {
    switch (value) {
    case Language::Chinese: return L"中文";
    case Language::English: return L"English";
    }
    throw std::invalid_argument("Unsupported language value");
}

// ---------------------------------------------------------------------------
// Registry and lookup
// ---------------------------------------------------------------------------

void registerEntries(const Entry* entries, std::size_t count) {
    if (entries == nullptr) {
        if (count != 0) throw std::invalid_argument("registerEntries: entries is null while count is non-zero");
        return;
    }
    // Validate the whole batch first so a bad entry never leaves a partial batch.
    for (std::size_t i = 0; i < count; ++i) {
        if (entries[i].zh == nullptr || entries[i].zh[0] == L'\0')
            throw std::invalid_argument("registerEntries: entry " + std::to_string(i) + " has a null or empty zh key");
        if (entries[i].en == nullptr || entries[i].en[0] == L'\0')
            throw std::invalid_argument("registerEntries: entry " + std::to_string(i) + " has a null or empty en value");
    }
    if (count == 0) return;

    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    for (std::size_t i = 0; i < count; ++i) {
        std::wstring key(entries[i].zh);
        std::unique_ptr<const std::wstring> value = std::make_unique<const std::wstring>(entries[i].en);
        const auto existing = s.entries.find(key);
        if (existing != s.entries.end()) {
            // Last registration wins. Keep the superseded string alive so a
            // pointer handed out earlier by T() never dangles or changes text.
            s.retired.push_back(std::move(existing->second));
            existing->second = std::move(value);
        } else {
            s.entries.emplace(std::move(key), std::move(value));
        }
    }
}

const wchar_t* T(const wchar_t* zh) {
    if (zh == nullptr) return L"";
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.language == Language::Chinese) return zh;
    const std::wstring key(zh);
    const auto found = s.entries.find(key);
    if (found != s.entries.end()) return found->second->c_str();
    if (!key.empty() && s.missingSet.emplace(key).second) s.missing.push_back(key);
    return zh;
}

std::wstring T(const std::wstring& zh) {
    if (zh.empty()) return {};
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.language == Language::Chinese) return zh;
    const auto found = s.entries.find(zh);
    if (found != s.entries.end()) return *found->second;
    if (s.missingSet.emplace(zh).second) s.missing.push_back(zh);
    return zh;
}

std::vector<std::wstring> missingKeysForTest() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.missing;
}

void clearMissingForTest() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.missingSet.clear();
    s.missing.clear();
}

// ---------------------------------------------------------------------------
// Settings path, load and atomic save
// ---------------------------------------------------------------------------

std::filesystem::path languageSettingsPath() {
#ifdef _WIN32
    const std::wstring overridePath = readEnvWide(L"RAD3D_LANGUAGE_FILE");
    if (!overridePath.empty()) return std::filesystem::path(overridePath);
    const std::wstring localAppData = readEnvWide(L"LOCALAPPDATA");
    if (!localAppData.empty())
        return std::filesystem::path(localAppData) / L"Rad3D" / L"ui-language.txt";
#else
    const std::string overridePath = readEnvironment(L"RAD3D_LANGUAGE_FILE");
    if (!overridePath.empty()) return std::filesystem::path(overridePath);
    const std::string localAppData = readEnvironment(L"LOCALAPPDATA");
    if (!localAppData.empty()) return std::filesystem::path(localAppData) / "Rad3D" / "ui-language.txt";
#endif
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
        ec.clear();
        base = std::filesystem::current_path(ec);
    }
    if (ec || base.empty()) base = std::filesystem::path(".");
    return base / "Rad3D" / "ui-language.txt";
}

bool loadSavedLanguage(Language& language) {
    try {
        const std::filesystem::path path = languageSettingsPath();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        char buffer[maxSettingsBytes + 1];
        in.read(buffer, static_cast<std::streamsize>(maxSettingsBytes + 1));
        const std::streamsize got = in.gcount();
        if (in.bad() || got <= 0 || got > static_cast<std::streamsize>(maxSettingsBytes)) return false;
        if (in.fail() && !in.eof()) return false;
        const std::string text(buffer, static_cast<std::size_t>(got));
        const Language parsed = parseLanguage(text);
        language = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool saveLanguage(Language value) {
    if (!validLanguage(value)) return false;
    std::filesystem::path staging;
    try {
        const std::filesystem::path path = languageSettingsPath();
        if (path.filename().empty()) return false;
        const std::filesystem::path parent = path.parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
            if (ec) return false;
        }
        const std::string bytes = std::string(languageTag(value)) + "\n";
#ifdef _WIN32
        HANDLE file = INVALID_HANDLE_VALUE;
        for (int attempt = 0; attempt < 16 && file == INVALID_HANDLE_VALUE; ++attempt) {
            const std::filesystem::path candidate =
                parent / (L"rad3d-lang-" + std::to_wstring(currentProcessId()) + L"-" +
                          std::to_wstring(nextStagingSerial()) + L".tmp");
            file = CreateFileW(candidate.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
                staging = candidate;
            else if (GetLastError() != ERROR_FILE_EXISTS)
                return false;
        }
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const bool wrote = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != 0 &&
                           written == static_cast<DWORD>(bytes.size());
        const bool flushed = wrote && FlushFileBuffers(file) != 0;
        CloseHandle(file);
        if (!flushed) {
            DeleteFileW(staging.c_str());
            staging.clear();
            return false;
        }
        if (!MoveFileExW(staging.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(staging.c_str());
            staging.clear();
            return false;
        }
        staging.clear();
        return true;
#else
        staging = parent / ("rad3d-lang-" + std::to_string(currentProcessId()) + "-" +
                            std::to_string(nextStagingSerial()) + ".tmp");
        {
            std::ofstream out(staging, std::ios::binary | std::ios::trunc);
            if (!out) {
                staging.clear();
                return false;
            }
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            out.flush();
            if (!out.good()) {
                out.close();
                std::error_code ignored;
                std::filesystem::remove(staging, ignored);
                staging.clear();
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(staging, path, ec);
        if (ec) {
            std::error_code ignored;
            std::filesystem::remove(staging, ignored);
            staging.clear();
            return false;
        }
        staging.clear();
        return true;
#endif
    } catch (...) {
        if (!staging.empty()) {
            std::error_code ignored;
            std::filesystem::remove(staging, ignored);
        }
        return false;
    }
}

// ---------------------------------------------------------------------------
// Startup resolution and initialization
// ---------------------------------------------------------------------------

StartupLanguage resolveStartupLanguage(bool readSaved) {
    StartupLanguage result;
    std::string invalidEnvValue;
    bool savedInvalid = false;

    const std::string envTag = trimCopy(readEnvironment(L"RAD3D_LANG"));
    if (!envTag.empty()) {
        try {
            result.language = parseLanguage(envTag);
            result.fromEnvironment = true;
        } catch (const std::invalid_argument&) {
            invalidEnvValue = envTag;
        }
    }

    if (!result.fromEnvironment && readSaved) {
        Language saved = result.language;
        if (loadSavedLanguage(saved)) {
            result.language = saved;
            result.fromSaved = true;
        } else {
            std::error_code ec;
            const bool fileExists = std::filesystem::exists(languageSettingsPath(), ec);
            savedInvalid = fileExists || ec;
        }
    }

    // Warnings are user-facing: phrase them in the language that startup just
    // resolved (Chinese for the default/fallback, English when English wins).
    if (!invalidEnvValue.empty() || savedInvalid) {
        const bool english = result.language == Language::English;
        if (!invalidEnvValue.empty()) {
            appendWarning(result.warning,
                          english ? "Ignored invalid RAD3D_LANG value \"" + invalidEnvValue +
                                        "\" (supported: zh-CN or en)."
                                  : "环境变量 RAD3D_LANG 的值 \"" + invalidEnvValue +
                                        "\" 无法识别，已忽略（支持 zh-CN 或 en）。");
        }
        if (savedInvalid) {
            appendWarning(result.warning, english ? "Ignored an unreadable or invalid language settings file."
                                                  : "语言设置文件无效或无法读取，已忽略。");
        }
    }
    return result;
}

// Defined in strings_*.cpp. Referencing them from initialize() makes the
// linker pull those objects (and their static registrars) out of the library.
void registerCoreCatalog();
void registerSketchCatalog();
void registerFeaturesCatalog();
void registerProjectsCatalog();

void initialize(bool readSaved) {
    registerCoreCatalog();
    registerSketchCatalog();
    registerFeaturesCatalog();
    registerProjectsCatalog();
    StartupLanguage resolved = resolveStartupLanguage(readSaved);
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.language = resolved.language;
    s.lastWarning = std::move(resolved.warning);
}

std::string lastWarning() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.lastWarning;
}

} // namespace rad3d::i18n
