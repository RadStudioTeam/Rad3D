#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Offline CAD and independent mesh readback for BETA-3 artifacts, in mm."""
import argparse
from importlib.metadata import version
import math
import os
import uuid
from pathlib import Path
import runpy
import subprocess
import sys

import cadquery as cq
from manifold3d import Error, Manifold, Mesh
import numpy as np

# Independent analytic expectations, never measurements of the exported models.
PI = math.pi
PARTS = {
    "counterbore": ((0, 0, 0, 60, 30, 8), [14400 - 120*PI]),
    "enclosure": ((0, 0, 0, 40, 30, 16), [3240]),
    "sleeve": ((-9, -9, 0, 9, 9, 24), [1344*PI]),
    "grid": ((0, 0, 0, 60, 40, 5), [12000 - 120*PI]),
    "pair": ((0, 0, 0, 39, 10, 10), [1000, 160*PI]),
    "pipe": ((-5, -5, 0, 5, 5, 30), [480*PI]),
}
APP = {
    "general-modeling-A": ((0, 0, 0, 80, 50, 6), [6*(4000 - (4-PI)*9 - 25*PI)]),
    "step-import-B": ((60, 0, 0, 110.8, 25.4, 6.35), [50.8*25.4*6.35 - 20*5*6.35]),
}
CHECK = Path(__file__).with_name("check-stl-mesh.py")
read_triangles = runpy.run_path(str(CHECK))["read_triangles"]


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def volumes(actual, expected, tolerance):
    require(len(actual) == len(expected), "wrong solid count")
    for value, target in zip(sorted(actual), sorted(expected)):
        require(abs(value-target) <= target*tolerance, f"volume {value} vs {target}")


def reference(name):
    # Construct fixtures independently of Rad3D history, topology and exports.
    box = cq.Solid.makeBox
    cylinder = cq.Solid.makeCylinder
    if name == "general-modeling-A":
        plate = cq.Workplane("XY").box(80, 50, 6, centered=False).edges("|Z").fillet(3).val()
        return plate.cut(cylinder(5, 8, (40, 25, -1)))
    if name == "step-import-B":
        return box(50.8, 25.4, 6.35, (60, 0, 0)).cut(box(20, 5, 9, (62, 2, -1)))
    if name == "counterbore":
        return box(60, 30, 8).cut(cylinder(3, 10, (15, 15, -1)), cylinder(5, 4, (15, 15, -1)))
    if name == "enclosure":
        return box(40, 30, 16).cut(box(38, 28, 17, (1, 1, 1)))
    if name == "grid":
        return box(60, 40, 5).cut(*(cylinder(2, 7, (x, y, -1)) for x in (10, 30, 50) for y in (10, 30)))
    if name == "pair":
        return cq.Compound.makeCompound([box(20, 10, 5), cylinder(4, 10, (35, 5, 0))])
    radius, bore, length = {"sleeve": (9, 5, 24), "pipe": (5, 3, 30)}[name]
    return cylinder(radius, length).cut(cylinder(bore, length+2, (0, 0, -1)))


def check_shape(shape, name, bounds):
    box = shape.BoundingBox()
    actual = (box.xmin, box.ymin, box.zmin, box.xmax, box.ymax, box.zmax)
    require(all(abs(a-b) <= 0.01 for a, b in zip(actual, bounds)), f"STEP bounds {actual}")
    for i in range(3):
        require(abs((actual[i+3]-actual[i])-(bounds[i+3]-bounds[i])) <= 0.01, "STEP span")
    if name == "general-modeling-A":
        rings = []
        for edge in shape.Edges():
            if edge.geomType() != "CIRCLE":
                continue
            c = edge.arcCenter()
            rings.append((c.x, c.y, c.z, 2 * edge.radius()))
        for z in (0, 6):
            for x, y, d in [(40, 25, 10), (3, 3, 6), (77, 3, 6), (3, 47, 6), (77, 47, 6)]:
                require(any(math.dist(v, (x, y, z, d)) <= 0.01 for v in rings), "bore or fillet")
        for z in (0.05, 3, 5.95):
            require(not shape.isInside((40, 25, z)), "blocked bore")
    if name == "step-import-B":
        vertices = [v.toTuple() for v in shape.Vertices()]
        for z in (0, 6.35):
            corners = []
            for x in (62, 82):
                for y in (2, 7):
                    v = min(vertices, key=lambda v: math.dist(v, (x, y, z)))
                    require(math.dist(v, (x, y, z)) <= 0.01, "slot corner")
                    corners.append(v)
            for start, end, length in ((0, 1, 5), (2, 3, 5), (0, 2, 20), (1, 3, 20)):
                require(abs(math.dist(corners[start], corners[end])-length) <= 0.01, "slot span")
    # Both directions cover missing material as well as extra material. This
    # catches equal-volume offsets, wrong walls, hole pitch and plugged bores.
    target = reference(name)
    for a, b in ((shape, target), (target, shape)):
        diff = a.cut(b)
        require(diff.isValid() and sum(abs(s.Volume()) for s in diff.Solids()) <= 0.001,
                "reference solid mismatch")
    return actual


