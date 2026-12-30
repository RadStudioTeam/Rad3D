// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <format>
#include <ostream>
#include <stdexcept>
#include <string>

namespace {
using namespace rad3d;
enum AdvancedControl {
    AdvancedHeading=900, AdvancedKindLabel, AdvancedKind,
    AdvancedSectionLabel, AdvancedSection, AdvancedSecondLabel, AdvancedSecond,
    AdvancedHint, AdvancedPreview, AdvancedApply, AdvancedFeedback, AdvancedBack, AdvancedEnd
};
std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    if (n<=0) return std::wstring(s.begin(),s.end());
    std::wstring out(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n);
    return out;
}
int comboData(HWND box) {
    int index=int(SendMessageW(box,CB_GETCURSEL,0,0));
    if (index<0) return 0;
    return int(SendMessageW(box,CB_GETITEMDATA,index,0));
}
}

std::wstring Panel::advancedName() const {
    return advancedKind==0?ui::tr(L"放样体"):ui::tr(L"扫掠体");
}

std::wstring Panel::advancedIssueText(const AdvancedOutcome& outcome) const {
    std::wstring text;
    switch (outcome.issue) {
    case AdvancedIssue::None: text=ui::tr(L"没有可用结果"); break;
    case AdvancedIssue::EmptySketch: text=ui::tr(L"草图内容为空"); break;
    case AdvancedIssue::InvalidSection:
        text=ui::tr(L"截面无效：需要单一闭合轮廓（圆或闭合链，不含内孔/自交）");
        if (outcome.contour>0) text+=ui::fmt(L"（草图轮廓 {}）",outcome.contour);
        break;
    case AdvancedIssue::InvalidPath:
        text=ui::tr(L"路径无效：需要单一连续链（直线/圆弧）");
        if (outcome.contour>0) text+=ui::fmt(L"（草图轮廓 {}）",outcome.contour);
        break;
    case AdvancedIssue::PathDiscontinuous:
        text=ui::tr(L"路径不连续");
        if (outcome.edge>0) text+=ui::fmt(L"：第 {} 段边处断开",outcome.edge);
        if (outcome.contour>0) text+=ui::fmt(L"（草图轮廓 {}）",outcome.contour);
        text+=ui::tr(L"；请修改路径草图使其首尾相接");
        break;
    case AdvancedIssue::Orientation:
        text=ui::tr(L"截面方向不兼容：请调整截面草图朝向或顺序");
        if (outcome.contour>0) text+=ui::fmt(L"（轮廓 {}）",outcome.contour);
        break;
    case AdvancedIssue::KernelFailure:
        text=ui::tr(L"几何内核构建失败");
        break;
    }
    if (!outcome.message.empty()) text+=ui::tr(L"：")+fromUtf8(outcome.message);
    return text;
}

