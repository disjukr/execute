/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The browser publishes standard Gamepad snapshots in XINPUT_STATE order.
 * Use Wine's public state wrappers, including the guide button distinction. */
#define DECLSPEC_HOTPATCH
#include <windows.h>
#include <xinput.h>
#include "../../process/process-services.h"
#define TRACE(...) ((void)0)
#ifndef XINPUT_GAMEPAD_GUIDE
#define XINPUT_GAMEPAD_GUIDE 0x0400
#endif

unsigned GuiRequest(HWND,unsigned,unsigned,void *);
_Static_assert(sizeof(XINPUT_STATE)==16,"XInput transport");
static LONG enabled=TRUE;

static DWORD xinput_get_state(DWORD index,XINPUT_STATE *state)
{
    if (!state || index>=XUSER_MAX_COUNT) return ERROR_BAD_ARGUMENTS;
    XINPUT_STATE snapshot;
    if (!GuiRequest(NULL,GUI_GAMEPAD,index,&snapshot)) return ERROR_DEVICE_NOT_CONNECTED;
    if (!enabled) snapshot.Gamepad=(XINPUT_GAMEPAD){0};
    *state=snapshot;
    return ERROR_SUCCESS;
}

#include "wine-functions.inc"

void WINAPI XInputEnable(BOOL active)
{
    InterlockedExchange(&enabled,!!active);
}
DWORD WINAPI XInputGetCapabilities(DWORD index,DWORD flags,XINPUT_CAPABILITIES *caps)
{
    if (!caps || (flags&~XINPUT_FLAG_GAMEPAD)) return ERROR_BAD_ARGUMENTS;
    XINPUT_STATE state;
    DWORD status=xinput_get_state(index,&state);
    if (status) return status;
    *caps=(XINPUT_CAPABILITIES){.Type=XINPUT_DEVTYPE_GAMEPAD,.SubType=XINPUT_DEVSUBTYPE_GAMEPAD,
        .Gamepad={0xf3ff,255,255,32767,32767,32767,32767}};
    return ERROR_SUCCESS;
}
DWORD WINAPI XInputSetState(DWORD index,XINPUT_VIBRATION *vibration)
{
    if (!vibration) return ERROR_BAD_ARGUMENTS;
    XINPUT_STATE state;
    DWORD status=xinput_get_state(index,&state);
    if (status) return status;
    /* No actuator is advertised by the standard browser input mapping. */
    return vibration->wLeftMotorSpeed || vibration->wRightMotorSpeed ? ERROR_NOT_SUPPORTED : ERROR_SUCCESS;
}

/* Gamepad snapshots contain no headset or battery information. */
DWORD WINAPI XInputGetBatteryInformation(DWORD index,BYTE type,XINPUT_BATTERY_INFORMATION *battery)
{
    if (!battery) return ERROR_BAD_ARGUMENTS;
    XINPUT_STATE state;
    DWORD error=xinput_get_state(index,&state);
    return error ? error : ERROR_NOT_SUPPORTED;
}

#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#include "wine-xinput-keys.inc"
