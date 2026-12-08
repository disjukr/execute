/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <intrin.h>

__declspec(dllimport) DWORD WINAPI RtlGetLastWin32Error(void);
__declspec(dllimport) void WINAPI RtlSetLastWin32Error(DWORD);
__declspec(dllimport) LONG WINAPI RtlGetLastNtStatus(void);
__declspec(dllimport) ULONG WINAPI RtlNtStatusToDosError(LONG);

typedef DWORD (WINAPI *get_fn)(void);
typedef void (WINAPI *set_fn)(DWORD);
static get_fn k32_get;
static set_fn k32_set;
static volatile LONG released;
struct worker {
    DWORD id,error;
    LONG status;
    volatile LONG ready;
};
static struct worker child[2]={{0,0xacf46913,0xc0000022,0},{0,0xabcd6543,0xc0000008,0}};

static BOOL matches(DWORD error,LONG status)
{
    return GetLastError()==error && k32_get()==error && RtlGetLastWin32Error()==error &&
        __readgsdword(0x68)==error && RtlGetLastNtStatus()==status;
}

static DWORD WINAPI run_child(void *context)
{
    struct worker *current=context;
    current->id=GetCurrentThreadId();
    RtlNtStatusToDosError(current->status);
    SetLastError(current->error);
    InterlockedExchange(&current->ready,matches(current->error,current->status)?1:-1);
    while (!InterlockedCompareExchange(&released,0,0)) {}
    return matches(current->error,current->status)?42:21;
}

int start(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll"), k32=GetModuleHandleW(L"kernel32.dll");
    if (!base || !k32 || base==k32) return 10;
    if (GetProcAddress(base,"GetLastError")!=(FARPROC)GetLastError ||
        GetProcAddress(base,"SetLastError")!=(FARPROC)SetLastError)
        return 11; /* The eager import really comes from KernelBase. */
    k32_get=(get_fn)GetProcAddress(k32,"GetLastError");
    k32_set=(set_fn)GetProcAddress(k32,"SetLastError");
    if (!k32_get || !k32_set || k32_get==GetLastError || k32_set==SetLastError) return 12;
    const LONG status=0xc0000022;
    RtlNtStatusToDosError(status);
    SetLastError(0xf023807fu);
    if (!matches(0xf023807f,status)) return 13;
    k32_set(0u);
    if (!matches(0u,status)) return 14;
    RtlSetLastWin32Error(0xffffffffu);
    if (!matches(0xffffffffu,status)) return 15;
    if (GetCurrentDirectoryW(1,NULL) || !matches(ERROR_INVALID_PARAMETER,status)) return 16;
    SetLastError(0u);
    if (!matches(0u,status)) return 17;

    if (*GetCommandLineW()!=L'B') return 42; /* Only Chromium hosts guest threads. */
    const DWORD main_id=GetCurrentThreadId();
    HANDLE a=CreateThread(NULL,0,run_child,&child[0],CREATE_SUSPENDED,NULL);
    HANDLE b=CreateThread(NULL,0,run_child,&child[1],CREATE_SUSPENDED,NULL);
    if (!a || !b || ResumeThread(a)!=1 || ResumeThread(b)!=1) return 18;
    const LONG main_status=0xc0000034;
    RtlNtStatusToDosError(main_status);
    k32_set(0xfdaa1188u);
    while (!InterlockedCompareExchange(&child[0].ready,0,0) ||
           !InterlockedCompareExchange(&child[1].ready,0,0)) {}
    const BOOL isolated=child[0].ready==1 && child[1].ready==1 &&
        child[0].id && child[1].id && child[0].id!=main_id && child[1].id!=main_id &&
        child[0].id!=child[1].id && matches(0xfdaa1188u,main_status);
    InterlockedExchange(&released,1);
    DWORD result_a=0,result_b=0;
    if (WaitForSingleObject(a,INFINITE)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(b,INFINITE)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(a,&result_a) || !GetExitCodeThread(b,&result_b) ||
        !CloseHandle(a) || !CloseHandle(b)) return 19;
    return isolated && result_a==42 && result_b==42 ? 42 : 20;
}
