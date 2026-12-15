#include <windows.h>
#include <objbase.h>
#include <rpc.h>

void start(void)
{
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    if (CoInitialize(NULL)!=S_OK || CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)!=S_FALSE ||
        CoInitializeEx(NULL,COINIT_MULTITHREADED)!=RPC_E_CHANGED_MODE) ExitProcess(1);
    CoUninitialize();
    if (CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MAINSTA) ExitProcess(2);
    GUID guid;
    if (CoCreateGuid(&guid)!=S_OK || (guid.Data3>>12)!=4) ExitProcess(3);
    struct { RPC_CSTR a; RPC_WSTR w; DWORD end; } strings={NULL,NULL,42};
    GUID parsed;
    if (UuidCreate(&guid) || (guid.Data3>>12)!=4 || (guid.Data4[0]&0xc0)!=0x80 ||
        UuidToStringA(&guid,&strings.a) || !strings.a || strings.w ||
        UuidFromStringA(strings.a,&parsed) || parsed.Data1!=guid.Data1 ||
        UuidToStringW(&guid,&strings.w) || !strings.w || strings.end!=42 ||
        UuidFromStringW(strings.w,&parsed) || parsed.Data3!=guid.Data3) ExitProcess(7);
    for (unsigned i=0;i<=36;i++) if (strings.a[i]!=strings.w[i]) ExitProcess(8);
    if (RpcStringFreeA(&strings.a) || RpcStringFreeW(&strings.w) || strings.end!=42)
        ExitProcess(9);
    BYTE *p=CoTaskMemAlloc(8);
    if (!p) ExitProcess(4);
    p[7]=42;
    p=CoTaskMemRealloc(p,256);
    if (!p || p[7]!=42) ExitProcess(5);
    CoTaskMemFree(p);
    CoUninitialize();
    if (CoInitializeEx(NULL,COINIT_MULTITHREADED)!=S_OK ||
        CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MTA) ExitProcess(6);
    CoUninitialize();
    ExitProcess(42);
}
