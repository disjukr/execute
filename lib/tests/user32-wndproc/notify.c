#include <windows.h>
#include <commctrl.h>
#include <winternl.h>
#include <stdint.h>

__declspec(dllimport) LONG WINAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) LONG WINAPI NtFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);

#define CHECK(test,code) do { if (!(test)) return code; } while (0)
#define KEY UINT64_C(0xfedcba9876543210)
#define REPLY (-(LRESULT)UINT64_C(0x456789abcdef0123))
#define OUTER_COOKIE UINT64_C(0xabcdeffee4192345)
#define INNER_COOKIE UINT64_C(0x99aaaabbbb123456)
enum { OUTER=441, INNER, EMPTY, RETIRE };
struct note { NMHDR header; UINT64 payload; };
static WNDPROC original;
static struct note *outer_addr;
static HWND target,victim,source;
static DWORD calls,destroyed;

static LRESULT CALLBACK wnd(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_NCDESTROY && hwnd==victim) ++destroyed;
    return DefWindowProcW(hwnd,msg,w,l);
}
static LRESULT CALLBACK ansi_wnd(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    return DefWindowProcA(hwnd,msg,w,l);
}
static LRESULT CALLBACK subclass(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg!=WM_NOTIFY) return CallWindowProcW(original,hwnd,msg,w,l);
    struct note *n=(void *)l;
    CHECK(n && (UINT_PTR)n>UINT32_MAX && w==KEY && n->header.idFrom==KEY &&
          n->header.hwndFrom==source,-4);
    ++calls;
    switch (n->header.code) {
    case OUTER: {
        CHECK(hwnd==target && calls==1 && n==outer_addr && n->payload==OUTER_COOKIE,-5);
        struct note nested={{source,KEY,INNER},INNER_COOKIE};
        CHECK(SendMessageW(hwnd,WM_NOTIFY,KEY,(LPARAM)&nested)==-151 &&
              nested.payload==OUTER_COOKIE && GetLastError()==2026 && calls==2,-6);
        n->payload=nested.payload^INNER_COOKIE;
        return REPLY;
    }
    case INNER:
        CHECK(calls==2 && hwnd==target && n!=outer_addr && n->payload==INNER_COOKIE,-7);
        n->payload=OUTER_COOKIE;
        SetLastError(2026);
        return -151;
    case EMPTY:
        CHECK(calls==3 && hwnd==target,-8);
        n->payload=777;
        return 0; /* A valid synchronous return, not an unsupported message. */
    case RETIRE:
        CHECK(calls==4 && hwnd==target,-9);
        n->header.code=INNER;
        /* Use a live target's subclass to synchronously retire itself in an
         * inner callback. The suspended outer callback must still return. */
        CHECK(SendMessageW(victim,WM_NOTIFY,KEY,(LPARAM)n)==-161 &&
              destroyed==1 && !IsWindow(victim) && calls==4,-10);
        return REPLY-5;
    }
    return -11;
}
static LRESULT CALLBACK retiring(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg!=WM_NOTIFY) return CallWindowProcW(original,hwnd,msg,w,l);
    struct note *n=(void *)l;
    CHECK(hwnd==victim && n && n==outer_addr && n->header.code==INNER && w==KEY,-12);
    CHECK(DestroyWindow(hwnd),-13);
    return -161;
}
static DWORD WINAPI non_owner(void *raw)
{
    struct note probe={{source,KEY,OUTER},OUTER_COOKIE};
    CHECK(raw==target && !SendMessageW(raw,WM_NOTIFY,KEY,(LPARAM)&probe) &&
          GetLastError()==ERROR_NOT_SUPPORTED && probe.payload==OUTER_COOKIE,64);
    return 42;
}
DWORD WINAPI start(void)
{
    const WCHAR wname[]=L"NotifyFixtureWide";
    const char aname[]="NotifyFixtureAnsi";
    const WNDCLASSW wc={.lpfnWndProc=wnd,.lpszClassName=wname};
    const WNDCLASSA ac={.lpfnWndProc=ansi_wnd,.lpszClassName=aname};
    CHECK(RegisterClassW(&wc) && RegisterClassA(&ac),31);
    target=CreateWindowExW(0,wname,wname,WS_POPUP|WS_VISIBLE,2,3,99,84,0,0,0,0);
    victim=CreateWindowExW(0,wname,wname,WS_POPUP|WS_VISIBLE,45,82,101,87,0,0,0,0);
    source=CreateWindowExW(0,wname,wname,WS_POPUP|WS_VISIBLE,72,94,103,86,0,0,0,0);
    HWND ansi=CreateWindowExA(0,aname,aname,WS_POPUP|WS_VISIBLE,80,105,105,82,0,0,0,0);
    CHECK(target && victim && source && ansi && !IsWindowUnicode(ansi),32);
    original=(WNDPROC)SetWindowLongPtrW(target,GWLP_WNDPROC,(LONG_PTR)subclass);
    CHECK(original==wnd && SetWindowLongPtrW(victim,GWLP_WNDPROC,(LONG_PTR)retiring)==(LONG_PTR)wnd,33);
    struct note probe={{source,KEY,OUTER},OUTER_COOKIE};
    outer_addr=&probe;
    CHECK(!SendMessageW(target,WM_SETTEXT,KEY,(LPARAM)&probe) && GetLastError()==ERROR_NOT_SUPPORTED &&
          !SendMessageW(HWND_BROADCAST,WM_NOTIFY,KEY,(LPARAM)&probe) && GetLastError()==ERROR_NOT_SUPPORTED &&
          !SendMessageW(ansi,WM_NOTIFY,KEY,(LPARAM)&probe) && GetLastError()==ERROR_NOT_SUPPORTED &&
          !SendMessageW(NULL,WM_NOTIFY,KEY,(LPARAM)&probe) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE &&
          !calls && probe.payload==OUTER_COOKIE,34);
    HANDLE sibling=CreateThread(NULL,0,non_owner,target,0,NULL);
    DWORD result=0;
    CHECK(sibling && WaitForSingleObject(sibling,INFINITE)==WAIT_OBJECT_0 &&
          GetExitCodeThread(sibling,&result) && result==42 && CloseHandle(sibling) && !calls,35);
    CHECK(SendMessageW(target,WM_NOTIFY,KEY,(LPARAM)&probe)==REPLY && GetLastError()==2026 &&
          calls==2 && probe.payload==(OUTER_COOKIE^INNER_COOKIE),36);
    probe.header.code=EMPTY;
    SetLastError(4027);
    CHECK(!SendMessageW(target,WM_NOTIFY,KEY,(LPARAM)&probe) && calls==3 &&
          probe.payload==777 && GetLastError()==4027,37);
    probe.header.code=RETIRE;
    CHECK(SendMessageW(target,WM_NOTIFY,KEY,(LPARAM)&probe)==REPLY-5 && calls==4 &&
          destroyed==1 && !SendMessageW(victim,WM_NOTIFY,KEY,(LPARAM)&probe) &&
          GetLastError()==ERROR_INVALID_WINDOW_HANDLE,38);
    /* A procedure can become inaccessible after registration. A later
     * synchronous send must not dispatch a revoked executable guest address. */
    void *page=NULL;
    SIZE_T length=4096;
    HANDLE self=(HANDLE)(LONG_PTR)-1;
    CHECK(!NtAllocateVirtualMemory(self,&page,0,&length,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READ) &&
          page && SetWindowLongPtrW(target,GWLP_WNDPROC,(LONG_PTR)page)==(LONG_PTR)subclass,39);
    ULONG prior;
    CHECK(!NtProtectVirtualMemory(self,&page,&length,PAGE_READONLY,&prior) &&
          prior==PAGE_EXECUTE_READ && !SendMessageW(target,WM_NOTIFY,KEY,(LPARAM)&probe) &&
          GetLastError()==ERROR_NOACCESS && calls==4,40);
    CHECK(SetWindowLongPtrW(target,GWLP_WNDPROC,(LONG_PTR)original)==(LONG_PTR)page,41);
    length=0;
    CHECK(!NtFreeVirtualMemory(self,&page,&length,MEM_RELEASE) &&
          DestroyWindow(target) && DestroyWindow(source) && DestroyWindow(ansi),43);
    return 42;
}
