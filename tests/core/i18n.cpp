// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Core tests for the Rad3D UI localization infrastructure (R21).
//
// verifyI18n() is self-contained: it registers its own test entries, points
// RAD3D_LANGUAGE_FILE at a private temporary directory and restores every
// environment variable it touches before returning (also when a check fails).
#include <rad3d/i18n.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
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

namespace i18n = rad3d::i18n;
namespace fs = std::filesystem;
using rad3d::i18n::Entry;
using rad3d::i18n::Language;

namespace {

int passCount = 0;

// Every source key registered or looked up by these tests is namespaced with
// "i18n-test::" so that real UI string tables (core/src/i18n/strings_*.cpp) can
// later be linked into the same rad3d_verify binary without colliding with
// test entries: duplicate keys are last-wins and cross-TU static init order is
// unspecified.
constexpr wchar_t kSaveKey[] = L"i18n-test::保存";
constexpr wchar_t kSavedKey[] = L"i18n-test::已保存";
constexpr wchar_t kFormatKey[] = L"i18n-test::已保存 %d 个对象，体积 %.2f mm³";
constexpr wchar_t kAngleKey[] = L"i18n-test::角度（°）";
constexpr wchar_t kQuotesKey[] = L"i18n-test::“应用”与“取消”";
constexpr wchar_t kOpenProjectKey[] = L"i18n-test::打开工程";

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("FAILED: " + what); }

void check(bool ok, const std::string& what) {
    if (!ok) fail(what);
    ++passCount;
    std::cout << "PASS " << what << std::endl;
}

template <class F>
void rejects(F&& body, const std::string& what) {
    try {
        body();
    } catch (const std::invalid_argument&) {
        check(true, what);
        return;
    } catch (const std::exception& error) {
        fail("expected std::invalid_argument, got \"" + std::string(error.what()) + "\": " + what);
    }
    fail("expected std::invalid_argument but nothing was thrown: " + what);
}

void rejectsTag(const std::string& tag, const std::string& what) {
    try {
        (void)i18n::parseLanguage(tag);
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        if (!tag.empty() && message.find(tag) == std::string::npos)
            fail("parseLanguage error does not contain the rejected tag: " + what);
        check(true, what);
        return;
    }
    fail("parseLanguage accepted an invalid tag: " + what);
}

// --- Environment helpers ---------------------------------------------------
// Tests must run against the same environment block the implementation reads
// (the Win32 Unicode environment on Windows), and must restore it afterwards.

#ifdef _WIN32
struct EnvSnapshot {
    bool present = false;
    std::wstring value;
};

EnvSnapshot captureEnv(const wchar_t* name) {
    SetLastError(ERROR_SUCCESS);
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        const DWORD error = GetLastError();
        // An existing variable with an empty value returns 0 with last error
        // still ERROR_SUCCESS; a missing variable sets ERROR_ENVVAR_NOT_FOUND.
        return EnvSnapshot{error != ERROR_ENVVAR_NOT_FOUND, L""};
    }
    std::wstring value(static_cast<std::size_t>(needed), L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) return EnvSnapshot{};
    value.resize(written);
    return EnvSnapshot{true, value};
}

void restoreEnv(const wchar_t* name, const EnvSnapshot& snapshot) {
    if (snapshot.present) SetEnvironmentVariableW(name, snapshot.value.c_str());
    else SetEnvironmentVariableW(name, nullptr);
}

void setEnv(const wchar_t* name, const std::wstring& value) {
    if (!SetEnvironmentVariableW(name, value.c_str())) throw std::runtime_error("Cannot set a test environment variable");
}

void unsetEnv(const wchar_t* name) { SetEnvironmentVariableW(name, nullptr); }
#else
std::string narrowEnv(const std::wstring& value) {
    std::string result;
    result.reserve(value.size());
    for (const wchar_t c : value) result.push_back(c >= 0 && c < 0x80 ? static_cast<char>(c) : '?');
    return result;
}

struct EnvSnapshot {
    bool present = false;
    std::string value;
};

EnvSnapshot captureEnv(const wchar_t* name) {
    const char* value = std::getenv(narrowEnv(name).c_str());
    return value == nullptr ? EnvSnapshot{} : EnvSnapshot{true, std::string(value)};
}

void restoreEnv(const wchar_t* name, const EnvSnapshot& snapshot) {
    const std::string key = narrowEnv(name);
    if (snapshot.present) setenv(key.c_str(), snapshot.value.c_str(), 1);
    else unsetenv(key.c_str());
}

void setEnv(const wchar_t* name, const std::wstring& value) {
    setenv(narrowEnv(name).c_str(), narrowEnv(value).c_str(), 1);
}

void unsetEnv(const wchar_t* name) { unsetenv(narrowEnv(name).c_str()); }
#endif

// Saves and restores the process environment variables used by i18n.
struct EnvGuard {
    const wchar_t* names[3] = {L"RAD3D_LANG", L"RAD3D_LANGUAGE_FILE", L"LOCALAPPDATA"};
    EnvSnapshot saved[3];
    EnvGuard() {
        for (int i = 0; i < 3; ++i) saved[i] = captureEnv(names[i]);
    }
    ~EnvGuard() {
        for (int i = 0; i < 3; ++i) restoreEnv(names[i], saved[i]);
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;
};

// Private scratch directory under the system temp folder, removed on scope exit.
struct TempDir {
    fs::path path;
    TempDir() {
        std::error_code ec;
        fs::path base = fs::temp_directory_path(ec);
        if (ec || base.empty()) {
            ec.clear();
            base = fs::current_path(ec);
        }
        if (ec || base.empty()) throw std::runtime_error("Cannot locate a temp directory for the i18n tests");
        static std::atomic<unsigned long long> serial{0};
        const auto stamp = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        path = base / (L"rad3d-i18n-test-" + std::to_wstring(stamp) + L"-" + std::to_wstring(serial.fetch_add(1)));
        fs::remove_all(path, ec);
        ec.clear();
        fs::create_directories(path, ec);
        if (ec) throw std::runtime_error("Cannot create the i18n test directory");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

void writeBytes(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot open a test file for writing");
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) throw std::runtime_error("Cannot write a test file");
}

std::string readBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open a test file for reading");
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool fileExists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path, ec) && !ec;
}

std::vector<std::wstring> listNames(const fs::path& dir) {
    std::vector<std::wstring> names;
    for (const auto& item : fs::directory_iterator(dir)) names.push_back(item.path().filename().wstring());
    std::sort(names.begin(), names.end());
    return names;
}

