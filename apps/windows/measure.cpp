// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <iomanip>
#include <numbers>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace rad3d;
enum MeasureControl {
    MeasureHeading=700, MeasureKind, MeasureHint, MeasureResult, MeasurePrecisionLabel,
    MeasurePrecision, MeasureDetails, MeasureClear, MeasureBack, MeasureFeedback, MeasureEnd
};
std::wstring controlText(HWND control) {
    wchar_t buffer[1024]{};
    GetWindowTextW(control,buffer,1024);
    return buffer;
}
std::wstring fixedValue(double value,int precision) {
    std::wostringstream out;
    out.setf(std::ios::fixed);
    out<<std::setprecision(precision)<<value;
    return out.str();
}
std::wstring pointText(Point p,int precision) {
    return L"("+fixedValue(p.x,precision)+L", "+fixedValue(p.y,precision)+L", "+fixedValue(p.z,precision)+L")";
}
double distance(Point a,Point b) {
    return std::hypot(a.x-b.x,std::hypot(a.y-b.y,a.z-b.z));
}
}

void Panel::initMeasure() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create measurement controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
        return c;
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=22,DWORD flags=SS_NOPREFIX) {
        return make(id,L"STATIC",s,14,y,264,h,flags);
    };
    auto button=[&](int id,LPCWSTR s,int x,int y,int w) {
        make(id,L"BUTTON",s,x,y,w,30,WS_TABSTOP);
    };
    label(MeasureHeading,ui::tr(L"测量  ·  单位 mm"),4,22);
    auto kind=make(MeasureKind,L"COMBOBOX",L"",14,28,264,140,CBS_DROPDOWNLIST|WS_TABSTOP);
    for (auto s:{L"两点距离（顶点 → 顶点）",L"平行面距离（平面 → 平面）"})
        SendMessageW(kind,CB_ADDSTRING,0,LPARAM(ui::tr(s)));
    SendMessageW(kind,CB_SETCURSEL,0,0);
    label(MeasureHint,L"",60,44,SS_NOPREFIX|SS_LEFT);
    label(MeasureResult,ui::tr(L"距离  —"),112,52,SS_NOPREFIX|SS_LEFT);
    // The English label is wider than 264 px; it starts 6 px further left and
    // uses the spare width up to the panel's right padding.
    make(MeasurePrecisionLabel,L"STATIC",ui::tr(L"显示精度（仅影响显示，不改变几何）"),8,174,272,20,SS_NOPREFIX);
    auto precision=make(MeasurePrecision,L"COMBOBOX",L"",14,196,264,120,CBS_DROPDOWNLIST|WS_TABSTOP);
    for (auto s:{L"2 位小数",L"3 位小数",L"4 位小数"})
        SendMessageW(precision,CB_ADDSTRING,0,LPARAM(ui::tr(s)));
    SendMessageW(precision,CB_SETCURSEL,1,0);
    // The English details text (type line plus two faces with origin and
    // normal) wraps to more lines than the Chinese one, so give it more room
    // and move the buttons and feedback below it. Chinese keeps the original
    // layout.
    const bool english=rad3d::i18n::language()==rad3d::i18n::Language::English;
    label(MeasureDetails,L"",228,english?208:142,SS_NOPREFIX|SS_LEFT);
    button(MeasureClear,ui::tr(L"清除选择"),14,english?440:380,128);
    button(MeasureBack,ui::tr(L"返回  Esc"),150,english?440:380,128);
    label(MeasureFeedback,L"",english?482:420,110,SS_NOPREFIX|SS_LEFT);
    for (int i=MeasureHeading;i<MeasureEnd;++i) ShowWindow(item(i),SW_HIDE);
}

