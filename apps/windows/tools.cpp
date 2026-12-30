// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <ostream>
#include <stdexcept>

namespace {
using namespace rad3d;
enum Field { Title=300,Kind,Description,VectorLabel,X,Y,Z,AxisLabel,Axis,ValueLabel,Value,
             CountLabel,Count,Keep,Pick,Feedback,Commit,Cancel,Last };
constexpr double rad=std::numbers::pi/180.;
void put(HWND h,double d) {
    SetWindowTextW(h,std::format(L"{:.10g}",d).c_str());
}
double readNumber(HWND h) {
    wchar_t s[64]{},*end{};
    GetWindowTextW(h,s,64);
    double v=std::wcstod(s,&end);
    if (end==s || *end || !std::isfinite(v) || std::abs(v)>1e7)
        throw std::invalid_argument("Invalid parameter");
    return v;
}
bool modifier(ToolKind k) { return k==ToolKind::Fillet || k==ToolKind::Chamfer || k==ToolKind::Shell; }
bool angular(ToolKind k) { return k==ToolKind::Rotate || k==ToolKind::Circular; }
std::wstring widenAscii(const std::string& s) { return std::wstring(s.begin(),s.end()); }
}

void Panel::initTools() {
    for (HWND c=GetWindow(parent,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))
        if (GetDlgCtrlID(c)!=0) normalControls.push_back(c);
    auto make=[&](int id,const wchar_t* type,const wchar_t* text,int x,int y,int controlWidth,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,text,WS_CHILD|flags,x,y+60,controlWidth,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot initialize tools");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
    };
    auto label=[&](int id,const wchar_t* text,int y,int h=23) {
        make(id,L"STATIC",text,14,y,264,h,SS_NOPREFIX);
    };
    auto edit=[&](int id,int x,int y,int controlWidth) {
        make(id,L"EDIT",L"",x,y,controlWidth,26,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);
        SendMessageW(item(id),EM_SETLIMITTEXT,32,0);
    };
    auto combo=[&](int id,int y,std::initializer_list<const wchar_t*> names) {
        make(id,L"COMBOBOX",L"",14,y,264,280,CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL);
        for (auto name:names) SendMessageW(item(id),CB_ADDSTRING,0,LPARAM(name));
    };
    label(Title,L"",5);
    combo(Kind,34,{ui::tr(L"移动   /   XYZ"),ui::tr(L"旋转   /   轴与角度"),ui::tr(L"复制并移动"),ui::tr(L"镜像"),ui::tr(L"线性阵列"),ui::tr(L"圆周阵列"),
                   ui::tr(L"圆角"),ui::tr(L"倒角"),ui::tr(L"抽壳")});
    label(Description,L"",75,64);
    label(VectorLabel,L"",145);
    for (int i=0;i<3;++i) edit(X+i,14+i*90,171,83);
    label(AxisLabel,ui::tr(L"轴向"),210);
    combo(Axis,235,{ui::tr(L"X 轴    /    YZ 平面法向"),ui::tr(L"Y 轴    /    XZ 平面法向"),ui::tr(L"Z 轴    /    XY 平面法向")});
    label(ValueLabel,L"",273);
    edit(Value,14,299,264);
    label(CountLabel,ui::tr(L"总数（含原件，2–100）"),338);
    edit(Count,14,364,264);
    make(Keep,L"BUTTON",ui::tr(L"保留原件"),14,348,264,26,BS_AUTOCHECKBOX|WS_TABSTOP);
    make(Pick,L"BUTTON",ui::tr(L"添加选择"),14,348,264,31,WS_TABSTOP);
    label(Feedback,L"",408,86);
    make(Commit,L"BUTTON",ui::tr(L"确认应用"),14,509,128,36,BS_DEFPUSHBUTTON|WS_TABSTOP);
    make(Cancel,L"BUTTON",ui::tr(L"取消  Esc"),150,509,128,36,WS_TABSTOP);
}

void Panel::toolMessage(const wchar_t* s) { SetWindowTextW(item(Feedback),s); }

