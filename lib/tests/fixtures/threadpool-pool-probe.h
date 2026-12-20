static void CALLBACK pool_probe_callback(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WORK work)
{
    HANDLE *events=context;
    if (!instance || !work || !SetEvent(events[0])) ExitProcess(187);
    if (events[1] && WaitForSingleObject(events[1],5000)!=WAIT_OBJECT_0) ExitProcess(188);
}

static void check_threadpool_pool(void)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    PTP_POOL (WINAPI *create)(void *)=(void *)GetProcAddress(base,"CreateThreadpool");
    void (WINAPI *set_max)(PTP_POOL,DWORD)=(void *)GetProcAddress(base,"SetThreadpoolThreadMaximum");
    BOOL (WINAPI *set_min)(PTP_POOL,DWORD)=(void *)GetProcAddress(base,"SetThreadpoolThreadMinimum");
    void (WINAPI *close_pool)(PTP_POOL)=(void *)GetProcAddress(base,"CloseThreadpool");
    if (!create || !set_max || !set_min || !close_pool) ExitProcess(189);

    PTP_WORK (WINAPI *create_work)(PTP_WORK_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(base,"CreateThreadpoolWork");
    void (WINAPI *submit)(PTP_WORK)=(void *)GetProcAddress(base,"SubmitThreadpoolWork");
    void (WINAPI *drain)(PTP_WORK,BOOL)=(void *)GetProcAddress(base,"WaitForThreadpoolWorkCallbacks");
    void (WINAPI *close_work)(PTP_WORK)=(void *)GetProcAddress(base,"CloseThreadpoolWork");
    if (!create_work || !submit || !drain || !close_work) ExitProcess(190);

    PTP_POOL serial=create(NULL),independent=create(NULL);
    if (!serial || !independent) ExitProcess(191);
    set_max(serial,1);
    if (!set_min(serial,1) || !set_min(independent,1)) ExitProcess(192);
    HANDLE first[]={CreateEventW(NULL,FALSE,FALSE,NULL),CreateEventW(NULL,FALSE,FALSE,NULL)};
    HANDLE second[]={CreateEventW(NULL,FALSE,FALSE,NULL),NULL};
    HANDLE other[]={CreateEventW(NULL,FALSE,FALSE,NULL),NULL};
    if (!first[0] || !first[1] || !second[0] || !other[0]) ExitProcess(193);

    TP_CALLBACK_ENVIRON environment;
    InitializeThreadpoolEnvironment(&environment);
    SetThreadpoolCallbackPool(&environment,serial);
    PTP_WORK one=create_work(pool_probe_callback,first,&environment);
    PTP_WORK two=create_work(pool_probe_callback,second,&environment);
    SetThreadpoolCallbackPool(&environment,independent);
    PTP_WORK separate=create_work(pool_probe_callback,other,&environment);
    if (!one || !two || !separate) ExitProcess(194);

    submit(one);
    if (WaitForSingleObject(first[0],3000)!=WAIT_OBJECT_0) ExitProcess(195);
    submit(two);
    submit(separate);
    if (WaitForSingleObject(other[0],3000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(second[0],20)!=WAIT_TIMEOUT)
        ExitProcess(196);
    set_max(serial,2);
    if (!set_min(serial,2) || WaitForSingleObject(second[0],3000)!=WAIT_OBJECT_0)
        ExitProcess(197);
    if (!SetEvent(first[1])) ExitProcess(198);
    drain(one,FALSE);
    drain(two,FALSE);
    drain(separate,FALSE);

    /* Closing the pool must preserve queued object and worker references. */
    set_max(serial,1);
    submit(one);
    if (WaitForSingleObject(first[0],3000)!=WAIT_OBJECT_0) ExitProcess(199);
    submit(two);
    close_pool(serial);
    if (!SetEvent(first[1]) || WaitForSingleObject(second[0],3000)!=WAIT_OBJECT_0)
        ExitProcess(200);
    drain(one,FALSE);
    drain(two,FALSE);
    close_work(one);
    close_work(two);
    close_work(separate);
    /* Like Windows, a minimum may raise an explicitly smaller maximum. */
    set_max(independent,1);
    if (!set_min(independent,33) || !set_min(independent,0)) ExitProcess(201);
    close_pool(independent);
    CloseHandle(first[0]);
    CloseHandle(first[1]);
    CloseHandle(second[0]);
    CloseHandle(other[0]);
}
