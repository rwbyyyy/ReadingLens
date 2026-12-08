#include "layout.h"
#include <magnification.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <wtsapi32.h>
#include <string>
#include <atomic>
#include <future>
#include <thread>
#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

constexpr wchar_t app[] = L"阅读放大镜";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT trayEvent = WM_APP+1, inputEvent = WM_APP+2;
HWND owner, lens, mag, settings;
std::atomic<int> trigger{0};
std::atomic<bool> held{}, sticky{};
std::atomic<UINT> pendingUp{};
Options opt;
std::wstring ini;
NOTIFYICONDATAW icon{sizeof(icon)};
UINT taskbar;
bool paused, above, active, f8, esc, dirty;
int wheel;
HMONITOR monitor;
UINT dpi = 96;
Layout previous{};
int appliedZoom=0;

// Present position and pixels together. Keep only a strip-sized memory surface.
struct Strip {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ original{};
    int width{},height{};
    void clear() {
        if (original) SelectObject(dc,original);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        *this={};
    }
    bool draw(const Layout& box) {
        HDC screen=GetDC(nullptr);
        if (!screen) return false;
        if (width!=box.width || height!=box.height) {
            clear();
            width=box.width;
            height=box.height;
            dc=CreateCompatibleDC(screen);
            bitmap=CreateCompatibleBitmap(screen,width,height);
            if (dc && bitmap) original=SelectObject(dc,bitmap);
            if (original) {
                RECT bounds{0,0,width,height};
                SetDCBrushColor(dc,RGB(16,55,104));
                FillRect(dc,&bounds,(HBRUSH)GetStockObject(DC_BRUSH));
                SetStretchBltMode(dc,COLORONCOLOR);
            }
        }
        const RECT& r=box.source;
        POINT dest{box.x,box.y}, origin{};
        SIZE size{width,height};
        bool ok=original && StretchBlt(dc,2,2,width-4,height-4,screen,r.left,r.top,
            r.right-r.left,r.bottom-r.top,SRCCOPY|CAPTUREBLT) &&
            UpdateLayeredWindow(lens,screen,&dest,&size,dc,&origin,0,nullptr,ULW_OPAQUE);
        ReleaseDC(nullptr,screen);
        return ok;
    }
} strip;
bool fast=false;
HANDLE frameClock{};
bool timed=false;
// Wait for a single current frame, never queue stale pointer positions.
bool nextMessage(MSG& msg) {
    if (timed && PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) return msg.message!=WM_QUIT;
    if (timed && MsgWaitForMultipleObjectsEx(1,&frameClock,INFINITE,QS_ALLINPUT,
                                            MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0) {
        msg={owner,WM_TIMER,1};
        return true;
    }
    if (timed) {
        if (PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) return msg.message!=WM_QUIT;
        msg={owner,WM_NULL};
        return true;
    }
    return GetMessage(&msg,nullptr,0,0)>0;
}
void initStrip() {
    // Older Windows builds translate 0x11 to WDA_MONITOR (black rectangles).
    OSVERSIONINFOEXW version{};
    version.dwOSVersionInfoSize=sizeof(version);
    version.dwBuildNumber=19041;
    DWORDLONG condition=VerSetConditionMask(0,VER_BUILDNUMBER,VER_GREATER_EQUAL);
    DWORD affinity=0;
    fast=VerifyVersionInfoW(&version,VER_BUILDNUMBER,condition) &&
         SetWindowDisplayAffinity(lens,WDA_EXCLUDEFROMCAPTURE) &&
         GetWindowDisplayAffinity(lens,&affinity) && affinity==WDA_EXCLUDEFROMCAPTURE;
    if (fast) ShowWindow(mag,SW_HIDE);
    else SetLayeredWindowAttributes(lens,0,255,LWA_ALPHA);
}

void notify(const wchar_t* message) {
    icon.uFlags = NIF_INFO;
    wcscpy_s(icon.szInfoTitle, app);
    wcscpy_s(icon.szInfo, message);
    icon.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY,&icon);
}
bool addTray() {
    icon.hWnd = owner;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = trayEvent;
    icon.hIcon = LoadIcon(nullptr, IDI_INFORMATION);
    wcscpy_s(icon.szTip, paused ? L"阅读放大镜 · 已暂停" : L"阅读放大镜 · 右键设置");
    return Shell_NotifyIconW(NIM_ADD,&icon);
}
bool startup() {
    DWORD size = 0;
    return RegGetValueW(HKEY_CURRENT_USER,runKey,app,RRF_RT_REG_SZ,nullptr,nullptr,&size)==ERROR_SUCCESS;
}
bool setStartup(bool enable) {
    if (!enable) {
        auto r = RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,app);
        return r==ERROR_SUCCESS || r==ERROR_FILE_NOT_FOUND;
    }
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr,path,MAX_PATH);
    if (!n || n>=MAX_PATH || n+2>260) return false;
    std::wstring cmd = L"\"" + std::wstring(path) + L"\"";
    return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,app,REG_SZ,cmd.c_str(),
                           DWORD((cmd.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
}
constexpr const wchar_t* keys[] = {L"Zoom",L"Width",L"Height",L"Trigger",L"Position"};
constexpr int low[] = {5,30,60,0,0}, high[] = {20,100,300,3,2};
constexpr int Options::* fields[] = {&Options::zoom,&Options::width,&Options::height,
                                     &Options::trigger,&Options::position};
void load() {
    for(int i=0;i<5;i++) {
        int v = GetPrivateProfileIntW(L"Lens",keys[i],opt.*fields[i],ini.c_str());
        opt.*fields[i] = std::clamp(v,low[i],high[i]);
    }
}
bool save(Options value) {
    std::wstring data;
    for(int i=0;i<5;i++) {
        data += std::wstring(keys[i])+L"="+std::to_wstring(value.*fields[i]);
        data.push_back(0);
    }
    return WritePrivateProfileSectionW(L"Lens",data.c_str(),ini.c_str());
}
void stop() {
    held = sticky = active = false;
    wheel = 0;
    KillTimer(owner,1);
    if (timed) CancelWaitableTimer(frameClock);
    timed=false;
    ShowWindow(lens,SW_HIDE);
    strip.clear();
    appliedZoom=0;
    if (esc) UnregisterHotKey(owner,2);
    esc = false;
    if (dirty) {
        dirty = !save(opt);
        if (dirty) notify(L"倍率未能保存，请检查本地配置目录。");
    }
}
void render() {
    POINT p;
    if (!GetCursorPos(&p)) { stop(); return; }
    HWND target = GetAncestor(WindowFromPoint(p),GA_ROOT);
    DWORD affinity = 0;
    if (target && target!=lens && GetWindowDisplayAffinity(target,&affinity) && affinity) {
        stop();
        notify(L"当前窗口受保护，无法放大。");
        return;
    }
    HMONITOR current = MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfo(current,&info)) { stop(); return; }
    if (current!=monitor) {
        monitor=current;
        above=false;
        UINT vertical;
        if (FAILED(GetDpiForMonitor(current,MDT_EFFECTIVE_DPI,&dpi,&vertical))) dpi=96;
    }
    Layout box = place(p,info.rcMonitor,info.rcWork,dpi,opt,above);
    if (fast && strip.draw(box)) {
        if (!appliedZoom) ShowWindow(lens,SW_SHOWNOACTIVATE);
        appliedZoom=opt.zoom;
        return;
    }
    if (fast) {
        fast=false;
        strip.clear();
        appliedZoom=0;
        SetLayeredWindowAttributes(lens,0,255,LWA_ALPHA);
        ShowWindow(mag,SW_SHOWNOACTIVATE);
    }
    bool resize=!appliedZoom || previous.width!=box.width || previous.height!=box.height;
    if (resize || previous.x!=box.x || previous.y!=box.y)
        SetWindowPos(lens,nullptr,box.x,box.y,box.width,box.height,
                     SWP_NOACTIVATE|SWP_NOZORDER|(resize?0:SWP_NOSIZE));
    if (resize)
        SetWindowPos(mag,nullptr,2,2,box.width-4,box.height-4,SWP_NOACTIVATE|SWP_NOZORDER);
    MAGTRANSFORM t{};
    t.v[0][0]=t.v[1][1]=opt.zoom/4.f;
    t.v[2][2]=1;
    if ((appliedZoom!=opt.zoom && !MagSetWindowTransform(mag,&t)) ||
        !MagSetWindowSource(mag,box.source)) {
        stop();
        notify(L"当前画面无法放大，请检查显示环境。");
        return;
    }
    if (!appliedZoom) ShowWindow(lens,SW_SHOWNOACTIVATE);
    previous=box;
    appliedZoom=opt.zoom;
    InvalidateRect(mag,nullptr,FALSE);
}
void update() {
    if (paused || (!held && !sticky)) { stop(); return; }
    if (!active) {
        esc = RegisterHotKey(owner,2,MOD_NOREPEAT,VK_ESCAPE);
        active=true;
        if (!frameClock) frameClock=CreateWaitableTimerEx(nullptr,nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
        LARGE_INTEGER due{};
        due.QuadPart=-170000;
        timed=fast && frameClock && SetWaitableTimer(frameClock,&due,17,nullptr,nullptr,FALSE);
        if (!timed) SetTimer(owner,1,17,nullptr);
    }
    render();
}
LRESULT CALLBACK mouse(int code,WPARAM msg,LPARAM arg) {
    if (code==HC_ACTION && msg!=WM_MOUSEMOVE) {
        auto& m = *reinterpret_cast<MSLLHOOKSTRUCT*>(arg);
        UINT up=pendingUp.load();
        if (up && msg==LOWORD(up) &&
            (msg!=WM_XBUTTONUP || HIWORD(m.mouseData)==HIWORD(up))) {
            pendingUp=0;
            held=false;
            PostMessage(owner,inputEvent,0,0);
            return 1;
        }
        int key=trigger.load();
        if (key>=0) {
            bool middle = key==0 && msg==WM_MBUTTONDOWN;
            bool side = (key==1 || key==2) && msg==WM_XBUTTONDOWN &&
                        HIWORD(m.mouseData)==key;
            if (middle || side) {
                pendingUp=middle ? WM_MBUTTONUP : MAKELONG(WM_XBUTTONUP,key);
                held=true;
                PostMessage(owner,inputEvent,0,0);
                return 1;
            }
            if (sticky && msg==WM_MOUSEWHEEL && (GetAsyncKeyState(VK_CONTROL)&0x8000)) {
                PostMessage(owner,inputEvent,1,short(HIWORD(m.mouseData)));
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr,code,msg,arg);
}
// Windows waits for this thread before delivering pointer input to applications.
void listen(std::promise<DWORD> ready) {
    MSG msg;
    PeekMessage(&msg,nullptr,0,0,PM_NOREMOVE);
    HHOOK hook=SetWindowsHookEx(WH_MOUSE_LL,mouse,GetModuleHandle(nullptr),0);
    ready.set_value(hook ? GetCurrentThreadId() : 0);
    if (!hook) return;
    while (GetMessage(&msg,nullptr,0,0)>0) DispatchMessage(&msg);
    UnhookWindowsHookEx(hook);
}
void shortcuts() {
    f8=RegisterHotKey(owner,1,MOD_NOREPEAT,VK_F8);
    if (!f8) notify(L"F8 已被占用，请使用鼠标或托盘菜单中的持续放大。");
}
void labels(HWND d) {
    wchar_t text[32];
    for(int i=0;i<3;i++) {
        int v=int(SendDlgItemMessage(d,101+i,TBM_GETPOS,0,0));
        if (!i) swprintf_s(text,L"%.2f×",v/4.);
        else swprintf_s(text,i==1 ? L"%d%%" : L"%d",v);
        SetDlgItemText(d,111+i,text);
    }
}
void fill(HWND d,Options value,bool run) {
    for(int i=0;i<3;i++) {
        SendDlgItemMessage(d,101+i,TBM_SETRANGE,TRUE,MAKELONG(low[i],high[i]));
        SendDlgItemMessage(d,101+i,TBM_SETPOS,TRUE,value.*fields[i]);
    }
    SendDlgItemMessage(d,104,CB_SETCURSEL,value.trigger,0);
    SendDlgItemMessage(d,105,CB_SETCURSEL,value.position,0);
    CheckDlgButton(d,106,run?BST_CHECKED:BST_UNCHECKED);
    labels(d);
}
INT_PTR CALLBACK dialog(HWND d,UINT msg,WPARAM w,LPARAM) {
    if (msg==WM_INITDIALOG) {
        settings=d;
        for(auto s:{L"鼠标中键（按住滚轮）",L"鼠标后退键",L"鼠标前进键",L"仅用 F8 或托盘"})
            SendDlgItemMessage(d,104,CB_ADDSTRING,0,LPARAM(s));
        for(auto s:{L"智能避让（自动上下）",L"固定顶部",L"固定底部"})
            SendDlgItemMessage(d,105,CB_ADDSTRING,0,LPARAM(s));
        fill(d,opt,startup());
        return TRUE;
    }
    if (msg==WM_HSCROLL) { labels(d); return TRUE; }
    if (msg!=WM_COMMAND) return FALSE;
    switch(LOWORD(w)) {
    case 107: fill(d,Options{},false); return TRUE;
    case IDOK: {
        Options value;
        for(int i=0;i<5;i++)
            value.*fields[i]=int(SendDlgItemMessage(d,101+i,i<3?TBM_GETPOS:CB_GETCURSEL,0,0));
        bool run=IsDlgButtonChecked(d,106)==BST_CHECKED;
        if (!save(value)) {
            MessageBox(d,L"无法保存本地设置。",app,MB_ICONERROR);
            return TRUE;
        }
        opt=value;
        dirty=false;
        if ((run || startup()) && !setStartup(run)) {
            MessageBox(d,L"阅读设置已保存，登录启动项修改失败。",app,MB_ICONWARNING);
            return TRUE;
        }
        [[fallthrough]];
    }
    case IDCANCEL: EndDialog(d,0); return TRUE;
    }
    return FALSE;
}
void configure() {
    if (settings) { SetForegroundWindow(settings); return; }
    trigger=-1;
    stop();
    if (DialogBox(GetModuleHandle(nullptr),MAKEINTRESOURCE(1),owner,dialog)==-1)
        MessageBox(nullptr,L"设置窗口创建失败。",app,MB_ICONERROR);
    settings=nullptr;
    trigger=paused ? -1 : opt.trigger;
}
void menu() {
    if (settings) { SetForegroundWindow(settings); return; }
    POINT p;
    GetCursorPos(&p);
    HMENU context=CreatePopupMenu();
    AppendMenu(context,MF_STRING,1,L"设置");
    AppendMenu(context,(paused?MF_GRAYED:0)|(sticky?MF_CHECKED:0),2,L"持续放大  F8");
    AppendMenu(context,MF_STRING,3,paused?L"恢复使用":L"暂停使用");
    AppendMenu(context,MF_STRING,4,L"退出");
    SetForegroundWindow(owner);
    int choice=TrackPopupMenu(context,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,owner,nullptr);
    DestroyMenu(context);
    PostMessage(owner,WM_NULL,0,0);
    if (choice==1) configure();
    if (choice==2) { sticky=!sticky; update(); }
    if (choice==3) {
        trigger=-1;
        stop();
        paused=!paused;
        if (!paused) trigger=opt.trigger;
        if (paused && f8) { UnregisterHotKey(owner,1); f8=false; }
        if (!paused) shortcuts();
        icon.uFlags=NIF_TIP;
        wcscpy_s(icon.szTip,paused?L"阅读放大镜 · 已暂停":L"阅读放大镜 · 右键设置");
        Shell_NotifyIconW(NIM_MODIFY,&icon);
    }
    if (choice==4) PostQuitMessage(0);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if (taskbar && msg==taskbar) { addTray(); return 0; }
    switch(msg) {
    case trayEvent:
        if (l==WM_RBUTTONUP) menu();
        if (l==WM_LBUTTONDBLCLK) configure();
        return 0;
    case WM_APP+3: configure(); return 0;
    case WM_HOTKEY:
        if (w==2) stop();
        else if (!paused && !settings) { sticky=!sticky; update(); }
        return 0;
    case inputEvent:
        if (w && sticky) {
            wheel+=int(l);
            opt.zoom=std::clamp(opt.zoom+wheel/WHEEL_DELTA,5,20);
            wheel%=WHEEL_DELTA;
            dirty=true;
        }
        update();
        return 0;
    case WM_TIMER:
        if (active) {
            // The hook consumes button-down, so async key state can remain up.
            // Only the matching hook release ends a normal hold.
            if (!esc && GetAsyncKeyState(VK_ESCAPE)&0x8000) stop();
            else update();
        }
        return 0;
    case WM_DISPLAYCHANGE: monitor=nullptr; return 0;
    case WM_WTSSESSION_CHANGE:
        if (w==WTS_SESSION_LOCK || w==WTS_REMOTE_DISCONNECT || w==WTS_CONSOLE_DISCONNECT) {
            pendingUp=0;
            stop();
        }
        return 0;
    case WM_CLOSE: PostQuitMessage(0); return 0;
    }
    return DefWindowProc(h,msg,w,l);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE mutex=CreateMutex(nullptr,FALSE,L"Local\\ReadingLens.83550E0C");
    if (!mutex || GetLastError()==ERROR_ALREADY_EXISTS) {
        HWND other=FindWindow(L"ReadingLensOwner",app);
        if (other) PostMessage(other,WM_APP+3,0,0);
        return 0;
    }
    wchar_t folder[MAX_PATH];
    if (FAILED(SHGetFolderPath(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,folder))) return 1;
    ini=std::wstring(folder)+L"\\ReadingLens.ini";
    bool first=GetFileAttributes(ini.c_str())==INVALID_FILE_ATTRIBUTES;
    load();
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    if (!MagInitialize()) {
        MessageBox(nullptr,L"系统放大组件不可用。",app,MB_ICONERROR);
        return 1;
    }
    WNDCLASS wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=proc;
    wc.lpszClassName=L"ReadingLensOwner";
    RegisterClass(&wc);
    owner=CreateWindow(wc.lpszClassName,app,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    wc.lpfnWndProc=DefWindowProc;
    wc.lpszClassName=L"ReadingLensStrip";
    wc.hbrBackground=CreateSolidBrush(RGB(16,55,104));
    RegisterClass(&wc);
    lens=CreateWindowEx(WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
        wc.lpszClassName,app,WS_POPUP|WS_CLIPCHILDREN,0,0,400,100,nullptr,nullptr,instance,nullptr);
    mag=CreateWindow(WC_MAGNIFIER,L"",WS_CHILD|WS_VISIBLE,2,2,396,96,lens,nullptr,instance,nullptr);
    initStrip();
    taskbar=RegisterWindowMessage(L"TaskbarCreated");
    if (!owner || !mag || !MagSetWindowFilterList(mag,MW_FILTERMODE_EXCLUDE,1,&lens) ||
        !addTray()) {
        Shell_NotifyIcon(NIM_DELETE,&icon);
        MessageBox(nullptr,L"无法创建放大窗口、托盘或鼠标监听，请检查系统权限。",app,MB_ICONERROR);
        return 1;
    }
    trigger=opt.trigger;
    std::promise<DWORD> ready;
    auto result=ready.get_future();
    std::thread input(listen,std::move(ready));
    DWORD inputId=result.get();
    if (!inputId) {
        input.join();
        Shell_NotifyIcon(NIM_DELETE,&icon);
        MessageBox(nullptr,L"鼠标监听启动失败。",app,MB_ICONERROR);
        return 1;
    }
    WTSRegisterSessionNotification(owner,NOTIFY_FOR_THIS_SESSION);
    shortcuts();
    if (first) configure();
    MSG msg;
    while(nextMessage(msg)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    PostThreadMessage(inputId,WM_QUIT,0,0);
    input.join();
    stop();
    if (frameClock) CloseHandle(frameClock);
    if (f8) UnregisterHotKey(owner,1);
    WTSUnRegisterSessionNotification(owner);
    Shell_NotifyIcon(NIM_DELETE,&icon);
    DestroyWindow(lens);
    DestroyWindow(owner);
    MagUninitialize();
    CloseHandle(mutex);
    return 0;
}
