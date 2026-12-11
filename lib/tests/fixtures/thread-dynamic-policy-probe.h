static void check_thread_dynamic_code_policy(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *query)(HANDLE,THREAD_INFORMATION_CLASS,void *,DWORD)=
        (void *)GetProcAddress(kernel,"GetThreadInformation");
    BOOL (WINAPI *set)(HANDLE,THREAD_INFORMATION_CLASS,void *,DWORD)=
        (void *)GetProcAddress(kernel,"SetThreadInformation");
    if (!query || !set) ExitProcess(204);

    HANDLE self=GetCurrentThread();
    BOOL (WINAPI *read_context)(HANDLE,CONTEXT *)=(void *)GetProcAddress(kernel,"GetThreadContext");
    BOOL (WINAPI *write_context)(HANDLE,const CONTEXT *)=(void *)GetProcAddress(kernel,"SetThreadContext");
    static CONTEXT context;
    context.ContextFlags=CONTEXT_CONTROL;
    context.Rip=0x1234;
    if (!read_context || !write_context || read_context(NULL,&context) ||
        GetLastError()!=ERROR_INVALID_HANDLE || read_context(self,&context) ||
        GetLastError()!=ERROR_NOT_SUPPORTED || context.Rip!=0x1234 ||
        write_context(self,&context) || GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(204);
    DWORD flags=0xaaaaaaaa;
    SetLastError(253);
    if (!query(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)) ||
        flags || GetLastError()!=253 || !set(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)))
        ExitProcess(205);
    flags=1;
    if (set(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !query(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || flags)
        ExitProcess(206);
    flags=2;
    if (set(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        query(self,ThreadDynamicCodePolicy,&flags,sizeof(flags)-1) || GetLastError()!=ERROR_BAD_LENGTH ||
        query(self,ThreadDynamicCodePolicy,NULL,sizeof(flags)) || GetLastError()!=ERROR_NOACCESS || flags!=2 ||
        query(self,(THREAD_INFORMATION_CLASS)~0u,&flags,sizeof(flags)) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(207);

    HANDLE readable=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentThreadId());
    HANDLE unqueryable=OpenThread(THREAD_SET_LIMITED_INFORMATION,FALSE,GetCurrentThreadId());
    if (!readable || !unqueryable || !query(readable,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || flags ||
        set(readable,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        query(unqueryable,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !CloseHandle(readable) || !CloseHandle(unqueryable) ||
        query(readable,ThreadDynamicCodePolicy,&flags,sizeof(flags)) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(208);
}
