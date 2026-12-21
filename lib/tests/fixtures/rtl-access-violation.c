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

void start(void)
{
    if (GetCommandLineW()[0]=='u') {
        page=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS);
        if (!page) ExitProcess(10);
        read_value();
        ExitProcess(11);
    }
    handled();
    ExitProcess(42);
}
