// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <rad3d/constraints.hpp>
#include <rad3d/regions.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <format>
#include <numbers>
#include <optional>
#include <ostream>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace rad3d;
enum Control {
    Heading=500, Support, Shape, Hint, Snap, Coordinates, U, V, Insert, CloseLoop,
    NewContour, Elements, Reset, RegionsLabel, Regions, Location, Action, ExtentLabel,
    Extent, Reverse, Preview, Return, Finish, Feedback, Apply, Cancel, End,
    ElementTitle, ContourList, ElementList, PointList, PointHint, EditU, EditV,
    MoveVertex, SizeLabel, Size, Resize, ConstraintLabel, CoincidentButton,
    HorizontalButton, VerticalButton, LengthButton, ParallelButton, PerpendicularButton,
    EqualLengthButton, ConcentricButton, TangentButton, AngleButton, RadiusButton,
    ConstraintValue, ConstraintHint, ConstraintList, RemoveConstraint,
    Erase, Back, ElementNote, ElementEnd
};
int index(HWND h) { return int(SendMessageW(h,CB_GETCURSEL,0,0)); }
double value(HWND h) {
    wchar_t s[64]{},*end{};
    GetWindowTextW(h,s,64);
    double d=std::wcstod(s,&end);
    if (s==end || *end || !std::isfinite(d) || std::abs(d)>100000)
        throw std::invalid_argument("Invalid number");
    return d;
}
double distance(UV a,UV b) { return std::hypot(a.u-b.u,a.v-b.v); }
bool profileHasGeometry(const Profile& p) { return p.radius>0 || p.ellipse.has_value() || !p.chain.empty(); }
std::wstring widen(const std::string& s) { return std::wstring(s.begin(),s.end()); }
std::wstring idList(const std::vector<int>& ids) {
    std::wstring result;
    for (int id:ids) {
        if (!result.empty()) result+=ui::tr(L"、");
        result+=L"#"+std::to_wstring(id);
    }
    return result.empty()?std::wstring(ui::tr(L"无")):result;
}
std::wstring constraintResult(const constraints::Result& r) {
    using Code=constraints::Code;
    if (r.code==Code::Duplicate)
        return ui::fmt(L"重复约束未添加（结果不变；已存在 {}）。",idList(r.involved));
    if (r.code==Code::Conflict)
        return ui::fmt(L"约束冲突，已拒绝本次操作（涉及 {}）；草图保持上一可行状态。",idList(r.involved));
    if (r.code==Code::InvalidReference || r.code==Code::InvalidGeometry)
        return ui::fmt(L"约束无法应用：{}。请检查所选对象类型与数值（直线段/圆/顶点）。",widen(r.message));
    return ui::tr(L"约束操作失败。");
}
std::wstring issueText(const regions::Issue& issue) {
    using Kind=regions::IssueKind;
    switch (issue.kind) {
    case Kind::Empty: return ui::tr(L"草图中没有封闭轮廓");
    case Kind::Open:
        return ui::fmt(L"轮廓 {} 未闭合（第 {} 段后存在开口）",issue.contour+1,issue.edge+1);
    case Kind::Degenerate:
        return ui::fmt(L"轮廓 {} 第 {} 段退化或长度为零",issue.contour+1,issue.edge+1);
    case Kind::SelfIntersection:
        return ui::fmt(L"轮廓 {} 自交或接触（第 {} 段与第 {} 段）",
                       issue.contour+1,issue.edge+1,issue.otherEdge+1);
    case Kind::Overlap:
        return ui::fmt(L"轮廓 {} 第 {} 段与轮廓 {} 第 {} 段相交、重叠或接触",
                       issue.contour+1,issue.edge+1,issue.otherContour+1,issue.otherEdge+1);
    case Kind::Invalid:
        return ui::fmt(L"草图几何无效：{}",widen(issue.message));
    default: return ui::tr(L"草图区域无效");
    }
}
std::wstring contourLabel(const Profile& p,int i) {
    if (p.radius>0) return ui::fmt(L"轮廓 {} · 圆",i+1);
    if (p.ellipse) return ui::fmt(L"轮廓 {} · 椭圆",i+1);
    if (p.closed()) return ui::fmt(L"轮廓 {} · 闭合链",i+1);
    if (p.chain.empty()) return ui::fmt(L"轮廓 {} · 仅起点",i+1);
    return ui::fmt(L"轮廓 {} · 开放链",i+1);
}
std::wstring constraintLabel(const Sketch& s,const Constraint& c) {
    auto isCircle=[&](int contour) {
        return contour>=0 && contour<int(s.profiles.size()) && s.profiles[size_t(contour)].radius>0;
    };
    if (c.kind==ConstraintKind::Coincident)
        return ui::fmt(L"#{} 重合 · 轮廓{} 顶点{} ↔ 轮廓{} 顶点{}",c.id,
            c.a.contour+1,c.a.vertex+1,c.b.contour+1,c.b.vertex+1);
    using K=ConstraintKind;
    switch (c.kind) {
    case K::Horizontal: case K::Vertical:
        return ui::fmt(L"#{} {} · 轮廓{} 线{}",c.id,ui::tr(constraints::kindName(c.kind)),c.a.contour+1,c.edge+1);
    case K::Length:
        return ui::fmt(L"#{} 固定长度 {:.4g} mm · 轮廓{} 线{}",c.id,c.value,c.a.contour+1,c.edge+1);
    case K::Parallel: case K::Perpendicular: case K::EqualLength:
        return ui::fmt(L"#{} {} · 轮廓{} 线{} ↔ 轮廓{} 线{}",c.id,ui::tr(constraints::kindName(c.kind)),
            c.a.contour+1,c.edge+1,c.b.contour+1,c.edgeB+1);
    case K::Angle:
        return ui::fmt(L"#{} 角度 {:.4g}° · 轮廓{} 线{} ↔ 轮廓{} 线{}",c.id,c.value,
            c.a.contour+1,c.edge+1,c.b.contour+1,c.edgeB+1);
    case K::Radius:
        return ui::fmt(L"#{} 半径 {:.4g} mm · 轮廓{} 圆",c.id,c.value,c.a.contour+1);
    case K::Concentric:
        return ui::fmt(L"#{} 同心 · 轮廓{} 圆 ↔ 轮廓{} 圆",c.id,c.a.contour+1,c.b.contour+1);
    case K::Tangent:
        return isCircle(c.a.contour)&&isCircle(c.b.contour)
            ? ui::fmt(L"#{} 相切 · 轮廓{} 圆 ↔ 轮廓{} 圆",c.id,c.a.contour+1,c.b.contour+1)
            : ui::fmt(L"#{} 相切 · 轮廓{} 线{} ↔ 轮廓{} 圆",c.id,c.a.contour+1,c.edge+1,c.b.contour+1);
    case K::Midpoint:
        return ui::fmt(L"#{} 中点 · 轮廓{} 线{} ↔ 轮廓{} 顶点{}",c.id,
            c.a.contour+1,c.edge+1,c.b.contour+1,c.b.vertex+1);
    case K::Symmetry:
        return ui::fmt(L"#{} {} · 轮廓{} 线{} ↔ 轮廓{} 线{}",c.id,ui::tr(constraints::kindName(c.kind)),
            c.a.contour+1,c.edge+1,c.b.contour+1,c.edgeB+1);
    default: return ui::fmt(L"#{} 约束",c.id);
    }
}
}

void Panel::initSketch() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create sketch controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=22) { make(id,L"STATIC",s,14,y,264,h,SS_NOPREFIX); };
    auto button=[&](int id,LPCWSTR s,int x,int y,int w=128,int h=28) {
        make(id,L"BUTTON",s,x,y,w,h,WS_TABSTOP);
    };
    auto edit=[&](int id,LPCWSTR s,int x,int y,int w=128) {
        make(id,L"EDIT",s,x,y,w,24,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
        SendMessageW(item(id),EM_SETLIMITTEXT,30,0);
    };
    auto combo=[&](int id,int y,std::initializer_list<LPCWSTR> labels) {
        make(id,L"COMBOBOX",L"",14,y,264,184,CBS_DROPDOWNLIST|WS_TABSTOP);
        for (auto s:labels) SendMessageW(item(id),CB_ADDSTRING,0,LPARAM(s));
    };

    label(Heading,ui::tr(L"草图   /   多轮廓 · 约束 · 贯穿"),4);
    combo(Support,26,{ui::tr(L"XY   ·   +Z"),ui::tr(L"XZ   ·   −Y"),ui::tr(L"YZ   ·   +X")});
    combo(Shape,53,{ui::tr(L"矩形"),ui::tr(L"圆"),ui::tr(L"连续直线"),ui::tr(L"三点圆弧")});
    label(Hint,L"",80,34);
    make(Snap,L"BUTTON",ui::tr(L"吸附 1 mm 网格及草图特征点"),14,116,264,22,BS_AUTOCHECKBOX|WS_TABSTOP);
    CheckDlgButton(parent,Snap,BST_CHECKED);
    label(Coordinates,ui::tr(L"局部坐标 U / V  (mm)"),140);
    edit(U,L"0",14,160);
    edit(V,L"0",150,160);
    button(Insert,ui::tr(L"输入点"),14,188);
    button(CloseLoop,ui::tr(L"直线闭合"),150,188);
    button(NewContour,ui::tr(L"新增轮廓"),14,219,84);
    button(Elements,ui::tr(L"图元与约束"),103,219,92);
    button(Reset,ui::tr(L"清空"),200,219,78);
    label(RegionsLabel,ui::tr(L"封闭区域  ·  可多选（Ctrl / Shift）"),250);
    make(Regions,L"LISTBOX",L"",14,269,264,56,WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|
         LBS_NOINTEGRALHEIGHT|LBS_EXTENDEDSEL);
    label(Location,L"",330);
    combo(Action,351,{ui::tr(L"拉伸为新实体"),ui::tr(L"拉伸并合并"),ui::tr(L"切除当前实体（定深）"),
                      ui::tr(L"贯穿切除当前实体"),ui::tr(L"绕 U 轴旋转成型"),ui::tr(L"绕 V 轴旋转成型")});
    label(ExtentLabel,ui::tr(L"有符号距离 (mm)，负值反向"),380);
    edit(Extent,L"6",14,400);
    make(Reverse,L"BUTTON",ui::tr(L"反向（+法向）"),150,400,128,24,BS_AUTOCHECKBOX|WS_TABSTOP);
    button(Preview,ui::tr(L"预览成型"),14,428);
    button(Return,ui::tr(L"返回修改"),150,428);
    button(Finish,ui::tr(L"完成草图"),14,460,264);
    label(Feedback,L"",492,54);
    button(Apply,ui::tr(L"确认写入"),14,552);
    button(Cancel,ui::tr(L"取消  Esc"),150,552);

    label(ElementTitle,ui::tr(L"图元与约束  ·  不联动已有实体"),4);
    combo(ContourList,26,{});
    combo(ElementList,54,{});
    combo(PointList,88,{});
    label(PointHint,ui::tr(L"选择顶点后可直接拖动；也可输入局部 U / V (mm)"),120,20);
    edit(EditU,L"",14,142);
    edit(EditV,L"",150,142);
    button(MoveVertex,ui::tr(L"修改点坐标"),14,169);
    button(Erase,ui::tr(L"删除图元"),150,169);
    label(SizeLabel,L"",201);
    edit(Size,L"",14,222);
    button(Resize,ui::tr(L"应用尺寸"),150,219);
    label(ConstraintLabel,ui::tr(L"几何约束  ·  剩余自由度 —"),252);
    button(CoincidentButton,ui::tr(L"重合"),14,272,60);
    button(HorizontalButton,ui::tr(L"水平"),78,272,60);
    button(VerticalButton,ui::tr(L"竖直"),142,272,60);
    button(LengthButton,ui::tr(L"固定长度"),206,272,72);
    button(ParallelButton,ui::tr(L"平行"),14,304,60);
    button(PerpendicularButton,ui::tr(L"垂直"),78,304,60);
    button(EqualLengthButton,ui::tr(L"等长"),142,304,60);
    button(ConcentricButton,ui::tr(L"同心"),206,304,72);
    button(TangentButton,ui::tr(L"相切"),14,336,60);
    button(AngleButton,ui::tr(L"角度"),78,336,60);
    button(RadiusButton,ui::tr(L"半径"),142,336,60);
    edit(ConstraintValue,L"45",206,338,72);
    label(ConstraintHint,ui::tr(L"角度(0–180°) / 半径(mm) 填右侧输入框后点对应按钮"),366,20);
    make(ConstraintList,L"LISTBOX",L"",14,390,264,66,WS_BORDER|WS_VSCROLL|WS_TABSTOP|
         LBS_NOTIFY|LBS_NOINTEGRALHEIGHT);
    button(RemoveConstraint,ui::tr(L"删除约束"),14,464);
    button(Back,ui::tr(L"返回草图"),150,464);
    label(ElementNote,L"",500,105);
}

