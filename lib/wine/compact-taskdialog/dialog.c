/* Authored private guest fixture; not a native TaskDialog implementation.
 * Layout is a documented fixed-size fixture approximation of pinned Wine
 * dlls/comctl32_v6/taskdialog.c. Warning icon exact source pinned by check.mjs. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define _COMCTL32_
#include <commctrl.h>
#include <stddef.h>
#include <intrin.h>
#include <limits.h>
#include "warning-data.inc"
#include "link-text.h"

BOOL WINAPI ExecuteEnterOwnerModalFixture(HWND);
_Static_assert(sizeof(TASKDIALOGCONFIG)==0xa0 && offsetof(TASKDIALOGCONFIG,hwndParent)==4 &&
               offsetof(TASKDIALOGCONFIG,pfCallback)==0x8c &&
               offsetof(TASKDIALOGCONFIG,lpCallbackData)==0x94 &&
               offsetof(TASKDIALOGCONFIG,cxWidth)==0x9c,"AMD64 packed SDK task dialog wire");
_Static_assert(sizeof(HWND)==8 && sizeof(int)==4 && sizeof(BOOL)==4,"AMD64 SDK out ABI");
int __cdecl _cputs(const char *);
enum { WIDTH=360, HEIGHT=120, PANEL=RGB(248,248,248), LINK_TARGET=-1, CONTENT_X=54, CONTENT_Y=42 };
struct dialog {
    HWND owner, hwnd;
    HFONT font;
    HANDLE font_resource;
    HBITMAP icon;
    HDC icon_dc;
    HGDIOBJ icon_previous;
    DWORD thread;
    int button, held;
    BOOL painted, closed, failed, cancel, keyboard_link, enter_down, tab_down, notifying;
    BOOL sdk_callbacks, escape_down;
    WCHAR title[33], body[WARNING_BODY_MAX+1];
    struct warning_link link;
    RECT link_rect;
    PFTASKDIALOGCALLBACK callback;
    LONG_PTR callback_data;
};
static volatile LONG active_thread;
static ATOM atom;
static struct dialog *active;
/* Only the owning thread may read the stack context. The atomic claim also
 * serializes registration and denies reentrant or foreign modal attempts. */
