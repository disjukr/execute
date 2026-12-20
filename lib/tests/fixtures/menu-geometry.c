/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>

static HMENU bar;
static BOOL opened;
static LONG delta;

static void check_layout(HWND w)
{
    MENUBARINFO all={.cbSize=sizeof(all)},first=all,second=all;
    RECT client,a,b;
    POINT point={0};
    if (!GetMenuBarInfo(w,OBJID_MENU,0,&all) || all.hMenu!=bar || all.hwndMenu ||
        !GetMenuBarInfo(w,OBJID_MENU,1,&first) || first.hMenu!=bar ||
        !GetMenuBarInfo(w,OBJID_MENU,2,&second) || second.hMenu!=bar) ExitProcess(11);
    if (!GetMenuItemRect(w,bar,0,&a) || !GetMenuItemRect(w,bar,1,&b) ||
        !EqualRect(&a,&first.rcBar) || !EqualRect(&b,&second.rcBar) ||
        IsRectEmpty(&a) || a.left!=all.rcBar.left || a.right!=b.left || b.right>all.rcBar.right) ExitProcess(12);
    if (!GetClientRect(w,&client) || !ClientToScreen(w,&point) ||
        all.rcBar.left!=point.x || all.rcBar.right!=point.x+client.right ||
        all.rcBar.bottom!=point.y || all.rcBar.bottom-all.rcBar.top!=19 ||
        all.rcBar.top!=a.top || a.bottom!=all.rcBar.bottom) ExitProcess(13);
    delta=b.right-b.left-(a.right-a.left);
    if (delta<=0 || all.fFocused || all.fBarFocused || first.fFocused) ExitProcess(14);
}

static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_TIMER) {
        MENUBARINFO first={.cbSize=sizeof(first)},second=first;
        if (!GetMenuBarInfo(w,OBJID_MENU,1,&first)) ExitProcess(20);
        if (first.fBarFocused && first.fFocused) {
            if (!GetMenuBarInfo(w,OBJID_MENU,2,&second) || !second.fBarFocused || second.fFocused)
                ExitProcess(21);
            KillTimer(w,1);
            opened=TRUE;
            SetWindowTextW(w,L"Menu open");
        }
        return 0;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==42) {
        if (!opened) ExitProcess(22);
#ifdef _WIN64
        HMENU empty=CreateMenu();
        MENUBARINFO info={.cbSize=sizeof(info)};
        if (!SetMenu(w,empty) || !GetMenuBarInfo(w,OBJID_MENU,0,&info) ||
            info.hMenu!=empty || !IsRectEmpty(&info.rcBar)) ExitProcess(23);
        if (!DestroyMenu(bar)) ExitProcess(24);
#endif
        DestroyWindow(w);
        ExitProcess(42);
    }
    return DefWindowProcW(w,msg,wp,lp);
}

void start(void)
{
    WNDCLASSW wc={.lpfnWndProc=proc,.lpszClassName=L"MenuGeometry",.hInstance=GetModuleHandleW(NULL)};
    HMENU child=CreatePopupMenu();
    bar=CreateMenu();
    if (!bar || !child || !AppendMenuW(child,0,42,L"Finish")) ExitProcess(1);
    if (!AppendMenuW(bar,MF_POPUP,(UINT_PTR)child,L"&File") ||
        !AppendMenuW(bar,0,31,L"Longer menu label")) ExitProcess(30);
    if (!RegisterClassW(&wc)) ExitProcess(31);
    HWND w=CreateWindowExW(0,wc.lpszClassName,L"Starting",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        60,45,380,210,NULL,bar,wc.hInstance,NULL);
    if (!w) ExitProcess(2);
    if (GetMenu(w)!=bar) ExitProcess(32);
    MENUBARINFO info={.cbSize=sizeof(info)};
    if (GetMenuBarInfo(w,OBJID_MENU,-1,&info) || GetMenuBarInfo(w,OBJID_MENU,3,&info) ||
        GetMenuBarInfo(w,OBJID_CLIENT,0,&info) || GetLastError()!=ERROR_INVALID_MENU_HANDLE) ExitProcess(3);
    info.cbSize--;
    if (GetMenuBarInfo(w,OBJID_MENU,1,&info) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(4);
    info.cbSize=sizeof(info);
    if (!GetMenuBarInfo(w,OBJID_SYSMENU,0,&info) || GetMenuItemCount(info.hMenu)!=1 ||
        GetSubMenu(info.hMenu,0)!=GetSystemMenu(w,FALSE) || IsRectEmpty(&info.rcBar) ||
        GetMenuBarInfo(w,OBJID_SYSMENU,2,&info)) ExitProcess(5);
    if (GetSystemMenu(w,TRUE) || !GetMenuBarInfo(w,OBJID_SYSMENU,1,&info) ||
        GetSubMenu(info.hMenu,0)!=GetSystemMenu(w,FALSE)) ExitProcess(33);
    check_layout(w);
    LONG before=delta;
    if (!SetWindowPos(w,NULL,110,75,490,275,SWP_NOZORDER|SWP_NOACTIVATE)) ExitProcess(6);
    check_layout(w);
    if (delta!=before || !SetTimer(w,1,80,NULL)) ExitProcess(7);
    SetWindowTextW(w,L"Menu geometry");
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(8);
}
