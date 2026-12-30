// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Rad3D example plugin (R21 restricted plugin API prototype).
//
// Development sample only. The DLL uses nothing but the restricted C ABI table
// from <rad3d/plugins.hpp>: it has no Document, no OCCT type and no host file
// API. It is still a native in-process DLL with full process privileges; the
// host does not sandbox it (see core/include/rad3d/plugins.hpp).
//
// Default behaviour: append a small three-part bracket to the staged document
// and return 1:
//   base   box       60 x 40 x 6 mm, corner (-30, -20, 0),  #3FA36B, "PLA"
//   boss   cylinder  r=12, h=18 mm, base (0, 0, 6),          #F0A030, "铝"
//   dome   sphere    r=8 mm, centre (0, 0, 32),              #8E6CCF, "ABS"
// The appearance changes are normalized by the host as well: colours are stored
// as uppercase "#RRGGBB" and material names are trimmed.
//
// ----------------------------------------------------------------------------
// Fault-injection / probe switches (ONLY for tests and demos of the host's
// boundary handling; they are not part of the plugin API contract and may change
// or disappear without notice):
//
//   RAD3D_EXAMPLE_PLUGIN_FAIL=1          stage all three primitives, then return
//                                        failure without committing.
//   RAD3D_EXAMPLE_PLUGIN_THROW=1         stage one box, then let a C++ exception
//                                        escape rad3d_plugin_run() uncaught.
//                                        Requires the same toolchain/CRT as the
//                                        host (dev builds); exercises the host's
//                                        ABI-boundary catch. Never do this in a
//                                        real plugin.
//   RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR=1  call addBox with an invalid colour,
//                                        ignore the 0 result and return 1; the
//                                        host must still reject the whole run.
//                                        =2 also makes one valid add after the
//                                        failed call (the first host error stays
//                                        sticky and must still poison the run).
//   RAD3D_EXAMPLE_PLUGIN_BAD_ABI=1       report ABI 999 from both
//                                        rad3d_plugin_abi_version() and
//                                        Rad3DPluginInfo::abiVersion.
//                                        =throw makes the ABI query throw a
//                                        C++ exception (host boundary test).
//   RAD3D_EXAMPLE_PLUGIN_BAD_INFO=<v>    report bad metadata. v is one of:
//                                        name, utf8, id, version, vendor,
//                                        minhost, hostfmt, caps, nocaps,
//                                        structsize, abifield, plus null
//                                        (rad3d_plugin_info returns null) and
//                                        throw (the info query throws).
//   RAD3D_EXAMPLE_PLUGIN_COUNT=<n>       append n boxes instead of the bracket
//                                        (n parsed as 1..1000; the host caps the
//                                        run at kMaxPrimitivesPerRun).
//   RAD3D_EXAMPLE_PLUGIN_INVALID=<case>  make one invalid add* call and report
//                                        the host's rejection (see runInvalid).
//   RAD3D_EXAMPLE_PLUGIN_PROBE=<v>       normalize | boundary: append one box
//                                        used to check normalisation/limits.
//   RAD3D_EXAMPLE_PLUGIN_NOISY=1         emit a very long line and many lines to
//                                        exercise the host's log caps.
//
// The example reads the process environment directly; that is one more reminder
// that a native DLL is not sandboxed by the host table.

#include <rad3d/plugins.hpp>

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using namespace rad3d::plugins;

constexpr const char* kFailEnv = "RAD3D_EXAMPLE_PLUGIN_FAIL";
constexpr const char* kThrowEnv = "RAD3D_EXAMPLE_PLUGIN_THROW";
constexpr const char* kIgnoreErrorEnv = "RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR";
constexpr const char* kBadAbiEnv = "RAD3D_EXAMPLE_PLUGIN_BAD_ABI";
constexpr const char* kBadInfoEnv = "RAD3D_EXAMPLE_PLUGIN_BAD_INFO";
constexpr const char* kCountEnv = "RAD3D_EXAMPLE_PLUGIN_COUNT";
constexpr const char* kInvalidEnv = "RAD3D_EXAMPLE_PLUGIN_INVALID";
constexpr const char* kProbeEnv = "RAD3D_EXAMPLE_PLUGIN_PROBE";
constexpr const char* kNoisyEnv = "RAD3D_EXAMPLE_PLUGIN_NOISY";

