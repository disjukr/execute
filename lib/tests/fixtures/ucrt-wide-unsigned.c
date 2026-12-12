#include <windows.h>

__declspec(dllimport) unsigned __int64 __cdecl _wcstoui64(const WCHAR *,WCHAR **,int);

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

void start(void)
{
    const WCHAR hex[]=L" 0xffffffffffffffff!";
    const WCHAR negative[]=L"-2";
    const WCHAR invalid[]=L" xyz";
    WCHAR *end=NULL;
    CHECK(_wcstoui64(hex,&end,0)==~0ull && end==hex+19 && *end==L'!',10);
    CHECK(_wcstoui64(negative,&end,10)==~1ull && end==negative+2 && !*end,11);
    CHECK(!_wcstoui64(invalid,&end,10) && end==invalid,12);
    ExitProcess(42);
}