std::size_t countStagingFiles(const fs::path& dir) {
    std::size_t count = 0;
    for (const auto& item : fs::directory_iterator(dir)) {
        const std::wstring name = item.path().filename().wstring();
        if (name.rfind(L"rad3d-lang-", 0) == 0 && name.size() >= 4 &&
            name.compare(name.size() - 4, 4, L".tmp") == 0)
            ++count;
    }
    return count;
}

// --- Registrars that run before main() -------------------------------------
// These prove that the registry is usable from static initialization in other
// translation units, including the helper form and a custom static struct.

const Entry kStaticEntries[] = {
    {L"i18n-test::static-hello", L"Hello from static registration"},
    {L"i18n-test::static-dup", L"Static first"},
    {L"i18n-test::static-dup", L"Static second"},
};
[[maybe_unused]] const bool kStaticEntriesRegistered = i18n::registerStaticEntries(kStaticEntries);

const Entry kStaticEarlyEntry[] = {
    {L"i18n-test::static-early", L"Registered before main"},
};
struct StaticEarlyRegistrar {
    StaticEarlyRegistrar() { i18n::registerEntries(kStaticEarlyEntry, 1); }
};
[[maybe_unused]] const StaticEarlyRegistrar kStaticEarlyRegistrarInstance;

} // namespace

