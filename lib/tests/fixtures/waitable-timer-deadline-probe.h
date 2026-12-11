#include <stdint.h>

static void check_extreme_waitable_timer_deadlines(void)
{
    const int64_t deadlines[]={-INT64_MAX,INT64_MIN};
    HANDLE timer=CreateWaitableTimerW(NULL,FALSE,NULL);
    if (!timer) ExitProcess(769);
    for (unsigned i=0;i<ARRAYSIZE(deadlines);++i) {
        LARGE_INTEGER due={.QuadPart=deadlines[i]};
        if (!SetWaitableTimer(timer,&due,0,NULL,NULL,FALSE)) ExitProcess(770+i);
        if (WaitForSingleObject(timer,20)!=WAIT_TIMEOUT ||
            !CancelWaitableTimer(timer) || WaitForSingleObject(timer,0)!=WAIT_TIMEOUT)
            ExitProcess(772+i);
        due.QuadPart=-200000;
        if (!SetWaitableTimer(timer,&due,0,NULL,NULL,FALSE) ||
            WaitForSingleObject(timer,3000)!=WAIT_OBJECT_0 ||
            WaitForSingleObject(timer,0)!=WAIT_TIMEOUT)
            ExitProcess(774+i);
    }
    if (!CloseHandle(timer)) ExitProcess(776);
}
