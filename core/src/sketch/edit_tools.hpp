// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <string>

namespace rad3d::sketch_tools {
// Ordered geometry comparison, excluding display and construction metadata.
bool sameProfileGeometry(const Profile&,const Profile&);
struct Request {
    std::string action;
    std::vector<int> contours;
    int edge=0, count=2;
    UV point{};
    double value=0; // offset distance or angle in degrees
    bool total=false; // pattern extent instead of spacing
    int count2=1;
    UV second{};
    bool total2=false, linked=false;
    int patternId=0;
    std::vector<UV> path;
};
void syncPatterns(Sketch&,const Sketch* previous);
void unlink(Sketch&,int id);
void apply(Sketch&,const Request&);
}
