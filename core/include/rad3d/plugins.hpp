// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
// Rad3D restricted plugin API prototype (R21, development builds only).
//
// ============================================================================
// SECURITY MODEL / 安全边界 — read before loading any plugin
// ============================================================================
// This is an IN-PROCESS NATIVE DLL extension point for trusted developer code.
// There is NO sandbox, NO code-signing check, NO permission isolation and NO
// plugin store. A plugin is loaded into the host process and therefore has all
// the privileges of the host process: it can call Win32/CRT APIs directly, read
// and write files, inspect host memory, and crash or take over the process.
// The restricted Rad3DPluginHost table only defines the *supported* surface; it
// does not confine what a native DLL can do. Load only plugins you built or
// otherwise trust. The example plugin is a development-environment sample only.
//
// ABI v1 targets Windows x64 MSVC C++20 builds from the same toolchain (dynamic
// CRT). It is a prototype for development-environment extensions, not a stable
// public SDK. The v1 host requires structSize to match its own structs exactly;
// a future ABI version may append fields. structSize is checked before any other
// field is read.
//
// Host guarantees for PluginHost::run():
//  * The plugin receives only the Rad3DPluginHost table. The host never passes a
//    Document, OCCT type, file path or filesystem handle to the plugin.
//  * Supported calls append primitives with appearance metadata to a STAGED copy
//    of the document, read the staged body count, and append log lines. There is
//    no API to read geometry, edit/remove existing bodies, undo/redo or do file
//    I/O through the host.
//  * On any failure (load/validation failure, non-1 return, any failed host call,
//    escaping C++ exception) the staged copy is discarded: the target Document
//    keeps its bodies, revision, next ids, undo history and feature history.
//  * On success the staged copy replaces the target Document. The new primitives
//    are ordinary edits in the existing undo stack: each body add and each
//    appearance change is its own undo step. A whole plugin run is NOT a single
//    atomic undo step; undoing the run takes one undo per step.
//  * At most kMaxPrimitivesPerRun primitives can be added per run; extra calls
//    fail and fail the run. Log lines are capped per line and in total.
//  * Host callbacks must be called on the thread that called run(), only while
//    run() is executing. Host callbacks never throw into the plugin, and the
//    host does not call back into the plugin after run() returns.
//  * A plugin crash (access violation, abort, std::terminate, ...) can still take
//    down the host; SEH/access violations are NOT caught. Only C++ exceptions
//    escaping rad3d_plugin_run() are caught, and only when host and plugin share
//    the same MSVC runtime/toolchain (development builds).
//
// Loading: LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH), GetProcAddress for
// the three exports below, ABI/API version and metadata validation, then the
// restricted host table is filled. The DLL is unloaded via RAII on every path.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <type_traits>
#include <vector>

namespace rad3d {
class Document; // host-side API only; the plugin never receives a Document
}

namespace rad3d::plugins {

// ---- ABI / API constants ---------------------------------------------------
// kPluginAbiVersion covers binary layout and exported symbol names. Bump it on
// any incompatible change to the structs or exports below.
inline constexpr std::uint32_t kPluginAbiVersion = 1;
// kPluginApiMajor is the semantic host-API level carried in
// Rad3DPluginHost::apiVersion. ABI v1 defines API major 1.
inline constexpr std::uint32_t kPluginApiMajor = 1;
// Host version advertised to plugins and used for minHostVersion checks.
// Keep in sync with project(Rad3D VERSION ...) in CMakeLists.txt.
inline constexpr const char* kHostVersion = "1.0.0";

// Capability bits reported in Rad3DPluginInfo::capabilities. v1 supports only
// appending primitives through the restricted host table.
inline constexpr std::uint32_t kPluginCapabilityAddPrimitives = 1u << 0;

// Limits guaranteed by the host for ABI v1.
// 16 primitives per run: each primitive adds up to two undo steps (body add +
// appearance change), so a maximal run appends at most 32 steps and stays inside
// Document's default 50-step undo budget when the pre-existing history is short.
// Document's own history budget still applies to deeper histories.
inline constexpr std::size_t kMaxPrimitivesPerRun = 16;
inline constexpr std::size_t kMaxLogBytes = 64 * 1024;
inline constexpr std::size_t kMaxLogLineBytes = 1024;
inline constexpr std::size_t kErrorBufferBytes = 1024;

// The host passes a NUL-terminated UTF-8 error buffer of kErrorBufferBytes to
// rad3d_plugin_run() and forces the last byte to NUL after the call.

} // namespace rad3d::plugins