rad3d::Profile* Panel::activeProfile() {
    if (!working || currentContour<0 || currentContour>=int(working->profiles.size())) return nullptr;
    return &working->profiles[size_t(currentContour)];
}
const rad3d::Profile* Panel::activeProfile() const {
    if (!working || currentContour<0 || currentContour>=int(working->profiles.size())) return nullptr;
    return &working->profiles[size_t(currentContour)];
}
bool Panel::hasGeometry() const {
    if (!working) return false;
    return std::ranges::any_of(working->profiles,profileHasGeometry);
}

void Panel::beginSketch(int sketchId) {
    if (drawing || editing) return;
    cancelPreview();
    sketchFeatureReady=false;
    pendingSketchFeature.reset();
    editingSketch=sketchId;
    support.reset();
    if (editingSketch) support=doc.sketch(editingSketch).plane;
    else if (active && vp->pickedId==active && vp->selected==TopAbs_FACE) {
        try { support=doc.get(active).solid.facePlane(vp->element); }
        catch (const std::exception&) {
            MessageBoxW(parent,ui::tr(L"请选择平面，或清除选择后使用基准面。"),ui::tr(L"草图"),MB_ICONINFORMATION);
            return;
        }
    }
    drawing=true;
    draggingVertex=false; coincidentFirst.reset(); through.reset();
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=Heading;i<End;++i) { EnableWindow(item(i),TRUE); ShowWindow(item(i),SW_SHOW); }
    for (int i=ElementTitle;i<ElementEnd;++i) ShowWindow(item(i),SW_HIDE);
    if (SendMessageW(item(Support),CB_GETCOUNT,0,0)>3) SendMessageW(item(Support),CB_DELETESTRING,3,0);
    if (support) SendMessageW(item(Support),CB_ADDSTRING,0,LPARAM(editingSketch?ui::tr(L"已保存的局部平面"):ui::tr(L"已选实体平面   ·   外法向")));
    SendMessageW(item(Support),CB_SETCURSEL,support?3:0,0);
    SendMessageW(item(Shape),CB_SETCURSEL,0,0);
    SendMessageW(item(Action),CB_SETCURSEL,0,0);
    SetWindowTextW(item(U),L"0"); SetWindowTextW(item(V),L"0");
    SetWindowTextW(item(Location),L"");
    SendMessageW(item(Regions),LB_RESETCONTENT,0,0);
    SetWindowTextW(item(RegionsLabel),ui::tr(L"封闭区域  ·  可多选（Ctrl / Shift）"));
    if (editingSketch) {
        working=doc.sketch(editingSketch);
        plane=working->plane;
        currentContour=working->profiles.empty()?-1:0;
        configureAction(true);
        updateSketchControls(true);
        updateRegions();
        vp->sync(doc,active,false,editingSketch);
        vp->alignSketch(plane);
        vp->drawProfiles(working->profiles);
        if (!working->profiles.empty()) {
            const auto& first=working->profiles.front();
            SendMessageW(item(Shape),CB_SETCURSEL,first.radius>0?1:2,0);
            SetWindowTextW(item(Feedback),ui::tr(L"编辑源草图不会修改已有实体。可拖动顶点并保持约束。"));
            setElementMode(true);
            vp->fit();
        } else {
            SetWindowTextW(item(Feedback),ui::tr(L"空草图。点击视口或输入坐标添加图元。"));
        }
    } else {
        plane=support.value_or(Plane::base(0));
        working.emplace(Sketch{0,ui::fmt(L"草图 {}",doc.nextSketchId()),plane,{},{},true});
        currentContour=-1;
        resetSketch();
    }
}

void Panel::resetSketch() {
    if (!working) return;
    cancelPreview();
    sketchFeatureReady=false;
    pendingSketchFeature.reset();
    constraintPick.reset();
    candidate.reset(); through.reset(); coincidentFirst.reset(); draggingVertex=false;
    int i=index(item(Support));
    plane=(i==3 && support)?*support:Plane::base(i>=0 && i<3?i:0);
    working->plane=plane;
    working->profiles.clear(); working->constraints.clear();
    currentContour=-1;
    vp->sync(doc,active,false,editingSketch);
    vp->alignSketch(plane);
    SetWindowTextW(item(U),L"0"); SetWindowTextW(item(V),L"0");
    SetWindowTextW(item(Location),L"");
    SendMessageW(item(Shape),CB_SETCURSEL,0,0);
    SendMessageW(item(Action),CB_SETCURSEL,0,0);
    configureAction(true);
    SendMessageW(item(Regions),LB_RESETCONTENT,0,0);
    updateRegions();
    updateSketchControls(true);
    SetWindowTextW(item(Feedback),ui::tr(L"点击视口或输入坐标。切换平面会清空草图。"));
    InvalidateRect(parent,nullptr,false);
}

void Panel::updateContours() {
    if (!working) return;
    SendMessageW(item(ContourList),CB_RESETCONTENT,0,0);
    int keep=currentContour;
    for (int i=0;i<int(working->profiles.size());++i) {
        auto text=contourLabel(working->profiles[size_t(i)],i);
        SendMessageW(item(ContourList),CB_ADDSTRING,0,LPARAM(text.c_str()));
    }
    if (working->profiles.empty()) { currentContour=-1; return; }
    currentContour=std::clamp(keep,0,int(working->profiles.size())-1);
    SendMessageW(item(ContourList),CB_SETCURSEL,currentContour,0);
}

void Panel::updateRegions() {
    if (!working) return;
    std::vector<int> previous;
    int selected=int(SendMessageW(item(Regions),LB_GETSELCOUNT,0,0));
    if (selected>0 && selected<1024) {
        std::vector<int> rows(static_cast<size_t>(selected));
        SendMessageW(item(Regions),LB_GETSELITEMS,selected,LPARAM(rows.data()));
        previous=rows;
    }
    SendMessageW(item(Regions),LB_RESETCONTENT,0,0);
    auto result=regions::analyze(working->profiles);
    if (result.ok() && !result.regions.empty()) {
        for (int i=0;i<int(result.regions.size());++i) {
            const auto& r=result.regions[size_t(i)];
            auto text=ui::fmt(L"区域 {} · 外轮廓{} · 内孔{} · {:.2f} mm²",i+1,r.outer+1,r.holes.size(),r.area);
            SendMessageW(item(Regions),LB_ADDSTRING,0,LPARAM(text.c_str()));
        }
        bool keep=!previous.empty() && previous.size()==result.regions.size() &&
            std::ranges::all_of(previous,[&](int id){return id>=0 && id<int(result.regions.size());});
        bool selectAll=previous.empty();
        for (int i=0;i<int(result.regions.size());++i)
            SendMessageW(item(Regions),LB_SETSEL,
                WPARAM(selectAll || (keep && std::ranges::find(previous,i)!=previous.end())?TRUE:FALSE),i);
        SetWindowTextW(item(RegionsLabel),ui::fmt(L"封闭区域 · {} 个可选（Ctrl / Shift 多选）",result.regions.size()).c_str());
    } else {
        bool onlyOpen=result.issues.empty()?true:std::ranges::all_of(result.issues,[](const auto& issue){
            return issue.kind==regions::IssueKind::Open || issue.kind==regions::IssueKind::Empty;
        });
        if (onlyOpen)
            SetWindowTextW(item(RegionsLabel),ui::tr(L"封闭区域 · 尚无闭合区域"));
        else
            SetWindowTextW(item(RegionsLabel),ui::fmt(L"封闭区域 · 检测到 {} 个问题（预览查看定位）",result.issues.size()).c_str());
    }
}

std::vector<int> Panel::chosenRegions() const {
    std::vector<int> rows;
    int count=int(SendMessageW(item(Regions),LB_GETSELCOUNT,0,0));
    if (count<=0) return rows;
    rows.resize(size_t(count));
    SendMessageW(item(Regions),LB_GETSELITEMS,count,LPARAM(rows.data()));
    std::ranges::sort(rows);
    return rows;
}

void Panel::updateSketchControls(bool enabled) {
    bool busy=previewPending();
    bool editable=enabled && !busy;
    for (int i=Support;i<=Extent;++i) EnableWindow(item(i),editable);
    bool throughAction=index(item(Action))==3;
    EnableWindow(item(Extent),editable && !throughAction);
    EnableWindow(item(Reverse),editable && throughAction);
    EnableWindow(item(Preview),editable);
    EnableWindow(item(Finish),editable);
    EnableWindow(item(Return),!enabled && !busy);
    EnableWindow(item(Apply),!enabled && !busy);
    EnableWindow(item(Cancel),TRUE);
}

void Panel::configureAction(bool applyDefaults) {
    int k=index(item(Action));
    if (k<0) k=0;
    bool throughAction=k==3, rotate=k==4||k==5;
    const wchar_t* label=throughAction?ui::tr(L"贯穿方向：−法向（勾选改为 +法向）"):
        rotate?ui::tr(L"旋转角度 (°)，最大 360"):ui::tr(L"有符号距离 (mm)，负值反向");
    SetWindowTextW(item(ExtentLabel),label);
    CheckDlgButton(parent,Reverse,BST_UNCHECKED);
    if (applyDefaults) {
        const wchar_t* extent=k==0||k==1?L"6":k==2?L"-10":k==3?L"10":L"360";
        SetWindowTextW(item(Extent),extent);
    }
    bool editable=!candidate.has_value() && !elementMode;
    EnableWindow(item(Extent),editable && !throughAction);
    EnableWindow(item(Reverse),editable && throughAction);
}

