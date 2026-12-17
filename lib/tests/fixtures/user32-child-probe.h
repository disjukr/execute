#include "oleacc-probe.h"
#include "imm32-probe.h"

static HWND child_probe_root, child_probe_child, child_probe_leaf;
static UINT child_probe_created, child_probe_removed, child_probe_order;

static LRESULT CALLBACK child_probe_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message==WM_GETOBJECT && (LONG)lparam==OBJID_CLIENT && acc_published && hwnd==child_probe_root)
        return acc_last=acc_result(acc_iid,wparam,(IUnknown *)acc_published);
    if (message == WM_PARENTNOTIFY && hwnd == child_probe_root) {
        if (LOWORD(wparam) == WM_CREATE && (HIWORD(wparam) == 0x201 || HIWORD(wparam) == 0x203)) {
            if (GetDlgCtrlID((HWND)lparam) != HIWORD(wparam) || GetParent((HWND)lparam) != hwnd)
                ExitProcess(210);
            child_probe_created++;
        } else if (LOWORD(wparam) == WM_DESTROY && HIWORD(wparam) == 0x203) {
            if (!IsWindow((HWND)lparam)) ExitProcess(211);
            child_probe_removed++;
        }
    }
    UINT node = hwnd == child_probe_root ? 1 : hwnd == child_probe_child ? 2 : hwnd == child_probe_leaf ? 3 : 0;
    if (node && (message == WM_DESTROY || message == WM_NCDESTROY))
        child_probe_order = 10 * child_probe_order + (message == WM_DESTROY ? node : node + 3);
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static void check_production_child_windows(void)
{
    const HINSTANCE module=GetModuleHandleW(NULL);
    WNDCLASSW with_menu={.lpfnWndProc=DefWindowProcW,.hInstance=module,
        .lpszMenuName=MAKEINTRESOURCEW(207),.lpszClassName=L"Execute Class Menu"};
    const ATOM menu_atom=RegisterClassW(&with_menu);
    if (!menu_atom) ExitProcess(114);
    HWND first=CreateWindowExW(0,with_menu.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,160,90,NULL,NULL,module,NULL);
    HWND second=CreateWindowExW(0,MAKEINTRESOURCEW(menu_atom),L"",WS_OVERLAPPEDWINDOW,0,0,160,90,NULL,NULL,module,NULL);
    HMENU a=GetMenu(first),b=GetMenu(second);
    if (!first || !second || !a || !b || a==b || !GetSubMenu(a,0) || !GetSubMenu(b,0) ||
        EnableMenuItem(GetSubMenu(a,0),208,MF_BYCOMMAND|MF_GRAYED)!=MF_ENABLED ||
        !DestroyWindow(first) || EnableMenuItem(GetSubMenu(b,0),208,MF_BYCOMMAND|MF_ENABLED)!=MF_ENABLED ||
        !DestroyWindow(second)) ExitProcess(115);
    static const WCHAR name[] = L"Execute Child Surface Probe";
    WNDCLASSW cls = {.lpfnWndProc = child_probe_proc, .lpszClassName = name};
    ATOM atom = RegisterClassW(&cls);
    if (!atom) ExitProcess(212);
    const WCHAR *class_id = MAKEINTRESOURCEW(atom);
    child_probe_root = CreateWindowExW(0, class_id, name, WS_POPUP | WS_CAPTION, 60, 70, 120, 120,
        NULL, NULL, NULL, NULL);
    child_probe_child = CreateWindowExW(WS_EX_CONTROLPARENT, class_id, name,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP, 12, 15, 38, 40, child_probe_root,
        (HMENU)(UINT_PTR)0x201, NULL, NULL);
    child_probe_leaf = CreateWindowExW(WS_EX_NOPARENTNOTIFY, class_id, name,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP, 3, 4, 20, 20, child_probe_child,
        (HMENU)(UINT_PTR)0x202, NULL, NULL);
    HWND temporary = CreateWindowExW(0, class_id, name, WS_CHILD, 16, 19, 20, 20, child_probe_root,
        (HMENU)(UINT_PTR)0x203, NULL, NULL);
    WCHAR actual[ARRAYSIZE(name)];
    POINT hit={18,21};
    if (RealGetWindowClassW(child_probe_leaf,actual,ARRAYSIZE(actual))!=ARRAYSIZE(name)-1 ||
        lstrcmpW(actual,name) || ChildWindowFromPoint(child_probe_root,hit)!=temporary ||
        ChildWindowFromPointEx(child_probe_root,hit,CWP_SKIPINVISIBLE)!=child_probe_child ||
        RealChildWindowFromPoint(child_probe_root,hit)!=child_probe_child ||
        ChildWindowFromPoint(child_probe_child,(POINT){6,6})!=child_probe_leaf ||
        ChildWindowFromPoint(child_probe_root,(POINT){1,1})!=child_probe_root ||
        ChildWindowFromPoint(child_probe_root,(POINT){-1,1})) ExitProcess(216);
    if (!child_probe_root || !child_probe_child || !child_probe_leaf || !temporary ||
        child_probe_created != 2 || GetDlgItem(child_probe_root, 0x201) != child_probe_child ||
        GetDlgItem(child_probe_child, 0x202) != child_probe_leaf ||
        GetParent(child_probe_leaf) != child_probe_child || !IsChild(child_probe_root, child_probe_leaf) ||
        !DestroyWindow(temporary) || child_probe_removed != 1)
        ExitProcess(213);
    RECT rect;
    POINT corner = {3, 4};
    if (!ClientToScreen(child_probe_child, &corner) || !GetWindowRect(child_probe_leaf, &rect) ||
        rect.left != corner.x || rect.top != corner.y || rect.right - rect.left != 20 ||
        rect.bottom - rect.top != 20 || IsWindowVisible(child_probe_leaf))
        ExitProcess(214);
    ShowWindow(child_probe_root, SW_SHOWNA);
    if (!SetWindowPos(child_probe_root,NULL,113,84,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE) ||
        ChildWindowFromPoint(child_probe_root,hit)!=child_probe_child) ExitProcess(217);
    check_oleacc(child_probe_root,child_probe_child,name);
    check_imm_context(child_probe_root,child_probe_child);
    if (!IsWindowVisible(child_probe_leaf) || !DestroyWindow(child_probe_root) ||
        IsWindow(child_probe_child) || IsWindow(child_probe_leaf) || child_probe_order != 123654)
        ExitProcess(215);
}
