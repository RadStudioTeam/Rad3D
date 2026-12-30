// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/constraints.hpp>
#include "../interaction/sketch_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// S3 geometric constraint layer.
//
// The solver treats every profile vertex coordinate as an unknown and every
// accepted constraint as an equality c(x) = 0 (Coincident contributes two
// equations, Horizontal / Vertical / Length one each).  A damped Gauss-Newton
// / SQP iteration projects the preferred geometry onto the constraint manifold:
//
//   min 0.5 ||x - x_pref||^2   subject to   c(x) = 0
//
// Linearising the KKT conditions gives
//
//   (J J^T + delta I) lambda = c - J (x - x_pref)
//   d = -(x - x_pref) - J^T lambda
//
// with a small Tikhonov term delta so redundant (rank deficient) constraint
// sets are handled gracefully.  A backtracking line search on the exact l1
// merit f(x) + rho ||c(x)||_1 with rho > ||lambda||_inf globalises the step.
// The iteration starts at x_pref, so for consistent systems it converges to
// the feasible configuration closest to the edited / resized geometry.
//
// Nothing in this file may mutate a Sketch until an operation has been fully
// validated: every edit works on a copy and commits only on success.

namespace rad3d::constraints {
namespace {

constexpr double kAcceptTol = 1e-8;   // accepted residual (mm) after solving
constexpr double kBlameTol = 1e-6;    // residual threshold when blaming constraints
constexpr double kCheckTol = 1e-6;    // default satisfaction tolerance used by check()
constexpr double kSolverReg = 1e-11;  // Tikhonov regularisation of J J^T
constexpr double kMinLength = 1e-7;   // OCCT Precision::Confusion(): minimum Length value
constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kHalfPi = kPi / 2.0;
constexpr double kDegToRad = kPi / 180.0;
constexpr int kMaxIterations = 200;
constexpr int kMaxBacktracks = 48;

// ---------------------------------------------------------------------------
// Reference / type validation
// ---------------------------------------------------------------------------

struct RefCheck {
    Code code = Code::Ok;
    std::string message;
    bool ok() const { return code == Code::Ok; }
};

bool sameVertex(const PointRef& a, const PointRef& b) {
    return a.contour == b.contour && a.vertex == b.vertex;
}

const char* kindLabel(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Midpoint: return "Midpoint";
    case ConstraintKind::Symmetry: return "Symmetry";
    case ConstraintKind::Coincident: return "Coincident";
    case ConstraintKind::Horizontal: return "Horizontal";
    case ConstraintKind::Vertical: return "Vertical";
    case ConstraintKind::Length: return "Length";
    case ConstraintKind::Parallel: return "Parallel";
    case ConstraintKind::Perpendicular: return "Perpendicular";
    case ConstraintKind::EqualLength: return "EqualLength";
    case ConstraintKind::Concentric: return "Concentric";
    case ConstraintKind::Tangent: return "Tangent";
    case ConstraintKind::Angle: return "Angle";
    case ConstraintKind::Radius: return "Radius";
    default: return "Unknown";
    }
}

const char* kindLabelCn(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Midpoint: return "中点";
    case ConstraintKind::Symmetry: return "对称";
    case ConstraintKind::Coincident: return "重合";
    case ConstraintKind::Horizontal: return "水平";
    case ConstraintKind::Vertical: return "竖直";
    case ConstraintKind::Length: return "长度";
    case ConstraintKind::Parallel: return "平行";
    case ConstraintKind::Perpendicular: return "垂直";
    case ConstraintKind::EqualLength: return "等长";
    case ConstraintKind::Concentric: return "同心";
    case ConstraintKind::Tangent: return "相切";
    case ConstraintKind::Angle: return "角度";
    case ConstraintKind::Radius: return "半径";
    default: return "未知";
    }
}

std::string idList(const std::vector<int>& ids) {
    std::string out;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i) out += ", ";
        out += "#" + std::to_string(ids[i]);
    }
    return out;
}

template <typename T>
void addUnique(std::vector<T>& values, const T& value) {
    if (std::find(values.begin(), values.end(), value) == values.end()) values.push_back(value);
}

// Kinds that reference a second contour through b.contour (and, for the
// two-edge kinds, an edge through edgeB).  Radius uses only a.contour.
bool usesSecondContour(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Coincident:
    case ConstraintKind::Midpoint:
    case ConstraintKind::Symmetry:
    case ConstraintKind::Parallel:
    case ConstraintKind::Perpendicular:
    case ConstraintKind::EqualLength:
    case ConstraintKind::Concentric:
    case ConstraintKind::Tangent:
    case ConstraintKind::Angle:
        return true;
    default:
        return false;
    }
}

// True when an edge index is part of the constraint reference.  Circle-based
// constraints (Radius, Concentric, circle-circle Tangency) do not name an edge.
bool constraintUsesEdge(const Sketch& sketch, const Constraint& constraint) {
    switch (constraint.kind) {
    case ConstraintKind::Coincident:
    case ConstraintKind::Concentric:
    case ConstraintKind::Radius:
        return false;
    case ConstraintKind::Tangent:
        // Line-circle tangency uses the line edge; circle-circle ignores edges.
        if (constraint.a.contour < 0 ||
            constraint.a.contour >= static_cast<int>(sketch.profiles.size()))
            return true;
        return sketch.profiles[static_cast<size_t>(constraint.a.contour)].radius <= 0.0;
    default:
        return true;
    }
}

bool touchesContour(const Constraint& constraint, int contour) {
    if (constraint.a.contour == contour) return true;
    return usesSecondContour(constraint.kind) && constraint.b.contour == contour;
}

// Wraps an angle to (-pi, pi].
double wrapPi(double angle) {
    while (angle > kPi) angle -= 2.0 * kPi;
    while (angle <= -kPi) angle += 2.0 * kPi;
    return angle;
}

// Residual of the direction-based line constraints, in radians.  The signed
// angle between the two edge directions is measured with atan2(cross, dot),
// then wrapped to the nearest orientation that satisfies the constraint:
// parallel => multiple of pi, perpendicular => pi/2 + multiple of pi, angle =>
// +/- target.  Working with the angle (instead of sin/cos) keeps the gradient
// non-zero at the stationary points of the trigonometric forms (e.g. adding
// Parallel to two perpendicular lines) and gives a residual with the same
// scale as the other equations.
double directionResidual(bool parallel, bool perpendicular, double targetRad, double d1x, double d1y,
                         double d2x, double d2y) {
    const double length1 = std::hypot(d1x, d1y);
    const double length2 = std::hypot(d2x, d2y);
    if (!(length1 > 1e-14) || !(length2 > 1e-14)) return 1.0;  // degenerate direction
    const double cross = d1x * d2y - d1y * d2x;
    const double dot = d1x * d2x + d1y * d2y;
    double angle = wrapPi(std::atan2(cross, dot));
    if (parallel) {
        if (angle > kHalfPi) angle -= kPi;
        else if (angle <= -kHalfPi) angle += kPi;
        return angle;
    }
    if (perpendicular) {
        const double first = wrapPi(angle - kHalfPi);
        const double second = wrapPi(angle + kHalfPi);
        return std::abs(first) <= std::abs(second) ? first : second;
    }
    const double first = wrapPi(angle - targetRad);
    const double second = wrapPi(angle + targetRad);
    return std::abs(first) <= std::abs(second) ? first : second;
}

// Signed distance from a point to the infinite line through (ax, ay)-(bx, by),
// positive on the left of the edge direction.  Returns +infinity when the
// supporting segment is degenerate.
double signedLineDistance(double ax, double ay, double bx, double by, double px, double py) {
    const double dx = bx - ax, dy = by - ay;
    const double length = std::hypot(dx, dy);
    if (!(length > 1e-14)) return std::numeric_limits<double>::infinity();
    return (dx * (py - ay) - dy * (px - ax)) / length;
}

RefCheck checkPoint(const Sketch& sketch, const PointRef& point, const char* which) {
    if (point.contour < 0 || point.contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference,
                std::string("Coincident ") + which + " point: contour index " +
                    std::to_string(point.contour) + " is out of range"};
    const Profile& profile = sketch.profiles[static_cast<size_t>(point.contour)];
    const int count = static_cast<int>(profile.vertexCount());
    if (point.vertex < 0 || point.vertex >= count)
        return {Code::InvalidReference,
                std::string("Coincident ") + which + " point: vertex index " +
                    std::to_string(point.vertex) + " is out of range for contour " +
                    std::to_string(point.contour)};
    return {};
}

std::string refPrefix(const char* kind, const char* which) {
    std::string prefix = std::string(kind) + " constraint";
    if (which && *which) prefix += std::string(" ") + which;
    return prefix;
}

// Validates a reference to a straight chain segment.  checkVertexIndex controls
// whether the vertex reference is checked: Sketch::validate() requires every constraint's
// a.vertex to be a valid vertex reference, while b.vertex is only meaningful
// for Coincident and is not checked for two-contour kinds.
RefCheck checkLinearRef(const Sketch& sketch, const PointRef& point, int edge, const char* kind, const char* which,
                        const char* edgeName, bool checkVertexIndex) {
    const std::string prefix = refPrefix(kind, which);
    if (point.contour < 0 || point.contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference,
                prefix + ": contour index " + std::to_string(point.contour) + " is out of range"};
    const Profile& profile = sketch.profiles[static_cast<size_t>(point.contour)];
    const int count = static_cast<int>(profile.vertexCount());
    if (checkVertexIndex && (point.vertex < 0 || point.vertex >= count))
        return {Code::InvalidReference,
                prefix + ": vertex index " + std::to_string(point.vertex) +
                    " is out of range for contour " + std::to_string(point.contour)};
    if (profile.radius > 0.0)
        return {Code::InvalidReference,
                prefix + " requires a straight line segment; contour " + std::to_string(point.contour) +
                    " is a circle, not a straight line"};
    if (edge < 0 || static_cast<size_t>(edge) >= profile.chain.size())
        return {Code::InvalidReference,
                prefix + ": " + edgeName + " index " + std::to_string(edge) +
                    " is out of range for contour " + std::to_string(point.contour)};
    if (profile.chain[static_cast<size_t>(edge)].through.has_value())
        return {Code::InvalidReference,
                prefix + " requires a straight line segment; arcs are not supported"};
    if (profile.chain[static_cast<size_t>(edge)].splineLike())
        return {Code::InvalidReference,
                prefix + " requires a straight line segment; splines are not supported"};
    return {};
}

RefCheck checkCircleRef(const Sketch& sketch, const PointRef& point, const char* kind, const char* which,
                        bool checkVertexIndex) {
    const std::string prefix = refPrefix(kind, which);
    if (point.contour < 0 || point.contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference,
                prefix + ": contour index " + std::to_string(point.contour) + " is out of range"};
    const Profile& profile = sketch.profiles[static_cast<size_t>(point.contour)];
    const int count = static_cast<int>(profile.vertexCount());
    if (checkVertexIndex && (point.vertex < 0 || point.vertex >= count))
        return {Code::InvalidReference,
                prefix + ": vertex index " + std::to_string(point.vertex) +
                    " is out of range for contour " + std::to_string(point.contour)};
    if (profile.radius > 0.0) return {};
    if (profile.chain.empty())
        return {Code::InvalidReference,
                prefix + " requires a circle profile; contour " + std::to_string(point.contour) +
                    " has no circle geometry"};
    const bool arc = std::any_of(profile.chain.begin(), profile.chain.end(),
                                 [](const Segment& segment) { return segment.through.has_value(); });
    const bool spline = std::any_of(profile.chain.begin(), profile.chain.end(),
                                    [](const Segment& segment) { return segment.splineLike(); });
    return {Code::InvalidReference,
            prefix + " requires a circle profile; contour " + std::to_string(point.contour) + " is " +
                (spline ? "a spline profile, not a circle"
                        : (arc ? "an arc, not a circle" : "a straight-line profile, not a circle"))};
}

// Validates the structural references and value domains of one constraint.
// Horizontal/Vertical/Length and the two-edge kinds accept only straight chain
// segments; Radius/Concentric accept only circle profiles; Tangent accepts a
// straight edge followed by a circle or two circles (external tangency).
RefCheck validateConstraint(const Sketch& sketch, const Constraint& constraint) {
    switch (constraint.kind) {
    case ConstraintKind::Midpoint: {
        const auto line=checkLinearRef(sketch,constraint.a,constraint.edge,"Midpoint","first","edge",true);
        if (!line.ok()) return line;
        return checkPoint(sketch,constraint.b,"midpoint");
    }
    case ConstraintKind::Coincident: {
        const RefCheck a = checkPoint(sketch, constraint.a, "first");
        if (!a.ok()) return a;
        return checkPoint(sketch, constraint.b, "second");
    }
    case ConstraintKind::Horizontal:
    case ConstraintKind::Vertical:
    case ConstraintKind::Length: {
        const RefCheck ref = checkLinearRef(sketch, constraint.a, constraint.edge,
                                            kindLabel(constraint.kind), "", "edge", true);
        if (!ref.ok()) return ref;
        if (constraint.kind == ConstraintKind::Length &&
            (!std::isfinite(constraint.value) || !(constraint.value > kMinLength)))
            return {Code::InvalidReference,
                    "Length constraint requires a finite positive value larger than 1e-7 mm"};
        return {};
    }
    case ConstraintKind::Symmetry:
    case ConstraintKind::Parallel:
    case ConstraintKind::Perpendicular:
    case ConstraintKind::EqualLength:
    case ConstraintKind::Angle: {
        const RefCheck first = checkLinearRef(sketch, constraint.a, constraint.edge,
                                              kindLabel(constraint.kind), "first", "edge", true);
        if (!first.ok()) return first;
        const RefCheck second = checkLinearRef(sketch, constraint.b, constraint.edgeB,
                                               kindLabel(constraint.kind), "second", "edgeB", false);
        if (!second.ok()) return second;
        if (constraint.kind == ConstraintKind::Angle &&
            (!std::isfinite(constraint.value) || !(constraint.value > 0.0 && constraint.value < 180.0)))
            return {Code::InvalidReference,
                    "Angle constraint requires a finite value strictly between 0 and 180 degrees"};
        return {};
    }
    case ConstraintKind::Radius: {
        const RefCheck first = checkCircleRef(sketch, constraint.a, "Radius", "first", true);
        if (!first.ok()) return first;
        if (!std::isfinite(constraint.value) || !(constraint.value > kMinLength))
            return {Code::InvalidReference,
                    "Radius constraint requires a finite positive value larger than 1e-7 mm"};
        return {};
    }
    case ConstraintKind::Concentric: {
        const RefCheck first = checkCircleRef(sketch, constraint.a, "Concentric", "first", true);
        if (!first.ok()) return first;
        return checkCircleRef(sketch, constraint.b, "Concentric", "second", false);
    }
    case ConstraintKind::Tangent: {
        // a.vertex must be a valid vertex reference (Sketch::validate checks it).
        if (constraint.a.contour < 0 ||
            constraint.a.contour >= static_cast<int>(sketch.profiles.size()))
            return {Code::InvalidReference,
                    "Tangent constraint: first contour index " + std::to_string(constraint.a.contour) +
                        " is out of range"};
        const Profile& firstProfile = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
        const int firstCount = static_cast<int>(firstProfile.vertexCount());
        if (constraint.a.vertex < 0 || constraint.a.vertex >= firstCount)
            return {Code::InvalidReference,
                    "Tangent constraint: vertex index " + std::to_string(constraint.a.vertex) +
                        " is out of range for contour " + std::to_string(constraint.a.contour)};
        if (constraint.b.contour < 0 ||
            constraint.b.contour >= static_cast<int>(sketch.profiles.size()))
            return {Code::InvalidReference,
                    "Tangent constraint: second contour index " + std::to_string(constraint.b.contour) +
                        " is out of range"};
        const Profile& secondProfile = sketch.profiles[static_cast<size_t>(constraint.b.contour)];
        const bool firstCircle = firstProfile.radius > 0.0;
        const bool secondCircle = secondProfile.radius > 0.0;
        if (firstCircle && secondCircle) return {};  // external tangency; edge/edgeB are ignored
        if (firstCircle && !secondCircle)
            return {Code::InvalidReference,
                    "Tangent constraint requires a straight line as the first reference and a circle as "
                    "the second; the reverse order (circle followed by a non-circle) is not supported"};
        const RefCheck line = checkLinearRef(sketch, constraint.a, constraint.edge, "Tangent", "first",
                                             "edge", true);
        if (!line.ok()) return line;
        return checkCircleRef(sketch, constraint.b, "Tangent", "second", false);
    }
    default:
        return {Code::InvalidReference, "Unknown constraint kind"};
    }
}

// ---------------------------------------------------------------------------
// Residual evaluation on stored geometry
// ---------------------------------------------------------------------------

