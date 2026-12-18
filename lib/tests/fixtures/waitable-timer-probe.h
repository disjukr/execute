static void check_waitable_timers(HMODULE base)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *create)(SECURITY_ATTRIBUTES *,LPCWSTR,DWORD,DWORD)=
        (void *)GetProcAddress(kernel,"CreateWaitableTimerExW");
    HANDLE (WINAPI *create_legacy)(SECURITY_ATTRIBUTES *,BOOL,LPCWSTR)=
        (void *)GetProcAddress(kernel,"CreateWaitableTimerW");
    BOOL (WINAPI *set)(HANDLE,const LARGE_INTEGER *,LONG,PTIMERAPCROUTINE,LPVOID,BOOL)=
        (void *)GetProcAddress(kernel,"SetWaitableTimer");
    BOOL (WINAPI *cancel)(HANDLE)=(void *)GetProcAddress(kernel,"CancelWaitableTimer");
    BOOL (WINAPI *set_ex)(HANDLE,const LARGE_INTEGER *,LONG,PTIMERAPCROUTINE,LPVOID,void *,ULONG)=
        (void *)GetProcAddress(base,"SetWaitableTimerEx");
    static const WCHAR name[]=L"Local\\ExecuteWaitableTimer";
    if (!create || !create_legacy || !set || !cancel) ExitProcess(182);
    HANDLE automatic=create_legacy(NULL,FALSE,name);
    HANDLE observer=create(NULL,name,CREATE_WAITABLE_TIMER_MANUAL_RESET,SYNCHRONIZE);
    if (!automatic || !observer || GetLastError()!=ERROR_ALREADY_EXISTS ||
        WaitForSingleObject(observer,0)!=WAIT_TIMEOUT) ExitProcess(183);
    HANDLE ansi=CreateWaitableTimerA(NULL,FALSE,"Local\\ExecuteWaitableTimer");
    if (!ansi || GetLastError()!=ERROR_ALREADY_EXISTS || !CloseHandle(ansi)) ExitProcess(190);
    HANDLE separate=CreateWaitableTimerExA(NULL,NULL,0,TIMER_ALL_ACCESS);
    if (!separate || !CloseHandle(separate)) ExitProcess(191);
    LARGE_INTEGER due={.QuadPart=-200000};
    if (set(observer,&due,0,NULL,NULL,FALSE) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !set(automatic,&due,0,NULL,NULL,FALSE) || WaitForSingleObject(observer,2000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(automatic,0)!=WAIT_TIMEOUT) ExitProcess(184);
    union { FILETIME file_time; LARGE_INTEGER ticks; } absolute;
    GetSystemTimeAsFileTime(&absolute.file_time);
    absolute.ticks.QuadPart+=200000;
    if (!set(automatic,&absolute.ticks,20,NULL,NULL,FALSE) ||
        WaitForSingleObject(observer,2000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(observer,2000)!=WAIT_OBJECT_0 || !cancel(automatic) ||
        !CloseHandle(observer) || !CloseHandle(automatic)) ExitProcess(184);

    HANDLE manual=create_legacy(NULL,TRUE,NULL);
    if (!manual || !set_ex || !set_ex(manual,&due,0,NULL,NULL,NULL,10) ||
        WaitForSingleObject(manual,2000)!=WAIT_OBJECT_0 || !cancel(manual) ||
        WaitForSingleObject(manual,0)!=WAIT_OBJECT_0) ExitProcess(185);
    due.QuadPart=-10000000;
    if (!set(manual,&due,0,NULL,NULL,FALSE) || !cancel(manual) ||
        WaitForSingleObject(manual,20)!=WAIT_TIMEOUT || !CloseHandle(manual)) ExitProcess(186);
}
