// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/solid.hpp>
#include <optional>
#include <cstdint>
#include <string>
#include <vector>

namespace rad3d {
struct UV { double u=0,v=0; };
struct Plane {
    Point origin{}, normal{0,0,1}, right{1,0,0};
    static Plane base(int index);
};
// Spline geometry stored on one profile edge:
//  Interpolating: legacy OCCT interpolation through all interior knots.
//  Fit:          cubic Hermite chain through on-curve knots (start/spline/end).
//  Control:      single N-degree Bezier (start/spline/end form the control polygon);
//                with only two points and handles it is a preliminary Hermite curve.
enum class SplineKind : int { Interpolating=0, Fit=1, Control=2, ControlBSpline=3 };
struct Segment {
    UV end;
    std::optional<UV> through;
    std::optional<UV> restart; // start of a disconnected run after an edge is deleted
    // Interior knots of a smooth interpolating spline from from(edge) to end.
    // Non-empty only for spline edges (mutually exclusive with through).
    std::vector<UV> spline;
    // Fit splines (and the two-point preliminary control spline) store two
    // handle control points per full knot in [in, out] order. Missing endpoint
    // handles repeat the endpoint itself.
    std::vector<UV> splineHandles;
    SplineKind splineKind=SplineKind::Interpolating;
    std::uint64_t elementId=0;
    bool splineLike() const { return splineKind!=SplineKind::Interpolating || !spline.empty(); }
    bool splineHasHandles() const {
        return splineKind==SplineKind::Fit ||
               (splineKind==SplineKind::Control && !splineHandles.empty());
    }
};
// Perpendicular semiaxes in the sketch plane, rotated by angle radians.
struct Ellipse { double x=0,y=0,angle=0; };
struct Profile {
    UV start;
    std::vector<Segment> chain;
    double radius=0;
    bool standalonePoint=false;
    std::optional<Ellipse> ellipse;
    // Display metadata for regular polygons. Never contributes an edge.
    std::optional<bool> guideIsIncircle;
    // Reference-only geometry. It still participates in snapping and
    // constraints, but never bounds a region or forms a solid.
    bool construction=false;
    std::uint64_t elementId=0;
    static Profile rectangle(UV a, UV b);
    static Profile circle(UV center,double radius);
    bool closed() const;
    UV from(size_t i) const;
    void erase(size_t i);
    void movePoint(size_t vertex,UV position);
    bool rectangleShape() const;
    double dimension(size_t i) const;
    void resizeElement(size_t i,double size);
    // Constraint-facing vertex access. For a closed chain the last end point is
    // the same vertex as the start, so it is not exposed twice.
    size_t vertexCount() const;
    UV vertex(size_t index) const;
    void setVertex(size_t index,UV position);
    // Maps an element endpoint (edge, end=false start / true end) to a vertex.
    size_t vertexFromPoint(size_t edge,bool end) const;
};
enum class ConstraintKind {
    Coincident, Horizontal, Vertical, Length,
    Parallel, Perpendicular, EqualLength, Concentric, Tangent, Angle, Radius, Midpoint, Symmetry
};
struct PointRef { int contour=0; int vertex=0; };
struct Constraint {
    int id=0;
    ConstraintKind kind=ConstraintKind::Horizontal;
    PointRef a{};
    PointRef b{};       // Coincident: second point; two-edge constraints: contour b
    int edge=0;         // first edge on contour a (line-based constraints)
    int edgeB=0;        // second edge on contour b (Parallel/Perpendicular/EqualLength/Angle)
    // Length/Radius: millimetres. Angle: degrees, between the two line directions
    // (0 < value < 180). Tangent: not used; a is a line and b a circle, or a and b
    // are both circles (external tangency).
    double value=0;
};
// Materialized instances occupy a contiguous range after their source contours.
struct SketchPattern {
    int id=0, first=0;
    std::vector<int> sources;
    bool circular=false, total=false, total2=false;
    int count=2, count2=1;
    UV point{}, second{};
    double angle=0;
};
// Optional datum-plane or planar-face attachment for a sketch. Unbound
// sketches keep the historical fixed plane semantics. Face support stores a
// geometric fingerprint captured when it was bound so parametric rebuilds
// can relocate the face after upstream dimensions change.
struct SketchSupport {
    int datum=-1;                 // 0 XY, 1 XZ, 2 YZ; -1 for a face or unbound
    int body=0;                   // supporting body id for face support
    int face=0;                   // one-based topology face index at capture
    Point origin{}, normal{};     // supporting plane at capture
    Point anchor{};               // centre of the face bounds projected to the plane
    bool datumBound() const { return datum>=0; }
    bool faceBound() const { return datum<0 && body>0 && face>0; }
    bool bound() const { return datumBound() || faceBound(); }
};
struct Sketch {
    int id=0;
    std::wstring name;
    Plane plane;
    std::vector<Profile> profiles;
    std::vector<Constraint> constraints;
    bool visible=true;
    std::vector<SketchPattern> patterns;
    SketchSupport support;
    void validate() const;
};
enum class Form { Extrude, RevolveU, RevolveV };

namespace sketch_tools {
// Extend one straight segment endpoint along its own outward ray to the nearest
// intersecting boundary curve (max reach 10000 mm). Straight non-spline segments
// only; ellipse/circle/arc/spline targets and missing intersections are rejected
// with Chinese std::invalid_argument reasons. Atomic: failure never mutates input.
void extendLine(Sketch& sketch,int contour,int edge,bool extendEnd);
}
}
