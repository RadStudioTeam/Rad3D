#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Independent STEP B-rep readback with Gmsh (a separate CAD/geometry app).
# Usage: test-independent-step.sh STEP_PATH [LABEL]
# Env: EXPECT_VOLUMES, EXPECT_VOLUME, EXPECT_BBOX (xmin,ymin,zmin,xmax,ymax,zmax),
#      EXPECT_BBOX_TOL (per-component mm, default 0.01; IPAD-001 size error <= 0.01 mm),
#      EXPECT_VOLUME_REL_TOL (relative volume error, default 0.001 = 0.1%; IPAD-001 <= 0.1%),
#      EXPECT_Z_HOLE=x,y,diameter (single straight through bore on a flat plate, mm),
#      GMSH_PYTHONPATH (default build/pydeps; needs gmsh + libgmsh dylib),
#      REQUIRE_GMSH=1 or RAD3D_REQUIRE_GMSH=1 (fail with exit 1 instead of SKIP exit 2).
set -euo pipefail
cd "$(dirname "$0")/.."
step=${1:-}
if [[ -z "$step" || ! -f "$step" ]]; then
    echo "Usage: test-independent-step.sh STEP_PATH [LABEL]" >&2
    exit 2
fi
label=${2:-general-A}
label=${label//\//_}
label=${label//../_}
if [[ -z "$label" || "$label" == "." ]]; then
    label=general-A
fi
gmsh_path=${GMSH_PYTHONPATH:-build/pydeps}
if ! PYTHONPATH="$gmsh_path${PYTHONPATH:+:$PYTHONPATH}" python3 -c 'import gmsh' >/dev/null 2>&1; then
    if [[ "${REQUIRE_GMSH:-0}" == "1" || "${RAD3D_REQUIRE_GMSH:-0}" == "1" ]]; then
        echo "FAIL independentStepReadback: gmsh not installed but REQUIRE_GMSH/RAD3D_REQUIRE_GMSH=1" >&2
        exit 1
    fi
    echo "SKIP independentStepReadback: gmsh not installed (see report)" >&2
    exit 2
fi
work="build/independent-step/$label"
case "$work" in
    build/independent-step/?*) ;;
    *) echo "Unsafe output directory: $work" >&2; exit 2 ;;
esac
rm -rf "$work"
mkdir -p "$work"
export EXPECT_VOLUMES=${EXPECT_VOLUMES:-1}
export EXPECT_VOLUME=${EXPECT_VOLUME:-23482.407105}
export EXPECT_BBOX=${EXPECT_BBOX:-0,0,0,80,50,6}
export EXPECT_BBOX_TOL=${EXPECT_BBOX_TOL:-0.01}
export EXPECT_VOLUME_REL_TOL=${EXPECT_VOLUME_REL_TOL:-0.001}

PYTHONPATH="$gmsh_path${PYTHONPATH:+:$PYTHONPATH}" python3 - "$step" "$work/result.json" <<'PY'
import json
import math
import os
import sys


def fail(message):
    raise SystemExit("FAIL independentStepReadback: " + message)


def finite_float(raw, name):
    try:
        value = float(raw)
    except (TypeError, ValueError):
        fail(f"{name} is not a number: {raw!r}")
    if not math.isfinite(value):
        fail(f"{name} must be finite, got {raw!r}")
    return value


try:
    want_count = int(os.environ["EXPECT_VOLUMES"])
except ValueError:
    fail(f"EXPECT_VOLUMES must be an integer, got {os.environ.get('EXPECT_VOLUMES')!r}")
if want_count < 1:
    fail(f"EXPECT_VOLUMES must be >= 1, got {want_count}")
want_volume = finite_float(os.environ["EXPECT_VOLUME"], "EXPECT_VOLUME")
if want_volume <= 0:
    fail(f"EXPECT_VOLUME must be positive, got {want_volume}")
want_bbox = [finite_float(x.strip(), "EXPECT_BBOX component") for x in os.environ["EXPECT_BBOX"].split(",")]
if len(want_bbox) != 6:
    fail(f"EXPECT_BBOX needs six numbers, got {len(want_bbox)}")
bbox_tol = finite_float(os.environ["EXPECT_BBOX_TOL"], "EXPECT_BBOX_TOL")
volume_rel_tol = finite_float(os.environ["EXPECT_VOLUME_REL_TOL"], "EXPECT_VOLUME_REL_TOL")
if bbox_tol < 0:
    fail(f"EXPECT_BBOX_TOL must be non-negative, got {bbox_tol}")
if volume_rel_tol < 0:
    fail(f"EXPECT_VOLUME_REL_TOL must be non-negative, got {volume_rel_tol}")

path = os.path.abspath(sys.argv[1])
out = sys.argv[2]

import gmsh

