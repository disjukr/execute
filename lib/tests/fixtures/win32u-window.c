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

static void check_dxgk_feature(void)
{
    struct feature_query { DWORD adapter,feature; WORD version,flags; };
    LONG (WINAPI *query)(struct feature_query *)=(void *)GetProcAddress(GetModuleHandleW(L"win32u.dll"),
                                                                      "NtDxgkIsFeatureEnabled");
    struct feature_query request={0,0x10000000,0xabcd,0xdead};
    static const struct feature_query readonly={0,0x10000000,0xabcd,0xdead};
    if (!query || query(&request) || request.adapter || request.feature!=0x10000000 ||
        request.version || request.flags!=2) ExitProcess(9);
    request.adapter=1;
    request.flags=0xdead;
    if (query(&request)!=(LONG)0xc000000d || request.flags!=0xdead ||
        query((void *)&readonly)!=(LONG)0xc0000005 || query(NULL)!=(LONG)0xc0000005)
        ExitProcess(10);
    request.adapter=0;
    request.feature=0x10000001;
    if (query(&request)!=(LONG)0xc00000bb || request.flags!=0xdead) ExitProcess(11);

    struct enum_adapters { ULONGLONG filter; DWORD count,padding; void *adapters; };
    LONG (WINAPI *enumerate)(struct enum_adapters *)=(void *)GetProcAddress(GetModuleHandleW(L"win32u.dll"),
                                                                         "NtDxgkEnumAdapters3");
    DWORD untouched=0xabcdef;
    struct enum_adapters list={7,11,0xfeed,NULL};
    static const struct enum_adapters readonly_list={0,1,0,NULL};
    if (!enumerate || enumerate(&list) || list.count!=34 || list.padding!=0xfeed || list.filter!=7 ||
        enumerate(NULL)!=(LONG)0xc000000d || enumerate((void *)&readonly_list)!=(LONG)0xc000000d)
        ExitProcess(12);
    list.filter=8;
    list.count=11;
    if (enumerate(&list)!=(LONG)0xc000000d || list.count!=11) ExitProcess(13);
    list=(struct enum_adapters){0,0,0,&untouched};
    if (enumerate(&list)!=(LONG)0xc0000023 || untouched!=0xabcdef) ExitProcess(14);
    list.count=1;
    if (enumerate(&list) || list.count || untouched!=0xabcdef) ExitProcess(15);
    ExitProcess(42);
}

void start(void)
{
    WCHAR *cmd = GetCommandLineW();
    if (*cmd=='@') check_dxgk_feature();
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