void Panel::beginTool() {
    if (editing) return;
    if (selectedSketch || !active || !doc.get(active).visible || doc.get(active).solid.isMesh()) {
        MessageBoxW(parent,ui::tr(L"请先选中一个可见的精确实体。"),ui::tr(L"建模工具"),MB_ICONINFORMATION);
        return;
    }
    cancelPreview();
    candidate.reset();
    editing=true;
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    SetWindowTextW(item(Title),ui::fmt(L"#{}   {}",active,doc.get(active).name).c_str());
    SendMessageW(item(Kind),CB_SETCURSEL,0,0);
    params={};
    if (vp->pickedId==active && vp->element) {
        params.elements={vp->element};
        params.kind=vp->edges ? ToolKind::Fillet : ToolKind::Shell;
        SendMessageW(item(Kind),CB_SETCURSEL,int(params.kind),0);
    }
    resetTool();
}

void Panel::resetTool() {
    updating=true;
    auto k=ToolKind(SendMessageW(item(Kind),CB_GETCURSEL,0,0));
    const bool mod=modifier(k), shell=k==ToolKind::Shell;
    const bool array=k==ToolKind::Circular || k==ToolKind::Linear;
    auto elements=params.elements;
    const bool retain=mod && modifier(params.kind) && shell==(params.kind==ToolKind::Shell);
    params={};
    params.kind=k;
    if (retain) params.elements=std::move(elements);
    waiting=mod && params.elements.empty();
    for (int i=Title;i<Last;++i) {
        bool show=true;
        if (i>=VectorLabel && i<=Z) show=!mod;
        if (i==AxisLabel || i==Axis) show=angular(k)||k==ToolKind::Mirror;
        if (i==ValueLabel || i==Value) show=angular(k)||mod;
        if (i==CountLabel || i==Count) show=array;
        if (i==Pick) show=mod;
        if (i==Keep) show=k==ToolKind::Mirror;
        ShowWindow(item(i),show ? SW_SHOW : SW_HIDE);
    }
    Point v{};
    if (k==ToolKind::Rotate) v=doc.get(active).solid.center();
    if (k==ToolKind::Copy || k==ToolKind::Linear) v.x=doc.get(active).solid.metrics().size_mm[0]+5;
    put(item(X),v.x); put(item(Y),v.y); put(item(Z),v.z);
    put(item(Value),mod ? 1 : k==ToolKind::Circular ? 90 : 0);
    put(item(Count),k==ToolKind::Circular ? 4 : 3);
    SendMessageW(item(Axis),CB_SETCURSEL,k==ToolKind::Mirror ? 0 : 2,0);
    CheckDlgButton(parent,Keep,BST_CHECKED);
    SetWindowTextW(item(VectorLabel),angular(k) ? ui::tr(L"轴上一点 X / Y / Z  (mm)") :
        k==ToolKind::Mirror ? ui::tr(L"平面上一点 X / Y / Z  (mm)") :
        array ? ui::tr(L"每步偏移 X / Y / Z  (mm)") : ui::tr(L"位移 X / Y / Z  (mm)"));
    SetWindowTextW(item(ValueLabel),k==ToolKind::Fillet ? ui::tr(L"圆角半径 (mm)") :
        k==ToolKind::Chamfer ? ui::tr(L"等距倒角 (mm)") : shell ? ui::tr(L"向内壁厚 (mm)") :
        array ? ui::tr(L"每步角度 (°)") : ui::tr(L"旋转角度 (°)"));
    const wchar_t* tips[]={
        ui::tr(L"拖动彩色箭头或输入位移。红、绿、蓝分别对应 X、Y、Z。"),
        ui::tr(L"选择轴向，拖动圆环或输入角度。默认经过包围盒中心。"),
        ui::tr(L"保留原件。拖动箭头或输入副本相对原件的位移。"),
        ui::tr(L"选择法向及平面上一点。例如 X 法向仅使用该点的 X 坐标。"),
        ui::tr(L"每个副本按同一向量递增。按 F 查看全部预览。"),
        ui::tr(L"绕指定轴按固定角度递增。完整一圈可用 360° 除以总数。"),
        ui::tr(L"在模型上选边。添加选择后再次点击同一条边可移除它。"),
        ui::tr(L"在模型上选边。添加选择后再次点击同一条边可移除它。"),
        ui::tr(L"点击要移除的开口面。其余表面向内偏移形成壁厚。")};
    SetWindowTextW(item(Description),tips[int(k)]);
    updating=false;
    preview();
}

