/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"

typedef WCHAR *(WINAPI *command_line_fn)(void);
static const WCHAR default_line[]=L"\"C:\\Guest Data\\테스트.exe\"";
static const WCHAR tail[]=L" \"two words\" \"\" slash\\tail \\\"quote 😀";
static WCHAR child_line[]=L"C --child \"별도 값\"";

static BOOL equal(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static const WCHAR *current_line(void)
{
    HMODULE module=GetModuleHandleW(L"kernel32.dll");
    command_line_fn from_kernel32=module ? (void *)GetProcAddress(module,"GetCommandLineW") : NULL;
    RTL_USER_PROCESS_PARAMETERS *p=RtlGetCurrentPeb()->ProcessParameters;
    if (!from_kernel32 || !p) return NULL;
    SetLastError(0x4567);
    const WCHAR *first=GetCommandLineW(), *second=GetCommandLineW(), *builtin=from_kernel32();
    if (!first || GetLastError()!=0x4567 || first!=second || first!=builtin || first!=p->CommandLine.Buffer ||
        (p->CommandLine.Length&1) || p->CommandLine.Length>=p->CommandLine.MaximumLength) return NULL;
    UINT units=p->CommandLine.Length/sizeof(WCHAR);
    for (UINT i=0;i<units;++i) if (!first[i]) return NULL;
    return first[units] ? NULL : first;
}

static DWORD WINAPI verify_thread(void *expected)
{
    const WCHAR *line=current_line();
    return line && line==(const WCHAR *)expected && line[0]=='P' && equal(line+1,tail) ? 42 : 70;
}

unsigned start(void)
{
    const WCHAR *line=current_line();
    if (!line) return 60;
    if (equal(line,default_line)) return 42;
    if (equal(line,child_line)) return 43;
    if (line[0]!='N' && line[0]!='P') return 61;
    if (!equal(line+1,tail)) return 62;
    if (line[0]=='N') return 42;

    HANDLE thread=CreateThread(NULL,0,verify_thread,(void *)line,0,NULL);
    DWORD exit_code=0;
    if (!thread || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&exit_code) || !CloseHandle(thread) || exit_code!=42) return 63;

    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION process;
    if (!CreateProcessW(L"C:\\Guest Data\\child.exe",child_line,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process))
        return 64;
    if (WaitForSingleObject(process.hProcess,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.hProcess,&exit_code) || !CloseHandle(process.hThread) ||
        !CloseHandle(process.hProcess) || exit_code!=43) return 65;
    if (line!=current_line() || line[0]!='P' || !equal(line+1,tail)) return 66;
    return 42;
}

/* The freestanding compiler may lower STARTUPINFO initialization to memset. */
void *memset(void *p,int c,SIZE_T n)
{
    for (SIZE_T i=0;i<n;++i) ((BYTE *)p)[i]=c;
    return p;
}
