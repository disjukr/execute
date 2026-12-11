/* SPDX-License-Identifier: MIT */
#include <windows.h>

struct suspend_probe_state {
    HANDLE ready, release;
    LONG running;
};

static DWORD WINAPI suspend_probe_worker(void *param)
{
    struct suspend_probe_state *state=param;
    if (!SetEvent(state->ready)) return 1;
    while (!InterlockedCompareExchange(&state->running,0,0)) {}
    return WaitForSingleObject(state->release,5000)==WAIT_OBJECT_0 ? 42 : 2;
}

static void check_thread_suspend(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    DWORD (WINAPI *suspend)(HANDLE)=(void *)GetProcAddress(kernel,"SuspendThread");
    HANDLE (WINAPI *open_thread)(DWORD,BOOL,DWORD)=(void *)GetProcAddress(kernel,"OpenThread");
    if (!suspend || !open_thread || GetProcAddress(base,"SuspendThread")!=(FARPROC)suspend ||
        GetProcAddress(base,"ResumeThread")!=GetProcAddress(kernel,"ResumeThread"))
        ExitProcess(239);

    struct suspend_probe_state state={CreateEventW(NULL,TRUE,FALSE,NULL),
        CreateEventW(NULL,TRUE,FALSE,NULL),0};
    DWORD tid,code;
    HANDLE thread=CreateThread(NULL,0,suspend_probe_worker,&state,CREATE_SUSPENDED,&tid);
    if (!state.ready || !state.release || !thread) ExitProcess(240);
    HANDLE query=open_thread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,tid);
    if (!query || suspend(query)!=MAXDWORD || GetLastError()!=ERROR_ACCESS_DENIED ||
        suspend(state.ready)!=MAXDWORD || GetLastError()!=ERROR_INVALID_HANDLE ||
        !CloseHandle(query)) ExitProcess(241);
    for (DWORD i=1;i<127;++i)
        if (suspend(thread)!=i) ExitProcess(242);
    if (suspend(thread)!=MAXDWORD || GetLastError()!=ERROR_SIGNAL_REFUSED) ExitProcess(243);
    for (DWORD i=127;i>1;--i)
        if (ResumeThread(thread)!=i) ExitProcess(244);
    if (WaitForSingleObject(state.ready,20)!=WAIT_TIMEOUT || ResumeThread(thread)!=1 ||
        WaitForSingleObject(state.ready,5000)!=WAIT_OBJECT_0) ExitProcess(245);
    if (suspend(thread)!=MAXDWORD || GetLastError()!=ERROR_NOT_SUPPORTED || ResumeThread(thread)!=0 ||
        suspend(GetCurrentThread())!=MAXDWORD || GetLastError()!=ERROR_NOT_SUPPORTED)
        ExitProcess(246);

    InterlockedExchange(&state.running,1);
    DWORD previous=MAXDWORD;
    for (unsigned i=0;i<500 && previous==MAXDWORD;++i) {
        previous=suspend(thread);
        if (previous==MAXDWORD) {
            if (GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(247);
            Sleep(1);
        }
    }
    if (previous!=0 || !SetEvent(state.release) ||
        WaitForSingleObject(thread,20)!=WAIT_TIMEOUT || ResumeThread(thread)!=1 ||
        WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || code!=42)
        ExitProcess(248);
    if (suspend(thread)!=MAXDWORD || GetLastError()!=ERROR_ACCESS_DENIED ||
        !CloseHandle(thread) || !CloseHandle(state.ready) || !CloseHandle(state.release))
        ExitProcess(249);
}
