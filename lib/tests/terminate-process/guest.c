/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#define EXPECTED_STATUS 0xa13501feu

static BOOL refuse(HANDLE handle)
{
    SetLastError(31);
    return !TerminateProcess(handle,93) && GetLastError()==ERROR_INVALID_HANDLE;
}

unsigned start(void)
{
    HMODULE module=GetModuleHandleW(L"kernel32.dll");
    FARPROC named=module ? GetProcAddress(module,"TerminateProcess") : NULL;
    if (!named || named!=(FARPROC)TerminateProcess ||
        named!=GetProcAddress(module,(const char *)72)) return 180;
    if (!refuse(NULL) || !refuse(GetCurrentThread()) || !refuse((HANDLE)0x1234))
        return 181;
    WCHAR mode=GetCommandLineW()[0];
    if (mode==L'S' || mode==L'C') {
        TerminateProcess(GetCurrentProcess(),EXPECTED_STATUS);
        return 182; /* A real successful self termination never returns. */
    }
    if (mode==L'L') {
        STARTUPINFOW startup={.cb=sizeof(startup)};
        PROCESS_INFORMATION child;
        WCHAR cmd[]=L"C";
        if (!CreateProcessW(L"C:\\Fixture\\child.exe",cmd,NULL,NULL,FALSE,
                            CREATE_SUSPENDED,NULL,NULL,&startup,&child)) return 183;
        DWORD status=0;
        if (!refuse(child.hProcess) || !refuse(child.hThread) ||
            !GetExitCodeProcess(child.hProcess,&status) || status!=STILL_ACTIVE ||
            WaitForSingleObject(child.hProcess,0)!=WAIT_TIMEOUT) return 184;
        if (ResumeThread(child.hThread)!=1 ||
            WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.hProcess,&status) || status!=EXPECTED_STATUS ||
            !CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) return 185;
    }
    return 42;
}

void *memset(void *p,int value,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)p)[i]=(BYTE)value;
    return p;
}
