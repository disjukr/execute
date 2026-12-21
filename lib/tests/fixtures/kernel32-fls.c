#include <windows.h>
#include <stdint.h>

static DWORD slot;
static volatile DWORD calls, callback_tid;
static volatile uintptr_t callback_arg;
static const uintptr_t main_value=UINT64_C(0x123456789abc), child_value=UINT64_C(0x23456789abcd);

static __typeof__(&SwitchToFiber) switch_fiber;
static __typeof__(&IsThreadAFiber) is_fiber;
static void *parent, *child;
static DWORD fiber_slot;
static volatile DWORD phase, cleanups;

static void WINAPI fiber_cleanup(void *value)
{
    if (value!=(cleanups ? parent : child)) ExitProcess(31);
    cleanups++;
}

static void WINAPI child_fiber(void *arg)
{
    NT_TIB *tib=(NT_TIB *)NtCurrentTeb();
    volatile DWORD marker=0x2468;
    if (!is_fiber() || tib->FiberData!=child || arg!=&fiber_slot ||
        (uintptr_t)&marker<(uintptr_t)tib->StackLimit || (uintptr_t)&marker>=(uintptr_t)tib->StackBase ||
        FlsGetValue(slot) || FlsGetValue(fiber_slot) || !FlsSetValue(fiber_slot,child)) ExitProcess(22);
    phase=1;
    switch_fiber(parent);
    if (marker!=0x2468 || phase!=2 || FlsGetValue(fiber_slot)!=child || cleanups) ExitProcess(24);
    phase=3;
    switch_fiber(parent);
    ExitProcess(25);
}

static void check_fibers(HMODULE dll)
{
    __typeof__(&ConvertThreadToFiberEx) convert=(void *)GetProcAddress(dll,"ConvertThreadToFiberEx");
    __typeof__(&ConvertFiberToThread) revert=(void *)GetProcAddress(dll,"ConvertFiberToThread");
    __typeof__(&CreateFiberEx) create=(void *)GetProcAddress(dll,"CreateFiberEx");
    __typeof__(&DeleteFiber) destroy=(void *)GetProcAddress(dll,"DeleteFiber");
    is_fiber=(void *)GetProcAddress(dll,"IsThreadAFiber");
    switch_fiber=(void *)GetProcAddress(dll,"SwitchToFiber");
    if (!convert || !revert || !create || !destroy || !is_fiber || !switch_fiber ||
        is_fiber() || revert() || GetLastError()!=ERROR_ALREADY_THREAD) ExitProcess(18);
    NT_TIB *tib=(NT_TIB *)NtCurrentTeb();
    void *base=tib->StackBase, *limit=tib->StackLimit;
    fiber_slot=FlsAlloc(fiber_cleanup);
    parent=convert(&slot,FIBER_FLAG_FLOAT_SWITCH);
    if (!parent || !is_fiber() || tib->FiberData!=parent || *(void **)parent!=&slot ||
        convert(NULL,0) || GetLastError()!=ERROR_ALREADY_FIBER ||
        fiber_slot==FLS_OUT_OF_INDEXES || !FlsSetValue(fiber_slot,parent)) ExitProcess(19);
    child=create(0,0x20000,FIBER_FLAG_FLOAT_SWITCH,child_fiber,&fiber_slot);
    if (!child || child==parent) ExitProcess(21);
    switch_fiber(child);
    if (phase!=1 || tib->StackBase!=base || tib->StackLimit!=limit || tib->FiberData!=parent ||
        FlsGetValue(fiber_slot)!=parent || FlsGetValue(slot)!=(void *)main_value || cleanups) ExitProcess(23);
    phase=2;
    switch_fiber(child);
    if (phase!=3 || cleanups) ExitProcess(26);
    destroy(child);
    if (cleanups!=1 || !revert() || is_fiber() || FlsGetValue(fiber_slot)!=parent ||
        !FlsFree(fiber_slot) || cleanups!=2 || calls) ExitProcess(27);
}

