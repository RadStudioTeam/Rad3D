// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Rad3D restricted plugin host prototype (R21, development builds only).
// See core/include/rad3d/plugins.hpp for the API and the security model.
//
// Bridge rules:
//  * This file is the only place that connects the restricted C ABI table to
//    Document/Solid. The plugin never sees a Document or an OCCT type.
//  * Everything a plugin does happens on a staged copy of the Document. Only a
//    fully successful run with a consistent result commits that copy.
//  * Host callbacks never let exceptions escape into the plugin.
//  * Loading is in-process and trusted: no signature/vendor verification and no
//    sandbox is attempted here.

#include <rad3d/plugins.hpp>

#include <rad3d/document.hpp>
#include <rad3d/solid.hpp>

#if !defined(_WIN32)
#error "The Rad3D plugin API prototype is implemented for Windows development builds only."
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace rad3d::plugins {
namespace {

// ABI v1 is defined for Windows x64 MSVC: pointer size and struct layout are
// part of the contract checked by both host and plugin builds.
static_assert(sizeof(void*) == 8, "Rad3D plugin ABI v1 targets 64-bit hosts only");
static_assert(sizeof(Rad3DPluginInfo) == 64, "Rad3DPluginInfo layout changed; bump kPluginAbiVersion");
static_assert(sizeof(Rad3DPluginHost) == 72, "Rad3DPluginHost layout changed; bump kPluginAbiVersion");

constexpr std::size_t kMaxNameBytes = 128;
constexpr std::size_t kRawMaterialBytes = 512;
constexpr std::size_t kMaxMaterialBytes = 64;
constexpr std::size_t kMaxPluginIdBytes = 64;
constexpr std::size_t kMaxVersionFieldBytes = 32;
constexpr std::size_t kMaxVendorBytes = 128;
constexpr std::size_t kMaxDescriptionBytes = 1024;
constexpr std::size_t kMaxMinHostBytes = 32;

using Version = std::array<std::uint32_t, 4>;

constexpr std::uint32_t kKnownCapabilities = kPluginCapabilityAddPrimitives;

// ---- small utilities -------------------------------------------------------

std::string pathText(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    if (::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                              out.data(), size, nullptr, nullptr) <= 0)
        return {};
    return out;
}

// Strict UTF-8 -> UTF-16 conversion (rejects overlong forms, surrogates and
// out-of-range code points). Rejects embedded NUL as well.
bool widenUtf8(std::string_view text, std::wstring& out) {
    out.clear();
    if (text.empty()) return true;
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    const int size = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return false;
    out.assign(static_cast<std::size_t>(size), L'\0');
    if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                              static_cast<int>(text.size()), out.data(), size) <= 0) {
        out.clear();
        return false;
    }
    return true;
}

// Length of a NUL-terminated byte string, or limit + 1 when no NUL occurs in the
// first limit + 1 bytes. Used for every plugin-provided string so a missing
// terminator cannot cause an unbounded scan/allocation.
std::size_t boundedLength(const char* text, std::size_t limit) {
    if (!text) return 0;
    const void* nul = std::memchr(text, '\0', limit + 1);
    return nul ? static_cast<std::size_t>(static_cast<const char*>(nul) - text) : limit + 1;
}

std::string win32Message(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD length = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring text;
    if (length > 0 && buffer) text.assign(buffer, length);
    if (buffer) ::LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' ||
                             text.back() == L' ' || text.back() == L'\t'))
        text.pop_back();
    std::string detail = text.empty() ? std::string() : narrow(text);
    if (detail.empty()) return "Win32 error " + std::to_string(code);
    return detail + " (Win32 error " + std::to_string(code) + ")";
}

std::string errorText(const std::error_code& error) {
    if (error.category() == std::system_category())
        return win32Message(static_cast<DWORD>(error.value()));
    return error.message();
}

std::string hex32(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::uppercase << value;
    return out.str();
}

