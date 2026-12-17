#include <windows.h>
__declspec(dllimport) void * WINAPI Direct3DCreate9(UINT);

void start(void)
{
    if (GetModuleHandleA("d3d9.dll") || LoadLibraryA("d3d9.dll") || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(1);
    if (GetProcAddress(GetModuleHandleA("kernel32.dll"),"GetLargePageMinimum") || GetLastError()!=ERROR_PROC_NOT_FOUND)
        ExitProcess(2);
    if (LoadLibraryW(L"C:\\Windows\\SYSTEM32\\wow64-probe.dll") || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(4);
    switch (*GetCommandLineA()) {
        case 'd': Direct3DCreate9(32); break;
        case 'o': SysAllocString(L""); break;
        case 'k': GetLargePageMinimum(); break;
        default: ExitProcess(42);
    }
    ExitProcess(3);
}
