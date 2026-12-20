/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* GetMenuBarInfo counts menu entries from one. GetMenuItemRect uses the
 * zero-based positions in the same list. Rectangles are in screen pixels. */
static HMENU system_menu_bar(HWND hwnd)
{
    HMENU popup=GetSystemMenu(hwnd,FALSE);
    if (!popup) return NULL;
    struct display_menu *system=(struct display_menu *)popup;
    if (!system->system_peer) {
        HMENU bar=CreateMenu();
        if (!bar) return NULL;
        if (!AppendMenuW(bar,MF_POPUP,(UINT_PTR)popup,L"")) {
            DestroyMenu(bar);
            return NULL;
        }
        system->system_peer=(struct display_menu *)bar;
        system->system_peer->system_peer=system;
    }
    return (HMENU)system->system_peer;
}

static BOOL menu_bar_geometry(HWND hwnd,UINT item,RECT *rect,unsigned *focus)
{
    POINT origin={0};
    RECT client;
    if (!GetClientRect(hwnd,&client) || !ClientToScreen(hwnd,&origin)) return FALSE;
    unsigned fields[3]={client.right-client.left};
    if (!GuiRequest(hwnd,GUI_MENU_GEOMETRY,item,fields)) return FALSE;
    *rect=(RECT){origin.x+(LONG)fields[0],origin.y-GUEST_FRAME_MENU,
                 origin.x+(LONG)fields[1],origin.y};
    *focus=fields[2];
    return TRUE;
}

BOOL WINAPI GetMenuItemRect(HWND hwnd,HMENU handle,UINT index,RECT *rect)
{
    if (!rect || !checked_menu(handle)) return FALSE;
    SetRectEmpty(rect);
    if (!hwnd || index>INT_MAX || !find_item(handle,index,MF_BYPOSITION)) return FALSE;
    unsigned focus;
    if (GetMenu(hwnd)==handle) return menu_bar_geometry(hwnd,index+1,rect,&focus);
    return FALSE;
}

BOOL WINAPI GetMenuBarInfo(HWND hwnd,LONG object,LONG item,PMENUBARINFO info)
{
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    HMENU handle;
    if (object==OBJID_MENU) handle=GetMenu(hwnd);
    else if (object==OBJID_SYSMENU) handle=system_menu_bar(hwnd);
    else {
        if (object==OBJID_CLIENT) SetLastError(ERROR_INVALID_MENU_HANDLE);
        return FALSE;
    }
    if (!handle) return FALSE;
    if (!info || info->cbSize!=sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    int count=GetMenuItemCount(handle);
    if (item<0 || item>count) return FALSE;

    MENUBARINFO result={.cbSize=sizeof(result),.hMenu=handle};
    if (object==OBJID_SYSMENU) {
        RECT window;
        if (!GetWindowRect(hwnd,&window)) return FALSE;
        DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
        int border=GUEST_FRAME_BORDER(style);
        int size=max(GUEST_CAPTION_INSET(style)-1,0);
        LONG x=window.left+border,y=window.top+border;
        if (GetWindowLongW(hwnd,GWL_EXSTYLE)&WS_EX_LAYOUTRTL) x=window.right-border-size;
        result.rcBar=(RECT){x,y,x+size,y+size};
    } else if (count) {
        unsigned focus=0;
        if (!menu_bar_geometry(hwnd,item,&result.rcBar,&focus)) return FALSE;
        result.fBarFocused=!!(focus&1);
        result.fFocused=!!(focus&2);
    }
    *info=result;
    return TRUE;
}