// Returns the geometric residual of one constraint in millimetres (or +inf
// when the constraint has invalid references).  Never throws.
double constraintResidual(const Sketch& sketch, const Constraint& constraint) {
    if (!validateConstraint(sketch, constraint).ok())
        return std::numeric_limits<double>::infinity();
    try {
        if (constraint.kind == ConstraintKind::Midpoint) {
            const auto& line=sketch.profiles[constraint.a.contour];
            const UV a=line.from(constraint.edge), b=line.chain[constraint.edge].end;
            const UV q=sketch.profiles[constraint.b.contour].vertex(constraint.b.vertex);
            return std::hypot(q.u-(a.u+b.u)/2,q.v-(a.v+b.v)/2);
        }
        if (constraint.kind == ConstraintKind::Coincident) {
            const UV a = sketch.profiles[static_cast<size_t>(constraint.a.contour)]
                             .vertex(static_cast<size_t>(constraint.a.vertex));
            const UV b = sketch.profiles[static_cast<size_t>(constraint.b.contour)]
                             .vertex(static_cast<size_t>(constraint.b.vertex));
            return std::hypot(a.u - b.u, a.v - b.v);
        }
        if (constraint.kind == ConstraintKind::Radius) {
            const Profile& circle = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
            return std::abs(circle.radius - constraint.value);
        }
        if (constraint.kind == ConstraintKind::Concentric) {
            const UV a = sketch.profiles[static_cast<size_t>(constraint.a.contour)].vertex(0);
            const UV b = sketch.profiles[static_cast<size_t>(constraint.b.contour)].vertex(0);
            return std::hypot(a.u - b.u, a.v - b.v);
        }
        if (constraint.kind == ConstraintKind::Tangent) {
            const Profile& first = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
            const Profile& second = sketch.profiles[static_cast<size_t>(constraint.b.contour)];
            if (first.radius > 0.0 && second.radius > 0.0) {
                const UV a = first.vertex(0);
                const UV b = second.vertex(0);
                return std::abs(std::hypot(a.u - b.u, a.v - b.v) - (first.radius + second.radius));
            }
            const UV center = second.vertex(0);
            const size_t edge = static_cast<size_t>(constraint.edge);
            const UV a = first.vertex(first.vertexFromPoint(edge, false));
            const UV b = first.vertex(first.vertexFromPoint(edge, true));
            const double distance = signedLineDistance(a.u, a.v, b.u, b.v, center.u, center.v);
            if (!std::isfinite(distance)) return std::numeric_limits<double>::infinity();
            return std::abs(std::abs(distance) - second.radius);
        }
        if (constraint.kind == ConstraintKind::Parallel || constraint.kind == ConstraintKind::Perpendicular ||
            constraint.kind == ConstraintKind::EqualLength || constraint.kind == ConstraintKind::Symmetry || constraint.kind == ConstraintKind::Angle) {
            auto endpoints = [&](const PointRef& point, int edgeIndex) {
                const Profile& profile = sketch.profiles[static_cast<size_t>(point.contour)];
                const size_t edge = static_cast<size_t>(edgeIndex);
                const UV p0 = profile.vertex(profile.vertexFromPoint(edge, false));
                const UV p1 = profile.vertex(profile.vertexFromPoint(edge, true));
                return std::pair<UV, UV>{p0, p1};
            };
            const auto [p0, p1] = endpoints(constraint.a, constraint.edge);
            const auto [q0, q1] = endpoints(constraint.b, constraint.edgeB);
            const double d1x = p1.u - p0.u, d1y = p1.v - p0.v;
            const double d2x = q1.u - q0.u, d2y = q1.v - q0.v;
            if (constraint.kind == ConstraintKind::Symmetry) {
                const double dist=signedLineDistance(q0.u,q0.v,q1.u,q1.v,(p0.u+p1.u)/2,(p0.v+p1.v)/2);
                return std::hypot(dist,directionResidual(false,true,0,d1x,d1y,d2x,d2y));
            }
            if (constraint.kind == ConstraintKind::EqualLength) {
                const double length1 = std::hypot(d1x, d1y);
                const double length2 = std::hypot(d2x, d2y);
                return std::abs(length1 - length2);
            }
            const double target = constraint.kind == ConstraintKind::Angle ? constraint.value * kDegToRad : 0.0;
            return std::abs(directionResidual(constraint.kind == ConstraintKind::Parallel,
                                              constraint.kind == ConstraintKind::Perpendicular, target, d1x, d1y,
                                              d2x, d2y));
        }
        const Profile& profile = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
        const size_t edge = static_cast<size_t>(constraint.edge);
        const UV a = profile.vertex(profile.vertexFromPoint(edge, false));
        const UV b = profile.vertex(profile.vertexFromPoint(edge, true));
        switch (constraint.kind) {
        case ConstraintKind::Horizontal: return std::abs(b.v - a.v);
        case ConstraintKind::Vertical: return std::abs(b.u - a.u);
        case ConstraintKind::Length:
            return std::abs(std::hypot(b.u - a.u, b.v - a.v) - constraint.value);
        default: break;
        }
    } catch (const std::exception&) {
        return std::numeric_limits<double>::infinity();
    } catch (...) {
        return std::numeric_limits<double>::infinity();
    }
    return std::numeric_limits<double>::infinity();
}

std::vector<int> residualIdsAt(const Sketch& sketch, double tolerance) {
    std::vector<int> ids;
    for (const auto& constraint : sketch.constraints) {
        const double residual = constraintResidual(sketch, constraint);
        if (!(residual <= tolerance)) ids.push_back(constraint.id);
    }
    return ids;
}

// ---------------------------------------------------------------------------
// Variable mapping: two unknowns (u, v) per exposed profile vertex, one radius
// unknown per circle (profile.radius > 0), and three unknowns (semi-axis x,
// semi-axis y, angle in radians) per ellipse. Ellipse vertex 0 is its centre.
// ---------------------------------------------------------------------------

struct Vars {
    std::vector<int> base;    // index of the u unknown of vertex 0 of each contour
    std::vector<int> count;   // exposed vertex count of each contour
    std::vector<int> radius;  // full variable index of the radius unknown, or -1
    std::vector<int> ellipse; // index of the semi-axis x unknown of an ellipse, or -1
    int total = 0;

    void build(const Sketch& sketch) {
        base.resize(sketch.profiles.size());
        count.resize(sketch.profiles.size());
        radius.assign(sketch.profiles.size(), -1);
        ellipse.assign(sketch.profiles.size(), -1);
        total = 0;
        for (size_t c = 0; c < sketch.profiles.size(); ++c) {
            base[c] = total;
            count[c] = static_cast<int>(sketch.profiles[c].vertexCount());
            total += 2 * count[c];
            if (sketch.profiles[c].radius > 0.0) {
                radius[c] = total;
                ++total;
            }
            if (sketch.profiles[c].ellipse.has_value()) {
                ellipse[c] = total;
                total += 3;
            }
        }
    }
    int var(int contour, int vertex) const {
        return base[static_cast<size_t>(contour)] + 2 * vertex;
    }
    int radiusVar(int contour) const { return radius[static_cast<size_t>(contour)]; }
    bool valid(int contour, int vertex) const {
        return contour >= 0 && contour < static_cast<int>(count.size()) && vertex >= 0 &&
               vertex < count[static_cast<size_t>(contour)];
    }
};

std::vector<double> readGeometry(const Sketch& sketch, const Vars& vars) {
    std::vector<double> x(static_cast<size_t>(vars.total), 0.0);
    for (size_t c = 0; c < sketch.profiles.size(); ++c) {
        const Profile& profile = sketch.profiles[c];
        for (int v = 0; v < vars.count[c]; ++v) {
            const UV point = profile.vertex(static_cast<size_t>(v));
            x[static_cast<size_t>(vars.var(static_cast<int>(c), v))] = point.u;
            x[static_cast<size_t>(vars.var(static_cast<int>(c), v) + 1)] = point.v;
        }
        if (vars.radius[c] >= 0) x[static_cast<size_t>(vars.radius[c])] = profile.radius;
        if (vars.ellipse[c] >= 0) {
            const size_t index = static_cast<size_t>(vars.ellipse[c]);
            x[index] = profile.ellipse->x;
            x[index + 1] = profile.ellipse->y;
            x[index + 2] = profile.ellipse->angle;
        }
    }
    return x;
}