def negative_control():
    shifted = cq.Solid.makeBox(40, 30, 16).cut(cq.Solid.makeBox(38, 28, 17, (1.2, 1, 1)))
    bounds, expected = PARTS["enclosure"]
    volumes([shifted.Volume()], expected, 0.001)
    try:
        check_shape(shifted, "enclosure", bounds)
    except ValueError as error:
        if str(error) != "reference solid mismatch":
            raise
        print("PASS equal-volume shifted cavity rejected")
        return
    raise ValueError("offset enclosure accepted")


def verify(root, name, bounds, expected):
    print("CASE", name, flush=True)
    imported = cq.importers.importStep(str(root / (name+".step")))
    model = imported.solids().vals()
    require(all(s.isValid() for s in model), "invalid STEP solid")
    measured = [s.Volume() for s in model]
    volumes(measured, expected, 0.001)
    shape = cq.Compound.makeCompound(model)
    actual = check_shape(shape, name, bounds)
    stl = root / (name+".stl")
    size = ",".join(str(bounds[i+3]-bounds[i]) for i in range(3))
    subprocess.run([sys.executable, str(CHECK), str(stl), "--expect-size", size,
                    "--expect-volume", str(sum(expected)), "--volume-rel-tol", "0.002",
                    "--expect-components", str(len(expected))], check=True)
    # STL has no shared indices. Index identical coordinates only, without repair.
    triangles = np.array(read_triangles(stl), dtype=np.float32).reshape(-1, 3)
    vertices, indices = np.unique(triangles, axis=0, return_inverse=True)
    mesh = Manifold(Mesh(np.ascontiguousarray(vertices), indices.reshape(-1, 3).astype(np.uint32)))
    require(mesh.status() == Error.NoError, str(mesh.status()))
    components = mesh.decompose()
    values = [s.volume() for s in components]
    volumes(values, expected, 0.002)
    print(f"PASS {name} STEP={measured} bbox={actual} STL={values}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--downstream", action="store_true", help="also require Gmsh and Bambu Studio")
    parser.add_argument("--parts", type=Path)
    parser.add_argument("--app", type=Path)
    args = parser.parse_args()
    if not args.parts and not args.app:
        parser.error("supply --parts or --app")
    print("CadQuery", version("cadquery"), "Manifold", version("manifold3d"))
    negative_control()
    for root, specs in ((args.parts, PARTS), (args.app, APP)):
        if root:
            for name, (bounds, expected) in specs.items():
                verify(root, name, bounds, expected)
                if args.downstream:
                    label = "beta3-" + name + "-" + uuid.uuid4().hex
                    env = dict(os.environ, EXPECT_VOLUME=str(sum(expected)), EXPECT_PARTS=str(len(expected)),
                               EXPECT_VOLUMES=str(len(expected)), EXPECT_BBOX=",".join(map(str, bounds)),
                               EXPECT_BBOX_TOL="0.01", EXPECT_VOLUME_REL_TOL="0.001", REQUIRE_GMSH="1",
                               RAD3D_INDEPENDENT_DIR="build/independent-readback/" + label)
                    env.pop("EXPECT_Z_HOLE", None)
                    for i, axis in enumerate("XYZ"):
                        env["EXPECT_" + axis] = str(bounds[i+3]-bounds[i])
                    for script, ext in (("step", ".step"), ("readback", ".stl")):
                        subprocess.run([str(CHECK.with_name(f"test-independent-{script}.sh")),
                                        str((root / (name+ext)).resolve()), label], env=env, check=True)
