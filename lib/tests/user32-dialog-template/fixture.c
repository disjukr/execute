#include <windows.h>
#include <commctrl.h>
#include "font.inc"

__declspec(dllimport) HWND WINAPI ExecuteCreateOwnedDialogTemplateFixture(HWND,const void *,SIZE_T,HFONT,DLGPROC,LPARAM);
__declspec(dllimport) int __cdecl _cputs(const char *);

#define REQUIRE(test,code) do { if (!(test)) ExitProcess(code); } while (0)
static const WCHAR control_class[]=L"ExecuteTemplatePageControl",root_class[]=L"ExecuteTemplateRoot";
static const WCHAR layout_name[]=L"Execute Layout Fixture";
static BYTE bytes[512] DECLSPEC_ALIGN(4);
static unsigned length,created,destroyed,initialized,focused,notified,key,close_mode,fail_create;
static HWND parent,page,first;
static HFONT font;
static const LPARAM parameter=0x1234567876543210LL;

static void put_word(unsigned v) { bytes[length++]=v; bytes[length++]=v>>8; }
static void put_dword(unsigned v) { put_word(v); put_word(v>>16); }
static void put_string(LPCWSTR s) { do { put_word(*s); } while (*s++); }
static void make_template(void)
{
    length=0;
    put_dword(WS_CHILD|WS_VISIBLE);
    put_dword(0); put_word(1);
    put_word(4); put_word(4); put_word(72); put_word(40);
    put_word(0); put_word(0); put_string(L"Template page");
    while (length%4) bytes[length++]=0xf1;
    put_dword(WS_CHILD|WS_VISIBLE|WS_TABSTOP); put_dword(0);
    put_word(4); put_word(8); put_word(28); put_word(8); put_word(0x482);
    put_string(control_class); put_string(L"Authored control"); put_word(0);
}

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static void paint(HWND hwnd,COLORREF rgb)
{
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(hwnd,&ps);
    if (!dc) return;
    HBRUSH brush=CreateSolidBrush(rgb);
    REQUIRE(brush && FillRect(dc,&ps.rcPaint,brush),32);
    DeleteObject(brush);
    EndPaint(hwnd,&ps);
}

static LRESULT CALLBACK control_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_NCCREATE) {
        const CREATESTRUCTW *fields=(const void *)lp;
        REQUIRE((UINT_PTR)fields->hMenu==0x482 &&
            fields->dwExStyle==WS_EX_NOPARENTNOTIFY &&
            fields->style==(WS_CHILD|WS_VISIBLE|WS_TABSTOP) &&
            fields->x==12 && fields->y==20 && fields->cx==84 && fields->cy==20 &&
            same(fields->lpszName,L"Authored control"),33);
        return TRUE;
    }
    if (message==WM_CREATE) { ++created; return fail_create ? -1 : 0; }
    if (message==WM_NCDESTROY) { ++destroyed; return 0; }
    if (message==WM_SETFOCUS) {
        REQUIRE(initialized && GetFocus()==hwnd && first==hwnd,34);
        ++focused;
    }
    if (message==WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    if (message==WM_KEYDOWN && wp==VK_F8) {
        REQUIRE(first==hwnd && GetFocus()==hwnd && focused,35);
        ++key;
        InvalidateRect(hwnd,NULL,FALSE);
    }
    if (message==WM_PAINT) { paint(hwnd,key ? RGB(45,202,105) : RGB(216,129,39)); return 0; }
    return DefWindowProcW(hwnd,message,wp,lp);
}

static INT_PTR CALLBACK page_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_INITDIALOG) {
        ++initialized;
        const HWND child=(HWND)wp;
        RECT area;
        WCHAR text[32];
        REQUIRE((lp==parameter) && child && child==GetDlgItem(hwnd,0x482) && GetParent(child)==hwnd &&
            GetParent(hwnd)==parent && GetDlgCtrlID(child)==0x482 &&
            (GetWindowLongW(child,GWL_STYLE)&(WS_CHILD|WS_VISIBLE|WS_TABSTOP))==
                (WS_CHILD|WS_VISIBLE|WS_TABSTOP) &&
            GetWindowLongW(child,GWL_EXSTYLE)==WS_EX_NOPARENTNOTIFY &&
            GetClientRect(hwnd,&area) && area.right==216 && area.bottom==100 &&
            GetWindowTextW(child,text,ARRAYSIZE(text))==16 && same(text,L"Authored control") &&
            !IsWindowVisible(hwnd) && GetFocus()==parent,36);
        first=child;
        if (close_mode) REQUIRE(DestroyWindow(hwnd),37);
        return TRUE;
    }
    if (message==WM_NOTIFY) {
        const PSHNOTIFY *event=(const void *)lp;
        REQUIRE(event && event->hdr.code==PSN_APPLY && event->hdr.hwndFrom==parent &&
            GetWindowLongPtrW(hwnd,DWLP_MSGRESULT)==0,38);
        SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,notified++ ? PSNRET_NOERROR : PSNRET_INVALID);
        return TRUE;
    }
    if (message==WM_PAINT) { paint(hwnd,RGB(45,91,163)); return TRUE; }
    return FALSE;
}

