// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/regions.hpp>
#include "spline_curve.hpp"
#include "ellipse.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_State.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace rad3d::regions {
namespace {

// Closure uses the same tolerance as Profile::closed() (Precision::Confusion).
// Different contours, and non-adjacent edges of one contour, must keep a
// clearance of at least kContactTol; anything closer counts as touching.
constexpr double kCloseTol = 1e-7;
constexpr double kContactTol = 1e-6;
constexpr double kMinArea = 1e-12;
constexpr double kPi = std::numbers::pi;

struct Box {
    double xmin = 0, ymin = 0, xmax = 0, ymax = 0;
    bool valid = false;
};

void include(Box& box, double x, double y) {
    if (!box.valid) {
        box = {x, y, x, y, true};
        return;
    }
    box.xmin = std::min(box.xmin, x);
    box.xmax = std::max(box.xmax, x);
    box.ymin = std::min(box.ymin, y);
    box.ymax = std::max(box.ymax, y);
}

void merge(Box& into, const Box& other) {
    if (!other.valid) return;
    include(into, other.xmin, other.ymin);
    include(into, other.xmax, other.ymax);
}

// True when the axis-aligned boxes are closer than (or overlap within) tol.
bool boxesWithin(const Box& a, const Box& b, double tol) {
    if (!a.valid || !b.valid) return false;
    return !(a.xmax < b.xmin - tol || b.xmax < a.xmin - tol ||
             a.ymax < b.ymin - tol || b.ymax < a.ymin - tol);
}

bool pointInBox(const UV& p, const Box& box, double tol) {
    return box.valid && p.u >= box.xmin - tol && p.u <= box.xmax + tol &&
           p.v >= box.ymin - tol && p.v <= box.ymax + tol;
}

double distance(const UV& a, const UV& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

bool finite(const UV& p) {
    return std::isfinite(p.u) && std::isfinite(p.v);
}

double positiveAngle(double value) {
    value = std::fmod(value, 2 * kPi);
    if (value < 0) value += 2 * kPi;
    return value;
}

// Circle through a (start), m (through) and b (end), with the signed sweep
// from a to b that actually passes through m. sweep > 0 is counter-clockwise.
struct Arc {
    UV center{};
    double radius = 0;
    double start = 0;
    double sweep = 0;
    bool ok = false;
};

Arc arcThrough(const UV& a, const UV& m, const UV& b) {
    Arc out;
    const UV ab{b.u - a.u, b.v - a.v};
    const UV amv{m.u - a.u, m.v - a.v};
    const UV bmv{b.u - m.u, b.v - m.v};
    const double lab = std::hypot(ab.u, ab.v);
    const double lam = std::hypot(amv.u, amv.v);
    const double lbm = std::hypot(bmv.u, bmv.v);
    if (!(lab > kCloseTol) || !(lam > kCloseTol) || !(lbm > kCloseTol)) return out;
    // Twice the signed area of triangle (a, m, b); zero means collinear.
    const double cross = amv.u * ab.v - amv.v * ab.u;
    if (!(std::abs(cross) > 1e-12 * lam * lab)) return out;
    // Circumcenter relative to a, so shapes far from the origin do not lose
    // precision by squaring large absolute coordinates.
    const double u2 = amv.u * amv.u + amv.v * amv.v;
    const double v2 = ab.u * ab.u + ab.v * ab.v;
    const double denom = 2 * cross;
    const UV offset{(u2 * ab.v - amv.v * v2) / denom,
                    (amv.u * v2 - u2 * ab.u) / denom};
    const UV center{a.u + offset.u, a.v + offset.v};
    const double radius = std::hypot(offset.u, offset.v);
    if (!std::isfinite(center.u) || !std::isfinite(center.v) ||
        !std::isfinite(radius) || !(radius > kCloseTol))
        return out;
    const double a0 = std::atan2(a.v - center.v, a.u - center.u);
    const double am = std::atan2(m.v - center.v, m.u - center.u);
    const double a1 = std::atan2(b.v - center.v, b.u - center.u);
    const double ccw = positiveAngle(a1 - a0);
    const double through = positiveAngle(am - a0);
    if (!(ccw > 1e-12) || !(through > 1e-12)) return out;
    out.center = center;
    out.radius = radius;
    out.start = a0;
    out.sweep = through < ccw ? ccw : ccw - 2 * kPi;
    out.ok = std::abs(out.sweep) > 1e-12;
    return out;
}

Box arcBox(const UV& a, const UV& b, const Arc& arc) {
    Box box;
    include(box, a.u, a.v);
    include(box, b.u, b.v);
    for (int k = 0; k < 4; ++k) {
        const double t = k * (kPi / 2);
        const double d = arc.sweep > 0 ? positiveAngle(t - arc.start)
                                       : positiveAngle(arc.start - t);
        if (d <= std::abs(arc.sweep) + 1e-12)
            include(box, arc.center.u + arc.radius * std::cos(t),
                   arc.center.v + arc.radius * std::sin(t));
    }
    return box;
}

// Green's theorem contribution of a circular arc, relative to origin.
double arcArea(const UV& origin, const Arc& arc) {
    const double cx = arc.center.u - origin.u;
    const double cy = arc.center.v - origin.v;
    const double s0 = std::sin(arc.start);
    const double c0 = std::cos(arc.start);
    const double s1 = std::sin(arc.start + arc.sweep);
    const double c1 = std::cos(arc.start + arc.sweep);
    return 0.5 * (arc.radius * arc.radius * arc.sweep +
                  arc.radius * cx * (s1 - s0) - arc.radius * cy * (c1 - c0));
}

struct Piece {
    UV a{}, b{}, through{};
    bool arc = false;
    bool spline = false;
    std::vector<UV> path;
    spline::Definition splineDef;
    Arc geom;
    Box box;
};

struct Contour {
    bool circle = false;
    UV center{};
    double radius = 0;
    bool reversed = false; // chain was traced clockwise
    std::vector<Piece> segments;
    std::vector<TopoDS_Edge> edges;
    std::vector<Box> boxes;
    Box box;
    double area = 0;
    UV sample{};
    TopoDS_Face face;
};

std::string label(int contour, int edge) {
    std::string text = "contour " + std::to_string(contour);
    if (edge >= 0) text += " edge " + std::to_string(edge);
    return text;
}

Issue makeIssue(IssueKind kind, int contour, int edge, int otherContour,
                int otherEdge, std::string message) {
    Issue issue;
    issue.kind = kind;
    issue.contour = contour;
    issue.edge = edge;
    issue.otherContour = otherContour;
    issue.otherEdge = otherEdge;
    issue.message = std::move(message);
    return issue;
}

Issue degenerate(int contour, int edge) {
    return makeIssue(IssueKind::Degenerate, contour, edge, -1, -1,
                     label(contour, edge) + " is degenerate");
}

Issue open(int contour, int edge) {
    return makeIssue(IssueKind::Open, contour, edge, -1, -1,
                     label(contour, edge) + " is open");
}

Issue invalid(int contour, int edge) {
    return makeIssue(IssueKind::Invalid, contour, edge, -1, -1,
                     label(contour, edge) + " is invalid");
}

// Validates one profile and constructs its curve edges (no wire/face yet, so
// self-intersecting input can still be diagnosed geometrically).
bool parseContour(const Profile& p, int ci, Contour& c, Issue& out) {
    const bool hasChain = !p.chain.empty();

    if (p.ellipse) {
        if (!finite(p.start) || !validEllipse(p)) { out=degenerate(ci,-1); return false; }
        try {
            const auto curve=ellipseGeometry(gp_Ax2(gp::Origin(),gp::DZ(),gp::DX()),p);
            BRepBuilderAPI_MakeEdge edge(curve);
            if (!edge.IsDone()) { out=degenerate(ci,-1); return false; }
            const auto& e=*p.ellipse;
            const double x=std::cos(e.angle), y=std::sin(e.angle);
            const double du=std::hypot(e.x*x,e.y*y), dv=std::hypot(e.x*y,e.y*x);
            c.area=kPi*e.x*e.y;
            c.sample={p.start.u+e.x*x,p.start.v+e.x*y};
            include(c.box,p.start.u-du,p.start.v-dv);
            include(c.box,p.start.u+du,p.start.v+dv);
            c.edges.push_back(edge.Edge());
            c.boxes.push_back(c.box);
            return true;
        } catch (const Standard_Failure&) { out=degenerate(ci,-1); return false; }
    }
    // A circle is stored as radius != 0; radius == 0 with no chain is empty.
    if (p.radius != 0.0 || !hasChain) {
        c.circle = true;
        if (hasChain) {
            out = degenerate(ci, 0);
            return false;
        }
        c.center = p.start;
        c.radius = p.radius;
        if (!finite(c.center) || !std::isfinite(c.radius) || !(c.radius > kCloseTol)) {
            out = degenerate(ci, -1);
            return false;
        }
        c.area = kPi * c.radius * c.radius;
        c.sample = {c.center.u + c.radius, c.center.v};
        include(c.box, c.center.u - c.radius, c.center.v - c.radius);
        include(c.box, c.center.u + c.radius, c.center.v + c.radius);
        try {
            gp_Ax2 axes(gp_Pnt(c.center.u, c.center.v, 0.0), gp_Dir(0.0, 0.0, 1.0));
            gp_Circ circle(axes, c.radius);
            BRepBuilderAPI_MakeEdge edge(circle);
            if (!edge.IsDone()) {
                out = degenerate(ci, -1);
                return false;
            }
            c.edges.push_back(edge.Edge());
            c.boxes.push_back(c.box);
        } catch (const Standard_Failure&) {
            out = degenerate(ci, -1);
            return false;
        }
        return true;
    }

    const int n = static_cast<int>(p.chain.size());
    std::vector<UV> starts(n), ends(n), throughs(n);
    std::vector<Arc> arcs(n);
    std::vector<char> isArc(n, 0);
    std::vector<char> isSpline(n, 0);

    // Per-edge geometry validation and error localisation.
    for (int i = 0; i < n; ++i) {
        const rad3d::Segment& s = p.chain[i];
        const UV a = s.restart.value_or(i ? p.chain[i - 1].end : p.start);
        const UV b = s.end;
        starts[i] = a;
        ends[i] = b;
        if (!finite(a) || !finite(b) || (s.through && !finite(*s.through))) {
            out = degenerate(ci, i);
            return false;
        }
        if (s.through && s.splineLike()) {
            out = degenerate(ci, i);
            return false;
        }
        if (s.splineLike()) {
            if (s.spline.size() > 64) {
                out = degenerate(ci, i);
                return false;
            }
            isSpline[i] = 1;
            const auto def = spline::definition(a, s.spline, s.splineHandles, s.splineKind, b);
            if (def.points.size() < 2 || def.points.size() > 65) {
                out = degenerate(ci, i);
                return false;
            }
            bool valid = true;
            UV previous = a;
            for (size_t k = 1; k + 1 < def.points.size(); ++k) {
                const UV& knot = def.points[k];
                if (!finite(knot) || distance(previous, knot) <= kCloseTol) {
                    valid = false;
                    break;
                }
                previous = knot;
            }
            if (!valid || distance(previous, b) <= kCloseTol) {
                out = degenerate(ci, i);
                return false;
            }
            const bool handleMode = def.kind == SplineKind::Fit ||
                (def.kind == SplineKind::Control && !def.handles.empty());
            if (handleMode) {
                if (def.handles.size() != def.points.size() * 2) {
                    out = degenerate(ci, i);
                    return false;
                }
                for (const UV& h : def.handles)
                    if (!finite(h)) { out = degenerate(ci, i); return false; }
            } else if (!def.handles.empty() ||
                       (def.kind == SplineKind::Control && def.points.size() > 25)) {
                out = degenerate(ci, i);
                return false;
            }
        } else if (distance(a, b) <= kCloseTol) {
            out = degenerate(ci, i);
            return false;
        }
        if (s.through) {
            isArc[i] = 1;
            throughs[i] = *s.through;
            if (distance(a, *s.through) <= kCloseTol ||
                distance(b, *s.through) <= kCloseTol) {
                out = degenerate(ci, i);
                return false;
            }
            arcs[i] = arcThrough(a, *s.through, b);
            if (!arcs[i].ok) {
                out = degenerate(ci, i);
                return false;
            }
        }
    }

    const bool singleClosedSpline = n == 1 && isSpline[0];
    if (n < 2 && !singleClosedSpline) {
        out = open(ci, 0);
        return false;
    }
    // A restart is the gap left behind by a removed edge: localise to the edge
    // just before the break.
    for (int i = 0; i < n; ++i) {
        if (p.chain[i].restart) {
            out = open(ci, i == 0 ? 0 : i - 1);
            return false;
        }
    }
    // Closing gap: localise to the last edge before the gap.
    const double gap = distance(ends[n - 1], starts[0]);
    if (gap > kCloseTol) {
        out = open(ci, n - 1);
        return false;
    }
    if (gap > 0.0) {
        ends[n - 1] = starts[0];
        if (isArc[n - 1]) {
            arcs[n - 1] = arcThrough(starts[n - 1], throughs[n - 1], ends[n - 1]);
            if (!arcs[n - 1].ok) {
                out = degenerate(ci, n - 1);
                return false;
            }
        }
    }

    // Build segment records, bounds and the exact enclosed area. Coordinates
    // are taken relative to the first vertex so Green's theorem stays accurate
    // for shapes far away from the origin.
    c.segments.resize(n);
    c.box = Box{};
    const UV origin = starts[0];
    double twiceArea = 0;
    for (int i = 0; i < n; ++i) {
        Piece& s = c.segments[i];
        s.a = starts[i];
        s.b = ends[i];
        s.arc = isArc[i] != 0;
        s.spline = isSpline[i] != 0;
        s.through = throughs[i];
        if (s.spline) {
            const auto& source = p.chain[size_t(i)];
            s.splineDef = spline::definition(s.a, source.spline, source.splineHandles,
                                             source.splineKind, s.b);
            s.path = spline::samples(s.splineDef, 16);
            const auto& path = s.path;
            s.box = Box{};
            for (const UV& point : path) include(s.box, point.u, point.v);
            double twice = 0;
            for (size_t j = 1; j < path.size(); ++j) {
                const double au = path[j - 1].u - origin.u, av = path[j - 1].v - origin.v;
                const double bu = path[j].u - origin.u, bv = path[j].v - origin.v;
                twice += au * bv - bu * av;
            }
            twiceArea += twice;
        } else if (s.arc) {
            s.geom = arcs[i];
            s.box = arcBox(s.a, s.b, s.geom);
            twiceArea += 2 * arcArea(origin, s.geom);
        } else {
            s.box = Box{};
            include(s.box, s.a.u, s.a.v);
            include(s.box, s.b.u, s.b.v);
            twiceArea += (s.a.u - origin.u) * (s.b.v - origin.v) -
                         (s.b.u - origin.u) * (s.a.v - origin.v);
        }
        merge(c.box, s.box);
    }
    c.area = std::abs(0.5 * twiceArea);
    c.reversed = twiceArea < 0;
    // A closed 2- or 3-edge chain with no enclosed area is a folded-back
    // degenerate (all pairs of such short chains count as adjacent).
    if (n <= 3 && !(c.area > kMinArea)) {
        out = degenerate(ci, -1);
        return false;
    }

    // A point strictly on the boundary of this contour, used to test whether
    // it lies inside the other contours. Pick the interior of the first edge.
    const Piece& first = c.segments[0];
    if (first.spline) {
        c.sample = first.path.size() > 1 ? first.path[first.path.size() / 3] : first.a;
    } else if (first.arc) {
        const double t = first.geom.start + 0.5 * first.geom.sweep;
        c.sample = {first.geom.center.u + first.geom.radius * std::cos(t),
                    first.geom.center.v + first.geom.radius * std::sin(t)};
    } else {
        c.sample = {0.5 * (first.a.u + first.b.u), 0.5 * (first.a.v + first.b.v)};
    }

    // Build the OCCT edges used for distance queries and containment.
    for (int i = 0; i < n; ++i) {
        const Piece& s = c.segments[i];
        try {
            TopoDS_Edge edge;
            if (s.spline) {
                edge = spline::edge2d(s.splineDef);
            } else if (s.arc) {
                GC_MakeArcOfCircle arc(gp_Pnt(s.a.u, s.a.v, 0.0),
                                       gp_Pnt(s.through.u, s.through.v, 0.0),
                                       gp_Pnt(s.b.u, s.b.v, 0.0));
                if (!arc.IsDone()) {
                    out = degenerate(ci, i);
                    return false;
                }
                BRepBuilderAPI_MakeEdge build(arc.Value());
                if (!build.IsDone()) {
                    out = degenerate(ci, i);
                    return false;
                }
                edge = build.Edge();
            } else {
                BRepBuilderAPI_MakeEdge build(gp_Pnt(s.a.u, s.a.v, 0.0),
                                              gp_Pnt(s.b.u, s.b.v, 0.0));
                if (!build.IsDone()) {
                    out = degenerate(ci, i);
                    return false;
                }
                edge = build.Edge();
            }
            c.edges.push_back(edge);
            c.boxes.push_back(s.box);
        } catch (const Standard_Failure&) {
            out = degenerate(ci, i);
            return false;
        }
    }
    return true;
}

bool edgesWithin(const TopoDS_Edge& a, const TopoDS_Edge& b, double tol) {
    try {
        BRepExtrema_DistShapeShape dist(a, b);
        if (dist.IsDone()) return dist.Value() <= tol;
    } catch (const Standard_Failure&) {
    }
    return false;
}

bool selfIntersects(const Contour& c, int ci, Issue& out) {
    const int m = static_cast<int>(c.edges.size());
    if (c.circle || m < 3) return false;
    for (int i = 0; i < m; ++i) {
        for (int j = i + 1; j < m; ++j) {
            // Adjacent edges (including the wrap-around pair) share a vertex by
            // construction; only non-adjacent pairs reveal a self-intersection.
            if (j == i + 1 || (i == 0 && j == m - 1)) continue;
            if (!boxesWithin(c.boxes[i], c.boxes[j], kContactTol)) continue;
            if (edgesWithin(c.edges[i], c.edges[j], kContactTol)) {
                out = makeIssue(IssueKind::SelfIntersection, ci, i, ci, j,
                                label(ci, i) + " self-intersects edge " + std::to_string(j));
                return true;
            }
        }
    }
    return false;
}

bool overlaps(const Contour& a, int ai, const Contour& b, int bi, Issue& out) {
    if (!boxesWithin(a.box, b.box, kContactTol)) return false;
    const int na = static_cast<int>(a.edges.size());
    const int nb = static_cast<int>(b.edges.size());
    for (int i = 0; i < na; ++i) {
        if (!boxesWithin(a.boxes[i], b.box, kContactTol)) continue;
        for (int j = 0; j < nb; ++j) {
            if (!boxesWithin(a.boxes[i], b.boxes[j], kContactTol)) continue;
            if (edgesWithin(a.edges[i], b.edges[j], kContactTol)) {
                const int ae = a.circle ? -1 : i;
                const int be = b.circle ? -1 : j;
                out = makeIssue(IssueKind::Overlap, ai, ae, bi, be,
                                label(ai, ae) + " overlaps " + label(bi, be));
                return true;
            }
        }
    }
    return false;
}

bool buildFace(Contour& c, int ci, Issue& out) {
    try {
        BRepBuilderAPI_MakeWire wireBuilder;
        const int m = static_cast<int>(c.edges.size());
        if (c.circle) {
            wireBuilder.Add(c.edges[0]);
        } else if (!c.reversed) {
            wireBuilder.Add(c.edges[0]);
            for (int i = 1; i < m && wireBuilder.IsDone(); ++i) wireBuilder.Add(c.edges[i]);
        } else {
            // Normalise clockwise chains to a counter-clockwise wire.
            wireBuilder.Add(TopoDS::Edge(c.edges[m - 1].Reversed()));
            for (int i = m - 2; i >= 0 && wireBuilder.IsDone(); --i)
                wireBuilder.Add(TopoDS::Edge(c.edges[i].Reversed()));
        }
        if (!wireBuilder.IsDone()) {
            out = invalid(ci, -1);
            return false;
        }
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(gp::XOY()), wireBuilder.Wire(), true);
        if (!faceBuilder.IsDone() || faceBuilder.Face().IsNull()) {
            out = invalid(ci, -1);
            return false;
        }
        c.face = faceBuilder.Face();
    } catch (const Standard_Failure&) {
        out = invalid(ci, -1);
        return false;
    }
    return true;
}

TopAbs_State classify(const TopoDS_Face& face, const UV& point, double tolerance) {
    try {
        BRepClass_FaceClassifier classifier(face, gp_Pnt(point.u, point.v, 0.0), tolerance);
        return classifier.State();
    } catch (const Standard_Failure&) {
        return TopAbs_UNKNOWN;
    }
}

// Conservative bounds for a profile that may be rejected before a wire/face
// can be built (open chain, self-intersection, overlap, degenerate input).
// Used only to decide whether a clean partial cell is guaranteed disjoint
// from every invalid/reference-excluded contour; false means "unknown", which
// disables partial selection rather than silently dropping that contour.
bool profileBounds(const Profile& p, Box& box) {
    box = Box{};
    if (p.standalonePoint) return false;
    try {
        if (p.ellipse) {
            const auto& e = *p.ellipse;
            const UV center = p.start;
            const double r = std::max(std::abs(e.x), std::abs(e.y));
            if (!finite(center) || !std::isfinite(r)) return false;
            include(box, center.u - r, center.v - r);
            include(box, center.u + r, center.v + r);
            return box.valid;
        }
        if (p.radius != 0.0 || p.chain.empty()) {
            if (!finite(p.start) || !std::isfinite(p.radius)) return false;
            const double r = std::abs(p.radius);
            include(box, p.start.u - r, p.start.v - r);
            include(box, p.start.u + r, p.start.v + r);
            return box.valid;
        }
        UV a = p.start;
        for (const Segment& seg : p.chain) {
            if (seg.restart) a = *seg.restart;
            const UV b = seg.end;
            if (!finite(a) || !finite(b)) return false;
            include(box, a.u, a.v);
            include(box, b.u, b.v);
            if (seg.through) {
                if (!finite(*seg.through)) return false;
                include(box, seg.through->u, seg.through->v);
                const Arc arc = arcThrough(a, *seg.through, b);
                if (arc.ok) merge(box, arcBox(a, b, arc));
            } else if (seg.splineLike()) {
                try {
                    const auto def = spline::definition(a, seg.spline, seg.splineHandles,
                                                        seg.splineKind, b);
                    for (const UV& point : spline::samples(def, 16))
                        if (finite(point)) include(box, point.u, point.v);
                } catch (...) {
                    // The control points below still bound a polynomial spline
                    // conservatively enough when a definition cannot be built.
                }
                for (const UV& point : seg.spline)
                    if (finite(point)) include(box, point.u, point.v);
                for (const UV& point : seg.splineHandles)
                    if (finite(point)) include(box, point.u, point.v);
            }
            a = b;
        }
        return box.valid;
    } catch (...) {
        return false;
    }
}

void fillPartialCells(const std::vector<Profile>& profiles, Result& result) {
    const int count = static_cast<int>(profiles.size());
    result.parents.assign(count, -1);
    result.partialCells.assign(count, {});
    std::vector<char> clean(count, 1), refOnly(count, 0);
    for (int i = 0; i < count; ++i) {
        refOnly[i] = profiles[i].standalonePoint || profiles[i].construction;
        if (refOnly[i]) {
            clean[i] = 0;
            result.parents[i] = profiles[i].construction ? -3 : -2;
        }
    }
    for (const auto& issue : result.issues) {
        if (issue.contour >= 0 && issue.contour < count) clean[issue.contour] = 0;
        if (issue.otherContour >= 0 && issue.otherContour < count) clean[issue.otherContour] = 0;
    }
    std::vector<Contour> contours(count);
    Issue scratch;
    for (int i = 0; i < count; ++i) {
        if (!clean[i]) continue;
        if (!parseContour(profiles[i], i, contours[i], scratch) ||
            selfIntersects(contours[i], i, scratch)) clean[i] = 0;
    }
    for (int i = 0; i < count; ++i)
        for (int j = i + 1; j < count; ++j) {
            if (!clean[i] || !clean[j]) continue;
            if (overlaps(contours[i], i, contours[j], j, scratch)) clean[i] = clean[j] = 0;
        }
    for (int i = 0; i < count; ++i)
        if (clean[i] && !buildFace(contours[i], i, scratch)) clean[i] = 0;
    std::vector<int> depth(count, 0);
    std::vector<char> inside(static_cast<size_t>(count) * count, 0);
    for (int i = 0; i < count; ++i) {
        if (!clean[i]) continue;
        for (int j = 0; j < count; ++j) {
            if (!clean[j] || i == j || !pointInBox(contours[i].sample, contours[j].box, kContactTol)) continue;
            TopAbs_State state = classify(contours[j].face, contours[i].sample, kCloseTol);
            if (state != TopAbs_IN && state != TopAbs_OUT)
                state = classify(contours[j].face, contours[i].sample, 0.0);
            if (state == TopAbs_IN) {
                inside[static_cast<size_t>(j) * count + i] = 1;
                ++depth[i];
            } else if (state != TopAbs_OUT) {
                clean[i] = 0;
                break;
            }
        }
    }
    for (int i = 0; i < count; ++i) {
        if (!clean[i]) continue;
        if (depth[i] == 0) { result.parents[i] = -1; continue; }
        int best = -1;
        for (int j = 0; j < count; ++j) {
            if (!clean[j] || !inside[static_cast<size_t>(j) * count + i]) continue;
            if (best < 0 || depth[j] > depth[best]) best = j;
        }
        if (best < 0 || depth[best] != depth[i] - 1) { clean[i] = 0; continue; }
        result.parents[i] = best;
    }
    std::vector<char> selectable = clean;
    std::vector<Box> badBounds(count);
    std::vector<char> unknownBad(count, 0);
    for (int bad = 0; bad < count; ++bad) {
        if (clean[bad] || refOnly[bad]) continue;
        if (!profileBounds(profiles[bad], badBounds[bad])) unknownBad[bad] = 1;
    }
    for (int i = 0; i < count; ++i) {
        if (!selectable[i]) continue;
        for (int bad = 0; bad < count; ++bad) {
            if (clean[bad] || refOnly[bad]) continue;
            // Any overlap of bounds (including one box containing the other)
            // is ambiguous: the invalid contour may be inside the selected
            // region or surround it. Never silently drop such a defect.
            if (unknownBad[bad] ||
                boxesWithin(contours[i].box, badBounds[bad], kContactTol)) {
                selectable[i] = 0;
                break;
            }
        }
    }
    for (int i = 0; i < count; ++i) {
        result.partialCells[i].clear();
        if (refOnly[i]) continue;
        if (!selectable[i]) {
            result.parents[i] = -1;
            continue;
        }
        result.partialCells[i].push_back(i);
    }
    for (int j = 0; j < count; ++j) {
        if (!selectable[j]) continue;
        const int p = result.parents[j];
        if (p >= 0 && p < count && selectable[p]) result.partialCells[p].push_back(j);
    }
}

} // namespace