void verifyI18n() {
    static_assert(std::is_same_v<decltype(i18n::language()), Language>);
    passCount = 0;
    EnvGuard envGuard;
    TempDir temp;

    // Isolate the tests from any real user settings or RAD3D_LANG value.
    unsetEnv(L"RAD3D_LANG");
    unsetEnv(L"RAD3D_LANGUAGE_FILE");
    const fs::path fakeLocal = temp.path / L"localappdata";
    setEnv(L"LOCALAPPDATA", fakeLocal.wstring());

    // -----------------------------------------------------------------------
    // Language state, tags and display names
    // -----------------------------------------------------------------------
    check(i18n::language() == Language::Chinese, "default language is Chinese");
    check(std::string_view(i18n::languageTag(Language::Chinese)) == "zh-CN", "languageTag(Chinese) is zh-CN");
    check(std::string_view(i18n::languageTag(Language::English)) == "en", "languageTag(English) is en");
    check(std::wcscmp(i18n::languageName(Language::Chinese), L"中文") == 0, "languageName(Chinese) is 中文");
    check(std::wcscmp(i18n::languageName(Language::English), L"English") == 0, "languageName(English) is English");
    i18n::setLanguage(Language::English);
    check(i18n::language() == Language::English, "setLanguage(English) switches language()");
    i18n::setLanguage(Language::Chinese);
    check(i18n::language() == Language::Chinese, "setLanguage(Chinese) switches language() back");
    rejects([] { i18n::setLanguage(static_cast<Language>(77)); }, "setLanguage rejects an out-of-range value");
    check(i18n::language() == Language::Chinese, "rejected setLanguage leaves the language unchanged");
    rejects([] { (void)i18n::languageTag(static_cast<Language>(77)); }, "languageTag rejects an out-of-range value");
    rejects([] { (void)i18n::languageName(static_cast<Language>(77)); }, "languageName rejects an out-of-range value");

    // -----------------------------------------------------------------------
    // parseLanguage
    // -----------------------------------------------------------------------
    struct TagCase {
        const char* tag;
        Language expected;
        const char* name;
    };
    const TagCase accepted[] = {
        {"zh", Language::Chinese, "parseLanguage accepts zh"},
        {"ZH", Language::Chinese, "parseLanguage accepts ZH"},
        {"zh-CN", Language::Chinese, "parseLanguage accepts zh-CN"},
        {"zh-cn", Language::Chinese, "parseLanguage accepts zh-cn"},
        {"zh_CN", Language::Chinese, "parseLanguage accepts zh_CN"},
        {"ZH_cn", Language::Chinese, "parseLanguage accepts ZH_cn"},
        {"zh-Hans", Language::Chinese, "parseLanguage accepts zh-Hans"},
        {"zh-hans", Language::Chinese, "parseLanguage accepts zh-hans"},
        {"ZH-HANS", Language::Chinese, "parseLanguage accepts ZH-HANS"},
        {"zh-Hans-CN", Language::Chinese, "parseLanguage accepts zh-Hans-CN"},
        {"zh_hans_cn", Language::Chinese, "parseLanguage accepts zh_hans_cn"},
        {"  \tzh-CN\r\n", Language::Chinese, "parseLanguage trims whitespace around zh-CN"},
        {"en", Language::English, "parseLanguage accepts en"},
        {"EN", Language::English, "parseLanguage accepts EN"},
        {"en-US", Language::English, "parseLanguage accepts en-US"},
        {"en-us", Language::English, "parseLanguage accepts en-us"},
        {"en_GB", Language::English, "parseLanguage accepts en_GB"},
        {"en-GB", Language::English, "parseLanguage accepts en-GB"},
        {"En-Latn-US", Language::English, "parseLanguage accepts En-Latn-US"},
        {"en-001", Language::English, "parseLanguage accepts en-001"},
        {" en_US\t", Language::English, "parseLanguage trims whitespace around en_US"},
    };
    for (const auto& item : accepted) {
        bool threw = false;
        Language parsed = Language::Chinese;
        try {
            parsed = i18n::parseLanguage(item.tag);
        } catch (...) {
            threw = true;
        }
        check(!threw && parsed == item.expected, item.name);
    }
    check(i18n::language() == Language::Chinese, "parseLanguage does not change the active language");

    rejectsTag("", "parseLanguage rejects an empty tag");
    rejectsTag("   ", "parseLanguage rejects a whitespace-only tag");
    rejectsTag("\t\r\n", "parseLanguage rejects a tab/newline-only tag");
    rejectsTag("fr", "parseLanguage rejects fr and reports the tag");
    rejectsTag("fr-FR", "parseLanguage rejects fr-FR and reports the tag");
    rejectsTag("de-DE", "parseLanguage rejects de-DE and reports the tag");
    rejectsTag("zh-TW", "parseLanguage rejects zh-TW");
    rejectsTag("zh-Hant", "parseLanguage rejects zh-Hant");
    rejectsTag("zh-Hant-TW", "parseLanguage rejects zh-Hant-TW");
    rejectsTag("zh-", "parseLanguage rejects a trailing separator (zh-)");
    rejectsTag("zh-CN-extra", "parseLanguage rejects zh-CN-extra");
    rejectsTag("zh_CN_extra", "parseLanguage rejects zh_CN_extra");
    rejectsTag("en-", "parseLanguage rejects a trailing separator (en-)");
    rejectsTag("en--US", "parseLanguage rejects an empty subtag (en--US)");
    rejectsTag("en US", "parseLanguage rejects a space-separated region");
    rejectsTag("en/US", "parseLanguage rejects a slash-separated region");
    rejectsTag("en-123456789", "parseLanguage rejects an over-long subtag");
    rejectsTag("english", "parseLanguage rejects english as a tag");
    rejectsTag("eng", "parseLanguage rejects eng as a tag");
    rejectsTag("en-US-", "parseLanguage rejects a trailing separator (en-US-)");
    rejectsTag("zh-CN-", "parseLanguage rejects zh-CN-");
    rejectsTag("zh-CN;q=0.9", "parseLanguage rejects parameters appended to a tag");
    rejectsTag("zh_CN_", "parseLanguage rejects zh_CN_");

    // -----------------------------------------------------------------------
    // Static registration before main()
    // -----------------------------------------------------------------------
    i18n::setLanguage(Language::English);
    check(std::wstring(i18n::T(L"i18n-test::static-hello")) == L"Hello from static registration",
          "entry registered by a static registrar before main() translates in English");
    check(std::wstring(i18n::T(L"i18n-test::static-early")) == L"Registered before main",
          "direct registerEntries call from a static constructor runs before main()");
    check(std::wstring(i18n::T(L"i18n-test::static-dup")) == L"Static second",
          "duplicate entries inside one static batch: the last one wins");
    i18n::setLanguage(Language::Chinese);
    const wchar_t* staticSource = L"i18n-test::static-hello";
    check(i18n::T(staticSource) == staticSource, "Chinese mode returns the source pointer for statically registered keys");

    // -----------------------------------------------------------------------
    // Chinese mode: source returned as-is, no missing logging
    // -----------------------------------------------------------------------
    const wchar_t* zhSave = kSaveKey;
    check(i18n::T(zhSave) == zhSave, "Chinese T returns the source pointer unchanged");
    check(std::wstring(i18n::T(zhSave)) == kSaveKey, "Chinese T returns the Chinese source text unchanged");
    const wchar_t* formatZh = kFormatKey;
    check(std::wstring(i18n::T(formatZh)) == formatZh, "Chinese T preserves format placeholders and mm³");
    i18n::clearMissingForTest();
    check(i18n::missingKeysForTest().empty(), "clearMissingForTest empties the missing-key log");
    const wchar_t* zhMissingEarly = L"i18n-test::missing-before-english";
    check(i18n::T(zhMissingEarly) == zhMissingEarly, "Chinese T returns an unregistered source pointer");
    check(i18n::missingKeysForTest().empty(), "Chinese-mode misses are not recorded");

    // -----------------------------------------------------------------------
    // English mode: registry, fallback and missing-key log
    // -----------------------------------------------------------------------
    i18n::setLanguage(Language::English);
    const wchar_t* unregistered = L"i18n-test::missing-alpha";
    check(std::wstring(i18n::T(unregistered)) == unregistered, "English missing key falls back to the Chinese source");
    check(i18n::T(unregistered) == unregistered, "English missing fallback returns the source pointer");
    auto missing = i18n::missingKeysForTest();
    check(missing.size() == 1 && missing[0] == L"i18n-test::missing-alpha", "English missing key is recorded once");
    check(missing == std::vector<std::wstring>{L"i18n-test::missing-alpha"}, "missingKeysForTest returns the expected key");

    const wchar_t* missingUnicode = L"i18n-test::缺失键 ✓ mm³ ° “引号”";
    (void)i18n::T(missingUnicode);
    missing = i18n::missingKeysForTest();
    check(missing.size() == 2 && missing[0] == L"i18n-test::missing-alpha" &&
              missing[1] == L"i18n-test::缺失键 ✓ mm³ ° “引号”",
          "missing log keeps first-miss order and exact Unicode keys");

    const Entry batch[] = {
        {kSaveKey, L"Save"},
        {kSavedKey, L"Saved"},
        {L"i18n-test::missing-alpha", L"Alpha restored"},
        {kFormatKey, L"Saved %d objects, volume %.2f mm³"},
        {kAngleKey, L"Angle (°)"},
        {kQuotesKey, L"“Apply” and “Cancel”"},
        {kOpenProjectKey, L"Open Project"},
        {kOpenProjectKey, L"Open…"},
    };
    i18n::registerEntries(batch, std::size(batch));
    check(std::wstring(i18n::T(kSaveKey)) == L"Save", "registered key translates in English");
    check(std::wstring(i18n::T(kOpenProjectKey)) == L"Open…", "duplicate within one batch: last value wins");
    check(std::wstring(i18n::T(kFormatKey)) == L"Saved %d objects, volume %.2f mm³",
          "format placeholders and mm³ survive translation");
    check(std::wstring(i18n::T(kAngleKey)) == L"Angle (°)", "translation supports the Unicode degree sign");
    check(std::wstring(i18n::T(kQuotesKey)) == L"“Apply” and “Cancel”",
          "translation supports curly quotation marks and ellipsis");
    check(std::wstring(i18n::T(L"i18n-test::missing-alpha")) == L"Alpha restored",
          "a key registered after a miss now translates");
    auto afterMiss = i18n::missingKeysForTest();
    check(std::find(afterMiss.begin(), afterMiss.end(), L"i18n-test::missing-alpha") != afterMiss.end(),
          "earlier miss stays in the append-only log after later registration");
    check(std::find(afterMiss.begin(), afterMiss.end(), kSaveKey) == afterMiss.end(),
          "successful English lookups are not recorded as missing");
    check(std::find(afterMiss.begin(), afterMiss.end(), kSavedKey) == afterMiss.end(),
          "all successful lookups stay out of the missing log");

    // Chinese mode again: registry is ignored and survives.
    i18n::setLanguage(Language::Chinese);
    check(std::wstring(i18n::T(kSaveKey)) == kSaveKey, "Chinese mode ignores the English translation");
    check(std::wstring(i18n::T(kOpenProjectKey)) == kOpenProjectKey, "Chinese mode returns the source for an overridden key");
    const auto beforeChineseMiss = i18n::missingKeysForTest();
    const wchar_t* zhMissingLate = L"i18n-test::missing-in-chinese";
    check(i18n::T(zhMissingLate) == zhMissingLate, "Chinese mode returns an unregistered source pointer");
    check(i18n::missingKeysForTest() == beforeChineseMiss, "Chinese-mode misses are not recorded after switching");
    i18n::setLanguage(Language::English);
    check(std::wstring(i18n::T(kSaveKey)) == L"Save", "registry survives switching back to English");
    check(std::wstring(i18n::T(kSavedKey)) == L"Saved", "second registered key is available after a language round trip");
    check(std::wstring(i18n::T(L"i18n-test::missing-in-chinese")) == zhMissingLate,
          "a key missed in Chinese mode is looked up (and missing) in English");
    check(std::find(i18n::missingKeysForTest().begin(), i18n::missingKeysForTest().end(),
                    L"i18n-test::missing-in-chinese") != i18n::missingKeysForTest().end(),
          "English miss after switching back is recorded");

    // Missing-log dedupe, ordering and copy semantics.
    i18n::clearMissingForTest();
    check(i18n::missingKeysForTest().empty(), "missing log can be cleared again");
    const wchar_t* missOne = L"i18n-test::missing-one";
    const wchar_t* missTwo = L"i18n-test::missing-two";
    (void)i18n::T(missOne);
    (void)i18n::T(missOne);
    (void)i18n::T(missTwo);
    (void)i18n::T(missOne);
    auto ordered = i18n::missingKeysForTest();
    check(ordered.size() == 2, "missing log deduplicates repeated misses");
    check(ordered.size() == 2 && ordered[0] == missOne && ordered[1] == missTwo,
          "missing log preserves first-miss order");
    ordered.push_back(L"mutated-by-caller");
    check(i18n::missingKeysForTest().size() == 2, "missingKeysForTest returns a copy");

    // Null and empty keys.
    i18n::clearMissingForTest();
    const wchar_t* nullResult = i18n::T(static_cast<const wchar_t*>(nullptr));
    check(nullResult != nullptr && std::wcscmp(nullResult, L"") == 0, "T(nullptr) returns an empty, non-null pointer");
    check(i18n::T(static_cast<const wchar_t*>(nullptr)) != nullptr, "T(nullptr) is safe when called repeatedly");
    check(i18n::T(std::wstring{}) == L"", "T(empty std::wstring) returns an empty string");
    check(i18n::missingKeysForTest().empty(), "null and empty keys are never recorded as missing");
    i18n::setLanguage(Language::Chinese);
    const wchar_t* nullChinese = i18n::T(static_cast<const wchar_t*>(nullptr));
    check(nullChinese != nullptr && std::wcscmp(nullChinese, L"") == 0, "T(nullptr) is safe in Chinese mode");
    check(i18n::T(std::wstring{}) == L"", "T(empty std::wstring) is safe in Chinese mode");
    i18n::setLanguage(Language::English);

    // std::wstring overload and dynamically built registry entries.
    const std::wstring dynZh = L"i18n-test::dyn-保存";
    const std::wstring dynEn = L"Dynamic saved ✓";
    const Entry dynEntry{dynZh.c_str(), dynEn.c_str()};
    i18n::registerEntries(&dynEntry, 1);
    check(i18n::T(dynZh) == dynEn, "T(std::wstring) uses dynamically registered keys");
    check(std::wstring(i18n::T(dynZh.c_str())) == dynEn, "T(const wchar_t*) sees the same dynamically registered entry");
    i18n::setLanguage(Language::Chinese);
    check(i18n::T(dynZh) == dynZh, "T(std::wstring) returns the source in Chinese mode");
    const std::wstring dynMissing = L"i18n-test::dyn-missing-未注册";
    i18n::clearMissingForTest();
    i18n::setLanguage(Language::English);
    check(i18n::T(dynMissing) == dynMissing, "T(std::wstring) falls back to the source when missing");
    auto dynMiss = i18n::missingKeysForTest();
    check(dynMiss.size() == 1 && dynMiss[0] == dynMissing, "T(std::wstring) records missing keys");

    // Duplicate registration: last wins, old pointers stay valid and unchanged.
    const Entry firstVersion[] = {
        {L"i18n-test::override", L"First"},
        {L"i18n-test::stable", L"Stable v1"},
    };
    i18n::registerEntries(firstVersion, 2);
    check(std::wstring(i18n::T(L"i18n-test::override")) == L"First", "initial registration is visible");
    const wchar_t* stablePointer = i18n::T(L"i18n-test::stable");
    check(std::wcscmp(stablePointer, L"Stable v1") == 0, "pointer from English T holds the registered value");
    const Entry secondVersion[] = {
        {L"i18n-test::override", L"Second"},
        {L"i18n-test::stable", L"Stable v2"},
    };
    i18n::registerEntries(secondVersion, 2);
    check(std::wstring(i18n::T(L"i18n-test::override")) == L"Second", "later duplicate registration overrides the earlier value");
    check(std::wstring(i18n::T(L"i18n-test::stable")) == L"Stable v2", "duplicate in a later call overrides the earlier value");
    check(std::wcscmp(stablePointer, L"Stable v1") == 0,
          "pointer handed out before an override stays valid and keeps its old text");
    check(std::wstring(i18n::T(L"i18n-test::stable")) == L"Stable v2",
          "lookup after override returns the new value");

    // tr() convenience aliases.
    check(std::wstring(i18n::tr(kSaveKey)) == L"Save", "tr(const wchar_t*) forwards to T");
    check(i18n::tr(std::wstring(kSaveKey)) == std::wstring(L"Save"), "tr(std::wstring) forwards to T");

    // -----------------------------------------------------------------------
    // registerEntries argument validation and strong exception guarantee
    // -----------------------------------------------------------------------
    i18n::clearMissingForTest();
    i18n::registerEntries(nullptr, 0);
    check(std::wstring(i18n::T(kSaveKey)) == L"Save" && i18n::missingKeysForTest().empty(),
          "registerEntries(nullptr, 0) is a no-op");
    const Entry ignoredTable[] = {{nullptr, nullptr}};
    i18n::registerEntries(ignoredTable, 0);
    check(std::wstring(i18n::T(kSaveKey)) == L"Save", "registerEntries with count 0 ignores the table contents");
    rejects([] { i18n::registerEntries(nullptr, 1); }, "registerEntries(nullptr, count > 0) throws invalid_argument");

    const Entry badNullZh[] = {
        {L"i18n-test::partial-null-zh", L"partial"},
        {nullptr, L"value"},
    };
    rejects([&] { i18n::registerEntries(badNullZh, 2); }, "registerEntries rejects a null zh key");
    const wchar_t* partialNullZh = L"i18n-test::partial-null-zh";
    check(std::wstring(i18n::T(partialNullZh)) == partialNullZh && i18n::T(partialNullZh) == partialNullZh,
          "rejected batch does not register its valid prefix (null zh)");

    const Entry badEmptyZh[] = {
        {L"i18n-test::partial-empty-zh", L"partial"},
        {L"", L"value"},
    };
    rejects([&] { i18n::registerEntries(badEmptyZh, 2); }, "registerEntries rejects an empty zh key");
    const wchar_t* partialEmptyZh = L"i18n-test::partial-empty-zh";
    check(std::wstring(i18n::T(partialEmptyZh)) == partialEmptyZh,
          "rejected batch does not register its valid prefix (empty zh)");

    const Entry badNullEn[] = {
        {L"i18n-test::partial-null-en", L"partial"},
        {L"i18n-test::null-en-key", nullptr},
    };
    rejects([&] { i18n::registerEntries(badNullEn, 2); }, "registerEntries rejects a null en value");
    const wchar_t* partialNullEn = L"i18n-test::partial-null-en";
    check(std::wstring(i18n::T(partialNullEn)) == partialNullEn,
          "rejected batch does not register its valid prefix (null en)");
    const wchar_t* nullEnKey = L"i18n-test::null-en-key";
    check(i18n::T(nullEnKey) == nullEnKey, "the entry paired with a null en value is not registered");

    const Entry badEmptyEn[] = {
        {L"i18n-test::partial-empty-en", L"partial"},
        {L"i18n-test::empty-en-key", L""},
    };
    rejects([&] { i18n::registerEntries(badEmptyEn, 2); }, "registerEntries rejects an empty en value");
    const wchar_t* partialEmptyEn = L"i18n-test::partial-empty-en";
    check(std::wstring(i18n::T(partialEmptyEn)) == partialEmptyEn,
          "rejected batch does not register its valid prefix (empty en)");
    const wchar_t* emptyEnKey = L"i18n-test::empty-en-key";
    check(i18n::T(emptyEnKey) == emptyEnKey, "the entry paired with an empty en value is not registered");
    check(std::wstring(i18n::T(L"i18n-test::partial-null-zh")) == partialNullZh,
          "a previously rejected key is still missing");

    // Single-entry validation errors report which entry failed.
    try {
        const Entry singleBad[] = {{L"i18n-test::single-bad", nullptr}};
        i18n::registerEntries(singleBad, 1);
        fail("single entry with null en was accepted");
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        check(message.find("entry 0") != std::string::npos && message.find("en") != std::string::npos,
              "validation error names the offending entry index and field");
    }

    // -----------------------------------------------------------------------
    // Concurrent lookups, missing tracking and registration
    // -----------------------------------------------------------------------
    i18n::setLanguage(Language::English);
    i18n::clearMissingForTest();
    {
        constexpr int workerCount = 4;
        constexpr int iterations = 400;
        std::atomic<int> mismatches{0};
        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (int worker = 0; worker < workerCount; ++worker) {
            workers.emplace_back([worker, &mismatches] {
                const std::wstring expected = L"Save";
                const std::wstring miss = L"i18n-test::concurrent-missing-" + std::to_wstring(worker);
                for (int i = 0; i < iterations; ++i) {
                    if (std::wstring(i18n::T(kSaveKey)) != expected) ++mismatches;
                    if (i18n::T(miss) != miss) ++mismatches;
                }
            });
        }
        for (auto& worker : workers) worker.join();
        check(mismatches.load() == 0, "concurrent English lookups return consistent translations and fallbacks");
        auto concurrentMissing = i18n::missingKeysForTest();
        check(concurrentMissing.size() == workerCount, "concurrent misses of one key per worker are recorded once each");
        bool allFound = true;
        for (int worker = 0; worker < workerCount; ++worker) {
            const std::wstring key = L"i18n-test::concurrent-missing-" + std::to_wstring(worker);
            if (std::find(concurrentMissing.begin(), concurrentMissing.end(), key) == concurrentMissing.end()) allFound = false;
        }
        check(allFound, "concurrent missing log contains every distinct missed key");
    }
    {
        constexpr int workerCount = 4;
        std::atomic<int> mismatches{0};
        std::vector<std::thread> threads;
        threads.reserve(workerCount);
        for (int worker = 0; worker < workerCount; ++worker) {
            threads.emplace_back([worker, &mismatches] {
                const std::wstring zh = L"i18n-test::concurrent-reg-" + std::to_wstring(worker);
                const std::wstring en = L"Concurrent value " + std::to_wstring(worker);
                const Entry entry{zh.c_str(), en.c_str()};
                i18n::registerEntries(&entry, 1);
                for (int i = 0; i < 60; ++i) {
                    if (i18n::T(zh) != en) ++mismatches;
                    if (std::wstring(i18n::T(kSaveKey)) != L"Save") ++mismatches;
                }
            });
        }
        for (auto& thread : threads) thread.join();
        check(mismatches.load() == 0, "concurrent registration and reads stay consistent");
        bool allRegistered = true;
        for (int worker = 0; worker < workerCount; ++worker) {
            const std::wstring zh = L"i18n-test::concurrent-reg-" + std::to_wstring(worker);
            const std::wstring en = L"Concurrent value " + std::to_wstring(worker);
            if (i18n::T(zh) != en) allRegistered = false;
        }
        check(allRegistered, "all concurrently registered entries are visible afterwards");
    }
    i18n::setLanguage(Language::Chinese);
    i18n::clearMissingForTest();

    // -----------------------------------------------------------------------
    // Settings path resolution
    // -----------------------------------------------------------------------
    const fs::path settingsDir = temp.path / L"settings";
    const fs::path settingsFile = settingsDir / L"ui-language.txt";
    setEnv(L"RAD3D_LANGUAGE_FILE", settingsFile.wstring());
    check(i18n::languageSettingsPath() == settingsFile, "RAD3D_LANGUAGE_FILE overrides the full settings path");

    unsetEnv(L"RAD3D_LANGUAGE_FILE");
    setEnv(L"LOCALAPPDATA", fakeLocal.wstring());
    check(i18n::languageSettingsPath() == fakeLocal / L"Rad3D" / L"ui-language.txt",
          "LOCALAPPDATA redirects the default settings path to <LOCALAPPDATA>\\Rad3D\\ui-language.txt");

    setEnv(L"RAD3D_LANGUAGE_FILE", L"");
    check(i18n::languageSettingsPath() == fakeLocal / L"Rad3D" / L"ui-language.txt",
          "empty RAD3D_LANGUAGE_FILE falls back to LOCALAPPDATA");

    std::error_code tempEc;
    const fs::path systemTemp = fs::temp_directory_path(tempEc);
    if (tempEc || systemTemp.empty()) throw std::runtime_error("Cannot resolve the system temp directory");
    unsetEnv(L"RAD3D_LANGUAGE_FILE");
    setEnv(L"LOCALAPPDATA", L"");
    check(i18n::languageSettingsPath() == systemTemp / L"Rad3D" / L"ui-language.txt",
          "empty LOCALAPPDATA falls back to <temp>\\Rad3D\\ui-language.txt");
    unsetEnv(L"LOCALAPPDATA");
    check(i18n::languageSettingsPath() == systemTemp / L"Rad3D" / L"ui-language.txt",
          "absent LOCALAPPDATA falls back to <temp>\\Rad3D\\ui-language.txt");

    setEnv(L"LOCALAPPDATA", fakeLocal.wstring());
    setEnv(L"RAD3D_LANGUAGE_FILE", settingsFile.wstring());

    // -----------------------------------------------------------------------
    // Load / save round trip, overwrite, missing directory creation
    // -----------------------------------------------------------------------
    Language loaded = Language::English;
    check(!i18n::loadSavedLanguage(loaded), "loadSavedLanguage returns false for a missing settings file");
    check(loaded == Language::English, "failed load leaves the output language unchanged");
    check(!fileExists(settingsDir), "computing the settings path does not create directories");

    check(i18n::saveLanguage(Language::English), "saveLanguage(English) creates the directory and writes the file");
    check(fileExists(settingsFile), "settings file exists after saveLanguage");
    check(readBytes(settingsFile) == "en\n", "saved English file contains exactly \"en\\n\"");
    loaded = Language::Chinese;
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::English, "loadSavedLanguage returns the saved English language");
    auto names = listNames(settingsDir);
    check(names.size() == 1 && names[0] == L"ui-language.txt", "successful save leaves no staging files behind");

    check(i18n::saveLanguage(Language::Chinese), "saveLanguage(Chinese) overwrites the existing settings file");
    check(readBytes(settingsFile) == "zh-CN\n", "saved Chinese file contains exactly \"zh-CN\\n\"");
    loaded = Language::English;
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::Chinese, "loadSavedLanguage returns the saved Chinese language");
    check(listNames(settingsDir).size() == 1 && countStagingFiles(settingsDir) == 0,
          "overwriting save leaves no staging files behind");

    loaded = Language::English;
    i18n::saveLanguage(Language::Chinese);
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::Chinese, "saved zh-CN survives a repeated load");

    // Nested directories are created automatically.
    const fs::path nested = temp.path / L"deep" / L"a" / L"b" / L"custom-lang.txt";
    setEnv(L"RAD3D_LANGUAGE_FILE", nested.wstring());
    check(i18n::saveLanguage(Language::English), "saveLanguage creates missing parent directories");
    check(fileExists(nested) && fs::is_directory(nested.parent_path()), "nested parent directories and the file were created");
    loaded = Language::Chinese;
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::English, "nested settings file loads back");
    setEnv(L"RAD3D_LANGUAGE_FILE", settingsFile.wstring());

