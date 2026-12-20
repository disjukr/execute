#include <windows.h>

__declspec(dllimport) void WINAPI RtlSetLastWin32Error(ULONG);

static BOOL same(const WCHAR *lhs, const WCHAR *rhs)
{
    while (*lhs && *lhs == *rhs) { ++lhs; ++rhs; }
    return *lhs == *rhs;
}

static BOOL default_environment(const WCHAR *env)
{
    static const WCHAR *const entries[] = {
        L"SystemDrive=C:", L"SystemRoot=C:\\windows", L"windir=C:\\windows",
        L"NUMBER_OF_PROCESSORS=1", L"PROCESSOR_ARCHITECTURE=AMD64",
        L"PROCESSOR_IDENTIFIER=Intel64 Family 6 Model 167 Stepping 1, GenuineIntel",
        L"PROCESSOR_LEVEL=6", L"PROCESSOR_REVISION=a701",
    };
    for (UINT i=0;i<ARRAYSIZE(entries);i++) {
        if (!same(env,entries[i])) return FALSE;
        while (*env++) {}
    }
    return !*env;
}

static void check_search_path(void)
{
    static WCHAR path[4096];
    static const WCHAR prefix[]=L"C:\\windows\\System32;";
    static const WCHAR tool[]=L"D:\\tools;";
    DWORD n=GetEnvironmentVariableW(L"PATH",path,4096);
    if (!n || n>=4096) ExitProcess(12);
    const WCHAR *p=path;
    for (unsigned i=0;i<ARRAYSIZE(prefix)-1;i++) if (*p++!=prefix[i]) ExitProcess(13);
    for (unsigned count=0;count<300;count++)
        for (unsigned i=0;i<ARRAYSIZE(tool)-1;i++) if (*p++!=tool[i]) ExitProcess(14);
    if (!same(p,L"D:\\Guest\\bin") || !GetEnvironmentVariableW(L"pathext",path,4096) ||
        !same(path,L".EXE;.CMD")) ExitProcess(15);
    /* A provider can change the decimal separator between two lookups.
     * It also supplies a REG_SZ missing its terminator for Wine to repair. */
    WCHAR value[8];
    if (GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_SDECIMAL,value,ARRAYSIZE(value))!=2 ||
        !same(value,L":")) ExitProcess(16);
    if (GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_SDECIMAL,value,ARRAYSIZE(value))!=2 ||
        !same(value,L",")) ExitProcess(17);
    if (GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_SDECIMAL,value,ARRAYSIZE(value))!=2 ||
        !same(value,L"|")) ExitProcess(18);
    ExitProcess(42);
}

void start(void)
{
    if (GetCommandLineW()[0]==L'!') check_search_path();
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

    if (GetEnvironmentVariableW(L"WINDIR", buf, ARRAYSIZE(buf)) != root_size - 1 || !same(buf, root))
        ExitProcess(19);
    if (GetEnvironmentVariableW(L"SystemDrive", buf, ARRAYSIZE(buf)) != 2 || !same(buf, L"C:"))
        ExitProcess(20);

    WCHAR *snapshot = GetEnvironmentStringsW();
    WCHAR *other = GetEnvironmentStringsW();
    if (!snapshot || !other || other == snapshot || !default_environment(snapshot))
        ExitProcess(8);
    snapshot[0] = 'X';
    if (!default_environment(other) || !FreeEnvironmentStringsW(snapshot) || !FreeEnvironmentStringsW(other))
        ExitProcess(9);
    if (GetEnvironmentVariableW(L"SystemRoot", buf, root_size) != root_size - 1 || !same(root, buf))
        ExitProcess(10);

    HMODULE base = LoadLibraryW(L"kernelbase.dll");
    DWORD (WINAPI *get_from_base)(LPCWSTR, LPWSTR, DWORD) = (void *)GetProcAddress(base, "GetEnvironmentVariableW");
    if (!get_from_base || get_from_base(L"SystemRoot", buf, root_size) != root_size - 1 || !same(root, buf))
        ExitProcess(11);
    ExitProcess(42);
}
