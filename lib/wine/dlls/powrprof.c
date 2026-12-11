/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest has Wine's fixed desktop role. There are no host power
 * transitions. Track the lifetime of subscriptions per guest process. */
#include <windows.h>
#include <powersetting.h>
#ifndef DEVICE_NOTIFY_CALLBACK
#define DEVICE_NOTIFY_CALLBACK 2
#endif
#define FIXME(...) ((void)0)
#include "wine-functions.inc"

struct registration {
    struct registration *next;
    HANDLE recipient;
    GUID setting;
    ULONG_PTR id;
    DWORD flags;
    BOOL suspend;
};
static struct registration *subscriptions;
static SRWLOCK lock=SRWLOCK_INIT;
static ULONG_PTR last_id;

static DWORD subscribe(const GUID *setting,DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    if (!result || !recipient || (flags!=DEVICE_NOTIFY_WINDOW_HANDLE &&
        flags!=DEVICE_NOTIFY_SERVICE_HANDLE && flags!=DEVICE_NOTIFY_CALLBACK)) return ERROR_INVALID_PARAMETER;
    struct registration *item=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*item));
    if (!item) return ERROR_NOT_ENOUGH_MEMORY;
    item->recipient=recipient;
    item->flags=flags;
    item->suspend=!setting;
    if (setting) item->setting=*setting;
    AcquireSRWLockExclusive(&lock);
    item->next=subscriptions;
    item->id=++last_id;
    subscriptions=item;
    *result=(HANDLE)item->id;
    ReleaseSRWLockExclusive(&lock);
    return ERROR_SUCCESS;
}

static DWORD unsubscribe(HPOWERNOTIFY handle,BOOL suspend)
{
    AcquireSRWLockExclusive(&lock);
    struct registration **slot=&subscriptions;
    while (*slot && ((*slot)->id!=(ULONG_PTR)handle || (*slot)->suspend!=suspend))
        slot=&(*slot)->next;
    struct registration *item=*slot;
    if (item) *slot=item->next;
    ReleaseSRWLockExclusive(&lock);
    if (!item) return ERROR_INVALID_HANDLE;
    HeapFree(GetProcessHeap(),0,item);
    return ERROR_SUCCESS;
}

DWORD WINAPI PowerSettingRegisterNotification(const GUID *setting,DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    return setting ? subscribe(setting,flags,recipient,result) : ERROR_INVALID_PARAMETER;
}
DWORD WINAPI PowerSettingUnregisterNotification(HPOWERNOTIFY handle)
{
    return unsubscribe(handle,FALSE);
}
DWORD WINAPI PowerRegisterSuspendResumeNotification(DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    return subscribe(NULL,flags,recipient,result);
}
DWORD WINAPI PowerUnregisterSuspendResumeNotification(HPOWERNOTIFY handle)
{
    return unsubscribe(handle,TRUE);
}