void Panel::addSketchPoint(UV point) {
    if (!working) return;
    auto* p=activeProfile();
    if (p && p->closed()) {
        SetWindowTextW(item(Feedback),ui::tr(L"轮廓已闭合。可新增轮廓、查看区域或预览成型。"));
        return;
    }
    const int shape=index(item(Shape));
    if (!p) {
        if (working->profiles.size()>=1000) throw std::invalid_argument("Too many contours");
        working->profiles.push_back(Profile{point,{},0});
        currentContour=int(working->profiles.size())-1;
        p=activeProfile();
    } else {
        auto next=*p;
        if (shape==0) next=Profile::rectangle(next.start,point);
        else if (shape==1) next=Profile::circle(next.start,distance(next.start,point));
        else if (shape==3 && !through) {
            through=point;
            SetWindowTextW(item(Feedback),ui::tr(L"已指定弧上点，请输入终点。"));
            return;
        } else next.chain.push_back({point,through});
        *p=std::move(next);
    }
    through.reset();
    vp->drawProfiles(working->profiles);
    updateRegions();
    if (p->closed())
        SetWindowTextW(item(Feedback),ui::tr(L"轮廓已闭合。可继续新增轮廓、查看区域或设置成型方式预览。"));
    else if (shape==3)
        SetWindowTextW(item(Feedback),ui::tr(L"请输入弧上点，再输入终点。"));
    else
        SetWindowTextW(item(Feedback),ui::tr(L"已记录。请继续输入下一点。"));
    InvalidateRect(parent,nullptr,false);
}

void Panel::sketchMouse(int x,int y,bool click) try {
    if (!working) return;
    if (previewPending()) return;
    if (elementMode) {
        auto* p=activeProfile();
        if (!p || index(item(ElementList))<0) return;
        if (click) {
            auto q=vp->projectSketch(x,y);
            double range=std::abs(vp->view->Convert(12));
            int found=-1, vertex=0;
            auto consider=[&](UV pos,int e,int slot) {
                double d=distance(pos,q);
                if (d<range) { range=d; found=e; vertex=slot; }
            };
            if (p->radius) consider(p->start,0,0);
            else for (int i=0;i<int(p->chain.size());++i) {
                consider(p->from(size_t(i)),i,0);
                consider(p->chain[size_t(i)].end,i,1);
                if (p->chain[size_t(i)].through) consider(*p->chain[size_t(i)].through,i,2);
            }
            draggingVertex=found>=0;
            dragContour=currentContour; dragEdge=found;
            if (found>=0) {
                SendMessageW(item(ElementList),CB_SETCURSEL,found,0);
                SendMessageW(item(PointList),CB_SETCURSEL,vertex,0);
                showElement();
            }
            return;
        }
        if (!draggingVertex || dragContour!=currentContour || dragEdge<0) return;
        const int edge=dragEdge;
        const int slot=index(item(PointList));
        auto q=vp->projectSketch(x,y);
        if (slot==2 && !p->radius) {
            Sketch trial=*working;
            trial.profiles[size_t(currentContour)].chain[size_t(edge)].through=q;
            try { trial.validate(); } catch (const std::exception&) { return; }
            *working=std::move(trial);
        } else {
            size_t vertex=p->radius?0:p->vertexFromPoint(size_t(edge),slot==1);
            auto r=constraints::editPoint(*working,currentContour,int(vertex),q);
            if (!r.ok()) {
                SetWindowTextW(item(ElementNote),constraintResult(r).c_str());
                return;
            }
        }
        vp->drawProfiles(working->profiles);
        showElement();
        return;
    }
    auto* p=activeProfile();
    if (candidate || (p && p->closed())) return;
    auto q=vp->projectSketch(x,y);
    if (IsDlgButtonChecked(parent,Snap)==BST_CHECKED) {
        UV best{std::round(q.u),std::round(q.v)};
        double range=std::abs(vp->view->Convert(8));
        auto snap=[&](UV pos) {
            if (distance(pos,q)<range) { range=distance(pos,q); best=pos; }
        };
        for (const auto& profile:working->profiles) {
            if (profile.radius>0 || profile.ellipse) { snap(profile.start); continue; }
            UV a=profile.start;
            if (profile.chain.empty()) snap(a);
            for (const auto& edge:profile.chain) {
                if (edge.restart) { a=*edge.restart; snap(a); }
                snap(edge.end);
                if (!edge.through) snap({(a.u+edge.end.u)/2,(a.v+edge.end.v)/2});
                a=edge.end;
            }
        }
        q=best;
    }
    SetWindowTextW(item(Location),ui::fmt(L"U {:.3f}    V {:.3f} mm",q.u,q.v).c_str());
    if (click) {
        SetWindowTextW(item(U),std::format(L"{:.10g}",q.u).c_str());
        SetWindowTextW(item(V),std::format(L"{:.10g}",q.v).c_str());
        addSketchPoint(q);
    } else if (p) {
        auto temp=working->profiles;
        int s=index(item(Shape));
        auto next=*p;
        if (s==0) next=Profile::rectangle(next.start,q);
        else if (s==1) next=Profile::circle(next.start,distance(next.start,q));
        else next.chain.push_back({q,through});
        temp[size_t(currentContour)]=std::move(next);
        try { vp->drawProfiles(temp); } catch (const std::exception&) {}
    }
} catch (const std::exception&) {
    if (click) SetWindowTextW(item(Feedback),ui::tr(L"无效点或退化图元。请更换位置。"));
}

void Panel::sketchMouseUp(int,int) {
    if (!drawing || !elementMode || !draggingVertex || !working || previewPending()) return;
    draggingVertex=false;
    if (currentContour<0 || currentContour>=int(working->profiles.size())) return;
    int edge=index(item(ElementList));
    int slot=index(item(PointList));
    updateRegions();
    updateElements(std::max(edge,0));
    auto rows=SendMessageW(item(PointList),CB_GETCOUNT,0,0);
    if (slot>=0 && slot<int(rows)) SendMessageW(item(PointList),CB_SETCURSEL,slot,0);
    showElement();
    SetWindowTextW(item(ElementNote),ui::tr(L"顶点已更新；已有约束保持成立。返回后完成草图。"));
}

void Panel::updateElements(int pos) {
    if (!working || currentContour<0 || currentContour>=int(working->profiles.size())) return;
    const auto& p=working->profiles[size_t(currentContour)];
    SendMessageW(item(ContourList),CB_SETCURSEL,currentContour,0);
    SendMessageW(item(ElementList),CB_RESETCONTENT,0,0);
    int count=p.radius?1:int(p.chain.size());
    for (int i=0;i<count;++i) {
        auto label=ui::fmt(L"{}   {}    {:.4f} mm",i+1,
            p.radius?ui::tr(L"圆 R"):p.chain[size_t(i)].through?ui::tr(L"弧 R"):ui::tr(L"线段"),p.dimension(size_t(i)));
        SendMessageW(item(ElementList),CB_ADDSTRING,0,LPARAM(label.c_str()));
    }
    SendMessageW(item(PointList),CB_RESETCONTENT,0,0);
    if (count<=0) return;
    pos=std::clamp(pos,0,count-1);
    SendMessageW(item(ElementList),CB_SETCURSEL,pos,0);
    for (auto s:{ui::tr(L"起点"),ui::tr(L"终点"),ui::tr(L"弧上点")}) {
        SendMessageW(item(PointList),CB_ADDSTRING,0,LPARAM(p.radius?ui::tr(L"圆心"):s));
        if (p.radius || (!p.chain[size_t(pos)].through && SendMessageW(item(PointList),CB_GETCOUNT,0,0)==2)) break;
    }
    SendMessageW(item(PointList),CB_SETCURSEL,0,0);
    showElement();
}

void Panel::updateConstraints(int pos) {
    if (!working) return;
    constraints::Analysis analysis;
    try { analysis=constraints::analyze(*working); } catch (const std::exception&) {}
    SendMessageW(item(ConstraintList),LB_RESETCONTENT,0,0);
    for (const auto& c:working->constraints) {
        auto text=constraintLabel(*working,c);
        if (std::ranges::find(analysis.violated,c.id)!=analysis.violated.end()) text+=ui::tr(L"  ·  未满足");
        SendMessageW(item(ConstraintList),LB_ADDSTRING,0,LPARAM(text.c_str()));
    }
    int count=int(working->constraints.size());
    auto heading=analysis.analysisFailed
        ? ui::fmt(L"几何约束（{} 条）· 约束分析失败",count)
        : ui::fmt(L"几何约束（{} 条）· 剩余自由度 {}",count,analysis.remainingDof);
    if (!analysis.violated.empty()) heading+=ui::fmt(L" · 未满足 {}",idList(analysis.violated));
    heading+=ui::tr(L" · 先选对象再点按钮");
    SetWindowTextW(item(ConstraintLabel),heading.c_str());
    if (count==0) {
        SendMessageW(item(ConstraintList),LB_SETCURSEL,WPARAM(-1),0);
        EnableWindow(item(RemoveConstraint),FALSE);
        return;
    }
    EnableWindow(item(RemoveConstraint),TRUE);
    pos=std::clamp(pos,0,count-1);
    SendMessageW(item(ConstraintList),LB_SETCURSEL,pos,0);
}

void Panel::showElement() {
    auto* p=activeProfile();
    if (!p || (!p->radius && p->chain.empty())) return;
    int i=index(item(ElementList)),j=index(item(PointList));
    if (i<0 || i>=(p->radius?1:int(p->chain.size()))) return;
    UV q;
    if (p->radius) q=p->start;
    else if (j==2 && p->chain[size_t(i)].through) q=*p->chain[size_t(i)].through;
    else {
        size_t vertex=p->vertexFromPoint(size_t(i),j==1);
        q=p->vertex(vertex);
    }
    vp->markElement(p,i,q);
    auto fill=[&](int field,double number) {
        SetWindowTextW(item(field),std::format(L"{:.15g}",number).c_str());
    };
    fill(EditU,q.u); fill(EditV,q.v); fill(Size,p->dimension(size_t(i)));
    SetWindowTextW(item(SizeLabel),p->radius||p->chain[size_t(i)].through?ui::tr(L"半径 (mm)"):ui::tr(L"线段长度 (mm)"));
    if (constraintPick)
        SetWindowTextW(item(ElementNote),constraintPickHint().c_str());
    else
        SetWindowTextW(item(ElementNote),ui::tr(L"可点选或拖动点/圆心。单对象约束：水平、竖直、固定长度、半径；两点：重合；双对象：平行、垂直、等长、角度、相切、同心（按提示选两次）。"));
}

void Panel::eraseCurrentElement() {
    if (!working || currentContour<0) return;
    constraintPick.reset();
    int i=index(item(ElementList));
    if (i<0) return;
    Sketch trial=*working;
    size_t before=trial.constraints.size();
    constraints::eraseElement(trial,currentContour,i);
    size_t dropped=before-trial.constraints.size();
    if (trial.profiles.empty()) {
        *working=std::move(trial);
        currentContour=-1;
        coincidentFirst.reset();
        setElementMode(false);
        resetSketch();
        SetWindowTextW(item(Feedback),ui::tr(L"已移除最后一个图元。可保存空草图或重新绘制。"));
        return;
    }
    *working=std::move(trial);
    if (currentContour>=int(working->profiles.size())) currentContour=int(working->profiles.size())-1;
    draggingVertex=false; coincidentFirst.reset();
    updateContours();
    vp->drawProfiles(working->profiles);
    updateElements(0);
    updateConstraints(0);
    updateRegions();
    SetWindowTextW(item(ElementNote),dropped>0?ui::tr(L"已删除图元；引用该轮廓的约束已一并移除。") : ui::tr(L"已删除图元。"));
}

