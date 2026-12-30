// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <iostream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace rad3d;

// True for Han ideographs and full-width/CJK punctuation that should never
// appear in translated UI chrome. The middle dot U+00B7 used in English labels
// is deliberately not included.
bool hasCjk(std::wstring_view text) {
    for (wchar_t c: text) {
        const unsigned cp=static_cast<unsigned>(c);
        if ((cp>=0x3400 && cp<=0x9FFF) || (cp>=0xF900 && cp<=0xFAFF) ||
            (cp>=0x20000 && cp<=0x2FA1F) || (cp>=0x3000 && cp<=0x303F) ||
            (cp>=0xFF00 && cp<=0xFFEF))
            return true;
    }
    return false;
}
std::wstring controlText(HWND h) {
    const int length=GetWindowTextLengthW(h);
    if (length<=0) return {};
    std::wstring text(size_t(length)+1,L'\0');
    const int got=GetWindowTextW(h,text.data(),length+1);
    text.resize(size_t(std::max(got,0)));
    return text;
}
std::wstring className(HWND h) {
    wchar_t name[80]{};
    GetClassNameW(h,name,80);
    return name;
}
std::string narrowForLog(std::wstring_view text) {
    std::string out;
    for (wchar_t c: text) out.push_back(c>0x20 && c<0x7f ? static_cast<char>(c) : '?');
    return out;
}
struct ScanResult {
    std::vector<std::wstring> bad;
    int checked=0;
};
ScanResult scanWindow(HWND parent) {
    ScanResult result;
    for (HWND child=GetWindow(parent,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        if (!IsWindowVisible(child)) continue;
        const auto cls=className(child);
        // Edits hold user input/parameters; list boxes hold user data names.
        // Their surrounding labels, headers and buttons are still checked.
        if (cls==L"Edit" || cls==L"ListBox") continue;
        const auto text=controlText(child);
        if (text.empty()) continue;
        ++result.checked;
        if (hasCjk(text)) result.bad.push_back(cls+L": "+text);
    }
    return result;
}
}

void Panel::verifyI18n(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* name) {
        if (!ok) throw std::runtime_error(name);
        log<<"PASS "<<name<<std::endl;
    };
    check(i18n::language()==i18n::Language::English,
          "i18n window starts in English when requested");
    i18n::clearMissingForTest();
    int totalControls=0;
    auto requireClean=[&](const char* where) {
        InvalidateRect(parent,nullptr,true);
        UpdateWindow(parent);
        auto scan=scanWindow(parent);
        totalControls+=scan.checked;
        for (const auto& bad:scan.bad)
            log<<"UNTRANSLATED ["<<where<<"] "<<narrowForLog(bad)<<std::endl;
        check(scan.bad.empty(),where);
        check(scan.checked>0,where);
    };

    // Deterministic ASCII user data so data names are never mistaken for UI
    // chrome; all fixed labels/buttons/combos/feedback must be English.
    load({},{});
    doc.add(L"Base body",Solid::box(40,30,6));
    Sketch section;
    section.name=L"Section A";
    section.plane=Plane::base(0);
    section.profiles.push_back(Profile::rectangle({-10,-10},{10,10}));
    section.visible=true;
    doc.putSketch(section);
    Sketch pathSketch;
    pathSketch.name=L"Path B";
    pathSketch.plane=Plane::base(1);
    pathSketch.profiles.push_back(Profile::circle({0,0},2));
    pathSketch.visible=true;
    doc.putSketch(pathSketch);
    active=1;
    refresh(true);
    requireClean("normal workspace controls are English");

    beginSketch();
    requireClean("sketch page controls are English");
    endSketch(false);

    beginTool();
    requireClean("tool page controls are English");
    finishTool(false);

    beginMeasure();
    requireClean("measure page controls are English");
    endMeasure();

    beginProjects();
    requireClean("project page controls are English");
    endProjects();

    beginFeatures();
    requireClean("feature page controls are English");
    endFeatures();

    beginAppearance();
    requireClean("appearance page controls are English");
    // Exercise the validation feedback path (invalid color token).
    SetWindowTextW(item(1004),L"#zzzzzz"); // AppearanceColorHex
    SendMessageW(item(1008),BM_CLICK,0,0); // AppearanceApply
    requireClean("appearance error feedback is English");
    endAppearance();

    beginAdvanced();
    requireClean("loft/sweep page controls are English");
    endAdvanced();

    const auto missing=i18n::missingKeysForTest();
    for (const auto& key:missing)
        log<<"MISSING TRANSLATION "<<narrowForLog(key)<<std::endl;
    check(missing.empty(),"all looked-up UI strings have English translations");
    log<<"i18n window checks passed: "<<totalControls<<" control texts scanned in 8 UI states, missing=0"<<std::endl;
}
