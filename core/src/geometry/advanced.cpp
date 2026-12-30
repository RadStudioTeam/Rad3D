// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/advanced.hpp>

#include <rad3d/regions.hpp>

#include "occt_display.hpp"
#include "spline_curve.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_TransitionMode.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rad3d {
namespace {

constexpr double kPi = std::numbers::pi;

// A diagnosed, user-level failure that is turned into an AdvancedOutcome.
struct Failure {
    AdvancedIssue issue = AdvancedIssue::KernelFailure;
    int contour = -1;
    int edge = -1;
    std::string message;
};

AdvancedOutcome failed(Failure failure) {
    AdvancedOutcome outcome;
    outcome.ok = false;
    outcome.issue = failure.issue;
    outcome.contour = failure.contour;
    outcome.edge = failure.edge;
    outcome.message = std::move(failure.message);
    return outcome;
}

AdvancedOutcome succeeded(Solid solid) {
    AdvancedOutcome outcome;
    outcome.ok = true;
    outcome.solid.emplace(std::move(solid));
    outcome.issue = AdvancedIssue::None;
    outcome.contour = -1;
    outcome.edge = -1;
    outcome.message.clear();
    return outcome;
}

std::string coord(double value) {
    char buffer[48]{};
    const int n = std::snprintf(buffer, sizeof(buffer), "%.6g", value);
    return std::string(buffer, n > 0 ? std::size_t(n) : 0);
}

std::string uvText(UV p) {
    return "(" + coord(p.u) + ", " + coord(p.v) + ")";
}

bool finite(UV p) {
    return std::isfinite(p.u) && std::isfinite(p.v);
}

// ---------------------------------------------------------------------------
// Sketch-plane helpers.
// ---------------------------------------------------------------------------

gp_Vec vec(const Point& p) { return {p.x, p.y, p.z}; }
gp_Vec vec(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }

gp_Vec planeRight(const Plane& plane) { return vec(plane.right); }
gp_Vec planeNormal(const Plane& plane) { return vec(plane.normal); }
// Sketch V axis: normal x right (the gp_Ax2 / gp_Ax3 convention).
gp_Vec planeUp(const Plane& plane) { return planeNormal(plane).Crossed(planeRight(plane)); }

gp_Pnt worldPoint(const Plane& plane, UV p) {
    return gp_Pnt(plane.origin.x, plane.origin.y, plane.origin.z)
        .Translated(planeRight(plane) * p.u + planeUp(plane) * p.v);
}

// Average of the contour's vertices mapped to world space. Circles use the
// centre. Only used to derive a loft direction and to detect coincident
// sections, so an approximate centroid is sufficient.
gp_Vec worldCentre(const Sketch& sketch) {
    const Profile& profile = sketch.profiles.front();
    if (profile.ellipse || profile.radius != 0) return vec(worldPoint(sketch.plane, profile.start));
    const std::size_t n = profile.chain.size();
    if (n == 0) return vec(worldPoint(sketch.plane, profile.start));
    if (std::any_of(profile.chain.begin(), profile.chain.end(),
                    [](const Segment& s) { return s.splineLike(); })) {
        gp_Vec sum(0.0, 0.0, 0.0);
        int count = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const Segment& segment = profile.chain[i];
            if (segment.splineLike()) {
                const auto def=spline::definition(profile.from(i),segment.spline,
                                                  segment.splineHandles,segment.splineKind,segment.end);
                for (const UV& p : spline::samples(def, 8)) {
                    sum += vec(worldPoint(sketch.plane, p));
                    ++count;
                }
            } else {
                sum += vec(worldPoint(sketch.plane, profile.vertex(i)));
                ++count;
            }
        }
        return count ? sum / double(count) : vec(worldPoint(sketch.plane, profile.start));
    }
    gp_Vec sum(0.0, 0.0, 0.0);
    for (std::size_t i = 0; i < n; ++i)
        sum += vec(worldPoint(sketch.plane, profile.vertex(i)));
    return sum / double(n);
}