// Parses 1..4 dot-separated decimal components, each 0..999999.
bool parseVersion(std::string_view text, Version& out) {
    out = {0, 0, 0, 0};
    std::size_t part = 0;
    std::size_t index = 0;
    while (true) {
        if (part >= out.size()) return false;
        const std::size_t start = index;
        std::uint64_t value = 0;
        while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
            value = value * 10 + static_cast<std::uint64_t>(text[index] - '0');
            if (value > 999999) return false;
            ++index;
        }
        if (index == start) return false;
        out[part++] = static_cast<std::uint32_t>(value);
        if (index == text.size()) break;
        if (text[index] != '.') return false;
        ++index;
        if (index == text.size()) return false;
    }
    return part >= 1;
}

// ---- argument / metadata validation -----------------------------------------

struct DecodedText {
    std::string text;
    std::wstring wide;
};

bool decodeText(const char* raw, std::size_t maxBytes, const char* label,
                DecodedText& out, std::string& error) {
    if (!raw) {
        error = std::string(label) + " is null";
        return false;
    }
    const std::size_t length = boundedLength(raw, maxBytes);
    if (length > maxBytes) {
        error = std::string(label) + " is too long (max " + std::to_string(maxBytes) + " UTF-8 bytes)";
        return false;
    }
    out.text.assign(raw, length);
    if (!widenUtf8(out.text, out.wide)) {
        error = std::string(label) + " is not valid UTF-8";
        return false;
    }
    for (wchar_t c : out.wide) {
        if (c < 0x20 || (c >= 0x7f && c <= 0x9f)) {
            error = std::string(label) + " contains a control character";
            return false;
        }
    }
    return true;
}

bool hasNonWhitespace(const std::wstring& text) {
    for (wchar_t c : text)
        if (!std::iswspace(static_cast<wint_t>(c))) return true;
    return false;
}

bool validPluginId(std::string_view id) {
    if (id.size() < 3 || id.size() > kMaxPluginIdBytes) return false;
    auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    };
    if (!alnum(id.front()) || !alnum(id.back())) return false;
    char previous = '\0';
    for (char c : id) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                             c == '.' || c == '_' || c == '-';
        if (!allowed) return false;
        if (c == '.' && previous == '.') return false;
        previous = c;
    }
    return true;
}

bool validPluginVersion(std::string_view version) {
    if (version.empty() || version.size() > kMaxVersionFieldBytes) return false;
    auto alnum = [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    };
    if (!alnum(version.front())) return false;
    for (char c : version) {
        if (!alnum(c) && c != '.' && c != '+' && c != '-') return false;
    }
    return true;
}

[[noreturn]] void invalidMetadata(const std::filesystem::path& file, const std::string& detail) {
    throw std::runtime_error("invalid plugin metadata in '" + pathText(file) + "': " + detail);
}

