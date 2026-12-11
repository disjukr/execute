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
    if (GetCommandLineW()[0]=='c') {
        EXCEPTION_RECORD record={.ExceptionCode=0xc0000022,.ExceptionFlags=EXCEPTION_NONCONTINUABLE};
        RaiseFailFastException(&record,NULL,FAIL_FAST_GENERATE_EXCEPTION_ADDRESS);
    } else RaiseFailFastException(NULL,NULL,FAIL_FAST_NO_HARD_ERROR_DLG);
    ExitProcess(3);
}
