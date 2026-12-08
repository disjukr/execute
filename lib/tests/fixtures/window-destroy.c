#include <windows.h>

__declspec(dllimport) BOOL WINAPI IsWindowInDestroy(HWND);

static unsigned callbacks;
static HWND other;

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        if (IsWindowInDestroy(hwnd)) ExitProcess(1);
        return TRUE;
    }
    if (msg == WM_DESTROY || msg == WM_NCDESTROY) {
        /* Sending these message numbers is not in itself destruction. */
        if (wp == 1) {
            if (IsWindowInDestroy(hwnd)) ExitProcess(2);
            return 0;
        }
        SetLastError(123);
        if (!IsWindowInDestroy(hwnd) || (other && IsWindowInDestroy(other)) ||
            GetLastError() != 123) ExitProcess(3);
        if (msg != (callbacks++ == 0 ? WM_DESTROY : WM_NCDESTROY)) ExitProcess(4);
    }
    return 0;
}

void start(void)
{
    static const WCHAR name[] = L"destroy-state";
    WNDCLASSW cls = {.lpszClassName = name,.lpfnWndProc = proc};
    if (!RegisterClassW(&cls)) ExitProcess(5);
    HWND hwnd = CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    other = CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    SetLastError(123);
    if (!hwnd || !other || IsWindowInDestroy(NULL) || IsWindowInDestroy(hwnd) ||
        IsWindowInDestroy(other) || GetLastError() != 123) ExitProcess(6);
    proc(hwnd,WM_DESTROY,1,0);
    proc(hwnd,WM_NCDESTROY,1,0);
    if (!DestroyWindow(hwnd) || callbacks != 2) ExitProcess(7);
    SetLastError(123);
    if (IsWindowInDestroy(hwnd) || IsWindowInDestroy(other) ||
        GetLastError() != 123) ExitProcess(8);
    HWND replacement = CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!replacement || replacement == hwnd || IsWindowInDestroy(replacement) ||
        IsWindowInDestroy(hwnd)) ExitProcess(9);
    ExitProcess(42);
}
