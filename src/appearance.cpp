#include "appearance.h"
#include <shellscalingapi.h>
#include <algorithm>
#include <cwchar>

namespace realclock {
namespace {
int px(int value, UINT dpi) { return MulDiv(value, dpi, 96); }
HWND shellBar() { return FindWindowW(L"Shell_TrayWnd", nullptr); }
BOOL CALLBACK findClock(HWND child, LPARAM result) {
    wchar_t cls[64]{};
    GetClassNameW(child, cls, 64);
    if (wcscmp(cls, L"TrayClockWClass") == 0 && IsWindowVisible(child)) {
        *reinterpret_cast<HWND*>(result) = child;
        return FALSE;
    }
    return TRUE;
}
bool fullScreenOn(const MONITORINFO& monitor, HWND bar, HWND clock) {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == bar || fg == clock || IsChild(bar, fg) || IsIconic(fg)) return false;
    wchar_t name[64]{};
    GetClassNameW(fg, name, 64);
    if (wcscmp(name,L"WorkerW")==0 || wcscmp(name,L"Progman")==0 ||
        wcscmp(name,L"Shell_SecondaryTrayWnd")==0) return false;
    RECT r{};
    // Maximized, framed windows can extend past the work area when the taskbar is auto-hidden.
    if ((GetWindowLongPtrW(fg, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;
    return GetWindowRect(fg, &r) && r.left <= monitor.rcMonitor.left && r.top <= monitor.rcMonitor.top &&
           r.right >= monitor.rcMonitor.right && r.bottom >= monitor.rcMonitor.bottom;
}
}

Colors palette(Theme theme) {
    HIGHCONTRASTW hc{sizeof(hc)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
        (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        const auto bg=GetSysColor(COLOR_WINDOW), fg=GetSysColor(COLOR_WINDOWTEXT);
        return {GetRValue(bg)<128,bg,fg,fg,GetSysColor(COLOR_HIGHLIGHT),fg,bg};
    }
    const bool dark = theme == Theme::Dark || (theme == Theme::System && systemDark());
    if (dark) return {true,RGB(29,35,41),RGB(245,248,250),RGB(187,199,205),RGB(126,223,207),
                      RGB(245,191,109),RGB(47,55,62)};
    return {false,RGB(240,245,246),RGB(21,39,48),RGB(65,82,89),RGB(8,103,96),
            RGB(135,77,10),RGB(255,255,255)};
}

void paintClock(HWND hwnd, HDC dc, const Colors& c, const std::wstring& time,
                const std::wstring& detail, bool warning) {
    RECT r{}; GetClientRect(hwnd, &r);
    if (!r.right || !r.bottom) return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
    if (!mem || !bitmap) {
        if (mem) DeleteDC(mem);
        if (bitmap) DeleteObject(bitmap);
        return;
    }
    auto oldBitmap = SelectObject(mem, bitmap);
    SetDCBrushColor(mem, c.bg);
    FillRect(mem, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    HPEN pen = CreatePen(PS_SOLID, 1, warning ? c.warning : c.accent);
    auto oldPen = SelectObject(mem, pen);
    const UINT dpi = GetDpiForWindow(hwnd);
    const int mid = r.bottom / 2;
    const int mark = px(4, dpi);
    for (int i = 0; i < std::max(1, px(2,dpi)); ++i) {
        MoveToEx(mem, mark+i, mid-px(8,dpi), nullptr);
        LineTo(mem, mark+i, mid+px(8,dpi));
    }
    SelectObject(mem,oldPen); DeleteObject(pen);
    const int titleH = std::min(px(18,dpi), std::max<int>(10, r.bottom * 42 / 100));
    const int detailH = std::min(px(12,dpi), std::max<int>(8, r.bottom * 30 / 100));
    HFONT title = CreateFontW(-titleH,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                 OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    HFONT sub = CreateFontW(-detailH,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                 OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const int split = r.bottom * 56 / 100;
    RECT rt{px(7,dpi),1,r.right-px(2,dpi),split+px(1,dpi)};
    RECT rd{rt.left,split-px(1,dpi),rt.right,r.bottom-1};
    SetBkMode(mem, TRANSPARENT); SetTextColor(mem,c.text);
    auto oldFont = SelectObject(mem,title);
    DrawTextW(mem,time.c_str(),-1,&rt,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(mem,sub); SetTextColor(mem,c.muted);
    DrawTextW(mem,detail.c_str(),-1,&rd,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(mem,oldFont); DeleteObject(title); DeleteObject(sub);
    BitBlt(dc,0,0,r.right,r.bottom,mem,0,0,SRCCOPY);
    SelectObject(mem,oldBitmap); DeleteObject(bitmap); DeleteDC(mem);
}

bool anchorCovered(HWND window) {
    RECT r{}; GetWindowRect(window,&r);
    POINT center{(r.left+r.right)/2,(r.top+r.bottom)/2};
    HWND above = WindowFromPoint(center);
    if (!above) return false;
    wchar_t cls[64]{};
    GetClassNameW(GetAncestor(above,GA_ROOT),cls,64);
    return wcscmp(cls,L"Shell_TrayWnd")==0 || wcscmp(cls,L"Shell_SecondaryTrayWnd")==0;
}

void placeClock(HWND hwnd, const Settings& s) {
    if (!s.overlay) { if (IsWindowVisible(hwnd)) ShowWindow(hwnd,SW_HIDE); return; }
    HWND bar = shellBar();
    POINT origin{};
    HMONITOR mon = s.customPosition ? MonitorFromPoint(s.position, MONITOR_DEFAULTTONULL) : nullptr;
    const bool fixed = mon != nullptr;
    if (!mon) mon = bar ? MonitorFromWindow(bar,MONITOR_DEFAULTTOPRIMARY) :
                          MonitorFromPoint(origin,MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon,&mi)) return;
    UINT dpi=96, yd=96;
    if (FAILED(GetDpiForMonitor(mon,MDT_EFFECTIVE_DPI,&dpi,&yd))) dpi = 96;
    int w = px(s.seconds ? 94 : 82, dpi), h = px(42, dpi);
    const RECT& screen=mi.rcMonitor;
    int x = screen.right-w-px(9,dpi), y=screen.bottom-h-px(2,dpi);
    if (fixed) {
        x = s.position.x; y = s.position.y;
    } else {
        RECT task{}, visible{};
        if (fullScreenOn(mi,bar,hwnd)) { ShowWindow(hwnd,SW_HIDE); return; }
        if (bar && GetWindowRect(bar,&task)) {
            const bool horizontal = task.right-task.left >= task.bottom-task.top;
            if (!IsWindowVisible(bar) || !IntersectRect(&visible,&screen,&task) ||
                (horizontal ? visible.bottom-visible.top : visible.right-visible.left) < px(8,dpi)) {
                ShowWindow(hwnd,SW_HIDE); return;
            }
            HWND nativeClock{};
            EnumChildWindows(bar,findClock,reinterpret_cast<LPARAM>(&nativeClock));
            RECT target = visible;
            RECT nativeRect{}, overlap{};
            const bool exact = nativeClock && GetWindowRect(nativeClock,&nativeRect) &&
                               IntersectRect(&overlap,&visible,&nativeRect);
            if (exact) target = overlap;
            if (horizontal) {
                h = std::min<int>(h, visible.bottom-visible.top);
                if (exact) w = std::max<int>(w, target.right-target.left);
                x = exact ? (target.left+target.right-w)/2 : target.right-w-px(9,dpi);
                y = (target.top+target.bottom-h)/2;
            } else {
                w = std::min<int>(w,visible.right-visible.left);
                x = (target.left+target.right-w)/2;
                y = exact ? (target.top+target.bottom-h)/2 : target.bottom-h-px(8,dpi);
            }
        }
    }
    x = std::clamp(x,int(screen.left),std::max(int(screen.left),int(screen.right)-w));
    y = std::clamp(y,int(screen.top),std::max(int(screen.top),int(screen.bottom)-h));
    RECT want{x,y,x+w,y+h}, was{};
    GetWindowRect(hwnd,&was);
    if (!EqualRect(&want,&was) || !IsWindowVisible(hwnd) || anchorCovered(hwnd))
        SetWindowPos(hwnd,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
}
}
