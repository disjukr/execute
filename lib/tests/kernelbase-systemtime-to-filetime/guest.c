/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#define MARK 0x51219626u
static const ULONGLONG untouched=0x13579bcdfeca8642ULL;
static ULONGLONG ticks(FILETIME value)
{
    return ((ULONGLONG)value.dwHighDateTime<<32)|value.dwLowDateTime;
}
DWORD WINAPI start(void)
{
    static const struct { SYSTEMTIME input; ULONGLONG output; } examples[]={
        {{1601,1,0xffff,1,0,0,0,0},0},
        {{1970,1,42,1,0,0,0,0},116444736000000000ULL},
        {{1999,12,6,31,1,2,3,4},125910757230040000ULL},
        {{2000,2,0xffff,29,23,59,59,999},125963423999990000ULL},
        {{1900,3,65535,1,0,0,0,0},94405824000000000ULL},
        {{30827,12,100,31,23,59,59,999},9223149887999990000ULL},
    };
    static const SYSTEMTIME failures[]={
        {1600,12,0,31,23,59,59,999}, {30828,1,0,1,0,0,0,0},
        {0xffff,1,0,1,0,0,0,0}, {2000,0,0,1,0,0,0,0},
        {2000,13,0,1,0,0,0,0}, {2000,2,0,0,0,0,0,0},
        {2000,2,0,30,0,0,0,0}, {1900,2,0,29,0,0,0,0},
        {2000,2,0,29,24,0,0,0}, {2000,2,0,29,0,60,0,0},
        {2000,2,0,29,0,0,60,0}, {2000,2,0,29,0,0,0,1000},
        {2000,2,0,29,0xffff,0,0,0}, {2100,2,0,29,0,0,0,0},
    };
    _Alignas(8) struct { DWORD before; FILETIME output; DWORD after; } box={MARK,{0,0},MARK};
    _Static_assert(offsetof(__typeof__(box),output)==4,"ordinary FILETIME at four byte alignment");
    for (unsigned i=0;i<sizeof(examples)/sizeof(examples[0]);++i) {
        SetLastError(MARK);
        if(SystemTimeToFileTime(&examples[i].input,&box.output)!=TRUE ||
           ticks(box.output)!=examples[i].output || GetLastError()!=MARK ||
           box.before!=MARK || box.after!=MARK) return 1+i;
    }
    for (unsigned i=0;i<sizeof(failures)/sizeof(failures[0]);++i) {
        box.output=(FILETIME){(DWORD)untouched,(DWORD)(untouched>>32)};
        SetLastError(MARK);
        if(SystemTimeToFileTime(&failures[i],&box.output)!=FALSE ||
           ticks(box.output)!=untouched || GetLastError()!=ERROR_INVALID_PARAMETER ||
           box.before!=MARK || box.after!=MARK) return 10+i;
    }
    return 42;
}
