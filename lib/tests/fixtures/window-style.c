#include <windows.h>
#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwndParam(HWND,ULONG_PTR,DWORD);
__declspec(dllimport) LONG WINAPI NtUserSetWindowLong(HWND,INT,LONG,BOOL);
__declspec(dllimport) LONG_PTR WINAPI NtUserSetWindowLongPtr(HWND,INT,LONG_PTR,BOOL);

static ULONG_PTR get(HWND h,INT i,DWORD selector)
{
    return NtUserCallHwndParam(h,(ULONG_PTR)(INT_PTR)i,selector);
}
#define GET_EX_A(h)    get(h,GWL_EXSTYLE,WINE_GET_WINDOW_LONG_A)
#define GET_EX_W(h)    get(h,GWL_EXSTYLE,WINE_GET_WINDOW_LONG_W)
#define GET_PTR_A(h)   get(h,GWL_EXSTYLE,WINE_GET_WINDOW_LONG_PTR_A)
#define GET_PTR_W(h)   get(h,GWL_EXSTYLE,WINE_GET_WINDOW_LONG_PTR_W)
#define GET_STYLE(h)  get(h,GWL_STYLE,WINE_GET_WINDOW_LONG_W)
#define SET_EX_A(h,v) NtUserSetWindowLong(h,GWL_EXSTYLE,v,TRUE)
#define SET_EX_W(h,v) NtUserSetWindowLong(h,GWL_EXSTYLE,v,FALSE)
#define SET_PTR_A(h,v) NtUserSetWindowLongPtr(h,GWL_EXSTYLE,v,TRUE)
#define SET_PTR_W(h,v) NtUserSetWindowLongPtr(h,GWL_EXSTYLE,v,FALSE)
#else
#define GET_EX_A(h)    GetWindowLongA(h,GWL_EXSTYLE)
#define GET_EX_W(h)    GetWindowLongW(h,GWL_EXSTYLE)
#define GET_PTR_A(h)   GetWindowLongPtrA(h,GWL_EXSTYLE)
#define GET_PTR_W(h)   GetWindowLongPtrW(h,GWL_EXSTYLE)
#define GET_STYLE(h)  GetWindowLongW(h,GWL_STYLE)
#define SET_EX_A(h,v) SetWindowLongA(h,GWL_EXSTYLE,v)
#define SET_EX_W(h,v) SetWindowLongW(h,GWL_EXSTYLE,v)
#define SET_PTR_A(h,v) SetWindowLongPtrA(h,GWL_EXSTYLE,v)
#define SET_PTR_W(h,v) SetWindowLongPtrW(h,GWL_EXSTYLE,v)
#endif

static unsigned changing,changed,mode;
static DWORD transition_old,transition_new;

#ifndef TEST_WINE_WIN32U
static HWND alpha_parent,alpha_child,alpha_grandchild;
static unsigned alpha_phase;

