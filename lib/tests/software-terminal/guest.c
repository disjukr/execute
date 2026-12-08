/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

__declspec(dllimport) int __cdecl _cputs(const char *);
void WINAPI call_owned(EXCEPTION_RECORD *);
void WINAPI call_with_language(EXCEPTION_RECORD *);
extern const BYTE captured_caller_pc[];
enum { code=0xe0427a69u };
static WCHAR mode;
static DWORD origin;
static volatile ULONG_PTR previous;
static volatile unsigned invoked;
static const ULONG_PTR a0=0x9abc156789887766ULL,a1=0x4876543210012345ULL;
#define REQUIRE(expr,code) do {if (!(expr)) ExitProcess(code);} while (0)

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
    char text[10+2*17+1]="SEH-SWAP: ";
    const uint64_t words[]={filter,(uintptr_t)&previous};
    previous=0x8877112255663344ULL;
    unsigned j=10;
    for (unsigned i=0;i<2;++i) {
        for (unsigned k=0;k<16;++k) text[j++]="0123456789abcdef"[(words[i]>>(60-4*k))&15];
        text[j++]=' ';
    }
    text[j]=0;
    _cputs(text);
    REQUIRE(previous!=0x8877112255663344ULL,195);
    return previous;
}

__declspec(noinline) static void issue_normal(void)
{
    EXCEPTION_RECORD r={.ExceptionCode=mode==L'H'?EXCEPTION_ACCESS_VIOLATION:code,
        .ExceptionFlags=mode==L'C'?EXCEPTION_NONCONTINUABLE:0,.NumberParameters=2,
        .ExceptionInformation={a0,a1}};
    if (mode==L'K') call_with_language(&r);
    else call_owned(&r);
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
            r->ExceptionAddress==captured_caller_pc && r->ExceptionFlags==(mode==L'C'),198);
    REQUIRE(c->Rip==(uintptr_t)captured_caller_pc && c->Rcx==(uintptr_t)r &&
            c->R12==0x1122334455667788ULL && !(c->Rsp&15),199);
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
unsigned start(void)
{
    mode=GetCommandLineW()[0];
    origin=GetCurrentThreadId();
    ULONG_PTR selected=mode==L'Z'?0:(mode==L'V'?(ULONG_PTR)&previous:(ULONG_PTR)filter);
    REQUIRE(swap_filter(selected)==0,203);
    if (mode==L'T' || mode==L'W') {
        HANDLE child=CreateThread(NULL,0,worker,(void *)0x1234,0,NULL);
        REQUIRE(child && WaitForSingleObject(child,5000)==WAIT_OBJECT_0 && CloseHandle(child),204);
        REQUIRE(mode==L'T' && swap_filter((uintptr_t)filter)==(uintptr_t)alternate_filter,205);
    }
    issue_normal();
    return 206;
}
