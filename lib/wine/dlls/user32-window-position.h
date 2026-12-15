/* The compact subset of Wine win32u/window.c NtUserSetWindowPos
 * and NtUserMoveWindow. The host has no z-order or activation transaction. */
#ifndef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
#endif

#define WINDOW_POSITION_REQUIRED (SWP_NOACTIVATE|SWP_NOZORDER)
#define WINDOW_POSITION_ALLOWED (WINDOW_POSITION_REQUIRED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOSENDCHANGING|SWP_NOREDRAW|SWP_SHOWWINDOW|SWP_NOCOPYBITS)
#define WINDOW_POSITION_NOCLIENTSIZE 0x0800
#define WINDOW_POSITION_NOCLIENTMOVE 0x1000

/* The caller supplies an outer rectangle in screen coordinates. Both forms
 * of WM_NCCALCSIZE start with that rectangle. The default procedure keeps
 * the same insets as GUI_RECORD_WINDOW_FRAME, and the application can give
 * any part of those insets back to its client. */
static LRESULT default_nc_calc_size(HWND hwnd,RECT *rect)
{
    if (!rect) return 0;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const int border=(style&WS_THICKFRAME) ? GUEST_FRAME_THICKNESS : 0;
    rect->left+=border; rect->right-=border;
    rect->top+=border; rect->bottom-=border;
    if ((style&WS_CAPTION)==WS_CAPTION) rect->top+=GUEST_FRAME_CAPTION;
    if ((style&WS_CAPTION) && !(style&WS_CHILD) && GetMenu(hwnd)) rect->top+=GUEST_FRAME_MENU;
    if (rect->right<rect->left) rect->right=rect->left;
    if (rect->bottom<rect->top) rect->bottom=rect->top;
    return 0;
}

#ifndef EXECUTE_USER32_CHILD_POSITION_FIXTURE
static BOOL calculate_frame(HWND hwnd,WNDPROC proc,const RECT *outer,const WINDOWPOS *pos,
                            unsigned *geometry,BOOL *client_move,BOOL *client_resize)
{
    RECT old;
    POINT origin={0};
    if (!GetClientRect(hwnd,&old) || !ClientToScreen(hwnd,&origin)) return FALSE;
    const RECT next={geometry[0],geometry[1],geometry[0]+geometry[2],geometry[1]+geometry[3]};
    WINDOWPOS copy;
    NCCALCSIZE_PARAMS params={.rgrc={next,*outer,
        {origin.x,origin.y,origin.x+old.right,origin.y+old.bottom}}};
    if (pos) {
        copy=*pos;
        params.lppos=&copy;
        CallWindowProcW(proc,hwnd,WM_NCCALCSIZE,TRUE,(LPARAM)&params);
    } else CallWindowProcW(proc,hwnd,WM_NCCALCSIZE,FALSE,(LPARAM)&params.rgrc[0]);
    const RECT client=params.rgrc[0];
    if (client.left<next.left || client.top<next.top || client.right>next.right ||
        client.bottom>next.bottom || client.right<=client.left || client.bottom<=client.top) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    *client_move=client.left!=origin.x || client.top!=origin.y;
    *client_resize=client.right-client.left!=old.right || client.bottom-client.top!=old.bottom;
    geometry[4]=client.left-next.left;
    geometry[5]=client.top-next.top;
    geometry[6]=next.right-client.right;
    geometry[7]=next.bottom-client.bottom;
    return TRUE;
}

/* No WM_WINDOWPOSCHANGED or WM_SIZE before WM_CREATE. Skip the transaction
 * entirely when the default frame already matches the initial DC. */
static BOOL create_window_frame(HWND hwnd,WNDPROC proc,HDC dc)
{
    RECT outer;
    if (!GetWindowRect(hwnd,&outer)) return FALSE;
    unsigned geometry[8]={outer.left,outer.top,outer.right-outer.left,outer.bottom-outer.top};
    BOOL move,resize;
    if (!calculate_frame(hwnd,proc,&outer,NULL,geometry,&move,&resize)) return FALSE;
    if (!move && !resize) return TRUE;
    unsigned checked[8];
    for (int i=0;i<8;i++) checked[i]=geometry[i];
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,WINDOW_POSITION_VALIDATE_FRAME,checked)) return FALSE;
    if (resize && !DisplayResizeDC(dc,checked[2],checked[3])) return FALSE;
    return GuiRequest(hwnd,GUI_WINDOW_POSITION,WINDOW_POSITION_COMMIT_FRAME,geometry);
}

static BOOL hide_at_bottom(HWND after,UINT flags)
{
    /* Hiding a child never activates it. The server verifies the parent
     * and moves the HWND to the bottom of that sibling list atomically. */
    return after==HWND_BOTTOM && (flags&SWP_HIDEWINDOW) &&
        !(flags&~(SWP_HIDEWINDOW|SWP_NOACTIVATE|SWP_NOSENDCHANGING|SWP_NOMOVE|SWP_NOSIZE|SWP_NOREDRAW));
}

