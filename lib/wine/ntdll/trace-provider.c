/* Per-process ETW registration in a guest with no active trace sessions. */
#define __fastfail trace_header_fastfail
#include "windef.h"
#include "winternl.h"
#include "winerror.h"
#include "evntprov.h"

struct trace_provider
{
    struct trace_provider *next;
    REGHANDLE handle;
    GUID guid;
    PENABLECALLBACK callback;
    void *context;
    void *traits;
    BOOLEAN descriptor_type;
};
static RTL_SRWLOCK provider_lock;
static struct trace_provider *providers;
static REGHANDLE last_handle;

/* Caller holds provider_lock for the duration of the lookup and access. */
static struct trace_provider **find_provider(REGHANDLE handle)
{
    struct trace_provider **slot = &providers;
    while (*slot && (*slot)->handle != handle) slot = &(*slot)->next;
    return slot;
}

ULONG WINAPI EtwEventRegister(LPCGUID guid, PENABLECALLBACK callback, void *context, PREGHANDLE handle)
{
    struct trace_provider *provider;
    if (!guid || !handle) return ERROR_INVALID_PARAMETER;
    provider = RtlAllocateHeap(RtlGetCurrentPeb()->ProcessHeap, HEAP_ZERO_MEMORY, sizeof(*provider));
    if (!provider) return ERROR_NOT_ENOUGH_MEMORY;
    provider->guid = *guid;
    provider->callback = callback;
    provider->context = context;
    RtlAcquireSRWLockExclusive(&provider_lock);
    provider->handle = ++last_handle;
    provider->next = providers;
    providers = provider;
    *handle = provider->handle;
    RtlReleaseSRWLockExclusive(&provider_lock);
    return ERROR_SUCCESS;
}

ULONG WINAPI EtwEventUnregister(REGHANDLE handle)
{
    struct trace_provider **slot, *provider;
    RtlAcquireSRWLockExclusive(&provider_lock);
    slot = find_provider(handle);
    provider = *slot;
    if (provider) *slot = provider->next;
    RtlReleaseSRWLockExclusive(&provider_lock);
    if (!provider) return ERROR_INVALID_HANDLE;
    if (provider->traits) RtlFreeHeap(RtlGetCurrentPeb()->ProcessHeap, 0, provider->traits);
    RtlFreeHeap(RtlGetCurrentPeb()->ProcessHeap, 0, provider);
    return ERROR_SUCCESS;
}

ULONG WINAPI EtwEventWriteTransfer(REGHANDLE handle, PCEVENT_DESCRIPTOR descriptor, LPCGUID activity,
                                   LPCGUID related, ULONG count, PEVENT_DATA_DESCRIPTOR data)
{
    BOOL registered;
    RtlAcquireSRWLockShared(&provider_lock);
    registered = *find_provider(handle) != NULL;
    RtlReleaseSRWLockShared(&provider_lock);
    /* A disabled provider has no consumer and never reads the event payload. */
    return registered ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}

ULONG WINAPI EtwEventSetInformation(REGHANDLE handle, EVENT_INFO_CLASS info_class, void *info, ULONG size)
{
    /* Windows uses class 2 for provider traits and 3 for descriptor type. */
    struct trace_provider *provider;
    ULONG result = ERROR_SUCCESS;
    if ((unsigned)info_class == 1 || (unsigned)info_class > 4) return ERROR_NOT_SUPPORTED;
    if ((info_class == 0 || (unsigned)info_class == 4) && size) return ERROR_INVALID_PARAMETER;
    if (((unsigned)info_class == 3 && size != 1) || ((unsigned)info_class == 2 && size < 3))
        return ERROR_INVALID_PARAMETER;
    if (size && !info) return ERROR_INVALID_PARAMETER;
    RtlAcquireSRWLockExclusive(&provider_lock);
    provider = *find_provider(handle);
    if (!provider) result = ERROR_INVALID_HANDLE;
    else if ((unsigned)info_class == 3) provider->descriptor_type = *(BOOLEAN *)info;
    else if ((unsigned)info_class == 2)
    {
        const BYTE *bytes = info;
        ULONG end = 2;
        while (end < size && bytes[end]) ++end;
        if (size != (ULONG)(bytes[0] | bytes[1] << 8) || end == size) result = ERROR_FILE_CORRUPT;
        else if (provider->traits) result = ERROR_GEN_FAILURE;
        else
        {
            provider->traits = RtlAllocateHeap(RtlGetCurrentPeb()->ProcessHeap, 0, size);
            if (!provider->traits) result = ERROR_NOT_ENOUGH_MEMORY;
            else for (ULONG i = 0; i < size; i++) ((volatile BYTE *)provider->traits)[i] = bytes[i];
        }
    }
    RtlReleaseSRWLockExclusive(&provider_lock);
    return result;
}
