#include <windows.h>

void start(void)
{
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
    ExitProcess(42);
}