PluginInfo validateInfo(const Rad3DPluginInfo* raw, const std::filesystem::path& file,
                        const std::string& hostVersion, const Version& hostParsed) {
    if (!raw) invalidMetadata(file, "rad3d_plugin_info returned null");
    // Check the layout fields before reading anything past them.
    if (raw->structSize != sizeof(Rad3DPluginInfo)) {
        invalidMetadata(file, "structSize " + std::to_string(raw->structSize) +
                                  " does not match expected " + std::to_string(sizeof(Rad3DPluginInfo)));
    }
    if (raw->abiVersion != kPluginAbiVersion) {
        invalidMetadata(file, "abiVersion field " + std::to_string(raw->abiVersion) +
                                  " does not match host ABI " + std::to_string(kPluginAbiVersion));
    }

    PluginInfo info;
    info.abiVersion = raw->abiVersion;
    info.capabilities = raw->capabilities;
    info.path = file;

    if (!raw->id || raw->id[0] == '\0') invalidMetadata(file, "id is empty");
    {
        const std::size_t length = boundedLength(raw->id, kMaxPluginIdBytes);
        if (length > kMaxPluginIdBytes)
            invalidMetadata(file, "id is too long (max " + std::to_string(kMaxPluginIdBytes) + " ASCII chars)");
        info.id.assign(raw->id, length);
        if (!validPluginId(info.id))
            invalidMetadata(file, "id '" + info.id +
                                      "' must be 3..64 lowercase ASCII chars [a-z0-9._-], starting and ending "
                                      "with a letter or digit, without '..'");
    }

    DecodedText text;
    std::string problem;
    if (!decodeText(raw->name, kMaxNameBytes, "name", text, problem)) invalidMetadata(file, problem);
    if (text.text.empty()) invalidMetadata(file, "name is empty");
    if (!hasNonWhitespace(text.wide)) invalidMetadata(file, "name is whitespace only");
    info.name = text.text;

    if (!decodeText(raw->version, kMaxVersionFieldBytes, "version", text, problem))
        invalidMetadata(file, problem);
    if (!validPluginVersion(text.text))
        invalidMetadata(file, "version '" + text.text +
                                  "' must be 1..32 ASCII chars, starting with a letter or digit, using [0-9A-Za-z.+-]");
    info.version = text.text;

    if (!decodeText(raw->vendor, kMaxVendorBytes, "vendor", text, problem)) invalidMetadata(file, problem);
    if (text.text.empty()) invalidMetadata(file, "vendor is empty");
    info.vendor = text.text;

    if (!decodeText(raw->description, kMaxDescriptionBytes, "description", text, problem))
        invalidMetadata(file, problem);
    info.description = text.text;

    if (!decodeText(raw->minHostVersion, kMaxMinHostBytes, "minHostVersion", text, problem))
        invalidMetadata(file, problem);
    Version minimum{};
    if (text.text.empty() || !parseVersion(text.text, minimum))
        invalidMetadata(file, "minHostVersion '" + text.text +
                                  "' must be a dotted numeric version such as 0.0.9");
    if (minimum > hostParsed) {
        invalidMetadata(file, "plugin requires Rad3D host >= " + text.text +
                                  ", but this host is " + hostVersion);
    }
    info.minHostVersion = text.text;

    if ((raw->capabilities & ~kKnownCapabilities) != 0) {
        invalidMetadata(file, "unsupported capability bits " +
                                  hex32(raw->capabilities & ~kKnownCapabilities) +
                                  " (host supports " + hex32(kKnownCapabilities) + ")");
    }
    if ((raw->capabilities & kPluginCapabilityAddPrimitives) == 0) {
        invalidMetadata(file, "plugin declares no supported capabilities (kPluginCapabilityAddPrimitives is required)");
    }
    return info;
}

// ---- loading / unloading ----------------------------------------------------

// Owns one HMODULE and always calls FreeLibrary exactly once.
class LoadedModule {
public:
    LoadedModule() = default;
    explicit LoadedModule(HMODULE handle) noexcept : handle_(handle) {}
    ~LoadedModule() { reset(); }
    LoadedModule(const LoadedModule&) = delete;
    LoadedModule& operator=(const LoadedModule&) = delete;
    LoadedModule(LoadedModule&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    LoadedModule& operator=(LoadedModule&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }
    void reset() noexcept {
        if (handle_) {
            ::FreeLibrary(handle_);
            handle_ = nullptr;
        }
    }
    HMODULE get() const noexcept { return handle_; }

private:
    HMODULE handle_ = nullptr;
};

struct LoadedPlugin {
    LoadedModule module;
    PluginInfo info;
    PluginRunFn run = nullptr;
};

template <typename Fn>
Fn findSymbol(HMODULE module, const char* name) {
    const FARPROC address = ::GetProcAddress(module, name);
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(address));
}

std::filesystem::path absolutePath(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) return path.lexically_normal();
    return absolute.lexically_normal();
}