#ifdef _WIN32
    // Non-ASCII paths arrive through the Win32 Unicode environment intact.
    const fs::path unicodeDir = temp.path / L"语言设置";
    const fs::path unicodeFile = unicodeDir / L"界面语言.txt";
    setEnv(L"RAD3D_LANGUAGE_FILE", unicodeFile.wstring());
    check(i18n::languageSettingsPath() == unicodeFile, "non-ASCII RAD3D_LANGUAGE_FILE is preserved verbatim");
    check(i18n::saveLanguage(Language::English) && fileExists(unicodeFile), "saveLanguage writes to a non-ASCII settings path");
    loaded = Language::Chinese;
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::English, "loadSavedLanguage reads a non-ASCII settings path");
    check(readBytes(unicodeFile) == "en\n", "non-ASCII settings file receives the canonical content");
    setEnv(L"LOCALAPPDATA", (temp.path / L"本地应用数据").wstring());
    unsetEnv(L"RAD3D_LANGUAGE_FILE");
    check(i18n::languageSettingsPath() == temp.path / L"本地应用数据" / L"Rad3D" / L"ui-language.txt",
          "non-ASCII LOCALAPPDATA is preserved in the default settings path");
    setEnv(L"LOCALAPPDATA", fakeLocal.wstring());
    setEnv(L"RAD3D_LANGUAGE_FILE", settingsFile.wstring());
