// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>

#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <vector>

using namespace rad3d;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout<<"PASS "<<what<<std::endl;
}
bool near(double a,double b,double tol=1e-5) { return std::abs(a-b)<=tol; }
Constraint edgeConstraint(ConstraintKind kind,int contour,int edge,double value=0) {
    Constraint c;
    c.kind=kind; c.a.contour=contour; c.edge=edge; c.value=value;
    return c;
}
Plane horizontalFace(const Solid& solid,bool top) {
    for (int i=1;i<=64;++i) {
        try {
            auto p=solid.facePlane(i);
            if (std::abs(p.normal.z-(top?1:-1))<1e-8 && (top?p.origin.z>5.9:p.origin.z<0.1))
                return p;
        } catch (const std::exception&) {}
    }
    throw std::runtime_error("Missing horizontal face");
}
}

void verifyS3() {
    constexpr double pi=std::numbers::pi;
    const double tol=1e-5;

    std::vector<Profile> holed{Profile::rectangle({0,0},{80,50}),Profile::circle({40,25},5),
                               Profile::circle({20,10},4)};
    auto holedAnalysis=regions::analyze(holed);
    check(holedAnalysis.ok() && holedAnalysis.regions.size()==1 &&
          holedAnalysis.regions[0].holes.size()==2,"multi-contour plate with two holes recognized");
    auto holedPlate=Solid::form({},holed,Form::Extrude,6);
    check(near(holedPlate.metrics().volume_mm3,6*(4000-41*pi)) &&
          holedPlate.metrics().solid_count==1,"multi-contour extrusion volume with two holes");
    check(near(holedPlate.metrics().size_mm[0],80) && near(holedPlate.metrics().size_mm[1],50) &&
          near(holedPlate.metrics().size_mm[2],6),"multi-contour extrusion bounds");

    std::vector<Profile> islands{Profile::rectangle({0,0},{20,20}),Profile::circle({10,10},3),
                                 Profile::rectangle({30,0},{50,20}),Profile::circle({40,10},3)};
    auto both=Solid::form({},islands,Form::Extrude,5);
    check(both.metrics().solid_count==2 && near(both.metrics().volume_mm3,2*5*(400-9*pi)),
          "two disjoint regions extrude as one multi-solid body");
    auto one=Solid::form({},islands,Form::Extrude,5,{1});
    check(one.metrics().solid_count==1 && near(one.metrics().volume_mm3,5*(400-9*pi)) &&
          near(one.center().x,40) && near(one.center().z,2.5),"region selection extrudes only the chosen island");
    auto reversed=Solid::form({},islands,Form::Extrude,-5,{1});
    check(near(reversed.center().z,-2.5) && near(reversed.metrics().volume_mm3,5*(400-9*pi)),
          "negative extrusion reverses direction");
    try {
        Solid::form({},islands,Form::RevolveV,90,{0,1});
        throw std::runtime_error("revolve accepted two regions");
    } catch (const std::invalid_argument&) {
        check(true,"revolve rejects multiple regions");
    }

    Document multi;
    int multiId=multi.formSketch({0,L"两岛",{},islands,{},true},both,L"两岛",0);
    check(multiId>0 && multi.bodies().size()==1 && multi.bodies()[0].solid.metrics().solid_count==2 &&
          multi.sketches().size()==1 && !multi.sketch(1).visible,"multi-region form commits one hidden sketch and one body");
    multi.undo();
    check(multi.bodies().empty() && multi.sketches().empty(),"multi-region form undo is atomic");
    multi.redo();
    check(multi.bodies().size()==1 && multi.sketches().size()==1,"multi-region form redo");
    files::save(multi,"s3-multi.rad3d");
    auto multiRead=files::open("s3-multi.rad3d");
    check(multiRead.bodies().size()==1 && multiRead.get(multiId).solid.metrics().solid_count==2 &&
          multiRead.sketch(1).profiles.size()==4,"multi-region project round trip");

    auto top=horizontalFace(holedPlate,true);
    check(near(top.origin.z,6) && near(top.normal.z,1),"top support plane detected");
    bool wrongDirection=false;
    try { Solid::formThrough(top,{Profile::circle({60,15},5)},1,holedPlate); }
    catch (const std::invalid_argument&) { wrongDirection=true; }
    check(wrongDirection,"through rejects a direction that does not meet the target");
    auto cutter=Solid::formThrough(top,{Profile::circle({60,15},5)},-1,holedPlate);
    auto expected=6*(4000-41*pi)-6*25*pi;
    check(cutter.metrics().size_mm[2]>6 &&
          near(cutter.metrics().volume_mm3,25*pi*cutter.metrics().size_mm[2]),
          "through cutter spans the full target depth with a tolerance margin");
    Document cutDoc;
    int plateId=cutDoc.add(L"带孔板",holedPlate);
    Sketch hole{0,L"贯穿孔",top,{Profile::circle({60,15},5)},{},true};
    int cutId=cutDoc.formSketch(hole,cutter,L"贯穿切除",plateId);
    check(cutId==plateId && near(cutDoc.get(plateId).solid.metrics().volume_mm3,expected) &&
          cutDoc.sketches().size()==1 && !cutDoc.sketch(1).visible,"through cut removes full depth and keeps source hidden");
    cutDoc.undo();
    check(near(cutDoc.get(plateId).solid.metrics().volume_mm3,6*(4000-41*pi)) && cutDoc.sketches().empty(),
          "through cut undo restores body and sketch");
    cutDoc.redo();
    check(near(cutDoc.get(plateId).solid.metrics().volume_mm3,expected),"through cut redo");

    auto bottom=horizontalFace(holedPlate,false);
    bool bottomReversed=false;
    try {
        // facePlane keeps +X to the right; for a downward-facing bottom plane
        // local V maps to world -Y, so v=-15 addresses world Y=15.
        auto bottomCutter=Solid::formThrough(bottom,{Profile::circle({60,-15},5)},-1,holedPlate);
        auto cut=holedPlate.combine(BooleanOp::Cut,bottomCutter);
        bottomReversed=near(cut.metrics().volume_mm3,expected);
    } catch (const std::exception&) {}
    check(bottomReversed,"reverse through cut from the bottom face");
    Plane mid{{0,0,3},{0,0,1},{1,0,0}};
    auto straddleCutter=Solid::formThrough(mid,{Profile::circle({60,15},5)},-1,holedPlate);
    auto straddle=holedPlate.combine(BooleanOp::Cut,straddleCutter);
    check(near(straddle.metrics().volume_mm3,expected),"through cut from a plane inside the target spans both sides");

    Document missDoc;
    int missId=missDoc.add(L"带孔板",holedPlate);
    Sketch miss{0,L"未相交孔",top,{Profile::circle({200,200},5)},{},true};
    auto missCutter=Solid::formThrough(top,miss.profiles,-1,missDoc.get(missId).solid);
    bool rejected=false;
    try { missDoc.formSketch(miss,missCutter,L"未相交",missId); }
    catch (const std::exception&) { rejected=true; }
    check(rejected && near(missDoc.get(missId).solid.metrics().volume_mm3,6*(4000-41*pi)) &&
          missDoc.sketches().empty() && missDoc.canUndo() && !missDoc.canRedo(),
          "through cut with no intersection rolls back completely");

    Document mergeDoc;
    int baseId=mergeDoc.add(L"基座",Solid::form({},Profile::rectangle({0,0},{20,20}),Form::Extrude,10));
    Sketch extension{0,L"侧向拉伸",{}, {Profile::rectangle({10,-5},{30,5})},{},true};
    auto extensionSolid=Solid::form({},extension.profiles,Form::Extrude,10);
    int mergedId=mergeDoc.mergeSketch(extension,extensionSolid,baseId);
    check(mergedId==baseId && near(mergeDoc.get(baseId).solid.metrics().volume_mm3,5500) &&
          mergeDoc.bodies().size()==1 && mergeDoc.sketches().size()==1 && !mergeDoc.sketch(1).visible,
          "extrude merge fuses with the target in one transaction");
    mergeDoc.undo();
    check(near(mergeDoc.get(baseId).solid.metrics().volume_mm3,4000) && mergeDoc.sketches().empty(),
          "extrude merge undo restores the target and removes the source sketch");
    mergeDoc.redo();
    check(near(mergeDoc.get(baseId).solid.metrics().volume_mm3,5500),"extrude merge redo");
    Sketch buried{0,L"内部拉伸",{}, {Profile::rectangle({5,5},{15,15})},{},true};
    auto buriedSolid=Solid::form({},buried.profiles,Form::Extrude,3);
    bool mergeRejected=false;
    try { mergeDoc.mergeSketch(buried,buriedSolid,baseId); }
    catch (const std::exception&) { mergeRejected=true; }
    check(mergeRejected && near(mergeDoc.get(baseId).solid.metrics().volume_mm3,5500) &&
          mergeDoc.sketches().size()==1,"merge that adds no material is rejected without side effects");

    Sketch constrained{0,L"约束矩形",{},{Profile::rectangle({0,0},{80,50}),Profile::circle({40,25},5)},{},true};
    check(constraints::add(constrained,edgeConstraint(ConstraintKind::Horizontal,0,0)).ok() &&
          constraints::add(constrained,edgeConstraint(ConstraintKind::Horizontal,0,2)).ok() &&
          constraints::add(constrained,edgeConstraint(ConstraintKind::Vertical,0,1)).ok() &&
          constraints::add(constrained,edgeConstraint(ConstraintKind::Vertical,0,3)).ok(),
          "add horizontal and vertical constraints");
    check(constraints::add(constrained,edgeConstraint(ConstraintKind::Length,0,0,80)).ok() &&
          constraints::add(constrained,edgeConstraint(ConstraintKind::Length,0,1,50)).ok() &&
          constrained.constraints.size()==6 && constraints::check(constrained).ok(),
          "add fixed lengths and verify the constrained sketch");
    auto duplicate=constraints::add(constrained,edgeConstraint(ConstraintKind::Horizontal,0,0));
    check(duplicate.code==constraints::Code::Duplicate && constrained.constraints.size()==6,
          "duplicate constraint rejected without changing the sketch");
    auto conflict=constraints::add(constrained,edgeConstraint(ConstraintKind::Length,0,0,100));
    check(conflict.code==constraints::Code::Conflict && constrained.constraints.size()==6 &&
          constraints::check(constrained).ok(),"conflicting length rejected and previous solution retained");
    Document constrainedDoc;
    int sketchId=constrainedDoc.putSketch(constrained);
    files::save(constrainedDoc,"s3-constrained.rad3d");
    auto reopened=files::open("s3-constrained.rad3d");
    check(reopened.sketch(sketchId).constraints.size()==6 && reopened.sketch(sketchId).profiles.size()==2 &&
          constraints::check(reopened.sketch(sketchId)).ok(),"constraints and multi-contour sketch round trip in v3");
    check(regions::analyze(reopened.sketch(sketchId).profiles).regions.size()==1 &&
          regions::analyze(reopened.sketch(sketchId).profiles).regions[0].holes.size()==1,
          "saved constrained sketch still has its inner hole");
    Sketch edited=reopened.sketch(sketchId);
    auto resized=constraints::editDimension(edited,0,0,100);
    check(resized.ok() && constraints::check(edited).ok() && edited.profiles[0].rectangleShape() &&
          near(edited.profiles[0].dimension(0),100) && near(edited.profiles[0].dimension(1),50),
          "constraint solver resizes the saved rectangle and keeps it rectangular");
    auto moveRes=constraints::editPoint(edited,0,1,{100,60});
    check(moveRes.ok() && constraints::check(edited).ok() &&
          near(edited.profiles[0].chain[0].end.v,60) && near(edited.profiles[0].chain[1].end.u,100) &&
          near(edited.profiles[0].dimension(0),100) && near(edited.profiles[0].dimension(1),50) &&
          edited.profiles[0].rectangleShape(),"dragging a constrained corner preserves H/V/length constraints");

    Document resultDoc=reopened;
    resultDoc.putSketch(edited);
    files::save(resultDoc,"s3-edited.rad3d");
    auto final=files::open("s3-edited.rad3d");
    check(constraints::check(final.sketch(sketchId)).ok() &&
          near(final.sketch(sketchId).profiles[0].dimension(0),100),
          "edited constrained sketch persists and reopens");
    std::cout<<"regions="<<holedAnalysis.regions.size()<<" through_volume="<<expected
             <<" merge_volume="<<mergeDoc.get(baseId).solid.metrics().volume_mm3<<std::endl;
}
