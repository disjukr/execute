/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest has Wine's fixed desktop role. There are no host power
 * transitions. Track the lifetime of subscriptions per guest process. */
#ifndef DEVICE_NOTIFY_CALLBACK
#define DEVICE_NOTIFY_CALLBACK 2
#endif

struct power_registration {
    struct power_registration *next;
    HANDLE recipient;
    GUID setting;
    ULONG_PTR id;
    DWORD flags;
    BOOL suspend;
};
static struct power_registration *power_subscriptions;
static SRWLOCK power_lock=SRWLOCK_INIT;
static ULONG_PTR power_last_id;

static DWORD power_subscribe(const GUID *setting,DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    if (!result || !recipient || (flags!=DEVICE_NOTIFY_WINDOW_HANDLE &&
        flags!=DEVICE_NOTIFY_SERVICE_HANDLE && flags!=DEVICE_NOTIFY_CALLBACK)) return ERROR_INVALID_PARAMETER;
    struct power_registration *item=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*item));
    if (!item) return ERROR_NOT_ENOUGH_MEMORY;
    item->recipient=recipient;
    item->flags=flags;
    item->suspend=!setting;
    if (setting) item->setting=*setting;
    AcquireSRWLockExclusive(&power_lock);
    item->next=power_subscriptions;
    item->id=++power_last_id;
    power_subscriptions=item;
    *result=(HANDLE)item->id;
    ReleaseSRWLockExclusive(&power_lock);
    return ERROR_SUCCESS;
}

static DWORD power_unsubscribe(HPOWERNOTIFY handle,BOOL suspend)
{
    AcquireSRWLockExclusive(&power_lock);
    struct power_registration **slot=&power_subscriptions;
    while (*slot && ((*slot)->id!=(ULONG_PTR)handle || (*slot)->suspend!=suspend))
        slot=&(*slot)->next;
    struct power_registration *item=*slot;
    if (item) *slot=item->next;
    ReleaseSRWLockExclusive(&power_lock);
    if (!item) return ERROR_INVALID_HANDLE;
    HeapFree(GetProcessHeap(),0,item);
    return ERROR_SUCCESS;
}
