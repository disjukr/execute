/* The PE32 and AMD64 front ends share the same guest adapter snapshots and
 * Wine's list packing. No host interfaces are enumerated by the DLL.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include "../wow64/iphlpapi.c"

DWORD WINAPI GetIfTable2(MIB_IF_TABLE2 **out)
{
    if (!out) return ERROR_INVALID_PARAMETER;
    *out=NULL;
    struct adapter_list adapters;
    DWORD status=read_adapters(&adapters,NET_ADAPTER_ADDRESSES);
    if (status==ERROR_NO_DATA) { status=0; adapters.count=0; }
    if (!status) {
        SIZE_T size=offsetof(MIB_IF_TABLE2,Table)+adapters.count*sizeof(MIB_IF_ROW2);
        MIB_IF_TABLE2 *table=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size);
        if (!table) status=ERROR_NOT_ENOUGH_MEMORY;
        else {
            table->NumEntries=adapters.count;
            for (DWORD i=0;i<adapters.count;i++) {
                const struct adapter *entry=adapters.entries[i];
                MIB_IF_ROW2 *row=&table->Table[i];
                row->InterfaceIndex=entry->index;
                row->Type=entry->type;
                row->InterfaceLuid.Info.IfType=entry->type;
                row->InterfaceLuid.Info.NetLuidIndex=entry->index;
                row->OperStatus=IfOperStatusUnknown;
                row->PhysicalAddressLength=entry->physical_size;
                memcpy(row->PhysicalAddress,entry->physical,entry->physical_size);
                memcpy(row->Alias,entry->name,sizeof(row->Alias)-sizeof(WCHAR));
                memcpy(row->Description,entry->description,sizeof(entry->description));
            }
            *out=table;
        }
    }
    HeapFree(GetProcessHeap(),0,adapters.data);
    return status;
}

void WINAPI FreeMibTable(void *table)
{
    if (table) HeapFree(GetProcessHeap(),0,table);
}

char *WINAPI if_indextoname(NET_IFINDEX index,char *name)
{
    if (!name) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    struct adapter_list adapters;
    DWORD status=read_adapters(&adapters,NET_ADAPTER_ADDRESSES);
    if (!status) {
        status=ERROR_NOT_FOUND;
        for (DWORD i=0;i<adapters.count;i++) {
            const struct adapter *entry=adapters.entries[i];
            if (index!=entry->index) continue;
            copy_text(name,IF_MAX_STRING_SIZE+1,entry->name,_countof(entry->name));
            status=0;
            break;
        }
    }
    HeapFree(GetProcessHeap(),0,adapters.data);
    if (status) { SetLastError(status); return NULL; }
    return name;
}

/* The adapter API supplies snapshots only. Do not register an asynchronous
 * operation for a change signal that the provider cannot deliver. */
DWORD WINAPI NotifyAddrChange(HANDLE *handle,OVERLAPPED *overlapped)
{
    if (handle) *handle=NULL;
    SetLastError(ERROR_NOT_SUPPORTED);
    return ERROR_NOT_SUPPORTED;
}

BOOL WINAPI CancelIPChangeNotify(OVERLAPPED *overlapped)
{
    SetLastError(overlapped ? ERROR_NOT_FOUND : ERROR_INVALID_PARAMETER);
    return FALSE;
}
