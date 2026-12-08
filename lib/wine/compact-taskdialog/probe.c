#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <commctrl.h>

extern HRESULT WINAPI ExecuteWarningDialogFixture(const TASKDIALOGCONFIG *,int *);
extern int __cdecl _cputs(const char *);
static HWND owner,child;
static unsigned owner_clicks;
static LRESULT CALLBACK proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(message==WM_LBUTTONDOWN || message==WM_LBUTTONUP) ++owner_clicks;
    if(message==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if(dc) {
            HBRUSH brush=CreateSolidBrush(RGB(36,57,93));
            if(brush) { FillRect(dc,&ps.rcPaint,brush); DeleteObject(brush); }
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}
static BOOL owner_restored(void)
{
    return !owner_clicks && IsWindowEnabled(owner) && GetActiveWindow()==owner && GetFocus()==child;
}
int start(void)
{
    WNDCLASSW wc={.lpfnWndProc=proc,.lpszClassName=L"Execute Warning Diagnostic Owner"};
    if(!RegisterClassW(&wc)) return 20;
    owner=CreateWindowExW(0,wc.lpszClassName,L"Warning owner",WS_POPUP|WS_VISIBLE,
        10,10,103,94,NULL,NULL,NULL,NULL);
    child=CreateWindowExW(0,wc.lpszClassName,L"Saved child",WS_CHILD|WS_VISIBLE,
        6,6,34,24,owner,(HMENU)(UINT_PTR)100,NULL,NULL);
    if(!owner || !child) return 21;
    SetFocus(child);
    if(!owner_restored()) return 22;
    TASKDIALOGCONFIG config={
        .cbSize=sizeof(config), .hwndParent=owner,.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION,
        .dwCommonButtons=TDCBF_OK_BUTTON,.pszWindowTitle=L"Warning A", .pszMainIcon=TD_WARNING_ICON,
        .pszContent=L"Save after 10 \u00b5s", .nDefaultButton=IDOK,
    };
    int button=-99;
    if(ExecuteWarningDialogFixture(NULL,&button)!=E_INVALIDARG || button!=-99) return 23;
    config.dwFlags|=TDF_ENABLE_HYPERLINKS;
    if(ExecuteWarningDialogFixture(&config,&button)!=E_NOTIMPL || button!=-99) return 24;
    config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;
    config.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_NO_BUTTON;
    if(ExecuteWarningDialogFixture(&config,&button)!=E_NOTIMPL || button!=-99) return 25;
    config.dwCommonButtons=TDCBF_OK_BUTTON;
    _cputs("enter-warning-a");
    HRESULT hr=ExecuteWarningDialogFixture(&config,&button);
    if(hr==HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) && button==-99 && owner_restored()) {
        DestroyWindow(owner); return 36;
    }
    if(hr!=S_OK) { DestroyWindow(owner); return 37; }
    if(button!=IDOK || !owner_restored()) return 38;
    _cputs("warning-ok-owner-restored");
    config.pszWindowTitle=L"Warning B";
    config.pszContent=L"Close this warning";
    button=-99;
    if(ExecuteWarningDialogFixture(&config,&button)!=S_OK) return 39;
    if(button!=IDCANCEL || !owner_restored()) return 40;
    if(!DestroyWindow(owner)) return 41;
    _cputs("warning-close-owner-restored");
    return 42;
}
