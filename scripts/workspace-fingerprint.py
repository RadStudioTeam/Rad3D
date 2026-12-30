#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Compute the local workspace input fingerprint used by P0.1/BETA-1 handoffs.

Scope: Git-tracked and untracked-but-not-ignored files below CMakeLists.txt,
cmake, core, apps/ipad, apps/android, scripts, tests, docs/examples and
.github/workflows.  Paths are sorted as repository-relative UTF-8 bytes; each
contributes path + NUL + SHA-256(file bytes) (raw 32 bytes), then SHA-256 again.
This is a local workspace input identity, not a signed package or CI candidate.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SCOPES = (
    "CMakeLists.txt",
    "cmake",
    "core",
    "apps/ipad",
    "apps/android",
    "scripts",
    "tests",
    "docs/examples",
    ".github/workflows",
)


def tracked_paths() -> list[bytes]:
    result = subprocess.run(
        ["git", "-C", str(ROOT), "ls-files", "-z", "--cached", "--others",
         "--exclude-standard", "--", *SCOPES],
        check=True, capture_output=True,
    )
    paths = []
    for raw in result.stdout.split(b"\0"):
        if not raw:
            continue
        path = ROOT / os.fsdecode(raw)
        if path.is_file():
            paths.append(raw)
    return sorted(paths)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    paths = tracked_paths()
    dirty = subprocess.check_output(
        ["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=normal", "--", *SCOPES],
    )
    digest = hashlib.sha256()
    for raw in paths:
        digest.update(raw)
        digest.update(b"\0")
        digest.update(hashlib.sha256((ROOT / os.fsdecode(raw)).read_bytes()).digest())
    report = {
        "sha256": digest.hexdigest(),
        "files": len(paths),
        "scope": list(SCOPES),
        "algorithm": "sorted(scope paths: utf8 path + NUL + sha256(file bytes raw digest)) -> sha256",
        "candidate": False,
        "inputState": "modified" if dirty else "clean",
    }
    if args.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        print(f"sha256 {report['sha256']} files {report['files']}")
    if args.list:
        for raw in paths:
            print(os.fsdecode(raw))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
