#include <windows.h>
__declspec(dllimport) int WINAPI vkEnumerateInstanceVersion(UINT *);
__declspec(dllimport) HRESULT WINAPI DirectSoundCreate8(const GUID *,void **,IUnknown *);

void start(void)
{
    if (GetModuleHandleA("vulkan-1.dll") || LoadLibraryA("vulkan-1.dll")) ExitProcess(1);
    if (GetProcAddress(GetModuleHandleA("kernel32.dll"),"FatalAppExitA")) ExitProcess(2);
    switch (*GetCommandLineA()) {
        case 'v': vkEnumerateInstanceVersion(NULL); break;
        case 'o': DirectSoundCreate8(NULL,NULL,NULL); break;
        case 'k': FatalAppExitA(0,"unexpected"); break;
        default: ExitProcess(42);
    }
    ExitProcess(3);
}
