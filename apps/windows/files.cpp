// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <commdlg.h>
#include <algorithm>
#include <chrono>
#include <ostream>
#include <stdexcept>

namespace {
using namespace rad3d;
using files::Path;
enum Action { NewProject=1, Open, Save, SaveAs, Import, Step, Stl, Projects, Features, Appearance, Advanced, ThreeMf, Language };
Path dialog(HWND owner,int action) {
    bool writing=action!=Import && action!=Open;
    wchar_t buffer[32768]{};
    OPENFILENAMEW f{};
    f.lStructSize=sizeof(f);
    f.hwndOwner=owner;
    f.lpstrFile=buffer;
    f.nMaxFile=DWORD(std::size(buffer));
    f.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|
        (writing ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST|OFN_HIDEREADONLY);
    // A filter is a double-NUL list. T() only copies up to the first NUL, so
    // translate the description and keep the pattern bytes beside it.
    auto filter=[&](const wchar_t* label,const wchar_t* pattern) {
        std::wstring text=ui::tr(label);
        text.push_back(L'\0');
        text+=pattern;
        text.push_back(L'\0');
        return text;
    };
    std::wstring filters=filter(L"Rad3D 工程 (*.rad3d)",L"*.rad3d");
    f.lpstrDefExt=L"rad3d";
    if (action==Import) {
        filters=filter(L"三维模型 (*.step;*.stp;*.stl)",L"*.step;*.stp;*.stl");
        f.lpstrDefExt=nullptr;
    } else if (action==Step) {
        filters=filter(L"STEP 实体 (*.step;*.stp)",L"*.step;*.stp");
        f.lpstrDefExt=L"step";
    } else if (action==Stl) {
        filters=filter(L"STL 网格 (*.stl)",L"*.stl");
        f.lpstrDefExt=L"stl";
    } else if (action==ThreeMf) {
        filters=filter(L"3MF 制造格式 (*.3mf)",L"*.3mf");
        f.lpstrDefExt=L"3mf";
    }
    f.lpstrFilter=filters.c_str();
    if (!(writing ? GetSaveFileNameW(&f) : GetOpenFileNameW(&f))) {
        if (CommDlgExtendedError()) throw std::runtime_error("Dialog failed");
        return {};
    }
    Path path(buffer);
    auto ext=path.extension().wstring();
    if (action!=Import && _wcsicmp(ext.c_str(),(std::wstring(L".")+f.lpstrDefExt).c_str()) &&
        !(action==Step && !_wcsicmp(ext.c_str(),L".stp")))
        throw std::invalid_argument("Extension mismatch");
    return path;
}
}

const wchar_t* Panel::state() const {
    switch (saveState) {
    case SaveState::Clean: return path.empty()?ui::tr(L"未命名工程"):ui::tr(L"已保存");
    case SaveState::Dirty: return ui::tr(L"有未保存的更改");
    case SaveState::AutoSaving: return ui::tr(L"正在自动保存…");
    case SaveState::AutoSaved: return ui::tr(L"已自动保存（尚未写入工程文件）");
    case SaveState::AutoFailed: return ui::tr(L"自动保存失败，请检查磁盘");
    case SaveState::Saving: return ui::tr(L"正在保存…");
    case SaveState::SaveFailed: return ui::tr(L"保存失败，工程未写入");
    }
    return L"";
}

void Panel::updateTitle() {
    std::wstring title=(dirty||saveState==SaveState::SaveFailed)?L"* " : L"";
    title+=path.empty() ? ui::tr(L"未命名") : path.filename().wstring();
    title+=ui::tr(L"  —  Rad3D 1.0.0  ·  草图与实体建模");
    switch (saveState) {
    case SaveState::Saving: title+=ui::tr(L"  ·  保存中"); break;
    case SaveState::SaveFailed: title+=ui::tr(L"  ·  保存失败"); break;
    case SaveState::AutoSaving: title+=ui::tr(L"  ·  自动保存中"); break;
    case SaveState::AutoSaved: title+=ui::tr(L"  ·  已自动保存"); break;
    case SaveState::AutoFailed: title+=ui::tr(L"  ·  自动保存失败"); break;
    default: break;
    }
    SetWindowTextW(parent,title.c_str());
    InvalidateRect(parent,nullptr,false);
}