initialized = False
try:
    gmsh.initialize()
    initialized = True
    gmsh.option.setNumber("General.Terminal", 0)
    gmsh.model.add("Rad3D independent readback")
    gmsh.model.occ.importShapes(path)
    gmsh.model.occ.synchronize()
    volumes = gmsh.model.getEntities(3)
    bbox = list(gmsh.model.getBoundingBox(-1, -1)) if volumes else []
    rims = []
    if "EXPECT_Z_HOLE" in os.environ:
        spec = [finite_float(v, "EXPECT_Z_HOLE") for v in os.environ["EXPECT_Z_HOLE"].split(",")]
        if len(spec) != 3 or spec[2] <= 0:
            fail("EXPECT_Z_HOLE needs x,y,positive diameter")
        walls = [tag for _, tag in gmsh.model.getEntities(2)
                 if gmsh.model.getType(2, tag) == "Cylinder"]
        if len(walls) != 1:
            fail(f"expected one cylindrical wall, found {len(walls)}")
        for _, edge in gmsh.model.getBoundary([(2, walls[0])], oriented=False):
            if gmsh.model.getType(1, edge) == "Circle":
                x, y, z = gmsh.model.occ.getCenterOfMass(1, edge)
                diameter = gmsh.model.occ.getMass(1, edge) / math.pi
                rims.append([x, y, diameter, z])
        if len(rims) != 2:
            fail(f"expected two circular rims, found {len(rims)}")
        for rim, z in zip(sorted(rims, key=lambda r: r[3]), (want_bbox[2], want_bbox[5])):
            expected = spec + [z]
            if any(not math.isfinite(v) or abs(v-w) > 0.01 for v, w in zip(rim, expected)):
                fail(f"hole rim x,y,diameter,z={rim} expected {expected} tol=0.01mm")
        for fraction in (0.1, 0.5, 0.9):
            z = want_bbox[2] + fraction * (want_bbox[5] - want_bbox[2])
            if any(gmsh.model.isInside(3, tag, [spec[0], spec[1], z]) for _, tag in volumes):
                fail(f"hole axis obstructed at z={z}")
            # Intersect the imported volume with an oversized plane. A clear
            # axis alone cannot distinguish a through hole from a counterbore.
            occ = gmsh.model.occ
            xmin, ymin, _, xmax, ymax, _ = want_bbox
            plane = occ.addRectangle(xmin-1, ymin-1, z, xmax-xmin+2, ymax-ymin+2)
            section, _ = occ.intersect([(2, plane)], volumes, removeTool=False)
            occ.synchronize()
            if len(section) != 1 or section[0][0] != 2:
                fail(f"split plate at z={z}")
            loops, _ = occ.getCurveLoops(section[0][1])
            circles = [edge for _, edge in gmsh.model.getBoundary(section, oriented=False)
                       if gmsh.model.getType(1, edge) == "Circle"]
            if len(loops) != 2 or len(circles) != 1:
                fail(f"expected a single circular bore at z={z}")
            x, y, plane_z = occ.getCenterOfMass(1, circles[0])
            actual = [x, y, occ.getMass(1, circles[0])/math.pi, plane_z]
            if any(not math.isfinite(v) or abs(v-w)>0.01 for v, w in zip(actual, spec+[z])):
                fail(f"hole section {actual} expected {spec+[z]}")
            print(f"PASS STEP section x,y,d,z={actual}")
    volume = sum(gmsh.model.occ.getMass(3, tag) for _, tag in volumes)
except Exception as exc:
    fail(f"gmsh import/readback raised {type(exc).__name__}: {exc}")
finally:
    if initialized:
        try:
            gmsh.finalize()
        except Exception:
            pass

if len(volumes) == 0:
    fail("gmsh imported 0 solid volumes")
if len(volumes) != want_count:
    fail(f"volumes={len(volumes)} expected {want_count}")
if len(bbox) != 6 or any(not math.isfinite(v) for v in bbox):
    fail(f"invalid bounding box {bbox}")
if not math.isfinite(volume) or volume <= 0:
    fail(f"non-positive or non-finite measured volume {volume}")
if any(abs(a - b) > bbox_tol for a, b in zip(bbox, want_bbox)):
    fail(f"bbox={bbox} expected {want_bbox} tol={bbox_tol}mm")
volume_rel_err = abs(volume - want_volume) / max(abs(want_volume), 1e-9)
if volume_rel_err > volume_rel_tol:
    fail(f"volume={volume} expected {want_volume} rel_err={volume_rel_err:.6g} > {volume_rel_tol}")

result = {
    "engine": "gmsh",
    "volumes": len(volumes),
    "bbox": bbox,
    "volume": volume,
    "bboxTol": bbox_tol,
    "volumeRelTol": volume_rel_tol,
    "volumeRelErr": volume_rel_err,
}
if rims:
    result["holeRimsMM"] = rims
with open(out, "w", encoding="utf-8") as handle:
    json.dump(result, handle, indent=2)
print(json.dumps(result))
PY

result=$(<"$work/result.json")
echo "Independent STEP CAD readback (Gmsh): $result"
echo "PASS independentStepReadback engine=gmsh volumes=${EXPECT_VOLUMES} bbox=${EXPECT_BBOX} volume=${EXPECT_VOLUME} step=$(basename "$step") workload=$label"
