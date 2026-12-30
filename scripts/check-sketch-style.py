# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Catch duplicated visual constants in the iPad sketch canvas and floating controls."""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1] / "apps/ipad/Rad3D"
color_pattern = re.compile(
    r"\b(?:UI)?Color\(\s*(?:red|white|hue):"
    r"|\.(?:system)?(?:blue|orange|cyan|green|purple|red|yellow|gray)\b"
    r"|\b(?:UI)?Color\.(?:black|white)\b"
    r"|\b(?:UI)?Color\s*\(\s*\.(?:black|white)\b"
    r"|\.(?:foregroundStyle|foregroundColor|fill|background|stroke|strokeBorder|color|tint)\s*\(\s*\.(?:black|white)\b"
    r"|\b(?:color|tint)\s*:\s*\.(?:black|white)\b"
    r"|Color\(uiColor:\s*\.(?:black|white)\b",
    re.I,
)
dash_pattern = re.compile(r"\b(?:dash|lengths):\s*\[\s*\d")
millimetre_pattern = re.compile(r'"[^"\n]*\smm"')
line_width_call = re.compile(r"\.setLineWidth\(([^;]+?)\)")
line_width_arg = re.compile(r"\blineWidth\s*[:=]\s*([^;,\)\n]+)")
sketch_token = re.compile(r"SketchStyle(?:\.[A-Za-z_][A-Za-z0-9_]*)+")
identifier = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
local_width = {"width", "lineWidth", "strokeWidth", "planeWidth"}


def strip_comment(line):
    quoted = False
    escaped = False
    i = 0
    while i < len(line):
        ch = line[i]
        if quoted:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                quoted = False
            i += 1
            continue
        if ch == '"':
            quoted = True
            i += 1
            continue
        if ch == "/" and i + 1 < len(line) and line[i + 1] == "/":
            return line[:i]
        i += 1
    return line


def width_ok(arg):
    clean = arg.strip()
    if "SketchStyle." not in clean:
        return clean.strip("() \t") in local_width
    rest = sketch_token.sub("", clean)
    rest = identifier.sub("", rest)
    return all(ch in "()?: \t" for ch in rest)


def bad_width(line):
    args = [m.group(1) for m in line_width_call.finditer(line)]
    args += [m.group(1) for m in line_width_arg.finditer(line)]
    return any(not width_ok(a) for a in args)


errors = []


def scan(source, begin=None, end=None, base=None):
    path = (base or root) / source
    if not path.is_file():
        errors.append(f"{source}: missing required file")
        return
    code = path.read_text()
    start = 0
    stop = len(code)
    if begin is not None:
        start = code.find(begin)
        if start < 0:
            errors.append(f"{source}: missing begin marker {begin!r}")
            return
    if end is not None:
        stop = code.find(end, start + (len(begin) if begin else 0))
        if stop < 0:
            errors.append(f"{source}: missing end marker {end!r}")
            return
    for line_no, raw_line in enumerate(code[start:stop].splitlines(), code.count("\n", 0, start) + 1):
        line = strip_comment(raw_line)
        if color_pattern.search(line):
            errors.append(f"{source}:{line_no}: use SketchStyle colours")
        if bad_width(line):
            errors.append(f"{source}:{line_no}: use SketchStyle stroke widths")
        if dash_pattern.search(line):
            errors.append(f"{source}:{line_no}: use SketchStyle dash patterns")
        if millimetre_pattern.search(line):
            errors.append(f"{source}:{line_no}: use SketchStyle.canvasSuffix for measurements")


sketch_root = root / "Editor/Tools/Sketch"
if not sketch_root.is_dir():
    errors.append("Editor/Tools/Sketch: missing required directory")
else:
    sketch_sources = sorted(sketch_root.rglob("*.swift"))
    if not sketch_sources:
        errors.append("Editor/Tools/Sketch: no Swift sources found")
    for source in sketch_sources:
        relative = source.relative_to(root).as_posix()
        if relative == "Editor/Tools/Sketch/ContentView+Sketch.swift":
            continue
        scan(relative)
scan("Verification/SketchSurface+Verification.swift")
scan("Editor/WorkspaceControls.swift", "struct SketchInspector:", "// MARK: - Compact workspace chrome")
scan("Editor/WorkspaceControls.swift", "struct SketchOverlay:", "// MARK: - Plane-turn sketch entry")
# Left rail chrome between RailLabel and ViewCube keeps neutral chrome backgrounds
# outside canvas tokens; tool controls inside it use SketchStyle.Chrome tokens.
scan("DesignSystem/DimensionPad.swift")
scan("DesignSystem/SketchFloatingLayout.swift")
scan("Editor/WorkspaceControls.swift", "// MARK: - Plane-turn sketch entry", "struct ExtrusionDimension:")
scan("Editor/WorkspaceControls.swift", "struct ExtrusionDimension:", "private enum RailHeightKey:")
scan("Editor/WorkspaceControls.swift", "struct ToolRailItem:", "struct ShapeInspector:")
scan("Editor/WorkspaceControls.swift", "struct ShapeInspector:")
scan("Editor/Tools/Sketch/ContentView+Sketch.swift", "func measureOverlay(", "func removeConstraint(")
scan("Editor/ContentView+Controls.swift", "func shapePad(", "DimensionPad(title:")
scan("Editor/Tools/Modeling/ContentView+Modeling.swift", "func pairIcon(", "var inlineDistance: Bool")
scan("Editor/ContentView+Controls.swift", "// MARK: - Canvas floating model and tool controls", "var statusText: String? {")
# UIKit face-pull preview guide/badge shares FloatingBadge and Geometry tokens.
scan("Viewport/Viewport.swift", "private func showGuide(", "@objc private func interruptPull()", base=root.parent)
scan("Viewport/Viewport.swift", "guide.fillColor =", "// Finger navigation:", base=root.parent)
if errors:
    sys.exit("\n".join(errors))
print("PASS sketch canvas style")