// Signed area of a closed profile in sketch coordinates: positive means the
// contour is traversed counter-clockwise in (u, v), i.e. its right-hand loop
// normal in world space equals the sketch plane normal.
double signedArea(const Profile& profile) {
    if (profile.ellipse) return kPi*profile.ellipse->x*profile.ellipse->y;
    if (profile.radius > 0) return kPi * profile.radius * profile.radius;
    double area = 0;
    for (std::size_t i = 0; i < profile.chain.size(); ++i) {
        auto p0 = profile.from(i), p1 = profile.chain[i].end;
        if (profile.chain[i].splineLike()) {
            area += spline::signedArea(spline::definition(
                p0,profile.chain[i].spline,profile.chain[i].splineHandles,profile.chain[i].splineKind,p1), {0, 0});
        } else if (auto m = profile.chain[i].through) {
            auto cross = [](UV a, UV b) { return a.u * b.v - a.v * b.u; };
            double d = 2 * (cross(p0, *m) + cross(*m, p1) + cross(p1, p0));
            if (std::abs(d) <= 1e-18) continue;
            auto sq = [](UV p) { return p.u * p.u + p.v * p.v; };
            double cx = (sq(p0) * (p1.v - m->v) + sq(p1) * (m->v - p0.v) + sq(*m) * (p0.v - p1.v)) / d;
            double cy = (sq(p0) * (m->u - p1.u) + sq(p1) * (p0.u - m->u) + sq(*m) * (p1.u - p0.u)) / d;
            double r = std::hypot(p0.u - cx, p0.v - cy);
            auto angle = [&](UV p) { return std::atan2(p.v - cy, p.u - cx); };
            double a0 = angle(p0), a1 = angle(p1), am = angle(*m);
            auto turn = [](double x) { x = std::fmod(x, 2 * kPi); return x < 0 ? x + 2 * kPi : x; };
            double ccw = turn(a1 - a0), through = turn(am - a0);
            double sweep = through <= ccw + 1e-12 ? ccw : -(2 * kPi - ccw);
            area += 0.5 * (r * cx * (std::sin(a1) - std::sin(a0))
                           - r * cy * (std::cos(a1) - std::cos(a0)) + r * r * sweep);
        } else {
            area += 0.5 * (p0.u * p1.v - p1.u * p0.v);
        }
    }
    return area;
}

// Same closed contour traversed in the opposite direction.
Profile reversedProfile(const Profile& profile) {
    Profile out;
    out.radius = 0;
    const std::size_t n = profile.chain.size();
    if (n == 0) return out;
    out.start = profile.chain.back().end;
    out.chain.reserve(n);
    for (std::size_t k = n; k-- > 0;) {
        Segment segment;
        segment.end = k == 0 ? profile.start : profile.chain[k - 1].end;
        segment.through = profile.chain[k].through;
        segment.splineKind = profile.chain[k].splineKind;
        segment.spline = profile.chain[k].spline;
        std::reverse(segment.spline.begin(), segment.spline.end());
        segment.splineHandles = profile.chain[k].splineHandles;
        if (profile.chain[k].splineLike() && !segment.splineHandles.empty()) {
            const std::size_t knots = 2 + segment.spline.size();
            if (segment.splineHandles.size() == 2 * knots) {
                std::vector<UV> reversed(2 * knots);
                for (std::size_t j = 0; j < knots; ++j) {
                    reversed[2 * j] = segment.splineHandles[2 * (knots - 1 - j) + 1];
                    reversed[2 * j + 1] = segment.splineHandles[2 * (knots - 1 - j)];
                }
                segment.splineHandles = std::move(reversed);
            }
        }
        out.chain.push_back(std::move(segment));
    }
    return out;
}

// Closed chain re-traversed starting at vertex `shift` (cyclic rotation of the
// edge sequence, edge direction preserved).
Profile rotatedProfile(const Profile& profile, std::size_t shift) {
    Profile out;
    out.radius = 0;
    const std::size_t n = profile.chain.size();
    if (n == 0) return out;
    shift %= n;
    out.start = profile.vertex(shift);
    out.chain.reserve(n);
    for (std::size_t j = 0; j < n; ++j) {
        const std::size_t source = (shift + j) % n;
        Segment segment;
        segment.end = profile.chain[source].end;
        segment.through = profile.chain[source].through;
        segment.splineKind = profile.chain[source].splineKind;
        segment.spline = profile.chain[source].spline;
        segment.splineHandles = profile.chain[source].splineHandles;
        out.chain.push_back(std::move(segment));
    }
    return out;
}

