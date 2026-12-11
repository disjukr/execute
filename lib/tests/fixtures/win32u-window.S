/* Match Wine 11.23's guarded AMD64 syscall stub, not a host syscall shim. */
#include "win32u-services.h"
.text
.globl NtUserCallHwnd
NtUserCallHwnd:
    .byte 0x4c,0x8b,0xd1
    movl $WINE_NTUSER_CALL_HWND_SERVICE, %eax
    .byte 0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03
    syscall
    ret
    .byte 0xeb,0x01,0xc3,0xff,0x14,0x25,0x00,0x10,0xfe,0x7f,0xc3

.macro wine_stub name, service
.globl \name
\name:
    .byte 0x4c,0x8b,0xd1
    movl $\service, %eax
    .byte 0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03
    syscall
    ret
    .byte 0xeb,0x01,0xc3,0xff,0x14,0x25,0x00,0x10,0xfe,0x7f,0xc3
.endm
wine_stub NtUserCallHwndParam, WINE_NTUSER_CALL_HWND_PARAM_SERVICE
wine_stub NtUserSetWindowLong, WINE_NTUSER_SET_WINDOW_LONG_SERVICE
wine_stub NtUserSetWindowLongPtr, WINE_NTUSER_SET_WINDOW_LONG_PTR_SERVICE
wine_stub NtUserRegisterWindowMessage, WINE_REGISTER_WINDOW_MESSAGE_SERVICE
wine_stub NtUserGetClipboardFormatName, WINE_GET_CLIPBOARD_FORMAT_NAME_SERVICE
wine_stub NtUserGetProcessDpiAwarenessContext, WINE_GET_PROCESS_DPI_CONTEXT_SERVICE
wine_stub NtUserGetClassName, WINE_GET_CLASS_NAME_SERVICE
wine_stub NtUserGetForegroundWindow, WINE_GET_FOREGROUND_WINDOW_SERVICE
wine_stub NtUserGetThreadState, WINE_GET_THREAD_STATE_SERVICE
wine_stub NtUserInternalGetWindowText, WINE_GET_WINDOW_TEXT_SERVICE
wine_stub NtUserMessageCall, WINE_MESSAGE_CALL_SERVICE
wine_stub NtUserGetAncestor, WINE_GET_WINDOW_ANCESTOR_SERVICE
wine_stub NtUserGetGUIThreadInfo, WINE_GET_GUI_THREAD_INFO_SERVICE
wine_stub NtUserCallNoParam, WINE_CALL_NO_PARAM_SERVICE
wine_stub NtUserGetKeyboardState, WINE_GET_KEYBOARD_STATE_SERVICE
wine_stub NtUserGetKeyState, WINE_GET_KEY_STATE_SERVICE
wine_stub NtUserSetFocus, WINE_SET_FOCUS_SERVICE
wine_stub NtUserBuildHwndList, WINE_BUILD_HWND_LIST_SERVICE
wine_stub NtUserQueryWindow, WINE_QUERY_WINDOW_SERVICE
wine_stub NtUserGetAsyncKeyState, WINE_GET_ASYNC_KEY_STATE_SERVICE
wine_stub NtUserGetCursorPos, WINE_GET_CURSOR_POS_SERVICE
wine_stub NtUserGetProp, WINE_GET_PROP_SERVICE
wine_stub NtUserSetProp, WINE_SET_PROP_SERVICE
wine_stub NtUserRemoveProp, WINE_REMOVE_PROP_SERVICE
wine_stub NtUserCallTwoParam, WINE_CALL_TWO_PARAM_SERVICE

/* Native guarded stub with an arbitrary immediate, dispatched by export PC. */
.globl NtDxgkIsFeatureEnabled
NtDxgkIsFeatureEnabled:
    .byte 0x4c,0x8b,0xd1
    movl $0x12345677, %eax
    .byte 0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03
    syscall
    ret
    .byte 0xcd,0x2e,0xc3

.globl NtDxgkEnumAdapters3
NtDxgkEnumAdapters3:
    .byte 0x4c,0x8b,0xd1
    movl $0x12345678, %eax
    .byte 0xf6,0x04,0x25,0x08,0x03,0xfe,0x7f,0x01,0x75,0x03
    syscall
    ret
    .byte 0xcd,0x2e,0xc3