#if defined(_WIN32)
#  if defined(RAD3D_PLUGIN_BUILD)
#    define RAD3D_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#  else
#    define RAD3D_PLUGIN_EXPORT extern "C"
#  endif
#  define RAD3D_PLUGIN_CALL __cdecl
#else
#  define RAD3D_PLUGIN_EXPORT extern "C"
#  define RAD3D_PLUGIN_CALL
#endif

// ---- C ABI data structures (POD, shared by host and plugin) ----------------

// Plugin metadata returned by rad3d_plugin_info(). All char* point to
// NUL-terminated UTF-8 strings owned by the plugin; they must stay valid until
// the DLL is unloaded (typically string literals or static storage). `id` is
// restricted to lowercase ASCII [a-z0-9._-], 3..64 chars, starting and ending
// with a letter/digit and without "..". `minHostVersion` is a dotted numeric
// version (for example "0.0.9") that the host must be at least.
struct Rad3DPluginInfo {
    std::uint32_t structSize;   // = sizeof(Rad3DPluginInfo)
    std::uint32_t abiVersion;   // = rad3d::plugins::kPluginAbiVersion
    const char* id;
    const char* name;
    const char* version;
    const char* vendor;
    const char* description;    // may be empty
    const char* minHostVersion;
    std::uint32_t capabilities; // bit mask of rad3d::plugins::kPluginCapability*
};

// Restricted host table passed by pointer to rad3d_plugin_run(). Every callback
// takes the opaque `user` pointer first and must be invoked on the calling (run)
// thread. Callbacks never throw into the plugin.
//
// `bodyCount` returns the number of bodies in the STAGED document, i.e. the
// original body count plus primitives added so far in this run.
//
// `addBox`      appends a box with minimum corner (x, y, z) and size (sx, sy, sz)
//               in millimetres.
// `addCylinder` appends a Z-axis cylinder with base centre (x, y, z), `radius`
//               and `height` in millimetres (extends from z to z + height).
// `addSphere`   appends a sphere with centre (x, y, z) and `radius` in mm.
//
// Each add* call takes a UTF-8 name (1..128 bytes, no control characters, not
// whitespace only), a "#RRGGBB" colour (normalised to uppercase hex on storage)
// and a UTF-8 material name (trimmed, 1..64 bytes, no control characters).
// It returns the positive body id on success, or 0 on failure; on failure
// `lastError()` describes the problem for as long as the run continues (the
// error text is also a reason for the host to reject the whole run).
//
// `log` appends one UTF-8 log line to the run log (capped at
// kMaxLogLineBytes per line and kMaxLogBytes in total).
// `lastError` returns the UTF-8 reason of the most recent failed host call, or
// an empty string. A failed host call poisons the whole run: the host will not
// commit the staged copy and will reject the run even if the plugin later calls
// other functions or returns 1. The host never clears the error during the run,
// so a plugin can always read it after a 0 return. The pointer is owned by the
// host and valid until the end of the run.
//
// No other document operation is exposed: there is no way to read geometry,
// change or remove existing bodies, call undo/redo or access files through the
// host API.
struct Rad3DPluginHost {
    std::uint32_t structSize; // = sizeof(Rad3DPluginHost)
    std::uint32_t apiVersion; // = rad3d::plugins::kPluginApiMajor
    const char* hostVersion;  // dotted numeric host version, e.g. "0.0.9"
    void* user;               // opaque host context, pass through to callbacks
    void (RAD3D_PLUGIN_CALL* log)(void* user, const char* utf8Message);
    std::uint32_t (RAD3D_PLUGIN_CALL* bodyCount)(void* user);
    std::uint32_t (RAD3D_PLUGIN_CALL* addBox)(void* user, const char* utf8Name,
                                              double x, double y, double z,
                                              double sx, double sy, double sz,
                                              const char* color, const char* material);
    std::uint32_t (RAD3D_PLUGIN_CALL* addCylinder)(void* user, const char* utf8Name,
                                                   double radius, double height,
                                                   double x, double y, double z,
                                                   const char* color, const char* material);
    std::uint32_t (RAD3D_PLUGIN_CALL* addSphere)(void* user, const char* utf8Name,
                                                 double radius,
                                                 double x, double y, double z,
                                                 const char* color, const char* material);
    const char* (RAD3D_PLUGIN_CALL* lastError)(void* user);
};

