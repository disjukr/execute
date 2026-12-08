#include <windows.h>
#include <stdint.h>

__declspec(dllimport) HWND WINAPI ExecuteCreateOwnedDialogFixture(HWND,LPCWSTR,INT,INT,INT,INT,DLGPROC,LPARAM);
__declspec(dllimport) int __cdecl _cputs(const char *);
__declspec(dllimport) BOOL WINAPI IsWindowInDestroy(HWND);
typedef BOOL (WINAPI *enter_fixture_modal)(HWND);
typedef LRESULT (WINAPI *send_notify_fn)(HWND,UINT,WPARAM,LPARAM);
static send_notify_fn send_notify;

#define CHECK(c,n) do { if (!(c)) ExitProcess(n); } while (0)
#define COOKIE_A ((LONG_PTR)UINT64_C(0x5566778899AABBCC))
#define COOKIE_B ((LONG_PTR)UINT64_C(0x12FEDCBA98765432))
#define COOKIE_ABORT ((LONG_PTR)UINT64_C(0x77ABCDEF0FEDCBA1))
#define RESULT_HIGH ((LONG_PTR)UINT64_C(0xA0B1C2D3E4F56789))
#define RESULT_NEST ((LONG_PTR)UINT64_C(0xABCDEF0112345678))
#define NEW_LOW ((LONG)(DWORD)0xDEADBEEF)
#define RESULT_LOW ((LONG_PTR)UINT64_C(0xA0B1C2D3DEADBEEF))

enum { NOTICE_VALUE=0x701, NOTICE_FALSE, NOTICE_ZERO, NOTICE_OUTER, NOTICE_INNER, NOTICE_DESTROY };
static HWND root, first, second, sender, aborted;
static unsigned init_count, destroy_count, nc_count, key_count;
static LRESULT notify(HWND hwnd,UINT code);
static INT_PTR CALLBACK page(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp);

static INT_PTR CALLBACK page(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_INITDIALOG) {
        CHECK(!wp && (lp==COOKIE_A || lp==COOKIE_B || lp==COOKIE_ABORT) &&
          IsWindow(hwnd) && !IsWindowVisible(hwnd) && GetParent(hwnd)==root &&
          (DLGPROC)GetWindowLongPtrW(hwnd,DWLP_DLGPROC)==page &&
          GetWindowLongPtrW(hwnd,DWLP_MSGRESULT)==0,20);
        init_count++;
        CHECK(!SetWindowLongPtrW(hwnd,DWLP_USER,lp) && GetWindowLongPtrW(hwnd,DWLP_USER)==lp,21);
        if (lp==COOKIE_ABORT) {
            aborted=hwnd;
            CHECK(DestroyWindow(hwnd) && !IsWindow(hwnd),22);
        }
        return TRUE;
    }
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        CHECK(dc,23);
        const LONG_PTR cookie=GetWindowLongPtrW(hwnd,DWLP_USER);
        const COLORREF color=cookie==COOKIE_B ? RGB(19,99,210) : key_count ? RGB(63,201,101) : RGB(195,55,69);
        HBRUSH brush=CreateSolidBrush(color);
        CHECK(brush && FillRect(dc,&paint.rcPaint,brush) && DeleteObject(brush) && EndPaint(hwnd,&paint),24);
        return TRUE;
    }
    if (msg==WM_NOTIFY) {
        const NMHDR *header=(const NMHDR *)lp;
        CHECK(header && header->hwndFrom==sender && IsWindow(sender) && header->idFrom==0x482 &&
          wp==0x482 && GetWindowLongPtrW(hwnd,DWLP_MSGRESULT)==0,25);
        switch (header->code) {
        case NOTICE_VALUE:
            SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,RESULT_HIGH);
            return TRUE;
        case NOTICE_FALSE:
            SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,RESULT_NEST);
            return FALSE;
        case NOTICE_ZERO:
            return TRUE;
        case NOTICE_OUTER:
            SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,0x100);
            CHECK(notify(hwnd,NOTICE_INNER)==RESULT_NEST &&
              GetWindowLongPtrW(hwnd,DWLP_MSGRESULT)==RESULT_NEST,26);
            CHECK(SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,RESULT_HIGH)==RESULT_NEST,27);
            return TRUE;
        case NOTICE_INNER:
            SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,RESULT_NEST);
            return TRUE;
        case NOTICE_DESTROY:
            CHECK(hwnd==second && DestroyWindow(hwnd) && !IsWindow(hwnd),28);
            return TRUE;
        }
        ExitProcess(29);
    }
    if (msg==WM_KEYDOWN && wp==VK_F6) {
        CHECK(hwnd==first && GetFocus()==first && GetActiveWindow()==root &&
          IsWindowEnabled(root) && !key_count && notify(hwnd,NOTICE_VALUE)==RESULT_HIGH,30);
        key_count++;
        CHECK(InvalidateRect(hwnd,NULL,FALSE),31);
        _cputs("physical-key-dialog\n");
        return TRUE;
    }
    if (msg==WM_KEYDOWN && wp==VK_F7) {
        CHECK(hwnd==first && key_count==1 && GetFocus()==first,32);
        /* Modeless did not disable the owner; independently opt into the
         * real pre-existing owner modal primitive and verify its edge. */
        enter_fixture_modal enter=(enter_fixture_modal)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                       "ExecuteEnterOwnerModalFixture");
        HWND popup=CreateWindowExW(0,L"ModelessParent",L"Adjacent modal",WS_POPUP,
                                  280,70,50,35,root,NULL,NULL,NULL);
        CHECK(popup && enter && enter(popup) && !IsWindowEnabled(root) &&
              GetFocus()==popup && IsWindow(first),33);
        CHECK(!ExecuteCreateOwnedDialogFixture(root,L"Disabled parent",0,0,15,15,page,COOKIE_A) &&
              GetLastError()==ERROR_ACCESS_DENIED && DestroyWindow(popup) &&
              IsWindowEnabled(root) && GetFocus()==first,34);
        CHECK(!notify(second,NOTICE_DESTROY) && !IsWindow(second),35);
        SetLastError(0);
        CHECK(!GetWindowLongPtrW(second,DWLP_USER) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE,36);
        CHECK(DestroyWindow(root) && !IsWindow(first) && !IsWindow(sender) &&
              destroy_count==3 && nc_count==3,37);
        _cputs("modeless-cleanup\n");
        ExitProcess(42);
    }
    if (msg==WM_DESTROY || msg==WM_NCDESTROY) {
        CHECK(IsWindow(hwnd) && IsWindowInDestroy(hwnd) && !GetWindowLongPtrW(hwnd,DWLP_MSGRESULT),38);
        const LONG_PTR cookie=GetWindowLongPtrW(hwnd,DWLP_USER);
        CHECK(cookie==COOKIE_A || cookie==COOKIE_B || cookie==COOKIE_ABORT,39);
        if (msg==WM_DESTROY) destroy_count++;
        else nc_count++;
        return TRUE;
    }
    return FALSE;
}

