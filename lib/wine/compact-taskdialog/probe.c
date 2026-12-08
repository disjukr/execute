#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <intrin.h>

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
#define LINK_DATA ((LONG_PTR)0x0123456789abcdefULL)
static unsigned link_count;
static BOOL bad_callback;
static WCHAR linked_body[]=L"More: <a href=\"execute-fixture://inert/\u00b5\">\u00b5 details</a> now";
static HRESULT CALLBACK link_callback(HWND dialog,UINT notification,WPARAM wp,LPARAM lp,LONG_PTR data)
{
    static const WCHAR expected[]=L"execute-fixture://inert/\u00b5";
    const WCHAR *url=(const WCHAR *)(ULONG_PTR)lp;
    ++link_count;
    if(notification!=TDN_HYPERLINK_CLICKED || wp || data!=LINK_DATA ||
       dialog==owner || dialog==child || dialog!=GetActiveWindow() ||
       dialog!=GetFocus() || !IsWindow(dialog) || IsWindowEnabled(owner) ||
       !url || url==linked_body) bad_callback=TRUE;
    if(url) for(unsigned i=0;i<sizeof(expected)/sizeof(expected[0]);i++)
        if(url[i]!=expected[i]) { bad_callback=TRUE; break; }
    if(link_count==1) {
        linked_body[0]=L'!';
        TASKDIALOGCONFIG nested;
        __stosb((BYTE *)&nested,0,sizeof(nested));
        nested.cbSize=sizeof(nested);
        nested.hwndParent=owner;
        nested.dwCommonButtons=TDCBF_OK_BUTTON;
        nested.pszWindowTitle=L"Nested";
        nested.pszMainIcon=TD_WARNING_ICON;
        nested.pszContent=L"Busy";
        int untouched=-111;
        if(ExecuteWarningDialogFixture(&nested,&untouched)!=HRESULT_FROM_WIN32(ERROR_BUSY) ||
           untouched!=-111) bad_callback=TRUE;
    }
    if(link_count==1) _cputs("link-click-callback");
    else if(link_count==2) _cputs("link-key-callback");
    else bad_callback=TRUE;
    return S_OK;
}
static BOOL malformed_links(TASKDIALOGCONFIG *config,int *button)
{
    static const WCHAR *const invalid[]={
        L"More: <a href='other'>bad quotes</a>",
        L"<a href=\"\">empty target</a>",
        L"<a href=\"x\"> </a>",
        L"<a href=\"x\">\u00a0</a>",
        L"<a href=\"a&b\">entity</a>",
        L"<a href=\"x\" title=\"y\">attribute</a>",
        L"<a href=\"x\">unterminated",
        L"<a href=\"x\"><a href=\"y\">nested</a></a>",
        L"<a href=\"a\">first</a> <a href=\"b\">second</a>",
        L"Plain &unknown; entity",
    };
    const WCHAR *original=config->pszContent;
    config->dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_ENABLE_HYPERLINKS;
    config->pfCallback=link_callback;
    config->lpCallbackData=LINK_DATA;
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) {
        config->pszContent=invalid[i];
        if(ExecuteWarningDialogFixture(config,button)!=E_NOTIMPL || *button!=-99 || link_count)
            return FALSE;
    }
    WCHAR too_long[257];
    for(unsigned i=0;i<256;i++) too_long[i]=L'W';
    too_long[256]=0;
    config->pszContent=too_long;
    if(ExecuteWarningDialogFixture(config,button)!=E_NOTIMPL || *button!=-99 || link_count)
        return FALSE;
    config->dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;
    config->pfCallback=NULL;
    config->lpCallbackData=0;
    config->pszContent=original;
    return TRUE;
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
    if(!malformed_links(&config,&button)) return 26;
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
#ifdef WITH_LINK
    /* The real Shell caller sets the flag even if localized body has no
       markup. A plain close still must not make a hyperlink callback. */
    config.dwFlags|=TDF_ENABLE_HYPERLINKS;
    config.pfCallback=link_callback;
    config.lpCallbackData=LINK_DATA;
#endif
    button=-99;
    if(ExecuteWarningDialogFixture(&config,&button)!=S_OK) return 39;
    if(button!=IDCANCEL || !owner_restored() || link_count) return 40;
    _cputs("warning-close-owner-restored");
#ifdef WITH_LINK
    config.pszWindowTitle=L"Warning link";
    config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_ENABLE_HYPERLINKS;
    config.pszContent=linked_body;
    config.pfCallback=link_callback;
    config.lpCallbackData=LINK_DATA;
    button=-99;
    if(ExecuteWarningDialogFixture(&config,&button)!=S_OK) return 43;
    if(button!=IDOK || !owner_restored() || link_count!=2 || bad_callback || linked_body[0]!=L'!') return 44;
    _cputs("warning-link-owner-restored");
#endif
    if(!DestroyWindow(owner)) return 41;
    return 42;
}
