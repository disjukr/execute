/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

__declspec(dllimport) int __cdecl _cputs(const char *);
static volatile uint32_t decision;

void *memcpy(void *dest,const void *src,size_t size)
{
    for (size_t n=0;n<size;++n) ((BYTE *)dest)[n]=((const BYTE *)src)[n];
    return dest;
}

static void signal(const uint64_t *words)
{
    char text[11+4*17+1]="SEH-RAISE: ";
    unsigned j=11;
    for (unsigned i=0;i<4;++i) {
        for (unsigned k=0;k<16;++k) text[j++]="0123456789abcdef"[(words[i]>>(60-4*k))&15];
        text[j++]=' ';
    }
    text[j]=0;
    _cputs(text);
}

void DECLSPEC_NORETURN WINAPI fixture_dispatch(EXCEPTION_RECORD *record,CONTEXT *context,DWORD first)
{
    decision=0;
    const uint64_t args[]={(uintptr_t)record,(uintptr_t)context,first,(uintptr_t)&decision};
    signal(args);
    if (!decision) ExitProcess(192); /* The test transport must supply the real core decision. */
    ExitProcess(decision);
}
void DECLSPEC_NORETURN WINAPI fixture_debug_raise_rejected(void) { ExitProcess(0xc00000bbu); }
void DECLSPEC_NORETURN WINAPI fixture_raise_status_rejected(void) { ExitProcess(0xc00000bbu); }
