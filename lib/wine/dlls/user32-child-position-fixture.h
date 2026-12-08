/* Same-owner subset of Wine win32u/window.c calc_winpos/set_window_pos.
 * Full nonclient calculation, SWP_FRAMECHANGED, z-order and activation are
 * deliberately not exposed by this separate diagnostic USER32 variant. */
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
#define CHILD_POSITION_REQUIRED (SWP_NOACTIVATE|SWP_NOZORDER)
#define CHILD_POSITION_ALLOWED (CHILD_POSITION_REQUIRED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOSENDCHANGING)
#define CHILD_POSITION_NOCLIENTSIZE 0x0800
#define CHILD_POSITION_NOCLIENTMOVE 0x1000

static BOOL child_position_flags(UINT flags)
{
    return (flags&CHILD_POSITION_REQUIRED)==CHILD_POSITION_REQUIRED && !(flags&~CHILD_POSITION_ALLOWED);
}

static BOOL child_position_query(HWND hwnd,INT data[4])
{
    return GuiRequest(hwnd,GUI_CHILD_POSITION_FIXTURE,CHILD_POSITION_QUERY,(unsigned *)data)!=0;
}

/* Wine DefWindowProc derives WM_MOVE/WM_SIZE from the final client
 * geometry. A subclass can handle WM_WINDOWPOSCHANGED instead. */
static void child_position_default_changed(HWND hwnd,const WINDOWPOS *pos)
{
    INT client[4];
    if (pos->hwnd!=hwnd || !child_position_query(hwnd,client)) return;
    UINT flags=pos->flags;
    WNDPROC proc=window_procedure(hwnd);
    if (proc && !(flags&CHILD_POSITION_NOCLIENTMOVE))
        proc(hwnd,WM_MOVE,0,MAKELPARAM(client[0],client[1]));
    /* WM_MOVE can synchronously reenter or destroy the child. */
    if (!(flags&CHILD_POSITION_NOCLIENTSIZE) && child_position_query(hwnd,client) &&
        (proc=window_procedure(hwnd)))
        proc(hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client[2],client[3]));
}

BOOL WINAPI SetWindowPos(HWND hwnd,HWND after,INT x,INT y,INT cx,INT cy,UINT flags)
{
    INT before[4]={0};
    if (!hwnd || (UINT_PTR)hwnd>UINT32_MAX || !IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (!child_position_flags(flags)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!child_position_query(hwnd,before)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if ((!(flags&SWP_NOMOVE) && (x<SHRT_MIN || x>SHRT_MAX || y<SHRT_MIN || y>SHRT_MAX)) ||
        (!(flags&SWP_NOSIZE) && (cx<1 || cx>4096 || cy<1 || cy>4096))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    WNDPROC proc=window_procedure(hwnd);
    if (!proc || !DisplayWindowDC(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    WINDOWPOS pos={hwnd,after,x,y,cx,cy,flags};
    if (!(flags&SWP_NOSENDCHANGING)) proc(hwnd,WM_WINDOWPOSCHANGING,0,(LPARAM)&pos);
    /* Same-thread callbacks can change positions, swap the procedure or
     * retire this child. Reacquire the current geometry after this call. */
    if (!child_position_flags(pos.flags) || pos.hwnd!=hwnd) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!child_position_query(hwnd,before)) {
        SetLastError(IsWindow(hwnd) ? ERROR_ACCESS_DENIED : ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    const INT moved[4]={
        pos.flags&SWP_NOMOVE ? before[0] : pos.x,
        pos.flags&SWP_NOMOVE ? before[1] : pos.y,
        pos.flags&SWP_NOSIZE ? before[2] : pos.cx,
        pos.flags&SWP_NOSIZE ? before[3] : pos.cy,
    };
    const BOOL move=moved[0]!=before[0] || moved[1]!=before[1];
    const BOOL resize=moved[2]!=before[2] || moved[3]!=before[3];
    if (!move && !resize) return TRUE;
    if (!GuiRequest(hwnd,GUI_CHILD_POSITION_FIXTURE,CHILD_POSITION_VALIDATE,(unsigned *)moved)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const HDC dc=DisplayWindowDC(hwnd);
    if (!dc || (resize && !DisplayResizeDC(dc,moved[2],moved[3]))) {
        SetLastError(dc ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    /* The response came from the only owning server thread. There is
     * no guest callback or external HWND/style mutation between the
     * validation, owning DC resize and commit. A dead endpoint cannot
     * publish a new surface or run another guest callback. */
    if (!GuiRequest(hwnd,GUI_CHILD_POSITION_FIXTURE,CHILD_POSITION_COMMIT,(unsigned *)moved)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    pos.x=moved[0]; pos.y=moved[1]; pos.cx=moved[2]; pos.cy=moved[3];
    if (!move) pos.flags|=SWP_NOMOVE|CHILD_POSITION_NOCLIENTMOVE;
    if (!resize) pos.flags|=SWP_NOSIZE|CHILD_POSITION_NOCLIENTSIZE;
    if (resize) InvalidateRect(hwnd,NULL,FALSE);
    if ((proc=window_procedure(hwnd))) proc(hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&pos);
    return TRUE;
}
