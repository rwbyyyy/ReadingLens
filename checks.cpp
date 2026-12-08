#include "layout.h"
// Move the sampled point without moving the user's pointer.
BOOL samplePoint(POINT* p) {
    static int tick=0;
    ++tick;
    *p={300+(tick*61%850),350+tick*13%300};
    return TRUE;
}
#define GetCursorPos samplePoint
#include "main.cpp"
#undef GetCursorPos
#include <cstdio>
// Use a real magnifier and timer without sending input to other applications.
int holdCheck() {
    if (!MagInitialize()) return 2;
    WNDCLASS wc{};
    wc.hInstance=GetModuleHandle(nullptr);
    wc.lpfnWndProc=proc;
    wc.lpszClassName=L"ReadingLensHoldCheck";
    RegisterClass(&wc);
    owner=CreateWindow(wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,nullptr);
    lens=CreateWindowEx(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
        L"STATIC",L"",WS_POPUP,0,0,400,100,nullptr,nullptr,wc.hInstance,nullptr);
    mag=CreateWindow(WC_MAGNIFIER,L"",WS_CHILD|WS_VISIBLE,2,2,396,96,lens,nullptr,wc.hInstance,nullptr);
    initStrip();
    if (!owner || !mag || !MagSetWindowFilterList(mag,MW_FILTERMODE_EXCLUDE,1,&lens)) return 3;
    MSLLHOOKSTRUCT event{};
    mouse(HC_ACTION,WM_MBUTTONDOWN,LPARAM(&event));
    int frames=0;
    auto start=GetTickCount64();
    LARGE_INTEGER freq, before, after;
    QueryPerformanceFrequency(&freq);
    double timerMs=0, paintMs=0;
    while (GetTickCount64()-start<3000) {
        MSG msg;
        if (!nextMessage(msg)) return 6;
        QueryPerformanceCounter(&before);
        DispatchMessage(&msg);
        QueryPerformanceCounter(&after);
        double elapsed=1000.0*(after.QuadPart-before.QuadPart)/freq.QuadPart;
        if (msg.message==WM_PAINT) paintMs+=elapsed;
        if (msg.message==WM_TIMER) {
            timerMs+=elapsed;
            ++frames;
            if (!held || !IsWindowVisible(lens)) return 4;
        }
    }
    mouse(HC_ACTION,WM_MBUTTONUP,LPARAM(&event));
    MSG msg;
    while (PeekMessage(&msg,owner,inputEvent,inputEvent,PM_REMOVE)) DispatchMessage(&msg);
    if (frames<10 || held || IsWindowVisible(lens)) return 5;
    printf("Fast path: %d\n",fast);
    DestroyWindow(lens);
    DestroyWindow(owner);
    MagUninitialize();
    printf("3s: %d updates, timer %.2f ms/frame, paint %.2f ms/frame, hidden on release\n",
           frames,timerMs/frames,paintMs/frames);
    return 0;
}
int main(int argc,char** argv) {
    if (argc==2 && std::string(argv[1])=="--hold") return holdCheck();
    // Exercise the same hook callback without injecting clicks into the desktop.
    owner=CreateWindow(L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandle(nullptr),nullptr);
    if (!owner) return 1;
    MSLLHOOKSTRUCT event{};
    auto send = [&](UINT message) { return mouse(HC_ACTION,message,LPARAM(&event)); };
    if (send(WM_MBUTTONDOWN)!=1 || !held || pendingUp!=WM_MBUTTONUP) return 1;
    if (send(WM_MBUTTONUP)!=1 || held || pendingUp) return 1;
    sticky=true;
    send(WM_MBUTTONDOWN);
    send(WM_MBUTTONUP);
    if (!sticky || held) return 1;
    trigger=-1;
    send(WM_MBUTTONDOWN);
    if (held || pendingUp) return 1;
    DestroyWindow(owner);
    puts("Middle button, release, sticky and pause checks passed");
    int count=0;
    for (int dpi:{96,120,144})
    for (int origin:{-1920,0,1920})
    for (int zoom:{5,8,20})
    for (int height:{60,120,300}) {
        RECT screen{origin,0,origin+1920,1080}, work{origin,0,origin+1920,1040};
        bool above=false;
        for (int y=0;y<1080;y++)
        for (int x:{origin,origin+960,origin+1919}) {
            POINT p{x,y};
            Layout b=place(p,screen,work,dpi,{zoom,80,height},above);
            if (!PtInRect(&b.source,p) || b.source.left<origin || b.source.right>screen.right ||
                b.source.top<0 || b.source.bottom>1080 || b.y<0 || b.y+b.height>1040 ||
                (b.y<=y && y<b.y+b.height) || b.width!=1536 || b.x!=origin+192) return 1;
            ++count;
        }
    }
    printf("%d layout checks passed\n",count);
}
