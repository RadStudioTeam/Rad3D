// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <gp_Elips.hxx>
#include <Precision.hxx>
#include <cmath>
#include <stdexcept>

namespace rad3d {
inline bool validEllipse(const Profile& p) {
    if (!p.ellipse || p.standalonePoint || p.radius!=0 || !p.chain.empty()) return false;
    const auto& e=*p.ellipse;
    return std::isfinite(e.x) && std::isfinite(e.y) && std::isfinite(e.angle) &&
           e.x>Precision::Confusion() && e.y>Precision::Confusion();
}

// OCCT requires the local X direction to correspond to the larger semiaxis.
inline gp_Elips ellipseGeometry(const gp_Ax2& plane,const Profile& p) {
    if (!validEllipse(p)) throw std::invalid_argument("Invalid ellipse");
    const auto& e=*p.ellipse;
    const gp_Vec x(plane.XDirection()), y(plane.YDirection());
    const auto center=plane.Location().Translated(x*p.start.u+y*p.start.v);
    const double c=std::cos(e.angle), s=std::sin(e.angle);
    const gp_Dir major(e.x>=e.y ? x*c+y*s : y*c-x*s);
    return gp_Elips(gp_Ax2(center,plane.Direction(),major),std::max(e.x,e.y),std::min(e.x,e.y));
}
}
