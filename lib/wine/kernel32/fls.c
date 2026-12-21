#define _KERNEL32_
#define DECLSPEC_HOTPATCH
#include <windows.h>

LONG WINAPI RtlFlsAlloc(PFLS_CALLBACK_FUNCTION,ULONG *);
LONG WINAPI RtlFlsFree(ULONG);
LONG WINAPI RtlFlsGetValue(ULONG,void **);
LONG WINAPI RtlFlsSetValue(ULONG,void *);
ULONG WINAPI RtlNtStatusToDosError(LONG);
void WINAPI RtlSetLastWin32Error(ULONG);

// This PE is itself kernel32. Do not import it to set the calling TEB's error.
#define SetLastError RtlSetLastWin32Error
#include "wine-kernel32-fls.inc"

/* The newer accessors leave LastErrorValue untouched even on a NULL
 * result. Use the same fiber and dynamic TLS slots as the older APIs. */
PVOID WINAPI FlsGetValue2(DWORD index)
{
    void *data=NULL;
    return RtlFlsGetValue(index,&data) ? NULL : data;
}

PVOID WINAPI TlsGetValue2(DWORD index)
{
    DWORD error=GetLastError();
    void *data=TlsGetValue(index);
    RtlSetLastWin32Error(error);
    return data;
}