LoadedPlugin loadPlugin(const std::filesystem::path& path, const std::string& hostVersion,
                        const Version& hostParsed) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec)
        throw std::runtime_error("cannot access plugin file '" + pathText(path) + "': " + errorText(ec));
    if (!exists) throw std::runtime_error("plugin file not found: " + pathText(path));

    const bool regular = std::filesystem::is_regular_file(path, ec);
    if (ec)
        throw std::runtime_error("cannot access plugin file '" + pathText(path) + "': " + errorText(ec));
    if (!regular) throw std::runtime_error("plugin path is not a regular file: " + pathText(path));

    const std::filesystem::path absolute = absolutePath(path);
    ::SetLastError(0);
    const HMODULE raw = ::LoadLibraryExW(absolute.wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!raw) {
        const DWORD code = ::GetLastError();
        throw std::runtime_error("cannot load plugin '" + pathText(path) + "': " + win32Message(code));
    }
    LoadedModule module(raw);

    const auto abiFn = findSymbol<PluginAbiVersionFn>(raw, "rad3d_plugin_abi_version");
    const auto infoFn = findSymbol<PluginInfoFn>(raw, "rad3d_plugin_info");
    const auto runFn = findSymbol<PluginRunFn>(raw, "rad3d_plugin_run");
    std::string missing;
    const auto noteMissing = [&missing](const char* name) {
        if (!missing.empty()) missing += ", ";
        missing += name;
    };
    if (!abiFn) noteMissing("rad3d_plugin_abi_version");
    if (!infoFn) noteMissing("rad3d_plugin_info");
    if (!runFn) noteMissing("rad3d_plugin_run");
    if (!missing.empty()) {
        throw std::runtime_error("not a Rad3D plugin (missing export(s): " + missing + "): '" +
                                 pathText(path) + "'");
    }

    // The ABI query is the only function called before its value is validated.
    // Exceptions escaping the metadata queries are converted into load failures
    // so inspect()/run() keep their documented exception contract.
    std::uint32_t reported = 0;
    try {
        reported = abiFn();
    } catch (const std::exception& error) {
        throw std::runtime_error("rad3d_plugin_abi_version threw a C++ exception for '" +
                                 pathText(path) + "': " + error.what());
    } catch (...) {
        throw std::runtime_error("rad3d_plugin_abi_version threw an unknown exception for '" +
                                 pathText(path) + "'");
    }
    if (reported != kPluginAbiVersion) {
        throw std::runtime_error("plugin ABI version mismatch for '" + pathText(path) +
                                 "': plugin reports ABI " + std::to_string(reported) +
                                 ", host supports ABI " + std::to_string(kPluginAbiVersion));
    }

    const Rad3DPluginInfo* rawInfo = nullptr;
    try {
        rawInfo = infoFn();
    } catch (const std::exception& error) {
        throw std::runtime_error("rad3d_plugin_info threw a C++ exception for '" +
                                 pathText(path) + "': " + error.what());
    } catch (...) {
        throw std::runtime_error("rad3d_plugin_info threw an unknown exception for '" +
                                 pathText(path) + "'");
    }
    PluginInfo info = validateInfo(rawInfo, absolute, hostVersion, hostParsed);

    LoadedPlugin loaded;
    loaded.module = std::move(module);
    loaded.info = std::move(info);
    loaded.run = runFn;
    return loaded;
}

// ---- staged run context and host callbacks ---------------------------------

struct RunContext {
    Document* staged = nullptr;
    std::vector<int> createdBodyIds;
    std::string log;
    std::string lastError;
    bool logTruncated = false;
};

