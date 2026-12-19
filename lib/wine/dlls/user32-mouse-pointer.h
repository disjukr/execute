/* USER32 ordinal 2518 installs the system default handler. Keep one
 * loader reference while DefWindowProc can dispatch pointer messages. */
static void *volatile natural_input_handler;

BOOL WINAPI RegisterNaturalInputHandler(void)
{
    if (InterlockedCompareExchangePointer(&natural_input_handler,NULL,NULL)) return TRUE;
    HMODULE input=LoadLibraryW(L"C:\\Windows\\System32\\ninput.dll");
    if (!input) return FALSE;
    void *handler=(void *)GetProcAddress(input,"DefaultInputHandler");
    if (!handler || InterlockedCompareExchangePointer(&natural_input_handler,handler,NULL))
        FreeLibrary(input);
    return handler!=NULL;
}

/* The guest has a single monitor, so pointer coordinates need no
 * inter-monitor DPI correction. The scale is a ratio, not a pixel size. */
BOOL WINAPI GetHimetricScaleFactorFromPixelLocation(const void *source,POINT pixel,UINT *numerator,UINT *denominator)
{
    if (!source || !numerator || !denominator) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *numerator=*denominator=1;
    return TRUE;
}

/* Mouse-in-pointer flag and pointer promotion follow Wine win32u input. */
static LONG enable_mouse_in_pointer=-1;
#define RtlSetLastWin32Error SetLastError
#define ReadNoFence(value) InterlockedCompareExchange(value,0,0)
#include "wine-user32-mouse-pointer.inc"
#undef ReadNoFence
#undef RtlSetLastWin32Error

/* Thread promotion does not change IsMouseInPointerEnabled's process flag. */
static LONG thread_mouse_in_pointer_tls;

BOOL WINAPI EnableMouseInPointerForThread(void)
{
    DWORD error=GetLastError();
    LONG slot=InterlockedCompareExchange(&thread_mouse_in_pointer_tls,0,0);
    if (!slot) {
        DWORD index=TlsAlloc();
        if (index==TLS_OUT_OF_INDEXES) return FALSE;
        slot=InterlockedCompareExchange(&thread_mouse_in_pointer_tls,index+1,0);
        if (slot) TlsFree(index);
        else slot=index+1;
    }
    if (!TlsSetValue(slot-1,(void *)1)) return FALSE;
    SetLastError(error);
    return TRUE;
}

static BOOL thread_mouse_in_pointer_enabled(void)
{
    LONG slot=InterlockedCompareExchange(&thread_mouse_in_pointer_tls,0,0);
    if (!slot) return FALSE;
    DWORD error=GetLastError();
    BOOL enabled=TlsGetValue(slot-1)!=NULL;
    SetLastError(error);
    return enabled;
}

static SRWLOCK pointer_info_lock=SRWLOCK_INIT;
static POINTER_INFO last_mouse_pointer;
static DWORD last_mouse_pointer_thread;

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

/* Like Wine's NtUserGetPointerInfoList, use the same snapshot for a frame
 * and its history. The browser mouse path publishes one sample per message. */
static BOOL query_mouse_pointer(UINT32 id,POINTER_INPUT_TYPE type,POINTER_INFO *info)
{
    DWORD error=ERROR_INVALID_PARAMETER;
    AcquireSRWLockShared(&pointer_info_lock);
    if (id && last_mouse_pointer.pointerId==id) {
        if (last_mouse_pointer_thread!=GetCurrentThreadId()) error=ERROR_ACCESS_DENIED;
        else if (type!=PT_POINTER && type!=PT_MOUSE) error=ERROR_DATATYPE_MISMATCH;
        else {
            copy_pointer_info(info,&last_mouse_pointer);
            error=ERROR_SUCCESS;
        }
    }
    ReleaseSRWLockShared(&pointer_info_lock);
    if (error) SetLastError(error);
    return !error;
}

/* The Wine USER32 wrappers supply the two dimensions of a history query.
 * This driver publishes exactly one pointer and one sample for each mouse
 * frame. A zero-sized query reports the required dimensions without a copy. */
static BOOL query_mouse_pointer_list(UINT32 id,POINTER_INPUT_TYPE type,UINT_PTR unused1,UINT_PTR unused2,
                                     SIZE_T size,UINT32 *entries,UINT32 *pointers,void *info)
{
    POINTER_INFO snapshot;
    if (!entries || !pointers || (!info && *entries && *pointers)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!query_mouse_pointer(id,type,&snapshot)) return FALSE;
    if (*entries && *pointers) copy_pointer_info(info,&snapshot);
    *entries=*pointers=1;
    return TRUE;
}

#define NtUserGetPointerInfoList query_mouse_pointer_list
#include "wine-user32-pointer-info.inc"
#undef NtUserGetPointerInfoList

BOOL WINAPI GetPointerDevices(UINT32 *count,POINTER_DEVICE_INFO *devices)
{
    if (!count) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* The backend promotes a single system mouse to PT_MOUSE. It exposes
     * no pen, touchscreen or touchpad digitizers to enumerate. */
    *count=0;
    return TRUE;
}

BOOL WINAPI RegisterPointerDeviceNotifications(HWND hwnd,BOOL notify_range)
{
    /* The fixed mouse-only device set never generates arrival or range
     * events. Keep each subscription for the lifetime of its window. */
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return SetPropW(hwnd,L"Execute.PointerDeviceNotifications",(HANDLE)(UINT_PTR)(1+!!notify_range));
}