void Panel::changeElement(int action) {
    if (!working || currentContour<0) return;
    constraintPick.reset();
    int i=index(item(ElementList)),j=index(item(PointList));
    if (i<0) return;
    if (action==Erase) { eraseCurrentElement(); return; }
    if (action==Resize) {
        auto r=constraints::editDimension(*working,currentContour,i,value(item(Size)));
        if (!r.ok()) { SetWindowTextW(item(ElementNote),constraintResult(r).c_str()); return; }
        draggingVertex=false;
        vp->drawProfiles(working->profiles);
        updateElements(i);
        updateConstraints(index(item(ConstraintList)));
        updateRegions();
        SetWindowTextW(item(ElementNote),working->constraints.empty()?
            ui::tr(L"尺寸已应用。返回后点击完成草图。") : ui::tr(L"尺寸已应用，已有约束保持成立。"));
        return;
    }
    UV q{value(item(EditU)),value(item(EditV))};
    auto* p=activeProfile();
    if (!p) return;
    if (!p->radius && j==2) {
        Sketch trial=*working;
        trial.profiles[size_t(currentContour)].chain[size_t(i)].through=q;
        try { trial.validate(); } catch (const std::exception&) {
            SetWindowTextW(item(ElementNote),ui::tr(L"修改未应用。检查弧上点是否与端点共线或使圆弧退化。"));
            return;
        }
        *working=std::move(trial);
    } else {
        size_t vertex=p->radius?0:p->vertexFromPoint(size_t(i),j==1);
        auto r=constraints::editPoint(*working,currentContour,int(vertex),q);
        if (!r.ok()) { SetWindowTextW(item(ElementNote),constraintResult(r).c_str()); return; }
    }
    draggingVertex=false;
    vp->drawProfiles(working->profiles);
    updateElements(i);
    if (j>=0 && j<SendMessageW(item(PointList),CB_GETCOUNT,0,0))
        SendMessageW(item(PointList),CB_SETCURSEL,j,0);
    showElement();
    updateConstraints(index(item(ConstraintList)));
    updateRegions();
    SetWindowTextW(item(ElementNote),ui::tr(L"点坐标已更新，已有约束保持成立。"));
}

void Panel::addConstraint(int kind) {
    if (!working || !elementMode) return;
    constraintPick.reset();
    int i=index(item(ElementList)),j=index(item(PointList));
    if (i<0) return;
    auto* p=activeProfile();
    if (!p) return;
    if (kind==0) {
        if (!p->radius && j==2) {
            SetWindowTextW(item(ElementNote),ui::tr(L"弧上点不参与重合约束；请选择起点、终点或圆心。"));
            return;
        }
        PointRef current{currentContour,int(p->radius?0:p->vertexFromPoint(size_t(i),j==1))};
        if (!coincidentFirst) {
            coincidentFirst=current;
            SetWindowTextW(item(CoincidentButton),ui::tr(L"重合（确认第 2 点）"));
            SetWindowTextW(item(ElementNote),ui::tr(L"已取第 1 点。请选择另一端或另一轮廓的顶点，再点“重合”。"));
            return;
        }
        Constraint c;
        c.kind=ConstraintKind::Coincident;
        c.a=*coincidentFirst; c.b=current;
        Sketch trial=*working;
        auto r=constraints::add(trial,c);
        coincidentFirst.reset();
        SetWindowTextW(item(CoincidentButton),ui::tr(L"重合"));
        if (!r.ok()) { SetWindowTextW(item(ElementNote),constraintResult(r).c_str()); return; }
        *working=std::move(trial);
        vp->drawProfiles(working->profiles);
        updateElements(i);
        updateConstraints(int(working->constraints.size())-1);
        updateRegions();
        bool retained=std::ranges::any_of(working->constraints,[&](const Constraint& kept){return kept.id==r.id;});
        SetWindowTextW(item(ElementNote),retained?
            ui::fmt(L"已添加约束 #{}。",r.id).c_str():
            ui::tr(L"首尾已重合封闭；闭合链自动保持首尾重合。"));
        return;
    }
    Constraint c;
    c.a.contour=currentContour; c.edge=i;
    c.kind=kind==1?ConstraintKind::Horizontal:kind==2?ConstraintKind::Vertical:ConstraintKind::Length;
    if (c.kind==ConstraintKind::Length) c.value=value(item(Size));
    Sketch trial=*working;
    auto r=constraints::add(trial,c);
    if (!r.ok()) { SetWindowTextW(item(ElementNote),constraintResult(r).c_str()); return; }
    *working=std::move(trial);
    vp->drawProfiles(working->profiles);
    updateElements(i);
    updateConstraints(int(working->constraints.size())-1);
    updateRegions();
    SetWindowTextW(item(ElementNote),ui::fmt(L"已添加约束 #{}。拖动顶点或其他尺寸编辑会保持该约束。",r.id).c_str());
}

std::wstring Panel::constraintPickHint() const {
    if (!constraintPick) return {};
    using K=ConstraintKind;
    auto contour=constraintPick->a.contour+1;
    if (constraintPick->kind==K::Concentric)
        return ui::fmt(L"已选第 1 个圆：轮廓 {}。请切换到另一个圆轮廓后再次点击“同心”。",contour);
    if (constraintPick->kind==K::Tangent) {
        if (constraintPick->edge<0)
            return ui::fmt(L"已选第 1 个圆：轮廓 {}。请选择直线段或另一个圆后再次点击“相切”。",contour);
        return ui::fmt(L"已选第 1 条直线：轮廓 {} 线 {}。请选择圆后再次点击“相切”。",contour,constraintPick->edge+1);
    }
    if (constraintPick->kind==K::Angle)
        return ui::fmt(L"已选第 1 条边：轮廓 {} 线 {}。请选择第 2 条直线段，在右侧填角度后再次点击“角度”。",
            contour,constraintPick->edge+1);
    return ui::fmt(L"已选第 1 条边：轮廓 {} 线 {}。请选择第 2 条直线段后再次点击“{}”。",
        contour,constraintPick->edge+1,ui::tr(constraints::kindName(constraintPick->kind)));
}

void Panel::addAdvancedConstraint(ConstraintKind kind) {
    using K=ConstraintKind;
    if (!working || !elementMode) return;
    if (currentContour<0 || currentContour>=int(working->profiles.size())) return;
    int i=index(item(ElementList));
    if (i<0) return;
    const auto& p=working->profiles[size_t(currentContour)];
    auto fail=[&](const wchar_t* message) { SetWindowTextW(item(ElementNote),message); };
    auto isLine=[&] { return p.radius<=0 && i<int(p.chain.size()) && !p.chain[size_t(i)].through; };
    auto apply=[&](Sketch trial,Constraint c,int keepElement,const wchar_t* success) {
        auto r=constraints::add(trial,c);
        if (!r.ok()) {
            SetWindowTextW(item(ElementNote),constraintResult(r).c_str());
            return false;
        }
        *working=std::move(trial);
        constraintPick.reset();
        vp->drawProfiles(working->profiles);
        updateElements(keepElement);
        updateConstraints(int(working->constraints.size())-1);
        updateRegions();
        SetWindowTextW(item(ElementNote),ui::fmt(L"已添加约束 #{}。{}",r.id,success).c_str());
        return true;
    };

    if (kind==K::Radius) {
        if (p.radius<=0) { fail(ui::tr(L"半径约束仅适用于圆轮廓：请先在“轮廓”中选择圆。")); return; }
        double radius=0;
        try { radius=value(item(ConstraintValue)); } catch (const std::exception&) {
            fail(ui::tr(L"请输入正的半径值（mm）。")); return;
        }
        if (!(radius>1e-7)) { fail(ui::tr(L"半径必须大于 0。")); return; }
        Constraint c;
        c.kind=kind; c.a.contour=currentContour; c.edge=0; c.value=radius;
        constraintPick.reset();
        apply(Sketch(*working),c,i,ui::tr(L"拖动圆心或其他编辑会保持半径约束。"));
        return;
    }
    if (kind==K::Concentric) {
        if (p.radius<=0) { fail(ui::tr(L"同心约束需要圆轮廓：请先在“轮廓”中选择圆。")); return; }
        if (!constraintPick || constraintPick->kind!=K::Concentric) {
            constraintPick=Constraint{};
            constraintPick->kind=K::Concentric; constraintPick->a.contour=currentContour;
            SetWindowTextW(item(ElementNote),constraintPickHint().c_str());
            return;
        }
        int first=constraintPick->a.contour;
        if (first==currentContour) { fail(ui::tr(L"同心约束需要两个不同的圆轮廓。")); return; }
        Constraint c;
        c.kind=K::Concentric; c.a.contour=first; c.b.contour=currentContour;
        constraintPick.reset();
        apply(Sketch(*working),c,i,ui::tr(L"两个圆的圆心将保持重合。"));
        return;
    }
    if (kind==K::Tangent) {
        bool circleFirst=p.radius>0;
        if (!circleFirst && !isLine()) { fail(ui::tr(L"相切需要直线段或圆：请选择直线段（非圆弧）或圆轮廓。")); return; }
        if (!constraintPick || constraintPick->kind!=K::Tangent) {
            constraintPick=Constraint{};
            constraintPick->kind=K::Tangent;
            constraintPick->a.contour=currentContour;
            constraintPick->edge=circleFirst?-1:i;
            SetWindowTextW(item(ElementNote),constraintPickHint().c_str());
            return;
        }
        bool firstCircle=constraintPick->edge<0;
        Constraint c;
        c.kind=K::Tangent;
        if (circleFirst) {
            if (firstCircle) {
                if (constraintPick->a.contour==currentContour) { fail(ui::tr(L"圆-圆相切需要两个不同的圆轮廓。")); return; }
                c.a.contour=constraintPick->a.contour; c.edge=0;
                c.b.contour=currentContour;
            } else {
                c.a=constraintPick->a; c.edge=constraintPick->edge;
                c.b.contour=currentContour;
            }
        } else {
            if (!firstCircle) { fail(ui::tr(L"相切需要直线与圆或两个圆；不能对两条直线添加相切。")); return; }
            c.a.contour=currentContour; c.edge=i; c.b.contour=constraintPick->a.contour;
        }
        constraintPick.reset();
        apply(Sketch(*working),c,i,ui::tr(L"直线与圆（或两圆）保持相切；拖动仍会保持该约束。"));
        return;
    }
    if (!isLine()) { fail(ui::tr(L"该约束需要直线段：请选择非圆弧的直线边。")); return; }
    if (!constraintPick || constraintPick->kind!=kind) {
        constraintPick=Constraint{};
        constraintPick->kind=kind; constraintPick->a.contour=currentContour; constraintPick->edge=i;
        SetWindowTextW(item(ElementNote),constraintPickHint().c_str());
        return;
    }
    if (constraintPick->a.contour==currentContour && constraintPick->edge==i) {
        fail(ui::tr(L"请选择另一条直线段作为第 2 个对象。"));
        return;
    }
    Constraint c;
    c.kind=kind; c.a=constraintPick->a; c.edge=constraintPick->edge;
    c.b.contour=currentContour; c.edgeB=i;
    if (kind==K::Angle) {
        try { c.value=value(item(ConstraintValue)); } catch (const std::exception&) {
            fail(ui::tr(L"请输入 0–180° 之间的角度值。")); return;
        }
        if (!(c.value>0 && c.value<180)) { fail(ui::tr(L"角度值需大于 0° 且小于 180°。")); return; }
    }
    constraintPick.reset();
    apply(Sketch(*working),c,i,ui::tr(L"拖动顶点或其他编辑会保持该约束。"));
}

