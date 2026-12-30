// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <TopoDS_Edge.hxx>
#include <gp_Ax2.hxx>
#include <vector>

// Shared interpolating-spline geometry. Sketch profile segments store only
// interior knots; these helpers own the full point list, OCCT interpolation,
// sampling and area so display, hit-testing, regions and solid features agree.
namespace rad3d::spline {

// Complete planar spline definition. `points` always includes both endpoints:
//   Interpolating: start, interior interpolation knots, end
//   Fit:           full on-curve knot list [start, spline..., end]
//   Control:       full control polygon [start, spline..., end]
struct Definition {
    SplineKind kind = SplineKind::Interpolating;
    std::vector<UV> points;
    std::vector<UV> handles; // 2 per point [in, out] for fit / preliminary control
};

Definition definition(const UV& start,const std::vector<UV>& spline,
                      const std::vector<UV>& handles,SplineKind kind,const UV& end);
std::vector<UV> points(const UV& start,const std::vector<UV>& interior,const UV& end);
// A spline whose last point coincides with its first is a periodic closed loop.
bool closed(const std::vector<UV>& pts);
bool closed(const Definition& def);
// Uniform-parameter samples of the same OCCT interpolant used for edges.
std::vector<UV> samples(const std::vector<UV>& pts,int perSpan);
double length(const std::vector<UV>& pts);
// Signed area contribution relative to origin (positive for a CCW loop).
double signedArea(const std::vector<UV>& pts,const UV& origin);
TopoDS_Edge edge3d(const std::vector<UV>& pts,const gp_Ax2& axes);
// Edge in the XY plane, for regions analysis and planar faces.
TopoDS_Edge edge2d(const std::vector<UV>& pts);

std::vector<UV> samples(const Definition& def,int perSpan);
double length(const Definition& def);
double signedArea(const Definition& def,const UV& origin);
TopoDS_Edge edge3d(const Definition& def,const gp_Ax2& axes);
TopoDS_Edge edge2d(const Definition& def);

} // namespace rad3d::spline
