#include <windows.h>

static int calls;
static BOOL WINAPI initialize(INIT_ONCE *once,void *data,void **out)
{
    if (++calls==1) return FALSE;
    *out=data;
    return TRUE;
}

static BOOL WINAPI ctrl_handler(DWORD event) { return event==CTRL_C_EVENT; }

void start(void)
{
    if (!SetConsoleCtrlHandler(NULL,TRUE) || !SetConsoleCtrlHandler(NULL,FALSE) ||
        !SetConsoleCtrlHandler(ctrl_handler,TRUE) || !SetConsoleCtrlHandler(ctrl_handler,TRUE) ||
        !SetConsoleCtrlHandler(ctrl_handler,FALSE) || !SetConsoleCtrlHandler(ctrl_handler,FALSE) ||
        SetConsoleCtrlHandler(ctrl_handler,FALSE) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(80);
    struct { INIT_ONCE once; DWORD guard; } onceState={INIT_ONCE_STATIC_INIT,42};
    BOOL pending=TRUE;
    void *context=NULL;
    if (InitOnceExecuteOnce(&onceState.once,initialize,&calls,&context) ||
        !InitOnceExecuteOnce(&onceState.once,initialize,&calls,&context) || context!=&calls ||
        !InitOnceExecuteOnce(&onceState.once,initialize,NULL,&context) || calls!=2 ||
        !InitOnceBeginInitialize(&onceState.once,INIT_ONCE_CHECK_ONLY,&pending,&context) ||
        pending || context!=&calls || onceState.guard!=42) ExitProcess(180);
    INIT_ONCE async=INIT_ONCE_STATIC_INIT;
    if (!InitOnceBeginInitialize(&async,INIT_ONCE_ASYNC,&pending,NULL) || !pending ||
        !InitOnceComplete(&async,INIT_ONCE_ASYNC,&calls) ||
        !InitOnceBeginInitialize(&async,INIT_ONCE_CHECK_ONLY,&pending,&context) || pending || context!=&calls)
        ExitProcess(181);
    DWORD index=TlsAlloc();
    if (index==TLS_OUT_OF_INDEXES) ExitProcess(1);
    SetLastError(42);
    if (TlsGetValue(index) || GetLastError()!=ERROR_SUCCESS ||
        !TlsSetValue(index,(void *)0xcafebabe) || TlsGetValue(index)!=(void *)0xcafebabe ||
        !TlsFree(index)) ExitProcess(2);
    /* A JIT can read and write PE32 TLS directly through the TEB. */
    void **slots=(void **)(__readfsdword(0x18)+0xe10);
    if (index>=TLS_MINIMUM_AVAILABLE || slots[index]) ExitProcess(81);
    index=TlsAlloc();
    if (index>=TLS_MINIMUM_AVAILABLE || !TlsSetValue(index,(void *)42) ||
        slots[index]!=(void *)42) ExitProcess(82);
    slots[index]=(void *)43;
    if (TlsGetValue(index)!=(void *)43 || !TlsFree(index) || slots[index]) ExitProcess(83);
    DWORD indices[TLS_MINIMUM_AVAILABLE+2];
    for (int i=0;i<ARRAYSIZE(indices);i++) {
        indices[i]=TlsAlloc();
        if (indices[i]==TLS_OUT_OF_INDEXES || TlsGetValue(indices[i])) ExitProcess(84);
    }
    index=indices[ARRAYSIZE(indices)-1];
    void **more=(void **)__readfsdword(0xf94);
    if (index<TLS_MINIMUM_AVAILABLE || !more || !TlsSetValue(index,(void *)44) ||
        more[index-TLS_MINIMUM_AVAILABLE]!=(void *)44) ExitProcess(85);
    for (int i=0;i<ARRAYSIZE(indices);i++) if (!TlsFree(indices[i])) ExitProcess(86);
    if (more[index-TLS_MINIMUM_AVAILABLE] || TlsFree(index) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(87);

    struct { CRITICAL_SECTION cs; DWORD sentinel; } state;
    _Static_assert(sizeof(state.cs)==24,"i386 critical section");
    for (int i=0;i<2;i++) {
        state.sentinel=42;
        if (i) {
            if (!InitializeCriticalSectionAndSpinCount(&state.cs,4000)) ExitProcess(3);
        } else InitializeCriticalSection(&state.cs);
        if (state.cs.LockCount!=-1 || state.cs.RecursionCount) ExitProcess(4);
        EnterCriticalSection(&state.cs);
        if (!TryEnterCriticalSection(&state.cs) || state.cs.RecursionCount!=2 ||
            state.cs.LockCount!=1 || state.cs.OwningThread!=ULongToHandle(GetCurrentThreadId())) ExitProcess(5);
        LeaveCriticalSection(&state.cs);
        LeaveCriticalSection(&state.cs);
        if (state.cs.LockCount!=-1 || state.cs.RecursionCount || state.cs.OwningThread) ExitProcess(6);
        DeleteCriticalSection(&state.cs);
        if (state.sentinel!=42) ExitProcess(7);
    }
    struct { SRWLOCK lock; DWORD sentinel; } srw;
    srw.sentinel=0xfebadeaf;
    srw.lock.Ptr=(void *)1;
    InitializeSRWLock(&srw.lock);
    if (srw.lock.Ptr || srw.sentinel!=0xfebadeaf) ExitProcess(8);
    AcquireSRWLockShared(&srw.lock);
    if (!TryAcquireSRWLockShared(&srw.lock) || TryAcquireSRWLockExclusive(&srw.lock)) ExitProcess(9);
    ReleaseSRWLockShared(&srw.lock);
    ReleaseSRWLockShared(&srw.lock);
    AcquireSRWLockExclusive(&srw.lock);
    if (TryAcquireSRWLockShared(&srw.lock)) ExitProcess(10);
    ReleaseSRWLockExclusive(&srw.lock);
    if (!TryAcquireSRWLockExclusive(&srw.lock)) ExitProcess(11);
    ReleaseSRWLockExclusive(&srw.lock);
    if (srw.sentinel!=0xfebadeaf) ExitProcess(12);
    struct { SLIST_HEADER head; DWORD sentinel; } list;
    SLIST_ENTRY first,second;
    list.sentinel=42;
    InitializeSListHead(&list.head);
    if (QueryDepthSList(&list.head) || InterlockedPopEntrySList(&list.head) ||
        InterlockedPushEntrySList(&list.head,&first) ||
        InterlockedPushEntrySList(&list.head,&second)!=&first ||
        QueryDepthSList(&list.head)!=2 || second.Next!=&first) ExitProcess(13);
    if (InterlockedPopEntrySList(&list.head)!=&second || QueryDepthSList(&list.head)!=1 ||
        InterlockedFlushSList(&list.head)!=&first || InterlockedFlushSList(&list.head) ||
        list.sentinel!=42) ExitProcess(14);
    DWORD reserve=1;
    if (!SetThreadStackGuarantee(&reserve) || reserve) ExitProcess(15);
    reserve=0;
    if (!SetThreadStackGuarantee(&reserve) || reserve!=4096) ExitProcess(16);
    reserve=0x40000000;
    if (SetThreadStackGuarantee(&reserve) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(17);
    if (!InitializeCriticalSectionEx(&state.cs,800,CRITICAL_SECTION_NO_DEBUG_INFO) ||
        state.cs.LockCount!=-1 || state.sentinel!=42) ExitProcess(18);
    DeleteCriticalSection(&state.cs);
    const DWORD key[]={0,1,0xcafebabe,MAXDWORD};
    for (int i=0;i<4;i++) if (DecodePointer(EncodePointer((void *)key[i]))!=(void *)key[i]) ExitProcess(19);
    SYSTEM_INFO native,guest;
    GetNativeSystemInfo(&native);
    GetSystemInfo(&guest);
    if (native.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_AMD64 ||
        guest.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_INTEL || native.dwPageSize!=4096) ExitProcess(21);
    ULONGLONG tick=GetTickCount64();
    if ((DWORD)(GetTickCount()-(DWORD)tick)>1000) ExitProcess(22);
    DWORD old;
    if (!SetThreadErrorMode(SEM_FAILCRITICALERRORS,&old) || GetThreadErrorMode()!=SEM_FAILCRITICALERRORS ||
        !SetThreadErrorMode(old,NULL)) ExitProcess(23);
    BOOL in_job=TRUE;
    if (!IsProcessInJob(GetCurrentProcess(),NULL,&in_job) || in_job || IsThreadAFiber() ||
        IsProcessInJob(GetCurrentProcess(),(HANDLE)1,&in_job) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(90);
    if (!HeapValidate(GetProcessHeap(),0,NULL)) ExitProcess(92);
    FILETIME local,utc;
    if (!DosDateTimeToFileTime(0x5821,0,&local) ||
        !LocalFileTimeToFileTime(&local,&utc)) ExitProcess(93);
    /* This fixture runs without a filesystem provider. */
    DWORD sectors=42,bytes=43;
    if (GetDiskFreeSpaceA("C:\\",&sectors,&bytes,NULL,NULL) ||
        GetLastError()!=ERROR_NOT_SUPPORTED || sectors!=42 || bytes!=43) ExitProcess(94);
    ExitProcess(42);
}