#endif

    // Accepted saved-file contents (trimmed tags, case-insensitive).
    struct SavedCase {
        std::string content;
        Language expected;
        std::string name;
    };
    const SavedCase savedCases[] = {
        {"zh-CN\n", Language::Chinese, "zh-CN with a trailing newline"},
        {"  zh_CN \r\n", Language::Chinese, "zh_CN surrounded by spaces and CRLF"},
        {"ZH-Hans\n", Language::Chinese, "ZH-Hans in mixed case"},
        {"en", Language::English, "en without a newline"},
        {"EN-US\r\n", Language::English, "EN-US with CRLF"},
        {"\ten_GB\n", Language::English, "en_GB with a leading tab"},
        {"zh-Hans-CN", Language::Chinese, "zh-Hans-CN without a newline"},
        {"  en_US  ", Language::English, "en_US padded with spaces"},
    };
    for (const auto& item : savedCases) {
        writeBytes(settingsFile, item.content);
        Language out = item.expected == Language::Chinese ? Language::English : Language::Chinese;
        bool ok = false;
        try {
            ok = i18n::loadSavedLanguage(out) && out == item.expected;
        } catch (...) {
            ok = false;
        }
        check(ok, "loadSavedLanguage accepts " + item.name);
    }

    // Rejected saved-file contents: no exception, false result, output untouched.
    struct BadSavedCase {
        std::string content;
        std::string name;
    };
    const BadSavedCase badSaved[] = {
        {"", "an empty file"},
        {"   \n\t\r\n", "a whitespace-only file"},
        {"fr\n", "an unsupported tag (fr)"},
        {"zh-TW\n", "an unsupported regional tag (zh-TW)"},
        {"english\n", "a non-tag word"},
        {"zh-CN extra\n", "a tag followed by trailing text"},
        {"en\nfr\n", "two lines"},
        {std::string("en\0hidden", 9), "a NUL byte after a valid tag"},
        {std::string(512, 'e'), "oversized content"},
        {"en-US-\n", "a malformed English tag"},
    };
    for (const auto& item : badSaved) {
        writeBytes(settingsFile, item.content);
        Language sentinel = Language::English;
        bool result = false;
        bool threw = false;
        try {
            result = i18n::loadSavedLanguage(sentinel);
        } catch (...) {
            threw = true;
        }
        check(!threw && !result && sentinel == Language::English,
              "loadSavedLanguage rejects " + item.name + " without throwing or changing the output");
    }

    // A valid tag with a lot of permitted surrounding whitespace is still read,
    // while a value beyond the size bound is rejected.
    writeBytes(settingsFile, std::string(40, ' ') + "en" + std::string(20, ' '));
    loaded = Language::Chinese;
    check(i18n::loadSavedLanguage(loaded) && loaded == Language::English,
          "loadSavedLanguage accepts a valid tag within the size bound");
    writeBytes(settingsFile, std::string(63, ' ') + "en");
    loaded = Language::Chinese;
    check(!i18n::loadSavedLanguage(loaded) && loaded == Language::Chinese,
          "loadSavedLanguage rejects a tag padded beyond the size bound");

    // -----------------------------------------------------------------------
    // Save failure paths
    // -----------------------------------------------------------------------
    // Target path is an existing directory: writing must fail and clean up.
    const fs::path dirTarget = temp.path / L"lang-as-directory";
    fs::create_directories(dirTarget);
    setEnv(L"RAD3D_LANGUAGE_FILE", dirTarget.wstring());
    check(!i18n::saveLanguage(Language::English), "saveLanguage returns false when the target path is an existing directory");
    check(fs::is_directory(dirTarget), "failed save leaves the existing target directory intact");
    check(countStagingFiles(temp.path) == 0, "failed save removes its staging file when the target is a directory");
    loaded = Language::English;
    check(!i18n::loadSavedLanguage(loaded) && loaded == Language::English,
          "loadSavedLanguage returns false when the settings path is a directory");

    // A parent path component is a regular file: creating directories fails.
    const fs::path blocker = temp.path / L"blocker-file";
    writeBytes(blocker, "not a directory");
    setEnv(L"RAD3D_LANGUAGE_FILE", (blocker / L"ui-language.txt").wstring());
    check(!i18n::saveLanguage(Language::English), "saveLanguage returns false when a parent component is a regular file");
    check(readBytes(blocker) == "not a directory", "failed save does not modify the blocking file");
    loaded = Language::English;
    check(!i18n::loadSavedLanguage(loaded) && loaded == Language::English,
          "loadSavedLanguage returns false when a parent component is not a directory");

    // Out-of-range Language value: rejected before touching the settings file.
    setEnv(L"RAD3D_LANGUAGE_FILE", settingsFile.wstring());
    writeBytes(settingsFile, "en\n");
    check(!i18n::saveLanguage(static_cast<Language>(42)), "saveLanguage rejects an out-of-range language value");
    check(readBytes(settingsFile) == "en\n", "invalid saveLanguage leaves the existing settings file unchanged");
    check(countStagingFiles(settingsDir) == 0, "invalid saveLanguage creates no staging file");

