// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/sketch.hpp>
#include <rad3d/files.hpp>
#include <numbers>
#include <cmath>
#include <stdexcept>
#include <iostream>

void verifySketch() {
    using namespace rad3d;
    auto check=[](bool ok,const char* msg){
        if (!ok) throw std::runtime_error(msg);
        std::cout<<"PASS "<<msg<<std::endl;
    };
    auto eq=[](double a,double b){return std::abs(a-b)<1e-5;};
    auto rect=Profile::rectangle({0,0},{80,50});
    auto plate=Solid::form({},rect,Form::Extrude,6);
    check(eq(plate.metrics().volume_mm3,24000),"rectangle prism");
    check(eq(Solid::form(Plane::base(1),rect,Form::Extrude,-6).center().y,3),"XZ reverse");
    check(eq(Solid::form(Plane::base(2),rect,Form::Extrude,6).center().x,3),"YZ normal");
    const double pi=std::numbers::pi;
    Profile arc{{0,0},{{{10,0},UV{5,5}},{{0,0},{}}}};
    check(eq(Solid::form({},arc,Form::Extrude,2).metrics().volume_mm3,25*pi),"arc and chord");
    auto ring=Profile::rectangle({2,0},{4,10});
    check(eq(Solid::form({},ring,Form::RevolveV,360).metrics().volume_mm3,120*pi),"revolve");
    check(eq(Solid::form({},ring,Form::RevolveV,90).metrics().volume_mm3,30*pi),"quarter turn");
    Document d;
    int id=d.add(L"Plate",plate);
    d.cutProfile(id,Solid::form({},Profile::circle({40,25},5),Form::Extrude,7));
    files::save(d,"sketch-test.rad3d");
    check(eq(files::open("sketch-test.rad3d").get(id).solid.metrics().volume_mm3,24000-150*pi),"cut persistence");
    d.undo();
    check(eq(d.get(id).solid.metrics().volume_mm3,24000),"cut undo");
    auto reject=[&](Profile q,Form mode) {
        try { Solid::form({},q,mode,5); } catch(const std::exception&) {return true;}
        return false;
    };
    rect.chain.pop_back();
    check(reject(rect,Form::Extrude),"open");
    check(reject(Profile::rectangle({0,0},{0,4}),Form::Extrude),"degenerate");
    check(reject({{0,0},{{{4,4},{}},{{0,4},{}},{{4,0},{}},{{0,0},{}}}},Form::Extrude),"self intersection");
    check(reject(Profile::circle({0,0},5),Form::RevolveV),"axis crossing");
}