static LRESULT notify(HWND hwnd,UINT code)
{
    const NMHDR header={.hwndFrom=sender,.idFrom=0x482,.code=code};
    return send_notify(hwnd,WM_NOTIFY,header.idFrom,(LPARAM)&header);
}

static LRESULT CALLBACK parent_window(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        if (dc) {
            HBRUSH brush=CreateSolidBrush(RGB(43,59,85));
            FillRect(dc,&paint.rcPaint,brush);
            DeleteObject(brush);
            EndPaint(hwnd,&paint);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static DWORD WINAPI wrong_thread(LPVOID param)
{
    SetLastError(0);
    /* The opt-in mailbox is intentionally never installed on a sibling
     * worker; its normal API fails without reading/writing the HWND. */
    CHECK(!GetWindowLongPtrW(param,DWLP_USER) && GetLastError()==ERROR_CALL_NOT_IMPLEMENTED,40);
    CHECK(!SetWindowLongPtrW(param,DWLP_MSGRESULT,0x1177) && GetLastError()==ERROR_CALL_NOT_IMPLEMENTED,41);
    CHECK(!ExecuteCreateOwnedDialogFixture(root,L"Foreign thread",0,0,20,20,page,COOKIE_A) &&
          GetLastError()==ERROR_ACCESS_DENIED,43);
    return 42;
}

void start(void)
{
    const BOOL negative=GetCommandLineW()[0]==L'n';
    const WNDCLASSW wc={.lpfnWndProc=parent_window,.lpszClassName=L"ModelessParent"};
    CHECK(RegisterClassW(&wc),1);
    root=CreateWindowExW(0,wc.lpszClassName,L"Modeless owner",WS_VISIBLE,20,30,230,120,NULL,NULL,NULL,NULL);
    CHECK(root,2);
    first=ExecuteCreateOwnedDialogFixture(root,L"Dialog A",10,12,80,40,page,COOKIE_A);
    if (negative) {
        const DWORD error=GetLastError();
        CHECK(!first && !init_count && !GetWindow(root,GW_CHILD) &&
          (error==ERROR_NOT_SUPPORTED || error==ERROR_CALL_NOT_IMPLEMENTED),3);
        _cputs("modeless-scope-disabled\n");
        ExitProcess(40);
    }
    send_notify=(send_notify_fn)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SendMessageW");
    CHECK(first && send_notify && GetFocus()==root && IsWindowEnabled(root) && IsWindowVisible(first),4);
    const HMODULE provider=GetModuleHandleW(L"user32.dll");
    CHECK(provider && !GetProcAddress(provider,"RegisterClassExW") && !GetProcAddress(provider,"CreateDialogIndirectParamW") &&
      !GetProcAddress(provider,"DefDlgProcW"),44);
    SetLastError(0);
    CHECK(!send_notify(first,WM_APP,0,0) && GetLastError()==ERROR_NOT_SUPPORTED,45);
    second=ExecuteCreateOwnedDialogFixture(root,L"Dialog B",105,22,90,38,page,COOKIE_B);
    CHECK(second && init_count==2 && GetWindowLongPtrW(first,DWLP_USER)==COOKIE_A &&
          GetWindowLongPtrW(second,DWLP_USER)==COOKIE_B,5);
    sender=CreateWindowExW(0,wc.lpszClassName,L"Notify source",WS_VISIBLE|WS_CHILD,10,62,25,15,
                            root,(HMENU)0x482,NULL,NULL);
    CHECK(sender && GetDlgItem(root,0x482)==sender,6);
    SetLastError(0);
    CHECK(!GetWindowLongPtrW(sender,DWLP_USER) && GetLastError()==ERROR_INVALID_INDEX,7);
    CHECK(!SetWindowLongW(sender,DWLP_MSGRESULT,5) && GetLastError()==ERROR_INVALID_INDEX,8);
    CHECK(!SetWindowLongPtrW(first,2,0xBAD) && GetLastError()==ERROR_INVALID_INDEX,9);
    CHECK(!SetWindowLongPtrW(first,DWLP_DLGPROC,(LONG_PTR)page) &&
      GetLastError()==ERROR_NOT_SUPPORTED && (DLGPROC)GetWindowLongPtrW(first,DWLP_DLGPROC)==page,10);
    SetLastError(0x357);
    CHECK(notify(first,NOTICE_VALUE)==RESULT_HIGH && GetLastError()==0x357,11);
    CHECK(GetWindowLongPtrW(second,DWLP_MSGRESULT)==0 &&
      GetWindowLongW(first,DWLP_MSGRESULT)==(LONG)RESULT_HIGH,12);
    CHECK(SetWindowLongW(first,DWLP_MSGRESULT,NEW_LOW)==(LONG)RESULT_HIGH &&
      GetWindowLongPtrW(first,DWLP_MSGRESULT)==RESULT_LOW,13);
    CHECK(notify(first,NOTICE_FALSE)==0 && GetWindowLongPtrW(first,DWLP_MSGRESULT)==RESULT_NEST &&
      notify(first,NOTICE_ZERO)==0 && GetWindowLongPtrW(first,DWLP_MSGRESULT)==0,14);
    CHECK(notify(first,NOTICE_OUTER)==RESULT_HIGH && GetWindowLongPtrW(second,DWLP_MSGRESULT)==0,15);
    CHECK(!ExecuteCreateOwnedDialogFixture(root,L"Bad proc",77,65,10,10,(DLGPROC)(UINT_PTR)1,COOKIE_A) &&
      GetLastError()==ERROR_NOACCESS && init_count==2,16);
    CHECK(!ExecuteCreateOwnedDialogFixture(root,L"Abort init",79,70,10,10,page,COOKIE_ABORT) &&
      GetLastError()==ERROR_INVALID_WINDOW_HANDLE && init_count==3 && destroy_count==1 && nc_count==1 &&
      aborted && !IsWindow(aborted),17);
    HANDLE h=CreateThread(NULL,0,wrong_thread,first,0,NULL);
    DWORD code=0;
    CHECK(h && WaitForSingleObject(h,5000)==WAIT_OBJECT_0 && GetExitCodeThread(h,&code) && code==42 && CloseHandle(h),18);
    SetFocus(first);
    CHECK(GetFocus()==first && GetActiveWindow()==root && GetWindowLongPtrW(first,DWLP_USER)==COOKIE_A,19);
    _cputs("modeless-dialog-ready\n");
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(99);
}
