#include <stddef.h>

__declspec(dllimport) void *LoadLibraryW(const wchar_t *name);
__declspec(dllimport) void *GetProcAddress(void *module, const char *name);
__declspec(dllimport) void ExitProcess(unsigned code);

void start(void)
{
    void *base = LoadLibraryW(L"api-ms-win-core-path-l1-1-0.dll");
    if (!base) ExitProcess(1);
    int (*injected)(int) = (int (*)(int))GetProcAddress(base, "RoOriginateError");
    if (injected) ExitProcess(injected(41));
    ExitProcess(GetProcAddress(base, "GetACP") ? 43 : 2);
}
