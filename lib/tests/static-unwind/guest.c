/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>
#include "../../process/static-unwind.h"
extern BYTE frame_pushed[],frame_body[],frame_epilogue[],frame_handler[],frame_start[],
            outer_return[],metadata_absent[];
__declspec(dllimport) int __cdecl _cputs(const char *);
__declspec(dllimport) LONG WINAPI NtProtectVirtualMemory(HANDLE,PVOID *,SIZE_T *,ULONG,ULONG *);
void fixture_outer(void);

CONTEXT context;
static struct execute_static_unwind_result_v1 result;
static const uint64_t untouched=UINT64_C(0x1357902468abcdef);
static WCHAR mode;
static volatile unsigned callback_seen;
static struct execute_static_search_result_v1 search_result;
unsigned start(void);
void *memcpy(void *,const void *,SIZE_T);

static void write_fields(const char prefix[15],const uint64_t *fields,unsigned count)
{
    char line[14+17*10+2];
    memcpy(line,prefix,14);
    SIZE_T pos=14;
    for (unsigned i=0;i<count;++i) {
        for (unsigned j=0;j<16;++j)
            line[pos++]="0123456789abcdef"[(fields[i]>>(60-j*4))&15];
        line[pos++]=' ';
    }
    line[pos]=0;
    _cputs(line);
}

__declspec(noinline) static void emit_search(void)
{
    search_result.action=0x24689123;
    search_result.frames=0x12345678;
    search_result.frame.image=untouched;
    const uint64_t fields[]={(ULONG_PTR)&context,(ULONG_PTR)&search_result,
        context.Rip,context.Rsp,(ULONG_PTR)start,(ULONG_PTR)frame_handler};
    write_fields("STATIC-SEARCH ",fields,6);
}

__declspec(noinline) static void authored_root_caller(void)
{
    RtlCaptureContext(&context);
    if (mode==L'Q') context.Rip=(ULONG_PTR)metadata_absent;
    emit_search();
    ++callback_seen;
}

static void CALLBACK authored_fls_callback(void *token)
{
    if ((ULONG_PTR)token!=0x1122) ExitProcess(184);
    RtlCaptureContext(&context);
    emit_search();
    ++callback_seen;
}

void *memset(void *out,int c,SIZE_T n)
{
    for (SIZE_T i=0;i<n;++i) ((BYTE *)out)[i]=(BYTE)c;
    return out;
}

void *memcpy(void *out,const void *in,SIZE_T n)
{
    for (SIZE_T i=0;i<n;++i) ((BYTE *)out)[i]=((const BYTE *)in)[i];
    return out;
}

void fixture_emit(void)
{
    const ULONG_PTR original=context.Rsp;
    if (context.Rip!=(ULONG_PTR)frame_body || context.R12!=0x8877665544332211ULL)
        ExitProcess(180);
    if (mode==L'T') { emit_search(); return; }
    ULONG_PTR expected_frame=original;
    ULONG_PTR expected_handler=(ULONG_PTR)frame_handler, output=(ULONG_PTR)&result;
    if (mode==L'P') {
        context.Rip=(ULONG_PTR)frame_pushed;
        context.Rsp+=32;
        expected_frame+=32;
        expected_handler=0;
    } else if (mode==L'E') context.Rip=(ULONG_PTR)frame_epilogue;
    else if (mode==L'M') context.Rip=(ULONG_PTR)metadata_absent;
    else if (mode==L'O') context.Rsp=(ULONG_PTR)&result;
    else if (mode==L'B') {
        ULONG_PTR high;
        __asm__ volatile("movq %%gs:8,%0":"=r"(high));
        context.Rsp=high-8;
    } else if (mode==L'I') output=((ULONG_PTR)frame_handler+7)&~(ULONG_PTR)7;
    ULONG previous=0;
    void *protect_at=NULL;
    SIZE_T bytes=1;
    if (mode==L'W') {
        DWORD64 base=0;
        PRUNTIME_FUNCTION f=RtlLookupFunctionEntry(context.Rip,&base,NULL);
        if (!f) ExitProcess(181);
        protect_at=(void *)(base+f->UnwindData);
        if (NtProtectVirtualMemory((HANDLE)-1,&protect_at,&bytes,PAGE_READWRITE,&previous))
            ExitProcess(182);
    }
    result.image=untouched;
    uint64_t fields[]={(ULONG_PTR)&context,output,(ULONG_PTR)&result,context.Rip,context.Rsp,
        (ULONG_PTR)outer_return,original+48,expected_frame,expected_handler,(ULONG_PTR)frame_start};
    write_fields("STATIC-UNWIND ",fields,10);
    if (mode==L'W' && NtProtectVirtualMemory((HANDLE)-1,&protect_at,&bytes,previous,&previous))
        ExitProcess(183);
}
unsigned start(void)
{
    mode=GetCommandLineW()[0];
    if (mode==L'R' || mode==L'Q') {
        authored_root_caller();
        if (callback_seen!=1) return 185;
    } else if (mode==L'J') {
        DWORD slot=FlsAlloc(authored_fls_callback);
        if (slot==FLS_OUT_OF_INDEXES || !FlsSetValue(slot,(void *)0x1122) ||
            !FlsFree(slot) || callback_seen!=1) return 186;
    } else fixture_outer();
    return 42;
}
