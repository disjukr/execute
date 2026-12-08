#include <windows.h>

__declspec(dllimport) SHORT WINAPI NtUserGetAsyncKeyState(INT);
__declspec(dllimport) BOOL WINAPI NtUserGetCursorPos(POINT *);
__declspec(dllimport) int __cdecl _cputs(const char *);

static unsigned seen;

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    {
        POINT actual={0}, expected={(SHORT)LOWORD(lparam),(SHORT)HIWORD(lparam)};
        if (!ClientToScreen(hwnd,&expected) || !NtUserGetCursorPos(&actual) ||
            actual.x!=expected.x || actual.y!=expected.y) ExitProcess(2);
        seen |= 1;
        _cputs("wine cursor from browser\n");
        return 0;
    }
    case WM_KEYDOWN:
        if (wparam!=65) break;
        if ((USHORT)NtUserGetAsyncKeyState(65)!=0x8001 ||
            (USHORT)NtUserGetAsyncKeyState(65)!=0x8000) ExitProcess(3);
        seen |= 2;
        _cputs("wine async edge consumed\n");
        return 0;
    case WM_KEYUP:
        if (wparam!=65) break;
        if (NtUserGetAsyncKeyState(65) || seen!=3) ExitProcess(4);
        _cputs("wine async key released\n");
        ExitProcess(42);
    }
    return DefWindowProcW(hwnd,msg,wparam,lparam);
}

void start(void)
{
    WNDCLASSW wc={0};
    wc.lpfnWndProc=proc;
    wc.lpszClassName=L"Win32uGuestInputProbe";
    if (!RegisterClassW(&wc)) ExitProcess(1);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Wine guest input",
        WS_VISIBLE|WS_CAPTION|WS_THICKFRAME,80,65,160,100,NULL,NULL,NULL,NULL);
    if (!hwnd) ExitProcess(1);
    _cputs("win32u input ready\n");
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0)
        DispatchMessageW(&msg);
    ExitProcess(5);
}
