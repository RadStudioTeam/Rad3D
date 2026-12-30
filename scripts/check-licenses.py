#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Verify Rad3D license files, third-party notices, and MPL-2.0 source headers."""
from __future__ import annotations

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MPL_HEADER = (
    "SPDX-License-Identifier: MPL-2.0",
    "This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.",
    "If a copy of the MPL was not distributed with this file, You can obtain one at",
    "https://mozilla.org/MPL/2.0/.",
)
SKIP_DIR_NAMES = {
    ".git",
    ".deps",
    ".cxx",
    ".gradle",
    "build",
    "node_modules",
    "licenses",
}
SKIP_FILES = {
    "website/assets/js/site.js",
    "apps/android/gradlew",
    "apps/android/gradlew.bat",
}
SOURCE_SUFFIXES = {
    ".swift",
    ".cpp",
    ".hpp",
    ".h",
    ".mm",
    ".c",
    ".java",
    ".kt",
    ".py",
    ".js",
    ".css",
    ".html",
    ".sh",
    ".ps1",
    ".gradle",
    ".cmake",
}
SOURCE_NAMES = {"CMakeLists.txt", "Info.plist.in", "rad3d.rc.in"}
REQUIRED_ROOT = ("LICENSE", "NOTICE", "CONTRIBUTING.md", "THIRD_PARTY_NOTICES.md")
REQUIRED_LICENSES = (
    "THIRD_PARTY_NOTICES.md",
    "OCCT-LGPL-2.1.txt",
    "OCCT_LGPL_EXCEPTION.txt",
    "rapidjson.txt",
    "zlib.txt",
    "llvm-libc++.txt",
    "Apache-2.0.txt",
)
REQUIRED_WEBSITE_LICENSES = (
    "occt-license.md",
    "rapidjson.txt",
    "morphicons.txt",
    "lucide.txt",
    "esbuild.txt",
    "zlib.txt",
)


def fail(message: str) -> None:
    print(f"FAIL licenses {message}", file=sys.stderr)


def is_skipped(path: Path) -> bool:
    rel = path.relative_to(ROOT).as_posix()
    if rel in SKIP_FILES:
        return True
    if rel.startswith("website/licenses/") or rel.startswith("licenses/"):
        return True
    return any(part in SKIP_DIR_NAMES for part in path.relative_to(ROOT).parts)


def is_source(path: Path) -> bool:
    return path.suffix in SOURCE_SUFFIXES or path.name in SOURCE_NAMES


def header_ok(path: Path, text: str) -> bool:
    # Inspect actual notices, never a marker embedded in a string or test.
    lines = text.splitlines()[:16]
    if lines and lines[0].startswith("#!"):
        lines.pop(0)
    if path.suffix == ".html" or path.name == "Info.plist.in":
        while lines and lines[0].startswith(("<?xml ", "<!DOCTYPE ")):
            lines.pop(0)
        expected = ["<!--", *MPL_HEADER, "-->"]
    elif path.suffix == ".css":
        expected = ["/*", *MPL_HEADER, "*/"]
    else:
        prefix = "# " if path.suffix in {".sh", ".ps1", ".py", ".cmake", ".txt"} else "// "
        expected = [prefix + line for line in MPL_HEADER]
    return lines[:len(expected)] == expected


def project_files():
    # Prune dependency and output trees before walking them, even in local builds.
    for root, dirs, files in os.walk(ROOT):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIR_NAMES)
        for name in sorted(files):
            yield Path(root, name)


def main() -> int:
    errors = 0
    license_text = (ROOT / "LICENSE").read_text(encoding="utf-8")
    if "Mozilla Public License Version 2.0" not in license_text or "Exhibit A" not in license_text:
        fail("LICENSE is not the MPL-2.0 text")
        errors += 1

    for name in REQUIRED_ROOT:
        path = ROOT / name
        if not path.is_file() or path.stat().st_size == 0:
            fail(f"missing {name}")
            errors += 1

    notice = (ROOT / "NOTICE").read_text(encoding="utf-8")
    if "Mozilla Public License" not in notice or "RadStudioTeam" not in notice:
        fail("NOTICE is missing the project copyright or MPL notice")
        errors += 1

    for name in REQUIRED_LICENSES:
        path = ROOT / "licenses" / name
        if not path.is_file() or path.stat().st_size == 0:
            fail(f"missing licenses/{name}")
            errors += 1

    for name in REQUIRED_WEBSITE_LICENSES:
        path = ROOT / "website" / "licenses" / name
        if not path.is_file() or path.stat().st_size == 0:
            fail(f"missing website/licenses/{name}")
            errors += 1

    notices = (ROOT / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
    dist_notices = (ROOT / "licenses" / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
    for needle in ("Open CASCADE", "RapidJSON", "zlib", "libc++", "MPL-2.0"):
        if needle not in notices:
            fail(f"THIRD_PARTY_NOTICES.md missing {needle}")
            errors += 1
        if needle not in dist_notices:
            fail(f"licenses/THIRD_PARTY_NOTICES.md missing {needle}")
            errors += 1

    missing_headers = []
    checked = 0
    for path in project_files():
        if not path.is_file() or is_skipped(path) or not is_source(path):
            continue
        checked += 1
        text = path.read_text(encoding="utf-8")
        if not header_ok(path, text):
            missing_headers.append(path.relative_to(ROOT).as_posix())
    if missing_headers:
        for rel in missing_headers:
            fail(f"missing MPL header in {rel}")
        errors += len(missing_headers)

    if errors:
        print(f"FAIL licenses errors={errors} sources={checked}", file=sys.stderr)
        return 1
    print(f"PASS licenses sources={checked}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