static BOOL copy_text(WCHAR *out,UINT max,const WCHAR *text)
{
    if((ULONG_PTR)text<=0xffff) return FALSE;
    for(UINT i=0;i<=max;i++) {
        WCHAR ch=text[i];
        if(!ch) { out[i]=0; return i!=0; }
        /* The measured one-line fixture accepts a bounded Latin-1 range,
           intentionally narrower than actual Unicode task dialogs. */
        if(i==max || ch<0x20 || ch==0x7f || (ch>=0x80 && ch<0xa0) || ch>0xff)
            return FALSE;
        out[i]=ch;
    }
    return FALSE;
}
static int count_text(const WCHAR *text)
{
    int n=0;
    while(text[n]) ++n;
    return n;
}
static DWORD le32(const BYTE *p)
{
    return p[0]|(DWORD)p[1]<<8|(DWORD)p[2]<<16|(DWORD)p[3]<<24;
}
static BOOL prepare(struct dialog *d)
{
    DWORD count=0;
    d->font_resource=AddFontMemResourceEx((BYTE *)warning_font,sizeof(warning_font),NULL,&count);
    if(!d->font_resource || count!=1) { _cputs("font-add-red"); return FALSE; }
    LOGFONTW lf;
    __stosb((BYTE *)&lf,0,sizeof(lf));
    lf.lfHeight=-15;
    lf.lfWeight=FW_NORMAL;
    lf.lfCharSet=DEFAULT_CHARSET;
    lf.lfQuality=NONANTIALIASED_QUALITY;
    static const WCHAR family[]=L"Tahoma";
    for(UINT i=0;i<sizeof(family)/sizeof(family[0]);i++) lf.lfFaceName[i]=family[i];
    d->font=CreateFontIndirectW(&lf);
    if(!d->font) { _cputs("font-create-red"); return FALSE; }
    BITMAPINFO info;
    __stosb((BYTE *)&info,0,sizeof(info));
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=32;
    info.bmiHeader.biHeight=-32;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    DWORD *bits=NULL;
    d->icon_dc=CreateCompatibleDC(NULL);
    if(!d->icon_dc) { _cputs("icon-dc-red"); return FALSE; }
    d->icon=CreateDIBSection(d->icon_dc,&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    if(!d->icon || !bits) { _cputs("icon-dib-red"); return FALSE; }
    d->icon_previous=SelectObject(d->icon_dc,d->icon);
    if(!d->icon_previous || d->icon_previous==HGDI_ERROR) { _cputs("icon-select-red"); return FALSE; }
    HGDIOBJ old_font=SelectObject(d->icon_dc,d->font);
    if(!old_font || old_font==HGDI_ERROR) { _cputs("prepare-font-select-red"); return FALSE; }
    SIZE title,body;
    BOOL fit=GetTextExtentPoint32W(d->icon_dc,d->title,count_text(d->title),&title) &&
        GetTextExtentPoint32W(d->icon_dc,d->body,count_text(d->body),&body) &&
        title.cx<=300 && body.cx<=292 && title.cy<=24 && body.cy<=24;
    if(fit && d->link.past) {
        SIZE before={0},through;
        fit=(!d->link.first || GetTextExtentPoint32W(d->icon_dc,d->body,d->link.first,&before)) &&
            GetTextExtentPoint32W(d->icon_dc,d->body,d->link.past,&through) &&
            before.cx>=0 && through.cx>before.cx && through.cx<=body.cx;
        if(fit) d->link_rect=(RECT){CONTENT_X+before.cx,CONTENT_Y,
                                  CONTENT_X+through.cx,CONTENT_Y+body.cy};
    }
    if(!SelectObject(d->icon_dc,old_font) || !fit) { _cputs("font-extents-red"); return FALSE; }
    for(UINT y=0;y<32;y++) for(UINT x=0;x<32;x++) {
        DWORD raw=le32(warning_bgra+((31-y)*32+x)*4), a=raw>>24;
        DWORD color=0xff000000;
        for(UINT channel=0;channel<24;channel+=8)
            color|=(((raw>>channel&255)*a+248*(255-a)+127)/255)<<channel;
        bits[y*32+x]=color;
    }
    return TRUE;
}
static void cleanup(struct dialog *d)
{
    if(d->icon_previous && d->icon_previous!=HGDI_ERROR) SelectObject(d->icon_dc,d->icon_previous);
    if(d->icon) DeleteObject(d->icon);
    if(d->icon_dc) DeleteDC(d->icon_dc);
    if(d->font) DeleteObject(d->font);
    if(d->font_resource) RemoveFontMemResourceEx(d->font_resource);
}
static BOOL paint_rect(HDC dc,int l,int t,int r,int b,COLORREF color)
{
    RECT rect={l,t,r,b};
    HBRUSH brush=CreateSolidBrush(color);
    if(!brush) return FALSE;
    BOOL ok=FillRect(dc,&rect,brush)!=0;
    DeleteObject(brush);
    return ok;
}
static BOOL paint_link(struct dialog *d,HDC dc)
{
    if(!d->link.past) return TRUE;
    const RECT *r=&d->link_rect;
    const COLORREF blue=RGB(25,78,155);
    if(!paint_rect(dc,r->left,r->bottom-1,r->right,r->bottom,blue)) return FALSE;
    if(!d->keyboard_link) return TRUE;
    return paint_rect(dc,r->left-1,r->top-1,r->right+1,r->top,blue) &&
           paint_rect(dc,r->left-1,r->top,r->left,r->bottom,blue) &&
           paint_rect(dc,r->right,r->top,r->right+1,r->bottom,blue);
}

static HRESULT notify_task(struct dialog *d,HWND hwnd,UINT notification,WPARAM wp,LPARAM lp)
{
    if(!d->callback || d->notifying) return S_OK;
    d->notifying=TRUE;
    HRESULT hr=d->callback(hwnd,notification,wp,lp,d->callback_data);
    d->notifying=FALSE;
    return hr;
}

static void select_button(struct dialog *d,int button)
{
    if(!d->painted || !d->hwnd || d->notifying || d->closed || d->failed) return;
    if(d->sdk_callbacks && notify_task(d,d->hwnd,TDN_BUTTON_CLICKED,button,0)==S_FALSE) return;
    if(!d->hwnd || d->failed) return;
    d->button=button;
    d->closed=TRUE;
}

static void notify_link(struct dialog *d)
{
    if(!d->painted || !d->link.past || !d->callback || !d->hwnd || d->closed || d->failed || d->notifying)
        return;
    /* Owned snapshot stays alive across the synchronous guest callback. No
     * retained caller pointer, URL action, or browser code is involved. */
    WCHAR href[WARNING_HREF_MAX+1];
    unsigned i=0;
    do { href[i]=d->link.href[i]; } while(href[i++]);
    notify_task(d,d->hwnd,TDN_HYPERLINK_CLICKED,0,(LPARAM)(ULONG_PTR)href);
}

static BOOL paint(struct dialog *d)
{
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(d->hwnd,&ps);
    if(!dc) { _cputs("paint-no-dc"); return FALSE; }
    HGDIOBJ old=SelectObject(dc,d->font);
    if(!old || old==HGDI_ERROR) _cputs("paint-font-select-red");
    BOOL ok=old && old!=HGDI_ERROR && SetBkMode(dc,TRANSPARENT) &&
        paint_rect(dc,0,0,WIDTH,HEIGHT,PANEL) &&
        paint_rect(dc,0,80,WIDTH,120,RGB(232,237,242)) &&
        paint_rect(dc,277,87,352,112,RGB(42,87,142)) &&
        paint_rect(dc,278,88,351,111,RGB(228,239,255)) &&
        (!d->cancel || paint_rect(dc,329,4,355,29,RGB(229,235,242))) &&
        BitBlt(dc,13,35,32,32,d->icon_dc,0,0,SRCCOPY) &&
        TextOutW(dc,13,11,d->title,count_text(d->title)) &&
        TextOutW(dc,CONTENT_X,CONTENT_Y,d->body,count_text(d->body)) &&
        paint_link(d,dc) &&
        TextOutW(dc,303,90,L"OK",2) &&
        (!d->cancel || TextOutW(dc,337,7,L"X",1));
    if(old && old!=HGDI_ERROR) SelectObject(dc,old);
    return EndPaint(d->hwnd,&ps) && ok;
}
static int button_at(const struct dialog *d,LPARAM lp)
{
    int x=(short)LOWORD(lp), y=(short)HIWORD(lp);
    const RECT *r=&d->link_rect;
    if(d->link.past && x>=r->left && x<r->right && y>=r->top && y<r->bottom)
        return LINK_TARGET;
    if(x>=277 && x<352 && y>=87 && y<112) return IDOK;
    if(d->cancel && x>=329 && x<355 && y>=4 && y<29) return IDCANCEL;
    return 0;
}
static LRESULT CALLBACK warning_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if((DWORD)_InterlockedCompareExchange(&active_thread,0,0)!=GetCurrentThreadId())
        return DefWindowProcW(hwnd,msg,wp,lp);
    struct dialog *d=active;
    if(!d) return DefWindowProcW(hwnd,msg,wp,lp);
    if(msg==WM_NCCREATE) {
        const CREATESTRUCTW *cs=(const CREATESTRUCTW *)lp;
        if(d->hwnd || !cs || cs->lpCreateParams!=d || cs->hwndParent!=d->owner) return FALSE;
        d->hwnd=hwnd;
        return TRUE;
    }
    if(d->hwnd!=hwnd) return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg) {
    case WM_PAINT:
        if(!paint(d)) { _cputs("paint-red"); d->failed=TRUE; }
        else if(!d->painted) { d->painted=TRUE; _cputs("warning-painted"); }
        return 0;
    case WM_LBUTTONDOWN:
        if(d->painted) d->held=button_at(d,lp);
        return 0;
    case WM_LBUTTONUP: {
        const int b=button_at(d,lp), held=d->held;
        d->held=0;
        if(d->painted && b && b==held && !d->notifying) {
            if(b==LINK_TARGET) notify_link(d);
            else select_button(d,b);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if(d->painted && d->link.past && wp==VK_TAB) {
            if(!d->tab_down) {
                d->tab_down=TRUE;
                d->keyboard_link=!d->keyboard_link;
                d->enter_down=FALSE;
                if(!InvalidateRect(hwnd,NULL,FALSE)) d->failed=TRUE;
            }
            return 0;
        }
        if(d->painted && (d->keyboard_link || d->sdk_callbacks) && wp==VK_RETURN) {
            d->enter_down=TRUE;
            return 0;
        }
        if(d->painted && d->sdk_callbacks && d->cancel && wp==VK_ESCAPE) {
            d->escape_down=TRUE;
            return 0;
        }
        break;
    case WM_KEYUP:
        if(wp==VK_TAB) { d->tab_down=FALSE; return 0; }
        if(wp==VK_RETURN && d->enter_down) {
            d->enter_down=FALSE;
            if(d->keyboard_link) notify_link(d);
            else if(d->sdk_callbacks) select_button(d,IDOK);
            return 0;
        }
        if(wp==VK_ESCAPE && d->escape_down) {
            d->escape_down=FALSE;
            select_button(d,IDCANCEL);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        d->held=0;
        d->tab_down=d->enter_down=d->escape_down=FALSE;
        break;
    case WM_CLOSE:
        if(d->cancel) select_button(d,IDCANCEL);
        return 0;
    case WM_NCDESTROY:
        d->hwnd=NULL;
        if(!d->closed) d->failed=TRUE;
        break;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static HRESULT warning_dialog(const TASKDIALOGCONFIG *config,int *result,BOOL sdk)
{
    if(!config || !result || config->cbSize!=sizeof(*config) || !config->hwndParent) return E_INVALIDARG;
    BOOL links=!!(config->dwFlags&TDF_ENABLE_HYPERLINKS);
    if(config->hInstance || config->dwFlags&~(TDF_ALLOW_DIALOG_CANCELLATION|TDF_ENABLE_HYPERLINKS) ||
       (links && !config->pfCallback) || (!sdk && !links && (config->pfCallback || config->lpCallbackData)) ||
       config->dwCommonButtons!=TDCBF_OK_BUTTON || config->pszMainIcon!=TD_WARNING_ICON ||
       config->pszMainInstruction || config->pButtons || config->cButtons ||
       (config->nDefaultButton && config->nDefaultButton!=IDOK) ||
       config->cRadioButtons || config->pRadioButtons || config->nDefaultRadioButton ||
       config->pszVerificationText || config->pszExpandedInformation || config->pszExpandedControlText ||
       config->pszCollapsedControlText || config->pszFooterIcon || config->pszFooter || config->cxWidth) return E_NOTIMPL;
    struct dialog d;
    __stosb((BYTE *)&d,0,sizeof(d));
    if(!copy_text(d.title,32,config->pszWindowTitle) ||
       (links ? !parse_warning_link(d.body,&d.link,config->pszContent)
              : !copy_text(d.body,WARNING_BODY_MAX,config->pszContent))) return E_NOTIMPL;
    d.sdk_callbacks=sdk;
    d.callback=config->pfCallback;
    d.callback_data=config->lpCallbackData;
    d.owner=config->hwndParent;
    d.cancel=!!(config->dwFlags&TDF_ALLOW_DIALOG_CANCELLATION);
    d.thread=GetCurrentThreadId();
    if(_InterlockedCompareExchange(&active_thread,(LONG)d.thread,0)!=0) return HRESULT_FROM_WIN32(ERROR_BUSY);
    HRESULT hr=E_FAIL;
    BOOL quit=FALSE, notified=FALSE;
    WPARAM quit_code=0;
    HWND popup=NULL;
    RECT r;
    if(!GetWindowRect(d.owner,&r) || r.left>INT_MAX-WIDTH-22 || r.top>INT_MAX-HEIGHT-28 ||
       (sdk && (!IsWindowUnicode(d.owner) || !IsWindowEnabled(d.owner) || !IsWindowVisible(d.owner) ||
                GetWindowThreadProcessId(d.owner,NULL)!=d.thread || GetActiveWindow()!=d.owner ||
                GetAncestor(d.owner,GA_ROOT)!=d.owner))) {
        hr=E_INVALIDARG; goto leave;
    }
    active=&d;
    static const WCHAR class_name[]=L"Execute Authored Warning Fixture";
    if(!atom) {
        WNDCLASSW wc={.lpfnWndProc=warning_proc,.lpszClassName=class_name};
        atom=RegisterClassW(&wc);
        if(!atom) { _cputs("class-red"); goto done; }
    }
    if(!prepare(&d)) goto done;
    _cputs("warning-prepared");
    popup=CreateWindowExW(0,class_name,d.title,WS_POPUP,r.left+22,r.top+28,
        WIDTH,HEIGHT,d.owner,NULL,NULL,&d);
    if(!popup || d.hwnd!=popup) { _cputs("popup-red"); goto done; }
    _cputs("warning-popup");
    if(sdk && d.callback) {
        notified=TRUE;
        notify_task(&d,popup,TDN_DIALOG_CONSTRUCTED,0,0);
        if(!d.hwnd || d.failed) goto done;
        notify_task(&d,popup,TDN_CREATED,0,0);
        if(!d.hwnd || d.failed) goto done;
    }
    if(!ExecuteEnterOwnerModalFixture(popup)) {
        _cputs("owner-enter-red"); hr=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED); goto done;
    }
    _cputs("warning-entered");
    if(!InvalidateRect(popup,NULL,FALSE)) { _cputs("invalidate-red"); goto done; }
    while(!d.closed && !d.failed) {
        MSG message;
        int have=GetMessageW(&message,NULL,0,0);
        if(have<0) break;
        if(!have) { quit=TRUE; quit_code=message.wParam; hr=E_ABORT; break; }
        DispatchMessageW(&message);
    }
    if(d.painted && d.closed && !d.failed) hr=S_OK;
done:
    if(d.hwnd && !DestroyWindow(d.hwnd)) { _cputs("destroy-red"); hr=E_FAIL; }
    if(notified && !IsWindow(popup)) notify_task(&d,popup,TDN_DESTROYED,0,0);
    cleanup(&d);
    if(active==&d) active=NULL;
leave:
    _InterlockedExchange(&active_thread,0);
    if(quit) PostQuitMessage((int)quit_code);
    if(hr==S_OK) *result=d.button;
    return hr;
}

HRESULT WINAPI ExecuteWarningDialogFixture(const TASKDIALOGCONFIG *config,int *result)
{
    return warning_dialog(config,result,FALSE);
}

#ifdef EXECUTE_TASKDIALOG_INDIRECT_FIXTURE
HRESULT WINAPI TaskDialogIndirect(const TASKDIALOGCONFIG *config,int *button,int *radio,BOOL *checked)
{
    /* The supported profile never creates radio/verification controls.
       Outputs are independent optional Win32 pointers; return state only
       once the real HWND has retired. Reserved outputs stay untouched on
       failure; the documented button failure indicator is zero. */
    int selected=0;
    HRESULT hr=warning_dialog(config,&selected,TRUE);
    if(button) *button=selected;
    if(SUCCEEDED(hr)) {
        if(radio) *radio=0;
        if(checked) *checked=FALSE;
    }
    return hr;
}
#endif
