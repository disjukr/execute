/* Synchronous RTL callback adapter over the guest WNF state provider. */
#define __fastfail execute_wnf_query_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winternl.h"
#undef __fastfail

typedef NTSTATUS (WINAPI *state_callback)(ULONGLONG,ULONG,const GUID *,void *,const void *,ULONG);

NTSTATUS WINAPI NtQueryWnfStateData(const ULONGLONG *,const GUID *,const void *,ULONG *,void *,ULONG *);

NTSTATUS WINAPI RtlQueryWnfStateDataWithExplicitScope(ULONG *stamp,ULONGLONG name,const void *scope,
                                                     state_callback callback,void *context,const GUID *type)
{
    if (!stamp || !callback) return STATUS_INVALID_PARAMETER;
    BYTE data[4096];
    ULONG size=sizeof(data), current_stamp=0;
    NTSTATUS status=NtQueryWnfStateData(&name,type,scope,&current_stamp,data,&size);
    if (status<0) return status;
    *stamp=current_stamp;
    return callback(name,current_stamp,type,context,data,size);
}

NTSTATUS WINAPI RtlQueryWnfStateData(ULONG *stamp,ULONGLONG name,state_callback callback,void *context,const GUID *type)
{
    return RtlQueryWnfStateDataWithExplicitScope(stamp,name,NULL,callback,context,type);
}