Result analyzeCore(const std::vector<Profile>& profiles) {
    Result result;
    const auto referenceOnly = [&](int i) {
        return profiles[i].standalonePoint || profiles[i].construction;
    };
    if (profiles.empty() || std::ranges::all_of(profiles, [&](const Profile& p) {
            return p.standalonePoint || p.construction;
        })) {
        result.issues.push_back(makeIssue(IssueKind::Empty, -1, -1, -1, -1, "no profiles"));
        return result;
    }
    const int count = static_cast<int>(profiles.size());
    std::vector<Contour> contours(count);

    // 1. Validate every contour and build its curve edges. Construction
    // geometry is reference-only: it keeps its profile index for citations,
    // but never becomes a region, hole or containment parent.
    for (int i = 0; i < count; ++i) {
        if (referenceOnly(i)) continue;
        Issue problem;
        if (!parseContour(profiles[i], i, contours[i], problem)) result.issues.push_back(std::move(problem));
    }
    if (!result.issues.empty()) return result;

    // 2. Self-intersections inside each contour, in contour order.
    for (int i = 0; i < count; ++i) {
        if (referenceOnly(i)) continue;
        Issue problem;
        if (selfIntersects(contours[i], i, problem)) {
            result.issues.push_back(std::move(problem));
            return result;
        }
    }

    // 3. Cross-contour intersections, overlaps and contacts.
    for (int i = 0; i < count; ++i)
        for (int j = i + 1; j < count; ++j) {
            Issue problem;
            if (referenceOnly(i) || referenceOnly(j)) continue;
            if (overlaps(contours[i], i, contours[j], j, problem)) {
                result.issues.push_back(std::move(problem));
                return result;
            }
        }

    // 4. Containment hierarchy. With pairwise-disjoint boundaries, a boundary
    //    point of contour i is inside contour j iff the whole contour is.
    for (int i = 0; i < count; ++i) {
        if (referenceOnly(i)) continue;
        Issue problem;
        if (!buildFace(contours[i], i, problem)) {
            result.issues.push_back(std::move(problem));
            return result;
        }
    }
    std::vector<int> depth(count, 0);
    std::vector<char> inside(static_cast<size_t>(count) * count, 0); // [j][i]: i inside j
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            if (i == j || referenceOnly(i) || referenceOnly(j) || !pointInBox(contours[i].sample, contours[j].box, kContactTol)) continue;
            TopAbs_State state = classify(contours[j].face, contours[i].sample, kCloseTol);
            if (state != TopAbs_IN && state != TopAbs_OUT)
                state = classify(contours[j].face, contours[i].sample, 0.0);
            if (state == TopAbs_IN) {
                inside[static_cast<size_t>(j) * count + i] = 1;
                ++depth[i];
            } else if (state != TopAbs_OUT) {
                // Should be unreachable after the clearance checks above.
                result.issues.push_back(makeIssue(IssueKind::Overlap, i, -1, j, -1,
                                                  label(i, -1) + " overlaps " + label(j, -1)));
                return result;
            }
        }
    }

    // 5. Every contour can be picked, including the interior of a hole.
    auto& parent = result.parents;
    parent.assign(count,-1);
    for (int i = 0; i < count; ++i) {
        if (profiles[i].construction) { parent[i] = -3; continue; }
        if (profiles[i].standalonePoint) { parent[i] = -2; continue; }
        if (depth[i] == 0) continue;
        int best = -1;
        for (int j = 0; j < count; ++j) {
            if (!inside[static_cast<size_t>(j) * count + i]) continue;
            if (best < 0 || depth[j] > depth[best]) best = j;
        }
        if (best < 0 || depth[best] != depth[i] - 1) {
            result.issues.push_back(invalid(i, -1));
            return result;
        }
        parent[i] = best;
    }

    // 6. Even-depth contours bound regions; their direct odd-depth children
    //    are holes, and the region's net area removes each hole's full area.
    std::vector<int> regionOf(count, -1);
    for (int i = 0; i < count; ++i) {
        if (referenceOnly(i) || depth[i] % 2 != 0) continue;
        Region region;
        region.outer = i;
        region.area = contours[i].area;
        regionOf[i] = static_cast<int>(result.regions.size());
        result.regions.push_back(std::move(region));
    }
    for (int i = 0; i < count; ++i) {
        if (depth[i] % 2 == 0) continue;
        Region& region = result.regions[regionOf[parent[i]]];
        region.holes.push_back(i);
        region.area -= contours[i].area;
    }
    return result;
}