// Closed chain traversed counter-clockwise in sketch coordinates.
Profile counterClockwise(const Profile& profile) {
    return signedArea(profile) < 0 ? reversedProfile(profile) : profile;
}

struct ChainAlignment {
    Profile profile;
    bool reversed = false;
    std::size_t shift = 0;
    double cost = 0;
};

// Chooses the traversal direction and start vertex of section B that best
// matches section A in world space. The loft axis d is projected out before
// comparing vertices: two corresponding vertices are allowed to be arbitrarily
// far apart along the loft direction (that is simply the spacing between the
// sections), while their transverse offset measures how twisted the
// correspondence is. For parallel planes this pairs points with the same
// transverse position (independent of the plane normals or sketch winding);
// for perpendicular (hinge-like) sections it pairs the vertices that meet at
// the common edge.
ChainAlignment alignChain(const Profile& a, const Plane& planeA, const Profile& b,
                          const Plane& planeB, const gp_Dir& axis) {
    const std::size_t n = a.chain.size();
    std::vector<gp_Pnt> pa(n), bCCW(n), bCW(n);
    for (std::size_t i = 0; i < n; ++i) {
        pa[i] = worldPoint(planeA, a.vertex(i));
        bCCW[i] = worldPoint(planeB, b.vertex(i));
    }
    for (std::size_t j = 0; j < n; ++j) bCW[j] = bCCW[(n - j) % n];
    const gp_Vec d(axis);
    auto cost = [&](const std::vector<gp_Pnt>& other, std::size_t shift) {
        double total = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + shift) % n;
            gp_Vec diff(pa[i], other[j]);
            const double along = diff.Dot(d);
            total += diff.SquareMagnitude() - along * along;
        }
        return total;
    };
    const Profile bReversed = reversedProfile(b);
    ChainAlignment best;
    best.cost = std::numeric_limits<double>::infinity();
    for (int reversal = 0; reversal < 2; ++reversal) {
        const auto& other = reversal ? bCW : bCCW;
        for (std::size_t shift = 0; shift < n; ++shift) {
            const double candidate = cost(other, shift);
            // Strict improvement only: ties keep the earlier candidate, which
            // prefers the original winding (no reversal) and the smallest shift.
            if (!std::isfinite(best.cost)
                || candidate < best.cost - 1e-9 * std::max(1.0, best.cost)) {
                best.cost = candidate;
                best.reversed = reversal != 0;
                best.shift = shift;
            }
        }
    }
    best.profile = rotatedProfile(best.reversed ? bReversed : b, best.shift);
    return best;
}

// ---------------------------------------------------------------------------
// Validation.
// ---------------------------------------------------------------------------

// Validates the single profile of a sweep section or loft section. Anything
// that cannot serve as a closed, simple, bounded cross-section is reported as
// EmptySketch (no profiles at all) or InvalidSection with a 1-based contour
// (and 1-based edge where the analysis located one).
std::optional<Failure> checkSection(const Sketch& sketch, const std::string& label) {
    if (sketch.profiles.empty())
        return Failure{AdvancedIssue::EmptySketch, -1, -1,
                       label + " is empty: the sketch has no profile"};
    if (sketch.profiles.size() > 1) {
        const std::size_t count = sketch.profiles.size();
        int contour = 2;
        std::string message = label + " has " + std::to_string(count)
                              + " profiles; a section must have exactly one closed contour without holes";
        if (count <= 16) {
            try {
                const auto analysis = regions::analyze(sketch.profiles);
                if (analysis.ok()) {
                    if (analysis.regions.size() == 1 && !analysis.regions.front().holes.empty()) {
                        contour = analysis.regions.front().holes.front() + 1;
                        message = label + " has an inner hole contour (contour " + std::to_string(contour)
                                  + "), but a section must not contain holes";
                    } else if (analysis.regions.size() > 1) {
                        message = label + " has " + std::to_string(count)
                                  + " separate contours, but a section must have exactly one";
                    }
                }
            } catch (...) {
            }
        }
        return Failure{AdvancedIssue::InvalidSection, contour, -1, std::move(message)};
    }
    const Profile& profile = sketch.profiles.front();
    if (!profile.ellipse && profile.radius == 0 && profile.chain.empty())
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 is empty (neither a circle nor a chain)"};
    if (profile.radius != 0 && (!std::isfinite(profile.radius) || !(profile.radius > Precision::Confusion())))
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 is a circle with an invalid radius (it must be finite and positive)"};
    // Planar region analysis: closure, self-intersection, degenerate edges and
    // bounded regions are all checked here, and problems are localised to a
    // 1-based contour and edge before the structural sketch validation runs.
    try {
        const auto analysis = regions::analyze(sketch.profiles);
        if (!analysis.ok()) {
            const regions::Issue& issue = analysis.issues.front();
            const int contour = issue.contour >= 0 ? issue.contour + 1 : 1;
            const int edge = issue.edge >= 0 ? issue.edge + 1 : -1;
            return Failure{AdvancedIssue::InvalidSection, contour, edge,
                           label + ": profile " + std::to_string(contour) + " is invalid: " + issue.message};
        }
        if (analysis.regions.size() != 1 || analysis.regions.front().outer != 0
            || !analysis.regions.front().holes.empty())
            return Failure{AdvancedIssue::InvalidSection, 1, -1,
                           label + ": profile 1 must enclose exactly one bounded region without holes"};
    } catch (const std::exception& error) {
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 could not be analysed: " + error.what()};
    } catch (...) {
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 could not be analysed"};
    }
    // Structural validity of the plane, sketch metadata, constraints and the
    // exact edge/wire construction.
    try {
        sketch.validate();
    } catch (const std::exception& error) {
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 is not a valid sketch profile: " + error.what()};
    } catch (...) {
        return Failure{AdvancedIssue::InvalidSection, 1, -1,
                       label + ": profile 1 is not a valid sketch profile"};
    }
    return std::nullopt;
}

