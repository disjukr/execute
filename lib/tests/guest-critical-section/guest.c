/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"
#include "winerror.h"

#ifdef EXECUTE_TEST_ENTER_CS
/* Read the linked IAT value, not a constant comparison between different
 * function identifiers which the C compiler can fold before PE loading. */
extern NTSTATUS (WINAPI *volatile __imp_RtlEnterCriticalSection)(RTL_CRITICAL_SECTION *);
#endif
static CRITICAL_SECTION shared;
static volatile DWORD claimant_tid;
static volatile DWORD inside;

static BOOL unlocked(const CRITICAL_SECTION *cs)
{
    return cs->LockCount==-1 && !cs->RecursionCount && !cs->OwningThread;
}
static BOOL owned(const CRITICAL_SECTION *cs,DWORD tid,LONG recursion)
{
    return cs->OwningThread==(HANDLE)(ULONG_PTR)tid && cs->RecursionCount==recursion;
}
static DWORD WINAPI claimant(void *unused)
{
    claimant_tid=GetCurrentThreadId();
#ifdef EXECUTE_TEST_ENTER_CS
    SetLastError(0x140a);
#endif
    EnterCriticalSection(&shared);
#ifdef EXECUTE_TEST_ENTER_CS
    if (GetLastError()!=0x140a) return 90;
#endif
    if (!owned(&shared,claimant_tid,1) || inside!=1) return 91;
    inside=2;
    LeaveCriticalSection(&shared); /* scoped KernelBase import */
    return unlocked(&shared) ? 57 : 92;
}

#ifdef EXECUTE_TEST_INIT_CS_SPIN
static BOOL initialize_test_lock(CRITICAL_SECTION *lock)
{
    return InitializeCriticalSectionAndSpinCount(lock,0);
}
#else
static BOOL initialize_test_lock(CRITICAL_SECTION *lock)
{
    return InitializeCriticalSectionEx(lock,0,CRITICAL_SECTION_NO_DEBUG_INFO);
}
#endif

