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
        case 'v': {
            HMODULE version=LoadLibraryW(L"C:\\Windows\\SYSTEM32\\version.dll");
            if (!version || !GetProcAddress(version,"GetFileVersionInfoW")) ExitProcess(8);
            FreeLibrary(version);
            ExitProcess(42);
        }
        case 's': {
            HMODULE lib=LoadLibraryW(L"api-ms-win-core-synch-l1-2-0.dll");
            if (lib!=GetModuleHandleW(L"kernel32.dll") || !GetProcAddress(lib,"Sleep")) ExitProcess(5);
            FreeLibrary(lib);
            ExitProcess(42);
        }
        case 'a': {
            HMODULE lib=LoadLibraryA("api-ms-win-core-winrt-error-l1-1-0");
            if (!lib) ExitProcess(6);
            if (lib==GetModuleHandleA("schema-importer.dll")) ExitProcess(43);
            if (lib==GetModuleHandleA("schema-default.dll")) ExitProcess(42);
            ExitProcess(7);
        }
        case 'd': Direct3DCreate9(32); break;
        case 'o': SysAllocString(L""); break;
        case 'k': GetLargePageMinimum(); break;
        default: ExitProcess(42);
    }
    ExitProcess(3);
}
