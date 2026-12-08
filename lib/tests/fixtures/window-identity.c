#include <windows.h>
#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwnd(HWND,DWORD);
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwndParam(HWND,ULONG_PTR,DWORD);
__declspec(dllimport) ULONG WINAPI NtUserGetProcessDpiAwarenessContext(HANDLE);
#define WINDOW_DPI(h) ((UINT)NtUserCallHwnd(h,WINE_GET_DPI_FOR_WINDOW_SELECTOR))
#define WINDOW_CONTEXT(h) ((UINT_PTR)NtUserCallHwnd(h,WINE_GET_WINDOW_DPI_CONTEXT_SELECTOR))
#define PROCESS_CONTEXT(h) ((UINT_PTR)NtUserGetProcessDpiAwarenessContext(h))
#define THREAD(h,p) ((DWORD)NtUserCallHwndParam(h,(ULONG_PTR)(p),WINE_GET_WINDOW_THREAD_SELECTOR))
#define WINDOW(h,r) ((HWND)NtUserCallHwndParam(h,r,WINE_GET_WINDOW_RELATIVE_SELECTOR))
#define PARENT(h) ((HWND)NtUserCallHwnd(h,WINE_GET_PARENT_SELECTOR))
#define VISIBLE(h) ((BOOL)NtUserCallHwnd(h,WINE_IS_WINDOW_VISIBLE_SELECTOR))
#define ENABLED(h) ((BOOL)NtUserCallHwnd(h,WINE_IS_WINDOW_ENABLED_SELECTOR))
#else
#define WINDOW_DPI GetDpiForWindow
#define WINDOW_CONTEXT(h) ((UINT_PTR)GetWindowDpiAwarenessContext(h))
#define PROCESS_CONTEXT(h) ((UINT_PTR)GetDpiAwarenessContextForProcess(h))
#define THREAD GetWindowThreadProcessId
#define WINDOW GetWindow
#define PARENT GetParent
#define VISIBLE IsWindowVisible
#define ENABLED IsWindowEnabled
#endif

