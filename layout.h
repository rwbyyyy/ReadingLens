#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>

struct Options {
    int zoom = 8, width = 80, height = 120, trigger = 0, position = 0;
};
struct Layout {
    int x, y, width, height;
    RECT source;
};
inline Layout place(POINT p, RECT screen, RECT work, int dpi, Options o, bool& above) {
    auto scale = [dpi](int n) { return MulDiv(n, dpi, 96); };
    int gap = scale(24);
    int w = MulDiv(work.right - work.left, o.width, 100);
    int h = std::min(scale(o.height), int(work.bottom - work.top)/2 - gap);
    int bottom = work.bottom - h;
    if (p.y + gap > bottom) above = true;
    if (p.y + gap + scale(32) <= bottom || p.y - gap - h < work.top) above = false;
    int y = above ? p.y - gap - h : p.y + gap;
    if (o.position == 1) y = work.top;
    if (o.position == 2) y = bottom;
    int sw = int(std::ceil((w-4)*4.0/o.zoom));
    int sh = int(std::ceil((h-4)*4.0/o.zoom));
    LONG left = std::clamp(p.x-sw/2, screen.left, screen.right-sw);
    LONG top = std::clamp(p.y-sh/2, screen.top, screen.bottom-sh);
    return {int(work.left + (work.right-work.left-w)/2), std::clamp(y,int(work.top),bottom),
            w,h,{left,top,left+sw,top+sh}};
}