Result analyze(const std::vector<Profile>& profiles) {
    Result result = analyzeCore(profiles);
    if (!result.ok()) fillPartialCells(profiles, result);
    return result;
}

std::string Issue::diagnostic() const {
    std::string text;
    switch (kind) {
        case IssueKind::Empty: text = "草图没有可识别的封闭轮廓"; break;
        case IssueKind::Open:
            text = "第 " + std::to_string(contour+1) + " 个轮廓（index " + std::to_string(contour) + "）未闭合";
            if (edge >= 0) text += "（边 " + std::to_string(edge) + " 处断开）";
            break;
        case IssueKind::Degenerate:
            text = "第 " + std::to_string(contour+1) + " 个轮廓（index " + std::to_string(contour) + "）存在退化几何";
            if (edge >= 0) text += "（边 " + std::to_string(edge) + "）";
            break;
        case IssueKind::SelfIntersection:
            text = "第 " + std::to_string(contour+1) + " 个轮廓（index " + std::to_string(contour) + "）自相交（边 " +
                   std::to_string(edge) + " 与边 " + std::to_string(otherEdge) + "）";
            break;
        case IssueKind::Overlap:
            text = "第 " + std::to_string(contour+1) + " 个轮廓（index " + std::to_string(contour) + "）（边 " + std::to_string(edge) +
                   "）与轮廓 " + std::to_string(otherContour) + "（边 " +
                   std::to_string(otherEdge) + "）相交或重叠";
            break;
        case IssueKind::Invalid:
        case IssueKind::None:
            text = "第 " + std::to_string(contour+1) + " 个轮廓（index " + std::to_string(contour) + "）几何无效";
            if (edge >= 0) text += "（边 " + std::to_string(edge) + "）";
            break;
    }
    if (kind == IssueKind::Open) text += "，请闭合轮廓或改选其他封闭区域";
    else if (kind == IssueKind::SelfIntersection) text += "，请修正交叉线段后重新选择";
    else if (kind == IssueKind::Overlap) text += "，请消除重叠或改选互不重叠的区域";
    if (!message.empty()) text += " [" + message + "]";
    return text;
}

