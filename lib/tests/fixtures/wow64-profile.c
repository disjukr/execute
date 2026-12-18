#include <windows.h>

static void check_profile(void)
{
    static const WCHAR path[]=L"C:\\Apps\\prefs.ini";
    static const char ansi[]="C:\\Apps\\prefs.ini";
    WCHAR buffer[8];
    if (!WritePrivateProfileStringW(L"test",L"count",L"0x2a",path)) ExitProcess(1000+GetLastError());
    if (GetPrivateProfileIntA("TEST","count",1,ansi)!=42) ExitProcess(192);
    if (!WritePrivateProfileStringA("test","size","11",ansi)) ExitProcess(193);
    if (GetPrivateProfileStringW(L"test",L"size",NULL,buffer,8,path)!=2 ||
        buffer[0]!='1' || buffer[1]!='1' || buffer[2]) ExitProcess(194);
    if (!WritePrivateProfileStringW(L"test",L"count",NULL,path) ||
        GetPrivateProfileIntW(L"test",L"count",7,path)!=7 ||
        !WritePrivateProfileStringA("test",NULL,NULL,ansi)) ExitProcess(195);
}

void start(void)
{
    check_profile();
    ExitProcess(42);
}
