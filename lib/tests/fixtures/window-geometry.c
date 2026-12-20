#include <windows.h>
#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwndParam(HWND,ULONG_PTR,DWORD);

static BOOL get_rect(HWND hwnd,RECT *out,UINT dpi,DWORD selector)
{
    struct { RECT *out; UINT dpi; } params={out,dpi};
    return (BOOL)NtUserCallHwndParam(hwnd,(ULONG_PTR)&params,selector);
}
#define WINDOW_RECT(h,p) get_rect(h,p,96,WINE_GET_WINDOW_RECT_SELECTOR)
#define CLIENT_RECT(h,p) get_rect(h,p,96,WINE_GET_CLIENT_RECT_SELECTOR)
#define CLIENT_TO_SCREEN(h,p) ((BOOL)NtUserCallHwndParam(h,(ULONG_PTR)(p),WINE_CLIENT_TO_SCREEN_SELECTOR))
#define SCREEN_TO_CLIENT(h,p) ((BOOL)NtUserCallHwndParam(h,(ULONG_PTR)(p),WINE_SCREEN_TO_CLIENT_SELECTOR))
static int map(HWND from,HWND to,POINT *points,UINT count)
{
    struct { HWND to; POINT *points; UINT count,dpi; } params={to,points,count,0};
    return (int)NtUserCallHwndParam(from,(ULONG_PTR)&params,WINE_MAP_WINDOW_POINTS_SELECTOR);
}
#define MAP map
#else
#define WINDOW_RECT GetWindowRect
#define CLIENT_RECT GetClientRect
#define CLIENT_TO_SCREEN ClientToScreen
#define SCREEN_TO_CLIENT ScreenToClient
#define MAP MapWindowPoints
#endif

static BOOL matches(RECT r,LONG l,LONG t,LONG rr,LONG b)
{
    return r.left==l && r.top==t && r.right==rr && r.bottom==b;
}
static BOOL point_matches(POINT p,LONG x,LONG y) { return p.x==x && p.y==y; }
static BOOL full_client;
static HWND resizing;
static unsigned resize_step;
static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (hwnd==resizing && msg==WM_WINDOWPOSCHANGED) {
        const WINDOWPOS *pos=(const WINDOWPOS *)l;
        RECT client;
        if (resize_step++ || pos->hwnd!=hwnd || pos->x!=-17 || pos->y!=26 || pos->cx!=158 ||
            pos->cy!=124 || (pos->flags&SWP_NOSIZE) || !(pos->flags&SWP_NOMOVE) ||
            !CLIENT_RECT(hwnd,&client) || !matches(client,0,0,142,85)) ExitProcess(17);
        return DefWindowProcW(hwnd,msg,w,l);
    }
    if (hwnd==resizing && msg==WM_SIZE) {
        if (resize_step++!=1 || w!=SIZE_RESTORED || l!=MAKELPARAM(142,85)) ExitProcess(18);
        return 0;
    }
    if (msg==WM_NCCALCSIZE && !full_client) return DefWindowProcW(hwnd,msg,w,l);
    if (msg==WM_NCCREATE) {
        /* The server's outer frame must exist before user callbacks. */
        RECT outer,client;
        if (!WINDOW_RECT(hwnd,&outer) || !CLIENT_RECT(hwnd,&client) ||
            outer.right-outer.left<client.right || outer.bottom-outer.top<client.bottom)
            ExitProcess(1);
        return TRUE;
    }
    return 0;
}
void start(void)
{
    static const WCHAR name[]=L"WindowGeometryFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=proc};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND win=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW|WS_VISIBLE,-17,26,240,160,NULL,NULL,NULL,NULL);
    HWND other=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,64,-30,33,45,NULL,NULL,NULL,NULL);
    RECT out;
    if (!win || !other || !WINDOW_RECT(win,&out) || !matches(out,-17,26,223,186) ||
        !CLIENT_RECT(win,&out) || !matches(out,0,0,224,121) ||
        !WINDOW_RECT(other,&out) || !matches(out,64,-30,97,15) ||
        !CLIENT_RECT(other,&out) || !matches(out,0,0,33,45)) ExitProcess(3);

    /* At 96 DPI both sizing and padded borders are 4px. The 23px
     * caption adds height only to the top of a resizable frame. */
    POINT points[2]={{2,3},{7,8}};
    if (MAP(win,other,points,2)!=(int)MAKELONG(-73,87) ||
        !point_matches(points[0],-71,90) || !point_matches(points[1],-66,95))
        ExitProcess(4);
    POINT p={3,5};
    if (!CLIENT_TO_SCREEN(win,&p) || !point_matches(p,-6,62) ||
        !SCREEN_TO_CLIENT(win,&p) || !point_matches(p,3,5) ||
        MAP(NULL,other,&p,1)!=(int)MAKELONG(-64,30) || !point_matches(p,-61,35))
        ExitProcess(5);
    SetLastError(123);
    if (MAP(win,win,points,2) || GetLastError()!=123 || !point_matches(points[0],-71,90))
        ExitProcess(6);
    SetLastError(123);
    if (MAP(NULL,NULL,NULL,0) || GetLastError()!=123 || CLIENT_RECT(win,(RECT *)(UINT_PTR)0x123) ||
        GetLastError()!=ERROR_NOACCESS) ExitProcess(7);

    /* Drive the existing process-group resize path, including DIB resize and
     * the server's accepted new client extent. No host OS window is used. */
    MSG resize={.hwnd=win,.message=0x80000001,.wParam=SIZE_RESTORED,.lParam=MAKELPARAM(142,85)};
    resizing=win;
    DispatchMessageW(&resize);
    resizing=NULL;
    if (resize_step!=2) ExitProcess(19);
    if (!CLIENT_RECT(win,&out) || !matches(out,0,0,142,85) ||
        !WINDOW_RECT(win,&out) || !matches(out,-17,26,141,150)) ExitProcess(8);

    HWND rtl=CreateWindowExW(WS_EX_LAYOUTRTL,name,name,WS_POPUP,512,256,20,35,NULL,NULL,NULL,NULL);
    p=(POINT){3,5};
    if (!rtl || !CLIENT_RECT(rtl,&out) || !matches(out,0,0,20,35) ||
        MAP(win,rtl,&p,1) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        !point_matches(p,3,5)) ExitProcess(9);

