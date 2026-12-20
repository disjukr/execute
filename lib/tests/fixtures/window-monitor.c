#include <windows.h>
#include <stdint.h>
#include <limits.h>
#include "user32-display-path-probe.h"
#include "appbar-probe.h"

__declspec(dllimport) int _cputs(const char *);

#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallTwoParam(ULONG_PTR,ULONG_PTR,ULONG);
#define MonitorFromRect(rect,flags) ((HMONITOR)NtUserCallTwoParam((ULONG_PTR)(rect),flags,WINE_MONITOR_FROM_RECT_SELECTOR))
#define GetMonitorInfoW(mon,mi) ((BOOL)NtUserCallTwoParam((ULONG_PTR)(mon),(ULONG_PTR)(mi),WINE_GET_MONITOR_INFO_SELECTOR))
#endif

static BOOL at(LONG x,LONG y,DWORD flags,HMONITOR expected)
{
    return MonitorFromPoint((POINT){x,y},flags)==expected;
}

static BOOL rect_is(const RECT *rect,LONG left,LONG top,LONG right,LONG bottom)
{
    return rect->left==left && rect->top==top && rect->right==right && rect->bottom==bottom;
}

static BOOL ex_device_name(const WCHAR *name)
{
    static const WCHAR expected[]=L"\\\\.\\DISPLAY1";
    for (unsigned i=0;i<sizeof(expected)/sizeof(*expected);i++) if (name[i]!=expected[i]) return FALSE;
    return TRUE;
}

