#define _USER32_
#define DECLSPEC_HOTPATCH
#define COLOR_MAX COLOR_MENUBAR
#include <windows.h>
#ifdef _WIN64
#include <winternl.h>
#include <stddef.h>
#endif
#include <limits.h>
#include <stdint.h>
#include "../../process/process-services.h"
#include "menu-port.h"
#include "power-notifications.h"

#ifndef _WIN64
#include "udivmoddi4.c"
#include "udivdi3.c"
#endif
static void format_copy(void *to,const void *from,SIZE_T size)
{
    BYTE *out=to;
    const BYTE *in=from;
    for (SIZE_T i=0;i<size;++i) out[i]=in[i];
}
#define memcpy format_copy
#include "wine-user32-printf.inc"
#undef memcpy

/* Windows copies the byte sequence verbatim when the ANSI and OEM pages
 * coincide. In particular a counted buffer may end on a DBCS lead byte. */
static BOOL convert_oem_bytes(LPCSTR src,LPSTR dst,DWORD len,UINT from,UINT to)
{
    if (!src || !dst) return FALSE;
    if (from==to) {
        if ((UINT_PTR)dst>(UINT_PTR)src && (UINT_PTR)dst-(UINT_PTR)src<len) {
            while (len) { --len; dst[len]=src[len]; }
        } else if (src!=dst) format_copy(dst,src,len);
        return TRUE;
    }
    /* Wine user32/lstr.c stages the conversion for in-place callers.
     * Pass the actual decoded character count on DBCS pages. */
    if (!len) return TRUE;
    if (len>INT_MAX) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR *text=HeapAlloc(GetProcessHeap(),0,len*sizeof(WCHAR));
    if (!text) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    int n=MultiByteToWideChar(from,0,src,len,text,len);
    BOOL result=n && WideCharToMultiByte(to,0,text,n,dst,len,NULL,NULL);
    HeapFree(GetProcessHeap(),0,text);
    return result;
}
BOOL WINAPI CharToOemBuffA(LPCSTR src,LPSTR dst,DWORD len)
{
    return convert_oem_bytes(src,dst,len,GetACP(),GetOEMCP());
}
BOOL WINAPI OemToCharBuffA(LPCSTR src,LPSTR dst,DWORD len)
{
    return convert_oem_bytes(src,dst,len,GetOEMCP(),GetACP());
}
#include "wine-user32-oem.inc"

static HPOWERNOTIFY register_power(HANDLE recipient,const GUID *setting,DWORD flags)
{
    HPOWERNOTIFY handle;
    DWORD error;
    if (flags==DEVICE_NOTIFY_WINDOW_HANDLE && !IsWindow(recipient))
        error=ERROR_INVALID_WINDOW_HANDLE;
    else if (flags!=DEVICE_NOTIFY_WINDOW_HANDLE && flags!=DEVICE_NOTIFY_SERVICE_HANDLE)
        error=ERROR_INVALID_PARAMETER;
    else
        error=power_subscribe(setting,flags,recipient,&handle);
    if (!error) return handle;
    SetLastError(error);
    return NULL;
}

HPOWERNOTIFY WINAPI RegisterPowerSettingNotification(HANDLE recipient,const GUID *setting,DWORD flags)
{
    if (!setting) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return register_power(recipient,setting,flags);
}
HPOWERNOTIFY WINAPI RegisterSuspendResumeNotification(HANDLE recipient,DWORD flags)
{
    return register_power(recipient,NULL,flags);
}
static BOOL unregister_power(HPOWERNOTIFY handle,BOOL suspend)
{
    DWORD error=power_unsubscribe(handle,suspend);
    if (error) SetLastError(error);
    return !error;
}
BOOL WINAPI UnregisterPowerSettingNotification(HPOWERNOTIFY handle)
{
    return unregister_power(handle,FALSE);
}
BOOL WINAPI UnregisterSuspendResumeNotification(HPOWERNOTIFY handle)
{
    return unregister_power(handle,TRUE);
}

unsigned SurfaceOpen(LPCWSTR,int,int,LPCWSTR,HMENU,DWORD,DWORD,HWND,int,int);
ULONG_PTR WindowStyleLong(HWND hwnd,INT offset,ULONG_PTR value,UINT action);
unsigned RegisterDisplayClass(LPCWSTR,WNDPROC);
unsigned RegisterDisplayClassAnsi(LPCWSTR,WNDPROC);
unsigned GuiRequest(HWND hwnd,unsigned op,unsigned arg,unsigned *reply);
ULONG_PTR GuestWindowProperty(HWND hwnd,LPCWSTR key,HANDLE value,UINT action);
#define ATOM_BUFFER_SIZE 256
#define NtUserGetProp(hwnd,key) ((HANDLE)GuestWindowProperty(hwnd,key,NULL,WINDOW_PROPERTY_GET))
#define NtUserSetProp(hwnd,key,value) ((BOOL)GuestWindowProperty(hwnd,key,value,WINDOW_PROPERTY_SET))
#define NtUserRemoveProp(hwnd,key) ((HANDLE)GuestWindowProperty(hwnd,key,NULL,WINDOW_PROPERTY_REMOVE))
#include "wine-user32-properties.inc"
#undef ATOM_BUFFER_SIZE
ULONG_PTR GuestMonitor(ULONG_PTR first,ULONG_PTR second,UINT operation);
#define NtUserMonitorFromRect(rect,flags) ((HMONITOR)GuestMonitor((ULONG_PTR)(rect),flags,GUEST_MONITOR_FROM_RECT))
static HMONITOR NtUserMonitorFromWindow(HWND hwnd,DWORD flags)
{
    RECT rect;
    /* The compact desktop does not move minimized windows to icon positions. */
    if (!GetWindowRect(hwnd,&rect)) {
        if (!(flags & (MONITOR_DEFAULTTOPRIMARY|MONITOR_DEFAULTTONEAREST))) return NULL;
        rect=(RECT){0,0,1,1};
    }
    return NtUserMonitorFromRect(&rect,flags);
}
#define NtUserGetMonitorInfo(monitor,info) ((BOOL)GuestMonitor((ULONG_PTR)(monitor),(ULONG_PTR)(info),GUEST_MONITOR_GET_INFO))
void SurfacePresent(HWND,void *,SIZE_T);
#ifdef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
#include "user32-wine-gdi-window.h"
#else
__declspec(dllimport) HDC DisplayDC(HWND,int,int,HMENU);
__declspec(dllimport) HDC DisplayWindowDC(HWND);
__declspec(dllimport) HDC WINAPI ExecuteBeginWindowPaint(HWND,UINT *);
__declspec(dllimport) HDC WINAPI ExecuteBorrowWindowDC(HWND);
__declspec(dllimport) BOOL WINAPI ExecuteReturnWindowDC(HWND,HDC);
__declspec(dllimport) HWND WINAPI ExecuteWindowFromDC(HDC);
#ifdef _WIN64
__declspec(dllimport) void *WINAPI ExecuteWindowDCPixels(HWND,HDC,int,int);
#endif
HWND WINAPI WindowFromDC(HDC dc) { return ExecuteWindowFromDC(dc); }
__declspec(dllimport) void *DisplayBits(HDC);
__declspec(dllimport) HMENU DisplayFreeDC(HDC);
#ifdef _WIN64
__declspec(dllimport) HMENU DisplayMenu(HDC);
__declspec(dllimport) BOOL DisplaySetMenu(HDC,HMENU);
#endif
#endif

