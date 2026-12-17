/* The pool runs in the 32-bit DLL, including callbacks and private locks.
 * Only waits, clocks and creation of guest threads cross the ABI boundary. */
HANDLE WINAPI PortCreateThread(SECURITY_ATTRIBUTES *,SIZE_T,LPTHREAD_START_ROUTINE,LPVOID,DWORD,DWORD *);
BOOL WINAPI PortFreeLibrary(HMODULE);
void WINAPI PortEnterCriticalSection(CRITICAL_SECTION *);
void WINAPI PortLeaveCriticalSection(CRITICAL_SECTION *);
NTSTATUS WINAPI GuestWaitAddress(const void *,const void *,SIZE_T,const LARGE_INTEGER *);
unsigned WINAPI GuestGuiRequest(HWND,unsigned,unsigned,unsigned *);
#define start_timer_thread PortCreateThread
#define close_timer_thread CloseHandle
#define timer_process_heap GetProcessHeap
#define timer_heap_alloc HeapAlloc
#define timer_heap_free HeapFree
#define FreeLibrary PortFreeLibrary
#define GuiRequest GuestGuiRequest

static void NtQuerySystemTime(LARGE_INTEGER *time)
{
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    time->LowPart=now.dwLowDateTime;
    time->HighPart=now.dwHighDateTime;
}

static void NtQueryPerformanceCounter(LARGE_INTEGER *counter,LARGE_INTEGER *frequency)
{
    QueryPerformanceCounter(counter);
    if (frequency) QueryPerformanceFrequency(frequency);
}

#define RtlWaitOnAddress GuestWaitAddress
#define RtlEnterCriticalSection PortEnterCriticalSection
#define RtlLeaveCriticalSection PortLeaveCriticalSection
#define RtlReleaseSRWLockExclusive ReleaseSRWLockExclusive
#define RtlReleaseSRWLockShared ReleaseSRWLockShared
#define RtlAcquireSRWLockExclusive AcquireSRWLockExclusive
#define RtlAcquireSRWLockShared AcquireSRWLockShared
#define RtlWakeAddressSingle WakeByAddressSingle
#define RtlWakeAddressAll WakeByAddressAll
#include "wine-cv32.inc"

static BOOL condition_result(NTSTATUS status)
{
    if (!status) return TRUE;
    SetLastError(status==STATUS_TIMEOUT ? ERROR_TIMEOUT : ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL WINAPI SleepConditionVariableSRW(CONDITION_VARIABLE *cv,SRWLOCK *lock,DWORD ms,ULONG flags)
{
    LARGE_INTEGER timeout={.QuadPart=-10000ll*ms};
    return condition_result(RtlSleepConditionVariableSRW(cv,lock,ms==INFINITE ? NULL : &timeout,flags));
}

BOOL WINAPI SleepConditionVariableCS(CONDITION_VARIABLE *cv,CRITICAL_SECTION *cs,DWORD ms)
{
    LARGE_INTEGER timeout={.QuadPart=-10000ll*ms};
    return condition_result(RtlSleepConditionVariableCS(cv,cs,ms==INFINITE ? NULL : &timeout));
}

void WINAPI InitializeConditionVariable(CONDITION_VARIABLE *cv) { cv->Ptr=NULL; }
void WINAPI WakeConditionVariable(CONDITION_VARIABLE *cv) { RtlWakeConditionVariable(cv); }
void WINAPI WakeAllConditionVariable(CONDITION_VARIABLE *cv) { RtlWakeAllConditionVariable(cv); }

/* Wine compiler-rt division for 64-bit deadlines and performance ticks. */
#include "udivmoddi4.c"
#include "udivdi3.c"
#include "divdi3.c"
