#include <windows.h>

static BOOL WINAPI ctrl_handler(DWORD event) { return event==CTRL_C_EVENT; }

void start(void)
{
    if (!SetConsoleCtrlHandler(NULL,TRUE) || !SetConsoleCtrlHandler(NULL,FALSE) ||
        !SetConsoleCtrlHandler(ctrl_handler,TRUE) || !SetConsoleCtrlHandler(ctrl_handler,TRUE) ||
        !SetConsoleCtrlHandler(ctrl_handler,FALSE) || !SetConsoleCtrlHandler(ctrl_handler,FALSE) ||
        SetConsoleCtrlHandler(ctrl_handler,FALSE) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(80);
    DWORD index=TlsAlloc();
    if (index==TLS_OUT_OF_INDEXES) ExitProcess(1);
    SetLastError(42);
    if (TlsGetValue(index) || GetLastError()!=ERROR_SUCCESS ||
        !TlsSetValue(index,(void *)0xcafebabe) || TlsGetValue(index)!=(void *)0xcafebabe ||
        !TlsFree(index)) ExitProcess(2);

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
    ExitProcess(42);
}
