/* Wine server/window.c all_windows_from_point and win32u/window.c
 * window_from_point, using the guest's Z-order and screen coordinates.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static HWND hit_guest_window(HWND hwnd, POINT pt, DWORD tid, UINT depth, UINT *budget)
{
    if (!*budget || !hwnd || !depth) return NULL;
    --*budget;
    RECT bounds;
    if (!GetWindowRect(hwnd,&bounds) || !PtInRect(&bounds,pt)) return NULL;
    DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    if (!(style&WS_VISIBLE) || ((style&(WS_DISABLED|WS_CHILD))==(WS_DISABLED|WS_CHILD))) return NULL;
    const DWORD transparent=WS_EX_LAYERED|WS_EX_TRANSPARENT;
    if ((GetWindowLongW(hwnd,GWL_EXSTYLE)&transparent)==transparent) return NULL;
    if (!(style&(WS_DISABLED|WS_MINIMIZE))) {
        HWND child=GetWindow(hwnd,GW_CHILD);
        POINT local=pt;
        if (child && GetClientRect(hwnd,&bounds) && ScreenToClient(hwnd,&local) && PtInRect(&bounds,local)) {
            while (child && *budget && depth>1) {
                HWND next=GetWindow(child,GW_HWNDNEXT);
                HWND hit=hit_guest_window(child,pt,tid,depth-1,budget);
                if (hit) return hit;
                child=next;
            }
        }
    }
    /* WM_NCHITTEST may hide or destroy a window. Never dispatch across
     * threads and allow transparent siblings to pass the hit down Z-order. */
    DWORD owner=GetWindowThreadProcessId(hwnd,NULL);
    if (!owner) return NULL;
    if (owner!=tid || (style&WS_DISABLED)) return hwnd;
    LRESULT hit=SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(pt.x,pt.y));
    return hit==HTTRANSPARENT || !IsWindow(hwnd) ? NULL : hwnd;
}

HWND WINAPI WindowFromPoint(POINT point)
{
    ULONG count;
    HWND *windows=snapshot_guest_windows(NULL,&count);
    if (!windows) return NULL;
    HWND hit=NULL;
    DWORD tid=GetCurrentThreadId();
    UINT budget=GUEST_WINDOW_SIBLING_LIMIT;
    for (ULONG i=0;i<count && !hit && budget;i++)
        hit=hit_guest_window(windows[i],point,tid,128,&budget);
    HeapFree(GetProcessHeap(),0,windows);
    if (hit) return hit;
    HWND desktop=GetDesktopWindow();
    RECT screen;
    return GetWindowRect(desktop,&screen) && PtInRect(&screen,point) ? desktop : NULL;
}

HWND WINAPI WindowFromPhysicalPoint(POINT point)
{
    return WindowFromPoint(point);
}
