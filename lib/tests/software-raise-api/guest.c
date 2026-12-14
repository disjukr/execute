/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

__declspec(dllimport) int __cdecl _cputs(const char *);
void WINAPI call_with_language(DWORD,DWORD,DWORD,const ULONG_PTR *);
__declspec(dllimport) void WINAPI RtlRaiseException(EXCEPTION_RECORD *);
enum { code=0xe0427a69u };
static WCHAR mode;
static DWORD origin;
static ULONG_PTR ordinary_data;
static volatile unsigned invoked;
static const ULONG_PTR a0=0x9abc156789887766ULL,a1=0x4876543210012345ULL;
#define REQUIRE(expr,code) do {if (!(expr)) ExitProcess(code);} while (0)

/* This is a guest PE language handler, distinct from the terminal filter.
 * Verify the dispatcher data and resume the interrupted AMD64 call site. */
EXCEPTION_DISPOSITION WINAPI language_sentinel(EXCEPTION_RECORD *record,void *frame,CONTEXT *context,
                                                DISPATCHER_CONTEXT *dispatch)
{
    REQUIRE(mode==L'K' && ++invoked==1 && GetCurrentThreadId()==origin && frame && record &&
            record->ExceptionCode==code && !record->ExceptionFlags &&
            record->NumberParameters==2 && record->ExceptionInformation[0]==a0 &&
            record->ExceptionInformation[1]==a1 && context && context->Rip==(ULONG_PTR)record->ExceptionAddress &&
            dispatch && dispatch->EstablisherFrame==(ULONG_PTR)frame &&
            dispatch->HandlerData && *(DWORD *)dispatch->HandlerData==0x503aeb61,209);
    return ExceptionContinueExecution;
}

void *memset(void *dest,int value,size_t size)
{
    for (size_t i=0;i<size;++i) ((BYTE *)dest)[i]=(BYTE)value;
    return dest;
}
void *memcpy(void *dest,const void *src,size_t size)
{
    for (size_t i=0;i<size;++i) ((BYTE *)dest)[i]=((const BYTE *)src)[i];
    return dest;
}

static ULONG_PTR swap_filter(ULONG_PTR filter)
{
    return (ULONG_PTR)SetUnhandledExceptionFilter((LPTOP_LEVEL_EXCEPTION_FILTER)filter);
}

__declspec(noinline) static void issue_normal(void)
{
    const DWORD input_code=mode==L'H'?EXCEPTION_ACCESS_VIOLATION:code;
    const DWORD flags=mode==L'C'?EXCEPTION_NONCONTINUABLE:0;
    const ULONG_PTR args[]={a0,a1};
    if (mode==L'K') {
        call_with_language(input_code,flags,2,args);
        ExitProcess(invoked==1 ? 42 : 208);
    }
    else RaiseException(input_code,flags,2,args);
    REQUIRE(InterlockedIncrement((volatile LONG *)&invoked)==0,196); /* Never returned. */
}

