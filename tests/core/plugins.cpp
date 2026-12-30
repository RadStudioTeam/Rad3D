// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// R21 restricted plugin API prototype: host/example-plugin verification.
//
// Run as: rad3d_verify plugins (or ctest --preset windows-release -R geometry.plugins)
// The example DLL path is passed by CMake as RAD3D_EXAMPLE_PLUGIN; everything is
// executed against temporary directories that are removed on exit.

#include <rad3d/document.hpp>
#include <rad3d/features.hpp>
#include <rad3d/files.hpp>
#include <rad3d/plugins.hpp>
#include <rad3d/sketch.hpp>
#include <rad3d/solid.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifndef RAD3D_EXAMPLE_PLUGIN
#define RAD3D_EXAMPLE_PLUGIN "Release/rad3d_example_plugin.dll"
#endif

using namespace rad3d;
namespace fs = std::filesystem;

namespace {

int passed = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAIL: " + what);
    ++passed;
    std::cout << "PASS " << what << std::endl;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::size_t lineCount(const std::string& text) {
    return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}

bool approx(double actual, double expected, double tolerance) {
    return std::abs(actual - expected) <= tolerance;
}

bool relNear(double actual, double expected, double relative = 1e-7) {
    return std::abs(actual - expected) <= relative * std::max(1.0, std::abs(expected));
}

// ---- environment / files ---------------------------------------------------

class ScopedEnv {
public:
    ScopedEnv(const char* name, const char* value) : name_(name) {
        char* existing = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&existing, &length, name) == 0 && existing) {
            previous_ = existing;
            hadPrevious_ = true;
        }
        std::free(existing);
        if (_putenv_s(name, value ? value : "") != 0)
            throw std::runtime_error(std::string("Cannot set environment variable ") + name);
    }
    ~ScopedEnv() { _putenv_s(name_.c_str(), hadPrevious_ ? previous_.c_str() : ""); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    std::string name_;
    std::string previous_;
    bool hadPrevious_ = false;
};

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& tag) {
        const auto base = fs::temp_directory_path();
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto candidate = base / ("rad3d-" + tag + "-" + std::to_string(std::random_device{}()));
            std::error_code ec;
            if (fs::create_directories(candidate, ec) && !ec) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("Cannot create temporary directory");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

std::string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read file");
    return {std::istreambuf_iterator<char>(in), {}};
}

void writeAll(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
}

void copyFile(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec)
        throw std::runtime_error("Cannot copy plugin fixture: " + ec.message());
}