void Panel::status(bool modified) {
    dirty=modified;
    if (parent) KillTimer(parent,902);
    autosaveArmed=false;
    if (!modified) {
        saveState=SaveState::Clean;
        baseRevision=doc.revision();
        autoRevision=doc.revision();
    } else {
        saveState=SaveState::Dirty;
        if (doc.revision()!=autoRevision) scheduleAutosave();
    }
    if (parent) updateTitle();
}

void Panel::scheduleAutosave() {
    if (!parent || !dirty || autosaveArmed || saveState==SaveState::AutoSaving || saveState==SaveState::Saving)
        return;
    autosaveArmed=true;
    autosaveDue=GetTickCount64()+1000;
    SetTimer(parent,902,200,nullptr);
}

void Panel::performAutosave() {
    if (!dirty) return;
    saveState=SaveState::AutoSaving;
    updateTitle();
    try {
        auto title=path.empty()?std::wstring(ui::tr(L"未命名工程")):path.stem().wstring();
        autosaveId=recovery.save(doc,path,title).saveId;
        autoRevision=doc.revision();
        saveState=SaveState::AutoSaved;
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        lastSaveError.assign(error.what(),error.what()+std::char_traits<char>::length(error.what()));
        saveState=SaveState::AutoFailed;
    }
    autosaveArmed=false;
    if (parent) KillTimer(parent,902);
    if (dirty && saveState==SaveState::AutoSaved && doc.revision()!=autoRevision)
        scheduleAutosave();
    updateTitle();
}

void Panel::autosaveTick() {
    if (!dirty) {
        if (autosaveArmed && parent) KillTimer(parent,902);
        autosaveArmed=false;
        return;
    }
    if (saveState==SaveState::AutoSaving || saveState==SaveState::Saving) return;
    if (autosaveArmed && GetTickCount64()<autosaveDue) return;
    if (previewPending()) return; // avoid serializing shared shapes while a preview reads them
    if (doc.revision()==autoRevision && saveState==SaveState::AutoSaved) {
        autosaveArmed=false;
        if (parent) KillTimer(parent,902);
        return;
    }
    autosaveArmed=false;
    performAutosave();
}

void Panel::store(const Path& dest) {
    if (!legacy.empty() && std::filesystem::exists(dest) && std::filesystem::exists(legacy)
        && std::filesystem::equivalent(dest,legacy)) throw std::runtime_error("Choose another file");
    files::SaveOptions options;
    if (!path.empty() && dest==path) {
        options.expectedRevision=baseRevision;
        options.expectedDocumentId=doc.documentId();
    }
    options.backup=true;
    saveState=SaveState::Saving;
    updateTitle();
    try {
        const bool fork=!path.empty() && dest!=path;
        options.mustNotExist=dest!=path;
        auto candidate=fork?doc.independentCopy():doc;
        auto receipt=files::save(candidate,dest,options);
        doc=std::move(candidate);
        path=dest;
        legacy.clear();
        dirty=false;
        baseRevision=receipt.revision;
        autoRevision=receipt.revision;
        saveState=SaveState::Clean;
        autosaveArmed=false;
        if (parent) KillTimer(parent,902);
        if (!fork && !autosaveId.empty()) recovery.discard(doc.documentId(),autosaveId);
        autosaveId.clear();
        updateTitle();
        // R20: manual saves refresh the project's thumbnail sidecar. Capture
        // and encoding are best-effort: a failure never fails the save or
        // removes the project; any previous sidecar stays as it was.
        captureThumbnail(dest);
    } catch (...) {
        dirty=true;
        saveState=SaveState::SaveFailed;
        updateTitle();
        throw;
    }
}

void Panel::replaceScene(Document next,int id) {
    auto previous=std::move(doc);
    int old=active;
    doc=std::move(next);
    active=id;
    try { refresh(true); }
    catch (...) {
        doc=std::move(previous);
        active=old;
        refresh(true);
        throw;
    }
    clearNote();
}

void Panel::load(Document next,Path dest) {
    cancelPreview();
    replaceScene(std::move(next),0);
    autosaveId.clear();
    legacy.clear();
    path=std::move(dest);
    status(false);
    vp->home();
}

void Panel::importModel(const Path& source,double scale) {
    auto next=doc;
    int id=files::importFile(next,source,scale);
    replaceScene(std::move(next),id);
    status(true);
}

