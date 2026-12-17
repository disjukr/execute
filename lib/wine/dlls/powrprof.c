/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest has Wine's fixed desktop role. There are no host power
 * transitions. Track the lifetime of subscriptions per guest process. */
#include <windows.h>
#include <powersetting.h>
#include "power-notifications.h"
#define FIXME(...) ((void)0)
#include "wine-functions.inc"

DWORD WINAPI PowerSettingRegisterNotification(const GUID *setting,DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    return setting ? power_subscribe(setting,flags,recipient,result) : ERROR_INVALID_PARAMETER;
}
DWORD WINAPI PowerSettingUnregisterNotification(HPOWERNOTIFY handle)
{
    return power_unsubscribe(handle,FALSE);
}
DWORD WINAPI PowerRegisterSuspendResumeNotification(DWORD flags,HANDLE recipient,PHPOWERNOTIFY result)
{
    return power_subscribe(NULL,flags,recipient,result);
}
DWORD WINAPI PowerUnregisterSuspendResumeNotification(HPOWERNOTIFY handle)
{
    return power_unsubscribe(handle,TRUE);
}