void Panel::setElementMode(bool enabled) {
    if (!working) return;
    elementMode=enabled;
    constraintPick.reset();
    draggingVertex=false; coincidentFirst.reset();
    SetWindowTextW(item(CoincidentButton),ui::tr(L"重合"));
    for (int i=Heading;i<End;++i) ShowWindow(item(i),enabled?SW_HIDE:SW_SHOW);
    for (int i=ElementTitle;i<ElementEnd;++i) ShowWindow(item(i),enabled?SW_SHOW:SW_HIDE);
    if (enabled) {
        if (working->profiles.empty()) {
            elementMode=false;
            for (int i=Heading;i<End;++i) ShowWindow(item(i),SW_SHOW);
            for (int i=ElementTitle;i<ElementEnd;++i) ShowWindow(item(i),SW_HIDE);
            return;
        }
        if (currentContour<0 || currentContour>=int(working->profiles.size()) ||
            !profileHasGeometry(working->profiles[size_t(currentContour)])) {
            auto it=std::ranges::find_if(working->profiles,profileHasGeometry);
            if (it==working->profiles.end()) { elementMode=false; return; }
            currentContour=int(it-working->profiles.begin());
        }
        updateContours();
        updateSketchControls(false);
        vp->drawProfiles(working->profiles);
        updateElements(0);
        updateConstraints(0);
        updateRegions();
    } else {
        draggingVertex=false;
        vp->markElement(nullptr,0,{});
        updateRegions();
        vp->drawProfiles(working->profiles);
        configureAction(false);
        updateSketchControls(true);
        SetWindowTextW(item(Feedback),ui::tr(L"可新增轮廓、设置区域并预览。已有实体不会联动。"));
    }
}

void Panel::submitSketchPreview() {
    if (!drawing || !working) return;
    cancelPreview();
    candidate.reset();
    sketchFeatureReady=false;
    if (working->profiles.empty()) {
        SetWindowTextW(item(Feedback),ui::tr(L"请先绘制封闭轮廓。"));
        updateSketchControls(true);
        return;
    }
    auto analysis=regions::analyze(working->profiles);
    if (!analysis.ok()) {
        SetWindowTextW(item(Feedback),ui::fmt(L"无法成型：{}。",issueText(analysis.issues.front())).c_str());
        updateRegions();
        updateSketchControls(true);
        return;
    }
    auto chosen=chosenRegions();
    if (chosen.empty()) {
        SetWindowTextW(item(Feedback),ui::tr(L"请选择至少一个封闭区域（可 Ctrl / Shift 多选）。"));
        updateSketchControls(true);
        return;
    }
    int op=index(item(Action));
    if (op<0) op=0;
    bool throughCut=op==3, rotate=op==4||op==5, merge=op==1, cut=op==2;
    if (rotate && chosen.size()!=1) {
        SetWindowTextW(item(Feedback),ui::tr(L"旋转成型仅支持选择单个区域。"));
        updateSketchControls(true);
        return;
    }
    if ((merge||cut||throughCut) && (!active || !doc.get(active).visible || doc.get(active).solid.isMesh())) {
        SetWindowTextW(item(Feedback),ui::tr(L"请先选择一个可见的精确实体作为拉伸合并或切除目标。"));
        updateSketchControls(true);
        return;
    }
    Sketch s=draft();
    s.validate();
    double extent=throughCut?0:value(item(Extent));
    int dir=IsDlgButtonChecked(parent,Reverse)==BST_CHECKED?1:-1;
    {
        SketchFeatureRequest request;
        request.sketch=s;
        request.operation=throughCut?FeatureOp::ThroughCut:merge?FeatureOp::Merge:
            (op==2?FeatureOp::CutDepth:FeatureOp::NewBody);
        request.form=op==4?1:op==5?2:0;
        request.extent=extent;
        request.reverse=dir>0;
        request.regions=chosen;
        request.targetBodyId=request.operation==FeatureOp::NewBody?0:active;
        request.name=op==0?ui::tr(L"草图拉伸"):(op==4||op==5)?ui::tr(L"旋转体"):
            op==1?ui::tr(L"拉伸合并"):throughCut?ui::tr(L"贯穿切除"):ui::tr(L"定深切除");
        pendingSketchFeature=std::move(request);
    }
    auto base=doc;
    int target=active;
    auto profiles=working->profiles;
    auto sketchPlane=plane;
    auto regionsChosen=chosen;
    previewKind=PreviewKind::Sketch;
    previewRevision=doc.revision();
    SetWindowTextW(item(Feedback),ui::tr(L"正在计算成型预览…（可取消）"));
    try {
        previewSequence=previewJob->submit(previewRevision,
            [this,base=std::move(base),profiles=std::move(profiles),s=std::move(s),sketchPlane,
             op,extent,dir,target,throughCut,rotate,merge,regionsChosen](std::stop_token token) mutable {
                PreviewResult result;
                try {
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    previewDelay(token);
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    Solid tool=[&] {
                        if (throughCut)
                            return Solid::formThrough(sketchPlane,profiles,dir,base.get(target).solid,regionsChosen);
                        auto form=op==4?Form::RevolveU:op==5?Form::RevolveV:Form::Extrude;
                        return Solid::form(sketchPlane,profiles,form,extent,regionsChosen);
                    }();
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    previewDelay(token);
                    auto next=base;
                    if (op==0||rotate)
                        result.resultId=next.formSketch(s,std::move(tool),op==0?ui::tr(L"草图拉伸"):ui::tr(L"旋转体"),0);
                    else if (merge)
                        result.resultId=next.mergeSketch(s,std::move(tool),target);
                    else
                        result.resultId=next.formSketch(s,std::move(tool),throughCut?ui::tr(L"贯穿切除"):ui::tr(L"定深切除"),target);
                    if (token.stop_requested()) { result.document.reset(); result.error="cancelled"; return result; }
                    result.document=std::move(next);
                } catch (const std::exception& error) {
                    result.error=error.what();
                }
                return result;
            });
        SetTimer(parent,903,20,nullptr);
        updateSketchControls(false);
    } catch (const std::exception&) {
        previewKind=PreviewKind::None;
        updateSketchControls(true);
        SetWindowTextW(item(Feedback),ui::tr(L"无法启动预览计算，请重试。"));
    }
}

void Panel::finishSketchPreview(PreviewOutcome&& outcome) {
    if (!drawing || previewKind!=PreviewKind::Sketch) return;
    previewKind=PreviewKind::None;
    candidate.reset();
    if (outcome.revision!=doc.revision()) {
        sketchFeatureReady=false;
        updateSketchControls(true);
        SetWindowTextW(item(Feedback),ui::tr(L"预览已过期，已丢弃。请重新预览。"));
        return;
    }
    if (!outcome.result.ok() || !outcome.result.document) {
        sketchFeatureReady=false;
        updateSketchControls(true);
        std::wstring detail=outcome.result.error.empty()?std::wstring(ui::tr(L"预览失败")):widen(outcome.result.error);
        SetWindowTextW(item(Feedback),ui::fmt(L"成型失败：{}。请检查轮廓、方向、目标和尺寸。",detail).c_str());
        return;
    }
    auto next=std::move(*outcome.result.document);
    resultId=outcome.result.resultId;
    vp->sync(next,resultId,false);
    vp->home();
    candidate=std::move(next);
    sketchFeatureReady=true;
    updateSketchControls(false);
    SetWindowTextW(item(Feedback),ui::fmt(L"预览完成，结果体积 {:.3f} mm³。确认后一次写入实体，取消不改文档。",
        candidate->get(resultId).solid.metrics().volume_mm3).c_str());
    InvalidateRect(parent,nullptr,false);
}

