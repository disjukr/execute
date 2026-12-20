/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

__declspec(dllimport) int __cdecl _cputs(const char *);
__declspec(dllimport) void *WINAPI RtlGetCurrentPeb(void);
enum { code=0xe0427a69u };
#define REQUIRE(expr,code) do {if (!(expr)) ExitProcess(code);} while (0)
static WCHAR mode;
static DWORD original_tid, handler_tid;
static volatile unsigned calls;
static ULONG_PTR ordinary_data;
static EXCEPTION_POINTERS *expected_pair;

void *memcpy(void *dest,const void *src,size_t size)
{
    for (size_t i=0;i<size;++i) ((BYTE *)dest)[i]=((const BYTE *)src)[i];
    return dest;
}
void *memset(void *dest,int value,size_t size)
{
    for (size_t i=0;i<size;++i) ((BYTE *)dest)[i]=(BYTE)value;
    return dest;
}

static LONG WINAPI filter(EXCEPTION_POINTERS *p)
{
    REQUIRE(++calls==1 && GetCurrentThreadId()==handler_tid && p==expected_pair &&
            p->ContextRecord && p->ExceptionRecord,190);
    const CONTEXT *c=p->ContextRecord;
    const EXCEPTION_RECORD *r=p->ExceptionRecord;
    REQUIRE(r->ExceptionCode==code && r->ExceptionAddress==(void *)c->Rip &&
            r->NumberParameters==2 && r->ExceptionInformation[0]==0x12345678ULL &&
            r->ExceptionInformation[1]==0xa987654321fedcbaULL &&
            r->ExceptionFlags==(mode==L'C'?EXCEPTION_NONCONTINUABLE:0),191);
    _cputs("GUEST DIRECT FILTER\n");
    if (mode==L'R') {
        REQUIRE(UnhandledExceptionFilter(p)==EXCEPTION_CONTINUE_SEARCH && calls==1,192);
        return EXCEPTION_EXECUTE_HANDLER;
    }
    if (mode==L'I') {
        /* Run longer than 256 CPU slices before returning the raw LONG. */
        unsigned count=6500001;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(count) : : "cc");
        return count ? 0 : 7;
    }
    if (mode==L'C') return EXCEPTION_CONTINUE_EXECUTION;
    if (mode==L'S') return EXCEPTION_CONTINUE_SEARCH; /* Direct Wine fallback is 1. */
    return EXCEPTION_EXECUTE_HANDLER;
}

__declspec(noinline) static void with_explicit_context(CONTEXT *foreign)
{
    CONTEXT captured;
    RtlCaptureContext(&captured);
    CONTEXT *context=foreign?foreign:&captured;
    const ULONG_PTR ip=context->Rip, sp=context->Rsp;
    EXCEPTION_RECORD record={.ExceptionCode=mode==L'H'?EXCEPTION_ACCESS_VIOLATION:code,
        .ExceptionFlags=mode==L'C'?EXCEPTION_NONCONTINUABLE:mode==L'N'?EXCEPTION_NESTED_CALL:0,
        .ExceptionAddress=(void *)ip,.NumberParameters=2,.ExceptionInformation={0x12345678,0xa987654321fedcbaULL}};
    EXCEPTION_POINTERS pair={&record,context};
    expected_pair=&pair;
    handler_tid=GetCurrentThreadId();
    BYTE *debug=RtlGetCurrentPeb();
    REQUIRE(debug && !debug[2],193);
    if (mode==L'D') debug[2]=1; /* Authored guest-only nonnative debugger marker. */
    const LONG result=UnhandledExceptionFilter(mode==L'Y'?NULL:&pair);
    if (mode==L'D') debug[2]=0;
    REQUIRE(context->Rip==ip && context->Rsp==sp,194);
    LONG expected=EXCEPTION_EXECUTE_HANDLER;
    if (mode==L'C') expected=EXCEPTION_CONTINUE_EXECUTION;
    if (mode==L'I') expected=7;
    if (mode==L'N' || mode==L'H' || mode==L'V' || mode==L'D' || mode==L'F' || mode==L'Y')
        expected=EXCEPTION_CONTINUE_SEARCH;
    REQUIRE(result==expected,195);
    const BOOL called=mode==L'S'||mode==L'A'||mode==L'C'||mode==L'I'||mode==L'R'||mode==L'T';
    REQUIRE(calls==(unsigned)called,196);
    expected_pair=NULL;
}

static DWORD WINAPI worker(void *params)
{
    REQUIRE(GetCurrentThreadId()!=original_tid,197);
    with_explicit_context(params);
    return 42;
}

unsigned start(void)
{
    mode=GetCommandLineW()[0];
    original_tid=GetCurrentThreadId();
    HMODULE kb=GetModuleHandleW(L"kernelbase.dll"), k=GetModuleHandleW(L"kernel32.dll");
    REQUIRE(kb && k && GetProcAddress(kb,"UnhandledExceptionFilter")==
      (FARPROC)UnhandledExceptionFilter && GetProcAddress(k,"UnhandledExceptionFilter")==
      (FARPROC)UnhandledExceptionFilter,198);
    LPTOP_LEVEL_EXCEPTION_FILTER selected=mode==L'Z'?NULL:mode==L'V'?
      (LPTOP_LEVEL_EXCEPTION_FILTER)(ULONG_PTR)&ordinary_data:filter;
    REQUIRE(SetUnhandledExceptionFilter(selected)==NULL,199);
    if (mode==L'T' || mode==L'F') {
        CONTEXT caller;
        RtlCaptureContext(&caller);
        HANDLE child=CreateThread(NULL,0,worker,mode==L'F'?&caller:NULL,0,NULL);
        REQUIRE(child && WaitForSingleObject(child,5000)==WAIT_OBJECT_0 && CloseHandle(child),200);
        REQUIRE(calls==(mode==L'T'?1u:0u),201);
    } else with_explicit_context(NULL);
    REQUIRE(SetUnhandledExceptionFilter(NULL)==selected,202);
    return 42; /* Proof the normal caller is still running. */
}
