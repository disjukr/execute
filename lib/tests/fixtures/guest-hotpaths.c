/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>
#include <wchar.h>

static const WCHAR *const words[]={
    L"",L"A",L"a",L"Ab",L"AB",L"Ab!",L"a-b",L"Abc",L"a b",L"a2",L"a10",
    L"\x00e9",L"e\x0301",L"\x00df",L"SS",L"\x039a",L"\x03ba",L"\x041e",
    L"\xd55c\xae00",L"\xd55c",L"\x4e2d",L"\x3042",L"\xe001",L"\xd83d\xde00"
};

void start(void)
{
    /* LOCALE_USE_CP_ACP has no effect on wide comparisons, but forces the
     * full Wine collation path for a differential comparison. */
    for (unsigned i=0;i<ARRAYSIZE(words);i++) for (unsigned j=0;j<ARRAYSIZE(words);j++) {
        int a=CompareStringEx(L"",NORM_IGNORECASE,words[i],-1,words[j],-1,NULL,NULL,0);
        int b=CompareStringEx(L"",NORM_IGNORECASE|LOCALE_USE_CP_ACP,words[i],-1,words[j],-1,NULL,NULL,0);
        if (!a || a!=b) ExitProcess(1);
    }
    static unsigned char bytes[12288], expected[4096];
    for (unsigned i=0;i<sizeof(expected);i++) expected[i]=(unsigned char)(i*31);
    unsigned char *p=bytes+4093;
    if (memcpy(p,expected,4096)!=p || memcmp(p,expected,4096)) ExitProcess(2);
    if (memmove(p+17,p,4096)!=p+17 || memcmp(p+17,expected,4096)) ExitProcess(3);
    memmove(p,p+17,4096);
    if (memcmp(p,expected,4096)) ExitProcess(4);
    if (memset(p+1,0x180,4094)!=p+1 || p[0] || p[4095]!=expected[4095]) ExitProcess(5);
    for (unsigned i=1;i<4095;i++) if (p[i]!=128) ExitProcess(6);
    if (memcmp(p,expected,4096)<=0 || memcmp(expected,p,4096)>=0) ExitProcess(7);
    if (memchr(p+1,0x180,4094)!=p+1 || memchr(p+1,1,4094)) ExitProcess(8);
    p[4000]=0;
    if (strnlen((char *)p+1,4094)!=3999 || strnlen((char *)p+1,300)!=300) ExitProcess(9);
    static WCHAR wide[4096];
    for (unsigned i=0;i<3901;i++) wide[i]=0xd55c;
    if (wcsnlen(wide,4096)!=3901 || wcsnlen(wide,256)!=256) ExitProcess(10);
    /* Reuse one address for several names, including a miss. A cached
     * export-table hint must never return the previous symbol. */
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    char name[]="HeapAlloc";
    FARPROC alloc=GetProcAddress(kernel,name);
    if (!alloc || GetProcAddress(kernel,name)!=alloc) ExitProcess(11);
    name[4]='X';
    if (GetProcAddress(kernel,name)) ExitProcess(12);
    memcpy(name,"HeapFree",9);
    FARPROC dealloc=GetProcAddress(kernel,name);
    if (!dealloc || dealloc==alloc || dealloc!=GetProcAddress(kernel,"HeapFree")) ExitProcess(13);
    ExitProcess(42);
}
