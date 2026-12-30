// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <cmath>
#include <format>
#include <ostream>
#include <numbers>
#include <stdexcept>

namespace {
enum Control {
    Kind=101, D1,D2,D3, L1,L2,L3, Anchor, PosX,PosY,PosZ, CreateBody,
    Objects, Name, Rename, Toggle, Isolate, DeleteBody, Tool, Operation, Keep, Apply,
    Undo, Redo, Info, Note, EditSketch, CopySketch
};
const wchar_t* kinds[] = {L"长方体",L"圆柱体",L"球体"};
int selected(HWND h) { return int(SendMessageW(h,CB_GETCURSEL,0,0)); }
void select(HWND h,int n) { SendMessageW(h,CB_SETCURSEL,n,0); }
void append(HWND h,const wchar_t* label) { SendMessageW(h,CB_ADDSTRING,0,LPARAM(label)); }
std::wstring read(HWND h) {
    wchar_t buffer[128]{};
    GetWindowTextW(h,buffer,128);
    return buffer;
}
double number(HWND edit,bool size) {
    auto s = read(edit);
    wchar_t* end{};
    double d = std::wcstod(s.c_str(),&end);
    if (end == s.c_str() || *end || !std::isfinite(d) || std::abs(d)>100000 || (size && d<0.001)) {
        SetFocus(edit);
        SendMessageW(edit,EM_SETSEL,0,-1);
        throw std::invalid_argument("Invalid field");
    }
    return d;
}
}

