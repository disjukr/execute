#include <windows.h>

static unsigned timer_calls;
static UINT timer_msg;

static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (hwnd || msg != WM_APP || wparam != 0xaabbccddeeff0011ull ||
        lparam != (LPARAM)0xfedcba9876543210ull) ExitProcess(20);
    return (LRESULT)0x8957744618421113ull;
}

static void CALLBACK timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD tick)
{
    if (hwnd || msg != timer_msg || id != 0xaabbccddeeff0011ull || tick == 0xffffffff)
        ExitProcess(21);
    ++timer_calls;
}

static void check_callbacks(void)
{
    const WPARAM wparam = 0xaabbccddeeff0011ull;
    const LPARAM lparam = (LPARAM)0xfedcba9876543210ull;
    const LRESULT result = (LRESULT)0x8957744618421113ull;
    if (CallWindowProcA(procedure, NULL, WM_APP, wparam, lparam) != result ||
        CallWindowProcW(procedure, NULL, WM_APP, wparam, lparam) != result ||
        CallWindowProcW(NULL, NULL, WM_APP, wparam, lparam)) ExitProcess(22);

    MSG msg = {.message = WM_TIMER, .wParam = wparam, .lParam = (LPARAM)timer, .time = 0xffffffff};
    timer_msg = WM_TIMER;
    DispatchMessageW(&msg);
    DispatchMessageA(&msg);
    if (timer_calls != 2) ExitProcess(23);
    msg.message = timer_msg = 0x0118; /* WM_SYSTIMER */
    DispatchMessageA(&msg);
    if (timer_calls != 2) ExitProcess(24);
    DispatchMessageW(&msg);
    if (timer_calls != 3) ExitProcess(25);
    msg.message = WM_APP;
    if (DispatchMessageW(&msg) || timer_calls != 3) ExitProcess(26);
}

static void check_rectangles(void)
{
    RECT a, b, out, zero = {0};
    if (!SetRect(&a, 0, 0, 8, 10) || !CopyRect(&out, &a) || !EqualRect(&out, &a) ||
        !PtInRect(&a, (POINT){0, 0}) || !PtInRect(&a, (POINT){7, 9}) ||
        PtInRect(&a, (POINT){8, 0}) || PtInRect(&a, (POINT){0, 10})) ExitProcess(10);
    if (!InflateRect(&a, 2, -1) || !EqualRect(&a, &(RECT){-2, 1, 10, 9})) ExitProcess(11);
    if (!SetRect(&b, 0, 0, 5, 20) || !IntersectRect(&a, &a, &b) ||
        !EqualRect(&a, &(RECT){0, 1, 5, 9})) ExitProcess(12);
    if (IntersectRect(&out, &a, &(RECT){5, 1, 6, 9}) || !EqualRect(&out, &zero) ||
        !IsRectEmpty(&out) || !IsRectEmpty(&(RECT){3, 0, 2, 1})) ExitProcess(13);
    if (!SubtractRect(&out, &a, &(RECT){0, 1, 2, 9}) ||
        !EqualRect(&out, &(RECT){2, 1, 5, 9}) ||
        !SubtractRect(&out, &a, &(RECT){1, 2, 4, 8}) || !EqualRect(&out, &a) ||
        SubtractRect(&out, &a, &a) || !EqualRect(&out, &zero)) ExitProcess(14);
    if (!SetRectEmpty(&a) || !EqualRect(&a, &zero) || CopyRect(&out, NULL) ||
        EqualRect(NULL, &out) || InflateRect(NULL, 1, 2)) ExitProcess(15);
}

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
    check_callbacks();
    check_rectangles();
    ExitProcess(42);
}
