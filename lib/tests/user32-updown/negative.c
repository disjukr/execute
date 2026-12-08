#include <windows.h>
#include <commctrl.h>
#include <stdint.h>
__declspec(dllimport) int _cputs(const char *);
#define CHECK(test,code) do { if (!(test)) return code; } while (0)
#define ID UINT64_C(0x13572468abcdef01)
#define HORIZONTAL (WS_CHILD|WS_VISIBLE|UDS_HORZ)
static HWND root,child,other;
static UINT count;
static const WCHAR root_name[]=L"UpDown egress scope parent";
static LRESULT CALLBACK own(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_NOTIFY && hwnd==root) {
        NMUPDOWN *event=(void *)l;
        if (!event || event->hdr.hwndFrom!=child || event->hdr.idFrom!=ID ||
            event->hdr.code!=UDN_DELTAPOS || w!=ID) return 0;
        event->iDelta=-7;
        ++count;
        return -(LRESULT)UINT64_C(0x1234567887654321);
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
static DWORD WINAPI sibling(void *ignored)
{
    SetLastError(123);
    return !SendMessageW(child,UDM_GETRANGE,0,0) && GetLastError()==ERROR_NOT_SUPPORTED ? 42 : 71;
}
DWORD WINAPI start(void)
{
    const WCHAR *cmd=GetCommandLineW();
    const BOOL spoof=cmd && *cmd=='s';
    const BOOL untrusted=cmd && *cmd=='u';
    const WNDCLASSW parent_cls={.lpfnWndProc=own,.lpszClassName=root_name};
    CHECK(RegisterClassW(&parent_cls),31);
    root=CreateWindowExW(0,root_name,L"scope root",WS_POPUP|WS_VISIBLE,20,25,44,32,0,0,0,0);
    CHECK(root,32);
    if (spoof) {
        /* The exact correct fixture DLL is part of the eager import graph,
         * but this procedure is in the app EXE, not the attested module. */
        const WNDCLASSW spoof_cls={.lpfnWndProc=own,.lpszClassName=UPDOWN_CLASSW};
        CHECK(RegisterClassW(&spoof_cls),33);
    } else {
        const INITCOMMONCONTROLSEX icc={sizeof(icc),ICC_UPDOWN_CLASS};
        CHECK(InitCommonControlsEx(&icc),34);
    }
    child=CreateWindowExW(0,UPDOWN_CLASSW,L"typed child",HORIZONTAL,2,1,16,9,root,
                          (HMENU)(UINT_PTR)ID,0,0);
    if (spoof || untrusted) {
        CHECK(!child && GetLastError()==ERROR_INVALID_PARAMETER,35);
        _cputs("rejected-unauthenticated-class");
        return 42;
    }
    CHECK(child && GetWindowLongPtrW(child,GWLP_ID)==(LONG_PTR)ID,36);
    other=CreateWindowExW(0,root_name,L"ordinary child",WS_CHILD|WS_VISIBLE,2,14,16,9,root,0,0,0);
    CHECK(other && !SendMessageW(other,UDM_GETRANGE,0,0) && !SendMessageW(root,WM_USER+111,0,0) &&
          !SendMessageW(child,UDM_GETPOS,0,8) && !count,37);
    HANDLE peer=CreateThread(NULL,0,sibling,NULL,0,NULL);
    DWORD peer_code=0;
    CHECK(peer && WaitForSingleObject(peer,INFINITE)==WAIT_OBJECT_0 &&
          GetExitCodeThread(peer,&peer_code) && CloseHandle(peer) && peer_code==42,38);
    NMUPDOWN event={{child,ID,UDN_DELTAPOS},-2,1};
    CHECK(!SendMessageW(other,WM_NOTIFY,ID,(LPARAM)&event) &&
          !SendMessageW(root,WM_NOTIFY,ID+1,(LPARAM)&event) &&
          !SendMessageW(root,WM_NOTIFY,ID,0) &&
          !SendMessageW(root,WM_HSCROLL,SB_LINERIGHT,(LPARAM)child) &&
          !count && event.iDelta==1,39);
    CHECK(SendMessageW(root,WM_NOTIFY,ID,(LPARAM)&event)==-(LRESULT)UINT64_C(0x1234567887654321) &&
          count==1 && event.iDelta==-7,40);
    CHECK(DestroyWindow(child) && !IsWindow(child) &&
          !SendMessageW(root,WM_NOTIFY,ID,(LPARAM)&event) &&
          !SendMessageW(child,UDM_GETPOS,0,0) && count==1 && DestroyWindow(root),41);
    _cputs("checked-typed-message-scope");
    return 42;
}