void Panel::beginMeasure() {
    if (drawing || editing || projectMode || measuring) return;
    measuring=true;
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=MeasureHeading;i<MeasureEnd;++i) ShowWindow(item(i),SW_SHOW);
    SendMessageW(item(MeasureKind),CB_SETCURSEL,0,0);
    SendMessageW(item(MeasurePrecision),CB_SETCURSEL,1,0);
    measureKind=0;
    measurePrecision=3;
    measureSavedEdges=vp->edges;
    vp->mode(false);
    vp->clear();
    resetMeasure();
    SetWindowTextW(item(MeasureFeedback),ui::tr(L"在视口中点击：先选第 1 个顶点，再选第 2 个顶点。右键旋转、滚轮缩放。"));
    InvalidateRect(parent,nullptr,false);
}

void Panel::endMeasure() {
    if (!measuring) return;
    vp->clearMeasureOverlay();
    vp->clear();
    for (int i=MeasureHeading;i<MeasureEnd;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    measuring=false;
    measurePoints.clear();
    measureFaces.clear();
    measureHasValue=false;
    measureValue=0;
    vp->mode(measureSavedEdges);
    refresh(false);
    SetFocus(parent);
}

void Panel::resetMeasure() {
    measurePoints.clear();
    measureFaces.clear();
    measureHasValue=false;
    measureValue=0;
    vp->clearMeasureOverlay();
    updateMeasureDisplay();
}

void Panel::updateMeasureDisplay() {
    std::wostringstream details;
    std::wstring result=measureHasValue ? ui::fmt(L"距离  {} mm",fixedValue(measureValue,measurePrecision))
                                        : std::wstring(ui::tr(L"距离  —"));
    SetWindowTextW(item(MeasureResult),result.c_str());
    if (measureKind==0) {
        SetWindowTextW(item(MeasureHint),ui::tr(L"依次点击两个可见实体的顶点；第二次点击后计算空间两点距离。"));
        details<<ui::tr(L"测量类型：两点距离（mm）\n");
        const wchar_t* names[]={ui::tr(L"点 A"),ui::tr(L"点 B")};
        for (size_t i=0;i<measurePoints.size();++i)
            details<<names[i]<<ui::tr(L"： ")<<pointText(measurePoints[i],measurePrecision)<<L"\n";
        if (measurePoints.empty()) details<<ui::tr(L"尚未选择顶点。\n");
        else if (measurePoints.size()==1) details<<ui::tr(L"请选择第 2 个顶点。\n");
    } else {
        SetWindowTextW(item(MeasureHint),ui::tr(L"依次点击两个平面，计算两平行平面的垂直距离；不平行时保留第 1 个平面并提示重选。"));
        details<<ui::tr(L"测量类型：平行面距离（mm）\n");
        const wchar_t* names[]={ui::tr(L"面 A"),ui::tr(L"面 B")};
        for (size_t i=0;i<measureFaces.size();++i) {
            const auto& face=measureFaces[i];
            std::wstring bodyName;
            try { bodyName=doc.get(face.bodyId).name; } catch (const std::exception&) { bodyName=L"?"; }
            details<<ui::fmt(L"{}：实体 #{}「{}」 面 {}\n",names[i],face.bodyId,bodyName,face.face);
            details<<ui::fmt(L"  原点 {}\n",pointText(face.origin,measurePrecision));
            details<<ui::fmt(L"  法向 {}\n",pointText(face.normal,measurePrecision));
        }
        if (measureFaces.empty()) details<<ui::tr(L"尚未选择平面。\n");
        else if (measureFaces.size()==1) details<<ui::tr(L"请选择第 2 个平面。\n");
    }
    SetWindowTextW(item(MeasureDetails),details.str().c_str());
}

void Panel::measureCommand(int id,int code) try {
    if (!measuring) return;
    if (id==MeasureKind && code==CBN_SELCHANGE) {
        measureKind=int(SendMessageW(item(MeasureKind),CB_GETCURSEL,0,0));
        if (measureKind<0 || measureKind>1) measureKind=0;
        resetMeasure();
        SetWindowTextW(item(MeasureFeedback),measureKind==0?
            ui::tr(L"在视口中点击：先选第 1 个顶点，再选第 2 个顶点。") :
            ui::tr(L"在视口中点击：先选第 1 个平面，再选第 2 个平面。右键旋转可看到背面。"));
        return;
    }
    if (id==MeasurePrecision && code==CBN_SELCHANGE) {
        int row=int(SendMessageW(item(MeasurePrecision),CB_GETCURSEL,0,0));
        measurePrecision=std::clamp(row+2,2,4);
        updateMeasureDisplay();
        SetWindowTextW(item(MeasureFeedback),ui::tr(L"显示精度已更新；测量值与几何均未改变。"));
        return;
    }
    if (code!=BN_CLICKED) return;
    if (id==MeasureClear) {
        resetMeasure();
        SetWindowTextW(item(MeasureFeedback),measureKind==0?ui::tr(L"已清除。请选择第 1 个顶点。"):ui::tr(L"已清除。请选择第 1 个平面。"));
        return;
    }
    if (id==MeasureBack) { endMeasure(); return; }
} catch (const std::exception&) {
    SetWindowTextW(item(MeasureFeedback),ui::tr(L"测量失败：请重试或返回工作区。"));
}

void Panel::measureClick(int x,int y) {
    if (!measuring) return;
    if (measureKind==0) {
        Point p;
        int bodyId=0,vertex=0;
        if (!vp->nearestVertex(x,y,p,bodyId,vertex)) {
            SetWindowTextW(item(MeasureFeedback),ui::tr(L"未选中顶点。请在可见精确实体的顶点附近点击；可滚动缩放后再选。"));
            return;
        }
        if (measurePoints.size()>=2) measurePoints.clear();
        measurePoints.push_back(p);
        vp->measureOverlay(measurePoints,false);
        if (measurePoints.size()==1) {
            measureHasValue=false;
            measureValue=0;
            SetWindowTextW(item(MeasureFeedback),ui::fmt(L"已选点 A：实体 #{}，顶点 {}。请选择点 B。",bodyId,vertex).c_str());
        } else {
            measureValue=distance(measurePoints[0],measurePoints[1]);
            measureHasValue=true;
            SetWindowTextW(item(MeasureFeedback),ui::tr(L"两点距离已计算。可切换显示精度或清除后重选。"));
        }
        updateMeasureDisplay();
        InvalidateRect(parent,nullptr,false);
        return;
    }
    if (measureFaces.size()>=2) measureFaces.clear();
    vp->pick(x,y);
    if (!vp->pickedId || vp->selected!=TopAbs_FACE || vp->element<=0) {
        SetWindowTextW(item(MeasureFeedback),ui::tr(L"未选中平面。请点击可见精确实体的平面（曲面不能用于平行面距离）。"));
        return;
    }
    try {
        auto pickedPlane=doc.get(vp->pickedId).solid.facePlane(vp->element);
        measureFaces.push_back({vp->pickedId,vp->element,pickedPlane.origin,pickedPlane.normal});
    } catch (const std::exception&) {
        SetWindowTextW(item(MeasureFeedback),ui::tr(L"所选不是平面。请选择平面后重试。"));
        return;
    }
    std::vector<Point> marks;
    for (const auto& face:measureFaces) marks.push_back(face.origin);
    vp->measureOverlay(marks,marks.size()>=2);
    if (measureFaces.size()==1) {
        measureHasValue=false;
        measureValue=0;
        SetWindowTextW(item(MeasureFeedback),ui::fmt(L"已选面 A：实体 #{}，面 {}。请选择面 B。",vp->pickedId,vp->element).c_str());
    } else {
        const auto& a=measureFaces[0];
        const auto& b=measureFaces[1];
        double dot=a.normal.x*b.normal.x+a.normal.y*b.normal.y+a.normal.z*b.normal.z;
        if (std::abs(dot)<1.0-1e-6) {
            measureFaces.pop_back();
            vp->measureOverlay({measureFaces[0].origin},false);
            measureHasValue=false;
            measureValue=0;
            SetWindowTextW(item(MeasureFeedback),ui::tr(L"所选两个平面不平行；已保留面 A，请重新选择平行于它的面 B（可右键旋转视图）。"));
        } else {
            double dx=b.origin.x-a.origin.x,dy=b.origin.y-a.origin.y,dz=b.origin.z-a.origin.z;
            measureValue=std::abs(dx*a.normal.x+dy*a.normal.y+dz*a.normal.z);
            measureHasValue=true;
            SetWindowTextW(item(MeasureFeedback),ui::tr(L"两平面平行，已计算垂直距离。可切换显示精度或清除后重选。"));
        }
    }
    updateMeasureDisplay();
    InvalidateRect(parent,nullptr,false);
}

void Panel::verifyS5(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto closeTo=[](double a,double b,double tol=1e-4){return std::abs(a-b)<=tol;};
    auto press=[&](int control){SendMessageW(item(control),BM_CLICK,0,0);};
    auto choose=[&](int control,int row) {
        SendMessageW(item(control),CB_SETCURSEL,row,0);
        measureCommand(control,CBN_SELCHANGE);
    };
    load({},{});
    int b1=doc.add(L"底座",Solid::box(20,10,5));
    int b2=doc.add(L"凸台",Solid::box(4,4,4,{8,3,5}));
    int s1=doc.putSketch({0,L"辅助草图",Plane::base(1),{Profile::rectangle({0,0},{10,5})},{},true});
    active=b1;
    status(true);
    refresh(true);
    check(doc.bodies().size()==2 && doc.sketches().size()==1,"S5 measurement scene created");

    // Isolate body, restore, then isolate a sketch and restore.
    auto before=doc.revision();
    isolateCurrent();
    check(isolated && doc.get(b1).visible && !doc.get(b2).visible && !doc.sketch(s1).visible &&
          doc.revision()==before+1,"S5 isolate body hides other bodies and sketches in one step");
    isolateCurrent();
    check(!isolated && doc.get(b1).visible && doc.get(b2).visible && doc.sketch(s1).visible,
          "S5 second isolate click restores previous visibilities");
    chooseSketch(s1);
    isolateCurrent();
    check(isolated && !doc.get(b1).visible && !doc.get(b2).visible && doc.sketch(s1).visible,
          "S5 isolate sketch shows only that sketch");
    isolateCurrent();
    check(!isolated && doc.get(b1).visible && doc.get(b2).visible && doc.sketch(s1).visible,
          "S5 restoring sketch isolation brings all objects back");
    active=b1;
    vp->mode(false);
    vp->home();
    refresh(false);

    // Measurement mode via D key; two-point distance between two box vertices.
    SendMessageW(parent,WM_KEYDOWN,'D',0);
    check(measuring && measureKind==0,"S5 measurement mode opens with D key");
    auto clickWorld=[&](double x,double y,double z) {
        int u,t; vp->view->Convert(x,y,z,u,t);
        measureClick(u,t);
    };
    vp->home();
    clickWorld(0,0,0);
    check(measurePoints.size()==1 && !measureHasValue,"S5 first vertex selected for two-point distance");
    clickWorld(20,0,0);
    check(measurePoints.size()==2 && measureHasValue && closeTo(measureValue,20.0) &&
          controlText(item(MeasureResult)).find(L"20.000 mm")!=std::wstring::npos,
          "S5 two-point distance computes exact 20 mm with default three decimals");
    auto measured=measureValue;
    choose(MeasurePrecision,0);
    check(measurePrecision==2 && controlText(item(MeasureResult)).find(L"20.00 mm")!=std::wstring::npos &&
          closeTo(measureValue,measured),"S5 two decimals only change display, not measured geometry");
    choose(MeasurePrecision,2);
    check(measurePrecision==4 && controlText(item(MeasureResult)).find(L"20.0000 mm")!=std::wstring::npos,
          "S5 four decimals display is available");
    auto details=controlText(item(MeasureDetails));
    check(details.find(L"点 A")!=std::wstring::npos && details.find(L"点 B")!=std::wstring::npos &&
          details.find(L"mm")!=std::wstring::npos,"S5 two-point detail names both points and units");
    press(MeasureClear);
    check(measurePoints.empty() && !measureHasValue && controlText(item(MeasureResult)).find(L"—")!=std::wstring::npos,
          "S5 clear resets measurement selection");

    // Parallel faces: top faces of the two boxes are 4 mm apart.
    choose(MeasureKind,1);
    check(measureKind==1 && measureFaces.empty() && !measureHasValue,"S5 parallel-face measurement mode selected");
    vp->home();
    clickWorld(3,2,5);
    check(measureFaces.size()==1 && !measureHasValue,"S5 first planar face selected");
    clickWorld(10,5,9);
    check(measureFaces.size()==2 && measureHasValue && closeTo(measureValue,4.0) &&
          controlText(item(MeasureResult)).find(L"4.0000 mm")!=std::wstring::npos,
          "S5 parallel face distance computes 4 mm");
    details=controlText(item(MeasureDetails));
    check(details.find(L"面 A")!=std::wstring::npos && details.find(L"面 B")!=std::wstring::npos &&
          details.find(L"法向")!=std::wstring::npos,"S5 parallel-face detail names faces and normals");
    choose(MeasurePrecision,1);
    check(controlText(item(MeasureResult)).find(L"4.000 mm")!=std::wstring::npos &&
          measurePrecision==3,"S5 parallel distance honors display precision");
    press(MeasureClear);
    vp->home();
    clickWorld(3,2,5);
    int u=0,t=0;
    vp->view->Convert(10,0,2.5,u,t);
    measureClick(u,t);
    check(measureFaces.size()==1 && !measureHasValue &&
          controlText(item(MeasureFeedback)).find(L"不平行")!=std::wstring::npos,
          "S5 non-parallel face selection is rejected and keeps the first face");
    SendMessageW(parent,WM_KEYDOWN,VK_ESCAPE,0);
    check(!measuring,"S5 Esc closes measurement mode");
    load({},{});
    auto cylinder=doc.add(L"圆柱",Solid::cylinder(5,10));
    active=cylinder;
    refresh(true);
    vp->mode(true);
    vp->home(true);
    int cu=0,ct=0;
    vp->view->Convert(5,0,10,cu,ct);
    vp->pick(cu,ct);
    check(vp->selected==TopAbs_EDGE && closeTo(vp->measure,10.0) &&
          vp->status().find(L"圆直径")!=std::wstring::npos,
          "S5 closed circular edge reports its diameter instead of circumference");

    // An in-flight preview defers autosave until the worker no longer reads the
    // shared shapes; after cancel the pending autosave completes normally.
    auto oldRecovery=recovery.root();
    std::error_code ec;
    std::filesystem::remove_all(L"s5-ui",ec);
    recovery=recovery::Store(L"s5-ui/recovery");
    vp->clear();
    vp->mode(false);
    refresh(true);
    previewTestDelayMs=250;
    beginTool();
    status(true);
    autosaveArmed=true;
    autosaveDue=0;
    autosaveTick();
    check(recovery.list().empty(),"S5 autosave defers while a preview reads document shapes");
    finishTool(false);
    settlePreviewForTest();
    autosaveDue=0;
    autosaveTick();
    check(recovery.list().size()==1 && recovery.list()[0].valid && saveState==SaveState::AutoSaved,
          "S5 deferred autosave completes after the preview worker is cancelled");
    previewTestDelayMs=0;
    load({},{});
    std::filesystem::remove_all(L"s5-ui",ec);
    recovery=recovery::Store(oldRecovery);
    std::cout<<"S5 measurement_two_point=20.0 parallel_faces=4.0 isolate_restore=ok"<<std::endl;
}
