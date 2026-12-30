// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <cmath>
#include <format>
#include <iomanip>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace rad3d;
// Stored feature diagnostics/detach reasons are UTF-8. Decode them properly so
// old projects with non-ASCII error text (and Chinese mode) never show mojibake.
std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    if (n<=0) return std::wstring(s.begin(),s.end());
    std::wstring out(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n);
    return out;
}
std::wstring toolLabel(ToolKind kind) {
    switch (kind) {
    case ToolKind::Move: return ui::tr(L"移动");
    case ToolKind::Rotate: return ui::tr(L"旋转");
    case ToolKind::Copy: return ui::tr(L"复制");
    case ToolKind::Mirror: return ui::tr(L"镜像");
    case ToolKind::Linear: return ui::tr(L"线性阵列");
    case ToolKind::Circular: return ui::tr(L"圆周阵列");
    case ToolKind::Fillet: return ui::tr(L"圆角");
    case ToolKind::Chamfer: return ui::tr(L"倒角");
    case ToolKind::Shell: return ui::tr(L"抽壳");
    }
    return ui::tr(L"工具");
}
std::wstring operationLabel(FeatureOp op) {
    switch (op) {
    case FeatureOp::NewBody: return ui::tr(L"新建体");
    case FeatureOp::Merge: return ui::tr(L"合并");
    case FeatureOp::CutDepth: return ui::tr(L"定深切除");
    case FeatureOp::ThroughCut: return ui::tr(L"贯穿切除");
    }
    return ui::tr(L"成型");
}
std::wstring featureTitle(const Feature& f) {
    if (f.kind==FeatureKind::SketchForm) {
        std::wstring op=operationLabel(f.operation);
        if (f.operation==FeatureOp::NewBody) {
            if (f.form==1) op=ui::tr(L"U 轴旋转");
            else if (f.form==2) op=ui::tr(L"V 轴旋转");
            else op=ui::tr(L"拉伸");
        }
        return op;
    }
    return toolLabel(f.tool.kind);
}
std::wstring featureDisplayName(const Feature& f) {
    // Core records ToolApply names as "<Chinese tool name> #<id>" in the project
    // data. Never rewrite that stored name; English mode shows the localized
    // tool label with the same feature id instead. Chinese mode keeps f.name.
    if (f.kind==FeatureKind::ToolApply &&
        rad3d::i18n::language()==rad3d::i18n::Language::English)
        return toolLabel(f.tool.kind)+L" #"+std::to_wstring(f.id);
    return f.name;
}
std::wstring edgeList(const std::vector<int>& edges) {
    std::wstring result;
    for (int e:edges) {
        if (!result.empty()) result+=L",";
        result+=std::to_wstring(e);
    }
    return result;
}
std::wstring reselectCacheText(int bodyId,const std::vector<int>& edges) {
    std::wstring text=ui::tr(L"重选缓存：目标 #")+std::to_wstring(bodyId);
    if (!edges.empty()) text+=ui::tr(L"，边 [")+edgeList(edges)+L"]";
    text+=ui::tr(L"。点击“重选引用并重建”提交。");
    return text;
}
}

namespace {
enum FeatureControl {
    FeatureHeading=800, FeatureList, FeatureDetails, FeatureParamLabel, FeatureParam,
    FeatureApply, FeatureReselectInfo, FeatureReselect, FeatureRetry, FeatureFeedback,
    FeatureBack, FeatureEnd
};
}

