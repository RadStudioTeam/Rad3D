// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "viewport.hpp"
#include "panel.hpp"
#include "ui_text.hpp"
#include "resource.h"
#ifdef _MSC_VER
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif
#include <Aspect_Window.hxx>
#include <windowsx.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <cmath>
#include <iomanip>
#include <fstream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
constexpr int header = 60, footer = 38;
// "Select face  1" / "Select edge  2" are longer than the Chinese labels, so
// the tool buttons are a little wider and their labels 1 px smaller in
// English. The six slots end 16 px before the right edge; the minimum window
// width below keeps them clear of the Measure button.
constexpr int buttonWidth = 96;
constexpr int minimumWidth = 1152;
struct Tool { const wchar_t* label; int key; };
constexpr Tool tools[] = {{L"选面  1",'1'}, {L"选边  2",'2'}, {L"网格  G",'G'},
                          {L"适配  F",'F'}, {L"俯视  T",'T'}, {L"等轴  H",'H'}};

struct GdiplusSession {
    ULONG_PTR token = 0;
    GdiplusSession() {
        Gdiplus::GdiplusStartupInput input;
        if (Gdiplus::GdiplusStartup(&token,&input,nullptr) != Gdiplus::Ok) token = 0;
    }
    ~GdiplusSession() { if (token) Gdiplus::GdiplusShutdown(token); }
    GdiplusSession(const GdiplusSession&) = delete;
    GdiplusSession& operator=(const GdiplusSession&) = delete;
};

bool drawWordmark(HDC dc,int x,int y,int width,int height) {
    HRSRC resource = FindResourceW(nullptr,MAKEINTRESOURCEW(IDR_RAD3D_LOGO),RT_RCDATA);
    HGLOBAL loaded = resource ? LoadResource(nullptr,resource) : nullptr;
    const void* bytes = loaded ? LockResource(loaded) : nullptr;
    const DWORD size = resource ? SizeofResource(nullptr,resource) : 0;
    if (!bytes || !size) return false;
    IStream* stream = SHCreateMemStream(static_cast<const BYTE*>(bytes),size);
    if (!stream) return false;
    bool drawn = false;
    {
        Gdiplus::Bitmap bitmap(stream,FALSE);
        if (bitmap.GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics graphics(dc);
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            drawn = graphics.DrawImage(&bitmap,Gdiplus::Rect(x,y,width,height),
                                       0,0,INT(bitmap.GetWidth()),INT(bitmap.GetHeight()),
                                       Gdiplus::UnitPixel) == Gdiplus::Ok;
        }
    }
    stream->Release();
    return drawn;
}

struct Workspace {
    HWND frame{}, canvas{};
    std::unique_ptr<Viewport> vp;
    Panel panel;
    int drag = 0;
    POINT last{};
    bool checking = false;
    bool i18nChecking = false;
    std::string error;
    void action(int key);
    void paint();
    LRESULT input(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    void verify(std::ofstream& log);
};
Workspace app;

// Startup diagnostics and i18n warnings are UTF-8 (the core reports errors
// that way); dialogs need UTF-16.
std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int length=MultiByteToWideChar(CP_UTF8,0,utf8.data(),int(utf8.size()),nullptr,0);
    if (length<=0) return {};
    std::wstring out(size_t(length),L'\0');
    MultiByteToWideChar(CP_UTF8,0,utf8.data(),int(utf8.size()),out.data(),length);
    return out;
}
std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int length=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    if (length<=0) return {};
    std::string out(size_t(length),'\0');
    WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),out.data(),length,nullptr,nullptr);
    return out;
}

RECT client(HWND window) {
    RECT r{};
    GetClientRect(window, &r);
    return r;
}