#ifdef TEST_WINE_WIN32U
    out=(RECT){1,2,3,4};
    if (get_rect(win,&out,144,WINE_GET_WINDOW_RECT_SELECTOR) ||
        GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED || !matches(out,1,2,3,4) ||
        !get_rect(win,&out,0,WINE_GET_WINDOW_RECT_SELECTOR) || !matches(out,-17,26,141,150))
        ExitProcess(10);
#endif

    HMENU menu=CreatePopupMenu();
    if (!menu || !AppendMenuW(menu,MF_STRING,1,L"Menu")) ExitProcess(13);
    HWND menued=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,91,17,100,120,NULL,menu,NULL,NULL);
    POINT menu_origin={0};
    if (!menued || !WINDOW_RECT(menued,&out) || !matches(out,91,17,191,137) ||
        !CLIENT_RECT(menued,&out) || !matches(out,0,0,84,62) ||
        !CLIENT_TO_SCREEN(menued,&menu_origin) || !point_matches(menu_origin,99,67) ||
        !DestroyWindow(menued))
        ExitProcess(14);

    HWND popup=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,20,30,240,180,NULL,NULL,NULL,NULL);
    if (!popup || !SetWindowLongW(popup,GWL_STYLE,WS_POPUP) || !MoveWindow(popup,0,0,500,300,TRUE) ||
        !CLIENT_RECT(popup,&out) || !matches(out,0,0,500,300) || !DestroyWindow(popup)) ExitProcess(16);

    /* An application handling WM_NCCALCSIZE itself may keep the entire
     * proposed rectangle as client area, even with WS_OVERLAPPEDWINDOW. */
    full_client=TRUE;
    HWND custom=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,31,27,200,120,NULL,NULL,NULL,NULL);
    POINT client_origin={0};
    if (!custom || !CLIENT_RECT(custom,&out) || !matches(out,0,0,200,120) ||
        !CLIENT_TO_SCREEN(custom,&client_origin) || !point_matches(client_origin,31,27) ||
        !DestroyWindow(custom)) ExitProcess(15);
    if (!DestroyWindow(win)) ExitProcess(11);
    out=(RECT){1,2,3,4};
    if (WINDOW_RECT(win,&out) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || !matches(out,1,2,3,4) ||
        MAP(other,win,&p,1) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE || !point_matches(p,3,5) ||
        CLIENT_TO_SCREEN(NULL,&p) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE)
        ExitProcess(12);
    ExitProcess(42);
}
