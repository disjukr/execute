#define _KERNEL32_
#include <windows.h>

/* Process-local KERNEL32 front end. PEB32 and TEB32 are installed by wow64host. */
static HMODULE main_image(void) { return *(HMODULE *)(__readfsdword(0x30)+8); }
static char *command;
char * WINAPI PortGetCommandLineA(void)
{
    if (!command) {
        WCHAR *w=GetCommandLineW();
        int len=WideCharToMultiByte(CP_ACP,0,w,-1,NULL,0,NULL,NULL);
        command=HeapAlloc(GetProcessHeap(),0,len);
        if (command) WideCharToMultiByte(CP_ACP,0,w,-1,command,len,NULL,NULL);
    }
    return command;
}
#include "module.h"
void WINAPI PortGetStartupInfoA(STARTUPINFOA *s) { *s=(STARTUPINFOA){.cb=sizeof(*s)}; }
HANDLE WINAPI PortGetStdHandle(DWORD id) { return NULL; }
DWORD WINAPI PortGetFileType(HANDLE h) { return FILE_TYPE_UNKNOWN; }
UINT WINAPI PortSetHandleCount(UINT n) { return n; }
static const WCHAR env[]=L"SystemRoot=C:\\windows\0";
LPWCH WINAPI PortGetEnvironmentStringsW(void) {
    WCHAR *p=HeapAlloc(GetProcessHeap(),0,sizeof(env));
    if(p) for (unsigned i=0;i<sizeof(env)/2;i++) p[i]=env[i];
    return p;
}
BOOL WINAPI PortFreeEnvironmentStringsW(WCHAR *p) { return HeapFree(GetProcessHeap(),0,p); }
static LPTOP_LEVEL_EXCEPTION_FILTER filter;
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI PortSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f) {
    LPTOP_LEVEL_EXCEPTION_FILTER old=filter;filter=f;return old;
}
HANDLE WINAPI PortGlobalHandle(void *p) { return p; }

#include "critical-section.h"
