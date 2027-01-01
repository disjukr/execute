static HANDLE timing_ready,timing_resume;

static DWORD WINAPI timed_guest_thread(void *unused)
{
    LARGE_INTEGER frequency,start,now;
    /* Publish readiness in the wait request itself. A separate SetEvent
     * can wake the observer while this thread is still running the code
     * leading to its wait, before the last cycle charge is visible. */
    if (SignalObjectAndWait(timing_ready,timing_resume,5000,FALSE)!=WAIT_OBJECT_0 ||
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
    BOOL (WINAPI *cycles)(HANDLE,ULONG64 *)=(void *)GetProcAddress(kernel,"QueryThreadCycleTime");
    BOOL (WINAPI *total)(HANDLE,ULONG64 *)=(void *)GetProcAddress(kernel,"QueryProcessCycleTime");
    if (!timezone || !times || !cycles || !total) ExitProcess(176);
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
    ULONG64 before=0,after=0,final=0,denied=123;
    restricted=OpenThread(SYNCHRONIZE,FALSE,tid);
    if (!cycles(GetCurrentThread(),&before) || !before ||
        cycles(GetCurrentThread(),NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !restricted || cycles(restricted,&denied) || GetLastError()!=ERROR_ACCESS_DENIED ||
        denied!=123 || !CloseHandle(restricted) ||
        !cycles(thread,&before) || !before) ExitProcess(182);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    restricted=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    ULONG64 main_cycles=0,live=0,retired=0;
    if (!process || !restricted || total(restricted,&denied) || GetLastError()!=ERROR_ACCESS_DENIED ||
        total(GetCurrentProcess(),NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        total(NULL,&denied) || GetLastError()!=ERROR_INVALID_HANDLE || denied!=123 ||
        !CloseHandle(restricted) || !cycles(GetCurrentThread(),&main_cycles) ||
        !total(process,&live) || live<main_cycles+before) ExitProcess(185);
    Sleep(300);
    if (!cycles(thread,&after) || before!=after) ExitProcess(183);
    if (!SetEvent(timing_resume) || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !times(thread,&create,&exit,&kernel_time,&user) ||
        timing_ticks(exit)<timing_ticks(create) || timing_ticks(exit)-timing_ticks(create)<3000000 ||
        timing_ticks(kernel_time) || timing_ticks(user)<=live_user ||
        timing_ticks(user)-live_user>=2000000)
        ExitProcess(180);
    if (!cycles(thread,&after) || after<=before || !cycles(thread,&final) ||
        final!=after) ExitProcess(184);
    if (!CloseHandle(thread) || !cycles(GetCurrentThread(),&main_cycles) ||
        !total(GetCurrentProcess(),&retired) || retired<main_cycles+final ||
        retired<live || retired-live<final-before ||
        !total(process,&final) || final<retired || !CloseHandle(process)) ExitProcess(186);
    CloseHandle(timing_ready);
    CloseHandle(timing_resume);
}
