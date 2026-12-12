#include <windows.h>

static HWND edited_window;
static DWORD previous_style, proposed_style, amended_style, committed_style;
static unsigned changing, changed;
static BOOL tracking_position;
static BOOL preserve_order;
static unsigned position_messages;

static BOOL child_geometry(HWND child,HWND parent,INT x,INT y,INT width,INT height);

static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (hwnd==edited_window && tracking_position) {
        if (message==WM_SHOWWINDOW || message==WM_SETFOCUS) ExitProcess(16);
        if (message==WM_CHILDACTIVATE || message==WM_WINDOWPOSCHANGED) {
            HWND parent=GetParent(hwnd);
            if (!IsWindowVisible(hwnd) || (GetWindow(parent,GW_CHILD)==hwnd)==preserve_order ||
                !child_geometry(hwnd,parent,0,0,565,258))
                ExitProcess(21);
        }
        if (message==WM_CHILDACTIVATE) {
            if (position_messages++) ExitProcess(17);
        } else if (message==WM_WINDOWPOSCHANGED) {
            const WINDOWPOS *position=(const WINDOWPOS *)lparam;
            if (position_messages++!=1 || position->hwnd!=hwnd ||
                position->hwndInsertAfter!=HWND_TOP || position->x || position->y ||
                position->cx!=565 || position->cy!=258 ||
                !(position->flags&SWP_SHOWWINDOW) ||
                !!(position->flags&SWP_NOZORDER)!=preserve_order ||
                (position->flags&(SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE)))
                ExitProcess(18);
        }
    }
    if (hwnd==edited_window && (INT)wparam==GWL_STYLE) {
        STYLESTRUCT *style=(STYLESTRUCT *)lparam;
        if (message==WM_STYLECHANGING) {
            if (changing!=changed || style->styleOld!=previous_style ||
                style->styleNew!=proposed_style ||
                (DWORD)GetWindowLongW(hwnd,GWL_STYLE)!=previous_style)
                ExitProcess(5);
            style->styleNew=amended_style;
            ++changing;
        } else if (message==WM_STYLECHANGED) {
            if (changing!=changed+1 || style->styleOld!=previous_style ||
                style->styleNew!=committed_style ||
                (DWORD)GetWindowLongPtrW(hwnd,GWL_STYLE)!=committed_style)
                ExitProcess(6);
            ++changed;
        }
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

static BOOL child_geometry(HWND child,HWND parent,INT x,INT y,INT width,INT height)
{
    POINT screen={x,y};
    RECT client,window;
    return ClientToScreen(parent,&screen) && GetParent(child)==parent &&
        GetClientRect(child,&client) && !client.left && !client.top &&
        client.right==width && client.bottom==height &&
        GetWindowRect(child,&window) && window.left==screen.x && window.top==screen.y &&
        window.right==screen.x+width && window.bottom==screen.y+height;
}

static BOOL hidden_child_geometry(HWND child,HWND parent,INT x,INT y,INT width,INT height,
                                  BOOL visible_style)
{
    return !IsWindowVisible(child) &&
        !!(GetWindowLongW(child,GWL_STYLE)&WS_VISIBLE)==visible_style &&
        child_geometry(child,parent,x,y,width,height);
}

static void check_hidden_position(HWND child,HWND parent,HWND sibling)
{
    if (GetWindow(parent,GW_CHILD)!=child || GetWindow(child,GW_HWNDNEXT)!=sibling ||
        GetWindow(sibling,GW_HWNDPREV)!=child)
        ExitProcess(9);
    SetLastError(0);
    if (!SetWindowPos(child,HWND_BOTTOM,0,0,0,0,SWP_HIDEWINDOW))
        ExitProcess(0x30000|GetLastError());
    if (!hidden_child_geometry(child,parent,0,0,0,0,FALSE) ||
        GetWindow(parent,GW_CHILD)!=sibling || GetWindow(sibling,GW_HWNDNEXT)!=child ||
        GetWindow(child,GW_HWNDPREV)!=sibling || GetWindow(child,GW_HWNDNEXT))
        ExitProcess(10);

    SetLastError(0);
    if (!MoveWindow(child,2,3,12,14,FALSE)) ExitProcess(0x40000|GetLastError());
    if (!hidden_child_geometry(child,parent,2,3,12,14,FALSE) ||
        GetWindow(parent,GW_CHILD)!=sibling || GetWindow(sibling,GW_HWNDNEXT)!=child ||
        GetWindow(child,GW_HWNDPREV)!=sibling || GetWindow(child,GW_HWNDNEXT))
        ExitProcess(11);

    RECT client;
    if (!GetClientRect(child,&client) ||
        !SetWindowPos(child,NULL,0,0,client.right,client.bottom,
                      SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOCOPYBITS) ||
        !hidden_child_geometry(child,parent,0,0,12,14,TRUE) ||
        GetWindow(parent,GW_CHILD)!=sibling || GetWindow(sibling,GW_HWNDNEXT)!=child ||
        GetWindow(child,GW_HWNDPREV)!=sibling)
        ExitProcess(14);
    if (!SetWindowPos(child,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_HIDEWINDOW) ||
        !hidden_child_geometry(child,parent,0,0,12,14,FALSE))
        ExitProcess(15);

    if (!SetWindowPos(child,HWND_BOTTOM,-4,6,10,12,SWP_HIDEWINDOW) ||
        !hidden_child_geometry(child,parent,-4,6,10,12,FALSE) ||
        GetWindow(sibling,GW_HWNDNEXT)!=child || GetWindow(child,GW_HWNDPREV)!=sibling)
        ExitProcess(13);

    ShowWindow(parent,SW_SHOW);
    ShowWindow(sibling,SW_SHOW);
    EnableWindow(child,TRUE);
    SetFocus(sibling);
    if (!IsWindowVisible(sibling) || IsWindowVisible(child) || !IsWindowEnabled(child) ||
        GetFocus()!=sibling || GetWindow(parent,GW_CHILD)!=sibling)
        ExitProcess(19);

    preserve_order=tracking_position=TRUE;
    if (!SetWindowPos(child,HWND_TOP,0,0,565,258,SWP_SHOWWINDOW|SWP_NOZORDER|SWP_NOCOPYBITS))
        ExitProcess(0x60000|GetLastError());
    preserve_order=tracking_position=FALSE;
    if (position_messages!=2 || GetFocus()!=sibling || GetWindow(parent,GW_CHILD)!=sibling ||
        GetWindow(sibling,GW_HWNDNEXT)!=child) ExitProcess(22);
    if (!SetWindowPos(child,HWND_BOTTOM,-4,6,10,12,SWP_HIDEWINDOW)) ExitProcess(23);
    position_messages=0;
    tracking_position=TRUE;
    if (!SetWindowPos(child,HWND_TOP,0,0,565,258,SWP_SHOWWINDOW))
        ExitProcess(0x50000|GetLastError());
    tracking_position=FALSE;
    if (position_messages!=2 || !IsWindowVisible(child) || !IsWindowVisible(sibling) ||
        !child_geometry(child,parent,0,0,565,258) || GetFocus()!=sibling ||
        GetWindow(parent,GW_CHILD)!=child || GetWindow(child,GW_HWNDNEXT)!=sibling ||
        GetWindow(sibling,GW_HWNDPREV)!=child || GetWindow(sibling,GW_HWNDNEXT))
        ExitProcess(20);
}

void start(void)
{
    HINSTANCE instance=GetModuleHandleW(NULL);
    const WNDCLASSW cls={.lpfnWndProc=window_proc,.hInstance=instance,
                         .lpszClassName=L"Execute child style probe"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND parent=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,7,9,600,300,
                                NULL,NULL,instance,NULL);
    edited_window=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,cls.lpszClassName,L"",WS_POPUP,
                                  0,0,1,1,NULL,NULL,instance,NULL);
    if (!parent || !edited_window || GetParent(edited_window) || IsWindowVisible(edited_window))
        ExitProcess(2);
    HWND sibling=CreateWindowExW(0,cls.lpszClassName,L"",WS_CHILD,2,2,3,3,
                                 parent,NULL,instance,NULL);
    if (!sibling) ExitProcess(12);

    previous_style=(DWORD)GetWindowLongW(edited_window,GWL_STYLE);
    proposed_style=(previous_style&~WS_POPUP)|WS_CHILD;
    amended_style=proposed_style|WS_CLIPCHILDREN;
    committed_style=amended_style|WS_CLIPSIBLINGS;
    SetLastError(0);
    LONG old=SetWindowLongW(edited_window,GWL_STYLE,(LONG)proposed_style);
    if ((DWORD)old!=previous_style) ExitProcess(0x10000|GetLastError());
    if (changing!=1 || changed!=1 || (DWORD)GetWindowLongW(edited_window,GWL_STYLE)!=committed_style)
        ExitProcess(3);

    previous_style=committed_style;
    proposed_style=previous_style|WS_DISABLED;
    amended_style=proposed_style&~WS_CLIPCHILDREN;
    committed_style=amended_style|WS_CLIPSIBLINGS;
    LONG_PTR old_ptr=SetWindowLongPtrW(edited_window,GWL_STYLE,(LONG_PTR)proposed_style);
    if ((DWORD)old_ptr!=previous_style || changing!=2 || changed!=2 ||
        (DWORD)GetWindowLongPtrW(edited_window,GWL_STYLE)!=committed_style)
        ExitProcess(4);

    SetLastError(0);
    HWND old_parent=SetParent(edited_window,parent);
    if (!old_parent && GetLastError()) ExitProcess(0x20000|GetLastError());
    if ((old_parent && old_parent!=GetDesktopWindow()) || GetParent(edited_window)!=parent ||
        IsWindowVisible(edited_window) || (DWORD)GetWindowLongW(edited_window,GWL_STYLE)!=committed_style ||
        !(GetWindowLongW(edited_window,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP) ||
        changing!=2 || changed!=2)
        ExitProcess(7);
    check_hidden_position(edited_window,parent,sibling);
    if (!DestroyWindow(edited_window) || IsWindow(edited_window) || !DestroyWindow(parent))
        ExitProcess(8);
    ExitProcess(42);
}