static LONG WINAPI filter(EXCEPTION_POINTERS *p)
{
    REQUIRE(++invoked==1 && GetCurrentThreadId()==origin && p && p->ExceptionRecord &&
            p->ContextRecord,197);
    const EXCEPTION_RECORD *r=p->ExceptionRecord;
    const CONTEXT *c=p->ContextRecord;
    REQUIRE(r->ExceptionCode==code && !r->ExceptionRecord && r->NumberParameters==2 &&
            r->ExceptionInformation[0]==a0 && r->ExceptionInformation[1]==a1 &&
            r->ExceptionFlags==(mode==L'C'),198);
    DWORD64 image=0;
    PRUNTIME_FUNCTION func=RtlLookupFunctionEntry(c->Rip,&image,NULL);
    REQUIRE(c->Rip==(uintptr_t)r->ExceptionAddress && c->Rcx==(uintptr_t)r && !(c->Rsp&15) &&
            func && image==(uintptr_t)GetModuleHandleW(L"kernelbase.dll") &&
            *(const BYTE *)c->Rip==0x90,199);
    _cputs("GUEST FILTER\n");
    if (mode==L'N') issue_normal();
    if (mode==L'I') return 7;
    if (mode==L'A' || mode==L'T') return EXCEPTION_EXECUTE_HANDLER;
    if (mode==L'C' || mode==L'E') return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI alternate_filter(EXCEPTION_POINTERS *p)
{
    (void)p;
    ExitProcess(200);
}
static DWORD WINAPI worker(void *arg)
{
    REQUIRE(arg==(void *)0x1234 && GetCurrentThreadId()!=origin,201);
    REQUIRE(swap_filter((uintptr_t)alternate_filter)==(uintptr_t)filter,202);
    if (mode==L'W') issue_normal();
    return 42;
}
/* Authored PE binds the real installed UCRT's two app-facing contracts.
 * This is a guest ABI check only, no borrowed UCRT or Windows host call. */
__declspec(noinline) static void check_combined_ucrt_imports(void)
{
    HMODULE kb=GetModuleHandleW(L"kernelbase.dll"), k32=GetModuleHandleW(L"kernel32.dll"),
            nt=GetModuleHandleW(L"ntdll.dll");
    REQUIRE(kb && k32 && nt,210);
    REQUIRE(GetProcAddress(kb,MAKEINTRESOURCEA(22))==(FARPROC)HeapQueryInformation &&
            GetProcAddress(kb,MAKEINTRESOURCEA(69))==(FARPROC)RaiseException &&
            GetProcAddress(kb,MAKEINTRESOURCEA(70))==(FARPROC)SetUnhandledExceptionFilter &&
            GetProcAddress(kb,MAKEINTRESOURCEA(71))==(FARPROC)UnhandledExceptionFilter,211);
    REQUIRE(GetProcAddress(k32,MAKEINTRESOURCEA(66))==(FARPROC)GetCurrentThread &&
            GetProcAddress(k32,MAKEINTRESOURCEA(67))==(FARPROC)GetCurrentProcess &&
            GetProcAddress(k32,MAKEINTRESOURCEA(68))==(FARPROC)RaiseException &&
            GetProcAddress(k32,MAKEINTRESOURCEA(69))==(FARPROC)SetUnhandledExceptionFilter &&
            GetProcAddress(k32,MAKEINTRESOURCEA(70))==(FARPROC)UnhandledExceptionFilter &&
            GetProcAddress(nt,MAKEINTRESOURCEA(222))==(FARPROC)RtlRaiseException,212);
    REQUIRE(GetCurrentProcess()==(HANDLE)-1 && GetCurrentThread()==(HANDLE)-2,213);
    HANDLE heap=GetProcessHeap();
    ULONG mode=0xaabbccdd;
    SIZE_T n=0;
    REQUIRE(heap && HeapQueryInformation(heap,HeapCompatibilityInformation,&mode,sizeof(mode),&n) &&
            /* Wine promotes the process heap to LFH as DLL allocations grow. */
            (mode==0 || mode==2) && n==sizeof(mode),214);
}

static void check_rtl_filter(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *rtl_filter)(EXCEPTION_POINTERS *)=(void *)GetProcAddress(ntdll,"RtlUnhandledExceptionFilter");
    EXCEPTION_RECORD record={.ExceptionCode=code};
    CONTEXT context={0};
    EXCEPTION_POINTERS pair={&record,&context};
    REQUIRE(rtl_filter && swap_filter((ULONG_PTR)alternate_filter)==0 &&
            rtl_filter(&pair)==EXCEPTION_CONTINUE_SEARCH,215);
    record.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;
    REQUIRE(rtl_filter(&pair)==EXCEPTION_CONTINUE_SEARCH,216);
    record.ExceptionCode=0xc0000194; /* STATUS_POSSIBLE_DEADLOCK */
    REQUIRE(rtl_filter(&pair)==EXCEPTION_CONTINUE_EXECUTION &&
            swap_filter(0)==(ULONG_PTR)alternate_filter,217);
}

unsigned start(void)
{
    mode=GetCommandLineW()[0];
    if (mode==L'D') {
        check_rtl_filter();
        return 42;
    }
    check_combined_ucrt_imports();
    origin=GetCurrentThreadId();
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll"), base=GetModuleHandleW(L"kernelbase.dll");
    REQUIRE(kernel && base && GetProcAddress(kernel,"SetUnhandledExceptionFilter")==
            (FARPROC)SetUnhandledExceptionFilter && GetProcAddress(base,"SetUnhandledExceptionFilter")==
            (FARPROC)SetUnhandledExceptionFilter && GetProcAddress(kernel,"RaiseException")==
            (FARPROC)RaiseException && GetProcAddress(base,"RaiseException")==
            (FARPROC)RaiseException,207);
    ULONG_PTR selected=mode==L'Z'?0:(mode==L'V'?(ULONG_PTR)&ordinary_data:(ULONG_PTR)filter);
    REQUIRE(swap_filter(selected)==0,203);
    if (mode==L'T' || mode==L'W') {
        HANDLE child=CreateThread(NULL,0,worker,(void *)0x1234,0,NULL);
        REQUIRE(child && WaitForSingleObject(child,5000)==WAIT_OBJECT_0 && CloseHandle(child),204);
        REQUIRE(mode==L'T' && swap_filter((uintptr_t)filter)==(uintptr_t)alternate_filter,205);
    }
    issue_normal();
    return 206;
}
