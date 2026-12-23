#pragma once
#include <rad3d/sketch.hpp>
#include <string>

namespace rad3d::sketch_tools {
struct Request {
    std::string action;
    std::vector<int> contours;
    int edge=0, count=2;
    UV point{};
    double value=0; // offset distance or angle in degrees
    bool total=false; // pattern extent instead of spacing
};
void apply(Sketch&,const Request&);
}
