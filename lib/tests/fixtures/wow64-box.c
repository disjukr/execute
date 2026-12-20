#include <windows.h>
#include "desktop-dc-probe.h"
#include "appbar-probe.h"
#include "touch-window-probe.h"

static unsigned disabled,restored,canceled;
static LRESULT CALLBACK owner_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_CANCELMODE) canceled++;
    if (msg==WM_ENABLE) {
        if (wp) restored++; else disabled++;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void start(void)
{
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    ULONG (WINAPI *generation)(void)=(void *)GetProcAddress(gdi,"GdiEntry13");
    ULONG (WINAPI *alias)(void)=(void *)GetProcAddress(gdi,"DdQueryDisplaySettingsUniqueness");
    if (!gdi || !generation || !alias || !generation() || generation()!=alias()) ExitProcess(18);
    check_desktop_dc(gdi);
    FreeLibrary(gdi);
    HDC screen=GetDC(NULL);
    if (!screen || WindowFromDC(screen)!=GetDesktopWindow() || GetDeviceCaps(screen,LOGPIXELSX)!=GetDpiForSystem() ||
        GetDeviceCaps(screen,HORZRES)!=GetSystemMetrics(SM_CXSCREEN) ||
        !ReleaseDC(NULL,screen) || ReleaseDC(NULL,screen)) ExitProcess(20);
    HWINSTA station=GetProcessWindowStation();
    HDESK desktop=GetThreadDesktop(GetCurrentThreadId());
    USEROBJECTFLAGS flags;
    DWORD size;
    if (!station || !desktop || (HANDLE)station==(HANDLE)desktop || InSendMessage() ||
        !GetUserObjectInformationW(station,UOI_FLAGS,&flags,sizeof(flags),&size) ||
        size!=sizeof(flags) || !(flags.dwFlags&WSF_VISIBLE)) ExitProcess(6);
    char name[8];
    if (GetUserObjectInformationA(station,UOI_NAME,name,7,&size)) ExitProcess(11);
    if (GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(13);
    if (size!=16) ExitProcess(14);
    if (!GetUserObjectInformationA(station,UOI_NAME,name,sizeof(name),&size)) ExitProcess(15);
    if (size!=8 || name[0]!='W' || name[6]!='0' || name[7]) ExitProcess(16);
    if (!GetUserObjectInformationA(station,UOI_FLAGS,&flags,sizeof(flags),&size) ||
        !(flags.dwFlags&WSF_VISIBLE)) ExitProcess(17);
    if (!GetDoubleClickTime() || !SetCaretBlinkTime(370) || GetCaretBlinkTime()!=370 ||
        !SetCaretBlinkTime(500) || MsgWaitForMultipleObjectsEx(0,NULL,0,QS_POSTMESSAGE,0)!=WAIT_TIMEOUT)
        ExitProcess(12);
    if (!SetProcessDPIAware() || !IsProcessDPIAware() ||
        GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext())!=DPI_AWARENESS_SYSTEM_AWARE)
        ExitProcess(10);
    HMONITOR primary=MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info={.cbSize=sizeof(info)};
    DISPLAY_DEVICEW adapter,monitor;
    DEVMODEW mode;
    adapter.cb=sizeof(adapter);
    monitor.cb=sizeof(monitor);
    mode.dmSize=sizeof(mode);
    if (!EnumDisplayDevicesW(NULL,0,&adapter,0) ||
        !(adapter.StateFlags&DISPLAY_DEVICE_PRIMARY_DEVICE) || !adapter.DeviceName[0] ||
        !EnumDisplayDevicesW(adapter.DeviceName,0,&monitor,0) || !(monitor.StateFlags&DISPLAY_DEVICE_ACTIVE) ||
        EnumDisplayDevicesW(NULL,1,&monitor,0) ||
        !EnumDisplaySettingsW(adapter.DeviceName,ENUM_CURRENT_SETTINGS,&mode) ||
        mode.dmPelsWidth!=GetSystemMetrics(SM_CXSCREEN) || mode.dmPelsHeight!=GetSystemMetrics(SM_CYSCREEN) ||
        !EnumDisplaySettingsExW(NULL,0,&mode,0)) ExitProcess(19);
    BOOL pref=TRUE;
    UINT lines=0;
    int mouse[3];
    ANIMATIONINFO animation={sizeof(animation),TRUE};
    if (!SystemParametersInfoW(SPI_GETKEYBOARDCUES,0,&pref,0) || pref ||
        !SystemParametersInfoA(SPI_GETUIEFFECTS,0,&pref,0) || !pref ||
        !SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0) || lines!=3 ||
        !SystemParametersInfoW(SPI_GETMOUSE,0,mouse,0) || mouse[1]!=10 ||
        !SystemParametersInfoW(SPI_GETANIMATION,sizeof(animation),&animation,0) || animation.iMinAnimate ||
        SystemParametersInfoW(SPI_GETKEYBOARDCUES,0,NULL,0) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(21);
    RECT ansi,wide;
    if (!primary || !GetMonitorInfoW(primary,&info) || !(info.dwFlags&MONITORINFOF_PRIMARY) ||
        !SystemParametersInfoA(SPI_GETWORKAREA,0,&ansi,0) ||
        !SystemParametersInfoW(SPI_GETWORKAREA,0,&wide,0) ||
        ansi.left!=wide.left || ansi.top!=wide.top || ansi.right!=wide.right || ansi.bottom!=wide.bottom ||
        ansi.right!=info.rcWork.right || ansi.bottom!=info.rcWork.bottom ||
        ansi.right<=ansi.left || ansi.bottom<=ansi.top || ansi.bottom>GetSystemMetrics(SM_CYSCREEN)) ExitProcess(8);
    if (!check_appbar(&info)) ExitProcess(26);
    struct { HIGHCONTRASTW contrast; DWORD guard; } hc={{sizeof(HIGHCONTRASTW),1,(WCHAR *)1},42};
    NONCLIENTMETRICSA metrics;
    metrics.cbSize=sizeof(metrics);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc.contrast),&hc.contrast,0) ||
        hc.guard!=42 || hc.contrast.dwFlags || hc.contrast.lpszDefaultScheme ||
        !SystemParametersInfoA(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0) ||
        metrics.iCaptionHeight<=0 || !metrics.lfCaptionFont.lfHeight ||
        !GetDpiForSystem() || GetSystemMetricsForDpi(SM_CXICON,192)!=64) ExitProcess(9);
    UINT atom=RegisterWindowMessageW(L"Wow64 test");
    if (atom<0xc000 || atom!=RegisterWindowMessageA("Wow64 test") ||
        atom!=RegisterClipboardFormatW(L"Wow64 test")) ExitProcess(1);
    CHANGEFILTERSTRUCT filter={sizeof(filter),42};
    if (ChangeWindowMessageFilterEx(NULL,WM_DROPFILES,MSGFLT_ALLOW,&filter) ||
        GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || filter.ExtStatus!=42 ||
        ChangeWindowMessageFilterEx(NULL,WM_DROPFILES,3,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(22);
    if (ChangeWindowMessageFilter(WM_DROPFILES,MSGFLT_ADD) || GetLastError()!=ERROR_NOT_SUPPORTED ||
        ChangeWindowMessageFilter(0x10000,MSGFLT_ADD) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(7);
    if (!GetSysColor(COLOR_WINDOW) || !GetSysColorBrush(COLOR_WINDOW)) ExitProcess(2);
    UINT_PTR id=SetTimer(NULL,0,1000,NULL);
    if (!id || !KillTimer(NULL,id) || KillTimer(NULL,id)) ExitProcess(3);
    WNDCLASSW wc={.lpfnWndProc=owner_proc,.hInstance=GetModuleHandleW(NULL),.lpszClassName=L"GuestBoxOwner"};
    if (!RegisterClassW(&wc)) ExitProcess(21);
    HWND owner=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"",WS_POPUP,0,0,2,2,NULL,NULL,wc.hInstance,NULL);
    if (!owner) ExitProcess(22);
    check_touch_registration(owner);
    if (MessageBoxA(owner,"Continue?","WoW64 question",MB_YESNO|MB_DEFBUTTON2)!=IDNO)
        ExitProcess(4);
    if (canceled!=1 || disabled!=1 || restored!=1 || !IsWindowEnabled(owner)) ExitProcess(23);
    if (!SetLayeredWindowAttributes(owner,0,128,LWA_ALPHA)) ExitProcess(25);
    if (MessageBoxW(NULL,L"Unicode \x2603",L"WoW64",MB_OK|MB_TASKMODAL)!=IDOK)
        ExitProcess(5);
    if (canceled!=2 || disabled!=2 || restored!=2 || !IsWindowEnabled(owner) || !DestroyWindow(owner))
        ExitProcess(24);
    ExitProcess(42);
}
