#include <windows.h>

static LRESULT CALLBACK window_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(window, msg, wp, lp);
}

void start(void)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {0};
    HWND window;
    cls.hInstance = instance;
    cls.lpfnWndProc = window_proc;
    cls.lpszClassName = L"ExecuteUpstreamUser32Probe";
    if (!RegisterClassW(&cls)) ExitProcess(1);
    window = CreateWindowExW(0, cls.lpszClassName, L"Wine USER32 probe",
        WS_OVERLAPPEDWINDOW, 20, 20, 320, 200, NULL, NULL, instance, NULL);
    if (!window) ExitProcess(2);
    ShowWindow(window, SW_SHOW);
    if (!IsWindowVisible(window)) ExitProcess(3);
    if (!DestroyWindow(window)) ExitProcess(4);
    ExitProcess(42);
}