bool Panel::confirm() {
    if (!dirty) return true;
    int choice=MessageBoxW(parent,ui::tr(L"当前工程有未保存的更改。是否先保存？"),L"Rad3D",MB_YESNOCANCEL|MB_ICONQUESTION);
    return choice==IDNO || (choice==IDYES && fileAction(Save));
}

bool Panel::fileAction(int action) try {
    if (action==NewProject) {
        if (!confirm()) return false;
        load({},{});
    } else if (action==Save || action==SaveAs) {
        auto dest=action==Save && !path.empty() ? path : dialog(parent,SaveAs);
        if (dest.empty()) return false;
        store(dest);
    } else if (action==Open) {
        auto source=dialog(parent,Open);
        if (source.empty() || !confirm()) return false;
        load(files::open(source),source);
    } else if (action==Import) {
        auto source=dialog(parent,Import);
        if (source.empty()) return false;
        double scale=1;
        if (!_wcsicmp(source.extension().c_str(),L".stl")) {
            int result=MessageBoxW(parent,ui::tr(L"STL 无单位，将作为参考网格导入。\n是：毫米    否：英寸"),ui::tr(L"选择 STL 单位"),MB_YESNOCANCEL);
            if (result==IDCANCEL) return false;
            if (result==IDNO) scale=25.4;
        } else if (MessageBoxW(parent,ui::tr(L"将 STEP 中的实体展开导入。装配关系、颜色和非实体对象不保留。"),ui::tr(L"导入 STEP"),MB_OKCANCEL)!=IDOK) return false;
        importModel(source,scale);
    } else if (action==Step || action==Stl) {
        if (!active) throw std::runtime_error("Empty document");
        int choice=MessageBoxW(parent,ui::tr(L"是：导出全部可见对象\n否：仅导出列表中的当前对象 A"),ui::tr(L"导出范围"),MB_YESNOCANCEL);
        if (choice==IDCANCEL) return false;
        int id=choice==IDYES ? 0 : active;
        if (action==Step) {
            for (auto& b : doc.bodies()) if ((id ? b.id==id : b.visible) && b.solid.isMesh()) {
                MessageBoxW(parent,ui::tr(L"STEP 仅支持精确实体。请隐藏参考网格或单独选择实体。"),ui::tr(L"无法导出"),MB_ICONWARNING);
                return false;
            }
        }
        bool fine=true;
        if (action==Stl) {
            choice=MessageBoxW(parent,ui::tr(L"二进制 STL，坐标按毫米输出。\n是：精细    否：标准\n已有网格保留原精度。"),ui::tr(L"STL 精度"),MB_YESNOCANCEL);
            if (choice==IDCANCEL) return false;
            fine=choice==IDYES;
        }
        auto target=dialog(parent,action);
        if (target.empty()) return false;
        files::exportFile(doc,target,id,fine);
        MessageBoxW(parent,target.c_str(),ui::tr(L"导出完成"),MB_OK);
    } else if (action==ThreeMf) {
        if (doc.bodies().empty()) throw std::runtime_error("Empty document");
        auto target=dialog(parent,ThreeMf);
        if (target.empty()) return false;
        files::export3mf(doc,target);
        MessageBoxW(parent,target.c_str(),ui::tr(L"3MF 导出完成（可见对象、颜色与材质）"),MB_OK);
    } else if (action==Projects) {
        beginProjects();
    } else if (action==Features) {
        beginFeatures();
    }
    return true;
} catch (const std::exception& e) {
    OutputDebugStringA(e.what());
    MessageBoxW(parent,action==Open || action==Import ?
        ui::tr(L"无法读取文件。请检查格式、版本和文件完整性。当前工程未被替换。") :
        ui::tr(L"未能写入文件。请检查扩展名、导出对象、目录权限及磁盘空间。"),
        ui::tr(L"Rad3D 文件操作失败"),MB_ICONERROR);
    return false;
}

