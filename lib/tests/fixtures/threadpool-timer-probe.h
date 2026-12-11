static HANDLE timer_signal;
static HANDLE timer_delay;
static PTP_TIMER expected_timer;
static DWORD initiating_thread;
static volatile LONG timer_calls;

static void CALLBACK timer_callback(PTP_CALLBACK_INSTANCE instance,void *context,PTP_TIMER timer)
{
    if (!instance || context!=&timer_calls || timer!=expected_timer || GetCurrentThreadId()==initiating_thread)
        ExitProcess(84);
    InterlockedIncrement(&timer_calls);
    if (!SetEvent(timer_signal)) ExitProcess(85);
}

static FILETIME timer_filetime(ULONGLONG value)
{
    return (FILETIME){(DWORD)value,(DWORD)(value>>32)};
}

static PTP_WAIT expected_wait;
static volatile LONG wait_calls;
static volatile DWORD wait_reason;

static void CALLBACK simple_callback(PTP_CALLBACK_INSTANCE instance,void *context)
{
    if (!instance || context!=timer_signal || GetCurrentThreadId()==initiating_thread || !SetEvent(context))
        ExitProcess(120);
}

static void CALLBACK wait_callback(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WAIT wait,TP_WAIT_RESULT result)
{
    if (!instance || context!=timer_signal || wait!=expected_wait || GetCurrentThreadId()==initiating_thread)
        ExitProcess(121);
    InterlockedIncrement(&wait_calls);
    wait_reason=result;
    if (!SetEvent(context)) ExitProcess(122);
}

static void check_threadpool_wait(HMODULE kernel)
{
    BOOL (WINAPI *submit)(PTP_SIMPLE_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"TrySubmitThreadpoolCallback");
    PTP_WAIT (WINAPI *create)(PTP_WAIT_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolWait");
    void (WINAPI *set)(PTP_WAIT,HANDLE,PFILETIME)=(void *)GetProcAddress(kernel,"SetThreadpoolWait");
    BOOL (WINAPI *set_ex)(PTP_WAIT,HANDLE,PFILETIME,PVOID)=(void *)GetProcAddress(kernel,"SetThreadpoolWaitEx");
    void (WINAPI *drain)(PTP_WAIT,BOOL)=(void *)GetProcAddress(kernel,"WaitForThreadpoolWaitCallbacks");
    void (WINAPI *close)(PTP_WAIT)=(void *)GetProcAddress(kernel,"CloseThreadpoolWait");
    if (!submit || !create || !set || !set_ex || !drain || !close) ExitProcess(123);
    if (!submit(simple_callback,timer_signal,NULL) || WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0)
        ExitProcess(124);
    expected_wait=create(wait_callback,timer_signal,NULL);
    if (!expected_wait) ExitProcess(125);

    set(expected_wait,timer_delay,NULL);
    if (!SetEvent(timer_delay) || WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0) ExitProcess(126);
    drain(expected_wait,FALSE);
    if (wait_calls!=1 || wait_reason!=WAIT_OBJECT_0 || WaitForSingleObject(timer_delay,0)!=WAIT_TIMEOUT)
        ExitProcess(127);

    FILETIME due=timer_filetime((ULONGLONG)-400000);
    set(expected_wait,timer_delay,&due);
    if (WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0) ExitProcess(128);
    drain(expected_wait,FALSE);
    if (wait_calls!=2 || wait_reason!=WAIT_TIMEOUT) ExitProcess(129);

    set(expected_wait,timer_delay,NULL);
    if (!set_ex(expected_wait,NULL,NULL,NULL) || set_ex(expected_wait,NULL,NULL,NULL) ||
        !SetEvent(timer_delay) || WaitForSingleObject(timer_delay,0)!=WAIT_OBJECT_0)
        ExitProcess(130);
    drain(expected_wait,TRUE);
    set(expected_wait,timer_delay,NULL);
    close(expected_wait);
    if (!SetEvent(timer_delay) || WaitForSingleObject(timer_signal,100)!=WAIT_TIMEOUT || wait_calls!=2)
        ExitProcess(131);
}

static void check_threadpool_timer(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    FARPROC unwind=GetProcAddress(kernel,"RtlUnwindEx");
    if (!unwind || unwind!=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlUnwindEx")) ExitProcess(132);
    PTP_TIMER (WINAPI *create)(PTP_TIMER_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolTimer");
    void (WINAPI *set)(PTP_TIMER,PFILETIME,DWORD,DWORD)=(void *)GetProcAddress(kernel,"SetThreadpoolTimer");
    void (WINAPI *wait)(PTP_TIMER,BOOL)=(void *)GetProcAddress(kernel,"WaitForThreadpoolTimerCallbacks");
    void (WINAPI *close)(PTP_TIMER)=(void *)GetProcAddress(kernel,"CloseThreadpoolTimer");
    BOOL (WINAPI *set_ex)(PTP_TIMER,PFILETIME,DWORD,DWORD)=(void *)GetProcAddress(kernel,"SetThreadpoolTimerEx");
    if (!create || !set || !wait || !close || !set_ex || create(NULL,NULL,NULL)) ExitProcess(86);
    timer_signal=CreateEventW(NULL,FALSE,FALSE,NULL);
    timer_delay=CreateEventW(NULL,FALSE,FALSE,NULL);
    initiating_thread=GetCurrentThreadId();
    expected_timer=create(timer_callback,(void *)&timer_calls,NULL);
    if (!timer_signal || !timer_delay || !expected_timer) ExitProcess(87);

    FILETIME due=timer_filetime((ULONGLONG)-300000);
    set(expected_timer,&due,0,5);
    if (WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0) ExitProcess(88);
    wait(expected_timer,FALSE);
    if (timer_calls!=1) ExitProcess(89);

    GetSystemTimeAsFileTime(&due);
    due=timer_filetime(((ULONGLONG)due.dwHighDateTime<<32|due.dwLowDateTime)+1000000);
    set(expected_timer,&due,0,0);
    if (WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0) ExitProcess(90);
    wait(expected_timer,FALSE);
    if (timer_calls!=2) ExitProcess(91);

    due=timer_filetime(0);
    set(expected_timer,&due,50,10);
    for (int i=0;i<2;i++) if (WaitForSingleObject(timer_signal,5000)!=WAIT_OBJECT_0) ExitProcess(92);
    if (!set_ex(expected_timer,NULL,0,0) || set_ex(expected_timer,NULL,0,0)) ExitProcess(95);
    wait(expected_timer,TRUE);
    LONG count=timer_calls;
    if (count<4 || WaitForSingleObject(timer_delay,160)!=WAIT_TIMEOUT || timer_calls!=count) ExitProcess(93);

    due=timer_filetime((ULONGLONG)-1500000);
    set(expected_timer,&due,0,0);
    close(expected_timer);
    if (WaitForSingleObject(timer_delay,250)!=WAIT_TIMEOUT || timer_calls!=count ||
        !timer_signal || !timer_delay) ExitProcess(94);
    check_threadpool_wait(kernel);
    if (!CloseHandle(timer_signal) || !CloseHandle(timer_delay)) ExitProcess(94);
}
