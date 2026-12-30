#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Independent slicer readback of a Rad3D STL export with Bambu Studio.
# Usage: test-independent-readback.sh STL_PATH [LABEL]
# Env: BAMBU_STUDIO_BIN, EXPECT_X, EXPECT_Y, EXPECT_Z, EXPECT_VOLUME, EXPECT_PARTS
set -euo pipefail
cd "$(dirname "$0")/.."
stl=${1:-}
if [[ -z "$stl" || ! -f "$stl" ]]; then
    echo "Usage: test-independent-readback.sh STL_PATH [LABEL]" >&2
    exit 2
fi
label=${2:-general-A}
label=${label//\//_}
bambu=${BAMBU_STUDIO_BIN:-/Applications/BambuStudio.app/Contents/MacOS/BambuStudio}
if [[ ! -x "$bambu" ]]; then
    echo "SKIP independentReadback: Bambu Studio not installed at $bambu" >&2
    exit 2
fi
work=${RAD3D_INDEPENDENT_DIR:-build/independent-readback/$label}
case "$work" in
    build/*) ;;
    *) echo "Unsafe output directory: $work" >&2; exit 2 ;;
esac
rm -rf "$work"
mkdir -p "$work/slice" "$work/datadir"
export EXPECT_PARTS=${EXPECT_PARTS:-1}
export EXPECT_X=${EXPECT_X:-80}
export EXPECT_Y=${EXPECT_Y:-50}
export EXPECT_Z=${EXPECT_Z:-6}
export EXPECT_VOLUME=${EXPECT_VOLUME:-23482.407105}
abs_stl="$(cd "$(dirname "$stl")" && pwd)/$(basename "$stl")"

(cd "$work" && "$bambu" --datadir "$PWD/datadir" --info "$abs_stl") > "$work/info.log" 2>&1 || {
    tail -20 "$work/info.log" >&2
    echo "FAIL independentReadback: slicer could not read STL" >&2
    exit 1
}
info_json=$(python3 - "$work/info.log" <<'PY'
import json, math, os, re, sys
text = open(sys.argv[1], encoding="utf-8", errors="replace").read()
values = {}
for line in text.splitlines():
    m = re.match(r"^([a-z_]+)\s*=\s*(.+?)\s*$", line)
    if m:
        values[m.group(1)] = m.group(2)
def number(key):
    return float(values[key])
expected = {k: float(os.environ["EXPECT_" + k]) for k in ("X", "Y", "Z")}
size = {k: number("size_" + k.lower()) for k in ("X", "Y", "Z")}
volume = number("volume")
facets = int(number("number_of_facets"))
parts = int(number("number_of_parts"))
if values.get("manifold", "").lower() != "yes":
    raise SystemExit("not manifold")
if parts != int(os.environ["EXPECT_PARTS"]) or parts <= 0 or facets <= 0:
    raise SystemExit(f"parts={parts} facets={facets}")
for k in ("X", "Y", "Z"):
    if not math.isfinite(size[k] - expected[k]) or abs(size[k] - expected[k]) > 0.01:
        raise SystemExit(f"size_{k.lower()}={size[k]} expected {expected[k]}")
want_volume = float(os.environ["EXPECT_VOLUME"])
if not math.isfinite(volume - want_volume) or want_volume <= 0 or abs(volume - want_volume) / want_volume > 0.002:
    raise SystemExit(f"volume={volume} expected {want_volume}")
print(json.dumps({"size": size, "volume": volume, "facets": facets,
                  "parts": parts, "manifold": True}))
PY
)

(cd "$work" && "$bambu" --datadir "$PWD/datadir" --outputdir "$PWD/slice" \
    --slice 0 "$abs_stl") > "$work/slice.log" 2>&1 || {
    tail -20 "$work/slice.log" >&2
    echo "FAIL independentReadback: slicer could not slice STL" >&2
    exit 1
}
slice_json=$(python3 - "$work/slice/result.json" "$work/slice" <<'PY'
import glob, json, os, sys
result = json.load(open(sys.argv[1], encoding="utf-8"))
if result.get("return_code") != 0 or not str(result.get("error_string", "")).startswith("Success"):
    raise SystemExit(f"slice error: {result.get('return_code')} {result.get('error_string')}")
if not result.get("sliced_plates"):
    raise SystemExit("no sliced plates")
gcode = sorted(glob.glob(os.path.join(sys.argv[2], "plate_*.gcode")))
if not gcode or os.path.getsize(gcode[0]) < 1000:
    raise SystemExit("missing gcode")
layers = 0
for line in open(gcode[0], encoding="utf-8", errors="replace"):
    if "total layer number:" in line:
        layers = int(line.split(":", 1)[1].strip())
        break
if layers <= 0:
    raise SystemExit("no layer count")
print(json.dumps({"layers": layers, "gcode": os.path.basename(gcode[0]),
                  "gcode_bytes": os.path.getsize(gcode[0]),
                  "peak_rss_mb": result.get("peak_rss_mb")}))
PY
)
stem=$(basename "$stl")
echo "Independent slicer ($("$bambu" --version 2>/dev/null | head -1 || echo BambuStudio)):"
echo "  info: $info_json"
echo "  slice: $slice_json"
echo "PASS independentReadback slicer=BambuStudio manifold=1 parts=$EXPECT_PARTS size=${EXPECT_X}x${EXPECT_Y}x${EXPECT_Z} slice=ok workload=$label stem=$stem"
