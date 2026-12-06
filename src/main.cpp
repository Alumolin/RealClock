#include "win_common.h"
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include "appearance.h"
#include "network.h"
#include "resource.h"
#include "settings.h"
#include "tray_icon.h"
#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <iterator>

using namespace realclock;
namespace {
constexpr auto controllerClass = L"RealClock.Controller.1";
constexpr auto overlayClass = L"RealClock.Overlay.1";
constexpr UINT trayEvent = WM_APP + 1, openSettings = WM_APP + 2;
constexpr GUID trayGuid{0x6becf01c,0xb292,0x4f14,{0xad,0x39,0xc6,0x76,0x87,0x50,0xbe,0x56}};
enum Command { Preferences = 200, SyncNow, Manual, ToggleOverlay, ResetPosition, Quit };
constexpr ULONGLONG normalPeriod = 30 * 60 * 1000, retryPeriod = 60 * 1000;

struct App {
    HINSTANCE instance{};
    HWND controller{}, overlay{}, dialog{};
    UINT taskbarCreated{};
    Settings settings;
    Colors colors{};
    std::vector<Zone> zones;
    size_t currentZone{};
    Anchor anchor;
    std::wstring source, time, detail, lastTip;
    std::shared_ptr<SyncJob> job;
    ULONGLONG nextQuery{}, lastLayout{}, retryTrayAt{}, lastManualRequest{};
    bool manual{}, failed{}, warning{}, added{}, modernTray{}, menuOpen{};
    bool guidTray = true;
    HICON icon{};
    int iconKey = -1;
    bool pressed{}, dragging{};
    POINT dragStart{}, originalPos{};
} app;

void selectZone() {
    const auto it = std::find_if(app.zones.begin(),app.zones.end(),
                                 [](const Zone& z){return z.key==app.settings.zoneKey;});
    app.currentZone = it == app.zones.end() ? 0 : static_cast<size_t>(it-app.zones.begin());
}
void sync() { if (!app.job) app.job = startQuery(app.settings.server); }
void acceptQuery(ULONGLONG now) {
    if (!app.job || !app.job->done.load(std::memory_order_acquire)) return;
    app.failed = !app.job->sample.valid;
    if (!app.failed) {
        app.anchor = app.job->sample;
        app.source = app.job->source;
        app.manual = false;
    }
    app.nextQuery = now + (app.failed ? retryPeriod : normalPeriod);
    app.job.reset();
}
std::wstring statusText(ULONGLONG now) {
    if (app.job) return L"Сверка с сервером времени…";
    if (!app.anchor.valid) return L"Нет ответа NTP. Время можно ввести через меню часов.";
    if (app.manual) return app.failed ? L"Введено вручную · сервер недоступен" : L"Время введено вручную";
    if (app.failed) {
        const auto minutes = (now-app.anchor.tickMs)/60000;
        return L"Автономно · последняя сверка " + std::to_wstring(minutes) + L" мин назад";
    }
    return L"NTP · " + app.source;
}

void updateTray(int hh, int mm, std::wstring tip, bool force, ULONGLONG now) {
    if (!app.added && !force && now < app.retryTrayAt) return;
    HWND bar = FindWindowW(L"Shell_TrayWnd",nullptr);
    UINT dpi = bar ? GetDpiForWindow(bar) : 96;
    int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi ? dpi : 96);
    const int key = ((((hh+1)*61+mm+1)*2+int(app.colors.dark))*2+int(app.warning))*160+size;
    if (tip.size() > 127) tip = tip.substr(0,126)+L"…";
    bool newIcon = force || key!=app.iconKey || !app.icon;
    if (app.added && !newIcon && tip==app.lastTip) return;
    HICON next = newIcon ? makeTrayIcon(size,hh,mm,app.colors.dark,app.warning) : nullptr;
    NOTIFYICONDATAW data{sizeof(data)};
    data.hWnd=app.controller; data.uID=1;
    data.uCallbackMessage=trayEvent;
    data.uFlags=NIF_TIP|NIF_SHOWTIP;
    data.guidItem=trayGuid;
    if (app.guidTray) data.uFlags|=NIF_GUID;
    if (!app.added) data.uFlags |= NIF_MESSAGE;
    if (newIcon || !app.added) {
        data.hIcon=next ? next : app.icon;
        if (!data.hIcon) data.hIcon=LoadIconW(app.instance,MAKEINTRESOURCEW(IDI_APP));
        data.uFlags|=NIF_ICON;
    }
    std::copy(tip.begin(),tip.end(),data.szTip);
    BOOL accepted=Shell_NotifyIconW(app.added ? NIM_MODIFY : NIM_ADD,&data);
    // Explorer associates a GUID with an executable path. Also support moving the portable EXE.
    if (!accepted && !app.added && app.guidTray) {
        data.uFlags &= ~NIF_GUID;
        accepted=Shell_NotifyIconW(NIM_ADD,&data);
        if (accepted) app.guidTray=false;
    }
    if (accepted) {
        if (!app.added) {
            data.uVersion=NOTIFYICON_VERSION_4;
            app.modernTray=Shell_NotifyIconW(NIM_SETVERSION,&data)!=FALSE;
        }
        app.added=true; app.lastTip=std::move(tip);
        if (next) { if (app.icon) DestroyIcon(app.icon); app.icon=next; app.iconKey=key; }
    } else {
        if (next) DestroyIcon(next);
        app.added=false; app.retryTrayAt=now+3000;
    }
}
void refresh(bool force=false) {
    const auto now=GetTickCount64();
    acceptQuery(now);
    if (!app.job && now>=app.nextQuery) sync();
    SYSTEMTIME local{};
    const auto& zone=app.zones[app.currentZone];
    const auto utc=app.anchor.valid ? app.anchor.at(now) : 0;
    const bool valid=app.anchor.valid && toLocal(zone,utc,local);
    const auto time=valid ? formatTime(local,app.settings.seconds) : (app.settings.seconds ? L"--:--:--" : L"--:--");
    const std::wstring detail=valid ? formatDate(local) : (app.job ? L"Сверка…" : L"Нет времени");
    const bool warning=!valid || app.failed || app.manual;
    if (force || time!=app.time || detail!=app.detail || warning!=app.warning) {
        app.time=time; app.detail=detail; app.warning=warning;
        InvalidateRect(app.overlay,nullptr,FALSE);
    }
    const auto tip = valid ? time+L"  "+detail+L"  "+utcOffset(local,utc)+L"\n"+statusText(now)
                           : L"RealClock\n"+statusText(now);
    updateTray(valid ? local.wHour : -1,valid ? local.wMinute : -1,tip,force,now);
    if (!app.pressed && !app.menuOpen && (force || now-app.lastLayout>=1000)) {
        placeClock(app.overlay,app.settings);
        app.lastLayout=now;
    }
}

