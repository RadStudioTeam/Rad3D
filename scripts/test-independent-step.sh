#!/bin/bash
# Independent STEP B-rep readback with Gmsh (a separate CAD/geometry app).
# Usage: test-independent-step.sh STEP_PATH [LABEL]
# Env: EXPECT_VOLUMES, EXPECT_VOLUME, EXPECT_BBOX (xmin,ymin,zmin,xmax,ymax,zmax),
#      GMSH_PYTHONPATH (default build/pydeps; needs gmsh + libgmsh dylib)
set -euo pipefail
cd "$(dirname "$0")/.."
step=${1:-}
if [[ -z "$step" || ! -f "$step" ]]; then
    echo "Usage: test-independent-step.sh STEP_PATH [LABEL]" >&2
    exit 2
fi
label=${2:-general-A}
label=${label//\//_}
gmsh_path=${GMSH_PYTHONPATH:-build/pydeps}
if ! PYTHONPATH="$gmsh_path${PYTHONPATH:+:$PYTHONPATH}" python3 -c 'import gmsh' >/dev/null 2>&1; then
    echo "SKIP independentStepReadback: gmsh not installed (see report)" >&2
    exit 2
fi
work="build/independent-step/$label"
case "$work" in
    build/*) ;;
    *) echo "Unsafe output directory: $work" >&2; exit 2 ;;
esac
rm -rf "$work"
mkdir -p "$work"
export EXPECT_VOLUMES=${EXPECT_VOLUMES:-1}
export EXPECT_VOLUME=${EXPECT_VOLUME:-23482.407105}
export EXPECT_BBOX=${EXPECT_BBOX:-0,0,0,80,50,6}

PYTHONPATH="$gmsh_path${PYTHONPATH:+:$PYTHONPATH}" python3 - "$step" "$work/result.json" <<'PY'
import json
import os
import sys

import gmsh

path = os.path.abspath(sys.argv[1])
out = sys.argv[2]
want_count = int(os.environ["EXPECT_VOLUMES"])
want_volume = float(os.environ["EXPECT_VOLUME"])
want_bbox = [float(x) for x in os.environ["EXPECT_BBOX"].split(",")]
if len(want_bbox) != 6:
    raise SystemExit("EXPECT_BBOX needs six numbers")
gmsh.initialize()
gmsh.option.setNumber("General.Terminal", 0)
try:
    gmsh.model.add("Rad3D independent readback")
    gmsh.model.occ.importShapes(path)
    gmsh.model.occ.synchronize()
    volumes = gmsh.model.getEntities(3)
    bbox = list(gmsh.model.getBoundingBox(-1, -1))
    volume = sum(gmsh.model.occ.getMass(3, tag) for _, tag in volumes)
finally:
    gmsh.finalize()
if len(volumes) != want_count:
    raise SystemExit(f"volumes={len(volumes)} expected {want_count}")
if any(abs(a - b) > 0.01 for a, b in zip(bbox, want_bbox)):
    raise SystemExit(f"bbox={bbox} expected {want_bbox}")
if abs(volume - want_volume) > 0.01:
    raise SystemExit(f"volume={volume} expected {want_volume}")
result = {"engine": "gmsh", "volumes": len(volumes), "bbox": bbox, "volume": volume}
json.dump(result, open(out, "w"), indent=2)
print(json.dumps(result))
PY

result=$(<"$work/result.json")
echo "Independent STEP CAD readback (Gmsh): $result"
echo "PASS independentStepReadback engine=gmsh volumes=${EXPECT_VOLUMES} bbox=${EXPECT_BBOX} volume=${EXPECT_VOLUME} step=$(basename "$step") workload=$label"