unsigned start(void)
{
    HMODULE module=GetModuleHandleW(L"kernelbase.dll");
    const HANDLE tid=(HANDLE)(ULONG_PTR)GetCurrentThreadId();
#ifdef EXECUTE_TEST_ENTER_CS
    if (!module || GetProcAddress(module,"EnterCriticalSection")!=(FARPROC)EnterCriticalSection ||
        GetProcAddress(module,(const char *)80)!=(FARPROC)EnterCriticalSection) return 168;
    if ((FARPROC)__imp_RtlEnterCriticalSection!=(FARPROC)EnterCriticalSection ||
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlEnterCriticalSection")!=(FARPROC)EnterCriticalSection)
        return 169;
#endif
#ifdef EXECUTE_TEST_INIT_CS_SPIN
    if (!module || GetProcAddress(module,"InitializeCriticalSectionAndSpinCount")!=(FARPROC)InitializeCriticalSectionAndSpinCount ||
        GetProcAddress(module,(const char *)78)!=(FARPROC)InitializeCriticalSectionAndSpinCount ||
        GetProcAddress(module,"LeaveCriticalSection")!=(FARPROC)LeaveCriticalSection) return 170;
    const ULONG processors=RtlGetCurrentPeb()->NumberOfProcessors;
    if (!processors || (GetCommandLineW()[0]==L'C' && processors!=1)) return 171;
    const DWORD spins[]={0,1,32,4096,0x80000020u,0x80000000u};
    for (unsigned i=0;i<sizeof(spins)/sizeof(*spins);++i) {
        CRITICAL_SECTION local;
        /* This is the actual Wine guest's tuning, not a claim about opaque
         * internal Windows fields or Windows' adaptive spin policy. */
        const DWORD expected=processors>1 ? (spins[i]&0x7fffffffu) : 0;
        SetLastError(0x1409);
        if (!InitializeCriticalSectionAndSpinCount(&local,spins[i]) ||
            !unlocked(&local) || local.SpinCount!=expected || GetLastError()!=0x1409) return 172;
        EnterCriticalSection(&local);
        EnterCriticalSection(&local);
        if (!owned(&local,(DWORD)(ULONG_PTR)tid,2)) return 173;
        LeaveCriticalSection(&local);
        if (!owned(&local,(DWORD)(ULONG_PTR)tid,1)) return 174;
        LeaveCriticalSection(&local);
        if (!unlocked(&local) || GetLastError()!=0x1409) return 175;
    }
#else
    if (!module || GetProcAddress(module,"InitializeCriticalSectionEx")!=(FARPROC)InitializeCriticalSectionEx ||
        GetProcAddress(module,"LeaveCriticalSection")!=(FARPROC)LeaveCriticalSection ||
        GetProcAddress(module,(const char *)76)!=(FARPROC)InitializeCriticalSectionEx ||
        GetProcAddress(module,(const char *)77)!=(FARPROC)LeaveCriticalSection) return 170;
    const DWORD expected_spin=RtlGetCurrentPeb()->NumberOfProcessors>1 ? 0x20 : 0;
    const DWORD flags[]={0,CRITICAL_SECTION_NO_DEBUG_INFO,1,CRITICAL_SECTION_NO_DEBUG_INFO|0xffffff};
    for (unsigned i=0;i<sizeof(flags)/sizeof(flags[0]);++i) {
        /* This temporary lock returns to idle and owns no external resource. */
        CRITICAL_SECTION local;
        for (SIZE_T j=0;j<sizeof(local);++j) ((volatile BYTE *)&local)[j]=0x6a;
        SetLastError(0x1409);
        if (!InitializeCriticalSectionEx(&local,0x80000020u,flags[i]) ||
            !unlocked(&local) || local.SpinCount!=expected_spin || local.LockSemaphore ||
            local.DebugInfo!=(void *)(LONG_PTR)-1 || GetLastError()!=0x1409) return 171+i;
        EnterCriticalSection(&local);
        EnterCriticalSection(&local);
        if (!owned(&local,(DWORD)(ULONG_PTR)tid,2) || local.LockCount!=1) return 173;
        LeaveCriticalSection(&local);
        if (!owned(&local,(DWORD)(ULONG_PTR)tid,1) || local.LockCount!=0) return 174;
        LeaveCriticalSection(&local);
        if (!unlocked(&local) || GetLastError()!=0x1409) return 175;
    }
    /* No permission or simulated fallback: unsupported control flags must
     * leave the caller's entire existing storage unchanged. */
    CRITICAL_SECTION invalid;
    for (SIZE_T i=0;i<sizeof(invalid);++i) ((volatile BYTE *)&invalid)[i]=0x6a;
    SetLastError(0x1410);
    if (InitializeCriticalSectionEx(&invalid,0,0x40000000u) ||
        GetLastError()!=ERROR_NOT_SUPPORTED) return 176;
    for (SIZE_T i=0;i<sizeof(invalid);++i) if (((volatile BYTE *)&invalid)[i]!=0x6a) return 177;
#endif
    if (GetCommandLineW()[0]!=L'W') return 42;

    if (!initialize_test_lock(&shared)) return 178;
    EnterCriticalSection(&shared);
    EnterCriticalSection(&shared);
    inside=1;
    HANDLE waiting=CreateThread(NULL,0,claimant,NULL,0,NULL);
    if (!waiting) return 179;
    /* The claimant has genuinely attempted the lock only when Wine has
     * incremented its exact live LockCount, not when a timer has elapsed. */
    for (unsigned i=0;i<200 && *(volatile LONG *)&shared.LockCount!=2;++i)
        if (WaitForSingleObject(waiting,10)!=WAIT_TIMEOUT) return 180;
    if (!claimant_tid || claimant_tid==(DWORD)(ULONG_PTR)tid ||
        *(volatile LONG *)&shared.LockCount!=2 || inside!=1 ||
        !owned(&shared,(DWORD)(ULONG_PTR)tid,2)) return 181;
    LeaveCriticalSection(&shared);
    if (WaitForSingleObject(waiting,10)!=WAIT_TIMEOUT || inside!=1 ||
        !owned(&shared,(DWORD)(ULONG_PTR)tid,1)) return 182;
    LeaveCriticalSection(&shared);
    DWORD code=0;
    if (WaitForSingleObject(waiting,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(waiting,&code) || code!=57) return code ? code : 183;
    if (!CloseHandle(waiting) || !unlocked(&shared) || inside!=2) return 184;
#ifndef EXECUTE_TEST_INIT_CS_SPIN
    if (shared.DebugInfo!=(void *)(LONG_PTR)-1 || shared.LockSemaphore) return 184;
#endif
    return 42;
}
