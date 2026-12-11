#include <windows.h>

static LONG WINAPI exception_filter(EXCEPTION_POINTERS *exception)
{
    ExitProcess(1);
}

void start(void)
{
    SetLastError(321);
    if (SwitchToThread() || GetLastError()!=321) ExitProcess(2);
    SetUnhandledExceptionFilter(exception_filter);
    if (GetCommandLineW()[0]=='t') {
        LONG (WINAPI *terminate)(HANDLE,LONG)=
            (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtTerminateProcess");
        if (!terminate || terminate((HANDLE)1,42)!=(LONG)0xc0000008 || GetLastError()!=321) ExitProcess(4);
        terminate(GetCurrentProcess(),0x2468ace0);
        ExitProcess(5);
    }
    if (GetCommandLineW()[0]=='m') {
        void (WINAPI *exhausted)(SIZE_T)=(void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),
                                                              "TerminateProcessOnMemoryExhaustion");
        if (!exhausted) ExitProcess(6);
        exhausted((SIZE_T)1<<40);
        ExitProcess(7);
    }
    if (GetCommandLineW()[0]=='c') {
        EXCEPTION_RECORD record={.ExceptionCode=0xc0000022,.ExceptionFlags=EXCEPTION_NONCONTINUABLE};
        RaiseFailFastException(&record,NULL,FAIL_FAST_GENERATE_EXCEPTION_ADDRESS);
    } else RaiseFailFastException(NULL,NULL,FAIL_FAST_NO_HARD_ERROR_DLG);
    ExitProcess(3);
}
