#include <windows.h>
#include "../../process/process-services.h"
#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwnd(HWND,DWORD);
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallHwndParam(HWND,ULONG_PTR,DWORD);
__declspec(dllimport) ULONG WINAPI NtUserGetProcessDpiAwarenessContext(HANDLE);
__declspec(dllimport) INT WINAPI NtUserGetClassName(HWND,BOOL,void *);
__declspec(dllimport) HWND WINAPI NtUserGetForegroundWindow(void);
__declspec(dllimport) ULONG_PTR WINAPI NtUserGetThreadState(UINT);
__declspec(dllimport) INT WINAPI NtUserInternalGetWindowText(HWND,WCHAR *,INT);
__declspec(dllimport) HWND WINAPI NtUserGetAncestor(HWND,UINT);
__declspec(dllimport) BOOL WINAPI NtUserGetGUIThreadInfo(DWORD, GUITHREADINFO *);
__declspec(dllimport) ULONG_PTR WINAPI NtUserCallNoParam(UINT);
__declspec(dllimport) BOOL WINAPI NtUserGetKeyboardState(BYTE *);
__declspec(dllimport) SHORT WINAPI NtUserGetKeyState(INT);
__declspec(dllimport) HWND WINAPI NtUserSetFocus(HWND);
__declspec(dllimport) HANDLE WINAPI NtUserQueryWindow(HWND,UINT);
#define UNICODE_WINDOW(h) ((BOOL)NtUserCallHwnd(h,WINE_IS_WINDOW_UNICODE_SELECTOR))
#define HUNG_WINDOW(h) ((BOOL)(UINT_PTR)NtUserQueryWindow(h,WINE_WINDOW_IS_HUNG_CLASS))
#define STATE_STYLE(h) ((DWORD)NtUserCallHwndParam(h,(ULONG_PTR)(LONG_PTR)GWL_STYLE,WINE_GET_WINDOW_LONG_W))
#define ICONIC_WINDOW(h) (!!(STATE_STYLE(h)&WS_MINIMIZE))
#define ZOOMED_WINDOW(h) (!!(STATE_STYLE(h)&WS_MAXIMIZE))
__declspec(dllimport) LONG WINAPI NtUserBuildHwndList(
    HANDLE, HWND, BOOL, BOOL, ULONG, ULONG, HWND *, ULONG *);
#define DLG_ID(h) ((INT)NtUserCallHwndParam(h,(ULONG_PTR)(LONG_PTR)GWLP_ID,WINE_GET_WINDOW_LONG_PTR_W))
#define SET_FOCUS NtUserSetFocus
#define KEYBOARD NtUserGetKeyboardState
#define KEY NtUserGetKeyState
#define THREAD_INFO NtUserGetGUIThreadInfo
#define DESKTOP() ((HWND)NtUserCallNoParam(WINE_GET_DESKTOP_WINDOW_SELECTOR))
#define ANCESTOR NtUserGetAncestor
#define VALID(h) ((BOOL)NtUserCallHwnd(h,WINE_NTUSER_IS_WINDOW_SELECTOR))
#define LAST_ACTIVE(h) ((HWND)NtUserCallHwnd(h,WINE_GET_LAST_ACTIVE_POPUP_SELECTOR))
__declspec(dllimport) LRESULT WINAPI NtUserMessageCall(HWND,UINT,WPARAM,LPARAM,void *,DWORD,BOOL);
static LRESULT default_caption(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    return NtUserMessageCall(hwnd,msg,w,l,NULL,WINE_MESSAGE_DEF_WINDOW_PROC,FALSE);
}
#define INTERNAL_TITLE NtUserInternalGetWindowText
#define TITLE_LENGTH(h) ((INT)NtUserCallHwnd(h,WINE_GET_WINDOW_TEXT_LENGTH_SELECTOR))
#define ACTIVE() ((HWND)NtUserGetThreadState(WINE_THREAD_STATE_ACTIVE_WINDOW))
#define FOCUS() ((HWND)NtUserGetThreadState(WINE_THREAD_STATE_FOCUS_WINDOW))
#define FOREGROUND NtUserGetForegroundWindow
static INT class_name(HWND hwnd,WCHAR *buffer,UINT count)
{
    struct { USHORT length,capacity; WCHAR *buffer; } name={0xbeef,count*2,buffer};
    INT result=NtUserGetClassName(hwnd,FALSE,&name);
    if (name.length!=0xbeef || name.capacity!=count*2) ExitProcess(25);
    return result;
}
#define CLASS_NAME class_name
#define WINDOW_DPI(h) ((UINT)NtUserCallHwnd(h,WINE_GET_DPI_FOR_WINDOW_SELECTOR))
#define WINDOW_CONTEXT(h) ((UINT_PTR)NtUserCallHwnd(h,WINE_GET_WINDOW_DPI_CONTEXT_SELECTOR))
#define PROCESS_CONTEXT(h) ((UINT_PTR)NtUserGetProcessDpiAwarenessContext(h))
#define THREAD(h,p) ((DWORD)NtUserCallHwndParam(h,(ULONG_PTR)(p),WINE_GET_WINDOW_THREAD_SELECTOR))
#define WINDOW(h,r) ((HWND)NtUserCallHwndParam(h,r,WINE_GET_WINDOW_RELATIVE_SELECTOR))
#define PARENT(h) ((HWND)NtUserCallHwnd(h,WINE_GET_PARENT_SELECTOR))
#define VISIBLE(h) ((BOOL)NtUserCallHwnd(h,WINE_IS_WINDOW_VISIBLE_SELECTOR))
#define ENABLED(h) ((BOOL)NtUserCallHwnd(h,WINE_IS_WINDOW_ENABLED_SELECTOR))
#else
__declspec(dllimport) INT WINAPI InternalGetWindowText(HWND,WCHAR *,INT);
#define UNICODE_WINDOW IsWindowUnicode
#define HUNG_WINDOW IsHungAppWindow
#define ICONIC_WINDOW IsIconic
#define ZOOMED_WINDOW IsZoomed
#define INTERNAL_TITLE InternalGetWindowText
#define TITLE_LENGTH GetWindowTextLengthW
#define ANCESTOR GetAncestor
#define THREAD_INFO GetGUIThreadInfo
#define DESKTOP GetDesktopWindow
#define KEYBOARD GetKeyboardState
#define KEY GetKeyState
#define DLG_ID GetDlgCtrlID
#define SET_FOCUS SetFocus
#define VALID IsWindow
#define LAST_ACTIVE GetLastActivePopup
#define ACTIVE GetActiveWindow
#define FOCUS GetFocus
#define FOREGROUND GetForegroundWindow
#define CLASS_NAME GetClassNameW
#define WINDOW_DPI GetDpiForWindow
#define WINDOW_CONTEXT(h) ((UINT_PTR)GetWindowDpiAwarenessContext(h))
#define PROCESS_CONTEXT(h) ((UINT_PTR)GetDpiAwarenessContextForProcess(h))
#define THREAD GetWindowThreadProcessId
#define WINDOW GetWindow
#define PARENT GetParent
#define VISIBLE IsWindowVisible
#define ENABLED IsWindowEnabled
#endif

