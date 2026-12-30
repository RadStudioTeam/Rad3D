// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "panel.hpp"
#include "ui_text.hpp"
#include <Image_PixMap.hxx>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <format>
#include <numbers>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace rad3d;
enum ProjectControl {
    ProjectHeading=600, ProjectList, ProjectName, ProjectNameLabel, ProjectNew, ProjectOpen, ProjectRefresh,
    ProjectCopy, ProjectRename, ProjectRecycle, TrashLabel, TrashList, ProjectRestore,
    RecoveryLabel, RecoveryList, RecoverySaveAs, RecoveryOpenManual, RecoveryDiscard,
    ProjectFeedback, ProjectThumb, ProjectThumbHint, ProjectBack, ProjectEnd
};
std::wstring text(HWND control) {
    wchar_t buffer[512]{};
    GetWindowTextW(control,buffer,512);
    return buffer;
}
std::wstring widenAscii(const std::string& s) { return std::wstring(s.begin(),s.end()); }
std::wstring timeLabel(std::int64_t unixSeconds) {
    if (unixSeconds<=0) return ui::tr(L"时间未知");
    std::time_t t=std::time_t(unixSeconds);
    std::tm local{};
    localtime_s(&local,&t);
    wchar_t buffer[32]{};
    if (!std::wcsftime(buffer,32,L"%m-%d %H:%M",&local)) return ui::tr(L"时间未知");
    return buffer;
}
std::wstring stemOf(const files::Path& path) { return path.stem().wstring(); }
const projects::Project* findProject(const std::vector<projects::Project>& items,const std::wstring& name) {
    for (const auto& item:items)
        if (item.name==name) return &item;
    return nullptr;
}

// R20 thumbnail geometry. The sidecar image is 240x160 (3:2) and the project
// page control is 96x64 (the same 3:2 ratio, so LoadImage scales uniformly).
constexpr int thumbImageWidth=240, thumbImageHeight=160;
constexpr int thumbControlWidth=96, thumbControlHeight=64;
constexpr int thumbControlX=180, thumbControlY=484;

void putLittle16(std::string& out,std::size_t offset,std::uint16_t value) {
    out[offset]=static_cast<char>(value&0xffu);
    out[offset+1]=static_cast<char>((value>>8)&0xffu);
}
void putLittle32(std::string& out,std::size_t offset,std::uint32_t value) {
    for (int i=0;i<4;++i)
        out[offset+static_cast<std::size_t>(i)]=static_cast<char>((value>>(8*i))&0xffu);
}
// Encodes a viewport capture (any Image_PixMap format) as a canonical 24-bit
// bottom-up BGR BMP with a 54-byte BITMAPINFOHEADER. Row padding and the
// bottom-up scanline order match what projects::writeThumbnail validates and
// what the Win32 IMAGE_BITMAP loader expects in the sidecar.
std::optional<std::string> encodeBmp(const Image_PixMap& image) {
    if (image.IsEmpty()) return std::nullopt;
    const std::size_t width=image.SizeX(), height=image.SizeY();
    if (width==0 || height==0 || width>2048 || height>2048) return std::nullopt;
    const std::size_t row=((width*3u+3u)/4u)*4u;
    const std::size_t total=54u+row*height;
    if (total>64u*1024u*1024u) return std::nullopt;
    std::string bytes(total,'\0');
    bytes[0]='B'; bytes[1]='M';
    putLittle32(bytes,2,static_cast<std::uint32_t>(total));
    putLittle32(bytes,10,54);
    putLittle32(bytes,14,40);
    putLittle32(bytes,18,static_cast<std::uint32_t>(width));
    putLittle32(bytes,22,static_cast<std::uint32_t>(height));
    putLittle16(bytes,26,1);
    putLittle16(bytes,28,24);
    putLittle32(bytes,30,0);
    putLittle32(bytes,34,static_cast<std::uint32_t>(row*height));
    auto toByte=[](double value) {
        return static_cast<unsigned char>(std::clamp(value,0.0,1.0)*255.0+0.5);
    };
    for (std::size_t y=0;y<height;++y) {
        auto* line=reinterpret_cast<unsigned char*>(bytes.data()+54u+row*(height-1u-y));
        for (std::size_t x=0;x<width;++x) {
            // PixelColor takes column,row with row 0 at the top and returns the
            // stored sRGB components when linearization is off.
            const Quantity_Color rgb=image.PixelColor(static_cast<int>(x),static_cast<int>(y),false).GetRGB();
            line[x*3]=toByte(rgb.Blue());
            line[x*3+1]=toByte(rgb.Green());
            line[x*3+2]=toByte(rgb.Red());
        }
    }
    return bytes;
}
}

