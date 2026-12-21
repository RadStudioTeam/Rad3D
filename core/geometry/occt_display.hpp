#pragma once
#include <rad3d/solid.hpp>
#include <rad3d/sketch.hpp>
#include <TopoDS_Shape.hxx>
#include <Poly_Triangulation.hxx>

namespace rad3d {
// Private adapter for the single-threaded desktop viewer. Topology is shared.
struct OcctDisplay {
    static TopoDS_Shape shape(const Solid&);
    static TopoDS_Shape outline(const Plane&,const Profile&);
    static occ::handle<Poly_Triangulation> mesh(const Solid&);
};
}