constexpr const char* kPluginId = "com.rad3d.example.bracket";
constexpr const char* kPluginName = "Rad3D 示例支架插件";
constexpr const char* kPluginVersion = "1.0.0";
constexpr const char* kPluginVendor = "Rad3D";
constexpr const char* kPluginDescription =
    "R21 开发环境示例：用受限 Host API 向暂存文档添加带外观的底板、凸台和球顶。";

// Bracket geometry (millimetres, right-handed Z-up).
constexpr double kBaseX = -30.0, kBaseY = -20.0, kBaseZ = 0.0;
constexpr double kBaseSX = 60.0, kBaseSY = 40.0, kBaseSZ = 6.0;
constexpr double kBossRadius = 12.0, kBossHeight = 18.0, kBossZ = 6.0;
constexpr double kDomeRadius = 8.0, kDomeZ = 32.0;

constexpr const char* kBaseName = "插件支架·底板";
constexpr const char* kBossName = "插件支架·凸台";
constexpr const char* kDomeName = "插件支架·球顶";
constexpr const char* kBaseColor = "#3FA36B";
constexpr const char* kBossColor = "#F0A030";
constexpr const char* kDomeColor = "#8E6CCF";
constexpr const char* kBaseMaterial = "PLA";
constexpr const char* kBossMaterial = "铝";
constexpr const char* kDomeMaterial = "ABS";

bool envFlag(const char* name) {
    const char* value = std::getenv(name);
    return value && value[0] != '\0' && std::strcmp(value, "0") != 0;
}

std::string envText(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string();
}

void writeError(char* error, std::size_t errorSize, const std::string& text) noexcept {
    if (!error || errorSize == 0) return;
    const std::size_t count = text.size() < errorSize - 1 ? text.size() : errorSize - 1;
    if (count) std::memcpy(error, text.data(), count);
    error[count] = '\0';
}

std::string lastHostError(const Rad3DPluginHost& host) {
    const char* text = host.lastError ? host.lastError(host.user) : nullptr;
    return text ? std::string(text) : std::string();
}

void logMessage(const Rad3DPluginHost& host, const std::string& text) {
    if (host.log) host.log(host.user, text.c_str());
}

// ---- metadata --------------------------------------------------------------

const Rad3DPluginInfo* exampleInfo() {
    static std::string id, name, version, vendor, description, minHostVersion;
    static Rad3DPluginInfo info{};

    const std::string bad = envText(kBadInfoEnv);
    if (bad == "throw")
        throw std::runtime_error("example plugin test hook: rad3d_plugin_info failed");
    id = bad == "id" ? std::string("Bad Plugin ID!") : std::string(kPluginId);
    name = kPluginName;
    if (bad == "name") name.clear();
    else if (bad == "utf8") name = std::string("bad") + "\xFF\xFE";
    version = bad == "version" ? std::string() : std::string(kPluginVersion);
    vendor = bad == "vendor" ? std::string() : std::string(kPluginVendor);
    description = kPluginDescription;
    // Minimum host that provides the v1 restricted host table. This stays
    // fixed at the API introduction baseline while kHostVersion tracks the
    // application release.
    minHostVersion = "0.0.9";
    if (bad == "minhost") minHostVersion = "99.0.0";
    else if (bad == "hostfmt") minHostVersion = "abc";

    info.structSize = sizeof(Rad3DPluginInfo);
    if (bad == "structsize") info.structSize = 8;
    info.abiVersion = envFlag(kBadAbiEnv) ? 999u : kPluginAbiVersion;
    if (bad == "abifield") info.abiVersion = 7;
    info.id = id.c_str();
    info.name = name.c_str();
    info.version = version.c_str();
    info.vendor = vendor.c_str();
    info.description = description.c_str();
    info.minHostVersion = minHostVersion.c_str();
    info.capabilities = kPluginCapabilityAddPrimitives;
    if (bad == "caps") info.capabilities = 0x80000000u;
    else if (bad == "nocaps") info.capabilities = 0;
    return &info;
}

