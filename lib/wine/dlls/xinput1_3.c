/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <xinput.h>

DWORD WINAPI XInputGetDSoundAudioDeviceGuids(DWORD index,GUID *render,GUID *capture)
{
    if (!render || !capture) return ERROR_BAD_ARGUMENTS;
    XINPUT_STATE state;
    DWORD error=XInputGetState(index,&state);
    return error ? error : ERROR_NOT_SUPPORTED;
}
