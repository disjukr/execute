/* SPDX-License-Identifier: MIT */
#include <windows.h>

void start(void)
{
    static const WCHAR alphabet[]=L" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    for (unsigned i=0;alphabet[i];i++) for (unsigned j=0;alphabet[j];j++) {
        WCHAR left[]={L'F',alphabet[i]},right[]={L'f',alphabet[j]};
        int expected=CompareStringEx(LOCALE_NAME_INVARIANT,NORM_IGNORECASE,left,2,right,2,NULL,NULL,0);
        if (!expected || CompareStringW(LOCALE_INVARIANT,NORM_IGNORECASE,left,2,right,2)!=expected)
            ExitProcess(1);
    }
    if (CompareStringW(LOCALE_INVARIANT,NORM_IGNORECASE,L"Segoe",5,L"Segoe UI",8)!=CSTR_LESS_THAN ||
        CompareStringW(LOCALE_INVARIANT,NORM_IGNORECASE,L"한글A",3,L"한글a",3)!=CSTR_EQUAL) ExitProcess(2);
    ExitProcess(42);
}