static BOOL show_at_edge(HWND after,UINT flags)
{
    return (after==HWND_TOP || after==HWND_BOTTOM) && (flags&SWP_SHOWWINDOW) && !(flags&SWP_NOZORDER) &&
           !(flags&~WINDOW_POSITION_ALLOWED);
}

static BOOL position_flags_supported(HWND hwnd,HWND after,UINT flags)
{
    if (hide_at_bottom(after,flags) || show_at_edge(after,flags)) return TRUE;
    if ((flags&(SWP_NOZORDER|SWP_SHOWWINDOW|SWP_NOACTIVATE))==(SWP_NOZORDER|SWP_SHOWWINDOW) &&
        !(flags&~WINDOW_POSITION_ALLOWED))
        return (GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD;
    if ((flags&SWP_FRAMECHANGED) && (GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD)) return FALSE;
    return (flags&WINDOW_POSITION_REQUIRED)==WINDOW_POSITION_REQUIRED &&
           !(flags&~(WINDOW_POSITION_ALLOWED|SWP_FRAMECHANGED));
}

static BOOL set_window_position(HWND hwnd,HWND after,INT x,INT y,INT cx,INT cy,UINT flags)
{
    if (!position_flags_supported(hwnd,after,flags)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!hwnd || (UINT_PTR)hwnd>UINT32_MAX || GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId() ||
        !DisplayWindowDC(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    WNDPROC proc=window_procedure(hwnd);
    if (!proc) return FALSE;
    WINDOWPOS pos={hwnd,after,x,y,cx,cy,flags};
    if (!(flags&SWP_NOSENDCHANGING)) CallWindowProcW(proc,hwnd,WM_WINDOWPOSCHANGING,0,(LPARAM)&pos);
    if (pos.hwnd!=hwnd || !position_flags_supported(hwnd,pos.hwndInsertAfter,pos.flags)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    RECT outer;
    if (!GetWindowRect(hwnd,&outer)) return FALSE;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    if (style&WS_CHILD) {
        POINT first={outer.left,outer.top},last={outer.right,outer.bottom};
        const HWND parent=GetParent(hwnd);
        if (!parent || !ScreenToClient(parent,&first) || !ScreenToClient(parent,&last)) return FALSE;
        outer=(RECT){first.x,first.y,last.x,last.y};
    }
    if (pos.flags&SWP_NOMOVE) { pos.x=outer.left; pos.y=outer.top; }
    if (pos.flags&SWP_NOSIZE) { pos.cx=outer.right-outer.left; pos.cy=outer.bottom-outer.top; }
    const BOOL move=pos.x!=outer.left || pos.y!=outer.top;
    const BOOL resize=pos.cx!=outer.right-outer.left || pos.cy!=outer.bottom-outer.top;
    const BOOL hide=hide_at_bottom(pos.hwndInsertAfter,pos.flags);
    const BOOL reorder=show_at_edge(pos.hwndInsertAfter,pos.flags);
    const BOOL bottom=reorder && pos.hwndInsertAfter==HWND_BOTTOM;
    if (!hide && resize && (pos.flags&SWP_NOREDRAW) && (GetWindowLongW(hwnd,GWL_STYLE)&WS_VISIBLE)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    BOOL client_move=move,client_resize=resize;
    const BOOL frame=(pos.flags&SWP_FRAMECHANGED) ||
        (resize && !(style&WS_CHILD) && (style&(WS_CAPTION|WS_THICKFRAME)));
    unsigned commit[8]={pos.x,pos.y,pos.cx,pos.cy},geometry[8];
    if (frame) {
        if (pos.x<SHRT_MIN || pos.x>SHRT_MAX || pos.y<SHRT_MIN || pos.y>SHRT_MAX ||
            (UINT)pos.cx>8192 || (UINT)pos.cy>8192) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        proc=window_procedure(hwnd);
        if (!proc || !calculate_frame(hwnd,proc,&outer,&pos,commit,&client_move,&client_resize)) return FALSE;
    }
    for (int i=0;i<8;i++) geometry[i]=commit[i];
    const UINT validate=frame ? WINDOW_POSITION_VALIDATE_FRAME :
                        hide ? WINDOW_POSITION_VALIDATE_HIDE_BOTTOM :
                        bottom ? WINDOW_POSITION_VALIDATE_SHOW_BOTTOM :
                        reorder ? WINDOW_POSITION_VALIDATE_SHOW_TOP : WINDOW_POSITION_VALIDATE;
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,validate,geometry)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    const BOOL show=(pos.flags&SWP_SHOWWINDOW) && !(GetWindowLongW(hwnd,GWL_STYLE)&WS_VISIBLE);
    if (!move && !resize && !hide && !show && !reorder && !frame) return TRUE;
    /* Keep the existing backing while the hidden client is empty. A later
     * nonempty resize replaces it before the next presentation. */
    if (client_resize && geometry[2] && geometry[3] &&
        !DisplayResizeDC(DisplayWindowDC(hwnd),geometry[2],geometry[3])) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    /* The owning guest thread holds the only drawing context for this
     * surface. No application callback runs between validation and commit. */
    const UINT action=frame ? WINDOW_POSITION_COMMIT_FRAME :
                      hide ? WINDOW_POSITION_COMMIT_HIDE_BOTTOM :
                      bottom ? WINDOW_POSITION_COMMIT_SHOW_BOTTOM :
                      reorder ? WINDOW_POSITION_COMMIT_SHOW_TOP : WINDOW_POSITION_COMMIT;
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,action,commit)) return FALSE;
    /* SetWindowPos changes visibility without ShowWindow's activation or
     * WM_SHOWWINDOW. WM_WINDOWPOSCHANGED observes the new visibility. */
    if (show && !reorder && !GuiRequest(hwnd,GUI_SHOW,0,NULL)) return FALSE;
    /* Wine win32u/window.c activates the child by notification, without
     * switching the foreground window or moving keyboard focus. */
    if (!bottom && (reorder || show) && !(pos.flags&SWP_NOACTIVATE)) {
        proc=window_procedure(hwnd);
        if (proc) CallWindowProcW(proc,hwnd,WM_CHILDACTIVATE,0,0);
        if (!IsWindow(hwnd)) return TRUE;
    }
    if (!move) pos.flags|=SWP_NOMOVE;
    if (!resize) pos.flags|=SWP_NOSIZE;
    if (!client_move) pos.flags|=WINDOW_POSITION_NOCLIENTMOVE;
    if (!client_resize) pos.flags|=WINDOW_POSITION_NOCLIENTSIZE;
    if ((client_resize || show || (pos.flags&(SWP_NOCOPYBITS|SWP_FRAMECHANGED))) && !hide && !(pos.flags&SWP_NOREDRAW))
        InvalidateRect(hwnd,NULL,FALSE);
    proc=window_procedure(hwnd);
    if (proc) CallWindowProcW(proc,hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&pos);
    return TRUE;
}

BOOL WINAPI SetWindowPos(HWND hwnd,HWND after,INT x,INT y,INT cx,INT cy,UINT flags)
{
    /* Like Wine's WM_WINE_SETWINDOWPOS, let the owning thread run both
     * callbacks and resize its DC. Pack values instead of sending a pointer. */
    DWORD pid=0,tid=GetWindowThreadProcessId(hwnd,&pid);
    if (tid && tid!=GetCurrentThreadId() && pid==GetCurrentProcessId() &&
        (flags&WINDOW_POSITION_REQUIRED)==WINDOW_POSITION_REQUIRED &&
        !(flags&~WINDOW_POSITION_ALLOWED) && !(flags&SWP_ASYNCWINDOWPOS)) {
        if (flags&SWP_NOMOVE) x=y=0;
        if (flags&SWP_NOSIZE) cx=cy=0;
        if (x<SHRT_MIN || x>SHRT_MAX || y<SHRT_MIN || y>SHRT_MAX ||
            (UINT)cx>USHRT_MAX || (UINT)cy>USHRT_MAX) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        UINT64 geometry=(UINT64)(WORD)x | (UINT64)(WORD)y<<16 | (UINT64)cx<<32 | (UINT64)cy<<48;
        return SendMessageW(hwnd,GUEST_SET_WINDOW_POS_MESSAGE,flags,geometry)!=0;
    }
    return set_window_position(hwnd,after,x,y,cx,cy,flags);
}
#endif

BOOL WINAPI MoveWindow(HWND hwnd,INT x,INT y,INT cx,INT cy,BOOL repaint)
{
    const UINT flags=WINDOW_POSITION_REQUIRED|(repaint ? 0 : SWP_NOREDRAW);
    return SetWindowPos(hwnd,NULL,x,y,cx,cy,flags);
}

#ifndef EXECUTE_USER32_CHILD_POSITION_FIXTURE
static void window_position_changed(HWND hwnd,const WINDOWPOS *pos)
{
    if (pos->hwnd!=hwnd) return;
    WNDPROC proc=window_procedure(hwnd);
    POINT origin={0};
    if (proc && !(pos->flags&WINDOW_POSITION_NOCLIENTMOVE) && ClientToScreen(hwnd,&origin)) {
        const HWND parent=(GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD) ? GetParent(hwnd) : NULL;
        if (!parent || ScreenToClient(parent,&origin))
            CallWindowProcW(proc,hwnd,WM_MOVE,0,MAKELPARAM(origin.x,origin.y));
    }
    RECT rect;
    if (!(pos->flags&WINDOW_POSITION_NOCLIENTSIZE) && (proc=window_procedure(hwnd)) &&
        GetClientRect(hwnd,&rect))
        CallWindowProcW(proc,hwnd,WM_SIZE,(GetWindowLongW(hwnd,GWL_STYLE)&WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                        MAKELPARAM(rect.right,rect.bottom));
}
#endif
