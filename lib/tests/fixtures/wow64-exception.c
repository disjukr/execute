/* PE32 software exception search, unwind and return through real guest frames. */
#include <windows.h>
#include "../../wine/wow64/page-fault.h"
typedef DWORD (WINAPI *unwind_proc)(void *,void *,EXCEPTION_RECORD *,void *);
static volatile LONG seen;
static EXCEPTION_REGISTRATION_RECORD *outer;

static EXCEPTION_DISPOSITION WINAPI handler(EXCEPTION_RECORD *rec,void *frame,CONTEXT *context,void *dispatch)
{
    if (!context || !context->Eip || !context->Esp || !dispatch) ExitProcess(1);
    if (rec->ExceptionFlags&EXCEPTION_UNWINDING) {
        if (rec->ExceptionCode!=0xc0000027 || frame==outer ||
            context->Eax!=0x23abcd45 || seen!=2) ExitProcess(2);
        seen=3;
        return ExceptionContinueSearch;
    }
    if (rec->ExceptionCode!=0xe1112222 || rec->ExceptionFlags || !rec->ExceptionAddress ||
        rec->NumberParameters!=2 || rec->ExceptionInformation[0]!=44 ||
        rec->ExceptionInformation[1]!=0xcafefeef) ExitProcess(3);
    if (frame!=outer && seen==0) {
        seen=1;
        return ExceptionContinueSearch;
    }
    if (frame!=outer || seen!=1) ExitProcess(4);
    seen=2;
    return ExceptionContinueExecution;
}
static LONG WINAPI filter(EXCEPTION_POINTERS *p)
{
    if (seen!=3 || !p->ContextRecord || !p->ExceptionRecord ||
        p->ExceptionRecord->ExceptionCode!=0xe1112223 ||
        p->ExceptionRecord->NumberParameters!=EXCEPTION_MAXIMUM_PARAMETERS ||
        p->ExceptionRecord->ExceptionInformation[14]!=0x1234) ExitProcess(5);
    seen=4;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static volatile LONG sequence;
static void *first_handler;
static LONG WINAPI first(EXCEPTION_POINTERS *info)
{
    if (sequence || info->ExceptionRecord->ExceptionCode!=0xe1112224 ||
        !RemoveVectoredExceptionHandler(first_handler)) ExitProcess(17);
    sequence=1;
    return EXCEPTION_CONTINUE_SEARCH;
}
static LONG WINAPI second(EXCEPTION_POINTERS *info)
{
    if ((sequence!=1 && sequence!=3) || info->ExceptionRecord->ExceptionInformation[0]!=42 ||
        !info->ContextRecord->Eip) ExitProcess(18);
    ++sequence;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static LONG WINAPI continued(EXCEPTION_POINTERS *info)
{
    if ((sequence!=2 && sequence!=4) || info->ExceptionRecord->ExceptionCode!=0xe1112224)
        ExitProcess(19);
    ++sequence;
    return EXCEPTION_CONTINUE_SEARCH;
}

static void vectored(void)
{
    void *last=AddVectoredExceptionHandler(0,second);
    first_handler=AddVectoredExceptionHandler(1,first);
    void *resume=AddVectoredContinueHandler(0,continued);
    if (!first_handler || !last || !resume || RemoveVectoredExceptionHandler(resume))
        ExitProcess(11);
    ULONG_PTR value=42;
    RaiseException(0xe1112224,0,1,&value);
    if (sequence!=3 || RemoveVectoredExceptionHandler(first_handler)) ExitProcess(12);
    RaiseException(0xe1112224,0,1,&value);
    if (sequence!=5 || !RemoveVectoredExceptionHandler(last) ||
        !RemoveVectoredContinueHandler(resume)) ExitProcess(13);

    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    typedef HRESULT (WINAPI *wer_proc)(const WCHAR *,void *);
    wer_proc reg=(void *)GetProcAddress(kernel,"WerRegisterRuntimeExceptionModule");
    wer_proc unreg=(void *)GetProcAddress(kernel,"WerUnregisterRuntimeExceptionModule");
    if (!reg || !unreg || reg(L"report.dll",&value)!=S_OK ||
        unreg(L"report.dll",&value)!=S_OK) ExitProcess(14);
}

static __attribute__((noinline)) void check_stack(void)
{
    USHORT (WINAPI *capture)(DWORD,DWORD,void **,DWORD *)=
        (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"RtlCaptureStackBackTrace");
    if (!capture) ExitProcess(11);
    LONG (__cdecl *debug)(ULONG,ULONG,const char *,...)=(void *)GetProcAddress(
        GetModuleHandleW(L"ntdll.dll"),"DbgPrintEx");
    if (!debug || debug(0x261,3,"%s %d %I64x","trace",-7,0x1122334455667788ull) ||
        debug(7,0,"%01100u",1)) ExitProcess(15);
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *version)(OSVERSIONINFOEXW *)=(void *)GetProcAddress(ntdll,"RtlGetVersion");
    LONG (WINAPI *verify)(OSVERSIONINFOEXW *,DWORD,ULONGLONG)=
        (void *)GetProcAddress(ntdll,"RtlVerifyVersionInfo");
    OSVERSIONINFOEXW info;
    info.dwOSVersionInfoSize=sizeof(info);
    /* VER_MAJORVERSION uses the second three-bit condition. */
    if (!version || !verify || version(&info) || !info.dwMajorVersion ||
        verify(&info,VER_MAJORVERSION,VER_EQUAL<<3)) ExitProcess(16);
    void (WINAPI *numbers)(DWORD *,DWORD *,DWORD *)=(void *)GetProcAddress(ntdll,"RtlGetNtVersionNumbers");
    DWORD major=0,minor=~0u,build=0;
    if (!numbers) ExitProcess(33);
    numbers(NULL,NULL,NULL);
    numbers(&major,&minor,&build);
    if (major!=info.dwMajorVersion || minor!=info.dwMinorVersion ||
        build!=(0xf0000000u|info.dwBuildNumber)) ExitProcess(34);
    info.dwMajorVersion++;
    if (verify(&info,VER_MAJORVERSION,VER_EQUAL<<3)!=(LONG)0xc0000059) ExitProcess(17);
    void *frames[9];
    frames[8]=(void *)0x99887766;
    DWORD hash=0,sum=0;
    USHORT count=capture(0,8,frames,&hash);
    if (!count || count>8 || frames[8]!=(void *)0x99887766) ExitProcess(12);
    for (ULONG i=0;i<count;i++) {
        if (!frames[i]) ExitProcess(13);
        sum+=(ULONG_PTR)frames[i];
    }
    if (sum!=hash || capture(0,0,frames,&hash) || hash || capture(1000,8,frames,NULL)) ExitProcess(14);
}
void start(void)
{
    check_stack();
    vectored();
    EXCEPTION_REGISTRATION_RECORD frames[2];
    DWORD saved=__readfsdword(0);
    outer=frames+1;
    frames[1].Next=(void *)saved;
    frames[0].Next=outer;
    frames[0].Handler=frames[1].Handler=handler;
    ULONG_PTR args[16];
    args[0]=44;
    args[1]=0xcafefeef;
    for (int i=2;i<16;i++) args[i]=0x1234;
    __writefsdword(0,(DWORD)frames);
    RaiseException(0xe1112222,0x100,2,args);
    if (seen!=2 || __readfsdword(0)!=(DWORD)frames) ExitProcess(6);
    /* The SDK marks RtlUnwind noreturn on other architectures. Wine's
     * i386 entry restores the caller and returns the value in EAX. */
    unwind_proc unwind=(unwind_proc)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"RtlUnwind");
    if (!unwind) ExitProcess(10);
    DWORD ret=unwind(outer,NULL,NULL,(void *)0x23abcd45);
    if (ret!=0x23abcd45 || seen!=3 || __readfsdword(0)!=(DWORD)outer) ExitProcess(7);
    __writefsdword(0,saved);
    if (SetUnhandledExceptionFilter(filter)) ExitProcess(8);
    RaiseException(0xe1112223,0,16,args);
    if (seen!=4 || SetUnhandledExceptionFilter(NULL)!=filter || __readfsdword(0)!=saved)
        ExitProcess(9);
    volatile LONG caught=0;
    __TRY {
        RaiseException(EXCEPTION_ACCESS_VIOLATION,0,0,NULL);
    } __EXCEPT_PAGE_FAULT {
        caught=1;
    } __ENDTRY
    if (!caught || __readfsdword(0)!=saved) ExitProcess(32);
    ExitProcess(42);
}
