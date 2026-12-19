#define _CFGMGR32_
#include <windows.h>
#include <winternl.h>
#include <cfgmgr32.h>

#define TRACE(...) ((void)0)
NTSYSAPI NTSTATUS WINAPI RtlGUIDFromString(const UNICODE_STRING *,GUID *);
static LSTATUS guid_from_string(const WCHAR *,GUID *);

struct device_notification
{
    struct device_notification *next;
    HCMNOTIFICATION handle;
    CM_NOTIFY_FILTER filter;
    PCM_NOTIFY_CALLBACK callback;
    void *context;
};

static SRWLOCK notification_lock = SRWLOCK_INIT;
static struct device_notification *notifications;
static ULONG_PTR next_handle;

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID reserved)
{
    if (reason == DLL_PROCESS_DETACH && !reserved) {
        while (notifications) {
            struct device_notification *entry=notifications;
            notifications=entry->next;
            HeapFree(GetProcessHeap(),0,entry);
        }
    }
    return TRUE;
}

/* The browser currently exposes a fixed guest device inventory. Registrations
 * can wait for interface changes without producing any startup notifications. */
static CONFIGRET create_notify_context(const CM_NOTIFY_FILTER *filter, HCMNOTIFICATION *handle,
                                      PCM_NOTIFY_CALLBACK callback, void *context)
{
    static const GUID guid_null;
    if (filter->FilterType != CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE)
        return filter->FilterType == CM_NOTIFY_FILTER_TYPE_DEVICEHANDLE ||
            filter->FilterType == CM_NOTIFY_FILTER_TYPE_DEVICEINSTANCE ? CR_CALL_NOT_IMPLEMENTED : CR_INVALID_DATA;
    if (filter->Reserved || (filter->Flags & ~CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES) ||
        ((filter->Flags & CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES) &&
         !IsEqualGUID(&filter->u.DeviceInterface.ClassGuid,&guid_null)))
        return CR_INVALID_DATA;

    struct device_notification *entry=HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
    if (!entry) return CR_OUT_OF_MEMORY;
    entry->filter=*filter;
    entry->callback=callback;
    entry->context=context;
    AcquireSRWLockExclusive(&notification_lock);
    if (next_handle==(ULONG_PTR)-1) {
        ReleaseSRWLockExclusive(&notification_lock);
        HeapFree(GetProcessHeap(),0,entry);
        return CR_OUT_OF_MEMORY;
    }
    entry->handle=(HCMNOTIFICATION)++next_handle;
    entry->next=notifications;
    notifications=entry;
    *handle=entry->handle;
    ReleaseSRWLockExclusive(&notification_lock);
    return CR_SUCCESS;
}

CONFIGRET WINAPI CM_Unregister_Notification(HCMNOTIFICATION handle)
{
    if (!handle) return CR_FAILURE;
    AcquireSRWLockExclusive(&notification_lock);
    struct device_notification **link=&notifications;
    while (*link && (*link)->handle != handle) link=&(*link)->next;
    struct device_notification *entry=*link;
    if (entry) *link=entry->next;
    ReleaseSRWLockExclusive(&notification_lock);
    if (!entry) return CR_FAILURE;
    HeapFree(GetProcessHeap(),0,entry);
    return CR_SUCCESS;
}

/* Neither the host's PCI devices nor its display drivers are installed
 * in the guest. Keep this enumeration consistent with SetupAPI and the
 * interface list below. Even an empty MULTI_SZ has a final NUL. */
static CONFIGRET validate_id_list(const WCHAR *filter, ULONG flags)
{
    GUID guid;
    switch (flags & ~(CM_GETIDLIST_DONOTGENERATE | CM_GETIDLIST_FILTER_PRESENT)) {
    case 0: return CR_SUCCESS;
    case CM_GETIDLIST_FILTER_ENUMERATOR:
    case CM_GETIDLIST_FILTER_SERVICE:
        return filter ? CR_SUCCESS : CR_INVALID_POINTER;
    case CM_GETIDLIST_FILTER_CLASS:
        if (!filter) return CR_INVALID_POINTER;
        return guid_from_string(filter,&guid) ? CR_INVALID_DATA : CR_SUCCESS;
    case CM_GETIDLIST_FILTER_EJECTRELATIONS:
    case CM_GETIDLIST_FILTER_REMOVALRELATIONS:
    case CM_GETIDLIST_FILTER_POWERRELATIONS:
    case CM_GETIDLIST_FILTER_BUSRELATIONS:
    case CM_GETIDLIST_FILTER_TRANSPORTRELATIONS:
        return filter ? CR_NO_SUCH_DEVNODE : CR_INVALID_POINTER;
    default: return CR_INVALID_FLAG;
    }
}

CONFIGRET WINAPI CM_Get_Device_ID_List_Size_ExW(ULONG *len, const WCHAR *filter, ULONG flags, HMACHINE machine)
{
    if (machine) return CR_MACHINE_UNAVAILABLE;
    if (!len) return CR_INVALID_POINTER;
    if (flags & ~CM_GETIDLIST_FILTER_BITS) return CR_INVALID_FLAG;
    CONFIGRET status=validate_id_list(filter,flags);
    *len=status ? 0 : 1;
    return status;
}

CONFIGRET WINAPI CM_Get_Device_ID_List_ExW(const WCHAR *filter,WCHAR *buffer,ULONG len,ULONG flags,HMACHINE machine)
{
    if (machine) return CR_MACHINE_UNAVAILABLE;
    if (!buffer || !len) return CR_INVALID_POINTER;
    if (flags & ~CM_GETIDLIST_FILTER_BITS) return CR_INVALID_FLAG;
    buffer[0]=0;
    return validate_id_list(filter,flags);
}

/* The guest display backend does not publish PnP interface links. */
CONFIGRET WINAPI CM_Get_Device_Interface_List_SizeW(ULONG *len, GUID *class,
                                                   DEVINSTID_W instance_id, ULONG flags)
{
    if (!class) return CR_FAILURE;
    if (!len) return CR_INVALID_POINTER;
    if (flags & ~CM_GET_DEVICE_INTERFACE_LIST_BITS) return CR_INVALID_FLAG;
    *len=1;
    return CR_SUCCESS;
}

CONFIGRET WINAPI CM_Get_Device_Interface_ListW(GUID *class, DEVINSTID_W instance_id,
                                              WCHAR *buffer, ULONG len, ULONG flags)
{
    if (!class) return CR_FAILURE;
    if (!buffer) return CR_INVALID_POINTER;
    if (!len) return CR_BUFFER_SMALL;
    if (flags & ~CM_GET_DEVICE_INTERFACE_LIST_BITS) return CR_INVALID_FLAG;
    buffer[0]=0;
    return CR_SUCCESS;
}

#include "wine-functions.inc"

/* Only the local virtual device namespace exists in this guest. */
CONFIGRET WINAPI CM_Get_Device_Interface_List_Size_ExW(ULONG *len,GUID *class,DEVINSTID_W instance,
                                                      ULONG flags,HMACHINE machine)
{
    if (machine) return CR_MACHINE_UNAVAILABLE;
    return CM_Get_Device_Interface_List_SizeW(len,class,instance,flags);
}

CONFIGRET WINAPI CM_Get_Device_Interface_List_ExW(GUID *class,DEVINSTID_W instance,WCHAR *buffer,
                                                 ULONG len,ULONG flags,HMACHINE machine)
{
    if (machine) return CR_MACHINE_UNAVAILABLE;
    return CM_Get_Device_Interface_ListW(class,instance,buffer,len,flags);
}
