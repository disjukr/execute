#include <windows.h>
#include <stdarg.h>

__declspec(dllimport) int u_vformatMessage(const char *,const WCHAR *,int,WCHAR *,int,va_list,int *);
__declspec(dllimport) DECLSPEC_NORETURN void RtlRestoreContext(CONTEXT *,EXCEPTION_RECORD *);

static int format(const char *locale,const WCHAR *pattern,WCHAR *output,int capacity,int *status,...)
{
    va_list args;
    va_start(args,status);
    int length=u_vformatMessage(locale,pattern,-1,output,capacity,args,status);
    va_end(args);
    return length;
}

static BOOL equal(const WCHAR *a,const WCHAR *b)
{
    while (*a==*b) {
        if (!*a) return TRUE;
        ++a;
        ++b;
    }
    return FALSE;
}

void WINAPI start(void)
{
    if (GetThreadId(GetCurrentThread())!=GetCurrentThreadId()) ExitProcess(10);
    CRITICAL_SECTION critical={.LockCount=-1};
    if (!TryEnterCriticalSection(&critical) || !TryEnterCriticalSection(&critical) ||
        critical.RecursionCount!=2) ExitProcess(11);
    LeaveCriticalSection(&critical);
    LeaveCriticalSection(&critical);

    CONTEXT saved;
    static volatile BOOL restored;
    RtlCaptureContext(&saved);
    if (!restored) {
        restored=TRUE;
        RtlRestoreContext(&saved,NULL);
    }

    WCHAR output[100];
    int status=0;
    int length=format("en",L"{0,plural,one{# row} other{# rows}}",output,100,&status,2.0);
    if (status>0 || length!=6 || !equal(output,L"2 rows")) ExitProcess(20);
    status=0;
    length=format("de",L"{0,number}",output,100,&status,1234.5);
    if (status>0 || length!=7 || !equal(output,L"1.234,5")) ExitProcess(21);
    status=0;
    length=format("en",L"Hello {0}",NULL,0,&status,L"\u03b2");
    if (length!=7 || status!=15) ExitProcess(22);
    status=0;
    length=format("en",L"[{1}] {0}",output,100,&status,L"\u03b2",L"\u6f22");
    if (status>0 || length!=5 || !equal(output,L"[\u6f22] \u03b2")) ExitProcess(23);
    status=0;
    length=format("en",L"{0",output,100,&status,L"x");
    if (status<=0 || length!=-1) ExitProcess(24);
    status=0;
    length=format("en",L"{0,date,yyyy-MM-dd HH:mm}",output,100,&status,0.0);
    if (status>0 || length!=16 || !equal(output,L"1970-01-01 00:00")) ExitProcess(25);
    ExitProcess(42);
}
