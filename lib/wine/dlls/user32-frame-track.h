/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Pointer-driven portion of Wine win32u/defwnd.c sys_command_size_move.
 * The browser composites full windows. Size and move through SetWindowPos
 * so the server, child surfaces and window procedure see the same bounds. */
static void track_frame(HWND hwnd,UINT command,UINT edge,LPARAM start)
{
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const BOOL moving=command==SC_MOVE;
    RECT initial;
    if ((style&(WS_CHILD|WS_MINIMIZE|WS_MAXIMIZE|WS_DISABLED)) ||
        !(style&WS_VISIBLE) || !GetWindowRect(hwnd,&initial)) return;
    if (moving ? edge!=HTCAPTION : (!(style&WS_THICKFRAME) || edge<WMSZ_LEFT || edge>WMSZ_BOTTOMRIGHT))
        return;
    const BOOL left=edge==WMSZ_LEFT || edge==WMSZ_TOPLEFT || edge==WMSZ_BOTTOMLEFT;
    const BOOL right=edge==WMSZ_RIGHT || edge==WMSZ_TOPRIGHT || edge==WMSZ_BOTTOMRIGHT;
    const BOOL top=edge>=WMSZ_TOP && edge<=WMSZ_TOPRIGHT;
    const BOOL bottom=edge>=WMSZ_BOTTOM;
    const UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|(moving ? SWP_NOSIZE : 0);
    MINMAXINFO limits={.ptMinTrackSize={1,1},.ptMaxTrackSize={32767,32767}};
    if (!moving) {
        limits.ptMaxSize.x=GetSystemMetrics(SM_CXSCREEN);
        limits.ptMaxSize.y=GetSystemMetrics(SM_CYSCREEN);
        SendMessageW(hwnd,WM_GETMINMAXINFO,0,(LPARAM)&limits);
    }
    SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
    SetCapture(hwnd);
    while (GetCapture()==hwnd) {
        MSG msg;
        BOOL ret=GetMessageW(&msg,NULL,0,0);
        if (ret!=TRUE) {
            if (!ret) PostQuitMessage((int)msg.wParam);
            break;
        }
        if (msg.message==WM_LBUTTONUP || msg.message==WM_NCLBUTTONUP ||
            (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN)) break;
        if ((msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) || msg.message==WM_CANCELMODE) {
            SetWindowPos(hwnd,NULL,initial.left,initial.top,initial.right-initial.left,
                         initial.bottom-initial.top,flags);
            break;
        }
        if (msg.message!=WM_MOUSEMOVE) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }
        int dx=msg.pt.x-(SHORT)LOWORD(start),dy=msg.pt.y-(SHORT)HIWORD(start);
        RECT rect=initial;
        if (moving) {
            rect.left+=dx; rect.right+=dx;
            rect.top+=dy; rect.bottom+=dy;
            SendMessageW(hwnd,WM_MOVING,0,(LPARAM)&rect);
        } else {
            int width=initial.right-initial.left+(left ? -dx : dx);
            int height=initial.bottom-initial.top+(top ? -dy : dy);
            width=max(limits.ptMinTrackSize.x,min(limits.ptMaxTrackSize.x,width));
            height=max(limits.ptMinTrackSize.y,min(limits.ptMaxTrackSize.y,height));
            if (left) rect.left=rect.right-width;
            if (right) rect.right=rect.left+width;
            if (top) rect.top=rect.bottom-height;
            if (bottom) rect.bottom=rect.top+height;
            SendMessageW(hwnd,WM_SIZING,edge,(LPARAM)&rect);
        }
        if (GetCapture()!=hwnd) break;
        SetWindowPos(hwnd,NULL,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,flags);
    }
    if (GetCapture()==hwnd) ReleaseCapture();
    if (IsWindow(hwnd)) SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
}
