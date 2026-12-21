/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static volatile DWORD *page;
static volatile unsigned filters, cleanups;

static int inspect(EXCEPTION_POINTERS *error, ULONG_PTR operation, BOOL retry)
{
    const EXCEPTION_RECORD *record=error->ExceptionRecord;
    const CONTEXT *context=error->ContextRecord;
    DWORD old;
    if (record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || record->ExceptionFlags ||
        record->NumberParameters!=2 || record->ExceptionInformation[0]!=operation ||
        record->ExceptionInformation[1]!=(ULONG_PTR)page ||
        record->ExceptionAddress!=(void *)context->Rip || !context->Rsp ||
        (context->ContextFlags&CONTEXT_FULL)!=CONTEXT_FULL) ExitProcess(7);
    ++filters;
    if (!retry) return EXCEPTION_EXECUTE_HANDLER;
    if (!VirtualProtect((void *)page,4096,PAGE_READWRITE,&old) || old!=PAGE_READONLY) ExitProcess(8);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static __declspec(noinline) DWORD read_value(void)
{
    return *page;
}

static __declspec(noinline) void write_value(void)
{
    *page=42;
}

static __declspec(noinline) void guarded_read(void)
{
    __try {
        if (read_value()!=42) ExitProcess(9);
    } __finally {
        if (AbnormalTermination()) ++cleanups;
    }
}

static __declspec(noinline) void handled(void)
{
    DWORD old;
    page=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READONLY);
    if (!page) ExitProcess(1);
    __try {
        write_value();
    } __except (inspect(GetExceptionInformation(),1,TRUE)) {
        ExitProcess(2);
    }
    if (filters!=1 || read_value()!=42) ExitProcess(3);
    if (!VirtualProtect((void *)page,4096,PAGE_NOACCESS,&old)) ExitProcess(4);
    __try {
        guarded_read();
        ExitProcess(5);
    } __except (inspect(GetExceptionInformation(),0,FALSE)) {
        if (filters!=2 || cleanups!=1) ExitProcess(6);
    }
    __try {
        ((void (*)(void))page)();
        ExitProcess(12);
    } __except (inspect(GetExceptionInformation(),8,FALSE)) {
        if (filters!=3 || cleanups!=1) ExitProcess(13);
    }
    VirtualFree((void *)page,0,MEM_RELEASE);
}

static volatile unsigned seen, resumed, first;
static void *front;

static LONG WINAPI priority(EXCEPTION_POINTERS *p)
{
    if (p->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
        seen || ++first!=1 || !RemoveVectoredExceptionHandler(front)) ExitProcess(21);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI observe_fault(EXCEPTION_POINTERS *p)
{
    EXCEPTION_RECORD *record=p->ExceptionRecord;
    if (!first || !p->ContextRecord->Rip || record->ExceptionAddress!=(void *)p->ContextRecord->Rip)
        ExitProcess(22);
    ++seen;
    if (record->ExceptionCode==0xe1234567) {
        if (record->NumberParameters!=1 || record->ExceptionInformation[0]!=42)
            ExitProcess(23);
    } else if (record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
               record->ExceptionInformation[1]!=(ULONG_PTR)page) ExitProcess(24);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI handle_fault(EXCEPTION_POINTERS *p)
{
    DWORD old;
    if (p->ExceptionRecord->ExceptionCode==0xe1234567) return EXCEPTION_CONTINUE_EXECUTION;
    if (!VirtualProtect((void *)page,4096,PAGE_READWRITE,&old) || old!=PAGE_NOACCESS)
        ExitProcess(25);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static LONG WINAPI continued(EXCEPTION_POINTERS *p)
{
    if (p->ExceptionRecord->ExceptionAddress!=(void *)p->ContextRecord->Rip) ExitProcess(31);
    ++resumed;
    return EXCEPTION_CONTINUE_SEARCH;
}

static void vectored(void)
{
    enum { count=80 }; /* Exceed the old fixed table of 64 handlers. */
    void *observers[count];
    for (unsigned i=0;i<count;i++) {
        observers[i]=AddVectoredExceptionHandler(0,observe_fault);
        if (!observers[i]) ExitProcess(20);
    }
    front=AddVectoredExceptionHandler(1,priority);
    void *last=AddVectoredExceptionHandler(0,handle_fault);
    void *resume=AddVectoredContinueHandler(0,continued);
    if (!front || !last || !resume || RemoveVectoredExceptionHandler(resume)) ExitProcess(26);
    page=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS);
    if (!page) ExitProcess(27);
    write_value();
    if (seen!=count || resumed!=1 || read_value()!=42) ExitProcess(28);
    ULONG_PTR arg=42;
    RaiseException(0xe1234567,0,1,&arg);
    if (seen!=2*count || resumed!=2 || !RemoveVectoredContinueHandler(resume) ||
        !RemoveVectoredExceptionHandler(last)) ExitProcess(29);
    for (unsigned i=0;i<count;i++)
        if (!RemoveVectoredExceptionHandler(observers[i])) ExitProcess(30);
    VirtualFree((void *)page,0,MEM_RELEASE);
}

void start(void)
{
    if (GetCommandLineW()[0]=='u') {
        page=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS);
        if (!page) ExitProcess(10);
        read_value();
        ExitProcess(11);
    }
    if (GetCommandLineW()[0]=='v') vectored();
    handled();
    ExitProcess(42);
}