void Workspace::action(int key) {
    if (!vp) return;
    if (panel.projectMode) {
        if (key==VK_ESCAPE || key=='P') { panel.endProjects(); InvalidateRect(frame,nullptr,false); }
        return;
    }
    if (panel.featureMode) {
        if (key==VK_ESCAPE || key=='E') { panel.endFeatures(); InvalidateRect(frame,nullptr,false); }
        return;
    }
    if (panel.appearanceMode) {
        if (key==VK_ESCAPE || key=='C') { panel.endAppearance(); InvalidateRect(frame,nullptr,false); }
        return;
    }
    if (panel.advancedMode) {
        if (key==VK_ESCAPE || key=='L') { panel.endAdvanced(); InvalidateRect(frame,nullptr,false); }
        return;
    }
    if (panel.measuring) {
        if (key==VK_ESCAPE || key=='D') { panel.endMeasure(); InvalidateRect(frame,nullptr,false); return; }
        if (key!='F' && key!='G' && key!='H' && key!='T') return;
    } else if (panel.drawing) {
        if (key==VK_ESCAPE) { panel.endSketch(false); return; }
        if (key!='F' && key!='G' && !(panel.sketchPreview() && (key=='H'||key=='T'))) return;
    }
    if (panel.editing) {
        if (key==VK_ESCAPE) { panel.finishTool(false); return; }
        if (key=='1' || key=='2' || vp->dragging) return;
    }
    switch (key) {
    case 'S': if (!panel.editing) panel.beginSketch(0); break;
    case 'M': panel.beginTool(); break;
    case 'P': panel.beginProjects(); break;
    case 'E': if (!panel.editing && !panel.drawing) panel.beginFeatures(); break;
    case 'C': if (!panel.editing && !panel.drawing) panel.beginAppearance(); break;
    case 'L': if (!panel.editing && !panel.drawing) panel.beginAdvanced(); break;
    case 'D': if (!panel.editing && !panel.drawing) panel.beginMeasure(); break;
    case '1': vp->mode(false); break;
    case '2': vp->mode(true); break;
    case 'G': vp->grid(!vp->gridOn); break;
    case 'F': vp->fit(); break;
    case 'H': vp->home(); break;
    case 'T': vp->home(true); break;
    case VK_ESCAPE: vp->clear(); break;
    default: return;
    }
    InvalidateRect(frame, nullptr, false);
}

RECT button(int index, int width) {
    int x = width - 16 - (int(std::size(tools)) - index) * buttonWidth;
    return {x, 13, x + buttonWidth - 6, 47};
}

