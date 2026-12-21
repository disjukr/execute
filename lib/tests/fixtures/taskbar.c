#include <windows.h>

static HWND choice;
static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (hwnd==choice && msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (hwnd==choice && msg==WM_LBUTTONUP) SetWindowTextW(GetParent(hwnd),L"Chosen");
    if (msg == WM_CLOSE) ExitProcess(0);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND open_window(LPCWSTR title, DWORD ex_style, HWND owner)
{
    HWND hwnd = CreateWindowExW(ex_style, L"TaskbarFixture", title, WS_POPUP | WS_VISIBLE,
                                0, 0, 120, 80, owner, NULL, NULL, NULL);
    if (!hwnd) ExitProcess(2);
    return hwnd;
}

void start(void)
{
    WNDCLASSW cls = {.lpfnWndProc = window_proc, .lpszClassName = L"TaskbarFixture"};
    if (!RegisterClassW(&cls)) ExitProcess(1);
    HWND main = open_window(L"Main", 0, NULL);
    open_window(L"Owned", 0, main);
    open_window(L"Tool", WS_EX_TOOLWINDOW, NULL);
    open_window(L"Explicit task", WS_EX_APPWINDOW, main);
    HWND popup = open_window(L"No activate", WS_EX_NOACTIVATE, NULL);
    choice=CreateWindowExW(0,L"TaskbarFixture",L"Choice",WS_CHILD|WS_VISIBLE,
                            5,5,100,60,popup,NULL,NULL,NULL);
    if (!choice) ExitProcess(3);
    ShowWindow(popup, SW_HIDE);
    ShowWindow(popup, SW_SHOWNOACTIVATE);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    ExitProcess(0);
}