BOOL WINAPI GetPointerDevice(HANDLE device,POINTER_DEVICE_INFO *info)
{
    /* GetPointerDevices exposes no HID devices on the guest desktop. */
    SetLastError(device && info ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL WINAPI CloseTouchInputHandle(HTOUCHINPUT handle)
{
    /* WM_TOUCH handles cannot originate on this desktop. */
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

/* Wine user32/input.c, DefRawInputProc. */
LRESULT WINAPI DefRawInputProc(RAWINPUT **data,INT count,UINT header_size)
{
    return header_size==sizeof(RAWINPUTHEADER) ? 0 : -1;
}

BOOL WINAPI GetPointerDeviceRects(HANDLE device,RECT *device_rect,RECT *display_rect)
{
    if (device!=INVALID_HANDLE_VALUE || !device_rect || !display_rect) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* Wine represents the system mouse device as the virtual desktop. */
    LONG width=GetSystemMetrics(SM_CXSCREEN),height=GetSystemMetrics(SM_CYSCREEN);
    if (width<=0 || height<=0) {
        SetLastError(ERROR_NO_DATA);
        return FALSE;
    }
    *device_rect=(RECT){0,0,(LONGLONG)width*2540/GUEST_DESKTOP_DPI,(LONGLONG)height*2540/GUEST_DESKTOP_DPI};
    *display_rect=(RECT){0,0,width,height};
    return TRUE;
}

BOOL WINAPI GetPointerDeviceProperties(HANDLE device,UINT32 *count,POINTER_DEVICE_PROPERTY *properties)
{
    /* No guest pointer has a HID device handle. */
    SetLastError(device && count ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL WINAPI execute_GetPointerInputTransform(UINT32 id,UINT32 history_count,void *transform)
{
    POINTER_INFO snapshot;
    if (!transform || history_count!=1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!query_mouse_pointer(id,PT_POINTER,&snapshot)) return FALSE;
    /* The guest's promoted mouse samples carry display coordinates only. */
    SetLastError(ERROR_NO_DATA);
    return FALSE;
}

BOOL WINAPI GetRawPointerDeviceData(UINT32 id,UINT32 history_count,UINT32 property_count,
                                   POINTER_DEVICE_PROPERTY *properties,LONG *values)
{
    /* Mouse promotion has no raw HID report or device properties. */
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}


static const WCHAR mouse_in_pointer_property[]=L"Execute.MouseInPointer";
BOOL WINAPI EnableMouseInPointerForWindow(HWND hwnd,BOOL enabled)
{
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (enabled) return SetPropW(hwnd,mouse_in_pointer_property,(HANDLE)1);
    RemovePropW(hwnd,mouse_in_pointer_property);
    return TRUE;
}

static void dispatch_mouse_pointer(const MSG *msg)
{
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
    if (!IsMouseInPointerEnabled() && !thread_mouse_in_pointer_enabled() &&
        !GetPropW(msg->hwnd,mouse_in_pointer_property)) return;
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
    last_mouse_pointer_thread=GetCurrentThreadId();
    ReleaseSRWLockExclusive(&pointer_info_lock);
    if (message==WM_POINTERWHEEL || message==WM_POINTERHWHEEL) flags=HIWORD(msg->wParam);
    SendMessageW(msg->hwnd,message,MAKEWPARAM(1,flags),MAKELPARAM(point.x,point.y));
}

/* Window properties follow HWND lifetime and keep overrides independent.
 * The browser currently renders no native touch or pen feedback. */
static LPCWSTR feedback_property(HWND hwnd,FEEDBACK_TYPE type,DWORD flags,WCHAR *name)
{
    static const WCHAR prefix[]=L"Execute.Feedback.";
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    if (flags || type<FEEDBACK_TOUCH_CONTACTVISUALIZATION || type>FEEDBACK_GESTURE_PRESSANDTAP) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    for (UINT i=0;i<ARRAYSIZE(prefix)-1;i++) name[i]=prefix[i];
    name[ARRAYSIZE(prefix)-1]=L'A'+type;
    name[ARRAYSIZE(prefix)]=0;
    return name;
}

BOOL WINAPI SetWindowFeedbackSetting(HWND hwnd,FEEDBACK_TYPE type,DWORD flags,UINT32 bytes,const void *config)
{
    WCHAR name[32];
    if (!feedback_property(hwnd,type,flags,name)) return FALSE;
    if (!config && !bytes) { RemovePropW(hwnd,name); return TRUE; }
    if (!config || bytes!=sizeof(BOOL)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return SetPropW(hwnd,name,(HANDLE)(ULONG_PTR)(*(const BOOL *)config ? 2 : 1));
}

BOOL WINAPI GetWindowFeedbackSetting(HWND hwnd,FEEDBACK_TYPE type,DWORD flags,UINT32 *bytes,void *config)
{
    WCHAR name[32];
    if (!feedback_property(hwnd,type,flags,name)) return FALSE;
    if (!bytes) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    UINT32 capacity=*bytes;
    *bytes=sizeof(BOOL);
    if (!config || capacity<sizeof(BOOL)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    *(BOOL *)config=GetPropW(hwnd,name)==(HANDLE)2;
    return TRUE;
}