void Panel::sketchCommand(int id,int code) try {
    if (elementMode) {
        if (id==ContourList && code==CBN_SELCHANGE) {
            int k=index(item(ContourList));
            if (k>=0 && k<int(working->profiles.size())) {
                currentContour=k; draggingVertex=false;
                vp->drawProfiles(working->profiles);
                updateElements(0);
            }
            return;
        }
        if (id==ElementList && code==CBN_SELCHANGE) { showElement(); return; }
        if (id==PointList && code==CBN_SELCHANGE) { showElement(); return; }
        if (code!=BN_CLICKED) return;
        if (id==Back) { setElementMode(false); return; }
        if (id==MoveVertex || id==Resize) { changeElement(id); return; }
        if (id==Erase) { changeElement(Erase); return; }
        if (id==CoincidentButton) { addConstraint(0); return; }
        if (id==HorizontalButton) { addConstraint(1); return; }
        if (id==VerticalButton) { addConstraint(2); return; }
        if (id==LengthButton) { addConstraint(3); return; }
        if (id==ParallelButton) { addAdvancedConstraint(ConstraintKind::Parallel); return; }
        if (id==PerpendicularButton) { addAdvancedConstraint(ConstraintKind::Perpendicular); return; }
        if (id==EqualLengthButton) { addAdvancedConstraint(ConstraintKind::EqualLength); return; }
        if (id==ConcentricButton) { addAdvancedConstraint(ConstraintKind::Concentric); return; }
        if (id==TangentButton) { addAdvancedConstraint(ConstraintKind::Tangent); return; }
        if (id==AngleButton) { addAdvancedConstraint(ConstraintKind::Angle); return; }
        if (id==RadiusButton) { addAdvancedConstraint(ConstraintKind::Radius); return; }
        if (id==RemoveConstraint) {
            int row=int(SendMessageW(item(ConstraintList),LB_GETCURSEL,0,0));
            if (row<0 || row>=int(working->constraints.size())) return;
            int removed=working->constraints[size_t(row)].id;
            working->constraints.erase(working->constraints.begin()+row);
            updateConstraints(row);
            SetWindowTextW(item(ElementNote),ui::fmt(L"已删除约束 #{}。",removed).c_str());
            return;
        }
        return;
    }
    if (id==Cancel && code==BN_CLICKED) { endSketch(false); return; }
    if (id==Apply && code==BN_CLICKED) { endSketch(true); return; }
    if (id==Return && code==BN_CLICKED && candidate) {
        candidate.reset();
        sketchFeatureReady=false;
        vp->sync(doc,active,false,editingSketch);
        vp->alignSketch(plane);
        vp->drawProfiles(working->profiles);
        updateRegions();
        configureAction(false);
        updateSketchControls(true);
        SetWindowTextW(item(Feedback),ui::tr(L"可修改成型参数或清空重画。"));
        return;
    }
    if (candidate) return;
    if (previewPending()) return;
    if (id==Elements && code==BN_CLICKED) {
        if (!hasGeometry() || through) {
            SetWindowTextW(item(Feedback),ui::tr(L"请先完成一个图元，再进入图元与约束。"));
            return;
        }
        setElementMode(true);
        return;
    }
    if (id==Finish && code==BN_CLICKED) {
        if (through) {
            SetWindowTextW(item(Feedback),ui::tr(L"无法完成草图：请先完成正在绘制的图元或清空。"));
            return;
        }
        try {
            auto s=draft();
            s.validate();
            const int saved=doc.putSketch(s);
            endSketch(false);
            chooseSketch(saved);
            status(true);
        } catch (const std::exception& e) {
            SetWindowTextW(item(Feedback),ui::fmt(L"无法完成草图：{}",widen(e.what())).c_str());
        }
        return;
    }
    if ((id==Support && code==CBN_SELCHANGE)||(id==Reset && code==BN_CLICKED)) { resetSketch(); return; }
    if (id==Shape && code==CBN_SELCHANGE) {
        int k=index(item(Shape));
        auto* p=activeProfile();
        through.reset();
        if (p && (k<2 || p->closed())) {
            SendMessageW(item(Shape),CB_SETCURSEL,p->radius?1:2,0);
            SetWindowTextW(item(Feedback),ui::tr(L"已有轮廓，请先清空、新增轮廓或进入图元与约束。"));
            return;
        }
        const wchar_t* hints[]={ui::tr(L"依次指定两个对角点。坐标按毫米输入。"),ui::tr(L"依次指定圆心和圆周上一点。向右偏移半径即可精确画圆。"),
            ui::tr(L"连续指定端点，点击起点或直线闭合。可以切换到圆弧。"),ui::tr(L"指定起点、弧上点和终点。接续已有线段时沿用上一终点。")};
        SetWindowTextW(item(Hint),hints[k]);
        return;
    }
    if (id==Action && code==CBN_SELCHANGE) { configureAction(true); updateSketchControls(true); return; }
    if (code!=BN_CLICKED) return;
    if (id==Insert) { addSketchPoint({value(item(U)),value(item(V))}); return; }
    if (id==CloseLoop) {
        auto* p=activeProfile();
        if (through) { SetWindowTextW(item(Feedback),ui::tr(L"请先输入弧终点，再闭合轮廓。")); return; }
        if (!p || p->closed() || p->chain.empty()) {
            SetWindowTextW(item(Feedback),ui::tr(L"请先绘制至少一条连续边，再闭合。"));
            return;
        }
        auto next=*p;
        next.chain.push_back({next.start,{}});
        *p=std::move(next);
        vp->drawProfiles(working->profiles);
        updateRegions();
        SetWindowTextW(item(Feedback),ui::tr(L"已闭合，可新增轮廓或预览成型。"));
        return;
    }
    if (id==NewContour) {
        auto* p=activeProfile();
        if (p && !p->closed()) {
            SetWindowTextW(item(Feedback),ui::tr(L"当前轮廓尚未闭合，请先闭合或清空。"));
            return;
        }
        currentContour=-1; through.reset(); coincidentFirst.reset();
        vp->drawProfiles(working->profiles);
        SetWindowTextW(item(Feedback),ui::tr(L"请输入新轮廓的第一点；同一草图中的闭合区域可组合成内孔或多区域。"));
        return;
    }
    if (id==Preview) submitSketchPreview();
} catch (const std::exception& e) {
    if (elementMode) {
        SetWindowTextW(item(ElementNote),ui::fmt(L"操作未应用：{}。",widen(e.what())).c_str());
        return;
    }
    if (id==Preview) {
        SetWindowTextW(item(Feedback),ui::fmt(L"成型失败：{}。请检查轮廓、方向、目标和尺寸。",widen(e.what())).c_str());
        return;
    }
    if (id==Finish) {
        SetWindowTextW(item(Feedback),ui::tr(L"无法完成草图：请先完成正在绘制的图元或清空。"));
        return;
    }
    SetWindowTextW(item(Feedback),ui::tr(L"输入无效，请检查点坐标、尺寸和轮廓类型。"));
}

void Panel::endSketch(bool apply) {
    if (!drawing) return;
    if (apply && !candidate) return;
    cancelPreview();
    if (apply) {
        bool committed=false;
        if (sketchFeatureReady && pendingSketchFeature) {
            auto request=*pendingSketchFeature;
            try {
                const bool referenced=request.sketch.id>0 &&
                    std::ranges::any_of(doc.featureHistory().list,[&](const Feature& f){
                        return f.kind==FeatureKind::SketchForm && f.sketchId==request.sketch.id;
                    });
                if (referenced) {
                    doc.putSketch(request.sketch);
                    std::string error;
                    if (!doc.rebuildFeatureHistory(error)) {
                        if (error.empty()) {
                            SetWindowTextW(item(Feedback),ui::tr(L"无法提交特征：参数历史重建失败。当前实体保留上一可行状态；可调整后重试或取消。"));
                            return;
                        }
                        throw std::runtime_error(error);
                    }
                } else {
                    const int result=doc.applySketchFeature(request);
                    active=result;
                    resultId=result;
                }
                status(true);
                committed=true;
            } catch (const std::exception& error) {
                SetWindowTextW(item(Feedback),ui::fmt(
                    L"无法提交特征：{}。当前实体保留上一可行状态；可调整后重试或取消。",widen(error.what())).c_str());
                return;
            }
        }
        if (!committed) {
            doc=std::move(*candidate);
            active=resultId;
            status(true);
        }
    }
    sketchFeatureReady=false;
    pendingSketchFeature.reset();
    candidate.reset(); working.reset(); through.reset(); coincidentFirst.reset();
    draggingVertex=false; currentContour=-1;
    drawing=false;
    editingSketch=0;
    elementMode=false;
    for (int i=ElementTitle;i<ElementEnd;++i) ShowWindow(item(i),SW_HIDE);
    for (int i=Heading;i<End;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    refresh(false);
    vp->alignSketch({});
    vp->home();
    SetFocus(parent);
}

Sketch Panel::draft() const {
    if (!working) throw std::logic_error("No sketch in progress");
    if (through) throw std::invalid_argument("Incomplete arc");
    auto s=*working;
    s.plane=plane;
    if (s.name.empty()) s.name=ui::fmt(L"草图 {}",doc.nextSketchId());
    return s;
}

void Panel::verifyR17(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto point=[&](LPCWSTR u,LPCWSTR v) {
        SetWindowTextW(item(U),u); SetWindowTextW(item(V),v); press(Insert);
    };
    auto selectContour=[&](int c) {
        SendMessageW(item(ContourList),CB_SETCURSEL,c,0);
        sketchCommand(ContourList,CBN_SELCHANGE);
    };
    auto selectEdge=[&](int e) {
        SendMessageW(item(ElementList),CB_SETCURSEL,e,0);
        sketchCommand(ElementList,CBN_SELCHANGE);
    };
    auto note=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(ElementNote),text,1024);
        return std::wstring(text);
    };
    auto label=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(ConstraintLabel),text,1024);
        return std::wstring(text);
    };
    auto lastKind=[&] { return working && !working->constraints.empty() ? working->constraints.back().kind : ConstraintKind::Horizontal; };

    load({},{});
    beginSketch();
    point(L"-40",L"-25"); point(L"40",L"25");
    press(Elements);
    check(elementMode && working && working->profiles.size()==1,"R17 advanced constraint UI entry");

    selectEdge(0); press(ParallelButton);
    check(note().find(L"第 1 条边")!=std::wstring::npos,"R17 parallel first edge captured");
    selectEdge(2); press(ParallelButton);
    check(working->constraints.size()==1 && lastKind()==ConstraintKind::Parallel &&
          constraints::check(*working).ok(),"R17 parallel constraint added through UI");

    selectEdge(0); press(PerpendicularButton);
    selectEdge(1); press(PerpendicularButton);
    check(working->constraints.size()==2 && lastKind()==ConstraintKind::Perpendicular &&
          constraints::check(*working).ok(),"R17 perpendicular constraint added through UI");

    selectEdge(0); press(EqualLengthButton);
    selectEdge(2); press(EqualLengthButton);
    check(working->constraints.size()==3 && lastKind()==ConstraintKind::EqualLength &&
          constraints::check(*working).ok(),"R17 equal-length constraint added through UI");

    SetWindowTextW(item(ConstraintValue),L"90");
    selectEdge(0); press(AngleButton);
    selectEdge(1); press(AngleButton);
    check(working->constraints.size()==4 && lastKind()==ConstraintKind::Angle &&
          std::abs(working->constraints.back().value-90)<1e-9 && constraints::check(*working).ok(),
          "R17 angle constraint added through UI with value input");
    check(label().find(L"剩余自由度")!=std::wstring::npos,"R17 constraint header shows remaining degrees of freedom");

    // Circle contours: radius and concentric constraints.
    working->profiles.push_back(Profile::circle({100,0},10));
    updateContours();
    selectContour(1);
    SetWindowTextW(item(ConstraintValue),L"12");
    press(RadiusButton);
    check(working->constraints.size()==5 && lastKind()==ConstraintKind::Radius &&
          std::abs(working->profiles[1].radius-12)<1e-4 && constraints::check(*working).ok(),
          "R17 radius constraint resizes and constrains a circle through UI");
    working->profiles.push_back(Profile::circle({150,20},5));
    updateContours();
    selectContour(1); press(ConcentricButton);
    selectContour(2); press(ConcentricButton);
    check(working->constraints.size()==6 && lastKind()==ConstraintKind::Concentric &&
          std::abs(working->profiles[1].start.u-working->profiles[2].start.u)<1e-5 &&
          std::abs(working->profiles[1].start.v-working->profiles[2].start.v)<1e-5 &&
          constraints::check(*working).ok(),"R17 concentric constraint moves two circle centers together through UI");

    Profile tangentLine;
    tangentLine.start={0,-12};
    Segment tangentSegment;
    tangentSegment.end={200,-12};
    tangentLine.chain.push_back(tangentSegment);
    working->profiles.push_back(std::move(tangentLine));
    updateContours();
    selectContour(3); selectEdge(0); press(TangentButton);
    check(note().find(L"第 1 条直线")!=std::wstring::npos,"R17 tangent first line captured");
    selectContour(1); press(TangentButton);
    check(working->constraints.size()==7 && lastKind()==ConstraintKind::Tangent &&
          constraints::check(*working).ok(),"R17 line-circle tangent added through UI");

    auto before=working->constraints.size();
    selectContour(1); press(ParallelButton);
    check(working->constraints.size()==before && note().find(L"需要直线段")!=std::wstring::npos,
          "R17 invalid line-only constraint on a circle is rejected with feedback");
    check(static_cast<int>(SendMessageW(item(ConstraintList),LB_GETCOUNT,0,0))==before,
          "R17 constraint list shows every new constraint kind");
    check(label().find(L"剩余自由度")!=std::wstring::npos,"R17 degrees-of-freedom header remains visible after additions");
    press(Back);
    press(Cancel);
    check(!drawing && !elementMode,"R17 advanced constraint UI returns cleanly");
    std::cout<<"R17 constraint_kinds=11 added_constraints=7"<<std::endl;
}

