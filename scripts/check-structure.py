#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""ARCH-E6 structural boundary checks for the Rad3D repository.

The checks are static and use only the Python standard library. They inspect the
actual CMake target/source declarations, public/private include boundaries and
active references instead of inferring dependencies from directory names.
Historical reports, the frozen E0 lists and handoff records are not treated as
active path references.
"""

from __future__ import annotations

import json
import os
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SOURCE_EXTENSIONS = {
    ".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".swift", ".h", ".hpp",
    ".xcstrings", ".xcassets", ".plist", ".in", ".json", ".xml", ".rc",
    ".step", ".rad3d",
}
SKIP_DIRS = {".git", ".deps", "build", "node_modules", ".cxx", ".gradle", "dist", "out"}
CMAKE_KEYWORDS = {
    "STATIC", "SHARED", "MODULE", "OBJECT", "INTERFACE", "IMPORTED", "GLOBAL",
    "ALIAS", "EXCLUDE_FROM_ALL", "WIN32", "MACOSX_BUNDLE", "PRIVATE", "PUBLIC",
    "INTERFACE", "SYSTEM", "BEFORE", "LINK_PRIVATE", "LINK_PUBLIC", "debug",
    "optimized", "general", "CMAKE_FLAGS",
}
OCCT_PREFIXES = (
    "TopoDS", "TopTools", "TopExp", "BRep", "Bnd_", "gp_", "Standard_", "Poly_",
    "Geom", "GeomAbs", "gce_", "AIS_", "V3d_", "Aspect_", "Prs3d_", "OpenGl_",
    "NCollection_", "TColStd_", "TCollection_", "Precision", "OCCT",
)
EXPECTED_PREVIEW_SWIFT = {
    "apps/ipad/Rad3D/App/Rad3DApp.swift",
    "apps/ipad/Rad3D/DesignSystem/SketchStyle.swift",
}
EXPECTED_TARGETS = {
    "rad3d_interaction", "rad3d_core", "rad3d_android", "rad3d_example_plugin",
    "rad3d_viewer", "rad3d_replay", "rad3d_selection_test", "rad3d_motion_test",
    "rad3d_edit_test", "rad3d_recognition_test", "rad3d_slot_test", "rad3d_solid_test",
    "rad3d_interaction_bench", "rad3d_verify", "rad3d_step_import_test",
    "rad3d_topology_readback_test", "rad3d_dependencies_test", "rad3d_transactions_test",
    "rad3d_beta_geometry_test", "rad3d_beta_storage_test", "rad3d_beta_sketch_test",
    "rad3d_beta_c_api_test", "rad3d_beta_delivery_test",
}
BETA_SUITES = ("beta_geometry", "beta_storage", "beta_sketch", "beta_c_api", "beta_delivery")
TEST_TARGETS = {
    "rad3d_replay", "rad3d_selection_test", "rad3d_motion_test", "rad3d_edit_test",
    "rad3d_recognition_test", "rad3d_slot_test", "rad3d_solid_test",
    "rad3d_interaction_bench", "rad3d_verify", "rad3d_step_import_test",
    "rad3d_topology_readback_test", "rad3d_dependencies_test", "rad3d_transactions_test",
    *(f"rad3d_{suite}_test" for suite in BETA_SUITES),
}
PRODUCT_TARGETS = {
    "rad3d_interaction", "rad3d_core", "rad3d_android", "rad3d_example_plugin",
    "rad3d_viewer", "Rad3D",
}
KNOWN_DEPENDENCY_EXCEPTIONS = [
    {
        "source": "core/src/api/c_api.cpp",
        "target": "core/src/execution/transaction.hpp",
        "reason": "旧 ABI 仅在独立会话复用已验收拉伸命令",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3/P4",
        "review": "P4 会话接入时复核",
    },
    {
        "source": "core/src/execution/plan.cpp",
        "target": "core/src/document/references.hpp",
        "reason": "只读 P2 引用快照与唯一解析，不公开拓扑索引",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3",
        "review": "P3.7 适配复核",
    },
    {
        "source": "core/src/api/c_api.cpp",
        "target": "core/src/geometry/occt_display.hpp",
        "reason": "导出与拓扑展示的 B-rep 形状/平面转换",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P2/P3",
        "review": "P2/P3 评估，E7 复核",
    },
    {
        "source": "core/src/api/c_api.cpp",
        "target": "core/src/geometry/spline_curve.hpp",
        "reason": "样条轮廓读取与采样",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3/P4",
        "review": "P3/P4 评估，E7 复核",
    },
    {
        "source": "core/src/api/c_api.cpp",
        "target": "core/src/sketch/edit_tools.hpp",
        "reason": "草图编辑命令、阵列同步、extendLine/unlink",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3/P4",
        "review": "P3/P4 评估，E7 复核",
    },
    {
        "source": "core/src/api/c_api.cpp",
        "target": "core/src/sketch/pattern_json.hpp",
        "reason": "阵列记录 JSON 读写",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P2",
        "review": "P2 评估，E7 复核",
    },
    {
        "source": "core/src/document/document.cpp",
        "target": "core/src/sketch/edit_tools.hpp",
        "reason": "sameProfileGeometry 比较轮廓几何",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P2/P4",
        "review": "P2/P4 评估，E7 复核",
    },
    {
        "source": "core/src/storage/files.cpp",
        "target": "core/src/sketch/pattern_json.hpp",
        "reason": "工程载入/保存阵列记录 JSON",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P2",
        "review": "P2 评估，E7 复核",
    },
    {
        "source": "core/src/storage/files.cpp",
        "target": "core/src/sketch/edit_tools.hpp",
        "reason": "载入后 syncPatterns 同步阵列来源",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P2",
        "review": "P2 评估，E7 复核",
    },
    {
        "source": "core/src/sketch/edit_tools.cpp",
        "target": "core/src/geometry/occt_display.hpp",
        "reason": "OcctDisplay::outline 偏移边/轮廓构造",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3",
        "review": "P3 评估，E7 复核",
    },
    {
        "source": "core/src/sketch/constraints.cpp",
        "target": "core/src/interaction/sketch_geometry.hpp",
        "reason": "弧/轮廓几何与数值换算 helper",
        "owner": "内核维护者",
        "configs": "host,ipad,android",
        "ptask": "P3/P4",
        "review": "P3/P4 评估，E7 复核",
    },
    {
        "source": "apps/windows/viewport.cpp",
        "target": "core/src/geometry/occt_display.hpp",
        "reason": "历史 Windows 查看器形状/网格/轮廓显示",
        "owner": "工程维护者",
        "configs": "windows",
        "ptask": "P5 前保留",
        "review": "E6/E7 边界复核",
    },
]
LEGACY_TEXT_EXCEPTIONS = [
    {
        "source": "core/include/rad3d/i18n.hpp",
        "target": "core/" + "i18n/strings_*.cpp (comment)",
        "reason": "E2 公开头内容冻结，保留原注释文字",
        "owner": "内核维护者",
        "configs": "all",
        "ptask": "E7",
        "review": "E7 复核",
    },
]


def strip_comments(text: str) -> str:
    out = []
    quote = False
    escaped = False
    i = 0
    while i < len(text):
        ch = text[i]
        if quote:
            out.append(ch)
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                quote = False
            i += 1
        else:
            if ch == '"':
                quote = True
                out.append(ch)
                i += 1
            elif ch == "#":
                while i < len(text) and text[i] != "\n":
                    i += 1
            else:
                out.append(ch)
                i += 1
    return "".join(out)


def cmake_tokens(args: str) -> list[str]:
    tokens = []
    current = []
    quote = False
    escaped = False
    depth = 0
    for ch in args:
        if quote:
            if escaped:
                current.append(ch)
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                quote = False
            else:
                current.append(ch)
        else:
            if ch == '"':
                quote = True
            elif ch == "(":
                depth += 1
                current.append(ch)
            elif ch == ")":
                depth -= 1
                current.append(ch)
            elif ch.isspace() and depth == 0:
                if current:
                    tokens.append("".join(current))
                    current = []
            else:
                current.append(ch)
    if current:
        tokens.append("".join(current))
    return tokens


def extract_cmake_commands(text: str):
    i = 0
    n = len(text)
    ident = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
    while i < n:
        m = ident.match(text, i)
        if not m:
            i += 1
            continue
        name = m.group(0)
        j = m.end()
        while j < n and text[j] in " \t\r\n":
            j += 1
        if j >= n or text[j] != "(":
            i = m.end()
            continue
        start = i
        depth = 1
        k = j + 1
        quote = False
        escaped = False
        while k < n and depth:
            ch = text[k]
            if quote:
                if escaped:
                    escaped = False
                elif ch == "\\":
                    escaped = True
                elif ch == '"':
                    quote = False
            else:
                if ch == '"':
                    quote = True
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
            k += 1
        yield name, text[j + 1 : k - 1], start, k
        i = k


def expand_foreach(text: str) -> str:
    pattern = re.compile(
        r"\bforeach\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s+IN\s+ITEMS\s+([^)]*)\)",
        re.IGNORECASE,
    )
    while True:
        match = pattern.search(text)
        if not match:
            return text
        depth = 1
        pos = match.end()
        token_re = re.compile(r"\b(foreach|endforeach)\s*\(", re.IGNORECASE)
        while True:
            end_match = token_re.search(text, pos)
            if not end_match:
                raise ValueError("unmatched foreach() in CMake input")
            if end_match.group(1).lower() == "foreach":
                depth += 1
            else:
                depth -= 1
                if depth == 0:
                    end_start = end_match.start()
                    close = text.find(")", end_match.end())
                    end_end = close + 1
                    break
            pos = end_match.end()
        variable = match.group(1)
        items = cmake_tokens(match.group(2))
        body = text[match.end() : end_start]
        expanded = "".join(body.replace("${" + variable + "}", item) for item in items)
        text = text[: match.start()] + expanded + text[end_end:]


VAR_RE = re.compile(r"\$\{([A-Za-z0-9_]+)\}")


def expand_variables(text: str, variables: dict[str, list[str]]) -> str:
    for _ in range(16):
        def repl(match):
            value = variables.get(match.group(1))
            if value is None:
                return match.group(0)
            return " ".join(value)

        updated = VAR_RE.sub(repl, text)
        if updated == text:
            return text
        text = updated
    return text


def looks_like_source(token: str) -> bool:
    if not token or token.startswith("$") or "$<" in token or token.startswith("-"):
        return False
    if token.upper() in CMAKE_KEYWORDS:
        return False
    base = token.rsplit("/", 1)[-1]
    if "." not in base:
        return False
    extension = "." + base.rsplit(".", 1)[-1].lower()
    return extension in SOURCE_EXTENSIONS


def looks_like_occt(name: str) -> bool:
    base = name.rsplit("/", 1)[-1]
    return base.endswith(".hxx") or base.startswith(OCCT_PREFIXES)


class Target:
    def __init__(self, name: str):
        self.name = name
        self.sources: list[tuple[str, str, int]] = []
        self.links: list[tuple[str, str, int]] = []
        self.includes: list[dict] = []


class StructureChecker:
    def __init__(self, root: Path):
        self.root = root.resolve()
        self.errors: list[str] = []
        self.dir_cache: dict[str, dict[str, str]] = {}
        self.targets: dict[str, Target] = {}
        self.aliases: dict[str, str] = {}
        self.ipad_formal_swift: list[tuple[str, str, int]] = []
        self.ipad_preview_swift: list[tuple[str, str, int]] = []
        self.ipad_links: list[tuple[str, str, int, str]] = []
        self.target_source_files: dict[str, list[str]] = {}
        self.test_file_target: dict[str, str] = {}
        self.interaction_sources: set[str] = set()
        self.detected_private_includes: set[tuple[str, str]] = set()
        self.detected_test_private_includes: set[tuple[str, str]] = set()

    def fail(self, check: str, message: str):
        self.errors.append(f"{check}: {message}")

    def read(self, rel: str) -> str:
        return (self.root / rel).read_text(encoding="utf-8")

    def entries(self, directory: Path) -> dict[str, str]:
        key = str(directory)
        if key not in self.dir_cache:
            try:
                self.dir_cache[key] = {
                    entry.name: entry.path for entry in os.scandir(directory)
                }
            except OSError:
                self.dir_cache[key] = {}
        return self.dir_cache[key]

    def exact_path(self, rel: str) -> Path | None:
        rel = rel.replace("\\", "/")
        if rel in ("", "."):
            return self.root
        if rel.startswith("/"):
            return None
        current = self.root
        for part in rel.split("/"):
            if part in ("", "."):
                continue
            if part == "..":
                return None
            entries = self.entries(current)
            if part not in entries:
                return None
            current = Path(entries[part])
        return current

    def exact_file(self, rel: str) -> bool:
        path = self.exact_path(rel)
        return path is not None and path.is_file()

    def normalize_inside(self, base_rel: str, token: str) -> str | None:
        token = token.strip().strip('"')
        if not token or token.startswith("$") or "$<" in token:
            return None
        if token.startswith("/") or re.match(r"^[A-Za-z]:[\\/]", token):
            try:
                path = Path(token)
                if not path.is_absolute():
                    return None
                return path.resolve().relative_to(self.root).as_posix()
            except (OSError, ValueError):
                return None
        joined = os.path.normpath(os.path.join(base_rel, token)).replace(os.sep, "/")
        if joined in (".", ""):
            return ""
        if joined == ".." or joined.startswith("../") or joined.startswith("/"):
            return None
        return joined

    def block_for_condition(self, text: str, condition: str) -> str | None:
        commands = list(extract_cmake_commands(text))
        for index, (name, args, start, end) in enumerate(commands):
            if name.lower() != "if" or args.strip() != condition:
                continue
            depth = 1
            for later_name, _, _, later_end in commands[index + 1 :]:
                if later_name.lower() == "if":
                    depth += 1
                elif later_name.lower() == "endif":
                    depth -= 1
                    if depth == 0:
                        return text[start:later_end]
            return None
        return None

    def parse_cmake_targets(self):
        variables: dict[str, list[str]] = {}

        def get_target(name: str) -> Target:
            if name not in self.targets:
                self.targets[name] = Target(name)
            return self.targets[name]

        def process_file(rel: str, base: str):
            try:
                raw = self.read(rel)
            except OSError as exc:
                self.fail("cmake-sources", f"{rel}: cannot read: {exc}")
                return
            text = expand_foreach(strip_comments(raw))
            for name, args, start, end in extract_cmake_commands(text):
                line = text.count("\n", 0, start) + 1
                lname = name.lower()
                if lname == "set":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if toks:
                        variables[toks[0]] = toks[1:]
                elif lname in ("add_library", "add_executable"):
                    toks = cmake_tokens(expand_variables(args, variables))
                    if not toks:
                        continue
                    target_name = toks[0]
                    rest = toks[1:]
                    if lname == "add_library" and rest and rest[0].upper() == "ALIAS":
                        if len(rest) >= 2:
                            self.aliases[target_name] = rest[1]
                        continue
                    target = get_target(target_name)
                    for token in rest:
                        if not looks_like_source(token):
                            continue
                        norm = self.normalize_inside(base, token)
                        if norm is None:
                            continue
                        target.sources.append((norm, rel, line))
                elif lname == "target_sources":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if not toks:
                        continue
                    target = get_target(toks[0])
                    for token in toks[1:]:
                        if token.upper() in CMAKE_KEYWORDS:
                            continue
                        if not looks_like_source(token):
                            continue
                        norm = self.normalize_inside(base, token)
                        if norm is None:
                            continue
                        target.sources.append((norm, rel, line))
                elif lname == "target_link_libraries":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if not toks:
                        continue
                    target = get_target(toks[0])
                    for token in toks[1:]:
                        if token.upper() in CMAKE_KEYWORDS:
                            continue
                        if token.startswith("$") or "$<" in token:
                            continue
                        target.links.append((token, rel, line))
                elif lname == "target_include_directories":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if not toks:
                        continue
                    target = get_target(toks[0])
                    scope = None
                    system = False
                    for token in toks[1:]:
                        upper = token.upper()
                        if upper == "SYSTEM":
                            system = True
                            continue
                        if upper == "BEFORE":
                            continue
                        if upper in ("PRIVATE", "PUBLIC", "INTERFACE"):
                            scope = upper
                            continue
                        norm = self.normalize_inside(base, token)
                        if norm is None:
                            continue
                        target.includes.append({
                            "dir": norm,
                            "scope": scope or "PUBLIC",
                            "system": system,
                            "file": rel,
                            "line": line,
                        })
                elif lname == "include_directories":
                    toks = cmake_tokens(expand_variables(args, variables))
                    for token in toks:
                        norm = self.normalize_inside(base, token)
                        if norm and (norm == "core/src" or norm.startswith("core/src/")):
                            self.fail(
                                "private-headers",
                                f"{rel}:{line}: global include_directories exposes {norm}",
                            )
                elif lname == "include":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if toks:
                        for token in toks:
                            if "/" not in token and not token.endswith(".cmake"):
                                continue
                            norm = self.normalize_inside(base, token)
                            if norm and not self.exact_file(norm):
                                self.fail("cmake-sources", f"{rel}:{line}: missing include file {token}")
                elif lname == "add_subdirectory":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if toks:
                        norm = self.normalize_inside(base, toks[0])
                        if norm is None or self.exact_path(norm) is None:
                            self.fail("cmake-sources", f"{rel}:{line}: missing subdirectory {toks[0]}")
                elif lname == "configure_file":
                    toks = cmake_tokens(expand_variables(args, variables))
                    if toks:
                        norm = self.normalize_inside(base, toks[0])
                        if norm is not None and not self.exact_file(norm):
                            self.fail("cmake-sources", f"{rel}:{line}: missing configure_file input {toks[0]}")

        for rel in (
            "CMakeLists.txt",
            "cmake/Dependencies.cmake",
            "cmake/Core.cmake",
            "cmake/Platforms.cmake",
            "cmake/Tests.cmake",
        ):
            process_file(rel, "")

        self.check_target_sources()
        self.check_swift_targets()
        self.parse_links_and_includes_for_ipad()
        self.check_cmake_conditions()

    def check_target_sources(self):
        for name in sorted(EXPECTED_TARGETS):
            if name not in self.targets:
                self.fail("cmake-sources", f"missing expected target {name}")
        for name, target in sorted(self.targets.items()):
            seen: dict[str, str] = {}
            files: list[str] = []
            for rel, source_file, line in target.sources:
                path = self.exact_path(rel)
                if path is None or not (path.is_file() or path.is_dir()):
                    self.fail(
                        "cmake-sources",
                        f"{source_file}:{line}: missing source path {rel} (target {name})",
                    )
                elif rel in seen:
                    self.fail(
                        "cmake-sources",
                        f"{source_file}:{line}: duplicate source {rel} in target {name} "
                        f"(first at {seen[rel]})",
                    )
                else:
                    seen[rel] = f"{source_file}:{line}"
                files.append(rel)
            self.target_source_files[name] = files
            # Source domain boundaries (no reverse app/test dependencies).
            for rel in files:
                if name == "rad3d_interaction":
                    if not rel.startswith("core/src/interaction/"):
                        self.fail("reverse-dependencies", f"target rad3d_interaction has source outside core/src/interaction: {rel}")
                elif name == "rad3d_core":
                    if not rel.startswith("core/src/") or rel.startswith("core/src/interaction/"):
                        self.fail("reverse-dependencies", f"target rad3d_core has invalid source: {rel}")
                elif name in TEST_TARGETS:
                    if not (rel.startswith("tests/core/") or rel.startswith("tests/interaction/")):
                        self.fail("reverse-dependencies", f"test target {name} has source outside tests: {rel}")
                elif name == "rad3d_android":
                    if rel != "apps/android/app/src/main/cpp/rad3d_jni.cpp":
                        self.fail("reverse-dependencies", f"rad3d_android has unexpected source: {rel}")
                elif name == "rad3d_example_plugin":
                    if rel != "plugins/example/example_plugin.cpp":
                        self.fail("reverse-dependencies", f"rad3d_example_plugin has unexpected source: {rel}")
                elif name == "rad3d_viewer":
                    if not rel.startswith("apps/windows/"):
                        self.fail("reverse-dependencies", f"rad3d_viewer has source outside apps/windows: {rel}")
        # One source per target across all targets (no duplicate build inputs).
        occurrences: dict[str, list[str]] = defaultdict(list)
        for name, target in self.targets.items():
            if name in ("Rad3D_formal", "Rad3D_preview"):
                continue
            for rel, _, _ in target.sources:
                occurrences[rel].append(name)
        for rel, names in sorted(occurrences.items()):
            if len(names) > 1:
                self.fail(
                    "cmake-sources",
                    f"duplicate source {rel} across targets {', '.join(sorted(names))}",
                )

        # All core implementation cpp files must be registered exactly once.
        actual_interaction = {
            p.relative_to(self.root).as_posix()
            for p in (self.root / "core/src/interaction").rglob("*.cpp")
        }
        actual_core = {
            p.relative_to(self.root).as_posix()
            for p in (self.root / "core/src").rglob("*.cpp")
        } - actual_interaction
        self.interaction_sources = actual_interaction
        recorded_interaction = set(self.target_source_files.get("rad3d_interaction", []))
        recorded_core = set(self.target_source_files.get("rad3d_core", []))
        for rel in sorted(actual_interaction - recorded_interaction):
            self.fail("cmake-sources", f"missing core interaction source from rad3d_interaction: {rel}")
        for rel in sorted(recorded_interaction - actual_interaction):
            self.fail("cmake-sources", f"unexpected rad3d_interaction source: {rel}")
        for rel in sorted(actual_core - recorded_core):
            self.fail("cmake-sources", f"missing core source from rad3d_core: {rel}")
        for rel in sorted(recorded_core - actual_core):
            self.fail("cmake-sources", f"unexpected rad3d_core source: {rel}")

        # All test cpp files must be registered and all beta suites expanded.
        actual_tests = {
            p.relative_to(self.root).as_posix()
            for base in ("tests/core", "tests/interaction")
            for p in (self.root / base).rglob("*.cpp")
        }
        recorded_tests = set()
        for name in TEST_TARGETS:
            for rel in self.target_source_files.get(name, []):
                if rel.endswith(".cpp"):
                    recorded_tests.add(rel)
                    self.test_file_target[rel] = name
        for rel in sorted(actual_tests - recorded_tests):
            self.fail("cmake-sources", f"orphan test source not registered in cmake/Tests.cmake: {rel}")
        for rel in sorted(recorded_tests - actual_tests):
            self.fail("cmake-sources", f"missing test source: {rel}")
        for suite in BETA_SUITES:
            target_name = f"rad3d_{suite}_test"
            expected = f"tests/core/{suite}.cpp"
            sources = self.target_source_files.get(target_name, [])
            if target_name not in self.targets:
                self.fail("dynamic-beta-paths", f"missing target {target_name} for {expected}")
            elif sources != [expected]:
                self.fail(
                    "dynamic-beta-paths",
                    f"target {target_name} must use exactly {expected}, got {sources}",
                )
            if not self.exact_file(expected):
                self.fail("dynamic-beta-paths", f"missing beta suite source {expected}")

        # Application source inventories.
        for target_name, directory, suffix in (
            ("rad3d_android", "apps/android/app/src/main/cpp", ".cpp"),
            ("rad3d_example_plugin", "plugins/example", ".cpp"),
            ("rad3d_viewer", "apps/windows", ".cpp"),
        ):
            actual = {
                p.relative_to(self.root).as_posix()
                for p in (self.root / directory).rglob("*" + suffix)
            }
            recorded = set(self.target_source_files.get(target_name, []))
            for rel in sorted(actual - recorded):
                self.fail("cmake-sources", f"missing {target_name} source: {rel}")
            for rel in sorted(recorded - actual):
                self.fail("cmake-sources", f"unexpected {target_name} source: {rel}")

        # Boundary-specific conditional source ownership.
        core_text = strip_comments(self.read("cmake/Core.cmake"))
        not_android = self.block_for_condition(core_text, "NOT ANDROID")
        if not not_android or "RAD3D_EXECUTION_SOURCES" not in not_android:
            self.fail("platform-conditions", "cmake/Core.cmake must add RAD3D_EXECUTION_SOURCES only under if(NOT ANDROID)")
        win32 = self.block_for_condition(core_text, "WIN32")
        if not win32 or "RAD3D_PLUGIN_SOURCES" not in win32:
            self.fail("platform-conditions", "cmake/Core.cmake must add RAD3D_PLUGIN_SOURCES only under if(WIN32)")

    def swift_actual(self) -> set[str]:
        return {
            p.relative_to(self.root).as_posix()
            for p in (self.root / "apps/ipad").rglob("*.swift")
        }

    def check_swift_targets(self):
        base_dir = "apps/ipad"
        rel = "apps/ipad/CMakeLists.txt"
        raw = self.read(rel)
        text = strip_comments(raw)
        commands = list(extract_cmake_commands(text))
        ranges = []
        stack = []
        for index, (name, args, start, end) in enumerate(commands):
            lname = name.lower()
            if lname == "if":
                stack.append({"cond": args.strip(), "start": start, "else": None, "endif": None})
            elif lname == "else" and stack:
                stack[-1]["else"] = start
            elif lname == "endif" and stack:
                item = stack.pop()
                item["endif"] = end
                if item["cond"] == "RAD3D_UI_PREVIEW":
                    ranges.append(item)
        if not ranges:
            self.fail("swift-targets", f"{rel}: missing if(RAD3D_UI_PREVIEW) branch")
            return
        preview_range = ranges[0]
        variables: dict[str, list[str]] = {}
        base_sources: list[tuple[str, str, int]] = []
        preview_only: list[tuple[str, str, int]] = []
        formal_only: list[tuple[str, str, int]] = []
        links_formal: list[tuple[str, str, int]] = []
        links_preview: list[tuple[str, str, int]] = []
        base_links: list[tuple[str, str, int]] = []

        def classify(position: int) -> str:
            if preview_range["start"] < position < preview_range["else"]:
                return "preview"
            if preview_range["else"] < position < preview_range["endif"]:
                return "formal"
            return "base"

        for name, args, start, end in commands:
            line = text.count("\n", 0, start) + 1
            lname = name.lower()
            if lname == "set":
                toks = cmake_tokens(expand_variables(args, variables))
                if toks:
                    variables[toks[0]] = toks[1:]
            elif lname in ("add_executable", "target_sources"):
                toks = cmake_tokens(expand_variables(args, variables))
                if not toks:
                    continue
                if lname == "add_executable":
                    if toks[0] != "Rad3D":
                        self.fail("swift-targets", f"{rel}:{line}: unexpected add_executable target {toks[0]}")
                    tokens = toks[1:]
                else:
                    if toks[0] != "Rad3D":
                        continue
                    tokens = toks[1:]
                branch = classify(start)
                for token in tokens:
                    if token.upper() in CMAKE_KEYWORDS or not looks_like_source(token):
                        continue
                    norm = self.normalize_inside(base_dir, token)
                    if norm is None:
                        continue
                    if not (self.exact_path(norm) and self.exact_path(norm).is_file()):
                        self.fail("swift-targets", f"{rel}:{line}: missing Swift/resource path {norm}")
                    if norm.endswith(".swift"):
                        record = (norm, rel, line)
                        if branch == "preview":
                            preview_only.append(record)
                        elif branch == "formal":
                            formal_only.append(record)
                        else:
                            base_sources.append(record)
            elif lname == "target_link_libraries":
                toks = cmake_tokens(expand_variables(args, variables))
                if not toks or toks[0] != "Rad3D":
                    continue
                libs = [t for t in toks[1:] if t.upper() not in CMAKE_KEYWORDS and not t.startswith("$")]
                branch = classify(start)
                for lib in libs:
                    item = (lib, rel, line)
                    if branch == "preview":
                        links_preview.append(item)
                    elif branch == "formal":
                        links_formal.append(item)
                    else:
                        base_links.append(item)

        formal = base_sources + formal_only
        preview = base_sources + preview_only
        self.ipad_formal_swift = formal
        self.ipad_preview_swift = preview
        self.ipad_links = [
            (*item, "formal") for item in (base_links + links_formal)
        ] + [(*item, "preview") for item in links_preview]
        formal_names = [item[0] for item in formal]
        preview_names = [item[0] for item in preview]
        for label, items, paths in (("formal", formal, formal_names), ("preview", preview, preview_names)):
            seen = set()
            for (path, src, line) in items:
                if path in seen:
                    self.fail("swift-targets", f"{src}:{line}: duplicate Swift source {path} in Rad3D {label}")
                seen.add(path)
        actual = self.swift_actual()
        for path in sorted(actual - set(formal_names)):
            self.fail("swift-targets", f"actual Swift file missing from formal Rad3D target: {path}")
        for path in sorted(set(formal_names) - actual):
            self.fail("swift-targets", f"formal Rad3D target lists missing Swift file: {path}")
        if set(preview_names) != EXPECTED_PREVIEW_SWIFT or len(preview_names) != len(EXPECTED_PREVIEW_SWIFT):
            missing = sorted(EXPECTED_PREVIEW_SWIFT - set(preview_names))
            extra = sorted(set(preview_names) - EXPECTED_PREVIEW_SWIFT)
            self.fail(
                "swift-targets",
                f"Rad3D preview target sources must be exactly {sorted(EXPECTED_PREVIEW_SWIFT)}; "
                f"missing={missing} extra={extra}",
            )
        if links_preview:
            self.fail("swift-targets", f"Rad3D preview branch must not link libraries: {links_preview}")
        if sorted(lib for lib, _, _ in base_links + links_formal) != ["Rad3D::Core", "rad3d_interaction"]:
            self.fail("swift-targets", "Rad3D formal target must link exactly Rad3D::Core and rad3d_interaction")
        for path, src, line in preview:
            if path.endswith((".mm", ".m", ".cpp")) or "Bridge" in path:
                self.fail("swift-targets", f"{src}:{line}: preview target contains forbidden source {path}")

    def parse_links_and_includes_for_ipad(self):
        # The pseudo targets keep Swift/ownership checks separate while the
        # target graph uses the formal Rad3D link edges.
        target = self.targets.setdefault("Rad3D", Target("Rad3D"))
        target.links.extend((lib, src, line) for lib, src, line, branch in self.ipad_links if branch == "formal")

    def check_cmake_conditions(self):
        root_text = strip_comments(self.read("CMakeLists.txt"))
        for include_name in (
            "cmake/Dependencies.cmake",
            "cmake/Core.cmake",
            "cmake/Platforms.cmake",
            "cmake/Tests.cmake",
        ):
            if re.search(r"include\s*\(\s*" + re.escape(include_name) + r"\s*\)", root_text) is None:
                self.fail("cmake-conditions", f"CMakeLists.txt does not include {include_name}")
        interaction_call = root_text.find("rad3d_add_interaction()")
        interaction_only = root_text.find("if(RAD3D_INTERACTION_ONLY)")
        preview = root_text.find("if(RAD3D_UI_PREVIEW)")
        core_deps = root_text.find("rad3d_find_core_dependencies()")
        if min(interaction_call, interaction_only, preview, core_deps) < 0:
            self.fail("independent-interaction", "root CMake lost an expected ordering marker")
        elif not (interaction_call < interaction_only < core_deps and preview < core_deps):
            self.fail(
                "independent-interaction",
                "root CMake must build interaction and handle interaction-only/iOS-preview returns before core dependencies",
            )
        # Verify each early return actually precedes rad3d_find_core_dependencies().
        for marker, label in (
            ("if(RAD3D_INTERACTION_ONLY)", "interaction-only"),
            ("if(RAD3D_UI_PREVIEW)", "iOS preview"),
        ):
            idx = root_text.find(marker)
            if idx >= 0:
                tail = root_text[idx:]
                end = tail.find("endif()")
                if end < 0 or "return()" not in tail[:end]:
                    self.fail("cmake-conditions", f"CMakeLists.txt {label} branch must return()")

        windows_block = self.block_for_condition(root_text, "WIN32 AND NOT CMAKE_CROSSCOMPILING")
        if not windows_block:
            self.fail("platform-conditions", "CMakeLists.txt missing WIN32 AND NOT CMAKE_CROSSCOMPILING root block")
        else:
            if "enable_language(RC)" not in windows_block:
                self.fail("platform-conditions", "enable_language(RC) must stay at root under WIN32 AND NOT CMAKE_CROSSCOMPILING")
            if "rad3d_add_windows_targets()" not in windows_block:
                self.fail("platform-conditions", "rad3d_add_windows_targets() must be called from the root WIN32 block")
            if root_text.count("enable_language(RC)") != 1:
                self.fail("platform-conditions", "enable_language(RC) must occur exactly once")
        if "enable_language(RC)" in strip_comments(self.read("cmake/Platforms.cmake")):
            self.fail("platform-conditions", "enable_language(RC) must not be inside cmake/Platforms.cmake")
        platforms_text = strip_comments(self.read("cmake/Platforms.cmake"))
        win_platform = self.block_for_condition(platforms_text, "WIN32 AND NOT CMAKE_CROSSCOMPILING")
        if not win_platform or "rad3d_example_plugin" not in win_platform:
            self.fail("platform-conditions", "Windows example plugin must stay under its WIN32 condition")
        if platforms_text.count("add_library(rad3d_example_plugin") != 1:
            self.fail("platform-conditions", "rad3d_example_plugin must be declared exactly once")
        if "add_subdirectory(apps/ipad)" not in platforms_text:
            self.fail("platform-conditions", "iOS app subdirectory registration missing from Platforms.cmake")
        deps_text = strip_comments(self.read("cmake/Dependencies.cmake"))
        if "find_package(OpenCASCADE 8.0.2 EXACT CONFIG REQUIRED)" not in deps_text:
            self.fail("dependencies", "OCCT exact version constraint missing from Dependencies.cmake")
        if "function(rad3d_find_core_dependencies)" not in deps_text:
            self.fail("dependencies", "core dependency discovery must remain in a staged function")
        for rel in ("CMakeLists.txt", "cmake/Core.cmake", "cmake/Platforms.cmake", "cmake/Tests.cmake", "apps/ipad/CMakeLists.txt"):
            if re.search(r"find_package\s*\(\s*OpenCASCADE", strip_comments(self.read(rel)), re.I):
                self.fail("dependencies", f"{rel}: OpenCASCADE discovery must remain in Dependencies.cmake only")
        if root_text.count("rad3d_find_core_dependencies()") != 1:
            self.fail("dependencies", "rad3d_find_core_dependencies() must be called exactly once")

    def check_private_headers_and_includes(self):
        public_headers = sorted(
            p.relative_to(self.root).as_posix()
            for p in (self.root / "core/include/rad3d").glob("*")
            if p.is_file()
        )
        private_headers = sorted(
            p.relative_to(self.root).as_posix()
            for p in (self.root / "core/src").rglob("*")
            if p.is_file() and p.suffix in (".h", ".hpp")
        )
        if len(public_headers) != 23:
            self.fail("private-headers", f"expected 23 public headers, found {len(public_headers)}")
        expected_private = {
            "core/src/document/references.hpp",
            "core/src/execution/plan.hpp",
            "core/src/execution/transaction.hpp",
            "core/src/geometry/ellipse.hpp",
            "core/src/geometry/evolution.hpp",
            "core/src/geometry/occt_display.hpp",
            "core/src/geometry/spline_curve.hpp",
            "core/src/interaction/sketch_geometry.hpp",
            "core/src/sketch/edit_tools.hpp",
            "core/src/sketch/pattern_json.hpp",
            "core/src/storage/archive.hpp",
            "core/src/storage/publication.hpp",
        }
        if difference := expected_private.symmetric_difference(private_headers):
            self.fail("private-headers", f"private header inventory mismatch: {sorted(difference)}")

        # Include directories must never expose core/src publicly.
        for target in self.targets.values():
            for record in target.includes:
                directory = record["dir"]
                if directory == "core/src" or directory.startswith("core/src/"):
                    if record["scope"] != "PRIVATE":
                        self.fail(
                            "private-headers",
                            f"{record['file']}:{record['line']}: {target.name} exposes {directory} as {record['scope']}",
                        )
            if target.name in ("rad3d_core", "rad3d_interaction"):
                public_dirs = {
                    record["dir"]
                    for record in target.includes
                    if record["scope"] in ("PUBLIC", "INTERFACE")
                }
                if public_dirs != {"core/include"}:
                    self.fail(
                        "private-headers",
                        f"{target.name} public include dirs must be exactly core/include, got {sorted(public_dirs)}",
                    )
        for rel in ("CMakeLists.txt", "cmake/Core.cmake", "cmake/Platforms.cmake", "cmake/Tests.cmake", "apps/ipad/CMakeLists.txt"):
            if re.search(r"(?m)^\s*include_directories\s*\(", strip_comments(self.read(rel))):
                self.fail(
                    "private-headers",
                    f"{rel}: global include_directories() is not allowed for private core paths",
                )

        # Resolve include directives in all boundary-relevant sources.
        files: list[tuple[str, str]] = []
        for rel in public_headers:
            files.append((rel, "public"))
        for rel in private_headers:
            files.append((rel, "core"))
        for p in sorted((self.root / "core/src").rglob("*.cpp")):
            files.append((p.relative_to(self.root).as_posix(), "core"))
        for base in ("tests/core", "tests/interaction"):
            for p in sorted((self.root / base).rglob("*.cpp")):
                files.append((p.relative_to(self.root).as_posix(), "test"))
        for rel in ("apps/ipad/Bridge/Rad3DCoreBridge.h", "apps/ipad/Bridge/Rad3DCoreBridge.mm"):
            files.append((rel, "ipad_bridge"))
        for p in sorted((self.root / "apps/android/app/src/main/cpp").rglob("*.cpp")):
            files.append((p.relative_to(self.root).as_posix(), "android_jni"))
        for p in sorted((self.root / "apps/windows").glob("*")):
            if p.suffix in (".cpp", ".hpp", ".h"):
                files.append((p.relative_to(self.root).as_posix(), "windows_app"))
        files.append(("plugins/example/example_plugin.cpp", "plugin_example"))

        allowed = {(e["source"], e["target"]): e for e in KNOWN_DEPENDENCY_EXCEPTIONS}
        includes_re = re.compile(r"^\s*#\s*(?:include|import)\s*([<\"])([^>\"]+)[>\"]", re.M)
        for rel, zone in files:
            path = self.exact_path(rel)
            if path is None or not path.is_file():
                # Missing core/test source files are already reported by source checks.
                if zone in ("public", "core", "ipad_bridge", "android_jni", "plugin_example"):
                    self.fail("private-headers", f"missing source file for include scan: {rel}")
                continue
            text = path.read_text(encoding="utf-8")
            file_dir = Path(rel).parent.as_posix()
            target_name = self.test_file_target.get(rel) if zone == "test" else (
                "rad3d_viewer" if zone == "windows_app" else None
            )
            target_dirs: list[dict] = []
            if target_name and target_name in self.targets:
                target_dirs = self.targets[target_name].includes
            search_dirs: list[tuple[str, dict | None]] = [
                (record["dir"], record) for record in target_dirs
            ]
            search_dirs.append(("core/include", None))
            for match in includes_re.finditer(text):
                quote = match.group(1) == '"'
                spec = match.group(2)
                line = text.count("\n", 0, match.start()) + 1
                resolved = None
                via = None
                if quote:
                    candidate = self.normalize_inside(file_dir if file_dir != "." else "", spec)
                    if candidate and self.exact_file(candidate):
                        resolved, via = candidate, "relative"
                if resolved is None:
                    for directory, record in search_dirs:
                        candidate = self.normalize_inside(directory, spec)
                        if candidate and self.exact_file(candidate):
                            resolved, via = candidate, record
                            break
                if resolved is None:
                    if quote:
                        self.fail("include-boundaries", f"{rel}:{line}: unresolved include \"{spec}\"")
                    elif spec.startswith("rad3d/"):
                        self.fail("include-boundaries", f"{rel}:{line}: missing public header <{spec}>")
                    elif "apps/" in spec or "tests/" in spec or "core/src/" in spec:
                        self.fail("reverse-dependencies", f"{rel}:{line}: forbidden repository include <{spec}>")
                    elif zone in ("public", "interaction", "test", "ipad_bridge", "android_jni", "plugin_example") and looks_like_occt(spec):
                        self.fail("private-headers", f"{rel}:{line}: forbidden OCCT include <{spec}> in {zone}")
                    elif rel in self.interaction_sources and looks_like_occt(spec):
                        self.fail("independent-interaction", f"{rel}:{line}: interaction source includes OCCT header {spec}")
                    continue
                if resolved.startswith("core/src/"):
                    if zone == "public":
                        self.fail("private-headers", f"{rel}:{line}: public header includes private header {resolved}")
                    elif zone == "core":
                        caller_domain = rel.split("/")[2]
                        target_domain = resolved.split("/")[2]
                        if caller_domain != target_domain:
                            pair = (rel, resolved)
                            if pair not in allowed:
                                self.fail(
                                    "private-headers",
                                    f"{rel}:{line}: unlisted cross-domain private include {resolved}",
                                )
                            else:
                                self.detected_private_includes.add(pair)
                    elif zone == "test":
                        if via in ("relative", None):
                            self.fail(
                                "private-headers",
                                f"{rel}:{line}: test private include {resolved} must use target PRIVATE include dir",
                            )
                        elif via["scope"] != "PRIVATE":
                            self.fail(
                                "private-headers",
                                f"{rel}:{line}: test private include {resolved} via non-PRIVATE include {via['dir']}",
                            )
                        else:
                            self.detected_test_private_includes.add((rel, resolved))
                    elif zone == "windows_app":
                        pair = (rel, resolved)
                        if rel != "apps/windows/viewport.cpp" or resolved != "core/src/geometry/occt_display.hpp":
                            self.fail("private-headers", f"{rel}:{line}: unlisted app private include {resolved}")
                        elif not isinstance(via, dict) or via["scope"] != "PRIVATE" or via["dir"] != "core/src/geometry":
                            self.fail(
                                "private-headers",
                                f"{rel}:{line}: Windows viewer private include must use PRIVATE core/src/geometry",
                            )
                        elif pair not in allowed:
                            self.fail("private-headers", f"{rel}:{line}: unlisted Windows private dependency {resolved}")
                        else:
                            self.detected_private_includes.add(pair)
                    else:
                        self.fail("private-headers", f"{rel}:{line}: app/client includes private header {resolved}")
                elif resolved.startswith("core/include/"):
                    if zone == "public":
                        pass
                    # Public headers are allowed everywhere; private/public include
                    # search is still checked above.
                elif resolved.startswith("apps/") or resolved.startswith("tests/") or resolved.startswith("plugins/example/"):
                    if zone in ("core", "public"):
                        self.fail("reverse-dependencies", f"{rel}:{line}: reverse include of {resolved}")
                    else:
                        allowed_prefixes = {
                            "test": "tests/",
                            "windows_app": "apps/windows/",
                            "ipad_bridge": "apps/ipad/",
                            "android_jni": "apps/android/",
                            "plugin_example": "plugins/example/",
                        }
                        prefix = allowed_prefixes.get(zone)
                        if prefix and not resolved.startswith(prefix):
                            self.fail(
                                "include-boundaries",
                                f"{rel}:{line}: unexpected repository include {resolved}",
                            )
                        elif not prefix:
                            self.fail(
                                "include-boundaries",
                                f"{rel}:{line}: unexpected repository include {resolved}",
                            )
                if zone == "public" and looks_like_occt(spec):
                    self.fail("private-headers", f"{rel}:{line}: OCCT header {spec} leaked into public header")
                if rel in self.interaction_sources and looks_like_occt(spec):
                    self.fail("independent-interaction", f"{rel}:{line}: interaction source includes OCCT header {spec}")
                if zone in ("test", "ipad_bridge", "android_jni", "plugin_example") and looks_like_occt(spec):
                    self.fail("private-headers", f"{rel}:{line}: forbidden OCCT include {spec} in {zone}")

        # Known exception records must still describe real, current code.
        for pair in sorted(set(allowed) - self.detected_private_includes):
            self.fail(
                "dependency-exceptions",
                f"stale exception (include not detected): {pair[0]} -> {pair[1]}",
            )

    def check_target_graph(self):
        alias = dict(self.aliases)
        nodes = set(self.targets)
        graph: dict[str, set[str]] = {name: set() for name in nodes}
        for name, target in self.targets.items():
            for lib, src, line in target.links:
                resolved = alias.get(lib, lib)
                if resolved in nodes:
                    graph[name].add(resolved)
                    if name in PRODUCT_TARGETS and resolved in TEST_TARGETS:
                        self.fail("reverse-dependencies", f"{src}:{line}: product target {name} links test target {resolved}")
                    if name == "rad3d_interaction":
                        self.fail("independent-interaction", f"{src}:{line}: rad3d_interaction must not link {resolved}")
                    if name == "rad3d_core" and resolved in PRODUCT_TARGETS:
                        self.fail("reverse-dependencies", f"{src}:{line}: rad3d_core must not link product target {resolved}")
                    if name in TEST_TARGETS and resolved not in {"rad3d_core", "rad3d_interaction"}:
                        self.fail("reverse-dependencies", f"{src}:{line}: test target {name} links forbidden target {resolved}")
                else:
                    # Non-target link names must not leak repository apps/tests paths.
                    if any(token in resolved for token in ("apps/", "tests/", "plugins/example")):
                        self.fail("reverse-dependencies", f"{src}:{line}: {name} links unexpected repository path {resolved}")
        if "rad3d_interaction" in self.targets and self.targets["rad3d_interaction"].links:
            self.fail(
                "independent-interaction",
                "rad3d_interaction must remain independently linkable without external/OCCT link libraries",
            )
        # Product targets may only link external libraries or allowed product targets.
        # rad3d_core link libraries must remain the OCCT/zlib set (no target edges).
        if "rad3d_core" in self.targets:
            for lib, src, line in self.targets["rad3d_core"].links:
                resolved = alias.get(lib, lib)
                if resolved in nodes:
                    self.fail("reverse-dependencies", f"{src}:{line}: rad3d_core links repository target {resolved}")
        # Cycle detection.
        visiting: set[str] = set()
        visited: set[str] = set()

        def visit(node: str, trail: list[str]):
            if node in visiting:
                self.fail("target-graph", "link cycle: " + " -> ".join(trail + [node]))
                return
            if node in visited:
                return
            visiting.add(node)
            for nxt in sorted(graph.get(node, ())):
                visit(nxt, trail + [node])
            visiting.remove(node)
            visited.add(node)

        for node in sorted(nodes):
            visit(node, [])
        for required in ("rad3d_core", "rad3d_interaction", "rad3d_android", "Rad3D"):
            if required not in self.targets:
                self.fail("target-graph", f"missing product target {required}")

        # Interaction CMake function must stay source-domain and dependency-free.
        core_text = strip_comments(self.read("cmake/Core.cmake"))
        match = re.search(
            r"function\s*\(\s*rad3d_add_interaction\b.*?endfunction\s*\(\s*\)",
            core_text,
            re.S,
        )
        if not match:
            self.fail("independent-interaction", "cmake/Core.cmake missing rad3d_add_interaction function")
        else:
            body = match.group(0)
            if "OpenCASCADE" in body or "find_package" in body or "target_link_libraries" in body:
                self.fail("independent-interaction", "rad3d_add_interaction must not discover/link OCCT")

    def check_android_website(self):
        gradle = self.read("apps/android/app/build.gradle")
        checks = [
            ("root CMake wiring", "path file('../../../CMakeLists.txt')"),
            ("namespace", "namespace 'org.rad3d.android'"),
            ("applicationId", "applicationId 'org.rad3d.android'"),
            ("arm64 ABI", "abiFilters 'arm64-v8a'"),
        ]
        for label, needle in checks:
            if needle not in gradle:
                self.fail("android-boundary", f"apps/android/app/build.gradle missing {label}: {needle}")
        for rel in (
            "apps/android/app/src/main/java/org/rad3d/android/MainActivity.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchView.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchSession.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchInput.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchProjection.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchRenderer.java",
            "apps/android/app/src/main/java/org/rad3d/android/SketchProbe.java",
            "apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java",
            "apps/android/app/src/main/java/org/rad3d/android/SelfTest.java",
        ):
            if not self.exact_file(rel) or "package org.rad3d.android;" not in self.read(rel):
                self.fail("android-boundary", f"missing or wrong package in {rel}")
        jni = "apps/android/app/src/main/cpp/rad3d_jni.cpp"
        if not self.exact_file(jni):
            self.fail("android-boundary", f"missing JNI source {jni}")
        else:
            text = self.read(jni)
            if "JNIEXPORT" not in text or "Java_org_rad3d_android_" not in text:
                self.fail("android-boundary", f"{jni}: JNI exports/package wiring missing")
        if "add_library(rad3d_android SHARED apps/android/app/src/main/cpp/rad3d_jni.cpp)" not in self.read("cmake/Platforms.cmake"):
            self.fail("android-boundary", "cmake/Platforms.cmake must point rad3d_android at the standard JNI path")

        package = self.root / "website/package.json"
        try:
            data = json.loads(package.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            self.fail("website-boundary", f"cannot parse website/package.json: {exc}")
            return
        if data.get("private") is not True:
            self.fail("website-boundary", "website/package.json must remain private")
        if "esbuild src/site.js" not in str(data.get("scripts", {}).get("build", "")):
            self.fail("website-boundary", "website build script must bundle src/site.js with esbuild")
        for rel in ("website/package-lock.json", "website/src/site.js", "website/assets/js/site.js"):
            if not self.exact_file(rel):
                self.fail("website-boundary", f"missing website artifact/input: {rel}")
        for rel in ("CMakeLists.txt", "cmake/Core.cmake", "cmake/Platforms.cmake", "cmake/Tests.cmake"):
            if "website" in self.read(rel):
                self.fail("website-boundary", f"{rel} must not couple website into the CMake build")

    def check_ci(self):
        rel = ".github/workflows/ci.yml"
        if not self.exact_file(rel):
            self.fail("ci-boundaries", f"missing {rel}")
            return
        text = self.read(rel)
        # Split top-level jobs (2-space indented keys under jobs:).
        if "\njobs:\n" not in text:
            self.fail("ci-boundaries", "ci.yml is missing jobs:")
            return
        jobs_section = text.split("\njobs:\n", 1)[1]
        jobs: dict[str, str] = {}
        matches = list(re.finditer(r"(?m)^  ([A-Za-z0-9_-]+):\s*$", jobs_section))
        for index, match in enumerate(matches):
            end = matches[index + 1].start() if index + 1 < len(matches) else len(jobs_section)
            jobs[match.group(1)] = jobs_section[match.start() : end]
        for job in (
            "interaction-and-guards",
            "ipad-core",
            "ipad-release",
            "ipad-simulator",
            "android-structure",
        ):
            if job not in jobs:
                self.fail("ci-boundaries", f"missing CI job {job}")
            elif "scripts/check-structure.py" not in jobs[job]:
                self.fail("ci-boundaries", f"CI job {job} does not invoke scripts/check-structure.py")
        if "website-build" not in jobs:
            self.fail("ci-boundaries", "missing website-build CI job")
        else:
            website_job = jobs["website-build"]
            if "npm ci" not in website_job or "npm run build" not in website_job:
                self.fail("ci-boundaries", "website-build CI job must run npm ci and npm run build")

    def check_filename_case(self):
        roots = ("core", "apps", "tests", "scripts", "cmake", "plugins", ".github", "website")
        folded: dict[str, list[str]] = defaultdict(list)
        for base in roots:
            base_path = self.exact_path(base)
            if base_path is None or not base_path.is_dir():
                continue
            for dirpath, dirnames, filenames in os.walk(base_path):
                dirnames[:] = [
                    d for d in dirnames
                    if d not in SKIP_DIRS and d != "node_modules"
                ]
                for name in filenames:
                    rel = Path(dirpath, name).relative_to(self.root).as_posix()
                    folded[rel.lower()].append(rel)
        for key, names in sorted(folded.items()):
            if len(set(names)) > 1:
                self.fail("filename-case", "case-colliding paths: " + ", ".join(sorted(names)))

    def check_legacy_paths_and_links(self):
        e0 = self.root / "docs/engineering/e0-files.md"
        try:
            table = e0.read_text(encoding="utf-8")
        except OSError as exc:
            self.fail("legacy-paths", f"missing frozen e0-files.md: {exc}")
            return
        moved_old: list[str] = []
        for line in table.splitlines():
            match = re.match(r"\|\s*`([^`]+)`\s*\|\s*`([^`]+)`\s*\|", line)
            if not match:
                continue
            source, target = match.groups()
            if target in ("=", "排除交付") or source.endswith(".rad3d.lock"):
                continue
            if target.startswith(("core/", "apps/", "tests/", "plugins/")) or target.endswith(".cmake"):
                moved_old.append(source)
        moved_old = sorted(set(moved_old), key=len, reverse=True)
        dead_dirs: set[str] = set()
        for source in moved_old:
            parent = os.path.dirname(source)
            if parent and self.exact_path(parent) is None:
                dead_dirs.add(parent + "/")
        dead_dirs = sorted(dead_dirs, key=len, reverse=True)
        patterns = sorted(set(moved_old) | set(dead_dirs), key=len, reverse=True)

        text_suffixes = {
            ".cmake", ".py", ".sh", ".yml", ".yaml", ".swift", ".cpp", ".hpp",
            ".h", ".mm", ".m", ".java", ".kt", ".gradle", ".md", ".txt", ".json",
            ".html", ".css", ".js", ".xml", ".plist", ".in",
        }
        legacy_exceptions = {
            (item["source"], item["target"]): item for item in LEGACY_TEXT_EXCEPTIONS
        }
        markdown_files = []
        for dirpath, dirnames, filenames in os.walk(self.root):
            dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
            for name in sorted(filenames):
                path = Path(dirpath, name)
                rel = path.relative_to(self.root).as_posix()
                if name.endswith(".md"):
                    markdown_files.append((rel, path))
                if rel in (
                    "docs/engineering/e0-files.md",
                    "docs/engineering/e0.md",
                ):
                    continue
                if rel.startswith("docs/reports/"):
                    continue
                if rel.startswith("tests/fixtures/") or rel.startswith("docs/references/"):
                    continue
                if path.suffix.lower() not in text_suffixes and path.name != "CMakeLists.txt":
                    continue
                if rel.startswith("website/") and rel not in (
                    "website/package.json",
                    "website/package-lock.json",
                    "website/src/site.js",
                ):
                    continue
                try:
                    text = path.read_text(encoding="utf-8")
                except (OSError, UnicodeDecodeError):
                    continue
                if rel == "docs/engineering/plan.md":
                    # Handoff records keep their migration-origin wording; they
                    # are historical records, not active path references.
                    text = re.sub(
                        r"(?ms)^## ARCH-E\d+ 交接记录\n.*?(?=^## |\Z)",
                        "",
                        text,
                    )
                for line_no, line in enumerate(text.splitlines(), 1):
                    for pattern in patterns:
                        if pattern not in line:
                            continue
                        key = (rel, pattern)
                        if pattern == ("core/" + "i18n/") and rel == "core/include/rad3d/i18n.hpp":
                            # Explicit single-file frozen-comment exception.
                            continue
                        self.fail(
                            "legacy-paths",
                            f"{rel}:{line_no}: legacy path/prefix {pattern}",
                        )
                        break
        # Every local Markdown link target must exist with exact case; link
        # targets also must not point at a legacy path (including reports).
        link_re = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
        for rel, path in markdown_files:
            text = path.read_text(encoding="utf-8")
            for match in link_re.finditer(text):
                target = match.group(1).strip().strip("<>")
                if not target or target.startswith(("http://", "https://", "mailto:", "#")):
                    continue
                target_path = target.split("#", 1)[0].split("?", 1)[0]
                if not target_path:
                    continue
                line_no = text.count("\n", 0, match.start()) + 1
                resolved = self.normalize_inside(
                    Path(rel).parent.as_posix() if Path(rel).parent.as_posix() != "." else "",
                    target_path,
                )
                if resolved is None or self.exact_path(resolved) is None:
                    self.fail("markdown-links", f"{rel}:{line_no}: missing local target {target}")
                for pattern in patterns:
                    if pattern in target_path:
                        self.fail(
                            "legacy-paths",
                            f"{rel}:{line_no}: legacy link target {target}",
                        )
                        break

        # Lock ignore + fixture input presence.
        gitignore = self.read(".gitignore")
        if "*.rad3d.lock" not in gitignore.splitlines():
            self.fail("fixture-isolation", ".gitignore must ignore *.rad3d.lock")
        for rel in (
            "tests/fixtures/arch-p1.1-broken.rad3d",
            "docs/examples/sketch-drag-v1.json",
            "docs/examples/inch-plate.step",
            "docs/examples/inch-pair.step",
        ):
            if not self.exact_file(rel):
                self.fail("fixture-isolation", f"missing fixture input {rel}")
        if "*.rad3d.lock" in gitignore:
            pass

    def run(self, quiet=False) -> int:
        self.parse_cmake_targets()
        self.check_private_headers_and_includes()
        self.check_target_graph()
        self.check_android_website()
        self.check_ci()
        self.check_filename_case()
        self.check_legacy_paths_and_links()

        for exception in KNOWN_DEPENDENCY_EXCEPTIONS:
            print(
                "EXCEPTION "
                f"source={exception['source']} target={exception['target']} "
                f"reason={exception['reason']} owner={exception['owner']} "
                f"configs={exception['configs']} ptask={exception['ptask']} review={exception['review']}"
            )
        for exception in LEGACY_TEXT_EXCEPTIONS:
            print(
                "EXCEPTION "
                f"source={exception['source']} target={exception['target']} "
                f"reason={exception['reason']} owner={exception['owner']} "
                f"configs={exception['configs']} ptask={exception['ptask']} review={exception['review']}"
            )
        if self.errors:
            seen = set()
            for error in self.errors:
                if error not in seen:
                    seen.add(error)
                    print("FAIL " + error, file=sys.stderr)
            print(f"FAIL structure errors={len(seen)}", file=sys.stderr)
            return 1
        if not quiet:
            print(
                "PASS structure "
                f"targets={len(self.targets)} interaction_sources={len(self.interaction_sources)} "
                f"swift_formal={len(self.ipad_formal_swift)} swift_preview={len(self.ipad_preview_swift)} "
                f"known_exceptions={len(KNOWN_DEPENDENCY_EXCEPTIONS)} "
                f"test_private_includes={len(self.detected_test_private_includes)} "
                f"dependency_exceptions={len(self.detected_private_includes)}"
            )
        return 0


def main() -> int:
    checker = StructureChecker(ROOT)
    return checker.run()


if __name__ == "__main__":
    raise SystemExit(main())
