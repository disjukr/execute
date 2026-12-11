static HANDLE timing_ready,timing_resume;

static DWORD WINAPI timed_guest_thread(void *unused)
{
    LARGE_INTEGER frequency,start,now;
    if (!SetEvent(timing_ready) || WaitForSingleObject(timing_resume,5000)!=WAIT_OBJECT_0 ||
        !QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&start)) ExitProcess(175);
    do {
        if (!QueryPerformanceCounter(&now)) ExitProcess(175);
    } while (now.QuadPart-start.QuadPart<frequency.QuadPart/40);
    return 42;
}

static ULONGLONG timing_ticks(FILETIME time)
{
    return ((ULONGLONG)time.dwHighDateTime<<32)|time.dwLowDateTime;
}

static void check_thread_times(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    DWORD (WINAPI *timezone)(DYNAMIC_TIME_ZONE_INFORMATION *)=
        (void *)GetProcAddress(kernel,"GetDynamicTimeZoneInformation");
    BOOL (WINAPI *times)(HANDLE,LPFILETIME,LPFILETIME,LPFILETIME,LPFILETIME)=
        (void *)GetProcAddress(kernel,"GetThreadTimes");
    if (!timezone || !times) ExitProcess(176);
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    if (timezone(&zone)!=TIME_ZONE_ID_UNKNOWN || zone.Bias || zone.StandardBias || zone.DaylightBias ||
        zone.StandardDate.wMonth || zone.DaylightDate.wMonth ||
        CompareStringOrdinal(zone.TimeZoneKeyName,-1,L"UTC",-1,FALSE)!=CSTR_EQUAL ||
        timezone(NULL)!=TIME_ZONE_ID_INVALID || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(177);

    FILETIME own_create,create,exit,user,kernel_time;
    if (!times(GetCurrentThread(),&own_create,NULL,NULL,NULL) || !timing_ticks(own_create) ||
        times((HANDLE)3,NULL,NULL,NULL,NULL) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(178);
    timing_ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    timing_resume=CreateEventW(NULL,FALSE,FALSE,NULL);
    DWORD tid=0;
    HANDLE thread=CreateThread(NULL,0,timed_guest_thread,NULL,0,&tid);
    HANDLE restricted=OpenThread(SYNCHRONIZE,FALSE,tid);
    if (!restricted || times(restricted,NULL,NULL,NULL,NULL) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(restricted)) ExitProcess(181);
    if (!timing_ready || !timing_resume || !thread ||
        WaitForSingleObject(timing_ready,5000)!=WAIT_OBJECT_0 ||
        !times(thread,&create,&exit,&kernel_time,&user) ||
        timing_ticks(create)<timing_ticks(own_create) || timing_ticks(exit) || timing_ticks(kernel_time))
        ExitProcess(179);
    const ULONGLONG live_user=timing_ticks(user);
    Sleep(300);
    if (!SetEvent(timing_resume) || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !times(thread,&create,&exit,&kernel_time,&user) ||
        timing_ticks(exit)<timing_ticks(create) || timing_ticks(exit)-timing_ticks(create)<3000000 ||
        timing_ticks(kernel_time) || timing_ticks(user)<=live_user ||
        timing_ticks(user)-live_user>=2000000)
        ExitProcess(180);
    CloseHandle(thread);
    CloseHandle(timing_ready);
    CloseHandle(timing_resume);
}
