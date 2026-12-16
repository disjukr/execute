/* Per-process ETW registration in a guest with no active trace sessions. */
#define __fastfail trace_header_fastfail
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "winerror.h"
#include "evntprov.h"
#include "wmistr.h"
#include "evntrace.h"
#include "../../process/process-services.h"

unsigned NtdllGuestRequest(HWND, unsigned, unsigned, void *);

ULONG WINAPI EtwEventActivityIdControl(ULONG code, GUID *guid)
{
    enum { get_id = 1, set_id, create_id, get_set_id, create_set_id };
    GUID *activity = &NtCurrentTeb()->ActivityId;
    GUID next;

    if (!guid) return ERROR_INVALID_PARAMETER;
    switch (code)
    {
    case get_id:
        *guid = *activity;
        break;
    case set_id:
        *activity = *guid;
        break;
    case get_set_id:
        next = *guid;
        *guid = *activity;
        *activity = next;
        break;
    case create_id:
    case create_set_id:
        if (!NtdllGuestRequest(NULL, GUI_GUEST_RANDOM, sizeof(next), &next))
            return ERROR_GEN_FAILURE;
        /* RFC 4122 version 4 and variant bits, as in Wine's UuidCreate. */
        next.Data3 = (next.Data3 & 0x0fff) | 0x4000;
        next.Data4[0] = (next.Data4[0] & 0x3f) | 0x80;
        if (code == create_set_id)
        {
            *guid = *activity;
            *activity = next;
        }
        else *guid = next;
        break;
    default:
        return ERROR_INVALID_PARAMETER;
    }
    return ERROR_SUCCESS;
}

/* The callback carries enable flags and level in its classic logger handle.
 * This is metadata extraction, independent of whether a sink is available. */
ULONG WINAPI EtwGetTraceEnableFlags(TRACEHANDLE handle)
{
    if (!handle) NtCurrentTeb()->LastErrorValue = ERROR_INVALID_HANDLE;
    if ((handle & 0xff000000) && handle != INVALID_PROCESSTRACE_HANDLE) return 0;
    return handle >> 32;
}

UCHAR WINAPI EtwGetTraceEnableLevel(TRACEHANDLE handle)
{
    if (!handle) NtCurrentTeb()->LastErrorValue = ERROR_INVALID_HANDLE;
    if ((handle & 0xff000000) && handle != INVALID_PROCESSTRACE_HANDLE) return 0;
    return handle >> 16;
}

TRACEHANDLE WINAPI EtwGetTraceLoggerHandle(void *buffer)
{
    if (!buffer)
    {
        NtCurrentTeb()->LastErrorValue = ERROR_INVALID_PARAMETER;
        return INVALID_PROCESSTRACE_HANDLE;
    }
    return ((WNODE_HEADER *)buffer)->HistoricalContext;
}

ULONG WINAPI EtwLogTraceEvent(TRACEHANDLE handle, PEVENT_TRACE_HEADER event)
{
    return event ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER;
}

ULONG WINAPIV EtwTraceMessage(TRACEHANDLE handle, ULONG flags, LPGUID guid, ULONG number, ...)
{
    return ERROR_INVALID_HANDLE;
}

