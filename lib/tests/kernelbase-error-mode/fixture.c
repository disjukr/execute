#include <windows.h>

static void check_native_error_mode(HMODULE base)
{
    enum { hard_error_mode=12, process_priority=18 };
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *set)(HANDLE,ULONG,const void *,ULONG)=(void *)GetProcAddress(ntdll,"NtSetInformationProcess");
    FARPROC zw_set=GetProcAddress(ntdll,"ZwSetInformationProcess");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=
        (void *)GetProcAddress(ntdll,"ZwQueryInformationProcess");
    HANDLE process=GetCurrentProcess();
    if (!set || (FARPROC)set!=zw_set || zw_set!=GetProcAddress(base,"NtSetInformationProcess") || !query)
        ExitProcess(17);
    ULONG result=0,length=0;
    if (query(process,hard_error_mode,&result,sizeof(result),&length) ||
        result!=0x12348001 || length!=sizeof(result)) ExitProcess(18);
    const ULONG mode=0x80000004;
    if (set(process,hard_error_mode,&mode,sizeof(mode)) || GetErrorMode()!=mode ||
        SetErrorMode(result)!=mode) ExitProcess(19);
    if (set(process,hard_error_mode,&mode,1)!=(LONG)0xc000000d ||
        set(process,hard_error_mode,(const void *)1,sizeof(mode))!=(LONG)0xc0000005 ||
        set(NULL,hard_error_mode,&mode,sizeof(mode))!=(LONG)0xc0000008 ||
        set(process,process_priority,&mode,sizeof(mode))!=(LONG)0xc0000002 ||
        query(process,hard_error_mode,(void *)1,sizeof(result),NULL)!=(LONG)0xc0000005 ||
        GetErrorMode()!=result || GetLastError()!=0xdecaf002) ExitProcess(20);
}

static DWORD WINAPI observer(void *main_tid)
{
    if (GetCurrentThreadId() == (ULONG_PTR)main_tid) return 1;
    SetLastError(0xdecaf001);
    if (GetErrorMode() != 0x12348001 || SetErrorMode(0x80000004) != 0x12348001 ||
        GetErrorMode() != 0x80000004 || GetLastError() != 0xdecaf001) return 2;
    return 42;
}

void start(void)
{
    const WCHAR action = GetCommandLineW()[0];
    SetLastError(0xdecaf002);
    if (GetErrorMode() || SetErrorMode(0x80008007) || GetErrorMode() != 0x80008007 ||
        SetErrorMode(0) != 0x80008007 || GetErrorMode() ||
        GetLastError() != 0xdecaf002) ExitProcess(10);

    /* The named exports and the bound direct/API-set IAT share one state. */
    HMODULE mod = GetModuleHandleW(L"kernelbase.dll");
    typedef UINT (WINAPI *setter)(UINT);
    typedef UINT (WINAPI *getter)(void);
    setter set = (setter)GetProcAddress(mod, "SetErrorMode");
    getter get = (getter)GetProcAddress(mod, "GetErrorMode");
    if (!set || !get || set(0x12348001) || GetErrorMode() != 0x12348001 ||
        get() != 0x12348001) ExitProcess(11);
    check_native_error_mode(mod);
    if (action != L'P') ExitProcess(42);

    DWORD code;
    HANDLE thread = CreateThread(NULL, 0, observer, (void *)(ULONG_PTR)GetCurrentThreadId(), 0, NULL);
    if (!thread || WaitForSingleObject(thread, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread, &code) || code != 42 || !CloseHandle(thread)) ExitProcess(12);
    if (get() != 0x80000004 || GetLastError() != 0xdecaf002) ExitProcess(13);
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION child;
    WCHAR command[] = L"C";
    if (!CreateProcessW(L"api-set-error-mode.exe", command, NULL, NULL, FALSE, 0,
                        NULL, NULL, &si, &child)) ExitProcess(14);
    if (!CloseHandle(child.hThread) ||
        WaitForSingleObject(child.hProcess, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.hProcess, &code) || code != 42 ||
        !CloseHandle(child.hProcess)) ExitProcess(15);
    if (SetErrorMode(0) != 0x80000004 || get()) ExitProcess(16);
    ExitProcess(42);
}
