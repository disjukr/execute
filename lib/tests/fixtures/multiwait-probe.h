static DWORD WINAPI signal_wait_target(void *event)
{
    Sleep(30);
    return SetEvent(event) ? 0 : 1;
}

static DWORD WINAPI wait_and_reply(void *context)
{
    const HANDLE *events=context;
    return WaitForSingleObject(events[0],3000)==WAIT_OBJECT_0 && SetEvent(events[1]) ? 0 : 1;
}

static void check_signal_and_wait(HMODULE kernel,HMODULE ntdll,HANDLE *events)
{
    DWORD (WINAPI *signal_wait)(HANDLE,HANDLE,DWORD,BOOL)=
        (void *)GetProcAddress(kernel,"SignalObjectAndWait");
    LONG (WINAPI *native_signal_wait)(HANDLE,HANDLE,BOOLEAN,const LARGE_INTEGER *)=
        (void *)GetProcAddress(ntdll,"NtSignalAndWaitForSingleObject");
    if (!signal_wait || !native_signal_wait) ExitProcess(546);
    if (signal_wait(events[0],NULL,0,FALSE)!=WAIT_FAILED || GetLastError()!=ERROR_INVALID_HANDLE ||
        WaitForSingleObject(events[0],0)!=WAIT_TIMEOUT ||
        signal_wait(NULL,events[0],0,FALSE)!=WAIT_FAILED || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(547);

    SetLastError(0x1234);
    if (signal_wait(events[0],events[0],0,FALSE)!=WAIT_OBJECT_0 || GetLastError()!=0x1234 ||
        WaitForSingleObject(events[0],0)!=WAIT_TIMEOUT)
        ExitProcess(548);
    if (signal_wait(events[0],events[1],0,FALSE)!=WAIT_TIMEOUT ||
        WaitForSingleObject(events[0],0)!=WAIT_OBJECT_0)
        ExitProcess(549);

    HANDLE thread=CreateThread(NULL,0,wait_and_reply,events,0,NULL);
    DWORD code=1;
    LARGE_INTEGER deadline={.QuadPart=-30000000};
    if (!thread || native_signal_wait(events[0],events[1],TRUE,&deadline)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !GetExitCodeThread(thread,&code) || code ||
        WaitForSingleObject(events[0],0)!=WAIT_TIMEOUT || WaitForSingleObject(events[1],0)!=WAIT_TIMEOUT ||
        !CloseHandle(thread))
        ExitProcess(550);

    HANDLE semaphore=CreateSemaphoreExW(NULL,1,1,NULL,0,SEMAPHORE_ALL_ACCESS);
    if (!semaphore || !SetEvent(events[1]) ||
        signal_wait(semaphore,events[1],0,FALSE)!=WAIT_FAILED || GetLastError()!=ERROR_TOO_MANY_POSTS ||
        WaitForSingleObject(events[1],0)!=WAIT_OBJECT_0 || !CloseHandle(semaphore))
        ExitProcess(551);
}

static DWORD WINAPI wait_for_pulse(void *arg)
{
    HANDLE *events=arg;
    return SignalObjectAndWait(events[0],events[1],5000,FALSE);
}

static void check_event_pulse(HMODULE kernel,HMODULE ntdll)
{
    BOOL (WINAPI *pulse)(HANDLE)=(void *)GetProcAddress(kernel,"PulseEvent");
    LONG (WINAPI *native)(HANDLE,LONG *)=(void *)GetProcAddress(ntdll,"NtPulseEvent");
    HANDLE events[]={CreateEventW(NULL,FALSE,FALSE,NULL),CreateEventW(NULL,TRUE,TRUE,NULL)};
    LONG previous=-1;
    if (!pulse || !native || !events[0] || !events[1] || native(events[1],&previous) ||
        previous!=1 || WaitForSingleObject(events[1],0)!=WAIT_TIMEOUT ||
        pulse(NULL) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(552);
    HANDLE thread=CreateThread(NULL,0,wait_for_pulse,events,0,NULL);
    DWORD result;
    if (!thread || WaitForSingleObject(events[0],5000)!=WAIT_OBJECT_0 || !pulse(events[1]) ||
        WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(thread,&result) ||
        result!=WAIT_OBJECT_0 || WaitForSingleObject(events[1],0)!=WAIT_TIMEOUT ||
        !CloseHandle(thread) || !CloseHandle(events[0]) || !CloseHandle(events[1])) ExitProcess(553);
}

static void check_multiwait(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll"), ntdll=GetModuleHandleW(L"ntdll.dll");
    check_event_pulse(kernel,ntdll);
    DWORD (WINAPI *wait_many)(DWORD,const HANDLE *,BOOL,DWORD)=
        (void *)GetProcAddress(kernel,"WaitForMultipleObjects");
    DWORD (WINAPI *wait_many_ex)(DWORD,const HANDLE *,BOOL,DWORD,BOOL)=
        (void *)GetProcAddress(kernel,"WaitForMultipleObjectsEx");
    LONG (WINAPI *wait_native)(DWORD,const HANDLE *,DWORD,BOOLEAN,const LARGE_INTEGER *)=
        (void *)GetProcAddress(ntdll,"NtWaitForMultipleObjects");
    HANDLE handles[]={CreateEventW(NULL,FALSE,FALSE,NULL),CreateEventW(NULL,FALSE,FALSE,NULL)};
    if (!wait_many || !wait_many_ex || !wait_native || !handles[0] || !handles[1] ||
        wait_many(0,handles,FALSE,0)!=WAIT_FAILED || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !SetEvent(handles[1]) || wait_many(ARRAYSIZE(handles),handles,FALSE,0)!=WAIT_OBJECT_0+1 ||
        !SetEvent(handles[0]) || wait_many(ARRAYSIZE(handles),handles,TRUE,0)!=WAIT_TIMEOUT ||
        WaitForSingleObject(handles[0],0)!=WAIT_OBJECT_0) ExitProcess(164);
    HANDLE thread=CreateThread(NULL,0,signal_wait_target,handles[1],0,NULL);
    if (!thread || !SetEvent(handles[0]) ||
        wait_many_ex(ARRAYSIZE(handles),handles,TRUE,3000,TRUE)!=WAIT_OBJECT_0 ||
        wait_many(ARRAYSIZE(handles),handles,FALSE,0)!=WAIT_TIMEOUT ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !CloseHandle(thread)) ExitProcess(165);
    const LARGE_INTEGER immediate={.QuadPart=0};
    const HANDLE pseudo=GetCurrentThread();
    if (wait_native(1,&pseudo,1,FALSE,&immediate)!=(LONG)0xc0000008 ||
        wait_native(ARRAYSIZE(handles),handles,1,FALSE,&immediate)!=WAIT_TIMEOUT) ExitProcess(166);
    check_signal_and_wait(kernel,ntdll,handles);
    if (!CloseHandle(handles[0]) || !CloseHandle(handles[1])) ExitProcess(166);
}
