#include <stddef.h>

#ifdef BUILD_API_SET_HOST
__declspec(dllexport) int RoOriginateError(int value)
{
    return value + 1;
}
#else
__declspec(dllimport) int RoOriginateError(int value);
__declspec(dllimport) int ContractForward(int value);
__declspec(dllimport) void *LoadLibraryW(const wchar_t *path);
__declspec(dllimport) void *GetProcAddress(void *module, const char *name);
__declspec(dllimport) void ExitProcess(unsigned code);

void start(void)
{
    if (RoOriginateError(11) != 12 || ContractForward(21) != 22) ExitProcess(1);
    void *api = LoadLibraryW(L"API-MS-WIN-CORE-WINRT-ERROR-L1-1-0.DLL");
    void *physical = LoadLibraryW(L"combase.dll");
    if (!api || api != physical) ExitProcess(2);
    int (*originate)(int) = (int (*)(int))GetProcAddress(api, "RoOriginateError");
    if (!originate || originate(40) != 41) ExitProcess(3);
    if (LoadLibraryW(L"ext-ms-onecore-appchromeapi-l1-1-0.dll")) ExitProcess(4);
    ExitProcess(42);
}
#endif