bool Panel::previewBusy() const { return previewJob && previewJob->busy(); }
bool Panel::previewPending() const {
    return previewJob && previewKind!=PreviewKind::None && previewJob->busy();
}

void Panel::cancelPreview() {
    if (previewJob) previewJob->cancel();
    if (parent) KillTimer(parent,903);
    previewKind=PreviewKind::None;
    previewSequence=0;
}

void Panel::previewDelay(std::stop_token token) const {
    if (previewTestDelayMs<=0) return;
    auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(previewTestDelayMs);
    while (!token.stop_requested() && std::chrono::steady_clock::now()<until) Sleep(10);
}

void Panel::settlePreviewForTest() {
    for (int i=0;i<6000 && previewBusy();++i) {
        SendMessageW(parent,WM_TIMER,903,0);
        Sleep(2);
    }
    SendMessageW(parent,WM_TIMER,903,0);
}

void Panel::pollPreview() {
    if (!previewJob) return;
    PreviewOutcome outcome;
    if (!previewJob->poll(outcome)) {
        if (!previewJob->busy()) KillTimer(parent,903);
        return;
    }
    if (!previewJob->busy()) KillTimer(parent,903);
    if (outcome.sequence!=previewSequence || outcome.revision!=doc.revision()) {
        if (previewKind==PreviewKind::Tool && editing) {
            previewKind=PreviewKind::None;
            candidate.reset();
            EnableWindow(item(Commit),FALSE);
            vp->sync(doc,active,false);
            toolMessage(ui::tr(L"预览已过期，已丢弃。请重新调整参数。"));
        } else if (previewKind==PreviewKind::Sketch && drawing) {
            previewKind=PreviewKind::None;
            candidate.reset();
            updateSketchControls(true);
            SetWindowTextW(item(Feedback),ui::tr(L"预览已过期，已丢弃。请重新预览。"));
        } else previewKind=PreviewKind::None;
        return;
    }
    if (previewKind==PreviewKind::Tool) finishToolPreview(std::move(outcome));
    else if (previewKind==PreviewKind::Sketch) finishSketchPreview(std::move(outcome));
    else previewKind=PreviewKind::None;
}

void Panel::preview() {
    submitToolPreview();
}

void Panel::submitToolPreview() {
    KillTimer(parent,901);
    if (!editing || updating || vp->dragging) return;
    cancelPreview();
    candidate.reset();
    EnableWindow(item(Commit),FALSE);
    auto k=params.kind;
    if (waiting) {
        vp->sync(doc,active,false);
        vp->mode(k!=ToolKind::Shell);
        toolMessage(k==ToolKind::Shell ? ui::tr(L"请点击当前实体上的开口面。") : ui::tr(L"请点击当前实体上的一条边。"));
        return;
    }
    try {
        if (!modifier(k)) params.vector={readNumber(item(X)),readNumber(item(Y)),readNumber(item(Z))};
        params.axis=int(SendMessageW(item(Axis),CB_GETCURSEL,0,0));
        if (modifier(k) || angular(k)) params.value=readNumber(item(Value))*(angular(k)?rad:1.);
        if (k==ToolKind::Linear || k==ToolKind::Circular) {
            auto n=readNumber(item(Count));
            if (n!=std::floor(n)) throw std::invalid_argument("Invalid count");
            params.count=int(n);
        }
        params.keep=IsDlgButtonChecked(parent,Keep)==BST_CHECKED;
    } catch (const std::exception&) {
        vp->sync(doc,active,false);
        toolMessage(modifier(k) ? ui::tr(L"修饰失败。请减小尺寸或调整选择。原件未修改。") :
            ui::tr(L"参数无效。请检查数值、阵列总数和间距，避免角度重复。"));
        return;
    }
    previewKind=PreviewKind::Tool;
    previewRevision=doc.revision();
    auto base=doc;
    auto submitted=params;
    int target=active;
    toolMessage(ui::tr(L"正在计算预览…"));
    try {
        previewSequence=previewJob->submit(previewRevision,
            [this,base=std::move(base),target,submitted](std::stop_token token) mutable {
                PreviewResult result;
                try {
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    previewDelay(token);
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    auto next=base;
                    result.resultId=next.apply(target,submitted);
                    previewDelay(token);
                    if (token.stop_requested()) { result.error="cancelled"; return result; }
                    result.document=std::move(next);
                } catch (const std::exception& error) {
                    result.error=error.what();
                }
                return result;
            });
        SetTimer(parent,903,20,nullptr);
    } catch (const std::exception&) {
        previewKind=PreviewKind::None;
        vp->sync(doc,active,false);
        toolMessage(ui::tr(L"无法启动预览计算，请重试。"));
    }
}

