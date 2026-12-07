#include <windows.h>

void start(void)
{
    RECT empty = {4, 8, 4, 12}, a = {-5, 2, 10, 9}, b = {3, -4, 18, 25}, out;
    if (UnionRect(NULL, &a, &b) || UnionRect(&out, &empty, &empty) ||
        out.left || out.top || out.right || out.bottom) ExitProcess(1);
    if (!UnionRect(&out, &a, &empty) || out.left != -5 || out.top != 2 ||
        out.right != 10 || out.bottom != 9) ExitProcess(2);
    if (!UnionRect(&a, &a, &b) || a.left != -5 || a.top != -4 ||
        a.right != 18 || a.bottom != 25) ExitProcess(3);
    if (OffsetRect(NULL, 1, 2) || !OffsetRect(&a, -3, 4) ||
        a.left != -8 || a.top != 0 || a.right != 15 || a.bottom != 29) ExitProcess(6);

    HMENU parent = CreatePopupMenu(), child = CreatePopupMenu();
    if (!parent || !child || !AppendMenuW(child, MF_STRING, 7, L"Nested") ||
        !AppendMenuW(parent, MF_STRING, 42, L"Plain") ||
        !AppendMenuW(parent, MF_POPUP, (UINT_PTR)child, L"Submenu") ||
        !AppendMenuW(parent, MF_STRING, 15, L"After")) ExitProcess(4);
    if (GetMenuItemID(parent, 0) != 42 || GetMenuItemID(parent, 1) != (UINT)-1 ||
        GetMenuItemID(parent, 2) != 15 || GetMenuItemID(parent, 3) != (UINT)-1 ||
        GetMenuItemID(parent, -1) != (UINT)-1 || GetMenuItemID(NULL, 0) != (UINT)-1 ||
        GetMenuItemID(child, 0) != 7 || !DestroyMenu(parent)) ExitProcess(5);
    ExitProcess(42);
}