struct trace_provider
{
    struct trace_provider *next;
    REGHANDLE handle;
    GUID guid;
    PENABLECALLBACK callback;
    WMIDPREQUEST request;
    void *context;
    void *traits;
    BOOLEAN descriptor_type;
    GUID classes[];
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

static ULONG register_provider(LPCGUID guid, PENABLECALLBACK callback, WMIDPREQUEST request,
                               void *context, ULONG count, TRACE_GUID_REGISTRATION *classes,
                               PREGHANDLE handle)
{
    struct trace_provider *provider;
    if (!guid || !handle || (count && !classes)) return ERROR_INVALID_PARAMETER;
    for (ULONG i = 0; i < count; i++)
        if (!classes[i].Guid) return ERROR_INVALID_PARAMETER;
    provider = RtlAllocateHeap(RtlGetCurrentPeb()->ProcessHeap, HEAP_ZERO_MEMORY,
                               sizeof(*provider) + count * sizeof(GUID));
    if (!provider) return ERROR_NOT_ENOUGH_MEMORY;
    provider->guid = *guid;
    provider->callback = callback;
    provider->request = request;
    provider->context = context;
    for (ULONG i = 0; i < count; i++)
    {
        provider->classes[i] = *classes[i].Guid;
        classes[i].RegHandle = &provider->classes[i];
    }
    RtlAcquireSRWLockExclusive(&provider_lock);
    provider->handle = ++last_handle;
    provider->next = providers;
    providers = provider;
    *handle = provider->handle;
    RtlReleaseSRWLockExclusive(&provider_lock);
    return ERROR_SUCCESS;
}

ULONG WINAPI EtwEventRegister(LPCGUID guid, PENABLECALLBACK callback, void *context, PREGHANDLE handle)
{
    return register_provider(guid, callback, NULL, context, 0, NULL, handle);
}

ULONG WINAPI EtwRegisterTraceGuidsW(WMIDPREQUEST request, void *context, LPCGUID control,
                                    ULONG count, TRACE_GUID_REGISTRATION *classes,
                                    LPCWSTR image, LPCWSTR resource, PTRACEHANDLE handle)
{
    if (!request) return ERROR_INVALID_PARAMETER;
    return register_provider(control, NULL, request, context, count, classes, handle);
}

ULONG WINAPI EtwRegisterTraceGuidsA(WMIDPREQUEST request, void *context, LPCGUID control,
                                    ULONG count, TRACE_GUID_REGISTRATION *classes,
                                    LPCSTR image, LPCSTR resource, PTRACEHANDLE handle)
{
    /* Classic registration uses the control and class GUIDs. Neither
     * entry point consumes the reserved MOF strings in this process. */
    return EtwRegisterTraceGuidsW(request, context, control, count, classes, NULL, NULL, handle);
}

static ULONG unregister_provider(REGHANDLE handle, BOOLEAN classic)
{
    struct trace_provider **slot, *provider;
    RtlAcquireSRWLockExclusive(&provider_lock);
    slot = find_provider(handle);
    provider = *slot && ((*slot)->request != NULL) == classic ? *slot : NULL;
    if (provider) *slot = provider->next;
    RtlReleaseSRWLockExclusive(&provider_lock);
    if (!provider) return ERROR_INVALID_HANDLE;
    if (provider->traits) RtlFreeHeap(RtlGetCurrentPeb()->ProcessHeap, 0, provider->traits);
    RtlFreeHeap(RtlGetCurrentPeb()->ProcessHeap, 0, provider);
    return ERROR_SUCCESS;
}

ULONG WINAPI EtwEventUnregister(REGHANDLE handle)
{
    return unregister_provider(handle, FALSE);
}

ULONG WINAPI EtwUnregisterTraceGuids(TRACEHANDLE handle)
{
    return handle ? unregister_provider(handle, TRUE) : ERROR_INVALID_PARAMETER;
}

/* Wine dlls/ntdll/misc.c, without debug logging. Registration alone does
 * not enable a provider. Execute has no guest ETW consumer sessions. */
BOOLEAN WINAPI EtwEventEnabled( REGHANDLE handle, const EVENT_DESCRIPTOR *descriptor )
{
    return FALSE;
}

BOOLEAN WINAPI EtwEventProviderEnabled( REGHANDLE handle, UCHAR level, ULONGLONG keyword )
{
    return FALSE;
}

ULONG WINAPI EtwEventWriteTransfer(REGHANDLE handle, PCEVENT_DESCRIPTOR descriptor, LPCGUID activity,
                                   LPCGUID related, ULONG count, PEVENT_DATA_DESCRIPTOR data)
{
    BOOL registered;
    RtlAcquireSRWLockShared(&provider_lock);
    struct trace_provider *provider = *find_provider(handle);
    registered = provider && !provider->request;
    RtlReleaseSRWLockShared(&provider_lock);
    /* A disabled provider has no consumer and never reads the event payload. */
    return registered ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}

ULONG WINAPI EtwEventWriteFull(REGHANDLE handle, PCEVENT_DESCRIPTOR descriptor, USHORT property,
                               LPCGUID activity, LPCGUID related, ULONG count, PEVENT_DATA_DESCRIPTOR data)
{
    /* Property flags affect routing to listeners. As for WriteTransfer there
     * are no enabled sessions, but the provider must still be registered. */
    if (!descriptor) return ERROR_INVALID_PARAMETER;
    return EtwEventWriteTransfer(handle,descriptor,activity,related,count,data);
}

ULONG WINAPI EtwEventWrite(REGHANDLE handle, PCEVENT_DESCRIPTOR descriptor, ULONG count,
                           PEVENT_DATA_DESCRIPTOR data)
{
    if (!descriptor) return ERROR_INVALID_PARAMETER;
    return EtwEventWriteTransfer(handle,descriptor,NULL,NULL,count,data);
}

/* This call searches for an enabled trace session by provider GUID,
 * independently of the process registration table. No guest trace session
 * stores such a GUID. Match the native unregistered-provider result. */
ULONG WINAPI EtwEventWriteNoRegistration(LPCGUID provider,PCEVENT_DESCRIPTOR descriptor,ULONG count,
                                         PEVENT_DATA_DESCRIPTOR data)
{
    return provider && descriptor ? ERROR_WMI_GUID_NOT_FOUND : ERROR_INVALID_PARAMETER;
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
    if (!provider || provider->request) result = ERROR_INVALID_HANDLE;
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
