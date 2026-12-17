#include <xinput.h>

// The browser fixture supplies one standard gamepad, followed by empty slots.
static void check_xinput(void)
{
    HMODULE dll=LoadLibraryW(L"XInput9_1_0.dll");
    __typeof__(&XInputGetState) get=(void *)required(dll,"XInputGetState");
    __typeof__(&XInputGetCapabilities) caps=(void *)required(dll,"XInputGetCapabilities");
    __typeof__(&XInputSetState) set=(void *)required(dll,"XInputSetState");
    XINPUT_STATE state={.dwPacketNumber=42};
    XINPUT_CAPABILITIES capabilities;
    XINPUT_VIBRATION stop={0};
    if (get(4,&state)!=ERROR_BAD_ARGUMENTS || get(0,NULL)!=ERROR_BAD_ARGUMENTS ||
        get(1,&state)!=ERROR_DEVICE_NOT_CONNECTED || state.dwPacketNumber!=42 ||
        set(1,&stop)!=ERROR_DEVICE_NOT_CONNECTED) ExitProcess(967);
    if (get(0,&state) || !state.dwPacketNumber) ExitProcess(968);
    DWORD packet=state.dwPacketNumber;
    if (state.Gamepad.wButtons!=(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_DOWN) ||
        state.Gamepad.bLeftTrigger!=128 || state.Gamepad.bRightTrigger!=255 ||
        state.Gamepad.sThumbLX!=-32768 || state.Gamepad.sThumbLY!=-32768 ||
        state.Gamepad.sThumbRX!=32767 || state.Gamepad.sThumbRY!=32767) ExitProcess(969);
    if (get(0,&state) || packet!=state.dwPacketNumber || caps(0,XINPUT_FLAG_GAMEPAD,&capabilities) ||
        capabilities.Type!=XINPUT_DEVTYPE_GAMEPAD || capabilities.SubType!=XINPUT_DEVSUBTYPE_GAMEPAD ||
        set(0,&stop) || !FreeLibrary(dll)) ExitProcess(970);

    HMODULE legacy=LoadLibraryW(L"XInput1_3.dll");
    get=(void *)required(legacy,"XInputGetState");
    __typeof__(&XInputGetKeystroke) keystroke=(void *)required(legacy,"XInputGetKeystroke");
    XINPUT_KEYSTROKE key;
    if (get(0,&state) || state.dwPacketNumber!=packet ||
        keystroke(1,0,&key)!=ERROR_DEVICE_NOT_CONNECTED ||
        keystroke(0,0,&key) || key.VirtualKey!=VK_PAD_DPAD_DOWN ||
        key.Flags!=XINPUT_KEYSTROKE_KEYDOWN || key.UserIndex ||
        keystroke(XUSER_INDEX_ANY,0,&key) || key.VirtualKey!=VK_PAD_A ||
        GetProcAddress(legacy,(LPCSTR)100)==NULL || !FreeLibrary(legacy)) ExitProcess(971);
}