namespace rad3d::plugins {
inline constexpr std::size_t kPluginHostRequiredSize = sizeof(Rad3DPluginHost);

// Version of the host table that a v1 plugin must receive. A plugin checks
// `host->structSize >= kPluginHostRequiredSize` before dereferencing callbacks.
using PluginAbiVersionFn = std::uint32_t (RAD3D_PLUGIN_CALL*)(void);
using PluginInfoFn = const Rad3DPluginInfo* (RAD3D_PLUGIN_CALL*)(void);
using PluginRunFn = int (RAD3D_PLUGIN_CALL*)(const Rad3DPluginHost* host, char* error,
                                             std::size_t errorSize);
} // namespace rad3d::plugins

static_assert(std::is_standard_layout_v<Rad3DPluginInfo> &&
                  std::is_trivially_copyable_v<Rad3DPluginInfo>,
              "Rad3DPluginInfo must be a C ABI POD");
static_assert(std::is_standard_layout_v<Rad3DPluginHost> &&
                  std::is_trivially_copyable_v<Rad3DPluginHost>,
              "Rad3DPluginHost must be a C ABI POD");

// ---- Required plugin exports (C linkage, __cdecl) ---------------------------
// Every plugin DLL must export exactly these three symbols:
//
//   std::uint32_t rad3d_plugin_abi_version(void);
//       Returns rad3d::plugins::kPluginAbiVersion. Checked before any other
//       plugin function is called; a mismatch rejects the DLL.
//
//   const Rad3DPluginInfo* rad3d_plugin_info(void);
//       Returns a pointer to static plugin metadata. May be called more than
//       once; the pointer must remain valid until the DLL is unloaded. The host
//       validates structSize, abiVersion, id, name, version, vendor,
//       minHostVersion and capabilities.
//
//   int rad3d_plugin_run(const Rad3DPluginHost* host, char* error, std::size_t errorSize);
//       Performs the plugin's work against the staged document using only the
//       host table. Returns 1 on success and any other value (0 is conventional)
//       on failure, optionally writing a NUL-terminated UTF-8 message into the
//       error buffer. The plugin should catch its own exceptions; a C++ exception
//       escaping this call is caught by the host and treated as failure, but
//       only when host and plugin use the same toolchain/runtime.
//
// Defines: build a plugin with RAD3D_PLUGIN_BUILD so these declarations carry
// __declspec(dllexport). Host/tests include this header without that define.
RAD3D_PLUGIN_EXPORT std::uint32_t RAD3D_PLUGIN_CALL rad3d_plugin_abi_version(void);
RAD3D_PLUGIN_EXPORT const Rad3DPluginInfo* RAD3D_PLUGIN_CALL rad3d_plugin_info(void);
RAD3D_PLUGIN_EXPORT int RAD3D_PLUGIN_CALL rad3d_plugin_run(const Rad3DPluginHost* host,
                                                            char* error, std::size_t errorSize);

