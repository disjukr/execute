/* PE32 window operations use the same server window and queue as the
 * AMD64 version. Enter callbacks on the caller's i386 stack. */
ULONG_PTR WindowStyleLong(HWND,INT,ULONG_PTR,UINT);
LONG WINAPI GetWindowLongW(HWND hwnd,int index)
{
    unsigned v[4];
    if (index==GWL_WNDPROC) return (LONG)window_procedure(hwnd);
    if (index==GWL_USERDATA) return WindowStyleLong(hwnd,index,0,WINDOW_LONG_READ);
    if (!GuiRequest(hwnd,GUI_READ_WINDOW_STYLE,index,v)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (v[0]) SetLastError(v[0]);
    return v[1];
}
LONG WINAPI GetWindowLongA(HWND hwnd,int index)
{
    return GetWindowLongW(hwnd,index);
}
DWORD WINAPI GetClassLongA(HWND hwnd,int index)
{
    DWORD value=GetClassLongW(hwnd,index);
    if (index==GCL_MENUNAME && !IS_INTRESOURCE(value)) {
        int count=lstrlenW((LPCWSTR)value)+1;
        return (DWORD)((LPCWSTR)value+count);
    }
    return value;
}
LONG WINAPI SetWindowLongW(HWND hwnd,int index,LONG value)
{
    if (index==GWL_WNDPROC || index==GWL_USERDATA)
        return WindowStyleLong(hwnd,index,value,index==GWL_WNDPROC ? WINDOW_LONG_SWAP_PROC_W : WINDOW_LONG_WRITE);
    if (index!=GWL_STYLE && index!=GWL_EXSTYLE) { SetLastError(ERROR_INVALID_INDEX); return 0; }
    unsigned v[4];
    UINT op=index==GWL_STYLE ? GUI_PREPARE_WINDOW_STYLE : GUI_PREPARE_WINDOW_EXSTYLE;
    if (!GuiRequest(hwnd,op,index,v)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (v[0]) { SetLastError(v[0]); return 0; }
    STYLESTRUCT style={v[1],value};
    SendMessageW(hwnd,WM_STYLECHANGING,index,(LPARAM)&style);
    op=index==GWL_STYLE ? GUI_WRITE_WINDOW_STYLE : GUI_WRITE_WINDOW_EXSTYLE;
    if (!GuiRequest(hwnd,op,style.styleNew,v)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (v[0]) { SetLastError(v[0]); return 0; }
    style=(STYLESTRUCT){v[1],v[2]};
    SendMessageW(hwnd,WM_STYLECHANGED,index,(LPARAM)&style);
    return v[1];
}
LONG WINAPI SetWindowLongA(HWND hwnd,int index,LONG value)
{
    return SetWindowLongW(hwnd,index,value);
}
INT GuestMapWindowPoints(HWND,HWND,POINT *,UINT);
INT WINAPI MapWindowPoints(HWND from,HWND to,POINT *points,UINT count)
{
    return GuestMapWindowPoints(from,to,points,count);
}
BOOL WINAPI ClientToScreen(HWND hwnd,POINT *p)
{
    unsigned v[4];
    if (!p || !GuiRequest(hwnd,GUI_READ_WINDOW_GEOMETRY,WINDOW_GEOMETRY_CLIENT_ORIGIN,v)) return FALSE;
    p->x+=v[0]; p->y+=v[1];
    return TRUE;
}
BOOL WINAPI ScreenToClient(HWND hwnd,POINT *p)
{
    POINT origin={0};
    if (!p || !ClientToScreen(hwnd,&origin)) return FALSE;
    p->x-=origin.x; p->y-=origin.y;
    return TRUE;
}
BOOL WINAPI SetForegroundWindow(HWND hwnd)
{
    unsigned v[4];
    if (!GuiRequest(hwnd,GUI_SET_FOREGROUND_WINDOW,0,v)) return FALSE;
    notify_activation32(hwnd,v);
    return TRUE;
}
HWND WINAPI SetFocus(HWND hwnd)
{
    unsigned v[4];
    if (!GuiRequest(hwnd,GUI_CHANGE_FOCUS,FOCUS_COMMIT,v)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    if (v[0]) { SetLastError(v[0]); return NULL; }
    if (!v[2]) return NULL;
    HWND prev=(HWND)v[1];
    if (prev!=hwnd) {
        if (prev && GuiRequest(prev,GUI_CHANGE_FOCUS,FOCUS_NOTIFY_PREVIOUS,v))
            SendMessageW(prev,WM_KILLFOCUS,(WPARAM)hwnd,0);
        if (hwnd && GuiRequest(hwnd,GUI_CHANGE_FOCUS,FOCUS_NOTIFY_CURRENT,v))
            SendMessageW(hwnd,WM_SETFOCUS,(WPARAM)prev,0);
    }
    return prev;
}
BOOL WINAPI UpdateWindow(HWND hwnd)
{
    unsigned v[4];
    if (!hwnd || !GuiRequest(hwnd,GUI_WINDOW_UPDATE_FLAGS,0,v)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (v[0]) SendMessageW(hwnd,WM_PAINT,0,0);
    return TRUE;
}
