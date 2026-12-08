#include <windows.h>
#include "win32u-services.h"

__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwnd(HWND, DWORD);

static unsigned hex(WCHAR **cmd)
{
    unsigned value = 0;
    while (**cmd) {
        WCHAR ch = *(*cmd)++;
        if (ch == ' ') return value;
        if (ch >= '0' && ch <= '9') ch -= '0';
        else if (ch >= 'a' && ch <= 'f') ch -= 'a' - 10;
        else ExitProcess(7);
        value = value * 16 + ch;
    }
    return value;
}

void start(void)
{
    WCHAR *cmd = GetCommandLineW();
    unsigned selector = WINE_NTUSER_IS_WINDOW_SELECTOR;
    if (*cmd == '!') {
        /* An unsupported selector on the bound Wine entry is not emulated. */
        NtUserCallHwnd(NULL, ~0u);
        ExitProcess(4);
    }
    if (*cmd == '?') {
        /* The same number in arbitrary guest machine code is not emulated. */
        __asm__ volatile("syscall" : : "a" (WINE_NTUSER_CALL_HWND_SERVICE),
                         "d" (WINE_NTUSER_IS_WINDOW_SELECTOR) : "rcx", "r11", "memory");
        ExitProcess(5);
    }
    unsigned live = hex(&cmd);
    unsigned destroyed = hex(&cmd);
    unsigned foreign = hex(&cmd);
    SetLastError(123);
    if (NtUserCallHwnd(NULL,selector) || GetLastError() != 123) ExitProcess(1);
    if (NtUserCallHwnd((HWND)(UINT_PTR)live,selector) != TRUE || GetLastError() != 123) ExitProcess(2);
    if (NtUserCallHwnd((HWND)(UINT_PTR)foreign,selector) != TRUE || GetLastError() != 123) ExitProcess(6);
    if (NtUserCallHwnd((HWND)(UINT_PTR)destroyed,selector) || GetLastError() != ERROR_INVALID_WINDOW_HANDLE)
        ExitProcess(3);
    SetLastError(123);
    const unsigned in_destroy = EXECUTE_IS_WINDOW_IN_DESTROY_SELECTOR;
    if (NtUserCallHwnd(NULL,in_destroy) ||
        NtUserCallHwnd((HWND)(UINT_PTR)live,in_destroy) ||
        NtUserCallHwnd((HWND)(UINT_PTR)foreign,in_destroy) != TRUE ||
        NtUserCallHwnd((HWND)(UINT_PTR)destroyed,in_destroy) || GetLastError() != 123)
        ExitProcess(8);
    ExitProcess(42);
}
