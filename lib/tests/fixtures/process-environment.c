#include <windows.h>

__declspec(dllimport) void WINAPI RtlSetLastWin32Error(ULONG);

static BOOL same(const WCHAR *lhs, const WCHAR *rhs)
{
    while (*lhs && *lhs == *rhs) { ++lhs; ++rhs; }
    return *lhs == *rhs;
}

void start(void)
{
    static const WCHAR root[] = L"C:\\windows";
    static const WCHAR expanded[] = L"C:\\windows\\System32\\%EXECUTE_MISSING%";
    static const WCHAR pattern[] = L"%SYSTEMROOT%\\System32\\%EXECUTE_MISSING%";
    const DWORD root_size = sizeof(root) / sizeof(root[0]);
    const DWORD expanded_size = sizeof(expanded) / sizeof(expanded[0]);
    WCHAR buf[64];

    if (GetEnvironmentVariableW(L"sYsTeMrOoT", NULL, 0) != root_size) ExitProcess(1);
    buf[0] = 'X';
    if (GetEnvironmentVariableW(L"SystemRoot", buf, root_size - 1) != root_size || buf[0] != 'X')
        ExitProcess(2);
    RtlSetLastWin32Error(1234);
    if (GetEnvironmentVariableW(L"SystemRoot", buf, root_size) != root_size - 1 ||
        !same(buf, root) || GetLastError() != 1234)
        ExitProcess(3);
    if (GetEnvironmentVariableW(L"EXECUTE_MISSING", buf, 64) || GetLastError() != ERROR_ENVVAR_NOT_FOUND)
        ExitProcess(4);
    if (ExpandEnvironmentStringsW(pattern, NULL, 0) != expanded_size) ExitProcess(5);
    if (ExpandEnvironmentStringsW(pattern, buf, 1) != expanded_size) ExitProcess(6);
    if (ExpandEnvironmentStringsW(pattern, buf, expanded_size) != expanded_size || !same(buf, expanded))
        ExitProcess(7);

    WCHAR *snapshot = GetEnvironmentStringsW();
    WCHAR *other = GetEnvironmentStringsW();
    static const WCHAR expected_env[] = L"SystemRoot=C:\\windows";
    if (!snapshot || !other || other == snapshot || !same(snapshot, expected_env) ||
        snapshot[sizeof(expected_env) / sizeof(expected_env[0])] != 0)
        ExitProcess(8);
    snapshot[0] = 'X';
    if (!same(other, expected_env) || !FreeEnvironmentStringsW(snapshot) || !FreeEnvironmentStringsW(other))
        ExitProcess(9);
    if (GetEnvironmentVariableW(L"SystemRoot", buf, root_size) != root_size - 1 || !same(root, buf))
        ExitProcess(10);

    HMODULE base = LoadLibraryW(L"kernelbase.dll");
    DWORD (WINAPI *get_from_base)(LPCWSTR, LPWSTR, DWORD) = (void *)GetProcAddress(base, "GetEnvironmentVariableW");
    if (!get_from_base || get_from_base(L"SystemRoot", buf, root_size) != root_size - 1 || !same(root, buf))
        ExitProcess(11);
    ExitProcess(42);
}