void Workspace::paint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(frame, &ps);
    auto r = client(frame);
    auto fill = [&](RECT box, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fill(r, RGB(255,255,255));
    SetBkMode(dc, TRANSPARENT);
    auto text = [&](RECT box, const wchar_t* str, int size, COLORREF color, UINT align) {
        HFONT font = CreateFontW(-size,0,0,0,size > 17 ? 700 : 500,0,0,0,DEFAULT_CHARSET,
            0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
        auto old = SelectObject(dc, font);
        SetTextColor(dc, color);
        DrawTextW(dc,str,-1,&box,DT_SINGLELINE|DT_VCENTER|align);
        SelectObject(dc, old);
        DeleteObject(font);
    };
    constexpr auto ink = RGB(34,52,75), blue = RGB(24,100,211);
    if (!drawWordmark(dc,16,14,102,32))
        text({20,0,120,header},L"Rad3D",22,blue,DT_LEFT);
    RECT fileButton{132,13,231,47};
    fill(fileButton,RGB(239,243,248));
    text(fileButton,ui::tr(L"文件  ▾"),15,ink,DT_CENTER);
    RECT toolButton{239,13,337,47};
    fill(toolButton,blue);
    text(toolButton,ui::tr(L"工具  M"),15,RGB(255,255,255),DT_CENTER);
    RECT sketchButton{345,13,439,47};
    fill(sketchButton,panel.drawing?ink:blue);
    text(sketchButton,ui::tr(L"草图  S"),15,RGB(255,255,255),DT_CENTER);
    RECT measureButton{447,13,543,47};
    fill(measureButton,panel.measuring?blue:RGB(239,243,248));
    text(measureButton,ui::tr(L"测量  D"),15,panel.measuring?RGB(255,255,255):ink,DT_CENTER);
    const int toolSize=rad3d::i18n::language()==rad3d::i18n::Language::English ? 13 : 14;
    for (int i = 0; i < int(std::size(tools)); ++i) {
        auto b = button(i,r.right);
        bool active = vp && ((i == 0 && !vp->edges) || (i == 1 && vp->edges) ||
                             (i == 2 && vp->gridOn));
        fill(b,active ? blue : RGB(239,243,248));
        text(b,ui::tr(tools[i].label),toolSize,active ? RGB(255,255,255) : ink,DT_CENTER);
    }
    RECT bar{20,r.bottom-footer,r.right-20,r.bottom};
    text(bar,panel.projectMode ? ui::tr(L"项目列表     新建、打开、复制、重命名     移入回收站后可恢复     P / Esc 返回") :
         panel.featureMode ? ui::tr(L"特征历史     改数值并应用重建     视口点击实体/边可重选引用     失败会保留当前模型     E / Esc 返回") :
         panel.appearanceMode ? ui::tr(L"对象外观     选颜色/材质预设或输入自定义值     应用后视口与 3MF 使用该外观     C / Esc 返回") :
         panel.advancedMode ? ui::tr(L"放样 / 扫掠     选两个已保存草图     预览后应用为新体     失败显示原因与断开段号     L / Esc 返回") :
         panel.measuring ? ui::tr(L"测量     左键选点 / 选面     右键旋转     中键平移     滚轮缩放     精度仅改显示     D / Esc 返回") :
         panel.drawing ? ui::tr(L"草图     左键定位     中键平移     滚轮缩放     Esc 取消") :
         panel.editing ? ui::tr(L"预览中     右键旋转     中键平移     F 适配     Esc 取消") :
         ui::tr(L"左键选择     右键旋转     中键平移     滚轮缩放     Esc 清除"),14,ink,DT_LEFT);
    text(bar,vp && !vp->status().empty() ? vp->status().c_str() : panel.state(),15,blue,DT_RIGHT);
    EndPaint(frame,&ps);
}

LRESULT Workspace::input(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    if (msg == WM_KEYDOWN) { action(int(w)); return 0; }
    if (vp && !vp->dragging && msg == WM_MOUSEWHEEL) {
        POINT p{x,y};
        ScreenToClient(canvas,&p);
        auto r = client(canvas);
        if (PtInRect(&r,p)) vp->zoom(p.x,p.y,GET_WHEEL_DELTA_WPARAM(w));
        return 0;
    }
    if (hwnd == frame) {
        switch (msg) {
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {minimumWidth,756};
            return 0;
        case WM_CTLCOLORSTATIC:
            SetTextColor(HDC(w),RGB(34,52,75));
            SetBkColor(HDC(w),RGB(255,255,255));
            return LRESULT(GetStockObject(WHITE_BRUSH));
        case WM_TIMER:
            if (w==901 && panel.editing) panel.preview();
            if (w==902) panel.autosaveTick();
            if (w==903) panel.pollPreview();
            return 0;
        case WM_COMMAND:
            if (panel.projectMode) panel.projectCommand(LOWORD(w),HIWORD(w));
            else if (panel.featureMode) panel.featureCommand(LOWORD(w),HIWORD(w));
            else if (panel.appearanceMode) panel.appearanceCommand(LOWORD(w),HIWORD(w));
            else if (panel.advancedMode) panel.advancedCommand(LOWORD(w),HIWORD(w));
            else if (panel.measuring) panel.measureCommand(LOWORD(w),HIWORD(w));
            else if (panel.drawing) panel.sketchCommand(LOWORD(w),HIWORD(w));
            else if (panel.editing) panel.toolCommand(LOWORD(w),HIWORD(w));
            else if (vp && LOWORD(w)<300) panel.command(LOWORD(w),HIWORD(w));
            return 0;
        case WM_SIZE:
            if (canvas && w != SIZE_MINIMIZED) {
                MoveWindow(canvas,Panel::width,header,LOWORD(l)-Panel::width,HIWORD(l)-header-footer,TRUE);
                InvalidateRect(frame,nullptr,false);
            }
            return 0;
        case WM_PAINT: paint(); return 0;
        case WM_LBUTTONDOWN:
            if (panel.projectMode || panel.featureMode || panel.appearanceMode || panel.advancedMode) return 0;
            if (x>=447 && x<543 && y>=13 && y<47) { action('D'); return 0; }
            if (x>=345 && x<439 && y>=13 && y<47 && !panel.measuring) { action('S'); return 0; }
            if (x>=239 && x<337 && y>=13 && y<47 && !panel.measuring) { action('M'); return 0; }
            if (x>=132 && x<231 && y>=13 && y<47 && !panel.editing && !panel.drawing && !panel.measuring) { panel.fileMenu(); return 0; }
            for (int i = 0; i < int(std::size(tools)); ++i) {
                auto b = button(i,client(frame).right);
                if (PtInRect(&b,{x,y})) action(tools[i].key);
            }
            return 0;
        case WM_CLOSE:
            if (panel.projectMode) { panel.endProjects(); return 0; }
            if (panel.featureMode) { panel.endFeatures(); return 0; }
            if (panel.appearanceMode) { panel.endAppearance(); return 0; }
            if (panel.advancedMode) { panel.endAdvanced(); return 0; }
            if (panel.drawing) { panel.endSketch(false); return 0; }
            if (panel.editing) { panel.finishTool(false); return 0; }
            if (!panel.confirm()) return 0;
            vp.reset(); DestroyWindow(frame); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } else if (hwnd == canvas && vp) {
        auto& view = vp->view;
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd,&ps);
            EndPaint(hwnd,&ps);
            view->Redraw();
            return 0;
        }
        case WM_SIZE: if (LOWORD(l) && HIWORD(l)) view->MustBeResized(); return 0;
        case WM_LBUTTONDOWN:
            if (!drag) {
                SetFocus(frame);
                if (panel.featureMode) { panel.featureClick(x,y); return 0; }
                if (panel.appearanceMode || panel.advancedMode) return 0;
                if (panel.measuring) { panel.measureClick(x,y); return 0; }
                if (panel.drawing) { panel.sketchMouse(x,y,true); return 0; }
                if (panel.editing) { panel.toolClick(canvas,x,y); return 0; }
                vp->pick(x,y);
                if (vp->pickedId) panel.choose(vp->pickedId);
                InvalidateRect(frame,nullptr,false);
            }
            return 0;
        case WM_LBUTTONUP:
            if (vp->dragging) { panel.toolbarMouseUp(); ReleaseCapture(); }
            else if (panel.drawing) { panel.sketchMouseUp(x,y); return 0; }
            return 0;
        case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
            if (msg==WM_RBUTTONDOWN && panel.drawing && !panel.sketchPreview()) return 0;
            if (vp->dragging) return 0;
            vp->leave();
            drag = msg == WM_RBUTTONDOWN ? 1 : 2;
            last = {x,y};
            SetCapture(canvas);
            if (drag == 1) view->StartRotation(x,y);
            return 0;
        case WM_MOUSEMOVE:
            if (vp->dragging) panel.toolDrag(x,y);
            else if (drag == 1) view->Rotation(x,y);
            else if (drag == 2) view->Pan(x-last.x,last.y-y);
            else if (panel.drawing) panel.sketchMouse(x,y,false);
            else {
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,canvas,0};
                TrackMouseEvent(&track);
                vp->hover(x,y);
            }
            last = {x,y};
            return 0;
        case WM_MOUSELEAVE: if (!vp->dragging) vp->leave(); return 0;
        case WM_RBUTTONUP: case WM_MBUTTONUP:
            if (!drag) return 0;
            drag = 0;
            if (GetCapture() == canvas) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            if (vp->dragging) panel.toolbarMouseUp();
            drag = 0; return 0;
        }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    try { return app.input(hwnd,msg,w,l); }
    catch (const std::exception& e) {
        if (!app.checking && !app.i18nChecking)
            MessageBoxW(hwnd,widen(e.what()).c_str(),ui::tr(L"Rad3D 错误"),MB_ICONERROR);
        else app.error = e.what();
        PostQuitMessage(1);
        return 0;
    }
}