static unsigned hex(WCHAR **cmd)
{
    unsigned value=0;
    while (**cmd) {
        WCHAR ch=*(*cmd)++;
        if (ch==' ') return value;
        if (ch>='0' && ch<='9') ch-='0';
        else if (ch>='a' && ch<='f') ch-='a'-10;
        else ExitProcess(1);
        value=value*16+ch;
    }
    return value;
}
static HWND handle(WCHAR **cmd) { return (HWND)(UINT_PTR)hex(cmd); }
static void check_dpi(HWND hwnd)
{
    SetLastError(123);
    const UINT_PTR context=PROCESS_CONTEXT((HANDLE)(LONG_PTR)-1);
    /* The real guest initializes Wine's unaware, version-1, fixed 96-DPI
     * profile; this is the encoding stock Wine USER32 decodes before calling
     * Win32u geometry. The HWND keeps the context copied at creation. */
    if (context!=0x6010 || PROCESS_CONTEXT(NULL)!=context ||
        WINDOW_DPI(hwnd)!=96 || WINDOW_CONTEXT(hwnd)!=context || GetLastError()!=123)
        ExitProcess(17);
#ifndef TEST_WINE_WIN32U
    if ((UINT_PTR)GetThreadDpiAwarenessContext()!=context || GetDpiForSystem()!=96)
        ExitProcess(18);
#else
    RECT wr;
    struct { RECT *rect; UINT dpi; } params={&wr,(context>>8)&0x1ff};
    if (!NtUserCallHwndParam(hwnd,(ULONG_PTR)&params,WINE_GET_WINDOW_RECT_SELECTOR))
        ExitProcess(18);
#endif
    if (PROCESS_CONTEXT((HANDLE)1) || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(19);
}
static BOOL same_name(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static void check_class(HWND hwnd,const WCHAR *expected,UINT length)
{
    WCHAR output[48];
    output[5]='!';
    if (CLASS_NAME(hwnd,output,48)!=length || !same_name(output,expected) ||
        CLASS_NAME(hwnd,output,48)!=length) ExitProcess(26);
    output[5]='!';
    if (CLASS_NAME(hwnd,output,5)!=4 || output[4] || output[5]!='!' ||
        output[0]!=expected[0] || output[1]!=expected[1] || output[2]!=expected[2] || output[3]!=expected[3])
        ExitProcess(27);
#ifndef TEST_WINE_WIN32U
    char narrow[8]={'!','!','!','!','!','!','!','!'};
    if (GetClassNameA(hwnd,narrow,5)!=4 || narrow[4] || narrow[5]!='!' ||
        narrow[0]!=expected[0] || narrow[1]!=expected[1] || narrow[2]!=expected[2] || narrow[3]!=expected[3])
        ExitProcess(28);
#endif
}
static BOOL record_focus;
static UINT focus_events;
static HWND redirect_from,redirect_to;
static struct focus_event {
    HWND target, peer, observed;
    UINT message;
} focus_trace[8];
#ifndef TEST_WINE_WIN32U
static HHOOK focus_hook_handle;
static UINT focus_hook_events;
static CWPSTRUCT focus_hook_message;
static LRESULT CALLBACK focus_hook(INT code,WPARAM sent,LPARAM param)
{
    const CWPSTRUCT *msg=(const CWPSTRUCT *)param;
    if (msg->message==WM_KILLFOCUS || msg->message==WM_SETFOCUS) {
        if (code!=HC_ACTION || !sent || focus_hook_events!=focus_events) ExitProcess(110);
        focus_hook_message=*msg;
        focus_hook_events++;
    }
    return CallNextHookEx(NULL,code,sent,param);
}
#endif
static void begin_focus_trace(void)
{
#ifndef TEST_WINE_WIN32U
    focus_hook_events=0;
    focus_hook_handle=SetWindowsHookExW(WH_CALLWNDPROC,focus_hook,NULL,GetCurrentThreadId());
    if (!focus_hook_handle) ExitProcess(112);
#endif
    focus_events=0;
    record_focus=TRUE;
}
static void end_focus_trace(void)
{
    record_focus=FALSE;
#ifndef TEST_WINE_WIN32U
    if (focus_hook_events!=focus_events || !UnhookWindowsHookEx(focus_hook_handle)) ExitProcess(113);
#endif
}
LRESULT CALLBACK FocusProbeProc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (!record_focus || (msg!=WM_KILLFOCUS && msg!=WM_SETFOCUS)) return 0;
#ifndef TEST_WINE_WIN32U
    if (focus_hook_events!=focus_events+1 || focus_hook_message.hwnd!=hwnd ||
        focus_hook_message.message!=msg || focus_hook_message.wParam!=w || focus_hook_message.lParam!=l)
        ExitProcess(111);
#endif
    if (focus_events>=ARRAYSIZE(focus_trace) || l) ExitProcess(78);
    focus_trace[focus_events++]=(struct focus_event){hwnd,(HWND)w,FOCUS(),msg};
    if (msg==WM_KILLFOCUS && hwnd==redirect_from) {
        redirect_from=NULL;
        if (SET_FOCUS(redirect_to)!=(HWND)w) ExitProcess(79);
    }
    return 0;
}
static void check_focus_event(unsigned pos,HWND target,UINT msg,HWND peer,HWND observed)
{
    if (pos>=focus_events || focus_trace[pos].target!=target || focus_trace[pos].message!=msg ||
        focus_trace[pos].peer!=peer || focus_trace[pos].observed!=observed) ExitProcess(80);
}
static void check_guest_focus(WCHAR *cmd)
{
    HWND root=handle(&cmd), a=handle(&cmd), b=handle(&cmd), c=handle(&cmd);
    HWND inactive=handle(&cmd), invalid=handle(&cmd), foreign=handle(&cmd), disabled=handle(&cmd);
    if (ACTIVE()!=root || FOCUS()!=root || FOREGROUND()!=root) ExitProcess(81);
    begin_focus_trace();
    SetLastError(125);
    if (SET_FOCUS(a)!=root || FOCUS()!=a || ACTIVE()!=root || FOREGROUND()!=root ||
        focus_events!=2 || GetLastError()!=125) ExitProcess(82);
    check_focus_event(0,root,WM_KILLFOCUS,a,a);
    check_focus_event(1,a,WM_SETFOCUS,root,a);
    if (SET_FOCUS(a)!=a || focus_events!=2) ExitProcess(83);
    SetLastError(124);
    if (SET_FOCUS(disabled) || GetLastError()!=124 ||
        SET_FOCUS(invalid) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        SET_FOCUS(foreign) || GetLastError()!=ERROR_ACCESS_DENIED ||
        FOCUS()!=a || ACTIVE()!=root || FOREGROUND()!=root || focus_events!=2) ExitProcess(84);

    redirect_from=a; redirect_to=c;
    if (SET_FOCUS(b)!=a || FOCUS()!=c || ACTIVE()!=root || FOREGROUND()!=root || focus_events!=5)
        ExitProcess(85);
    check_focus_event(2,a,WM_KILLFOCUS,b,b);
    check_focus_event(3,b,WM_KILLFOCUS,c,c);
    check_focus_event(4,c,WM_SETFOCUS,b,c); /* stale WM_SETFOCUS(B) was not sent */
    if (SET_FOCUS(NULL)!=c || FOCUS() || ACTIVE()!=root || FOREGROUND()!=root || focus_events!=6)
        ExitProcess(86);
    check_focus_event(5,c,WM_KILLFOCUS,NULL,NULL);
    if (SET_FOCUS(NULL) || focus_events!=6) ExitProcess(87);
    end_focus_trace();

    /* A hidden popup is eligible for keyboard focus, including when a
     * child restores focus to its previously inactive top level. */
    SET_FOCUS(inactive);
    if (ACTIVE()!=inactive || FOCUS()!=inactive || FOREGROUND()!=inactive || IsWindowVisible(inactive))
        ExitProcess(114);
    SET_FOCUS(a);
    if (ACTIVE()!=root || FOCUS()!=a || FOREGROUND()!=root) ExitProcess(115);
}
static HWND dialog_item(HWND parent,INT id)
{
#ifdef TEST_WINE_WIN32U
    /* The same nonrecursive route stock Wine USER32 GetDlgItem uses. */
    HWND first=WINDOW(parent,GW_CHILD), *list;
    if (!first) return NULL;
    ULONG count=8;
    for (;;) {
        const ULONG capacity=count;
        list=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*list));
        if (!list) ExitProcess(89);
        LONG status=NtUserBuildHwndList(NULL,first,FALSE,FALSE,0,capacity,list,&count);
        if (!status) break;
        HeapFree(GetProcessHeap(),0,list);
        if ((ULONG)status!=0xc0000023 || count<=capacity) ExitProcess(90);
    }
    if (!count || list[count-1]!=HWND_BOTTOM) ExitProcess(91);
    HWND ret=NULL;
    for (ULONG i=0;i+1<count;i++) {
        LONG_PTR actual=NtUserCallHwndParam(list[i],(ULONG_PTR)(LONG_PTR)GWLP_ID,WINE_GET_WINDOW_LONG_PTR_W);
        if (actual==id) { ret=list[i]; break; }
    }
    HeapFree(GetProcessHeap(),0,list);
    return ret;
