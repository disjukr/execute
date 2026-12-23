#include <windows.h>
#include <wincodec.h>
__declspec(dllimport) int WINAPI vkEnumerateInstanceVersion(UINT *);
__declspec(dllimport) HRESULT WINAPI DirectSoundCreate8(const GUID *,void **,IUnknown *);

void start(void)
{
    if (GetModuleHandleA("vulkan-1.dll") || LoadLibraryA("vulkan-1.dll")) ExitProcess(1);
    if (GetProcAddress(GetModuleHandleA("kernel32.dll"),"FatalAppExitA")) ExitProcess(2);
    HMODULE core=GetModuleHandleW(L"kernelbase.dll");
    if (!core || GetModuleHandleW(L"C:\\WINDOWS\\System32\\KERNELBASE.dll")!=core ||
        GetModuleHandleW(L"C:\\Private\\kernelbase.dll")) ExitProcess(4);
    HMODULE second=LoadLibraryExW(L"kernelbase.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (second!=core || !FreeLibrary(second)) ExitProcess(5);
    switch (*GetCommandLineA()) {
        case 'a':
        case 'd':
        case 'D':
        case 't':
        case 'u': {
            HMODULE dll=LoadLibraryW(L"desktop-plugin.dll");
            if (!dll) ExitProcess(GetLastError()==ERROR_PROC_NOT_FOUND ? 40 : 41);
            int (WINAPI *probe)(char)=(void *)GetProcAddress(dll,"probe");
            if (!probe || GetProcAddress(GetModuleHandleA("kernel32.dll"),"FatalAppExitA"))
                ExitProcess(6);
            HMODULE automation=GetModuleHandleA("oleaut32.dll");
            if (!automation || GetProcAddress(automation,MAKEINTRESOURCEA(161))) ExitProcess(7);
            ExitProcess(probe(*GetCommandLineA()));
        }
        case 'v': vkEnumerateInstanceVersion(NULL); break;
        case 'w': WICConvertBitmapSource(NULL,NULL,NULL); break;
        case 'o': DirectSoundCreate8(NULL,NULL,NULL); break;
        case 'k': FatalAppExitA(0,"unexpected"); break;
        default: ExitProcess(42);
    }
    ExitProcess(3);
}
