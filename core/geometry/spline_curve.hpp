#pragma once
#include <rad3d/sketch.hpp>
#include <TopoDS_Edge.hxx>
#include <gp_Ax2.hxx>
#include <vector>

// Shared interpolating-spline geometry. Sketch profile segments store only
// interior knots; these helpers own the full point list, OCCT interpolation,
// sampling and area so display, hit-testing, regions and solid features agree.
namespace rad3d::spline {

std::vector<UV> points(const UV& start,const std::vector<UV>& interior,const UV& end);
// A spline whose last point coincides with its first is a periodic closed loop.
bool closed(const std::vector<UV>& pts);
// Uniform-parameter samples of the same OCCT interpolant used for edges.
std::vector<UV> samples(const std::vector<UV>& pts,int perSpan);
double length(const std::vector<UV>& pts);
// Signed area contribution relative to origin (positive for a CCW loop).
double signedArea(const std::vector<UV>& pts,const UV& origin);
TopoDS_Edge edge3d(const std::vector<UV>& pts,const gp_Ax2& axes);
// Edge in the XY plane, for regions analysis and planar faces.
TopoDS_Edge edge2d(const std::vector<UV>& pts);

} // namespace rad3d::spline
