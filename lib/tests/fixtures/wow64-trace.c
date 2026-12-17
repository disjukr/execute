#include <windows.h>
#include <evntprov.h>

void start(void)
{
    const GUID id={0xf5e3188,0xac92,0x49b6,{0xbf,0x89,0xf9,0xac,0xff,0x0a,0x27,0xe4}};
    EVENT_DESCRIPTOR event={.Id=7};
    struct { REGHANDLE handle; DWORD end; } provider={0,42};
    if (EventRegister(&id,NULL,NULL,&provider.handle) || !provider.handle || provider.end!=42)
        ExitProcess(1);
    if (EventEnabled(provider.handle,&event) ||
        EventProviderEnabled(provider.handle,5,1ULL<<40) ||
        EventWrite(provider.handle,&event,0,NULL) ||
        EventWriteTransfer(provider.handle,&event,&id,NULL,0,NULL)) ExitProcess(2);
    if (EventUnregister(provider.handle^(1ULL<<32))!=ERROR_INVALID_HANDLE ||
        EventUnregister(provider.handle) ||
        EventWrite(provider.handle,&event,0,NULL)!=ERROR_INVALID_HANDLE) ExitProcess(3);
    ExitProcess(42);
}