fs::path systemDll(const wchar_t* name) {
    wchar_t buffer[MAX_PATH] = {};
    const UINT length = ::GetSystemDirectoryW(buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
        throw std::runtime_error("Cannot locate the Windows system directory");
    return fs::path(buffer) / name;
}

// ---- document snapshots (strong "unchanged" evidence) ----------------------

struct DocSnapshot {
    std::uint64_t revision = 0;
    std::size_t steps = 0;
    std::size_t historyBytes = 0;
    int nextId = 0;
    std::size_t bodies = 0;
    bool canUndo = false;
    bool canRedo = false;
    std::string serialized;
};

std::string saveAndRead(const Document& doc, const fs::path& directory, const std::string& tag) {
    static int sequence = 0;
    const fs::path file = directory / ("snapshot-" + tag + "-" + std::to_string(++sequence) + ".rad3d");
    files::SaveOptions options;
    options.backup = false;
    options.mustNotExist = true;
    files::save(doc, file, options);
    return readAll(file);
}

DocSnapshot snapshotOf(const Document& doc, const fs::path& directory, const std::string& tag) {
    DocSnapshot snapshot;
    snapshot.revision = doc.revision();
    snapshot.steps = doc.historySteps();
    snapshot.historyBytes = doc.historyBytes();
    snapshot.nextId = doc.nextBodyId();
    snapshot.bodies = doc.bodies().size();
    snapshot.canUndo = doc.canUndo();
    snapshot.canRedo = doc.canRedo();
    snapshot.serialized = saveAndRead(doc, directory, tag);
    return snapshot;
}

void checkUnchanged(const Document& doc, const DocSnapshot& before, const fs::path& directory,
                    const std::string& tag, const std::string& prefix) {
    check(doc.revision() == before.revision, prefix + ": revision unchanged");
    check(doc.historySteps() == before.steps, prefix + ": undo history step count unchanged");
    check(doc.historyBytes() == before.historyBytes, prefix + ": undo history byte estimate unchanged");
    check(doc.nextBodyId() == before.nextId, prefix + ": next body id unchanged");
    check(doc.bodies().size() == before.bodies, prefix + ": body count unchanged");
    check(doc.canUndo() == before.canUndo && doc.canRedo() == before.canRedo,
          prefix + ": undo/redo availability unchanged");
    check(saveAndRead(doc, directory, tag) == before.serialized,
          prefix + ": serialized document bytes unchanged");
}

// ---- plugin helpers --------------------------------------------------------

std::string inspectError(const rad3d::plugins::PluginHost& host, const fs::path& path) {
    try {
        (void)host.inspect(path);
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

bool inspectRejects(const rad3d::plugins::PluginHost& host, const fs::path& path,
                    const std::string& needle) {
    const std::string message = inspectError(host, path);
    return !message.empty() && contains(message, needle);
}

bool inspectAccepts(const rad3d::plugins::PluginHost& host, const fs::path& path) {
    try {
        (void)host.inspect(path);
        return true;
    } catch (...) {
        return false;
    }
}

bool constructorRejects(const std::string& version) {
    try {
        rad3d::plugins::PluginHost probe(version);
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
    }
    return false;
}

bool scanRejects(const rad3d::plugins::PluginHost& host, const fs::path& path,
                 const std::string& needle) {
    try {
        (void)host.scan(path);
    } catch (const std::exception& error) {
        return contains(error.what(), needle);
    }
    return false;
}

// Runs a plugin that must fail, then verifies the outcome and that the document
// (state + deterministic serialized bytes) is completely untouched.
rad3d::plugins::PluginRunOutcome expectRunFailureUnchanged(
    const rad3d::plugins::PluginHost& host, const fs::path& dll, Document& doc,
    const fs::path& directory, const std::string& tag, const std::string& prefix,
    const std::string& messageNeedle, const std::string& logNeedle = {}) {
    const DocSnapshot before = snapshotOf(doc, directory, tag);
    const auto outcome = host.run(dll, doc);
    check(!outcome.ok, prefix + ": outcome reports failure");
    check(contains(outcome.message, messageNeedle),
          prefix + ": message contains '" + messageNeedle + "'");
    check(outcome.createdBodyIds.empty(), prefix + ": no body ids are reported");
    check(outcome.revisionBefore == before.revision && outcome.revisionAfter == before.revision,
          prefix + ": outcome revisions equal the pre-run revision");
    if (!logNeedle.empty())
        check(contains(outcome.log, logNeedle), prefix + ": log contains '" + logNeedle + "'");
    checkUnchanged(doc, before, directory, tag, prefix);
    return outcome;
}

// ---- invalid add* argument matrix ------------------------------------------

struct InvalidCase {
    const char* name;
    const char* needle;
};

const std::vector<InvalidCase>& invalidCases() {
    static const std::vector<InvalidCase> cases = {
        {"box-zero-size", "Invalid dimension"},
        {"box-negative-size", "Invalid dimension"},
        {"box-nan-position", "Invalid position"},
        {"box-inf-size", "Invalid dimension"},
        {"name-empty", "name is empty"},
        {"name-blank", "name is empty or whitespace only"},
        {"name-control", "name contains a control character"},
        {"name-invalid-utf8", "name is not valid UTF-8"},
        {"name-too-long", "name is too long (max 128 UTF-8 bytes)"},
        {"name-null", "name is null"},
        {"color-short", "color must be #RRGGBB"},
        {"color-word", "color must be #RRGGBB"},
        {"color-non-hex", "color must be #RRGGBB"},
        {"color-null", "color is null"},
        {"material-empty", "material is empty"},
        {"material-control", "material contains a control character"},
        {"material-too-long", "material name is too long (max 64 UTF-8 bytes)"},
        {"material-invalid-utf8", "material is not valid UTF-8"},
        {"material-null", "material is null"},
        {"cyl-zero-radius", "Invalid dimension"},
        {"cyl-negative-height", "Invalid dimension"},
        {"cyl-nan-base", "Invalid position"},
        {"sphere-zero-radius", "Invalid dimension"},
        {"sphere-negative-radius", "Invalid dimension"},
        {"sphere-inf-center", "Invalid position"},
    };
    return cases;
}

struct BadInfoCase {
    const char* value;
    const char* needle;
};

const std::vector<BadInfoCase>& badInfoCases() {
    static const std::vector<BadInfoCase> cases = {
        {"name", "name is empty"},
        {"utf8", "name is not valid UTF-8"},
        {"id", "id 'Bad Plugin ID!'"},
        {"version", "version '' must be"},
        {"vendor", "vendor is empty"},
        {"minhost", "requires Rad3D host >= 99.0.0"},
        {"hostfmt", "minHostVersion 'abc'"},
        {"caps", "unsupported capability bits 0x80000000"},
        {"nocaps", "no supported capabilities"},
        {"structsize", "structSize 8 does not match expected 64"},
        {"abifield", "abiVersion field 7 does not match host ABI 1"},
        {"null", "rad3d_plugin_info returned null"},
        {"throw", "rad3d_plugin_info threw a C++ exception"},
    };
    return cases;
}

constexpr const char* kEnvFail = "RAD3D_EXAMPLE_PLUGIN_FAIL";
constexpr const char* kEnvThrow = "RAD3D_EXAMPLE_PLUGIN_THROW";
constexpr const char* kEnvIgnoreError = "RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR";
constexpr const char* kEnvBadAbi = "RAD3D_EXAMPLE_PLUGIN_BAD_ABI";
constexpr const char* kEnvBadInfo = "RAD3D_EXAMPLE_PLUGIN_BAD_INFO";
constexpr const char* kEnvCount = "RAD3D_EXAMPLE_PLUGIN_COUNT";
constexpr const char* kEnvInvalid = "RAD3D_EXAMPLE_PLUGIN_INVALID";
constexpr const char* kEnvProbe = "RAD3D_EXAMPLE_PLUGIN_PROBE";
constexpr const char* kEnvNoisy = "RAD3D_EXAMPLE_PLUGIN_NOISY";

} // namespace

void verifyPlugins() {
    using namespace rad3d::plugins;

    // The hooks and probes in the example plugin are test-only switches. Start
    // from a clean environment so the default bracket behaviour is exercised.
    const char* hookNames[] = {kEnvFail, kEnvThrow, kEnvIgnoreError, kEnvBadAbi, kEnvBadInfo,
                               kEnvCount, kEnvInvalid, kEnvProbe, kEnvNoisy};
    for (const char* name : hookNames) _putenv_s(name, "");

    const fs::path exampleDll(RAD3D_EXAMPLE_PLUGIN);
    TempDir temp("plugins");
    const fs::path work = temp.path;
    PluginHost host;

    // ========================================================================
    // A. Build artifact, ABI constants and struct layout
    // ========================================================================
    check(fs::is_regular_file(exampleDll), "example plugin DLL exists (built by default)");
    check(host.hostVersion() == "1.0.0", "default host version is 1.0.0");
    check(std::string(kHostVersion) == "1.0.0", "kHostVersion constant matches the project version");
    check(kPluginAbiVersion == 1 && kPluginApiMajor == 1 && host.apiVersion() == 1,
          "ABI/API v1 constants are consistent");
    check(kMaxPrimitivesPerRun == 16 && kErrorBufferBytes == 1024 && kMaxLogLineBytes == 1024 &&
              kMaxLogBytes == 64 * 1024,
          "documented limits are 16 primitives, 1024-byte error buffer, 1024-byte lines, 64 KiB log");
    check(sizeof(Rad3DPluginInfo) == 64 && sizeof(Rad3DPluginHost) == 72,
          "C ABI struct sizes are fixed (Rad3DPluginInfo 64, Rad3DPluginHost 72)");
    check(kPluginHostRequiredSize == sizeof(Rad3DPluginHost),
          "kPluginHostRequiredSize equals the v1 host table size");

    // ========================================================================
    // B. inspect(): metadata, minHostVersion, path diagnostics, Unicode paths
    // ========================================================================
    const PluginInfo exampleInfo = host.inspect(exampleDll);
    check(exampleInfo.id == "com.rad3d.example.bracket", "inspect: id is com.rad3d.example.bracket");
    check(exampleInfo.name == "Rad3D 示例支架插件", "inspect: UTF-8 name decoded");
    check(exampleInfo.version == "1.0.0", "inspect: version");
    check(exampleInfo.vendor == "Rad3D", "inspect: vendor");
    check(contains(exampleInfo.description, "受限 Host API"), "inspect: UTF-8 description");
    check(exampleInfo.minHostVersion == "0.0.9", "inspect: minHostVersion");
    check(exampleInfo.abiVersion == kPluginAbiVersion, "inspect: abiVersion field");
    check(exampleInfo.capabilities == kPluginCapabilityAddPrimitives, "inspect: capabilities");
    check(exampleInfo.path.is_absolute() && exampleInfo.path.filename() == L"rad3d_example_plugin.dll",
          "inspect: absolute DLL path recorded");

    check(inspectAccepts(PluginHost("0.0.9"), exampleDll), "host 0.0.9 accepts a plugin requiring 0.0.9");
    check(inspectAccepts(PluginHost("0.0.10"), exampleDll), "host 0.0.10 accepts a plugin requiring 0.0.9 (numeric compare)");
    check(inspectAccepts(PluginHost("1.0.0"), exampleDll), "host 1.0.0 accepts a plugin requiring 0.0.9");
    check(inspectAccepts(PluginHost("0.0.9.0"), exampleDll), "four-component host version 0.0.9.0 accepted");
    check(inspectRejects(PluginHost("0.0.8"), exampleDll, "requires Rad3D host >= 0.0.9"),
          "host 0.0.8 rejects a plugin requiring 0.0.9");
    {
        const std::string message = inspectError(PluginHost("0.0.8"), exampleDll);
        check(contains(message, "but this host is 0.0.8"), "old-host error names the actual host version");
    }
    for (const char* bad : {"", "abc", "1..2", ".1", "1.", "1.2.3.4.5", "1.2.x", "-1.0.0", "1,2,3", "1.2.3 "}) {
        check(constructorRejects(bad), std::string("invalid host version rejected: '") + bad + "'");
    }

    const fs::path missingDll = work / L"does-not-exist.dll";
    check(inspectRejects(host, missingDll, "plugin file not found"), "inspect: missing file rejected with 'not found'");
    const fs::path directoryAsDll = work / L"a-directory.dll";
    fs::create_directories(directoryAsDll);
    check(inspectRejects(host, directoryAsDll, "not a regular file"), "inspect: directory rejected with 'not a regular file'");
    const fs::path textDll = work / L"text-file.dll";
    writeAll(textDll, "this is not a Windows DLL\n");
    check(inspectRejects(host, textDll, "cannot load plugin"), "inspect: text file rejected as load failure");
    const fs::path emptyDll = work / L"empty-file.dll";
    writeAll(emptyDll, "");
    check(inspectRejects(host, emptyDll, "cannot load plugin"), "inspect: empty file rejected as load failure");
    const fs::path systemVersionDll = systemDll(L"version.dll");
    const std::string noExportMessage = inspectError(host, systemVersionDll);
    check(contains(noExportMessage, "missing export"), "inspect: system DLL without Rad3D exports rejected");
    check(contains(noExportMessage, "rad3d_plugin_abi_version") && contains(noExportMessage, "rad3d_plugin_info") &&
              contains(noExportMessage, "rad3d_plugin_run"),
          "inspect: missing-export error names all three required exports");

    // Unicode + space in directory and file name; a renamed copy must still load.
    const fs::path unicodeDir = work / L"插件 目录";
    fs::create_directories(unicodeDir);
    const fs::path unicodeCopy = unicodeDir / L"示例 插件.dll";
    copyFile(exampleDll, unicodeCopy);
    const PluginInfo copyInfo = host.inspect(unicodeCopy);
    check(copyInfo.id == exampleInfo.id && copyInfo.name == exampleInfo.name,
          "inspect: renamed copy in a Unicode/space directory keeps plugin identity");
    check(copyInfo.path.filename() == L"示例 插件.dll" && copyInfo.path.is_absolute(),
          "inspect: Unicode path is preserved as an absolute path");

    // ========================================================================
    // C. scan(): discovery, per-entry errors, ordering, non-recursive filtering
    // ========================================================================
    const fs::path scanDir = work / L"scan-plugins";
    fs::create_directories(scanDir);
    fs::create_directories(scanDir / L"folder.dll");        // directory named *.dll: ignored
    fs::create_directories(scanDir / L"nested");            // nested plugins: not scanned
    copyFile(exampleDll, scanDir / L"rad3d_example_plugin.dll");
    copyFile(exampleDll, scanDir / L"Rad3D_Example_Copy.DLL"); // uppercase extension accepted
    copyFile(systemVersionDll, scanDir / L"no_exports.dll");   // loads but has no Rad3D exports
    writeAll(scanDir / L"broken_text.dll", "not a plugin DLL\n");
    writeAll(scanDir / L"empty.dll", "");
    writeAll(scanDir / L"readme.txt", "not a DLL; ignored");
    copyFile(exampleDll, scanDir / L"nested" / L"inner.dll");

    const auto entries = host.scan(scanDir);
    check(entries.size() == 5, "scan: only top-level regular *.dll files are reported (5 entries)");
    const std::vector<std::wstring> expectedOrder = {
        L"Rad3D_Example_Copy.DLL", L"broken_text.dll", L"empty.dll", L"no_exports.dll",
        L"rad3d_example_plugin.dll"};
    bool orderMatches = entries.size() == expectedOrder.size();
    for (std::size_t index = 0; orderMatches && index < entries.size(); ++index)
        orderMatches = entries[index].path.filename().wstring() == expectedOrder[index];
    check(orderMatches, "scan: entries are sorted deterministically by file name");
    const auto entryNamed = [&entries](const std::wstring& name) -> const PluginCatalogEntry* {
        for (const auto& entry : entries)
            if (entry.path.filename().wstring() == name) return &entry;
        return nullptr;
    };
    const auto goodCount = std::count_if(entries.begin(), entries.end(),
                                         [](const PluginCatalogEntry& entry) { return entry.ok; });
    const auto badCount = std::count_if(entries.begin(), entries.end(),
                                        [](const PluginCatalogEntry& entry) { return !entry.ok; });
    check(goodCount == 2 && badCount == 3, "scan: 2 valid and 3 invalid DLL entries (errors are per entry, no throw)");

    const PluginCatalogEntry* mainEntry = entryNamed(L"rad3d_example_plugin.dll");
    check(mainEntry && mainEntry->ok && mainEntry->error.empty(), "scan: example plugin reported ok with empty error");
    check(mainEntry && mainEntry->info.id == exampleInfo.id && mainEntry->info.path.is_absolute(),
          "scan: valid entry carries metadata and an absolute path");
    const PluginCatalogEntry* copyEntry = entryNamed(L"Rad3D_Example_Copy.DLL");
    check(copyEntry && copyEntry->ok && copyEntry->info.id == exampleInfo.id,
          "scan: renamed uppercase-extension copy is discovered and valid");
    const PluginCatalogEntry* brokenEntry = entryNamed(L"broken_text.dll");
    check(brokenEntry && !brokenEntry->ok && contains(brokenEntry->error, "cannot load plugin"),
          "scan: text DLL reported as invalid load with error");
    check(brokenEntry && brokenEntry->info.id.empty(), "scan: invalid entry has no metadata");
    const PluginCatalogEntry* emptyEntry = entryNamed(L"empty.dll");
    check(emptyEntry && !emptyEntry->ok && contains(emptyEntry->error, "cannot load plugin"),
          "scan: empty DLL reported as invalid load with error");
    const PluginCatalogEntry* noExportsEntry = entryNamed(L"no_exports.dll");
    check(noExportsEntry && !noExportsEntry->ok && contains(noExportsEntry->error, "missing export"),
          "scan: non-plugin DLL reported with missing-export error");
    check(contains(noExportsEntry ? noExportsEntry->error : "", "rad3d_plugin_run"),
          "scan: invalid-entry error names a missing export");
    check(entryNamed(L"readme.txt") == nullptr, "scan: non-DLL files are ignored");
    check(entryNamed(L"folder.dll") == nullptr, "scan: directories named *.dll are ignored");
    check(entryNamed(L"inner.dll") == nullptr, "scan: scan is non-recursive (nested plugin ignored)");

    const fs::path emptyScanDir = work / L"空 目录";
    fs::create_directories(emptyScanDir);
    check(host.scan(emptyScanDir).empty(), "scan: existing empty directory yields no entries");
    check(host.scan(work / L"missing-scan-dir").empty(), "scan: missing directory yields no entries (documented)");
    check(scanRejects(host, textDll, "not a directory"), "scan: a regular file path is rejected as not a directory");

    // ========================================================================
    // D. run() on an empty document: commit, geometry, appearance, logs, undo
    // ========================================================================
    {
        Document doc;
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok, "run empty: succeeds");
        check(contains(outcome.message, "com.rad3d.example.bracket") && contains(outcome.message, "succeeded"),
              "run empty: message names the plugin and reports success");
        check(outcome.abiVersion == kPluginAbiVersion, "run empty: ABI version reported");
        check(outcome.createdBodyIds == std::vector<int>({1, 2, 3}),
              "run empty: created ids are 1,2,3 in creation order");
        check(outcome.revisionBefore == 0 && outcome.revisionAfter == 6, "run empty: outcome revisions 0 -> 6");
        check(doc.revision() == 6, "run empty: document revision +6 (add + appearance per primitive)");
        check(doc.nextBodyId() == 4, "run empty: next body id is 4");
        check(doc.historySteps() == 6, "run empty: six undo steps recorded");
        check(doc.canUndo() && !doc.canRedo(), "run empty: undo available, redo cleared");
        check(doc.bodies().size() == 3, "run empty: three bodies committed");
        check(doc.bodies()[0].id == 1 && doc.bodies()[1].id == 2 && doc.bodies()[2].id == 3,
              "run empty: bodies are ordered by id");
        check(doc.get(1).name == L"插件支架·底板", "run empty: base name (UTF-8 / Chinese)");
        check(doc.get(2).name == L"插件支架·凸台", "run empty: boss name");
        check(doc.get(3).name == L"插件支架·球顶", "run empty: dome name");
        check(doc.get(1).color == "#3FA36B" && doc.get(1).material == "PLA", "run empty: base appearance");
        check(doc.get(2).color == "#F0A030" && doc.get(2).material == "铝",
              "run empty: boss appearance (UTF-8 material 铝)");
        check(doc.get(3).color == "#8E6CCF" && doc.get(3).material == "ABS", "run empty: dome appearance");
        check(doc.get(1).visible && doc.get(2).visible && doc.get(3).visible, "run empty: bodies are visible");

        const auto boxMetrics = doc.get(1).solid.metrics();
        check(approx(boxMetrics.size_mm[0], 60.0, 1e-5) && approx(boxMetrics.size_mm[1], 40.0, 1e-5) &&
                  approx(boxMetrics.size_mm[2], 6.0, 1e-5),
              "run empty: base box size 60x40x6 mm");
        check(relNear(boxMetrics.volume_mm3, 14400.0), "run empty: base volume 14400 mm3");
        const auto cylinderMetrics = doc.get(2).solid.metrics();
        check(approx(cylinderMetrics.size_mm[0], 24.0, 1e-4) && approx(cylinderMetrics.size_mm[1], 24.0, 1e-4) &&
                  approx(cylinderMetrics.size_mm[2], 18.0, 1e-4),
              "run empty: boss cylinder sized 24x24x18 mm");
        check(relNear(cylinderMetrics.volume_mm3, 2592.0 * std::numbers::pi),
              "run empty: boss volume 2592*pi mm3");
        const auto sphereMetrics = doc.get(3).solid.metrics();
        check(approx(sphereMetrics.size_mm[0], 16.0, 1e-4) && approx(sphereMetrics.size_mm[1], 16.0, 1e-4) &&
                  approx(sphereMetrics.size_mm[2], 16.0, 1e-4),
              "run empty: dome sphere sized 16x16x16 mm");
        check(relNear(sphereMetrics.volume_mm3, 4.0 / 3.0 * std::numbers::pi * 512.0),
              "run empty: dome volume 2048*pi/3 mm3");

    check(contains(outcome.log, "example bracket: begin (host 1.0.0, bodies=0)"),
              "run empty: begin log carries host version and initial body count from bodyCount()");
        check(contains(outcome.log, "bracket: addBox \"插件支架·底板\" -> #1") &&
                  contains(outcome.log, "bracket: addCylinder \"插件支架·凸台\" -> #2") &&
                  contains(outcome.log, "bracket: addSphere \"插件支架·球顶\" -> #3"),
              "run empty: logs each primitive with its returned body id");
        check(contains(outcome.log, "bracket: done (created 3 primitives; bodies=3)"),
              "run empty: done log reports the staged body count");
        check(lineCount(outcome.log) == 5, "run empty: exactly five log lines");

        // Undo/redo: each add and each appearance change is its own undo step;
        // the whole run is not one atomic undo step (documented limitation).
        doc.undo();
        check(doc.bodies().size() == 3 && doc.get(3).color == "#4A90D9" && doc.get(3).material == "ABS",
              "undo one step: removes only the last appearance change (dome back to default colour)");
        check(doc.revision() == 7 && doc.canRedo(), "undo one step: revision 7 and redo available");
        for (int index = 0; index < 5; ++index) doc.undo();
        check(doc.bodies().empty(), "undo six steps: the whole plugin run is undone");
        check(!doc.canUndo() && doc.canRedo(), "undo six steps: undo stack empty, redo available");
        check(doc.revision() == 12, "undo six steps: revision advanced to 12");
        check(doc.nextBodyId() == 4, "undo six steps: Document undo keeps next body id at 4");
        for (int index = 0; index < 6; ++index) doc.redo();
        check(doc.bodies().size() == 3, "redo six steps: bodies restored");
        check(doc.get(1).color == "#3FA36B" && doc.get(2).material == "铝" &&
                  doc.get(3).name == L"插件支架·球顶",
              "redo six steps: names and appearances restored");
        check(doc.revision() == 18 && !doc.canRedo(), "redo six steps: revision 18, redo stack empty");

        const auto second = host.run(exampleDll, doc);
        check(second.ok, "second run on the same document succeeds");
        check(second.createdBodyIds == std::vector<int>({4, 5, 6}), "second run: ids continue at 4,5,6");
        check(second.revisionBefore == 18 && second.revisionAfter == 24, "second run: revisions 18 -> 24");
        check(doc.bodies().size() == 6 && doc.nextBodyId() == 7, "second run: six bodies, next id 7");
        check(doc.get(4).name == L"插件支架·底板" && doc.get(6).name == L"插件支架·球顶",
              "second run: appended bodies carry the example names");
        check(contains(second.log, "bodies=3"), "second run: bodyCount() sees the three existing bodies");
        check(contains(second.log, "bodies=6"), "second run: bodyCount() includes staged primitives");
        check(doc.historySteps() == 12, "second run: original six undo steps are preserved and six appended");

        Document other;
        const auto otherOutcome = host.run(exampleDll, other);
        check(otherOutcome.ok && otherOutcome.createdBodyIds == std::vector<int>({1, 2, 3}) &&
                  other.revision() == 6,
              "a second document starts from its own ids and revision");
        check(doc.revision() == 24 && doc.bodies().size() == 6,
              "running on another document does not affect the first document");
    }

    // ========================================================================
    // E. run() on an existing document: only appends, preserves prior state and
    //    the prior undo history (plugin steps are appended after it)
    // ========================================================================
    {
        Document doc;
        const int originalId = doc.add(L"已有体", Solid::box(10, 10, 20, {5, 5, 5}));
        doc.setAppearance(originalId, "#123456", "PETG");
        check(doc.revision() == 2 && doc.historySteps() == 2 && doc.nextBodyId() == 2,
              "existing doc: prepared with one body, custom appearance and two undo steps");
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok, "existing doc: run succeeds");
        check(outcome.revisionBefore == 2 && outcome.revisionAfter == 8, "existing doc: revisions 2 -> 8");
        check(outcome.createdBodyIds == std::vector<int>({2, 3, 4}), "existing doc: new ids 2,3,4 (no collision)");
        check(doc.revision() == 8 && doc.historySteps() == 8 && doc.nextBodyId() == 5,
              "existing doc: rev/steps/nextId advanced without dropping history");
        check(doc.bodies().size() == 4, "existing doc: four bodies after the run");
        const Body& original = doc.get(originalId);
        check(original.name == L"已有体" && original.color == "#123456" && original.material == "PETG",
              "existing doc: original name and appearance untouched");
        check(approx(original.solid.metrics().volume_mm3, 2000.0, 1e-6),
              "existing doc: original geometry untouched");
        check(doc.get(2).name == L"插件支架·底板" && doc.get(4).name == L"插件支架·球顶",
              "existing doc: plugin bodies appended after the original");
    check(contains(outcome.log, "begin (host 1.0.0, bodies=1)"),
              "existing doc: bodyCount() reports the pre-existing body");

        for (int index = 0; index < 6; ++index) doc.undo();
        check(doc.bodies().size() == 1 && doc.get(originalId).color == "#123456" &&
                  doc.get(originalId).material == "PETG",
              "existing doc: undoing six steps restores the original document");
        check(doc.revision() == 14 && doc.historySteps() == 8 && doc.canUndo() && doc.canRedo(),
              "existing doc: original undo history is preserved across the plugin run");
        doc.undo();
        check(doc.bodies().size() == 1 && doc.get(originalId).color == "#4A90D9" &&
                  doc.get(originalId).material == "ABS",
              "existing doc: one more undo removes the original appearance change");
        check(doc.canUndo() && doc.revision() == 15, "existing doc: the original add is still undoable");
        doc.undo();
        check(doc.bodies().empty() && !doc.canUndo() && doc.canRedo() && doc.revision() == 16,
              "existing doc: original history can be undone back to the empty document");
        doc.redo();
        check(doc.bodies().size() == 1 && doc.get(originalId).color == "#4A90D9",
              "existing doc: redo replays the original add");
        doc.redo();
        check(doc.bodies().size() == 1 && doc.get(originalId).color == "#123456" &&
                  doc.get(originalId).material == "PETG",
              "existing doc: redo restores the original appearance");
        check(doc.revision() == 18, "existing doc: redo revision is 18");
        for (int index = 0; index < 6; ++index) doc.redo();
        check(doc.bodies().size() == 4 && !doc.canRedo() && doc.revision() == 24,
              "existing doc: redo replays all six plugin steps to the post-run state");
    }

    // ========================================================================
    // F. run() with active parametric feature history (R18 integration)
    // ========================================================================
    {
        Document doc;
        Sketch sketch;
        sketch.name = L"底座草图";
        sketch.plane = Plane{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
        sketch.profiles.push_back(Profile::rectangle({0, 0}, {20, 15}));
        SketchFeatureRequest request;
        request.sketch = sketch;
        request.operation = FeatureOp::NewBody;
        request.form = 0;
        request.extent = 8;
        request.name = L"拉伸底座";
        const int bodyId = doc.applySketchFeature(request);
        check(bodyId == 1 && doc.bodies().size() == 1, "feature doc: one parametric body created");
        check(doc.hasFeatureHistory() && !doc.featureHistory().detached && doc.featureHistory().list.size() == 1,
              "feature doc: active (non-detached) feature history");
        check(relNear(doc.get(bodyId).solid.metrics().volume_mm3, 2400.0),
              "feature doc: extruded volume 20x15x8 = 2400 mm3");
        const std::uint64_t baseRevision = doc.revision();
        const std::size_t baseSteps = doc.historySteps();
        const fs::path featureDir = work / L"feature-history";
        fs::create_directories(featureDir);

        {
            ScopedEnv env(kEnvFail, "1");
            const DocSnapshot before = snapshotOf(doc, featureDir, "feature-fail");
            const auto outcome = host.run(exampleDll, doc);
            check(!outcome.ok, "feature doc + failing run: run fails");
            check(contains(outcome.message, "requested failure"),
                  "feature doc + failing run: plugin error propagated");
            check(doc.hasFeatureHistory() && !doc.featureHistory().detached &&
                      doc.featureHistory().list.size() == 1,
                  "feature doc + failing run: feature history stays attached and intact");
            check(doc.revision() == before.revision && doc.historySteps() == before.steps &&
                      doc.bodies().size() == 1,
                  "feature doc + failing run: revision, history and bodies unchanged");
            check(saveAndRead(doc, featureDir, "feature-fail") == before.serialized,
                  "feature doc + failing run: serialized document bytes unchanged");
        }

        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok && outcome.createdBodyIds == std::vector<int>({2, 3, 4}),
              "feature doc: successful run appends ids 2,3,4");
        check(doc.bodies().size() == 4 && doc.revision() == baseRevision + 6 &&
                  doc.historySteps() == baseSteps + 6,
              "feature doc: rev/steps advanced by six after the run");
        check(doc.featureHistory().detached && doc.featureHistory().detachReason == "Add body",
              "feature doc: adding plugin bodies marks the R18 feature history detached");
        check(doc.featureHistory().list.size() == 1 && doc.feature(1).resultBodyId == 1,
              "feature doc: recorded feature list is preserved");
        check(relNear(doc.get(1).solid.metrics().volume_mm3, 2400.0),
              "feature doc: parametric body geometry unchanged by the append");
        {
            std::string error;
            const bool rebuilt = doc.rebuildFeatureHistory(error);
            check(!rebuilt && contains(error, "detached"),
                  "feature doc: detached history refuses parametric rebuild after plugin edits");
        }
        for (int index = 0; index < 6; ++index) doc.undo();
        check(doc.bodies().size() == 1 && !doc.featureHistory().detached &&
                  doc.featureHistory().list.size() == 1 && doc.featureHistory().detachReason.empty(),
              "feature doc: undoing the six plugin steps re-attaches the original feature history");
        check(relNear(doc.get(1).solid.metrics().volume_mm3, 2400.0),
              "feature doc: original body survives the undo");
        {
            std::string error;
            const bool rebuilt = doc.rebuildFeatureHistory(error);
            check(rebuilt && error.empty() && doc.bodies().size() == 1 &&
                      relNear(doc.get(1).solid.metrics().volume_mm3, 2400.0) &&
                      !doc.featureHistory().detached,
                  "feature doc: parametric rebuild works again after undoing the plugin run");
        }
    }

    // ========================================================================
    // G. Failure modes and rollback guarantees
    // ========================================================================
    const fs::path failDir = work / L"failure-cases";
    fs::create_directories(failDir);

    // G1. Plugin explicitly fails after staging all three primitives.
    {
        Document doc;
        const int originalId = doc.add(L"已有体", Solid::box(10, 10, 10));
        doc.setAppearance(originalId, "#123456", "PETG");
        {
            ScopedEnv env(kEnvFail, "1");
            const auto outcome = expectRunFailureUnchanged(
                host, exampleDll, doc, failDir, "fail", "FAIL hook",
                "example plugin requested failure after staging 3 primitives", "addBox");
            check(contains(outcome.message, "com.rad3d.example.bracket"),
                  "FAIL hook: message names the failing plugin");
            check(outcome.abiVersion == kPluginAbiVersion, "FAIL hook: ABI version reported");
            check(lineCount(outcome.log) == 4,
                  "FAIL hook: four log lines collected (begin + three adds, no done line)");
            check(contains(outcome.log, "addBox") && contains(outcome.log, "addCylinder") &&
                      contains(outcome.log, "addSphere"),
                  "FAIL hook: log proves all three primitives were staged before the failure");
            check(!contains(outcome.log, "bracket: done"),
                  "FAIL hook: no done log line for a failed run");
        }
        // Env cleared by ScopedEnv: the next run must succeed and continue ids.
        const auto success = host.run(exampleDll, doc);
        check(success.ok && success.createdBodyIds == std::vector<int>({2, 3, 4}),
              "FAIL hook cleared: next run succeeds and ids continue at 2,3,4");
        check(doc.bodies().size() == 4 && doc.get(1).color == "#123456" &&
                  doc.get(1).material == "PETG",
              "FAIL hook cleared: discarded staging left no trace; original body intact");
        check(doc.revision() == 8 && doc.historySteps() == 8,
              "FAIL hook cleared: revision/steps advance only for the successful run");
    }

    // G2. C++ exception escaping rad3d_plugin_run() is caught at the boundary.
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        ScopedEnv env(kEnvThrow, "1");
        const auto outcome = expectRunFailureUnchanged(
            host, exampleDll, doc, failDir, "throw", "THROW hook",
            "threw a C++ exception across the ABI boundary", "throw hook: staged one box -> #2");
        check(contains(outcome.message, "uncaught C++ exception after staging"),
              "THROW hook: the exception message is preserved across the ABI boundary");
        check(contains(outcome.message, "com.rad3d.example.bracket"),
              "THROW hook: message names the plugin");
    }

    // G3. Plugin ignores a failed host call and returns 1: the host still rejects.
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        ScopedEnv env(kEnvIgnoreError, "1");
        const auto outcome = expectRunFailureUnchanged(
            host, exampleDll, doc, failDir, "ignore-error", "IGNORE_ERROR hook",
            "reported success after a host call failed", "ignore-error probe");
        check(contains(outcome.message, "color must be #RRGGBB"),
              "IGNORE_ERROR hook: host lastError is included in the failure message");
        check(contains(outcome.log, "ignore-error probe: addBox returned 0") &&
                  contains(outcome.log, "lastError='addBox failed: color must be #RRGGBB'"),
              "IGNORE_ERROR hook: plugin could read the host error via lastError()");
    }

    // G3b. A later successful add does not clear an earlier host error: the run
    //      stays poisoned and is rejected even though the plugin returns 1.
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        ScopedEnv env(kEnvIgnoreError, "2");
        const auto outcome = expectRunFailureUnchanged(
            host, exampleDll, doc, failDir, "ignore-error-recover", "IGNORE_ERROR=2 hook",
            "reported success after a host call failed", "ignore-error probe: addBox returned 0");
        check(contains(outcome.message, "color must be #RRGGBB"),
              "IGNORE_ERROR=2 hook: the first host error is still reported");
        check(contains(outcome.log, "recovery addBox returned 2, lastError='addBox failed: color must be #RRGGBB'"),
              "IGNORE_ERROR=2 hook: a later successful add does not clear the host's sticky error");
        check(contains(outcome.log, "recovery addBox returned 2"),
              "IGNORE_ERROR=2 hook: the recovery add was staged (and then discarded with the run)");
    }

    // G4. Primitive quota: 17 boxes exceed kMaxPrimitivesPerRun; 16 are accepted.
    //     A full run adds at most 16 * 2 = 32 undo steps, which fits Document's
    //     default 50-step undo budget (so undo-all works for a full run).
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        ScopedEnv env(kEnvCount, "17");
        const auto outcome = expectRunFailureUnchanged(
            host, exampleDll, doc, failDir, "quota-17", "quota 17",
            "primitive limit reached (max 16 primitives per run)", "array: addBox '插件阵列·16' -> #17");
        check(contains(outcome.message, "插件阵列·17"),
              "quota 17: the failed add is identified by name");
        check(!contains(outcome.log, "array: addBox '插件阵列·17'"),
              "quota 17: the 17th primitive was never staged");
        check(contains(outcome.log, "array: addBox '插件阵列·1' -> #2"),
              "quota 17: earlier primitives were staged before the limit was hit");
    }
    {
        Document doc;
        ScopedEnv env(kEnvCount, "16");
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok, "quota boundary: exactly 16 boxes are accepted");
        check(outcome.createdBodyIds.size() == 16 && doc.bodies().size() == 16,
              "quota boundary: 16 bodies created and committed");
        check(doc.revision() == 32, "quota boundary: revision advanced by 2 per box (add + appearance)");
        check(doc.historySteps() == 32, "quota boundary: 32 undo steps fit the default 50-step budget");
        check(outcome.createdBodyIds.front() == 1 && outcome.createdBodyIds.back() == 16,
              "quota boundary: ids run from 1 to 16");
        check(doc.get(16).name == L"插件阵列·16" && doc.get(16).color == "#4A90D9" &&
                  doc.get(16).material == "PLA",
              "quota boundary: last body carries name, colour and material");
        check(contains(outcome.log, "array: done (16 boxes)"), "quota boundary: done log for 16 boxes");
        for (int index = 0; index < 32; ++index) doc.undo();
        check(doc.bodies().empty() && doc.revision() == 64 && !doc.canUndo(),
              "quota boundary: 32 undo steps remove every box and exhaust the stack");
        for (int index = 0; index < 32; ++index) doc.redo();
        check(doc.bodies().size() == 16 && doc.get(16).id == 16 && doc.revision() == 96,
              "quota boundary: 32 redo steps restore all boxes");
    }

    // G5. ABI mismatch is rejected before info/run are used; document untouched.
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        {
            ScopedEnv env(kEnvBadAbi, "1");
            check(inspectRejects(host, exampleDll, "ABI version mismatch"),
                  "BAD_ABI: inspect rejects with an ABI mismatch");
            const std::string message = inspectError(host, exampleDll);
            check(contains(message, "plugin reports ABI 999") && contains(message, "host supports ABI 1"),
                  "BAD_ABI: message names both reported and supported ABI");
            const auto outcome = expectRunFailureUnchanged(
                host, exampleDll, doc, failDir, "bad-abi", "BAD_ABI", "ABI version mismatch");
            check(outcome.log.empty(), "BAD_ABI: rad3d_plugin_run was never called (log empty)");
            check(outcome.abiVersion == 0, "BAD_ABI: no ABI version attributed to a rejected plugin");
        }
        check(host.inspect(exampleDll).id == exampleInfo.id, "BAD_ABI cleared: inspect succeeds again");
    }

    // G5b. Exceptions thrown by the metadata exports are converted into clean
    //      failures (no exception escapes inspect/run as an unhandled error).
    {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        {
            ScopedEnv env(kEnvBadAbi, "throw");
            check(inspectRejects(host, exampleDll, "rad3d_plugin_abi_version threw a C++ exception"),
                  "BAD_ABI=throw: inspect converts the ABI-query exception into a clear error");
            const auto outcome = expectRunFailureUnchanged(
                host, exampleDll, doc, failDir, "bad-abi-throw", "BAD_ABI=throw",
                "rad3d_plugin_abi_version threw a C++ exception");
            check(contains(outcome.message, "rad3d_plugin_abi_version failed"),
                  "BAD_ABI=throw: plugin exception text is preserved");
            check(outcome.log.empty(), "BAD_ABI=throw: plugin run was never called");
        }
        check(host.inspect(exampleDll).id == exampleInfo.id, "BAD_ABI=throw cleared: inspect succeeds again");
    }

    // G6. Host older than the plugin's minHostVersion: inspect and run reject.
    {
        PluginHost oldHost("0.0.8");
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        check(inspectRejects(oldHost, exampleDll, "requires Rad3D host >= 0.0.9"),
              "old host: inspect rejects the example plugin");
        const auto outcome = expectRunFailureUnchanged(
            oldHost, exampleDll, doc, failDir, "old-host", "old host", "requires Rad3D host >= 0.0.9");
        check(contains(outcome.message, "but this host is 0.0.8"),
              "old host: run message names the actual host version");
        check(outcome.log.empty(), "old host: plugin run was not called");
    }

    // G7. Metadata validation matrix (one bad field per hook value).
    for (const auto& badInfo : badInfoCases()) {
        Document doc;
        doc.add(L"已有体", Solid::box(10, 10, 10));
        const std::string prefix = std::string("bad metadata '") + badInfo.value + "'";
        ScopedEnv env(kEnvBadInfo, badInfo.value);
        check(inspectRejects(host, exampleDll, badInfo.needle),
              prefix + ": inspect rejects ('" + badInfo.needle + "')");
        const auto outcome = expectRunFailureUnchanged(host, exampleDll, doc, failDir,
                                                        std::string("badinfo-") + badInfo.value,
                                                        prefix, badInfo.needle);
        check(outcome.log.empty(), prefix + ": plugin run was not called (log empty)");
    }
    check(host.inspect(exampleDll).id == exampleInfo.id, "bad metadata hooks cleared: inspect succeeds again");

    // G8. Bad paths through run(): load failures never touch the document.
    {
        const fs::path noExportsCopy = work / L"no_exports_copy.dll";
        copyFile(systemVersionDll, noExportsCopy);
        struct PathCase {
            fs::path path;
            const char* needle;
            const char* label;
        };
        const std::vector<PathCase> cases = {
            {missingDll, "plugin file not found", "missing file"},
            {textDll, "cannot load plugin", "text file"},
            {emptyDll, "cannot load plugin", "empty file"},
            {directoryAsDll, "not a regular file", "directory"},
            {noExportsCopy, "missing export", "DLL without Rad3D exports"},
        };
        for (const auto& item : cases) {
            Document doc;
            doc.add(L"已有体", Solid::box(10, 10, 10));
            const std::string prefix = std::string("run bad path (") + item.label + ")";
            const auto outcome = expectRunFailureUnchanged(
                host, item.path, doc, failDir, std::string("path-") + item.label, prefix, item.needle);
            check(outcome.log.empty(), prefix + ": no plugin log is produced");
        }
    }

    // G9. Invalid add* arguments: each is rejected with a host error and the
    //     whole run fails, leaving the document untouched.
    {
        const fs::path invalidDir = work / L"invalid-arguments";
        fs::create_directories(invalidDir);
        for (const auto& invalid : invalidCases()) {
            Document doc;
            doc.add(L"已有体", Solid::box(10, 10, 10));
            const std::string prefix = std::string("invalid add (") + invalid.name + ")";
            ScopedEnv env(kEnvInvalid, invalid.name);
            const DocSnapshot before = snapshotOf(doc, invalidDir, invalid.name);
            const auto outcome = host.run(exampleDll, doc);
            check(!outcome.ok, prefix + ": run fails");
            check(contains(outcome.message, "correctly rejected"),
                  prefix + ": plugin confirms the host rejected the call");
            check(contains(outcome.message, invalid.needle),
                  prefix + ": host error contains '" + invalid.needle + "'");
            check(outcome.createdBodyIds.empty(), prefix + ": no body ids reported");
            check(contains(outcome.log, "host rejected invalid '" + std::string(invalid.name) + "' call"),
                  prefix + ": rejection is visible in the plugin log");
            check(doc.revision() == before.revision && doc.nextBodyId() == before.nextId &&
                      doc.bodies().size() == before.bodies,
                  prefix + ": revision, next id and body count unchanged");
            check(saveAndRead(doc, invalidDir, invalid.name) == before.serialized,
                  prefix + ": serialized document bytes unchanged");
        }
        // All hooks are now cleared (ScopedEnv destroyed per iteration).
        Document doc;
        const auto good = host.run(exampleDll, doc);
        check(good.ok && doc.bodies().size() == 3, "invalid-argument hooks cleared: default run succeeds again");
    }

    // ========================================================================
    // H. Normalisation, boundary values, log caps and post-failure recovery
    // ========================================================================
    {
        Document doc;
        ScopedEnv env(kEnvProbe, "normalize");
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok && outcome.createdBodyIds == std::vector<int>({1}), "probe normalize: one body committed");
        const Body& body = doc.get(1);
        check(body.name == L"插件探针·归一化🧩",
              "probe normalize: CJK + middle dot + 4-byte emoji name round-trips");
        check(body.color == "#A1B2C3", "probe normalize: lowercase colour normalised to uppercase");
        check(body.material == "PLA", "probe normalize: padded material trimmed");
        check(relNear(body.solid.metrics().volume_mm3, 400.0, 1e-6), "probe normalize: box volume 400 mm3");
        check(doc.revision() == 2 && doc.historySteps() == 2, "probe normalize: rev/steps advanced by 2");
    }
    {
        Document doc;
        ScopedEnv env(kEnvProbe, "boundary");
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok, "probe boundary: 128-byte name and 64-byte material accepted");
        const Body& body = doc.get(1);
        check(body.name == std::wstring(128, L'n'), "probe boundary: 128-byte name stored in full");
        check(body.material == std::string(64, 'M'), "probe boundary: 64-byte material stored in full");
        check(body.color == "#ABCDEF" && approx(body.solid.metrics().volume_mm3, 512.0, 1e-6),
              "probe boundary: colour and geometry correct");
    }
    {
        Document doc;
        ScopedEnv env(kEnvNoisy, "1");
        const auto outcome = host.run(exampleDll, doc);
        check(outcome.ok, "noisy: run still succeeds while the host caps the log");
        check(outcome.createdBodyIds.size() == 3 && doc.bodies().size() == 3,
              "noisy: primitives are committed normally");
        check(!outcome.log.empty() && outcome.log.size() <= kMaxLogBytes,
              "noisy: total log respects kMaxLogBytes");
        check(contains(outcome.log, "[log truncated]"), "noisy: total-log truncation marker present");
        check(contains(outcome.log, " [truncated]"), "noisy: per-line truncation marker present");
        check(outcome.log.rfind("example bracket: begin", 0) == 0,
              "noisy: the first line is preserved");
        std::size_t longestLine = 0;
        std::size_t lines = 0;
        for (std::size_t start = 0; start < outcome.log.size();) {
            const auto end = outcome.log.find('\n', start);
            if (end == std::string::npos) break;
            longestLine = std::max(longestLine, end - start);
            ++lines;
            start = end + 1;
        }
        check(longestLine <= kMaxLogLineBytes + 16,
              "noisy: no log line exceeds the per-line cap plus marker");
        check(lines > 500, "noisy: many lines are retained before the total cap is hit");
    }

    std::cout << "PASS plugins (" << passed << " checks)" << std::endl;
}
