#include <windows.h>
#include <shellapi.h>

static BOOL same_wide(LPCWSTR a, LPCWSTR b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static void check_args(LPCWSTR cmd, const LPCWSTR *expected, int count, UINT error)
{
    int argc = -1;
    LPWSTR *argv = CommandLineToArgvW(cmd, &argc);
    if (!argv || argc != count || argv[argc] != NULL) ExitProcess(error);
    for (int i = 0; i < argc; ++i)
        if (!same_wide(argv[i], expected[i])) ExitProcess(error + 1);
    if (LocalFree(argv)) ExitProcess(error + 2);
}

void start(void)
{
    if (CommandLineToArgvW(L"test", NULL) || GetLastError() != ERROR_INVALID_PARAMETER)
        ExitProcess(1);
    if (LocalFree(NULL)) ExitProcess(2);
    BYTE *zeroed = LocalAlloc(LPTR, 17);
    if (!zeroed) ExitProcess(3);
    for (unsigned i = 0; i < 17; ++i)
        if (zeroed[i]) ExitProcess(4);
    if (LocalFree(zeroed)) ExitProcess(5);

    const LPCWSTR empty[] = {L"C:\\Apps\\Shell Test.exe"};
    check_args(L"", empty, 1, 6);

    const LPCWSTR special[] = {L"", L"x", L"", L"two words", L"test\\name"};
    check_args(L"\t x \"\" \"two words\" test\\name", special, 5, 10);

    /* Wine's consecutive-quote and executable-name cases in shell32/tests/shlexec.c. */
    const LPCWSTR quotes[] = {L"exe", L"five\"\"quotes", L"next"};
    check_args(L"exe \"five\"\"\"\"\"quotes next", quotes, 3, 13);
    const LPCWSTR mixed[] = {L"exe", L"one\" still", L"two\\", L"end"};
    check_args(L"exe \"one\\\" still\" \"two\\\\\" end", mixed, 4, 16);
    const LPCWSTR exe[] = {L"spaced exe\\", L"arg1", L"arg2"};
    check_args(L"\"spaced exe\\\"arg1 arg2", exe, 3, 19);
    static NOTIFYICONDATAW note = {.cbSize = sizeof(note), .hWnd = (HWND)(UINT_PTR)1, .uID = 42,
                           .uFlags = NIF_TIP | NIF_MESSAGE, .uCallbackMessage = WM_APP + 7,
                           .szTip = L"Execute ♫"};
    if (!Shell_NotifyIconW(NIM_ADD, &note)) ExitProcess(22);
    ExitProcess(42);
}
