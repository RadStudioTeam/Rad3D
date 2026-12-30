// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <cmath>
#include <numbers>
#include <iostream>
#include <stdexcept>

using namespace rad3d;
void verifyTools() {
    auto check=[](bool ok,const char* name) {
        if (!ok) throw std::runtime_error(name);
        std::cout<<"PASS "<<name<<std::endl;
    };
    auto eq=[](double a,double b){return std::abs(a-b)<1e-5;};
    Document d;
    int id=d.add(L"Block",Solid::box(20,16,12));
    auto body=[&]() ->const Solid& {return d.get(id).solid;};
    ToolParams p;
    p.vector={5,-7,2};
    d.apply(id,p);
    auto c=body().center();
    check(eq(c.x,15)&&eq(c.y,1)&&eq(c.z,8),"move");
    d.undo();
    p.kind=ToolKind::Copy;
    auto other=d.apply(id,p);
    check(eq(body().center().x,10)&&eq(d.get(other).solid.center().x,15),"copy");
    d.undo();
    p.kind=ToolKind::Rotate;
    p.vector={};
    p.value=std::numbers::pi/2;
    d.apply(id,p);
    check(eq(body().center().x,-8)&&eq(body().metrics().size_mm[0],16),"rotate");
    d.undo();
    {
        ToolParams tilt;
        tilt.kind=ToolKind::Rotate;
        tilt.value=std::numbers::pi/4;
        d.apply(id,tilt);
        int axis=0;
        for (int i=1;i<=body().edgeCount();++i) {
            const auto fp=body().edgeFingerprint(i);
            if (std::abs(fp.start.x-fp.end.x)>1 && std::abs(fp.start.y-fp.end.y)>1) {
                axis=i; break;
            }
        }
        check(axis>0,"oblique edge exists");
        const auto before=body().edgeFingerprint(axis);
        ToolParams turn;
        turn.kind=ToolKind::RotateEdge;
        turn.value=std::numbers::pi/2;
        turn.elements={axis};
        d.apply(id,turn);
        const auto after=body().edgeFingerprint(axis);
        check(eq(before.midpoint.x,after.midpoint.x) && eq(before.midpoint.y,after.midpoint.y)
              && eq(before.midpoint.z,after.midpoint.z) && !eq(body().center().z,6),
              "oblique rotation keeps axis fixed and moves center");
        d.undo();
        d.undo();
        const auto plate=Solid::mounting_plate();
        auto rejects=[&](int edge,double radians) {
            turn.elements={edge};
            turn.value=radians;
            try { (void)plate.evaluate(turn); } catch (const std::exception&) { return true; }
            return false;
        };
        int arc=0;
        for (int i=1;i<=plate.edgeCount();++i)
            if (!plate.edgeFingerprint(i).straight) { arc=i; break; }
        check(arc>0 && rejects(arc,1) && rejects(plate.edgeCount()+1,1) &&
              rejects(1,2*std::numbers::pi),"reject curved, stale and full-turn axes");
    }
    p.kind=ToolKind::Mirror;
    p.axis=0;
    p.vector.x=30;
    p.keep=true;
    other=d.apply(id,p);
    check(eq(d.get(other).solid.center().x,50)&&eq(body().center().x,10),"mirror");
    d.undo();
    p.kind=ToolKind::Linear;
    p.count=4;
    other=d.apply(id,p);
    check(d.bodies().size()==4&&eq(d.get(other).solid.center().x,100),"linear");
    d.undo();
    p.kind=ToolKind::Circular;
    p.axis=2;
    p.vector={};
    other=d.apply(id,p);
    check(d.bodies().size()==4&&eq(d.get(other).solid.center().x,8),"circular");
    files::save(d,"pattern.rad3d");
    check(eq(files::open("pattern.rad3d").get(other).solid.center().x,8),"pattern persistence");
    d.undo();
    check(d.bodies().size()==1,"single undo");
    p.elements={1};
    p.value=2;
    for (auto kind:{ToolKind::Fillet,ToolKind::Chamfer,ToolKind::Shell}) {
        p.kind=kind;
        d.apply(id,p);
        auto v=body().metrics().volume_mm3;
        std::cout<<v<<std::endl;
        if (kind==ToolKind::Shell) check(eq(v,3840-18*12*8),"shell");
        if (kind==ToolKind::Chamfer) check(eq(v,3840-2*12),"chamfer");
        if (kind==ToolKind::Fillet) check(eq(v,3840-(4-std::numbers::pi)*12),"fillet");
        d.undo();
    }
    p.value=1000;
    p.kind=ToolKind::Fillet;
    bool failed=false;
    try { d.apply(id,p); } catch (const std::exception&) { failed=true; }
    check(failed&&eq(body().metrics().volume_mm3,3840)&&d.canRedo(),"rollback");
}
