"""Catch duplicated visual constants in the iPad sketch canvas and inspectors."""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1] / "apps/ipad/Rad3D"
checks = {
    "use SketchStyle colours": r"\b(?:UI)?Color\(\s*(?:red|white|hue):|\.(?:system)?(?:blue|orange|cyan|green|purple|red|yellow)\b",
    "use SketchStyle stroke widths": r"(?:\.setLineWidth\(|\blineWidth\s*[:=])\s*\d",
    "use SketchStyle dash patterns": r"\b(?:dash|lengths):\s*\[\s*\d",
    "use SketchStyle.canvasSuffix for measurements": r'"[^"\n]*\smm"',
}
errors = []


def scan(source, begin=None, end=None):
    path = root / source
    code = path.read_text()
    start = code.index(begin) if begin else 0
    stop = code.index(end, start) if end else len(code)
    for line_no, line in enumerate(code[start:stop].splitlines(), code.count("\n", 0, start) + 1):
        for reason, pattern in checks.items():
            if re.search(pattern, line.split("//", 1)[0], re.I):
                errors.append(f"{source}:{line_no}: {reason}")


for source in sorted(root.glob("Sketch*.swift")):
    if source.name != "SketchStyle.swift":
        scan(source.name)
scan("WorkspaceControls.swift", "struct SketchInspector:", "struct DimensionPad:")
scan("WorkspaceControls.swift", "struct ShapeInspector:")
scan("WorkspaceControls.swift", "struct ProfileHandleControls:", "private enum RailHeightKey:")
scan("WorkspaceControls.swift", "for sketch in sketches where sketch.visible", "for (order, pick) in pairPicks")
scan("Rad3DApp.swift", "private func measureOverlay(", "private func removeConstraint(")
scan("Rad3DApp.swift", "private func shapePad(", "DimensionPad(title:")
if errors:
    sys.exit("\n".join(errors))
print("PASS sketch canvas style")