static HWND parent,child;
static unsigned displays,posts;
static LPARAM resolution;
static LRESULT CALLBACK display_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_DISPLAYCHANGE) {
        if (wp!=32 || hwnd!=parent || LOWORD(lp)!=GetSystemMetrics(SM_CXSCREEN) ||
            HIWORD(lp)!=GetSystemMetrics(SM_CYSCREEN)) ExitProcess(29);
        resolution=lp;
        ++displays;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static BOOL await_display(HMONITOR monitor,LONG width,LONG height,unsigned sequence,
                          ULONG (WINAPI *generation)(void),ULONG expected)
{
    MONITORINFO info={.cbSize=sizeof(info)};
    for (UINT i=0;i<4096;i++) {
        MSG msg;
        /* A filtered peek dispatches sent messages in the receiving thread.
         * Only the child's posted notification should be returned here. */
        while (PeekMessageW(&msg,NULL,WM_DISPLAYCHANGE,WM_DISPLAYCHANGE,PM_REMOVE)) {
            if (msg.hwnd!=child || msg.wParam!=32 || msg.lParam!=MAKELPARAM(width,height)) return FALSE;
            ++posts;
        }
        if (!GetMonitorInfoW(monitor,&info)) return FALSE;
        if (generation()==expected && rect_is(&info.rcMonitor,0,0,width,height) &&
            rect_is(&info.rcWork,0,0,width,height-48) && displays==sequence && posts==sequence &&
            resolution==MAKELPARAM(width,height)) return check_appbar(&info);
        Sleep(1);
    }
    return FALSE;
}

static void check_kmt_adapter_inventory(HMODULE gdi)
{
    struct adapter_list { ULONG count; void *adapters; };
    LONG (WINAPI *enumerate)(struct adapter_list *)=(void *)GetProcAddress(gdi,"D3DKMTEnumAdapters2");
    struct adapter_list list={77,NULL};
    if (!enumerate || enumerate(NULL)!=(LONG)0xc000000d ||
        enumerate(&list) || list.count!=34) ExitProcess(18);
    ULONG adapter[5]={0x12345678};
    list=(struct adapter_list){0,adapter};
    if (enumerate(&list)!=(LONG)0xc0000023 || list.count || adapter[0]!=0x12345678)
        ExitProcess(19);
    list.count=1;
    if (enumerate(&list) || list.count || adapter[0]!=0x12345678) ExitProcess(20);
}

static void check_kmt_properties(HMODULE gdi)
{
    struct properties { UINT operation,capacity; ULONG_PTR reserved; BYTE *data; UINT64 parameters[2]; };
    LONG (WINAPI *read)(const struct properties *)=(void *)GetProcAddress(gdi,"D3DKMTGetProperties");
    BYTE data[32];
    struct properties query={1,sizeof(data),0,data,{0,0}};
    SetLastError(0x421);
    if (!read || read(NULL)!=(LONG)0xc000000d || GetLastError()!=0x421) ExitProcess(21);
    for (UINT op=0;op<3;op++) {
        for (UINT i=0;i<sizeof(data);i++) data[i]=0xa5;
        query.operation=op;
        if (read(&query)) ExitProcess(22);
        for (UINT i=0;i<sizeof(data);i++)
            if (data[i]!=(i<(op ? 16 : 1) ? 0 : 0xa5)) ExitProcess(23);
    }
    query.capacity=15;
    data[0]=0xa5;
    if (read(&query)!=(LONG)0xc000000d || data[0]!=0xa5) ExitProcess(24);
    query.capacity=16;
    query.data=(void *)1;
    if (read(&query)!=(LONG)0xc000000d || GetLastError()!=0x421) ExitProcess(25);
    LONG (WINAPI *write)(const struct properties *)=(void *)GetProcAddress(gdi,"D3DKMTSetProperties");
    if (!write || write(NULL)!=(LONG)0xc000000d) ExitProcess(26);
    query.data=data;
    for (UINT i=0;i<16;i++) data[i]=0;
    if (write(&query)) ExitProcess(27);
    data[4]=0xff;
    if (write(&query)!=(LONG)0xc00000bb || data[4]!=0xff || read(&query) || data[4] ||
        GetLastError()!=0x421) ExitProcess(28);
}

void WINAPI start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    check_kmt_adapter_inventory(gdi);
    check_kmt_properties(gdi);
    ULONG (WINAPI *generation)(void)=(void *)GetProcAddress(gdi,"GdiEntry13");
    FARPROC alias=GetProcAddress(gdi,"DdQueryDisplaySettingsUniqueness");
    ULONG (WINAPI *config_generation)(void)=(void *)GetProcAddress(gdi,MAKEINTRESOURCEA(1004));
    if (!generation || (FARPROC)generation!=alias || !config_generation) ExitProcess(15);
    const ULONG initial=generation();
    if (!initial || (!mode && initial!=17) || generation()!=initial ||
        config_generation()!=initial) ExitProcess(16);
    HMONITOR monitor=MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTONULL);
    if (mode==L'N') {
        MONITORINFO absent={.cbSize=sizeof(absent),.dwFlags=0x77665544};
        if (monitor || !at(10,20,MONITOR_DEFAULTTOPRIMARY,NULL) ||
            !at(-20,-20,MONITOR_DEFAULTTONEAREST,NULL) ||
            GetMonitorInfoW((HMONITOR)1,&absent) || GetLastError()!=ERROR_INVALID_MONITOR_HANDLE ||
            absent.dwFlags!=0x77665544) ExitProcess(2);
        ExitProcess(42);
    }
    const int display_problem=check_display_paths();
    if (display_problem) ExitProcess(700+display_problem);
    if (!monitor || !at(0,0,MONITOR_DEFAULTTOPRIMARY,monitor) ||
        !at(639,479,MONITOR_DEFAULTTONULL,monitor) || !at(640,479,MONITOR_DEFAULTTONULL,NULL) ||
        !at(639,480,MONITOR_DEFAULTTONULL,NULL) || !at(-1,0,MONITOR_DEFAULTTONULL,NULL) ||
        !at(INT_MAX,INT_MAX,MONITOR_DEFAULTTONULL,NULL) ||
        !at(INT_MIN,INT_MIN,MONITOR_DEFAULTTONEAREST,monitor)) ExitProcess(3);
    if (!at(-1,10,MONITOR_DEFAULTTONEAREST,monitor) ||
        !at(647,480,MONITOR_DEFAULTTOPRIMARY,monitor) ||
        !at(647,480,0x100,NULL)) ExitProcess(4);

    RECT overlap={-2,90,14,110}, touches={-5,0,0,1};
    RECT inverted={639,479,30,31}, inverted_offscreen={640,480,0,0};
    RECT bottom={12,480,32,500};
    if (MonitorFromRect(&overlap,0)!=monitor || MonitorFromRect(&touches,0) ||
        MonitorFromRect(&inverted,0)!=monitor || MonitorFromRect(&inverted_offscreen,0) ||
        MonitorFromRect(&bottom,0) || MonitorFromRect(&bottom,MONITOR_DEFAULTTOPRIMARY)!=monitor ||
        MonitorFromRect(&bottom,MONITOR_DEFAULTTONEAREST)!=monitor) ExitProcess(5);
    if (MonitorFromRect(NULL,MONITOR_DEFAULTTOPRIMARY) || GetLastError()!=ERROR_NOACCESS) ExitProcess(6);

    const LONG work_height=mode==L'R' ? 432 : 480;
    MONITORINFO info={.cbSize=sizeof(info)};
    if (!GetMonitorInfoW(monitor,&info) || info.cbSize!=sizeof(info) || info.dwFlags!=MONITORINFOF_PRIMARY ||
        !rect_is(&info.rcMonitor,0,0,640,480) || !rect_is(&info.rcWork,0,0,640,work_height)) ExitProcess(7);
    if (mode==L'R' && !check_appbar(&info)) ExitProcess(41);
    MONITORINFOEXW ex={.cbSize=sizeof(ex)};
    if (!GetMonitorInfoW(monitor,(MONITORINFO*)&ex) || !ex_device_name(ex.szDevice) ||
        !rect_is(&ex.rcMonitor,0,0,640,480) || !rect_is(&ex.rcWork,0,0,640,work_height)) ExitProcess(8);

    info.rcWork.top=171;
    info.dwFlags=272;
    SetLastError(372);
    info.cbSize=sizeof(info)-1;
    if (GetMonitorInfoW(monitor,&info) || GetLastError()!=372 ||
        info.dwFlags!=272 || info.rcWork.top!=171) ExitProcess(9);
    info.cbSize=sizeof(info);
    if (GetMonitorInfoW((HMONITOR)0x1234,&info) || GetLastError()!=ERROR_INVALID_MONITOR_HANDLE ||
        info.dwFlags!=272 || info.rcWork.top!=171) ExitProcess(10);
    if (GetMonitorInfoW(monitor,NULL) || GetLastError()!=ERROR_NOACCESS ||
        GetSystemMetrics(SM_CXSCREEN)!=640 || GetSystemMetrics(SM_CYSCREEN)!=480 ||
        GetSystemMetrics(SM_XVIRTUALSCREEN) || GetSystemMetrics(SM_YVIRTUALSCREEN) ||
        GetSystemMetrics(SM_CXVIRTUALSCREEN)!=640 || GetSystemMetrics(SM_CYVIRTUALSCREEN)!=480 ||
        GetSystemMetrics(SM_CMONITORS)!=1 || !GetSystemMetrics(SM_SAMEDISPLAYFORMAT)) ExitProcess(11);

    if (mode==L'R') {
        WNDCLASSEXW wc={.cbSize=sizeof(wc),.style=CS_HREDRAW|CS_VREDRAW|CS_DBLCLKS|CS_OWNDC,
                         .lpfnWndProc=display_proc,.lpszClassName=L"Display listener"};
        if (!RegisterClassExW(&wc)) ExitProcess(30);
        parent=CreateWindowExW(0,wc.lpszClassName,L"Monitor",WS_POPUP,0,0,128,80,NULL,NULL,NULL,NULL);
        child=CreateWindowExW(0,wc.lpszClassName,L"Child",WS_CHILD,0,0,10,10,parent,NULL,NULL,NULL);
        if (!parent || !child) ExitProcess(31);
        HDC own=GetDC(parent),other=GetDC(child);
        HMODULE gdi=GetModuleHandleW(L"gdi32.dll");
        COLORREF (WINAPI *set_color)(HDC,COLORREF)=(void *)GetProcAddress(gdi,"SetTextColor");
        COLORREF (WINAPI *get_color)(HDC)=(void *)GetProcAddress(gdi,"GetTextColor");
        if (!own || !other || own==other || WindowFromDC(own)!=parent || !set_color || !get_color ||
            set_color(own,RGB(1,2,3))==CLR_INVALID || !ReleaseDC(parent,own) ||
            GetDC(parent)!=own || get_color(own)!=RGB(1,2,3) || get_color(other)==RGB(1,2,3) ||
            !ReleaseDC(child,other) || !ReleaseDC(parent,own)) ExitProcess(39);
        _cputs("guest monitor initial snapshot ready");
        if (!await_display(monitor,320,240,1,generation,initial+1) ||
            !at(0,0,MONITOR_DEFAULTTONULL,monitor) ||
            !at(319,239,MONITOR_DEFAULTTONULL,monitor) || !at(320,239,MONITOR_DEFAULTTONULL,NULL) ||
            !at(319,240,MONITOR_DEFAULTTONULL,NULL) || !at(639,479,MONITOR_DEFAULTTONEAREST,monitor) ||
            GetSystemMetrics(SM_CXSCREEN)!=320 || GetSystemMetrics(SM_CYSCREEN)!=240 ||
            GetSystemMetrics(SM_CXVIRTUALSCREEN)!=320 || GetSystemMetrics(SM_CYVIRTUALSCREEN)!=240) ExitProcess(14);
        _cputs("guest monitor resized snapshot ready");
        if (!await_display(monitor,640,480,2,generation,initial+2) ||
            generation()!=initial+2 || config_generation()!=initial+2)
            ExitProcess(17);
        RECT client;
        if (!GetClientRect(parent,&client) || !rect_is(&client,0,0,128,80)) ExitProcess(32);
        DestroyWindow(parent);
    }
    ExitProcess(42);
}
