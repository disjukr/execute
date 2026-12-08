#include <windows.h>
#include <stdint.h>

static DWORD slot;
static volatile DWORD calls, callback_tid;
static volatile uintptr_t callback_arg;
static const uintptr_t main_value=UINT64_C(0x123456789abc), child_value=UINT64_C(0x23456789abcd);

static void WINAPI cleanup(void *value)
{
    callback_arg=(uintptr_t)value;
    callback_tid=GetCurrentThreadId();
    calls++;
}

static DWORD WINAPI fls_worker(void *context)
{
    /* Create this thread's FLS record and prove the process slot is shared
       without leaking the creating thread's value. */
    const DWORD scratch=FlsAlloc(NULL);
    if (scratch==FLS_OUT_OF_INDEXES || scratch==slot) return 11;
    SetLastError(0x12f);
    if (FlsGetValue(slot) || GetLastError()!=ERROR_SUCCESS) return 12;
    if (!FlsSetValue(slot,(void *)child_value) || FlsGetValue(slot)!=(void *)child_value) return 13;
    if (!FlsFree(scratch) || calls) return 14;
    return 42;
}

void start(void)
{
    const HMODULE kernel32=GetModuleHandleW(L"kernel32.dll");
    typedef DWORD (WINAPI *alloc_fls)(PFLS_CALLBACK_FUNCTION);
    alloc_fls alloc=(alloc_fls)GetProcAddress(kernel32,"FlsAlloc");
    if (!alloc || !GetProcAddress(kernel32,"FlsFree") ||
        !GetProcAddress(kernel32,"FlsGetValue") || !GetProcAddress(kernel32,"FlsSetValue") ||
        GetProcAddress(kernel32,"RtlFlsAlloc"))
        ExitProcess(1);
    SetLastError(0x101);
    slot=alloc(cleanup);
    if (slot==FLS_OUT_OF_INDEXES || GetLastError()!=0x101) ExitProcess(2);
    if (FlsGetValue(slot) || GetLastError()!=ERROR_SUCCESS) ExitProcess(3);
    SetLastError(0x102);
    if (!FlsSetValue(slot,(void *)main_value) || GetLastError()!=0x102 ||
        FlsGetValue(slot)!=(void *)main_value || GetLastError()!=ERROR_SUCCESS) ExitProcess(4);
    typedef LONG (WINAPI *get_rtl_fls)(ULONG,void **);
    const HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    get_rtl_fls rtl_get=(get_rtl_fls)GetProcAddress(ntdll,"RtlFlsGetValue");
    void *same_storage=0;
    if (!rtl_get || rtl_get(slot,&same_storage) || same_storage!=(void *)main_value) ExitProcess(15);
    if (FlsGetValue(FLS_OUT_OF_INDEXES) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        FlsSetValue(FLS_OUT_OF_INDEXES,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        FlsFree(FLS_OUT_OF_INDEXES) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(5);
    const DWORD tid=GetCurrentThreadId();
    DWORD expected_calls=0;
    if (*GetCommandLineW()!='!') {
        DWORD worker_tid=0, code=0;
        const HANDLE thread=CreateThread(NULL,0,fls_worker,NULL,0,&worker_tid);
        if (!thread || worker_tid==tid || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
            !GetExitCodeThread(thread,&code) || code!=42 || !CloseHandle(thread)) ExitProcess(6);
        expected_calls=1;
        if (calls!=expected_calls || callback_tid!=worker_tid || callback_arg!=child_value ||
            FlsGetValue(slot)!=(void *)main_value) ExitProcess(7);
    }
    SetLastError(0x103);
    if (!FlsFree(slot) || GetLastError()!=0x103 || calls!=expected_calls+1 ||
        callback_tid!=tid || callback_arg!=main_value) ExitProcess(8);
    if (FlsFree(slot) || GetLastError()!=ERROR_INVALID_PARAMETER || calls!=expected_calls+1) ExitProcess(9);
    const DWORD reuse=FlsAlloc(NULL);
    SetLastError(0x104);
    if (reuse!=slot || FlsGetValue(reuse) || GetLastError()!=ERROR_SUCCESS ||
        !FlsFree(reuse) || calls!=expected_calls+1) ExitProcess(10);
    ExitProcess(42);
}