// Validates the sweep path sketch: exactly one profile, a single continuous
// run (restart segments are reported first as PathDiscontinuous), and usable
// segments (non-zero length, valid arc geometry, closed loops not
// self-intersecting).
std::optional<Failure> checkPath(const Sketch& sketch) {
    const std::string label = "Path";
    if (sketch.profiles.empty())
        return Failure{AdvancedIssue::EmptySketch, -1, -1,
                       "Path sketch is empty: the sketch has no path profile"};
    if (sketch.profiles.size() > 1)
        return Failure{AdvancedIssue::InvalidPath, 2, -1,
                       "Path sketch has " + std::to_string(sketch.profiles.size())
                           + " profiles; a sweep path requires exactly one profile"};
    const Profile& profile = sketch.profiles.front();
    if (profile.radius == 0) {
        // A restart marks the beginning of a new disconnected run. Report the
        // first one before any geometry checks so a degenerate piece of a
        // broken path is still diagnosed as a discontinuity at the right edge.
        for (std::size_t i = 0; i < profile.chain.size(); ++i) {
            if (!profile.chain[i].restart) continue;
            const int edge = int(i) + 1;
            return Failure{AdvancedIssue::PathDiscontinuous, 1, edge,
                           "path profile 1 is discontinuous: segment " + std::to_string(i) + " (edge "
                               + std::to_string(edge) + ") starts a new disconnected run at "
                               + uvText(*profile.chain[i].restart)
                               + "; the path must be one continuous chain without restarts"};
        }
    }
    if (!profile.ellipse && profile.radius == 0 && profile.chain.empty())
        return Failure{AdvancedIssue::InvalidPath, 1, -1,
                       "path profile 1 is empty (neither a circle nor a chain)"};
    if (profile.ellipse || profile.radius != 0) {
        if (!profile.ellipse && (!std::isfinite(profile.radius) || !(profile.radius > Precision::Confusion())))
            return Failure{AdvancedIssue::InvalidPath, 1, -1,
                           "path profile 1 is a circle with an invalid radius (it must be finite and positive)"};
        // Structural validation checks the finite centre and positive radius.
        try {
            sketch.validate();
        } catch (const std::exception& error) {
            return Failure{AdvancedIssue::InvalidPath, 1, -1,
                           label + ": profile 1 is not a valid sketch profile: " + error.what()};
        } catch (...) {
            return Failure{AdvancedIssue::InvalidPath, 1, -1,
                           label + ": profile 1 is not a valid sketch profile"};
        }
        return std::nullopt;
    }
    // Check the run's segments before wire construction so a degenerate
    // segment is located on its own 1-based edge.
    for (std::size_t i = 0; i < profile.chain.size(); ++i) {
        const int edge = int(i) + 1;
        const UV a = profile.from(i), b = profile.chain[i].end;
        const std::string where = "path segment " + std::to_string(i) + " (edge "
                                  + std::to_string(edge) + ")";
        if (!finite(a) || !finite(b))
            return Failure{AdvancedIssue::InvalidPath, 1, edge,
                           where + " has a non-finite endpoint"};
        const double length = std::hypot(b.u - a.u, b.v - a.v);
        if (!(length > Precision::Confusion()))
            return Failure{AdvancedIssue::InvalidPath, 1, edge,
                           where + " is degenerate: start " + uvText(a) + " and end " + uvText(b)
                               + " coincide"};
        if (auto through = profile.chain[i].through) {
            if (!finite(*through))
                return Failure{AdvancedIssue::InvalidPath, 1, edge,
                               where + " has a non-finite arc point"};
            if (std::hypot(through->u - a.u, through->v - a.v) <= Precision::Confusion()
                || std::hypot(through->u - b.u, through->v - b.v) <= Precision::Confusion())
                return Failure{AdvancedIssue::InvalidPath, 1, edge,
                               where + " is a degenerate arc: its through point coincides with an endpoint"};
            try {
                GC_MakeArcOfCircle arc(gp_Pnt(a.u, a.v, 0), gp_Pnt(through->u, through->v, 0),
                                       gp_Pnt(b.u, b.v, 0));
                if (!arc.IsDone())
                    return Failure{AdvancedIssue::InvalidPath, 1, edge,
                                   where + " is a degenerate arc: start, through and end are collinear or coincident"};
            } catch (const std::exception& error) {
                return Failure{AdvancedIssue::InvalidPath, 1, edge,
                               where + " is not a valid arc: " + error.what()};
            }
        }
    }
    try {
        sketch.validate();
    } catch (const std::exception& error) {
        return Failure{AdvancedIssue::InvalidPath, 1, -1,
                       label + ": profile 1 is not a valid sketch profile: " + error.what()};
    } catch (...) {
        return Failure{AdvancedIssue::InvalidPath, 1, -1,
                       label + ": profile 1 is not a valid sketch profile"};
    }
    if (profile.closed()) {
        // A closed chain may legitimately consist of two arcs (a lens or a
        // circle), so let the planar analysis decide: straight chains that
        // fold back on themselves have zero enclosed area and are rejected.
        try {
            // Sweep paths are guide curves: construction geometry never bounds
            // a section region, but a closed construction chain is still a
            // valid geometric loop. Evaluate the loop on a non-construction
            // copy so self-intersection and folded zero-area loops are still
            // rejected without reporting "no profiles".
            std::vector<Profile> loopProfiles = sketch.profiles;
            loopProfiles.front().construction = false;
            const auto analysis = regions::analyze(loopProfiles);
            if (!analysis.ok()) {
                const regions::Issue& issue = analysis.issues.front();
                const int edge = issue.edge >= 0 ? issue.edge + 1 : -1;
                return Failure{AdvancedIssue::InvalidPath, 1, edge,
                               "path profile 1 is not a valid closed loop: " + issue.message};
            }
        } catch (const std::exception& error) {
            return Failure{AdvancedIssue::InvalidPath, 1, -1,
                           std::string("path profile 1 could not be analysed: ") + error.what()};
        } catch (...) {
            return Failure{AdvancedIssue::InvalidPath, 1, -1,
                           "path profile 1 could not be analysed"};
        }
    }
    return std::nullopt;
}

