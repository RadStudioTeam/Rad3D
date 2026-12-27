#!/usr/bin/env python3
"""Independent STL geometry check without external slicer or CAD libraries.

Verifies binary/ASCII STL triangle meshes for finite non-degenerate triangles,
closed 2-manifold edges, consistent outward orientation, connected component
count, millimeter bounding box and signed volume.
"""
import argparse
import math
import struct
import sys


def fail(message):
    print(f"FAIL stlMesh {message}", file=sys.stderr)
    raise SystemExit(1)


def cross(u, v):
    return (
        u[1] * v[2] - u[2] * v[1],
        u[2] * v[0] - u[0] * v[2],
        u[0] * v[1] - u[1] * v[0],
    )


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def key_of(point, scale):
    return (
        int(round(point[0] * scale)),
        int(round(point[1] * scale)),
        int(round(point[2] * scale)),
    )


def read_triangles(path):
    data = open(path, "rb").read()
    if len(data) >= 84:
        count = struct.unpack_from("<I", data, 80)[0]
        if 84 + 50 * count == len(data):
            tris = []
            offset = 84
            for _ in range(count):
                values = struct.unpack_from("<12f", data, offset)
                tris.append((values[3:6], values[6:9], values[9:12]))
                offset += 50
            return tris
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ValueError(f"not a valid binary or ASCII STL: {exc}") from exc
    tris = []
    current = []
    for raw in text.splitlines():
        parts = raw.strip().split()
        if len(parts) == 4 and parts[0].lower() == "vertex":
            point = tuple(float(x) for x in parts[1:4])
            current.append(point)
            if len(current) == 3:
                tris.append(tuple(current))
                current = []
        elif parts and parts[0].lower() == "facet":
            current = []
    if not tris:
        fail(f"no facets found in {path}")
    return tris


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stl")
    parser.add_argument("--expect-size", help="expected sizeX,sizeY,sizeZ in mm")
    parser.add_argument("--expect-volume", type=float)
    parser.add_argument("--size-tol", type=float, default=0.1)
    parser.add_argument("--volume-rel-tol", type=float, default=0.005)
    parser.add_argument("--expect-components", type=int, default=1)
    args = parser.parse_args()

    try:
        tris = read_triangles(args.stl)
    except ValueError as exc:
        fail(str(exc))
    if not tris:
        fail("empty mesh")

    scale = 100000.0  # 0.01 micrometer vertex merge tolerance in mm
    min_corner = [float("inf")] * 3
    max_corner = [float("-inf")] * 3
    edge_counts = {}
    directed = {}
    parent = {}
    volume6 = 0.0
    min_area = float("inf")
    max_area = 0.0

    def find(x):
        root = x
        while parent[root] != root:
            root = parent[root]
        while parent[x] != root:
            parent[x], x = parent[x], root
        return root

    for tri in tris:
        for p in tri:
            if not all(math.isfinite(c) for c in p):
                fail("non-finite vertex coordinate")
            for i in range(3):
                if p[i] < min_corner[i]:
                    min_corner[i] = p[i]
                if p[i] > max_corner[i]:
                    max_corner[i] = p[i]
        a, b, c = (key_of(p, scale) for p in tri)
        if a == b or b == c or a == c:
            fail("zero-length edge in triangle")
        area2_vec = cross(sub(tri[1], tri[0]), sub(tri[2], tri[0]))
        area = 0.5 * math.sqrt(dot(area2_vec, area2_vec))
        if not math.isfinite(area) or area <= 1e-10:
            fail(f"degenerate triangle area={area:.6g}")
        min_area = min(min_area, area)
        max_area = max(max_area, area)
        volume6 += dot(tri[0], cross(tri[1], tri[2]))
        for u, v in ((a, b), (b, c), (c, a)):
            e = (u, v) if u < v else (v, u)
            edge_counts[e] = edge_counts.get(e, 0) + 1
            directed[(u, v)] = directed.get((u, v), 0) + 1
            parent.setdefault(u, u)
            parent.setdefault(v, v)
        ru, rv = find(a), find(b)
        if ru != rv:
            parent[ru] = rv
        ru, rv = find(b), find(c)
        if ru != rv:
            parent[ru] = rv

    non_two = sum(1 for n in edge_counts.values() if n != 2)
    if non_two:
        fail(f"open or non-manifold edges={non_two}")
    flipped = sum(
        1 for (u, v), n in directed.items()
        if n != 1 or directed.get((v, u), 0) != 1
    )
    if flipped:
        fail(f"inconsistent oriented edges={flipped}")

    roots = {find(k) for k in parent}
    components = len(roots)
    if components != args.expect_components:
        fail(f"components={components} expected {args.expect_components}")

    volume = volume6 / 6.0
    if not math.isfinite(volume) or volume <= 0:
        fail(f"non-positive signed volume={volume} (inverted winding?)")

    size = [max_corner[i] - min_corner[i] for i in range(3)]
    size_err = None
    if args.expect_size:
        expected = [float(x.strip()) for x in args.expect_size.split(",")]
        if len(expected) != 3 or not all(math.isfinite(x) for x in expected):
            fail("invalid --expect-size")
        size_err = max(abs(size[i] - expected[i]) for i in range(3))
        if size_err > args.size_tol:
            fail(f"size={size} expected={expected} maxErr={size_err:.6g} > {args.size_tol}")

    rel_err = None
    if args.expect_volume is not None:
        if not math.isfinite(args.expect_volume) or args.expect_volume <= 0:
            fail("invalid --expect-volume")
        rel_err = abs(volume - args.expect_volume) / args.expect_volume
        if rel_err > args.volume_rel_tol:
            fail(
                f"volume={volume:.6f} expected={args.expect_volume} "
                f"relErr={rel_err:.6g} > {args.volume_rel_tol}"
            )

    size_text = "x".join(f"{v:.4f}" for v in size)
    print(
        f"PASS stlMesh triangles={len(tris)} edges={len(edge_counts)} "
        f"components={components} closed=1 oriented=1 size={size_text} "
        f"volume={volume:.6f} sizeErrMax={size_err if size_err is not None else 'n/a'} "
        f"volRelErr={rel_err if rel_err is not None else 'n/a'} minTriArea={min_area:.6g}"
    )


if __name__ == "__main__":
    main()
