/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest has Wine's fixed desktop role. There are no host power
 * transitions. Track the lifetime of subscriptions per guest process. */
#include <windows.h>
#include <powersetting.h>
#include "../../process/process-services.h"
#include "power-notifications.h"
#define FIXME(...) ((void)0)
#include "wine-functions.inc"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

/* Wine ntdll/unix/system.c NtPowerInformation for the fixed guest
 * desktop. The embedding supplies neither battery nor host CPU telemetry.
 * Use Wine's 1 GHz fallback for each guest-visible processor. */
LONG WINAPI CallNtPowerInformation(POWER_INFORMATION_LEVEL level,void *input,ULONG in_size,
                                   void *output,ULONG out_size)
{
    const LONG too_small=0xc0000023,invalid=0xc000000d;
    if (input || in_size || !output) return invalid;
    switch (level) {
    case SystemPowerCapabilities: {
        SYSTEM_POWER_CAPABILITIES *caps=output;
        if (out_size<sizeof(*caps)) return too_small;
        *caps=(SYSTEM_POWER_CAPABILITIES){.ProcessorMinThrottle=100,.ProcessorMaxThrottle=100};
        return 0;
    }
    case SystemBatteryState:
        if (out_size<sizeof(SYSTEM_BATTERY_STATE)) return too_small;
        *(SYSTEM_BATTERY_STATE *)output=(SYSTEM_BATTERY_STATE){.AcOnLine=TRUE,.EstimatedTime=MAXDWORD};
        return 0;
    case SystemExecutionState:
        if (out_size<sizeof(ULONG)) return too_small;
        return GuiRequest(NULL,GUI_EXECUTION_STATE,0,output);
    case ProcessorInformation: {
        struct cpu_power { DWORD number,max_mhz,current_mhz,limit,max_idle,idle; } *cpu=output;
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        if (out_size/sizeof(*cpu)<info.dwNumberOfProcessors) return too_small;
        for (DWORD i=0;i<info.dwNumberOfProcessors;i++) cpu[i]=(struct cpu_power){i,1000,1000,1000};
        return 0;
    }
    default:
        return 0xc0000002; /* STATUS_NOT_IMPLEMENTED */
    }
}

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
