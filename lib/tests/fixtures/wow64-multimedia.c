#include <windows.h>
#include <mmsystem.h>

static HANDLE arrived;
static DWORD main_tid;
static LONG calls;
static void CALLBACK tick(UINT id,UINT msg,DWORD_PTR user,DWORD_PTR a,DWORD_PTR b)
{
    if (!id || msg || a || b || user!=0xfedc9876 || GetCurrentThreadId()==main_tid)
        ExitProcess(1);
    if (InterlockedIncrement(&calls)==2) SetEvent(arrived);
}
static void timers(void)
{
    main_tid=GetCurrentThreadId();
    arrived=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!arrived || timeSetEvent(0,0,tick,0,TIME_PERIODIC)) ExitProcess(2);
    UINT later=timeSetEvent(60000,0,(LPTIMECALLBACK)arrived,0,TIME_CALLBACK_EVENT_SET);
    if (!later) ExitProcess(3);
    Sleep(30);
    UINT timer=timeSetEvent(12,1,tick,0xfedc9876,TIME_PERIODIC|TIME_KILL_SYNCHRONOUS);
    if (!timer || timer==later || WaitForSingleObject(arrived,5000)!=WAIT_OBJECT_0 ||
        timeKillEvent(timer)!=TIMERR_NOERROR || timeKillEvent(timer)!=TIMERR_NOCANDO) ExitProcess(4);
    LONG before=InterlockedCompareExchange(&calls,0,0);
    if (before<2 || timeKillEvent(later)!=TIMERR_NOERROR) ExitProcess(5);
    Sleep(40);
    if (InterlockedCompareExchange(&calls,0,0)!=before) ExitProcess(6);
    for (int n=0;n<3;n++) {
        if (!timeSetEvent(18,0,(LPTIMECALLBACK)arrived,0,TIME_CALLBACK_EVENT_SET) ||
            WaitForSingleObject(arrived,5000)!=WAIT_OBJECT_0) ExitProcess(7);
    }
    CloseHandle(arrived);
}
void start(void)
{
    timers();
    ExitProcess(42);
}
