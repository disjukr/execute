/* The caller supplies screen coordinates at creation. During SetWindowPos
 * a child uses the parent's client coordinates instead. Both forms
 * of WM_NCCALCSIZE start with that rectangle. The default procedure keeps
 * the same insets as GUI_RECORD_WINDOW_FRAME, and the application can give
 * any part of those insets back to its client. */
static LRESULT default_nc_calc_size(HWND hwnd,RECT *rect)
{
    if (!rect) return 0;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const int border=GUEST_FRAME_BORDER(style);
    rect->left+=border; rect->right-=border;
    rect->top+=border; rect->bottom-=border;
    rect->top+=GUEST_CAPTION_INSET(style);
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
    const BOOL child=(GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD;
    if (child && pos && !ScreenToClient(GetParent(hwnd),&origin)) return FALSE;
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
        client.bottom>next.bottom || client.right<client.left || client.bottom<client.top ||
        (!child && (client.right==client.left || client.bottom==client.top))) {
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
#endif