// Outline wire of a validated single-profile sketch (no restarts).
TopoDS_Wire outlineWire(const Sketch& sketch) {
    TopoDS_Shape shape = OcctDisplay::outline(sketch.plane, sketch.profiles.front());
    if (shape.IsNull() || shape.ShapeType() != TopAbs_WIRE)
        throw std::runtime_error("profile did not produce a single wire");
    return TopoDS::Wire(shape);
}

// ---------------------------------------------------------------------------
// Result validation shared by loft and sweep.
// ---------------------------------------------------------------------------

bool finalize(const TopoDS_Shape& shape, const std::string& operation, std::optional<Solid>& solid,
              std::string& error) {
    try {
        if (shape.IsNull()) {
            error = operation + " kernel returned a null shape";
            return false;
        }
        int solids = 0;
        for (TopExp_Explorer it(shape, TopAbs_SOLID); it.More(); it.Next()) ++solids;
        if (solids != 1) {
            error = operation + " kernel produced " + std::to_string(solids)
                    + " solid(s); exactly one valid solid is required";
            return false;
        }
        if (!BRepCheck_Analyzer(shape).IsValid()) {
            error = operation + " result failed the OCCT validity check";
            return false;
        }
        // Measure the raw shape first so a non-positive volume is reported
        // clearly rather than as the generic wrapper error.
        GProp_GProps properties;
        BRepGProp::VolumeProperties(shape, properties);
        const double rawVolume = properties.Mass();
        if (!std::isfinite(rawVolume) || !(rawVolume > 0.0)) {
            error = operation + " result has a non-positive or non-finite volume (" + coord(rawVolume)
                    + " mm^3); the section/path combination is degenerate or self-intersecting";
            return false;
        }
        Solid candidate = Solid::fromShape(shape);
        const Metrics metrics = candidate.metrics();
        if (metrics.solid_count != 1) {
            error = operation + " result contains " + std::to_string(metrics.solid_count)
                    + " solids instead of one";
            return false;
        }
        if (!std::isfinite(metrics.volume_mm3) || !(metrics.volume_mm3 > 0.0)) {
            error = operation + " result has a non-positive or non-finite volume ("
                    + coord(metrics.volume_mm3) + " mm^3)";
            return false;
        }
        for (double extent : metrics.size_mm) {
            if (!std::isfinite(extent) || extent < 0.0) {
                error = operation + " result has invalid bounds";
                return false;
            }
        }
        solid.emplace(std::move(candidate));
        return true;
    } catch (const std::exception& exception) {
        error = operation + " result is unusable: " + exception.what();
        return false;
    } catch (...) {
        error = operation + " result is unusable: unknown kernel error";
        return false;
    }
}

