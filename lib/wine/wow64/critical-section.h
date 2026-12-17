/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Operate on the application's 24-byte i386 CRITICAL_SECTION. The native
 * layout has wider handles and must never be written to the same storage. */
_Static_assert(sizeof(CRITICAL_SECTION)==24,"CRITICAL_SECTION32");
_Static_assert(sizeof(SRWLOCK)==4,"SRWLOCK32");
void WINAPI PortInitializeSRWLock(SRWLOCK *lock) { lock->Ptr=NULL; }

LONG WINAPI PortInterlockedIncrement(volatile LONG *v) { return InterlockedIncrement(v); }
LONG WINAPI PortInterlockedDecrement(volatile LONG *v) { return InterlockedDecrement(v); }
LONG WINAPI PortInterlockedExchange(volatile LONG *v,LONG n) { return InterlockedExchange(v,n); }
LONG WINAPI PortInterlockedCompareExchange(volatile LONG *v,LONG n,LONG expected)
{
    return InterlockedCompareExchange(v,n,expected);
}
BOOL WINAPI PortInitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs,DWORD spins)
{
    SYSTEM_INFO info;
    if (spins) GetSystemInfo(&info);
    *cs=(CRITICAL_SECTION){.DebugInfo=(void *)~(ULONG_PTR)0,.LockCount=-1,
        .SpinCount=spins && info.dwNumberOfProcessors>1 ? spins&0x7fffffff : 0};
    return TRUE;
}
void WINAPI PortInitializeCriticalSection(CRITICAL_SECTION *cs)
{
    PortInitializeCriticalSectionAndSpinCount(cs,0);
}
void WINAPI PortDeleteCriticalSection(CRITICAL_SECTION *cs)
{
    *cs=(CRITICAL_SECTION){.LockCount=-1};
}
NTSTATUS WINAPI GuestCriticalWait(HANDLE *);
void WINAPI GuestCriticalWake(HANDLE *);
#define RtlpWaitForCriticalSection(cs) GuestCriticalWait(&(cs)->LockSemaphore)
#define RtlpUnWaitCriticalSection(cs) GuestCriticalWake(&(cs)->LockSemaphore)
void WINAPI GuestRaiseStatus(NTSTATUS);
#define RtlRaiseStatus(s) GuestRaiseStatus(s)
#define GetCurrentThreadId() __readfsdword(0x24)
#define RtlEnterCriticalSection enter_cs32
#define RtlLeaveCriticalSection leave_cs32
#define RtlTryEnterCriticalSection PortTryEnterCriticalSection
#define ERR(...) ((void)0)
#include "wine-critical32.inc"

void WINAPI PortEnterCriticalSection(CRITICAL_SECTION *cs) { enter_cs32(cs); }
void WINAPI PortLeaveCriticalSection(CRITICAL_SECTION *cs) { leave_cs32(cs); }
