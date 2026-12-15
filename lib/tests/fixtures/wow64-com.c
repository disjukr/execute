#include <windows.h>
#include <objbase.h>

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