void Panel::finishToolPreview(PreviewOutcome&& outcome) {
    if (!editing || previewKind!=PreviewKind::Tool) return;
    previewKind=PreviewKind::None;
    candidate.reset();
    EnableWindow(item(Commit),FALSE);
    if (outcome.revision!=doc.revision() || !outcome.result.ok() || !outcome.result.document) {
        vp->sync(doc,active,false);
        toolMessage(modifier(params.kind) ? ui::tr(L"修饰失败。请减小尺寸或调整选择。原件未修改。") :
            ui::tr(L"参数无效。请检查数值、阵列总数和间距，避免角度重复。"));
        InvalidateRect(parent,nullptr,false);
        return;
    }
    auto next=std::move(*outcome.result.document);
    resultId=outcome.result.resultId;
    auto k=params.kind;
    vp->sync(next,resultId,false);
    if (k==ToolKind::Move || k==ToolKind::Copy || k==ToolKind::Rotate) {
        bool rotate=k==ToolKind::Rotate;
        vp->gizmo(resultId,rotate ? params.vector : next.get(resultId).solid.center(),rotate?params.axis:-1);
    }
    auto message=modifier(k) ? ui::fmt(L"已选 {} 项  ·  结果体积 {:.3f} mm³",params.elements.size(),
        next.get(active).solid.metrics().volume_mm3) : std::wstring(ui::tr(L"实时预览中，确认后写入工程。"));
    toolMessage(message.c_str());
    candidate=std::move(next);
    EnableWindow(item(Commit),TRUE);
    InvalidateRect(parent,nullptr,false);
}

