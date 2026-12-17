#define PSAPI_VERSION 1
#include <windows.h>
#include <psapi.h>

void start(void)
{
    HANDLE process=GetCurrentProcess();
    HMODULE modules[16],self=GetModuleHandleW(NULL);
    DWORD bytes=0;
    modules[1]=(HMODULE)42;
    if (!EnumProcessModules(process,modules,sizeof(HMODULE),&bytes) || bytes<3*sizeof(HMODULE) ||
        bytes>sizeof(modules) || modules[0]!=self || modules[1]!=(HMODULE)42) ExitProcess(1);
    DWORD needed;
    if (!EnumProcessModulesEx(process,modules,sizeof(modules),&needed,LIST_MODULES_ALL) ||
        bytes!=needed || modules[0]!=self) ExitProcess(2);
    BOOL found=FALSE;
    for (DWORD i=1;i<bytes/sizeof(HMODULE);i++)
        if (modules[i]==GetModuleHandleW(L"psapi")) found=TRUE;
    struct { MODULEINFO image; DWORD guard; } info={.guard=42};
    if (!found || !GetModuleInformation(process,self,&info.image,sizeof(info.image)) ||
        info.image.lpBaseOfDll!=self || !info.image.SizeOfImage ||
        info.image.EntryPoint!=(void *)start || info.guard!=42) ExitProcess(3);
    WCHAR path[MAX_PATH],other[MAX_PATH];
    char name[16];
    if (!GetModuleFileNameExW(process,NULL,path,MAX_PATH) || !GetModuleFileNameW(NULL,other,MAX_PATH) ||
        lstrcmpW(path,other) || GetModuleBaseNameA(process,GetModuleHandleW(L"psapi"),name,sizeof(name))!=9 ||
        name[5]!='.' || name[9]) ExitProcess(4);
    if (GetModuleBaseNameW(process,(HMODULE)1,path,MAX_PATH) || GetLastError()!=ERROR_INVALID_HANDLE ||
        EnumProcessModulesEx(process,NULL,0,&bytes,4) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(5);
    ExitProcess(42);
}