void Panel::verifySketch(HWND canvas,std::ostream& log) {
    auto check=[&](bool ok,const char* msg) {
        if (!ok) throw std::runtime_error(msg);
        log<<"PASS "<<msg<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0); if (id==Preview) settlePreviewForTest();};
    auto select=[&](int id,int i) {
        SendMessageW(item(id),CB_SETCURSEL,i,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),LPARAM(item(id)));
    };
    auto click=[&](double x,double y,double z) {
        int u,t;
        vp->view->Convert(x,y,z,u,t);
        SendMessageW(canvas,WM_MOUSEMOVE,0,MAKELPARAM(u,t));
        SendMessageW(canvas,WM_LBUTTONDOWN,0,MAKELPARAM(u,t));
    };
    auto point=[&](LPCWSTR u,LPCWSTR v) {
        SetWindowTextW(item(U),u); SetWindowTextW(item(V),v); press(Insert);
    };
    load({},{});
    SendMessageW(parent,WM_KEYDOWN,'S',0);
    auto center=vp->projectSketch(300,200),right=vp->projectSketch(400,200);
    check(right.u>center.u && std::abs(right.v-center.v)<1e-5,"horizontal sketch U");
    click(-40,-25,0); click(40,25,0);
    check(working && working->profiles.size()==1 && working->profiles[0].closed() && vp->view->Dump("profile.png"),"rectangle from clicks");
    press(Preview);
    check(candidate && std::abs(candidate->get(resultId).solid.metrics().volume_mm3-24000)<1e-5,"sketch preview");
    press(Return);
    check(!candidate && doc.bodies().empty(),"return to profile");
    press(Preview); press(Apply);
    check(!drawing && dirty && doc.bodies().size()==1,"commit extrusion");
    vp->mode(false); vp->home(true);
    click(15,10,6);
    beginSketch();
    check(support && std::abs(plane.origin.z-6)<1e-6,"top support");
    select(Shape,1);
    point(L"0",L"0"); point(L"5",L"0");
    select(Action,2);
    press(Preview);
    check(candidate && vp->view->Dump("sketch-cut.png"),"cut preview");
    press(Apply);
    check(std::abs(doc.get(active).solid.metrics().volume_mm3-(24000-150*std::acos(-1.)))<1e-4,"cut volume");
    check(doc.sketches().size()==2 && !doc.sketch(2).visible && doc.sketch(2).profiles[0].radius==5,"source retained");
    doc.undo(); refresh(true);
    check(doc.sketches().size()==1,"atomic sketch undo");
    check(std::abs(doc.get(active).solid.metrics().volume_mm3-24000)<1e-5,"undo cut");
    load({},{});
    beginSketch();
    select(Support,1);
    point(L"10",L"0"); point(L"14",L"20");
    select(Action,5);
    press(Preview);
    check(candidate && vp->view->Dump("sketch-revolve.png"),"revolve preview");
    press(Cancel);
    check(doc.bodies().empty() && !dirty,"cancel revolve");
    beginSketch();
    select(Shape,3);
    point(L"0",L"0"); point(L"5",L"5"); point(L"10",L"0");
    press(Preview);
    check(!candidate && !IsWindowEnabled(item(Apply)),"reject open sketch");
    select(Shape,2);
    point(L"0",L"0");
    press(Preview);
    check(candidate && std::abs(candidate->get(resultId).solid.metrics().volume_mm3-75*std::acos(-1.))<1e-5,
          "arc with straight closure");
    press(Cancel);

    // Async sketch preview: confirmation stays disabled while the worker runs,
    // and cancelling invalidates the in-flight result.
    load({},{});
    beginSketch();
    point(L"0",L"0"); point(L"40",L"10");
    previewTestDelayMs=300;
    SendMessageW(item(Preview),BM_CLICK,0,0);
    check(previewBusy() && !candidate && !IsWindowEnabled(item(Apply)) && !IsWindowEnabled(item(Preview)),
          "S5 sketch preview runs off the UI thread with confirmation disabled");
    Sleep(30);
    SendMessageW(item(Cancel),BM_CLICK,0,0);
    settlePreviewForTest();
    check(!drawing && !candidate && doc.bodies().empty() && !dirty,
          "S5 cancelling an in-flight sketch preview discards its result");
    previewTestDelayMs=0;
}

void Panel::verifySketchObjects(std::ostream& log) {
    auto check=[&](bool ok,const char* msg) {
        if (!ok) throw std::runtime_error(msg);
        log<<"PASS "<<msg<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0); if (id==Preview) settlePreviewForTest();};
    auto point=[&](LPCWSTR x,LPCWSTR y){
        SetWindowTextW(item(U),x); SetWindowTextW(item(V),y); press(Insert);
    };
    load({},{});
    beginSketch();
    SendMessageW(item(Shape),CB_SETCURSEL,1,0);
    sketchCommand(Shape,CBN_SELCHANGE);
    point(L"0",L"0"); point(L"12",L"0");
    press(Finish);
    check(!drawing && selectedSketch==1 && doc.bodies().empty(),"finish standalone sketch");
    SendMessageW(parent,WM_KEYDOWN,'S',0);
    check(drawing && !editingSketch && working && working->profiles.empty(),"new sketch while another is selected");
    endSketch(false);
    store(L"独立草图.rad3d");
    load(files::open(path),path);
    verifySketchList(log);
    check(drawing && elementMode,"reopen from list");
    SetWindowTextW(item(Size),L"17.5"); press(Resize);
    check(working->profiles[0].radius==17.5 && doc.sketch(1).profiles[0].radius==12,"draft radius");
    endSketch(false);
    check(doc.sketch(1).profiles[0].radius==12,"cancel sketch revision");
    chooseSketch(1);
    beginSketch(selectedSketch);
    SetWindowTextW(item(Size),L"17.5"); press(Resize);
    SetWindowTextW(item(EditU),L"4"); press(MoveVertex);
    press(Back); press(Finish);
    store(L"修改尺寸.rad3d");
    load(files::open(path),path);
    check(doc.sketch(1).profiles[0].radius==17.5 && doc.sketch(1).profiles[0].start.u==4,
          "edited sketch persisted");
    chooseSketch(1); beginSketch(selectedSketch);
    press(Erase); press(Finish);
    check(doc.sketch(1).profiles.empty(),"delete circle to empty");
    doc.undo(); refresh(true);
    check(doc.sketch(1).profiles[0].radius==17.5,"undo sketch deletion");
    beginSketch();
    point(L"-10",L"-5"); point(L"10",L"5"); press(Elements);
    SetWindowTextW(item(Size),L"24"); press(Resize);
    check(working->profiles[0].rectangleShape() && working->profiles[0].dimension(0)==24,"rectangle dimension UI");
    check(vp->view->Dump("element-edit.png"),"selected geometry view");
    press(Erase); press(Back); press(Finish);
    check(doc.sketch(selectedSketch).profiles[0].chain.size()==3 && !doc.sketch(selectedSketch).profiles[0].closed(),"delete one edge");
    vp->alignSketch({});
    check(vp->view->Dump("sketch-objects.png"),"sketch objects view");
}

