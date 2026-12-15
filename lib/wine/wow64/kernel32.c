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
#include "thread.h"
void WINAPI PortGetStartupInfoA(STARTUPINFOA *s) { *s=(STARTUPINFOA){.cb=sizeof(*s)}; }
UINT WINAPI PortSetHandleCount(UINT n) { return n; }
/* Use Wine's locked snapshot of the current guest environment for both
 * widths. The PE32 frontend converts the snapshot instead of reading PEB64. */
#include "wine-environment32.inc"
LPSTR WINAPI PortGetEnvironmentStrings(void) { return PortGetEnvironmentStringsA(); }
BOOL WINAPI PortFreeEnvironmentStringsA(char *p) { return HeapFree(GetProcessHeap(),0,p); }
static LPTOP_LEVEL_EXCEPTION_FILTER filter;
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI PortSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f) {
    LPTOP_LEVEL_EXCEPTION_FILTER old=filter;filter=f;return old;
}
HANDLE WINAPI PortGlobalHandle(void *p) { return p; }

#include "critical-section.h"
