/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"

static const DWORD selectors[]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
static const DWORD invalid_selectors[]={0,0xffffffffu,(DWORD)-9,(DWORD)-13};
static const HANDLE empty[3];

static BOOL observe(const HANDLE values[3])
{
    for (UINT i=0;i<3;++i) {
        SetLastError(0x1234+i);
        HANDLE got=GetStdHandle(selectors[i]);
        if (got!=values[i] || GetLastError()!=0x1234+i) return FALSE;
    }
    for (UINT i=0;i<4;++i) {
        SetLastError(0x7890+i);
        HANDLE got=GetStdHandle(invalid_selectors[i]);
        if (got!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_INVALID_HANDLE) return FALSE;
    }
    return TRUE;
}

static DWORD WINAPI verify_thread(void *handles)
{
    return observe(handles) ? 42 : 70;
}

unsigned start(void)
{
    RTL_USER_PROCESS_PARAMETERS *p=RtlGetCurrentPeb()->ProcessParameters;
    if (!p || p->hStdInput || p->hStdOutput || p->hStdError || !observe(empty)) return 60;
    const WCHAR *mode=GetCommandLineW();
    if (mode[0]=='C' && !mode[1]) return 43;
    if (mode[0]!='P' || mode[1]) return 42;

    HANDLE handles[3];
    for (UINT i=0;i<3;++i) {
        handles[i]=CreateFileW(L"C:\\Fixtures\\sample.txt",GENERIC_READ,FILE_SHARE_READ,NULL,
                              OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if (!handles[i] || handles[i]==INVALID_HANDLE_VALUE) return 61;
        for (UINT j=0;j<i;++j) if (handles[i]==handles[j]) return 62;
    }
    /* Authored test state in a disposable guest; no SetStdHandle operation,
       host descriptor, or inherited/replaced console handle. Keep the guest
       tokens open until the locally authored slots are restored. */
    p->hStdInput=handles[0];
    p->hStdOutput=handles[1];
    p->hStdError=handles[2];
    if (!observe(handles)) return 63;

    HANDLE thread=CreateThread(NULL,0,verify_thread,handles,0,NULL);
    DWORD code=0;
    if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || !CloseHandle(thread) || code!=42) return 64;

    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION process;
    WCHAR command[]=L"C";
    if (!CreateProcessW(L"C:\\Fixtures\\child.exe",command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process))
        return 65;
    if (WaitForSingleObject(process.hProcess,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.hProcess,&code) || !CloseHandle(process.hThread) ||
        !CloseHandle(process.hProcess) || code!=43 || !observe(handles)) return 66;

    p->hStdInput=p->hStdOutput=p->hStdError=NULL;
    for (UINT i=0;i<3;++i) if (!CloseHandle(handles[i])) return 67;
    return observe(empty) ? 42 : 68;
}

void *memset(void *p,int c,SIZE_T n)
{
    for (SIZE_T i=0;i<n;++i) ((BYTE *)p)[i]=c;
    return p;
}
