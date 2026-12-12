#include <windows.h>

struct callback_state {
    HANDLE reached,release;
    DWORD caller;
    volatile LONG calls;
    LONG notify_on;
};

static void CALLBACK timer_callback(void *arg,BOOLEAN expired)
{
    struct callback_state *state=arg;
    if (!expired || GetCurrentThreadId()==state->caller) ExitProcess(2);
    if (InterlockedIncrement(&state->calls)==state->notify_on && !SetEvent(state->reached))
        ExitProcess(3);
    if (state->release && WaitForSingleObject(state->release,5000)!=WAIT_OBJECT_0)
        ExitProcess(4);
}

struct deletion_state {
    HANDLE timer,entered;
};

static DWORD WINAPI delete_and_wait(void *arg)
{
    struct deletion_state *state=arg;
    if (!SetEvent(state->entered)) return 5;
    return DeleteTimerQueueTimer(NULL,state->timer,INVALID_HANDLE_VALUE) ? 42 : 6;
}

void start(void)
{
    HANDLE reached=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE release=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE completion=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE timer=NULL;
    if (!reached || !release || !completion) ExitProcess(7);
    struct callback_state state={reached,NULL,GetCurrentThreadId(),0,1};
    if (CreateTimerQueueTimer(NULL,NULL,timer_callback,&state,0,0,0) ||
        GetLastError()!=ERROR_INVALID_PARAMETER ||
        CreateTimerQueueTimer(&timer,completion,timer_callback,&state,0,0,0) ||
        GetLastError()!=ERROR_INVALID_HANDLE || timer ||
        DeleteTimerQueueTimer(NULL,completion,NULL) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(8);

    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,1000,0,0) ||
        !DeleteTimerQueueTimer(NULL,timer,NULL) ||
        WaitForSingleObject(reached,0)!=WAIT_TIMEOUT || state.calls)
        ExitProcess(9);
    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,1000,0,0) ||
        !DeleteTimerQueueTimer(NULL,timer,completion) ||
        WaitForSingleObject(completion,0)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(reached,0)!=WAIT_TIMEOUT || state.calls)
        ExitProcess(10);

    state.release=release;
    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,0,0,WT_EXECUTELONGFUNCTION) ||
        WaitForSingleObject(reached,5000)!=WAIT_OBJECT_0)
        ExitProcess(11);
    if (DeleteTimerQueueTimer(NULL,timer,completion) || GetLastError()!=ERROR_IO_PENDING ||
        WaitForSingleObject(completion,0)!=WAIT_TIMEOUT ||
        !SetEvent(release) || WaitForSingleObject(completion,5000)!=WAIT_OBJECT_0 ||
        state.calls!=1 || DeleteTimerQueueTimer(NULL,timer,NULL) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(12);

    state.calls=0;
    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,0,0,0) ||
        WaitForSingleObject(reached,5000)!=WAIT_OBJECT_0)
        ExitProcess(13);
    struct deletion_state deletion={timer,completion};
    HANDLE remover=CreateThread(NULL,0,delete_and_wait,&deletion,0,NULL);
    DWORD result;
    if (!remover || WaitForSingleObject(completion,5000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(remover,50)!=WAIT_TIMEOUT ||
        !SetEvent(release) || WaitForSingleObject(remover,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(remover,&result) || result!=42 || !CloseHandle(remover))
        ExitProcess(14);

    state.release=NULL;
    state.calls=0;
    state.notify_on=2;
    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,0,50,WT_EXECUTEONLYONCE) ||
        WaitForSingleObject(reached,5000)!=WAIT_OBJECT_0 ||
        !DeleteTimerQueueTimer(NULL,timer,INVALID_HANDLE_VALUE))
        ExitProcess(15);
    LONG calls=state.calls;
    if (calls<2 || WaitForSingleObject(reached,100)!=WAIT_TIMEOUT || state.calls!=calls)
        ExitProcess(16);

    state.calls=0;
    state.notify_on=1;
    if (!CreateTimerQueueTimer(&timer,NULL,timer_callback,&state,0,0,WT_EXECUTEONLYONCE) ||
        WaitForSingleObject(reached,5000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(reached,250)!=WAIT_TIMEOUT ||
        !DeleteTimerQueueTimer(NULL,timer,INVALID_HANDLE_VALUE) || state.calls!=1)
        ExitProcess(17);
    if (!CloseHandle(reached) || !CloseHandle(release) || !CloseHandle(completion)) ExitProcess(18);
    ExitProcess(42);
}
