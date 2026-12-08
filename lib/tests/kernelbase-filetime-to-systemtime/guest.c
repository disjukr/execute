/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#define MARK 0x4d169f42u
static FILETIME filetime(ULONGLONG ticks) {
    return (FILETIME){(DWORD)ticks,(DWORD)(ticks>>32)};
}
static int equals(const SYSTEMTIME *a,const SYSTEMTIME *b) {
    return a->wYear==b->wYear && a->wMonth==b->wMonth &&
        a->wDayOfWeek==b->wDayOfWeek && a->wDay==b->wDay &&
        a->wHour==b->wHour && a->wMinute==b->wMinute &&
        a->wSecond==b->wSecond && a->wMilliseconds==b->wMilliseconds;
}
DWORD WINAPI start(void)
{
    static const struct { ULONGLONG input; SYSTEMTIME expected; } examples[]={
        {0,{1601,1,1,1,0,0,0,0}},
        {9999,{1601,1,1,1,0,0,0,0}},
        {10000,{1601,1,1,1,0,0,0,1}},
        {116444736000000000ULL,{1970,1,4,1,0,0,0,0}},
        {94405824000000000ULL,{1900,3,4,1,0,0,0,0}},
        {125963423999990001ULL,{2000,2,2,29,23,59,59,999}},
        {0x7fff35f4f06c7fffULL,{30827,12,5,31,23,59,59,999}},
        {0x7fffffffffffffffULL,{30828,9,4,14,2,48,5,477}},
    };
    static const ULONGLONG invalid[]={0x8000000000000000ULL,0xffffffffffffffffULL};
    static const SYSTEMTIME untouched={17,18,19,20,21,22,23,24};
    _Alignas(8) struct { DWORD before; FILETIME input; DWORD after; } in={MARK,{0,0},MARK};
    _Alignas(8) struct { WORD before; SYSTEMTIME output; WORD after; } out={0x55aa,{0},0xa55a};
    _Static_assert(offsetof(__typeof__(in),input)==4,"ordinary 4-byte FILETIME alignment");
    _Static_assert(offsetof(__typeof__(out),output)==2,"ordinary 2-byte SYSTEMTIME alignment");
    for(unsigned i=0;i<sizeof(examples)/sizeof(examples[0]);++i) {
        in.input=filetime(examples[i].input);
        SetLastError(MARK);
        if(FileTimeToSystemTime(&in.input,&out.output)!=TRUE ||
           !equals(&out.output,&examples[i].expected) || GetLastError()!=MARK ||
           in.before!=MARK || in.after!=MARK || out.before!=0x55aa || out.after!=0xa55a)
            return 1+i;
    }
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i) {
        in.input=filetime(invalid[i]);
        out.output=untouched;
        SetLastError(MARK);
        if(FileTimeToSystemTime(&in.input,&out.output)!=FALSE ||
           !equals(&out.output,&untouched) || GetLastError()!=ERROR_INVALID_PARAMETER ||
           in.before!=MARK || in.after!=MARK || out.before!=0x55aa || out.after!=0xa55a)
            return 10+i;
    }
    return 42;
}
