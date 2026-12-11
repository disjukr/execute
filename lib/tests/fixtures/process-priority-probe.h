static void check_process_priority(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    DWORD (WINAPI *get_priority)(HANDLE)=(void *)GetProcAddress(kernel,"GetPriorityClass");
    BOOL (WINAPI *set_priority)(HANDLE,DWORD)=(void *)GetProcAddress(kernel,"SetPriorityClass");
    if (!get_priority || !set_priority || get_priority(GetCurrentProcess())!=NORMAL_PRIORITY_CLASS)
        ExitProcess(182);
    HANDLE query=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    HANDLE set=OpenProcess(PROCESS_SET_INFORMATION,FALSE,GetCurrentProcessId());
    if (!query || !set || set_priority(query,HIGH_PRIORITY_CLASS) || GetLastError()!=ERROR_ACCESS_DENIED ||
        get_priority(set) || GetLastError()!=ERROR_ACCESS_DENIED ||
        get_priority((HANDLE)3) || GetLastError()!=ERROR_INVALID_HANDLE ||
        set_priority(set,IDLE_PRIORITY_CLASS|NORMAL_PRIORITY_CLASS) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(183);
    static const DWORD classes[]={IDLE_PRIORITY_CLASS,BELOW_NORMAL_PRIORITY_CLASS,ABOVE_NORMAL_PRIORITY_CLASS,
        HIGH_PRIORITY_CLASS,REALTIME_PRIORITY_CLASS,NORMAL_PRIORITY_CLASS};
    for (unsigned i=0;i<sizeof(classes)/sizeof(*classes);++i) {
        if (!set_priority(set,classes[i]) || get_priority(query)!=classes[i] ||
            get_priority(GetCurrentProcess())!=classes[i]) ExitProcess(184);
    }
    if (!CloseHandle(query) || !CloseHandle(set) || get_priority(query) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(185);
}