void Panel::initFeatures() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create feature controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
        return c;
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=22,DWORD flags=SS_NOPREFIX) {
        return make(id,L"STATIC",s,14,y,264,h,flags|SS_LEFT);
    };
    label(FeatureHeading,ui::tr(L"特征历史  ·  参数重建"),4,24);
    make(FeatureList,L"LISTBOX",L"",14,32,264,110,WS_BORDER|WS_VSCROLL|WS_TABSTOP|
         LBS_NOTIFY|LBS_NOINTEGRALHEIGHT);
    label(FeatureDetails,L"",148,112);
    label(FeatureParamLabel,ui::tr(L"该特征没有可编辑的数值参数"),266,22);
    auto param=make(FeatureParam,L"EDIT",L"",14,290,264,26,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    SendMessageW(param,EM_SETLIMITTEXT,32,0);
    make(FeatureApply,L"BUTTON",ui::tr(L"应用参数并重建"),14,324,264,30,WS_TABSTOP);
    label(FeatureReselectInfo,ui::tr(L"重选：在视口点击目标实体的边（可多次）后点“重选引用并重建”。"),360,84,SS_NOPREFIX);
    make(FeatureReselect,L"BUTTON",ui::tr(L"重选引用并重建"),14,452,264,30,WS_TABSTOP);
    make(FeatureRetry,L"BUTTON",ui::tr(L"重试重建"),14,486,264,30,WS_TABSTOP);
    label(FeatureFeedback,L"",524,100);
    make(FeatureBack,L"BUTTON",ui::tr(L"返回工作区  Esc"),14,628,264,32,WS_TABSTOP);
    for (int i=FeatureHeading;i<FeatureEnd;++i) ShowWindow(item(i),SW_HIDE);
}

void Panel::beginFeatures() {
    if (drawing || editing || measuring || projectMode || featureMode) return;
    featureMode=true;
    featureSelectedId=0;
    featureReselectBodyId=0;
    featureReselectEdges.clear();
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=FeatureHeading;i<FeatureEnd;++i) ShowWindow(item(i),SW_SHOW);
    vp->mode(true);
    vp->clear();
    refreshFeaturePage();
    InvalidateRect(parent,nullptr,false);
}

