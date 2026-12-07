#include <stddef.h>

#ifdef BUILD_API_SET_HOST
__declspec(dllexport) int RoOriginateError(int value)
{
#ifndef API_SET_INCREMENT
#define API_SET_INCREMENT 1
#endif
    return value + API_SET_INCREMENT;
}
#elif defined(BUILD_API_SET_PARENT)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void start(void)
{
    STARTUPINFOW startup = { sizeof(startup) };
    PROCESS_INFORMATION child;
    DWORD exit;
    if (!CreateProcessW(L"C:\\apps\\api-set-override-eager.exe", NULL, NULL, NULL, FALSE,
            0, NULL, NULL, &startup, &child)) ExitProcess(1);
    if (WaitForSingleObject(child.hProcess, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.hProcess, &exit)) ExitProcess(2);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    ExitProcess(exit);
}
#else
__declspec(dllimport) int RoOriginateError(int value);
__declspec(dllimport) int ContractForward(int value);
__declspec(dllimport) void *LoadLibraryW(const wchar_t *path);
__declspec(dllimport) void *GetProcAddress(void *module, const char *name);
__declspec(dllimport) void ExitProcess(unsigned code);

void start(void)
{
#ifdef API_SET_OVERRIDE
    if (RoOriginateError(11) != 13 || ContractForward(21) != 24) ExitProcess(1);
    void *physical = LoadLibraryW(L"schema-default.dll");
    if (LoadLibraryW(L"api-ms-win-appmodel-unlock-l1-1-0.dll") != physical) ExitProcess(5);
    /* Only the override has this known empty mapping; even a physical DLL
     * with the contract name must not be loaded. */
    if (LoadLibraryW(L"ext-ms-execute-empty-l1-1-0.dll")) ExitProcess(6);
    /* This empty contract is in Wine's default but intentionally missing from
     * the replacement. With no merged table the literal file can load. */
    if (!LoadLibraryW(L"ext-ms-onecore-appchromeapi-l1-1-0.dll")) ExitProcess(7);
#else
    if (RoOriginateError(11) != 12 || ContractForward(21) != 22) ExitProcess(1);
    void *physical = LoadLibraryW(L"combase.dll");
    if (LoadLibraryW(L"ext-ms-onecore-appchromeapi-l1-1-0.dll")) ExitProcess(4);
#endif
    void *api = LoadLibraryW(L"API-MS-WIN-CORE-WINRT-ERROR-L1-1-0.DLL");
    if (!api || api != physical) ExitProcess(2);
    int (*originate)(int) = (int (*)(int))GetProcAddress(api, "RoOriginateError");
    if (!originate || originate(40) != 41) ExitProcess(3);
    ExitProcess(42);
}
#endif