void Panel::init(HWND frame, Viewport& viewport) {
    parent = frame;
    vp = &viewport;
    previewJob = std::make_unique<rad3d::PreviewJob>();
    // English labels are longer; 14 px keeps them inside the 292 px panel.
    // Chinese keeps the original 15 px.
    const int panelFont=rad3d::i18n::language()==rad3d::i18n::Language::English ? 14 : 15;
    font = CreateFontW(-panelFont,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    auto control = [&](int id, LPCWSTR type, LPCWSTR text, int x,int y,int w,int h,DWORD style) {
        auto child = CreateWindowExW(0,type,text,WS_CHILD|WS_VISIBLE|style,x,60+y,w,h,
            parent,HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!child) throw std::runtime_error("Cannot create panel");
        SendMessageW(child,WM_SETFONT,WPARAM(font),TRUE);
        if (type == std::wstring_view(L"EDIT")) SendMessageW(child,EM_SETLIMITTEXT,48,0);
    };
    auto label = [&](int id,LPCWSTR s,int x,int y,int w) {
        control(id,L"STATIC",s,x,y,w,22,SS_CENTERIMAGE|SS_NOPREFIX);
    };
    auto btn = [&](int id,LPCWSTR s,int x,int y,int w) {
        control(id,L"BUTTON",s,x,y,w,29,WS_TABSTOP);
    };
    auto combo = [&](int id,int x,int y,int w) {
        control(id,L"COMBOBOX",L"",x,y,w,220,WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);
    };
    auto edit = [&](int id,LPCWSTR s,int x,int y,int w) {
        control(id,L"EDIT",s,x,y,w,25,WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP);
    };
    label(-1,ui::tr(L"创建实体  ·  mm"),14,4,130);
    combo(Kind,150,3,128);
    for (auto s : kinds) append(item(Kind),ui::tr(s));
    select(item(Kind),0);
    for (int i=0;i<3;++i) {
        label(L1+i,L"",14+90*i,33,84);
        edit(D1+i,L"",14+90*i,57,83);
    }
    label(Anchor,L"",14,87,264);
    for (int i=0;i<3;++i) edit(PosX+i,L"0",14+90*i,111,83);
    btn(CreateBody,ui::tr(L"创建实体"),14,144,264);
    label(-1,ui::tr(L"对象列表"),14,184,70);
    // "Edit sketch" / "Copy sketch" are wider than the Chinese captions.
    btn(EditSketch,ui::tr(L"编辑草图"),88,179,90);
    btn(CopySketch,ui::tr(L"复制草图"),182,179,96);
    control(Objects,L"LISTBOX",L"",14,211,264,85,WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT);
    edit(Name,L"",14,301,177);
    btn(Rename,ui::tr(L"重命名"),197,299,81);
    // The Isolate button also shows "Restore visibility"; give it the room.
    btn(Isolate,ui::tr(L"隔离"),14,334,122);
    btn(Toggle,ui::tr(L"隐藏"),140,334,66);
    btn(DeleteBody,ui::tr(L"删除"),210,334,68);
    label(Info,L"",14,368,264);
    label(-1,ui::tr(L"布尔运算  /  工具体 B"),14,401,264);
    combo(Tool,14,426,264);
    combo(Operation,14,458,132);
    for (auto s : {L"并集 A ∪ B",L"差集 A − B",L"交集 A ∩ B"}) append(item(Operation),ui::tr(s));
    select(item(Operation),1);
    control(Keep,L"BUTTON",ui::tr(L"保留工具体"),148,457,132,25,BS_AUTOCHECKBOX|WS_TABSTOP);
    btn(Apply,ui::tr(L"执行布尔运算"),14,490,264);
    btn(Undo,ui::tr(L"撤销"),14,531,128);
    btn(Redo,ui::tr(L"重做"),150,531,128);
    control(Note,L"STATIC",L"",14,568,265,46,SS_NOPREFIX);
    fields();
    initTools();
    initSketch();
    initProjects();
    initMeasure();
    initFeatures();
    initAppearance();
    initAdvanced();
    active = doc.add(ui::tr(L"安装板"),rad3d::Solid::mounting_plate());
    status(false);
    refresh(true);
}

Panel::~Panel() {
    releaseProjectThumbnail();
    if (previewJob) previewJob->cancel();
    previewJob.reset();
    if (font) DeleteObject(font);
}

void Panel::fields() {
    const int k = selected(item(Kind));
    const wchar_t* names[][3] = {{L"长 X",L"宽 Y",L"高 Z"},{L"半径",L"高 Z",L""},{L"半径",L"",L""}};
    const wchar_t* values[][3] = {{L"40",L"30",L"20"},{L"8",L"30",L""},{L"15",L"",L""}};
    for (int i=0;i<3;++i) {
        SetWindowTextW(item(L1+i),ui::tr(names[k][i]));
        SetWindowTextW(item(D1+i),values[k][i]);
        EnableWindow(item(D1+i),i<3-k);
    }
    SetWindowTextW(item(Anchor),k==0 ? ui::tr(L"最小角点   X / Y / Z") : k==1 ? ui::tr(L"底面圆心   X / Y / Z") : ui::tr(L"球心   X / Y / Z"));
}

void Panel::addBody() {
    const int k = selected(item(Kind));
    rad3d::Point p{number(item(PosX),false),number(item(PosY),false),number(item(PosZ),false)};
    const auto a = number(item(D1),true);
    const auto b = k<2 ? number(item(D2),true) : 0.;
    using rad3d::Solid;
    auto shape = k==0 ? Solid::box(a,b,number(item(D3),true),p) :
                 k==1 ? Solid::cylinder(a,b,p) : Solid::sphere(a,p);
    active = doc.add(ui::tr(kinds[k]),std::move(shape));
}

void Panel::operands(int previous) {
    auto tool = item(Tool);
    SendMessageW(tool,CB_RESETCONTENT,0,0);
    int row=0, chosen=0;
    for (const auto& b : doc.bodies()) {
        if (b.id == active || !b.visible || b.solid.isMesh()) continue;
        append(tool,std::format(L"#{}  {}",b.id,b.name).c_str());
        SendMessageW(tool,CB_SETITEMDATA,row,b.id);
        if (b.id == previous) chosen=row;
        ++row;
    }
    select(tool,chosen);
    EnableWindow(item(Apply),active && doc.get(active).visible && !doc.get(active).solid.isMesh() && row>0);
}

void Panel::choose(int id) {
    selectedSketch=0;
    EnableWindow(item(EditSketch),FALSE);
    EnableWindow(item(CopySketch),FALSE);
    auto tool = item(Tool);
    int prev = int(SendMessageW(tool,CB_GETITEMDATA,selected(tool),0));
    if (prev == id) prev=active;
    active=id;
    auto& bodies = doc.bodies();
    auto it = std::ranges::find(bodies,active,&rad3d::Body::id);
    if (it==bodies.end()) active=0;
    SendMessageW(item(Objects),LB_SETCURSEL,active ? int(it-bodies.begin()) : -1,0);
    for (int c : {Name,Rename,Toggle,Isolate,DeleteBody}) EnableWindow(item(c),active!=0);
    SetWindowTextW(item(Name),active ? it->name.c_str() : L"");
    SetWindowTextW(item(Toggle),active && !it->visible ? ui::tr(L"显示") : ui::tr(L"隐藏"));
    SetWindowTextW(item(Isolate),isolated && isolateKind==1 && isolateId==active ? ui::tr(L"还原显示") : ui::tr(L"隔离"));
    if (active && it->solid.isMesh()) {
        SetWindowTextW(item(Info),ui::fmt(L"参考网格   ·   {} 个三角形",it->solid.triangles()).c_str());
    } else if (active) {
        auto m = it->solid.metrics();
        SetWindowTextW(item(Info),ui::fmt(L"{} 个实体   ·   {:.3f} mm³",m.solid_count,m.volume_mm3).c_str());
    } else SetWindowTextW(item(Info),ui::tr(L"尚无实体"));
    operands(prev);
    vp->focus(active);
}

void Panel::chooseSketch(int id) {
    const auto& s=doc.sketch(id);
    selectedSketch=id;
    auto row=std::ranges::find(doc.sketches(),id,&rad3d::Sketch::id)-doc.sketches().begin();
    SendMessageW(item(Objects),LB_SETCURSEL,doc.bodies().size()+row,0);
    for (int c:{EditSketch,CopySketch,Name,Rename,Toggle,Isolate,DeleteBody}) EnableWindow(item(c),TRUE);
    EnableWindow(item(Apply),FALSE);
    SetWindowTextW(item(Name),s.name.c_str());
    SetWindowTextW(item(Toggle),s.visible?ui::tr(L"隐藏"):ui::tr(L"显示"));
    SetWindowTextW(item(Isolate),isolated && isolateKind==2 && isolateId==id ? ui::tr(L"还原显示") : ui::tr(L"隔离"));
    size_t elements=0;
    for (const auto& p:s.profiles) elements+=p.radius?1:p.chain.size();
    SetWindowTextW(item(Info),ui::fmt(L"草图 S{}  ·  {} 个图元  ·  {} 条约束",
        id,elements,s.constraints.size()).c_str());
    vp->focus(0);
    vp->markSketch(id);
}

void Panel::resetIsolation() {
    isolated=false;
    isolateKind=0;
    isolateId=0;
    isolateBodies.clear();
    isolateSketches.clear();
}

void Panel::restoreIsolation() {
    if (!isolated) return;
    auto savedBodies=isolateBodies, savedSketches=isolateSketches;
    int kind=isolateKind, id=isolateId;
    auto before=doc.revision();
    doc.setVisibilities(savedBodies,savedSketches);
    resetIsolation();
    if (doc.revision()!=before) status(true);
    refresh(true);
    if (kind==2) chooseSketch(id);
    SetWindowTextW(item(Note),ui::tr(L"已恢复隔离前的对象显隐。"));
}

void Panel::isolateCurrent() {
    if (!selectedSketch && !active) return;
    bool sketchSelected=selectedSketch!=0;
    if (isolated && ((selectedSketch && isolateKind==2 && isolateId==selectedSketch) ||
                     (!selectedSketch && isolateKind==1 && isolateId==active))) {
        restoreIsolation();
        return;
    }
    if (!isolated) {
        isolateBodies.clear();
        isolateSketches.clear();
        for (const auto& b:doc.bodies()) if (b.visible) isolateBodies.push_back(b.id);
        for (const auto& s:doc.sketches()) if (s.visible) isolateSketches.push_back(s.id);
    }
    auto before=doc.revision();
    if (sketchSelected) {
        isolateKind=2; isolateId=selectedSketch;
        doc.setVisibilities({}, {selectedSketch});
    } else {
        isolateKind=1; isolateId=active;
        doc.setVisibilities({active}, {});
    }
    isolated=true;
    if (doc.revision()!=before) status(true);
    refresh(true);
    if (sketchSelected) chooseSketch(isolateId);
    SetWindowTextW(item(Note),ui::tr(L"已隔离所选对象；再次点击“还原显示”可恢复隔离前的显隐。"));
}

void Panel::refresh(bool fit) {
    auto list=item(Objects);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    for (const auto& b : doc.bodies()) {
        auto row=ui::fmt(L"#{}  {}{}{}",b.id,b.visible ? L"" : ui::tr(L"[隐藏]  "),b.solid.isMesh() ? ui::tr(L"[网格] ") : L"",b.name);
        SendMessageW(list,LB_ADDSTRING,0,LPARAM(row.c_str()));
    }
    for (const auto& s:doc.sketches()) {
        auto row=ui::fmt(L"S{}  {}{}",s.id,s.visible ? L"" : ui::tr(L"[隐藏]  "),s.name);
        SendMessageW(list,LB_ADDSTRING,0,LPARAM(row.c_str()));
    }
    const auto& bodies=doc.bodies();
    if (std::ranges::find(bodies,active,&rad3d::Body::id)==bodies.end()) {
        auto visible=std::find_if(bodies.rbegin(),bodies.rend(),[](const auto& b){ return b.visible; });
        active=visible!=bodies.rend() ? visible->id : bodies.empty() ? 0 : bodies.back().id;
    }
    EnableWindow(item(Undo),doc.canUndo());
    EnableWindow(item(Redo),doc.canRedo());
    vp->sync(doc,active,fit);
    choose(active);
    InvalidateRect(parent,nullptr,false);
}

void Panel::clearNote() { SetWindowTextW(item(Note),L""); }
void Panel::setNote(const wchar_t* text) { SetWindowTextW(item(Note),text); }

void Panel::command(int id,int code) {
    if (id==Objects && code==LBN_DBLCLK && selectedSketch) { beginSketch(selectedSketch); return; }
    if (id==Kind && code==CBN_SELCHANGE) { fields(); return; }
    if (id==Objects && code==LBN_SELCHANGE) {
        int i=int(SendMessageW(item(Objects),LB_GETCURSEL,0,0));
        if (i>=0) {
            vp->clear();
            if (size_t(i)<doc.bodies().size()) choose(doc.bodies().at(i).id);
            else chooseSketch(doc.sketches().at(i-doc.bodies().size()).id);
            SetWindowTextW(item(Note),L"");
            InvalidateRect(parent,nullptr,false);
        }
        return;
    }
    if (code!=BN_CLICKED) return;
    try {
        if (selectedSketch && (id==EditSketch || id==CopySketch || id==Rename || id==Toggle || id==DeleteBody)) {
            if (id==EditSketch) { beginSketch(selectedSketch); return; }
            auto s=doc.sketch(selectedSketch);
            int keep=s.id;
            if (id==CopySketch) keep=doc.copySketch(s.id);
            else if (id==DeleteBody) {resetIsolation(); doc.removeSketch(s.id); keep=0;}
            else {
                if (id==Rename) s.name=read(item(Name));
                else {resetIsolation(); s.visible=!s.visible;}
                doc.putSketch(s);
            }
            refresh(id==Toggle);
            if (keep) chooseSketch(keep);
            status(true);
            clearNote();
            SetFocus(parent);
            return;
        }
        if (id==Isolate) { isolateCurrent(); return; }
        switch (id) {
        case CreateBody: resetIsolation(); addBody(); break;
        case Rename: doc.rename(active,read(item(Name))); break;
        case Toggle: resetIsolation(); doc.toggle(active); break;
        case DeleteBody: resetIsolation(); doc.remove(active); break;
        case Undo: case Redo: {
            resetIsolation();
            const auto previous=doc.bodies();
            if (id==Undo) doc.undo();
            else doc.redo();
            for (const auto& body : doc.bodies()) {
                if (body.visible && std::ranges::find(previous,body.id,&rad3d::Body::id)==previous.end())
                    active=body.id;
            }
            break;
        }
        case Apply: {
            resetIsolation();
            auto h=item(Tool);
            int b=int(SendMessageW(h,CB_GETITEMDATA,selected(h),0));
            doc.combine(active,b,static_cast<rad3d::BooleanOp>(selected(item(Operation))),
                        IsDlgButtonChecked(parent,Keep)==BST_CHECKED);
            break;
        }
        default: return;
        }
    } catch(const std::exception&) {
        SetWindowTextW(item(Note),id==Apply ? ui::tr(L"运算失败或结果为空，请检查位置和顺序。原对象已保留。") :
            id==Rename ? ui::tr(L"请输入有效名称。") : ui::tr(L"请检查尺寸与位置。尺寸范围为 0.001 至 100000 mm。"));
        return;
    }
    status(true);
    refresh(id==CreateBody || id==Apply || id==Undo || id==Redo || id==Toggle);
    SetWindowTextW(item(Note),id==Apply && IsDlgButtonChecked(parent,Keep) ?
        ui::tr(L"结果已更新。保留的工具体已隐藏。") : L"");
    SetFocus(parent);
}

void Panel::verifySketchList(std::ostream& log) {
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto pick=[&] {
        SendMessageW(item(Objects),LB_SETCURSEL,0,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(Objects,LBN_SELCHANGE),LPARAM(item(Objects)));
    };
    pick();
    press(CopySketch);
    SetWindowTextW(item(Name),L"独立副本");
    press(Rename);
    press(Toggle);
    if (doc.sketch(2).visible || doc.sketch(2).name!=L"独立副本") throw std::runtime_error("sketch list");
    press(DeleteBody);
    press(Undo);
    if (doc.sketches().size()!=2) throw std::runtime_error("undo remove sketch");
    press(Redo);
    if (doc.sketches().size()!=1) throw std::runtime_error("redo remove sketch");
    log<<"PASS list copy rename visibility delete undo redo"<<std::endl;
    pick();
    press(EditSketch);
}

void Panel::verify(std::ostream& log) {
    auto check = [&](bool ok,const char* test) {
        if (!ok) throw std::runtime_error(test);
        log << "PASS " << test << std::endl;
    };
    auto press = [&](int control) { SendMessageW(item(control),BM_CLICK,0,0); };
    auto kind = [&](int i) {
        select(item(Kind),i);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(Kind,CBN_SELCHANGE),LPARAM(item(Kind)));
    };
    auto target = [&](int i) {
        SendMessageW(item(Objects),LB_SETCURSEL,i,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(Objects,LBN_SELCHANGE),LPARAM(item(Objects)));
    };
    press(Toggle);
    check(!doc.get(1).visible,"hide sample");
    SetWindowTextW(item(D1),L"-7");
    press(CreateBody);
    check(doc.bodies().size()==1 && !read(item(Note)).empty(),"reject invalid size");
    SetWindowTextW(item(D1),L"40.5");
    press(CreateBody);
    check(std::abs(doc.get(active).solid.metrics().volume_mm3-24300)<1e-5,"box decimal input");
    SetWindowTextW(item(Name),L"测试底座");
    press(Rename);
    check(doc.get(active).name==L"测试底座","rename");
    kind(1);
    SetWindowTextW(item(PosX),L"20");
    SetWindowTextW(item(PosY),L"15");
    SetWindowTextW(item(PosZ),L"-5");
    press(CreateBody);
    check(doc.bodies().size()==3,"cylinder");
    target(1);
    press(Keep);
    for (int i : {0,2,1}) {
        select(item(Operation),i);
        press(Apply);
        double volume=doc.get(active).solid.metrics().volume_mm3;
        double expected=i==0 ? 24300+640*std::numbers::pi :
                        i==2 ? 1280*std::numbers::pi : 24300-1280*std::numbers::pi;
        log << "volume_mm3 " << volume << ' ';
        check(std::abs(volume-expected)<1e-5 && !doc.get(3).visible,
              i==0 ? "fuse + keep" : i==2 ? "common + keep" : "cut + keep");
        if (i!=1) press(Undo);
    }
    kind(2);
    SetWindowTextW(item(PosX),L"64");
    SetWindowTextW(item(PosZ),L"15");
    press(CreateBody);
    check(doc.bodies().size()==4,"sphere");
    select(item(Operation),2);
    press(Apply);
    check(!read(item(Note)).empty() && doc.bodies().size()==4 && doc.get(2).visible,"empty common rollback");
    press(DeleteBody);
    check(doc.bodies().size()==3,"delete");
    press(Undo);
    press(Redo);
    press(Undo);
    check(doc.bodies().size()==4 && active==4,"restore and select");
}
