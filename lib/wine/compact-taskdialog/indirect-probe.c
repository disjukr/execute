#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <intrin.h>

extern int __cdecl _cputs(const char *);
#define COOKIE ((LONG_PTR)0x12345678abcdef01ULL)

static HWND owner,child,observed;
static unsigned phase, clicks, links, button_attempts;
static BOOL bad;
static struct result { int value; DWORD guard; } out_button,out_radio,out_checked;
static enum { COLD, HIDDEN, CREATED, INTERACTIVE, RETIRED } state;
static const int button_sentinel=-25,radio_sentinel=-29,checked_sentinel=-31;

static LRESULT CALLBACK owner_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONUP) ++clicks;
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if(dc) {
            HBRUSH brush=CreateSolidBrush(RGB(36,57,93));
            if(brush) { FillRect(dc,&ps.rcPaint,brush); DeleteObject(brush); }
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static BOOL restored(void)
{
    return !clicks && IsWindowEnabled(owner) && GetActiveWindow()==owner && GetFocus()==child;
}
static BOOL raw_out(BOOL button_zero)
{
    return out_button.value==(button_zero ? 0 : button_sentinel) && out_radio.value==radio_sentinel &&
        out_checked.value==checked_sentinel && out_button.guard==0xabcde123U &&
        out_radio.guard==0x98765432U && out_checked.guard==0x12345678U;
}
static void init_out(void)
{
    out_button=(struct result){button_sentinel,0xabcde123U};
    out_radio=(struct result){radio_sentinel,0x98765432U};
    out_checked=(struct result){checked_sentinel,0x12345678U};
}
static BOOL selected(int expected)
{
    return out_button.value==expected && !out_radio.value && !out_checked.value &&
        out_button.guard==0xabcde123U && out_radio.guard==0x98765432U && out_checked.guard==0x12345678U;
}
static HRESULT CALLBACK task_callback(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,LONG_PTR data)
{
    if(!hwnd || hwnd==owner || hwnd==child || data!=COOKIE || !raw_out(FALSE)) bad=TRUE;
    switch(msg) {
    case TDN_DIALOG_CONSTRUCTED:
        if(wp || lp || state!=COLD || !IsWindow(hwnd) || IsWindowVisible(hwnd) || !restored()) bad=TRUE;
        observed=hwnd;
        state=HIDDEN;
        _cputs("public-constructed-hidden");
        return S_OK;
    case TDN_CREATED:
        if(wp || lp || state!=HIDDEN || hwnd!=observed || !IsWindow(hwnd) || IsWindowVisible(hwnd) || !restored())
            bad=TRUE;
        state=CREATED;
        _cputs("public-created-hidden");
        return S_OK;
    case TDN_HYPERLINK_CLICKED: {
        if(wp || state!=CREATED || phase!=1 || hwnd!=observed || !IsWindowVisible(hwnd) ||
            IsWindowEnabled(owner) || GetActiveWindow()!=hwnd) bad=TRUE;
        static const WCHAR expected[]=L"execute-fixture://inert/public";
        const WCHAR *actual=(const WCHAR *)(ULONG_PTR)lp;
        if(!actual) bad=TRUE;
        else for(unsigned i=0;i<sizeof(expected)/sizeof(expected[0]);i++)
            if(actual[i]!=expected[i]) { bad=TRUE; break; }
        ++links;
        _cputs("public-link-received");
        return S_OK;
    }
    case TDN_BUTTON_CLICKED:
        if(lp || (state!=CREATED && state!=INTERACTIVE) || hwnd!=observed || !IsWindowVisible(hwnd) ||
           IsWindowEnabled(owner) || GetActiveWindow()!=hwnd || wp!=(phase==1?IDOK:IDCANCEL)) bad=TRUE;
        state=INTERACTIVE;
        ++button_attempts;
        if(phase==1 && button_attempts==1) {
            _cputs("public-button-veto");
            return S_FALSE;
        }
        _cputs("public-button-accepted");
        return S_OK;
    case TDN_DESTROYED:
        if(wp || lp || state!=INTERACTIVE || hwnd!=observed || IsWindow(hwnd) || !restored()) bad=TRUE;
        state=RETIRED;
        _cputs("public-destroyed-stale");
        return S_OK;
    default:
        bad=TRUE;
        return S_OK;
    }
}
static HRESULT invoke(const TASKDIALOGCONFIG *config)
{
    return TaskDialogIndirect(config,&out_button.value,&out_radio.value,(BOOL *)&out_checked.value);
}

int start(void)
{
    WNDCLASSW wc={.lpfnWndProc=owner_proc,.lpszClassName=L"Execute Public Warning Probe Owner"};
    if(!RegisterClassW(&wc)) return 20;
    owner=CreateWindowExW(0,wc.lpszClassName,L"Warning owner",WS_POPUP|WS_VISIBLE,10,10,103,94,NULL,NULL,NULL,NULL);
    child=CreateWindowExW(0,wc.lpszClassName,L"Saved child",WS_CHILD|WS_VISIBLE,6,6,34,24,
        owner,(HMENU)(UINT_PTR)100,NULL,NULL);
    if(!owner || !child) return 21;
    SetFocus(child);
    if(!restored()) return 22;
    TASKDIALOGCONFIG cfg;
    __stosb((BYTE *)&cfg,0,sizeof(cfg));
    cfg.cbSize=sizeof(cfg);
    cfg.hwndParent=owner;
    cfg.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_ENABLE_HYPERLINKS;
    cfg.dwCommonButtons=TDCBF_OK_BUTTON;
    cfg.pszWindowTitle=L"Public A";
    cfg.pszMainIcon=TD_WARNING_ICON;
    cfg.pszContent=L"More: <a href=\"execute-fixture://inert/public\">details</a> now";
    cfg.pfCallback=task_callback;
    cfg.lpCallbackData=COOKIE;
    init_out();
    if(invoke(NULL)!=E_INVALIDARG || !raw_out(TRUE)) return 23;
    init_out();
    --cfg.cbSize;
    if(invoke(&cfg)!=E_INVALIDARG || !raw_out(TRUE)) return 24;
    ++cfg.cbSize;
    init_out();
    cfg.hwndParent=child;
    if(invoke(&cfg)!=E_INVALIDARG || !raw_out(TRUE)) return 25;
    cfg.hwndParent=owner;
    init_out();
    cfg.dwFlags|=TDF_CALLBACK_TIMER;
    if(invoke(&cfg)!=E_NOTIMPL || !raw_out(TRUE)) return 26;
    cfg.dwFlags&=~TDF_CALLBACK_TIMER;
    init_out();
    cfg.pszVerificationText=L"Unsupported";
    if(invoke(&cfg)!=E_NOTIMPL || !raw_out(TRUE)) return 27;
    cfg.pszVerificationText=NULL;
    if(state!=COLD || bad || !restored()) return 28;

    phase=1;
    init_out();
    if(invoke(&cfg)!=S_OK || !selected(IDOK) || state!=RETIRED || !restored() || bad ||
       button_attempts!=2 || links!=1) return 31;
    _cputs("public-result-ok");

    phase=2;
    cfg.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;
    cfg.pszWindowTitle=L"Public B";
    cfg.pszContent=L"Close this warning";
    cfg.pfCallback=NULL;
    cfg.lpCallbackData=0;
    if(TaskDialogIndirect(&cfg,NULL,NULL,NULL)!=S_OK || !restored() || bad) return 32;
    _cputs("public-optional-success");

    phase=3; state=COLD; observed=NULL;
    cfg.pszWindowTitle=L"Public C";
    cfg.pfCallback=task_callback;
    cfg.lpCallbackData=COOKIE;
    init_out();
    if(invoke(&cfg)!=S_OK || !selected(IDCANCEL) || state!=RETIRED || !restored() || bad ||
       button_attempts!=3 || links!=1) return 33;
    _cputs("public-result-cancel");

    return DestroyWindow(owner)?42:41;
}
