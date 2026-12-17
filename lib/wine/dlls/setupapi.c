/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Keep device sets consistent with cfgmgr32's local device namespace.
 * Input events come through USER32, not host Plug and Play device handles. */
#define _SETUPAPI_
#include <windows.h>
#include <setupapi.h>

#define malloc(size) HeapAlloc(GetProcessHeap(),0,size)
#define free(p) do { if (p) HeapFree(GetProcessHeap(),0,p); } while (0)
#include "wine-functions.inc"

struct device_set {
    struct device_set *next;
    HDEVINFO id;
};
static CRITICAL_SECTION set_lock={NULL,-1,0,NULL,NULL,0};
static struct device_set *sets;
static ULONG_PTR next_id;

static BOOL has_set(HDEVINFO id,BOOL remove)
{
    struct device_set **link,*set;
    EnterCriticalSection(&set_lock);
    for (link=&sets;(set=*link);link=&set->next) {
        if (set->id!=id) continue;
        if (remove) *link=set->next;
        break;
    }
    LeaveCriticalSection(&set_lock);
    if (!set) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (remove) free(set);
    return TRUE;
}

HDEVINFO WINAPI SetupDiCreateDeviceInfoListExW(const GUID *class,HWND owner,PCWSTR machine,void *reserved)
{
    if (reserved || (machine && *machine)) {
        SetLastError(reserved ? ERROR_INVALID_PARAMETER : ERROR_INVALID_MACHINENAME);
        return INVALID_HANDLE_VALUE;
    }
    struct device_set *set=malloc(sizeof(*set));
    if (!set) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return INVALID_HANDLE_VALUE; }
    EnterCriticalSection(&set_lock);
    HDEVINFO id=set->id=(HDEVINFO)++next_id;
    set->next=sets;
    sets=set;
    LeaveCriticalSection(&set_lock);
    return id;
}

HDEVINFO WINAPI SetupDiCreateDeviceInfoList(const GUID *class,HWND owner)
{
    return SetupDiCreateDeviceInfoListExW(class,owner,NULL,NULL);
}

HDEVINFO WINAPI SetupDiGetClassDevsExW(const GUID *class,PCWSTR enumerator,HWND owner,DWORD flags,
                                      HDEVINFO id,PCWSTR machine,void *reserved)
{
    if (!(flags&DIGCF_ALLCLASSES) && !class) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    if (!id) return SetupDiCreateDeviceInfoListExW(class,owner,machine,reserved);
    if (reserved || (machine && *machine)) {
        SetLastError(reserved ? ERROR_INVALID_PARAMETER : ERROR_INVALID_MACHINENAME);
        return INVALID_HANDLE_VALUE;
    }
    return has_set(id,FALSE) ? id : INVALID_HANDLE_VALUE;
}

BOOL WINAPI SetupDiDestroyDeviceInfoList(HDEVINFO id)
{
    return has_set(id,TRUE);
}

BOOL WINAPI SetupDiEnumDeviceInfo(HDEVINFO id,DWORD index,SP_DEVINFO_DATA *device)
{
    if (!has_set(id,FALSE)) return FALSE;
    SetLastError(!device || device->cbSize!=sizeof(*device) ? ERROR_INVALID_USER_BUFFER : ERROR_NO_MORE_ITEMS);
    return FALSE;
}

BOOL WINAPI SetupDiEnumDeviceInterfaces(HDEVINFO id,SP_DEVINFO_DATA *device,const GUID *class,
                                        DWORD index,SP_DEVICE_INTERFACE_DATA *data)
{
    if (!data || data->cbSize!=sizeof(*data) || !class) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *data=(SP_DEVICE_INTERFACE_DATA){.cbSize=sizeof(*data)};
    if (!has_set(id,FALSE)) return FALSE;
    SetLastError(device ? ERROR_INVALID_PARAMETER : ERROR_NO_MORE_ITEMS);
    return FALSE;
}

BOOL WINAPI SetupDiGetDeviceInterfaceDetailW(HDEVINFO id,SP_DEVICE_INTERFACE_DATA *data,
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail,DWORD size,DWORD *needed,SP_DEVINFO_DATA *device)
{
    /* No interface token can be issued until a device is published. */
    if (has_set(id,FALSE)) SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL WINAPI SetupDiGetDeviceInterfaceDetailA(HDEVINFO id,SP_DEVICE_INTERFACE_DATA *data,
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *detail,DWORD size,DWORD *needed,SP_DEVINFO_DATA *device)
{
    return SetupDiGetDeviceInterfaceDetailW(id,data,NULL,0,needed,device);
}