#ifdef _WIN32
    // A read-only destination cannot be replaced; the previous bytes survive.
    SetFileAttributesW(settingsFile.c_str(), FILE_ATTRIBUTE_READONLY);
    const bool readOnlySave = i18n::saveLanguage(Language::Chinese);
    SetFileAttributesW(settingsFile.c_str(), FILE_ATTRIBUTE_NORMAL);
    check(!readOnlySave, "saveLanguage returns false when the target file is read-only");
    check(readBytes(settingsFile) == "en\n", "failed overwrite leaves the previous valid settings file byte-for-byte intact");
    check(countStagingFiles(settingsDir) == 0, "failed overwrite removes its staging file");
#endif

    // -----------------------------------------------------------------------
    // Startup resolution: RAD3D_LANG > saved setting > Chinese
    // -----------------------------------------------------------------------
    check(i18n::lastWarning().empty(), "lastWarning is empty before initialize() is called");

    const fs::path startupDir = temp.path / L"startup";
    const fs::path startupFile = startupDir / L"lang.txt";
    setEnv(L"RAD3D_LANGUAGE_FILE", startupFile.wstring());
    unsetEnv(L"RAD3D_LANG");
    i18n::setLanguage(Language::Chinese);
    const auto writeSaved = [&](const std::string& bytes) {
        fs::create_directories(startupDir);
        writeBytes(startupFile, bytes);
    };
    const auto removeSaved = [&] {
        std::error_code ec;
        fs::remove(startupFile, ec);
    };

    // 1. No environment, no saved file.
    removeSaved();
    auto resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "no RAD3D_LANG and no saved setting: defaults to Chinese without warning");
    i18n::setLanguage(Language::English);
    resolved = i18n::resolveStartupLanguage();
    check(i18n::language() == Language::English, "resolveStartupLanguage does not change the active language");
    i18n::setLanguage(Language::Chinese);

    // 2. Saved en only.
    writeSaved("en\n");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && !resolved.fromEnvironment && resolved.fromSaved &&
              resolved.warning.empty(),
          "saved en is used when RAD3D_LANG is unset");

    // 3. Saved zh-CN only: still flagged as fromSaved.
    writeSaved("zh-CN\n");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && resolved.fromSaved &&
              resolved.warning.empty(),
          "saved zh-CN is reported as fromSaved");

    // 4. Valid env en wins over saved zh-CN (saved file is not consulted).
    setEnv(L"RAD3D_LANG", L"en");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "RAD3D_LANG=en takes priority over a saved zh-CN");

    // 5. Valid env zh-CN wins over saved en.
    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"zh-CN");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "RAD3D_LANG=zh-CN takes priority over a saved en");

    // 6. Env value is trimmed and accepts regional tags.
    setEnv(L"RAD3D_LANG", L"  en-US  ");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "RAD3D_LANG is trimmed and accepts en-US");

    // 7. Short zh tag in the environment maps to Chinese.
    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"zh");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "RAD3D_LANG=zh maps to Chinese and wins over a saved en");

    // 8. Invalid env with no saved file: Chinese fallback plus warning.
    removeSaved();
    setEnv(L"RAD3D_LANG", L"fr");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved,
          "invalid RAD3D_LANG falls back to Chinese");
    check(resolved.warning.find("RAD3D_LANG") != std::string::npos && resolved.warning.find("fr") != std::string::npos,
          "invalid RAD3D_LANG warning names the variable and the offending value");
    check(resolved.warning.find("无法识别") != std::string::npos,
          "Chinese-default fallback phrases the invalid RAD3D_LANG warning in Chinese");

    // 9. Invalid env with a valid saved setting: ignore the env, use the saved one.
    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"fr");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && !resolved.fromEnvironment && resolved.fromSaved,
          "invalid RAD3D_LANG is ignored in favour of a valid saved setting");
    check(resolved.warning.find("RAD3D_LANG") != std::string::npos && resolved.warning.find("fr") != std::string::npos,
          "invalid env warning is kept when falling back to the saved setting");
    check(resolved.warning.find("Ignored") != std::string::npos && resolved.warning.find("语言设置") == std::string::npos,
          "warning is phrased in English when the saved setting resolves startup to English");

    // 10. Invalid env and invalid saved setting: Chinese plus a combined warning.
    writeSaved("xx\n");
    setEnv(L"RAD3D_LANG", L"fr");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved,
          "invalid env and invalid saved setting fall back to Chinese");
    check(resolved.warning.find("RAD3D_LANG") != std::string::npos && resolved.warning.find("fr") != std::string::npos &&
              resolved.warning.find("语言设置") != std::string::npos,
          "combined warning explains both the rejected env value and the rejected settings file");

    // 11. Valid env means a corrupt saved file is never read.
    writeSaved("corrupt\n");
    setEnv(L"RAD3D_LANG", L"en");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "valid RAD3D_LANG wins over a corrupt saved file without reading it");

    // 12. Empty env value counts as unset: the saved setting is used silently.
    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::English && !resolved.fromEnvironment && resolved.fromSaved &&
              resolved.warning.empty(),
          "empty RAD3D_LANG counts as unset and the saved en is used without warning");

    // 13. Whitespace-only env value counts as unset, even with no saved file.
    removeSaved();
    setEnv(L"RAD3D_LANG", L"   ");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "whitespace-only RAD3D_LANG counts as unset without warning");

    // 14. readSaved=false still honours the environment.
    writeSaved("zh-CN\n");
    setEnv(L"RAD3D_LANG", L"en");
    resolved = i18n::resolveStartupLanguage(false);
    check(resolved.language == Language::English && resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "readSaved=false still honours RAD3D_LANG");

    // 15. readSaved=false ignores a saved en without warning.
    writeSaved("en\n");
    unsetEnv(L"RAD3D_LANG");
    resolved = i18n::resolveStartupLanguage(false);
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved &&
              resolved.warning.empty(),
          "readSaved=false ignores a saved en without warning");

    // 16. readSaved=false with an invalid env: env warning only, saved file untouched.
    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"fr");
    resolved = i18n::resolveStartupLanguage(false);
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved,
          "invalid env with readSaved=false falls back to Chinese");
    check(resolved.warning.find("RAD3D_LANG") != std::string::npos && resolved.warning.find("fr") != std::string::npos &&
              resolved.warning.find("语言设置") == std::string::npos,
          "readSaved=false does not inspect the saved file or add a saved-file warning");

    // 17. Corrupt saved file with no env: Chinese fallback plus saved-file warning.
    unsetEnv(L"RAD3D_LANG");
    writeSaved("fr\n");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment && !resolved.fromSaved,
          "a corrupt saved file falls back to Chinese");
    check(resolved.warning.find("语言设置") != std::string::npos, "a corrupt saved file produces a warning");

    // 18. Empty saved file: treated as corrupt, with a warning.
    writeSaved("");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromSaved && !resolved.warning.empty(),
          "an empty saved file is treated as corrupt and produces a warning");

    // 19. Whitespace-only saved file: treated as corrupt, with a warning.
    writeSaved("  \r\n");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromSaved &&
              resolved.warning.find("语言设置") != std::string::npos,
          "a whitespace-only saved file is treated as corrupt and produces a warning");

    // 20. Settings path that is a directory: warning and Chinese fallback.
    const fs::path startupDirTarget = temp.path / L"startup-dir-target";
    fs::create_directories(startupDirTarget);
    setEnv(L"RAD3D_LANGUAGE_FILE", startupDirTarget.wstring());
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromSaved && !resolved.warning.empty(),
          "a settings path that is a directory produces a warning and Chinese fallback");
    setEnv(L"RAD3D_LANGUAGE_FILE", startupFile.wstring());

    // 21. Unsupported regional tag in the environment: ignored with a warning.
    removeSaved();
    setEnv(L"RAD3D_LANG", L"zh-TW");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment &&
              resolved.warning.find("zh-TW") != std::string::npos,
          "unsupported zh-TW in RAD3D_LANG warns and is ignored");
    check(resolved.warning.find("zh-TW") != std::string::npos,
          "warning embeds the unsupported tag verbatim");

