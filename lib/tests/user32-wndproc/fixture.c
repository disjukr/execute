#include <windows.h>
#include <stdint.h>

#define CHECK(test,code) do { if (!(test)) return code; } while (0)
#define PMSG (WM_APP+51)
#define WP UINT64_C(0xfedcba9876543210)
#define LP UINT64_C(0x789abcde12345678)
#define ANSWER UINT64_C(0x456789abcdef0123)
#define COOKIE 0x2468u
static WNDPROC original,previous;
static LONG destroy_restored,notification_order;
static DWORD data_not_code;

static LRESULT CALLBACK base_proc(HWND h,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==PMSG && w==WP && l==LP) {
        notification_order=notification_order*10+1;
        return ANSWER;
    }
    return DefWindowProcW(h,msg,w,l);
}
static LRESULT CALLBACK ansi_proc(HWND h,UINT msg,WPARAM w,LPARAM l)
{
    return DefWindowProcA(h,msg,w,l);
}
static LRESULT CALLBACK first_proc(HWND h,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==PMSG) notification_order=notification_order*10+2;
    if (msg==WM_NCDESTROY) {
        SetLastError(COOKIE);
        destroy_restored=
            GetWindowLongPtrW(h,GWLP_WNDPROC)==(LONG_PTR)first_proc &&
            SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)original)==(LONG_PTR)first_proc &&
            GetLastError()==COOKIE && GetWindowLongPtrW(h,GWLP_WNDPROC)==(LONG_PTR)original;
    }
    return CallWindowProcW(original,h,msg,w,l);
}
static LRESULT CALLBACK second_proc(HWND h,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==PMSG) notification_order=notification_order*10+3;
    return CallWindowProcW(previous,h,msg,w,l);
}
static DWORD WINAPI sibling(void *user)
{
    HWND h=user;
    SetLastError(COOKIE);
    CHECK(!GetWindowLongPtrW(h,GWLP_WNDPROC) && GetLastError()==ERROR_NOT_SUPPORTED,81);
    SetLastError(COOKIE);
    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)second_proc) &&
          GetLastError()==ERROR_NOT_SUPPORTED,82);
    return 42;
}
DWORD WINAPI start(void)
{
    const WCHAR wname[]=L"Owned WndProc fixture";
    const char aname[]="Owned ANSI WndProc fixture";
    const WNDCLASSW wc={.lpfnWndProc=base_proc,.lpszClassName=wname};
    const WNDCLASSA ac={.lpfnWndProc=ansi_proc,.lpszClassName=aname};
    CHECK((UINT_PTR)base_proc>UINT32_MAX && (UINT_PTR)first_proc>UINT32_MAX &&
          (UINT_PTR)second_proc>UINT32_MAX,31);
    CHECK(RegisterClassW(&wc) && RegisterClassA(&ac),32);
    HWND h=CreateWindowExW(0,wname,wname,WS_OVERLAPPEDWINDOW|WS_VISIBLE,2,3,223,186,0,0,0,0);
    HWND peer=CreateWindowExW(0,wname,wname,WS_OVERLAPPEDWINDOW|WS_VISIBLE,45,82,227,176,0,0,0,0);
    HWND a=CreateWindowExA(0,aname,aname,WS_OVERLAPPEDWINDOW|WS_VISIBLE,80,105,238,166,0,0,0,0);
    CHECK(h && peer && a && IsWindowUnicode(h) && !IsWindowUnicode(a),33);
    SetLastError(COOKIE);
    original=(WNDPROC)GetWindowLongPtrW(h,GWLP_WNDPROC);
    CHECK(original==base_proc && GetLastError()==COOKIE,34);
    CHECK(SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)first_proc)==(LONG_PTR)original &&
          GetLastError()==COOKIE && (WNDPROC)GetWindowLongPtrW(peer,GWLP_WNDPROC)==original,35);
    HANDLE thread=CreateThread(NULL,0,sibling,h,0,NULL);
    DWORD code=0;
    CHECK(thread && WaitForSingleObject(thread,INFINITE)==WAIT_OBJECT_0 &&
          GetExitCodeThread(thread,&code) && CloseHandle(thread) && code==42,36);
    CHECK((WNDPROC)GetWindowLongPtrW(h,GWLP_WNDPROC)==first_proc,37);
    previous=(WNDPROC)SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)second_proc);
    CHECK(previous==first_proc && (WNDPROC)GetWindowLongPtrW(h,GWLP_WNDPROC)==second_proc,38);
    const MSG m={.hwnd=h,.message=PMSG,.wParam=WP,.lParam=LP};
    CHECK((UINT64)DispatchMessageW(&m)==ANSWER && notification_order==321,39);
    CHECK(SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)first_proc)==(LONG_PTR)second_proc,40);

    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)&data_not_code) &&
          GetLastError()==ERROR_INVALID_PARAMETER,43);
    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)UINT64_C(0x40000000)) &&
          GetLastError()==ERROR_INVALID_PARAMETER,44);
    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)UINT64_C(0xffff800000001000)) &&
          GetLastError()==ERROR_INVALID_PARAMETER,45);
    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,0) &&
          GetLastError()==ERROR_INVALID_PARAMETER,46);
    CHECK(!SetWindowLongPtrW(a,GWLP_WNDPROC,(LONG_PTR)first_proc) &&
          GetLastError()==ERROR_NOT_SUPPORTED &&
          !GetWindowLongPtrW(a,GWLP_WNDPROC) && GetLastError()==ERROR_NOT_SUPPORTED,47);
    CHECK(!GetWindowLongPtrA(h,GWLP_WNDPROC) && GetLastError()==ERROR_INVALID_INDEX &&
          !SetWindowLongW(h,GWLP_WNDPROC,(LONG)(UINT_PTR)second_proc) &&
          GetLastError()==ERROR_INVALID_INDEX,48);
    const HWND alias=(HWND)(UINT_PTR)LOWORD((UINT_PTR)h);
    CHECK(!SetWindowLongPtrW(alias,GWLP_WNDPROC,(LONG_PTR)second_proc) &&
          GetLastError()==ERROR_INVALID_WINDOW_HANDLE &&
          (WNDPROC)GetWindowLongPtrW(h,GWLP_WNDPROC)==first_proc,49);
    CHECK(DestroyWindow(h) && destroy_restored,50);
    const HWND replacement=CreateWindowExW(0,wname,wname,WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                                           45,82,227,176,0,0,0,0);
    CHECK(replacement && replacement!=h && LOWORD(replacement)==LOWORD(h),51);
    CHECK(!SetWindowLongPtrW(h,GWLP_WNDPROC,(LONG_PTR)second_proc) &&
          GetLastError()==ERROR_INVALID_WINDOW_HANDLE &&
          !GetWindowLongPtrW(h,GWLP_WNDPROC) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE &&
          (WNDPROC)GetWindowLongPtrW(replacement,GWLP_WNDPROC)==original,52);
    CHECK(DestroyWindow(replacement) && DestroyWindow(peer) && DestroyWindow(a),53);
    return 42;
}