static __typeof__(&GetThreadGroupAffinity) get_group;
static DWORD WINAPI local_worker(void *value)
{
    GROUP_AFFINITY group;
    return value==&slot && get_group(GetCurrentThread(),&group) &&
        !group.Group && group.Mask==1 ? 23 : 1;
}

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

static void check_get_value2(HMODULE kernel)
{
    typedef void *(WINAPI *getter)(DWORD);
    getter fiber=(getter)GetProcAddress(kernel,"FlsGetValue2");
    getter thread=(getter)GetProcAddress(kernel,"TlsGetValue2");
    DWORD tls=TlsAlloc();
    if (!fiber || !thread || tls==TLS_OUT_OF_INDEXES) ExitProcess(31);
    SetLastError(0x1234);
    if (fiber(slot) || thread(tls) || GetLastError()!=0x1234) ExitProcess(32);
    if (!TlsSetValue(tls,(void *)child_value) || !FlsSetValue(slot,(void *)main_value)) ExitProcess(33);
    SetLastError(0x5678);
    if (thread(tls)!=(void *)child_value || fiber(slot)!=(void *)main_value ||
        GetLastError()!=0x5678) ExitProcess(34);
    if (fiber(FLS_OUT_OF_INDEXES) || thread(TLS_OUT_OF_INDEXES) ||
        GetLastError()!=0x5678 || !TlsFree(tls)) ExitProcess(35);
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
    check_get_value2(kernel32);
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
        check_fibers(kernel32);
        DWORD worker_tid=0, code=0;
        __typeof__(&CreateRemoteThreadEx) start_local=(void *)GetProcAddress(kernel32,"CreateRemoteThreadEx");
        __typeof__(&InitializeProcThreadAttributeList) init=(void *)GetProcAddress(kernel32,"InitializeProcThreadAttributeList");
        __typeof__(&UpdateProcThreadAttribute) update=(void *)GetProcAddress(kernel32,"UpdateProcThreadAttribute");
        __typeof__(&DeleteProcThreadAttributeList) clear=(void *)GetProcAddress(kernel32,"DeleteProcThreadAttributeList");
        get_group=(void *)GetProcAddress(kernel32,"GetThreadGroupAffinity");
        if (!start_local || !init || !update || !clear || !get_group ||
            start_local(NULL,NULL,0,local_worker,&slot,0,NULL,&worker_tid) ||
            GetLastError()!=ERROR_INVALID_HANDLE || worker_tid) ExitProcess(16);
        ULONG_PTR buffer[16];
        SIZE_T bytes=sizeof(buffer);
        LPPROC_THREAD_ATTRIBUTE_LIST list=(void *)buffer;
        HANDLE self=GetCurrentProcess();
        if (!init(list,1,0,&bytes) || !update(list,0,PROC_THREAD_ATTRIBUTE_PARENT_PROCESS,&self,sizeof(self),NULL,NULL) ||
            start_local(self,NULL,0,local_worker,&slot,0,list,&worker_tid) ||
            GetLastError()!=ERROR_NOT_SUPPORTED || worker_tid) ExitProcess(28);
        clear(list);
        GROUP_AFFINITY group={0};
        if (!init(list,1,0,&bytes) || !update(list,0,PROC_THREAD_ATTRIBUTE_GROUP_AFFINITY,&group,sizeof(group),NULL,NULL) ||
            start_local(self,NULL,0,local_worker,&slot,0,list,&worker_tid) ||
            GetLastError()!=ERROR_INVALID_PARAMETER || worker_tid) ExitProcess(29);
        group.Mask=1;
        HANDLE local=start_local(self,NULL,0,local_worker,&slot,0,list,&worker_tid);
        clear(list);
        if (!local || !worker_tid || worker_tid==tid || WaitForSingleObject(local,5000)!=WAIT_OBJECT_0 ||
            !GetExitCodeThread(local,&code) || code!=23 || !CloseHandle(local) || calls) ExitProcess(17);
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