void Panel::fileMenu() {
    HMENU menu=CreatePopupMenu();
    AppendMenuW(menu,MF_STRING,NewProject,ui::tr(L"新建工程\tCtrl+N"));
    AppendMenuW(menu,MF_STRING,Open,ui::tr(L"打开工程…\tCtrl+O"));
    AppendMenuW(menu,MF_STRING,Projects,ui::tr(L"项目列表…\tP"));
    AppendMenuW(menu,MF_STRING,Features,ui::tr(L"特征历史…\tE"));
    AppendMenuW(menu,MF_STRING,Appearance,ui::tr(L"对象外观…\tC"));
    AppendMenuW(menu,MF_STRING,Advanced,ui::tr(L"放样 / 扫掠…\tL"));
    AppendMenuW(menu,MF_STRING,Save,ui::tr(L"保存\tCtrl+S"));
    AppendMenuW(menu,MF_STRING,SaveAs,ui::tr(L"另存为…\tCtrl+Shift+S"));
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Import,ui::tr(L"导入 STEP / STL…\tCtrl+I"));
    AppendMenuW(menu,active && !selectedSketch ? MF_STRING : MF_GRAYED,Step,ui::tr(L"导出 STEP…"));
    AppendMenuW(menu,active && !selectedSketch ? MF_STRING : MF_GRAYED,Stl,ui::tr(L"导出 STL…"));
    AppendMenuW(menu,!doc.bodies().empty() ? MF_STRING : MF_GRAYED,ThreeMf,ui::tr(L"导出 3MF…"));
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Language,ui::tr(L"界面语言（中文 / English，重启生效）…"));
    POINT p{132,48};
    ClientToScreen(parent,&p);
    int cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,parent,nullptr);
    DestroyMenu(menu);
    if (cmd==Projects) { beginProjects(); return; }
    if (cmd==Features) { beginFeatures(); return; }
    if (cmd==Appearance) { beginAppearance(); return; }
    if (cmd==Advanced) { beginAdvanced(); return; }
    if (cmd==Language) {
        // The saved choice is read at the next startup; the current session
        // keeps its language and is not switched here. RAD3D_LANG, when set,
        // still takes precedence over the saved value at startup.
        const auto next=i18n::language()==i18n::Language::Chinese ? i18n::Language::English : i18n::Language::Chinese;
        if (i18n::saveLanguage(next))
            MessageBoxW(parent,
                ui::fmt(L"界面语言已保存为 {}。请重启 Rad3D 后生效。若已设置 RAD3D_LANG，启动时以环境变量为准。",
                    i18n::languageName(next)).c_str(),
                ui::tr(L"界面语言"),MB_OK|MB_ICONINFORMATION);
        else
            MessageBoxW(parent,ui::tr(L"无法保存语言设置，请检查设置目录权限。"),
                ui::tr(L"界面语言"),MB_OK|MB_ICONWARNING);
        return;
    }
    if (cmd) fileAction(cmd);
}

bool Panel::shortcut(WPARAM key) {
    switch(key) {
    case 'N': fileAction(NewProject); break;
    case 'O': fileAction(Open); break;
    case 'S': fileAction(GetKeyState(VK_SHIFT)<0 ? SaveAs : Save); break;
    case 'I': fileAction(Import); break;
    default: return false;
    }
    return true;
}

void Panel::verifyFiles(std::ostream& log) {
    auto check=[&](bool ok,const char* msg) {
        if (!ok) throw std::runtime_error(msg);
        log<<"PASS "<<msg<<std::endl;
    };
    store(L"工作区.rad3d");
    store(L"工作区副本.rad3d");
    check(!dirty && path==L"工作区副本.rad3d","save as");
    doc.rename(2,L"更新的底座");
    status(true);
    check(shortcut('S') && !dirty && files::open(path).get(2).name==L"更新的底座","save current copy");
    load(files::open(L"工作区.rad3d"),L"工作区.rad3d");
    check(!doc.canUndo() && doc.get(2).name==L"测试底座" && !doc.get(3).visible,"reopen project");
    files::exportFile(doc,L"底座.step",2);
    files::exportFile(doc,L"底座.stl",2);
    load({},{});
    importModel(L"底座.stl",1);
    check(dirty && doc.get(active).solid.isMesh() &&
          vp->view->Dump("reference.png"),"STL reference view");
    importModel(L"底座.step",1);
    check(doc.bodies().size()==2 && !doc.get(active).solid.isMesh(),"STEP import");
    store(L"混合工程.rad3d");
    load(files::open(path),path);
    check(doc.get(1).solid.isMesh() && !doc.get(2).solid.isMesh(),"mixed reopen");
}