static BOOL composition_target(HWND hwnd,UINT plane,HANDLE *out)
{
    unsigned reply[4];
    if (plane>1 || !hwnd || (UINT_PTR)hwnd>UINT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GuiRequest(hwnd,GUI_DCOMP_CREATE_SHARED,(out ? 1 : 3)+plane,reply)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (reply[0]) {
        SetLastError(reply[0]==0xc0000035 ? ERROR_ALREADY_EXISTS :
                     reply[0]==0xc0000008 ? ERROR_INVALID_HANDLE : ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    if (out) *out=(HANDLE)(UINT_PTR)reply[1];
    return TRUE;
}
BOOL WINAPI CreateDCompositionHwndTarget(HWND hwnd,UINT plane,HANDLE *out)
{
    if (!out) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *out=NULL;
    return composition_target(hwnd,plane,out);
}
BOOL WINAPI DestroyDCompositionHwndTarget(HWND hwnd,UINT plane)
{
    return composition_target(hwnd,plane,NULL);
}
BOOL WINAPI GetWindowBand(HWND hwnd,DWORD *band)
{
    unsigned reply[4];
    if (!GuiRequest(hwnd,GUI_GET_WINDOW_BAND,0,reply)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (!band) {
        SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    *band=reply[0];
    return TRUE;
}

BOOL WINAPI IsWindowInDestroy(HWND hwnd)
{
    return hwnd && GuiRequest(hwnd,GUI_IS_WINDOW_IN_DESTROY,0,NULL);
}

SHORT ReadGuestKeyState(INT key);
SHORT WINAPI GetKeyState(INT key) { return ReadGuestKeyState(key); }
SHORT WINAPI GetAsyncKeyState(INT key)
{
    if ((UINT)key>=256) return 0;
    unsigned state=GuiRequest(NULL,GUI_KEYBOARD_STATE,GUEST_ASYNC_KEYBOARD_BASE+key,NULL);
    if (state>255) return 0;
    return ((state&0x80)<<8)|((state&0x40)>>6);
}

UINT RegisterUserAtom(LPCWSTR name);

UINT WINAPI RegisterClipboardFormatW(LPCWSTR name)
{
    return RegisterUserAtom(name);
}
UINT WINAPI RegisterWindowMessageW(LPCWSTR name)
{
    /* Wine uses the same user atom table for both registered messages and clipboard formats. */
    return RegisterUserAtom(name);
}
UINT WINAPI RegisterClipboardFormatA(LPCSTR name)
{
    WCHAR wide[GUEST_USER_ATOM_NAME_MAX+1];
    if (!name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!MultiByteToWideChar(CP_ACP,0,name,-1,wide,ARRAY_SIZE(wide))) {
        if (GetLastError()==ERROR_INSUFFICIENT_BUFFER) SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return RegisterUserAtom(wide);
}
UINT WINAPI RegisterWindowMessageA(LPCSTR name)
{
    return RegisterClipboardFormatA(name);
}

#ifndef _WIN64
ULONG GuestStatusToError(LONG status);
#define RtlNtStatusToDosError GuestStatusToError
#endif
ULONG_PTR WindowQuery(HWND hwnd,unsigned op,ULONG_PTR arg);
HWND WINAPI GetDesktopWindow(void)
{
    return (HWND)WindowQuery(NULL,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_DESKTOP);
}
DWORD WINAPI GetWindowThreadProcessId(HWND hwnd,DWORD *pid)
{
    return WindowQuery(hwnd,GUI_QUERY_WINDOW_THREAD,(ULONG_PTR)pid);
}
HWND WINAPI GetWindow(HWND hwnd,UINT relation)
{
    if (relation>GW_ENABLEDPOPUP) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return (HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,relation);
}
HWND WINAPI GetParent(HWND hwnd)
{
    return (HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_PARENT);
}
HWND WINAPI GetAncestor(HWND hwnd,UINT type)
{
    if (type<GA_PARENT || type>GA_ROOTOWNER) return NULL;
    return (HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_ANCESTOR_PARENT+type-GA_PARENT);
}
HWND WINAPI GetLastActivePopup(HWND hwnd)
{
    HWND popup=(HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_LAST_ACTIVE_POPUP);
    return popup ? popup : hwnd;
}
BOOL WINAPI IsWindowVisible(HWND hwnd)
{
    return WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_VISIBLE);
}
BOOL WINAPI IsWindowEnabled(HWND hwnd)
{
    return WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_ENABLED);
}
BOOL WINAPI IsWindowUnicode(HWND hwnd)
{
    return (UINT_PTR)hwnd<=UINT32_MAX && WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_UNICODE);
}
BOOL WINAPI IsHungAppWindow(HWND hwnd)
{
    return (UINT_PTR)hwnd<=UINT32_MAX && WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_HUNG);
}

int GetUserClassName(HWND hwnd,WCHAR *output,int capacity);
#ifdef _WIN64
__declspec(dllimport) LONG WINAPI RtlUnicodeToMultiByteN(char *,ULONG,ULONG *,const WCHAR *,ULONG);
#else
LONG GuestUnicodeToMultiByteN(char *,ULONG,ULONG *,const WCHAR *,ULONG);
#define RtlUnicodeToMultiByteN GuestUnicodeToMultiByteN
#include "string-resource.h"
#endif

INT WINAPI GetClassNameW(HWND hwnd,LPWSTR output,INT capacity)
{
    return GetUserClassName(hwnd,output,capacity);
}
UINT WINAPI RealGetWindowClassW(HWND hwnd,LPWSTR output,UINT capacity)
{
    /* Registered guest classes have a single unversioned name. */
    return GetUserClassName(hwnd,output,min(capacity,GUEST_USER_ATOM_NAME_MAX+1));
}
INT WINAPI GetClassNameA(HWND hwnd,LPSTR output,INT capacity)
{
    WCHAR wide[GUEST_USER_ATOM_NAME_MAX+1];
    ULONG length=0;
    if (capacity<=0) return 0;
    if (!output) {
        SetLastError(ERROR_NOACCESS);
        return 0;
    }
    INT chars=GetUserClassName(hwnd,wide,ARRAY_SIZE(wide));
    if (!chars) return 0;
    /* Use Wine's guest codepage conversion, preserving character
     * boundaries when ANSI output is truncated. */
    RtlUnicodeToMultiByteN(output,capacity-1,&length,wide,chars*sizeof(WCHAR));
    output[length]=0;
    return length;
}

#ifdef _WIN64
BOOL WINAPI GetProcessUIContextInformation(HANDLE process,DWORD *information)
{
    if (!process || ((LONG_PTR)process<0 && process!=GetCurrentProcess())) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GetProcessId(process)) return FALSE;
    if (!information) {
        SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    /* The guest USER server models desktop window stations and processes.
     * The native desktop context and its flags are both zero. */
    information[0]=0;
    information[1]=0;
    return TRUE;
}

BOOL WINAPI IsImmersiveProcess(HANDLE process)
{
    /* A process can have a package identity and a desktop UI context. */
    enum { UI_CONTEXT_IMMERSIVE=1 };
    DWORD information[2];
    return GetProcessUIContextInformation(process,information) && information[0]==UI_CONTEXT_IMMERSIVE;
}

BOOL WINAPI IsWindow(HWND hwnd)
{
    if (!hwnd) return FALSE;
    if (GuiRequest(hwnd,GUI_IS_WINDOW,0,NULL)) return TRUE;
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}

BOOL QueryGuiThreadInfo(DWORD tid,GUITHREADINFO *info);
BOOL ReadGuestKeyboardState(BYTE *state);
#ifndef _WIN64
HWND ChangeGuestFocus(HWND hwnd);
HWND WINAPI SetFocus(HWND hwnd) { return ChangeGuestFocus(hwnd); }
#endif
BOOL WINAPI GetKeyboardState(BYTE *state) { return ReadGuestKeyboardState(state); }
#endif
BOOL WINAPI SetKeyboardState(BYTE *state)
{
    if (!state || GuiRequest(NULL,GUI_KEYBOARD_STATE,GUEST_SET_KEYBOARD_SNAPSHOT,(unsigned *)state))
    {
        SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    return TRUE;
}

DWORD WINAPI InSendMessageEx(PVOID reserved)
{
    unsigned reply[4];
    return GuiRequest(NULL,GUI_IN_SEND_MESSAGE,0,reply) ? reply[0] : ISMEX_NOSEND;
}
#ifndef _WIN64
#include "wine-message32.inc"
#endif
HWINSTA WINAPI GetProcessWindowStation(void)
{
    unsigned reply[4];
    DWORD error=GuiRequest(NULL,GUI_PROCESS_WINSTATION,0,reply) ? reply[0] : ERROR_NOT_SUPPORTED;
    if (!error) return (HWINSTA)(ULONG_PTR)reply[1];
    SetLastError(error);
    return NULL;
}
#ifdef _WIN64
#include "user32-desktop.h"
#endif
BOOL WINAPI GetUserObjectInformationW(HANDLE handle,int index,void *info,DWORD size,DWORD *needed)
{
    unsigned reply[4];
    if (!handle || (ULONG_PTR)handle>UINT_MAX ||
        !GuiRequest((HWND)handle,GUI_USER_OBJECT,0,reply) || reply[0]) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    BOOL station=reply[1],input=!reply[3];
#ifdef _WIN64
    WCHAR private_name[GUEST_USER_ATOM_NAME_MAX+1];
#endif
    USEROBJECTFLAGS flags={FALSE,FALSE,reply[2]};
    const void *data;
    DWORD bytes;
    switch (index) {
    case UOI_FLAGS:
        data=&flags;
        bytes=sizeof(flags);
        break;
    case UOI_NAME:
#ifdef _WIN64
        if (reply[3]) {
            struct display_request request={.length=sizeof(private_name)-sizeof(WCHAR),.data=private_name};
            DWORD error=GuiRequest((HWND)handle,GUI_DISPLAY_OBJECT,DISPLAY_QUERY_NAME,(unsigned *)&request);
            if (error) { SetLastError(error); return FALSE; }
            private_name[request.result/sizeof(WCHAR)]=0;
            data=private_name;
            bytes=request.result+sizeof(WCHAR);
            break;
        }
#endif
        data=station ? L"WinSta0" : L"Default";
        bytes=station ? sizeof(L"WinSta0") : sizeof(L"Default");
        break;
    case UOI_TYPE:
        data=station ? L"WindowStation" : L"Desktop";
        bytes=station ? sizeof(L"WindowStation") : sizeof(L"Desktop");
        break;
    case UOI_IO:
        if (station) goto invalid;
        data=&input;
        bytes=sizeof(input);
        break;
    default:
    invalid:
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (needed) *needed=bytes;
    if (!info || size<bytes) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    for (DWORD i=0;i<bytes;i++) ((BYTE *)info)[i]=((const BYTE *)data)[i];
    return TRUE;
}
HDESK WINAPI GetThreadDesktop(DWORD tid)
{
    unsigned reply[4];
    DWORD error=GuiRequest(NULL,GUI_THREAD_DESKTOP,tid,reply) ? reply[0] : ERROR_NOT_SUPPORTED;
    if (!error) return (HDESK)(ULONG_PTR)reply[1];
    SetLastError(error);
    return NULL;
}
BOOL WINAPI SetThreadDesktop(HDESK desktop)
{
    unsigned reply[4];
    if (!desktop || (ULONG_PTR)desktop>UINT_MAX) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    DWORD error=GuiRequest((HWND)desktop,GUI_THREAD_DESKTOP,0,reply) ? reply[0] : ERROR_NOT_SUPPORTED;
    if (!error) return TRUE;
    SetLastError(error);
    return FALSE;
}
BOOL WINAPI AttachThreadInput(DWORD from,DWORD to,BOOL attach)
{
    unsigned ids[]={from,to};
    unsigned status=GuiRequest(NULL,GUI_ATTACH_THREAD_INPUT,!!attach,ids);
    if (!status) return TRUE;
    SetLastError(RtlNtStatusToDosError(status));
    return FALSE;
}

BOOL WINAPI GetGUIThreadInfo(DWORD tid,GUITHREADINFO *info)
{
#ifdef _WIN64
    return QueryGuiThreadInfo(tid,info);
#else
    /* In the 32-bit ABI the six HWNDs are single words, matching the
     * server snapshot exactly after cbSize. Only commit a complete reply. */
    unsigned reply[GUEST_GUI_THREAD_INFO_WORDS];
    _Static_assert(sizeof(*info)==sizeof(DWORD)+sizeof(reply),"i386 GUITHREADINFO layout");
    if (!info || info->cbSize!=sizeof(*info)) {
        SetLastError(info ? ERROR_INVALID_PARAMETER : ERROR_NOACCESS);
        return FALSE;
    }
    unsigned status=GuiRequest(NULL,GUI_QUERY_THREAD_INFO,tid,reply);
    if (status) {
        SetLastError(RtlNtStatusToDosError(status));
        return FALSE;
    }
    format_copy(&info->flags,reply,sizeof(reply));
    return TRUE;
#endif
}

static BOOL caret_request(HWND hwnd,unsigned op,int x,int y,POINT *position)
{
    unsigned packet[4]={(unsigned)x,(unsigned)y};
    if (!GuiRequest(hwnd,GUI_CARET,op,packet)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (packet[0]) {
        SetLastError(packet[0]);
        return FALSE;
    }
    if (position) *position=(POINT){(LONG)packet[1],(LONG)packet[2]};
    return TRUE;
}

BOOL WINAPI CreateCaret(HWND hwnd,HBITMAP bitmap,int width,int height)
{
    if (bitmap && bitmap!=(HBITMAP)1) {
        BITMAP details;
        if (GetObjectW(bitmap,sizeof(details),&details)!=sizeof(details)) return FALSE;
        width=details.bmWidth;
        height=details.bmHeight;
    }
    return caret_request(hwnd,CARET_CREATE,width ? width : 1,height ? height : 1,NULL);
}

BOOL WINAPI DestroyCaret(void) { return caret_request(NULL,CARET_DESTROY,0,0,NULL); }
BOOL WINAPI ShowCaret(HWND hwnd) { return caret_request(hwnd,CARET_SHOW,0,0,NULL); }
BOOL WINAPI HideCaret(HWND hwnd) { return caret_request(hwnd,CARET_HIDE,0,0,NULL); }
BOOL WINAPI SetCaretPos(int x,int y) { return caret_request(NULL,CARET_SET_POSITION,x,y,NULL); }
BOOL WINAPI GetCaretPos(POINT *position)
{
    if (position) return caret_request(NULL,CARET_GET_POSITION,0,0,position);
    SetLastError(ERROR_NOACCESS);
    return FALSE;
}

#ifdef _WIN64
ULONG_PTR WindowGeometry(HWND hwnd,unsigned op,const void *params,unsigned dpi);
struct map_window_points_args { HWND target; POINT *points; UINT count,dpi; };
BOOL WINAPI GetWindowRect(HWND hwnd,RECT *rect)
{
    return WindowGeometry(hwnd,WINDOW_GEOMETRY_RECT,rect,GUEST_DESKTOP_DPI);
}
BOOL WINAPI GetClientRect(HWND hwnd,RECT *rect)
{
    return WindowGeometry(hwnd,WINDOW_GEOMETRY_CLIENT_RECT,rect,GUEST_DESKTOP_DPI);
}
INT WINAPI MapWindowPoints(HWND from,HWND to,POINT *points,UINT count)
{
    struct map_window_points_args args={to,points,count,GUEST_DESKTOP_DPI};
    return WindowGeometry(from,WINDOW_GEOMETRY_MAP_POINTS,&args,GUEST_DESKTOP_DPI);
}
BOOL WINAPI ClientToScreen(HWND hwnd,POINT *pt)
{
    return WindowGeometry(hwnd,WINDOW_GEOMETRY_CLIENT_TO_SCREEN,pt,GUEST_DESKTOP_DPI);
}
BOOL WINAPI ScreenToClient(HWND hwnd,POINT *pt)
{
    return WindowGeometry(hwnd,WINDOW_GEOMETRY_SCREEN_TO_CLIENT,pt,GUEST_DESKTOP_DPI);
}

#endif
ULONG_PTR ReadDpi(ULONG_PTR identity,unsigned op);

UINT WINAPI GetDpiForWindow(HWND hwnd)
{
    return ReadDpi((ULONG_PTR)hwnd,WINDOW_DPI_VALUE);
}
UINT WINAPI GetDpiForSystem(void)
{
    return GUEST_DESKTOP_DPI;
}
#ifdef _WIN64
/* Wine win32u/sysparams.c. The window and the monitor use the same
 * coordinate space here. Both boundaries are inclusive for this API. */
BOOL WINAPI LogicalToPhysicalPointForPerMonitorDPI(HWND hwnd,POINT *point)
{
    RECT rect;
    return point && GetWindowRect(hwnd,&rect) && point->x>=rect.left && point->x<=rect.right &&
           point->y>=rect.top && point->y<=rect.bottom;
}
BOOL WINAPI PhysicalToLogicalPointForPerMonitorDPI(HWND hwnd,POINT *point)
{
    return LogicalToPhysicalPointForPerMonitorDPI(hwnd,point);
}
#endif
/* The guest desktop and its non-client driver already use one shared DPI.
 * There is no separate system-DPI bitmap to scale on this desktop. */
BOOL WINAPI EnableNonClientDpiScaling(HWND hwnd)
{
    DWORD thread=GetWindowThreadProcessId(hwnd,NULL);
    if (!thread) return FALSE;
    if (thread!=GetCurrentThreadId()) {
        SetLastError(ERROR_WINDOW_OF_OTHER_THREAD);
        return FALSE;
    }
    if (GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return GetDpiForWindow(hwnd)==GUEST_DESKTOP_DPI;
}
DPI_AWARENESS_CONTEXT WINAPI GetWindowDpiAwarenessContext(HWND hwnd)
{
    return (DPI_AWARENESS_CONTEXT)ReadDpi((ULONG_PTR)hwnd,WINDOW_DPI_CONTEXT);
}
DPI_AWARENESS_CONTEXT WINAPI GetDpiAwarenessContextForProcess(HANDLE process)
{
    return (DPI_AWARENESS_CONTEXT)ReadDpi((ULONG_PTR)process,WINDOW_DPI_PROCESS_CONTEXT);
}
#define system_dpi GUEST_DESKTOP_DPI
#define NtUserSetProcessDpiAwarenessContext(value,flags) SetProcessDpiAwarenessContext((DPI_AWARENESS_CONTEXT)(UINT_PTR)(value))
#include "wine-user32-dpi.inc"
#undef NtUserSetProcessDpiAwarenessContext
#undef system_dpi

BOOL WINAPI SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT context)
{
    UINT value=get_ntuser_dpi_context(context);
    if (!is_valid_dpi_awareness_context(value,GUEST_DESKTOP_DPI)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GuiRequest((HWND)1,GUI_THREAD_DPI_CONTEXT,value & ~NTUSER_DPI_CONTEXT_FLAG_PROCESS,NULL)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return TRUE;
}


/* Wine win32u/sysparams.c enumerates a snapshot and invokes callbacks
 * after releasing its display lock. The browser desktop has one monitor.
 * Its display DCs expose their visible region through GetClipBox. */
BOOL WINAPI EnumDisplayMonitors(HDC dc,LPCRECT clip,MONITORENUMPROC proc,LPARAM data)
{
    RECT bounds;
    if (!proc) return FALSE;
    if (dc && GetClipBox(dc,&bounds)==ERROR) return FALSE;
    HMONITOR monitor=MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info={.cbSize=sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor,&info)) return FALSE;
    if (!dc) bounds=info.rcMonitor;
    else if (!IntersectRect(&bounds,&bounds,&info.rcMonitor)) return TRUE;
    if (clip && !IntersectRect(&bounds,&bounds,clip)) return TRUE;
    return proc(monitor,dc,&bounds,data);
}
#include "user32-clipboard.h"

BOOL WINAPI ExecuteOleDropTransport(HWND hwnd, UINT action, unsigned *packet)
{
    return GuiRequest(hwnd,GUI_OLE_TEXT_DROP,action,packet)!=0;
}
#include "user32-scroll-state.h"

DPI_AWARENESS_CONTEXT WINAPI GetThreadDpiAwarenessContext(void)
{
    const UINT context=GuiRequest(NULL,GUI_THREAD_DPI_CONTEXT,0,NULL);
    if (context) return (DPI_AWARENESS_CONTEXT)(UINT_PTR)context;
    return GetDpiAwarenessContextForProcess((HANDLE)(LONG_PTR)-1);
}
DPI_AWARENESS_CONTEXT WINAPI SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT context)
{
    const UINT value=get_ntuser_dpi_context(context);
    if (!is_valid_dpi_awareness_context(value,GUEST_DESKTOP_DPI)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const UINT previous=GuiRequest(NULL,GUI_THREAD_DPI_CONTEXT,value,NULL);
    if (!previous) SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return (DPI_AWARENESS_CONTEXT)(UINT_PTR)previous;
}
#ifdef _WIN64
/* Windows USER32 ordinal 2557 normalizes both DPI contexts before mapping
 * the point. The guest has one work area at one DPI, including monitor-aware
 * contexts whose descriptor carries no fixed DPI. */
BOOL WINAPI ExecuteTransformPointDpi(POINT *point,DPI_AWARENESS_CONTEXT from,DPI_AWARENESS_CONTEXT to)
{
    const UINT from_value=get_ntuser_dpi_context(from), to_value=get_ntuser_dpi_context(to);
    if (!point || !is_valid_dpi_awareness_context(from_value,GUEST_DESKTOP_DPI) ||
        !is_valid_dpi_awareness_context(to_value,GUEST_DESKTOP_DPI)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    UINT source=NTUSER_DPI_CONTEXT_GET_DPI(from_value), target=NTUSER_DPI_CONTEXT_GET_DPI(to_value);
    if (!source) source=GUEST_DESKTOP_DPI;
    if (!target) target=GUEST_DESKTOP_DPI;
    if (source==target) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

UINT WINAPI GetDoubleClickTime(void)
{
    /* Wine win32u/sysparams.c reads the unsigned DoubleClickSpeed entry
     * and substitutes the desktop default for a missing or zero value. */
    typedef LSTATUS (WINAPI *read_registry_fn)(HKEY,LPCWSTR,LPCWSTR,DWORD,LPDWORD,PVOID,LPDWORD);
    const DWORD error=GetLastError();
    HMODULE kernelbase=GetModuleHandleW(L"kernelbase.dll");
    read_registry_fn read_registry=kernelbase ? (void *)GetProcAddress(kernelbase,"RegGetValueW") : NULL;
    WCHAR value[12]={0};
    DWORD size=sizeof(value);
    const BOOL found=read_registry && !read_registry(HKEY_CURRENT_USER,L"Control Panel\\Mouse",
        L"DoubleClickSpeed",RRF_RT_REG_SZ,NULL,value,&size);
    SetLastError(error);
    if (found && value[ARRAY_SIZE(value)-1]==0) {
        UINT64 time=0;
        for (const WCHAR *p=value;*p;++p) {
            if (*p<L'0' || *p>L'9') return 500;
            time=time*10+(*p-L'0');
        }
        if (time && time<=UINT_MAX) return (UINT)time;
    }
    return 500;
}
#endif

int GetUserFormatName(UINT format,WCHAR *out,int capacity);
int WINAPI GetClipboardFormatNameW(UINT format,LPWSTR out,int capacity)
{
    return GetUserFormatName(format,out,capacity);
}
int WINAPI GetClipboardFormatNameA(UINT format,LPSTR out,int capacity)
{
    WCHAR wide[GUEST_USER_ATOM_NAME_MAX+1];
    char ansi[4*(GUEST_USER_ATOM_NAME_MAX+1)];
    if (format<0xc000 || format>0xffff) return 0;
    if (capacity<=0 || !out) {
        SetLastError(capacity<=0 ? ERROR_MORE_DATA : ERROR_NOACCESS);
        return 0;
    }
    int chars=GetUserFormatName(format,wide,ARRAY_SIZE(wide));
    if (!chars) return 0;
    int bytes=WideCharToMultiByte(CP_ACP,0,wide,chars,ansi,ARRAY_SIZE(ansi),NULL,NULL);
    if (!bytes) return 0;
    int copied=bytes<capacity ? bytes : capacity-1;
    for (int i=0;i<copied;i++) out[i]=ansi[i];
    out[copied]=0;
    if (bytes>=capacity) {
        SetLastError(ERROR_MORE_DATA);
        return 0;
    }
    return bytes;
}

#ifdef _WIN64
static BOOL extra_window_long(HWND,INT,ULONG_PTR *,UINT,BOOL);
static BOOL dialog_window_long(HWND,INT,ULONG_PTR *,UINT,BOOL);
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
static LONG_PTR dialog_fixture_window_long(HWND,UINT,LONG_PTR,UINT,UINT);
#endif
LONG WINAPI GetWindowLongA(HWND hwnd,INT offset)
{
#ifdef _WIN64
    if (offset>=0) return GetWindowLongW(hwnd,offset);
#endif
    return WindowStyleLong(hwnd,offset,0,FALSE);
}
LONG WINAPI GetWindowLongW(HWND hwnd,INT offset)
{
#ifdef _WIN64
    ULONG_PTR value=0;
    if (offset>=0 && (dialog_window_long(hwnd,offset,&value,sizeof(LONG),FALSE) ||
        extra_window_long(hwnd,offset,&value,sizeof(LONG),FALSE))) return (LONG)value;
#endif
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
    if (offset>=0) return (LONG)dialog_fixture_window_long(hwnd,offset,0,sizeof(LONG),MODELESS_DIALOG_READ);
#endif
    return WindowStyleLong(hwnd,offset,0,FALSE);
}
LONG_PTR WINAPI GetWindowLongPtrA(HWND hwnd,INT offset)
{
#ifdef _WIN64
    if (offset>=0) return GetWindowLongPtrW(hwnd,offset);
#endif
    return WindowStyleLong(hwnd,offset,0,FALSE);
}
LONG_PTR WINAPI GetWindowLongPtrW(HWND hwnd,INT offset)
{
#ifdef _WIN64
    ULONG_PTR value=0;
    if (offset>=0 && (dialog_window_long(hwnd,offset,&value,sizeof(LONG_PTR),FALSE) ||
        extra_window_long(hwnd,offset,&value,sizeof(LONG_PTR),FALSE))) return value;
#endif
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
    if (offset>=0) return dialog_fixture_window_long(hwnd,offset,0,sizeof(LONG_PTR),MODELESS_DIALOG_READ);
#endif
    return WindowStyleLong(hwnd,offset,0,offset==GWLP_WNDPROC ? WINDOW_LONG_READ_PROC_W : WINDOW_LONG_READ);
}
#endif
BOOL WINAPI IsChild(HWND parent,HWND child)
{
    if ((UINT_PTR)parent>UINT32_MAX) return FALSE;
    return GuiRequest(parent,GUI_IS_CHILD_WINDOW,(unsigned)(UINT_PTR)child,NULL);
}
static HWND WIN_GetFullHandle(HWND hwnd)
{
    if ((UINT_PTR)hwnd>>16) return hwnd;
    return (HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_FULL_HANDLE);
}
#include "wine-user32-dialog-group.inc"
#ifdef _WIN64
#include "wine-user32-amd64.inc"
#include "user32-default-case.h"
#endif
INT WINAPI GetDlgCtrlID(HWND hwnd) { return (INT)GetWindowLongPtrW(hwnd,GWLP_ID); }
LONG BuildGuestHwndList(HWND first,ULONG capacity,HWND *buffer,ULONG *size,unsigned mode);

static HWND *snapshot_guest_windows(HWND root,ULONG *length)
{
    ULONG count=128;
    HWND *list;
    for (;;) {
        const ULONG capacity=count;
        list=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*list));
        if (!list) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
        const LONG status=BuildGuestHwndList(root,capacity,list,&count,
            root ? WINDOW_QUERY_DESCENDANT_WINDOWS : WINDOW_QUERY_DESKTOP_WINDOWS);
        if (!status) {
            *length=count ? count-1 : 0; /* exclude the terminating HWND */
            return list;
        }
        HeapFree(GetProcessHeap(),0,list);
        if ((ULONG)status!=0xc0000023 || count<=capacity || count>GUEST_WINDOW_SIBLING_LIMIT) {
            SetLastError(RtlNtStatusToDosError(status));
            return NULL;
        }
    }
}

static BOOL enumerate_guest_windows(HWND root,DWORD tid,WNDENUMPROC proc,LPARAM param)
{
    ULONG count;
    BOOL result=!root;
    if (!proc) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HWND *list=snapshot_guest_windows(root,&count);
    if (!list) return FALSE;
    for (ULONG i=0;i<count;i++) {
        /* Skip windows destroyed by earlier callbacks without clobbering
         * the callback's Win32 last error. New HWNDs cannot join this list. */
        if (tid ? GetWindowThreadProcessId(list[i],NULL)!=tid :
                  !GuiRequest(list[i],GUI_IS_WINDOW,0,NULL)) continue;
        if (!(result=proc(list[i],param))) break;
    }
    HeapFree(GetProcessHeap(),0,list);
    return result;
}

BOOL WINAPI EnumWindows(WNDENUMPROC proc,LPARAM param)
{
    return enumerate_guest_windows(NULL,0,proc,param);
}
BOOL WINAPI EnumThreadWindows(DWORD tid,WNDENUMPROC proc,LPARAM param)
{
    return enumerate_guest_windows(NULL,tid,proc,param);
}
BOOL WINAPI EnumChildWindows(HWND parent,WNDENUMPROC proc,LPARAM param)
{
    return enumerate_guest_windows(parent,0,proc,param);
}

DWORD WINAPI GetGuiResources(HANDLE process,DWORD kind)
{
    DWORD pid=GetProcessId(process);
    if (!pid) return 0;
    if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return 0; }
    if (kind==GR_GDIOBJECTS) {
        DWORD (WINAPI *count)(void)=(void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"),"ExecuteGdiHandleCount");
        if (count) return count();
    }
    if (kind==GR_USEROBJECTS) {
        /* The guest desktop owns the USER window handles. Include hidden
         * windows and descendants, but exclude other processes' HWNDs. */
        ULONG size=0;
        HWND *list=snapshot_guest_windows(GetDesktopWindow(),&size);
        if (!list) return 0;
        DWORD count=0;
        for (ULONG i=0;i<size;i++) {
            DWORD owner=0;
            if (GetWindowThreadProcessId(list[i],&owner) && owner==pid) count++;
        }
        HeapFree(GetProcessHeap(),0,list);
        return count;
    }
    SetLastError(kind>3 ? ERROR_INVALID_PARAMETER : ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
}

static HWND *list_window_children(HWND parent)
{
    const HWND first=GetWindow(parent,GW_CHILD);
    if (!first) return NULL; /* keep GetWindow's first error, if any */
    ULONG count=128;
    HWND *list;
    for (;;) {
        const ULONG capacity=count;
        list=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*list));
        if (!list) return NULL;
        const LONG status=BuildGuestHwndList(first,capacity,list,&count,WINDOW_QUERY_CONTROL_SIBLINGS);
        if (!status) break;
        HeapFree(GetProcessHeap(),0,list);
        if ((ULONG)status!=0xc0000023 || count<=capacity || count>GUEST_WINDOW_SIBLING_LIMIT)
            return NULL;
    }
    /* BuildGuestHwndList uses HWND_BOTTOM. Wine's internal list ends in NULL. */
    list[count-1]=NULL;
    return list;
}
static BOOL child_rect(HWND parent,HWND child,RECT *rect)
{
    if (!GetWindowRect(child,rect)) return FALSE;
    MapWindowPoints(NULL,parent,(POINT *)rect,2);
    return TRUE;
}
#include "wine-child-window-point.inc"
#ifdef _WIN64
HWND WINAPI GetDlgItem(HWND parent,INT id)
{
    HWND *list=list_window_children(parent),item=NULL;
    if (!list) return NULL;
    for (ULONG i=0;list[i];i++) {
        if (GetWindowLongPtrW(list[i],GWLP_ID)==(LONG_PTR)id) {
            item=list[i];
            break;
        }
    }
    HeapFree(GetProcessHeap(),0,list);
    return item;
}
LONG WINAPI SetWindowLongA(HWND hwnd,INT offset,LONG value)
{
#ifdef _WIN64
    if (offset>=0) return SetWindowLongW(hwnd,offset,value);
#endif
    return WindowStyleLong(hwnd,offset,value,TRUE);
}
LONG WINAPI SetWindowLongW(HWND hwnd,INT offset,LONG value)
{
#ifdef _WIN64
    ULONG_PTR bits=(DWORD)value;
    if (offset>=0 && (dialog_window_long(hwnd,offset,&bits,sizeof(LONG),TRUE) ||
        extra_window_long(hwnd,offset,&bits,sizeof(LONG),TRUE))) return (LONG)bits;
#endif
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
    if (offset>=0) return (LONG)dialog_fixture_window_long(hwnd,offset,value,sizeof(LONG),MODELESS_DIALOG_WRITE);
#endif
    return WindowStyleLong(hwnd,offset,value,TRUE);
}
LONG_PTR WINAPI SetWindowLongPtrA(HWND hwnd,INT offset,LONG_PTR value)
{
#ifdef _WIN64
    if (offset>=0) return SetWindowLongPtrW(hwnd,offset,value);
#endif
    return WindowStyleLong(hwnd,offset,value,TRUE);
}
LONG_PTR WINAPI SetWindowLongPtrW(HWND hwnd,INT offset,LONG_PTR value)
{
#ifdef _WIN64
    ULONG_PTR bits=value;
    if (offset>=0 && (dialog_window_long(hwnd,offset,&bits,sizeof(LONG_PTR),TRUE) ||
        extra_window_long(hwnd,offset,&bits,sizeof(LONG_PTR),TRUE))) return bits;
#endif
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
    if (offset>=0) return dialog_fixture_window_long(hwnd,offset,value,sizeof(LONG_PTR),MODELESS_DIALOG_WRITE);
#endif
    return WindowStyleLong(hwnd,offset,value,offset==GWLP_WNDPROC ? WINDOW_LONG_SWAP_PROC_W : WINDOW_LONG_WRITE);
}
#ifdef EXECUTE_USER32_UPDOWN_FIXTURE
LRESULT WINAPI SendMessageW(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    struct {WPARAM w; LPARAM l; WNDPROC proc;} payload={wparam,lparam,NULL};
    if (!GuiRequest(hwnd,GUI_UPDOWN_FIXTURE_SEND,msg,(unsigned *)&payload)) return 0;
    /* No ownership or memory lock is held over an executable guest callback. */
    return CallWindowProcW(payload.proc,hwnd,msg,wparam,lparam);
}
#endif
#ifdef EXECUTE_USER32_NOTIFY_FIXTURE
/* Only the no-hook same-owner Unicode path of Wine's SendMessageW is
 * modeled here. Preserve raw notification arguments and return; the caller
 * owns NMHDR and any extended payload. No message is queued or marshalled. */
LRESULT WINAPI SendMessageW(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    if (msg!=WM_NOTIFY || hwnd==HWND_BROADCAST || hwnd==(HWND)(LONG_PTR)-1) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    const WNDPROC proc=(WNDPROC)WindowStyleLong(hwnd,GWLP_WNDPROC,0,WINDOW_LONG_SEND_NOTIFY_PROC_W);
    /* The validated server query has released the mapping transaction. This
     * owner is the only thread allowed to swap/destroy the exact live HWND.
     * Execute the callback as an ordinary guest call, not under the lease. */
    return proc ? CallWindowProcW(proc,hwnd,msg,wparam,lparam) : 0;
}
#endif
#endif

int WINAPI GetSystemMetrics(int index)
{
    switch (index) {
    /* The desktop has a single monitor at (0,0). Keep the virtual screen
     * in step with the primary display when its host surface resizes. */
    case SM_XVIRTUALSCREEN:
    case SM_YVIRTUALSCREEN: return 0;
    case SM_CMONITORS:
    case SM_SAMEDISPLAYFORMAT: return 1;
    case SM_CXVIRTUALSCREEN:
    case SM_CXSCREEN:
        return GuiRequest(NULL,GUI_SCREEN_DIMENSION,0,NULL);
    case SM_CYVIRTUALSCREEN:
    case SM_CYSCREEN:
        return GuiRequest(NULL,GUI_SCREEN_DIMENSION,1,NULL);
    case SM_CXEDGE:
    case SM_CYEDGE: return 2;
    case SM_CXDOUBLECLK:
    case SM_CYDOUBLECLK: return 4;
    case SM_CXICON:
    case SM_CYICON:
    case SM_CXSMICON:
    case SM_CYSMICON:
    case SM_CXCURSOR:
    case SM_CYCURSOR:
        return GetSystemMetricsForDpi(index,GUEST_DESKTOP_DPI);
    case SM_CXVSCROLL:
    case SM_CYVSCROLL:
    case SM_CXHSCROLL:
    case SM_CYHSCROLL:
    case SM_CXHTHUMB:
    case SM_CYVTHUMB: return 17;
    /* Logical non-client metrics for application layout. The desktop's
     * own caption row also includes space for the resize/drag region. */
    case SM_CXPADDEDBORDER: return GUEST_FRAME_PADDING;
    case SM_CXFRAME:
    case SM_CYFRAME: return GUEST_FRAME_THICKNESS;
    case SM_CYCAPTION: return GUEST_FRAME_CAPTION;
    case SM_CYMENU: return GUEST_FRAME_MENU;
    default: return 0;
    }
}

int WINAPI GetSystemMetricsForDpi(int index,UINT dpi)
{
    if (!dpi || dpi>INT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    switch (index) {
    case SM_XVIRTUALSCREEN:
    case SM_YVIRTUALSCREEN:
    case SM_CXVIRTUALSCREEN:
    case SM_CYVIRTUALSCREEN:
    case SM_CMONITORS:
    case SM_SAMEDISPLAYFORMAT:
    case SM_CXSCREEN:
    case SM_CYSCREEN:
    case SM_CXEDGE:
    case SM_CYEDGE:
    case SM_CXDOUBLECLK:
    case SM_CYDOUBLECLK:
        return GetSystemMetrics(index);
    case SM_CXVSCROLL:
    case SM_CYVSCROLL:
    case SM_CXHSCROLL:
    case SM_CYHSCROLL:
    case SM_CXHTHUMB:
    case SM_CYVTHUMB:
    case SM_CXPADDEDBORDER:
    case SM_CXFRAME:
    case SM_CYFRAME:
    case SM_CYCAPTION:
    case SM_CYMENU:
        return MulDiv(GetSystemMetrics(index),dpi,GUEST_DESKTOP_DPI);
    case SM_CXICON:
    case SM_CYICON:
        return MulDiv(32,dpi,GUEST_DESKTOP_DPI);
    case SM_CXSMICON:
    case SM_CYSMICON:
        return MulDiv(16,dpi,GUEST_DESKTOP_DPI)&~1;
    case SM_CXCURSOR:
    case SM_CYCURSOR: {
        INT size=MulDiv(32,dpi,GUEST_DESKTOP_DPI);
        return size>=64 ? 64 : size>=48 ? 48 : 32;
    }
    default:
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
}

static struct display_menu_item *find_item(HMENU m,UINT id,UINT flags)
{
    struct display_menu *menu=(void *)m;
    unsigned pos=0;
    for(struct display_menu_item *i=menu?menu->first:NULL;i;i=i->next,++pos) {
        if(flags&MF_BYPOSITION){if(id==pos)return i;}
        else {
            if(!i->submenu && id==i->id)return i;
            struct display_menu_item *found=find_item(i->submenu,id,flags);
            if(found)return found;
        }
    }
    return NULL;
}
static HMENU lookup_system_menu(HWND hwnd)
{
    unsigned words[2]={0};
    if (!GuiRequest(hwnd,GUI_SYSTEM_MENU,0,words)) return NULL;
    return (HMENU)(UINT_PTR)(((UINT64)words[1]<<32)|words[0]);
}

static BOOL publish_system_menu(struct display_menu *menu)
{
    if (!menu->system_owner) return TRUE;
    const UINT64 handle=(UINT_PTR)menu;
    unsigned words[]={(unsigned)handle,(unsigned)(handle>>32)};
    return GuiRequest(menu->system_owner,GUI_SYSTEM_MENU,1,words);
}

static void clear_system_menu(struct display_menu *menu)
{
    if (menu->system_owner) {
        GuiRequest(menu->system_owner,GUI_SYSTEM_MENU,2,NULL);
        menu->system_owner=NULL;
    }
}

HMENU WINAPI GetSystemMenu(HWND hwnd,BOOL revert)
{
    if (GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId() ||
        IsWindowInDestroy(hwnd) || !(GetWindowLongW(hwnd,GWL_STYLE)&WS_SYSMENU)) return NULL;
    HMENU menu=lookup_system_menu(hwnd);
    if (revert && menu) {
        DestroyMenu(menu);
        menu=NULL;
    }
    if (!menu) {
        const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
        const UINT maximize=(style&WS_MAXIMIZEBOX) ? 0 : MF_GRAYED;
        menu=CreatePopupMenu();
        if (!menu) return NULL;
        if (!AppendMenuW(menu,maximize,SC_RESTORE,L"&Restore") ||
            !AppendMenuW(menu,MF_GRAYED,SC_MOVE,L"&Move") ||
            !AppendMenuW(menu,MF_GRAYED,SC_SIZE,L"&Size") ||
            !AppendMenuW(menu,(style&WS_MINIMIZEBOX) ? 0 : MF_GRAYED,SC_MINIMIZE,L"Mi&nimize") ||
            !AppendMenuW(menu,maximize,SC_MAXIMIZE,L"Ma&ximize") ||
            !AppendMenuW(menu,MF_SEPARATOR,0,NULL) ||
            !AppendMenuW(menu,0,SC_CLOSE,L"&Close")) {
            DestroyMenu(menu);
            return NULL;
        }
        struct display_menu *system=(struct display_menu *)menu;
        system->system_owner=hwnd;
        if (!publish_system_menu(system)) {
            system->system_owner=NULL;
            DestroyMenu(menu);
            return NULL;
        }
    }
    return revert ? NULL : menu;
}

BOOL WINAPI RemoveMenu(HMENU handle,UINT item,UINT flags)
{
    if (!handle || !HeapValidate(GetProcessHeap(),0,handle)) return FALSE;
    struct display_menu *menu=(void *)handle;
    struct display_menu_item **link=&menu->first,*previous=NULL;
    UINT position=0;
    while (*link) {
        struct display_menu_item *entry=*link;
        if ((flags&MF_BYPOSITION) ? position==item : (!entry->submenu && entry->id==item)) {
            *link=entry->next;
            if (entry==menu->last) menu->last=previous;
            if (entry->replacement_text) HeapFree(GetProcessHeap(),0,entry->replacement_text);
            HeapFree(GetProcessHeap(),0,entry);
            publish_system_menu(menu);
            return TRUE;
        }
        if (!(flags&MF_BYPOSITION) && entry->submenu && RemoveMenu(entry->submenu,item,flags)) {
            publish_system_menu(menu);
            return TRUE;
        }
        previous=entry;
        link=&entry->next;
        position++;
    }
    return FALSE;
}
#ifdef _WIN64
static BOOL change_hot_key(HWND hwnd,int id,unsigned *key)
{
    const DWORD error=GuiRequest(hwnd,GUI_HOT_KEY,(unsigned)id,key);
    if (error) SetLastError(error);
    return !error;
}
BOOL WINAPI RegisterHotKey(HWND hwnd,int id,UINT modifiers,UINT key)
{
    unsigned args[2]={modifiers,key};
    return change_hot_key(hwnd,id,args);
}
BOOL WINAPI UnregisterHotKey(HWND hwnd,int id)
{
    return change_hot_key(hwnd,id,NULL);
}
#endif

UINT WINAPI GetMenuItemID(HMENU menu, INT position)
{
    if (position < 0) return (UINT)-1;
    const struct display_menu_item *item=find_item(menu,(UINT)position,MF_BYPOSITION);
    return item && !item->submenu ? item->id : (UINT)-1;
}

DWORD WINAPI CheckMenuItem(HMENU m,UINT id,UINT flags) {
    struct display_menu_item *i=find_item(m,id,flags);if(!i)return -1;
    UINT old=i->flags&MF_CHECKED;
    if (old!=(flags&MF_CHECKED)) {
        i->flags=(i->flags&~MF_CHECKED)|(flags&MF_CHECKED);
        GuiRequest(NULL,GUI_MENU_ITEM_STATE,i->flags,(unsigned *)i);
        publish_system_menu((struct display_menu *)m);
    }
    return old;
}
BOOL WINAPI EnableMenuItem(HMENU m,UINT id,UINT flags) {
    struct display_menu_item *i=find_item(m,id,flags);if(!i)return -1;
    UINT old=i->flags&3;
    if (old!=(flags&3)) {
        i->flags=(i->flags&~3)|(flags&3);
        GuiRequest(NULL,GUI_MENU_ITEM_STATE,i->flags,(unsigned *)i);
        publish_system_menu((struct display_menu *)m);
    }
    return old;
}

static void set_class_icons(ATOM atom,HICON small,HICON large)
{
    UINT64 a=(UINT_PTR)small,b=(UINT_PTR)large;
    unsigned fields[]={(unsigned)a,(unsigned)(a>>32),(unsigned)b,(unsigned)(b>>32)};
    GuiRequest(NULL,GUI_CLASS_ICON,atom,fields);
}
#ifdef _WIN64
static UINT cursor_shape(HCURSOR);
#endif
static void set_class_cursor(ATOM atom,HCURSOR cursor)
{
#ifdef _WIN64
    UINT shape=cursor_shape(cursor);
#else
    UINT shape=IS_INTRESOURCE(cursor) ? (UINT_PTR)cursor : 0;
#endif
    GuiRequest(NULL,GUI_CLASS_CURSOR,atom,&shape);
}
static ATOM register_window_class(LPCWSTR name,WNDPROC proc,HICON small,HICON large,BOOL ansi)
{
    ATOM atom=ansi ? RegisterDisplayClassAnsi(name,proc) : RegisterDisplayClass(name,proc);
    if (atom && (small || large)) set_class_icons(atom,small,large);
    return atom;
}
#include "user32-class-resources.h"

#define wcsicmp(a,b) (CompareStringOrdinal(a,-1,b,-1,TRUE)-CSTR_EQUAL)
#include "wine-control-classes.inc"
#undef wcsicmp

static void load_control_class(LPCWSTR name)
{
    if (IS_INTRESOURCE(name) || !is_comctl32_class(name) || find_class_resources(name)) return;
    HMODULE module=GetModuleHandleW(L"comctl32.dll");
    if (!module) module=LoadLibraryW(L"comctl32.dll");
    if (module) {
        BOOLEAN (WINAPI *register_name)(LPCWSTR)=(void *)GetProcAddress(module,"RegisterClassNameW");
        if (register_name) register_name(name);
    }
}

BOOL WINAPI UnregisterClassW(LPCWSTR name,HINSTANCE instance)
{
    const struct guest_class_resources *res=find_class_resources(name);
    HINSTANCE owner=res ? read_class_info(res).hInstance : NULL;
    if (!res || (instance && owner && owner!=instance)) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    DWORD error=GuiRequest(NULL,GUI_UNREGISTER_CLASS,res->atom,NULL);
    if (error) {
        SetLastError(error);
        return FALSE;
    }
    lock_class_resources();
    struct guest_class_resources **link=&class_resource_list;
    while (*link && *link!=res) link=&(*link)->next;
    /* Readers can retain class-owned names across callbacks. */
    HICON small=*link ? (*link)->implicit_icon : NULL;
    if (*link) *link=(*link)->next;
    unlock_class_resources();
    if (small) DestroyIcon(small);
    return TRUE;
}

#ifdef _WIN64
#include "user32-process-layout.h"
#endif
static BOOL valid_window_extra(INT size)
{
    return (UINT)size<=4096; /* Wine server/class.c create_class limit */
}
static ATOM register_class(const WNDCLASSEXW *wc,BOOL ansi)
{
    struct guest_class_resources *res=allocate_class_resources(wc);
    if (!res) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    const ATOM atom=register_window_class(wc->lpszClassName,wc->lpfnWndProc,wc->hIconSm,wc->hIcon,ansi);
    if (atom) {
        remember_class_resources(res,atom);
        if (wc->hCursor) set_class_cursor(atom,wc->hCursor);
    }
    else {
        HeapFree(GetProcessHeap(),0,res);
        if (find_class_resources(wc->lpszClassName)) SetLastError(ERROR_CLASS_ALREADY_EXISTS);
    }
    return atom;
}
static ATOM WINAPI register_class_ex_w(const WNDCLASSEXW *wc)
{
#ifdef _WIN64
    DWORD layout;
    GetProcessDefaultLayout(&layout);
#endif
    if (!wc || wc->cbSize!=sizeof(*wc) || !wc->lpszClassName || !wc->lpfnWndProc || wc->cbClsExtra || !valid_window_extra(wc->cbWndExtra)) return 0;
    return register_class(wc,FALSE);
}
#ifdef _WIN64
/* Stock shared cursor objects have no guest memory payload. The browser
 * resolves the supported system cursor IDs to its native cursor shapes. */
#define SYSTEM_CURSOR_TAG UINT64_C(0x455843550000)

static UINT system_cursor_id(HCURSOR cursor)
{
    const UINT_PTR handle=(UINT_PTR)cursor;
    if ((handle&~UINT64_C(0xffff))!=SYSTEM_CURSOR_TAG) return 0;
    const UINT id=LOWORD(handle);
    switch (id) {
    case 32512: case 32513: case 32514: case 32515: /* arrow, text, wait, cross */
    case 32642: case 32643: case 32644: case 32645: case 32646: /* resize and move */
    case 32648: case 32649: case 32650: case 32651: /* no, link, progress, help */
        return id;
    }
    return 0;
}

#include "user32-cursor.h"
HCURSOR WINAPI LoadCursorW(HINSTANCE module,LPCWSTR name)
{
    if (module) return LoadImageW(module,name,IMAGE_CURSOR,0,0,LR_SHARED|LR_DEFAULTSIZE);
    if (!IS_INTRESOURCE(name)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    HCURSOR cursor=(HCURSOR)(UINT_PTR)(SYSTEM_CURSOR_TAG|(UINT_PTR)name);
    if (system_cursor_id(cursor)) return cursor;
    SetLastError(ERROR_RESOURCE_NAME_NOT_FOUND);
    return NULL;
}

HCURSOR WINAPI SetCursor(HCURSOR cursor)
{
    const UINT id=cursor_shape(cursor);
    if (cursor && !id) {
        SetLastError(ERROR_INVALID_CURSOR_HANDLE);
        return NULL;
    }
    const UINT previous=GuiRequest(NULL,GUI_SET_CURSOR_SHAPE,id,NULL);
    if (previous==UINT_MAX) { SetLastError(ERROR_INVALID_CURSOR_HANDLE);return NULL; }
    return cursor_handle(previous);
}

HCURSOR WINAPI GetCursor(void)
{
    const UINT id=GuiRequest(NULL,GUI_SET_CURSOR_SHAPE,UINT_MAX,NULL);
    return cursor_handle(id);
}

BOOL WINAPI DestroyCursor(HCURSOR cursor)
{
    UINT shape=cursor_shape(cursor);
    return shape>0xffff ? destroy_cursor(shape) : shape && cursor!=GetCursor();
}

ATOM WINAPI RegisterClassExW(const WNDCLASSEXW *wc)
{
    if (!wc || wc->cbSize!=sizeof(*wc) || !wc->lpszClassName || !wc->lpfnWndProc) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    /* The ordinary server registers process-local class names and WndProcs.
     * Its compact raster redraws the client on resize along either axis. */
    const UINT cursor=cursor_shape(wc->hCursor);
    if ((wc->style&~(CS_HREDRAW|CS_VREDRAW|CS_DBLCLKS|CS_OWNDC)) || wc->cbClsExtra || !valid_window_extra(wc->cbWndExtra) ||
        (wc->hCursor && !cursor)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    return register_class_ex_w(wc);
}
#else
ATOM WINAPI RegisterClassExW(const WNDCLASSEXW *wc) { return register_class_ex_w(wc); }
#endif
ATOM WINAPI RegisterClassExA(const WNDCLASSEXA *wc)
{
    WCHAR name[256];
    if (!wc || wc->cbSize!=sizeof(*wc) || !wc->lpfnWndProc || wc->cbClsExtra || !valid_window_extra(wc->cbWndExtra) ||
        !MultiByteToWideChar(CP_ACP,0,wc->lpszClassName,-1,name,ARRAY_SIZE(name))) return 0;
    WNDCLASSEXW wide={sizeof(wide),wc->style,wc->lpfnWndProc,wc->cbClsExtra,wc->cbWndExtra,
        wc->hInstance,wc->hIcon,wc->hCursor,wc->hbrBackground,(LPCWSTR)wc->lpszMenuName,name,wc->hIconSm};
    if (IS_INTRESOURCE(wc->lpszMenuName)) return register_class(&wide,TRUE);
    INT count=MultiByteToWideChar(CP_ACP,0,wc->lpszMenuName,-1,NULL,0);
    if (count<=0 || count>32768) return 0;
    WCHAR *menu=HeapAlloc(GetProcessHeap(),0,count*sizeof(WCHAR));
    if (!menu) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    wide.lpszMenuName=menu;
    const ATOM atom=MultiByteToWideChar(CP_ACP,0,wc->lpszMenuName,-1,menu,count) ? register_class(&wide,TRUE) : 0;
    HeapFree(GetProcessHeap(),0,menu);
    return atom;
}
#include "user32-icon-pixels.h"
#include "user32-draw-icon.h"
static WNDPROC window_procedure(HWND hwnd);
#include "wine-user32-ansi-types.inc"
#include "user32-hooks.h"
/* A hidden top-level window can be active without being shown. Complete
 * activation outside the queue, then recheck the HWND after WM_ACTIVATE. */
static BOOL commit_window_focus(HWND hwnd,unsigned reply[4])
{
    if (!GuiRequest(hwnd,GUI_CHANGE_FOCUS,FOCUS_COMMIT,reply)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (reply[3]) {
        HWND top=(HWND)(UINT_PTR)reply[3];
        SetActiveWindow(top);
        if (!IsWindow(hwnd) || GetActiveWindow()!=top) return FALSE;
        if (!GuiRequest(hwnd,GUI_CHANGE_FOCUS,FOCUS_COMMIT,reply)) return FALSE;
    }
    if (reply[0]) SetLastError(reply[0]);
    return reply[2]!=0;
}
#ifdef _WIN64
#include "user32-gesture.h"
#include "user32-display-config.h"

/* The queue commits the change before either notification. Run the sent
 * messages on the GUI thread, including the local window procedure hooks.
 * WM_KILLFOCUS can synchronously destroy or redirect the new focus. */
static void notify_focus(HWND hwnd,UINT stage,HWND other)
{
    unsigned reply[4];
    if (!hwnd || !GuiRequest(hwnd,GUI_CHANGE_FOCUS,stage,reply)) return;
    WNDPROC proc=(WNDPROC)((UINT64)reply[1]<<32|reply[0]);
    if (proc) send_hooked_window_message(proc,hwnd,
        stage==FOCUS_NOTIFY_CURRENT ? WM_SETFOCUS : WM_KILLFOCUS,(WPARAM)other,0);
}

HWND WINAPI SetFocus(HWND hwnd)
{
    unsigned reply[4];
    if (!commit_window_focus(hwnd,reply)) return NULL;
    HWND previous=(HWND)(UINT_PTR)reply[1];
    if (previous!=hwnd) {
        notify_focus(previous,FOCUS_NOTIFY_PREVIOUS,hwnd);
        notify_focus(hwnd,FOCUS_NOTIFY_CURRENT,previous);
    }
    return previous;
}

#endif

DWORD WINAPI GetQueueStatus(UINT flags)
{
    unsigned result[4];
    /* Wine also accepts the internal QS_SMRESULT bit. */
    if (flags&~(QS_ALLINPUT|QS_ALLPOSTMESSAGE|0x8000)) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    return GuiRequest(NULL,GUI_QUERY_MESSAGE_QUEUE,flags,result) ? result[0] : 0;
}

BOOL WINAPI GetInputState(void)
{
    unsigned result[4];
    return GuiRequest(NULL,GUI_QUERY_MESSAGE_QUEUE,0,result) ? result[1] : 0;
}

BOOL WINAPI IsGUIThread(BOOL convert)
{
    unsigned result[4];
    return GuiRequest(NULL,GUI_QUERY_GUI_THREAD,!!convert,result) && result[0];
}

/* Wine win32u/message.c NtUserWaitMessage waits for new queue input.
 * Do not consume the message or wake repeatedly on an already peeked item. */
BOOL WINAPI WaitMessage(void)
{
    return MsgWaitForMultipleObjectsEx(0,NULL,INFINITE,QS_ALLINPUT,0)!=WAIT_FAILED;
}

DWORD WINAPI MsgWaitForMultipleObjectsEx(DWORD count,const HANDLE *handles,DWORD timeout,DWORD mask,DWORD flags)
{
    if (count>=MAXIMUM_WAIT_OBJECTS || (count && !handles) ||
        (flags&~(MWMO_WAITALL|MWMO_ALERTABLE|MWMO_INPUTAVAILABLE))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    unsigned words[3+MAXIMUM_WAIT_OBJECTS-1];
    words[0]=timeout;
    words[1]=mask;
    words[2]=flags;
    for (DWORD i=0;i<count;i++) {
        UINT_PTR handle=(UINT_PTR)handles[i];
        if (handle==(UINT_PTR)(INT_PTR)(LONG)STD_INPUT_HANDLE ||
            handle==(UINT_PTR)(INT_PTR)(LONG)STD_OUTPUT_HANDLE ||
            handle==(UINT_PTR)(INT_PTR)(LONG)STD_ERROR_HANDLE)
            handle=(UINT_PTR)GetStdHandle((DWORD)handle);
        if (handle>UINT32_MAX) {
            SetLastError(ERROR_INVALID_HANDLE);
            return WAIT_FAILED;
        }
        words[3+i]=handle;
    }
    const unsigned status=GuiRequest(NULL,GUI_WAIT_MESSAGE_OBJECTS,count,words);
    if (status<0x80000000) return status;
    SetLastError(RtlNtStatusToDosError(status));
    return WAIT_FAILED;
}

DWORD WINAPI WaitForInputIdle(HANDLE process,DWORD timeout)
{
    const DWORD error=GetLastError();
    const ULONGLONG start=GetTickCount64();
    DWORD remaining=timeout;
    for (;;) {
        unsigned status=GuiRequest((HWND)process,GUI_WAIT_INPUT_IDLE,remaining,NULL);
        if (status==WAIT_OBJECT_0 || status==WAIT_OBJECT_0+1) return 0;
        if (status==WAIT_TIMEOUT) return WAIT_TIMEOUT;
        if (status!=WAIT_OBJECT_0+2) {
            if (status==0xc000010a) SetLastError(error); /* already terminated */
            else SetLastError(status>=0xc0000000 ? RtlNtStatusToDosError(status) : status);
            return WAIT_FAILED;
        }
        MSG msg;
        PeekMessageW(&msg,NULL,0,0,PM_QS_SENDMESSAGE);
        if (timeout!=INFINITE) {
            const ULONGLONG elapsed=GetTickCount64()-start;
            if (elapsed>=timeout) return WAIT_TIMEOUT;
            remaining=timeout-(DWORD)elapsed;
        }
    }
}

#include "user32-layered-window.h"
BOOL WINAPI GetLayeredWindowAttributes(HWND hwnd,COLORREF *key,BYTE *alpha,DWORD *flags)
{
    unsigned result[4];
    if (!GuiRequest(hwnd,GUI_GET_LAYERED_ATTRIBUTES,0,result)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (key) *key=result[0];
    if (alpha) *alpha=result[1];
    if (flags) *flags=result[2];
    return TRUE;
}

BOOL WINAPI SetLayeredWindowAttributes(HWND hwnd,COLORREF key,BYTE alpha,DWORD flags)
{
    unsigned result[4];
    (void)key;
    if (flags!=LWA_ALPHA) {
        SetLastError(flags&LWA_COLORKEY ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GuiRequest(hwnd,GUI_SET_LAYERED_ALPHA,alpha,result)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (result[0]) {
        SetLastError(result[0]);
        return FALSE;
    }
    return TRUE;
}

int WINAPI SetWindowRgn(HWND hwnd,HRGN region,BOOL redraw)
{
    /* Wine serializes a GDI region as normalized RECT bands. A single
     * zero rectangle represents an empty region, zero bands removes it. */
    unsigned empty_region[5]={1,0,0,0,0};
    unsigned *payload=empty_region;
    RGNDATA *data=NULL;
    if (region) {
        const DWORD size=GetRegionData(region,0,NULL);
        if (!size) return 0;
        if (size>FIELD_OFFSET(RGNDATA,Buffer)+GUEST_WINDOW_REGION_LIMIT*sizeof(RECT)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0;
        }
        data=HeapAlloc(GetProcessHeap(),0,size);
        if (!data) return 0;
        if (!GetRegionData(region,size,data)) {
            HeapFree(GetProcessHeap(),0,data);
            return 0;
        }
        if (data->rdh.nCount) {
            payload=(unsigned *)data->Buffer-1;
            payload[0]=data->rdh.nCount;
        }
    } else empty_region[0]=0;
    const unsigned status=GuiRequest(hwnd,GUI_SET_WINDOW_REGION,!!redraw,payload);
    if (data) HeapFree(GetProcessHeap(),0,data);
    if (status) {
        SetLastError(status);
        return 0;
    }
    if (region) DeleteObject(region);
    return TRUE;
}
int WINAPI GetWindowRgn(HWND hwnd,HRGN region)
{
    if (!region) { SetLastError(ERROR_INVALID_HANDLE); return ERROR; }
    RGNDATA *data=HeapAlloc(GetProcessHeap(),0,FIELD_OFFSET(RGNDATA,Buffer)+GUEST_WINDOW_REGION_LIMIT*sizeof(RECT));
    if (!data) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return ERROR; }
    unsigned *payload=(unsigned *)data->Buffer-1;
    DWORD status=GuiRequest(hwnd,GUI_GET_WINDOW_REGION,0,payload);
    int kind=ERROR;
    if (status) SetLastError(status);
    else if (*payload) {
        DWORD count=*payload;
        RECT *rects=(RECT *)data->Buffer;
        if (count==1) {
            if (SetRectRgn(region,rects->left,rects->top,rects->right,rects->bottom))
                kind=IsRectEmpty(rects) ? NULLREGION : SIMPLEREGION;
        } else {
            RECT bounds=rects[0];
            for (DWORD i=1;i<count;i++) UnionRect(&bounds,&bounds,rects+i);
            data->rdh=(RGNDATAHEADER){sizeof(data->rdh),RDH_RECTANGLES,count,count*sizeof(RECT),bounds};
            HRGN source=ExtCreateRegion(NULL,FIELD_OFFSET(RGNDATA,Buffer)+count*sizeof(RECT),data);
            if (source) {
                kind=CombineRgn(region,source,NULL,RGN_COPY);
                DeleteObject(source);
            }
        }
    }
    HeapFree(GetProcessHeap(),0,data);
    return kind;
}
static BOOL register_icon_pixels(const BYTE *pixels,DWORD size,const BYTE *entry,HICON icon,BOOL owned);
#ifdef _WIN64
#include "user32-cursor-file.h"
#endif
#include "user32-icon-info.h"

static BOOL register_icon_pixels(const BYTE *pixels,DWORD size,const BYTE *entry,HICON icon,BOOL owned)
{
    if (!pixels || size<8) return FALSE;
    UINT w,h,bytes=size;
    BOOL planes=icon_dib_dimensions(pixels,size,&w,&h);
    BYTE *preview=NULL,header[8];
    format_copy(header,entry,8);
    /* Only the browser's presentation ICO needs byte-sized dimensions. */
    if (planes && (w>256 || h>256)) {
        UINT edge=w>h ? w : h;
        UINT cx=(UINT64)w*256/edge,cy=(UINT64)h*256/edge;
        header[0]=cx ? cx : 1;
        header[1]=cy ? cy : 1;
        preview=normalize_icon_dib(pixels,size,icon_dimension(header[0]),icon_dimension(header[1]),0,&bytes);
        if (!preview) return FALSE;
    }
    const UINT64 bits=(UINT_PTR)(preview ? preview : pixels),handle=(UINT_PTR)icon;
    unsigned fields[]={(unsigned)handle,(unsigned)(handle>>32),(unsigned)bits,(unsigned)(bits>>32),bytes,0,0};
    format_copy(fields+5,header,8);
    BOOL registered=GuiRequest(NULL,GUI_ICON_RESOURCE,owned,fields);
    if (preview) HeapFree(GetProcessHeap(),0,preview);
    if (registered && planes) remember_compact_icon(icon,entry,pixels,size);
    return registered;
}

static BOOL register_icon_image(HINSTANCE module,HRSRC image,const BYTE *entry,HICON icon,BOOL owned,
                                UINT width,UINT height)
{
    const BYTE *bits=LockResource(LoadResource(module,image));
    const DWORD size=SizeofResource(module,image);
    if (!bits || size<8) return FALSE;
    BITMAPINFOHEADER hdr;
    if (size>=sizeof(hdr)) {
        format_copy(&hdr,bits,sizeof(hdr));
        if (hdr.biSize==sizeof(hdr) && hdr.biCompression==BI_RGB) {
            UINT length,w,h;
            const BYTE normalized[8]={(BYTE)width,(BYTE)height,0,0,1,0,32,0};
            if (icon_dib_dimensions(bits,size,&w,&h) && w==width && h==height)
                return register_icon_pixels(bits,size,normalized,icon,owned);
            BYTE *dib=normalize_icon_dib(bits,size,width,height,0,&length);
            if (!dib) return FALSE;
            BOOL result=register_icon_pixels(dib,length,normalized,icon,owned);
            HeapFree(GetProcessHeap(),0,dib);
            return result;
        }
    }
    return register_icon_pixels(bits,size,entry,icon,owned);
}

struct shared_icon {
    struct shared_icon *next;
    HRSRC group;
    INT width,height;
};
static struct shared_icon *shared_icons;
static RTL_CRITICAL_SECTION shared_icons_lock={.LockCount=-1};

/* Wine user32/cursoricon.c finds the closest size, then the closest depth
 * among entries with the same horizontal and vertical differences. */
static HICON load_group_icon(HINSTANCE module,HRSRC group,INT width,INT height,UINT flags)
{
    if (!group) return NULL;
    const BYTE *dir=LockResource(LoadResource(module,group));
    const DWORD size=SizeofResource(module,group);
    if (!dir || size<20 || *(const WORD *)dir || *(const WORD *)(dir+2)!=1) return NULL;
    const UINT count=*(const WORD *)(dir+4);
    if (!count || count>(size-6)/14) return NULL;
    if (flags&LR_DEFAULTSIZE) {
        if (!width) width=GetSystemMetrics(SM_CXICON);
        if (!height) height=GetSystemMetrics(SM_CYICON);
    }
    const BOOL owned=!(flags&LR_SHARED);
    if (!owned) {
        EnterCriticalSection(&shared_icons_lock);
        for (struct shared_icon *it=shared_icons;it;it=it->next) {
            if (it->group==group && (!width || it->width==width) && (!height || it->height==height)) {
                LeaveCriticalSection(&shared_icons_lock);
                return (HICON)it;
            }
        }
    }
    if (!width && !height) {
        width=icon_dimension(dir[6]);
        height=icon_dimension(dir[7]);
    }
    const BYTE *best=NULL;
    UINT dx=0,dy=0,depth_diff=0;
    for (UINT i=0;i<count;i++) {
        const BYTE *entry=dir+6+i*14;
        INT x=width-(INT)icon_dimension(entry[0]),y=height-(INT)icon_dimension(entry[1]);
        UINT ax=x<0 ? -x : x,ay=y<0 ? -y : y;
        const UINT bits=*(const WORD *)(entry+6);
        const UINT difference=bits<=32 ? 32-bits : bits-32;
        if (best && ax+ay>=dx+dy && (ax!=dx || ay!=dy || difference>=depth_diff)) continue;
        dx=ax;
        dy=ay;
        depth_diff=difference;
        best=entry;
    }
    if (!width) width=icon_dimension(best[0]);
    if (!height) height=icon_dimension(best[1]);
    HRSRC image=FindResourceW(module,MAKEINTRESOURCEW(*(const WORD *)(best+12)),MAKEINTRESOURCEW(3));
    HICON icon=image ? HeapAlloc(GetProcessHeap(),0,owned ? 1 : sizeof(struct shared_icon)) : NULL;
    if (icon && !register_icon_image(module,image,best,icon,owned,width,height)) {
        HeapFree(GetProcessHeap(),0,icon);
        icon=NULL;
    }
    if (!owned) {
        if (icon) {
            struct shared_icon *item=(struct shared_icon *)icon;
            *item=(struct shared_icon){shared_icons,group,width,height};
            shared_icons=item;
        }
        LeaveCriticalSection(&shared_icons_lock);
    }
    return icon;
}

HICON WINAPI LoadIconW(HINSTANCE mod,LPCWSTR name)
{
    return mod ? load_group_icon(mod,FindResourceW(mod,name,MAKEINTRESOURCEW(14)),0,0,LR_SHARED|LR_DEFAULTSIZE) : (HICON)name;
}
HICON WINAPI LoadIconA(HINSTANCE mod,LPCSTR name)
{
    return mod ? load_group_icon(mod,FindResourceA(mod,name,MAKEINTRESOURCEA(14)),0,0,LR_SHARED|LR_DEFAULTSIZE) : (HICON)name;
}
#include "user32-bitmap.h"
HANDLE WINAPI LoadImageW(HINSTANCE module,LPCWSTR name,UINT type,INT width,INT height,UINT flags)
{
    if (type==IMAGE_BITMAP) return load_bitmap(module,name,width,height,flags);
#ifdef _WIN64
    if (type==IMAGE_CURSOR) return load_cursor_image(module,name,width,height,flags);
#else
    if (!module && type==IMAGE_CURSOR && !width && !height &&
        (flags&LR_SHARED) && !(flags&~(LR_SHARED|LR_DEFAULTSIZE)))
        return LoadCursorW(NULL,name);
#endif
    if (!module || type!=IMAGE_ICON || width<0 || height<0 ||
        (flags&~(LR_SHARED|LR_DEFAULTSIZE))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    HRSRC group=FindResourceW(module,name,MAKEINTRESOURCEW(14));
    return load_group_icon(module,group,width,height,flags);
}
BOOL WINAPI DestroyIcon(HICON icon)
{
#ifdef _WIN64
    if (cursor_shape((HCURSOR)icon)) return DestroyCursor((HCURSOR)icon);
#endif
    if (!icon) return FALSE;
    const UINT64 handle=(UINT_PTR)icon;
    unsigned words[]={(unsigned)handle,(unsigned)(handle>>32)};
    const unsigned kind=GuiRequest(NULL,GUI_ICON_DESTROY,0,words);
    if (kind==2) {
        forget_compact_icon(icon);
        return HeapFree(GetProcessHeap(),0,icon);
    }
    return kind==1;
}

HANDLE WINAPI CopyImage(HANDLE image,UINT type,INT width,INT height,UINT flags)
{
    /* Wine makes an independent icon even with LR_COPYRETURNORG. A size
     * change scales both the color DIB and its monochrome AND plane. */
    if (type!=IMAGE_ICON || (flags&~(LR_COPYRETURNORG|LR_COPYDELETEORG|LR_DEFAULTSIZE))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (width<0 || height<0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    UINT size;
    BYTE *buffer=copy_compact_icon(image,&size);
    if (!buffer) return NULL;
    UINT w,h;
    if (size<22 || !icon_dib_dimensions(buffer+22,size-22,&w,&h)) {
        HeapFree(GetProcessHeap(),0,buffer);
        SetLastError(ERROR_INVALID_CURSOR_HANDLE);
        return NULL;
    }
    if (!width) width=(flags&LR_DEFAULTSIZE) ? 32 : w;
    if (!height) height=(flags&LR_DEFAULTSIZE) ? 32 : h;
    HICON copy=NULL;
    if (width==w && height==h) {
        copy=HeapAlloc(GetProcessHeap(),0,1);
        if (copy && !register_icon_pixels(buffer+22,size-22,buffer+6,copy,TRUE)) {
            HeapFree(GetProcessHeap(),0,copy);
            copy=NULL;
        }
    } else copy=CreateIconFromResourceEx(buffer+22,size-22,TRUE,0x30000,width,height,0);
    HeapFree(GetProcessHeap(),0,buffer);
    if (copy && (flags&LR_COPYDELETEORG)) DestroyIcon(image);
    return copy;
}
INT WINAPI ShowCursor(BOOL show)
{
    return (INT)GuiRequest(NULL,GUI_SHOW_CURSOR,!!show,NULL);
}

/* Get the foreground cursor position, handle and display count in one
 * broker reply, as in Wine win32u/input.c NtUserGetCursorInfo. */
BOOL WINAPI GetCursorInfo(CURSORINFO *info)
{
    if (!info || info->cbSize!=sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    unsigned words[4];
    if (!GuiRequest(NULL,GUI_CURSOR_POSITION,1,words)) return FALSE;
    info->ptScreenPos=(POINT){words[0],words[1]};
#ifdef _WIN64
    info->hCursor=cursor_handle(words[2]);
#else
    /* A WOW64 resource cursor can also be a guest HRSRC. */
    info->hCursor=GetCursor();
#endif
    info->flags=words[3] ? CURSOR_SHOWING : 0;
    return TRUE;
}

BOOL WINAPI GetCursorPos(POINT *point)
{
    unsigned words[4];
    if (!point || !GuiRequest(NULL,GUI_CURSOR_POSITION,0,words)) return FALSE;
    point->x=words[0]; point->y=words[1]; return TRUE;
}
BOOL WINAPI ClipCursor(const RECT *rect)
{
    if (rect && (rect->left>rect->right || rect->top>rect->bottom)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return GuiRequest(NULL,GUI_CURSOR_POSITION,rect ? 2 : 3,(unsigned *)rect);
}
BOOL WINAPI GetClipCursor(RECT *rect)
{
    if (!rect) { SetLastError(ERROR_NOACCESS); return FALSE; }
    return GuiRequest(NULL,GUI_CURSOR_POSITION,4,(unsigned *)rect);
}
BOOL WINAPI SetCursorPos(int x,int y)
{
    unsigned args[]={(unsigned)x,(unsigned)y};
    return GuiRequest(NULL,GUI_CURSOR_POSITION,5,args);
}
/* Wine win32u/input.c installs client tracking against the current pointer
 * window. The broker sees the accepted pointer motion for browser surfaces. */
BOOL WINAPI TrackMouseEvent(TRACKMOUSEEVENT *info)
{
    if (!info || info->cbSize!=sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const UINT flags=info->dwFlags&TME_QUERY ? TME_QUERY : info->dwFlags;
    if (flags!=TME_QUERY && (UINT_PTR)info->hwndTrack>UINT32_MAX) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    unsigned words[]={flags,(unsigned)(UINT_PTR)info->hwndTrack,info->dwHoverTime};
    const DWORD status=GuiRequest(flags==TME_QUERY ? NULL : info->hwndTrack,GUI_TRACK_MOUSE,flags,words);
    if (status) {
        SetLastError(status);
        return FALSE;
    }
    if (flags==TME_QUERY) {
        info->dwFlags=words[0];
        info->hwndTrack=(HWND)(UINT_PTR)words[1];
        info->dwHoverTime=words[2];
    }
    return TRUE;
}
BOOL WINAPI AppendMenuA(HMENU menu,UINT flags,UINT_PTR id,LPCSTR text)
{
    if(!text || flags&(MF_BITMAP|MF_OWNERDRAW))return AppendMenuW(menu,flags,id,NULL);
    int length=MultiByteToWideChar(CP_ACP,0,text,-1,NULL,0);
    if(!length)return FALSE;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,length*sizeof(WCHAR));
    if(!wide)return FALSE;
    BOOL ok=MultiByteToWideChar(CP_ACP,0,text,-1,wide,length) && AppendMenuW(menu,flags,id,wide);
    HeapFree(GetProcessHeap(),0,wide);return ok;
}
HMENU WINAPI CreateMenu(void) { return NtUserCreateMenu(); }
HMENU WINAPI CreatePopupMenu(void) { return NtUserCreatePopupMenu(); }
BOOL WINAPI TrackPopupMenuEx(HMENU menu,UINT flags,int x,int y,HWND hwnd,TPMPARAMS *params)
{
    unsigned words[]={ (unsigned)(UINT_PTR)menu,(unsigned)((UINT64)(UINT_PTR)menu>>32),flags,x,y };
    return GuiRequest(hwnd,GUI_TRACK_POPUP,sizeof(void *),words);
}
BOOL WINAPI TrackPopupMenu(HMENU menu,UINT flags,int x,int y,int reserved,HWND hwnd,const RECT *rect)
{
    return TrackPopupMenuEx(menu,flags,x,y,hwnd,NULL);
}
static WNDPROC window_procedure(HWND hwnd)
{
    unsigned address[4];
    if (!GuiRequest(hwnd,GUI_GET_WNDPROC,0,address)) return NULL;
    return (WNDPROC)(UINT_PTR)(((UINT64)address[1]<<32) | address[0]);
}
#ifdef EXECUTE_USER32_EDIT_FIXTURE
#include "user32-edit-fixture.h"
#endif
#ifdef EXECUTE_USER32_CHILD_POSITION_FIXTURE
#include "user32-child-position-fixture.h"
#endif
/* Windows clips positions to signed words and dimensions to unsigned
 * words before WM_WINDOWPOSCHANGING. Creation still passes the caller's
 * values in CREATESTRUCT, including out-of-range dimensions. */
static INT window_coordinate(INT value) { return max(SHRT_MIN,min(SHRT_MAX,value)); }
static INT window_extent(INT value) { return max(0,min(USHRT_MAX,value)); }

#include "user32-client-frame.h"
#ifdef _WIN64
#include "user32-window-position.h"
#endif
#ifdef EXECUTE_USER32_MODELESS_DIALOG_FIXTURE
static HWND create_visible_child_fixture(CREATESTRUCTW *,LPCWSTR,BOOL,UINT);
#include "user32-modeless-dialog-fixture.h"
#endif
/* A callback can replace the window procedure or redirect activation. */
static void notify_window(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
#ifdef _WIN64
    WNDPROC proc=window_procedure(hwnd);
    if (proc) send_hooked_window_message(proc,hwnd,message,wparam,lparam);
#else
    SendMessageW(hwnd,message,wparam,lparam);
#endif
}

/* As in Wine's set_active_window, notify the application and window before
 * keyboard focus. A client click activates only after WM_MOUSEACTIVATE. */
static void notify_activation(HWND hwnd,const unsigned result[4],BOOL mouse)
{
    HWND focus=(HWND)(UINT_PTR)result[0],active=(HWND)(UINT_PTR)result[1];
    if (active!=hwnd) {
        if (active) {
            notify_window(active,WM_NCACTIVATE,FALSE,(LPARAM)hwnd);
            notify_window(active,WM_ACTIVATE,WA_INACTIVE,(LPARAM)hwnd);
        } else notify_window(hwnd,WM_ACTIVATEAPP,TRUE,0);
        if (GetActiveWindow()==hwnd)
            notify_window(hwnd,WM_NCACTIVATE,TRUE,(LPARAM)active);
        if (GetActiveWindow()==hwnd)
            notify_window(hwnd,WM_ACTIVATE,mouse ? WA_CLICKACTIVE : WA_ACTIVE,(LPARAM)active);
    }
    if (focus!=hwnd) {
        if (focus) notify_window(focus,WM_KILLFOCUS,(WPARAM)hwnd,0);
        if (GetFocus()==hwnd) notify_window(hwnd,WM_SETFOCUS,(WPARAM)focus,0);
    }
}
static void focus_window(HWND hwnd,BOOL mouse)
{
    unsigned result[4];
    if (GuiRequest(hwnd,GUI_ACTIVATE,mouse,result)) notify_activation(hwnd,result,mouse);
}
static void send_activation(HWND hwnd,BOOL active,BOOL foreground,HWND other)
{
    WNDPROC proc=window_procedure(hwnd);
    if (proc) CallWindowProcW(proc,hwnd,WM_NCACTIVATE,active&&foreground,(LPARAM)other);
    proc=window_procedure(hwnd);
    if (proc) CallWindowProcW(proc,hwnd,WM_ACTIVATE,active ? WA_ACTIVE : WA_INACTIVE,(LPARAM)other);
}

#ifdef _WIN64
BOOL WINAPI SetForegroundWindow(HWND hwnd)
{
    unsigned result[4];
    if (!GuiRequest(hwnd,GUI_SET_FOREGROUND_WINDOW,0,result)) return FALSE;
    const HWND previous_focus=(HWND)(UINT_PTR)result[0];
    const HWND previous_active=(HWND)(UINT_PTR)result[1];
    const HWND previous_foreground=(HWND)(UINT_PTR)result[2];
    if (previous_active!=hwnd) send_activation(previous_active,FALSE,FALSE,hwnd);
    if ((previous_active!=hwnd || previous_foreground!=hwnd) && GetActiveWindow()==hwnd) {
        send_activation(hwnd,TRUE,TRUE,previous_foreground ? previous_foreground : previous_active);
    }
    if (previous_focus!=hwnd) {
        WNDPROC proc=previous_focus ? window_procedure(previous_focus) : NULL;
        if (proc) send_hooked_window_message(proc,previous_focus,WM_KILLFOCUS,(WPARAM)hwnd,0);
        proc=GetFocus()==hwnd ? window_procedure(hwnd) : NULL;
        if (proc) send_hooked_window_message(proc,hwnd,WM_SETFOCUS,(WPARAM)previous_focus,0);
    }
    return TRUE;
}

#endif
BOOL WINAPI AllowSetForegroundWindow(DWORD pid)
{
    unsigned result[4];
    if (!GuiRequest(NULL,GUI_ALLOW_FOREGROUND_WINDOW,pid,result)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (result[0]) {
        SetLastError(result[0]);
        return FALSE;
    }
    return TRUE;
}

HWND WINAPI SetParent(HWND hwnd,HWND parent)
{
    if (hwnd==HWND_BROADCAST || parent==HWND_BROADCAST || hwnd==parent) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (parent==HWND_MESSAGE) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (parent && parent==GetDesktopWindow()) parent=NULL;
    const DWORD tid=GetWindowThreadProcessId(hwnd,NULL);
    if (tid && tid!=GetCurrentThreadId())
        return (HWND)SendMessageW(hwnd,GUEST_SET_PARENT_MESSAGE,(WPARAM)parent,0);
    unsigned state[4];
    if (!GuiRequest(hwnd,GUI_PREPARE_SET_PARENT,(UINT_PTR)parent,state)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (state[0]) { SetLastError(state[0]); return NULL; }
    const BOOL visible=ShowWindow(hwnd,SW_HIDE);
    const BOOL updated=GuiRequest(hwnd,GUI_SET_PARENT,(UINT_PTR)parent,state);
    if (updated && !state[0]) {
        WINDOWPOS pos={.hwnd=hwnd,.hwndInsertAfter=HWND_TOP,.x=state[2],.y=state[3],.flags=SWP_NOSIZE};
        WNDPROC proc=window_procedure(hwnd);
        if (proc) CallWindowProcW(proc,hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&pos);
    }
    if (visible) ShowWindow(hwnd,SW_SHOWNA);
    if (!updated || state[0]) { SetLastError(updated ? state[0] : ERROR_NOT_SUPPORTED); return NULL; }
    return (HWND)(UINT_PTR)state[1];
}

HWND WINAPI SetActiveWindow(HWND hwnd)
{
    if (hwnd && !IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }
    if (hwnd && (GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD)
        return GetActiveWindow();
    unsigned state[4];
    if (!GuiRequest(hwnd,GUI_SET_ACTIVE_WINDOW,UINT_MAX,state)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    const HWND previous=(HWND)(UINT_PTR)state[0];
    if (previous!=hwnd) {
        if (previous) send_activation(previous,FALSE,FALSE,hwnd);
        if (!GuiRequest(hwnd,GUI_SET_ACTIVE_WINDOW,(UINT_PTR)previous,state)) return NULL;
        if (hwnd) send_activation(hwnd,TRUE,state[2],previous);
    }
    if (GetActiveWindow()==hwnd) {
        const HWND focus=GetFocus();
        if (focus!=hwnd && (!hwnd || !focus || GetAncestor(focus,GA_ROOT)!=hwnd)) SetFocus(hwnd);
    }
    return previous;
}

static void activate_other_window(HWND hwnd)
{
    const HWND next=(HWND)WindowQuery(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_ACTIVATION_TARGET);
    if (next) SetActiveWindow(next);
}

static BOOL minimize_command(UINT command)
{
    return command==SW_MINIMIZE || command==SW_SHOWMINIMIZED || command==SW_SHOWMINNOACTIVE;
}

/* Keep normal placement in the guest while the desktop animates its
 * taskbar entry. The client backing store survives a minimized interval. */
static BOOL set_iconic(HWND hwnd,BOOL iconic)
{
    unsigned state[4];
    if (!GuiRequest(hwnd,GUI_WINDOW_STYLE,0,state) || (state[0]&WS_CHILD)) return FALSE;
    if (!!(state[0]&WS_MINIMIZE)==iconic) return TRUE;
    const DWORD next=(state[0]&~(WS_MINIMIZE|WS_MAXIMIZE))|
                     (iconic ? WS_MINIMIZE : state[1] ? WS_MAXIMIZE : 0);
    if (!GuiRequest(hwnd,GUI_WINDOW_STYLE,next,NULL)) return FALSE;
    if (iconic) {
        if (GetActiveWindow()==hwnd) GuiRequest(hwnd,GUI_HOST_DEACTIVATE,0,NULL);
        SendMessageW(hwnd,WM_SIZE,SIZE_MINIMIZED,0);
    } else {
        RECT r;
        if (GetClientRect(hwnd,&r))
            SendMessageW(hwnd,WM_SIZE,(next&WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,MAKELPARAM(r.right,r.bottom));
        /* Minimizing keeps WS_VISIBLE, so a restore skips the activation
         * in the normal hide/show path. WM_SIZE may destroy the window,
         * minimize it again, or give a child focus. */
        if (IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd) &&
            IsWindowEnabled(hwnd) && GetActiveWindow()!=hwnd)
            focus_window(hwnd,FALSE);
    }
    return TRUE;
}

BOOL WINAPI ShowWindow(HWND hwnd,INT command)
{
    /* IsWindowVisible also walks the ancestors. A hidden parent must not
     * swallow SW_HIDE on a child that still has its own WS_VISIBLE bit. */
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const BOOL visible=!!(style&WS_VISIBLE);
    WNDPROC proc=window_procedure(hwnd);
    if (!proc) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (minimize_command(command)) {
        if (!visible) ShowWindow(hwnd,SW_SHOWNA);
        if (!set_iconic(hwnd,TRUE)) SetLastError(ERROR_NOT_SUPPORTED);
        return visible;
    }
    if (command==SW_RESTORE || command==SW_MAXIMIZE || command==SW_SHOWNORMAL || command==SW_SHOWDEFAULT) {
        const BOOL iconic=IsIconic(hwnd);
        if (iconic && !set_iconic(hwnd,FALSE)) return visible;
        if (command==SW_MAXIMIZE || (command==SW_RESTORE && !iconic)) {
            const BOOL maximize=command==SW_MAXIMIZE;
            if (!!IsZoomed(hwnd)!=maximize) {
                WINDOWPLACEMENT placement={.length=sizeof(placement)};
                if (GetWindowPlacement(hwnd,&placement)) {
                    placement.showCmd=command;
                    SetWindowPlacement(hwnd,&placement);
                }
                return visible;
            }
        }
        proc=window_procedure(hwnd);
        if (!proc) return visible;
        command=SW_SHOWNORMAL;
    }
    BOOL activate=FALSE,show=TRUE;
    switch (command) {
    case SW_HIDE: show=FALSE; break;
    case SW_SHOWNA:
    case SW_SHOWNOACTIVATE: break;
    case SW_SHOW:
    case SW_SHOWNORMAL:
    case SW_SHOWDEFAULT: activate=TRUE; break;
    default: SetLastError(ERROR_NOT_SUPPORTED); return visible;
    }
    if (show!=visible) {
        proc(hwnd,WM_SHOWWINDOW,show,0);
#ifdef _WIN64
        /* Wine's show_window runs a position transaction after WM_SHOWWINDOW.
         * A hidden parent defers the notifications until the tree is shown. */
        HWND parent=(style&WS_CHILD) ? GetParent(hwnd) : NULL;
        BOOL position=!parent || IsWindowVisible(parent);
        WINDOWPOS pos={.hwnd=hwnd,.hwndInsertAfter=HWND_TOP,
                       .flags=SWP_NOMOVE|SWP_NOSIZE|(show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW)};
        if (position) {
            RECT r;
            if (!GetWindowRect(hwnd,&r)) return visible;
            POINT origin={r.left,r.top};
            if (parent && !ScreenToClient(parent,&origin)) return visible;
            pos.x=origin.x;
            pos.y=origin.y;
            pos.cx=r.right-r.left;
            pos.cy=r.bottom-r.top;
            if (parent || command==SW_SHOWNOACTIVATE) pos.flags|=SWP_NOZORDER;
            if (parent || !activate) pos.flags|=SWP_NOACTIVATE;
            notify_window(hwnd,WM_WINDOWPOSCHANGING,0,(LPARAM)&pos);
            if (pos.hwnd!=hwnd || !(pos.flags&(show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW))) return visible;
            if (pos.flags&SWP_NOACTIVATE) activate=FALSE;
        }
#endif
        unsigned layout[4]={0};
        if (!IsWindow(hwnd) || !GuiRequest(hwnd,show ? GUI_SHOW : GUI_HIDE,0,show ? layout : NULL)) return visible;
#ifdef _WIN64
        if (position) {
            pos.flags|=SWP_NOMOVE|SWP_NOSIZE|WINDOW_POSITION_NOCLIENTMOVE|WINDOW_POSITION_NOCLIENTSIZE;
            notify_window(hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&pos);
            if (!IsWindow(hwnd)) return visible;
        }
#endif
        /* Deliver the first client size after WM_SHOWWINDOW. Captioned
         * windows can finish constructing their child islands during show. */
        if (show && layout[0]) {
            proc=window_procedure(hwnd);
            if (proc) proc(hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(layout[1],layout[2]));
            if (!IsWindow(hwnd)) return visible;
        }
        if (!show) {
            if (GetActiveWindow()==hwnd) {
                activate_other_window(hwnd);
                if (GetActiveWindow()==hwnd) GuiRequest(hwnd,GUI_HOST_DEACTIVATE,0,NULL);
            }
            else if (GetFocus()==hwnd) {
                HWND parent=GetAncestor(hwnd,GA_PARENT);
                SetFocus(parent==GetDesktopWindow() ? NULL : parent);
            }
        }
    }
    if (show) {
        /* Wine show_window sets SWP_NOACTIVATE for ordinary child shows.
         * Showing a sibling must not steal focus from the active control. */
        if (activate && !visible && !(style&WS_CHILD) && IsWindowEnabled(hwnd)) {
            proc=window_procedure(hwnd);
            if (proc) focus_window(hwnd,FALSE);
        }
        InvalidateRect(hwnd,NULL,FALSE);
    }
    return visible;
}

BOOL WINAPI GetWindowPlacement(HWND hwnd,WINDOWPLACEMENT *placement)
{
    if (!placement || placement->length!=sizeof(*placement)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RECT rect;
    if (!GetWindowRect(hwnd,&rect)) return FALSE;
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    WINDOWPLACEMENT result={.length=sizeof(result),.showCmd=SW_SHOWNORMAL,
        .ptMinPosition={-1,-1},.ptMaxPosition={-1,-1},.rcNormalPosition=rect};
    if (style&WS_MAXIMIZE) {
        unsigned normal[4];
        if (!GuiRequest(hwnd,GUI_READ_NORMAL_PLACEMENT,0,normal)) return FALSE;
        result.rcNormalPosition=(RECT){normal[0],normal[1],normal[2],normal[3]};
        result.ptMaxPosition=(POINT){rect.left,rect.top};
        result.showCmd=SW_SHOWMAXIMIZED;
    } else if (style&WS_MINIMIZE) {
        unsigned state[4];
        if (!GuiRequest(hwnd,GUI_WINDOW_STYLE,0,state)) return FALSE;
        result.showCmd=SW_SHOWMINIMIZED;
        if (state[1]) {
            unsigned normal[4];
            if (!GuiRequest(hwnd,GUI_READ_NORMAL_PLACEMENT,0,normal)) return FALSE;
            result.rcNormalPosition=(RECT){normal[0],normal[1],normal[2],normal[3]};
            result.flags=WPF_RESTORETOMAXIMIZED;
        }
    }
    *placement=result;
    return TRUE;
}

/* Wine win32u/window.c make_rect_onscreen only moves a normal placement
 * when it entirely misses the work area. Execute has one zero-origin output. */
static BOOL fit_window_placement(RECT *rect,INT *width,INT *height,RECT *work)
{
    const LONGLONG cx=min((LONGLONG)rect->right-rect->left,USHRT_MAX);
    const LONGLONG cy=min((LONGLONG)rect->bottom-rect->top,USHRT_MAX);
    if (cx<1 || cy<1) return FALSE;
    MONITORINFO monitor={.cbSize=sizeof(monitor)};
    HMONITOR handle=MonitorFromRect(rect,MONITOR_DEFAULTTONEAREST);
    if (!handle || !GetMonitorInfoW(handle,&monitor)) return FALSE;
    *work=monitor.rcWork;
    if (rect->right<=monitor.rcWork.left) rect->left=monitor.rcWork.left;
    else if (rect->left>=monitor.rcWork.right) rect->left=monitor.rcWork.right-cx;
    if (rect->bottom<=monitor.rcWork.top) rect->top=monitor.rcWork.top;
    else if (rect->top>=monitor.rcWork.bottom) rect->top=monitor.rcWork.bottom-cy;
    rect->left=window_coordinate(rect->left);
    rect->top=window_coordinate(rect->top);
    *width=(INT)cx;
    *height=(INT)cy;
    return TRUE;
}

static BOOL apply_placement_mode(HWND hwnd,INT x,INT y,INT width,INT height,BOOL maximize)
{
    const unsigned validate=maximize ? WINDOW_POSITION_VALIDATE_MAXIMIZE : WINDOW_POSITION_VALIDATE_RESTORE;
    const unsigned commit=maximize ? WINDOW_POSITION_MAXIMIZE : WINDOW_POSITION_RESTORE;
    unsigned geometry[]={x,y,width,height};
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,validate,geometry)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!DisplayResizeDC(DisplayWindowDC(hwnd),geometry[2],geometry[3])) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    unsigned position[]={x,y,width,height};
    if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,commit,position)) return FALSE;
    const WINDOWPOS changed={hwnd,NULL,x,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER};
    WNDPROC proc=window_procedure(hwnd);
    if (proc) CallWindowProcW(proc,hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&changed);
    if (IsWindow(hwnd)) InvalidateRect(hwnd,NULL,FALSE);
    return TRUE;
}

BOOL WINAPI SetWindowPlacement(HWND hwnd,const WINDOWPLACEMENT *placement)
{
    if (!placement || placement->length!=sizeof(*placement)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    const DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    const BOOL entering_max=placement->showCmd==SW_SHOWMAXIMIZED;
    const BOOL was_max=!!(style&WS_MAXIMIZE);
    const BOOL minimize=minimize_command(placement->showCmd);
    if (placement->flags || (style&(WS_CHILD|WS_MINIMIZE)) || (entering_max && was_max) ||
        (entering_max && !(style&WS_MAXIMIZEBOX)) ||
        (placement->showCmd!=SW_HIDE && placement->showCmd!=SW_SHOWNORMAL &&
         placement->showCmd!=SW_SHOW && placement->showCmd!=SW_SHOWNA &&
         placement->showCmd!=SW_SHOWNOACTIVATE && placement->showCmd!=SW_RESTORE && !entering_max && !minimize) ||
        !((placement->ptMaxPosition.x==-1 && placement->ptMaxPosition.y==-1) ||
          (!placement->ptMaxPosition.x && !placement->ptMaxPosition.y))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    RECT rect=placement->rcNormalPosition;
    RECT work;
    INT width,height;
    if (!fit_window_placement(&rect,&width,&height,&work)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (minimize && was_max) {
        ShowWindow(hwnd,placement->showCmd);
        return IsIconic(hwnd);
    }
    if (was_max) {
        if (!apply_placement_mode(hwnd,rect.left,rect.top,width,height,FALSE)) return FALSE;
    } else if (!SetWindowPos(hwnd,NULL,rect.left,rect.top,width,height,SWP_NOZORDER|SWP_NOACTIVATE))
        return FALSE;
    if (entering_max && !apply_placement_mode(hwnd,work.left,work.top,work.right-work.left,work.bottom-work.top,TRUE))
        return FALSE;
    const UINT command=entering_max ? SW_SHOW : placement->showCmd==SW_RESTORE ? SW_SHOWNORMAL : placement->showCmd;
    ShowWindow(hwnd,command);
    return IsWindow(hwnd) && IsWindowVisible(hwnd)==(placement->showCmd!=SW_HIDE);
}

#ifdef _WIN64
/* Wine win32u/window.c toggles only WS_DISABLED, clears focus on disable,
 * and calls the owning window with cancel/enable notifications. */
BOOL WINAPI EnableWindow(HWND hwnd,BOOL enable)
{
    if (hwnd==HWND_BROADCAST) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const DWORD tid=GetWindowThreadProcessId(hwnd,NULL);
    if (!tid || tid!=GetCurrentThreadId()) {
        SetLastError(tid ? ERROR_CALL_NOT_IMPLEMENTED : ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    WNDPROC proc=window_procedure(hwnd);
    if (!proc) return FALSE;
    if (!enable) CallWindowProcW(proc,hwnd,WM_CANCELMODE,0,0);
    unsigned result[4];
    if (!GuiRequest(hwnd,GUI_ENABLE_WINDOW,!!enable,result)) {
        SetLastError(IsWindow(hwnd) ? ERROR_ACCESS_DENIED : ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    const BOOL was_disabled=!!result[0];
    if (was_disabled==!!enable) {
        if (!enable && GetFocus()==hwnd) SetFocus(NULL);
        proc=window_procedure(hwnd);
        if (proc) CallWindowProcW(proc,hwnd,WM_ENABLE,!!enable,0);
    }
    return was_disabled;
}

HMENU WINAPI GetMenu(HWND hwnd)
{
    if (GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_CHILD) return NULL;
    HDC dc=DisplayWindowDC(hwnd);
    return dc ? DisplayMenu(dc) : NULL;
}

#endif
HMENU WINAPI GetSubMenu(HMENU menu,INT position)
{
    if (position<0 || !menu || !HeapValidate(GetProcessHeap(),0,menu)) return NULL;
    const struct display_menu_item *item=find_item(menu,position,MF_BYPOSITION);
    return item ? item->submenu : NULL;
}
#ifdef EXECUTE_USER32_VISIBLE_CHILD_FIXTURE
/* Explicit first child profile: Unicode, owned, no nonclient decoration
 * or parent z-order controls. hMenu is the control ID, never an HMENU. */
static HWND create_visible_child_fixture(CREATESTRUCTW *cs,LPCWSTR name,BOOL unicode,UINT profile)
{
    DWORD allowed=WS_CHILD|WS_VISIBLE;
#ifdef EXECUTE_USER32_EDIT_FIXTURE
    if (profile==0 && edit_fixture_atom && (UINT_PTR)name==edit_fixture_atom)
        allowed|=ES_MULTILINE;
#endif
#ifdef EXECUTE_USER32_UPDOWN_FIXTURE
    allowed|=0x40; /* The server independently checks attested class atom. */
#endif
    if (!unicode || !cs->hwndParent || (profile==MODELESS_TEMPLATE_CONTROL ?
        ((DWORD)cs->style!=(WS_CHILD|WS_VISIBLE|WS_TABSTOP) || cs->dwExStyle!=WS_EX_NOPARENTNOTIFY) :
        (profile || cs->dwExStyle || ((DWORD)cs->style&~allowed)))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct {
        UINT_PTR title,class_name,id;
        INT x,y,width,height;
        DWORD style,ex;
    } payload={(UINT_PTR)cs->lpszName,(UINT_PTR)name,(UINT_PTR)cs->hMenu,
        cs->x,cs->y,cs->cx,cs->cy,cs->style,cs->dwExStyle};
    _Static_assert(sizeof(payload)==48,"AMD64 child surface fixture wire");
    const HWND hwnd=(HWND)(UINT_PTR)GuiRequest(cs->hwndParent,GUI_OPEN_VISIBLE_CHILD_FIXTURE,profile,(unsigned *)&payload);
    if (!hwnd) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!GuiRequest(hwnd,GUI_RECORD_WINDOW_FRAME,0,NULL)) goto failure;
    const HDC dc=DisplayDC(hwnd,cs->cx,cs->cy,NULL);
    const WNDPROC proc=window_procedure(hwnd);
    if (!dc || !proc) goto failure;
    const LRESULT created=proc(hwnd,WM_NCCREATE,0,(LPARAM)cs);
    if (!IsWindow(hwnd)) return NULL;
    if (!created || proc(hwnd,WM_CREATE,0,(LPARAM)cs)==-1) {
        if (IsWindow(hwnd)) {
            const WNDPROC last=window_procedure(hwnd);
            if (last) last(hwnd,WM_NCDESTROY,0,0);
        }
        goto failure;
    }
    if (GuiRequest(hwnd,GUI_INVALIDATE,0,NULL)) return hwnd;
failure:
    if (DisplayWindowDC(hwnd)) DisplayFreeDC(DisplayWindowDC(hwnd));
    GuiRequest(hwnd,GUI_RELEASE_WINDOW,0,NULL);
    return NULL;
}
#endif

#ifndef EXECUTE_USER32_EDIT_FIXTURE
#include "user32-edit.h"
#include "user32-controls.h"
#endif

static BOOL default_window_coordinate(INT value)
{
    return value==CW_USEDEFAULT || value==0x8000;
}

/* Wine win32u/window.c fix_cs_coordinates handles each pair of coordinates
 * together for children and popups. Only overlapped windows use the monitor's
 * work area, whose origin on the compact desktop is (0,0). */
static BOOL resolve_default_coordinates(CREATESTRUCTW *cs)
{
    const BOOL width_default=default_window_coordinate(cs->cx);
    const BOOL height_default=default_window_coordinate(cs->cy);
    if (cs->style&(WS_CHILD|WS_POPUP)) {
        if (default_window_coordinate(cs->x)) cs->x=cs->y=0;
        if (width_default) cs->cx=cs->cy=0;
        return TRUE;
    }
    const BOOL position_default=default_window_coordinate(cs->x);
    if (!width_default && !height_default && !position_default) return TRUE;
    LONGLONG x=position_default ? 0 : cs->x;
    LONGLONG y=position_default ? 0 : cs->y;
#ifdef _WIN64
    STARTUPINFOW startup;
    GetStartupInfoW(&startup);
    if (position_default && (startup.dwFlags&STARTF_USEPOSITION)) {
        cs->x=x=(INT)startup.dwX;
        cs->y=y=(INT)startup.dwY;
    }
#endif
    if (!width_default && !height_default) return TRUE;
    unsigned work[2];
    if (!GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_WORK,work)) return FALSE;
    if (position_default) {
        cs->x=(INT)x;
        cs->y=(INT)y;
    }
    LONGLONG width=(LONGLONG)work[0]*3/4-x;
    LONGLONG height=(LONGLONG)work[1]*3/4-y;
#ifdef _WIN64
    if (width_default && (startup.dwFlags&STARTF_USESIZE)) {
        width=startup.dwXSize;
        height=startup.dwYSize;
    }
#endif
    if (width_default) cs->cx=(INT)max(1,min(width,USHRT_MAX));
    cs->cy=(INT)max(1,min(height,USHRT_MAX));
    return TRUE;
}

/* Wine win32u/window.c sends the initial child layout before notifying
 * the parent. Each callback can subclass, reparent or destroy the child. */
static BOOL finish_child_creation(HWND hwnd,DWORD style)
{
    RECT client;
    POINT origin={0};
    if (!GetClientRect(hwnd,&client) || !ClientToScreen(hwnd,&origin) ||
        !ScreenToClient(GetParent(hwnd),&origin)) return FALSE;
    SendMessageW(hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client.right,client.bottom));
    if (!IsWindow(hwnd)) return FALSE;
    SendMessageW(hwnd,WM_MOVE,0,MAKELPARAM(origin.x,origin.y));
    if (!IsWindow(hwnd)) return FALSE;
    if (!(GetWindowLongW(hwnd,GWL_EXSTYLE)&WS_EX_NOPARENTNOTIFY)) {
        HWND parent=GetParent(hwnd);
        if (parent && parent!=GetDesktopWindow())
            SendMessageW(parent,WM_PARENTNOTIFY,MAKEWPARAM(WM_CREATE,GetDlgCtrlID(hwnd)),(LPARAM)hwnd);
        if (!IsWindow(hwnd)) return FALSE;
    }
    if (style&WS_VISIBLE) ShowWindow(hwnd,SW_SHOWNOACTIVATE);
    return IsWindow(hwnd);
}

static HWND create_window_impl(CREATESTRUCTW *cs,LPCWSTR name,HINSTANCE inst,BOOL unicode,BOOL ansi_control)
{
    BOOL message_only=cs->hwndParent==HWND_MESSAGE;
#ifdef EXECUTE_USER32_EDIT_FIXTURE
    if (edit_fixture_name(name)) {
        if (!unicode || message_only || !cs->hwndParent || !(cs->style&WS_CHILD) ||
            (cs->style&~EDIT_FIXTURE_STYLE) || cs->dwExStyle) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return NULL;
        }
        if (!edit_fixture_atom) {
            edit_fixture_atom=register_window_class(edit_fixture_class_name,edit_fixture_proc,NULL,NULL,FALSE);
            if (!edit_fixture_atom) return NULL;
        }
        return create_visible_child_fixture(cs,(LPCWSTR)(UINT_PTR)edit_fixture_atom,TRUE,0);
    }
#endif
#ifdef EXECUTE_USER32_VISIBLE_CHILD_FIXTURE
    if ((cs->style & WS_CHILD) && !message_only)
        return create_visible_child_fixture(cs,name,unicode,0);
#endif
    const BOOL child=(cs->style&WS_CHILD) && !message_only;
    if (child && (!unicode || !cs->hwndParent || (cs->style&WS_POPUP))) {
        SetLastError(!cs->hwndParent ? ERROR_INVALID_WINDOW_HANDLE : ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (!message_only && !resolve_default_coordinates(cs)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    LPCWSTR title=cs->lpszName;
    WCHAR *converted=NULL;
    if (!unicode && title) {
        int len=MultiByteToWideChar(CP_ACP,0,(LPCSTR)title,-1,NULL,0);
        if (!len || !(converted=HeapAlloc(GetProcessHeap(),0,len*sizeof(WCHAR)))) return NULL;
        MultiByteToWideChar(CP_ACP,0,(LPCSTR)title,-1,converted,len);
        title=converted;
    }
    DWORD style=cs->style;
#ifdef _WIN64
    HMENU inherited_menu=NULL;
    if (child) {
        const DWORD parent_style=GetWindowLongW(cs->hwndParent,GWL_EXSTYLE);
        if ((parent_style&(WS_EX_LAYOUTRTL|WS_EX_NOINHERITLAYOUT))==WS_EX_LAYOUTRTL)
            cs->dwExStyle|=WS_EX_LAYOUTRTL;
    } else if (!message_only && !cs->hwndParent) {
        const DWORD layout=InterlockedCompareExchange(&process_layout,0,0);
        if (layout!=UINT_MAX && (layout&LAYOUT_RTL)) cs->dwExStyle|=WS_EX_LAYOUTRTL;
    }
    if (!child && !message_only && !cs->hMenu) {
        HINSTANCE module;
        LPCWSTR resource;
        if (class_menu_resource(name,&module,&resource)) {
            inherited_menu=LoadMenuW(module,resource);
            cs->hMenu=inherited_menu;
        }
    }
#endif
    const BOOL menu=!child && cs->hMenu && (style&WS_CAPTION);
    const int border=GUEST_FRAME_BORDER(style);
    const int width=max(0,window_extent(cs->cx)-2*border);
    const int height=max(0,window_extent(cs->cy)-2*border-GUEST_CAPTION_INSET(style)-(menu ? GUEST_FRAME_MENU : 0));
    /* Keep CW_USEDEFAULT through SurfaceOpen. The server resolves the guest
     * origin, and the desktop measures the frame when first shown. */
    const BOOL default_pos=default_window_coordinate(cs->x);
    /* CREATESTRUCT retains WS_VISIBLE, the actual child gains it at show. */
    const DWORD initial_style=child ? style&~WS_VISIBLE : style;
    HWND hwnd=(HWND)(UINT_PTR)SurfaceOpen(title,width,height,name,cs->hMenu,initial_style,cs->dwExStyle,cs->hwndParent,
        default_pos ? CW_USEDEFAULT : window_coordinate(cs->x),default_pos ? 0 : window_coordinate(cs->y));
    if (default_pos) cs->x=cs->y=0;
    if (converted) HeapFree(GetProcessHeap(),0,converted);
    if (!hwnd) {
#ifdef _WIN64
        if (inherited_menu) DestroyMenu(inherited_menu);
#endif
        return NULL;
    }
    unsigned frame=(menu ? GUEST_FRAME_HAS_MENU : 0) | (ansi_control ? GUEST_FRAME_ANSI_CONTROL : 0);
    if (!GuiRequest(hwnd,GUI_RECORD_WINDOW_FRAME,frame,NULL)) {
        GuiRequest(hwnd,GUI_RELEASE_WINDOW,0,NULL);
#ifdef _WIN64
        if (inherited_menu) DestroyMenu(inherited_menu);
#endif
        return NULL;
    }
    GuiRequest(hwnd,GUI_WINDOW_STYLE,initial_style,NULL);
    if(message_only || !style) GuiRequest(hwnd,GUI_HIDE,0,NULL);
    /* A placeholder window can be empty until the caller arranges it.
     * Only GDI storage needs a pixel. USER and the DOM keep the exact rect. */
    HDC dc=DisplayDC(hwnd,max(1,width),max(1,height),child ? NULL : cs->hMenu);
    WNDPROC proc=window_procedure(hwnd);
#ifdef _WIN64
    if (!dc || !proc || !allocate_window_extra(hwnd,name)) goto fail;
    const LRESULT created=proc(hwnd,WM_NCCREATE,0,(LPARAM)cs);
    if (!IsWindow(hwnd)) return NULL;
#ifndef EXECUTE_USER32_CHILD_POSITION_FIXTURE
    if (created && unicode && (child || (!message_only && (style&(WS_CAPTION|WS_THICKFRAME)) &&
        !(style&(WS_MAXIMIZE|WS_MINIMIZE)) && !(cs->dwExStyle&WS_EX_LAYERED)))) {
        proc=window_procedure(hwnd);
        if (!proc || !create_window_frame(hwnd,proc,dc) || !(proc=window_procedure(hwnd))) goto fail;
    }
#endif
    if (!created || proc(hwnd,WM_CREATE,0,(LPARAM)cs)==-1) {
        if (child && IsWindow(hwnd)) proc(hwnd,WM_NCDESTROY,0,0);
        goto fail;
    }
    if (!IsWindow(hwnd)) return NULL;
    if (child && !finish_child_creation(hwnd,style)) goto fail;
    if (!child && (cs->style&WS_VISIBLE) && !GetFocus()) focus_window(hwnd,FALSE);
    if (GuiRequest(hwnd,GUI_INVALIDATE,message_only ? 0 : GUEST_INVALIDATE_CREATED|GUEST_INVALIDATE_ERASE,NULL)) return hwnd;
fail:
    if (!IsWindow(hwnd)) return NULL; /* The creation callback already destroyed its attached menu. */
    free_window_extra(hwnd);
    if (DisplayWindowDC(hwnd)) DisplayFreeDC(dc);
    if (inherited_menu) DestroyMenu(inherited_menu);
    GuiRequest(hwnd,GUI_RELEASE_WINDOW,0,NULL);
    return NULL;
#else
    /* WM_NCCREATE often replaces the window procedure. Dispatch each
     * following message to the current subclass, even during creation. */
    if (!dc || !proc || !allocate_window_extra(hwnd,name) || !proc(hwnd,WM_NCCREATE,0,(LPARAM)cs) ||
        (child && (!(proc=window_procedure(hwnd)) || !create_window_frame(hwnd,proc,dc))) ||
        !(proc=window_procedure(hwnd)) || proc(hwnd,WM_CREATE,0,(LPARAM)cs)==-1 ||
        (child && !finish_child_creation(hwnd,style))) {
        if (!IsWindow(hwnd)) return NULL;
        if (proc) proc(hwnd,WM_NCDESTROY,0,0);
        free_window_extra(hwnd);
        if (DisplayWindowDC(hwnd)) DisplayFreeDC(dc);
        GuiRequest(hwnd,GUI_RELEASE_WINDOW,0,NULL);
        return NULL;
    }
    if (!window_procedure(hwnd)) return NULL;
    if (!child && (cs->style&WS_VISIBLE) && !GetFocus()) focus_window(hwnd,FALSE);
    return GuiRequest(hwnd,GUI_INVALIDATE,0,NULL) ? hwnd : NULL;
#endif
}
static WCHAR *caption_to_wide(LPCSTR text);

static HWND create_window(CREATESTRUCTW *cs,LPCWSTR name,HINSTANCE inst,BOOL unicode)
{
    load_control_class(name);
#ifndef EXECUTE_USER32_EDIT_FIXTURE
    /* A predefined class can also provide a top-level window. Only
     * register it on demand when the app has not supplied its own class. */
    if (cs->hwndParent!=HWND_MESSAGE) {
        LPCWSTR class_name=name;
        const struct guest_class_resources *res=find_class_resources(name);
        if (!res) name=production_control_class(name);
        if (!unicode) {
            if (!res) res=find_class_resources(name);
            WNDPROC proc=res ? read_class_info(res).lpfnWndProc : NULL;
            /* The built-in controls keep Unicode text internally. Convert
             * the ANSI CREATESTRUCT for WM_NCCREATE and WM_CREATE only. */
            if (proc==static_control_proc || proc==button_control_proc || proc==production_edit_proc
#ifdef _WIN64
                || proc==combo_control_proc
#endif
               ) {
                CREATESTRUCTW wide=*cs;
                WCHAR *title=NULL;
                if (!IS_INTRESOURCE(cs->lpszName)) {
                    title=caption_to_wide((LPCSTR)cs->lpszName);
                    if (!title) return NULL;
                    wide.lpszName=title;
                }
                wide.lpszClass=class_name;
                HWND hwnd=create_window_impl(&wide,name,inst,TRUE,TRUE);
                if (title) HeapFree(GetProcessHeap(),0,title);
                return hwnd;
            }
        }
    }
#endif
    return create_window_impl(cs,name,inst,unicode,FALSE);
}
static const struct { HWND (*create_window)(CREATESTRUCTW *,LPCWSTR,HINSTANCE,BOOL); } wow_handlers={create_window};

static HWND input_window(UINT query)
{
    unsigned reply[4];
    return GuiRequest(NULL,GUI_QUERY_INPUT_WINDOW,query,reply) ? (HWND)(UINT_PTR)reply[0] : NULL;
}
HWND WINAPI GetActiveWindow(void) { return input_window(WINDOW_INPUT_ACTIVE); }
HWND WINAPI GetForegroundWindow(void) { return input_window(WINDOW_INPUT_FOREGROUND); }
HWND WINAPI GetFocus(void)
{
    unsigned reply[4];
    return GuiRequest(NULL,GUI_GET_FOCUS,0,reply) ? (HWND)(UINT_PTR)reply[0] : NULL;
}
static BOOL activate_mouse_window(HWND hwnd)
{
#ifdef EXECUTE_USER32_UPDOWN_FIXTURE
    /* This attested horizontal child probe accepts real mouse clicks, but
     * doesn't invent child keyboard activation or a focus transition. */
    if ((GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|0x40))==(WS_CHILD|0x40))
        return TRUE;
#endif
    /* Wine process_mouse_message targets the hit control but activates
     * its top-level window. The control can set keyboard focus itself. */
    HWND active=GetActiveWindow();
    if (active==hwnd) return TRUE;
    HWND root=GetAncestor(hwnd,GA_ROOT);
    if (!root || (GetWindowLongW(root,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD) return TRUE;
    LRESULT mode=SendMessageW(hwnd,WM_MOUSEACTIVATE,(WPARAM)root,MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN));
    if ((mode==MA_ACTIVATE || mode==MA_ACTIVATEANDEAT || !mode) && GetActiveWindow()!=root)
        focus_window(root,TRUE);
    return mode!=MA_ACTIVATEANDEAT && mode!=MA_NOACTIVATEANDEAT;
}
#include "user32-raw-input.h"
#include "user32-touch.h"
#ifdef _WIN64
#include "user32-mouse-pointer.h"
#include "user32-device-notify.h"
#else
static LONG message_position_tls;
#endif
static LONG message_state_tls,message_extra_tls;

static void store_message_value(LONG *key,ULONG_PTR value)
{
    DWORD error=GetLastError();
    LONG slot=InterlockedCompareExchange(key,0,0);
    if (!slot && value) {
        DWORD index=TlsAlloc();
        if (index!=TLS_OUT_OF_INDEXES) {
            slot=InterlockedCompareExchange(key,index+1,0);
            if (slot) TlsFree(index);
            else slot=index+1;
        }
    }
    if (slot) TlsSetValue(slot-1,(void *)value);
    SetLastError(error);
}

static ULONG_PTR message_value(LONG *key)
{
    LONG slot=InterlockedCompareExchange(key,0,0);
    if (!slot) return 0;
    DWORD error=GetLastError();
    ULONG_PTR state=(ULONG_PTR)TlsGetValue(slot-1);
    SetLastError(error);
    return state;
}

static void remember_message_state(const MSG *msg)
{
    const DWORD position=MAKELONG(msg->pt.x,msg->pt.y);
#ifdef _WIN64
    store_message_value(&message_state_tls,((UINT64)position<<32)|msg->time);
#else
    store_message_value(&message_position_tls,position);
    store_message_value(&message_state_tls,msg->time);
#endif
    /* Wine win32u/message.c replaces the thread's extra value on retrieval.
     * Posted messages and browser mouse/keyboard events have no injection tag. */
    if (message_extra_tls) store_message_value(&message_extra_tls,0);
}

/* Wine NtUserSetMessageExtraInfo on Execute's per-thread message state. */
LPARAM WINAPI SetMessageExtraInfo(LPARAM value)
{
    LPARAM previous=message_value(&message_extra_tls);
    store_message_value(&message_extra_tls,value);
    return previous;
}

DWORD WINAPI GetMessagePos(void)
{
#ifdef _WIN64
    return (DWORD)(message_value(&message_state_tls)>>32);
#else
    return message_value(&message_position_tls);
#endif
}
#ifdef _WIN64

static BOOL destroy_guest_window(HWND hwnd,BOOL orphan);

/* Wine win32u/message.c pairs button presses on the same target within
 * the double-click rectangle. Keep the last removed press with the other
 * per-thread message state so PM_NOREMOVE can inspect it repeatedly. */
static LONG click_target_tls,click_data_tls,click_point_tls;
static void translate_double_click(MSG *msg,BOOL remove)
{
    UINT m=msg->message;
    const BOOL nonclient=m>=WM_NCMOUSEMOVE && m<=WM_NCXBUTTONDBLCLK;
    if (nonclient) m+=WM_MOUSEMOVE-WM_NCMOUSEMOVE;
    if (m!=WM_LBUTTONDOWN && m!=WM_RBUTTONDOWN && m!=WM_MBUTTONDOWN && m!=WM_XBUTTONDOWN) return;

    UINT64 target=(UINT64)(UINT_PTR)msg->hwnd<<32|msg->message;
    const UINT64 data=(UINT64)(UINT)msg->wParam<<32|msg->time;
    const UINT64 point=(UINT64)(UINT)msg->pt.y<<32|(UINT)msg->pt.x;
    if (target==message_value(&click_target_tls)) {
        const UINT64 last=message_value(&click_data_tls),xy=message_value(&click_point_tls);
        const INT64 dx=(INT64)msg->pt.x-(INT)xy,dy=(INT64)msg->pt.y-(INT)(xy>>32);
        const INT w=GetSystemMetrics(SM_CXDOUBLECLK)/2,h=GetSystemMetrics(SM_CYDOUBLECLK)/2;
        if ((UINT)(last>>32)==(UINT)msg->wParam && dx>-w && dx<w && dy>-h && dy<h &&
            (nonclient || (GetClassLongPtrW(msg->hwnd,GCL_STYLE)&CS_DBLCLKS)) &&
            msg->time-(DWORD)last<GetDoubleClickTime()) {
            msg->message+=WM_LBUTTONDBLCLK-WM_LBUTTONDOWN;
            target=0;
        }
    }
    if (remove) {
        store_message_value(&click_target_tls,target);
        store_message_value(&click_data_tls,data);
        store_message_value(&click_point_tls,point);
    }
}


/* Wine win32u/message.c process_mouse_message. The server has already
 * resolved the DOM target and supplied the client's coordinates in lParam
 * and the corresponding desktop position in MSG.pt. A captured mouse
 * remains client input even when the pointer moves over a caption. */
static void hit_test_mouse_message(MSG *msg)
{
    if (msg->message==WM_MOUSEWHEEL || msg->message==WM_MOUSEHWHEEL) return;
    WNDPROC proc=window_procedure(msg->hwnd);
    if (!proc) return;
    const LPARAM xy=MAKELPARAM(msg->pt.x,msg->pt.y);
    LRESULT hit=CallWindowProcW(proc,msg->hwnd,WM_NCHITTEST,0,xy);
    /* The DOM initially targets the topmost canvas. HTTRANSPARENT passes
     * the event through to the next window in this thread's hit order. */
    if (hit==HTTRANSPARENT) {
        HWND target=WindowFromPoint(msg->pt);
        POINT client=msg->pt;
        if (!target || target==msg->hwnd || GetWindowThreadProcessId(target,NULL)!=GetCurrentThreadId() ||
            !ScreenToClient(target,&client)) return;
        msg->hwnd=target;
        msg->lParam=MAKELPARAM(client.x,client.y);
        hit=SendMessageW(target,WM_NCHITTEST,0,xy);
    }
    if (hit>HTCLIENT && hit<=HTHELP) {
        msg->message+=WM_NCMOUSEMOVE-WM_MOUSEMOVE;
        msg->wParam=hit;
        msg->lParam=xy;
    }
}

#endif

static BOOL read_guest_message(MSG *msg,HWND filter,UINT first,UINT last,UINT flags,UINT action)
{
    unsigned result[16]={first,first || last ? last : UINT_MAX,flags};
    if (filter==(HWND)(LONG_PTR)-1) filter=(HWND)(UINT_PTR)UINT_MAX;
    do {
        const unsigned received=GuiRequest(filter,GUI_GUEST_MESSAGE,action,result);
        if (!received) return FALSE;
        if (received==ERROR_INVALID_WINDOW_HANDLE) {
            SetLastError(received);
            return FALSE;
        }
        /* Wine processes WinEvents like sent messages, even in a filtered
         * PM_NOREMOVE peek. The ordinary caller never observes a WinEvent MSG. */
        if (received==5) {
            HWND target=(HWND)(UINT_PTR)result[1];
            LRESULT value;
            if (result[0]==GUEST_SET_WINDOW_POS_MESSAGE)
                value=SetWindowPos(target,NULL,(SHORT)LOWORD(result[3]),(SHORT)HIWORD(result[3]),
                    LOWORD(result[5]),HIWORD(result[5]),result[2]);
            else if (result[0]==GUEST_SET_PARENT_MESSAGE)
                value=(LRESULT)SetParent(target,(HWND)(UINT_PTR)result[2]);
            else if (result[0]==GUEST_ORDER_CHILD_MESSAGE)
                value=SetWindowPos(target,result[2] ? HWND_BOTTOM : HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
            else value=SendMessageW(target,result[0],
                (UINT64)result[4]<<32|result[2],(UINT64)result[5]<<32|result[3]);
            unsigned answer[]={(UINT)value,(UINT)((UINT64)value>>32)};
            GuiRequest(NULL,GUI_GUEST_MESSAGE,GUEST_MESSAGE_REPLY,answer);
        } else if (received==4) {
            const HWND target=(HWND)(UINT_PTR)result[1];
#ifdef _WIN64
            if (result[0]==GUEST_DESTROY_ORPHAN_MESSAGE) destroy_guest_window(target,TRUE);
            else
#endif
            if (result[0]==GUEST_SHOW_WINDOW_MESSAGE) ShowWindow(target,(INT)result[2]);
            else SendMessageW(target,result[0],
                         (UINT64)result[4]<<32|result[2],(UINT64)result[5]<<32|result[3]);
        } else if (received==2) {
            WINEVENTPROC proc=(WINEVENTPROC)(UINT_PTR)((UINT64)result[8]<<32|result[7]);
            proc((HWINEVENTHOOK)(UINT_PTR)result[6],result[1],(HWND)(UINT_PTR)result[0],
                (LONG)result[2],(LONG)result[3],result[4],result[5]);
        } else {
            *msg=(MSG){.hwnd=(HWND)(UINT_PTR)result[1],.message=result[0],
                .wParam=(UINT64)result[4]<<32|result[2],.lParam=(UINT64)result[5]<<32|result[3],
                .time=result[6],.pt={(LONG)result[7],(LONG)result[8]}};
            if (received==7) remember_raw_message(msg,result+9);
#ifdef _WIN64
            if (received==3) hit_test_mouse_message(msg);
#endif
            if (!(flags&PM_REMOVE) || msg->message!=WM_LBUTTONDOWN || activate_mouse_window(msg->hwnd)) {
#ifdef _WIN64
                if ((received==3 || received==6) && (flags&PM_REMOVE) && msg->message>=WM_MOUSEFIRST)
                    dispatch_mouse_pointer(msg);
                if (received==3) translate_double_click(msg,flags&PM_REMOVE);
#endif
                remember_message_state(msg);
                invoke_guest_hook_type(WH_GETMESSAGE,HC_ACTION,flags&PM_REMOVE,(LPARAM)msg);
                return TRUE;
            }
        }
        result[0]=first;
        result[1]=first || last ? last : UINT_MAX;
        result[2]=flags;
    } while (TRUE);
}

BOOL WINAPI PeekMessageW(MSG *msg,HWND filter,UINT first,UINT last,UINT flags)
{
    if (!msg) return FALSE;
    return read_guest_message(msg,filter,first,last,flags,GUEST_MESSAGE_PEEK);
}

#include "wine-user32-pointer-messages.inc"
static BOOL post_guest_message(HWND target,unsigned action,UINT message,WPARAM wparam,LPARAM lparam)
{
    if (message>0xffff) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (is_pointer_message(message,wparam)) {
        SetLastError(ERROR_MESSAGE_SYNC_ONLY);
        return FALSE;
    }
    if (action==GUEST_MESSAGE_POST && (target==HWND_BROADCAST || target==(HWND)(LONG_PTR)-1)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    unsigned args[]={message,(unsigned)wparam,(unsigned)((UINT64)wparam>>32),
        (unsigned)lparam,(unsigned)((UINT64)lparam>>32)};
    unsigned error=GuiRequest(target,GUI_GUEST_MESSAGE,action,args);
    if (error) SetLastError(error>=0xc0000000 ? RtlNtStatusToDosError(error) : error);
    return !error;
}

BOOL WINAPI PostMessageW(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
{
    return post_guest_message(hwnd,GUEST_MESSAGE_POST,message,wparam,lparam);
}

BOOL WINAPI PostThreadMessageW(DWORD tid,UINT message,WPARAM wparam,LPARAM lparam)
{
    return post_guest_message((HWND)(ULONG_PTR)tid,GUEST_MESSAGE_POST_THREAD,message,wparam,lparam);
}

BOOL WINAPI ChangeWindowMessageFilter(UINT message,DWORD action)
{
    if (message>0xffff || (action!=MSGFLT_ADD && action!=MSGFLT_REMOVE))
        SetLastError(ERROR_INVALID_PARAMETER);
    else
        /* The compact guest has no UIPI policy to change. */
        SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

BOOL WINAPI ChangeWindowMessageFilterEx(HWND hwnd,UINT message,DWORD action,CHANGEFILTERSTRUCT *change)
{
    if (message>0xffff || action>MSGFLT_DISALLOW || (change && change->cbSize!=sizeof(*change)))
        SetLastError(ERROR_INVALID_PARAMETER);
    else if (!IsWindow(hwnd))
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    else
        /* As for the process-wide call, there is no UIPI filter in this desktop. */
        SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

#ifdef _WIN64
UINT_PTR WINAPI wine_delegate_input(void *,void *,void *,void *,void *,void *);
/* InputStateManager registers a thread and a callback for QS_POINTER.
 * Use Wine's registration stub only for this class of packets, which the
 * browser does not produce. Mouse and keyboard still use the HWND queues. */
UINT_PTR WINAPI DelegateInput(HWND window,void *arg2,void *arg3,void *arg4,void *arg5,void *arg6)
{
#ifdef _WIN64
    if (window && (UINT_PTR)window<=UINT32_MAX && arg2 && arg3 &&
        (DWORD)(UINT_PTR)arg5==QS_POINTER && !(DWORD)(UINT_PTR)arg6 &&
        GetThreadDesktop((DWORD)(UINT_PTR)window))
        return wine_delegate_input(window,arg2,arg3,arg4,arg5,arg6);
#endif
    if (IsWindow(window)) SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    else SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return 0;
}

BOOL WINAPI HandleDelegatedInput(void *input)
{
    SetLastError(input ? ERROR_CALL_NOT_IMPLEMENTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOL WINAPI RegisterTouchPadCapable(BOOL capable)
{
    SetLastError(capable ? ERROR_CALL_NOT_IMPLEMENTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}

#endif

/* The Wine queue stores the guest TIMERPROC as the opaque WM_TIMER value.
 * DispatchMessage calls it in the guest address space. */
UINT_PTR WINAPI SetTimer(HWND hwnd,UINT_PTR id,UINT period,TIMERPROC callback)
{
    if (period<USER_TIMER_MINIMUM) period=USER_TIMER_MINIMUM;
    if (period>USER_TIMER_MAXIMUM) period=USER_TIMER_MAXIMUM;
    UINT64 proc=(UINT_PTR)callback;
    unsigned args[]={(unsigned)id,(unsigned)((UINT64)id>>32),period,(unsigned)proc,(unsigned)(proc>>32)};
    unsigned error=GuiRequest(hwnd,GUI_GUEST_MESSAGE,GUEST_MESSAGE_SET_TIMER,args);
    if (error) {
        SetLastError(error>=0xc0000000 ? RtlNtStatusToDosError(error) : error);
        return 0;
    }
    UINT_PTR result=((UINT64)args[1]<<32)|args[0];
    return result ? result : TRUE;
}

UINT_PTR WINAPI SetCoalescableTimer(HWND hwnd,UINT_PTR id,UINT period,TIMERPROC callback,ULONG tolerance)
{
    /* Wine NtUserSetTimer schedules the requested period without applying
     * optional coalescing slack. Both entry points share IDs and WM_TIMER. */
    return SetTimer(hwnd,id,period,callback);
}

BOOL WINAPI KillTimer(HWND hwnd,UINT_PTR id)
{
    unsigned args[]={(unsigned)id,(unsigned)((UINT64)id>>32),0,0,0};
    unsigned error=GuiRequest(hwnd,GUI_GUEST_MESSAGE,GUEST_MESSAGE_KILL_TIMER,args);
    if (error) SetLastError(error>=0xc0000000 ? RtlNtStatusToDosError(error) : error);
    return !error;
}

static BOOL NtUserGetMessage(MSG *msg,HWND filter,UINT first,UINT last)
{
    if (!msg || !read_guest_message(msg,filter,first,last,PM_REMOVE,GUEST_MESSAGE_GET)) return -1;
    return msg->message!=WM_QUIT;
}
/* Keep both brush handles and raw COLORREFs on the shell palette. */
static const COLORREF system_colors[]={
#define COLOR_ALTERNATEBTNFACE 25
#include "windows-colors.inc"
#undef COLOR_ALTERNATEBTNFACE
};
COLORREF WINAPI GetSysColor(int index)
{
    return (unsigned)index<ARRAY_SIZE(system_colors) ? system_colors[index] : 0;
}
#ifdef _WIN64
__declspec(dllimport) HBRUSH WINAPI ExecuteSystemColorBrush(UINT,COLORREF);
#else
HBRUSH GuestColorBrush(UINT,COLORREF);
#define ExecuteSystemColorBrush GuestColorBrush
#endif
HBRUSH WINAPI GetSysColorBrush(int index)
{
    return (unsigned)index<ARRAY_SIZE(system_colors) ? ExecuteSystemColorBrush(index,system_colors[index]) : NULL;
}
#define SYSCOLOR_GetPen(index) CreatePen(PS_SOLID,1,GetSysColor(index))
#include "wine-user32-edges.inc"
#undef SYSCOLOR_GetPen
#ifdef _WIN64
#define RegisterClassExW register_class_ex_w
#define is_window IsWindow
#define FIXME(...) ((void)0)
#include "wine-user32-dispatch.inc"
#undef FIXME
#undef is_window
#endif
#define MAX_ATOM_LEN 255 /* Wine user32/class.c */
#include "wine-user32.inc"
#undef MAX_ATOM_LEN
#undef RegisterClassExW

static void set_resize_state(const MSG *msg)
{
    unsigned reply[4];
    if (!GuiRequest(msg->hwnd,GUI_WINDOW_STYLE,0,reply)) return;
    DWORD style=reply[0] & ~WS_MAXIMIZE;
    if (msg->wParam==SIZE_MAXIMIZED) style|=WS_MAXIMIZE;
    if (style!=reply[0]) GuiRequest(msg->hwnd,GUI_WINDOW_STYLE,style,NULL);
}
/* Wine's CallWindowProc resolves both raw procedures and NTUSER thunk
 * handles. Execute currently registers raw guest procedures only. */
LRESULT WINAPI CallWindowProcW(WNDPROC proc,HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    return proc ? proc(hwnd,msg,wparam,lparam) : 0;
}
LRESULT WINAPI CallWindowProcA(WNDPROC proc,HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    return CallWindowProcW(proc,hwnd,msg,wparam,lparam);
}

#ifndef _WIN64
static void frame_size(HWND,int *,int *);
#endif
#define WM_SYSTIMER 0x0118
DWORD DisplayTicks(void);
static LRESULT dispatch_message(const MSG *msg,BOOL ansi)
{
    if (!msg) return 0;
    /* A timer callback takes precedence over a window procedure, even for
     * thread timers (no HWND). Like Wine, pass the current tick, not MSG.time. */
    if (msg->lParam && (msg->message==WM_TIMER || (!ansi && msg->message==WM_SYSTIMER))) {
        TIMERPROC proc=(TIMERPROC)msg->lParam;
        proc(msg->hwnd,msg->message,msg->wParam,DisplayTicks());
        return 0;
    }
    if (msg->message==0x80000001) {
#ifdef _WIN64
#ifndef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
        __declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
#endif
        unsigned size=(unsigned)msg->lParam;
        const unsigned resize=msg->wParam==SIZE_MAXIMIZED ? GUI_RESIZE_MAXIMIZED : GUI_RESIZE;
        RECT previous,outer;
        if (!GetWindowRect(msg->hwnd,&previous) ||
            !DisplayResizeDC(DisplayWindowDC(msg->hwnd),LOWORD(size),HIWORD(size)) ||
            !GuiRequest(msg->hwnd,resize,size,NULL)) return 0;
        set_resize_state(msg);
        /* A desktop resize is a position change too. Custom frames lay out
         * their child windows here, before DefWindowProc sends WM_SIZE. */
        if (!GetWindowRect(msg->hwnd,&outer)) return 0;
        WINDOWPOS changed={msg->hwnd,NULL,outer.left,outer.top,outer.right-outer.left,
                           outer.bottom-outer.top,SWP_NOACTIVATE|SWP_NOZORDER};
        if (previous.left==outer.left && previous.top==outer.top)
            changed.flags|=SWP_NOMOVE|WINDOW_POSITION_NOCLIENTMOVE;
        SendMessageW(msg->hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)&changed);
        return InvalidateRect(msg->hwnd,NULL,FALSE);
#else
        set_resize_state(msg);
        int dx,dy;
        frame_size(msg->hwnd,&dx,&dy);
        return SetWindowPos(msg->hwnd,NULL,0,0,LOWORD(msg->lParam)+dx,HIWORD(msg->lParam)+dy,
                            SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
#endif
    }
    WNDPROC proc=msg->hwnd ? window_procedure(msg->hwnd) : NULL;
    return CallWindowProcW(proc,msg->hwnd,msg->message,msg->wParam,msg->lParam);
}
LRESULT WINAPI DispatchMessageA(const MSG *msg) { return dispatch_message(msg,TRUE); }
LRESULT WINAPI DispatchMessageW(const MSG *msg) { return dispatch_message(msg,FALSE); }
#ifndef _WIN64
static void handle_window_pos_changed(HWND,const WINDOWPOS *);
#endif
INT ReadWindowCaption(HWND,LPWSTR,INT);
static WCHAR *caption_to_wide(LPCSTR text)
{
    INT size=MultiByteToWideChar(CP_ACP,0,text,-1,NULL,0);
    if (size<=0) return NULL;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,size*sizeof(WCHAR));
    if (wide && MultiByteToWideChar(CP_ACP,0,text,-1,wide,size)) return wide;
    HeapFree(GetProcessHeap(),0,wide);
    return NULL;
}
BOOL WriteWindowCaption(HWND,LPCWSTR);

static BOOL is_caption_message(UINT msg)
{
    return msg==WM_GETTEXT || msg==WM_GETTEXTLENGTH || msg==WM_SETTEXT;
}
#ifdef _WIN64
static char *caption_to_ansi(LPCWSTR text)
{
    INT size=WideCharToMultiByte(CP_ACP,0,text,-1,NULL,0,NULL,NULL);
    if (size<=0) return NULL;
    char *ansi=HeapAlloc(GetProcessHeap(),0,size);
    if (ansi && WideCharToMultiByte(CP_ACP,0,text,-1,ansi,size,NULL,NULL)) return ansi;
    HeapFree(GetProcessHeap(),0,ansi);
    return NULL;
}

#endif
static BOOL get_guest_wndproc(HWND hwnd,WNDPROC *proc,BOOL *ansi)
{
    unsigned address[4];
    if (!GuiRequest(hwnd,GUI_GET_WNDPROC,0,address)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    *proc=(WNDPROC)(UINT_PTR)(((UINT64)address[1]<<32)|address[0]);
    *ansi=!!address[2];
    return *proc!=NULL;
}
/* Only the calling GUI thread can directly call its own WndProc.
 * Foreign processes return their caption without sending WM_GETTEXT. */
static BOOL caption_target(HWND hwnd,WNDPROC *proc,BOOL *ansi,BOOL writing)
{
    DWORD pid=0,tid=GetWindowThreadProcessId(hwnd,&pid);
    if (!tid) return FALSE;
    *proc=NULL;
    *ansi=FALSE;
    if (pid!=GetCurrentProcessId()) {
        if (writing) SetLastError(ERROR_ACCESS_DENIED);
        return !writing;
    }
    if (tid!=GetCurrentThreadId()) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    return get_guest_wndproc(hwnd,proc,ansi);
}

#if !defined(EXECUTE_USER32_UPDOWN_FIXTURE) && !defined(EXECUTE_USER32_NOTIFY_FIXTURE) && !defined(EXECUTE_USER32_EDIT_FIXTURE)
static LRESULT send_window_timed(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam,UINT timeout,BOOL *sent)
{
    WNDPROC proc;
    BOOL ansi;
    *sent=FALSE;
    if (hwnd==HWND_BROADCAST || hwnd==(HWND)(LONG_PTR)-1) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    DWORD pid=0,tid=GetWindowThreadProcessId(hwnd,&pid);
    if (!tid) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (pid!=GetCurrentProcessId() && msg!=GUEST_SET_PARENT_MESSAGE && msg!=GUEST_ORDER_CHILD_MESSAGE &&
        !(msg==WM_RENDERFORMAT && wparam==CF_UNICODETEXT && !lparam && timeout<=5000)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    if (tid!=GetCurrentThreadId()) {
        unsigned args[]={msg,(UINT)wparam,(UINT)((UINT64)wparam>>32),(UINT)lparam,(UINT)((UINT64)(UINT_PTR)lparam>>32),timeout};
        unsigned status=GuiRequest(hwnd,GUI_GUEST_MESSAGE,GUEST_MESSAGE_SEND,args);
        while (status==0x103) { /* STATUS_PENDING */
            MSG nested;
            read_guest_message(&nested,NULL,0,0,PM_QS_SENDMESSAGE,GUEST_MESSAGE_PEEK);
            status=GuiRequest(NULL,GUI_GUEST_MESSAGE,GUEST_MESSAGE_RESULT,args);
        }
        if (status) {
            SetLastError(status==0x102 ? ERROR_TIMEOUT : status>=0xc0000000 ? RtlNtStatusToDosError(status) : status);
            return 0;
        }
        *sent=TRUE;
        return (LRESULT)((UINT64)args[1]<<32|args[0]);
    }
    if (!get_guest_wndproc(hwnd,&proc,&ansi)) return 0;
#ifdef _WIN64
    if (ansi) { SetLastError(ERROR_NOT_SUPPORTED); return 0; }
#endif
    *sent=TRUE;
    return send_hooked_window_message(proc,hwnd,msg,wparam,lparam);
}

LRESULT WINAPI SendMessageW(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    BOOL sent;
    return send_window_timed(hwnd,msg,wparam,lparam,INFINITE,&sent);
}
#define GUEST_SEND_TIMED
#endif

LRESULT WINAPI SendMessageTimeoutW(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT flags,UINT timeout,DWORD_PTR *result)
{
    if (flags & ~(SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_NOTIMEOUTIFNOTHUNG|SMTO_ERRORONEXIT)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
#ifdef GUEST_SEND_TIMED
    BOOL sent;
    LRESULT value=send_window_timed(hwnd,msg,wp,lp,timeout,&sent);
    if (!sent) return 0;
#else
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    LRESULT value=SendMessageW(hwnd,msg,wp,lp);
#endif
    if (result) *result=value;
    return 1;
}

static BOOL queue_window_notification(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    unsigned args[]={msg,(unsigned)wparam,(unsigned)((UINT64)wparam>>32),
        (unsigned)lparam,(unsigned)((UINT64)lparam>>32)};
    unsigned error=GuiRequest(hwnd,GUI_GUEST_MESSAGE,GUEST_MESSAGE_NOTIFY,args);
    if (error) SetLastError(error>=0xc0000000 ? RtlNtStatusToDosError(error) : error);
    return !error;
}

#ifdef _WIN64
/* Wine win32u/message.c rejects pointer messages for MSG_NOTIFY and calls
 * the window procedure directly when the caller owns the target thread. */
BOOL WINAPI SendNotifyMessageW(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam)
{
    WNDPROC proc;
    BOOL ansi;
    if (is_pointer_message(msg,wparam)) {
        SetLastError(ERROR_MESSAGE_SYNC_ONLY);
        return FALSE;
    }
    if (hwnd==HWND_BROADCAST || hwnd==(HWND)(LONG_PTR)-1) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId())
        return queue_window_notification(hwnd,msg,wparam,lparam);
    if (!caption_target(hwnd,&proc,&ansi,TRUE)) return FALSE;
    if (ansi) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    send_hooked_window_message(proc,hwnd,msg,wparam,lparam);
    return TRUE;
}

BOOL WINAPI SendMessageCallbackW(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam,SENDASYNCPROC callback,
                                ULONG_PTR data)
{
    WNDPROC proc;
    BOOL ansi;
    if (is_pointer_message(msg,wparam)) {
        SetLastError(ERROR_MESSAGE_SYNC_ONLY);
        return FALSE;
    }
    if (hwnd==HWND_BROADCAST || hwnd==(HWND)(LONG_PTR)-1) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    /* Wine queues this callback form even on the destination's own thread. */
    if (!callback && (data==1 || GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()))
        return queue_window_notification(hwnd,msg,wparam,lparam);
    if (!caption_target(hwnd,&proc,&ansi,TRUE)) return FALSE;
    if (ansi) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    const LRESULT result=send_hooked_window_message(proc,hwnd,msg,wparam,lparam);
    if (callback) callback(hwnd,msg,data,result);
    return TRUE;
}
#endif
static INT copy_caption(HWND hwnd,WNDPROC proc,BOOL source_ansi,BOOL output_ansi,void *out,INT cap)
{
    if (out && cap<=0) return 0;
    INT maximum=source_ansi ? 4*GUEST_WINDOW_CAPTION_MAX : GUEST_WINDOW_CAPTION_MAX;
#ifndef EXECUTE_USER32_EDIT_FIXTURE
    if (proc && edit_state(hwnd)) maximum=INT_MAX-1;
#endif
    if (source_ansi==output_ansi) {
        if (!out) {
            LRESULT size=proc ? proc(hwnd,WM_GETTEXTLENGTH,0,0) : ReadWindowCaption(hwnd,NULL,0);
            return size<0 ? 0 : size>maximum ? maximum : size;
        }
        if (cap>maximum+1) cap=maximum+1;
        if (proc) return proc(hwnd,WM_GETTEXT,cap,(LPARAM)out);
        return ReadWindowCaption(hwnd,out,cap);
    }
    LRESULT size=proc ? proc(hwnd,WM_GETTEXTLENGTH,0,0) : ReadWindowCaption(hwnd,NULL,0);
    if (size<=0) return 0;
    if (size>maximum) size=maximum;
    const INT unit=source_ansi ? 1 : sizeof(WCHAR);
    const INT capacity=(INT)size+1;
    void *buffer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(SIZE_T)unit*capacity);
    if (!buffer) return 0;
    LRESULT read=proc ? proc(hwnd,WM_GETTEXT,capacity,(LPARAM)buffer)
                      : ReadWindowCaption(hwnd,buffer,capacity);
    INT count=0;
    if (read>0 && read<capacity && output_ansi) {
        /* Use the same guest ACP for sizing and copying. The standalone
         * NTDLL fallback can be UTF-8 while KernelBase uses the guest ACP. */
        count=WideCharToMultiByte(CP_ACP,0,buffer,read,NULL,0,NULL,NULL);
        if (out) {
            INT prefix=read;
            if (count>=cap) {
                INT lo=0,hi=read;
                while (lo<hi) {
                    INT mid=(lo+hi+1)/2;
                    if (WideCharToMultiByte(CP_ACP,0,buffer,mid,NULL,0,NULL,NULL)<cap) lo=mid;
                    else hi=mid-1;
                }
                prefix=lo;
                WCHAR *wide=buffer;
                if (prefix>0 && prefix<read && wide[prefix-1]>=0xd800 && wide[prefix-1]<=0xdbff &&
                    wide[prefix]>=0xdc00 && wide[prefix]<=0xdfff) --prefix;
            }
            count=prefix ? WideCharToMultiByte(CP_ACP,0,buffer,prefix,out,cap-1,NULL,NULL) : 0;
            ((char *)out)[count]=0;
        }
    } else if (read>0 && read<capacity) {
        count=MultiByteToWideChar(CP_ACP,0,buffer,read,NULL,0);
        if (out && count<cap) {
            if (count) count=MultiByteToWideChar(CP_ACP,0,buffer,read,out,cap-1);
            ((WCHAR *)out)[count]=0;
        } else if (out) {
            WCHAR *wide=HeapAlloc(GetProcessHeap(),0,count*sizeof(WCHAR));
            if (!wide) count=0;
            else {
                count=MultiByteToWideChar(CP_ACP,0,buffer,read,wide,count);
                if (count>=cap) count=cap-1;
                for (INT i=0;i<count;i++) ((WCHAR *)out)[i]=wide[i];
                HeapFree(GetProcessHeap(),0,wide);
            }
            ((WCHAR *)out)[count]=0;
        }
    }
    HeapFree(GetProcessHeap(),0,buffer);
    return count;
}
static LRESULT default_caption(HWND hwnd,UINT msg,WPARAM w,LPARAM l,BOOL ansi)
{
    if (msg==WM_SETTEXT) {
        if (!ansi || !l) return WriteWindowCaption(hwnd,(LPCWSTR)l);
        WCHAR *wide=caption_to_wide((LPCSTR)l);
        if (!wide) return FALSE;
        BOOL changed=WriteWindowCaption(hwnd,wide);
        HeapFree(GetProcessHeap(),0,wide);
        return changed;
    }
    if (msg==WM_GETTEXT) {
        if (!l || !w) return 0;
        if (ansi) *(char *)l=0;
        else *(WCHAR *)l=0;
        return copy_caption(hwnd,NULL,FALSE,ansi,(void *)l,w>INT_MAX ? INT_MAX : w);
    }
    return copy_caption(hwnd,NULL,FALSE,ansi,NULL,0);
}
static INT get_window_text(HWND hwnd,void *out,INT cap,BOOL ansi)
{
    if (!out || cap<=0) return 0;
    if (ansi) *(char *)out=0;
    else *(WCHAR *)out=0;
    WNDPROC proc;
    BOOL source_ansi;
    if (!caption_target(hwnd,&proc,&source_ansi,FALSE)) return 0;
    return copy_caption(hwnd,proc,source_ansi,ansi,out,cap);
}
static INT get_window_text_length(HWND hwnd,BOOL ansi)
{
    WNDPROC proc;
    BOOL source_ansi;
    if (!caption_target(hwnd,&proc,&source_ansi,FALSE)) return 0;
    return copy_caption(hwnd,proc,source_ansi,ansi,NULL,0);
}
#ifdef _WIN64
LRESULT WINAPI SendMessageA(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    WNDPROC proc;
    BOOL ansi;
    DWORD pid=0,tid=GetWindowThreadProcessId(hwnd,&pid);
    if (!tid || pid!=GetCurrentProcessId()) return SendMessageW(hwnd,msg,wp,lp);
    if (!get_guest_wndproc(hwnd,&proc,&ansi)) return 0;
    if (ansi) {
        if (tid==GetCurrentThreadId()) return send_hooked_window_message(proc,hwnd,msg,wp,lp);
        return SendMessageW(hwnd,msg,wp,lp);
    }
    if (msg==WM_GETTEXTLENGTH) return copy_caption(hwnd,SendMessageW,FALSE,TRUE,NULL,0);
    if (msg==WM_GETTEXT) {
        if (!wp || !lp) return 0;
        *(char *)lp=0;
        return copy_caption(hwnd,SendMessageW,FALSE,TRUE,(void *)lp,wp>INT_MAX ? INT_MAX : wp);
    }
    BOOL text=msg==WM_SETTEXT || msg==WM_DEVMODECHANGE || msg==WM_SETTINGCHANGE ||
              msg==EM_REPLACESEL;
    if (msg==CB_ADDSTRING || msg==CB_INSERTSTRING || msg==CB_FINDSTRING ||
        msg==CB_FINDSTRINGEXACT || msg==CB_SELECTSTRING) {
        LONG style=GetWindowLongW(hwnd,GWL_STYLE);
        text=!(style&(CBS_OWNERDRAWFIXED|CBS_OWNERDRAWVARIABLE)) || (style&CBS_HASSTRINGS);
    }
    if (msg==LB_ADDSTRING || msg==LB_INSERTSTRING || msg==LB_FINDSTRING ||
        msg==LB_FINDSTRINGEXACT || msg==LB_SELECTSTRING) {
        LONG style=GetWindowLongW(hwnd,GWL_STYLE);
        text=!(style&(LBS_OWNERDRAWFIXED|LBS_OWNERDRAWVARIABLE)) || (style&LBS_HASSTRINGS);
    }
    if (text && lp) {
        WCHAR *wide=caption_to_wide((LPCSTR)lp);
        if (!wide) return 0;
        LRESULT result=SendMessageW(hwnd,msg,wp,(LPARAM)wide);
        HeapFree(GetProcessHeap(),0,wide);
        return result;
    }
    if (msg==WM_CHAR || msg==WM_SYSCHAR || msg==WM_DEADCHAR || msg==WM_SYSDEADCHAR) {
        char bytes[]={(char)wp,(char)(wp>>8)};
        WCHAR value;
        if (!MultiByteToWideChar(CP_ACP,0,bytes,bytes[1] ? 2 : 1,&value,1)) return 0;
        wp=value;
    }
    return SendMessageW(hwnd,msg,wp,lp);
}

static BOOL set_window_text(HWND hwnd,const void *text,BOOL ansi)
{
    WNDPROC proc;
    BOOL target_ansi;
    if (!caption_target(hwnd,&proc,&target_ansi,TRUE)) return FALSE;
    if (!text || ansi==target_ansi) return !!proc(hwnd,WM_SETTEXT,0,(LPARAM)text);
    void *converted=target_ansi ? (void *)caption_to_ansi(text) : (void *)caption_to_wide(text);
    if (!converted) return FALSE;
    const BOOL written=!!proc(hwnd,WM_SETTEXT,0,(LPARAM)converted);
    HeapFree(GetProcessHeap(),0,converted);
    return written;
}
#endif
INT WINAPI GetWindowTextW(HWND hwnd,LPWSTR text,INT capacity) { return get_window_text(hwnd,text,capacity,FALSE); }
INT WINAPI GetWindowTextA(HWND hwnd,LPSTR text,INT capacity) { return get_window_text(hwnd,text,capacity,TRUE); }
INT WINAPI GetWindowTextLengthW(HWND hwnd) { return get_window_text_length(hwnd,FALSE); }
INT WINAPI GetWindowTextLengthA(HWND hwnd) { return get_window_text_length(hwnd,TRUE); }
#ifdef _WIN64
BOOL WINAPI SetWindowTextW(HWND hwnd,LPCWSTR text) { return set_window_text(hwnd,text,FALSE); }
BOOL WINAPI SetWindowTextA(HWND hwnd,LPCSTR text) { return set_window_text(hwnd,text,TRUE); }
INT WINAPI InternalGetWindowText(HWND hwnd,LPWSTR text,INT capacity)
{
    return capacity>0 ? ReadWindowCaption(hwnd,text,capacity) : 0;
}

/* Wine dispatches to the actual child including any application subclass.
 * Same-thread Unicode calls can forward control-specific messages directly. */
LRESULT WINAPI SendDlgItemMessageW(HWND dialog,INT id,UINT message,WPARAM wparam,LPARAM lparam)
{
    const HWND child=GetDlgItem(dialog,id);
    WNDPROC proc;
    BOOL ansi;
    if (!child || !caption_target(child,&proc,&ansi,TRUE)) return 0;
    if (ansi) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return 0;
    }
    return send_hooked_window_message(proc,child,message,wparam,lparam);
}
static LRESULT dlg_item_text_message(HWND dialog,INT id,UINT message,WPARAM wparam,LPARAM lparam)
{
    /* Preserve the compact convenience getter's buffer guards. The raw
     * SendDlgItemMessageW API forwards the two arguments unchanged. */
    if (message==WM_GETTEXT && (!lparam || (INT)wparam<=0)) return 0;
    return SendDlgItemMessageW(dialog,id,message,wparam,lparam);
}
#define SendDlgItemMessageW dlg_item_text_message
#include "wine-user32-dialog-text.inc"
#undef SendDlgItemMessageW
#endif
#include "user32-dialog-int.h"

/* Windows 11 XORs the alternate pixels with 0xf0, even when the DC's
 * background color is white. Drawing twice must restore the exact bytes. */
BOOL WINAPI DrawFocusRect(HDC dc,const RECT *rect)
{
    if (!rect) return FALSE;
    const LOGBRUSH brush={BS_SOLID,RGB(240,240,240),0};
    HPEN pen=ExtCreatePen(PS_COSMETIC|PS_ALTERNATE,1,&brush,0,NULL);
    if (!pen) return FALSE;
    HBRUSH old_brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    HPEN old_pen=old_brush ? SelectObject(dc,pen) : NULL;
    BOOL painted=FALSE;
    if (old_pen) {
        const INT rop=SetROP2(dc,R2_XORPEN);
        const INT background=SetBkMode(dc,TRANSPARENT);
        if (rop && background) painted=Rectangle(dc,rect->left,rect->top,rect->right,rect->bottom);
        if (background) SetBkMode(dc,background);
        if (rop) SetROP2(dc,rop);
        SelectObject(dc,old_pen);
    }
    if (old_brush) SelectObject(dc,old_brush);
    DeleteObject(pen);
    return painted;
}
#ifdef _WIN64
#include "user32-frame-track.h"
#endif
#include "user32-draw-text.h"
#include "wine-user32-draw-text.inc"
#include "user32-accelerators.h"
#define TRACE_(channel) TRACE
#include "wine-user32-accelerators.inc"
#undef TRACE_
LRESULT WINAPI DefWindowProcW(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_QUERYUISTATE) return (ULONG_PTR)GetPropW(hwnd,L"ui_state");
    if (msg==WM_CHANGEUISTATE || msg==WM_UPDATEUISTATE) {
        if (msg==WM_CHANGEUISTATE) {
            if (GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD) {
                HWND parent=GetParent(hwnd);
                if (parent) return SendMessageW(parent,msg,w,l);
            }
            return SendMessageW(hwnd,WM_UPDATEUISTATE,w,l);
        }
        UINT previous=(UINT)(ULONG_PTR)GetPropW(hwnd,L"ui_state");
        UINT mask=HIWORD(w)&(UISF_HIDEFOCUS|UISF_HIDEACCEL|UISF_ACTIVE);
        UINT flags;
        switch (LOWORD(w)) {
        case UIS_SET: flags=previous|mask; break;
        case UIS_CLEAR: flags=previous&~mask; break;
        case UIS_INITIALIZE: flags=UISF_HIDEFOCUS|UISF_HIDEACCEL; break;
        default: return 0;
        }
        if (flags!=previous) {
            if (flags) SetPropW(hwnd,L"ui_state",(HANDLE)(ULONG_PTR)flags);
            else RemovePropW(hwnd,L"ui_state");
            InvalidateRect(hwnd,NULL,FALSE);
        }
        HWND *children=list_window_children(hwnd);
        if (children) {
            for (UINT i=0;children[i];i++)
                if (GetParent(children[i])==hwnd) SendMessageW(children[i],msg,w,l);
            HeapFree(GetProcessHeap(),0,children);
        }
        return 0;
    }
    /* Wine user32/defwnd.c: deliver an unconsumed IME result to Unicode controls. */
    if (msg==WM_IME_CHAR) { PostMessageW(hwnd,WM_CHAR,w,l); return 0; }
#ifdef _WIN64
    if (msg>=WM_POINTERUPDATE && msg<=WM_POINTERHWHEEL) {
        WNDPROC handler=(WNDPROC)InterlockedCompareExchangePointer(&natural_input_handler,NULL,NULL);
        if (handler) return handler(hwnd,msg,w,l);
    }
    if (msg==WM_GESTURE) {
        CloseGestureInfoHandle((HGESTUREINFO)l);
        return 0;
    }
    if (msg==WM_NCHITTEST) return HTCLIENT;
    if (msg==WM_ERASEBKGND) {
        HBRUSH background=class_background_brush(hwnd);
        RECT client;
        return background && GetClientRect(hwnd,&client) && FillRect((HDC)w,&client,background);
    }
#endif
    if (is_caption_message(msg)) return default_caption(hwnd,msg,w,l,FALSE);
    if (msg==WM_NCCALCSIZE) return default_nc_calc_size(hwnd,(RECT *)l);
    if (msg==WM_SETREDRAW) {
        GuiRequest(hwnd,GUI_SET_REDRAW,!!w,NULL);
        return 0;
    }
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        if (BeginPaint(hwnd,&paint)) EndPaint(hwnd,&paint);
        return 0;
    }
#ifndef _WIN64
    if(msg==WM_WINDOWPOSCHANGED){handle_window_pos_changed(hwnd,(const WINDOWPOS *)l);return 0;}
#endif
#ifdef EXECUTE_USER32_CHILD_POSITION_FIXTURE
    if (msg==WM_WINDOWPOSCHANGED && l) {
        child_position_default_changed(hwnd,(const WINDOWPOS *)l);
        return 0;
    }
#endif
#if defined(_WIN64) && !defined(EXECUTE_USER32_CHILD_POSITION_FIXTURE)
    if (msg==WM_WINDOWPOSCHANGED && l) {
        window_position_changed(hwnd,(const WINDOWPOS *)l);
        return 0;
    }
#endif
    if (msg==WM_MOUSEACTIVATE) {
        if (GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD) {
            HWND parent=GetParent(hwnd);
            if (parent && parent!=GetDesktopWindow()) {
                LRESULT result=SendMessageW(parent,msg,w,l);
                if (result) return result;
            }
        }
        return HIWORD(l)==WM_LBUTTONDOWN && LOWORD(l)==HTCAPTION ? MA_NOACTIVATE : MA_ACTIVATE;
    }
    if (msg==WM_CLOSE) { DestroyWindow(hwnd); return 0; }
#ifdef _WIN64
    if (msg==WM_NCLBUTTONDOWN) {
        if (w==HTCAPTION) return SendMessageW(hwnd,WM_SYSCOMMAND,SC_MOVE+HTCAPTION,l);
        if (w>=HTLEFT && w<=HTBOTTOMRIGHT)
            return SendMessageW(hwnd,WM_SYSCOMMAND,SC_SIZE+w-HTLEFT+WMSZ_LEFT,l);
    }
    if (msg==WM_NCLBUTTONDBLCLK && w==HTCAPTION && (GetWindowLongW(hwnd,GWL_STYLE)&WS_MAXIMIZEBOX))
        return SendMessageW(hwnd,WM_SYSCOMMAND,IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE,l);
    if (msg==WM_SYSCOMMAND) {
        const UINT command=w&0xfff0;
        if (command==SC_MOVE || command==SC_SIZE) {
            track_frame(hwnd,command,w&15,l);
            return 0;
        }
        WNDPROC proc=window_procedure(hwnd);
        if (command==SC_CLOSE && proc) return CallWindowProcW(proc,hwnd,WM_CLOSE,0,0);
        if (command==SC_MINIMIZE || command==SC_MAXIMIZE || command==SC_RESTORE) {
            ShowWindow(hwnd,command==SC_MINIMIZE ? SW_MINIMIZE : command==SC_MAXIMIZE ? SW_MAXIMIZE : SW_RESTORE);
            return 0;
        }
    }
#endif
    return msg==WM_NCCREATE;
}
#include "user32-paint.h"
HDC WINAPI GetDC(HWND hwnd)
{
    if (!hwnd || hwnd==GetDesktopWindow()) return ExecuteBorrowWindowDC(NULL);
    DWORD pid=0;
    DWORD tid=GetWindowThreadProcessId(hwnd,&pid);
#if defined(_WIN64) && !defined(EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE)
    if (tid && pid!=GetCurrentProcessId()) {
        HDC dc=ExecuteBorrowWindowDC(hwnd);
        if (!dc) SetLastError(ERROR_ACCESS_DENIED);
        return dc;
    }
#endif
    if (!tid || pid!=GetCurrentProcessId()) {
        SetLastError(tid ? ERROR_CALL_NOT_IMPLEMENTED : ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }
    /* Keep a private class DC on its owning thread. A renderer on a
     * different thread gets its own selection, clip and mapping state. */
    if (tid==GetCurrentThreadId() && (GetClassLongPtrW(hwnd,GCL_STYLE)&CS_OWNDC))
        return DisplayWindowDC(hwnd);
    return ExecuteBorrowWindowDC(hwnd);
}

HDC WINAPI GetDCEx(HWND hwnd,HRGN region,DWORD flags)
{
    /* The surface stores the client pixels. Window DC coordinates include
     * the non-client area rendered by the browser around that surface. */
    const DWORD clipping=flags&(DCX_INTERSECTRGN|DCX_EXCLUDERGN);
    if ((clipping && !region) || clipping==(DCX_INTERSECTRGN|DCX_EXCLUDERGN)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!(flags&(DCX_CACHE|DCX_WINDOW)) && !clipping) return GetDC(hwnd);
    if (hwnd && hwnd==GetDesktopWindow()) hwnd=NULL;
    HDC dc=ExecuteBorrowWindowDC(hwnd);
    if (!dc) return NULL;
    if (hwnd && (flags&DCX_WINDOW)) {
        RECT window;
        POINT point={0};
        if (!GetWindowRect(hwnd,&window) || !ClientToScreen(hwnd,&point) ||
            !SetViewportOrgEx(dc,window.left-point.x,window.top-point.y,NULL)) goto fail;
    }
    if (clipping) {
        if (ExtSelectClipRgn(dc,region,clipping==DCX_EXCLUDERGN ? RGN_DIFF : RGN_AND)==ERROR) goto fail;
        DeleteObject(region);
    }
    return dc;
fail:
    ExecuteReturnWindowDC(hwnd,dc);
    return NULL;
}
HDC WINAPI GetWindowDC(HWND hwnd) { return GetDCEx(hwnd,NULL,DCX_WINDOW|DCX_CACHE); }

INT WINAPI ReleaseDC(HWND hwnd,HDC hdc)
{
    if (!hdc) return 0;
    if (!hwnd || hwnd==GetDesktopWindow()) return ExecuteReturnWindowDC(NULL,hdc);
    HDC owner=DisplayWindowDC(hwnd);
    if (hdc==owner && !(GetClassLongPtrW(hwnd,GCL_STYLE)&CS_OWNDC)) return 0;
#ifndef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
    /* Present while the borrowed backing is still pinned. The owning
     * thread may destroy or resize the window as soon as we release it. */
    RECT client;
    if (ExecuteWindowFromDC(hdc)==hwnd && IsWindowVisible(hwnd) && GetClientRect(hwnd,&client)) {
#ifdef _WIN64
        void *pixels=ExecuteWindowDCPixels(hwnd,hdc,client.right,client.bottom);
#else
        void *pixels=DisplayBits(hdc);
#endif
        if (pixels) SurfacePresent(hwnd,pixels,(SIZE_T)client.right*client.bottom*4);
    }
#endif
    return hdc==owner || ExecuteReturnWindowDC(hwnd,hdc);
}

static BOOL paint_pending_window(HWND hwnd)
{
    DWORD tid=GetWindowThreadProcessId(hwnd,NULL);
    if (!tid) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (tid!=GetCurrentThreadId()) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    unsigned words[4];
    if (!GuiRequest(hwnd,GUI_WINDOW_UPDATE_FLAGS,0,words)) return FALSE;
    if (words[0]) {
        WNDPROC proc=window_procedure(hwnd);
        if (!proc) return FALSE;
        CallWindowProcW(proc,hwnd,WM_PAINT,0,0);
    }
    return TRUE;
}

static BOOL CALLBACK paint_pending_child(HWND hwnd,LPARAM result)
{
    BOOL *ok=(BOOL *)result;
    *ok=paint_pending_window(hwnd);
    return *ok;
}

/* Take the sibling snapshot before sending WM_WINDOWPOSCHANGING to any
 * child. Wine's NtUserScrollWindowEx selects children by the scroll
 * rectangle, independently of the DC clip rectangle. */
static void scroll_children(HWND hwnd,int dx,int dy,const RECT *scroll)
{
    if (!dx && !dy) return;
    HWND *list=list_window_children(hwnd);
    if (!list) return;
    for (ULONG i=0;list[i];i++) {
        RECT r,intersection;
        if (!child_rect(hwnd,list[i],&r) ||
            (scroll && !IntersectRect(&intersection,&r,scroll))) continue;
        SetWindowPos(list[i],NULL,(LONG)((DWORD)r.left+dx),(LONG)((DWORD)r.top+dy),0,0,
                     SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOREDRAW);
    }
    HeapFree(GetProcessHeap(),0,list);
}

/* Compact window-DC subset of Wine win32u/dce.c NtUserScrollWindowEx.
 * The guest paint queue invalidates the full client, even when the
 * uncovered region returned to the caller is smaller. */
int WINAPI ScrollWindowEx(HWND hwnd,int dx,int dy,const RECT *scroll,const RECT *clip,
                          HRGN update,RECT *bounds,UINT flags)
{
    RECT client,area,moved,dest;
    if (!GetClientRect(hwnd,&client)) return ERROR;
    if (clip) IntersectRect(&client,&client,clip);
    if (scroll) IntersectRect(&area,&client,scroll);
    else area=client;
    if ((!dx && !dy) || IsRectEmpty(&area) || !IsWindowVisible(hwnd)) {
        if (bounds) SetRectEmpty(bounds);
        if (update && !SetRectRgn(update,0,0,0,0)) return ERROR;
        return NULLREGION;
    }
    moved=area;
    if ((LONGLONG)area.left+dx<INT_MIN || (LONGLONG)area.right+dx>INT_MAX ||
        (LONGLONG)area.top+dy<INT_MIN || (LONGLONG)area.bottom+dy>INT_MAX) return ERROR;
    OffsetRect(&moved,dx,dy);
    IntersectRect(&dest,&moved,&client);
    HRGN dirty=CreateRectRgnIndirect(&area),copied=CreateRectRgnIndirect(&dest);
    int result=ERROR;
    if (dirty && copied && CombineRgn(dirty,dirty,copied,RGN_DIFF)!=ERROR) {
        if (!IsRectEmpty(&dest)) {
            HDC dc=GetDC(hwnd);
            if (!dc) goto done;
            BOOL ok=BitBlt(dc,dest.left,dest.top,dest.right-dest.left,dest.bottom-dest.top,
                           dc,dest.left-dx,dest.top-dy,SRCCOPY);
            ReleaseDC(hwnd,dc);
            if (!ok) goto done;
        }
        if (update && CombineRgn(update,dirty,NULL,RGN_COPY)==ERROR) goto done;
        result=GetRgnBox(dirty,bounds ? bounds : &area);
        if (result>NULLREGION && (flags&SW_INVALIDATE)) InvalidateRect(hwnd,NULL,!!(flags&SW_ERASE));
    }
done:
    if (copied) DeleteObject(copied);
    if (dirty) DeleteObject(dirty);
    if (result!=ERROR && (flags&SW_SCROLLCHILDREN)) scroll_children(hwnd,dx,dy,scroll);
    return result;
}

BOOL WINAPI ScrollWindow(HWND hwnd,int dx,int dy,const RECT *scroll,const RECT *clip)
{
    /* The legacy API scrolls children only for an implicit client area,
     * including when there is no visible surface to copy. */
    if (!scroll && !IsWindowVisible(hwnd)) {
        RECT client;
        if (!GetClientRect(hwnd,&client)) return FALSE;
        scroll_children(hwnd,dx,dy,NULL);
        return TRUE;
    }
    UINT flags=SW_INVALIDATE|SW_ERASE|(scroll ? 0 : SW_SCROLLCHILDREN);
    return ScrollWindowEx(hwnd,dx,dy,scroll,clip,NULL,NULL,flags)!=ERROR;
}

BOOL WINAPI RedrawWindow(HWND hwnd,const RECT *rect,HRGN region,UINT flags)
{
    const UINT allowed=RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOCHILDREN|RDW_ALLCHILDREN|
                       RDW_INTERNALPAINT|RDW_NOINTERNALPAINT;
    if (!hwnd || rect || region || (flags&~allowed) ||
        ((flags&RDW_INVALIDATE) && !(flags&RDW_NOCHILDREN)) ||
        ((flags&RDW_ALLCHILDREN) && (flags&RDW_NOCHILDREN))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if ((flags&RDW_INVALIDATE) && !InvalidateRect(hwnd,NULL,FALSE)) return FALSE;
    if ((flags&(RDW_INTERNALPAINT|RDW_NOINTERNALPAINT)) &&
        !GuiRequest(hwnd,GUI_INVALIDATE,flags&RDW_INTERNALPAINT ? GUEST_INTERNAL_PAINT : GUEST_NO_INTERNAL_PAINT,NULL))
        return FALSE;
    if (!(flags&RDW_UPDATENOW)) return TRUE;
    if (!paint_pending_window(hwnd)) return FALSE;
    if ((flags&RDW_NOCHILDREN) || !IsWindow(hwnd)) return TRUE;
    if (!(flags&RDW_ALLCHILDREN) && (GetWindowLongW(hwnd,GWL_STYLE)&WS_CLIPCHILDREN)) return TRUE;
    if (!GetWindow(hwnd,GW_CHILD)) return TRUE;
    BOOL child_result=TRUE;
    return EnumChildWindows(hwnd,paint_pending_child,(LPARAM)&child_result) && child_result;
}

BOOL WINAPI UpdateWindow(HWND hwnd)
{
    if (!hwnd) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    return RedrawWindow(hwnd,NULL,NULL,RDW_UPDATENOW|RDW_ALLCHILDREN);
}
HDC WINAPI BeginPaint(HWND hwnd,PAINTSTRUCT *ps)
{
    if (!ps) return NULL;
    unsigned r[4];
#ifdef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
    HDC display_dc=DisplayWindowDC(hwnd);
    if (!wine_gdi_window_paintable(display_dc) || !GuiRequest(hwnd,GUI_BEGIN_PAINT,0,r)) return NULL;
#else
    HDC display_dc=ExecuteBeginWindowPaint(hwnd,r);
    if (!display_dc) return NULL;
#endif
    *ps=(PAINTSTRUCT){.hdc=display_dc,.rcPaint={0,0,r[0],r[1]}};
    /* An internal WM_PAINT does not invalidate the client. Its empty DC
     * must not replace a frame already presented to the same window. */
    if (r[3]&GUEST_PAINT_EMPTY) ps->rcPaint=(RECT){0};
#ifdef _WIN64
    if (r[2]==1) {
        WNDPROC proc=window_procedure(hwnd);
        ps->fErase=proc && !proc(hwnd,WM_ERASEBKGND,(WPARAM)display_dc,0);
    }
#endif
    return display_dc;
}
BOOL WINAPI EndPaint(HWND hwnd,const PAINTSTRUCT *ps)
{
    HDC display_dc=DisplayWindowDC(hwnd);
    if (!display_dc || !ps || ps->hdc!=display_dc) return FALSE;
    if (ps->rcPaint.right<=ps->rcPaint.left || ps->rcPaint.bottom<=ps->rcPaint.top) return TRUE;
#ifdef EXECUTE_USER32_WINE_GDI_WINDOW_FIXTURE
    void *bits=wine_gdi_window_rgba(display_dc,&ps->rcPaint);
    if (!bits) return FALSE;
    SurfacePresent(hwnd,bits,(SIZE_T)ps->rcPaint.right*ps->rcPaint.bottom*4);
#else
    SurfacePresent(hwnd,DisplayBits(display_dc),(SIZE_T)ps->rcPaint.right*ps->rcPaint.bottom*4);
#endif
    return TRUE;
}
void WINAPI PostQuitMessage(int code) { GuiRequest(NULL,GUI_POST_QUIT,code,NULL); }

#ifndef EXECUTE_USER32_EDIT_FIXTURE
BOOL WINAPI TranslateMessage(const MSG *message)
{
    if (!message || message->message<WM_KEYFIRST || message->message>WM_KEYLAST ||
        message->wParam==VK_PROCESSKEY) return FALSE;

    if (message->message==WM_KEYDOWN && message->hwnd &&
        (UINT_PTR)message->hwnd<=UINT32_MAX && message->wParam<=255 &&
        (message->lParam==(LPARAM)(DWORD)message->lParam ||
         message->lParam==(LPARAM)(LONG)message->lParam)) {
        unsigned words[]={(DWORD)message->lParam,message->time};
        GuiRequest(message->hwnd,GUI_TRANSLATE_HOST_TEXT,(unsigned)message->wParam,words);
    }
    return TRUE;
}
#endif

#ifdef EXECUTE_USER32_OWNER_MODAL_FIXTURE
BOOL WINAPI ExecuteEnterOwnerModalFixture(HWND popup)
{
    if (popup && (UINT_PTR)popup<=UINT32_MAX && GuiRequest(popup,GUI_OWNER_MODAL_FIXTURE,OWNER_MODAL_ENTER,NULL))
        return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

typedef void (WINAPI *window_cleanup_fn)(HWND);
static window_cleanup_fn window_scale_cleanup;

void WINAPI ExecuteSetWindowScaleCleanup(window_cleanup_fn cleanup)
{
    __atomic_store_n(&window_scale_cleanup,cleanup,__ATOMIC_RELEASE);
}

static void cleanup_window_scale(HWND hwnd)
{
    window_cleanup_fn cleanup=__atomic_load_n(&window_scale_cleanup,__ATOMIC_ACQUIRE);
    if (cleanup) cleanup(hwnd);
}

#ifdef _WIN64
/* Wine has separate WM_DESTROY (parent first) and WM_NCDESTROY (descendants
 * first) traversals. The server rejects new children beneath marked windows. */
static window_cleanup_fn window_dragdrop_cleanup;

/* USER32 shares one window-services callback across all registered HWNDs.
 * Detach the window before calling out, so cleanup can register other views. */
static SRWLOCK service_lock=SRWLOCK_INIT;
static struct service_window {
    struct service_window *next;
    HWND hwnd;
} *service_windows;
static window_cleanup_fn service_destroy;

static window_cleanup_fn detach_service_window(HWND hwnd)
{
    struct service_window **link=&service_windows;
    while (*link && (*link)->hwnd!=hwnd) link=&(*link)->next;
    if (!*link) return NULL;
    struct service_window *entry=*link;
    *link=entry->next;
    HeapFree(GetProcessHeap(),0,entry);
    window_cleanup_fn cleanup=service_destroy;
    if (!service_windows) service_destroy=NULL;
    return cleanup;
}

BOOL WINAPI SetWindowServicesDestroyCallback(HWND hwnd,window_cleanup_fn callback)
{
    DWORD error=0;
    AcquireSRWLockExclusive(&service_lock);
    if (!IsWindow(hwnd) || (callback && IsWindowInDestroy(hwnd)) ||
        (callback && service_destroy && callback!=service_destroy)) error=ERROR_INVALID_PARAMETER;
    else if (!callback) detach_service_window(hwnd);
    else {
        struct service_window *entry=service_windows;
        while (entry && entry->hwnd!=hwnd) entry=entry->next;
        if (!entry) {
            entry=HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
            if (!entry) error=ERROR_NOT_ENOUGH_MEMORY;
            else {
                *entry=(struct service_window){service_windows,hwnd};
                service_windows=entry;
                service_destroy=callback;
            }
        }
    }
    ReleaseSRWLockExclusive(&service_lock);
    if (error) SetLastError(error);
    return !error;
}

void WINAPI ExecuteSetWindowDragDropCleanup(window_cleanup_fn cleanup)
{
    __atomic_store_n(&window_dragdrop_cleanup,cleanup,__ATOMIC_RELEASE);
}
#endif

static void return_child_focus(HWND hwnd)
{
    if (GetFocus()!=hwnd || !(GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD)) return;
    HWND parent=GetAncestor(hwnd,GA_PARENT);
    SetFocus(parent==GetDesktopWindow() ? NULL : parent);
}

static BOOL notify_guest_destroy_tree(HWND hwnd,BOOL orphan)
{
    unsigned state[4]={0};
    if (!GuiRequest(hwnd,GUI_BEGIN_WINDOW_DESTROY,orphan,state)) return FALSE;
    if (state[0]) ReleaseCapture();
    /* DestroyWindow moves focus to a child's parent before WM_DESTROY.
     * WM_KILLFOCUS can redirect it to a surviving sibling. */
    return_child_focus(hwnd);
    if (!orphan && GetActiveWindow()==hwnd) activate_other_window(hwnd);
#ifdef EXECUTE_USER32_OWNER_MODAL_FIXTURE
    /* Pinned Wine destroys owned popups before the owner's destroy message.
     * The diagnostic asks the server for its tracked edge, not broad guest
     * window enumeration. During unwind a dying owner stays unfocusable. */
    unsigned modal[4];
    if (GuiRequest(hwnd,GUI_OWNER_MODAL_FIXTURE,OWNER_MODAL_QUERY_CHILD,modal) && modal[0]) {
        const HWND child=(HWND)(UINT_PTR)modal[0];
        if (!IsWindowInDestroy(child) && !DestroyWindow(child)) return FALSE;
    }
#endif
    const WNDPROC proc=window_procedure(hwnd);
    if (!proc) return FALSE;
    if (state[1]) proc(hwnd,WM_RENDERALLFORMATS,0,0);
    proc(hwnd,WM_DESTROY,0,0);

    const DWORD tid=GetCurrentThreadId();
    for (HWND child=GetWindow(hwnd,GW_CHILD); child; child=GetWindow(child,GW_HWNDNEXT))
        if (GetWindowThreadProcessId(child,NULL)==tid && !IsWindowInDestroy(child) &&
            !notify_guest_destroy_tree(child,FALSE)) return FALSE;
    /* A focused descendant can give this window focus during recursion.
     * Move it up once more before retiring the child handles. */
    return_child_focus(hwnd);
    return TRUE;
}
static BOOL retire_guest_destroy_tree(HWND hwnd)
{
    const DWORD tid=GetCurrentThreadId();
    for (;;) {
        HWND child=GetWindow(hwnd,GW_CHILD);
        while (child && GetWindowThreadProcessId(child,NULL)!=tid) child=GetWindow(child,GW_HWNDNEXT);
        if (!child) break;
        if (!IsWindowInDestroy(child) || !retire_guest_destroy_tree(child)) return FALSE;
    }
    const WNDPROC proc=window_procedure(hwnd);
    if (!proc) return FALSE;
    const HDC dc=DisplayWindowDC(hwnd);
    const HMENU menu=dc ? DisplayFreeDC(dc) : NULL;
    proc(hwnd,WM_NCDESTROY,0,0);
#ifdef _WIN64
    AcquireSRWLockExclusive(&service_lock);
    window_cleanup_fn cleanup=detach_service_window(hwnd);
    ReleaseSRWLockExclusive(&service_lock);
    if (cleanup) cleanup(hwnd);
#endif
    free_window_extra(hwnd);
    cleanup_window_scale(hwnd);
#ifdef _WIN64
    cleanup=__atomic_load_n(&window_dragdrop_cleanup,__ATOMIC_ACQUIRE);
    if (cleanup) cleanup(hwnd);
#endif
    if (menu) DestroyMenu(menu);
    HMENU system=lookup_system_menu(hwnd);
    if (system) DestroyMenu(system);
    return GuiRequest(hwnd,GUI_RELEASE_WINDOW,0,NULL);
}
static BOOL destroy_guest_window(HWND hwnd,BOOL orphan)
{
    if (!notify_guest_destroy_tree(hwnd,orphan)) return FALSE;
#ifndef EXECUTE_USER32_VISIBLE_CHILD_FIXTURE
    if ((GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD) &&
        !(GetWindowLongW(hwnd,GWL_EXSTYLE)&WS_EX_NOPARENTNOTIFY)) {
        HWND parent=GetParent(hwnd);
        if (parent && !IsWindowInDestroy(parent))
            SendMessageW(parent,WM_PARENTNOTIFY,MAKEWPARAM(WM_DESTROY,GetDlgCtrlID(hwnd)),(LPARAM)hwnd);
    }
    if (!IsWindow(hwnd)) return TRUE;
#endif
    return retire_guest_destroy_tree(hwnd);
}

BOOL WINAPI DestroyWindow(HWND hwnd)
{
    return destroy_guest_window(hwnd,FALSE);
}

LRESULT WINAPI DefWindowProcA(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (is_caption_message(msg)) return default_caption(hwnd,msg,w,l,TRUE);
    return DefWindowProcW(hwnd,msg,w,l);
}

#ifdef _WIN64
static ATOM dialog_class_atom(void);
#endif
#include "user32-class-query.h"
#include "user32-point.h"
HWND WINAPI FindWindowExA(HWND parent,HWND after,LPCSTR name,LPCSTR title)
{
    WCHAR class_name[256];
    LPCWSTR class_w=(LPCWSTR)name;
    if (!IS_INTRESOURCE(name)) {
        if (!MultiByteToWideChar(CP_ACP,0,name,-1,class_name,ARRAY_SIZE(class_name))) return NULL;
        class_w=class_name;
    }
    WCHAR *caption=title ? caption_to_wide(title) : NULL;
    if (title && !caption) return NULL;
    HWND hwnd=FindWindowExW(parent,after,class_w,caption);
    if (caption) HeapFree(GetProcessHeap(),0,caption);
    return hwnd;
}

#include "user32-keyboard-layout.h"
#include "user32-message-box.h"
#include "user32-win-event.h"
#include "user32-system-parameters.h"
#include "wine-adjust-window.inc"
#include "user32-scroll.h"
#ifndef _WIN64
#include "../wow64/window-api.h"
#else
#include "user32-dialog-runtime.h"
#include "user32-dialog-window.h"
#include "wine-user32-dialog-buttons.inc"
#include "user32-ansi.h"
#include "user32-keyboard.h"
#endif

BOOL WINAPI ShowWindowAsync(HWND hwnd,int command)
{
    DWORD thread=GetWindowThreadProcessId(hwnd,NULL);
    if (!thread) return FALSE;
    if (thread!=GetCurrentThreadId()) return queue_window_notification(hwnd,GUEST_SHOW_WINDOW_MESSAGE,command,0);
    ShowWindow(hwnd,command);
    return TRUE;
}

#ifdef _WIN64
#include "user32-defer-window-pos.h"
#include "user32-display-enumeration.h"
#include "user32-display-paths.h"
#endif
#include "user32-menu-items.h"
#include "user32-menu-geometry.h"

#ifdef _WIN64
BOOL WINAPI SetMenu(HWND hwnd,HMENU menu)
{
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_CHILD) return FALSE;
    if (menu && !checked_menu(menu)) return FALSE;
    HDC dc=DisplayWindowDC(hwnd);
    if (!dc || !DisplaySetMenu(dc,menu)) return FALSE;
    /* The detached menu belongs to the application. Only the current menu
     * is released when the window DC is destroyed. */
    GuiRequest(hwnd,GUI_MENU_ITEM_STATE,0,(unsigned *)menu);
    return TRUE;
}

BOOL WINAPI DrawMenuBar(HWND hwnd)
{
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_CHILD) return FALSE;
    GuiRequest(hwnd,GUI_MENU_ITEM_STATE,0,(unsigned *)GetMenu(hwnd));
    return TRUE;
}
#endif

static BOOL change_pointer_capture(HWND hwnd,HWND *previous)
{
    unsigned result[4];
    if (!GuiRequest(hwnd,GUI_POINTER_CAPTURE,0,result)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (result[0]) {
        SetLastError(result[0]);
        return FALSE;
    }
    *previous=(HWND)(UINT_PTR)result[1];
    if (result[1] && result[1]!=result[2])
        SendMessageW(*previous,WM_CAPTURECHANGED,0,(LPARAM)(UINT_PTR)result[2]);
    return TRUE;
}

HWND WINAPI SetCapture(HWND hwnd)
{
    HWND previous=NULL;
    change_pointer_capture(hwnd,&previous);
    return previous;
}

BOOL WINAPI ReleaseCapture(void)
{
    HWND previous;
    return change_pointer_capture(NULL,&previous);
}

HWND WINAPI GetCapture(void)
{
    unsigned result[4];
    return GuiRequest(NULL,GUI_POINTER_CAPTURE,1,result) && !result[0] ?
        (HWND)(UINT_PTR)result[1] : NULL;
}

static struct { LONG timeout; } caret={500}; /* Wine's initial blink period. */
enum { UserThreadStateMessageTime, UserThreadStateExtraInfo };
#define NtUserGetThreadState(state) ((state)==UserThreadStateExtraInfo ? message_value(&message_extra_tls) : (DWORD)message_value(&message_state_tls))
#define NtUserMsgWaitForMultipleObjectsEx MsgWaitForMultipleObjectsEx
#include "wine-user32-message-state.inc"
#undef NtUserMsgWaitForMultipleObjectsEx
#undef NtUserGetThreadState
#ifdef _WIN64
#define NtUserMapVirtualKeyEx MapVirtualKeyExW
#define NtUserGetKeyboardLayout GetKeyboardLayout
static DWORD NtUserGetLastInputTime(void)
{
    unsigned result[4];
    return GuiRequest(NULL,GUI_LAST_INPUT_TIME,0,result) ? result[0] : 0;
}
#define TRACE_(channel) TRACE
#define WARN_(channel) WARN
#define NtUserToUnicodeEx ToUnicodeEx
#include "wine-user32-xaml-input.inc"
#undef NtUserToUnicodeEx
#undef WARN_
#undef TRACE_
#undef NtUserGetKeyboardLayout
#undef NtUserMapVirtualKeyEx
#endif

/* Guest HWNDs use desktop coordinates, with no OneCore visual transform. */
BOOL WINAPI IsOneCoreTransformMode(void)
{
    return FALSE;
}

/* The browser desktop has a single application band. All guest windows
 * participate in its normal HWND ordering, including immersive CoreWindows. */
HWND WINAPI CreateWindowInBand(DWORD ex,LPCWSTR cls,LPCWSTR title,DWORD style,
                              int x,int y,int width,int height,HWND parent,HMENU menu,
                              HINSTANCE instance,void *param,DWORD band)
{
    return CreateWindowExW(ex,cls,title,style,x,y,width,height,parent,menu,instance,param);
}

HWND WINAPI CreateWindowInBandEx(DWORD ex,LPCWSTR cls,LPCWSTR title,DWORD style,
                                int x,int y,int width,int height,HWND parent,HMENU menu,
                                HINSTANCE instance,void *param,DWORD band,DWORD flags)
{
    return CreateWindowInBand(ex,cls,title,style,x,y,width,height,parent,menu,instance,param,band);
}

/* Immersive windows request process-scoped classes after registration.
 * The Wine server already stores classes on the creating process. */
BOOL WINAPI SetClassScope(LPCWSTR name,HINSTANCE instance,DWORD scope)
{
#ifdef _WIN64
    const struct guest_class_resources *res=find_class_resources(name);
    HINSTANCE owner=res ? read_class_info(res).hInstance : NULL;
    if (!res || (instance && owner && owner!=instance)) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    if (scope==2) return TRUE;
#endif
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

#ifdef _WIN64
/* The guest surface applies resize geometry synchronously. Track the
 * CoreWindow layout notification opt-in independently for each window. */
static const WCHAR resize_sync[]=L"Execute.ResizeLayoutSynchronization";
BOOL WINAPI EnableResizeLayoutSynchronization(HWND hwnd,BOOL enabled)
{
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (enabled) return SetPropW(hwnd,resize_sync,(HANDLE)1);
    RemovePropW(hwnd,resize_sync);
    return TRUE;
}
BOOL WINAPI IsResizeLayoutSynchronizationEnabled(HWND hwnd)
{
    return GetPropW(hwnd,resize_sync)!=NULL;
}

/* The browser compositor commits synchronously. There is no kernel
 * DirectComposition fence associated with a guest resize. */
HANDLE WINAPI GetResizeDCompositionSynchronizationObject(HWND hwnd)
{
    if (!IsWindow(hwnd)) SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return NULL;
}

/* Retain the per-window touch policy even on a mouse-only desktop. */
BOOL WINAPI RegisterTouchHitTestingWindow(HWND hwnd,ULONG value)
{
    static const WCHAR name[]=L"Execute.TouchHitTesting";
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (value>TOUCH_HIT_TESTING_NONE) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (value!=TOUCH_HIT_TESTING_DEFAULT) return SetPropW(hwnd,name,(HANDLE)(ULONG_PTR)value);
    RemovePropW(hwnd,name);
    return TRUE;
}

/* DirectManipulation registers process-local callbacks. Mouse input goes
 * through the ordinary Win32 path. No host touch service is involved. */
static SRWLOCK manipulation_lock=SRWLOCK_INIT;
static FARPROC manipulation_callbacks[2];
BOOL WINAPI InitDManipHookEx(BOOL enable,FARPROC first,FARPROC second)
{
    if (enable && (!first || !second)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    AcquireSRWLockExclusive(&manipulation_lock);
    if (manipulation_callbacks[0] && (manipulation_callbacks[0]!=first || manipulation_callbacks[1]!=second)) {
        ReleaseSRWLockExclusive(&manipulation_lock);
        SetLastError(ERROR_ALREADY_ASSIGNED);
        return FALSE;
    }
    manipulation_callbacks[0]=enable ? first : NULL;
    manipulation_callbacks[1]=enable ? second : NULL;
    ReleaseSRWLockExclusive(&manipulation_lock);
    return TRUE;
}

/* CoreWindow releases pointer confinement on resize and focus changes.
 * There is no persistent browser pointer lock to release. */
BOOL WINAPI InternalClipCursor(HWND hwnd,UINT mode,const RECT *bounds)
{
    if (hwnd && !IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (!mode && !bounds) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif
