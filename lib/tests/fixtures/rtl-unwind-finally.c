#include <windows.h>
static volatile unsigned finally_count;
static CONTEXT context;
__declspec(noinline) void walk_with_cleanup(void *frame, void *target)
{
    __try {
        RtlUnwindEx(frame,target,NULL,(void *)0x2a,&context,NULL);
    } __finally {
        if (AbnormalTermination()) ++finally_count;
    }
}
void report_unwind(unsigned long long value)
{
    ExitProcess(value==42 && finally_count==1 ? 42 : 11);
}
