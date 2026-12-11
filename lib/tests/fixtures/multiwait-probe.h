static DWORD WINAPI signal_wait_target(void *event)
{
    Sleep(30);
    return SetEvent(event) ? 0 : 1;
}

static void check_multiwait(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll"), ntdll=GetModuleHandleW(L"ntdll.dll");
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
        wait_native(ARRAYSIZE(handles),handles,1,FALSE,&immediate)!=WAIT_TIMEOUT ||
        !CloseHandle(handles[0]) || !CloseHandle(handles[1])) ExitProcess(166);
}
