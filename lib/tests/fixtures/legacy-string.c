#include <windows.h>

void start(void)
{
    char text[600];
    WCHAR wide[12];
    for (int i=0;i<512;i++) text[i]='a'+i%26;
    text[512]=0;
    SetLastError(0x5555);
    if (lstrcpyA(text+1,text)!=text+1 || text[257]!='a'+256%26 || text[513] ||
        lstrcatA(text,"!")!=text || text[513]!='!' || text[514] ||
        lstrcpyW(wide,L"가")!=wide || lstrcatW(wide,L"나다")!=wide ||
        wide[0]!=L'가' || wide[1]!=L'나' || wide[2]!=L'다' || wide[3] ||
        GetLastError()!=0x5555) ExitProcess(1);
    if (lstrcpyA(text,NULL) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(2);
    SetLastError(0);
    if (lstrcatW(NULL,L"test") || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(3);
    ExitProcess(42);
}
