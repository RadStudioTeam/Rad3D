// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/solid.hpp>
#include <rad3d/sketch.hpp>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <Poly_Triangulation.hxx>

namespace rad3d {
// Private adapter for the single-threaded desktop viewer. Topology is shared.
struct OcctDisplay {
    static TopoDS_Shape shape(const Solid&);
    static TopoDS_Shape outline(const Plane&,const Profile&);
    static occ::handle<Poly_Triangulation> mesh(const Solid&);
    static bool facePlane(const TopoDS_Face& face, Plane& out, Point* location = nullptr);
};
}
