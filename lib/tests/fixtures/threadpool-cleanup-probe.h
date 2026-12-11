static LONG cleanup_canceled,cleanup_ran;
static LONG cleanup_blockers;
static HANDLE cleanup_workers_ready,cleanup_release_workers;
enum { cleanup_guest_worker_limit=32 };

static void CALLBACK cleanup_cancel(void *object,void *group)
{
    if (group!=&cleanup_canceled) ExitProcess(164);
    InterlockedOr(&cleanup_canceled,(LONG)(ULONG_PTR)object);
}

static void CALLBACK cleanup_timer(PTP_CALLBACK_INSTANCE instance,void *context,PTP_TIMER timer)
{
    ExitProcess(165);
}

static void CALLBACK cleanup_wait(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WAIT wait,TP_WAIT_RESULT result)
{
    ExitProcess(165);
}

static void CALLBACK cleanup_work(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WORK work)
{
    if (!instance || !work || context!=&cleanup_ran) ExitProcess(165);
    InterlockedIncrement(&cleanup_ran);
}

static void CALLBACK cleanup_simple(PTP_CALLBACK_INSTANCE instance,void *context)
{
    if (!instance || context!=&cleanup_ran) ExitProcess(165);
    InterlockedIncrement(&cleanup_ran);
}

static void CALLBACK cleanup_block(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WORK work)
{
    if (InterlockedIncrement(&cleanup_blockers)==cleanup_guest_worker_limit)
        SetEvent(cleanup_workers_ready);
    if (WaitForSingleObject(cleanup_release_workers,10000)!=WAIT_OBJECT_0) ExitProcess(171);
}

static void check_threadpool_cleanup(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    PTP_CLEANUP_GROUP (WINAPI *create_group)(void)=(void *)GetProcAddress(kernel,"CreateThreadpoolCleanupGroup");
    void (WINAPI *members)(PTP_CLEANUP_GROUP,BOOL,void *)=
        (void *)GetProcAddress(kernel,"CloseThreadpoolCleanupGroupMembers");
    void (WINAPI *close_group)(PTP_CLEANUP_GROUP)=(void *)GetProcAddress(kernel,"CloseThreadpoolCleanupGroup");
    PTP_WORK (WINAPI *create_work)(PTP_WORK_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolWork");
    void (WINAPI *submit)(PTP_WORK)=(void *)GetProcAddress(kernel,"SubmitThreadpoolWork");
    void (WINAPI *drain)(PTP_WORK,BOOL)=(void *)GetProcAddress(kernel,"WaitForThreadpoolWorkCallbacks");
    void (WINAPI *close_work)(PTP_WORK)=(void *)GetProcAddress(kernel,"CloseThreadpoolWork");
    PTP_TIMER (WINAPI *create_timer)(PTP_TIMER_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolTimer");
    void (WINAPI *set_timer)(PTP_TIMER,PFILETIME,DWORD,DWORD)=(void *)GetProcAddress(kernel,"SetThreadpoolTimer");
    PTP_WAIT (WINAPI *create_wait)(PTP_WAIT_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolWait");
    void (WINAPI *set_wait)(PTP_WAIT,HANDLE,PFILETIME)=(void *)GetProcAddress(kernel,"SetThreadpoolWait");
    BOOL (WINAPI *submit_simple)(PTP_SIMPLE_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"TrySubmitThreadpoolCallback");
    if (!create_group || !members || !close_group || !create_work || !submit || !drain || !close_work ||
        !create_timer || !set_timer || !create_wait || !set_wait || !submit_simple) ExitProcess(166);

    PTP_CLEANUP_GROUP group=create_group();
    TP_CALLBACK_ENVIRON environment={.Version=3,.CleanupGroup=group,.CleanupGroupCancelCallback=cleanup_cancel,
        .CallbackPriority=TP_CALLBACK_PRIORITY_NORMAL,.Size=sizeof(environment)};
    HANDLE signal=CreateEventW(NULL,FALSE,FALSE,NULL);
    PTP_WORK individual=create_work(cleanup_work,(void *)8,&environment);
    PTP_TIMER timer=create_timer(cleanup_timer,(void *)2,&environment);
    PTP_WAIT wait=create_wait(cleanup_wait,(void *)4,&environment);
    if (!group || !individual || !signal || !timer || !wait ||
        !create_work(cleanup_work,(void *)1,&environment)) ExitProcess(167);
    close_work(individual);
    const ULONGLONG offset=(ULONGLONG)-300000000;
    FILETIME due={(DWORD)offset,(DWORD)(offset>>32)};
    set_timer(timer,&due,0,0);
    set_wait(wait,signal,NULL);
    members(group,TRUE,&cleanup_canceled);
    if (cleanup_canceled!=7 || cleanup_ran || !SetEvent(signal)) ExitProcess(168);
    CloseHandle(signal);

    PTP_WORK work=create_work(cleanup_work,&cleanup_ran,&environment);
    if (!work || !submit_simple(cleanup_simple,&cleanup_ran,&environment)) ExitProcess(169);
    submit(work);
    submit(work);
    members(group,FALSE,NULL);
    if (cleanup_ran!=3 || cleanup_canceled!=7) ExitProcess(170);

    /* Occupy every guest worker so the group callback is still queued. */
    cleanup_workers_ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    cleanup_release_workers=CreateEventW(NULL,TRUE,FALSE,NULL);
    PTP_WORK blockers=create_work(cleanup_block,NULL,NULL);
    PTP_WORK queued=create_work(cleanup_work,(void *)16,&environment);
    if (!cleanup_workers_ready || !cleanup_release_workers || !blockers || !queued) ExitProcess(172);
    for (unsigned i=0;i<cleanup_guest_worker_limit;++i) submit(blockers);
    if (WaitForSingleObject(cleanup_workers_ready,10000)!=WAIT_OBJECT_0) ExitProcess(173);
    submit(queued);
    members(group,TRUE,&cleanup_canceled);
    if (cleanup_canceled!=23 || cleanup_ran!=3 || !SetEvent(cleanup_release_workers)) ExitProcess(174);
    drain(blockers,FALSE);
    close_work(blockers);
    CloseHandle(cleanup_workers_ready);
    CloseHandle(cleanup_release_workers);
    close_group(group);
}