// Start point and initial unit tangent of a path wire, taken from its first
// edge and its orientation within the wire.
bool pathStartTangent(const TopoDS_Wire& wire, gp_Pnt& start, gp_Vec& tangent) {
    TopoDS_Edge first;
    for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) {
        first = TopoDS::Edge(it.Current());
        break;
    }
    if (first.IsNull()) return false;
    BRepAdaptor_Curve curve(first);
    const double u0 = curve.FirstParameter(), u1 = curve.LastParameter();
    if (!std::isfinite(u0) || !std::isfinite(u1) || !(u1 > u0)) return false;
    const gp_Pnt p0 = curve.Value(u0), p1 = curve.Value(u1);
    const gp_Pnt pmid = curve.Value(0.5 * (u0 + u1));
    TopoDS_Vertex firstVertex, lastVertex;
    TopExp::Vertices(first, firstVertex, lastVertex);
    // The first vertex of the edge (respecting its orientation in the wire)
    // tells which parameter end is the path start.
    bool atLast = false;
    if (!firstVertex.IsNull()) {
        const gp_Pnt v = BRep_Tool::Pnt(firstVertex);
        atLast = v.Distance(p1) < v.Distance(p0) - 1e-12;
    }
    double param = atLast ? u1 : u0;
    start = atLast ? p1 : p0;
    gp_Pnt dummy;
    curve.D1(param, dummy, tangent);
    if (atLast) tangent.Reverse();
    // A non-closed first edge has distinct ends: make sure the tangent points
    // from the start end into the edge (works even if orientation handling of
    // the adaptor differs).
    if (p0.Distance(p1) > 1e-9) {
        const gp_Vec inward(start, pmid);
        if (tangent.Dot(inward) < 0.0) tangent.Reverse();
    }
    return tangent.Magnitude() > 1e-12;
}

} // namespace