// Writes the solved coordinates back onto a trial sketch.  Never throws: a
// failure (non-finite coordinates, unavailable vertex, ...) leaves the caller
// to discard / reject the trial copy.
bool writeGeometry(Sketch& sketch, const Vars& vars, const std::vector<double>& x,
                   bool updateDerived = false) noexcept {
    try {
        for (size_t c = 0; c < sketch.profiles.size(); ++c) {
            Profile& profile = sketch.profiles[c];
            const UV oldStart = profile.start;
            std::vector<UV> oldEnds;
            if (updateDerived) {
                oldEnds.reserve(profile.chain.size());
                for (const auto& seg : profile.chain) oldEnds.push_back(seg.end);
            }
            for (int v = 0; v < vars.count[c]; ++v) {
                const size_t index = static_cast<size_t>(vars.var(static_cast<int>(c), v));
                profile.setVertex(static_cast<size_t>(v), UV{x[index], x[index + 1]});
            }
            if (updateDerived) {
                for (size_t e = 0; e < profile.chain.size(); ++e) {
                    Segment& seg = profile.chain[e];
                    const UV oldA = e == 0 ? oldStart : oldEnds[e - 1];
                    const UV oldB = oldEnds[e];
                    const UV newA = profile.from(e);
                    const UV newB = seg.end;
                    if (seg.through.has_value()) {
                        const rad_uv mapped = interaction_detail::mapArcThrough(
                            {oldA.u, oldA.v}, {seg.through->u, seg.through->v}, {oldB.u, oldB.v},
                            {newA.u, newA.v}, {newB.u, newB.v});
                        seg.through = UV{mapped.u, mapped.v};
                    } else if (seg.splineLike()) {
                        const UV shift{(newA.u - oldA.u + newB.u - oldB.u) * 0.5,
                                       (newA.v - oldA.v + newB.v - oldB.v) * 0.5};
                        for (auto& knot : seg.spline) { knot.u += shift.u; knot.v += shift.v; }
                        for (auto& h : seg.splineHandles) { h.u += shift.u; h.v += shift.v; }
                    }
                }
            }
            if (vars.radius[c] >= 0) {
                const double radius = x[static_cast<size_t>(vars.radius[c])];
                // A circle must keep a strictly positive finite radius; reporting
                // failure lets the caller discard / roll back the trial sketch.
                if (!std::isfinite(radius) || !(radius > 0.0)) return false;
                profile.radius = radius;
            }
            if (vars.ellipse[c] >= 0) {
                const size_t index = static_cast<size_t>(vars.ellipse[c]);
                const double sx = x[index], sy = x[index + 1], angle = x[index + 2];
                if (!profile.ellipse.has_value() || !std::isfinite(sx) || !std::isfinite(sy) ||
                    !std::isfinite(angle) || !(sx > kMinLength) || !(sy > kMinLength))
                    return false;
                // Keep the stored (x, y, angle) parameterization without swapping
                // axes or wrapping the angle so unconstrained shape DOF stay at xPref.
                profile.ellipse->x = sx;
                profile.ellipse->y = sy;
                profile.ellipse->angle = angle;
            }
        }
    } catch (...) {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Equation assembly
// ---------------------------------------------------------------------------

enum class EqKind : unsigned char {
    MidU, MidV, Bisector, CoincidentU, CoincidentV, Horizontal, Vertical, Length,
    Parallel, Perpendicular, EqualLength, Angle, Radius,
    TangentLineCircle, TangentCircleCircle
};

struct Equation {
    EqKind kind = EqKind::Horizontal;
    int a = 0;           // full variable index of the first point's u coordinate
    int b = 0;           // full variable index of the second point's u coordinate
    int c = 0;           // two-line constraints: second edge start; tangent: circle center
    int d = 0;           // two-line constraints: second edge end
    int r1 = -1;         // radius variable of the first circle (Radius / Tangent)
    int r2 = -1;         // radius variable of the second circle (circle-circle Tangency)
    double target = 0.0; // Length: mm; Radius: mm; Angle: radians
    int cid = 0;         // owning constraint id (diagnostics)
};

struct EquationSet {
    std::vector<Equation> equations;
    bool ok = true;
    int badId = 0;
    std::string message;
};

// Appends the equations of one constraint.  Returns false with a message when
// the constraint's references are invalid.
bool appendEquations(const Sketch& sketch, const Vars& vars, const Constraint& constraint,
                     std::vector<Equation>& equations, std::string& error) {
    const RefCheck check = validateConstraint(sketch, constraint);
    if (!check.ok()) {
        error = check.message;
        return false;
    }
    auto push = [&](const Equation& equation) { equations.push_back(equation); };
    switch (constraint.kind) {
    case ConstraintKind::Midpoint: {
        const auto& line=sketch.profiles[constraint.a.contour];
        Equation e;
        e.cid=constraint.id;
        e.kind=EqKind::MidU;
        e.a=vars.var(constraint.a.contour,static_cast<int>(line.vertexFromPoint(constraint.edge,false)));
        e.b=vars.var(constraint.a.contour,static_cast<int>(line.vertexFromPoint(constraint.edge,true)));
        if (!vars.valid(constraint.b.contour,constraint.b.vertex)) {error="Unavailable midpoint";return false;}
        e.c=vars.var(constraint.b.contour,constraint.b.vertex);
        push(e);
        e.kind=EqKind::MidV;
        push(e);
        return true;
    }
    case ConstraintKind::Coincident: {
        if (!vars.valid(constraint.a.contour, constraint.a.vertex) ||
            !vars.valid(constraint.b.contour, constraint.b.vertex)) {
            error = "refers to an unavailable vertex";
            return false;
        }
        const int va = vars.var(constraint.a.contour, constraint.a.vertex);
        const int vb = vars.var(constraint.b.contour, constraint.b.vertex);
        Equation u;
        u.kind = EqKind::CoincidentU;
        u.a = va;
        u.b = vb;
        u.cid = constraint.id;
        push(u);
        Equation v = u;
        v.kind = EqKind::CoincidentV;
        push(v);
        return true;
    }
    case ConstraintKind::Horizontal:
    case ConstraintKind::Vertical:
    case ConstraintKind::Length: {
        const Profile& profile = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
        const int v0 = static_cast<int>(profile.vertexFromPoint(static_cast<size_t>(constraint.edge), false));
        const int v1 = static_cast<int>(profile.vertexFromPoint(static_cast<size_t>(constraint.edge), true));
        if (!vars.valid(constraint.a.contour, v0) || !vars.valid(constraint.a.contour, v1)) {
            error = "refers to an unavailable vertex";
            return false;
        }
        Equation e;
        e.kind = constraint.kind == ConstraintKind::Horizontal
                     ? EqKind::Horizontal
                     : (constraint.kind == ConstraintKind::Vertical ? EqKind::Vertical : EqKind::Length);
        e.a = vars.var(constraint.a.contour, v0);
        e.b = vars.var(constraint.a.contour, v1);
        e.target = constraint.value;
        e.cid = constraint.id;
        push(e);
        return true;
    }
    case ConstraintKind::Symmetry:
    case ConstraintKind::Parallel:
    case ConstraintKind::Perpendicular:
    case ConstraintKind::EqualLength:
    case ConstraintKind::Angle: {
        auto endpoints = [&](const PointRef& point, int edgeIndex, int& v0, int& v1) {
            const Profile& profile = sketch.profiles[static_cast<size_t>(point.contour)];
            const size_t edge = static_cast<size_t>(edgeIndex);
            v0 = static_cast<int>(profile.vertexFromPoint(edge, false));
            v1 = static_cast<int>(profile.vertexFromPoint(edge, true));
            return vars.valid(point.contour, v0) && vars.valid(point.contour, v1);
        };
        int a0 = 0, a1 = 0, b0 = 0, b1 = 0;
        if (!endpoints(constraint.a, constraint.edge, a0, a1) ||
            !endpoints(constraint.b, constraint.edgeB, b0, b1)) {
            error = "refers to an unavailable vertex";
            return false;
        }
        Equation e;
        e.kind = constraint.kind == ConstraintKind::Parallel
                     ? EqKind::Parallel
                     : (constraint.kind == ConstraintKind::Perpendicular
                            ? EqKind::Perpendicular
                            : (constraint.kind == ConstraintKind::EqualLength ? EqKind::EqualLength
                                                                              : EqKind::Angle));
        e.a = vars.var(constraint.a.contour, a0);
        e.b = vars.var(constraint.a.contour, a1);
        e.c = vars.var(constraint.b.contour, b0);
        e.d = vars.var(constraint.b.contour, b1);
        if (constraint.kind==ConstraintKind::Symmetry) {
            e.cid=constraint.id;
            e.kind=EqKind::Bisector;
            push(e);
            e.kind=EqKind::Perpendicular;
        }
        e.target = constraint.kind == ConstraintKind::Angle ? constraint.value * kDegToRad : 0.0;
        e.cid = constraint.id;
        push(e);
        return true;
    }
    case ConstraintKind::Radius: {
        const int radius = vars.radiusVar(constraint.a.contour);
        if (radius < 0) {
            error = "refers to an unavailable circle radius";
            return false;
        }
        Equation e;
        e.kind = EqKind::Radius;
        e.r1 = radius;
        e.target = constraint.value;
        e.cid = constraint.id;
        push(e);
        return true;
    }
    case ConstraintKind::Concentric: {
        if (!vars.valid(constraint.a.contour, 0) || !vars.valid(constraint.b.contour, 0)) {
            error = "refers to an unavailable circle center";
            return false;
        }
        const int ca = vars.var(constraint.a.contour, 0);
        const int cb = vars.var(constraint.b.contour, 0);
        Equation u;
        u.kind = EqKind::CoincidentU;
        u.a = ca;
        u.b = cb;
        u.cid = constraint.id;
        push(u);
        Equation v = u;
        v.kind = EqKind::CoincidentV;
        push(v);
        return true;
    }
    case ConstraintKind::Tangent: {
        const Profile& first = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
        const Profile& second = sketch.profiles[static_cast<size_t>(constraint.b.contour)];
        if (first.radius > 0.0 && second.radius > 0.0) {
            const int ra = vars.radiusVar(constraint.a.contour);
            const int rb = vars.radiusVar(constraint.b.contour);
            if (!vars.valid(constraint.a.contour, 0) || !vars.valid(constraint.b.contour, 0) || ra < 0 ||
                rb < 0) {
                error = "refers to an unavailable circle";
                return false;
            }
            Equation e;
            e.kind = EqKind::TangentCircleCircle;
            e.a = vars.var(constraint.a.contour, 0);
            e.b = vars.var(constraint.b.contour, 0);
            e.r1 = ra;
            e.r2 = rb;
            e.cid = constraint.id;
            push(e);
            return true;
        }
        const size_t edge = static_cast<size_t>(constraint.edge);
        const int v0 = static_cast<int>(first.vertexFromPoint(edge, false));
        const int v1 = static_cast<int>(first.vertexFromPoint(edge, true));
        const int radius = vars.radiusVar(constraint.b.contour);
        if (!vars.valid(constraint.a.contour, v0) || !vars.valid(constraint.a.contour, v1) ||
            !vars.valid(constraint.b.contour, 0) || radius < 0) {
            error = "refers to an unavailable vertex or circle";
            return false;
        }
        Equation e;
        e.kind = EqKind::TangentLineCircle;
        e.a = vars.var(constraint.a.contour, v0);
        e.b = vars.var(constraint.a.contour, v1);
        e.c = vars.var(constraint.b.contour, 0);
        e.r1 = radius;
        e.cid = constraint.id;
        push(e);
        return true;
    }
    default:
        error = "Unknown constraint kind";
        return false;
    }
}

EquationSet buildEquations(const Sketch& sketch, const Vars& vars) {
    EquationSet out;
    out.equations.reserve(sketch.constraints.size() * 2);
    for (const auto& constraint : sketch.constraints) {
        std::string error;
        if (!appendEquations(sketch, vars, constraint, out.equations, error)) {
            out.ok = false;
            out.badId = constraint.id;
            out.message = "Existing constraint #" + std::to_string(constraint.id) + " is invalid: " + error;
            return out;
        }
    }
    return out;
}

double evalEquation(const Equation& equation, const double* x) {
    auto pointVector = [&](int p, int q, double& dx, double& dy) {
        dx = x[static_cast<size_t>(q)] - x[static_cast<size_t>(p)];
        dy = x[static_cast<size_t>(q) + 1] - x[static_cast<size_t>(p) + 1];
    };
    switch (equation.kind) {
    case EqKind::MidU:
    case EqKind::MidV: {
        int k=equation.kind==EqKind::MidV;
        return (x[equation.a+k]+x[equation.b+k])/2-x[equation.c+k];
    }
    case EqKind::Bisector:
        return signedLineDistance(x[equation.c],x[equation.c+1],x[equation.d],x[equation.d+1],
            (x[equation.a]+x[equation.b])/2,(x[equation.a+1]+x[equation.b+1])/2);
    case EqKind::CoincidentU: return x[equation.a] - x[equation.b];
    case EqKind::CoincidentV: return x[equation.a + 1] - x[equation.b + 1];
    case EqKind::Horizontal: return x[equation.b + 1] - x[equation.a + 1];
    case EqKind::Vertical: return x[equation.b] - x[equation.a];
    case EqKind::Length: {
        const double dx = x[equation.b] - x[equation.a];
        const double dy = x[equation.b + 1] - x[equation.a + 1];
        return std::hypot(dx, dy) - equation.target;
    }
    case EqKind::Parallel:
    case EqKind::Perpendicular:
    case EqKind::Angle: {
        double d1x = 0.0, d1y = 0.0, d2x = 0.0, d2y = 0.0;
        pointVector(equation.a, equation.b, d1x, d1y);
        pointVector(equation.c, equation.d, d2x, d2y);
        return directionResidual(equation.kind == EqKind::Parallel, equation.kind == EqKind::Perpendicular,
                                 equation.target, d1x, d1y, d2x, d2y);
    }
    case EqKind::EqualLength: {
        double d1x = 0.0, d1y = 0.0, d2x = 0.0, d2y = 0.0;
        pointVector(equation.a, equation.b, d1x, d1y);
        pointVector(equation.c, equation.d, d2x, d2y);
        return std::hypot(d1x, d1y) - std::hypot(d2x, d2y);
    }
    case EqKind::Radius: return x[equation.r1] - equation.target;
    case EqKind::TangentLineCircle: {
        const double ax = x[equation.a], ay = x[equation.a + 1];
        const double bx = x[equation.b], by = x[equation.b + 1];
        const double cx = x[equation.c], cy = x[equation.c + 1];
        const double distance = signedLineDistance(ax, ay, bx, by, cx, cy);
        if (!std::isfinite(distance)) return 1.0;
        return std::abs(distance) - x[equation.r1];
    }
    case EqKind::TangentCircleCircle: {
        const double dx = x[equation.b] - x[equation.a];
        const double dy = x[equation.b + 1] - x[equation.a + 1];
        return std::hypot(dx, dy) - x[equation.r1] - x[equation.r2];
    }
    default: return 0.0;
    }
}

// ---------------------------------------------------------------------------
// Small dense symmetric positive definite solver (Cholesky)
// ---------------------------------------------------------------------------

bool choleskySolve(std::vector<double> matrix, const std::vector<double>& rhs, int m,
                   std::vector<double>& solution) {
    solution.assign(static_cast<size_t>(m), 0.0);
    if (m == 0) return true;
    const size_t rows = static_cast<size_t>(m);
    // In-place lower Cholesky factorisation.
    for (size_t i = 0; i < rows; ++i) {
        for (size_t j = 0; j <= i; ++j) {
            double sum = matrix[i * rows + j];
            for (size_t k = 0; k < j; ++k) sum -= matrix[i * rows + k] * matrix[j * rows + k];
            if (i == j) {
                if (!(sum > 0.0) || !std::isfinite(sum)) return false;
                matrix[i * rows + i] = std::sqrt(sum);
            } else {
                matrix[i * rows + j] = sum / matrix[j * rows + j];
            }
        }
    }
    // Forward substitution: L y = rhs.
    std::vector<double> y(rows, 0.0);
    for (size_t i = 0; i < rows; ++i) {
        double sum = rhs[i];
        for (size_t k = 0; k < i; ++k) sum -= matrix[i * rows + k] * y[k];
        y[i] = sum / matrix[i * rows + i];
    }
    // Back substitution: L^T x = y.
    for (size_t ii = rows; ii-- > 0;) {
        double sum = y[ii];
        for (size_t k = ii + 1; k < rows; ++k) sum -= matrix[k * rows + ii] * solution[k];
        solution[ii] = sum / matrix[ii * rows + ii];
        if (!std::isfinite(solution[ii])) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Equality-constrained projection (damped Gauss-Newton / SQP)
// ---------------------------------------------------------------------------

struct SolveOutcome {
    std::vector<double> x;  // final full variable vector (fixed variables keep xPref)
    bool finite = true;
    int iterations = 0;
};

// fixedMask[j] == true pins variable j to xPref[j].  The objective only covers
// the free variables.  eqs may be empty (xPref is returned untouched).
SolveOutcome solveEquations(const std::vector<Equation>& eqs, int n, const std::vector<double>& xPref,
                            const std::vector<bool>& fixedMask) {
    SolveOutcome out;
    out.x = xPref;
    const int m = static_cast<int>(eqs.size());
    if (m == 0 || n <= 0) {
        out.finite = true;
        return out;
    }

    std::vector<int> freeIndex(static_cast<size_t>(n), -1);
    std::vector<int> freeVars;
    freeVars.reserve(static_cast<size_t>(n));
    for (int j = 0; j < n; ++j) {
        if (j < static_cast<int>(fixedMask.size()) && fixedMask[static_cast<size_t>(j)]) continue;
        freeIndex[static_cast<size_t>(j)] = static_cast<int>(freeVars.size());
        freeVars.push_back(j);
    }
    const int nf = static_cast<int>(freeVars.size());
    if (nf == 0) {
        // Nothing can move: report the residual at the pinned configuration.
        for (const auto& eq : eqs) {
            const double value = evalEquation(eq, out.x.data());
            if (!std::isfinite(value)) out.finite = false;
        }
        return out;
    }

    const size_t rows = static_cast<size_t>(m);
    const size_t cols = static_cast<size_t>(nf);
    std::vector<double> x = xPref;
    std::vector<double> J(rows * cols, 0.0);
    std::vector<double> M(rows * rows, 0.0);
    std::vector<double> rhs(rows, 0.0);
    std::vector<double> lambda(rows, 0.0);
    std::vector<double> c(rows, 0.0);
    std::vector<double> d(cols, 0.0);
    std::vector<double> e(cols, 0.0);
    std::vector<double> xt(static_cast<size_t>(n), 0.0);
    std::vector<double> ct(rows, 0.0);

    double maxAbsX = 0.0;
    for (double value : x) maxAbsX = std::max(maxAbsX, std::abs(value));
    bool finite = true;
    int iter = 0;

    for (; iter < kMaxIterations; ++iter) {
        // Residual vector and dense Jacobian (free columns only).
        std::fill(J.begin(), J.end(), 0.0);
        for (int i = 0; i < m; ++i) {
            const Equation& eq = eqs[static_cast<size_t>(i)];
            c[static_cast<size_t>(i)] = evalEquation(eq, x.data());
            if (!std::isfinite(c[static_cast<size_t>(i)])) {
                finite = false;
                break;
            }
            const size_t row = static_cast<size_t>(i) * cols;
            auto addColumn = [&](int full, double value) {
                const int k = freeIndex[static_cast<size_t>(full)];
                if (k >= 0) J[row + static_cast<size_t>(k)] += value;
            };
            switch (eq.kind) {
            case EqKind::MidU:
            case EqKind::MidV: {
                int k=eq.kind==EqKind::MidV;
                addColumn(eq.a+k,0.5); addColumn(eq.b+k,0.5); addColumn(eq.c+k,-1);
                break;
            }
            case EqKind::Bisector: {
                const double dx=x[eq.d]-x[eq.c], dy=x[eq.d+1]-x[eq.c+1];
                const double len=std::max(1e-14,std::hypot(dx,dy));
                const double t=(((x[eq.a]+x[eq.b])/2-x[eq.c])*dx+((x[eq.a+1]+x[eq.b+1])/2-x[eq.c+1])*dy)/(len*len);
                for (int k=0;k<2;++k) {
                    double normal=(k ? dx : -dy)/len;
                    addColumn(eq.a+k,normal/2); addColumn(eq.b+k,normal/2);
                    addColumn(eq.c+k,(t-1)*normal); addColumn(eq.d+k,-t*normal);
                }
                break;
            }
            case EqKind::CoincidentU: addColumn(eq.a, 1.0); addColumn(eq.b, -1.0); break;
            case EqKind::CoincidentV: addColumn(eq.a + 1, 1.0); addColumn(eq.b + 1, -1.0); break;
            case EqKind::Horizontal: addColumn(eq.b + 1, 1.0); addColumn(eq.a + 1, -1.0); break;
            case EqKind::Vertical: addColumn(eq.b, 1.0); addColumn(eq.a, -1.0); break;
            case EqKind::Length: {
                const double dx = x[static_cast<size_t>(eq.b)] - x[static_cast<size_t>(eq.a)];
                const double dy = x[static_cast<size_t>(eq.b) + 1] - x[static_cast<size_t>(eq.a) + 1];
                const double len = std::hypot(dx, dy);
                double gx = 1.0, gy = 0.0;
                if (len > 1e-12) {
                    gx = dx / len;
                    gy = dy / len;
                }
                addColumn(eq.a, -gx);
                addColumn(eq.a + 1, -gy);
                addColumn(eq.b, gx);
                addColumn(eq.b + 1, gy);
                break;
            }
            case EqKind::Parallel:
            case EqKind::Perpendicular:
            case EqKind::Angle: {
                const double d1x = x[static_cast<size_t>(eq.b)] - x[static_cast<size_t>(eq.a)];
                const double d1y = x[static_cast<size_t>(eq.b) + 1] - x[static_cast<size_t>(eq.a) + 1];
                const double d2x = x[static_cast<size_t>(eq.d)] - x[static_cast<size_t>(eq.c)];
                const double d2y = x[static_cast<size_t>(eq.d) + 1] - x[static_cast<size_t>(eq.c) + 1];
                const double l1 = std::hypot(d1x, d1y);
                const double l2 = std::hypot(d2x, d2y);
                if (l1 > 1e-14 && l2 > 1e-14) {
                    // All three residuals are the wrapped angle to the nearest
                    // satisfying orientation, so their derivative is d(angle).
                    const double inv = 1.0 / (l1 * l2);
                    const double sn = (d1x * d2y - d1y * d2x) * inv;
                    const double cs = (d1x * d2x + d1y * d2y) * inv;
                    const double inv11 = 1.0 / (l1 * l1);
                    const double inv22 = 1.0 / (l2 * l2);
                    const double g1x = cs * (d2y * inv - sn * d1x * inv11) -
                                       sn * (d2x * inv - cs * d1x * inv11);
                    const double g1y = cs * (-d2x * inv - sn * d1y * inv11) -
                                       sn * (d2y * inv - cs * d1y * inv11);
                    const double g2x = cs * (-d1y * inv - sn * d2x * inv22) -
                                       sn * (d1x * inv - cs * d2x * inv22);
                    const double g2y = cs * (d1x * inv - sn * d2y * inv22) -
                                       sn * (d1y * inv - cs * d2y * inv22);
                    addColumn(eq.a, -g1x);
                    addColumn(eq.a + 1, -g1y);
                    addColumn(eq.b, g1x);
                    addColumn(eq.b + 1, g1y);
                    addColumn(eq.c, -g2x);
                    addColumn(eq.c + 1, -g2y);
                    addColumn(eq.d, g2x);
                    addColumn(eq.d + 1, g2y);
                }
                break;
            }
            case EqKind::EqualLength: {
                const double d1x = x[static_cast<size_t>(eq.b)] - x[static_cast<size_t>(eq.a)];
                const double d1y = x[static_cast<size_t>(eq.b) + 1] - x[static_cast<size_t>(eq.a) + 1];
                const double d2x = x[static_cast<size_t>(eq.d)] - x[static_cast<size_t>(eq.c)];
                const double d2y = x[static_cast<size_t>(eq.d) + 1] - x[static_cast<size_t>(eq.c) + 1];
                const double l1 = std::hypot(d1x, d1y);
                const double l2 = std::hypot(d2x, d2y);
                if (l1 > 1e-14) {
                    addColumn(eq.a, -d1x / l1);
                    addColumn(eq.a + 1, -d1y / l1);
                    addColumn(eq.b, d1x / l1);
                    addColumn(eq.b + 1, d1y / l1);
                }
                if (l2 > 1e-14) {
                    addColumn(eq.c, d2x / l2);
                    addColumn(eq.c + 1, d2y / l2);
                    addColumn(eq.d, -d2x / l2);
                    addColumn(eq.d + 1, -d2y / l2);
                }
                break;
            }
            case EqKind::Radius: addColumn(eq.r1, 1.0); break;
            case EqKind::TangentLineCircle: {
                const double ax = x[static_cast<size_t>(eq.a)], ay = x[static_cast<size_t>(eq.a) + 1];
                const double bx = x[static_cast<size_t>(eq.b)], by = x[static_cast<size_t>(eq.b) + 1];
                const double cx = x[static_cast<size_t>(eq.c)], cy = x[static_cast<size_t>(eq.c) + 1];
                const double dx = bx - ax, dy = by - ay, ex = cx - ax, ey = cy - ay;
                const double len = std::hypot(dx, dy);
                if (len > 1e-14) {
                    // residual = |signed distance| - r; the sign is taken from the
                    // current side so the absolute value stays smooth at tangency.
                    const double cross = dx * ey - dy * ex;
                    const double sd = cross / len;
                    const double q = sd / (len * len);
                    const double sign = sd >= 0.0 ? 1.0 : -1.0;
                    addColumn(eq.a, ((dy - ey) / len + q * dx) * sign);
                    addColumn(eq.a + 1, ((ex - dx) / len + q * dy) * sign);
                    addColumn(eq.b, (ey / len - q * dx) * sign);
                    addColumn(eq.b + 1, (-ex / len - q * dy) * sign);
                    addColumn(eq.c, (-dy / len) * sign);
                    addColumn(eq.c + 1, (dx / len) * sign);
                }
                addColumn(eq.r1, -1.0);
                break;
            }
            case EqKind::TangentCircleCircle: {
                const double dx = x[static_cast<size_t>(eq.b)] - x[static_cast<size_t>(eq.a)];
                const double dy = x[static_cast<size_t>(eq.b) + 1] - x[static_cast<size_t>(eq.a) + 1];
                const double len = std::hypot(dx, dy);
                // hypot() is not differentiable at zero distance.  Use a
                // deterministic pseudo-direction there so coincident centers
                // can still be separated instead of stalling.
                const double ux = len > 1e-14 ? dx / len : 1.0;
                const double uy = len > 1e-14 ? dy / len : 0.0;
                addColumn(eq.a, -ux);
                addColumn(eq.a + 1, -uy);
                addColumn(eq.b, ux);
                addColumn(eq.b + 1, uy);
                addColumn(eq.r1, -1.0);
                addColumn(eq.r2, -1.0);
                break;
            }
            }
        }
        if (!finite) break;

        // e = x_free - xPref_free (fixed coordinates never leave xPref).
        double squaredError = 0.0;
        for (int k = 0; k < nf; ++k) {
            const double value = x[static_cast<size_t>(freeVars[static_cast<size_t>(k)])] -
                                 xPref[static_cast<size_t>(freeVars[static_cast<size_t>(k)])];
            e[static_cast<size_t>(k)] = value;
            squaredError += value * value;
        }
        const double objective = 0.5 * squaredError;

        // rhs = c - J e
        for (int i = 0; i < m; ++i) {
            double sum = c[static_cast<size_t>(i)];
            const size_t row = static_cast<size_t>(i) * cols;
            for (int k = 0; k < nf; ++k) sum -= J[row + static_cast<size_t>(k)] * e[static_cast<size_t>(k)];
            rhs[static_cast<size_t>(i)] = sum;
        }

        // M = J J^T + delta I
        double trace = 0.0;
        for (int i = 0; i < m; ++i) {
            const size_t ri = static_cast<size_t>(i) * cols;
            for (int j = 0; j <= i; ++j) {
                const size_t rj = static_cast<size_t>(j) * cols;
                double sum = 0.0;
                for (int k = 0; k < nf; ++k)
                    sum += J[ri + static_cast<size_t>(k)] * J[rj + static_cast<size_t>(k)];
                M[static_cast<size_t>(i) * rows + static_cast<size_t>(j)] = sum;
                M[static_cast<size_t>(j) * rows + static_cast<size_t>(i)] = sum;
            }
            trace += M[static_cast<size_t>(i) * rows + static_cast<size_t>(i)];
        }
        const double delta = kSolverReg * std::max(1.0, trace / static_cast<double>(std::max(1, m)));
        for (int i = 0; i < m; ++i) M[static_cast<size_t>(i) * rows + static_cast<size_t>(i)] += delta;

        bool solved = choleskySolve(M, rhs, m, lambda);
        for (int attempt = 0; attempt < 8 && !solved; ++attempt) {
            std::vector<double> boosted = M;
            const double extra = delta * std::pow(100.0, static_cast<double>(attempt + 1));
            for (int i = 0; i < m; ++i) boosted[static_cast<size_t>(i) * rows + static_cast<size_t>(i)] += extra;
            solved = choleskySolve(boosted, rhs, m, lambda);
        }
        if (!solved) break;

        // d = -e - J^T lambda
        for (int k = 0; k < nf; ++k) d[static_cast<size_t>(k)] = -e[static_cast<size_t>(k)];
        for (int i = 0; i < m; ++i) {
            const double li = lambda[static_cast<size_t>(i)];
            if (li == 0.0) continue;
            const size_t row = static_cast<size_t>(i) * cols;
            for (int k = 0; k < nf; ++k) d[static_cast<size_t>(k)] -= J[row + static_cast<size_t>(k)] * li;
        }
        double maxStep = 0.0;
        double squaredStep = 0.0;
        for (int k = 0; k < nf; ++k) {
            if (!std::isfinite(d[static_cast<size_t>(k)])) {
                finite = false;
                break;
            }
            maxStep = std::max(maxStep, std::abs(d[static_cast<size_t>(k)]));
            squaredStep += d[static_cast<size_t>(k)] * d[static_cast<size_t>(k)];
        }
        if (!finite) break;
        // Stationary point reached (feasible optimum or stalled conflict).
        if (maxStep <= 1e-12 * (1.0 + maxAbsX)) {
            ++iter;
            break;
        }

        // Exact l1 merit: f(x) + rho ||c(x)||_1, rho > ||lambda||_inf.
        double maxLambda = 0.0, norm1 = 0.0, lambdaDotC = 0.0;
        for (int i = 0; i < m; ++i) {
            maxLambda = std::max(maxLambda, std::abs(lambda[static_cast<size_t>(i)]));
            norm1 += std::abs(c[static_cast<size_t>(i)]);
            lambdaDotC += lambda[static_cast<size_t>(i)] * c[static_cast<size_t>(i)];
        }
        const double rho = std::max(1.0, 2.0 * maxLambda + 1.0);
        const double merit = objective + rho * norm1;
        const double slope = -squaredStep + lambdaDotC - rho * norm1;

        // Backtracking line search.
        double alpha = 1.0;
        bool accepted = false;
        for (int backtrack = 0; backtrack < kMaxBacktracks; ++backtrack) {
            xt = x;
            for (int k = 0; k < nf; ++k)
                xt[static_cast<size_t>(freeVars[static_cast<size_t>(k)])] +=
                    alpha * d[static_cast<size_t>(k)];
            double trialNorm1 = 0.0;
            bool trialFinite = true;
            for (int i = 0; i < m; ++i) {
                const double value = evalEquation(eqs[static_cast<size_t>(i)], xt.data());
                if (!std::isfinite(value)) {
                    trialFinite = false;
                    break;
                }
                ct[static_cast<size_t>(i)] = value;
                trialNorm1 += std::abs(value);
            }
            if (trialFinite) {
                double trialError = 0.0;
                for (int k = 0; k < nf; ++k) {
                    const double value =
                        xt[static_cast<size_t>(freeVars[static_cast<size_t>(k)])] -
                        xPref[static_cast<size_t>(freeVars[static_cast<size_t>(k)])];
                    trialError += value * value;
                }
                const double trialMerit = 0.5 * trialError + rho * trialNorm1;
                if (trialMerit <= merit + 1e-4 * alpha * slope || trialMerit < merit) {
                    x.swap(xt);
                    for (double value : x) maxAbsX = std::max(maxAbsX, std::abs(value));
                    accepted = true;
                    break;
                }
            }
            alpha *= 0.5;
        }
        if (!accepted) break;
    }

    for (double value : x) {
        if (!std::isfinite(value)) {
            finite = false;
            break;
        }
    }
    out.x = std::move(x);
    out.finite = finite;
    out.iterations = iter;
    return out;
}

// ---------------------------------------------------------------------------
// Trial verification (geometry validity + constraint satisfaction)
// ---------------------------------------------------------------------------

// Validates the trial geometry (Sketch::validate covers degenerate edges,
// invalid arcs, structural constraint rules, ...) and then checks every
// constraint residual.  Returns Ok, InvalidGeometry or Conflict; violatedIds is
// filled with the constraints whose residual exceeds kAcceptTol.
Code verifyTrial(Sketch& trial, std::vector<int>& violatedIds, std::string& geometryError) {
    violatedIds.clear();
    geometryError.clear();
    try {
        trial.validate();
    } catch (const std::exception& error) {
        geometryError = error.what();
        if (geometryError.empty()) geometryError = "invalid geometry";
        return Code::InvalidGeometry;
    } catch (...) {
        geometryError = "invalid geometry";
        return Code::InvalidGeometry;
    }
    for (const auto& constraint : trial.constraints) {
        const double residual = constraintResidual(trial, constraint);
        if (!(residual <= kAcceptTol)) violatedIds.push_back(constraint.id);
    }
    return violatedIds.empty() ? Code::Ok : Code::Conflict;
}

// Existing constraints that refer to the same edge / vertices as a new
// constraint; used to explain a rejection caused by degenerate geometry.
std::vector<int> relatedToConstraint(const Sketch& sketch, const Constraint& added) {
    std::vector<int> ids;
    if (added.kind != ConstraintKind::Coincident) {
        const bool addedSecond = usesSecondContour(added.kind);
        const bool addedEdge = constraintUsesEdge(sketch, added);
        for (const auto& constraint : sketch.constraints) {
            if (constraint.kind == ConstraintKind::Coincident) continue;
            const bool existingSecond = usesSecondContour(constraint.kind);
            const bool existingEdge = constraintUsesEdge(sketch, constraint);
            bool hit = false;
            if (addedEdge && existingEdge) {
                hit = (constraint.a.contour == added.a.contour && constraint.edge == added.edge) ||
                      (addedSecond && constraint.a.contour == added.b.contour &&
                       constraint.edge == added.edgeB) ||
                      (existingSecond && constraint.b.contour == added.a.contour &&
                       constraint.edgeB == added.edge) ||
                      (addedSecond && existingSecond && constraint.b.contour == added.b.contour &&
                       constraint.edgeB == added.edgeB);
            }
            if (!hit && (touchesContour(constraint, added.a.contour) ||
                         (addedSecond && touchesContour(constraint, added.b.contour))))
                hit = true;  // circle-based reference: sharing a contour is enough
            if (hit) ids.push_back(constraint.id);
        }
        return ids;
    }
    const int contoura = added.a.contour, vertexa = added.a.vertex;
    const int contourb = added.b.contour, vertexb = added.b.vertex;
    auto touches = [&](int contour, int vertex) {
        return (contour == contoura && vertex == vertexa) || (contour == contourb && vertex == vertexb);
    };
    for (const auto& constraint : sketch.constraints) {
        bool hit = false;
        if (constraint.kind == ConstraintKind::Coincident) {
            hit = touches(constraint.a.contour, constraint.a.vertex) ||
                  touches(constraint.b.contour, constraint.b.vertex);
        } else if (validateConstraint(sketch, constraint).ok() &&
                   (constraint.a.contour == contoura || constraint.a.contour == contourb)) {
            const Profile& profile = sketch.profiles[static_cast<size_t>(constraint.a.contour)];
            const size_t edge = static_cast<size_t>(constraint.edge);
            const int v0 = static_cast<int>(profile.vertexFromPoint(edge, false));
            const int v1 = static_cast<int>(profile.vertexFromPoint(edge, true));
            hit = touches(constraint.a.contour, v0) || touches(constraint.a.contour, v1);
        }
        if (hit) ids.push_back(constraint.id);
    }
    return ids;
}

// Existing constraints that reference the vertex being dragged (or, failing
// that, any constraint on the same contour); used to blame a failed editPoint.
std::vector<int> touchingConstraintsAtVertex(const Sketch& sketch, int contour, int vertex) {
    std::vector<int> ids;
    for (const auto& constraint : sketch.constraints) {
        bool hit = false;
        if (constraint.kind == ConstraintKind::Coincident) {
            hit = (constraint.a.contour == contour && constraint.a.vertex == vertex) ||
                  (constraint.b.contour == contour && constraint.b.vertex == vertex);
        } else if (validateConstraint(sketch, constraint).ok()) {
            auto touchesOn = [&](const PointRef& point, int edgeIndex, bool usesEdge) {
                if (point.contour != contour) return false;
                if (!usesEdge) return point.vertex == vertex;  // centre refs use vertex 0; Midpoint b uses b.vertex
                const Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
                const size_t edge = static_cast<size_t>(edgeIndex);
                const int v0 = static_cast<int>(profile.vertexFromPoint(edge, false));
                const int v1 = static_cast<int>(profile.vertexFromPoint(edge, true));
                return v0 == vertex || v1 == vertex;
            };
            hit = touchesOn(constraint.a, constraint.edge, constraintUsesEdge(sketch, constraint));
            if (!hit && usesSecondContour(constraint.kind)) {
                const bool secondUsesEdge = constraint.kind != ConstraintKind::Midpoint && constraint.kind != ConstraintKind::Concentric &&
                                            constraint.kind != ConstraintKind::Radius &&
                                            constraint.kind != ConstraintKind::Tangent;
                hit = touchesOn(constraint.b, constraint.edgeB, secondUsesEdge);
            }
        }
        if (hit) ids.push_back(constraint.id);
    }
    if (ids.empty()) {
        for (const auto& constraint : sketch.constraints) {
            if (touchesContour(constraint, contour)) ids.push_back(constraint.id);
        }
    }
    return ids;
}

const char* kindSymbol(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Midpoint: return "Mid";
    case ConstraintKind::Symmetry: return "Sym";
    case ConstraintKind::Coincident: return "●";
    case ConstraintKind::Horizontal: return "H";
    case ConstraintKind::Vertical: return "V";
    case ConstraintKind::Length: return "L";
    case ConstraintKind::Parallel: return "//";
    case ConstraintKind::Perpendicular: return "⊥";
    case ConstraintKind::EqualLength: return "=";
    case ConstraintKind::Concentric: return "⊙";
    case ConstraintKind::Tangent: return "T";
    case ConstraintKind::Angle: return "∠";
    case ConstraintKind::Radius: return "R";
    default: return "?";
    }
}

std::string involvedSummary(const Sketch& sketch, const std::vector<int>& involved) {
    std::string text;
    for (int id : involved) {
        for (const auto& c : sketch.constraints) {
            if (c.id != id) continue;
            if (!text.empty()) text += ", ";
            text += "#" + std::to_string(id) + " " + kindLabel(c.kind) + "(" +
                    kindLabelCn(c.kind) + " " + kindSymbol(c.kind) + ")";
            if (c.kind == ConstraintKind::Length || c.kind == ConstraintKind::Radius ||
                c.kind == ConstraintKind::Angle)
                text += " value=" + std::to_string(c.value);
            break;
        }
    }
    if (text.empty()) text = "新添加的约束本身";
    return text;
}

// Recognises an axis-aligned closed rectangle within a small tolerance.
// Profile::rectangleShape() compares coordinates bitwise, which solver-produced
// geometry (constraints satisfied to ~1e-12, not bit-identical) cannot
// guarantee; normalising such a profile before resizeElement() preserves the
// rectangle-aware resizing behaviour after a constrained drag.
bool axisAlignedRectangle(const Profile& profile, double tolerance = 1e-7) {
    if (profile.radius > 0.0 || profile.chain.size() != 4 || !profile.closed()) return false;
    for (const auto& segment : profile.chain)
        if (segment.through.has_value() || segment.splineLike() || segment.restart.has_value())
            return false;
    const double width = profile.chain[1].end.u - profile.start.u;
    const double height = profile.chain[1].end.v - profile.start.v;
    if (!(std::abs(width) > tolerance) || !(std::abs(height) > tolerance)) return false;
    return std::abs(profile.start.v - profile.chain[0].end.v) <= tolerance &&
           std::abs(profile.chain[0].end.u - profile.chain[1].end.u) <= tolerance &&
           std::abs(profile.chain[1].end.v - profile.chain[2].end.v) <= tolerance &&
           std::abs(profile.chain[2].end.u - profile.start.u) <= tolerance;
}

// A Coincident (or any solved equality) that closes the loop of an open chain
// makes Profile::closed() true: the trailing vertex then aliases vertex 0
// (vertexCount shrinks by one).  The closing Coincident is implied by the
// closed-chain topology, so it is absorbed: references to the old trailing
// vertex are rewritten to vertex 0 and constraints that became trivial
// (self-coincidences) are dropped.
void normalizeClosedSeam(Sketch& trial, int contour) {
    const Profile& profile = trial.profiles[static_cast<size_t>(contour)];
    const int last = static_cast<int>(profile.chain.size());
    std::vector<Constraint> kept;
    kept.reserve(trial.constraints.size());
    for (auto constraint : trial.constraints) {
        if (constraint.kind == ConstraintKind::Coincident) {
            if (constraint.a.contour == contour && constraint.a.vertex == last) constraint.a.vertex = 0;
            if (constraint.b.contour == contour && constraint.b.vertex == last) constraint.b.vertex = 0;
            if (constraint.a.contour == constraint.b.contour && constraint.a.vertex == constraint.b.vertex)
                continue;  // now implied by the closed seam
        } else {
            // The generic vertex references of edge-based constraints only have
            // to stay in range; the old trailing vertex now aliases vertex 0.
            const int count = static_cast<int>(profile.vertexCount());
            if (constraint.a.contour == contour && constraint.a.vertex >= count) constraint.a.vertex = 0;
            if (usesSecondContour(constraint.kind) && constraint.b.contour == contour &&
                constraint.b.vertex >= count)
                constraint.b.vertex = 0;
        }
        kept.push_back(constraint);
    }
    trial.constraints = std::move(kept);
}

// ---------------------------------------------------------------------------
// add() helpers
// ---------------------------------------------------------------------------

// Unordered comparison of the two (contour, edge) references of two-edge kinds.
bool sameEdgePair(const Constraint& x, const Constraint& y) {
    const bool direct = x.a.contour == y.a.contour && x.edge == y.edge &&
                        x.b.contour == y.b.contour && x.edgeB == y.edgeB;
    const bool swapped = x.a.contour == y.b.contour && x.edge == y.edgeB &&
                         x.b.contour == y.a.contour && x.edgeB == y.edge;
    return direct || swapped;
}

// Unordered comparison of two circle contours (Concentric / circle-circle Tangent).
bool sameContourPair(const Constraint& x, const Constraint& y) {
    return (x.a.contour == y.a.contour && x.b.contour == y.b.contour) ||
           (x.a.contour == y.b.contour && x.b.contour == y.a.contour);
}

// Tangent references: a line edge followed by a circle, or an unordered pair of
// circles (edges are ignored for circle-circle tangency).
bool tangentSameReference(const Sketch& sketch, const Constraint& x, const Constraint& y) {
    const bool xCircles = sketch.profiles[static_cast<size_t>(x.a.contour)].radius > 0.0 &&
                          sketch.profiles[static_cast<size_t>(x.b.contour)].radius > 0.0;
    const bool yCircles = sketch.profiles[static_cast<size_t>(y.a.contour)].radius > 0.0 &&
                          sketch.profiles[static_cast<size_t>(y.b.contour)].radius > 0.0;
    if (xCircles != yCircles) return false;
    if (xCircles) return sameContourPair(x, y);
    return x.a.contour == y.a.contour && x.edge == y.edge && x.b.contour == y.b.contour;
}

// Checks the new constraint against equivalent / contradictory accepted ones.
// Fills duplicateIds for equivalent constraints (including trivial self
// references) and conflictIds for same-reference constraints with a different
// driving value (Length, Angle, multiple Radius).
void classifyAgainstExisting(const Sketch& sketch, const Constraint& added, std::vector<int>& duplicateIds,
                             std::vector<int>& conflictIds) {
    duplicateIds.clear();
    conflictIds.clear();
    if (added.kind == ConstraintKind::Coincident && sameVertex(added.a, added.b)) return;
    for (const auto& constraint : sketch.constraints) {
        if (constraint.kind != added.kind) continue;
        switch (added.kind) {
        case ConstraintKind::Midpoint:
        case ConstraintKind::Symmetry:
            if (constraint.a.contour==added.a.contour && constraint.edge==added.edge &&
                constraint.b.contour==added.b.contour && (added.kind==ConstraintKind::Midpoint ?
                constraint.b.vertex==added.b.vertex : constraint.edgeB==added.edgeB)) duplicateIds.push_back(constraint.id);
            break;
        case ConstraintKind::Coincident: {
            const bool same = (sameVertex(constraint.a, added.a) && sameVertex(constraint.b, added.b)) ||
                              (sameVertex(constraint.a, added.b) && sameVertex(constraint.b, added.a));
            if (same) duplicateIds.push_back(constraint.id);
            break;
        }
        case ConstraintKind::Horizontal:
        case ConstraintKind::Vertical:
            if (constraint.a.contour == added.a.contour && constraint.edge == added.edge)
                duplicateIds.push_back(constraint.id);
            break;
        case ConstraintKind::Length:
            if (constraint.a.contour == added.a.contour && constraint.edge == added.edge) {
                const double scale = std::max({1.0, std::abs(constraint.value), std::abs(added.value)});
                if (std::abs(constraint.value - added.value) <= 1e-9 * scale)
                    duplicateIds.push_back(constraint.id);
                else
                    conflictIds.push_back(constraint.id);
            }
            break;
        case ConstraintKind::Parallel:
        case ConstraintKind::Perpendicular:
        case ConstraintKind::EqualLength:
            if (sameEdgePair(constraint, added)) duplicateIds.push_back(constraint.id);
            break;
        case ConstraintKind::Angle:
            if (sameEdgePair(constraint, added)) {
                const double scale = std::max({1.0, std::abs(constraint.value), std::abs(added.value)});
                if (std::abs(constraint.value - added.value) <= 1e-9 * scale)
                    duplicateIds.push_back(constraint.id);
                else
                    conflictIds.push_back(constraint.id);
            }
            break;
        case ConstraintKind::Radius:
            // A second Radius on the same circle is a duplicate reference, even
            // when it names a different value (one circle has one radius).
            if (constraint.a.contour == added.a.contour) duplicateIds.push_back(constraint.id);
            break;
        case ConstraintKind::Concentric:
            if (sameContourPair(constraint, added)) duplicateIds.push_back(constraint.id);
            break;
        case ConstraintKind::Tangent:
            if (validateConstraint(sketch, constraint).ok() &&
                tangentSameReference(sketch, constraint, added))
                duplicateIds.push_back(constraint.id);
            break;
        default: break;
        }
    }
}

// Expands a set of contours to every contour coupled to them through an
// accepted multi-contour constraint.  Used to blame constraints that are only
// indirectly responsible for a failed add / edit (for example a fixed span
// that keeps two welded circle centers apart).
void expandBlameContours(const Sketch& sketch, std::vector<int>& contours) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& constraint : sketch.constraints) {
            if (!usesSecondContour(constraint.kind)) continue;
            bool touches = false;
            for (int contour : contours) {
                if (touchesContour(constraint, contour)) {
                    touches = true;
                    break;
                }
            }
            if (!touches) continue;
            for (int contour : {constraint.a.contour, constraint.b.contour}) {
                if (std::find(contours.begin(), contours.end(), contour) == contours.end()) {
                    contours.push_back(contour);
                    changed = true;
                }
            }
        }
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------

namespace detail {
Analysis failedAnalysis(Analysis partial) {
    partial.analysisFailed = true;
    partial.rank = 0;
    partial.remainingDof = 0;
    partial.overConstrained = false;
    partial.violated.clear();
    return partial;
}

std::vector<int> constraintsTouchingVertex(const Sketch& sketch, int contour, int vertex) {
    return touchingConstraintsAtVertex(sketch, contour, vertex);
}
}  // namespace detail

Result add(Sketch& sketch, const Constraint& input) {
    // 1. Reference / type validation of the new constraint before anything else.
    const RefCheck check = validateConstraint(sketch, input);
    if (!check.ok()) return {check.code, 0, {}, check.message};
    if (input.id < 0) return {Code::InvalidReference, 0, {}, "Constraint id must not be negative"};

    Constraint added = input;
    int proposedId = added.id;
    if (proposedId == 0) {
        int maxId = 0;
        for (const auto& constraint : sketch.constraints) maxId = std::max(maxId, constraint.id);
        if (maxId == std::numeric_limits<int>::max())
            return {Code::Conflict, 0, {}, "No constraint id is available"};
        proposedId = maxId + 1;
        added.id = proposedId;
    } else {
        for (const auto& constraint : sketch.constraints) {
            if (constraint.id == proposedId)
                return {Code::Duplicate, 0, {proposedId},
                        "Constraint id #" + std::to_string(proposedId) + " is already in use"};
        }
    }

    // 2. Trivial self references, equivalent duplicates and directly
    //    contradictory constraints on the same reference.
    std::vector<int> duplicateIds, conflictIds;
    if (added.kind == ConstraintKind::Coincident && sameVertex(added.a, added.b))
        return {Code::Duplicate, 0, {},
                "Coincident constraint refers to the same point twice; it is trivially satisfied"};
    auto sameEdgeSelf = [](const Constraint& c) {
        return c.a.contour == c.b.contour && c.edge == c.edgeB;
    };
    if ((added.kind == ConstraintKind::Parallel || added.kind == ConstraintKind::EqualLength) &&
        sameEdgeSelf(added))
        return {Code::Duplicate, 0, {},
                std::string(kindLabel(added.kind)) +
                    " constraint refers to the same edge twice; it is trivially satisfied"};
    if (added.kind == ConstraintKind::Perpendicular && sameEdgeSelf(added))
        return {Code::Conflict, 0, {proposedId},
                "Perpendicular constraint cannot hold between an edge and itself"};
    if (added.kind == ConstraintKind::Angle && sameEdgeSelf(added))
        return {Code::Conflict, 0, {proposedId},
                "Angle constraint cannot hold between an edge and itself (the angle is 0 degrees)"};
    if (added.kind == ConstraintKind::Concentric && added.a.contour == added.b.contour) {
        std::vector<int> involved;
        for (const auto& constraint : sketch.constraints)
            if (constraint.kind == ConstraintKind::Concentric && constraint.a.contour == added.a.contour)
                involved.push_back(constraint.id);
        return {Code::Duplicate, 0, involved,
                "Concentric constraint refers to the same circle twice; it is trivially satisfied"};
    }
    if (added.kind == ConstraintKind::Tangent && added.a.contour == added.b.contour) {
        std::vector<int> involved;
        for (const auto& constraint : sketch.constraints)
            if (touchesContour(constraint, added.a.contour)) involved.push_back(constraint.id);
        addUnique(involved, proposedId);
        return {Code::Conflict, 0, involved,
                "Tangent constraint cannot make a circle externally tangent to itself"};
    }

    classifyAgainstExisting(sketch, added, duplicateIds, conflictIds);
    if (!duplicateIds.empty())
        return {Code::Duplicate, 0, duplicateIds,
                "Equivalent " + std::string(kindLabel(added.kind)) + " constraint already exists (id " +
                    idList(duplicateIds) + ")"};
    if (!conflictIds.empty()) {
        std::vector<int> involved = conflictIds;
        addUnique(involved, proposedId);
        if (added.kind == ConstraintKind::Length)
            return {Code::Conflict, 0, involved,
                    "Length constraint #" + std::to_string(proposedId) + " on contour " +
                        std::to_string(added.a.contour) + " edge " + std::to_string(added.edge) +
                        " conflicts with the existing length constraint (id " + idList(conflictIds) +
                        ") 长度数值与已有 Length(长度 L) 约束冲突（冲突约束 id: " + idList(conflictIds) + "）"};
        std::string detail =
            std::string(kindLabel(added.kind)) + "(" + kindLabelCn(added.kind) + " " + kindSymbol(added.kind) +
            ") 约束 #" +
            std::to_string(proposedId) + " 与已有约束冲突（冲突约束 id: " + idList(conflictIds) +
            "；新约束 id: #" + std::to_string(proposedId) + "）：";
        return {Code::Conflict, 0, involved,
                std::string(kindLabel(added.kind)) + " constraint #" + std::to_string(proposedId) +
                    " conflicts with the existing " + kindLabel(added.kind) + " constraint (id " +
                    idList(conflictIds) + ") " + detail};
    }

    // 3. Work on a copy.  Geometry and constraint list only change on success.
    Sketch trial = sketch;
    trial.constraints.push_back(added);
    // Chains with at least two edges that are open before the solve may close
    // during it (directly through a seam Coincident or indirectly through
    // shared coincidences); remember them so their seam can be normalised.
    std::vector<bool> openBefore(sketch.profiles.size(), false);
    for (size_t c = 0; c < sketch.profiles.size(); ++c) {
        const Profile& profile = sketch.profiles[c];
        openBefore[c] = profile.radius <= 0.0 && profile.chain.size() >= 2 && !profile.closed();
    }

    Vars vars;
    vars.build(trial);
    const EquationSet set = buildEquations(trial, vars);
    if (!set.ok) return {Code::InvalidReference, 0, {set.badId}, set.message};

    const std::vector<double> xPref = readGeometry(trial, vars);
    std::vector<int> residualIds;
    std::string geometryError;
    Code verdict = Code::InvalidGeometry;
    bool applied = false;

    auto trySolve = [&](const std::vector<bool>& fixedMask) {
        applied = false;
        verdict = Code::InvalidGeometry;
        residualIds.clear();
        geometryError.clear();
        const SolveOutcome outcome = solveEquations(set.equations, vars.total, xPref, fixedMask);
        Sketch attempt = sketch;
        attempt.constraints.push_back(added);
        if (!outcome.finite || !writeGeometry(attempt, vars, outcome.x)) {
            geometryError = "the solved geometry could not be applied";
            return false;
        }
        for (size_t c = 0; c < attempt.profiles.size(); ++c) {
            if (openBefore[c] && attempt.profiles[c].closed())
                normalizeClosedSeam(attempt, static_cast<int>(c));
        }
        applied = true;
        std::vector<int> attempted;
        std::string error;
        const Code result = verifyTrial(attempt, attempted, error);
        trial = std::move(attempt);
        residualIds = std::move(attempted);
        geometryError = std::move(error);
        verdict = result;
        return result == Code::Ok;
    };

    bool success = trySolve({});
    // A Newton step on a new Tangency may drive a circle radius non-positive
    // (for example externally tangent circles that start concentric or deeply
    // overlapping).  Retry with the radii pinned to the preferred geometry so
    // the centers can move instead.
    std::vector<bool> pinRadii(static_cast<size_t>(vars.total), false);
    bool anyRadius = false;
    for (size_t c = 0; c < vars.radius.size(); ++c) {
        if (vars.radius[c] >= 0) {
            pinRadii[static_cast<size_t>(vars.radius[c])] = true;
            anyRadius = true;
        }
    }
    if (!success && anyRadius) success = trySolve(pinRadii);
    if (success) {
        sketch = std::move(trial);
        return {Code::Ok, proposedId, {}, ""};
    }

    // Failure: explain which constraints are involved.  Residual offenders come
    // first; constraints on the same contour(s) are added as context because an
    // infeasible (linearly dependent) system may not move the geometry at all,
    // in which case only the new constraint shows a non-zero residual.
    std::vector<int> involved;
    if (applied) {
        for (const auto& constraint : trial.constraints) {
            const double residual = constraintResidual(trial, constraint);
            if (!(residual <= kBlameTol)) addUnique(involved, constraint.id);
        }
    }
    std::vector<int> addedContours;
    addedContours.push_back(added.a.contour);
    if (usesSecondContour(added.kind)) addUnique(addedContours, added.b.contour);
    expandBlameContours(sketch, addedContours);
    for (const auto& constraint : sketch.constraints) {
        for (int contour : addedContours) {
            if (touchesContour(constraint, contour)) {
                addUnique(involved, constraint.id);
                break;
            }
        }
    }
    if (verdict == Code::InvalidGeometry || residualIds.empty()) {
        for (int id : relatedToConstraint(sketch, added)) addUnique(involved, id);
    }
    addUnique(involved, proposedId);

    const std::string newLabel = std::string(kindLabel(added.kind)) + "(" +
                                 kindLabelCn(added.kind) + " " + kindSymbol(added.kind) + ")";
    if (verdict == Code::InvalidGeometry) {
        return {Code::Conflict, 0, involved,
                newLabel + " constraint #" + std::to_string(proposedId) +
                    " would make the sketch geometry invalid: " + geometryError +
                    "；新增约束使草图几何退化，冲突约束类型与 id：" + involvedSummary(sketch, involved) +
                    "（id: " + idList(involved) + "）"};
    }
    return {Code::Conflict, 0, involved,
            newLabel + " constraint #" + std::to_string(proposedId) +
                " cannot be satisfied together with the accepted constraints；无法与现有约束同时满足，冲突约束类型与 id：" +
                involvedSummary(sketch, involved) + "（id: " + idList(involved) + "）"};
}

Result editPoint(Sketch& sketch, int contour, int vertex, UV preferred) {
    if (!std::isfinite(preferred.u) || !std::isfinite(preferred.v))
        return {Code::InvalidReference, 0, {}, "Preferred point must have finite coordinates"};
    if (contour < 0 || contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference, 0, {},
                "Contour index " + std::to_string(contour) + " is out of range"};
    const int count = static_cast<int>(sketch.profiles[static_cast<size_t>(contour)].vertexCount());
    if (vertex < 0 || vertex >= count)
        return {Code::InvalidReference, 0, {},
                "Vertex index " + std::to_string(vertex) + " is out of range for contour " +
                    std::to_string(contour)};
    for (const auto& constraint : sketch.constraints) {
        const RefCheck check = validateConstraint(sketch, constraint);
        if (!check.ok())
            return {Code::InvalidReference, 0, {constraint.id},
                    "Existing constraint #" + std::to_string(constraint.id) + " is invalid: " + check.message};
    }

    Vars vars;
    vars.build(sketch);
    std::vector<double> xPref = readGeometry(sketch, vars);
    const int base = vars.var(contour, vertex);
    xPref[static_cast<size_t>(base)] = preferred.u;
    xPref[static_cast<size_t>(base) + 1] = preferred.v;

    // Unconstrained: the vertex simply moves to the requested point.
    if (sketch.constraints.empty()) {
        Sketch trial = sketch;
        if (!writeGeometry(trial, vars, xPref))
            return {Code::InvalidGeometry, 0, {}, "Edit would make the sketch geometry invalid: coordinates could not be applied"};
        std::vector<int> ignored;
        std::string geometryError;
        if (verifyTrial(trial, ignored, geometryError) == Code::InvalidGeometry)
            return {Code::InvalidGeometry, 0, {},
                    "Edit would make the sketch geometry invalid: " + geometryError};
        sketch = std::move(trial);
        return {Code::Ok, 0, {}, ""};
    }

    const EquationSet set = buildEquations(sketch, vars);
    if (!set.ok) return {Code::InvalidReference, 0, {set.badId}, set.message};

    // Phase A: keep the dragged vertex exactly at the requested position and
    // let all other vertices adjust.  All constraint kinds are translation
    // invariant, so a feasible sketch remains feasible with any one vertex
    // pinned; this gives natural "the dragged point follows the pointer"
    // behaviour.  Phase B releases the pin and projects the preferred geometry
    // uniformly, as a fallback for numerically awkward configurations.
    struct Attempt {
        Sketch trial;
        bool succeeded = false;
        std::vector<int> residualIds;
        std::string geometryError;
    };
    auto attempt = [&](bool pin, bool pinRadii) {
        Attempt result;
        result.trial = sketch;
        std::vector<bool> fixedMask(static_cast<size_t>(vars.total), false);
        if (pin) {
            fixedMask[static_cast<size_t>(base)] = true;
            fixedMask[static_cast<size_t>(base) + 1] = true;
        }
        if (pinRadii) {
            for (int radius : vars.radius)
                if (radius >= 0) fixedMask[static_cast<size_t>(radius)] = true;
        }
        const SolveOutcome outcome = solveEquations(set.equations, vars.total, xPref, fixedMask);
        if (outcome.finite && writeGeometry(result.trial, vars, outcome.x))
            result.succeeded = verifyTrial(result.trial, result.residualIds, result.geometryError) == Code::Ok;
        else
            result.geometryError = "the solved geometry could not be applied";
        return result;
    };

    std::vector<Attempt> attempts;
    attempts.push_back(attempt(true, false));
    if (!attempts.back().succeeded) attempts.push_back(attempt(false, false));
    bool anyRadius = false;
    for (int radius : vars.radius) anyRadius = anyRadius || radius >= 0;
    if (!attempts.back().succeeded && anyRadius) {
        // Same radius-pinning fallback as add(): keep the preferred radii and
        // let the centers / other geometry move when a tangent solve would
        // otherwise push a radius non-positive.
        attempts.push_back(attempt(true, true));
        if (!attempts.back().succeeded) attempts.push_back(attempt(false, true));
    }

    if (attempts.back().succeeded) {
        sketch = std::move(attempts.back().trial);
        return {Code::Ok, 0, {}, ""};
    }

    // All attempts failed: blame constraints on the final trial geometries.
    std::vector<int> involved;
    for (const Attempt& last : attempts) {
        for (int id : residualIdsAt(last.trial, kBlameTol)) addUnique(involved, id);
    }
    if (involved.empty())
        for (int id : touchingConstraintsAtVertex(sketch, contour, vertex)) addUnique(involved, id);
    if (involved.empty())
        for (const auto& constraint : sketch.constraints) addUnique(involved, constraint.id);

    std::string why;
    for (const Attempt& last : attempts)
        if (!last.geometryError.empty()) why = last.geometryError;
    if (!why.empty()) {
        return {Code::Conflict, 0, involved,
                "Edit would make the sketch geometry invalid: " + why +
                    "；冲突约束 id: " + idList(involved)};
    }
    return {Code::Conflict, 0, involved,
            "Edit cannot satisfy the accepted constraints（无法同时满足现有约束，冲突约束：" +
                involvedSummary(sketch, involved) + "；id: " + idList(involved) + "）"};
}

Result editDimension(Sketch& sketch, int contour, int edge, double value) {
    if (!std::isfinite(value) || !(value > kMinLength))
        return {Code::InvalidReference, 0, {}, "Dimension value must be a finite positive number"};
    if (contour < 0 || contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference, 0, {},
                "Contour index " + std::to_string(contour) + " is out of range"};
    const Profile& original = sketch.profiles[static_cast<size_t>(contour)];
    if (original.ellipse.has_value()) {
        return {Code::InvalidReference, 0, {},
                "Ellipse contour " + std::to_string(contour) +
                    " does not support segment dimensions; edit its semi-axes instead"};
    }
    if (original.radius > 0.0) {
        if (edge != 0)
            return {Code::InvalidReference, 0, {},
                    "Circle contour " + std::to_string(contour) + " has a single dimension at index 0"};
    } else if (edge < 0 || static_cast<size_t>(edge) >= original.chain.size()) {
        return {Code::InvalidReference, 0, {},
                "Edge index " + std::to_string(edge) + " is out of range for contour " +
                    std::to_string(contour)};
    } else if (original.chain[static_cast<size_t>(edge)].splineLike()) {
        return {Code::InvalidReference, 0, {},
                "Spline edges do not support numeric dimensions; move the spline instead"};
    }
    for (const auto& constraint : sketch.constraints) {
        const RefCheck check = validateConstraint(sketch, constraint);
        if (!check.ok())
            return {Code::InvalidReference, 0, {constraint.id},
                    "Existing constraint #" + std::to_string(constraint.id) + " is invalid: " + check.message};
    }

    // Preferred geometry from the core resizer (rectangle-aware, arc radius,
    // circle radius, chain segment extension, ...).
    Sketch trial = sketch;
    try {
        Profile& target = trial.profiles[static_cast<size_t>(contour)];
        if (target.radius <= 0.0 && axisAlignedRectangle(target)) {
            const UV corner = target.start;
            const UV opposite = target.chain[1].end;
            // Normalize solver noise without replacing the profile or its edges.
            const auto normalized = Profile::rectangle(corner, opposite);
            for (size_t i=0;i<normalized.chain.size();++i)
                target.chain[i].end=normalized.chain[i].end;
        }
        target.resizeElement(static_cast<size_t>(edge), value);
    } catch (const std::exception& error) {
        return {Code::InvalidGeometry, 0, {},
                "Cannot resize the selected element: " + std::string(error.what())};
    } catch (...) {
        return {Code::InvalidGeometry, 0, {}, "Cannot resize the selected element"};
    }

    // Editing a dimension that is driven by constraints updates the driving
    // constraint values, otherwise the projection would pull the geometry back.
    if (original.radius > 0.0) {
        // One circle has exactly one radius: multiple stored Radius constraints
        // with different values are a conflicting sketch, not something an edit
        // can silently pick a winner for.
        std::vector<int> radiusIds;
        double expected = 0.0;
        bool conflicting = false;
        for (const auto& constraint : trial.constraints) {
            if (constraint.kind != ConstraintKind::Radius || constraint.a.contour != contour) continue;
            if (radiusIds.empty()) {
                expected = constraint.value;
            } else {
                const double scale = std::max({1.0, std::abs(expected), std::abs(constraint.value)});
                if (std::abs(constraint.value - expected) > 1e-9 * scale) conflicting = true;
            }
            radiusIds.push_back(constraint.id);
        }
        if (conflicting) {
            std::vector<int> involved;
            for (int id : radiusIds) addUnique(involved, id);
            for (const auto& constraint : sketch.constraints)
                if (touchesContour(constraint, contour)) addUnique(involved, constraint.id);
            return {Code::Conflict, 0, involved,
                    "Circle " + std::to_string(contour) + " has conflicting Radius constraints (id " +
                        idList(radiusIds) + ")"};
        }
        for (auto& constraint : trial.constraints) {
            if (constraint.kind == ConstraintKind::Radius && constraint.a.contour == contour)
                constraint.value = value;
        }
    } else {
        for (auto& constraint : trial.constraints) {
            if (constraint.kind == ConstraintKind::Length && constraint.a.contour == contour &&
                constraint.edge == edge)
                constraint.value = value;
        }
    }

    Vars vars;
    vars.build(trial);
    const std::vector<double> xPref = readGeometry(trial, vars);

    if (trial.constraints.empty()) {
        std::vector<int> ignored;
        std::string geometryError;
        if (verifyTrial(trial, ignored, geometryError) == Code::InvalidGeometry)
            return {Code::InvalidGeometry, 0, {},
                    "Edit would make the sketch geometry invalid: " + geometryError};
        sketch = std::move(trial);
        return {Code::Ok, 0, {}, ""};
    }

    const EquationSet set = buildEquations(trial, vars);
    if (!set.ok) return {Code::InvalidReference, 0, {set.badId}, set.message};

    // Uniform projection of the resized geometry onto the constraint manifold.
    std::vector<int> residualIds;
    std::string geometryError;
    Code verdict = Code::InvalidGeometry;
    bool applied = false;
    auto trySolve = [&](const std::vector<bool>& fixedMask) {
        applied = false;
        verdict = Code::InvalidGeometry;
        residualIds.clear();
        geometryError.clear();
        Sketch attempt = trial;
        const SolveOutcome outcome = solveEquations(set.equations, vars.total, xPref, fixedMask);
        if (!outcome.finite || !writeGeometry(attempt, vars, outcome.x)) {
            geometryError = "the solved geometry could not be applied";
            return false;
        }
        applied = true;
        verdict = verifyTrial(attempt, residualIds, geometryError);
        trial = std::move(attempt);
        return verdict == Code::Ok;
    };
    bool success = trySolve({});
    if (!success) {
        // Radius-pinning fallback: keep the edited / preferred radii and move
        // the centers when a tangent solve would otherwise make a radius
        // non-positive.
        std::vector<bool> pinRadii(static_cast<size_t>(vars.total), false);
        bool anyRadius = false;
        for (size_t c = 0; c < vars.radius.size(); ++c) {
            if (vars.radius[c] >= 0) {
                pinRadii[static_cast<size_t>(vars.radius[c])] = true;
                anyRadius = true;
            }
        }
        if (anyRadius) success = trySolve(pinRadii);
    }
    if (success) {
        sketch = std::move(trial);
        return {Code::Ok, 0, {}, ""};
    }

    // Residual offenders plus every constraint on the edited contour: an
    // infeasible (linearly dependent) system may leave the trial geometry at
    // the preferred configuration, where the conflicting partner constraint
    // still has zero residual.
    std::vector<int> involved;
    if (applied) involved = residualIdsAt(trial, kBlameTol);
    std::vector<int> blameContours;
    blameContours.push_back(contour);
    expandBlameContours(sketch, blameContours);
    for (const auto& constraint : sketch.constraints) {
        for (int blameContour : blameContours) {
            if (touchesContour(constraint, blameContour)) {
                addUnique(involved, constraint.id);
                break;
            }
        }
    }
    if (involved.empty())
        for (const auto& constraint : sketch.constraints) addUnique(involved, constraint.id);

    if (verdict == Code::InvalidGeometry)
        return {Code::Conflict, 0, involved,
                "Edit would make the sketch geometry invalid: " + geometryError +
                    "；冲突约束 id: " + idList(involved)};
    return {Code::Conflict, 0, involved,
            "Dimension edit cannot satisfy the accepted constraints (id " + idList(involved) +
                ") 数值编辑与现有约束冲突，冲突约束：" + involvedSummary(sketch, involved)};
}

namespace {

// Common atomic solver wrapper: optional pins fix variables to their pin value,
// extraEquations add implicit (cid = 0) equations such as fixed segment length.
// Only a fully verified Ok trial is committed to `sketch`.
template <typename AfterWrite>
Result solvePinnedEdit(Sketch& sketch, const EquationSet& baseSet, const Vars& vars,
                       const std::vector<double>& xPrefBase,
                       const std::vector<std::pair<int, double>>& pins,
                       const std::vector<Equation>& extraEquations,
                       const std::vector<int>& blameIds,
                       AfterWrite afterWrite,
                       const std::string& failureLabel,
                       bool allowUnpinned = true) {
    bool anyRadius = false;
    for (int r : vars.radius) anyRadius = anyRadius || r >= 0;

    auto run = [&](bool usePins, bool pinRadii, bool exactPins, Sketch& failedSnapshot) -> bool {
        std::vector<double> xPref = xPrefBase;
        std::vector<bool> fixedMask(static_cast<size_t>(vars.total), false);
        for (const auto& [index, value] : pins) {
            if (index < 0 || index >= vars.total) continue;
            xPref[static_cast<size_t>(index)] = value;
            if (usePins) fixedMask[static_cast<size_t>(index)] = true;
        }
        if (pinRadii) {
            for (int r : vars.radius)
                if (r >= 0) fixedMask[static_cast<size_t>(r)] = true;
        }
        std::vector<Equation> equations = baseSet.equations;
        equations.insert(equations.end(), extraEquations.begin(), extraEquations.end());
        const SolveOutcome outcome = solveEquations(equations, vars.total, xPref, fixedMask);
        Sketch attempt = sketch;
        if (!outcome.finite || !writeGeometry(attempt, vars, outcome.x, true)) {
            failedSnapshot = std::move(attempt);
            return false;
        }
        afterWrite(attempt, usePins && exactPins);
        std::vector<int> residualIds;
        std::string geometryError;
        if (verifyTrial(attempt, residualIds, geometryError) != Code::Ok) {
            failedSnapshot = std::move(attempt);
            return false;
        }
        sketch = std::move(attempt);
        return true;
    };

    const bool pinStages[4] = {true, anyRadius, false, anyRadius};
    const bool radiusStages[4] = {false, true, false, true};
    const bool exactStages[4] = {true, true, false, false};
    std::vector<Sketch> failedTrials;
    for (int i = 0; i < 4; ++i) {
        if (i == 1 && !anyRadius) continue;
        if (!allowUnpinned && !pinStages[i]) continue;
        Sketch snapshot = sketch;
        if (run(pinStages[i], radiusStages[i], exactStages[i], snapshot)) {
            if (pinStages[i] || !allowUnpinned)
                return {Code::Ok, 0, {}, ""};
            return {Code::Ok, 0, {}, "目标点已按约束投影到可行解，未严格锁定的目标点存在微调"};
        }
        failedTrials.push_back(std::move(snapshot));
    }

    std::vector<int> involved;
    for (const auto& failed : failedTrials)
        for (int id : residualIdsAt(failed, kBlameTol)) addUnique(involved, id);
    for (int id : blameIds) addUnique(involved, id);
    if (involved.empty())
        for (const auto& c : sketch.constraints) addUnique(involved, c.id);
    return {Code::Conflict, 0, involved,
            failureLabel + "；与现有约束冲突，冲突约束类型与 id：" + involvedSummary(sketch, involved) +
                "（冲突约束 id: " + idList(involved) + "）"};
}

} // namespace

Result movePoints(Sketch& sketch, const std::vector<PointMove>& moves) {
    if (moves.empty())
        return {Code::InvalidReference, 0, {}, "移动点列表为空，请至少指定一个点"};
    if (moves.size() > 10000)
        return {Code::InvalidReference, 0, {}, "移动点数量超过上限"};
    for (const auto& move : moves) {
        if (!std::isfinite(move.position.u) || !std::isfinite(move.position.v))
            return {Code::InvalidReference, 0, {}, "目标点坐标必须为有限数值"};
        if (move.contour < 0 || move.contour >= static_cast<int>(sketch.profiles.size()))
            return {Code::InvalidReference, 0, {},
                    "轮廓编号 " + std::to_string(move.contour) + " 超出范围"};
        const int count = static_cast<int>(sketch.profiles[static_cast<size_t>(move.contour)].vertexCount());
        if (move.vertex < 0 || move.vertex >= count)
            return {Code::InvalidReference, 0, {},
                    "顶点编号 " + std::to_string(move.vertex) + " 在轮廓 " +
                        std::to_string(move.contour) + " 上超出范围"};
    }
    for (const auto& constraint : sketch.constraints) {
        const RefCheck rc = validateConstraint(sketch, constraint);
        if (!rc.ok())
            return {Code::InvalidReference, 0, {constraint.id},
                    "现有约束 #" + std::to_string(constraint.id) + " 引用无效: " + rc.message};
    }

    // Merge duplicate targets (last request wins) so fixedMask and xPref agree.
    std::vector<PointMove> targets;
    for (const auto& move : moves) {
        auto it = std::find_if(targets.begin(), targets.end(), [&](const PointMove& m) {
            return m.contour == move.contour && m.vertex == move.vertex;
        });
        if (it != targets.end()) *it = move;
        else targets.push_back(move);
    }

    Vars vars;
    vars.build(sketch);
    std::vector<double> xPref = readGeometry(sketch, vars);
    std::vector<std::pair<int, double>> pins;
    std::vector<int> blame;
    for (const auto& t : targets) {
        const int base = vars.var(t.contour, t.vertex);
        pins.push_back({base, t.position.u});
        pins.push_back({base + 1, t.position.v});
        for (int id : detail::constraintsTouchingVertex(sketch, t.contour, t.vertex))
            addUnique(blame, id);
    }
    const EquationSet baseSet = buildEquations(sketch, vars);
    if (!baseSet.ok) return {Code::InvalidReference, 0, {baseSet.badId}, baseSet.message};
    return solvePinnedEdit(sketch, baseSet, vars, xPref, pins, {}, blame,
                           [](Sketch&, bool) {}, "多点移动失败，已保持原几何不变");
}

Result editArcDimension(Sketch& sketch, int contour, int edge, ArcDimension field, double value) {
    if (!std::isfinite(value) || !(value > kMinLength))
        return {Code::InvalidReference, 0, {},
                "圆弧尺寸必须为有限正数（圆心角或弧长角度须在 0°~360° 之间）"};
    if (field != ArcDimension::Radius && field != ArcDimension::Sweep &&
        field != ArcDimension::ArcLength)
        return {Code::InvalidReference, 0, {}, "未知的圆弧尺寸类型"};
    if (contour < 0 || contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference, 0, {},
                "轮廓编号 " + std::to_string(contour) + " 超出范围"};
    const Profile& original = sketch.profiles[static_cast<size_t>(contour)];
    if (original.radius > 0.0)
        return {Code::InvalidReference, 0, {}, "圆请使用圆半径尺寸编辑，不使用圆弧编辑"};
    if (original.ellipse.has_value())
        return {Code::InvalidReference, 0, {}, "椭圆不支持圆弧尺寸编辑，请直接编辑椭圆半轴参数"};
    if (edge < 0 || static_cast<size_t>(edge) >= original.chain.size())
        return {Code::InvalidReference, 0, {},
                "边编号 " + std::to_string(edge) + " 在轮廓 " + std::to_string(contour) + " 上超出范围"};
    const Segment& seg = original.chain[static_cast<size_t>(edge)];
    if (!seg.through.has_value() || seg.splineLike())
        return {Code::InvalidReference, 0, {}, "目标边不是圆弧，请使用直线或圆尺寸编辑"};

    const int v0 = static_cast<int>(original.vertexFromPoint(static_cast<size_t>(edge), false));
    const int v1 = static_cast<int>(original.vertexFromPoint(static_cast<size_t>(edge), true));
    const UV a = original.vertex(static_cast<size_t>(v0));
    const UV b = original.vertex(static_cast<size_t>(v1));
    interaction_detail::ArcGeometry arc{};
    if (!interaction_detail::arcGeometryFromPoints({a.u, a.v}, {seg.through->u, seg.through->v},
                                                  {b.u, b.v}, arc))
        return {Code::InvalidGeometry, 0, {}, "原圆弧几何退化，无法编辑圆弧尺寸"};
    rad_uv first{}, last{}, mid{};
    const uint32_t radField = field == ArcDimension::Radius ? RAD_MEASURE_RADIUS
                            : field == ArcDimension::Sweep ? RAD_MEASURE_SWEEP
                            : RAD_MEASURE_ARC_LENGTH;
    if (!interaction_detail::arcNumericTarget(arc, radField, value, first, last, mid)) {
        return {Code::InvalidReference, 0, {},
                field == ArcDimension::Radius
                    ? "圆弧半径超出有效范围（须 >0 且不超过 100000 mm）"
                    : "圆弧圆心角或弧长对应角度超出范围（须 0° < 圆心角 < 360°，不支持 0、负值或整圆）"};
    }
    for (const auto& constraint : sketch.constraints) {
        const RefCheck rc = validateConstraint(sketch, constraint);
        if (!rc.ok())
            return {Code::InvalidReference, 0, {constraint.id},
                    "现有约束 #" + std::to_string(constraint.id) + " 引用无效: " + rc.message};
    }

    Vars vars;
    vars.build(sketch);
    std::vector<double> xPref = readGeometry(sketch, vars);
    const EquationSet baseSet = buildEquations(sketch, vars);
    if (!baseSet.ok) return {Code::InvalidReference, 0, {baseSet.badId}, baseSet.message};

    const int b0 = vars.var(contour, v0), b1 = vars.var(contour, v1);
    std::vector<std::pair<int, double>> pins{{b0, first.u}, {b0 + 1, first.v},
                                             {b1, last.u}, {b1 + 1, last.v}};
    std::vector<int> blame = touchingConstraintsAtVertex(sketch, contour, v0);
    for (int id : touchingConstraintsAtVertex(sketch, contour, v1)) addUnique(blame, id);
    for (const auto& c : sketch.constraints)
        if (touchesContour(c, contour)) addUnique(blame, c.id);

    const UV oldA{a.u, a.v}, oldB{b.u, b.v}, oldM = *seg.through;
    return solvePinnedEdit(
        sketch, baseSet, vars, xPref, pins, {}, blame,
        [&](Sketch& attempt, bool exactPins) {
            Profile& p = attempt.profiles[static_cast<size_t>(contour)];
            const UV sa = p.vertex(static_cast<size_t>(v0));
            const UV sb = p.vertex(static_cast<size_t>(v1));
            const rad_uv mapped = exactPins
                ? mid
                : interaction_detail::mapArcThrough({oldA.u, oldA.v}, {oldM.u, oldM.v},
                                                    {oldB.u, oldB.v}, {sa.u, sa.v}, {sb.u, sb.v});
            p.chain[static_cast<size_t>(edge)].through = UV{mapped.u, mapped.v};
            if (exactPins) {
                p.setVertex(static_cast<size_t>(v0), UV{first.u, first.v});
                p.setVertex(static_cast<size_t>(v1), UV{last.u, last.v});
            }
        },
        field == ArcDimension::Radius ? "圆弧半径修改失败，已保持原几何不变"
                                      : "圆弧圆心角/弧长修改失败，已保持原几何不变",
        false);
}

Result editLineDirection(Sketch& sketch, int contour, int edge, double degrees) {
    if (!std::isfinite(degrees))
        return {Code::InvalidReference, 0, {}, "方向角必须为有限数值"};
    if (contour < 0 || contour >= static_cast<int>(sketch.profiles.size()))
        return {Code::InvalidReference, 0, {},
                "轮廓编号 " + std::to_string(contour) + " 超出范围"};
    const Profile& original = sketch.profiles[static_cast<size_t>(contour)];
    if (original.radius > 0.0 || original.ellipse.has_value() ||
        edge < 0 || static_cast<size_t>(edge) >= original.chain.size())
        return {Code::InvalidReference, 0, {}, "目标边不存在，方向编辑仅支持直线段"};
    const Segment& seg = original.chain[static_cast<size_t>(edge)];
    if (seg.through.has_value() || seg.splineLike())
        return {Code::InvalidReference, 0, {}, "方向编辑仅支持直线段，圆弧或样条不支持方向角编辑"};

    const int v0 = static_cast<int>(original.vertexFromPoint(static_cast<size_t>(edge), false));
    const int v1 = static_cast<int>(original.vertexFromPoint(static_cast<size_t>(edge), true));
    const UV start = original.vertex(static_cast<size_t>(v0));
    const UV end = original.vertex(static_cast<size_t>(v1));
    const double length = std::hypot(end.u - start.u, end.v - start.v);
    if (!(length > kMinLength))
        return {Code::InvalidGeometry, 0, {}, "线段长度退化为零，无法修改方向角"};
    const double rad = degrees * kDegToRad;
    const UV desiredEnd{start.u + length * std::cos(rad), start.v + length * std::sin(rad)};

    Vars vars;
    vars.build(sketch);
    std::vector<double> xPref = readGeometry(sketch, vars);
    const int b0 = vars.var(contour, v0), b1 = vars.var(contour, v1);
    xPref[static_cast<size_t>(b1)] = desiredEnd.u;
    xPref[static_cast<size_t>(b1 + 1)] = desiredEnd.v;
    const EquationSet baseSet = buildEquations(sketch, vars);
    if (!baseSet.ok) return {Code::InvalidReference, 0, {baseSet.badId}, baseSet.message};

    std::vector<int> blame = touchingConstraintsAtVertex(sketch, contour, v0);
    for (int id : touchingConstraintsAtVertex(sketch, contour, v1)) addUnique(blame, id);
    for (const auto& c : sketch.constraints)
        if (touchesContour(c, contour)) addUnique(blame, c.id);

    // Pin both endpoints: start stays fixed and end lands exactly on the
    // rotated ray of the original length. Any incompatible fixed-angle
    // constraint (Horizontal/Vertical/Angle/Parallel) then fails residual
    // verification and is reported as Conflict instead of being projected away.
    std::vector<std::pair<int, double>> pins{{b0, start.u}, {b0 + 1, start.v},
                                             {b1, desiredEnd.u}, {b1 + 1, desiredEnd.v}};
    Sketch staged = sketch;
    const auto res = solvePinnedEdit(
        staged, baseSet, vars, xPref, pins, {}, blame,
        [](Sketch&, bool) {}, "直线方向角修改与现有约束冲突，已保持原几何不变", false);
    if (!res.ok()) return res;
    const UV gotA = staged.profiles[static_cast<size_t>(contour)].vertex(static_cast<size_t>(v0));
    const UV gotB = staged.profiles[static_cast<size_t>(contour)].vertex(static_cast<size_t>(v1));
    const double gotAngle = std::atan2(gotB.v - gotA.v, gotB.u - gotA.u);
    const double gotLen = std::hypot(gotB.u - gotA.u, gotB.v - gotA.v);
    if (std::hypot(gotA.u - start.u, gotA.v - start.v) > 1e-6 ||
        std::abs(gotLen - length) > 1e-5 || std::abs(std::remainder(gotAngle - rad, 2.0 * kPi)) > 1e-6) {
        std::vector<int> ids = blame;
        if (ids.empty())
            for (const auto& c : sketch.constraints) addUnique(ids, c.id);
        return {Code::Conflict, 0, ids,
                "直线方向角修改无法同时满足现有角度/方向约束，已保持原几何不变；冲突约束 id：" +
                    idList(ids) + "，类型：" + involvedSummary(sketch, ids)};
    }
    sketch = std::move(staged);
    return {Code::Ok, 0, {}, ""};
}

void eraseElement(Sketch& sketch, int contour, int edge) {
    if (contour < 0 || contour >= static_cast<int>(sketch.profiles.size())) return;
    Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
    bool removeProfile = false;
    if (profile.radius > 0.0 || profile.ellipse || profile.standalonePoint) {
        // A circle is a single element: erasing it removes the whole contour.
        removeProfile = true;
    } else {
        if (edge < 0 || static_cast<size_t>(edge) >= profile.chain.size()) return;
        // Erasing one of at most two edges would leave a single-edge contour,
        // which is not kept: the whole profile goes away instead.
        removeProfile = profile.chain.size() <= 2;
    }

    // Constraints are index references into the profile list.  Every constraint
    // touching the edited contour is dropped (vertex numbering inside a chain
    // changes when an edge is erased); when the whole profile disappears,
    // references to higher contours are shifted down by one.
    std::vector<Constraint> remaining;
    remaining.reserve(sketch.constraints.size());
    for (auto constraint : sketch.constraints) {
        // A constraint is dropped when either of its contour references is
        // edited: edge/vertex numbering inside the edited chain changes, and a
        // constraint must not point at a removed edge or profile.
        const bool refers = constraint.a.contour == contour ||
                            (usesSecondContour(constraint.kind) && constraint.b.contour == contour);
        if (refers) continue;
        if (removeProfile) {
            if (constraint.a.contour > contour) --constraint.a.contour;
            if (usesSecondContour(constraint.kind) && constraint.b.contour > contour)
                --constraint.b.contour;
        }
        remaining.push_back(constraint);
    }
    sketch.constraints = std::move(remaining);

    if (removeProfile) {
        sketch.profiles.erase(sketch.profiles.begin() + static_cast<std::ptrdiff_t>(contour));
    } else {
        profile.erase(static_cast<size_t>(edge));
    }
}

void eraseSelection(Sketch& sketch, const std::vector<std::pair<int, int>>& elements) {
    std::map<int, std::set<int>> selected;
    for (const auto& [contour, edge] : elements)
        if (contour >= 0 && contour < static_cast<int>(sketch.profiles.size()))
            selected[contour].insert(edge);

    // Higher contours first, so removing a whole profile never invalidates a
    // lower contour index that is still waiting to be edited.
    for (auto group = selected.rbegin(); group != selected.rend(); ++group) {
        const int contour = group->first;
        Profile& profile = sketch.profiles[static_cast<size_t>(contour)];
        bool removeProfile = false;
        std::set<int> erased;
        if (profile.radius > 0.0 || profile.ellipse || profile.standalonePoint) {
            removeProfile = true;
        } else {
            for (int edge : group->second)
                if (edge >= 0 && static_cast<size_t>(edge) < profile.chain.size())
                    erased.insert(edge);
            if (erased.empty()) continue;
            const int remaining = static_cast<int>(profile.chain.size()) - static_cast<int>(erased.size());
            removeProfile = profile.chain.size() <= 2 || remaining <= 1;
        }

        // Same reference rule as eraseElement: every constraint touching the
        // edited contour is dropped; only removing the profile shifts later
        // contour indices.
        std::vector<Constraint> remaining;
        remaining.reserve(sketch.constraints.size());
        for (auto constraint : sketch.constraints) {
            const bool refers = constraint.a.contour == contour ||
                                (usesSecondContour(constraint.kind) && constraint.b.contour == contour);
            if (refers) continue;
            if (removeProfile) {
                if (constraint.a.contour > contour) --constraint.a.contour;
                if (usesSecondContour(constraint.kind) && constraint.b.contour > contour)
                    --constraint.b.contour;
            }
            remaining.push_back(constraint);
        }
        sketch.constraints = std::move(remaining);

        if (removeProfile) {
            sketch.profiles.erase(sketch.profiles.begin() + static_cast<std::ptrdiff_t>(contour));
            continue;
        }

        // Rebuild the surviving chain in original order. A closed chain is
        // re-rooted just after a removed edge, mirroring Profile::erase();
        // surviving runs separated by removed edges keep explicit restarts.
        const int n = static_cast<int>(profile.chain.size());
        std::vector<int> kept;
        kept.reserve(static_cast<size_t>(n) - erased.size());
        for (int i = 0; i < n; ++i)
            if (!erased.contains(i)) kept.push_back(i);
        if (profile.closed()) {
            size_t first = 0;
            for (size_t k = 0; k < kept.size(); ++k) {
                if (erased.contains((kept[k] - 1 + n) % n)) { first = k; break; }
            }
            std::rotate(kept.begin(), kept.begin() + static_cast<std::ptrdiff_t>(first), kept.end());
        }
        Profile rebuilt;
        rebuilt.elementId = profile.elementId;
        rebuilt.construction = profile.construction;
        rebuilt.start = profile.from(static_cast<size_t>(kept[0]));
        for (size_t k = 0; k < kept.size(); ++k) {
            const size_t index = static_cast<size_t>(kept[k]);
            Segment segment = profile.chain[index];
            segment.restart.reset();
            if (k > 0) {
                const UV edgeStart = profile.from(index);
                const UV previousEnd = rebuilt.chain.back().end;
                if (std::hypot(edgeStart.u - previousEnd.u, edgeStart.v - previousEnd.v) > 1e-7)
                    segment.restart = edgeStart;
            }
            rebuilt.chain.push_back(std::move(segment));
        }
        profile = std::move(rebuilt);
    }
}

std::vector<int> violated(const Sketch& sketch, double tolerance) {
    std::vector<int> ids;
    for (const auto& constraint : sketch.constraints) {
        const double residual = constraintResidual(sketch, constraint);
        if (!(residual <= tolerance)) ids.push_back(constraint.id);
    }
    return ids;
}

Result check(const Sketch& sketch) {
    // 1. References and types.
    std::vector<int> invalid;
    std::string firstMessage;
    for (const auto& constraint : sketch.constraints) {
        RefCheck result = validateConstraint(sketch, constraint);
        if (result.ok() && constraint.kind == ConstraintKind::Coincident &&
            sameVertex(constraint.a, constraint.b))
            result = {Code::InvalidReference, "Coincident constraint refers to the same point twice"};
        if (!result.ok()) {
            if (invalid.empty())
                firstMessage = "Constraint #" + std::to_string(constraint.id) + ": " + result.message;
            invalid.push_back(constraint.id);
        }
    }
    if (!invalid.empty())
        return {Code::InvalidReference, 0, invalid,
                "Invalid constraint reference(s): " + firstMessage + " (id " + idList(invalid) + ")"};

    // 2. Geometry: Sketch::validate() rejects degenerate edges, invalid arcs,
    //    malformed profiles and structurally invalid constraint records.
    try {
        sketch.validate();
    } catch (const std::exception& error) {
        std::string why = error.what();
        if (why.empty()) why = "invalid geometry";
        return {Code::InvalidGeometry, 0, {}, "Invalid sketch geometry: " + why};
    } catch (...) {
        return {Code::InvalidGeometry, 0, {}, "Invalid sketch geometry"};
    }

    // 3. Satisfaction within the default tolerance.
    const std::vector<int> unsatisfied = residualIdsAt(sketch, kCheckTol);
    if (!unsatisfied.empty())
        return {Code::Conflict, 0, unsatisfied,
                "Constraint(s) not satisfied within 1e-6 mm: " + idList(unsatisfied)};

    return {Code::Ok, 0, {}, ""};
}

const wchar_t* kindName(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Midpoint: return L"中点";
    case ConstraintKind::Symmetry: return L"对称";
    case ConstraintKind::Coincident: return L"重合";
    case ConstraintKind::Horizontal: return L"水平";
    case ConstraintKind::Vertical: return L"竖直";
    case ConstraintKind::Length: return L"固定长度";
    case ConstraintKind::Parallel: return L"平行";
    case ConstraintKind::Perpendicular: return L"垂直";
    case ConstraintKind::EqualLength: return L"等长";
    case ConstraintKind::Concentric: return L"同心";
    case ConstraintKind::Tangent: return L"相切";
    case ConstraintKind::Angle: return L"角度";
    case ConstraintKind::Radius: return L"半径";
    default: return L"未知约束";
    }
}

std::string describe(const Sketch& sketch, const Constraint& constraint) {
    try {
        const std::string head = "#" + std::to_string(constraint.id) + " " + kindLabel(constraint.kind);
        switch (constraint.kind) {
        case ConstraintKind::Midpoint:
        case ConstraintKind::Symmetry:
            return head + " (contours " + std::to_string(constraint.a.contour) + ", " + std::to_string(constraint.b.contour) + ")";
        case ConstraintKind::Coincident:
            return head + " (contour " + std::to_string(constraint.a.contour) + " vertex " +
                   std::to_string(constraint.a.vertex) + " - contour " +
                   std::to_string(constraint.b.contour) + " vertex " + std::to_string(constraint.b.vertex) +
                   ")";
        case ConstraintKind::Horizontal:
        case ConstraintKind::Vertical:
            return head + " (contour " + std::to_string(constraint.a.contour) + " edge " +
                   std::to_string(constraint.edge) + ")";
        case ConstraintKind::Length: {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.6g", constraint.value);
            return head + " (contour " + std::to_string(constraint.a.contour) + " edge " +
                   std::to_string(constraint.edge) + " = " + buffer + " mm)";
        }
        case ConstraintKind::Parallel:
        case ConstraintKind::Perpendicular:
        case ConstraintKind::EqualLength:
            return head + " (contour " + std::to_string(constraint.a.contour) + " edge " +
                   std::to_string(constraint.edge) + ", contour " + std::to_string(constraint.b.contour) +
                   " edge " + std::to_string(constraint.edgeB) + ")";
        case ConstraintKind::Angle: {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.6g", constraint.value);
            return head + " (contour " + std::to_string(constraint.a.contour) + " edge " +
                   std::to_string(constraint.edge) + ", contour " + std::to_string(constraint.b.contour) +
                   " edge " + std::to_string(constraint.edgeB) + " = " + buffer + " deg)";
        }
        case ConstraintKind::Radius: {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.6g", constraint.value);
            return head + " (contour " + std::to_string(constraint.a.contour) + " = " + buffer + " mm)";
        }
        case ConstraintKind::Concentric:
            return head + " (circle contour " + std::to_string(constraint.a.contour) +
                   ", circle contour " + std::to_string(constraint.b.contour) + ")";
        case ConstraintKind::Tangent: {
            auto isCircle = [&](int contour) {
                return contour >= 0 && contour < static_cast<int>(sketch.profiles.size()) &&
                       sketch.profiles[static_cast<size_t>(contour)].radius > 0.0;
            };
            if (isCircle(constraint.a.contour) && isCircle(constraint.b.contour))
                return head + " (circle contour " + std::to_string(constraint.a.contour) +
                       ", circle contour " + std::to_string(constraint.b.contour) + ", external)";
            return head + " (contour " + std::to_string(constraint.a.contour) + " edge " +
                   std::to_string(constraint.edge) + " - circle contour " +
                   std::to_string(constraint.b.contour) + ")";
        }
        default: return head;
        }
    } catch (...) {
        return "#" + std::to_string(constraint.id) + " constraint";
    }
}

namespace {

// Numerical rank of an m x n Jacobian by complete-pivoting Gaussian
// elimination after column equilibration.  relativeTolerance is applied to the
// largest pivot of the equilibrated matrix, scaled by the matrix dimensions.
int numericalRank(std::vector<double> matrix, int rows, int cols, double relativeTolerance,
                  int scaleDim = 0) {
    if (rows <= 0 || cols <= 0) return 0;
    const size_t m = static_cast<size_t>(rows);
    const size_t n = static_cast<size_t>(cols);
    std::vector<double> columnScale(n, 0.0);
    for (size_t j = 0; j < n; ++j) {
        double scale = 0.0;
        for (size_t i = 0; i < m; ++i) scale = std::max(scale, std::abs(matrix[i * n + j]));
        columnScale[j] = scale;
    }
    double magnitude = 0.0;
    for (size_t i = 0; i < m; ++i) {
        for (size_t j = 0; j < n; ++j) {
            if (columnScale[j] > 0.0) matrix[i * n + j] /= columnScale[j];
            magnitude = std::max(magnitude, std::abs(matrix[i * n + j]));
        }
    }
    if (!(magnitude > 0.0) || !std::isfinite(magnitude)) return 0;
    const int dimension = scaleDim > 0 ? scaleDim : std::max(rows, cols);
    const double threshold = relativeTolerance * static_cast<double>(dimension) * magnitude;
    std::vector<char> usedColumn(n, 0);
    int rank = 0;
    for (int step = 0; step < std::min(rows, cols); ++step) {
        const size_t s = static_cast<size_t>(step);
        size_t pivotRow = 0, pivotColumn = 0;
        double best = 0.0;
        bool found = false;
        for (size_t i = s; i < m; ++i) {
            for (size_t j = 0; j < n; ++j) {
                if (usedColumn[j]) continue;
                const double value = std::abs(matrix[i * n + j]);
                if (value > best) {
                    best = value;
                    pivotRow = i;
                    pivotColumn = j;
                    found = true;
                }
            }
        }
        if (!found || best <= threshold) break;
        if (pivotRow != s) {
            for (size_t j = 0; j < n; ++j) std::swap(matrix[s * n + j], matrix[pivotRow * n + j]);
        }
        if (pivotColumn != s) {
            for (size_t i = 0; i < m; ++i) std::swap(matrix[i * n + s], matrix[i * n + pivotColumn]);
            std::swap(usedColumn[s], usedColumn[pivotColumn]);
        }
        usedColumn[s] = 1;
        const double pivot = matrix[s * n + s];
        for (size_t i = s + 1; i < m; ++i) {
            const double factor = matrix[i * n + s] / pivot;
            if (factor == 0.0) continue;
            for (size_t j = s; j < n; ++j) matrix[i * n + j] -= factor * matrix[s * n + j];
            matrix[i * n + s] = 0.0;
        }
        ++rank;
    }
    return rank;
}

// Jacobian variable columns read by evalEquation for each equation kind. Columns
// not listed here have exact zero derivatives for this equation, so equations
// sharing no columns form independent blocks of the Jacobian.
std::vector<int> equationColumns(const Equation& e) {
    switch (e.kind) {
    case EqKind::MidU: return {e.a, e.b, e.c};
    case EqKind::MidV: return {e.a + 1, e.b + 1, e.c + 1};
    case EqKind::Bisector:
    case EqKind::Parallel:
    case EqKind::Perpendicular:
    case EqKind::EqualLength:
    case EqKind::Angle:
        return {e.a, e.a + 1, e.b, e.b + 1, e.c, e.c + 1, e.d, e.d + 1};
    case EqKind::CoincidentU:
    case EqKind::Vertical:
        return {e.a, e.b};
    case EqKind::CoincidentV:
    case EqKind::Horizontal:
        return {e.a + 1, e.b + 1};
    case EqKind::Length:
        return {e.a, e.a + 1, e.b, e.b + 1};
    case EqKind::Radius:
        return {e.r1};
    case EqKind::TangentLineCircle:
        return {e.a, e.a + 1, e.b, e.b + 1, e.c, e.c + 1, e.r1};
    case EqKind::TangentCircleCircle:
        return {e.a, e.a + 1, e.b, e.b + 1, e.r1, e.r2};
    }
    return {};
}

struct DisjointSet {
    std::vector<int> parent;
    explicit DisjointSet(int n) : parent(static_cast<size_t>(n)) {
        for (int i = 0; i < n; ++i) parent[static_cast<size_t>(i)] = i;
    }
    int find(int x) {
        int root = x;
        while (parent[static_cast<size_t>(root)] != root) root = parent[static_cast<size_t>(root)];
        while (parent[static_cast<size_t>(x)] != root) {
            const int next = parent[static_cast<size_t>(x)];
            parent[static_cast<size_t>(x)] = root;
            x = next;
        }
        return root;
    }
    void unite(int a, int b) {
        const int ra = find(a), rb = find(b);
        if (ra != rb) parent[static_cast<size_t>(std::max(ra, rb))] = std::min(ra, rb);
    }
};

Analysis analyzeImpl(const Sketch& sketch, double tolerance, bool splitComponents) {
    Analysis result;
    try {
        if (std::isnan(tolerance) || tolerance < 0.0) tolerance = kCheckTol;
        Vars vars;
        vars.build(sketch);
        result.variables = vars.total;

        // Collect the equations of all valid constraints and flag invalid or
        // unsatisfied ones.  Invalid references never abort the analysis.
        std::vector<Equation> equations;
        for (const auto& constraint : sketch.constraints) {
            std::vector<Equation> local;
            std::string error;
            if (!appendEquations(sketch, vars, constraint, local, error)) {
                addUnique(result.violated, constraint.id);
                continue;
            }
            equations.insert(equations.end(), local.begin(), local.end());
            const double residual = constraintResidual(sketch, constraint);
            if (!(residual <= tolerance)) addUnique(result.violated, constraint.id);
        }
        result.equations = static_cast<int>(equations.size());

        // Numerical Jacobian at the current geometry by central differences.
        // Column equilibration inside numericalRank handles the mixed units of
        // coordinates (mm), radii (mm) and direction residuals (radians).
        if (result.variables > 0 && !equations.empty()) {
            const std::vector<double> x = readGeometry(sketch, vars);
            const int m = result.equations;
            const int n = result.variables;
            std::vector<double> step(static_cast<size_t>(n), 0.0);
            for (int j = 0; j < n; ++j)
                step[static_cast<size_t>(j)] =
                    1e-6 * std::max(1.0, std::abs(x[static_cast<size_t>(j)]));

            if (!splitComponents) {
                std::vector<double> jacobian(static_cast<size_t>(m) * static_cast<size_t>(n), 0.0);
                for (int j = 0; j < n; ++j) {
                    std::vector<double> plus = x, minus = x;
                    plus[static_cast<size_t>(j)] += step[static_cast<size_t>(j)];
                    minus[static_cast<size_t>(j)] -= step[static_cast<size_t>(j)];
                    for (int i = 0; i < m; ++i) {
                        const double forward =
                            evalEquation(equations[static_cast<size_t>(i)], plus.data());
                        const double backward =
                            evalEquation(equations[static_cast<size_t>(i)], minus.data());
                        if (std::isfinite(forward) && std::isfinite(backward))
                            jacobian[static_cast<size_t>(i) * static_cast<size_t>(n) +
                                     static_cast<size_t>(j)] =
                                (forward - backward) / (2.0 * step[static_cast<size_t>(j)]);
                    }
                }
                result.rank = numericalRank(std::move(jacobian), m, n, 1e-8);
            } else {
                DisjointSet dsu(n);
                std::vector<std::vector<int>> rowColumns(static_cast<size_t>(m));
                for (int i = 0; i < m; ++i) {
                    auto& cols =
                        rowColumns[static_cast<size_t>(i)] =
                            equationColumns(equations[static_cast<size_t>(i)]);
                    std::sort(cols.begin(), cols.end());
                    cols.erase(std::unique(cols.begin(), cols.end()), cols.end());
                    for (size_t k = 1; k < cols.size(); ++k) dsu.unite(cols[0], cols[k]);
                }
                std::map<int, std::vector<int>> blocks;
                for (int i = 0; i < m; ++i) {
                    const auto& cols = rowColumns[static_cast<size_t>(i)];
                    if (!cols.empty()) blocks[dsu.find(cols[0])].push_back(i);
                }
                // Use the global dimension scale so each block's pivot threshold
                // matches the full dense matrix threshold.
                const int scaleDim = std::max(m, n);
                for (const auto& entry : blocks) {
                    const auto& rows = entry.second;
                    std::vector<int> cols;
                    for (const int i : rows) {
                        const auto& rc = rowColumns[static_cast<size_t>(i)];
                        cols.insert(cols.end(), rc.begin(), rc.end());
                    }
                    std::sort(cols.begin(), cols.end());
                    cols.erase(std::unique(cols.begin(), cols.end()), cols.end());
                    const int localRows = static_cast<int>(rows.size());
                    const int localCols = static_cast<int>(cols.size());
                    if (localRows <= 0 || localCols <= 0) continue;
                    std::vector<double> jacobian(
                        static_cast<size_t>(localRows) * static_cast<size_t>(localCols), 0.0);
                    for (int lj = 0; lj < localCols; ++lj) {
                        const size_t gj = static_cast<size_t>(cols[static_cast<size_t>(lj)]);
                        std::vector<double> plus = x, minus = x;
                        plus[gj] += step[gj];
                        minus[gj] -= step[gj];
                        for (int li = 0; li < localRows; ++li) {
                            const Equation& eq =
                                equations[static_cast<size_t>(rows[static_cast<size_t>(li)])];
                            const double forward = evalEquation(eq, plus.data());
                            const double backward = evalEquation(eq, minus.data());
                            if (std::isfinite(forward) && std::isfinite(backward))
                                jacobian[static_cast<size_t>(li) * static_cast<size_t>(localCols) +
                                         static_cast<size_t>(lj)] =
                                    (forward - backward) / (2.0 * step[gj]);
                        }
                    }
                    result.rank += numericalRank(std::move(jacobian), localRows, localCols, 1e-8,
                                                 scaleDim);
                }
            }
        }
    } catch (...) {
        // analyze() never throws, and never reports a partial rank as a valid DOF.
        return detail::failedAnalysis(result);
    }
    result.remainingDof = std::max(0, result.variables - result.rank);
    // Over-constrained covers both inconsistent systems (violated non-empty) and
    // consistent but redundant ones (more equations than independent rows).
    result.overConstrained = !result.violated.empty() || result.rank < result.equations;
    return result;
}

}  // namespace

Analysis analyze(const Sketch& sketch, double tolerance) {
    return analyzeImpl(sketch, tolerance, true);
}

namespace detail {
Analysis analyzeDense(const Sketch& sketch, double tolerance) {
    return analyzeImpl(sketch, tolerance, false);
}
}  // namespace detail

}  // namespace rad3d::constraints
