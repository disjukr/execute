#include <windows.h>
#include <stdint.h>
#include "font.inc"

typedef BOOL (WINAPI *enter_modal_fn)(HWND);
static enter_modal_fn enter_modal;
__declspec(dllimport) int __cdecl _cputs(const char *);
#define FLAGS (SWP_NOACTIVATE|SWP_NOZORDER)
#define A(v,n) do { if (!(v)) ExitProcess(n); } while (0)
static HWND frame, panel, edit, outer, inner, transient;
static WNDPROC original;
static unsigned phase, changes, downs, ups;
static BOOL replace_x, destroy_in_changing, suppressed;
static HWND last_focus;
static HFONT font;
static HANDLE font_resource;

static BOOL rects(HWND hwnd,HWND parent,int x,int y,int w,int h)
{
    RECT bounds,client;
    POINT p[2];
    if (!GetWindowRect(hwnd,&bounds) || !GetClientRect(hwnd,&client)) return FALSE;
    p[0]=(POINT){bounds.left,bounds.top};p[1]=(POINT){bounds.right,bounds.bottom};
    MapWindowPoints(NULL,parent,p,2);
    return p[0].x==x && p[0].y==y && p[1].x==x+w && p[1].y==y+h &&
           !client.left && !client.top && client.right==w && client.bottom==h;
}
static DWORD WINAPI foreign(LPVOID param)
{
    const HWND child=param;
    SetLastError(0);
    return !SetWindowPos(child,NULL,1,1,12,12,FLAGS) && GetLastError()==ERROR_ACCESS_DENIED ? 42 : 5;
}
static void finish_probe(void)
{
    const HWND stale=edit;
    A(DestroyWindow(frame) && !IsWindow(stale) && !IsWindow(panel),67);
    A(!SetWindowPos(stale,NULL,1,2,60,22,FLAGS) && GetLastError()==ERROR_INVALID_WINDOW_HANDLE,68);
    DeleteObject(font);
    RemoveFontMemResourceEx(font_resource);
    _cputs("child-descendants-clean\n");
    ExitProcess(42);
}
static void physical_move(void)
{
    phase=1;
    replace_x=TRUE;
    A(GetFocus()==edit && GetActiveWindow()==frame,43);
    SetLastError(0x1234);
    const BOOL moved=SetWindowPos(edit,HWND_BOTTOM,54,33,82,20,FLAGS);
    const DWORD error=GetLastError();
    A(moved && error==0x1234 && changes==4 && phase==1,44);
    replace_x=FALSE;
    A(rects(edit,panel,55,33,82,20) && GetFocus()==edit && GetActiveWindow()==frame,45);
    phase=2;
    _cputs("moved-and-resized\n");
}

static void nested_modal(void)
{
    outer=CreateWindowExW(0,L"PlacementParent",L"Modal A",WS_POPUP,280,80,75,64,frame,NULL,NULL,NULL);
    inner=CreateWindowExW(0,L"PlacementParent",L"Modal B",WS_POPUP,300,118,68,57,outer,NULL,NULL,NULL);
    A(outer && inner && enter_modal && enter_modal(outer) && enter_modal(inner),61);
    A(!SetWindowPos(edit,NULL,1,2,60,22,FLAGS) && GetLastError()==ERROR_ACCESS_DENIED &&
      rects(edit,panel,55,33,82,20),62);
    A(!IsWindowEnabled(frame) && !IsWindowEnabled(outer) && IsWindowEnabled(inner) &&
      GetActiveWindow()==inner && GetFocus()==inner,63);
    phase=3;
    _cputs("nested-blocked\n");
}