void Workspace::verify(std::ofstream& log) {
    auto require = [&](bool ok, const char* name) {
        if (!error.empty()) throw std::runtime_error(error);
        if (!ok) throw std::runtime_error(name);
        log << "PASS " << name << std::endl;
    };
    auto mouse = [&](UINT msg, int x, int y) { SendMessageW(canvas,msg,0,MAKELPARAM(x,y)); };
    auto key = [&](int code) { SendMessageW(frame,WM_KEYDOWN,code,0); };
    auto& v = vp->view;
    v->Window()->SetVirtual(true);
    require(v->Dump("iso.png"), "render iso");
    key('G');
    require(!vp->gridOn && v->Dump("no-grid.png"), "grid toggle");
    key('G');
    auto before = v->Camera()->Direction();
    mouse(WM_RBUTTONDOWN,400,300);
    mouse(WM_MOUSEMOVE,500,360);
    mouse(WM_RBUTTONUP,500,360);
    require(before.Angle(v->Camera()->Direction()) > 0.01,"rotation");
    auto center = v->Camera()->Center();
    mouse(WM_MBUTTONDOWN,400,300);
    mouse(WM_MOUSEMOVE,450,330);
    mouse(WM_MBUTTONUP,450,330);
    require(center.Distance(v->Camera()->Center()) > 0.01,"pan");
    POINT p{450,300};
    ClientToScreen(canvas,&p);
    double scale = v->Scale();
    SendMessageW(canvas,WM_MOUSEWHEEL,MAKEWPARAM(0,120),MAKELPARAM(p.x,p.y));
    require(v->Scale() > scale, "zoom in");
    scale = v->Scale();
    SendMessageW(canvas,WM_MOUSEWHEEL,MAKEWPARAM(0,-120),MAKELPARAM(p.x,p.y));
    require(v->Scale() < scale, "zoom out");
    key('T');
    auto click = [&](double x, double y) {
        int u, t;
        v->Convert(x,y,6.0,u,t);
        log << "pixel " << u << " " << t << std::endl;
        mouse(WM_LBUTTONDOWN,u,t);
        log << "picked " << int(vp->selected) << " value " << std::setprecision(12) << vp->measure << std::endl;
    };
    key('1');
    click(20,25);
    require(vp->selected == TopAbs_FACE && std::abs(vp->measure -
        (4000 - 9*(4-std::numbers::pi) - 25*std::numbers::pi)) < 0.001,"face area");
    require(v->Dump("face.png"),"face highlight");
    key('2');
    click(40,0);
    require(vp->selected == TopAbs_EDGE && std::abs(vp->measure-74)<0.001,"edge length");
    require(v->Dump("edge.png"),"edge highlight");
    mouse(WM_LBUTTONDOWN,5,5);
    require(vp->selected == TopAbs_SHAPE,"clear");
    key('H');
    panel.verify(log);
    require(v->Dump("modeling.png"),"modeling view");
    panel.verifyFiles(log);
    panel.verifyTools(canvas,log);
    panel.verifySketch(canvas,log);
    panel.verifySketchObjects(log);
    panel.verifyS3(canvas,log);
    panel.verifyS4(canvas,log);
    panel.verifyS5(canvas,log);
    panel.verifyR17(canvas,log);
    panel.verifyR18(canvas,log);
    panel.verifyR19(canvas,log);
    panel.verifyR20(canvas,log);
    panel.verifyThumbnail(canvas,log);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    const std::wstring_view arg = args ? std::wstring_view(args) : std::wstring_view();
    app.checking = arg == L"--smoke";
    app.i18nChecking = arg == L"--verify-i18n";
    std::ofstream log;
    if (app.checking) log.open("viewer.log");
    if (app.i18nChecking) log.open("viewer-i18n.log");
    try {
        // Language must be resolved before any window or control is created.
        // The two window tests are deterministic: --smoke always runs in
        // Chinese (ignoring any saved setting), --verify-i18n always English.
        rad3d::i18n::initialize();
        if (app.checking) rad3d::i18n::setLanguage(rad3d::i18n::Language::Chinese);
        if (app.i18nChecking) rad3d::i18n::setLanguage(rad3d::i18n::Language::English);
        SetProcessDPIAware();
        [[maybe_unused]] GdiplusSession gdiplus;
        WNDCLASSW cls{};
        cls.lpfnWndProc = dispatch;
        cls.hInstance = instance;
        cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
        cls.hIcon = reinterpret_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(IDI_RAD3D_ICON),
            IMAGE_ICON,GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON),LR_DEFAULTCOLOR|LR_SHARED));
        cls.hIconSm = reinterpret_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(IDI_RAD3D_ICON),
            IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_DEFAULTCOLOR|LR_SHARED));
        cls.lpszClassName = L"Rad3DFrame";
        if (!RegisterClassW(&cls)) throw std::runtime_error(narrow(ui::tr(L"主窗口注册失败")));
        cls.style = CS_OWNDC;
        cls.lpszClassName = L"Rad3DCanvas";
        if (!RegisterClassW(&cls)) throw std::runtime_error(narrow(ui::tr(L"画布窗口注册失败")));
        app.frame = CreateWindowW(L"Rad3DFrame",ui::tr(L"Rad3D  —  实体建模"),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
            CW_USEDEFAULT,CW_USEDEFAULT,1152,800,nullptr,nullptr,instance,nullptr);
        auto r = client(app.frame);
        app.canvas = CreateWindowW(L"Rad3DCanvas",L"",WS_CHILD|WS_VISIBLE,Panel::width,header,
            r.right-Panel::width,r.bottom-header-footer,app.frame,nullptr,instance,nullptr);
        if (!app.frame || !app.canvas) throw std::runtime_error(narrow(ui::tr(L"窗口创建失败")));
        app.vp = std::make_unique<Viewport>(app.canvas);
        app.panel.init(app.frame,*app.vp);
        if (app.i18nChecking) {
            // verifyI18n() only scans controls for which IsWindowVisible() is
            // true, and that is false for every child of a frame that has not
            // been shown yet. Show the frame without activating it so the
            // English scan really inspects the controls; --smoke stays hidden.
            ShowWindow(app.frame,SW_SHOWNOACTIVATE);
            app.panel.verifyI18n(app.frame,log);
            app.vp.reset();
            DestroyWindow(app.frame);
            return 0;
        }
        if (app.checking) {
            app.verify(log);
            app.vp.reset();
            DestroyWindow(app.frame);
            return 0;
        }
        ShowWindow(app.frame,show);
        if (!rad3d::i18n::lastWarning().empty())
            MessageBoxW(app.frame,widen(rad3d::i18n::lastWarning()).c_str(),
                ui::tr(L"语言设置"),MB_ICONWARNING);
        MSG msg{};
        while (GetMessageW(&msg,nullptr,0,0)>0) {
            if (msg.message==WM_KEYDOWN && app.panel.drawing && msg.wParam==VK_ESCAPE) {
                app.panel.endSketch(false); continue;
            }
            if (msg.message==WM_KEYDOWN && app.panel.editing && msg.wParam==VK_ESCAPE) {
                app.panel.finishTool(false); continue;
            }
            if (msg.message==WM_KEYDOWN && !app.panel.editing && !app.panel.drawing && !app.panel.projectMode &&
                (GetKeyState(VK_CONTROL)&0x8000) && app.panel.shortcut(msg.wParam)) continue;
            if (msg.message==WM_KEYDOWN && msg.wParam==VK_TAB && IsDialogMessageW(app.frame,&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return int(msg.wParam);
    } catch (const std::exception& e) {
        if (app.checking || app.i18nChecking) log << "FAIL " << e.what() << std::endl;
        else MessageBoxW(nullptr,widen(e.what()).c_str(),ui::tr(L"Rad3D 错误"),MB_ICONERROR);
        return 1;
    }
}
