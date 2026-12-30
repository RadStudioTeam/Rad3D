// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <rad3d/threemf.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <format>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace rad3d;
// The preset label is the Chinese i18n key; the display path translates it, so
// the stored #RRGGBB data never changes with the UI language.
struct ColorPreset { const wchar_t* key; const char* hex; };
constexpr ColorPreset colorPresets[] = {
    {L"蓝钢", "#4A90D9"}, {L"红色", "#D9534F"}, {L"绿色", "#3FA36B"},
    {L"橙色", "#F0A030"}, {L"紫色", "#8E6CCF"}, {L"青蓝", "#2AA6B8"},
    {L"金属灰", "#9AA5B1"}, {L"黑色", "#2B3036"}, {L"白色", "#F5F7FA"},
};
constexpr const wchar_t* materialPresets[] = {
    L"ABS", L"PLA", L"树脂", L"钢", L"不锈钢", L"铝", L"橡胶", L"尼龙",
};
enum AppearanceControl {
    AppHeading=1000, AppTarget, AppColorLabel, AppColor, AppColorHex,
    AppMaterialLabel, AppMaterial, AppMaterialText, AppApply, AppFeedback, AppBack, AppEnd
};
std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    if (n<=0) return std::wstring(s.begin(),s.end());
    std::wstring out(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n);
    return out;
}
std::string toUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if (n<=0) throw std::invalid_argument("Text is not valid Unicode");
    std::string out(size_t(n),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}
}

