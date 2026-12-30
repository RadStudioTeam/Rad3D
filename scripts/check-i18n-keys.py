#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Validate the desktop i18n catalog against Windows UI call sites."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CATALOGS = sorted((ROOT / "core/src/i18n").glob("strings_*.cpp"))
WINDOWS = ROOT / "apps/windows"
CONSTRAINTS = ROOT / "core/src/sketch/constraints.cpp"

ENTRY = re.compile(r'\{\s*L"((?:[^"\\]|\\.)*)"\s*,\s*L"((?:[^"\\]|\\.)*)"\s*\}')
LITERAL_CALL = re.compile(r'\bui::(?:tr|fmt)\(\s*L"((?:[^"\\]|\\.)*)"')
KIND_NAME = re.compile(
    r"const wchar_t\*\s+kindName\(ConstraintKind kind\)\s*\{(.*?)\n\}", re.DOTALL
)
WIDE_LITERAL = re.compile(r'L"((?:[^"\\]|\\.)*)"')


def format_fields(text: str) -> list[str]:
    """Return std::format field ids in order, ignoring escaped braces."""
    fields: list[str] = []
    index = 0
    while index < len(text):
        char = text[index]
        if char in "{}" and index + 1 < len(text) and text[index + 1] == char:
            index += 2
            continue
        if char == "{":
            end = text.find("}", index)
            if end < 0:
                fields.append("<unclosed>")
                break
            fields.append(re.split(r"[:!]", text[index + 1 : end])[0])
            index = end + 1
            continue
        index += 1
    return fields


def load_catalog(errors: list[str]) -> dict[str, str]:
    entries: dict[str, str] = {}
    for path in CATALOGS:
        text = path.read_text(encoding="utf-8")
        for match in ENTRY.finditer(text):
            zh, en = match.groups()
            line = text.count("\n", 0, match.start()) + 1
            if zh in entries and entries[zh] != en:
                errors.append(
                    f"{path.relative_to(ROOT)}:{line}: conflicting English for {zh!r}: "
                    f"{entries[zh]!r} vs {en!r}"
                )
            entries[zh] = en
            if not en.strip():
                errors.append(f"{path.relative_to(ROOT)}:{line}: empty English for {zh!r}")
            if format_fields(zh) != format_fields(en):
                errors.append(
                    f"{path.relative_to(ROOT)}:{line}: placeholder mismatch for {zh!r} "
                    f"({format_fields(zh)} != {format_fields(en)})"
                )
    return entries


def check_call_sites(catalog: dict[str, str], errors: list[str]) -> int:
    calls = 0
    for path in sorted(WINDOWS.glob("*.cpp")):
        if path.name == "i18n_check.cpp":
            continue
        text = path.read_text(encoding="utf-8")
        for match in LITERAL_CALL.finditer(text):
            calls += 1
            key = match.group(1)
            if key not in catalog:
                line = text.count("\n", 0, match.start()) + 1
                errors.append(
                    f"{path.relative_to(ROOT)}:{line}: unregistered i18n key {key!r}"
                )
    return calls


def check_dynamic_kind_names(catalog: dict[str, str], errors: list[str]) -> int:
    text = CONSTRAINTS.read_text(encoding="utf-8")
    match = KIND_NAME.search(text)
    if match is None:
        errors.append(f"{CONSTRAINTS.relative_to(ROOT)}: kindName() not found")
        return 0
    names = 0
    for literal in WIDE_LITERAL.finditer(match.group(1)):
        names += 1
        key = literal.group(1)
        if key not in catalog:
            errors.append(f"{CONSTRAINTS.relative_to(ROOT)}: unregistered kindName() key {key!r}")
    return names


def main() -> int:
    errors: list[str] = []
    catalog = load_catalog(errors)
    calls = check_call_sites(catalog, errors)
    kinds = check_dynamic_kind_names(catalog, errors)
    for error in errors:
        print(f"FAIL {error}", file=sys.stderr)
    if errors:
        return 1
    print(
        f"PASS i18n keys: {len(catalog)} entries, {calls} literal UI calls, "
        f"{kinds} dynamic constraint names"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