static unsigned hex(WCHAR **cmd)
{
    unsigned value=0;
    while (**cmd) {
        WCHAR ch=*(*cmd)++;
        if (ch==' ') return value;
        if (ch>='0' && ch<='9') ch-='0';
        else if (ch>='a' && ch<='f') ch-='a'-10;
        else ExitProcess(1);
        value=value*16+ch;
    }
    return value;
}
static HWND handle(WCHAR **cmd) { return (HWND)(UINT_PTR)hex(cmd); }
static void check_dpi(HWND hwnd)
{
    SetLastError(123);
    const UINT_PTR context=PROCESS_CONTEXT((HANDLE)(LONG_PTR)-1);
    /* The real guest initializes Wine's unaware, version-1, fixed 96-DPI
     * profile; this is the encoding stock Wine USER32 decodes before calling
     * Win32u geometry. The HWND keeps the context copied at creation. */
    if (context!=0x6010 || PROCESS_CONTEXT(NULL)!=context ||
        WINDOW_DPI(hwnd)!=96 || WINDOW_CONTEXT(hwnd)!=context || GetLastError()!=123)
        ExitProcess(17);
#ifndef TEST_WINE_WIN32U
    if ((UINT_PTR)GetThreadDpiAwarenessContext()!=context || GetDpiForSystem()!=96)
        ExitProcess(18);
#else
    RECT wr;
    struct { RECT *rect; UINT dpi; } params={&wr,(context>>8)&0x1ff};
    if (!NtUserCallHwndParam(hwnd,(ULONG_PTR)&params,WINE_GET_WINDOW_RECT_SELECTOR))
        ExitProcess(18);
#endif
    if (PROCESS_CONTEXT((HANDLE)1) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(19);
}
static void with_server_windows(WCHAR *cmd)
{
    HWND owner=handle(&cmd), popup=handle(&cmd), disabled=handle(&cmd), hidden=handle(&cmd);
    HWND child=handle(&cmd), sibling=handle(&cmd), hidden_child=handle(&cmd);
    HWND foreign=handle(&cmd), stale=handle(&cmd);
    DWORD own_pid=hex(&cmd), own_tid=hex(&cmd), foreign_pid=hex(&cmd), foreign_tid=hex(&cmd), pid;
    SetLastError(123);
    if (THREAD(owner,&pid)!=own_tid || pid!=own_pid || GetLastError()!=123) ExitProcess(2);
    if (THREAD(foreign,&pid)!=foreign_tid || pid!=foreign_pid || THREAD(foreign,NULL)!=foreign_tid) ExitProcess(3);
    pid=123;
    if (THREAD(stale,&pid) || pid!=123 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        THREAD(NULL,&pid) || pid!=123 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(4);
    if (THREAD(owner,(DWORD *)(UINT_PTR)0x123) || GetLastError()!=ERROR_NOACCESS) ExitProcess(5);
    if (PARENT(child)!=owner || PARENT(sibling)!=owner || PARENT(popup)!=owner ||
        PARENT(owner) || WINDOW(popup,GW_OWNER)!=owner || WINDOW(child,GW_OWNER)) ExitProcess(6);
    if (!VISIBLE(owner) || !VISIBLE(child) || !VISIBLE(disabled) ||
        VISIBLE(hidden) || VISIBLE(hidden_child) || VISIBLE(stale)) ExitProcess(7);
    if (ENABLED(disabled) || !ENABLED(popup) || !ENABLED(hidden) || ENABLED(stale)) ExitProcess(8);
    if (WINDOW(owner,GW_ENABLEDPOPUP)!=popup || WINDOW(child,GW_ENABLEDPOPUP) ||
        WINDOW(owner,GW_CHILD)!=sibling || WINDOW(child,GW_HWNDFIRST)!=sibling ||
        WINDOW(sibling,GW_HWNDLAST)!=child || WINDOW(sibling,GW_HWNDNEXT)!=child ||
        WINDOW(child,GW_HWNDPREV)!=sibling || WINDOW(sibling,GW_HWNDPREV) ||
        WINDOW(child,GW_HWNDNEXT) || WINDOW(hidden,GW_CHILD)!=hidden_child)
        ExitProcess(9);
    if (WINDOW(stale,GW_OWNER) || GetLastError()!=ERROR_INVALID_HANDLE ||
        WINDOW(owner,~0u) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(10);
    check_dpi(owner);
    check_dpi(foreign);
    /* Dialog children share their actual parent's DPI even if their browser
     * view has not registered a positioned raster yet. */
    if (WINDOW_DPI(child)!=96 || WINDOW_CONTEXT(child)!=WINDOW_CONTEXT(owner) ||
        WINDOW_DPI(stale) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        WINDOW_CONTEXT(NULL) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE)
        ExitProcess(20);
}
static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_NCCREATE) {
        DWORD pid=0;
        if (THREAD(hwnd,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId()) ExitProcess(11);
        return TRUE;
    }
    return 0;
}
void start(void)
{
    WCHAR *cmd=GetCommandLineW();
    if (*cmd=='!') {
#ifdef TEST_WINE_WIN32U
        NtUserCallHwndParam(NULL,0,~0u);
#endif
        ExitProcess(12);
    }
    if (*cmd=='?') {
#ifdef TEST_WINE_WIN32U
        register ULONG_PTR selector __asm__("r8")=WINE_GET_WINDOW_THREAD_SELECTOR;
        __asm__ volatile("syscall" : : "a" (WINE_NTUSER_CALL_HWND_PARAM_SERVICE),
                         "d" (0), "r" (selector) : "rcx", "r11", "memory");
#endif
        ExitProcess(12);
    }
#ifdef TEST_WINE_WIN32U
    if (*cmd=='%') ExitProcess(NtUserGetProcessDpiAwarenessContext((HANDLE)(LONG_PTR)-1)==0x6010 ? 42 : 24);
    if (*cmd=='&') {
        __asm__ volatile("syscall" : : "a" (WINE_GET_PROCESS_DPI_CONTEXT_SERVICE) : "rcx","r11","memory");
        ExitProcess(24);
    }
#endif
    if (*cmd=='#') {
        with_server_windows(cmd+1);
        ExitProcess(42);
    }

    const WCHAR name[]=L"WindowIdentityFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
    if (!RegisterClassW(&cls)) ExitProcess(13);
    HWND owner=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND popup=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,0,0,32,32,owner,NULL,NULL,NULL);
    HWND hidden=CreateWindowExW(0,name,name,WS_POPUP|WS_DISABLED,0,0,32,32,owner,NULL,NULL,NULL);
    if (!owner || !popup || !hidden || PARENT(owner) || PARENT(popup)!=owner ||
        WINDOW(hidden,GW_OWNER)!=owner || WINDOW(owner,GW_ENABLEDPOPUP)!=popup ||
        !VISIBLE(owner) || !VISIBLE(popup) || VISIBLE(hidden) || ENABLED(hidden)) ExitProcess(14);
    check_dpi(owner);
    if (!DestroyWindow(popup) || WINDOW(owner,GW_ENABLEDPOPUP)) ExitProcess(15);
    DWORD pid=456;
    if (THREAD(popup,&pid) || pid!=456 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(16);
    ExitProcess(42);
}
