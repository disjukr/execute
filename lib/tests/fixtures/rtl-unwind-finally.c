#include <windows.h>
static volatile unsigned finally_count;
static volatile unsigned destructor_count;
static CONTEXT context;
static EXCEPTION_RECORD record;
void record_destruction(void) { ++destructor_count; }
__declspec(noinline) void walk_with_cleanup(void *frame, void *target)
{
    __try {
        record.ExceptionCode = 0xe06d7363; /* MSVC C++ exception */
        if (GetCommandLineW()[0]=='u') RtlUnwind(frame,target,&record,(void *)0x2a);
        else RtlUnwindEx(frame,target,&record,(void *)0x2a,&context,NULL);
    } __finally {
        if (AbnormalTermination()) ++finally_count;
    }
}
void report_unwind(unsigned long long value)
{
    ExitProcess(value==42 && finally_count==1 && destructor_count==1 ? 42 : 11);
}
