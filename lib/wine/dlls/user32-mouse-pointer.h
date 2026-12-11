/* Mouse-in-pointer flag and pointer promotion follow Wine win32u input. */
static LONG enable_mouse_in_pointer=-1;
#define RtlSetLastWin32Error SetLastError
#define ReadNoFence(value) InterlockedCompareExchange(value,0,0)
#include "wine-user32-mouse-pointer.inc"
#undef ReadNoFence
#undef RtlSetLastWin32Error

static SRWLOCK pointer_info_lock=SRWLOCK_INIT;
static POINTER_INFO last_mouse_pointer;

static void copy_pointer_info(POINTER_INFO *out,const POINTER_INFO *in)
{
    for (SIZE_T i=0;i<sizeof(*out);++i) ((BYTE *)out)[i]=((const BYTE *)in)[i];
}

BOOL WINAPI GetPointerType(UINT32 id,POINTER_INPUT_TYPE *type)
{
    if (id!=1 || !type) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *type=PT_MOUSE;
    return TRUE;
}

BOOL WINAPI GetPointerInfo(UINT32 id,POINTER_INFO *info)
{
    if (!info || id!=1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    AcquireSRWLockShared(&pointer_info_lock);
    const BOOL present=last_mouse_pointer.pointerId==id;
    if (present) copy_pointer_info(info,&last_mouse_pointer);
    ReleaseSRWLockShared(&pointer_info_lock);
    if (!present) SetLastError(ERROR_INVALID_PARAMETER);
    return present;
}

static void dispatch_mouse_pointer(const MSG *msg)
{
    if (!IsMouseInPointerEnabled()) return;
    WORD flags=POINTER_MESSAGE_FLAG_INRANGE;
    const WORD buttons=pointer_buttons_from_mouse_buttons(LOWORD(msg->wParam));
    if (buttons) flags|=buttons|POINTER_MESSAGE_FLAG_INCONTACT;
    UINT message;
    POINT point=msg->pt;
    switch (msg->message) {
    case WM_MOUSEMOVE:
        message=WM_POINTERUPDATE;
        if (!buttons) flags|=POINTER_MESSAGE_FLAG_PRIMARY;
        break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        message=buttons & (buttons-1) ? WM_POINTERUPDATE : WM_POINTERDOWN;
        if (message==WM_POINTERDOWN) flags|=POINTER_MESSAGE_FLAG_PRIMARY;
        break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
        message=buttons ? WM_POINTERUPDATE : WM_POINTERUP;
        break;
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        message=msg->message==WM_MOUSEWHEEL ? WM_POINTERWHEEL : WM_POINTERHWHEEL;
        break;
    default: return;
    }
    if (!ClientToScreen(msg->hwnd,&point)) return;
    LARGE_INTEGER performance;
    QueryPerformanceCounter(&performance);
    POINTER_INFO info;
    info.pointerType=PT_MOUSE;
    info.pointerId=1;
    info.pointerFlags=flags|(message==WM_POINTERDOWN ? POINTER_FLAG_DOWN : message==WM_POINTERUP ?
        POINTER_FLAG_UP : message==WM_POINTERUPDATE ? POINTER_FLAG_UPDATE : POINTER_FLAG_WHEEL);
    if (message==WM_POINTERHWHEEL) info.pointerFlags=(info.pointerFlags&~POINTER_FLAG_WHEEL)|POINTER_FLAG_HWHEEL;
    info.sourceDevice=INVALID_HANDLE_VALUE;
    info.hwndTarget=msg->hwnd;
    info.ptPixelLocation=info.ptPixelLocationRaw=point;
    info.ptHimetricLocation=info.ptHimetricLocationRaw=
        (POINT){MulDiv(point.x,2540,GUEST_DESKTOP_DPI),MulDiv(point.y,2540,GUEST_DESKTOP_DPI)};
    info.dwTime=msg->time;
    info.historyCount=1;
    info.InputData=0;
    info.dwKeyStates=LOWORD(msg->wParam)&(MK_SHIFT|MK_CONTROL);
    info.PerformanceCount=performance.QuadPart;
    info.ButtonChangeType=POINTER_CHANGE_NONE;
    AcquireSRWLockExclusive(&pointer_info_lock);
    info.frameId=last_mouse_pointer.frameId+1;
    const POINTER_FLAGS pressed=~last_mouse_pointer.pointerFlags&info.pointerFlags;
    const POINTER_FLAGS released=last_mouse_pointer.pointerFlags&~info.pointerFlags;
    for (unsigned i=0;i<5;++i) {
        const POINTER_FLAGS button=POINTER_FLAG_FIRSTBUTTON<<i;
        if (pressed&button) info.ButtonChangeType=POINTER_CHANGE_FIRSTBUTTON_DOWN+2*i;
        if (released&button) info.ButtonChangeType=POINTER_CHANGE_FIRSTBUTTON_UP+2*i;
    }
    copy_pointer_info(&last_mouse_pointer,&info);
    ReleaseSRWLockExclusive(&pointer_info_lock);
    if (message==WM_POINTERWHEEL || message==WM_POINTERHWHEEL) flags=HIWORD(msg->wParam);
    SendMessageW(msg->hwnd,message,MAKEWPARAM(1,flags),MAKELPARAM(point.x,point.y));
}