void Panel::initAppearance() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create appearance controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
        return c;
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=22,DWORD flags=SS_NOPREFIX) {
        return make(id,L"STATIC",s,14,y,264,h,flags|SS_LEFT);
    };
    label(AppHeading,ui::tr(L"对象外观  ·  颜色与材质"),4,24);
    label(AppTarget,L"",34,46);
    label(AppColorLabel,ui::tr(L"颜色预设（可编辑下方 #RRGGBB）"),86,20);
    make(AppColor,L"COMBOBOX",L"",14,108,264,120,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    auto hex=make(AppColorHex,L"EDIT",L"",14,136,264,26,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    SendMessageW(hex,EM_SETLIMITTEXT,16,0);
    label(AppMaterialLabel,ui::tr(L"材质预设（可编辑下方名称，最多 64 字节）"),174,40);
    make(AppMaterial,L"COMBOBOX",L"",14,220,264,140,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    auto material=make(AppMaterialText,L"EDIT",L"",14,248,264,26,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    SendMessageW(material,EM_SETLIMITTEXT,128,0);
    label(AppFeedback,ui::tr(L"颜色用于视口显示与 3MF 输出；材质名写入 3MF 基础材料。外观修改进入撤销历史，不分离特征历史。"),286,120);
    make(AppApply,L"BUTTON",ui::tr(L"应用外观"),14,416,264,32,WS_TABSTOP);
    make(AppBack,L"BUTTON",ui::tr(L"返回工作区  Esc"),14,576,264,32,WS_TABSTOP);
    for (int i=AppHeading;i<AppEnd;++i) ShowWindow(item(i),SW_HIDE);
}

void Panel::refreshAppearancePage() {
    if (!appearanceMode) return;
    const Body* body=nullptr;
    if (active>0) {
        try { body=&doc.get(active); } catch (const std::exception&) {}
    }
    std::wstring target;
    if (body) {
        target=ui::fmt(L"目标实体：#{}  {}",body->id,body->name);
        if (!body->visible) target+=ui::tr(L"（隐藏）");
    } else target=ui::tr(L"未选中实体；请返回工作区选择对象后再进入。");
    SetWindowTextW(item(AppTarget),target.c_str());
    // Populate presets once, then select the preset matching the current value
    // when possible (custom values remain in the text fields).
    auto color=item(AppColor);
    if (SendMessageW(color,CB_GETCOUNT,0,0)==0) {
        for (int i=0;i<int(std::size(colorPresets));++i) {
            auto text=std::format(L"{}  {}",ui::tr(colorPresets[i].key),fromUtf8(colorPresets[i].hex));
            SendMessageW(color,CB_ADDSTRING,0,LPARAM(text.c_str()));
        }
        for (auto name:materialPresets)
            SendMessageW(item(AppMaterial),CB_ADDSTRING,0,LPARAM(ui::tr(name)));
    }
    if (body) {
        int colorIndex=-1;
        for (int i=0;i<int(std::size(colorPresets));++i)
            if (body->color==colorPresets[i].hex) colorIndex=i;
        SendMessageW(color,CB_SETCURSEL,colorIndex,0);
        int materialIndex=-1;
        const auto material=fromUtf8(body->material);
        for (int i=0;i<int(std::size(materialPresets));++i)
            if (material==materialPresets[i] || material==ui::tr(materialPresets[i]))
                materialIndex=i;
        SendMessageW(item(AppMaterial),CB_SETCURSEL,materialIndex,0);
        SetWindowTextW(item(AppColorHex),fromUtf8(body->color).c_str());
        SetWindowTextW(item(AppMaterialText),fromUtf8(body->material).c_str());
    } else {
        SendMessageW(color,CB_SETCURSEL,WPARAM(-1),0);
        SendMessageW(item(AppMaterial),CB_SETCURSEL,WPARAM(-1),0);
        SetWindowTextW(item(AppColorHex),L"");
        SetWindowTextW(item(AppMaterialText),L"");
    }
    for (int id:{AppColor,AppColorHex,AppMaterial,AppMaterialText,AppApply})
        EnableWindow(item(id),body!=nullptr);
}

void Panel::beginAppearance() {
    if (drawing || editing || measuring || projectMode || featureMode || advancedMode || appearanceMode) return;
    appearanceMode=true;
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=AppHeading;i<AppEnd;++i) ShowWindow(item(i),SW_SHOW);
    refreshAppearancePage();
    SetFocus(parent);
    InvalidateRect(parent,nullptr,false);
}

void Panel::endAppearance() {
    if (!appearanceMode) return;
    for (int i=AppHeading;i<AppEnd;++i) ShowWindow(item(i),SW_HIDE);
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    appearanceMode=false;
    refresh(false);
    SetFocus(parent);
}

void Panel::appearanceCommand(int id,int code) try {
    if (!appearanceMode) return;
    if (id==AppBack && code==BN_CLICKED) { endAppearance(); return; }
    if (id==AppColor && code==CBN_SELCHANGE) {
        int index=int(SendMessageW(item(AppColor),CB_GETCURSEL,0,0));
        if (index>=0 && index<int(std::size(colorPresets))) {
            SetWindowTextW(item(AppColorHex),fromUtf8(colorPresets[index].hex).c_str());
            SetWindowTextW(item(AppFeedback),ui::tr(L"已选择颜色预设；点击“应用外观”生效。"));
        }
        return;
    }
    if (id==AppMaterial && code==CBN_SELCHANGE) {
        int index=int(SendMessageW(item(AppMaterial),CB_GETCURSEL,0,0));
        if (index>=0 && index<int(std::size(materialPresets))) {
            SetWindowTextW(item(AppMaterialText),ui::tr(materialPresets[index]));
            SetWindowTextW(item(AppFeedback),ui::tr(L"已选择材质预设；点击“应用外观”生效。"));
        }
        return;
    }
    if (id!=AppApply || code!=BN_CLICKED) return;
    if (active<=0) {
        SetWindowTextW(item(AppFeedback),ui::tr(L"没有选中实体。请返回工作区选择对象。"));
        return;
    }
    wchar_t hex[32]{}, material[160]{};
    GetWindowTextW(item(AppColorHex),hex,32);
    GetWindowTextW(item(AppMaterialText),material,160);
    try {
        const std::string hexBytes=toUtf8(hex);
        const std::string materialBytes=toUtf8(material);
        doc.setAppearance(active,hexBytes,materialBytes);
        status(true);
        refresh(false);
        refreshAppearancePage();
        auto applied=ui::fmt(L"已应用：#{}  {}",active,doc.get(active).name);
        applied+=L"  ·  "+fromUtf8(doc.get(active).color)+L"  ·  "+fromUtf8(doc.get(active).material);
        applied+=std::format(L"  ·  {:.3f} mm³",doc.get(active).solid.metrics().volume_mm3);
        SetWindowTextW(item(AppFeedback),applied.c_str());
    } catch (const std::exception& error) {
        SetWindowTextW(item(AppFeedback),ui::fmt(
            L"无法应用外观：{}。颜色格式为 #RRGGBB（6 位十六进制），材质不能为空且不超过 64 字节。",
            fromUtf8(error.what())).c_str());
    }
} catch (const std::exception& error) {
    SetWindowTextW(item(AppFeedback),ui::fmt(L"外观操作失败：{}。",fromUtf8(error.what())).c_str());
}

void Panel::verifyR20(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto feedback=[&] {
        wchar_t text[512]{};
        GetWindowTextW(item(AppFeedback),text,512);
        return std::wstring(text);
    };
    load({},{});
    doc.add(L"彩色底座",Solid::box(20,20,4));
    doc.add(L"隐藏球",Solid::sphere(5,{30,0,5}));
    active=1;
    refresh(true);
    SendMessageW(parent,WM_KEYDOWN,'C',0);
    check(appearanceMode && SendMessageW(item(AppColor),CB_GETCOUNT,0,0)==9 &&
          SendMessageW(item(AppMaterial),CB_GETCOUNT,0,0)==8,
          "R20 appearance page opens with color and material presets");
    SetWindowTextW(item(AppColorHex),L"#d9534f");
    SetWindowTextW(item(AppMaterialText),L"不锈钢 304");
    press(AppApply);
    check(doc.get(1).color=="#D9534F" && doc.get(1).material=="不锈钢 304" &&
          feedback().find(L"已应用")!=std::wstring::npos,
          "R20 applying a custom color and UTF-8 material updates the active body");
    check(doc.canUndo(),"R20 appearance edit is recorded as an undoable metadata step");
    doc.undo();
    check(doc.get(1).color=="#4A90D9" && doc.get(1).material=="ABS",
          "R20 undo restores the previous appearance");
    doc.redo();
    check(doc.get(1).color=="#D9534F" && doc.get(1).material=="不锈钢 304",
          "R20 redo restores the new appearance");
    doc.toggle(2); // hidden reference objects are omitted from 3MF
    files::Path out=L"r20-appearance.3mf";
    std::error_code ec;
    std::filesystem::remove(out,ec);
    files::export3mf(doc,out);
    std::ifstream in(out,std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)),{});
    in.close();
    auto summary=exchange::inspect3mf(bytes);
    check(summary.unit=="millimeter" && summary.objects.size()==1 &&
          summary.objects[0].color=="#D9534F" && summary.objects[0].material=="不锈钢 304" &&
          summary.objects[0].triangles>0 && summary.triangles==summary.objects[0].triangles,
          "R20 3MF export carries the chosen color/material and omits hidden bodies");
    std::filesystem::remove(out,ec);
    check(!std::filesystem::exists(out),"R20 temporary 3MF file is removed");
    SendMessageW(parent,WM_KEYDOWN,VK_ESCAPE,0);
    check(!appearanceMode,"R20 appearance page returns to the workspace");
    log<<"R20 color=#D9534F material=3MF objects=1 triangles="<<summary.triangles<<std::endl;
}
