// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <iostream>
#include <stdexcept>

using namespace rad3d;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout<<"PASS "<<what<<std::endl;
}
bool visible(const Document& doc,int bodyId) { return doc.get(bodyId).visible; }
}

void verifyS5() {
    Document steps;
    steps.setHistoryBudget(3,1ull<<30);
    for (int i=0;i<10;++i)
        steps.add(L"体"+std::to_wstring(i),Solid::box(10,10,10,{double(i)*11,0,0}));
    check(steps.bodies().size()==10 && steps.historySteps()==3 && steps.historyStepLimit()==3 &&
          steps.historyBytes()>0,"S5 history step budget trims oldest snapshots");
    check(steps.canUndo() && steps.canRedo()==false,"S5 trimmed history still permits undo");
    for (int i=0;i<3;++i) steps.undo();
    check(steps.bodies().size()==7 && !steps.canUndo() && steps.canRedo() &&
          steps.historySteps()==3,"S5 undo walks the retained snapshots");
    for (int i=0;i<3;++i) steps.redo();
    check(steps.bodies().size()==10 && steps.canUndo() && !steps.canRedo(),
          "S5 redo restores the retained snapshots");
    steps.add(L"新分支",Solid::box(2,2,2,{200,0,0}));
    check(!steps.canRedo() && steps.bodies().size()==11 && steps.historySteps()<=3,
          "S5 new commit clears redo branch within the budget");
    bool badSteps=false,badBytes=false;
    try { steps.setHistoryBudget(0,1024); } catch (const std::invalid_argument&) { badSteps=true; }
    try { steps.setHistoryBudget(3,0); } catch (const std::invalid_argument&) { badBytes=true; }
    check(badSteps && badBytes,"S5 invalid history budgets are rejected");

    Document memory;
    memory.setHistoryBudget(50,1ull<<30);
    memory.add(L"基体",Solid::box(20,20,20));
    auto one=memory.historyBytes();
    check(one>0,"S5 history payload estimate is positive");
    const std::size_t budget=300000;
    memory.setHistoryBudget(50,budget);
    for (int i=1;i<9;++i) memory.add(L"附加体",Solid::box(20,20,20,{double(i)*30,0,0}));
    check(memory.historySteps()<9 && memory.historySteps()<=2 && memory.historyBytes()<=budget,
          "S5 byte budget trims history below the step limit");
    auto bytesBefore=memory.historyBytes();
    memory.undo();
    memory.redo();
    check(memory.historyBytes()<=budget && memory.historySteps()<=2 && bytesBefore>0,
          "S5 undo and redo stay inside the byte budget");

    Document iso;
    int b1=iso.add(L"底座",Solid::box(10,10,10));
    int b2=iso.add(L"凸台",Solid::box(4,4,4,{0,0,10}));
    int b3=iso.add(L"参考",Solid::sphere(2,{30,0,0}));
    int s1=iso.putSketch({0,L"草图A",Plane::base(1),{Profile::circle({0,0},2)},{},true});
    int s2=iso.putSketch({0,L"草图B",{}, {}, {},true});
    check(visible(iso,b1) && visible(iso,b2) && visible(iso,b3) &&
          iso.sketch(s1).visible && iso.sketch(s2).visible,"S5 objects start visible");
    auto beforeIsolate=iso.revision();
    iso.setVisibilities({b2},{s2});
    check(!visible(iso,b1) && visible(iso,b2) && !visible(iso,b3) &&
          !iso.sketch(s1).visible && iso.sketch(s2).visible &&
          iso.revision()==beforeIsolate+1,"S5 isolate changes body/sketch visibility in one commit");
    auto afterIsolate=iso.revision();
    iso.setVisibilities({b2},{s2});
    check(iso.revision()==afterIsolate,"S5 isolating the same selection is a no-op");
    iso.undo();
    check(visible(iso,b1) && visible(iso,b2) && visible(iso,b3) &&
          iso.sketch(s1).visible && iso.sketch(s2).visible &&
          iso.revision()==afterIsolate+1,"S5 isolate undo restores all previous visibilities");
    iso.redo();
    check(!visible(iso,b1) && visible(iso,b2) && !visible(iso,b3) &&
          !iso.sketch(s1).visible && iso.sketch(s2).visible,"S5 isolate redo reapplies visibility");
    bool badBody=false,badSketch=false;
    auto beforeBad=iso.revision();
    try { iso.setVisibilities({999},{s2}); } catch (const std::invalid_argument&) { badBody=true; }
    try { iso.setVisibilities({b2},{999}); } catch (const std::invalid_argument&) { badSketch=true; }
    check(badBody && badSketch && iso.revision()==beforeBad,
          "S5 invalid isolate ids are rejected without changing visibility or revision");
    iso.setVisibilities({},{});
    check(!visible(iso,b1) && !visible(iso,b2) && !visible(iso,b3) &&
          !iso.sketch(s1).visible && !iso.sketch(s2).visible,"S5 empty visibility lists hide every object");
    iso.undo();
    check(!visible(iso,b1) && visible(iso,b2) && !visible(iso,b3),
          "S5 undo restores the isolated selection");
    std::cout<<"S5 history_steps="<<steps.historySteps()<<" history_bytes="<<steps.historyBytes()
             <<" memory_budget="<<budget<<" isolated_bodies=1"<<std::endl;
}
