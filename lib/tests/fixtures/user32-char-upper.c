#include <windows.h>
#include "user32-conversion-probe.h"

void start(void)
{
    /* A counted buffer includes its interior NUL; a NUL-terminated call does not. */
    WCHAR buf[]={0x005a,0x0061,0x00e9,0x03c3,0x03c2,0x00df,0xd801,0xdc28,0,0x007a,0x0051};
    const WCHAR expected[]={0x005a,0x0041,0x00c9,0x03a3,0x03c2,0x00df,0xd801,0xdc00,0,0x005a,0x0051};
    SetLastError(913);
    if (CharUpperBuffW(buf+1,9)!=9 || GetLastError()!=913) ExitProcess(1);
    for (unsigned i=0;i<ARRAYSIZE(buf);i++) if (buf[i]!=expected[i]) ExitProcess(2);

    WCHAR word[]={0x0062,0,0x0078};
    if (CharUpperW(word)!=word || word[0]!=0x0042 || word[1] || word[2]!=0x0078 ||
        GetLastError()!=913) ExitProcess(3);
    if ((ULONG_PTR)CharUpperW((LPWSTR)(ULONG_PTR)0x00e9)!=0x00c9 ||
        (ULONG_PTR)CharUpperW((LPWSTR)(ULONG_PTR)0x00df)!=0x00df ||
        CharUpperW(NULL) || GetLastError()!=913) ExitProcess(4);
    if (CharUpperBuffW(NULL,8) || GetLastError()!=913) ExitProcess(5);

    if (CharUpperBuffW(word,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        CharUpperBuffW(word,~(DWORD)0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        word[0]!=0x0042 || word[1] || word[2]!=0x0078) ExitProcess(6);
    WCHAR empty[]={0};
    SetLastError(914);
    if (CharUpperW(empty)!=empty || empty[0] || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(7);
    WCHAR isolated[]={0xd801,0x0062,0xdc28,0x0063};
    if (CharUpperBuffW(isolated,4)!=4 || isolated[0]!=0xd801 || isolated[1]!=0x0042 ||
        isolated[2]!=0xdc28 || isolated[3]!=0x0043) ExitProcess(8);
    check_user32_conversion();
    ExitProcess(42);
}
