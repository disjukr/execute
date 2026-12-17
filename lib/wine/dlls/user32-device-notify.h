/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine user32/input.c registrations routed to the guest Configuration Manager. */
#include <cfgmgr32.h>
#include <dbt.h>

static HMODULE guest_cfgmgr(void)
{
    static void *volatile loaded;
    HMODULE lib=InterlockedCompareExchangePointer(&loaded,NULL,NULL);
    if (!lib && (lib=LoadLibraryW(L"cfgmgr32.dll"))) {
        HMODULE other=InterlockedCompareExchangePointer(&loaded,lib,NULL);
        if (other) { FreeLibrary(lib); lib=other; }
    }
    return lib;
}

static DWORD CALLBACK device_interface_event(HCMNOTIFICATION id,void *context,CM_NOTIFY_ACTION action,
                                              CM_NOTIFY_EVENT_DATA *event,DWORD size)
{
    if (!event || event->FilterType!=CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE ||
        size<=offsetof(CM_NOTIFY_EVENT_DATA,u.DeviceInterface.SymbolicLink)) return ERROR_INVALID_PARAMETER;
    DWORD change;
    if (action==CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL) change=DBT_DEVICEARRIVAL;
    else if (action==CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) change=DBT_DEVICEREMOVECOMPLETE;
    else return ERROR_NOT_SUPPORTED;
    SIZE_T bytes=size- offsetof(CM_NOTIFY_EVENT_DATA,u.DeviceInterface.SymbolicLink);
    if (bytes>UINT_MAX-sizeof(DEV_BROADCAST_DEVICEINTERFACE_W)) return ERROR_INVALID_DATA;
    SIZE_T total=offsetof(DEV_BROADCAST_DEVICEINTERFACE_W,dbcc_name)+bytes;
    DEV_BROADCAST_DEVICEINTERFACE_W *msg=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,total+sizeof(WCHAR));
    if (!msg) return ERROR_NOT_ENOUGH_MEMORY;
    msg->dbcc_size=total;
    msg->dbcc_devicetype=DBT_DEVTYP_DEVICEINTERFACE;
    msg->dbcc_classguid=event->u.DeviceInterface.ClassGuid;
    __builtin_memcpy(msg->dbcc_name,event->u.DeviceInterface.SymbolicLink,bytes);
    SendMessageTimeoutW(context,WM_DEVICECHANGE,change,(LPARAM)msg,SMTO_ABORTIFHUNG,2000,NULL);
    HeapFree(GetProcessHeap(),0,msg);
    return ERROR_SUCCESS;
}

HDEVNOTIFY WINAPI RegisterDeviceNotificationW(HANDLE recipient,void *data,DWORD flags)
{
    const DEV_BROADCAST_DEVICEINTERFACE_W *filter=data;
    if (flags&DEVICE_NOTIFY_SERVICE_HANDLE) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    const BOOL all=!filter || (flags&DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
    if ((flags&~DEVICE_NOTIFY_ALL_INTERFACE_CLASSES) || !IsWindow(recipient) ||
        (filter && (filter->dbcc_size<(all ? offsetof(DEV_BROADCAST_DEVICEINTERFACE_W,dbcc_classguid) :
                      offsetof(DEV_BROADCAST_DEVICEINTERFACE_W,dbcc_name)) ||
                    filter->dbcc_devicetype!=DBT_DEVTYP_DEVICEINTERFACE))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    HMODULE lib=guest_cfgmgr();
    if (!lib) return NULL;
    __typeof__(&CM_Register_Notification) subscribe=(void *)GetProcAddress(lib,"CM_Register_Notification");
    if (!subscribe) return NULL;
    CM_NOTIFY_FILTER spec={.cbSize=sizeof(spec),.FilterType=CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE};
    if (all) spec.Flags=CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES;
    else spec.u.DeviceInterface.ClassGuid=filter->dbcc_classguid;
    HCMNOTIFICATION handle;
    CONFIGRET cr=subscribe(&spec,recipient,device_interface_event,&handle);
    if (cr==CR_SUCCESS) return (HDEVNOTIFY)handle;
    SetLastError(cr==CR_OUT_OF_MEMORY ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_PARAMETER);
    return NULL;
}

HDEVNOTIFY WINAPI RegisterDeviceNotificationA(HANDLE recipient,void *data,DWORD flags)
{
    return RegisterDeviceNotificationW(recipient,data,flags);
}

BOOL WINAPI UnregisterDeviceNotification(HDEVNOTIFY handle)
{
    HMODULE lib=guest_cfgmgr();
    if (!lib) return FALSE;
    __typeof__(&CM_Unregister_Notification) unsubscribe=(void *)GetProcAddress(lib,"CM_Unregister_Notification");
    if (!unsubscribe) return FALSE;
    if (unsubscribe((HCMNOTIFICATION)handle)==CR_SUCCESS) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