#else
    return GetDlgItem(parent,id);
#endif
}
static void check_control_items(WCHAR *cmd)
{
    HWND parent=handle(&cmd), first=handle(&cmd), zero=handle(&cmd), high=handle(&cmd);
    HWND nested=handle(&cmd), nest_parent=handle(&cmd), duplicate=handle(&cmd), stale=handle(&cmd);
    HWND other_parent=handle(&cmd), other_item=handle(&cmd), no_kids=handle(&cmd);
    ULONG expected=hex(&cmd);
    SetLastError(723);
    if (DLG_ID(duplicate)!=47 || DLG_ID(high)!=65535 || DLG_ID(zero) || DLG_ID(nested)!=513 ||
        GetLastError()!=723 || DLG_ID(other_item)!=301)
        ExitProcess(92);
    if (dialog_item(parent,47)!=duplicate || dialog_item(parent,65535)!=high ||
        dialog_item(parent,0)!=zero || dialog_item(parent,-1) || dialog_item(parent,513) ||
        dialog_item(nest_parent,513)!=nested || dialog_item(other_parent,301)!=other_item ||
        dialog_item(parent,301) || dialog_item(no_kids,0) || GetLastError()!=723) ExitProcess(93);
    if (DLG_ID(stale) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(94);
    if (dialog_item(stale,0) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(95);
#ifdef TEST_WINE_WIN32U
    HWND one=(HWND)(UINT_PTR)0x1234;
    ULONG required=432;
    if ((ULONG)NtUserBuildHwndList(NULL,first,FALSE,FALSE,0,1,&one,&required)!=0xc0000023 ||
        required!=expected || one!=(HWND)(UINT_PTR)0x1234 ||
        (ULONG)NtUserBuildHwndList(NULL,first,FALSE,FALSE,0,0,NULL,&required)!=0xc0000023 ||
        required!=expected)
        ExitProcess(96);
    if ((ULONG)NtUserBuildHwndList(NULL,first,FALSE,FALSE,0,1,&one,(ULONG *)(UINT_PTR)1)!=0xc0000005 ||
        (ULONG)NtUserBuildHwndList(NULL,first,FALSE,FALSE,0,1,(HWND *)(UINT_PTR)1,&required)!=0xc0000005 ||
        (ULONG)NtUserBuildHwndList(NULL,first,TRUE,FALSE,1,1,&one,&required)!=0xc00000bb)
        ExitProcess(97);
    if (NtUserBuildHwndList(NULL,no_kids,FALSE,FALSE,0,0,NULL,&required)!=((LONG)0xc0000023) || required!=2)
        ExitProcess(98); /* a live starting HWND includes itself */
    HWND list[3]={(HWND)0, (HWND)0, (HWND)(UINT_PTR)0x1234};
    if (NtUserBuildHwndList(NULL,no_kids,FALSE,FALSE,0,2,list,&required) || required!=2 ||
        list[0]!=no_kids || list[1]!=HWND_BOTTOM || list[2]!=(HWND)(UINT_PTR)0x1234)
        ExitProcess(99);
#endif
}
#ifdef TEST_WINE_WIN32U
static void check_pinned_window_lists(WCHAR *cmd)
{
    HWND parent=handle(&cmd), popup=handle(&cmd), branch=handle(&cmd), leaf=handle(&cmd);
    HWND older=handle(&cmd), stale=handle(&cmd);
    HWND list[17];
    ULONG count=0;
    if ((ULONG)NtUserBuildHwndList(NULL,parent,TRUE,TRUE,0,0,NULL,&count)!=0xc0000023 || count!=4 ||
        NtUserBuildHwndList(NULL,parent,TRUE,TRUE,0,4,list,&count) ||
        count!=4 || list[0]!=older || list[1]!=branch || list[2]!=leaf || list[3]!=HWND_BOTTOM)
        ExitProcess(104);
    if ((ULONG)NtUserBuildHwndList(NULL,stale,TRUE,TRUE,0,17,list,&count)!=0xc0000008 ||
        NtUserBuildHwndList(NULL,leaf,TRUE,TRUE,0,17,list,&count) || count!=1 || list[0]!=HWND_BOTTOM)
        ExitProcess(105);
    if (NtUserBuildHwndList(NULL,NULL,FALSE,TRUE,0,17,list,&count) || count<3 ||
        list[0]!=popup || list[1]!=parent || list[count-1]!=HWND_BOTTOM)
        ExitProcess(106);
    for (ULONG i=0;i+1<count;i++)
        if (list[i]==branch || list[i]==leaf || list[i]==older || list[i]==DESKTOP()) ExitProcess(107);
    if (NtUserBuildHwndList(NULL,NULL,TRUE,TRUE,0,17,list,&count) ||
        list[0]!=popup || list[1]!=parent || list[count-1]!=HWND_BOTTOM) ExitProcess(108);
}
#else
struct window_walk {
    HWND list[16];
    unsigned count,stop;
    DWORD thread;
    HWND parent,remove,branch,leaf,replacement;
};
static const WCHAR enum_class[]=L"EnumerateGuestTree";
static LRESULT CALLBACK wndproc(HWND,UINT,WPARAM,LPARAM);
static ATOM enum_atom;
unsigned GuiRequest(HWND hwnd,unsigned op,unsigned arg,unsigned *reply);
static HWND enum_window(LONG style,HWND parent)
{
    /* The compact CreateWindowEx cannot create child surfaces yet. Seed
     * linked Wine child objects directly on its existing guest GUI gate. */
    if (style==WS_CHILD) {
        unsigned reply[4];
        return GuiRequest(parent,GUI_CREATE_CHILD,enum_atom,reply) ? (HWND)(UINT_PTR)reply[0] : NULL;
    }
    return CreateWindowExW(0,enum_class,enum_class,style,0,0,32,32,parent,NULL,NULL,NULL);
}
static BOOL CALLBACK record_window(HWND hwnd,LPARAM param)
{
    struct window_walk *walk=(void *)param;
    if (GetCurrentThreadId()!=walk->thread || walk->count>=ARRAYSIZE(walk->list)) ExitProcess(109);
    walk->list[walk->count++]=hwnd;
    if (walk->remove && walk->count==1) {
        /* Nested enumeration must not invalidate our original snapshot. */
        struct window_walk nested={.thread=walk->thread};
        if (hwnd!=walk->branch || !EnumChildWindows(hwnd,record_window,(LPARAM)&nested) ||
            nested.count!=1 || nested.list[0]!=walk->leaf || !GuiRequest(walk->remove,GUI_RELEASE_WINDOW,0,NULL))
            ExitProcess(110);
        walk->replacement=enum_window(WS_CHILD,walk->parent);
        if (!walk->replacement || walk->replacement==walk->remove) ExitProcess(111);
    }
    if (walk->stop==walk->count) {
        SetLastError(732);
        return FALSE;
    }
    return TRUE;
}
static void check_enum_browser(void)
{
    struct window_walk walk={.thread=GetCurrentThreadId()};
    /* No top-level windows before creating the fixture. */
    if (!EnumWindows(record_window,(LPARAM)&walk) || walk.count) ExitProcess(112);
    WNDCLASSW cls={.lpszClassName=enum_class,.lpfnWndProc=wndproc};
    if (!(enum_atom=RegisterClassW(&cls))) ExitProcess(113);
    HWND parent=enum_window(WS_POPUP,NULL), popup=enum_window(WS_POPUP,parent);
    HWND branch=enum_window(WS_CHILD,parent), leaf=enum_window(WS_CHILD,branch);
    HWND remove=enum_window(WS_CHILD,parent), keep=enum_window(WS_CHILD,parent);
    if (!parent || !popup || !keep || !remove || !branch || !leaf) ExitProcess(114);

    if (!EnumWindows(record_window,(LPARAM)&walk) || walk.count!=2 ||
        walk.list[0]!=popup || walk.list[1]!=parent) ExitProcess(115);
    walk.count=0;
    if (!EnumChildWindows(NULL,record_window,(LPARAM)&walk) || walk.count!=2 ||
        walk.list[0]!=popup || walk.list[1]!=parent) ExitProcess(116);
    walk.count=0; walk.stop=1;
    if (EnumWindows(record_window,(LPARAM)&walk) || walk.count!=1 ||
        walk.list[0]!=popup || GetLastError()!=732) ExitProcess(117);
    walk.count=0; walk.stop=2;
    if (EnumChildWindows(parent,record_window,(LPARAM)&walk) || walk.count!=2 ||
        walk.list[0]!=branch || walk.list[1]!=leaf || GetLastError()!=732) ExitProcess(118);

    walk.count=0; walk.stop=0;
    walk.parent=parent; walk.remove=remove; walk.branch=branch; walk.leaf=leaf;
    if (!EnumChildWindows(parent,record_window,(LPARAM)&walk) || walk.count!=3 ||
        walk.list[0]!=branch || walk.list[1]!=leaf || walk.list[2]!=keep || !walk.replacement)
        ExitProcess(119);
    walk.count=0; walk.remove=NULL;
    if (!EnumChildWindows(parent,record_window,(LPARAM)&walk) || walk.count!=4 ||
        walk.list[0]!=branch || walk.list[1]!=leaf || walk.list[2]!=keep || walk.list[3]!=walk.replacement)
        ExitProcess(120);
    walk.count=0;
    if (EnumChildWindows(leaf,record_window,(LPARAM)&walk) || walk.count ||
        EnumChildWindows(remove,record_window,(LPARAM)&walk) || walk.count ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(121);
}
#endif
static void check_tab_order(HWND dialog,HWND first,HWND branch,HWND a,HWND b,HWND last,HWND owned,HWND stale)
{
    const HWND low_dialog=(HWND)(UINT_PTR)LOWORD(dialog), low_first=(HWND)(UINT_PTR)LOWORD(first);
    SetLastError(873);
    if (GetNextDlgTabItem(dialog,NULL,FALSE)!=first ||
        GetNextDlgTabItem(low_dialog,dialog,FALSE)!=first ||
        GetNextDlgTabItem(dialog,NULL,TRUE) ||
        GetNextDlgTabItem(dialog,low_dialog,TRUE) || GetLastError()!=873)
        ExitProcess(122);
    if (GetNextDlgTabItem(dialog,low_first,FALSE)!=a ||
        GetNextDlgTabItem(dialog,a,FALSE)!=b ||
        GetNextDlgTabItem(dialog,b,FALSE)!=last ||
        GetNextDlgTabItem(dialog,last,FALSE)!=first ||
        GetNextDlgTabItem(dialog,first,TRUE)!=last ||
        GetNextDlgTabItem(dialog,last,TRUE)!=b ||
        GetNextDlgTabItem(dialog,b,TRUE)!=a ||
        GetNextDlgTabItem(dialog,a,TRUE)!=first) ExitProcess(123);
#ifdef TEST_WINE_WIN32U
    #define CHILD(p,c) NtUserCallHwndParam(p,(ULONG_PTR)c,WINE_IS_CHILD_SELECTOR)
    if (NtUserCallHwnd(low_first,WINE_GET_FULL_WINDOW_HANDLE_SELECTOR)!=(ULONG_PTR)first ||
        NtUserCallHwnd(stale,WINE_GET_FULL_WINDOW_HANDLE_SELECTOR)!=(ULONG_PTR)stale ||
        NtUserCallHwnd((HWND)(UINT_PTR)0xfffd,WINE_GET_FULL_WINDOW_HANDLE_SELECTOR)!=0xfffffffdU)
        ExitProcess(124);
#else
    #define CHILD(p,c) IsChild(p,c)
#endif
    if (!CHILD(low_dialog,a) || !CHILD(branch,b) || CHILD(dialog,dialog) ||
        CHILD(DESKTOP(),a) || CHILD(dialog,owned) || CHILD(branch,first) ||
        CHILD(dialog,stale) || CHILD(stale,a) ||
        CHILD((HWND)((UINT_PTR)dialog|((UINT_PTR)1<<32)),a) ||
        !CHILD(dialog,last) || GetLastError()!=873) ExitProcess(125);
    #undef CHILD
}
#ifndef TEST_WINE_WIN32U
static HWND tab_child(HWND parent,DWORD style,DWORD exstyle)
{
    HWND child=enum_window(WS_CHILD,parent);
    if (!child || !GuiRequest(child,GUI_WINDOW_STYLE,style|WS_CHILD,NULL)) ExitProcess(126);
    if (exstyle) {
        SetLastError(0);
        if (SetWindowLongPtrW(child,GWL_EXSTYLE,exstyle) || GetLastError() ||
            GetWindowLongPtrW(child,GWL_EXSTYLE)!=exstyle) ExitProcess(127);
    }
    return child;
}
static void check_tab_browser(void)
{
    WNDCLASSW cls={.lpszClassName=enum_class,.lpfnWndProc=wndproc};
    if (!(enum_atom=RegisterClassW(&cls))) ExitProcess(128);
    HWND dialog=enum_window(WS_POPUP|WS_VISIBLE,NULL);
    HWND owned=enum_window(WS_POPUP|WS_VISIBLE,dialog);
    HWND stale=tab_child(dialog,0,0);
    if (!dialog || !owned || !GuiRequest(stale,GUI_RELEASE_WINDOW,0,NULL)) ExitProcess(129);
    HWND first=tab_child(dialog,WS_VISIBLE|WS_TABSTOP,0);
    HWND opaque=tab_child(dialog,WS_VISIBLE,0);
    tab_child(opaque,WS_TABSTOP|WS_VISIBLE,0); /* not a WS_EX_CONTROLPARENT */
    HWND branch=tab_child(dialog,WS_VISIBLE,WS_EX_CONTROLPARENT);
    HWND a=tab_child(branch,WS_TABSTOP|WS_VISIBLE,0);
    HWND b=tab_child(branch,WS_TABSTOP|WS_VISIBLE,0);
    tab_child(dialog,WS_VISIBLE,0);
    tab_child(dialog,WS_TABSTOP,0);
    tab_child(dialog,WS_TABSTOP|WS_VISIBLE|WS_DISABLED,0);
    HWND last=tab_child(dialog,WS_TABSTOP|WS_VISIBLE,0);
    check_tab_order(dialog,first,branch,a,b,last,owned,stale);
}
#endif
static void check_window_state(HWND wide,HWND ansi,HWND minimized,HWND maximized,HWND stale)
{
    SetLastError(876);
    if (!UNICODE_WINDOW(wide) || UNICODE_WINDOW(ansi) ||
        !UNICODE_WINDOW(minimized) || !UNICODE_WINDOW(maximized) ||
        UNICODE_WINDOW(stale) || UNICODE_WINDOW(NULL) ||
        UNICODE_WINDOW((HWND)((UINT_PTR)wide|((UINT_PTR)1<<32))) || GetLastError()!=876) ExitProcess(130);
    if (ICONIC_WINDOW(wide) || ZOOMED_WINDOW(wide) ||
        !ICONIC_WINDOW(minimized) || ZOOMED_WINDOW(minimized) ||
        ICONIC_WINDOW(maximized) || !ZOOMED_WINDOW(maximized) || GetLastError()!=876) ExitProcess(131);
    if (ICONIC_WINDOW(stale) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(132);
    SetLastError(877);
    if (HUNG_WINDOW(NULL) || HUNG_WINDOW(stale) || GetLastError()!=877) ExitProcess(133);
}
#ifndef TEST_WINE_WIN32U
static const WCHAR browser_state_class[]=L"UserStateProbeWide";
static volatile HWND hang_target;
static volatile LONG pump_target, target_pumped, end_target;
static DWORD WINAPI stalled_guest_queue(void *context)
{
    const HWND hwnd=CreateWindowExW(0,browser_state_class,L"Wine Queue Probe",WS_POPUP,
        0,0,32,32,NULL,NULL,NULL,NULL);
    unsigned message[4]={0};
    if (!hwnd || GuiRequest(NULL,GUI_PEEK_MESSAGE,PM_REMOVE,message) ||
        !GuiRequest(hwnd,GUI_POST_NULL,0,NULL)) ExitProcess(134);
    hang_target=hwnd;
    const HANDLE self=(HANDLE)(LONG_PTR)-2;
    while (!pump_target) if (WaitForSingleObject(self,10)!=WAIT_TIMEOUT) ExitProcess(135);
    if (!GuiRequest(NULL,GUI_PEEK_MESSAGE,PM_REMOVE,message) || message[0]!=WM_NULL ||
        (HWND)(UINT_PTR)message[1]!=hwnd || GuiRequest(NULL,GUI_PEEK_MESSAGE,PM_REMOVE,message)) ExitProcess(136);
    target_pumped=1;
    while (!end_target) if (WaitForSingleObject(self,10)!=WAIT_TIMEOUT) ExitProcess(137);
    return 0;
}
static void check_state_browser(void)
{
    const WNDCLASSW wide={.lpszClassName=browser_state_class,.lpfnWndProc=wndproc};
    const WNDCLASSA ansi={.lpszClassName="UserStateProbeAnsi",.lpfnWndProc=wndproc};
    if (!RegisterClassW(&wide) || !RegisterClassA(&ansi)) ExitProcess(138);
    HWND normal=CreateWindowExW(0,browser_state_class,L"Normal",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND narrow=CreateWindowExW(0,L"UserStateProbeAnsi",L"ANSI proc",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND minimized=CreateWindowExW(0,browser_state_class,L"Minimized",WS_POPUP|WS_MINIMIZE,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND maximized=CreateWindowExW(0,browser_state_class,L"Maximized",WS_POPUP|WS_MAXIMIZE,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND stale=CreateWindowExW(0,browser_state_class,L"Destroyed",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!normal || !narrow || !minimized || !maximized || !stale || !DestroyWindow(stale)) ExitProcess(139);
    check_window_state(normal,narrow,minimized,maximized,stale);
    if (!GuiRequest(maximized,GUI_WINDOW_STYLE,WS_POPUP,NULL) || IsZoomed(maximized) ||
        !GuiRequest(normal,GUI_WINDOW_STYLE,WS_POPUP|WS_MINIMIZE,NULL) || !IsIconic(normal)) ExitProcess(140);
    const HANDLE child=CreateThread(NULL,0,stalled_guest_queue,NULL,0,NULL), self=(HANDLE)(LONG_PTR)-2;
    if (!child) ExitProcess(141);
    for (unsigned i=0;!hang_target && i<150;i++) {
        if (WaitForSingleObject(self,10)!=WAIT_TIMEOUT) ExitProcess(142);
    }
    if (!hang_target || IsHungAppWindow(hang_target)) ExitProcess(143);
    if (WaitForSingleObject(self,5300)!=WAIT_TIMEOUT || !IsHungAppWindow(hang_target)) ExitProcess(144);
    pump_target=1;
    for (unsigned i=0;!target_pumped && i<150;i++) {
        if (WaitForSingleObject(self,10)!=WAIT_TIMEOUT) ExitProcess(145);
    }
    if (!target_pumped || IsHungAppWindow(hang_target)) ExitProcess(146);
    end_target=1;
    if (WaitForSingleObject(child,2000)!=WAIT_OBJECT_0) ExitProcess(147);
}
#endif
static void check_guest_key(const UINT key,const BOOL down,const BOOL expect_toggle)
{
    struct { BYTE data[256]; DWORD sentinel; } state={.sentinel=0xdecafbad};
    SetLastError(123);
    if (!KEYBOARD(state.data) || state.sentinel!=0xdecafbad || GetLastError()!=123 ||
        !!(state.data[key]&0x80)!=down)
        ExitProcess(69);
    for (size_t i=0;i<256;i++) if (state.data[i]&~0x81) ExitProcess(70);
    const SHORT same=(SHORT)(CHAR)(state.data[key]&0x81);
    if (KEY(key)!=same || KEY(key+256)!=same || (expect_toggle && !(same&1)))
        ExitProcess(71);
    if (KEYBOARD(NULL) || GetLastError()!=ERROR_NOACCESS) ExitProcess(72);
}

static void check_gui_thread(DWORD tid,HWND active,HWND focus)
{
    struct { GUITHREADINFO info; UINT sentinel; } state={.info={.cbSize=sizeof(GUITHREADINFO),
        .flags=~0u,.hwndCaret=(HWND)(UINT_PTR)0x123,.rcCaret={1,2,3,4}},.sentinel=0xdeadcafe};
    SetLastError(127);
    if (!THREAD_INFO(tid,&state.info) || state.sentinel!=0xdeadcafe || GetLastError()!=127 ||
        state.info.cbSize!=sizeof(GUITHREADINFO) || state.info.hwndActive!=active ||
        state.info.hwndFocus!=focus || state.info.flags || state.info.hwndCapture ||
        state.info.hwndMenuOwner || state.info.hwndMoveSize || state.info.hwndCaret ||
        state.info.rcCaret.left || state.info.rcCaret.top ||
        state.info.rcCaret.right || state.info.rcCaret.bottom)
        ExitProcess(65);
    state.info.cbSize-=4;
    state.info.flags=1234;
    if (THREAD_INFO(tid,&state.info) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        state.info.flags!=1234 || state.sentinel!=0xdeadcafe ||
        THREAD_INFO(tid,(GUITHREADINFO *)(UINT_PTR)0x123) || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(66);
}
static void with_server_windows(WCHAR *cmd)
{
    HWND owner=handle(&cmd), popup=handle(&cmd), disabled=handle(&cmd), hidden=handle(&cmd);
    HWND child=handle(&cmd), sibling=handle(&cmd), hidden_child=handle(&cmd);
    HWND foreign=handle(&cmd), stale=handle(&cmd), nested=handle(&cmd), popup_child=handle(&cmd);
    HWND foreign_owner=handle(&cmd);
    DWORD own_pid=hex(&cmd), own_tid=hex(&cmd), foreign_pid=hex(&cmd), foreign_tid=hex(&cmd), pid;
    SetLastError(123);
    if (THREAD(owner,&pid)!=own_tid || pid!=own_pid || GetLastError()!=123) ExitProcess(2);
    if (THREAD(foreign,&pid)!=foreign_tid || pid!=foreign_pid || THREAD(foreign,NULL)!=foreign_tid) ExitProcess(3);
    pid=123;
    if (THREAD(stale,&pid) || pid!=123 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        THREAD(NULL,&pid) || pid!=123 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(4);
    if (THREAD(owner,(DWORD *)(UINT_PTR)0x123) || GetLastError()!=ERROR_NOACCESS) ExitProcess(5);
    if (PARENT(child)!=owner || PARENT(sibling)!=owner || PARENT(popup)!=owner ||
        PARENT(owner) || WINDOW(popup,GW_OWNER)!=owner || WINDOW(child,GW_OWNER)) ExitProcess(6);
    HWND desktop=ANCESTOR(owner,GA_PARENT);
    if (!desktop || DESKTOP()!=desktop || !VALID(desktop) || desktop==owner || desktop==popup ||
        ANCESTOR(popup,GA_PARENT)!=desktop || ANCESTOR(foreign,GA_PARENT)!=desktop ||
        ANCESTOR(desktop,GA_PARENT) || ANCESTOR(desktop,GA_ROOT)!=desktop ||
        ANCESTOR(desktop,GA_ROOTOWNER) || ANCESTOR(popup,GA_ROOT)!=popup ||
        ANCESTOR(popup,GA_ROOTOWNER)!=owner) ExitProcess(60);
    if (ANCESTOR(nested,GA_PARENT)!=child || ANCESTOR(nested,GA_ROOT)!=owner ||
        ANCESTOR(popup_child,GA_PARENT)!=popup || ANCESTOR(popup_child,GA_ROOT)!=popup ||
        ANCESTOR(popup_child,GA_ROOTOWNER)!=owner || ANCESTOR(foreign,GA_ROOTOWNER)!=foreign_owner)
        ExitProcess(61);
    if (LAST_ACTIVE(owner)!=owner || LAST_ACTIVE(foreign_owner)!=foreign || LAST_ACTIVE(foreign)!=foreign ||
        LAST_ACTIVE(stale)!=stale || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        ANCESTOR(stale,GA_PARENT) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(62);
    if (!VISIBLE(owner) || !VISIBLE(child) || !VISIBLE(disabled) ||
        VISIBLE(hidden) || VISIBLE(hidden_child) || VISIBLE(stale)) ExitProcess(7);
    if (ENABLED(disabled) || !ENABLED(popup) || !ENABLED(hidden) || ENABLED(stale)) ExitProcess(8);
    if (WINDOW(owner,GW_ENABLEDPOPUP)!=popup || WINDOW(child,GW_ENABLEDPOPUP) ||
        WINDOW(owner,GW_CHILD)!=child || WINDOW(sibling,GW_HWNDFIRST)!=child ||
        WINDOW(child,GW_HWNDLAST)!=sibling || WINDOW(child,GW_HWNDNEXT)!=sibling ||
        WINDOW(sibling,GW_HWNDPREV)!=child || WINDOW(child,GW_HWNDPREV) ||
        WINDOW(sibling,GW_HWNDNEXT) || WINDOW(hidden,GW_CHILD)!=hidden_child)
        ExitProcess(9);
    if (WINDOW(stale,GW_OWNER) || GetLastError()!=ERROR_INVALID_HANDLE ||
        WINDOW(owner,~0u) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(10);
    check_dpi(owner);
    check_dpi(foreign);
    SetLastError(222);
    if (ACTIVE()!=owner || FOCUS()!=owner || FOREGROUND()!=foreign || GetLastError()!=222)
        ExitProcess(31);
    check_gui_thread(own_tid,owner,owner);
    check_gui_thread(foreign_tid,foreign,foreign);
    check_gui_thread(0,foreign,foreign);
    check_gui_thread(~0u,NULL,NULL);
    check_gui_thread(foreign_pid,NULL,NULL); /* PID and TID share indices, not types. */
    check_class(owner,L"QueryWindow",11);
    check_class(child,L"QueryWindow",11);
    check_class(foreign,L"qUERYwINDOW",11);
    WCHAR text[30]={0};
    if (INTERNAL_TITLE(foreign,text,30)!=11 || !same_name(text,L"Foreign \x00e9 \x4e2d") ||
        TITLE_LENGTH(foreign)!=11)
        ExitProcess(34);
    text[5]='!';
    if (INTERNAL_TITLE(foreign,text,5)!=4 || !same_name(text,L"Fore") || text[5]!='!')
        ExitProcess(35);
#ifndef TEST_WINE_WIN32U
    if (GetWindowTextW(foreign,text,30)!=11 || !same_name(text,L"Foreign \x00e9 \x4e2d") ||
        SetWindowTextW(foreign,L"Rejected") || GetLastError()!=ERROR_ACCESS_DENIED ||
        INTERNAL_TITLE(foreign,text,30)!=11 || !same_name(text,L"Foreign \x00e9 \x4e2d")) ExitProcess(36);
#endif
    WCHAR class_out[16]={L'!',L'!'};
    if (CLASS_NAME(stale,class_out,16) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        class_out[0]!=L'!' || CLASS_NAME(owner,class_out,1) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || class_out[0]!=L'!' ||
        CLASS_NAME(owner,NULL,16) || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(29);
#ifdef TEST_WINE_WIN32U
    WCHAR cap[20]={0};
    if (!default_caption(owner,WM_SETTEXT,0,(LPARAM)L"Wine \x4e2d") ||
        default_caption(owner,WM_GETTEXTLENGTH,0,0)!=6 ||
        INTERNAL_TITLE(owner,cap,20)!=6 || !same_name(cap,L"Wine \x4e2d") ||
        default_caption(owner,WM_GETTEXT,6,(LPARAM)cap)!=5 || !same_name(cap,L"Wine "))
        ExitProcess(55);
    if (default_caption(owner,WM_SETTEXT,0,1) || default_caption(owner,WM_GETTEXTLENGTH,0,0)!=6 ||
        default_caption(owner,WM_GETTEXT,4,0x123) || GetLastError()!=ERROR_NOACCESS)
        ExitProcess(56);
    if (default_caption(foreign,WM_SETTEXT,0,(LPARAM)L"denied") || GetLastError()!=ERROR_ACCESS_DENIED ||
        default_caption(stale,WM_GETTEXTLENGTH,0,0) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        INTERNAL_TITLE(foreign,cap,20)!=11 || !same_name(cap,L"Foreign \x00e9 \x4e2d"))
        ExitProcess(57);
    if (!default_caption(owner,WM_SETTEXT,0,0) || default_caption(owner,WM_GETTEXT,20,(LPARAM)cap) || cap[0])
        ExitProcess(58);
    struct { USHORT length,capacity; WCHAR *buffer; } real={9,sizeof(class_out),class_out};
    if (NtUserGetClassName(owner,TRUE,&real) || GetLastError()!=ERROR_CALL_NOT_IMPLEMENTED ||
        real.length!=9 || class_out[0]!=L'!') ExitProcess(30);
#endif
    /* Dialog children share their actual parent's DPI even if their browser
     * view has not registered a positioned raster yet. */
    if (WINDOW_DPI(child)!=96 || WINDOW_CONTEXT(child)!=WINDOW_CONTEXT(owner) ||
        WINDOW_DPI(stale) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        WINDOW_CONTEXT(NULL) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE)
        ExitProcess(20);
}
#ifndef TEST_WINE_WIN32U
static BOOL filter_caption;
static unsigned sets;
static LRESULT CALLBACK ansi_wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    return DefWindowProcA(hwnd,msg,w,l);
}
static void check_message_caption(HWND hwnd)
{
    const WCHAR updated[]=L"Changed \x00e9";
    WCHAR out[32]={0};
    char narrow[32]={0}, encoded[32]={0};
    const INT encoded_count=WideCharToMultiByte(CP_ACP,0,updated,9,encoded,32,NULL,NULL);
    if (encoded_count<=0) ExitProcess(38);
    if (GetWindowTextW(hwnd,out,32)!=21 || !same_name(out,L"WindowIdentityFixture")) ExitProcess(37);
    if (!SetWindowTextW(hwnd,updated)) ExitProcess(48);
    if (sets!=1) ExitProcess(49);
    if (GetWindowTextW(hwnd,out,32)!=9 || !same_name(out,updated)) ExitProcess(50);
    if (GetWindowTextLengthW(hwnd)!=9) ExitProcess(51);
    if (GetWindowTextLengthA(hwnd)!=encoded_count) ExitProcess(52);
    if (GetWindowTextA(hwnd,narrow,32)!=encoded_count || narrow[encoded_count]) ExitProcess(53);
    for (INT i=0;i<encoded_count;i++) if (narrow[i]!=encoded[i]) ExitProcess(54);
    narrow[5]='!';
    if (GetWindowTextA(hwnd,narrow,5)!=4 || narrow[0]!='C' || narrow[3]!='n' || narrow[4] || narrow[5]!='!')
        ExitProcess(39);
    filter_caption=TRUE;
    if (GetWindowTextW(hwnd,out,32)!=1 || out[0]!='X' || out[1] ||
        GetWindowTextLengthW(hwnd)!=1 || GetWindowTextA(hwnd,narrow,32)!=1 || narrow[0]!='X' || narrow[1] ||
        INTERNAL_TITLE(hwnd,out,32)!=9 || !same_name(out,updated)) ExitProcess(40);
    if (SetWindowTextA(hwnd,"refuse") || sets!=1 || INTERNAL_TITLE(hwnd,out,32)!=9) ExitProcess(41);
    filter_caption=FALSE;
    if (!SetWindowTextA(hwnd,"TitleA") || GetWindowTextW(hwnd,out,32)!=6 || !same_name(out,L"TitleA"))
        ExitProcess(43);
#ifdef _WIN64
    if (!SendMessageA(hwnd,WM_SETTEXT,0,(LPARAM)"Direct") ||
        SendMessageA(hwnd,WM_GETTEXTLENGTH,0,0)!=6 ||
        SendMessageA(hwnd,WM_GETTEXT,5,(LPARAM)narrow)!=4 || narrow[0]!='D' || narrow[3]!='e' || narrow[4] ||
        GetWindowTextW(hwnd,out,32)!=6 || !same_name(out,L"Direct")) ExitProcess(171);
    RECT bounds;
    if (!GetWindowRect(hwnd,&bounds)) ExitProcess(172);
    POINT point={bounds.right,bounds.bottom};
    if (!LogicalToPhysicalPointForPerMonitorDPI(hwnd,&point) ||
        !PhysicalToLogicalPointForPerMonitorDPI(hwnd,&point) ||
        point.x!=bounds.right || point.y!=bounds.bottom) ExitProcess(173);
    point.x++;
    if (LogicalToPhysicalPointForPerMonitorDPI(hwnd,&point) ||
        PhysicalToLogicalPointForPerMonitorDPI(hwnd,&point)) ExitProcess(174);
#endif
    if (!SetWindowTextW(hwnd,NULL) || GetWindowTextLengthW(hwnd) ||
        GetWindowTextW(hwnd,out,32) || out[0]) ExitProcess(44);
    WNDCLASSA cls={.lpszClassName="AnsiCaptionClass",.lpfnWndProc=ansi_wndproc};
    if (!RegisterClassA(&cls)) ExitProcess(45);
    HWND win=CreateWindowExW(0,L"AnsiCaptionClass",L"Ansi caption",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!win || GetWindowTextW(win,out,32)!=12 || !same_name(out,L"Ansi caption") ||
        !SetWindowTextW(win,L"Field") || GetWindowTextA(win,narrow,32)!=5 || narrow[4]!='d' ||
        GetWindowTextLengthA(win)!=5 || GetWindowTextLengthW(win)!=5) ExitProcess(46);
    if (!DestroyWindow(win)) ExitProcess(47);
}
#endif
#ifndef TEST_WINE_WIN32U
static HWND restore_target,closing_window;
static void check_restored_activation(HWND main,const WCHAR *name)
{
    /* The intermediate window is visible but has never received input. */
    HWND middle=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,8,8,80,60,NULL,NULL,NULL,NULL);
    HWND top=CreateWindowExW(0,name,name,WS_OVERLAPPEDWINDOW,12,12,80,60,NULL,NULL,NULL,NULL);
    if (!middle || !top || ShowWindow(middle,SW_SHOWNOACTIVATE) || ACTIVE()!=main) ExitProcess(150);
    for (int close=0;close<2;close++) {
        if (ShowWindow(top,SW_SHOW) || ACTIVE()!=top || FOCUS()!=top) ExitProcess(151);
        begin_focus_trace();
        if (close) {
            restore_target=main;
            closing_window=top;
            if (!DestroyWindow(top) || closing_window) ExitProcess(152);
        } else if (!ShowWindow(top,SW_HIDE)) ExitProcess(153);
        end_focus_trace();
        if (ACTIVE()!=main || FOCUS()!=main || focus_events!=2) ExitProcess(154);
        check_focus_event(0,top,WM_KILLFOCUS,main,main);
        check_focus_event(1,main,WM_SETFOCUS,top,main);
    }
    if (!DestroyWindow(middle) || FOCUS()!=main) ExitProcess(155);
}
#endif
static LRESULT CALLBACK wndproc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_KILLFOCUS || msg==WM_SETFOCUS) return FocusProbeProc(hwnd,msg,w,l);
    if (msg==WM_NCCREATE) {
        DWORD pid=0;
        if (THREAD(hwnd,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId()) ExitProcess(11);
        return TRUE;
    }
#ifndef TEST_WINE_WIN32U
    if (msg==WM_DESTROY && hwnd==closing_window) {
        if (ACTIVE()!=restore_target || FOCUS()!=restore_target || focus_events!=2) ExitProcess(156);
        closing_window=NULL;
    }
    if (msg==WM_SETTEXT) {
        if (l && same_name((const WCHAR *)l,L"refuse")) return FALSE;
        sets++;
    }
    if (filter_caption) {
        if (msg==WM_GETTEXTLENGTH) return 1;
        if (msg==WM_GETTEXT && w>=2) {
            WCHAR *text=(WCHAR *)l;
            text[0]='X'; text[1]=0;
            return 1;
        }
    }
    return DefWindowProcW(hwnd,msg,w,l);
#else
    return 0;
#endif
}
#ifndef TEST_WINE_WIN32U
__declspec(dllimport) int __cdecl _cputs(const char *);
static void browser_keyboard(void)
{
    const WCHAR name[]=L"GuestKeyboardFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
    if (!RegisterClassW(&cls)) ExitProcess(73);
    if (!CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,8,8,64,48,NULL,NULL,NULL,NULL)) ExitProcess(74);
    check_guest_key('A',FALSE,FALSE);
    _cputs("keyboard ready\n");
    MSG msg;
    BOOL saw_down=FALSE;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam=='A') {
            check_guest_key('A',TRUE,FALSE);
            saw_down=TRUE;
            _cputs("guest A down\n");
        }
        if (msg.message==WM_KEYUP && msg.wParam=='A') {
            check_guest_key('A',FALSE,FALSE);
            _cputs("guest A released\n");
            ExitProcess(saw_down ? 42 : 75);
        }
    }
    ExitProcess(76);
}
#endif
void start(void)
{
    WCHAR *cmd=GetCommandLineW();
    if (*cmd=='W') {
        cmd++;
        HWND args[5];
        for (unsigned i=0;i<ARRAYSIZE(args);i++) args[i]=handle(&cmd);
        check_window_state(args[0],args[1],args[2],args[3],args[4]);
        ExitProcess(42);
    }
    if (*cmd=='H') {
        cmd++;
        HWND hwnd=handle(&cmd);
        const BOOL expected=hex(&cmd);
        SetLastError(879);
        if (!!HUNG_WINDOW(hwnd)!=expected || GetLastError()!=879) ExitProcess(148);
        ExitProcess(42);
    }
#ifdef TEST_WINE_WIN32U
    if (*cmd=='Q') { NtUserQueryWindow(NULL,0); ExitProcess(149); }
#else
    if (*cmd=='Y') {
        check_state_browser();
        ExitProcess(42);
    }
#endif
    if (*cmd=='T') {
        cmd++;
        HWND args[8];
        for (unsigned i=0;i<ARRAYSIZE(args);i++) args[i]=handle(&cmd);
        check_tab_order(args[0],args[1],args[2],args[3],args[4],args[5],args[6],args[7]);
        ExitProcess(42);
    }
#ifndef TEST_WINE_WIN32U
    if (*cmd=='B') {
        check_tab_browser();
        ExitProcess(42);
    }
#endif
#ifdef TEST_WINE_WIN32U
    if (*cmd=='N') {
        check_pinned_window_lists(cmd+1);
        ExitProcess(42);
    }
#else
    if (*cmd=='E') {
        check_enum_browser();
        ExitProcess(42);
    }
#endif
#ifdef TEST_WINE_WIN32U
    if (*cmd=='S') {
        const WCHAR name[]=L"SiblingsInProcessGroup";
        WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
        if (!RegisterClassW(&cls)) ExitProcess(101);
        HWND older=CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
        HWND newer=CreateWindowExW(0,name,name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
        if (!older || !newer || WINDOW(older,GW_HWNDFIRST)!=newer) ExitProcess(102);
        ULONG count=0;
        HWND list[3]={0};
        if ((ULONG)NtUserBuildHwndList(NULL,newer,FALSE,FALSE,0,0,NULL,&count)!=0xc0000023 ||
            count!=3 || NtUserBuildHwndList(NULL,newer,FALSE,FALSE,0,3,list,&count) ||
            count!=3 || list[0]!=newer || list[1]!=older || list[2]!=HWND_BOTTOM)
            ExitProcess(103);
        ExitProcess(42);
    }
#endif
#ifndef TEST_WINE_WIN32U
    if (*cmd=='*') browser_keyboard();
#endif
    if (*cmd=='I') {
        check_control_items(cmd+1);
        ExitProcess(42);
    }
    if (*cmd=='F') {
        check_guest_focus(cmd+1);
        ExitProcess(42);
    }
    if (*cmd=='K') {
        cmd++;
        const UINT key=hex(&cmd), down=hex(&cmd), toggle=hex(&cmd);
        if (key>255) ExitProcess(77);
        check_guest_key(key,!!down,!!toggle);
        ExitProcess(42);
    }
    if (*cmd=='!') {
#ifdef TEST_WINE_WIN32U
        NtUserCallHwndParam(NULL,0,~0u);
#endif
        ExitProcess(12);
    }
    if (*cmd=='?') {
#ifdef TEST_WINE_WIN32U
        register ULONG_PTR selector __asm__("r8")=WINE_GET_WINDOW_THREAD_SELECTOR;
        __asm__ volatile("syscall" : : "a" (WINE_NTUSER_CALL_HWND_PARAM_SERVICE),
                         "d" (0), "r" (selector) : "rcx", "r11", "memory");
#endif
        ExitProcess(12);
    }
#ifdef TEST_WINE_WIN32U
    if (*cmd=='^') { NtUserGetThreadState(~0u); ExitProcess(32); }
    if (*cmd=='+') { default_caption(NULL,WM_USER,0,0); ExitProcess(59); }
    if (*cmd=='|') { NtUserCallNoParam(~0u); ExitProcess(67); }
    if (*cmd=='[') {
        __asm__ volatile("syscall" : : "a" (WINE_GET_KEY_STATE_SERVICE), "d" (0) : "rcx","r11","memory");
        ExitProcess(77);
    }
    if (*cmd=='=') { NtUserMessageCall(NULL,WM_SETTEXT,0,0,NULL,0,0); ExitProcess(59); }
    if (*cmd=='_') { NtUserMessageCall(NULL,WM_SETTEXT,0,0,NULL,WINE_MESSAGE_DEF_WINDOW_PROC,TRUE); ExitProcess(59); }
    if (*cmd=='$') {
        __asm__ volatile("syscall" : : "a" (WINE_MESSAGE_CALL_SERVICE) : "rcx","r11","memory");
        ExitProcess(59);
    }
    if (*cmd=='@') {
        __asm__ volatile("syscall" : : "a" (WINE_GET_FOREGROUND_WINDOW_SERVICE) : "rcx","r11","memory");
        ExitProcess(32);
    }
    if (*cmd=='%') ExitProcess(NtUserGetProcessDpiAwarenessContext((HANDLE)(LONG_PTR)-1)==0x6010 ? 42 : 24);
    if (*cmd=='&') {
        __asm__ volatile("syscall" : : "a" (WINE_GET_PROCESS_DPI_CONTEXT_SERVICE) : "rcx","r11","memory");
        ExitProcess(24);
    }
#endif
    if (*cmd=='~') {
        check_gui_thread(0,NULL,NULL);
        ExitProcess(!FOREGROUND() && !ACTIVE() && !FOCUS() ? 42 : 32);
    }
    if (*cmd=='#') {
        with_server_windows(cmd+1);
        ExitProcess(42);
    }

    const HWND desktop_before_window=DESKTOP();
    if (!desktop_before_window || !VALID(desktop_before_window)) ExitProcess(68);
    check_gui_thread(0,NULL,NULL);
    const WCHAR name[]=L"WindowIdentityFixture";
    WNDCLASSW cls={.lpszClassName=name,.lpfnWndProc=wndproc};
    if (!RegisterClassW(&cls)) ExitProcess(13);
    HWND owner=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND popup=CreateWindowExW(0,name,name,WS_POPUP|WS_VISIBLE,0,0,32,32,owner,NULL,NULL,NULL);
    HWND hidden=CreateWindowExW(0,name,name,WS_POPUP|WS_DISABLED,0,0,32,32,owner,NULL,NULL,NULL);
    if (!owner || !popup || !hidden || PARENT(owner) || PARENT(popup)!=owner ||
        WINDOW(hidden,GW_OWNER)!=owner || WINDOW(owner,GW_ENABLEDPOPUP)!=popup ||
        !VISIBLE(owner) || !VISIBLE(popup) || VISIBLE(hidden) || ENABLED(hidden)) ExitProcess(14);
    HWND desktop=ANCESTOR(owner,GA_PARENT);
    if (!desktop || desktop!=desktop_before_window || DESKTOP()!=desktop || !VALID(desktop) ||
        desktop!=ANCESTOR(popup,GA_PARENT) ||
        ANCESTOR(owner,GA_ROOT)!=owner || ANCESTOR(popup,GA_ROOT)!=popup ||
        ANCESTOR(popup,GA_ROOTOWNER)!=owner || LAST_ACTIVE(owner)!=owner) ExitProcess(63);
    check_dpi(owner);
    if (ACTIVE()!=owner || FOCUS()!=owner || FOREGROUND()!=owner) ExitProcess(33);
    check_gui_thread(GetCurrentThreadId(),owner,owner);
    check_gui_thread(0,owner,owner);
    SetLastError(723);
    if (DLG_ID(owner) || dialog_item(owner,17) || GetLastError()!=723) ExitProcess(100);
    begin_focus_trace();
    SetLastError(125);
    if (SET_FOCUS(owner)!=owner || SET_FOCUS(NULL)!=owner || FOCUS() || ACTIVE()!=owner ||
        SET_FOCUS(owner) || FOCUS()!=owner || FOREGROUND()!=owner || GetLastError()!=125 ||
        focus_events!=2) ExitProcess(88);
    check_focus_event(0,owner,WM_KILLFOCUS,NULL,NULL);
    check_focus_event(1,owner,WM_SETFOCUS,NULL,owner);
    end_focus_trace();
    check_class(owner,L"WindowIdentityFixture",21);
#ifndef TEST_WINE_WIN32U
    check_message_caption(owner);
#endif
    if (!DestroyWindow(popup) || WINDOW(owner,GW_ENABLEDPOPUP)) ExitProcess(15);
    DWORD pid=456;
    if (THREAD(popup,&pid) || pid!=456 || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(16);
#ifndef TEST_WINE_WIN32U
    check_restored_activation(owner,name);
#endif
    ExitProcess(42);
}
