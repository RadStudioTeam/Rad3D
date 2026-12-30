// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <string>
#include <vector>

namespace rad3d::constraints {

// Operation status for adding a constraint or editing constrained geometry.
// A failed operation never changes the sketch.
enum class Code { Ok, Duplicate, Conflict, InvalidReference, InvalidGeometry };

struct Result {
    Code code=Code::Ok;
    int id=0;                 // assigned constraint id when add() succeeds
    std::vector<int> involved; // existing constraints that explain a rejection
    std::string message;
    bool ok() const { return code==Code::Ok; }
};

// Under-constraint diagnostics. rank is the numerical rank of the constraint
// Jacobian at the current geometry; remainingDof = variables - rank. variables
// counts 2 per exposed profile vertex plus 1 radius variable per circle plus
// 3 (semi-axis x, semi-axis y, angle in radians) per ellipse.
// violated lists constraint ids with residual above tolerance or invalid refs.
// analysisFailed is true when Jacobian evaluation or rank computation threw;
// in that case rank/remainingDof/overConstrained are zeroed and must not drive
// definition-state colouring.
struct Analysis {
    int variables=0;
    int equations=0;
    int rank=0;
    int remainingDof=0;
    bool overConstrained=false;
    std::vector<int> violated;
    bool analysisFailed=false;
};
Analysis analyze(const Sketch& sketch,double tolerance=1e-6);

namespace detail {
Analysis failedAnalysis(Analysis partial);
std::vector<int> constraintsTouchingVertex(const Sketch& sketch,int contour,int vertex);
// Full dense Jacobian rank without connected-component splitting, used by tests
// as a cross-check reference for analyze().
Analysis analyzeDense(const Sketch& sketch,double tolerance=1e-6);
}

// Adds one constraint to the sketch. If the new equality is already present the
// result is Duplicate; if it cannot be satisfied together with accepted
// constraints the result is Conflict and the sketch (geometry and constraints)
// is left untouched. Length applies to straight line segments only.
//
// Reference fields by kind:
//  Coincident: a and b are vertices.
//  Horizontal, Vertical, Length: a.contour + edge (straight segment).
//  Parallel, Perpendicular, EqualLength, Angle: a.contour + edge and
//    b.contour + edgeB (two straight segments; Angle.value in degrees).
//  Radius: a.contour must be a circle profile; value is the target radius (mm).
//  Concentric: a.contour and b.contour are circle profiles.
//  Tangent: a.contour + edge is a straight segment and b.contour is a circle
//    (line-circle), or a.contour and b.contour are both circles (external).
// Adding a duplicate, conflicting, or invalid constraint never changes sketch.
Result add(Sketch& sketch,const Constraint& constraint);

// Applies an incremental geometry edit while keeping all accepted constraints.
// preferred is the requested position/value. On failure the sketch is unchanged.
Result editPoint(Sketch& sketch,int contour,int vertex,UV preferred);
Result editDimension(Sketch& sketch,int contour,int edge,double value);

// Atomic multi-vertex move: every requested point is solved together in one
// call, never via a sequence of independent editPoint commits. Failure leaves
// `sketch` unchanged and returns conflicting constraint ids in `involved` and
// in `message`.
struct PointMove {
    int contour=0;
    int vertex=0;
    UV position{};
};
Result movePoints(Sketch& sketch,const std::vector<PointMove>& moves);

// Arc-specific numeric edits (editDimension intentionally keeps its legacy
// fixed-endpoint arc behaviour). All angles for Sweep are degrees, ArcLength mm.
enum class ArcDimension { Radius, Sweep, ArcLength };
// Radius: fixes center and signed sweep, endpoints move radially and arc
// `through` is updated. Sweep / ArcLength: fix center, radius and start point,
// keep CW/CCW sign and require 0 < sweep < 360 deg (reject 0, negative, >=360).
// All modes solve neighbor constraints atomically and reject with Conflict
// localization ids when existing constraints cannot be satisfied.
Result editArcDimension(Sketch& sketch,int contour,int edge,ArcDimension field,double value);
// Line direction edit in degrees from sketch +X axis. Fixes segment start and
// length, rotates the end around the start, solves neighbors atomically.
Result editLineDirection(Sketch& sketch,int contour,int edge,double degrees);

// Removes one contour element and prunes/remaps constraints that refer to the
// edited contour. Constraints are session-local index references in S3.
void eraseElement(Sketch& sketch,int contour,int edge);

// Removes several selected elements atomically. Each pair is (contour, edge);
// a circle contour or a chain left with at most one edge is removed whole.
// Constraints touching edited contours are pruned and later contour indices
// are shifted, matching eraseElement semantics for the whole batch.
void eraseSelection(Sketch& sketch,const std::vector<std::pair<int,int>>& elements);

// Validates references and reports constraints whose residual is out of
// tolerance. check() also verifies the geometry is still valid.
std::vector<int> violated(const Sketch& sketch,double tolerance=1e-6);
Result check(const Sketch& sketch);

// Human-readable labels used by diagnostics and tests.
const wchar_t* kindName(ConstraintKind kind);
std::string describe(const Sketch& sketch,const Constraint& constraint);

} // namespace rad3d::constraints
