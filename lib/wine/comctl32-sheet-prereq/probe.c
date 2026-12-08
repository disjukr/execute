/* Real guest prerequisite probe only. No PropertySheetW, dialog host, or
 * DlgProc is fabricated to make a local HWND look like a Win32 dialog. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <stddef.h>

_Static_assert(sizeof(PROPSHEETHEADERW)==0x60 && offsetof(PROPSHEETHEADERW,hbmHeader)+sizeof(HBITMAP)==0x60 &&
               offsetof(PROPSHEETHEADERW,nStartPage)==0x30 &&
               offsetof(PROPSHEETHEADERW,phpage)==0x38 && offsetof(PROPSHEETHEADERW,pfnCallback)==0x40,
    "AMD64 modal handle-array header ABI");
_Static_assert(sizeof(PSHNOTIFY)==0x20 && offsetof(PSHNOTIFY,lParam)==0x18 &&
               DWLP_MSGRESULT==0 && DWLP_DLGPROC==8 && DWLP_USER==16,
    "AMD64 dialog result storage and notification ABI");
_Static_assert(PSH_NOCONTEXTHELP==0x02000000 && PSH_USEICONID==4 && PSH_NOAPPLYNOW==0x80,
    "Observed header bits");

extern BOOL WINAPI ExecuteEnterOwnerModalFixture(HWND);
extern int __cdecl _cputs(const char *);

#ifdef EXPECT_CREATE_DIALOG_IMPORT
static INT_PTR CALLBACK genuine_dlgproc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    (void)hwnd;(void)wp;(void)lp;
    return msg==WM_INITDIALOG;
}
int start(void)
{
    static const struct {DLGTEMPLATE core; WORD menu,window_class,title;} dialog={
        .core={.style=WS_POPUP,.cdit=0,.x=1,.y=1,.cx=40,.cy=40},
    };
    /* Request the real entry, not an ordinary CreateWindow fallback. If an
       implementation suddenly becomes available, the expected-red should fail. */
    HWND h=CreateDialogIndirectParamW(NULL,&dialog.core,NULL,genuine_dlgproc,0);
    if(!h) return 24;
    return DestroyWindow(h)?42:25;
}
#elif defined(EXPECT_REGISTER_EX_IMPORT)
int start(void)
{
    WNDCLASSEXW slots={.cbSize=sizeof(slots),.lpfnWndProc=DefWindowProcW,.cbWndExtra=DLGWINDOWEXTRA,
        .lpszClassName=L"Extended dialog slots probe"};
    return RegisterClassExW(&slots)?42:24;
}
#else
static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if(dc) {
            RECT rect;
            if(GetClientRect(hwnd,&rect)) {
                HBRUSH brush=CreateSolidBrush(RGB(35,108,168));
                if(brush) {FillRect(dc,&rect,brush);DeleteObject(brush);}
            }
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static BOOL check_window_results(HWND hwnd)
{
    const LONG_PTR style=GetWindowLongPtrW(hwnd,GWL_STYLE);
    if(!(style&WS_CHILD) || !IsWindow(hwnd)) return FALSE;
    /* Zero as previous value by itself could mean success. Check the last
       error and actual readback for both official API spellings. */
    SetLastError(0);
    if(SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,PSNRET_INVALID)!=0 ||
       GetLastError()!=ERROR_INVALID_INDEX) return FALSE;
    SetLastError(0);
    if(GetWindowLongPtrW(hwnd,DWLP_MSGRESULT)!=0 ||
       GetLastError()!=ERROR_INVALID_INDEX) return FALSE;
    SetLastError(0);
    if(SetWindowLongW(hwnd,DWLP_MSGRESULT,PSNRET_INVALID)!=0 ||
       GetLastError()!=ERROR_INVALID_INDEX) return FALSE;
    return GetWindowLongPtrW(hwnd,GWL_STYLE)==style && IsWindow(hwnd);
}

int start(void)
{
    WNDCLASSW typed_dialog_slots={.lpfnWndProc=window_proc,
        .cbWndExtra=DLGWINDOWEXTRA,.lpszClassName=L"Execute diagnostic dialog slots"};
    if(RegisterClassW(&typed_dialog_slots)) return 10;
    WNDCLASSW ordinary={.lpfnWndProc=window_proc,.lpszClassName=L"Execute modal prerequisite probe"};
    if(!RegisterClassW(&ordinary)) return 11;
    HWND owner=CreateWindowExW(0,ordinary.lpszClassName,L"Probe owner",WS_POPUP|WS_VISIBLE,
        10,10,150,102,NULL,NULL,NULL,NULL);
    if(!owner || !IsWindowVisible(owner) || !IsWindowEnabled(owner) ||
       GetActiveWindow()!=owner || GetFocus()!=owner) return 12;
    HWND frame=CreateWindowExW(0,ordinary.lpszClassName,L"Probe modal",WS_POPUP,
        50,32,126,88,owner,NULL,NULL,NULL);
    if(!frame || IsWindowVisible(frame) || !ExecuteEnterOwnerModalFixture(frame) ||
       !IsWindowVisible(frame) || IsWindowEnabled(owner) || GetActiveWindow()!=frame) return 13;
    HWND page_like_child=CreateWindowExW(0,ordinary.lpszClassName,L"Page geometry only",
        WS_CHILD|WS_VISIBLE,12,9,60,36,frame,(HMENU)(UINT_PTR)223,NULL,NULL);
    if(!page_like_child || GetParent(page_like_child)!=frame || !IsWindowVisible(page_like_child)) return 14;
    if(!check_window_results(page_like_child)) return 15;
    if(!InvalidateRect(page_like_child,NULL,FALSE)) return 16;
    window_proc(page_like_child,WM_PAINT,0,0); /* explicit actual GDI frame, not dialog message simulation */
    _cputs("owned-visible-child-no-dwlp");
    if(!DestroyWindow(frame) || IsWindow(frame) || IsWindow(page_like_child) || !IsWindowEnabled(owner) ||
       GetActiveWindow()!=owner || GetFocus()!=owner || !DestroyWindow(owner)) return 17;
    _cputs("modal-restored-without-dialog-slot");
    return 42;
}
#endif