void appendLog(RunContext& context, const char* message) noexcept {
    try {
        if (!message || context.logTruncated) return;
        const std::size_t length = boundedLength(message, kMaxLogLineBytes);
        std::string line;
        if (length > kMaxLogLineBytes) {
            // Cut at a UTF-8 code point boundary so the log stays valid UTF-8.
            std::size_t cut = kMaxLogLineBytes;
            while (cut > 0 && (static_cast<unsigned char>(message[cut]) & 0xC0) == 0x80) --cut;
            line.assign(message, cut);
            line += " [truncated]";
        } else {
            line.assign(message, length);
        }
        if (context.log.size() + line.size() + 1 > kMaxLogBytes) {
            static constexpr std::string_view marker = "[log truncated]\n";
            if (context.log.size() + marker.size() <= kMaxLogBytes) context.log.append(marker);
            context.logTruncated = true;
            return;
        }
        context.log += line;
        context.log.push_back('\n');
    } catch (...) {
        context.logTruncated = true;
    }
}

void RAD3D_PLUGIN_CALL hostLogCallback(void* user, const char* message) noexcept {
    if (auto* context = static_cast<RunContext*>(user)) appendLog(*context, message);
}

std::uint32_t RAD3D_PLUGIN_CALL hostBodyCountCallback(void* user) noexcept {
    const auto* context = static_cast<const RunContext*>(user);
    if (!context || !context->staged) return 0;
    const std::size_t count = context->staged->bodies().size();
    return count > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(count);
}

const char* RAD3D_PLUGIN_CALL hostLastErrorCallback(void* user) noexcept {
    const auto* context = static_cast<const RunContext*>(user);
    return context ? context->lastError.c_str() : "";
}

bool decodeName(const char* raw, std::wstring& wideName, std::string& error) {
    if (!raw) {
        error = "name is null";
        return false;
    }
    const std::size_t length = boundedLength(raw, kMaxNameBytes);
    if (length == 0) {
        error = "name is empty";
        return false;
    }
    if (length > kMaxNameBytes) {
        error = "name is too long (max " + std::to_string(kMaxNameBytes) + " UTF-8 bytes)";
        return false;
    }
    std::wstring wide;
    if (!widenUtf8(std::string_view(raw, length), wide)) {
        error = "name is not valid UTF-8";
        return false;
    }
    bool visible = false;
    for (wchar_t c : wide) {
        if (c < 0x20 || (c >= 0x7f && c <= 0x9f)) {
            error = "name contains a control character";
            return false;
        }
        if (!std::iswspace(static_cast<wint_t>(c))) visible = true;
    }
    if (!visible) {
        error = "name is empty or whitespace only";
        return false;
    }
    wideName = std::move(wide);
    return true;
}

bool normalizeColor(const char* raw, std::string& color, std::string& error) {
    if (!raw) {
        error = "color is null";
        return false;
    }
    const std::size_t length = boundedLength(raw, 7);
    if (length != 7 || raw[0] != '#') {
        error = "color must be #RRGGBB";
        return false;
    }
    std::string normalised(raw, 7);
    for (std::size_t index = 1; index < 7; ++index) {
        char& c = normalised[index];
        if (c >= '0' && c <= '9') continue;
        if (c >= 'a' && c <= 'f') {
            c = static_cast<char>(c - 'a' + 'A');
            continue;
        }
        if (c >= 'A' && c <= 'F') continue;
        error = "color must be #RRGGBB";
        return false;
    }
    color = std::move(normalised);
    return true;
}

bool normalizeMaterial(const char* raw, std::string& material, std::string& error) {
    if (!raw) {
        error = "material is null";
        return false;
    }
    const std::size_t length = boundedLength(raw, kRawMaterialBytes);
    if (length > kRawMaterialBytes) {
        error = "material name is too long";
        return false;
    }
    std::string_view text(raw, length);
    const auto isTrimmed = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && isTrimmed(text.front())) text.remove_prefix(1);
    while (!text.empty() && isTrimmed(text.back())) text.remove_suffix(1);
    if (text.empty()) {
        error = "material is empty";
        return false;
    }
    if (text.size() > kMaxMaterialBytes) {
        error = "material name is too long (max " + std::to_string(kMaxMaterialBytes) + " UTF-8 bytes)";
        return false;
    }
    std::wstring wide;
    if (!widenUtf8(text, wide)) {
        error = "material is not valid UTF-8";
        return false;
    }
    for (wchar_t c : wide) {
        if (c < 0x20 || (c >= 0x7f && c <= 0x9f)) {
            error = "material contains a control character";
            return false;
        }
    }
    material.assign(text);
    return true;
}

