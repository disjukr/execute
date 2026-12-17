/* SPDX-License-Identifier: LGPL-2.1-or-later
 * PE32 software exceptions stay on their originating thread. Wine's i386
 * dispatch and unwind assembly uses the guest TIB at FS:0 throughout. */
static LPTOP_LEVEL_EXCEPTION_FILTER filter;

LPTOP_LEVEL_EXCEPTION_FILTER WINAPI PortSetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f)
{
    return (LPTOP_LEVEL_EXCEPTION_FILTER)InterlockedExchange((LONG *)&filter,(LONG)f);
}
LONG WINAPI PortUnhandledExceptionFilter(EXCEPTION_POINTERS *p)
{
    if (!p || !p->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (p->ExceptionRecord->ExceptionFlags&EXCEPTION_NESTED_CALL) return EXCEPTION_CONTINUE_SEARCH;
    LPTOP_LEVEL_EXCEPTION_FILTER fn=filter;
    if (fn) {
        LONG result=fn(p);
        if (result!=EXCEPTION_CONTINUE_SEARCH) return result;
    }
    /* No native debugger or error dialog is attached to the guest. */
    return EXCEPTION_EXECUTE_HANDLER;
}

static EXCEPTION_REGISTRATION_RECORD *exception_head(void)
{
    return (EXCEPTION_REGISTRATION_RECORD *)__readfsdword(0);
}
static BOOL is_valid_frame(ULONG_PTR frame)
{
    return !(frame&3) && frame>=__readfsdword(8) &&
           frame<=__readfsdword(4)-sizeof(EXCEPTION_REGISTRATION_RECORD);
}
static EXCEPTION_REGISTRATION_RECORD *next_exception_frame(EXCEPTION_REGISTRATION_RECORD *frame)
{
    /* A cycle or a pointer into a younger stack frame is an invalid chain. */
    return (ULONG_PTR)frame->Next>(ULONG_PTR)frame ? frame->Next : NULL;
}
static EXCEPTION_REGISTRATION_RECORD *__wine_pop_frame(EXCEPTION_REGISTRATION_RECORD *frame)
{
    if (!is_valid_frame((ULONG_PTR)frame)) ExitProcess(STATUS_BAD_STACK);
    EXCEPTION_REGISTRATION_RECORD *next=next_exception_frame(frame);
    if (!next) ExitProcess(STATUS_BAD_STACK);
    __writefsdword(0,(DWORD)next);
    return next;
}
static __declspec(noreturn) void raise_status(DWORD status,EXCEPTION_RECORD *record)
{
    ExitProcess(status);
}

#define TRACE(...) ((void)0)
#define TRACE_CONTEXT(...) ((void)0)
#define __ASM_NAME(name) "_" name
#define __ASM_CFI(...)
#define __ASM_STDCALL(name,n) "_" name "@" #n
#define __ASM_GLOBAL_FUNC(name,code) __asm__(".text\n.globl _" #name "\n_" #name ":\n\t" code "\n");
#define __ASM_STDCALL_FUNC(name,n,code) __asm__(".text\n.globl _" #name "@" #n "\n_" #name "@" #n ":\n\t" code "\n");

extern DWORD CDECL EXC_CallHandler(EXCEPTION_RECORD *,EXCEPTION_REGISTRATION_RECORD *,
        CONTEXT *,EXCEPTION_REGISTRATION_RECORD **,PEXCEPTION_ROUTINE,void *);
extern void WINAPI PortRtlRaiseException(EXCEPTION_RECORD *);
extern __declspec(noreturn) void CDECL resume_context(CONTEXT *);

/* NtContinue for the integer/control context captured by Wine below.
 * Keep the WoW64 selectors and the TEB installed by the guest CPU. */
_Static_assert(sizeof(CONTEXT)==0x2cc && offsetof(CONTEXT,Eip)==0xb8 &&
               offsetof(CONTEXT,Esp)==0xc4,"i386 CONTEXT");
__ASM_GLOBAL_FUNC(resume_context,
    "movl 4(%esp),%eax\n\t"
    "movl 0xc4(%eax),%esp\n\t"
    "pushl 0xb8(%eax)\n\t"
    "pushl 0xc0(%eax)\n\t"
    "movl 0x9c(%eax),%edi\n\t"
    "movl 0xa0(%eax),%esi\n\t"
    "movl 0xa4(%eax),%ebx\n\t"
    "movl 0xa8(%eax),%edx\n\t"
    "movl 0xac(%eax),%ecx\n\t"
    "movl 0xb4(%eax),%ebp\n\t"
    "movl 0xb0(%eax),%eax\n\t"
    "popfl\n\t"
    "ret")
#include "wine-seh32.inc"

static LONG dispatch_vectored(EXCEPTION_RECORD *, CONTEXT *, BOOL);
static void resume_exception(EXCEPTION_RECORD *record,CONTEXT *context)
{
    if (record->ExceptionFlags&EXCEPTION_NONCONTINUABLE) ExitProcess(STATUS_NONCONTINUABLE_EXCEPTION);
    dispatch_vectored(record,context,TRUE);
    resume_context(context);
}
void CDECL raise_exception_full_context(EXCEPTION_RECORD *record,CONTEXT *context)
{
    if (dispatch_vectored(record,context,FALSE)==EXCEPTION_CONTINUE_EXECUTION)
        resume_exception(record,context);
    NTSTATUS status=call_seh_handlers(record,context);
    if (status==STATUS_SUCCESS) resume_exception(record,context);
    if (status!=STATUS_UNHANDLED_EXCEPTION) raise_status(status,record);
    EXCEPTION_POINTERS pointers={record,context};
    if (PortUnhandledExceptionFilter(&pointers)==EXCEPTION_CONTINUE_EXECUTION)
        resume_exception(record,context);
    ExitProcess(record->ExceptionCode);
}