#ifdef _WIN32
    // 22. Non-ASCII environment value: rejected, with the UTF-8 value in the warning.
    setEnv(L"RAD3D_LANG", L"中文");
    resolved = i18n::resolveStartupLanguage();
    check(resolved.language == Language::Chinese && !resolved.fromEnvironment &&
              resolved.warning.find("中文") != std::string::npos,
          "non-ASCII RAD3D_LANG is rejected and its UTF-8 text appears in the warning");
#endif

    // -----------------------------------------------------------------------
    // initialize() and lastWarning()
    // -----------------------------------------------------------------------
    writeSaved("en\n");
    unsetEnv(L"RAD3D_LANG");
    i18n::setLanguage(Language::Chinese);
    i18n::initialize();
    check(i18n::language() == Language::English, "initialize() applies a saved en");
    check(i18n::lastWarning().empty(), "initialize() records an empty warning on a clean startup");
    check(std::wstring(i18n::T(kSaveKey)) == L"Save", "T translates after initialize() selects English");
    check(readBytes(startupFile) == "en\n", "initialize() does not rewrite the saved settings file");

    i18n::setLanguage(Language::Chinese);
    i18n::initialize(false);
    check(i18n::language() == Language::Chinese && i18n::lastWarning().empty(),
          "initialize(false) ignores the saved en without warning");

    i18n::setLanguage(Language::English);
    unsetEnv(L"RAD3D_LANG");
    removeSaved();
    i18n::initialize();
    check(i18n::language() == Language::Chinese && i18n::lastWarning().empty(),
          "initialize() with no env and no saved setting restores Chinese");

    setEnv(L"RAD3D_LANG", L"en");
    i18n::initialize();
    check(i18n::language() == Language::English && i18n::lastWarning().empty(), "initialize() applies RAD3D_LANG=en");

    setEnv(L"RAD3D_LANG", L"fr");
    i18n::initialize();
    check(i18n::language() == Language::Chinese, "initialize() falls back to Chinese for an invalid RAD3D_LANG");
    check(i18n::lastWarning().find("RAD3D_LANG") != std::string::npos &&
              i18n::lastWarning().find("fr") != std::string::npos,
          "lastWarning() exposes the warning from the latest initialize()");

    unsetEnv(L"RAD3D_LANG");
    writeSaved("en\n");
    i18n::initialize();
    check(i18n::language() == Language::English && i18n::lastWarning().empty(),
          "initialize() clears a previous warning after a clean startup");

    writeSaved("en\n");
    setEnv(L"RAD3D_LANG", L"fr");
    i18n::initialize();
    check(i18n::language() == Language::English && i18n::lastWarning().find("RAD3D_LANG") != std::string::npos &&
              i18n::lastWarning().find("Ignored") != std::string::npos,
          "initialize() with invalid env and saved en keeps English and records an English warning");
    unsetEnv(L"RAD3D_LANG");

    writeSaved("bogus\n");
    i18n::initialize();
    check(i18n::language() == Language::Chinese && i18n::lastWarning().find("语言设置") != std::string::npos,
          "initialize() with a corrupt saved file falls back to Chinese and records a warning");

    // Leave the module in its default state for anything that runs afterwards.
    i18n::setLanguage(Language::Chinese);
    i18n::clearMissingForTest();
    std::cout << "i18n summary: " << passCount << " checks" << std::endl;
}