template <typename MakeSolid>
std::uint32_t addPrimitive(RunContext& context, const char* call, const char* name,
                           const char* color, const char* material, MakeSolid&& makeSolid) noexcept {
    const auto fail = [&context, call](const std::string& reason) -> std::uint32_t {
        context.lastError = std::string(call) + " failed: " + reason;
        return 0;
    };
    if (!context.staged) return fail("host has no staged document");
    if (context.createdBodyIds.size() >= kMaxPrimitivesPerRun) {
        return fail("primitive limit reached (max " + std::to_string(kMaxPrimitivesPerRun) +
                    " primitives per run)");
    }
    try {
        std::wstring wideName;
        std::string problem;
        if (!decodeName(name, wideName, problem)) return fail(problem);
        std::string normalisedColor;
        if (!normalizeColor(color, normalisedColor, problem)) return fail(problem);
        std::string normalisedMaterial;
        if (!normalizeMaterial(material, normalisedMaterial, problem)) return fail(problem);

        Solid solid = makeSolid();
        const int id = context.staged->add(std::move(wideName), std::move(solid));
        context.staged->setAppearance(id, normalisedColor, normalisedMaterial);
        context.createdBodyIds.push_back(id);
        return static_cast<std::uint32_t>(id);
    } catch (const std::exception& error) {
        return fail(error.what());
    } catch (...) {
        return fail("unknown error while staging the primitive");
    }
}

std::uint32_t RAD3D_PLUGIN_CALL hostAddBoxCallback(void* user, const char* name,
                                                   double x, double y, double z,
                                                   double sx, double sy, double sz,
                                                   const char* color, const char* material) noexcept {
    auto* context = static_cast<RunContext*>(user);
    if (!context) return 0;
    try {
        return addPrimitive(*context, "addBox", name, color, material,
                            [&] { return Solid::box(sx, sy, sz, {x, y, z}); });
    } catch (...) {
        try { context->lastError = "addBox failed: unknown error"; } catch (...) {}
        return 0;
    }
}

std::uint32_t RAD3D_PLUGIN_CALL hostAddCylinderCallback(void* user, const char* name,
                                                        double radius, double height,
                                                        double x, double y, double z,
                                                        const char* color, const char* material) noexcept {
    auto* context = static_cast<RunContext*>(user);
    if (!context) return 0;
    try {
        return addPrimitive(*context, "addCylinder", name, color, material,
                            [&] { return Solid::cylinder(radius, height, {x, y, z}); });
    } catch (...) {
        try { context->lastError = "addCylinder failed: unknown error"; } catch (...) {}
        return 0;
    }
}

std::uint32_t RAD3D_PLUGIN_CALL hostAddSphereCallback(void* user, const char* name,
                                                      double radius, double x, double y, double z,
                                                      const char* color, const char* material) noexcept {
    auto* context = static_cast<RunContext*>(user);
    if (!context) return 0;
    try {
        return addPrimitive(*context, "addSphere", name, color, material,
                            [&] { return Solid::sphere(radius, {x, y, z}); });
    } catch (...) {
        try { context->lastError = "addSphere failed: unknown error"; } catch (...) {}
        return 0;
    }
}

} // namespace

// ---- PluginHost ------------------------------------------------------------

PluginHost::PluginHost() : PluginHost(std::string(kHostVersion)) {}

PluginHost::PluginHost(std::string hostVersion) : hostVersion_(std::move(hostVersion)) {
    Version parsed{};
    if (!parseVersion(hostVersion_, parsed)) {
        throw std::invalid_argument("invalid host version '" + hostVersion_ +
                                    "' (expected a dotted numeric version such as 0.0.9)");
    }
}

