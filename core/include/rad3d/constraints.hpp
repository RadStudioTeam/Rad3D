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
// counts 2 per exposed profile vertex plus 1 radius variable per circle.
// violated lists constraint ids with residual above tolerance or invalid refs.
struct Analysis {
    int variables=0;
    int equations=0;
    int rank=0;
    int remainingDof=0;
    bool overConstrained=false;
    std::vector<int> violated;
};
Analysis analyze(const Sketch& sketch,double tolerance=1e-6);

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
