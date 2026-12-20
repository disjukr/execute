/* The caller supplies screen coordinates at creation. During SetWindowPos
 * a child uses the parent's client coordinates instead. Both forms
 * of WM_NCCALCSIZE start with that rectangle. The default procedure keeps
 * the same insets as GUI_RECORD_WINDOW_FRAME, and the application can give
 * any part of those insets back to its client. */
static LRESULT default_nc_calc_size(HWND hwnd,RECT *rect)
{
    if (!rect) return 0;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const int border=GUEST_FRAME_BORDER(style)+GUEST_CHILD_STATIC_EDGE(style,GetWindowLongW(hwnd,GWL_EXSTYLE));
    rect->left+=border; rect->right-=border;
    rect->top+=border; rect->bottom-=border;
    rect->top+=GUEST_CAPTION_INSET(style);
    if ((style&WS_CAPTION) && !(style&WS_CHILD) && GetMenu(hwnd)) rect->top+=GUEST_FRAME_MENU;
    if (rect->right<rect->left) rect->right=rect->left;
    if (rect->bottom<rect->top) rect->bottom=rect->top;
    return 0;
}

#ifndef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
#endif

#ifndef EXECUTE_USER32_CHILD_POSITION_FIXTURE
static BOOL calculate_frame(HWND hwnd,WNDPROC proc,const RECT *outer,const WINDOWPOS *pos,
                            unsigned *geometry,BOOL *client_move,BOOL *client_resize)
{
    RECT old;
    POINT origin={0};
    if (!GetClientRect(hwnd,&old) || !ClientToScreen(hwnd,&origin)) return FALSE;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const BOOL child=(style&(WS_CHILD|WS_POPUP))==WS_CHILD;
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
    /* A placeholder control can be smaller than its nonclient edges.
     * Windows preserves the client origin and both insets even at 0 x 0. */
    const int edge=child && (client.left==client.right || client.top==client.bottom)
        ? GUEST_CHILD_STATIC_EDGE(style,GetWindowLongW(hwnd,GWL_EXSTYLE)) : 0;
    const BOOL narrow=edge && client.left==next.left+edge && client.right==client.left && geometry[2]<2*edge;
    const BOOL short_height=edge && client.top==next.top+edge && client.bottom==client.top && geometry[3]<2*edge;
    if (client.left<next.left || client.top<next.top || (client.right>next.right && !narrow) ||
        (client.bottom>next.bottom && !short_height) || client.right<client.left || client.bottom<client.top) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    *client_move=client.left!=origin.x || client.top!=origin.y;
    *client_resize=client.right-client.left!=old.right || client.bottom-client.top!=old.bottom;
    geometry[4]=client.left-next.left;
    geometry[5]=client.top-next.top;
    geometry[6]=narrow ? edge : next.right-client.right;
    geometry[7]=short_height ? edge : next.bottom-client.bottom;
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
    /* The initial WM_NCCALCSIZE uses screen coordinates. The server stores
     * the result for a child relative to its parent's client origin. */
    if ((GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD) {
        POINT origin={outer.left,outer.top};
        if (!ScreenToClient(GetParent(hwnd),&origin)) return FALSE;
        geometry[0]=origin.x;
        geometry[1]=origin.y;
    }
    unsigned checked[8];
    for (int i=0;i<8;i++) checked[i]=geometry[i];
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,WINDOW_POSITION_VALIDATE_FRAME,checked)) return FALSE;
    if (resize && checked[2] && checked[3] && !DisplayResizeDC(dc,checked[2],checked[3])) return FALSE;
    return GuiRequest(hwnd,GUI_WINDOW_POSITION,WINDOW_POSITION_COMMIT_FRAME,geometry);
}
#endif