std::vector<PluginCatalogEntry> PluginHost::scan(const std::filesystem::path& directory) const {
    std::vector<PluginCatalogEntry> entries;
    std::error_code ec;
    const bool exists = std::filesystem::exists(directory, ec);
    if (ec)
        throw std::runtime_error("cannot access plugin directory '" + pathText(directory) + "': " +
                                 errorText(ec));
    if (!exists) return entries;
    if (!std::filesystem::is_directory(directory, ec)) {
        if (ec)
            throw std::runtime_error("cannot access plugin directory '" + pathText(directory) + "': " +
                                     errorText(ec));
        throw std::runtime_error("plugin scan path is not a directory: " + pathText(directory));
    }

    std::vector<std::filesystem::path> files;
    std::filesystem::directory_iterator iterator(directory, ec);
    if (ec)
        throw std::runtime_error("cannot enumerate plugin directory '" + pathText(directory) + "': " +
                                 errorText(ec));
    const std::filesystem::directory_iterator end;
    while (iterator != end) {
        std::error_code entryError;
        if (iterator->is_regular_file(entryError) && !entryError) {
            const std::wstring extension = iterator->path().extension().wstring();
            // Windows file names are case-insensitive; accept ".dll", ".DLL", ".Dll", ...
            if (_wcsicmp(extension.c_str(), L".dll") == 0) files.push_back(iterator->path());
        }
        iterator.increment(ec);
        if (ec)
            throw std::runtime_error("cannot enumerate plugin directory '" + pathText(directory) + "': " +
                                     errorText(ec));
    }
    std::sort(files.begin(), files.end(), [](const std::filesystem::path& left,
                                             const std::filesystem::path& right) {
        return left.filename().wstring() < right.filename().wstring();
    });

    entries.reserve(files.size());
    for (const auto& file : files) {
        PluginCatalogEntry entry;
        entry.path = file;
        try {
            entry.info = inspect(file);
            entry.ok = true;
        } catch (const std::exception& error) {
            entry.error = error.what();
        } catch (...) {
            entry.error = "unknown error while inspecting plugin '" + pathText(file) + "'";
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

PluginInfo PluginHost::inspect(const std::filesystem::path& dllPath) const {
    Version parsed{};
    (void)parseVersion(hostVersion_, parsed); // validated in the constructor
    LoadedPlugin plugin = loadPlugin(dllPath, hostVersion_, parsed);
    return std::move(plugin.info);
}

PluginRunOutcome PluginHost::run(const std::filesystem::path& dllPath, Document& document) const {
    PluginRunOutcome outcome;
    outcome.revisionBefore = document.revision();
    outcome.revisionAfter = outcome.revisionBefore;

    Version parsed{};
    (void)parseVersion(hostVersion_, parsed); // validated in the constructor

    LoadedPlugin plugin;
    try {
        plugin = loadPlugin(dllPath, hostVersion_, parsed);
    } catch (const std::exception& error) {
        outcome.message = error.what();
        return outcome;
    } catch (...) {
        outcome.message = "unknown error while loading plugin: " + pathText(dllPath);
        return outcome;
    }
    outcome.abiVersion = plugin.info.abiVersion;
    const std::string pluginLabel = "'" + plugin.info.id + "'";

    // Stage: copy the whole document (bodies, sketches, revision, next ids,
    // undo/redo history and feature history). The real document is not touched
    // until the plugin has returned success and the staged result checks out.
    Document staged;
    try {
        staged = document;
    } catch (const std::exception& error) {
        outcome.message = "cannot stage document for plugin " + pluginLabel + ": " + error.what();
        return outcome;
    } catch (...) {
        outcome.message = "cannot stage document for plugin " + pluginLabel + ": unknown error";
        return outcome;
    }

    RunContext context;
    context.staged = &staged;
    const std::size_t originalBodyCount = staged.bodies().size();

    Rad3DPluginHost host{};
    host.structSize = sizeof(Rad3DPluginHost);
    host.apiVersion = kPluginApiMajor;
    host.hostVersion = hostVersion_.c_str();
    host.user = &context;
    host.log = &hostLogCallback;
    host.bodyCount = &hostBodyCountCallback;
    host.addBox = &hostAddBoxCallback;
    host.addCylinder = &hostAddCylinderCallback;
    host.addSphere = &hostAddSphereCallback;
    host.lastError = &hostLastErrorCallback;

    char errorBuffer[kErrorBufferBytes] = {};
    int runResult = 0;
    try {
        runResult = plugin.run(&host, errorBuffer, sizeof errorBuffer);
    } catch (const std::exception& error) {
        outcome.log = std::move(context.log);
        outcome.message = "plugin " + pluginLabel +
                          " threw a C++ exception across the ABI boundary: " + error.what();
        return outcome;
    } catch (...) {
        outcome.log = std::move(context.log);
        outcome.message = "plugin " + pluginLabel + " threw an unknown exception across the ABI boundary";
        return outcome;
    }
    // The plugin may not have NUL-terminated its message; never read past the buffer.
    errorBuffer[kErrorBufferBytes - 1] = '\0';
    outcome.log = std::move(context.log);

    if (runResult != 1) {
        std::string pluginError(errorBuffer);
        if (pluginError.empty()) pluginError = context.lastError;
        if (pluginError.empty())
            pluginError = "plugin returned " + std::to_string(runResult) + " without an error message";
        outcome.message = "plugin " + pluginLabel + " failed: " + pluginError;
        return outcome;
    }
    // A host call failed (invalid argument, primitive limit, internal error) even
    // though the plugin reported success: never commit a run with a host error.
    if (!context.lastError.empty()) {
        outcome.message = "plugin " + pluginLabel +
                          " reported success after a host call failed: " + context.lastError;
        return outcome;
    }

    // Consistency checks before publishing the staged document.
    const auto reject = [&outcome, &pluginLabel](const std::string& reason) {
        outcome.message = "plugin " + pluginLabel + " produced an inconsistent staged result: " + reason;
        return outcome;
    };
    if (context.createdBodyIds.size() > kMaxPrimitivesPerRun)
        return reject("more than " + std::to_string(kMaxPrimitivesPerRun) + " primitives were recorded");
    const auto& bodies = staged.bodies();
    for (std::size_t index = 0; index < context.createdBodyIds.size(); ++index) {
        const int id = context.createdBodyIds[index];
        if (id <= 0) return reject("a recorded body id is not positive");
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (context.createdBodyIds[earlier] == id)
                return reject("duplicate body id #" + std::to_string(id));
        }
        const bool exists = std::any_of(bodies.begin(), bodies.end(),
                                        [id](const Body& body) { return body.id == id; });
        if (!exists) return reject("recorded body #" + std::to_string(id) + " is missing from the staged document");
    }
    if (bodies.size() != originalBodyCount + context.createdBodyIds.size())
        return reject("the staged body count does not match the recorded primitives");

    // Build the success message before committing so that only noexcept moves
    // remain after the staged document is published (allocation failure here
    // still leaves the caller's document untouched).
    std::string summary = "plugin " + pluginLabel + " succeeded: " +
                          std::to_string(context.createdBodyIds.size()) + " bodies created";
    // Commit: move the staged document into the caller's document. Its undo
    // history already contains the original history followed by the plugin's
    // add/appearance steps, so the original undo/redo stack is preserved.
    document = std::move(staged);
    outcome.ok = true;
    outcome.createdBodyIds = std::move(context.createdBodyIds);
    outcome.message = std::move(summary);
    outcome.revisionAfter = document.revision();
    return outcome;
}

} // namespace rad3d::plugins