void Panel::initAdvanced() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create advanced controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
        return c;
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=22,DWORD flags=SS_NOPREFIX) {
        return make(id,L"STATIC",s,14,y,264,h,flags|SS_LEFT);
    };
    label(AdvancedHeading,ui::tr(L"放样与扫掠  ·  两截面成型 / 单路径扫掠"),4,44);
    label(AdvancedKindLabel,ui::tr(L"成型方式"),54,20);
    make(AdvancedKind,L"COMBOBOX",L"",14,76,264,120,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    SendMessageW(item(AdvancedKind),CB_ADDSTRING,0,LPARAM(ui::tr(L"两截面放样（截面 A → 截面 B）")));
    SendMessageW(item(AdvancedKind),CB_ADDSTRING,0,LPARAM(ui::tr(L"单路径扫掠（截面沿路径）")));
    label(AdvancedSectionLabel,ui::tr(L"截面 A 草图"),106,20);
    make(AdvancedSection,L"COMBOBOX",L"",14,128,264,160,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    label(AdvancedSecondLabel,ui::tr(L"截面 B 草图"),158,20);
    make(AdvancedSecond,L"COMBOBOX",L"",14,180,264,160,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    label(AdvancedHint,L"",214,120);
    make(AdvancedPreview,L"BUTTON",ui::tr(L"预览成型"),14,344,116,30,WS_TABSTOP);
    make(AdvancedApply,L"BUTTON",ui::tr(L"应用为新体"),136,344,142,30,WS_TABSTOP);
    label(AdvancedFeedback,L"",384,186);
    make(AdvancedBack,L"BUTTON",ui::tr(L"返回工作区  Esc"),14,576,264,32,WS_TABSTOP);
    for (int i=AdvancedHeading;i<AdvancedEnd;++i) ShowWindow(item(i),SW_HIDE);
}

void Panel::refreshAdvancedPage() {
    if (!advancedMode) return;
    const bool loftKind=advancedKind==0;
    SendMessageW(item(AdvancedKind),CB_SETCURSEL,advancedKind,0);
    SetWindowTextW(item(AdvancedSectionLabel),loftKind?ui::tr(L"截面 A 草图（下方预览为起点）"):ui::tr(L"截面草图（单一闭合轮廓）"));
    SetWindowTextW(item(AdvancedSecondLabel),loftKind?ui::tr(L"截面 B 草图（下方预览为终点）"):ui::tr(L"路径草图（单一连续直线/圆弧链）"));
    SetWindowTextW(item(AdvancedHint),loftKind?
        ui::tr(L"两截面放样：从两个已保存草图各取一个闭合轮廓（圆或闭合链），截面可在不同平面与尺寸。预览后确认写入新体；失败显示原因。"):
        ui::tr(L"单路径扫掠：截面须为单一闭合轮廓；路径须为单一连续草图（直线/圆弧，开放或闭合）。路径断开时提示具体段号；预览后确认写入新体。"));
    auto section=item(AdvancedSection), second=item(AdvancedSecond);
    int keepA=comboData(section), keepB=comboData(second);
    SendMessageW(section,CB_RESETCONTENT,0,0);
    SendMessageW(second,CB_RESETCONTENT,0,0);
    for (const auto& s:doc.sketches()) {
        auto text=std::format(L"#{}  {}",s.id,s.name);
        int index=int(SendMessageW(section,CB_ADDSTRING,0,LPARAM(text.c_str())));
        SendMessageW(section,CB_SETITEMDATA,index,s.id);
        index=int(SendMessageW(second,CB_ADDSTRING,0,LPARAM(text.c_str())));
        SendMessageW(second,CB_SETITEMDATA,index,s.id);
    }
    auto selectFirst=[&](HWND box,int preferred) {
        int count=int(SendMessageW(box,CB_GETCOUNT,0,0));
        if (count<=0) return 0;
        for (int i=0;i<count;++i)
            if (int(SendMessageW(box,CB_GETITEMDATA,i,0))==preferred) {
                SendMessageW(box,CB_SETCURSEL,i,0);
                return preferred;
            }
        int index=box==second && count>1 ? 1:0;
        SendMessageW(box,CB_SETCURSEL,index,0);
        return int(SendMessageW(box,CB_GETITEMDATA,index,0));
    };
    selectFirst(section,keepA);
    selectFirst(second,keepB);
    if (doc.sketches().size()<2) {
        SetWindowTextW(item(AdvancedFeedback),ui::tr(L"至少需要两个已保存草图（例如草图页“完成草图”保存截面与另一截面/路径），再回到此处预览。"));
        EnableWindow(item(AdvancedPreview),FALSE);
        EnableWindow(item(AdvancedApply),FALSE);
        return;
    }
    EnableWindow(item(AdvancedPreview),TRUE);
    EnableWindow(item(AdvancedApply),advancedCandidate.has_value()?TRUE:FALSE);
    if (!advancedCandidate && GetWindowTextLengthW(item(AdvancedFeedback))==0)
        SetWindowTextW(item(AdvancedFeedback),ui::tr(L"选择草图后点“预览成型”。应用前不会修改当前工程。"));
}

void Panel::beginAdvanced() {
    if (drawing || editing || measuring || projectMode || featureMode || appearanceMode || advancedMode) return;
    advancedMode=true;
    advancedCandidate.reset();
    advancedSolid.reset();
    advancedResultId=0;
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=AdvancedHeading;i<AdvancedEnd;++i) ShowWindow(item(i),SW_SHOW);
    vp->sync(doc,active,false);
    SetWindowTextW(item(AdvancedFeedback),ui::tr(L"选择草图后点“预览成型”。应用前不会修改当前工程。"));
    refreshAdvancedPage();
    SetFocus(parent);
    InvalidateRect(parent,nullptr,false);
}

void Panel::endAdvanced() {
    if (!advancedMode) return;
    for (int i=AdvancedHeading;i<AdvancedEnd;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    advancedMode=false;
    advancedCandidate.reset();
    advancedSolid.reset();
    advancedResultId=0;
    refresh(false);
    SetFocus(parent);
}

void Panel::advancedCommand(int id,int code) try {
    if (!advancedMode) return;
    if (id==AdvancedBack && code==BN_CLICKED) { endAdvanced(); return; }
    auto dropPreview=[&] {
        advancedCandidate.reset();
        advancedSolid.reset();
        advancedResultId=0;
        vp->sync(doc,active,false);
    };
    if (id==AdvancedKind && code==CBN_SELCHANGE) {
        advancedKind=int(SendMessageW(item(AdvancedKind),CB_GETCURSEL,0,0));
        if (advancedKind<0 || advancedKind>1) advancedKind=0;
        dropPreview();
        SetWindowTextW(item(AdvancedFeedback),advancedKind==0?
            ui::tr(L"已切换为两截面放样。选择两个闭合草图后预览。"):
            ui::tr(L"已切换为单路径扫掠。选择闭合截面与连续路径草图后预览。"));
        refreshAdvancedPage();
        return;
    }
    if ((id==AdvancedSection || id==AdvancedSecond) && code==CBN_SELCHANGE) {
        dropPreview();
        SetWindowTextW(item(AdvancedFeedback),ui::tr(L"草图选择已改变；请重新点“预览成型”。"));
        refreshAdvancedPage();
        EnableWindow(item(AdvancedApply),FALSE);
        return;
    }
    if (id==AdvancedPreview && code==BN_CLICKED) {
        dropPreview();
        const int aId=comboData(item(AdvancedSection));
        const int bId=comboData(item(AdvancedSecond));
        if (aId<=0 || bId<=0) {
            SetWindowTextW(item(AdvancedFeedback),ui::tr(L"请先选择两个已保存草图。"));
            return;
        }
        if (aId==bId) {
            SetWindowTextW(item(AdvancedFeedback),ui::tr(L"请选择两个不同的草图（截面与另一截面/路径不能是同一个）。"));
            return;
        }
        try {
            const auto a=doc.sketch(aId);
            const auto b=doc.sketch(bId);
            auto outcome=advancedKind==0?loft(a,b):sweep(a,b);
            if (!outcome.ok || !outcome.solid) {
                SetWindowTextW(item(AdvancedFeedback),ui::fmt(
                    L"无法生成{}：{}。",advancedKind==0?ui::tr(L"放样"):ui::tr(L"扫掠"),advancedIssueText(outcome)).c_str());
                EnableWindow(item(AdvancedApply),FALSE);
                return;
            }
            auto next=doc;
            const int result=next.add(advancedName(),*outcome.solid);
            advancedSolid=*outcome.solid;
            advancedResultId=result;
            advancedCandidate=std::move(next);
            vp->sync(*advancedCandidate,result,false);
            vp->home();
            const auto metrics=advancedSolid->metrics();
            std::wstring note=ui::fmt(L"预览完成：{} mm³，包围盒 {:.2f} × {:.2f} × {:.2f} mm。确认后写入新实体（不修改当前工程直至应用）。",
                metrics.volume_mm3,metrics.size_mm[0],metrics.size_mm[1],metrics.size_mm[2]);
            if (doc.hasFeatureHistory()) {
                note+=L" ";
                note+=ui::tr(L"注意：当前工程含参数特征，直接写入新体会使特征历史分离。");
            }
            SetWindowTextW(item(AdvancedFeedback),note.c_str());
            EnableWindow(item(AdvancedApply),TRUE);
        } catch (const std::exception& error) {
            dropPreview();
            SetWindowTextW(item(AdvancedFeedback),ui::fmt(L"无法生成：{}。当前工程未改变。",
                fromUtf8(error.what())).c_str());
            EnableWindow(item(AdvancedApply),FALSE);
        }
        return;
    }
    if (id==AdvancedApply && code==BN_CLICKED) {
        if (!advancedCandidate || !advancedSolid) {
            SetWindowTextW(item(AdvancedFeedback),ui::tr(L"请先预览确认结果后再应用。"));
            return;
        }
        try {
            const auto name=advancedName();
            const int newId=doc.add(name,std::move(*advancedSolid));
            active=newId;
            advancedCandidate.reset();
            advancedSolid.reset();
            advancedResultId=0;
            status(true);
            endAdvanced();
            refresh(true);
            const auto note=ui::fmt(L"{} #{} 已写入工程（放样/扫掠为直接实体，不记录为参数特征）。",name,newId);
            setNote(note.c_str());
        } catch (const std::exception& error) {
            SetWindowTextW(item(AdvancedFeedback),ui::fmt(L"无法写入实体：{}。当前工程未改变。",
                fromUtf8(error.what())).c_str());
        }
        return;
    }
} catch (const std::exception& error) {
    SetWindowTextW(item(AdvancedFeedback),ui::fmt(L"放样/扫掠操作失败：{}。",fromUtf8(error.what())).c_str());
}

void Panel::verifyR19(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto note=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(AdvancedFeedback),text,1024);
        return std::wstring(text);
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto sendCombo=[&](int id,int index) {
        SendMessageW(item(id),CB_SETCURSEL,index,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),LPARAM(item(id)));
    };
    load({},{});
    Sketch section;
    section.name=L"下截面";
    section.plane=Plane::base(0);
    section.profiles.push_back(Profile::rectangle({-10,-10},{10,10}));
    section.visible=true;
    doc.putSketch(section);
    Sketch top;
    top.name=L"上截面";
    top.plane={Point{0,0,10},Point{0,0,1},Point{1,0,0}};
    top.profiles.push_back(Profile::rectangle({-5,-5},{5,5}));
    top.visible=true;
    doc.putSketch(top);
    refresh(true);
    SendMessageW(parent,WM_KEYDOWN,'L',0);
    check(advancedMode && SendMessageW(item(AdvancedKind),CB_GETCOUNT,0,0)==2,
          "R19 loft/sweep page opens with saved sketches and both modes");
    press(AdvancedPreview);
    auto loftVolume=advancedSolid?advancedSolid->metrics().volume_mm3:0.0;
    check(advancedCandidate.has_value() && loftVolume>2000.0 && loftVolume<2600.0 &&
          note().find(L"预览完成")!=std::wstring::npos,
          "R19 two-section loft previews the expected tapered solid");
    press(AdvancedApply);
    check(!advancedMode && doc.bodies().size()==1 && active>0 &&
          std::abs(doc.get(active).solid.metrics().volume_mm3-loftVolume)<1e-6 &&
          doc.get(active).name==L"放样体",
          "R19 loft Apply writes one new body and returns to the workspace");

    // Sweep UI: circle section swept along a straight path.
    Sketch sweepSection;
    sweepSection.name=L"圆截面";
    sweepSection.plane=Plane::base(0);
    sweepSection.profiles.push_back(Profile::circle({0,0},2));
    sweepSection.visible=true;
    const int sectionId=doc.putSketch(sweepSection);
    Sketch straight;
    straight.name=L"直线路径";
    straight.plane=Plane::base(1);
    straight.profiles.push_back(Profile{UV{0,0},{Segment{UV{20,0}}},0});
    straight.visible=true;
    const int straightId=doc.putSketch(straight);
    refresh(true);
    SendMessageW(parent,WM_KEYDOWN,'L',0);
    sendCombo(AdvancedKind,1);
    // Select sectionId as section and straightId as path by item data.
    auto pick=[&](int box,int id) {
        int count=int(SendMessageW(item(box),CB_GETCOUNT,0,0));
        for (int i=0;i<count;++i)
            if (int(SendMessageW(item(box),CB_GETITEMDATA,i,0))==id) {
                sendCombo(box,i);
                return;
            }
    };
    pick(AdvancedSection,sectionId);
    pick(AdvancedSecond,straightId);
    press(AdvancedPreview);
    auto sweepVolume=advancedSolid?advancedSolid->metrics().volume_mm3:0.0;
    check(advancedCandidate.has_value() && std::abs(sweepVolume-251.327)<6.0 &&
          note().find(L"预览完成")!=std::wstring::npos,
          "R19 single-path sweep previews a cylinder along the straight path");
    press(AdvancedApply);
    check(!advancedMode && doc.bodies().size()==2 &&
          std::abs(doc.get(active).solid.metrics().volume_mm3-251.327)<6.0,
          "R19 sweep Apply writes the swept body");

    // Discontinuous path: preview must fail with the located segment and keep
    // the current document unchanged.
    Sketch broken;
    broken.name=L"断开路径";
    broken.plane=Plane::base(1);
    Profile run;
    run.start={0,0};
    run.chain.push_back({UV{8,0},std::nullopt,std::nullopt});
    run.chain.push_back({UV{12,0},std::nullopt,UV{2,0}});
    broken.profiles.push_back(run);
    broken.visible=true;
    const int brokenId=doc.putSketch(broken);
    refresh(true);
    SendMessageW(parent,WM_KEYDOWN,'L',0);
    sendCombo(AdvancedKind,1);
    pick(AdvancedSection,sectionId);
    pick(AdvancedSecond,brokenId);
    const auto bodiesBefore=doc.bodies().size();
    press(AdvancedPreview);
    check(!advancedCandidate.has_value() && doc.bodies().size()==bodiesBefore &&
          note().find(L"路径不连续")!=std::wstring::npos &&
          note().find(L"第 2 段")!=std::wstring::npos,
          "R19 discontinuous path reports the failing segment without changing the model");
    press(AdvancedApply);
    check(doc.bodies().size()==bodiesBefore && advancedMode,
          "R19 Apply stays disabled after a failed preview");
    SendMessageW(parent,WM_KEYDOWN,VK_ESCAPE,0);
    check(!advancedMode,"R19 loft/sweep page returns to the workspace");
    log<<"R19 loftVolume="<<loftVolume<<" sweepVolume="<<sweepVolume<<std::endl;
}
