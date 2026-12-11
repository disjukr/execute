#include <windows.h>

void start(void)
{
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    if (!ntdll) ExitProcess(1);
    SIZE_T (__cdecl *length)(const char *)=(void *)GetProcAddress(ntdll,"strlen");
    int (__cdecl *compare)(const char *,const char *)=(void *)GetProcAddress(ntdll,"strcmp");
    int (__cdecl *copy)(char *,SIZE_T,const char *)=(void *)GetProcAddress(ntdll,"strcpy_s");
    int (__cdecl *compare_folded)(const WCHAR *,const WCHAR *)=(void *)GetProcAddress(ntdll,"_wcsicmp");
    SIZE_T (__cdecl *wide_length)(const WCHAR *)=(void *)GetProcAddress(ntdll,"wcslen");
    int (__cdecl *compare_prefix)(const WCHAR *,const WCHAR *,SIZE_T)=(void *)GetProcAddress(ntdll,"wcsncmp");
    int (__cdecl *space)(WCHAR)=(void *)GetProcAddress(ntdll,"iswspace");
    unsigned missing=(!length) | ((!compare)<<1) | ((!copy)<<2) | ((!compare_folded)<<3) |
        ((!wide_length)<<4) | ((!compare_prefix)<<5) | ((!space)<<6);
    if (missing) ExitProcess(0x80|missing);

    const char high[]={(char)0x80,0};
    if (length("") || length("a\0b")!=1 || length(high)!=1 ||
        compare("abc","abc") || compare("abc","abcd")>=0 ||
        compare(high,"\x7f")<=0 || compare("\x7f",high)>=0)
        ExitProcess(2);

    char buffer[]={'?','?','?','!','\0'};
    if (copy(buffer,3,"ab") || compare(buffer,"ab") || buffer[3]!='!' ||
        copy(buffer,3,"abc")!=34 || buffer[0] || buffer[3]!='!')
        ExitProcess(3);

    const WCHAR surrogate_pair[]={0xd83d,0xde42,0};
    if (wide_length(L"") || wide_length(surrogate_pair)!=2 ||
        compare_folded(L"Execute",L"EXECUTE") || compare_folded(L"ab",L"AC")>=0 ||
        compare_folded(L"\u00c9",L"\u00e9")>=0 ||
        compare_prefix(L"a",L"b",0) || compare_prefix(L"xya",L"xyb",2) ||
        compare_prefix(L"xya",L"xyb",3)>=0 || compare_prefix(L"xy",L"xya",3)>=0)
        ExitProcess(4);

    if (space(L' ')!=C1_SPACE || space(L'\t')!=C1_SPACE ||
        space(0x3000) || space(L'x') || space(0))
        ExitProcess(5);
    if (!FreeLibrary(ntdll)) ExitProcess(6);
    ExitProcess(42);
}