static LRESULT CALLBACK root_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) return TRUE;
    if (msg==WM_PAINT) { paint(hwnd,RGB(31,53,86)); return 0; }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static HWND open_page(void)
{
    return ExecuteCreateOwnedDialogTemplateFixture(parent,bytes,length,font,page_proc,parameter);
}

void start(void)
{
    LPCWSTR cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'n') {
        REQUIRE(!ExecuteCreateOwnedDialogTemplateFixture(NULL,NULL,0,NULL,NULL,0) &&
                GetLastError()==ERROR_CALL_NOT_IMPLEMENTED,40);
        ExitProcess(43);
    }
    const WNDCLASSW root_desc={.lpfnWndProc=root_proc,.lpszClassName=root_class};
    const WNDCLASSW child_desc={.lpfnWndProc=control_proc,.lpszClassName=control_class};
    REQUIRE(RegisterClassW(&root_desc) && RegisterClassW(&child_desc),1);
    parent=CreateWindowExW(0,root_class,L"Template owner",WS_POPUP|WS_VISIBLE,10,8,355,230,NULL,NULL,NULL,NULL);
    REQUIRE(parent && GetActiveWindow()==parent && GetFocus()==parent,2);

    DWORD faces=0;
    HANDLE resource=AddFontMemResourceEx((void *)font_bytes,sizeof(font_bytes),NULL,&faces);
    const LOGFONTW logical={.lfHeight=-20,.lfWeight=FW_NORMAL,.lfCharSet=ANSI_CHARSET,.lfFaceName=L"Execute Layout Fixture"};
    font=CreateFontIndirectW(&logical);
    REQUIRE(resource && faces==1 && font,3);
    HDC test_dc=CreateCompatibleDC(NULL);
    HGDIOBJ previous=SelectObject(test_dc,font);
    SIZE extent;
    static const WCHAR alphabet[]=L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    REQUIRE(previous && GetTextExtentPoint32W(test_dc,alphabet,52,&extent) &&
        extent.cx==624 && extent.cy==20 && SelectObject(test_dc,previous) && DeleteDC(test_dc),4);
    make_template();
    REQUIRE(!ExecuteCreateOwnedDialogTemplateFixture(parent,bytes,length-1,font,page_proc,parameter) &&
        GetLastError()==ERROR_INVALID_DATA && !created && !GetWindow(parent,GW_CHILD),5);
    REQUIRE(!ExecuteCreateOwnedDialogTemplateFixture(parent,(const void *)0x7fffdeadc000ULL,length,font,page_proc,parameter) &&
        GetLastError()==ERROR_NOACCESS && !created && !GetWindow(parent,GW_CHILD),6);
    REQUIRE(!ExecuteCreateOwnedDialogTemplateFixture(parent,bytes+2,length-2,font,page_proc,parameter) &&
        GetLastError()==ERROR_INVALID_PARAMETER && !created,7);
    const HBRUSH wrong=CreateSolidBrush(RGB(1,2,3));
    REQUIRE(wrong && !ExecuteCreateOwnedDialogTemplateFixture(parent,bytes,length,(HFONT)wrong,page_proc,parameter) &&
        GetLastError()==ERROR_INVALID_PARAMETER && DeleteObject(wrong) && !GetWindow(parent,GW_CHILD),8);

    fail_create=1;
    REQUIRE(!open_page() && GetLastError()==ERROR_CANNOT_MAKE && created==1 && destroyed==1 &&
        !initialized && !GetWindow(parent,GW_CHILD),10);
    fail_create=0;
    close_mode=1;
    REQUIRE(!open_page() && GetLastError()==ERROR_INVALID_WINDOW_HANDLE && created==2 && destroyed==2 &&
        initialized==1 && !focused && !GetWindow(parent,GW_CHILD),11);
    close_mode=0;
    page=open_page();
    REQUIRE(page && GetDlgItem(page,0x482)==first && initialized==2 && created==3 &&
        GetFocus()==first && focused==1 && IsWindowVisible(page),12);
    HMODULE user=GetModuleHandleW(L"user32.dll");
    typedef LRESULT (WINAPI *send_t)(HWND,UINT,WPARAM,LPARAM);
    const send_t send=(send_t)GetProcAddress(user,"SendMessageW");
    const PSHNOTIFY notice={.hdr={.hwndFrom=parent,.code=PSN_APPLY}};
    REQUIRE(send && send(page,WM_NOTIFY,0,(LPARAM)&notice)==PSNRET_INVALID &&
        IsWindow(page) && send(page,WM_NOTIFY,0,(LPARAM)&notice)==PSNRET_NOERROR && notified==2,13);
    LOGFONTW borrowed;
    REQUIRE(GetObjectW(font,sizeof(borrowed),&borrowed)==sizeof(borrowed) &&
        DeleteObject(font) && RemoveFontMemResourceEx(resource),14);

    _cputs("template-ready");
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        DispatchMessageW(&msg);
        if (key==1 && msg.message==WM_PAINT && msg.hwnd==first) {
            ++key;
            _cputs("template-key");
            /* Keep rendered pixels available until the browser samples. */
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_F9) {
            REQUIRE(key && DestroyWindow(parent) && !IsWindow(page) && !IsWindow(first) && destroyed==3,15);
            _cputs("template-clean");
            ExitProcess(42);
        }
    }
    ExitProcess(16);
}