// ---- host-table checks -----------------------------------------------------

bool hostUsable(const Rad3DPluginHost* host, std::string& problem) {
    if (!host) {
        problem = "host table is null";
        return false;
    }
    if (host->structSize < sizeof(Rad3DPluginHost)) {
        problem = "host table is too small for the v1 API (structSize " +
                  std::to_string(host->structSize) + ")";
        return false;
    }
    if (host->apiVersion != kPluginApiMajor) {
        problem = "host API version " + std::to_string(host->apiVersion) +
                  " is not supported (expected " + std::to_string(kPluginApiMajor) + ")";
        return false;
    }
    if (!host->hostVersion) {
        problem = "host version string is null";
        return false;
    }
    if (!host->log || !host->bodyCount || !host->addBox || !host->addCylinder ||
        !host->addSphere || !host->lastError) {
        problem = "host table is missing required callbacks";
        return false;
    }
    return true;
}

int failAdd(const char* call, const Rad3DPluginHost& host, char* error, std::size_t errorSize) {
    writeError(error, errorSize, std::string(call) + " failed: " + lastHostError(host));
    return 0;
}

// ---- invalid-argument probe ------------------------------------------------

int runInvalid(const Rad3DPluginHost& host, const std::string& mode,
               char* error, std::size_t errorSize) {
    const auto rejected = [&](std::uint32_t id) -> int {
        const std::string why = lastHostError(host);
        if (id != 0) {
            writeError(error, errorSize, "invalid-argument hook '" + mode +
                                             "' was unexpectedly accepted by the host (body #" +
                                             std::to_string(id) + ")");
            return 0;
        }
        if (why.empty()) {
            writeError(error, errorSize, "invalid-argument hook '" + mode +
                                             "' was rejected without a host error message");
            return 0;
        }
        logMessage(host, "host rejected invalid '" + mode + "' call: " + why);
        writeError(error, errorSize, "invalid-argument hook '" + mode + "' correctly rejected: " + why);
        return 0;
    };

    const std::string longName(129, 'n');
    const std::string longMaterial(65, 'm');
    const std::string invalidUtf8Name = std::string("bad") + "\xFF\xFE";
    const std::string invalidUtf8Material = std::string("PLA") + "\xC3\x28";
    const std::string controlMaterial = std::string("PLA") + "\tX";
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    if (mode == "box-zero-size")
        return rejected(host.addBox(host.user, "非法·零尺寸", 0, 0, 0, 0, 10, 10, "#112233", "PLA"));
    if (mode == "box-negative-size")
        return rejected(host.addBox(host.user, "非法·负尺寸", 0, 0, 0, -5, 10, 10, "#112233", "PLA"));
    if (mode == "box-nan-position")
        return rejected(host.addBox(host.user, "非法·NaN位置", nan, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "box-inf-size")
        return rejected(host.addBox(host.user, "非法·无穷尺寸", 0, 0, 0, 10, inf, 10, "#112233", "PLA"));
    if (mode == "name-empty")
        return rejected(host.addBox(host.user, "", 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "name-blank")
        return rejected(host.addBox(host.user, "   ", 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "name-control")
        return rejected(host.addBox(host.user, "bad\nname", 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "name-invalid-utf8")
        return rejected(host.addBox(host.user, invalidUtf8Name.c_str(), 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "name-too-long")
        return rejected(host.addBox(host.user, longName.c_str(), 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "name-null")
        return rejected(host.addBox(host.user, nullptr, 0, 0, 0, 10, 10, 10, "#112233", "PLA"));
    if (mode == "color-short")
        return rejected(host.addBox(host.user, "非法·颜色", 0, 0, 0, 10, 10, 10, "#12345", "PLA"));
    if (mode == "color-word")
        return rejected(host.addBox(host.user, "非法·颜色", 0, 0, 0, 10, 10, 10, "green", "PLA"));
    if (mode == "color-non-hex")
        return rejected(host.addBox(host.user, "非法·颜色", 0, 0, 0, 10, 10, 10, "#GGGGGG", "PLA"));
    if (mode == "color-null")
        return rejected(host.addBox(host.user, "非法·颜色", 0, 0, 0, 10, 10, 10, nullptr, "PLA"));
    if (mode == "material-empty")
        return rejected(host.addBox(host.user, "非法·材质", 0, 0, 0, 10, 10, 10, "#112233", "   "));
    if (mode == "material-control")
        return rejected(host.addBox(host.user, "非法·材质", 0, 0, 0, 10, 10, 10, "#112233", controlMaterial.c_str()));
    if (mode == "material-too-long")
        return rejected(host.addBox(host.user, "非法·材质", 0, 0, 0, 10, 10, 10, "#112233", longMaterial.c_str()));
    if (mode == "material-invalid-utf8")
        return rejected(host.addBox(host.user, "非法·材质", 0, 0, 0, 10, 10, 10, "#112233", invalidUtf8Material.c_str()));
    if (mode == "material-null")
        return rejected(host.addBox(host.user, "非法·材质", 0, 0, 0, 10, 10, 10, "#112233", nullptr));
    if (mode == "cyl-zero-radius")
        return rejected(host.addCylinder(host.user, "非法·圆柱", 0, 10, 0, 0, 0, "#112233", "PLA"));
    if (mode == "cyl-negative-height")
        return rejected(host.addCylinder(host.user, "非法·圆柱", 5, -2, 0, 0, 0, "#112233", "PLA"));
    if (mode == "cyl-nan-base")
        return rejected(host.addCylinder(host.user, "非法·圆柱", 5, 10, 0, 0, nan, "#112233", "PLA"));
    if (mode == "sphere-zero-radius")
        return rejected(host.addSphere(host.user, "非法·球", 0, 0, 0, 0, "#112233", "PLA"));
    if (mode == "sphere-negative-radius")
        return rejected(host.addSphere(host.user, "非法·球", -1, 0, 0, 0, "#112233", "PLA"));
    if (mode == "sphere-inf-center")
        return rejected(host.addSphere(host.user, "非法·球", 5, 0, inf, 0, "#112233", "PLA"));

    writeError(error, errorSize, "unknown invalid-argument hook '" + mode + "'");
    return 0;
}

// ---- main example behaviour ------------------------------------------------

int runExample(const Rad3DPluginHost* host, char* error, std::size_t errorSize) {
    std::string problem;
    if (!hostUsable(host, problem)) {
        writeError(error, errorSize, "example plugin: " + problem);
        return 0;
    }
    const Rad3DPluginHost& h = *host;
    const std::uint32_t initialBodies = h.bodyCount(h.user);
    logMessage(h, "example bracket: begin (host " + std::string(h.hostVersion) +
                      ", bodies=" + std::to_string(initialBodies) + ")");

    if (const std::string invalid = envText(kInvalidEnv); !invalid.empty())
        return runInvalid(h, invalid, error, errorSize);

    if (envFlag(kNoisyEnv)) {
        // One over-long line (per-line cap) and many lines (total cap).
        std::string longLine(4096, 'x');
        longLine.replace(0, 10, "noise-long");
        logMessage(h, longLine);
        for (int index = 0; index < 2000; ++index) {
            logMessage(h, "noise " + std::to_string(index) + ": " + std::string(80, 'y'));
        }
    }

    if (const std::string probe = envText(kProbeEnv); !probe.empty()) {
        if (probe == "normalize") {
            // Lowercase hex must be normalised to uppercase; padded material is
            // trimmed; the name mixes CJK, middle dot and a 4-byte emoji.
            const std::uint32_t id = h.addBox(h.user, "插件探针·归一化🧩", -5, -5, 0,
                                              10, 10, 4, "#a1b2c3", "  PLA  ");
            if (id == 0) return failAdd("addBox", h, error, errorSize);
            logMessage(h, "probe normalize: addBox -> #" + std::to_string(id));
            return 1;
        }
        if (probe == "boundary") {
            // Exactly at the documented limits: 128-byte name, 64-byte material.
            const std::string name(128, 'n');
            const std::string material(64, 'M');
            const std::uint32_t id = h.addBox(h.user, name.c_str(), 0, 0, 0, 8, 8, 8,
                                              "#ABCDEF", material.c_str());
            if (id == 0) return failAdd("addBox", h, error, errorSize);
            logMessage(h, "probe boundary: addBox -> #" + std::to_string(id));
            return 1;
        }
        writeError(error, errorSize, "unknown probe hook '" + probe + "'");
        return 0;
    }

    if (const std::string ignoreMode = envText(kIgnoreErrorEnv); !ignoreMode.empty() && ignoreMode != "0") {
        // Deliberately ignore a failed host call and claim success. The host must
        // refuse the whole run because a host call failed.
        const std::uint32_t id = h.addBox(h.user, "插件探针·无效调用", 0, 0, 0, 10, 10, 10,
                                          "not-a-color", "PLA");
        const std::string why = lastHostError(h);
        logMessage(h, "ignore-error probe: addBox returned " + std::to_string(id) +
                          ", lastError='" + why + "'");
        if (id != 0 || why.empty()) {
            writeError(error, errorSize, "ignore-error probe expected the host to reject the call");
            return 0;
        }
        if (ignoreMode == "2") {
            // A later successful call must not clear the earlier host error.
            const std::uint32_t recovered = h.addBox(h.user, "插件探针·恢复调用", 20, 20, 0, 5, 5, 5,
                                                     "#112233", "PLA");
            logMessage(h, "ignore-error probe: recovery addBox returned " + std::to_string(recovered) +
                              ", lastError='" + lastHostError(h) + "'");
            if (recovered == 0) {
                writeError(error, errorSize, "ignore-error probe: valid recovery addBox was rejected");
                return 0;
            }
        }
        return 1; // Host must reject this run because lastError is still set.
    }

    if (const std::string countText = envText(kCountEnv); !countText.empty()) {
        errno = 0;
        char* end = nullptr;
        const long count = std::strtol(countText.c_str(), &end, 10);
        if (errno != 0 || end == countText.c_str() || *end != '\0' || count < 1 || count > 1000) {
            writeError(error, errorSize, "invalid " + std::string(kCountEnv) + " value '" + countText + "'");
            return 0;
        }
        for (long index = 1; index <= count; ++index) {
            const std::string itemName = "插件阵列·" + std::to_string(index);
            const std::uint32_t id = h.addBox(h.user, itemName.c_str(), -5.0 * index, 0, 0,
                                              4, 4, 4, "#4A90D9", "PLA");
            if (id == 0) {
                writeError(error, errorSize, "addBox '" + itemName + "' failed: " + lastHostError(h));
                return 0;
            }
            logMessage(h, "array: addBox '" + itemName + "' -> #" + std::to_string(id));
        }
        logMessage(h, "array: done (" + std::to_string(count) + " boxes)");
        return 1;
    }

    // Default demo: a three-part bracket built only through the host table.
    const std::uint32_t baseId = h.addBox(h.user, kBaseName, kBaseX, kBaseY, kBaseZ,
                                          kBaseSX, kBaseSY, kBaseSZ, kBaseColor, kBaseMaterial);
    if (baseId == 0) return failAdd("addBox", h, error, errorSize);
    logMessage(h, "bracket: addBox \"" + std::string(kBaseName) + "\" -> #" + std::to_string(baseId));

    const std::uint32_t bossId = h.addCylinder(h.user, kBossName, kBossRadius, kBossHeight,
                                               0, 0, kBossZ, kBossColor, kBossMaterial);
    if (bossId == 0) return failAdd("addCylinder", h, error, errorSize);
    logMessage(h, "bracket: addCylinder \"" + std::string(kBossName) + "\" -> #" + std::to_string(bossId));

    const std::uint32_t domeId = h.addSphere(h.user, kDomeName, kDomeRadius, 0, 0, kDomeZ,
                                             kDomeColor, kDomeMaterial);
    if (domeId == 0) return failAdd("addSphere", h, error, errorSize);
    logMessage(h, "bracket: addSphere \"" + std::string(kDomeName) + "\" -> #" + std::to_string(domeId));

    if (envFlag(kFailEnv)) {
        // The three primitives are already staged in the host copy. Returning 0
        // here lets the host discard all of them; the real document stays clean.
        writeError(error, errorSize, "example plugin requested failure after staging 3 primitives (" +
                                         std::string(kFailEnv) + "=1)");
        return 0;
    }

    logMessage(h, "bracket: done (created 3 primitives; bodies=" + std::to_string(h.bodyCount(h.user)) + ")");
    return 1;
}

} // namespace

// ---- required exports ------------------------------------------------------

#if defined(_MSC_VER)
// MSVC assumes extern "C" functions do not throw (/EHc). The THROW / BAD_ABI /
// BAD_INFO test hooks deliberately violate that assumption to verify the host's
// boundary catches; this suppression is limited to the exported entry points.
#pragma warning(push)
#pragma warning(disable : 4297)
#endif

RAD3D_PLUGIN_EXPORT std::uint32_t RAD3D_PLUGIN_CALL rad3d_plugin_abi_version(void) {
    const std::string value = envText(kBadAbiEnv);
    if (value == "throw")
        throw std::runtime_error("example plugin test hook: rad3d_plugin_abi_version failed");
    return (!value.empty() && value != "0") ? 999u : kPluginAbiVersion;
}

RAD3D_PLUGIN_EXPORT const Rad3DPluginInfo* RAD3D_PLUGIN_CALL rad3d_plugin_info(void) {
    if (envText(kBadInfoEnv) == "null") return nullptr;
    return exampleInfo();
}

RAD3D_PLUGIN_EXPORT int RAD3D_PLUGIN_CALL rad3d_plugin_run(const Rad3DPluginHost* host,
                                                             char* error, std::size_t errorSize) {
    if (error && errorSize > 0) error[0] = '\0';
    // Test hook: deliberately throw across the ABI boundary *without* the catch
    // below to exercise the host's boundary handling. Never do this in a plugin.
    if (envFlag(kThrowEnv)) {
        if (host && host->structSize >= sizeof(Rad3DPluginHost) && host->apiVersion == kPluginApiMajor &&
            host->addBox && host->bodyCount && host->log && host->lastError) {
            const std::uint32_t id = host->addBox(host->user, "插件探针·异常", -2, -2, 0,
                                                  4, 4, 4, "#334455", "PLA");
            if (id != 0 && host->log) {
                const std::string text = "throw hook: staged one box -> #" + std::to_string(id);
                host->log(host->user, text.c_str());
            }
        }
        throw std::runtime_error("example plugin test hook: uncaught C++ exception after staging");
    }
    try {
        return runExample(host, error, errorSize);
    } catch (const std::exception& exception) {
        writeError(error, errorSize, std::string("example plugin exception: ") + exception.what());
        return 0;
    } catch (...) {
        writeError(error, errorSize, "example plugin: unknown exception");
        return 0;
    }
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
