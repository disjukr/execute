#include <windows.h>
#include <shellapi.h>
#include <mmsystem.h>

void start(void)
{
    struct { STARTUPINFOW info; DWORD end; } data;
    data.end=42;
    GetStartupInfoW(&data.info);
    if (data.info.cb!=68 || data.end!=42) ExitProcess(1);
    int argc=0;
    WCHAR **args=CommandLineToArgvW(L"\"a b\" \"\" c\\\"d",&argc);
    if (!args || argc!=3 || args[3] || args[0][1]!=' ' || *args[1] ||
        args[2][1]!='"' || args[2][2]!='d' || LocalFree(args)) ExitProcess(2);
    args=CommandLineToArgvW(L"",&argc);
    if (!args || argc!=1 || args[1] || !*args[0] || LocalFree(args)) ExitProcess(3);
    TIMECAPS caps;
    if (timeGetDevCaps(&caps,sizeof(caps)-1)!=TIMERR_NOCANDO ||
        timeGetDevCaps(&caps,sizeof(caps)) || caps.wPeriodMin!=1 || caps.wPeriodMax!=65535 ||
        timeBeginPeriod(0)!=TIMERR_NOCANDO || timeEndPeriod(65536)!=TIMERR_NOCANDO ||
        timeBeginPeriod(1) || timeEndPeriod(1)) ExitProcess(4);
    BYTE *p=LocalAlloc(LPTR,16);
    if (!p || p[7]) ExitProcess(5);
    p[7]=42;
    p=LocalReAlloc(p,128,LMEM_MOVEABLE);
    if (!p || LocalSize(p)<128 || p[7]!=42 || LocalFree(p)) ExitProcess(6);
    ExitProcess(42);
}