struct DialogLook {
    Colors colors{};
    HBRUSH bg{}, field{};
    HFONT large{};
    bool settings = false;
    void clear() {
        if (bg) DeleteObject(bg);
        if (field) DeleteObject(field);
        bg=nullptr; field=nullptr;
    }
    ~DialogLook() { clear(); if (large) DeleteObject(large); }
};
void applyLook(HWND dlg, DialogLook& look, Theme theme) {
    look.clear();
    look.colors=palette(theme);
    look.bg=CreateSolidBrush(look.colors.bg); look.field=CreateSolidBrush(look.colors.field);
    BOOL dark=look.colors.dark;
    DwmSetWindowAttribute(dlg,20,&dark,sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    EnumChildWindows(dlg,[](HWND w,LPARAM d)->BOOL {
        wchar_t cls[32]{}; GetClassNameW(w,cls,32);
        if (wcscmp(cls,L"Button")==0 || wcscmp(cls,L"ComboBox")==0 || wcscmp(cls,L"Edit")==0) {
            const bool check=(GetWindowLongPtrW(w,GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX &&
                             wcscmp(cls,L"Button")==0;
            SetWindowTheme(w,d ? (check ? L"" : L"DarkMode_Explorer") : L"Explorer",nullptr);
        }
        return TRUE;
    }, dark);
    RedrawWindow(dlg,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_FRAME);
}
std::wstring fieldText(HWND dlg,int id) {
    HWND item=GetDlgItem(dlg,id);
    std::wstring s(static_cast<size_t>(GetWindowTextLengthW(item))+1,L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(item,s.data(),int(s.size()))));
    return s;
}
void setDifferent(HWND dlg,int id,const std::wstring& value) {
    if (fieldText(dlg,id)!=value) SetDlgItemTextW(dlg,id,value.c_str());
}
void preview(HWND dlg) {
    const auto now=GetTickCount64();
    auto idx=SendDlgItemMessageW(dlg,IDC_ZONE,CB_GETCURSEL,0,0);
    if (idx<0 || static_cast<size_t>(idx)>=app.zones.size()) idx=0;
    SYSTEMTIME local{};
    auto utc=app.anchor.valid ? app.anchor.at(now) : 0;
    const bool ok=app.anchor.valid && toLocal(app.zones[static_cast<size_t>(idx)],utc,local);
    setDifferent(dlg,IDC_CLOCK,ok ? formatTime(local,true)+L"   "+utcOffset(local,utc) : L"--:--:--");
    setDifferent(dlg,IDC_STATUS,statusText(now));
}
bool validHost(const std::wstring& server) {
    return server.size()<=253 && std::all_of(server.begin(),server.end(),[](wchar_t c) {
        return (c>=L'0' && c<=L'9') || (c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') ||
               c==L'.' || c==L'-' || c==L':' || c==L'%';
    });
}
bool commitSettings(HWND dlg) {
    auto server=fieldText(dlg,IDC_SERVER);
    const auto start=server.find_first_not_of(L" \t");
    server=start==std::wstring::npos ? L"" : server.substr(start,server.find_last_not_of(L" \t")-start+1);
    if (!validHost(server)) {
        MessageBoxW(dlg,L"Введите имя NTP-сервера или IP-адрес, например time.cloudflare.com.",
                    L"Сервер времени",MB_OK|MB_ICONINFORMATION);
        SetFocus(GetDlgItem(dlg,IDC_SERVER)); return false;
    }
    auto value=app.settings;
    auto idx=SendDlgItemMessageW(dlg,IDC_ZONE,CB_GETCURSEL,0,0);
    if (idx>=0 && static_cast<size_t>(idx)<app.zones.size()) value.zoneKey=app.zones[static_cast<size_t>(idx)].key;
    value.theme=static_cast<Theme>(SendDlgItemMessageW(dlg,IDC_THEME,CB_GETCURSEL,0,0));
    value.seconds=IsDlgButtonChecked(dlg,IDC_SECONDS)==BST_CHECKED;
    value.overlay=IsDlgButtonChecked(dlg,IDC_OVERLAY)==BST_CHECKED;
    value.server=server;
    const bool startup=IsDlgButtonChecked(dlg,IDC_STARTUP)==BST_CHECKED;
    if (startup!=startsAtLogin() && !setStartAtLogin(startup)) {
        MessageBoxW(dlg,L"Windows не удалось сохранить настройку автозапуска.",L"RealClock",MB_OK|MB_ICONERROR);
        return false;
    }
    if (!saveSettings(value)) {
        MessageBoxW(dlg,L"Windows не удалось сохранить настройки часов.",L"RealClock",MB_OK|MB_ICONERROR);
        return false;
    }
    const bool changed=server!=app.settings.server;
    app.settings=std::move(value); selectZone(); app.colors=palette(app.settings.theme);
    if (changed) { app.job.reset(); app.nextQuery=0; }
    refresh(true);
    return true;
}
INT_PTR CALLBACK dialogProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    auto* look=reinterpret_cast<DialogLook*>(GetWindowLongPtrW(dlg,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        look=reinterpret_cast<DialogLook*>(lp);
        SetWindowLongPtrW(dlg,DWLP_USER,lp); app.dialog=dlg;
        SendMessageW(dlg,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(LoadIconW(app.instance,MAKEINTRESOURCEW(IDI_APP))));
        if (look->settings) {
            for (const Zone& z : app.zones)
                SendDlgItemMessageW(dlg,IDC_ZONE,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(z.label.c_str()));
            SendDlgItemMessageW(dlg,IDC_ZONE,CB_SETCURSEL,app.currentZone,0);
            for (const wchar_t* name : {L"Как у панели задач", L"Тёмная", L"Светлая"})
                SendDlgItemMessageW(dlg,IDC_THEME,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
            SendDlgItemMessageW(dlg,IDC_THEME,CB_SETCURSEL,static_cast<int>(app.settings.theme),0);
            CheckDlgButton(dlg,IDC_OVERLAY,app.settings.overlay ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(dlg,IDC_SECONDS,app.settings.seconds ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(dlg,IDC_STARTUP,startsAtLogin() ? BST_CHECKED : BST_UNCHECKED);
            SendDlgItemMessageW(dlg,IDC_SERVER,EM_SETLIMITTEXT,253,0);
            SetDlgItemTextW(dlg,IDC_SERVER,app.settings.server.c_str());
            look->large=CreateFontW(-MulDiv(26,GetDpiForWindow(dlg),96),0,0,0,FW_SEMIBOLD,
                FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
            SendDlgItemMessageW(dlg,IDC_CLOCK,WM_SETFONT,reinterpret_cast<WPARAM>(look->large),TRUE);
            preview(dlg); SetTimer(dlg,1,400,nullptr);
        } else {
            const auto& z=app.zones[app.currentZone];
            SetDlgItemTextW(dlg,IDC_ZONE,(L"Часовой пояс: "+z.label).c_str());
            SendDlgItemMessageW(dlg,IDC_DATE,EM_SETLIMITTEXT,10,0);
            SendDlgItemMessageW(dlg,IDC_TIME,EM_SETLIMITTEXT,8,0);
            SYSTEMTIME t{};
            if (app.anchor.valid && toLocal(z,app.anchor.at(GetTickCount64()),t)) {
                SetDlgItemTextW(dlg,IDC_DATE,formatDate(t).c_str());
                SetDlgItemTextW(dlg,IDC_TIME,formatTime(t,true).c_str());
            }
        }
        applyLook(dlg,*look,app.settings.theme);
        return TRUE;
    }
    if (!look) return FALSE;
    switch(msg) {
    case WM_TIMER: if (look->settings) preview(dlg); return TRUE;
    case WM_CTLCOLORDLG: return reinterpret_cast<INT_PTR>(look->bg);
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        const bool input=msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORLISTBOX;
        const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        HDC dc=reinterpret_cast<HDC>(wp);
        SetTextColor(dc,id==IDC_CLOCK ? look->colors.accent :
                        (id==IDC_HINT || id==IDC_STATUS ? look->colors.muted : look->colors.text));
        SetBkColor(dc,input ? look->colors.field : look->colors.bg);
        return reinterpret_cast<INT_PTR>(input ? look->field : look->bg);
    }
    case WM_COMMAND:
        if (HIWORD(wp)==CBN_SELCHANGE && LOWORD(wp)==IDC_ZONE) { preview(dlg); return TRUE; }
        if (HIWORD(wp)==CBN_SELCHANGE && LOWORD(wp)==IDC_THEME) {
            auto value=static_cast<Theme>(SendDlgItemMessageW(dlg,IDC_THEME,CB_GETCURSEL,0,0));
            applyLook(dlg,*look,value); return TRUE;
        }
        if (LOWORD(wp)==IDOK) {
            if (look->settings) { if (!commitSettings(dlg)) return TRUE; }
            else {
                std::int64_t ms{};
                if (!parseLocal(app.zones[app.currentZone],fieldText(dlg,IDC_DATE),fieldText(dlg,IDC_TIME),ms)) {
                    MessageBoxW(dlg,L"Проверьте дату в формате ДД.ММ.ГГГГ и время в формате ЧЧ:ММ или ЧЧ:ММ:СС. Указанное местное время должно существовать в выбранном поясе.",
                                L"Дата и время",MB_OK|MB_ICONINFORMATION); return TRUE;
                }
                const auto now=GetTickCount64();
                app.job.reset(); app.anchor={ms,now,true}; app.manual=true; app.failed=false;
                app.source.clear(); app.nextQuery=now+retryPeriod; refresh(true);
            }
            EndDialog(dlg,IDOK); return TRUE;
        }
        if (LOWORD(wp)==IDCANCEL) { EndDialog(dlg,IDCANCEL); return TRUE; }
        break;
    case WM_CLOSE: EndDialog(dlg,IDCANCEL); return TRUE;
    case WM_DESTROY: KillTimer(dlg,1); app.dialog=nullptr; return TRUE;
    }
    return FALSE;
}

void showDialog(bool settings) {
    if (app.dialog) { SetForegroundWindow(app.dialog); return; }
    DialogLook look; look.settings=settings;
    DialogBoxParamW(app.instance,MAKEINTRESOURCEW(settings ? IDD_SETTINGS : IDD_MANUAL),
                    app.controller,dialogProc,reinterpret_cast<LPARAM>(&look));
}
void showMenu(POINT where) {
    if (app.dialog) { SetForegroundWindow(app.dialog); return; }
    if (app.menuOpen) return;
    if (where.x==-1 && where.y==-1) GetCursorPos(&where);
    HMENU menu=CreatePopupMenu(); if (!menu) return;
    AppendMenuW(menu,MF_STRING,Preferences,L"Настройки…");
    SetMenuDefaultItem(menu,Preferences,FALSE);
    AppendMenuW(menu,MF_STRING|(app.job ? MF_GRAYED : 0),SyncNow,L"Сверить сейчас");
    AppendMenuW(menu,MF_STRING,Manual,L"Ввести время вручную…");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING|(app.settings.overlay ? MF_CHECKED : 0),ToggleOverlay,L"Окно поверх системных часов");
    AppendMenuW(menu,MF_STRING,ResetPosition,L"Вернуть окно к системным часам");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Quit,L"Выход");
    app.menuOpen=true; SetForegroundWindow(app.controller);
    const auto selected=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|TPM_RIGHTALIGN,
                                         where.x,where.y,app.controller,nullptr);
    PostMessageW(app.controller,WM_NULL,0,0);
    app.menuOpen=false; DestroyMenu(menu);
    if (selected) PostMessageW(app.controller,WM_COMMAND,selected,0);
}
LRESULT CALLBACK overlayProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_ERASEBKGND:return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(hwnd,&ps);
        paintClock(hwnd,dc,app.colors,app.time,app.detail,app.warning);
        EndPaint(hwnd,&ps); return 0;
    }
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_LBUTTONDOWN: {
        RECT r{}; GetWindowRect(hwnd,&r); app.originalPos={r.left,r.top};
        GetCursorPos(&app.dragStart); app.pressed=true; app.dragging=false;
        SetCapture(hwnd); return 0;
    }
    case WM_MOUSEMOVE:
        if (app.pressed && (wp&MK_LBUTTON)) {
            POINT p{}; GetCursorPos(&p); int dx=p.x-app.dragStart.x,dy=p.y-app.dragStart.y;
            if (!app.dragging) app.dragging=std::abs(dx)>=GetSystemMetrics(SM_CXDRAG) ||
                                            std::abs(dy)>=GetSystemMetrics(SM_CYDRAG);
            if (app.dragging) SetWindowPos(hwnd,HWND_TOPMOST,app.originalPos.x+dx,app.originalPos.y+dy,
                                           0,0,SWP_NOSIZE|SWP_NOACTIVATE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (app.pressed) {
            if (app.dragging) {
                RECT r{}; GetWindowRect(hwnd,&r); app.settings.position={r.left,r.top};
                app.settings.customPosition=true; saveSettings(app.settings);
            }
            app.pressed=app.dragging=false; ReleaseCapture();
            placeClock(hwnd,app.settings);
        } return 0;
    case WM_CAPTURECHANGED: app.pressed=app.dragging=false; return 0;
    case WM_LBUTTONDBLCLK: PostMessageW(app.controller,openSettings,0,0); return 0;
    case WM_CONTEXTMENU: showMenu({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}); return 0;
    case WM_DPICHANGED: InvalidateRect(hwnd,nullptr,FALSE); return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK controllerProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if (app.taskbarCreated && msg==app.taskbarCreated && app.overlay) {
        app.added=false; app.retryTrayAt=0; refresh(true); return 0;
    }
    switch(msg) {
    case WM_TIMER: refresh(); return 0;
    case openSettings: showDialog(true); return 0;
    case trayEvent:
        switch (app.modernTray ? LOWORD(lp) : static_cast<UINT>(lp)) {
        case WM_CONTEXTMENU: showMenu({GET_X_LPARAM(wp),GET_Y_LPARAM(wp)}); break;
        case WM_RBUTTONUP:
            if (!app.modernTray) { POINT p{}; GetCursorPos(&p); showMenu(p); }
            break;
        case WM_LBUTTONUP: case NIN_SELECT: case NIN_KEYSELECT:
            if (!app.dialog) PostMessageW(hwnd,openSettings,0,0);
            break;
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case Preferences: showDialog(true); break;
        case Manual: showDialog(false); break;
        case SyncNow: {
            const auto now=GetTickCount64();
            if (!app.lastManualRequest || now-app.lastManualRequest>=5000) {
                app.lastManualRequest=now; sync(); refresh();
            } break;
        }
        case ToggleOverlay: app.settings.overlay=!app.settings.overlay; saveSettings(app.settings); refresh(true); break;
        case ResetPosition:
            app.settings.overlay=true; app.settings.customPosition=false; saveSettings(app.settings); refresh(true); break;
        case Quit: DestroyWindow(hwnd); break;
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp==PBT_APMRESUMEAUTOMATIC || wp==PBT_APMRESUMESUSPEND) { sync(); if (app.overlay) refresh(true); }
        return TRUE;
    case WM_THEMECHANGED: case WM_SETTINGCHANGE: case WM_TIMECHANGE: case WM_DISPLAYCHANGE:
        if (app.overlay) {
            GetDynamicTimeZoneInformation(&app.zones.front().info);
            app.colors=palette(app.settings.theme); refresh(true);
        } return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: {
        KillTimer(hwnd,1);
        NOTIFYICONDATAW data{sizeof(data)}; data.hWnd=hwnd; data.uID=1;
        data.guidItem=trayGuid; data.uFlags=app.guidTray ? NIF_GUID : 0;
        if (app.added) Shell_NotifyIconW(NIM_DELETE,&data);
        if (app.overlay) { DestroyWindow(app.overlay); app.overlay=nullptr; }
        if (app.icon) DestroyIcon(app.icon);
        PostQuitMessage(0); return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    HANDLE mutex=CreateMutexW(nullptr,FALSE,L"Local\\RealClock.Desktop.1");
    if (mutex && GetLastError()==ERROR_ALREADY_EXISTS) {
        HWND first=nullptr;
        for (int i=0; i<30 && !first; ++i) {
            first=FindWindowW(controllerClass,nullptr); if (!first) Sleep(50);
        }
        if (first) { DWORD pid=0; GetWindowThreadProcessId(first,&pid); AllowSetForegroundWindow(pid);
                     PostMessageW(first,openSettings,0,0); }
        CloseHandle(mutex); return 0;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    app.instance=instance; app.settings=loadSettings(); app.zones=enumerateZones(); selectZone();
    app.colors=palette(app.settings.theme); app.taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc{}; wc.hInstance=instance; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(IDI_APP)); wc.lpszClassName=controllerClass; wc.lpfnWndProc=controllerProc;
    if (!RegisterClassW(&wc)) return 1;
    wc.style=CS_DBLCLKS; wc.lpszClassName=overlayClass; wc.lpfnWndProc=overlayProc;
    if (!RegisterClassW(&wc)) return 1;
    app.controller=CreateWindowExW(WS_EX_TOOLWINDOW,controllerClass,L"RealClock",WS_POPUP,
                               0,0,0,0,nullptr,nullptr,instance,nullptr);
    if (!app.controller) return 1;
    app.overlay=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_NOACTIVATE,overlayClass,L"RealClock — Часы",
                               WS_POPUP,0,0,1,1,nullptr,nullptr,instance,nullptr);
    if (!app.overlay) return 1;
    refresh(true); SetTimer(app.controller,1,250,nullptr);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    if (mutex) CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}
