static DWORD work_initiator;
static LONG work_calls;
static PTP_WORK expected_work;
static HANDLE first_started,second_started,release_first;
static HMODULE work_module;
static BOOL (WINAPI *may_run_long)(PTP_CALLBACK_INSTANCE);
static void (WINAPI *defer_library_release)(PTP_CALLBACK_INSTANCE,HMODULE);

static void CALLBACK check_work_callback(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WORK work)
{
    if (!instance || context!=&work_calls || work!=expected_work || GetCurrentThreadId()==work_initiator)
        ExitProcess(155);
    if (InterlockedIncrement(&work_calls)==1) {
        if (!may_run_long(instance) || !may_run_long(instance)) ExitProcess(156);
        defer_library_release(instance,work_module);
        if (!SetEvent(first_started) || WaitForSingleObject(release_first,3000)!=WAIT_OBJECT_0) ExitProcess(157);
    } else if (!SetEvent(second_started)) ExitProcess(158);
}

static void check_threadpool_work(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    PTP_WORK (WINAPI *create)(PTP_WORK_CALLBACK,void *,PTP_CALLBACK_ENVIRON)=
        (void *)GetProcAddress(kernel,"CreateThreadpoolWork");
    void (WINAPI *submit)(PTP_WORK)=(void *)GetProcAddress(kernel,"SubmitThreadpoolWork");
    void (WINAPI *drain)(PTP_WORK,BOOL)=(void *)GetProcAddress(kernel,"WaitForThreadpoolWorkCallbacks");
    void (WINAPI *close)(PTP_WORK)=(void *)GetProcAddress(kernel,"CloseThreadpoolWork");
    may_run_long=(void *)GetProcAddress(kernel,"CallbackMayRunLong");
    defer_library_release=(void *)GetProcAddress(kernel,"FreeLibraryWhenCallbackReturns");
    if (!create || !submit || !drain || !close || !may_run_long || !defer_library_release ||
        create(NULL,NULL,NULL) || GetModuleHandleW(L"version.dll")) ExitProcess(159);
    work_module=LoadLibraryW(L"version.dll");
    work_initiator=GetCurrentThreadId();
    first_started=CreateEventW(NULL,FALSE,FALSE,NULL);
    second_started=CreateEventW(NULL,FALSE,FALSE,NULL);
    release_first=CreateEventW(NULL,FALSE,FALSE,NULL);
    expected_work=create(check_work_callback,&work_calls,NULL);
    if (!work_module || !first_started || !second_started || !release_first || !expected_work) ExitProcess(160);
    submit(expected_work);
    if (WaitForSingleObject(first_started,3000)!=WAIT_OBJECT_0 ||
        GetModuleHandleW(L"version.dll")!=work_module) ExitProcess(161);
    submit(expected_work);
    if (WaitForSingleObject(second_started,3000)!=WAIT_OBJECT_0 || !SetEvent(release_first)) ExitProcess(162);
    drain(expected_work,FALSE);
    if (work_calls!=2 || GetModuleHandleW(L"version.dll")) ExitProcess(163);
    close(expected_work);
    CloseHandle(first_started);
    CloseHandle(second_started);
    CloseHandle(release_first);
}