static LRESULT WINAPI subclass(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_WINDOWPOSCHANGING) {
        WINDOWPOS *pos=(WINDOWPOS *)l;
        A(pos && pos->hwnd==hwnd,20);
        if (destroy_in_changing && hwnd==transient) {
            A(DestroyWindow(hwnd),21);
            return 0;
        }
        A(hwnd==edit && phase==1 && changes==0 && replace_x && pos->x==54 &&
          rects(hwnd,panel,-9,7,142,30),22);
        changes++;
        pos->x++;
    }
    if (msg==WM_WINDOWPOSCHANGED) {
        const WINDOWPOS *pos=(const WINDOWPOS *)l;
        if (!suppressed) {
            A(hwnd==edit && phase==1 && changes==1 && pos->x==55 && pos->y==33 &&
              pos->cx==82 && pos->cy==20 && rects(hwnd,panel,55,33,82,20),23);
            changes++;
        } else A(changes==4 && pos->x==55 && pos->y==33 &&
                 pos->cx==74 && pos->cy==20 && (pos->flags&0x1000u /* SWP_NOCLIENTMOVE */),24);
    }
    if (msg==WM_MOVE) {
        A(hwnd==edit && !suppressed && phase==1 && changes==2 &&
          (SHORT)LOWORD(l)==55 && (SHORT)HIWORD(l)==33,25);
        changes++;
    }
    if (msg==WM_SIZE) {
        if (!suppressed) {
            A(hwnd==edit && phase==1 && changes==3 && w==SIZE_RESTORED &&
              LOWORD(l)==82 && HIWORD(l)==20,26);
            changes++;
        } else {
            A(changes==4 && LOWORD(l)==74 && HIWORD(l)==20,27);
            changes++;
        }
    }
    if (msg==WM_LBUTTONDOWN && hwnd==edit) {
        POINT local={(SHORT)LOWORD(l),(SHORT)HIWORD(l)}, screen;
        A((phase==0 || phase==2 || phase==4 || phase==5) && GetFocus()==edit,46);
        A(local.x==(phase==0 ? 29 : 20) && local.y==8,47);
        screen=local;
        A(ClientToScreen(hwnd,&screen) && screen.x==80+22+(phase==0 ? -9 : 55)+local.x &&
          screen.y==65+18+(phase==0 ? 7 : 33)+local.y,48);
        downs++;
    }
    if (msg==WM_LBUTTONUP && hwnd==edit) {
        A(++ups==downs,49);
        if (phase==0) physical_move();
        else if (phase==2) nested_modal();
        else if (phase==4) {
            A(GetFocus()==last_focus && downs==3,50);
            suppressed=TRUE;
            A(SetWindowPos(hwnd,NULL,INT32_MIN,INT32_MIN,74,20,FLAGS|SWP_NOMOVE|SWP_NOSENDCHANGING) &&
              changes==5 && rects(hwnd,panel,55,33,74,20),51);
            phase=5;
            _cputs("restored-hit\n");
        } else if (phase==5) {
            A(downs==4,52);
            finish_probe();
        }
    }
    return CallWindowProcW(original,hwnd,msg,w,l);
}
static LRESULT WINAPI parent_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if (dc) {
            HBRUSH brush=CreateSolidBrush(RGB(31,60,85));
            FillRect(dc,&ps.rcPaint,brush);
            DeleteObject(brush);
            EndPaint(hwnd,&ps);
        }
        return 0;
    }
    if (msg==WM_KEYDOWN && hwnd==inner && w==VK_F2 && phase==3) {
        A(DestroyWindow(inner) && GetFocus()==outer && IsWindowEnabled(outer),64);
        A(DestroyWindow(outer) && GetFocus()==edit && GetActiveWindow()==frame,65);
        A(IsWindowEnabled(frame) && rects(edit,panel,55,33,82,20) && downs==2,66);
        phase=4;
        last_focus=GetFocus();
        _cputs("owner-restored\n");
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

void start(void)
{
    const WCHAR mode=GetCommandLineW()[0];
    WNDCLASSW wc={0};
    wc.lpfnWndProc=parent_proc;
    wc.lpszClassName=L"PlacementParent";
    A(RegisterClassW(&wc),1);
    frame=CreateWindowExW(0,wc.lpszClassName,L"Placement parent",WS_VISIBLE,80,65,200,120,NULL,NULL,NULL,NULL);
    if (mode==L'o') {
        RECT before,after;
        A(frame && GetWindowRect(frame,&before) &&
          !SetWindowPos(frame,NULL,10,12,60,22,FLAGS|SWP_FRAMECHANGED) &&
          GetLastError()==ERROR_NOT_SUPPORTED && GetWindowRect(frame,&after) &&
          before.left==after.left && before.top==after.top &&
          before.right==after.right && before.bottom==after.bottom,71);
        _cputs("ordinary-scope\n");
        ExitProcess(40);
    }
    panel=CreateWindowExW(0,wc.lpszClassName,L"Nested clip",WS_VISIBLE|WS_CHILD,22,18,150,64,frame,(HMENU)1,NULL,NULL);
    edit=CreateWindowExW(0,L"Edit",L"ABC",WS_VISIBLE|WS_CHILD,-9,7,142,30,panel,(HMENU)0x482,NULL,NULL);
    A(frame && panel && edit && GetDlgItem(panel,0x482)==edit && rects(edit,panel,-9,7,142,30),2);
    if (mode==L'n') {
        A(!SetWindowPos(edit,NULL,55,33,82,20,FLAGS) && GetLastError()==ERROR_ACCESS_DENIED &&
          rects(edit,panel,-9,7,142,30),3);
        _cputs("scope-disabled\n");
        ExitProcess(40);
    }
    enter_modal=(enter_modal_fn)GetProcAddress(GetModuleHandleW(L"user32.dll"),"ExecuteEnterOwnerModalFixture");
    A(enter_modal,70);
    A(!SetWindowPos(frame,NULL,1,2,60,22,FLAGS) && GetLastError()==ERROR_ACCESS_DENIED,4);
    A(!SetWindowPos(edit,NULL,1,2,60,22,FLAGS|SWP_FRAMECHANGED) && GetLastError()==ERROR_NOT_SUPPORTED,5);
    A(!SetWindowPos(edit,NULL,1,2,60,0,FLAGS) && GetLastError()==ERROR_INVALID_PARAMETER,6);
    HWND hidden=CreateWindowExW(0,wc.lpszClassName,L"Hidden",WS_CHILD,0,0,11,11,panel,(HMENU)2,NULL,NULL);
    A(hidden && !SetWindowPos(hidden,NULL,1,2,60,22,FLAGS) && GetLastError()==ERROR_ACCESS_DENIED &&
      DestroyWindow(hidden),7);
    HANDLE thread=CreateThread(NULL,0,foreign,edit,0,NULL);
    DWORD exit=0;
    A(thread && WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
      GetExitCodeThread(thread,&exit) && exit==42,8);
    CloseHandle(thread);
    const LOGFONTW face={.lfHeight=-20,.lfCharSet=HANGEUL_CHARSET,.lfFaceName=L"테스트 Sans"};
    DWORD registered=0;
    font_resource=AddFontMemResourceEx((void *)font_bytes,sizeof(font_bytes),NULL,&registered);
    A(font_resource && registered && (font=CreateFontIndirectW(&face)),9);
    WNDPROC proc=(WNDPROC)GetWindowLongPtrW(edit,GWLP_WNDPROC);
    A(proc,10);
    original=proc;
    /* Apply the real selected font directly before installing our tracing subclass. */
    CallWindowProcW(original,edit,WM_SETFONT,(WPARAM)font,TRUE);
    A((HFONT)CallWindowProcW(original,edit,WM_GETFONT,0,0)==font,71);
    A((WNDPROC)SetWindowLongPtrW(edit,GWLP_WNDPROC,(LONG_PTR)subclass)==original,11);
    transient=CreateWindowExW(0,L"Edit",L"deleted",WS_VISIBLE|WS_CHILD,5,6,12,14,panel,(HMENU)3,NULL,NULL);
    A(transient && (WNDPROC)SetWindowLongPtrW(transient,GWLP_WNDPROC,(LONG_PTR)subclass)==original,12);
    destroy_in_changing=TRUE;
    A(!SetWindowPos(transient,NULL,10,11,14,18,FLAGS) && !IsWindow(transient) &&
      GetLastError()==ERROR_INVALID_WINDOW_HANDLE,13);
    destroy_in_changing=FALSE;
    SetFocus(edit);
    A(GetFocus()==edit && GetActiveWindow()==frame,14);
    _cputs("placement-ready\n");
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(99);
}