std::vector<int> Result::cell(int outer) const {
    if (outer<0 || outer>=int(parents.size())) return {};
    if (!ok()) {
        if (outer>=int(partialCells.size())) return {};
        return partialCells[outer];
    }
    if (parents[outer]<-1) return {};
    std::vector<int> ids{outer};
    for (int i=0;i<int(parents.size());++i)
        if (parents[i]==outer) ids.push_back(i);
    return ids;
}

CellSelection selectCell(const Result& analysis, int outer) {
    CellSelection out;
    const int count = static_cast<int>(analysis.parents.size());
    if (outer < 0 || outer >= count) {
        out.reason = "轮廓编号超出范围，请选择有效的草图轮廓";
        return out;
    }
    if (analysis.parents[outer] == -3) {
        out.reason = "构造线（轮廓 " + std::to_string(outer) + "）仅作参考，不能形成实体区域";
        return out;
    }
    if (analysis.parents[outer] == -2) {
        out.reason = "独立点（轮廓 " + std::to_string(outer) + "）仅作参考，不能形成封闭选区";
        return out;
    }
    out.contours = analysis.cell(outer);
    if (out.contours.empty()) {
        if (!analysis.ok()) {
            for (const auto& issue : analysis.issues) {
                if (issue.contour == outer || issue.otherContour == outer) {
                    out.reason = issue.diagnostic();
                    break;
                }
            }
            if (out.reason.empty())
                out.reason = "轮廓 " + std::to_string(outer) + " 与异常或未闭合轮廓接触/相交，请检查边界后重新选择";
        } else {
            out.reason = "轮廓 " + std::to_string(outer) + " 不是可独立选区的封闭外环，请点击有效封闭区域";
        }
        return out;
    }
    out.ok = true;
    out.outer = outer;
    for (size_t k = 1; k < out.contours.size(); ++k) out.holes.push_back(out.contours[k]);
    if (analysis.ok()) {
        for (const auto& region : analysis.regions) {
            if (region.outer == outer) { out.area = region.area; break; }
        }
    }
    return out;
}

CellSelection selectCell(const std::vector<Profile>& profiles, int outer) {
    Result analysis = analyze(profiles);
    CellSelection out = selectCell(analysis, outer);
    if (out.ok) {
        std::vector<Profile> picked;
        for (int index : out.contours) {
            if (index >= 0 && index < static_cast<int>(profiles.size()))
                picked.push_back(profiles[index]);
        }
        Result sub = analyze(picked);
        if (sub.ok() && !sub.regions.empty()) out.area = sub.regions[0].area;
    }
    return out;
}

} // namespace rad3d::regions
