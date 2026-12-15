/* PE32 software exception search, unwind and return through real guest frames. */
#include <windows.h>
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
void start(void)
{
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
    ExitProcess(42);
}
