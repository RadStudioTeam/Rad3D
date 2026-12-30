// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
// Rad3D UI localization primitives (R21).
//
// This module translates fixed UI text only. It never touches project,
// document, sketch, feature, material or file names: user data and the names
// stored in project files stay exactly as the user wrote them, in every
// language. Callers pass Chinese source strings as keys; English mode looks up
// the registered English value and falls back to the Chinese source.
//
// Language state is process-wide and mutex-protected. The default before any
// initialization is Chinese, so existing callers that never call initialize()
// keep their Chinese text.
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rad3d::i18n {

enum class Language { Chinese, English };

// ---------------------------------------------------------------------------
// Language state
// ---------------------------------------------------------------------------

// Current UI language. Starts as Language::Chinese and is not read from disk
// until initialize() is called.
Language language();
// Switches the language immediately; T() reflects the change on its next call.
// Throws std::invalid_argument for an out-of-range Language value (state is
// left unchanged). This does not write the settings file; call saveLanguage()
// as well when the choice should persist.
void setLanguage(Language language);

// Accepts ASCII language tags in any ASCII letter case, with optional leading
// and trailing ASCII whitespace. '_' is accepted where '-' is allowed:
//   Chinese: zh, zh-CN, zh_CN, zh-Hans, zh-Hans-CN (and lower-case spellings)
//   English: en, or en followed by '-'/'_' separated 1..8 character
//            alphanumeric subtags (en-US, en_GB, en-GB, en-Latn-US, en-001, ...)
// Empty, whitespace-only, unsupported Chinese variants (e.g. zh-TW, zh-Hant)
// and unknown tags throw std::invalid_argument whose message contains the
// original tag.
Language parseLanguage(std::string_view tag);
// Canonical settings-file / environment tags: "zh-CN" and "en".
// Throws std::invalid_argument for an out-of-range Language value.
const char* languageTag(Language language);
// Native display names: L"中文" (Chinese) and L"English" (English), for use in
// a language selector. Returned literals are static; valid for the process.
// Throws std::invalid_argument for an out-of-range Language value.
const wchar_t* languageName(Language language);

// ---------------------------------------------------------------------------
// Translation registry
// ---------------------------------------------------------------------------

// One UI message. zh is the source key (the exact text passed to T); en is the
// English translation. Both are null-terminated wide strings that must be
// readable for the duration of the registerEntries() call; the registry copies
// them into its own storage, so static literals are the normal case, not a
// lifetime requirement. Empty translations are rejected.
struct Entry {
    const wchar_t* zh;
    const wchar_t* en;
};

// Registers a batch of UI strings. The registry copies keys and values into
// its own std::wstring storage, so callers may also pass dynamically built
// wide strings.
//  - entries == nullptr && count == 0: no-op.
//  - entries == nullptr && count > 0: throws std::invalid_argument.
//  - Any entry with a null or empty zh, or a null or empty en: throws
//    std::invalid_argument. The whole batch is validated before anything is
//    inserted, so a rejected batch never registers a partial prefix.
//  - Duplicate zh keys are allowed: the last registration wins (later entry in
//    the same batch, or later call). A superseded English value is retained
//    internally, so pointers previously returned by T() stay valid and keep
//    their old text.
// Safe to call during static initialization of any translation unit, before
// main(): the registry is a function-local static, so there is no static
// initialization order dependency between registrars.
void registerEntries(const Entry* entries, std::size_t count);

// Convenience for static registrars in core/i18n/strings_*.cpp:
//   static const rad3d::i18n::Entry kEntries[] = { {L"保存", L"Save"}, ... };
//   static const bool kRegistered = rad3d::i18n::registerStaticEntries(kEntries);
// The bool result exists so the registrar can be a namespace-scope static;
// mark it [[maybe_unused]] if the compiler warns about unused variables.
template <std::size_t N>
inline bool registerStaticEntries(const Entry (&entries)[N]) {
    registerEntries(entries, N);
    return true;
}

// Looks up the translation of a Chinese source key in the current language.
//  - Chinese: returns zh unchanged (the same pointer; no lookup, no missing
//    logging). nullptr returns L"".
//  - English: returns the registered English text when present. When absent,
//    records zh in the missing-key log and returns zh as the fallback.
//  - nullptr always returns L"" and is never recorded as missing. An empty key
//    (L"") is not looked up and not recorded.
// Registry-owned return values stay valid and unchanged while the process runs,
// even after later duplicate registrations; T(const std::wstring&) returns an
// owning copy instead. When zh itself is returned (Chinese mode or English
// fallback), its lifetime is the caller's, as with any pointer argument.
// Keys are compared exactly (no case folding, no trimming).
const wchar_t* T(const wchar_t* zh);
std::wstring T(const std::wstring& zh);

// Short aliases for call sites that prefer tr(...).
inline const wchar_t* tr(const wchar_t* zh) { return T(zh); }
inline std::wstring tr(const std::wstring& zh) { return T(zh); }

// Missing-key tracking for English-mode tests and self-checks.
// A key is appended the first time it is looked up in English mode and is not
// registered (non-empty keys only). The log is deduplicated and ordered by
// first miss; it is append-only until clearMissingForTest(), so registering a
// key later does not erase an earlier miss. Chinese-mode lookups and successful
// English lookups are never recorded. missingKeysForTest() returns a copy.
std::vector<std::wstring> missingKeysForTest();
void clearMissingForTest();

// ---------------------------------------------------------------------------
// Persistence and startup resolution
// ---------------------------------------------------------------------------

// Location of the saved UI language, in this order:
//   1. RAD3D_LANGUAGE_FILE, when set and non-empty: used verbatim as the full
//      file path (primary test/portable override).
//   2. %LOCALAPPDATA%\Rad3D\ui-language.txt.
//   3. If LOCALAPPDATA is unset or empty: <system temp>\Rad3D\ui-language.txt
//      (std::filesystem::temp_directory_path, then the current directory if
//      no temp directory is available).
// Environment variables are read from the Win32 Unicode environment on
// Windows, so paths with non-ASCII characters are preserved. The directory is
// not created until saveLanguage() runs.
std::filesystem::path languageSettingsPath();

// Reads the saved UI language. The file may contain a supported tag (see
// parseLanguage) with optional surrounding whitespace, e.g. "zh-CN\n" or "en",
// and must be at most 64 bytes. Missing file, unreadable path, a directory,
// empty/oversized content or an unknown/corrupt tag all return false without
// throwing; on failure `language` is left untouched, on success it is assigned
// the parsed value.
bool loadSavedLanguage(Language& language);

// Atomically writes the canonical tag plus '\n' ("zh-CN\n" or "en\n") to
// languageSettingsPath(): creates missing parent directories, stages a unique
// temporary file in the same directory, flushes it, then replaces the target
// in one rename (MoveFileExW on Windows, std::filesystem::rename elsewhere).
// Existing settings are overwritten as a whole; the temporary file is removed
// on every failure path. Returns false without throwing when the language is
// invalid, the directory cannot be created, the target cannot be replaced
// (e.g. it is an existing directory) or any I/O step fails.
bool saveLanguage(Language language);

// Result of resolving the startup language without changing global state.
// warning is UTF-8 and empty when nothing was ignored; otherwise it explains
// each invalid input (the RAD3D_LANG value and/or an existing but invalid
// settings file) for display by the UI. It is phrased in the language that
// resolution selected: English when the resolved language is English (e.g. an
// invalid RAD3D_LANG falling back to a saved en), Chinese otherwise. The
// offending environment value is embedded verbatim in double quotes without
// format interpretation; do not pass warning through a printf-style formatter.
struct StartupLanguage {
    Language language = Language::Chinese;
    bool fromEnvironment = false;
    bool fromSaved = false;
    std::string warning;
};

// Startup precedence:
//   1. RAD3D_LANG, when set to a non-empty (after trimming) and valid tag:
//      fromEnvironment = true; the saved file is not read.
//   2. Otherwise the saved setting from languageSettingsPath(), if
//      readSaved == true and loadSavedLanguage() succeeds: fromSaved = true.
//   3. Otherwise Chinese.
// An unset, empty or whitespace-only RAD3D_LANG counts as not configured (no
// warning). An invalid RAD3D_LANG value is ignored with a warning and
// resolution continues with the saved setting/default. An existing but
// unreadable/empty/invalid settings file adds a warning and is ignored; a
// missing settings file is normal and silent. readSaved == false skips the
// saved file entirely. resolveStartupLanguage() never throws for bad
// environment or file contents and never changes language().
StartupLanguage resolveStartupLanguage(bool readSaved = true);

// Resolves the startup language as above, applies it with setLanguage(), and
// stores the warning for lastWarning(). Call once at UI startup before
// building window text. It does not rewrite the settings file and does not
// clear the missing-key log.
void initialize(bool readSaved = true);

// Warning recorded by the most recent initialize() call ("" before the first
// call or when that call ignored nothing). StartupLanguage::warning carries the
// same text for callers that resolve manually.
std::string lastWarning();

} // namespace rad3d::i18n
