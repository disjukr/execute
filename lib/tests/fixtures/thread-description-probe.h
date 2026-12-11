static DWORD WINAPI thread_description_worker(void *unused)
{
    return 19;
}

static BOOL thread_description_matches(const WCHAR *actual,const WCHAR *expected)
{
    if (!actual) return FALSE;
    while (*actual && *actual==*expected) { ++actual; ++expected; }
    return *actual==*expected;
}

static void check_thread_description(void)
{
    HMODULE k32=GetModuleHandleW(L"kernel32.dll");
    HRESULT (WINAPI *set)(HANDLE,PCWSTR)=(void *)GetProcAddress(k32,"SetThreadDescription");
    HRESULT (WINAPI *get)(HANDLE,WCHAR **)=(void *)GetProcAddress(k32,"GetThreadDescription");
    if (!set || !get) ExitProcess(522);

    WCHAR *description;
    HANDLE self=GetCurrentThread();
    if (FAILED(get(self,&description)) || !description || *description) ExitProcess(523);
    LocalFree(description);
    if (FAILED(set(self,L"editing \x03b1")) ||
        FAILED(get(self,&description)) || !thread_description_matches(description,L"editing \x03b1")) ExitProcess(524);
    LocalFree(description);

    DWORD id,code;
    HANDLE thread=CreateThread(NULL,0,thread_description_worker,NULL,CREATE_SUSPENDED,&id);
    if (!thread) ExitProcess(525);
    HANDLE query=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,id);
    if (!query) ExitProcess(526);
    if (SetThreadPriority(query,THREAD_PRIORITY_HIGHEST) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(534);
    if (!SetThreadPriority(thread,THREAD_PRIORITY_HIGHEST) || GetThreadPriority(query)!=THREAD_PRIORITY_HIGHEST)
        ExitProcess(535);
    if (set(query,L"denied")!=HRESULT_FROM_NT(0xc0000022)) ExitProcess(531);
    if (FAILED(set(thread,L"render"))) ExitProcess(532);
    if (FAILED(get(query,&description)) ||
        !thread_description_matches(description,L"render")) ExitProcess(533);
    LocalFree(description);
    if (FAILED(set(thread,NULL)) || FAILED(get(query,&description)) ||
        !description || *description) ExitProcess(527);
    LocalFree(description);
    if (FAILED(get(self,&description)) || !thread_description_matches(description,L"editing \x03b1")) ExitProcess(528);
    LocalFree(description);
    if (!CloseHandle(query) || ResumeThread(thread)!=1 ||
        WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 || !GetExitCodeThread(thread,&code) ||
        code!=19 || !CloseHandle(thread)) ExitProcess(529);
    if (FAILED(set(self,L""))) ExitProcess(530);
}
