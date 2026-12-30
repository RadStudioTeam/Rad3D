#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Static checks for iPad UI localization catalogs and call sites."""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IPAD = ROOT / "apps/ipad"
RESOURCES = IPAD / "Resources"
CATALOGS = ("Files", "InfoPlist", "UI")

HAN = re.compile(r"[\u3400-\u9fff\uf900-\ufaff]")
SWIFT_LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
APP_TEXT_CALL = re.compile(r'AppText\.(?:text|format)\(\s*"((?:[^"\\]|\\.)*)"')
PRINTF = re.compile(
    r"%(?:%|(?:[0-9]+\$)?[-+0#]*[0-9]*(?:\.[0-9]+)?(?:hh|h|ll|l|q|L|z|j|t)?[@a-zA-Z])"
)

# Persisted/generated identifiers, not interface copy. These stay unchanged
# across languages so project files and test fixtures remain interoperable.
DATA_LITERALS = {
    "草图 01",
    "草图 ",
    "工程",
    "-副本",
    "自动保存",
    r"\(base)-已恢复\(suffix)",
}


def placeholder_list(value: str) -> list[str]:
    return PRINTF.findall(value)


def load_catalog(name: str, errors: list[str]) -> dict:
    path = RESOURCES / f"{name}.xcstrings"
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        errors.append(f"{path.relative_to(ROOT)}: cannot read catalog: {exc}")
        return {}
    if data.get("sourceLanguage") != "en":
        errors.append(f"{path.relative_to(ROOT)}: sourceLanguage must be en")
    strings = data.get("strings")
    if not isinstance(strings, dict) or not strings:
        errors.append(f"{path.relative_to(ROOT)}: missing strings")
        return {}
    for key, item in strings.items():
        localizations = item.get("localizations") if isinstance(item, dict) else None
        if not isinstance(localizations, dict):
            errors.append(f"{name}:{key}: missing localizations")
            continue
        values = {}
        for language in ("en", "zh-Hans"):
            unit = (localizations.get(language) or {}).get("stringUnit")
            if not isinstance(unit, dict) or unit.get("state") != "translated":
                errors.append(f"{name}:{key}: {language} is not marked translated")
                continue
            value = unit.get("value")
            if not isinstance(value, str) or not value.strip():
                errors.append(f"{name}:{key}: {language} translation is empty")
                continue
            values[language] = value
        if len(values) == 2 and placeholder_list(values["en"]) != placeholder_list(values["zh-Hans"]):
            errors.append(
                f"{name}:{key}: placeholder mismatch "
                f"{placeholder_list(values['en'])} != {placeholder_list(values['zh-Hans'])}"
            )
    return strings


def swift_sources() -> list[Path]:
    result = []
    for path in sorted(IPAD.rglob("*.swift")):
        if "Verification" in path.parts and path.name not in {"DragReplay.swift", "InteropCheck.swift"}:
            continue
        if path.name == "OpenSourceLicenses.swift" or path.name.endswith("+Verification.swift"):
            continue
        result.append(path)
    return result


def check_sources(ui_keys: dict, errors: list[str]) -> tuple[int, int]:
    hardcoded = 0
    calls = 0
    raw_error_allowed = {"FileText.swift", "ContentView+Files.swift"}
    for path in swift_sources():
        for line_number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if line.lstrip().startswith("//"):
                continue
            if "error.localizedDescription" in line and path.name not in raw_error_allowed:
                errors.append(
                    f"{path.relative_to(ROOT)}:{line_number}: raw core error bypasses CoreIssue localization"
                )
            for match in SWIFT_LITERAL.finditer(line):
                raw = match.group(1)
                if not HAN.search(raw) or raw in DATA_LITERALS:
                    continue
                hardcoded += 1
                errors.append(f"{path.relative_to(ROOT)}:{line_number}: hardcoded Chinese UI text {raw!r}")
            for match in APP_TEXT_CALL.finditer(line):
                calls += 1
                key = match.group(1)
                if key not in ui_keys:
                    errors.append(f"{path.relative_to(ROOT)}:{line_number}: missing UI key {key!r}")
    return hardcoded, calls


def check_file_text_keys(files_catalog: dict, errors: list[str]) -> None:
    source = (IPAD / "Rad3D/Projects/FileText.swift").read_text(encoding="utf-8")
    body = source.split("enum FileIssue")[0]
    keys = {"file." + key for key in re.findall(r"^    case (\w+)$", body, re.M)}
    if not keys:
        errors.append("FileText.swift: no semantic cases found")
    for key in sorted(keys - set(files_catalog)):
        errors.append(f"Files.xcstrings: missing FileText key {key!r}")
    for key in sorted(set(files_catalog) - keys):
        errors.append(f"Files.xcstrings: stale FileText key {key!r}")


def check_cmake(errors: list[str]) -> None:
    cmake = (IPAD / "CMakeLists.txt").read_text(encoding="utf-8")
    for required in ("Resources/UI.xcstrings", "Rad3D/Localization/AppText.swift"):
        if required not in cmake:
            errors.append(f"apps/ipad/CMakeLists.txt: missing {required}")


def main() -> int:
    errors: list[str] = []
    catalogs = {name: load_catalog(name, errors) for name in CATALOGS}
    if catalogs["Files"]:
        check_file_text_keys(catalogs["Files"], errors)
    hardcoded, calls = check_sources(catalogs["UI"], errors)
    check_cmake(errors)
    for message in errors:
        print(f"FAIL {message}", file=sys.stderr)
    if errors:
        print(f"FAIL ipad-i18n: {len(errors)} problem(s)", file=sys.stderr)
        return 1
    print(
        "PASS ipad-i18n: "
        + ", ".join(f"{name}={len(catalogs[name])}" for name in CATALOGS)
        + f" keys, {calls} AppText calls, 0 hardcoded Chinese UI strings"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