void Panel::endFeatures() {
    if (!featureMode) return;
    for (int i=FeatureHeading;i<FeatureEnd;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    featureMode=false;
    featureReselectBodyId=0;
    featureReselectEdges.clear();
    vp->clear();
    refresh(false);
    SetFocus(parent);
}

void Panel::refreshFeaturePage() {
    if (!featureMode) return;
    const auto& history=doc.featureHistory();
    SendMessageW(item(FeatureList),LB_RESETCONTENT,0,0);
    int selectedRow=-1;
    for (int i=0;i<int(history.list.size());++i) {
        const auto& f=history.list[size_t(i)];
        auto text=f.kind==FeatureKind::SketchForm
            ?ui::fmt(L"#{} {}  ·  草图{}",f.id,featureTitle(f),f.sketchId)
            :ui::fmt(L"#{} {}  ·  工具",f.id,featureTitle(f));
        if (f.kind==FeatureKind::ToolApply || f.operation==FeatureOp::NewBody)
            text+=L" → #"+std::to_wstring(f.resultBodyId);
        else text+=L" → #"+std::to_wstring(f.targetBodyId);
        if (f.broken) { text+=L"  ·  "; text+=ui::tr(L"[失败/待重选]"); }
        else if (history.needsRebuild) { text+=L"  ·  "; text+=ui::tr(L"[待重建]"); }
        SendMessageW(item(FeatureList),LB_ADDSTRING,0,LPARAM(text.c_str()));
        if (f.id==featureSelectedId) selectedRow=i;
    }
    if (selectedRow<0 && !history.list.empty()) {
        selectedRow=0;
        featureSelectedId=history.list.front().id;
    }
    if (history.list.empty()) featureSelectedId=0;
    SendMessageW(item(FeatureList),LB_SETCURSEL,selectedRow,0);

    const Feature* selected=nullptr;
    for (const auto& f:history.list)
        if (f.id==featureSelectedId) { selected=&f; break; }

    std::wostringstream details;
    if (history.detached) {
        details<<ui::tr(L"历史已分离：")<<fromUtf8(history.detachReason)<<L"\n"
               <<ui::tr(L"直接建模后参数重建已禁用；仍可查看旧特征，或返回工作区继续编辑。")<<L"\n";
    }
    details<<ui::fmt(L"基础体 {}  ·  基础草图 {}  ·  特征 {}",history.baseBodies.size(),
                     history.baseSketches.size(),history.list.size());
    if (history.needsRebuild) details<<L"  ·  "<<ui::tr(L"草图层已修改，待重建");
    details<<L"\n";
    if (selected) {
        const auto& f=*selected;
        details<<L"#"<<f.id<<L"  "<<featureTitle(f);
        if (!f.name.empty()) details<<ui::fmt(L"  「{}」",featureDisplayName(f));
        details<<L"\n";
        if (f.kind==FeatureKind::SketchForm) {
            details<<ui::fmt(L"草图 S{}  ·  {}",f.sketchId,operationLabel(f.operation));
            if (f.operation!=FeatureOp::ThroughCut) {
                details<<L"  ·  "<<(f.form==0?ui::fmt(L"距离 {:.6g} mm",f.extent)
                                          :ui::fmt(L"角度 {:.6g}°",f.extent));
            }
            if (f.operation!=FeatureOp::NewBody) details<<L"  ·  "<<ui::fmt(L"目标 #{}",f.targetBodyId);
            details<<L"  →  "<<ui::fmt(L"结果 #{}",f.resultBodyId)<<L"\n";
            if (f.operation==FeatureOp::ThroughCut) details<<ui::tr(L"贯穿方向：")<<(f.reverse?ui::tr(L"+法向"):ui::tr(L"−法向"))<<L"\n";
            if (!f.regions.empty()) details<<ui::tr(L"区域索引：")<<edgeList(f.regions)<<L"\n";
        } else {
            details<<ui::fmt(L"工具 {}  ·  目标 #{}  →  结果 #{}",toolLabel(f.tool.kind),
                             f.targetBodyId,f.resultBodyId)<<L"\n";
            if (f.tool.kind==ToolKind::Fillet || f.tool.kind==ToolKind::Chamfer || f.tool.kind==ToolKind::Shell)
                details<<ui::fmt(L"数值 {:.6g} mm  ·  引用元素 {} 项（稳定边指纹 {} 条）",f.tool.value,
                                 f.tool.elements.size(),f.edgeRefs.size())<<L"\n";
        }
        if (f.broken) details<<ui::tr(L"重建失败：")<<fromUtf8(f.error)<<L"\n";
    } else {
        details<<ui::tr(L"尚无参数特征。\n返回工作区，新建草图并预览成型，或在工具中应用圆角/倒角/抽壳等操作后会自动记录。\n");
    }
    SetWindowTextW(item(FeatureDetails),details.str().c_str());

    bool editable=false;
    std::wstring paramLabel;
    double paramValue=0;
    if (selected && !history.detached) {
        if (selected->kind==FeatureKind::SketchForm && selected->operation!=FeatureOp::ThroughCut) {
            editable=true;
            paramLabel=selected->form==0?ui::tr(L"参数：拉伸距离 (mm)"):ui::tr(L"参数：旋转角度 (°)");
            paramValue=selected->extent;
        } else if (selected->kind==FeatureKind::ToolApply &&
                   (selected->tool.kind==ToolKind::Fillet || selected->tool.kind==ToolKind::Chamfer ||
                    selected->tool.kind==ToolKind::Shell)) {
            editable=true;
            paramLabel=selected->tool.kind==ToolKind::Fillet?ui::tr(L"参数：圆角半径 (mm)"):
                selected->tool.kind==ToolKind::Chamfer?ui::tr(L"参数：倒角距离 (mm)"):ui::tr(L"参数：抽壳壁厚 (mm)");
            paramValue=selected->tool.value;
        }
    }
    if (!editable) {
        if (!selected) paramLabel=ui::tr(L"尚未选择特征");
        else if (history.detached) paramLabel=ui::tr(L"历史已分离，参数编辑已禁用");
        else paramLabel=ui::tr(L"该特征没有可编辑的数值参数");
    }
    SetWindowTextW(item(FeatureParamLabel),paramLabel.c_str());
    if (editable) SetWindowTextW(item(FeatureParam),std::format(L"{:.10g}",paramValue).c_str());
    else SetWindowTextW(item(FeatureParam),L"");
    EnableWindow(item(FeatureParam),editable);
    EnableWindow(item(FeatureApply),editable);
    EnableWindow(item(FeatureRetry),!history.detached && !history.list.empty());
    bool canReselect=selected && !history.detached &&
        ((selected->kind==FeatureKind::ToolApply &&
          (selected->tool.kind==ToolKind::Fillet || selected->tool.kind==ToolKind::Chamfer)) ||
         (selected->kind==FeatureKind::SketchForm && selected->operation!=FeatureOp::NewBody));
    EnableWindow(item(FeatureReselect),canReselect);
    std::wstring reselect=ui::tr(L"重选：在视口点击目标实体的边（可多次）后点“重选引用并重建”。");
    if (featureReselectBodyId>0) reselect=reselectCacheText(featureReselectBodyId,featureReselectEdges);
    SetWindowTextW(item(FeatureReselectInfo),reselect.c_str());
}

void Panel::featureClick(int x,int y) {
    if (!featureMode) return;
    vp->pick(x,y);
    if (!vp->pickedId) {
        SetWindowTextW(item(FeatureFeedback),ui::tr(L"未选中实体或边。请在可见实体上点击边线（用于圆角/倒角引用），或点击实体以指定目标。"));
        return;
    }
    if (featureReselectBodyId!=vp->pickedId) {
        featureReselectBodyId=vp->pickedId;
        featureReselectEdges.clear();
    }
    if (vp->selected==TopAbs_EDGE && vp->element>0) {
        auto it=std::find(featureReselectEdges.begin(),featureReselectEdges.end(),vp->element);
        if (it==featureReselectEdges.end()) featureReselectEdges.push_back(vp->element);
        else featureReselectEdges.erase(it);
        std::ranges::sort(featureReselectEdges);
    }
    std::wstring feedback=ui::tr(L"已选目标实体 #")+std::to_wstring(featureReselectBodyId);
    if (!featureReselectEdges.empty()) feedback+=ui::tr(L"，边 [")+edgeList(featureReselectEdges)+L"]";
    feedback+=ui::tr(L"。再次点击同一条边可取消该边；点击“重选引用并重建”提交。");
    SetWindowTextW(item(FeatureFeedback),feedback.c_str());
    SetWindowTextW(item(FeatureReselectInfo),reselectCacheText(featureReselectBodyId,featureReselectEdges).c_str());
}

void Panel::featureCommand(int id,int code) try {
    if (!featureMode) return;
    if (id==FeatureList && code==LBN_SELCHANGE) {
        int row=int(SendMessageW(item(FeatureList),LB_GETCURSEL,0,0));
        if (row>=0 && row<int(doc.featureHistory().list.size())) {
            featureSelectedId=doc.featureHistory().list[size_t(row)].id;
            featureReselectBodyId=0;
            featureReselectEdges.clear();
            SetWindowTextW(item(FeatureFeedback),L"");
            refreshFeaturePage();
        }
        return;
    }
    if (code!=BN_CLICKED) return;
    if (id==FeatureBack) { endFeatures(); return; }
    const Feature* selected=nullptr;
    for (const auto& f:doc.featureHistory().list)
        if (f.id==featureSelectedId) { selected=&f; break; }
    if (!selected) return;
    if (id==FeatureApply) {
        auto next=*selected;
        if (doc.featureHistory().detached) {
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"参数历史已分离，无法重建。请返回工作区继续直接建模。"));
            return;
        }
        double v=0;
        try {
            wchar_t text[64]{},*end{};
            GetWindowTextW(item(FeatureParam),text,64);
            v=std::wcstod(text,&end);
            if (text==end || *end || !std::isfinite(v)) throw std::invalid_argument("bad number");
        } catch (const std::exception&) {
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"请输入有效的数值参数。"));
            return;
        }
        if (next.kind==FeatureKind::SketchForm) {
            if (next.operation==FeatureOp::ThroughCut) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"贯穿切除没有可编辑的距离参数，可重选目标后重建。"));
                return;
            }
            if (next.form==0 && std::abs(v)<1e-6) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"拉伸距离不能为 0。"));
                return;
            }
            if (next.form!=0 && (std::abs(v)<1e-6 || std::abs(v)>360)) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"旋转角度需大于 0° 且不超过 360°。"));
                return;
            }
            next.extent=v;
        } else if (next.kind==FeatureKind::ToolApply) {
            if (!(next.tool.kind==ToolKind::Fillet || next.tool.kind==ToolKind::Chamfer ||
                next.tool.kind==ToolKind::Shell)) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"该工具特征没有可编辑的数值参数。"));
                return;
            }
            if (v<=0) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"修饰参数必须大于 0。"));
                return;
            }
            next.tool.value=v;
        }
        next.broken=false;
        next.error.clear();
        std::string error;
        if (doc.updateFeature(next.id,next,error)) {
            status(true);
            SetWindowTextW(item(FeatureFeedback),ui::fmt(L"重建成功：特征 #{} 已更新；可继续修改其它参数，或返回工作区查看。",next.id).c_str());
            refreshFeaturePage();
        } else {
            SetWindowTextW(item(FeatureFeedback),ui::fmt(L"重建失败：{}。当前模型保留上一可行状态；请调整参数或重选引用后重试。",fromUtf8(error)).c_str());
            refreshFeaturePage();
        }
        return;
    }
    if (id==FeatureRetry) {
        std::string error;
        if (doc.rebuildFeatureHistory(error)) {
            status(true);
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"重试重建成功。"));
            refreshFeaturePage();
        } else {
            SetWindowTextW(item(FeatureFeedback),ui::fmt(L"重试重建失败：{}。当前模型保留上一可行状态。",fromUtf8(error)).c_str());
            refreshFeaturePage();
        }
        return;
    }
    if (id==FeatureReselect) {
        if (featureReselectBodyId<=0) {
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"请先在视口中点击用于重选的目标实体或边。"));
            return;
        }
        auto next=*selected;
        if (next.kind==FeatureKind::ToolApply &&
            (next.tool.kind==ToolKind::Fillet || next.tool.kind==ToolKind::Chamfer)) {
            if (featureReselectEdges.empty()) {
                SetWindowTextW(item(FeatureFeedback),ui::tr(L"请点击目标实体上至少一条边线作为新的圆角/倒角引用。"));
                return;
            }
            try {
                auto refs=doc.captureEdgeReferences(featureReselectBodyId,featureReselectEdges);
                next.targetBodyId=featureReselectBodyId;
                next.tool.elements=featureReselectEdges;
                next.edgeRefs=std::move(refs);
            } catch (const std::exception& error) {
                SetWindowTextW(item(FeatureFeedback),ui::fmt(L"无法捕获所选边引用：{}。请选择可见精确实体上的有效边。",fromUtf8(error.what())).c_str());
                return;
            }
        } else if (next.kind==FeatureKind::SketchForm && next.operation!=FeatureOp::NewBody) {
            next.targetBodyId=featureReselectBodyId;
        } else {
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"当前特征不支持重选引用（仅合并/切除目标和圆角/倒角边引用支持）。"));
            return;
        }
        next.broken=false;
        next.error.clear();
        std::string error;
        if (doc.updateFeature(next.id,next,error)) {
            featureReselectBodyId=0;
            featureReselectEdges.clear();
            status(true);
            SetWindowTextW(item(FeatureFeedback),ui::tr(L"已应用新的引用并重建成功。"));
            refreshFeaturePage();
        } else {
            SetWindowTextW(item(FeatureFeedback),ui::fmt(L"重选后重建失败：{}。当前模型保留上一可行状态。",fromUtf8(error)).c_str());
            refreshFeaturePage();
        }
        return;
    }
} catch (const std::exception& error) {
    SetWindowTextW(item(FeatureFeedback),ui::fmt(L"特征操作失败：{}。当前模型未被替换。",fromUtf8(error.what())).c_str());
}