static LRESULT CALLBACK alpha_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_LBUTTONUP) {
        switch (alpha_phase++) {
        case 0:
            if (hwnd!=alpha_grandchild || !SetLayeredWindowAttributes(alpha_child,0,0,LWA_ALPHA))
                ExitProcess(21);
            break;
        case 1:
            if (hwnd!=alpha_parent || !SetLayeredWindowAttributes(alpha_child,0,255,LWA_ALPHA))
                ExitProcess(22);
            break;
        default:
            ExitProcess(hwnd==alpha_grandchild ? 42 : 23);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void test_layered_child(void)
{
    static const WCHAR name[]=L"LayeredChildFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=alpha_proc};
    if (!RegisterClassW(&cls)) ExitProcess(24);
    alpha_parent=CreateWindowExW(0,name,L"Layered parent",WS_POPUP|WS_VISIBLE,
                                  40,40,180,120,NULL,NULL,NULL,NULL);
    alpha_child=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOREDIRECTIONBITMAP,name,L"Layered child",
                                 WS_CHILD|WS_VISIBLE,20,20,70,55,alpha_parent,NULL,NULL,NULL);
    alpha_grandchild=CreateWindowExW(0,name,L"Layered grandchild",WS_CHILD|WS_VISIBLE,
                                      8,7,35,26,alpha_child,NULL,NULL,NULL);
    if (!alpha_parent || !alpha_child || !alpha_grandchild ||
        !SetLayeredWindowAttributes(alpha_child,0,128,LWA_ALPHA)) ExitProcess(25);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(26);
}
#endif

/* WM_STYLECHANGING may edit the proposed style, and no UI state changes
 * until the callback returns. WM_STYLECHANGED sees the real committed value. */
static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) return TRUE;
    if (msg==WM_STYLECHANGING) {
        STYLESTRUCT *style=(void *)lp;
        if ((INT_PTR)wp!=GWL_EXSTYLE || (DWORD)GET_EX_W(hwnd)!=style->styleOld) ExitProcess(10);
        ++changing;
        if (mode==1) style->styleNew|=WS_EX_ACCEPTFILES;
        if (mode==2 && !DestroyWindow(hwnd)) ExitProcess(11);
    } else if (msg==WM_STYLECHANGED) {
        const STYLESTRUCT *style=(void *)lp;
        if ((INT_PTR)wp!=GWL_EXSTYLE || (DWORD)GET_PTR_A(hwnd)!=style->styleNew) ExitProcess(12);
        ++changed;
        transition_old=style->styleOld;
        transition_new=style->styleNew;
    }
    return 0;
}
void start(void)
{
#ifndef TEST_WINE_WIN32U
    if (*GetCommandLineW()==L'L') test_layered_child();
#endif
#ifdef TEST_WINE_WIN32U
    if (*GetCommandLineW()=='!') {
        NtUserCallHwndParam(NULL,GWL_EXSTYLE,~0u);
        ExitProcess(1);
    }
    if (*GetCommandLineW()=='?') {
        /* Direct Win32k service numbers are not callable outside verified Wine. */
        __asm__ volatile("syscall" : : "a" (WINE_NTUSER_SET_WINDOW_LONG_SERVICE),
                         "d" (GWL_EXSTYLE) : "rcx", "r11", "memory");
        ExitProcess(1);
    }
#endif
    static const WCHAR name[]=L"StyleFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND hwnd=CreateWindowExW(WS_EX_TOPMOST,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND other=CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!IsWindow(hwnd) || !IsWindow(other) || IsWindow(NULL) ||
        ((DWORD)GET_STYLE(hwnd)&WS_POPUP)!=WS_POPUP || GET_EX_A(hwnd)!=WS_EX_TOPMOST ||
        GET_PTR_W(hwnd)!=WS_EX_TOPMOST) ExitProcess(3);
    SetLastError(123);
    if (GET_EX_A(other) || GetLastError()!=123) ExitProcess(4);
    mode=1;
    if (SET_EX_A(hwnd,0)!=WS_EX_TOPMOST || GET_EX_A(hwnd)!=(WS_EX_TOPMOST|WS_EX_ACCEPTFILES) ||
        transition_old!=WS_EX_TOPMOST || transition_new!=(WS_EX_TOPMOST|WS_EX_ACCEPTFILES) ||
        changing!=1 || changed!=1 || GET_EX_A(other)) ExitProcess(5);
    mode=0;
    if (SET_PTR_W(hwnd,0)!=(WS_EX_TOPMOST|WS_EX_ACCEPTFILES) || GET_PTR_W(hwnd)!=WS_EX_TOPMOST ||
        transition_old!=(WS_EX_TOPMOST|WS_EX_ACCEPTFILES) || transition_new!=WS_EX_TOPMOST ||
        changing!=2 || changed!=2) ExitProcess(6);
    SetLastError(123);
    if (SET_PTR_A(other,WS_EX_ACCEPTFILES|WS_EX_TOPMOST) || GetLastError()!=123 ||
        GET_PTR_A(other)!=WS_EX_ACCEPTFILES ||
        SET_EX_W(other,0)!=WS_EX_ACCEPTFILES || GET_EX_W(other)) ExitProcess(7);
    mode=2;
    SetLastError(123);
    if (SET_EX_W(other,WS_EX_ACCEPTFILES) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        changing!=5 || changed!=4) ExitProcess(8);
    SetLastError(123);
    if (GET_EX_W(other) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(9);
#ifndef TEST_WINE_WIN32U
    SetLastError(123);
    if (SetWindowLongW(hwnd,-99,1) || GetLastError()!=ERROR_INVALID_INDEX) ExitProcess(13);
    const LONG_PTR opaque=(LONG_PTR)0xfedcba9876543210ull;
    SetLastError(0);
    if (SetWindowLongPtrW(hwnd,GWLP_USERDATA,opaque) || GetLastError() ||
        GetWindowLongPtrW(hwnd,GWLP_USERDATA)!=opaque || SetWindowLongPtrW(hwnd,GWLP_USERDATA,0)!=opaque ||
        GetWindowLongPtrW(hwnd,GWLP_USERDATA)) ExitProcess(14);
#endif
    ExitProcess(42);
}
