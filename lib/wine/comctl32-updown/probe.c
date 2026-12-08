#include <windows.h>
#include <commctrl.h>

extern HWND WINAPI execute_CreateUpDownControl(DWORD,INT,INT,INT,INT,HWND,INT,
                                               HINSTANCE,HWND,INT,INT,INT);
__declspec(dllimport) INT _cputs(const char *);
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)
#define CONTROL_ID 0x5291
#define HORIZONTAL (WS_CHILD|WS_VISIBLE|UDS_HORZ)

static HWND child,root;
#ifdef COMCTL_UPDOWN_COMPOSED
extern BOOL WINAPI Shell_GetImageLists(HIMAGELIST *,HIMAGELIST *);
extern BOOL WINAPI ExecuteTestRetireShellImageLists(void);
static HIMAGELIST large,small;
static unsigned parent_subclass_notifications;
static LRESULT CALLBACK subclass_parent(HWND hwnd,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR ref)
{
    CHECK(id==11 && ref==0x489203567b2a25ull,54);
    if (msg==WM_NOTIFY) ++parent_subclass_notifications;
    return DefSubclassProc(hwnd,msg,w,l);
}
#endif
static unsigned notified,scrolled;
#ifdef COMCTL_UPDOWN_NOTIFY
extern LRESULT WINAPI execute_SendNotify(HWND,HWND,UINT,NMHDR *);
static NMUPDOWN direct_notice;
static const LRESULT notify_veto=(LRESULT)0x658327fe019654bbull;
static unsigned direct_delivered;
#endif
static LRESULT CALLBACK parent_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(hwnd,&paint);
        HBRUSH brush=CreateSolidBrush(RGB(33,42,51));
        CHECK(dc && brush && FillRect(dc,&paint.rcPaint,brush) &&
              DeleteObject(brush) && EndPaint(hwnd,&paint),50);
        return 0;
    }
    if (msg==WM_NOTIFY) {
        NMUPDOWN *n=(NMUPDOWN *)l;
#ifdef COMCTL_UPDOWN_NOTIFY
        if (n==&direct_notice) {
            CHECK(++direct_delivered==1 && hwnd==root && n->hdr.code==UDN_DELTAPOS &&
                  n->hdr.hwndFrom==child && n->hdr.idFrom==CONTROL_ID && w==CONTROL_ID &&
                  n->iPos==0 && n->iDelta==1,71);
            n->iDelta=2;
            return notify_veto;
        }
#endif
        CHECK(hwnd==root && n && n->hdr.code==UDN_DELTAPOS && n->hdr.hwndFrom==child &&
              n->hdr.idFrom==CONTROL_ID && w==CONTROL_ID && notified==scrolled,51);
        const INT prior[]={0,3,3};
        const INT delta[]={1,-1,1};
        CHECK(notified<3 && n->iPos==prior[notified] && n->iDelta==delta[notified],52);
        ++notified;
        if (notified==1) n->iDelta=3;
        if (notified==2) return 1;
        return 0;
    }
    if (msg==WM_HSCROLL) {
        const INT pos[]={3,3,4};
        CHECK(scrolled<3 && notified==scrolled+1 && (HWND)l==child &&
              LOWORD(w)==SB_THUMBPOSITION && (SHORT)HIWORD(w)==pos[scrolled] &&
              (SHORT)LOWORD(SendMessageW(child,UDM_GETPOS,0,0))==pos[scrolled],53);
        ++scrolled;
        if (scrolled==1) _cputs("accepted");
        if (scrolled==2) _cputs("vetoed");
        if (scrolled==3) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

void start(void)
{
    const HMODULE ctl=GetModuleHandleW(L"comctl32.dll");
    CHECK(ctl && GetProcAddress(ctl,(const char *)16) &&
          GetProcAddress(ctl,(const char *)16)==GetProcAddress(ctl,"CreateUpDownControl"),29);
#ifdef COMCTL_UPDOWN_COMPOSED
#ifdef COMCTL_UPDOWN_NOTIFY
    CHECK(GetProcAddress(ctl,(const char *)341) && !GetProcAddress(ctl,"execute_SendNotify"),58);
#else
    CHECK(!GetProcAddress(ctl,(const char *)341),58);
#endif
    const HMODULE shell=GetModuleHandleW(L"shell32.dll");
    CHECK(shell && GetProcAddress(shell,(const char *)71) &&
          GetProcAddress(shell,(const char *)71)==GetProcAddress(shell,"Shell_GetImageLists"),59);
    INT x,y;
    CHECK(Shell_GetImageLists(&large,&small) && large && small && large!=small &&
          ImageList_GetIconSize(large,&x,&y) && x==32 && y==32 &&
          ImageList_GetIconSize(small,&x,&y) && x==16 && y==16 &&
          ImageList_GetImageCount(large)==2 && ImageList_GetImageCount(small)==2 &&
          !ImageList_Destroy(small) && !ImageList_Destroy(large),60);
#endif
    INITCOMMONCONTROLSEX icc={sizeof(icc)-4,ICC_UPDOWN_CLASS};
    CHECK(!InitCommonControlsEx(&icc) && GetLastError()==ERROR_INVALID_PARAMETER,30);
    icc.dwSize=sizeof(icc);
    icc.dwICC|=ICC_TREEVIEW_CLASSES;
    CHECK(!InitCommonControlsEx(&icc) && GetLastError()==ERROR_NOT_SUPPORTED,31);
    icc.dwICC=ICC_UPDOWN_CLASS;
    CHECK(InitCommonControlsEx(&icc) && InitCommonControlsEx(&icc),32);
    const WCHAR klass[]=L"Execute UpDown Parent";
    const WNDCLASSW type={.lpszClassName=klass,.lpfnWndProc=parent_proc};
    CHECK(RegisterClassW(&type),33);
    root=CreateWindowExW(0,klass,klass,WS_POPUP|WS_VISIBLE,20,25,70,42,NULL,NULL,NULL,NULL);
    CHECK(root,34);
    CHECK(!execute_CreateUpDownControl(HORIZONTAL&~UDS_HORZ,0,0,39,15,root,CONTROL_ID,NULL,NULL,10,-10,0)
          && GetLastError()==ERROR_NOT_SUPPORTED,35);
    CHECK(!execute_CreateUpDownControl(HORIZONTAL|UDS_WRAP,0,0,39,15,root,CONTROL_ID,NULL,NULL,10,-10,0)
          && GetLastError()==ERROR_NOT_SUPPORTED,36);
    CHECK(!execute_CreateUpDownControl(HORIZONTAL,0,0,39,15,root,CONTROL_ID,NULL,root,10,-10,0)
          && GetLastError()==ERROR_NOT_SUPPORTED,37);
    /* Verify registration is a real named class, not a cached success flag. */
    HWND named=CreateWindowExW(0,UPDOWN_CLASSW,NULL,HORIZONTAL,4,0,9,8,root,(HMENU)7,NULL,NULL);
    CHECK(named,40);
    CHECK((SHORT)LOWORD(SendMessageW(named,UDM_GETRANGE,0,0))==0 &&
          (SHORT)HIWORD(SendMessageW(named,UDM_GETRANGE,0,0))==100 &&
          DestroyWindow(named),41);
    child=execute_CreateUpDownControl(HORIZONTAL,11,7,39,15,root,CONTROL_ID,NULL,NULL,4,-2,123);
    CHECK(child && child!=root && GetParent(child)==root &&
          GetWindowLongPtrW(child,GWLP_ID)==CONTROL_ID &&
          (DWORD)GetWindowLongW(child,GWL_STYLE)==HORIZONTAL,43);
    LRESULT limits=SendMessageW(child,UDM_GETRANGE,0,0);
    LRESULT pos=SendMessageW(child,UDM_GETPOS,0,0);
    CHECK((SHORT)LOWORD(limits)==4 && (SHORT)HIWORD(limits)==-2 &&
          (SHORT)LOWORD(pos)==4 && HIWORD(pos)==1,44);
    CHECK(SendMessageW(child,UDM_SETRANGE,0,MAKELONG(-5,5))==0 &&
          SendMessageW(child,UDM_SETPOS,0,MAKELONG(-15,0))==4,45);
    limits=SendMessageW(child,UDM_GETRANGE,0,0);
    CHECK((SHORT)LOWORD(limits)==-5 && (SHORT)HIWORD(limits)==5 &&
          (SHORT)LOWORD(SendMessageW(child,UDM_GETPOS,0,0))==-5 &&
          SendMessageW(child,UDM_SETRANGE,0,MAKELONG(4,-2))==0 &&
          SendMessageW(child,UDM_SETPOS,0,MAKELONG(0,0))==-2,46);
#ifdef COMCTL_UPDOWN_COMPOSED
    CHECK(SetWindowSubclass(root,subclass_parent,11,0x489203567b2a25ull),55);
#endif
#ifdef COMCTL_UPDOWN_NOTIFY
    NMUPDOWN rejected={.iPos=0,.iDelta=1};
    CHECK(!execute_SendNotify(root,NULL,UDN_DELTAPOS,&rejected.hdr) &&
          !execute_SendNotify(root,child,UDN_DELTAPOS-1,&rejected.hdr) &&
          !parent_subclass_notifications && !direct_delivered,70);
    direct_notice=(NMUPDOWN){.iPos=0,.iDelta=1};
    CHECK(execute_SendNotify(root,child,UDN_DELTAPOS,&direct_notice.hdr)==notify_veto &&
          direct_delivered==1 && parent_subclass_notifications==1 && direct_notice.iDelta==2 &&
          (SHORT)LOWORD(SendMessageW(child,UDM_GETPOS,0,0))==0,72);
#endif
    CHECK(InvalidateRect(child,NULL,FALSE),47);
    BOOL seen_paint=FALSE;
    MSG message;
    int result;
    while ((result=GetMessageW(&message,NULL,0,0))>0) {
        DispatchMessageW(&message);
        if (!seen_paint && message.hwnd==child && message.message==WM_PAINT) {
            seen_paint=TRUE;
            _cputs("updown-ready");
        }
    }
#ifdef COMCTL_UPDOWN_COMPOSED
#ifdef COMCTL_UPDOWN_NOTIFY
    CHECK(direct_delivered==1 && parent_subclass_notifications==4,73);
#else
    CHECK(parent_subclass_notifications==3,73);
#endif
    CHECK(RemoveWindowSubclass(root,subclass_parent,11) &&
          ExecuteTestRetireShellImageLists() && !ImageList_GetImageCount(small) && !ImageList_GetImageCount(large),57);
#endif
    CHECK(!result && seen_paint && notified==3 && scrolled==3 &&
          DestroyWindow(root) && !IsWindow(child) && !SendMessageW(child,UDM_GETPOS,0,0),48);
    _cputs("updown-closed");
    ExitProcess(42);
}