void Panel::verifyR18(HWND,std::ostream& log) {
    // Numeric IDs of the sketch-page controls (defined in sketch.cpp).
    constexpr int SketchU=506, SketchV=507, SketchInsert=508, SketchPreview=520, SketchApply=524;
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto point=[&](LPCWSTR u,LPCWSTR v) {
        SetWindowTextW(item(SketchU),u); SetWindowTextW(item(SketchV),v); press(SketchInsert);
    };
    auto note=[&] {
        wchar_t text[1024]{};
        GetWindowTextW(item(FeatureFeedback),text,1024);
        return std::wstring(text);
    };
    auto details=[&] {
        wchar_t text[2048]{};
        GetWindowTextW(item(FeatureDetails),text,2048);
        return std::wstring(text);
    };

    // Base solid (pre-history), then a sketch form recorded through the normal
    // sketch Apply path; a vertical-edge fillet recorded through the tool API.
    load({},{});
    doc.add(L"底座",Solid::box(80,50,6));
    active=1;
    refresh(true);
    beginSketch();
    point(L"-20",L"-15"); point(L"20",L"15");
    press(SketchPreview);
    settlePreviewForTest();
    press(SketchApply);
    check(!drawing && doc.hasFeatureHistory() && doc.featureHistory().list.size()==1 &&
          doc.featureHistory().baseBodies.size()==1 && doc.featureHistory().list[0].kind==FeatureKind::SketchForm &&
          doc.featureHistory().list[0].operation==FeatureOp::NewBody && doc.bodies().size()==2,
          "R18 normal sketch Apply records a parametric SketchForm feature");
    auto targetId=doc.featureHistory().list[0].resultBodyId;
    active=targetId;
    refresh(true);
    // Pick a vertical outer edge from the extruded body and create a fillet.
    int vertical=0;
    for (int e=1;e<=doc.get(targetId).solid.edgeCount();++e) {
        auto fp=doc.get(targetId).solid.edgeFingerprint(e);
        if (fp.straight && std::abs(fp.start.x-fp.end.x)<1e-6 && std::abs(fp.start.y-fp.end.y)<1e-6 &&
            std::abs(fp.start.z-fp.end.z)>1) { vertical=e; break; }
    }
    check(vertical>0,"R18 found a vertical edge for parametric fillet");
    ToolParams fillet;
    fillet.kind=ToolKind::Fillet;
    fillet.value=2;
    fillet.elements={vertical};
    int filletResult=doc.applyToolFeature(targetId,fillet);
    active=filletResult;
    refresh(true);
    check(filletResult==targetId && doc.featureHistory().list.size()==2 &&
          doc.featureHistory().list[1].kind==FeatureKind::ToolApply &&
          doc.featureHistory().list[1].edgeRefs.size()==1 && doc.featureHistory().list[1].tool.kind==ToolKind::Fillet,
          "R18 tool Apply records a fillet feature with stable edge references");
    SendMessageW(parent,WM_KEYDOWN,'E',0);
    check(featureMode && SendMessageW(item(FeatureList),LB_GETCOUNT,0,0)==2,
          "R18 feature page opens with recorded features");
    SendMessageW(item(FeatureList),LB_SETCURSEL,0,0);
    SendMessageW(parent,WM_COMMAND,MAKEWPARAM(FeatureList,LBN_SELCHANGE),LPARAM(item(FeatureList)));
    check(GetWindowTextLengthW(item(FeatureParam))>0 &&
          std::wstring([&]{ wchar_t t[128]{}; GetWindowTextW(item(FeatureParamLabel),t,128); return std::wstring(t); }()).find(L"拉伸距离")!=std::wstring::npos,
          "R18 selecting a SketchForm feature exposes the editable extent");
    SetWindowTextW(item(FeatureParam),L"12");
    press(FeatureApply);
    auto rebuiltVolume=doc.get(targetId).solid.metrics().volume_mm3;
    check(doc.featureHistory().list[0].extent==12 && doc.featureHistory().list[0].broken==false &&
          note().find(L"重建成功")!=std::wstring::npos &&
          rebuiltVolume>40.0*30.0*12.0-100.0 && rebuiltVolume<40.0*30.0*12.0,
          "R18 editing extent rebuilds the feature chain and preserves the vertical-edge fillet");

    // Select the fillet feature and edit its radius.
    SendMessageW(item(FeatureList),LB_SETCURSEL,1,0);
    SendMessageW(parent,WM_COMMAND,MAKEWPARAM(FeatureList,LBN_SELCHANGE),LPARAM(item(FeatureList)));
    check(std::wstring([&]{ wchar_t t[128]{}; GetWindowTextW(item(FeatureParamLabel),t,128); return std::wstring(t); }()).find(L"圆角半径")!=std::wstring::npos,
          "R18 selecting a Fillet feature exposes the radius");
    auto beforeFillet=doc.get(targetId).solid.metrics().volume_mm3;
    SetWindowTextW(item(FeatureParam),L"4");
    press(FeatureApply);
    check(doc.featureHistory().list[1].tool.value==4 && doc.featureHistory().list[1].broken==false &&
          doc.get(targetId).solid.metrics().volume_mm3<beforeFillet-1e-3,
          "R18 editing fillet radius rebuilds with the stable edge reference");

    // Break the fillet edge reference, then reselect a valid edge through the
    // feature page viewport cache and rebuild successfully.
    auto originalReference=doc.featureHistory().list[1].edgeRefs[0];
    auto broken=doc.featureHistory().list[1];
    broken.edgeRefs[0].midpoint={9999,9999,9999};
    broken.edgeRefs[0].start={9990,9990,9990};
    broken.edgeRefs[0].end={9990,9990,9991};
    broken.edgeRefs[0].straight=true;
    std::string error;
    check(!doc.updateFeature(broken.id,broken,error) && !error.empty() &&
          doc.featureHistory().list[1].broken,
          "R18 a lost edge reference fails rebuild without replacing the current model");
    refreshFeaturePage();
    check(details().find(L"重建失败")!=std::wstring::npos,"R18 feature page shows broken status and reason");
    int choose=0;
    for (int e=1;e<=doc.get(targetId).solid.edgeCount();++e) {
        auto fp=doc.get(targetId).solid.edgeFingerprint(e);
        if (fp.straight && std::abs(fp.start.z-fp.end.z)>1 &&
            std::hypot(fp.midpoint.x-originalReference.midpoint.x,
                       std::hypot(fp.midpoint.y-originalReference.midpoint.y,
                                  fp.midpoint.z-originalReference.midpoint.z))>5) { choose=e; break; }
    }
    vp->home();
    vp->mode(true);
    auto fp=doc.get(targetId).solid.edgeFingerprint(choose);
    int u=0,t=0;
    vp->view->Convert(fp.midpoint.x,fp.midpoint.y,fp.midpoint.z,u,t);
    featureClick(u,t);
    check(featureReselectBodyId==targetId && featureReselectEdges.size()==1,
          "R18 feature viewport click caches a new target edge for reselection");
    press(FeatureReselect);
    check(!doc.featureHistory().list[1].broken && doc.featureHistory().list[1].edgeRefs[0].originalIndex==choose &&
          note().find(L"重建成功")!=std::wstring::npos,
          "R18 reselected edge reference rebuilds the fillet feature");
    SendMessageW(parent,WM_KEYDOWN,VK_ESCAPE,0);
    check(!featureMode && !drawing,"R18 feature page returns to the workspace");
    std::cout<<"R18 features="<<doc.featureHistory().list.size()
             <<" base_bodies="<<doc.featureHistory().baseBodies.size()
             <<" extent=12 radius=4 reselect=ok"<<std::endl;
}