void Panel::initProjects() {
    auto make=[&](int id,LPCWSTR type,LPCWSTR label,int x,int y,int w,int h,DWORD flags) {
        auto c=CreateWindowExW(0,type,label,WS_CHILD|flags,x,y+60,w,h,parent,
                               HMENU(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        if (!c) throw std::runtime_error("Cannot create project controls");
        SendMessageW(c,WM_SETFONT,WPARAM(font),TRUE);
        return c;
    };
    auto label=[&](int id,LPCWSTR s,int y,int h=20,int w=264) { make(id,L"STATIC",s,14,y,w,h,SS_NOPREFIX); };
    auto button=[&](int id,LPCWSTR s,int x,int y,int w) {
        make(id,L"BUTTON",s,x,y,w,28,WS_TABSTOP);
    };
    auto list=[&](int id,int y,int h) {
        make(id,L"LISTBOX",L"",14,y,264,h,WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT);
    };
    label(ProjectHeading,ui::tr(L"项目列表  ·  本地工程"),4,22);
    list(ProjectList,28,96);
    // "工程名称（新建/复制工程/重命名/恢复）" measures 273px at the 15px UI
    // font, so this one label is 278px wide (padded to the panel edge) to keep
    // the whole hint visible on its single line.
    label(ProjectNameLabel,ui::tr(L"工程名称（新建/复制工程/重命名/恢复）"),130,20,278);
    auto nameEdit=make(ProjectName,L"EDIT",L"",14,152,264,24,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    SendMessageW(nameEdit,EM_SETLIMITTEXT,120,0);
    button(ProjectNew,ui::tr(L"新建"),14,182,84);
    button(ProjectOpen,ui::tr(L"打开"),103,182,92);
    button(ProjectRefresh,ui::tr(L"刷新"),200,182,78);
    button(ProjectCopy,ui::tr(L"复制工程"),14,216,84);
    button(ProjectRename,ui::tr(L"重命名"),103,216,92);
    button(ProjectRecycle,ui::tr(L"移入回收站"),200,216,78);
    label(TrashLabel,ui::tr(L"回收站  ·  选中后可恢复"),250,20);
    list(TrashList,272,54);
    button(ProjectRestore,ui::tr(L"恢复到项目列表（使用上方名称）"),14,332,264);
    label(RecoveryLabel,ui::tr(L"自动保存恢复候选"),366,20);
    list(RecoveryList,388,62);
    // The English recovery labels are wider than the Chinese ones at the 15px UI
    // font ("Restore as copy" measures 116px), so English uses a wider first
    // button and a tighter row; the Chinese layout stays as it was.
    const bool english=rad3d::i18n::language()==rad3d::i18n::Language::English;
    button(RecoverySaveAs,ui::tr(L"恢复另存"),14,456,english?122:84);
    button(RecoveryOpenManual,ui::tr(L"打开上次版本"),english?139:103,456,english?76:92);
    button(RecoveryDiscard,ui::tr(L"放弃恢复"),english?218:200,456,english?60:78);
    make(ProjectFeedback,L"STATIC",L"",14,492,160,56,SS_NOPREFIX);
    // R20: selected-project thumbnail and its "no thumbnail" placeholder share
    // one 3:2 slot to the right of the feedback text, above the back button.
    make(ProjectThumb,L"STATIC",L"",thumbControlX,thumbControlY,thumbControlWidth,thumbControlHeight,
         SS_BITMAP|SS_CENTERIMAGE|SS_REALSIZEIMAGE);
    make(ProjectThumbHint,L"STATIC",ui::tr(L"无缩略图"),thumbControlX,thumbControlY,thumbControlWidth,thumbControlHeight,
         SS_CENTER|SS_CENTERIMAGE|SS_NOPREFIX|WS_BORDER);
    button(ProjectBack,ui::tr(L"返回工作区  P / Esc"),14,554,264);
    for (int i=ProjectHeading;i<ProjectEnd;++i) ShowWindow(item(i),SW_HIDE);
}

void Panel::projectMessage(const wchar_t* message) {
    SetWindowTextW(item(ProjectFeedback),message);
}

void Panel::beginProjects() {
    if (drawing || editing || projectMode) return;
    projectMode=true;
    thumbnailFocus=0;
    for (auto c:normalControls) ShowWindow(c,SW_HIDE);
    for (int i=ProjectHeading;i<ProjectEnd;++i) ShowWindow(item(i),SW_SHOW);
    refreshProjects();
    if (GetWindowTextLengthW(item(ProjectFeedback))==0)
        projectMessage(ui::tr(L"选择工程打开，或输入名称后新建 / 复制。移入回收站后可恢复。"));
    InvalidateRect(parent,nullptr,false);
}

void Panel::endProjects() {
    if (!projectMode) return;
    for (int i=ProjectHeading;i<ProjectEnd;++i) ShowWindow(item(i),SW_HIDE);
    releaseProjectThumbnail();
    thumbnailFocus=0;
    for (auto c:normalControls) ShowWindow(c,SW_SHOW);
    projectMode=false;
    refresh(false);
    SetFocus(parent);
}

void Panel::updateProjectButtons() {
    int p=int(SendMessageW(item(ProjectList),LB_GETCURSEL,0,0));
    int t=int(SendMessageW(item(TrashList),LB_GETCURSEL,0,0));
    int r=int(SendMessageW(item(RecoveryList),LB_GETCURSEL,0,0));
    bool psel=p>=0 && p<int(projectItems.size());
    bool tsel=t>=0 && t<int(trashItems.size());
    bool rsel=r>=0 && r<int(recoveryItems.size());
    for (int id:{ProjectOpen,ProjectCopy,ProjectRename,ProjectRecycle}) EnableWindow(item(id),psel);
    EnableWindow(item(ProjectRestore),tsel);
    EnableWindow(item(RecoverySaveAs),rsel && recoveryItems[size_t(r)].valid);
    EnableWindow(item(RecoveryOpenManual),rsel && !recoveryItems[size_t(r)].originalPath.empty() &&
        std::filesystem::exists(recoveryItems[size_t(r)].originalPath));
    EnableWindow(item(RecoveryDiscard),rsel && recoveryItems[size_t(r)].valid &&
        !recoveryItems[size_t(r)].saveId.empty());
    updateProjectThumbnail();
}

void Panel::releaseProjectThumbnail() {
    if (parent && IsWindow(parent)) {
        if (auto thumb=item(ProjectThumb)) SendMessageW(thumb,STM_SETIMAGE,IMAGE_BITMAP,0);
    }
    if (thumbnailBitmap) {
        DeleteObject(thumbnailBitmap);
        thumbnailBitmap=nullptr;
    }
}

void Panel::updateProjectThumbnail() {
    if (!parent || !IsWindow(parent)) return;
    auto thumb=item(ProjectThumb);
    auto hint=item(ProjectThumbHint);
    if (!thumb || !hint) return;
    HBITMAP next=nullptr;
    // Trash entries and recovery candidates never own a thumbnail: only the
    // active project selected in the project list can show its sidecar.
    if (thumbnailFocus==0) {
        int row=int(SendMessageW(item(ProjectList),LB_GETCURSEL,0,0));
        if (row>=0 && row<int(projectItems.size())) {
            const auto& project=projectItems[size_t(row)];
            if (project.hasThumbnail) {
                auto sidecar=projects::thumbnailFor(project.path);
                next=static_cast<HBITMAP>(LoadImageW(nullptr,sidecar.c_str(),IMAGE_BITMAP,
                    thumbControlWidth,thumbControlHeight,LR_LOADFROMFILE));
            }
        }
    }
    // Detach before deleting: the static control must never reference a freed
    // GDI bitmap. A missing or unreadable sidecar simply keeps the placeholder.
    SendMessageW(thumb,STM_SETIMAGE,IMAGE_BITMAP,0);
    if (thumbnailBitmap) {
        DeleteObject(thumbnailBitmap);
        thumbnailBitmap=nullptr;
    }
    if (next) {
        thumbnailBitmap=next;
        SendMessageW(thumb,STM_SETIMAGE,IMAGE_BITMAP,LPARAM(next));
        ShowWindow(thumb,SW_SHOW);
        ShowWindow(hint,SW_HIDE);
    } else {
        SetWindowTextW(hint,ui::tr(L"无缩略图"));
        ShowWindow(thumb,SW_HIDE);
        ShowWindow(hint,SW_SHOW);
    }
}

void Panel::captureThumbnail(const files::Path& projectPath) {
    // Best-effort by contract: this is called after a successful manual save
    // and must never make the save look failed or leave a half-written sidecar.
    try {
        if (!vp || vp->view.IsNull()) return;
        Image_PixMap image;
        if (!vp->view->ToPixMap(image,thumbImageWidth,thumbImageHeight,Graphic3d_BT_RGB,true)) {
            OutputDebugStringA("Rad3D thumbnail capture failed: ToPixMap returned false\n");
            return;
        }
        auto bytes=encodeBmp(image);
        if (!bytes) {
            OutputDebugStringA("Rad3D thumbnail capture failed: cannot encode the viewport image\n");
            return;
        }
        projects::writeThumbnail(projectPath,*bytes);
    } catch (const std::exception& error) {
        OutputDebugStringA("Rad3D thumbnail sidecar not updated: ");
        OutputDebugStringA(error.what());
        OutputDebugStringA("\n");
    } catch (...) {
        OutputDebugStringA("Rad3D thumbnail sidecar not updated\n");
    }
}

void Panel::refreshProjects() {
    int prevProject=int(SendMessageW(item(ProjectList),LB_GETCURSEL,0,0));
    int prevTrash=int(SendMessageW(item(TrashList),LB_GETCURSEL,0,0));
    int prevRecovery=int(SendMessageW(item(RecoveryList),LB_GETCURSEL,0,0));
    try {
        library.ensure();
        recovery.ensure();
        projectItems=library.list();
        trashItems=library.trash();
        recoveryItems=recovery.list();
    } catch (const std::exception& error) {
        projectItems.clear(); trashItems.clear(); recoveryItems.clear();
        auto message=ui::fmt(L"无法读取项目目录：{}",widenAscii(error.what()));
        projectMessage(message.c_str());
    }
    SendMessageW(item(ProjectList),LB_RESETCONTENT,0,0);
    for (const auto& p:projectItems) {
        std::wstring label=p.name;
        if (!p.valid) {
            label+=ui::tr(p.backupAvailable?L"  ·  主文件损坏（可读备份）":L"  ·  损坏");
        } else {
            label+=ui::fmt(L"  ·  r{}",p.revision);
            if (p.backupAvailable) label+=ui::tr(L"  ·  有备份");
        }
        SendMessageW(item(ProjectList),LB_ADDSTRING,0,LPARAM(label.c_str()));
    }
    SendMessageW(item(TrashList),LB_RESETCONTENT,0,0);
    for (const auto& t:trashItems) {
        auto label=t.name+L"  ·  "+timeLabel(t.deletedUnix)+(t.backupAvailable?ui::tr(L"  ·  有备份"):L"");
        SendMessageW(item(TrashList),LB_ADDSTRING,0,LPARAM(label.c_str()));
    }
    SendMessageW(item(RecoveryList),LB_RESETCONTENT,0,0);
    for (const auto& r:recoveryItems) {
        std::wstring label=r.title.empty()?ui::tr(L"恢复候选"):r.title;
        label+=ui::fmt(L"  ·  r{}",r.revision);
        if (r.savedUnix>0) label+=L"  ·  "+timeLabel(r.savedUnix);
        if (!r.originalPath.empty()) label+=L"  ·  "+r.originalPath.filename().wstring();
        if (!r.valid) label+=ui::tr(L"  ·  损坏");
        else if (r.backupAvailable) label+=ui::tr(L"  ·  可读备份");
        SendMessageW(item(RecoveryList),LB_ADDSTRING,0,LPARAM(label.c_str()));
    }
    auto reselect=[&](int control,int previous,int count) {
        if (count<=0) return -1;
        int row=previous>=0 && previous<count?previous:0;
        SendMessageW(item(control),LB_SETCURSEL,row,0);
        return row;
    };
    int psel=reselect(ProjectList,prevProject,int(projectItems.size()));
    (void)reselect(TrashList,prevTrash,int(trashItems.size()));
    (void)reselect(RecoveryList,prevRecovery,int(recoveryItems.size()));
    if (GetWindowTextLengthW(item(ProjectName))==0 && psel>=0)
        SetWindowTextW(item(ProjectName),projectItems[size_t(psel)].name.c_str());
    updateProjectButtons();
}

bool Panel::openProjectPath(const files::Path& source) {
    try {
        load(library.open(source),source);
        endProjects();
        return true;
    } catch (const std::exception& error) {
        auto message=ui::fmt(L"无法打开工程：{}。文件损坏或版本不受支持，原文件未改动。",widenAscii(error.what()));
        projectMessage(message.c_str());
        return false;
    }
}

void Panel::adoptRecovered(Document document) {
    load(std::move(document),{});
    dirty=true;
    baseRevision=doc.revision();
    autoRevision=doc.revision();
    saveState=SaveState::AutoSaved;
    autosaveArmed=false;
    if (parent) KillTimer(parent,902);
    updateTitle();
}

void Panel::projectCommand(int id,int code) try {
    auto selectedProject=[&]() -> const projects::Project* {
        int row=int(SendMessageW(item(ProjectList),LB_GETCURSEL,0,0));
        return row>=0 && row<int(projectItems.size())?&projectItems[size_t(row)]:nullptr;
    };
    auto selectedTrash=[&]() -> const projects::TrashEntry* {
        int row=int(SendMessageW(item(TrashList),LB_GETCURSEL,0,0));
        return row>=0 && row<int(trashItems.size())?&trashItems[size_t(row)]:nullptr;
    };
    auto selectedRecovery=[&]() -> const recovery::Record* {
        int row=int(SendMessageW(item(RecoveryList),LB_GETCURSEL,0,0));
        return row>=0 && row<int(recoveryItems.size())?&recoveryItems[size_t(row)]:nullptr;
    };
    auto selectProjectPath=[&](const files::Path& dest) {
        for (int i=0;i<int(projectItems.size());++i) {
            if (projectItems[size_t(i)].path==dest) {
                SendMessageW(item(ProjectList),LB_SETCURSEL,i,0);
                SetWindowTextW(item(ProjectName),projectItems[size_t(i)].name.c_str());
                break;
            }
        }
    };
    if (id==ProjectList && code==LBN_SELCHANGE) {
        thumbnailFocus=0;
        if (auto* p=selectedProject()) SetWindowTextW(item(ProjectName),p->name.c_str());
        updateProjectButtons();
        return;
    }
    if (id==TrashList && code==LBN_SELCHANGE) {
        thumbnailFocus=1;
        if (auto* t=selectedTrash()) SetWindowTextW(item(ProjectName),t->name.c_str());
        updateProjectButtons();
        return;
    }
    if (id==RecoveryList && code==LBN_SELCHANGE) {
        thumbnailFocus=2;
        updateProjectButtons();
        return;
    }
    if (code!=BN_CLICKED) return;
    if (id==ProjectBack) { endProjects(); return; }
    if (id==ProjectRefresh) {
        thumbnailFocus=0;
        refreshProjects();
        projectMessage(ui::tr(L"已刷新项目、回收站和恢复候选。"));
        return;
    }
    if (id==ProjectNew) {
        auto name=projects::normalizeName(text(item(ProjectName)));
        if (name.empty()) name=ui::tr(L"未命名工程");
        if (dirty && !confirm()) return;
        try {
            auto dest=library.create(name,Document{});
            auto incoming=files::open(dest);
            load(std::move(incoming),dest);
            endProjects();
        } catch (const std::exception& error) {
            thumbnailFocus=0;
            refreshProjects();
            auto message=ui::fmt(L"无法新建：{}。请更换名称，原工程未被改动。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==ProjectOpen) {
        auto* p=selectedProject();
        if (!p) return;
        if (dirty && !confirm()) return;
        openProjectPath(p->path);
        return;
    }
    if (id==ProjectCopy) {
        auto* p=selectedProject();
        if (!p) return;
        auto sourceName=projects::normalizeName(p->name);
        auto entered=projects::normalizeName(text(item(ProjectName)));
        if (entered.empty() || entered==sourceName) entered=sourceName+ui::tr(L" 副本");
        try {
            auto dest=library.copy(p->path,entered);
            thumbnailFocus=0;
            refreshProjects();
            selectProjectPath(dest);
            updateProjectButtons();
            projectMessage(ui::tr(L"已复制为独立工程；新副本有独立文档标识，修改副本不影响原件。"));
        } catch (const std::exception& error) {
            auto message=ui::fmt(L"无法复制工程：{}。请更换名称。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==ProjectRename) {
        auto* p=selectedProject();
        if (!p) return;
        auto entered=projects::normalizeName(text(item(ProjectName)));
        if (entered.empty()) { projectMessage(ui::tr(L"请输入新的工程名称。")); return; }
        auto oldPath=p->path;
        bool current=!path.empty() && path.lexically_normal()==oldPath.lexically_normal();
        try {
            auto dest=library.rename(oldPath,entered);
            if (current) {
                path=dest;
                updateTitle();
            }
            thumbnailFocus=0;
            refreshProjects();
            selectProjectPath(dest);
            updateProjectButtons();
            projectMessage(ui::tr(L"已重命名工程，备份文件同步改名。"));
        } catch (const std::exception& error) {
            auto message=ui::fmt(L"无法重命名：{}。原工程未改动。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==ProjectRecycle) {
        auto* p=selectedProject();
        if (!p) return;
        auto oldPath=p->path;
        bool current=!path.empty() && path.lexically_normal()==oldPath.lexically_normal();
        if (current && dirty && !confirm()) return;
        try {
            library.recycle(oldPath);
            if (current) load({},{});
            // The recycled project is now a trash entry: show the placeholder.
            thumbnailFocus=1;
            refreshProjects();
            if (!trashItems.empty()) {
                SendMessageW(item(TrashList),LB_SETCURSEL,0,0);
                SetWindowTextW(item(ProjectName),trashItems[0].name.c_str());
                updateProjectButtons();
            }
            projectMessage(ui::tr(L"已移入回收站；可在下方选中后恢复，原文件未被删除。"));
        } catch (const std::exception& error) {
            auto message=ui::fmt(L"无法移入回收站：{}。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==ProjectRestore) {
        auto* t=selectedTrash();
        if (!t) return;
        auto entered=projects::normalizeName(text(item(ProjectName)));
        if (entered.empty()) entered=t->name;
        try {
            auto dest=library.restore(t->path,entered);
            thumbnailFocus=0;
            refreshProjects();
            selectProjectPath(dest);
            updateProjectButtons();
            projectMessage(ui::tr(L"已恢复到项目列表。"));
        } catch (const std::exception& error) {
            auto message=ui::fmt(L"无法恢复：{}。请更换上方名称后再恢复。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==RecoverySaveAs) {
        auto* r=selectedRecovery();
        if (!r) return;
        if (!r->valid) { projectMessage(ui::tr(L"该恢复快照不可读，无法恢复。")); return; }
        if (dirty && !confirm()) return;
        try {
            auto restored=recovery.load(*r).independentCopy();
            adoptRecovered(std::move(restored));
            endProjects();
        } catch (const std::exception& error) {
            auto message=ui::fmt(L"无法恢复自动保存候选：{}。",widenAscii(error.what()));
            projectMessage(message.c_str());
        }
        return;
    }
    if (id==RecoveryOpenManual) {
        auto* r=selectedRecovery();
        if (!r || r->originalPath.empty()) { projectMessage(ui::tr(L"该恢复候选没有可用的上次手动文件路径。")); return; }
        if (!std::filesystem::exists(r->originalPath)) {
            projectMessage(ui::tr(L"上次手动保存的工程文件不存在；可改用“恢复另存”。"));
            return;
        }
        if (dirty && !confirm()) return;
        openProjectPath(r->originalPath);
        return;
    }
    if (id==RecoveryDiscard) {
        auto* r=selectedRecovery();
        if (!r) return;
        if (!r->valid || r->saveId.empty() || !recovery.discard(r->documentId,r->saveId)) {
            refreshProjects();
            projectMessage(ui::tr(L"恢复记录已变化或无法清理，请检查刷新后的列表。"));
            return;
        }
        refreshProjects();
        if (thumbnailFocus==2 && recoveryItems.empty()) {
            thumbnailFocus=0;
            updateProjectButtons();
        }
        projectMessage(ui::tr(L"已放弃恢复候选并清理其快照与备份。"));
        return;
    }
} catch (const std::exception& error) {
    auto message=ui::fmt(L"项目操作失败：{}。",widenAscii(error.what()));
    projectMessage(message.c_str());
}

void Panel::verifyS4(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto press=[&](int control){SendMessageW(item(control),BM_CLICK,0,0);};
    auto choose=[&](int control,int row) {
        SendMessageW(item(control),LB_SETCURSEL,row,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(control,LBN_SELCHANGE),LPARAM(item(control)));
    };
    auto putName=[&](const wchar_t* s){SetWindowTextW(item(ProjectName),s);};
    auto feedback=[&] { return text(item(ProjectFeedback)); };
    auto readAll=[](const files::Path& file) {
        std::ifstream in(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    auto findProject=[&](const std::wstring& name) {
        for (int i=0;i<int(projectItems.size());++i)
            if (projectItems[size_t(i)].name==name) return i;
        return -1;
    };
    auto closeTo=[](double a,double b,double tol=1e-3){return std::abs(a-b)<=tol;};
    // 0. Reopen the S3 sample A project and confirm an oversized fillet is
    // rejected without altering the model, revision, or undo stack.
    auto sampleA=files::open(files::Path(L"s3-sample-a.rad3d"));
    constexpr double pi=std::numbers::pi;
    auto sampleVolume=6*(4000-(4-pi)*9-25*pi);
    check(sampleA.bodies().size()==1 && closeTo(sampleA.get(1).solid.metrics().volume_mm3,sampleVolume) &&
          sampleA.revision()>0,"S4 reopens the saved S3 sample A for continued editing");
    load(sampleA,files::Path(L"s3-sample-a.rad3d"));
    auto beforeRev=doc.revision();
    auto beforeVolume=doc.get(1).solid.metrics().volume_mm3;
    bool filletRejected=false;
    try {
        ToolParams bad;
        bad.kind=ToolKind::Fillet;
        bad.value=1000;
        bad.elements={1};
        doc.apply(1,bad);
    } catch (const std::exception&) { filletRejected=true; }
    check(filletRejected && !doc.canUndo() && doc.revision()==beforeRev &&
          closeTo(doc.get(1).solid.metrics().volume_mm3,beforeVolume),
          "S4 oversized fillet on sample A is rejected with model and undo stack untouched");
    files::Path oldProjects=library.root();
    files::Path oldRecovery=recovery.root();
    files::Path stage=L"s4-ui";
    std::error_code ec;
    std::filesystem::remove_all(stage,ec);
    std::filesystem::create_directories(stage);
    library=projects::Library(stage/L"projects");
    recovery=recovery::Store(stage/L"recovery");
    load({},{});

    // 1. Project page creates a named project; autosave is scheduled, writes
    // a recovery snapshot, then rotates a backup on a second edit.
    SendMessageW(parent,WM_KEYDOWN,'P',0);
    check(projectMode && projectItems.empty() && trashItems.empty() && recoveryItems.empty(),
          "S4 project page lists an empty local library");
    putName(L"样件S4");
    press(ProjectNew);
    auto projectPath=library.root()/L"样件S4.rad3d";
    check(!projectMode && !dirty && path==projectPath && files::inspect(projectPath).valid &&
          files::inspect(projectPath).schemaVersion==23 && doc.revision()==0 &&
          !doc.documentId().empty(),"S4 project page creates and opens a named v23 project");
    addBody(); status(true); refresh(true);
    auto due=autosaveDue>GetTickCount64()?autosaveDue-GetTickCount64():0;
    check(dirty && doc.revision()==1 && saveState==SaveState::Dirty &&
          std::wstring(state())==L"有未保存的更改" && autosaveArmed && due<=5000,
          "S4 edit marks dirty and schedules autosave within five seconds");
    auto started=GetTickCount64();
    Sleep(1100);
    SendMessageW(parent,WM_TIMER,902,0);
    auto elapsed=GetTickCount64()-started;
    auto recs=recovery.list();
    check(recs.size()==1 && recs[0].valid && recs[0].revision==1 && recs[0].originalPath==projectPath &&
          recs[0].title==L"样件S4" && elapsed<5000,
          "S4 autosave timer writes a valid recovery snapshot within five seconds");
    check(saveState==SaveState::AutoSaved && dirty &&
          std::wstring(state())==L"已自动保存（尚未写入工程文件）",
          "S4 autosave reports recovery saved without clearing unsaved state");
    addBody(); status(true); refresh(true);
    check(doc.revision()==2 && dirty && saveState==SaveState::Dirty,"S4 second edit marks dirty again");
    autosaveDue=0;
    autosaveTick();
    recs=recovery.list();
    check(recs.size()==1 && recs[0].revision==2 && recs[0].backupAvailable &&
          files::inspect(projects::backupFor(recs[0].snapshotPath)).valid &&
          files::inspect(projects::backupFor(recs[0].snapshotPath)).revision==1,
          "S4 repeated autosave keeps the previous snapshot as backup");
    store(projectPath);
    check(!dirty && saveState==SaveState::Clean && std::wstring(state())==L"已保存" &&
          files::inspect(projectPath).revision==2 && files::inspect(projects::backupFor(projectPath)).valid &&
          files::inspect(projects::backupFor(projectPath)).revision==0 && recovery.list().empty(),
          "S4 manual save reports saved, writes current revision, keeps backup and clears recovery");
    load(files::open(projectPath),projectPath);
    check(doc.bodies().size()==2 && doc.revision()==2 && baseRevision==2 && !dirty,
          "S4 saved project reopens at its on-disk revision");

    // 2. A stale session cannot overwrite a newer external save.
    auto external=files::open(projectPath);
    external.add(L"外部提交",Solid::box(3,3,3,{100,0,0}));
    files::SaveOptions guard;
    guard.expectedRevision=2;
    guard.expectedDocumentId=external.documentId();
    files::save(external,projectPath,guard);
    auto diskBytes=readAll(projectPath);
    addBody(); status(true); refresh(true);
    bool staleRejected=false;
    try { store(projectPath); } catch (const std::exception&) { staleRejected=true; }
    check(staleRejected && saveState==SaveState::SaveFailed && dirty &&
          std::wstring(state())==L"保存失败，工程未写入" && readAll(projectPath)==diskBytes,
          "S4 stale manual save is rejected, reports failure and preserves newer disk bytes");
    load(files::open(projectPath),projectPath);
    check(doc.bodies().size()==3 && doc.revision()==3 && !dirty,"S4 reload adopts the newest external revision");

    // 3. Project list: copy independence, name conflict, rename, recycle and restore.
    beginProjects();
    check(projectMode && projectItems.size()==1 && projectItems[0].name==L"样件S4" &&
          projectItems[0].valid && projectItems[0].revision==3,"S4 project page lists the saved project and revision");
    choose(ProjectList,0);
    putName(L"副本");
    press(ProjectCopy);
    auto copyPath=library.root()/L"副本.rad3d";
    auto originalBytes=readAll(projectPath);
    auto originalDoc=files::open(projectPath);
    auto copyDoc=files::open(copyPath);
    check(projectItems.size()==2 && copyDoc.documentId()!=originalDoc.documentId() &&
          copyDoc.revision()==0 && copyDoc.bodies().size()==originalDoc.bodies().size() &&
          readAll(projectPath)==originalBytes && feedback().find(L"独立")!=std::wstring::npos,
          "S4 copy creates an independent project and leaves the source bytes untouched");
    putName(L"样件S4");
    press(ProjectCopy);
    check(projectItems.size()==2 && feedback().find(L"无法复制")!=std::wstring::npos &&
          readAll(projectPath)==originalBytes,"S4 same-name copy conflict is rejected with feedback");
    choose(ProjectList,findProject(L"样件S4"));
    putName(L"安装板S4");
    press(ProjectRename);
    auto renamedPath=library.root()/L"安装板S4.rad3d";
    check(path==renamedPath && files::inspect(renamedPath).valid && !std::filesystem::exists(projectPath) &&
          feedback().find(L"已重命名")!=std::wstring::npos,
          "S4 rename updates the open project path and the project file");
    choose(ProjectList,findProject(L"副本"));
    press(ProjectRecycle);
    check(projectItems.size()==1 && trashItems.size()==1 && trashItems[0].name==L"副本" &&
          !std::filesystem::exists(copyPath) && std::filesystem::exists(trashItems[0].path) &&
          feedback().find(L"回收站")!=std::wstring::npos,"S4 recycle moves the project and backup into the trash");
    choose(TrashList,0);
    press(ProjectRestore);
    check(projectItems.size()==2 && trashItems.empty() && std::filesystem::exists(copyPath) &&
          files::inspect(copyPath).valid && findProject(L"副本")>=0,
          "S4 restore returns the recycled project to the library");
    putName(L"安装板S4");
    press(ProjectNew);
    check(projectItems.size()==2 && feedback().find(L"无法新建")!=std::wstring::npos &&
          files::inspect(renamedPath).valid,"S4 same-name new project is rejected with feedback");

    // 4. Damage must not automatically load a backup.
    auto copyOriginal=files::open(copyPath);
    files::save(copyOriginal,copyPath); // creates copyPath.bak
    auto copyBackupBytes=readAll(projects::backupFor(copyPath));
    {
        std::fstream damaged(copyPath,std::ios::binary|std::ios::in|std::ios::out);
        damaged.seekp(40);
        damaged.put(char(0x5a));
    }
    auto damagedBytes=readAll(copyPath);
    refreshProjects();
    choose(ProjectList,findProject(L"副本"));
    press(ProjectOpen);
    check(projectMode && readAll(copyPath)==damagedBytes &&
          readAll(projects::backupFor(copyPath))==copyBackupBytes,
          "S4 corrupt project preserves both files without automatic fallback");
    endProjects();
    load(files::open(renamedPath),renamedPath);

    // 5. Failed manual save (blocked backup path) reports failure, leaves the
    // last valid file intact, and succeeds after the obstacle is removed.
    auto savedRev=doc.revision();
    auto savedBytes=readAll(renamedPath);
    auto blocked=renamedPath;
    blocked+=L".bak";
    std::filesystem::remove_all(blocked,ec);
    std::filesystem::create_directory(blocked);
    addBody(); status(true); refresh(true);
    bool manualFailed=false;
    try { store(renamedPath); } catch (const std::exception&) { manualFailed=true; }
    check(manualFailed && saveState==SaveState::SaveFailed && dirty &&
          std::wstring(state())==L"保存失败，工程未写入" && readAll(renamedPath)==savedBytes &&
          text(parent).find(L"保存失败")!=std::wstring::npos,
          "S4 failed manual save reports failure and leaves the old project intact");
    std::filesystem::remove_all(blocked);
    store(renamedPath);
    check(!dirty && saveState==SaveState::Clean && files::inspect(renamedPath).revision==savedRev+1 &&
          files::inspect(blocked).valid && files::inspect(blocked).revision==savedRev,
          "S4 manual save succeeds after the write obstacle is cleared");

    // 6. Auto-saved edit is recovered as a new untitled copy after restarting
    // with no in-memory document, then saved to a new project file.
    addBody(); status(true); refresh(true);
    auto pendingId=doc.documentId();
    auto pendingRev=doc.revision();
    auto pendingBodies=doc.bodies().size();
    performAutosave();
    check(saveState==SaveState::AutoSaved && recovery.list().size()==1 &&
          recovery.list()[0].revision==pendingRev,"S4 autosave captures the pending edit as a recovery candidate");
    load({},{}); // discard in-memory state: simulates a clean restart for this candidate
    beginProjects();
    check(projectMode && recoveryItems.size()==1 && recoveryItems[0].valid,
          "S4 new session lists the autosave recovery candidate");
    choose(RecoveryList,0);
    press(RecoverySaveAs);
    check(!projectMode && path.empty() && dirty && doc.revision()==pendingRev &&
          doc.bodies().size()==pendingBodies && std::wstring(state()).find(L"自动保存")!=std::wstring::npos,
          "S4 recovery loads the candidate as an untitled dirty copy for Save As");
    check(doc.documentId()!=pendingId,"S4 recovery allocates independent identity");
    performAutosave();
    check(recovery.list().size()==2,"S4 recovery autosaves without replacing original");
    auto recoveredPath=library.root()/L"恢复副本.rad3d";
    store(recoveredPath);
    check(!dirty && saveState==SaveState::Clean && files::inspect(recoveredPath).valid &&
          files::inspect(recoveredPath).revision==pendingRev && recovery.list().size()==1 &&
          recovery.list().front().documentId==pendingId,
          "S4 recovered copy saves as a new project and clears its recovery candidate");
    {
        auto recoveredDoc=files::open(recoveredPath);
        double total=0;
        for (const auto& body:recoveredDoc.bodies()) total+=body.solid.metrics().volume_mm3;
        files::exportFile(recoveredDoc,stage/L"recovered.step");
        auto step=Solid::read_step((stage/L"recovered.step").string());
        check(step.metrics().solid_count==int(recoveredDoc.bodies().size()) &&
              closeTo(step.metrics().volume_mm3,total,1e-2),
              "S4 recovered copy exports a valid STEP that reads back to the same solids");
        files::exportFile(recoveredDoc,stage/L"recovered.stl",0,true);
        std::ifstream stl(stage/L"recovered.stl",std::ios::binary);
        auto mesh=Solid::readMesh(stl);
        check(mesh.isMesh() && mesh.triangles()>0,"S4 recovered copy exports a readable STL");
    }

    check(recovery.discard(pendingId),"S4 explicitly discard original");
    // 7. Project page can discard a recovery candidate.
    Document abandonedDoc;
    abandonedDoc.add(L"待放弃",Solid::box(4,4,4));
    recovery.save(abandonedDoc,L"",L"待放弃候选");
    beginProjects();
    choose(RecoveryList,0);
    press(RecoveryDiscard);
    check(projectMode && recovery.list().empty() && recoveryItems.empty(),
          "S4 project page discards a recovery candidate");
    endProjects();

    // 8. Auto-save failure must be visible and must never look like a successful
    // manual save. A file blocking the recovery root simulates a write failure.
    auto workingRecovery=recovery;
    auto badRoot=stage/L"bad-recovery";
    std::filesystem::remove_all(badRoot,ec);
    { std::ofstream blocker(badRoot,std::ios::binary); blocker<<"not a directory"; }
    recovery=recovery::Store(badRoot);
    addBody(); status(true); refresh(true);
    autosaveDue=0;
    autosaveTick();
    check(saveState==SaveState::AutoFailed && dirty &&
          std::wstring(state())==L"自动保存失败，请检查磁盘" &&
          text(parent).find(L"自动保存失败")!=std::wstring::npos &&
          files::inspect(renamedPath).revision==pendingRev-1 &&
          files::inspect(recoveredPath).revision==pendingRev,
          "S4 autosave failure is reported and the last manual project revision stays intact");
    recovery=workingRecovery;
    load(files::open(recoveredPath),recoveredPath);
    check(!dirty && saveState==SaveState::Clean,"S4 reload clears the failure state");
    log<<"S4 autosave_elapsed_ms="<<elapsed<<" recovered_revision="<<pendingRev<<std::endl;
    std::filesystem::remove_all(stage,ec);
    library=projects::Library(oldProjects);
    recovery=recovery::Store(oldRecovery);
}

void Panel::verifyThumbnail(HWND,std::ostream& log) {
    auto check=[&](bool ok,const char* what) {
        if (!ok) throw std::runtime_error(what);
        log<<"PASS "<<what<<std::endl;
    };
    auto press=[&](int id){SendMessageW(item(id),BM_CLICK,0,0);};
    auto choose=[&](int control,int row) {
        SendMessageW(item(control),LB_SETCURSEL,row,0);
        SendMessageW(parent,WM_COMMAND,MAKEWPARAM(control,LBN_SELCHANGE),LPARAM(item(control)));
    };
    auto putName=[&](const wchar_t* s){SetWindowTextW(item(ProjectName),s);};
    auto readAll=[](const files::Path& file) {
        std::ifstream in(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    auto rowOfProject=[&](const std::wstring& name) {
        for (int i=0;i<int(projectItems.size());++i)
            if (projectItems[size_t(i)].name==name) return i;
        return -1;
    };
    auto hintText=[&] {
        wchar_t buffer[128]{};
        GetWindowTextW(item(ProjectThumbHint),buffer,128);
        return std::wstring(buffer);
    };
    auto shownBitmap=[&] {
        return reinterpret_cast<HBITMAP>(SendMessageW(item(ProjectThumb),STM_GETIMAGE,IMAGE_BITMAP,0));
    };
    // The smoke run keeps the frame hidden, so inspect the controls' own
    // WS_VISIBLE style rather than IsWindowVisible() (which requires every
    // ancestor to be shown).
    auto styleVisible=[](HWND control) { return (GetWindowLongW(control,GWL_STYLE)&WS_VISIBLE)!=0; };
    auto thumbVisible=[&] { return styleVisible(item(ProjectThumb)); };
    auto hintVisible=[&] { return styleVisible(item(ProjectThumbHint)); };
    auto u16=[](const std::string& bytes,std::size_t offset) -> unsigned {
        if (offset+2>bytes.size()) return 0;
        return static_cast<unsigned char>(bytes[offset]) |
               (static_cast<unsigned>(static_cast<unsigned char>(bytes[offset+1]))<<8);
    };
    auto u32=[](const std::string& bytes,std::size_t offset) -> std::uint32_t {
        if (offset+4>bytes.size()) return 0;
        return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset])) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+1]))<<8) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+2]))<<16) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset+3]))<<24);
    };

    files::Path oldProjects=library.root();
    files::Path oldRecovery=recovery.root();
    files::Path stage=L"r20-thumbnail-ui";
    std::error_code ec;
    std::filesystem::remove_all(stage,ec);
    std::filesystem::create_directories(stage);
    library=projects::Library(stage/L"projects");
    recovery=recovery::Store(stage/L"recovery");
    load({},{});

    // 1. A manual save renders the current view offscreen into a 240x160 BMP
    // sidecar beside the saved project.
    doc.add(L"缩略图底座",Solid::box(40,30,12));
    doc.add(L"缩略图凸台",Solid::box(14,14,10,{8,6,12}));
    active=2;
    refresh(true);
    library.ensure();
    auto projectPath=library.root()/L"缩略图样件.rad3d";
    const double aspectBefore=vp->view->Camera()->Aspect();
    const double scaleBefore=vp->view->Scale();
    const gp_Dir directionBefore=vp->view->Camera()->Direction();
    store(projectPath);
    auto sidecar=projects::thumbnailFor(projectPath);
    check(!dirty && saveState==SaveState::Clean && path==projectPath &&
          files::inspect(projectPath).valid && std::filesystem::exists(sidecar) &&
          projects::hasThumbnail(projectPath),
          "R20 manual save writes a valid thumbnail sidecar beside the project file");
    const double aspectAfter=vp->view->Camera()->Aspect();
    log<<"R20 thumbnail camera aspect_before="<<aspectBefore<<" aspect_after="<<aspectAfter
       <<" scale_before="<<scaleBefore<<" scale_after="<<vp->view->Scale()<<std::endl;
    check(std::abs(aspectAfter-aspectBefore)<1e-9 &&
          std::abs(vp->view->Scale()-scaleBefore)<1e-9 &&
          directionBefore.Angle(vp->view->Camera()->Direction())<1e-9,
          "R20 thumbnail capture leaves the viewport camera direction, scale and aspect unchanged");
    auto bytes=readAll(sidecar);
    constexpr std::size_t thumbRow=720, thumbPixels=thumbRow*160, expectedThumbBytes=54+thumbPixels;
    check(bytes.size()==expectedThumbBytes && bytes[0]=='B' && bytes[1]=='M' &&
          u32(bytes,2)==expectedThumbBytes && u32(bytes,6)==0 &&
          u32(bytes,10)==54 && u32(bytes,14)==40 && u32(bytes,18)==240 && u32(bytes,22)==160 &&
          u16(bytes,26)==1 && u16(bytes,28)==24 && u32(bytes,30)==0 && u32(bytes,34)==thumbPixels,
          "R20 thumbnail sidecar is a 240x160 24-bit bottom-up BMP with a 54-byte header");
    {
        std::vector<std::uint32_t> pixels;
        pixels.reserve(thumbPixels);
        for (int y=0;y<160;++y) {
            const auto* row=reinterpret_cast<const unsigned char*>(
                bytes.data()+54+thumbRow*static_cast<std::size_t>(159-y));
            for (int x=0;x<240;++x) {
                pixels.push_back((static_cast<std::uint32_t>(row[x*3+2])<<16) |
                                 (static_cast<std::uint32_t>(row[x*3+1])<<8) |
                                 static_cast<std::uint32_t>(row[x*3]));
            }
        }
        std::sort(pixels.begin(),pixels.end());
        std::size_t distinct=0, largestRun=0;
        for (std::size_t i=0;i<pixels.size();) {
            std::size_t j=i;
            while (j<pixels.size() && pixels[j]==pixels[i]) ++j;
            ++distinct;
            largestRun=std::max(largestRun,j-i);
            i=j;
        }
        log<<"R20 thumbnail bytes="<<bytes.size()<<" distinct_colors="<<distinct
           <<" non_background_pixels="<<(pixels.size()-largestRun)<<std::endl;
        check(distinct>=4 && pixels.size()-largestRun>=500,
              "R20 thumbnail pixels contain the rendered scene rather than a blank frame");
    }

    // 1b. A failed manual save must not write or replace the thumbnail; the
    // retried save regenerates it from the then-current viewport.
    {
        auto blocker=projectPath;
        blocker+=L".bak";
        std::filesystem::remove_all(blocker,ec);
        std::filesystem::create_directory(blocker,ec);
        doc.add(L"缩略图追加体",Solid::box(6,6,6,{60,0,0}));
        active=3;
        refresh(true);
        bool saveFailed=false;
        try { store(projectPath); } catch (const std::exception&) { saveFailed=true; }
        check(saveFailed && dirty && saveState==SaveState::SaveFailed &&
              files::inspect(projectPath).valid && readAll(sidecar)==bytes,
              "R20 a failed manual save leaves the previous thumbnail sidecar untouched");
        std::filesystem::remove_all(blocker,ec);
        store(projectPath);
        auto retried=readAll(sidecar);
        log<<"R20 retried_save thumbnail_bytes="<<retried.size()<<std::endl;
        check(!dirty && saveState==SaveState::Clean && files::inspect(projectPath).valid &&
              retried.size()==expectedThumbBytes && retried[0]=='B' && retried[1]=='M' &&
              u32(retried,18)==240 && u32(retried,22)==160 && projects::hasThumbnail(projectPath),
              "R20 the retried manual save regenerates a valid thumbnail sidecar");
        bytes=retried;
    }

    // 2. The project page shows that thumbnail for the selected project and
    // the controls keep their fixed positions without overlapping.
    beginProjects();
    auto listed=findProject(projectItems,L"缩略图样件");
    check(projectMode && projectItems.size()==1 && listed && listed->valid && listed->hasThumbnail,
          "R20 project page lists the saved project with hasThumbnail");
    HBITMAP first=shownBitmap();
    BITMAP firstMetrics{};
    bool firstHasMetrics=first && GetObjectW(first,sizeof(firstMetrics),&firstMetrics)!=0;
    log<<"R20 thumbnail view handle="<<(first?1:0)<<" cached="<<(first==thumbnailBitmap?1:0)
       <<" size="<<(firstHasMetrics ? firstMetrics.bmWidth : 0)<<'x'
       <<(firstHasMetrics ? firstMetrics.bmHeight : 0)
       <<" thumbStyleVisible="<<(thumbVisible()?1:0)<<" hintStyleVisible="<<(hintVisible()?1:0)<<std::endl;
    check(first && first==thumbnailBitmap && thumbVisible() && !hintVisible() &&
          firstHasMetrics && firstMetrics.bmWidth==thumbControlWidth && firstMetrics.bmHeight==thumbControlHeight,
          "R20 project page displays the selected project's thumbnail as a 96x64 bitmap");
    auto rectOf=[&](int control) {
        RECT r{};
        GetWindowRect(item(control),&r);
        MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);
        return r;
    };
    auto intersects=[](const RECT& a,const RECT& b) {
        return a.left<b.right && b.left<a.right && a.top<b.bottom && b.top<a.bottom;
    };
    RECT clientRect{};
    GetClientRect(parent,&clientRect);
    auto thumbRect=rectOf(ProjectThumb), hintRect=rectOf(ProjectThumbHint);
    auto feedbackRect=rectOf(ProjectFeedback), backRect=rectOf(ProjectBack);
    check(thumbRect.left==thumbControlX && thumbRect.right==thumbRect.left+thumbControlWidth &&
          thumbRect.top==60+thumbControlY && thumbRect.bottom==thumbRect.top+thumbControlHeight &&
          thumbRect.right<=Panel::width && thumbRect.right<=clientRect.right &&
          thumbRect.bottom<=clientRect.bottom,
          "R20 thumbnail control sits at a fixed 96x64 slot inside the 292px project panel");
    check(EqualRect(&thumbRect,&hintRect)!=0 && !intersects(thumbRect,feedbackRect) &&
          !intersects(thumbRect,backRect) && !intersects(feedbackRect,backRect) &&
          feedbackRect.right<=thumbRect.left && thumbRect.bottom<=backRect.top,
          "R20 thumbnail, feedback text and back button do not overlap on the project page");

    // 3. Copy carries and displays the thumbnail; rename moves it.
    choose(ProjectList,0);
    putName(L"缩略图副本");
    press(ProjectCopy);
    auto copyPath=library.root()/L"缩略图副本.rad3d";
    auto copiedItem=findProject(projectItems,L"缩略图副本");
    auto copyRow=int(SendMessageW(item(ProjectList),LB_GETCURSEL,0,0));
    check(projectItems.size()==2 && copiedItem && copiedItem->hasThumbnail &&
          std::filesystem::exists(copyPath) && readAll(projects::thumbnailFor(copyPath))==bytes &&
          copyRow>=0 && copyRow<int(projectItems.size()) &&
          projectItems[size_t(copyRow)].name==L"缩略图副本" &&
          shownBitmap()!=nullptr && shownBitmap()==thumbnailBitmap && thumbVisible() && !hintVisible(),
          "R20 project page copy carries the thumbnail byte-for-byte and displays the inherited copy");
    putName(L"安装板缩略图");
    press(ProjectRename);
    auto renamedPath=library.root()/L"安装板缩略图.rad3d";
    auto renamedItem=findProject(projectItems,L"安装板缩略图");
    check(renamedItem && renamedItem->hasThumbnail && !std::filesystem::exists(copyPath) &&
          !std::filesystem::exists(projects::thumbnailFor(copyPath)) &&
          readAll(projects::thumbnailFor(renamedPath))==bytes &&
          shownBitmap()!=nullptr && thumbVisible() && !hintVisible(),
          "R20 project page rename moves the thumbnail sidecar and keeps it displayed");

    // 4. Recycle carries the thumbnail into the trash; selecting the trash
    // entry shows the placeholder instead of a project thumbnail.
    choose(ProjectList,rowOfProject(L"安装板缩略图"));
    press(ProjectRecycle);
    auto trashed=trashItems.empty() ? std::optional<projects::TrashEntry>{} : std::optional<projects::TrashEntry>{trashItems[0]};
    check(projectItems.size()==1 && trashItems.size()==1 && trashed && trashed->name==L"安装板缩略图" &&
          trashed->hasThumbnail && std::filesystem::exists(projects::thumbnailFor(trashed->path)) &&
          readAll(projects::thumbnailFor(trashed->path))==bytes &&
          !std::filesystem::exists(projects::thumbnailFor(renamedPath)) &&
          shownBitmap()==nullptr && thumbnailBitmap==nullptr && !thumbVisible() &&
          hintVisible() && hintText()==L"无缩略图",
          "R20 recycle moves the thumbnail to the trash and shows the no-thumbnail placeholder");

    // 5. Restore with a replacement name brings it back and displays it.
    choose(TrashList,0);
    putName(L"恢复的样件");
    press(ProjectRestore);
    auto restoredPath=library.root()/L"恢复的样件.rad3d";
    auto restoredItem=findProject(projectItems,L"恢复的样件");
    check(projectItems.size()==2 && trashItems.empty() && restoredItem && restoredItem->hasThumbnail &&
          std::filesystem::exists(restoredPath) &&
          readAll(projects::thumbnailFor(restoredPath))==bytes &&
          !std::filesystem::exists(projects::thumbnailFor(renamedPath)) &&
          shownBitmap()!=nullptr && shownBitmap()==thumbnailBitmap && thumbVisible() && !hintVisible(),
          "R20 restore brings the thumbnail back and displays it for the restored project");

    // 6. A newly created project has no thumbnail and shows the placeholder.
    putName(L"无图新工程");
    press(ProjectNew);
    auto newPath=library.root()/L"无图新工程.rad3d";
    check(!projectMode && path==newPath && files::inspect(newPath).valid &&
          !std::filesystem::exists(projects::thumbnailFor(newPath)),
          "R20 a new project created from the project page starts without a thumbnail sidecar");
    beginProjects();
    auto newRow=rowOfProject(L"无图新工程");
    choose(ProjectList,newRow);
    auto newItem=findProject(projectItems,L"无图新工程");
    check(newRow>=0 && newItem && !newItem->hasThumbnail && shownBitmap()==nullptr &&
          !thumbVisible() && hintVisible() && hintText()==L"无缩略图",
          "R20 a project without a thumbnail shows the no-thumbnail placeholder");

    // 7. Recovery candidates are not active projects and show the placeholder.
    recovery.save(doc,newPath,L"缩略图恢复候选");
    refreshProjects();
    choose(RecoveryList,0);
    check(recoveryItems.size()==1 && recoveryItems[0].valid && shownBitmap()==nullptr &&
          thumbnailBitmap==nullptr && !thumbVisible() && hintVisible() && hintText()==L"无缩略图",
          "R20 selecting a recovery candidate shows the no-thumbnail placeholder");
    press(RecoveryDiscard);
    check(recoveryItems.empty() && recovery.list().empty() &&
          ((shownBitmap()!=nullptr && thumbVisible() && !hintVisible()) ||
           (shownBitmap()==nullptr && !thumbVisible() && hintVisible())),
          "R20 discarding a recovery candidate returns to a stable thumbnail state");

    // 8. A corrupt sidecar is not reported or displayed; the placeholder wins.
    {
        std::ofstream corrupt(projects::thumbnailFor(newPath),std::ios::binary|std::ios::trunc);
        corrupt<<"BM this is a corrupt thumbnail sidecar";
    }
    refreshProjects();
    choose(ProjectList,rowOfProject(L"无图新工程"));
    auto corruptItem=findProject(projectItems,L"无图新工程");
    check(corruptItem && !corruptItem->hasThumbnail && shownBitmap()==nullptr &&
          thumbnailBitmap==nullptr && !thumbVisible() && hintVisible() && hintText()==L"无缩略图",
          "R20 corrupt thumbnail sidecar falls back to the no-thumbnail placeholder");

    // 9. Leaving the project page releases the cached GDI bitmap.
    endProjects();
    check(!projectMode && thumbnailBitmap==nullptr && shownBitmap()==nullptr,
          "R20 leaving the project page releases the cached thumbnail bitmap");
    load({},{});
    std::filesystem::remove_all(stage,ec);
    library=projects::Library(oldProjects);
    recovery=recovery::Store(oldRecovery);
}