// ---------------------------------------------------------------------------
// Two-section loft.
// ---------------------------------------------------------------------------
AdvancedOutcome loft(const Sketch& sectionA, const Sketch& sectionB) {
    if (auto problem = checkSection(sectionA, "Section A"))
        return failed(std::move(*problem));
    if (auto problem = checkSection(sectionB, "Section B"))
        return failed(std::move(*problem));
    const Profile& a = sectionA.profiles.front();
    const Profile& b = sectionB.profiles.front();
    const bool circleA = a.ellipse || a.radius != 0, circleB = b.ellipse || b.radius != 0;
    if (circleA != circleB) {
        const std::string kindA = circleA ? "a circle" : "a closed chain";
        const std::string kindB = circleB ? "a circle" : "a closed chain";
        return failed({AdvancedIssue::InvalidSection, -1, -1,
                       "incompatible section kinds: section A is " + kindA + " while section B is "
                           + kindB + "; a loft requires two circles or two closed chains"});
    }
    if (!circleA && a.chain.size() != b.chain.size())
        return failed({AdvancedIssue::InvalidSection, -1, -1,
                       "incompatible section topology: section A has " + std::to_string(a.chain.size())
                           + " edges while section B has " + std::to_string(b.chain.size())
                           + " edges; both closed chains must have the same edge count"});
    try {
        const gp_Vec normalA = planeNormal(sectionA.plane), normalB = planeNormal(sectionB.plane);
        const gp_Vec centreA = worldCentre(sectionA), centreB = worldCentre(sectionB);
        // Sections lying in one and the same plane cannot bound a loft; this
        // is an orientation problem rather than bad geometry in either sketch.
        if (normalA.Crossed(normalB).Magnitude() <= 1e-9
            && std::abs((centreB - centreA).Dot(normalA)) <= 1e-7)
            return failed({AdvancedIssue::Orientation, -1, -1,
                           "section A and section B lie in the same plane; a loft between coplanar "
                           "sections has no direction, volume or consistent orientation"});
        // Loft direction: from the centre of section A to the centre of B.
        const gp_Vec delta = centreB - centreA;
        if (delta.Magnitude() <= 1e-9)
            return failed({AdvancedIssue::Orientation, -1, -1,
                           "section A and section B share the same centre; the loft direction and "
                           "orientation are undefined (the sections are coincident or intersect)"});
        const gp_Dir axis(delta);
        // For parallel planes the transverse comparison axis is the common
        // plane normal, so points are paired by transverse position even when
        // the sections are far apart in-plane. For non-parallel planes the
        // centre-to-centre direction (the loft axis) is projected out instead.
        const bool parallelPlanes = normalA.Crossed(normalB).Magnitude() <= 1e-9;
        const gp_Dir transverseAxis = parallelPlanes ? gp_Dir(normalA) : axis;
        TopoDS_Wire wireA, wireB;
        if (circleA) {
            wireA = outlineWire(sectionA);
            wireB = outlineWire(sectionB);
        } else {
            // Normalise A to counter-clockwise in its sketch and pick the
            // twist-free winding/start of B in world space.
            const Profile alignedA = counterClockwise(a);
            const Profile alignedB = counterClockwise(b);
            const ChainAlignment alignment =
                alignChain(alignedA, sectionA.plane, alignedB, sectionB.plane, transverseAxis);
            Sketch first = sectionA, second = sectionB;
            first.profiles = {alignedA};
            second.profiles = {alignment.profile};
            wireA = outlineWire(first);
            wireB = outlineWire(second);
        }
        BRepOffsetAPI_ThruSections builder(true, true, Precision::Confusion());
        // Wires are oriented and aligned above; compatibility processing is
        // kept on so the kernel starts both wires at the matching origin even
        // for circles whose planes have opposite normals.
        builder.CheckCompatibility(true);
        builder.AddWire(wireA);
        builder.AddWire(wireB);
        builder.Build();
        if (!builder.IsDone())
            return failed({AdvancedIssue::KernelFailure, -1, -1,
                           "loft kernel did not complete (BRepOffsetAPI_ThruSections::IsDone is false); "
                           "the two section loops may intersect, touch or be otherwise incompatible"});
        std::optional<Solid> solid;
        std::string error;
        if (!finalize(builder.Shape(), "loft", solid, error))
            return failed({AdvancedIssue::KernelFailure, -1, -1, std::move(error)});
        return succeeded(std::move(*solid));
    } catch (const std::exception& error) {
        return failed({AdvancedIssue::KernelFailure, -1, -1,
                       std::string("loft kernel failure: ") + error.what()});
    } catch (...) {
        return failed({AdvancedIssue::KernelFailure, -1, -1, "loft kernel failure: unknown exception"});
    }
}