// ---- Host-side C++ API (not visible to / used by the plugin) ----------------
namespace rad3d::plugins {

// Validated metadata of one plugin DLL.
struct PluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string vendor;
    std::string description;
    std::string minHostVersion;
    std::uint32_t abiVersion = 0;
    std::uint32_t capabilities = 0;
    std::filesystem::path path; // absolute path of the inspected DLL
};

// One entry returned by PluginHost::scan(). A directory may contain DLLs that
// are not Rad3D plugins or fail validation; scan reports them as ok == false
// with a human-readable error instead of throwing.
struct PluginCatalogEntry {
    std::filesystem::path path; // directory / file name as discovered
    bool ok = false;
    PluginInfo info;            // valid only when ok == true
    std::string error;          // non-empty when ok == false
};

// Result of PluginHost::run(). `createdBodyIds` is populated only when ok is
// true; on failure it is empty because the staged copy was discarded. `message`
// is a short human-readable summary (success) or reason (failure). `log` holds
// the plugin's log lines, one per line, capped at kMaxLogBytes. Revisions are
// the target document's revision immediately before and after the call; on
// failure they are equal.
struct PluginRunOutcome {
    bool ok = false;
    std::uint32_t abiVersion = 0;
    std::vector<int> createdBodyIds;
    std::string message;
    std::string log;
    std::uint64_t revisionBefore = 0;
    std::uint64_t revisionAfter = 0;
};

// Host-side plugin manager. Stateless apart from the advertised host version.
// All methods execute synchronously on the calling thread. A Document must not
// be shared between concurrent run() calls. Not thread-safe to call run() on
// the same Document from several threads at once.
//
// Security note: inspect/scan/run load the DLL into this process. Validation of
// metadata and ABI happens *after* the DLL's initialisers have run, so loading a
// DLL already executes trusted-or-malicious native code. There is no sandbox.
class PluginHost {
public:
    // Uses rad3d::plugins::kHostVersion as the advertised host version.
    PluginHost();
    // Advertises a custom dotted numeric host version (1..4 components, e.g.
    // "0.0.9"). Throws std::invalid_argument for malformed versions. Mainly
    // useful for testing minHostVersion handling.
    explicit PluginHost(std::string hostVersion);

    const std::string& hostVersion() const noexcept { return hostVersion_; }
    std::uint32_t apiVersion() const noexcept { return kPluginApiMajor; }

    // Scans `directory` (non-recursive) for regular files whose extension is
    // ".dll" (case-insensitive), sorted by file name. Each file is inspected;
    // per-file failures become entries with ok == false and a non-empty error
    // (never an exception). A missing directory yields an empty list. A path
    // that exists but is not a directory, or a directory that cannot be
    // enumerated, throws std::runtime_error.
    std::vector<PluginCatalogEntry> scan(const std::filesystem::path& directory) const;

    // Loads and validates one DLL: existence, exports, ABI version, metadata,
    // supported capabilities and minHostVersion. Returns its metadata; the DLL
    // is unloaded before returning. Throws std::runtime_error with the reason on
    // any failure. Does not modify any document.
    PluginInfo inspect(const std::filesystem::path& dllPath) const;

    // Loads and validates `dllPath`, stages a copy of `document`, calls the
    // plugin's rad3d_plugin_run() with the restricted host table, and commits
    // the staged copy to `document` only on success. All load/validation/plugin
    // failures are reported through the outcome (ok == false, message set); the
    // document is unchanged on failure (bodies, revision, next ids, undo and
    // feature history). On success the run's edits are appended to the existing
    // undo history as ordinary undo steps (see the file comment). Exceptions only
    // escape for allocation/resource exhaustion while preparing or staging the
    // call (staging failure leaves the document unchanged); every load,
    // validation and plugin failure is reported through the outcome.
    PluginRunOutcome run(const std::filesystem::path& dllPath, Document& document) const;

private:
    std::string hostVersion_;
};

} // namespace rad3d::plugins