void Panel::finishTool(bool apply) {
    if (!editing) return;
    cancelPreview();
    KillTimer(parent,901);
    if (apply && !candidate) return;
    if (vp->dragging) { vp->stopDrag(); ReleaseCapture(); }
    if (apply) {
        try {
            const int result=doc.applyToolFeature(active,params);
            active=result;
            resultId=result;
            status(true);
        } catch (const std::exception& error) {
            SetWindowTextW(item(Feedback),ui::fmt(
                L"无法应用工具：{}。当前文档未改变；可调整后重试或取消。",widenAscii(error.what())).c_str());
            return;
        }
    }
    candidate.reset();
    editing=false;
    for (int i=Title;i<Last;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    clearNote();
    refresh(apply);
    SetFocus(parent);
}

void Panel::toolCommand(int id,int code) {
    if (updating || vp->dragging) return;
    if (id==Cancel && code==BN_CLICKED) { finishTool(false); return; }
    if (id==Commit && code==BN_CLICKED) { finishTool(true); return; }
    if (id==Kind && code==CBN_SELCHANGE) { resetTool(); return; }
    if (id==Pick && code==BN_CLICKED) { waiting=true; preview(); return; }
    if ((id==Axis && code==CBN_SELCHANGE) || (id==Keep && code==BN_CLICKED)) { preview(); return; }
    if (code==EN_CHANGE && id>=X && id<=Count) {
        cancelPreview();
        candidate.reset();
        EnableWindow(item(Commit),FALSE);
        SetTimer(parent,901,120,nullptr);
    }
}

void Panel::toolClick(HWND canvas,int x,int y) {
    if (waiting) {
        vp->pick(x,y);
        if (vp->pickedId!=active || !vp->element) { toolMessage(ui::tr(L"请在当前目标实体上选择。")); return; }
        auto& ids=params.elements;
        if (!std::erase(ids,vp->element)) ids.push_back(vp->element);
        waiting=ids.empty();
        preview();
    } else if (candidate && vp->startDrag(x,y)) {
        SetCapture(canvas);
        EnableWindow(item(Commit),FALSE);
    }
}

void Panel::toolDrag(int x,int y) {
    auto tr=vp->dragTo(x,y);
    updating=true;
    if (params.kind==ToolKind::Rotate) {
        int i=(params.axis+1)%3+1,j=(params.axis+2)%3+1;
        put(item(Value),(params.value+std::atan2(tr.Value(j,i),tr.Value(i,i)))/rad);
    } else {
        auto d=tr.TranslationPart();
        put(item(X),params.vector.x+d.X());
        put(item(Y),params.vector.y+d.Y());
        put(item(Z),params.vector.z+d.Z());
    }
    updating=false;
}
void Panel::toolbarMouseUp() {
    vp->stopDrag();
    preview();
}

void Panel::verifyTools(HWND canvas,std::ostream& log) {
    auto check=[&](bool ok,const char* msg) {
        if (!ok) throw std::runtime_error(msg);
        log<<"PASS "<<msg<<std::endl;
    };
    auto select=[&](ToolKind kind) {
        SendMessageW(item(Kind),CB_SETCURSEL,int(kind),0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(Kind,CBN_SELCHANGE),LPARAM(item(Kind)));
        settlePreviewForTest();
    };
    auto mouse=[&](UINT msg,int x,int y) { SendMessageW(canvas,msg,0,MAKELPARAM(x,y)); };
    Document fixture;
    int id=fixture.add(L"测试件",Solid::box(20,16,12));
    load(std::move(fixture),{});
    beginTool();
    settlePreviewForTest();
    auto v=vp->view;
    check(candidate && v->Dump("gizmo.png"),"gizmo preview");
    mouse(WM_LBUTTONDOWN,5,5);
    check(!vp->dragging,"empty viewport click");
    int u,t;
    v->Convert(10.,8.,6.,u,t);
    auto drag=[&](int axis) {
        for (int y=t-116;y<=t+116;y+=4)
            for (int x=u-116;x<=u+116;x+=4) {
                if (vp->handleAxis(x,y)!=axis) continue;
                mouse(WM_LBUTTONDOWN,x,y);
                if (!vp->dragging) continue;
                mouse(WM_MOUSEMOVE,x+40,y+15);
                mouse(WM_LBUTTONUP,x+40,y+15);
                settlePreviewForTest();
                return true;
            }
        return false;
    };
    check(drag(0) && candidate && std::abs(candidate->get(id).solid.center().x-10)>0.01,
          "drag X");
    check(!dirty && doc.get(id).solid.center().x==10,"non-destructive preview");
    select(ToolKind::Rotate);
    check(v->Dump("rotation.png") && drag(2) && candidate && std::abs(params.value)>0.001,"drag Z rotation");
    select(ToolKind::Mirror);
    check(candidate && candidate->bodies().size()==2 &&
          candidate->get(resultId).solid.center().x<0,"mirror original retained");
    select(ToolKind::Copy);
    check(candidate && candidate->bodies().size()==2 &&
          candidate->get(resultId).solid.center().x>30,"offset copy");
    select(ToolKind::Circular);
    put(item(X),-15);
    SendMessageW(parent,WM_TIMER,901,0);
    settlePreviewForTest();
    vp->fit();
    check(candidate && candidate->bodies().size()==4 && v->Dump("circular.png"),"circular preview");
    finishTool(false);
    check(!dirty && doc.get(id).solid.center().x==10,"cancel");
    beginTool();
    settlePreviewForTest();
    select(ToolKind::Linear);
    put(item(Count),4);
    SendMessageW(parent,WM_TIMER,901,0);
    settlePreviewForTest();
    check(candidate && candidate->bodies().size()==4,"live pattern");
    vp->fit();
    check(v->Dump("array.png"),"array image");
    SendMessageW(item(Commit),BM_CLICK,0,0);
    check(!editing && dirty && doc.bodies().size()==4,"apply preview");
    doc.undo();
    active=id;
    refresh(true);
    vp->home(true);
    for (auto k : {ToolKind::Fillet,ToolKind::Chamfer,ToolKind::Shell}) {
        beginTool();
        settlePreviewForTest();
        select(k);
        v->Convert(10.,k==ToolKind::Shell?8.:0.,12.,u,t);
        mouse(WM_LBUTTONDOWN,u,t);
        settlePreviewForTest();
        check(candidate && candidate->get(id).solid.metrics().volume_mm3<3840,
              k==ToolKind::Fillet?"picked fillet":k==ToolKind::Chamfer?"picked chamfer":"picked shell");
        if (k==ToolKind::Fillet) {
            SendMessageW(item(Pick),BM_CLICK,0,0);
            v->Convert(10.,16.,12.,u,t);
            mouse(WM_LBUTTONDOWN,u,t);
            settlePreviewForTest();
            check(candidate && params.elements.size()==2,"second edge");
            put(item(Value),1000);
            SendMessageW(parent,WM_TIMER,901,0);
            settlePreviewForTest();
            check(!candidate && !IsWindowEnabled(item(Commit)) &&
                  std::abs(doc.get(id).solid.metrics().volume_mm3-3840)<1e-6,"reject oversized fillet");
            put(item(Value),3);
            SendMessageW(parent,WM_TIMER,901,0);
            settlePreviewForTest();
            check(candidate && v->Dump("fillet.png"),"correct fillet input");
        }
        if (k==ToolKind::Shell) { vp->home(); check(v->Dump("shell.png"),"shell image"); }
        finishTool(false);
    }

    // Asynchronous previews: newest request wins; a changed document revision
    // discards an older result; cancel abandons in-flight work.
    load({},{});
    id=doc.add(L"异步件",Solid::box(20,16,12));
    active=id;
    refresh(true);
    previewTestDelayMs=250;
    beginTool();
    check(previewBusy() && !candidate && !IsWindowEnabled(item(Commit)),
          "S5 tool preview computes off the UI thread and disables confirmation");
    Sleep(30);
    put(item(X),50);
    SendMessageW(parent,WM_TIMER,901,0);
    settlePreviewForTest();
    check(candidate && std::abs(candidate->get(id).solid.center().x-60)<0.01,
          "S5 newest tool preview wins and older result is discarded");
    put(item(X),100);
    SendMessageW(parent,WM_TIMER,901,0);
    Sleep(30);
    doc.rename(id,L"变更后");
    settlePreviewForTest();
    check(!candidate && !IsWindowEnabled(item(Commit)) && editing,
          "S5 preview result from an older document revision is discarded");
    finishTool(false);
    check(!editing && doc.get(id).name==L"变更后" && doc.bodies().size()==1,
          "S5 cancelling after a stale preview leaves the document intact");
    beginTool();
    put(item(X),30);
    SendMessageW(parent,WM_TIMER,901,0);
    Sleep(30);
    put(item(X),70);
    Sleep(320);
    SendMessageW(parent,WM_TIMER,903,0);
    check(!candidate && !IsWindowEnabled(item(Commit)) && editing,
          "S5 parameter change invalidates an in-flight preview before debounce");
    SendMessageW(parent,WM_TIMER,901,0);
    settlePreviewForTest();
    check(candidate && std::abs(candidate->get(id).solid.center().x-80)<0.01,
          "S5 debounced latest parameters produce the next preview");
    finishTool(false);
    previewTestDelayMs=0;
    settlePreviewForTest();
}