void Panel::verifyS3(HWND canvas,std::ostream& log) {
    auto check=[&](bool ok,const char* msg) {
        if (!ok) throw std::runtime_error(msg);
        log<<"PASS "<<msg<<std::endl;
    };
    auto closeTo=[](double a,double b,double tol=1e-5){return std::abs(a-b)<=tol;};
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0); if (id==Preview) settlePreviewForTest();};
    auto select=[&](int id,int i) {
        SendMessageW(item(id),CB_SETCURSEL,i,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),LPARAM(item(id)));
    };
    auto point=[&](LPCWSTR u,LPCWSTR v) {
        SetWindowTextW(item(U),u); SetWindowTextW(item(V),v); press(Insert);
    };
    auto selectEdge=[&](int i) {
        SendMessageW(item(ElementList),CB_SETCURSEL,i,0);
        sketchCommand(ElementList,CBN_SELCHANGE);
    };
    auto note=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(ElementNote),text,1024);
        return std::wstring(text);
    };
    auto feedback=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(Feedback),text,1024);
        return std::wstring(text);
    };
    auto mouse=[&](UINT msg,int x,int y) { SendMessageW(canvas,msg,0,MAKELPARAM(x,y)); };
    auto clickWorld=[&](double x,double y,double z) {
        int u,t; vp->view->Convert(x,y,z,u,t);
        mouse(WM_MOUSEMOVE,u,t);
        mouse(WM_LBUTTONDOWN,u,t);
        mouse(WM_LBUTTONUP,u,t);
    };
    constexpr double pi=std::numbers::pi;

    // 1. Constraint UI: H/V, fixed lengths, duplicate/conflict rollback, drag.
    load({},{});
    beginSketch();
    point(L"0",L"0"); point(L"80",L"50");
    press(Elements);
    check(elementMode && working && working->profiles.size()==1,"S3 enter sketch element/constraint mode");
    selectEdge(0); press(HorizontalButton);
    selectEdge(2); press(HorizontalButton);
    selectEdge(1); press(VerticalButton);
    selectEdge(3); press(VerticalButton);
    check(working->constraints.size()==4 && constraints::check(*working).ok(),"S3 horizontal and vertical constraints through UI");
    selectEdge(0); SetWindowTextW(item(Size),L"70"); press(LengthButton);
    selectEdge(1); SetWindowTextW(item(Size),L"40"); press(LengthButton);
    check(working->constraints.size()==6 && closeTo(working->profiles[0].dimension(0),70) &&
          closeTo(working->profiles[0].dimension(1),40) && working->profiles[0].rectangleShape() &&
          constraints::check(*working).ok(),"S3 fixed lengths keep the rectangle constrained");
    selectEdge(0); press(HorizontalButton);
    check(working->constraints.size()==6 && note().find(L"重复")!=std::wstring::npos,
          "S3 duplicate constraint rejected with feedback");
    selectEdge(0); SetWindowTextW(item(Size),L"99"); press(LengthButton);
    check(working->constraints.size()==6 && closeTo(working->profiles[0].dimension(0),70) &&
          constraints::check(*working).ok() && note().find(L"冲突")!=std::wstring::npos,
          "S3 conflicting fixed length rejected and geometry rolled back");
    {
        const UV first=working->profiles[0].start;
        const double targetU=first.u+15, targetV=first.v+10;
        int u,t,u2,t2;
        vp->view->Convert(first.u,first.v,0,u,t);
        vp->view->Convert(targetU,targetV,0,u2,t2);
        auto targetUV=vp->projectSketch(u2,t2);
        mouse(WM_MOUSEMOVE,u,t);
        mouse(WM_LBUTTONDOWN,u,t);
        mouse(WM_MOUSEMOVE,u2,t2);
        mouse(WM_LBUTTONUP,u2,t2);
        const auto& pp=working->profiles[0];
        check(!draggingVertex && closeTo(pp.start.u,targetUV.u,0.01) && closeTo(pp.start.v,targetUV.v,0.01) &&
              std::hypot(pp.start.u-first.u,pp.start.v-first.v)>10 &&
              closeTo(pp.dimension(0),70,0.001) && closeTo(pp.dimension(1),40,0.001) && pp.rectangleShape() &&
              constraints::check(*working).ok(),"S3 dragging a vertex keeps accepted constraints");
    }
    press(Back); press(Finish);
    check(!drawing && doc.sketches().size()==1 && doc.sketch(1).constraints.size()==6,
          "S3 constrained sketch committed to document");
    store(L"s3-constraints.rad3d");
    load(files::open(path),path);
    check(doc.sketch(1).constraints.size()==6 && constraints::check(doc.sketch(1)).ok() &&
          closeTo(doc.sketch(1).profiles[0].dimension(0),70),"S3 constrained sketch save and reopen");

    // Coincident constraint UI closes an open 3-edge chain into a triangle.
    load({},{});
    beginSketch();
    select(Shape,2);
    point(L"0",L"0"); point(L"20",L"0"); point(L"20",L"10"); point(L"0",L"10");
    press(Elements);
    check(elementMode && working->profiles[0].chain.size()==3 && !working->profiles[0].closed(),
          "S3 open chain prepared for coincident closure");
    press(CoincidentButton);
    selectEdge(2);
    SendMessageW(item(PointList),CB_SETCURSEL,1,0);
    sketchCommand(PointList,CBN_SELCHANGE);
    press(CoincidentButton);
    check(working->profiles[0].closed() && constraints::check(*working).ok() &&
          working->constraints.empty() && note().find(L"封闭")!=std::wstring::npos,
          "S3 coincident constraint UI closes the open chain");
    press(Back); press(Preview);
    check(candidate && closeTo(candidate->get(resultId).solid.metrics().volume_mm3,600,1e-3),
          "S3 coincident-closed chain forms a valid region");
    press(Cancel);

    // 2. Multi-contour contours, nested holes and multi-region selection.
    load({},{});
    beginSketch();
    point(L"0",L"0"); point(L"80",L"50");
    press(NewContour); select(Shape,1);
    point(L"40",L"25"); point(L"45",L"25");
    press(NewContour);
    point(L"15",L"15"); point(L"20",L"15");
    auto holeAnalysis=regions::analyze(working->profiles);
    check(holeAnalysis.ok() && holeAnalysis.regions.size()==1 && holeAnalysis.regions[0].holes.size()==2 &&
          SendMessageW(item(Regions),LB_GETCOUNT,0,0)==1 && chosenRegions().size()==1,
          "S3 multi-contour sketch recognizes two inner holes");
    press(Preview);
    check(candidate && closeTo(candidate->get(resultId).solid.metrics().volume_mm3,6*(4000-50*pi)) &&
          candidate->get(resultId).solid.metrics().solid_count==1,
          "S3 multi-contour extrusion preview subtracts both holes");
    check(vp->view->Dump("s3-multi-hole.png"),"S3 multi-hole preview view");
    press(Return); press(Reset);
    point(L"0",L"0"); point(L"20",L"20");
    press(NewContour); point(L"30",L"0"); point(L"50",L"20");
    check(chosenRegions().size()==2 && SendMessageW(item(Regions),LB_GETCOUNT,0,0)==2,
          "S3 two disjoint regions are selectable together");
    SetWindowTextW(item(Extent),L"5");
    press(Preview);
    check(candidate && candidate->get(resultId).solid.metrics().solid_count==2 &&
          closeTo(candidate->get(resultId).solid.metrics().volume_mm3,4000),
          "S3 extrude selected disjoint regions as one multi-solid body");
    press(Return);
    SendMessageW(item(Regions),LB_SETSEL,FALSE,1);
    check(chosenRegions().size()==1 && chosenRegions()[0]==0,"S3 region list supports selecting only one region");
    press(Preview);
    check(candidate && candidate->get(resultId).solid.metrics().solid_count==1 &&
          closeTo(candidate->get(resultId).solid.metrics().volume_mm3,2000),
          "S3 single-region selection previews only that island");
    press(Cancel);
    check(doc.bodies().empty() && !dirty,"S3 cancel region preview leaves document unchanged");

    // 3. Extrude merge through the action combo, with undo and redo.
    load({},{});
    beginSketch();
    point(L"0",L"0"); point(L"20",L"20");
    SetWindowTextW(item(Extent),L"10");
    press(Preview); press(Apply);
    check(doc.bodies().size()==1 && closeTo(doc.get(1).solid.metrics().volume_mm3,4000),"S3 merge base constructed");
    beginSketch();
    point(L"10",L"-5"); point(L"30",L"5");
    select(Action,1); SetWindowTextW(item(Extent),L"10");
    press(Preview);
    check(candidate && closeTo(candidate->get(1).solid.metrics().volume_mm3,5500),
          "S3 extrude merge preview fuses overlapping material");
    press(Apply);
    check(doc.bodies().size()==1 && closeTo(doc.get(1).solid.metrics().volume_mm3,5500) &&
          doc.sketches().size()==2 && !doc.sketch(2).visible,"S3 extrude merge commits atomically");
    doc.undo(); refresh(true);
    check(closeTo(doc.get(1).solid.metrics().volume_mm3,4000) && doc.sketches().size()==1,
          "S3 extrude merge undo restores target and removes source sketch");
    doc.redo(); refresh(true);
    check(closeTo(doc.get(1).solid.metrics().volume_mm3,5500),"S3 extrude merge redo");

    // 4. PRD sample A from an empty project: plate, through hole, fillets,
    // save/reopen and independent STEP/STL readback.
    load({},{});
    beginSketch();
    point(L"0",L"0"); point(L"80",L"50");
    press(Preview);
    check(candidate && closeTo(candidate->get(resultId).solid.metrics().volume_mm3,24000),"S3 sample A plate preview");
    press(Apply);
    check(doc.bodies().size()==1 && closeTo(doc.get(1).solid.metrics().volume_mm3,24000) &&
          closeTo(doc.get(1).solid.metrics().size_mm[0],80) && closeTo(doc.get(1).solid.metrics().size_mm[1],50) &&
          closeTo(doc.get(1).solid.metrics().size_mm[2],6),"S3 sample A 80x50x6 plate created");
    vp->mode(false); vp->home(true);
    clickWorld(15,10,6);
    beginSketch();
    check(support && closeTo(plane.origin.z,6) && closeTo(plane.normal.z,1),"S3 sample A top face support");
    select(Shape,1);
    point(L"40",L"25"); point(L"45",L"25");
    select(Action,3);
    check(!IsWindowEnabled(item(Extent)) && IsWindowEnabled(item(Reverse)) &&
          !IsDlgButtonChecked(parent,Reverse),"S3 through action defaults to the reverse normal and exposes direction");
    press(Preview);
    check(candidate && closeTo(candidate->get(1).solid.metrics().volume_mm3,24000-150*pi),
          "S3 through cut preview removes the full 6 mm depth");
    check(vp->view->Dump("s3-through.png"),"S3 through cut preview view");
    press(Apply);
    check(doc.bodies().size()==1 && closeTo(doc.get(1).solid.metrics().volume_mm3,24000-150*pi) &&
          doc.sketches().size()==2 && !doc.sketch(2).visible,"S3 through cut commits with hidden source sketch");
    vp->mode(true); vp->home();
    std::vector<int> verticalEdges;
    auto findVertical=[&](double x,double y) {
        int u,t; vp->view->Convert(x,y,3.0,u,t);
        RECT client{}; GetClientRect(canvas,&client);
        for (int radius=0;radius<=24;++radius) {
            for (int dy=-radius;dy<=radius;++dy) for (int dx=-radius;dx<=radius;++dx) {
                if (std::max(std::abs(dx),std::abs(dy))!=radius) continue;
                int px=std::clamp(u+dx,1,int(client.right)-2), py=std::clamp(t+dy,1,int(client.bottom)-2);
                vp->pick(px,py);
                if (vp->pickedId==active && vp->selected==TopAbs_EDGE && closeTo(vp->measure,6.0,0.02))
                    return vp->element;
            }
        }
        return -1;
    };
    for (auto [x,y]:{std::pair{0.0,0.0},std::pair{80.0,0.0},std::pair{80.0,50.0},std::pair{0.0,50.0}}) {
        int edge=findVertical(x,y);
        log<<"S3 outer vertical edge at "<<x<<','<<y<<" = "<<edge<<std::endl;
        if (edge>0 && std::ranges::find(verticalEdges,edge)==verticalEdges.end()) verticalEdges.push_back(edge);
    }
    check(verticalEdges.size()==4,"S3 sample A four outer vertical edges picked");
    vp->clear();
    beginTool();
    SendMessageW(item(301),CB_SETCURSEL,6,0);
    SendMessageW(parent,WM_COMMAND,MAKEWPARAM(301,CBN_SELCHANGE),LPARAM(item(301)));
    params.elements=verticalEdges;
    waiting=false;
    SetWindowTextW(item(310),L"3");
    preview();
    settlePreviewForTest();
    const double sampleVolume=6*(4000-(4-pi)*9-25*pi);
    check(candidate && closeTo(candidate->get(1).solid.metrics().volume_mm3,sampleVolume,1e-3),
          "S3 sample A 3 mm corner fillets preview");
    check(vp->view->Dump("s3-sample-a.png"),"S3 sample A completed view");
    press(316);
    check(!editing && closeTo(doc.get(1).solid.metrics().volume_mm3,sampleVolume,1e-3) &&
          doc.get(1).solid.metrics().solid_count==1 &&
          closeTo(doc.get(1).solid.metrics().size_mm[0],80) && closeTo(doc.get(1).solid.metrics().size_mm[1],50) &&
          closeTo(doc.get(1).solid.metrics().size_mm[2],6),"S3 sample A completed with four fillets and valid single solid");
    store(L"s3-sample-a.rad3d");
    load(files::open(path),path);
    check(doc.bodies().size()==1 && closeTo(doc.get(1).solid.metrics().volume_mm3,sampleVolume,1e-3) &&
          doc.get(1).solid.metrics().solid_count==1 &&
          closeTo(doc.get(1).solid.metrics().size_mm[0],80) && closeTo(doc.get(1).solid.metrics().size_mm[1],50) &&
          closeTo(doc.get(1).solid.metrics().size_mm[2],6),"S3 sample A project save and reopen");
    files::exportFile(doc,L"s3-sample-a.step");
    auto step=Solid::read_step("s3-sample-a.step");
    check(step.metrics().solid_count==1 &&
          std::abs(step.metrics().size_mm[0]-80)<0.01 && std::abs(step.metrics().size_mm[1]-50)<0.01 &&
          std::abs(step.metrics().size_mm[2]-6)<0.01 &&
          std::abs(step.metrics().volume_mm3/sampleVolume-1)<0.001,"S3 sample A STEP readback dimensions and volume");
    files::exportFile(doc,L"s3-sample-a.stl",0,true);
    std::ifstream stl("s3-sample-a.stl",std::ios::binary);
    auto mesh=Solid::readMesh(stl);
    check(mesh.isMesh() && mesh.triangles()>100,"S3 sample A STL export readback");
    log<<"sample A volume="<<doc.get(1).solid.metrics().volume_mm3<<" stl_triangles="<<mesh.triangles()<<std::endl;
}