// ---------------------------------------------------------------------------
// Single-path sweep.
// ---------------------------------------------------------------------------
AdvancedOutcome sweep(const Sketch& section, const Sketch& path) {
    if (auto problem = checkSection(section, "Sweep section"))
        return failed(std::move(*problem));
    if (auto problem = checkPath(path))
        return failed(std::move(*problem));
    try {
        const TopoDS_Wire sectionWire = outlineWire(section);
        const TopoDS_Wire pathWire = outlineWire(path);

        gp_Pnt start;
        gp_Vec tangent;
        if (!pathStartTangent(pathWire, start, tangent)) {
            return failed({AdvancedIssue::InvalidPath, 1, -1,
                           "path has no usable initial tangent: its first segment is degenerate"});
        }
        tangent /= tangent.Magnitude();

        // Section frame at the path start: Z = initial tangent, X = projected
        // sketch right axis (sketch up axis when right is parallel to the
        // tangent), Y = Z x X. Pure rigid motion, so sizes stay in mm.
        const gp_Vec right = planeRight(section.plane);
        const gp_Vec up = planeUp(section.plane);
        gp_Vec x = right - tangent * right.Dot(tangent);
        if (x.Magnitude() <= 1e-9) x = up - tangent * up.Dot(tangent);
        if (x.Magnitude() <= 1e-9) {
            // Last resort: any world axis not parallel to the tangent.
            const gp_Vec fallback = std::abs(tangent.X()) < 0.9 ? gp_Vec(1, 0, 0) : gp_Vec(0, 1, 0);
            x = fallback - tangent * fallback.Dot(tangent);
        }
        if (x.Magnitude() <= 1e-9)
            return failed({AdvancedIssue::Orientation, -1, -1,
                           "cannot orient the section perpendicular to the path's initial tangent"});
        x /= x.Magnitude();
        gp_Vec y = tangent.Crossed(x);
        if (y.Magnitude() <= 1e-9)
            return failed({AdvancedIssue::Orientation, -1, -1,
                           "cannot complete the section frame at the path start"});
        y /= y.Magnitude();

        const gp_Ax3 source(gp_Pnt(section.plane.origin.x, section.plane.origin.y, section.plane.origin.z),
                            gp_Dir(planeNormal(section.plane)), gp_Dir(right));
        const gp_Ax3 target(start, gp_Dir(tangent), gp_Dir(x));
        gp_Trsf placement;
        placement.SetDisplacement(source, target);
        const TopoDS_Shape placedShape =
            BRepBuilderAPI_Transform(sectionWire, placement, true).Shape();
        if (placedShape.IsNull() || placedShape.ShapeType() != TopAbs_WIRE)
            throw std::runtime_error("placing the section at the path start did not produce a wire");
        const TopoDS_Wire placed = TopoDS::Wire(placedShape);

        BRepOffsetAPI_MakePipeShell pipe(pathWire);
        // Every path profile lives in one sketch plane, so the path is planar
        // and the plane normal is a valid constant binormal: the section stays
        // perpendicular to the path and turns with the tangent around the
        // binormal, for straight lines, arcs and closed loops alike.
        pipe.SetMode(gp_Dir(planeNormal(path.plane)));
        // Mitred joints at C0 corners of polyline paths.
        pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
        pipe.Add(placed, false, false);
        pipe.Build();
        if (!pipe.IsDone())
            return failed({AdvancedIssue::KernelFailure, -1, -1,
                           "sweep kernel did not complete (BRepOffsetAPI_MakePipeShell::IsDone is false, status "
                               + std::to_string(int(pipe.GetStatus())) + ")"});
        if (!pipe.MakeSolid())
            return failed({AdvancedIssue::KernelFailure, -1, -1,
                           "sweep kernel could not close the swept shell into a solid "
                           "(BRepOffsetAPI_MakePipeShell::MakeSolid returned false)"});
        std::optional<Solid> solid;
        std::string error;
        if (!finalize(pipe.Shape(), "sweep", solid, error))
            return failed({AdvancedIssue::KernelFailure, -1, -1, std::move(error)});
        return succeeded(std::move(*solid));
    } catch (const std::exception& error) {
        return failed({AdvancedIssue::KernelFailure, -1, -1,
                       std::string("sweep kernel failure: ") + error.what()});
    } catch (...) {
        return failed({AdvancedIssue::KernelFailure, -1, -1, "sweep kernel failure: unknown exception"});
    }
}

} // namespace rad3d
