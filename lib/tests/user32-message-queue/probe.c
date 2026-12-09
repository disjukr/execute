/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static UINT_PTR timer_id;
static unsigned timer_hits;

static void WINAPI timer_proc(HWND hwnd, UINT message, UINT_PTR id, DWORD ticks)
{
    (void)ticks;
    if (!hwnd && message == WM_TIMER && id == timer_id) ++timer_hits;
}

static int check_messages(HWND hwnd)
{
    const WPARAM wparam = 0x123456789abcdef0ull;
    const LPARAM lparam = (LPARAM)0xfedcba9876543210ull;
    const HWND thread_only = (HWND)(LONG_PTR)-1;
    MSG msg;

    if (!PostMessageW(hwnd, WM_APP + 1, 1, 2) ||
        PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 3;
    if (!PostMessageW(hwnd, WM_APP + 2, wparam, lparam) ||
        PeekMessageW(&msg, thread_only, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 4;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_NOREMOVE) ||
        msg.hwnd != hwnd || msg.message != WM_APP + 2 ||
        msg.wParam != wparam || msg.lParam != lparam) return 5;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE) ||
        msg.hwnd != hwnd || msg.wParam != wparam || msg.lParam != lparam ||
        PeekMessageW(&msg, hwnd, WM_APP + 2, WM_APP + 2, PM_REMOVE)) return 6;
    if (!PeekMessageW(&msg, hwnd, WM_APP + 1, WM_APP + 1, PM_REMOVE) ||
        msg.wParam != 1 || msg.lParam != 2) return 7;
    if (!PostMessageW(NULL, WM_APP + 3, wparam, lparam) ||
        !PeekMessageW(&msg, thread_only, WM_APP + 3, WM_APP + 3, PM_REMOVE) ||
        msg.hwnd || msg.wParam != wparam || msg.lParam != lparam) return 8;
    if (PostMessageW(hwnd, WM_SETTEXT, 0, (LPARAM)L"Unexpected") ||
        GetLastError() != ERROR_MESSAGE_SYNC_ONLY) return 9;
    return 0;
}

static int check_timer(void)
{
    MSG msg;
    timer_id = SetTimer(NULL, 0, 20, timer_proc);
    if (!timer_id) return 10;
    if (GetMessageW(&msg, NULL, 0, 0) != TRUE || msg.message != WM_TIMER ||
        msg.wParam != timer_id || msg.lParam != (LPARAM)timer_proc) return 11;
    DispatchMessageW(&msg);
    if (timer_hits != 1 || !KillTimer(NULL, timer_id) ||
        KillTimer(NULL, timer_id) ||
        PeekMessageW(&msg, NULL, WM_TIMER, WM_TIMER, PM_REMOVE)) return 12;
    return 0;
}

static int check_brush(void)
{
    HBRUSH brush = GetSysColorBrush(COLOR_HIGHLIGHT);
    if (!brush || GetObjectType(brush) != OBJ_BRUSH || !DeleteObject(brush) ||
        GetSysColorBrush(COLOR_HIGHLIGHT) != brush) return 13;

    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = 2;
    info.bmiHeader.biHeight = -2;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void *pixels;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
    if (!dc || !bitmap || !pixels) return 14;
    HGDIOBJ previous = SelectObject(dc, bitmap);
    const RECT rect = {0, 0, 2, 2};
    if (!previous || !FillRect(dc, &rect, brush) ||
        GetPixel(dc, 0, 0) != GetSysColor(COLOR_HIGHLIGHT)) return 15;
    if (!SelectObject(dc, previous) || !DeleteObject(bitmap) || !DeleteDC(dc)) return 16;
    return 0;
}

int start(void)
{
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = DefWindowProcW;
    cls.lpszClassName = L"ExecuteMessageProbe";
    if (!RegisterClassW(&cls)) return 1;
    HWND hwnd = CreateWindowExW(0, cls.lpszClassName, L"Message Probe", WS_OVERLAPPEDWINDOW,
                                10, 10, 200, 150, NULL, NULL, NULL, NULL);
    if (!hwnd) return 2;
    int status = check_messages(hwnd);
    if (!status) status = check_timer();
    if (!status) status = check_brush();
    if (status) return status;
    return DestroyWindow(hwnd) ? 42 : 17;
}
