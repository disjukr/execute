#include <windows.h>
#include <mmsystem.h>
#include "threadpool-timer-probe.h"
#include "waitable-timer-deadline-probe.h"
#include "io-completion-probe.h"
#include "threadpool-work-probe.h"
#include "threadpool-pool-probe.h"
#include "thread-dynamic-policy-probe.h"
#include "threadpool-cleanup-probe.h"
#include "thread-times-probe.h"
#include "execution-state-probe.h"
#include "thread-description-probe.h"
#include "thread-suspend-probe.h"
#include "ansi-system-path-probe.h"
#include "process-priority-probe.h"
#include "process-memory-probe.h"
#include "multiwait-probe.h"
#include "alpc-port-probe.h"
#include "alpc-transport-probe.h"
#include "uxtheme-animation-probe.h"
#include "uxtheme-buffer-probe.h"

static unsigned transitions;
static HWND event_window;
static HWINEVENTHOOK event_hook;
static DWORD event_owner,event_sender;
static unsigned event_count;
static unsigned lifecycle_count;
static HWND visibility_window;
static unsigned visibility_changes;
static unsigned class_erasures;
static void (WINAPI *notify_event)(DWORD,HWND,LONG,LONG);
static BOOL (WINAPI *unhook_event)(HWINEVENTHOOK);

static DWORD WINAPI thread_priority_probe(void *unused)
{
    return 0;
}

static void check_thread_handles(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *open)(DWORD,BOOL,DWORD)=(void *)GetProcAddress(kernel,"OpenThread");
    INT (WINAPI *get)(HANDLE)=(void *)GetProcAddress(kernel,"GetThreadPriority");
    BOOL (WINAPI *set)(HANDLE,INT)=(void *)GetProcAddress(kernel,"SetThreadPriority");
    BOOL (WINAPI *get_boost)(HANDLE,BOOL *)=(void *)GetProcAddress(kernel,"GetThreadPriorityBoost");
    BOOL (WINAPI *set_boost)(HANDLE,BOOL)=(void *)GetProcAddress(kernel,"SetThreadPriorityBoost");
    BOOL (WINAPI *flags)(HANDLE,DWORD *)=(void *)GetProcAddress(kernel,"GetHandleInformation");
    DWORD id,info=0;
    HANDLE thread=CreateThread(NULL,0,thread_priority_probe,NULL,CREATE_SUSPENDED,&id);
    if (!open || !get || !set || !flags || !thread) ExitProcess(178);
    HANDLE read=open(THREAD_QUERY_LIMITED_INFORMATION,TRUE,id);
    HANDLE write=open(THREAD_SET_INFORMATION,FALSE,id);
    if (!read || !write || !flags(read,&info) || info!=HANDLE_FLAG_INHERIT ||
        !flags(write,&info) || info || get(read)!=THREAD_PRIORITY_NORMAL) ExitProcess(179);
    BOOL disabled=TRUE;
    if (!get_boost || !set_boost || !get_boost(read,&disabled) || disabled ||
        set_boost(read,TRUE) || GetLastError()!=ERROR_ACCESS_DENIED ||
        get_boost(write,&disabled) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !set_boost(write,TRUE) || !get_boost(thread,&disabled) || !disabled ||
        !get_boost(GetCurrentThread(),&disabled) || disabled ||
        !set_boost(thread,FALSE) || !get_boost(read,&disabled) || disabled) ExitProcess(1791);
    if (set(read,THREAD_PRIORITY_ABOVE_NORMAL) || GetLastError()!=ERROR_ACCESS_DENIED ||
        get(write)!=THREAD_PRIORITY_ERROR_RETURN || GetLastError()!=ERROR_ACCESS_DENIED ||
        !set(write,THREAD_PRIORITY_ABOVE_NORMAL) || get(read)!=THREAD_PRIORITY_ABOVE_NORMAL ||
        set(write,125) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        get(read)!=THREAD_PRIORITY_ABOVE_NORMAL) ExitProcess(180);
    if (open(THREAD_QUERY_INFORMATION,FALSE,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !CloseHandle(read) || flags(read,&info) || GetLastError()!=ERROR_INVALID_HANDLE ||
        !CloseHandle(write) || ResumeThread(thread)!=1 || WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 ||
        !CloseHandle(thread)) ExitProcess(181);
}

static DWORD WINAPI release_thread_module(void *module)
{
    void (WINAPI *release)(HMODULE,DWORD)=(void *)GetProcAddress(
        GetModuleHandleW(L"kernelbase.dll"),"FreeLibraryAndExitThread");
    if (release) release(module,73);
    return 1;
}

#include "wave-output-probe.h"

static void check_multimedia_clock(void)
{
    HMODULE mm=LoadLibraryW(L"winmm.dll");
    DWORD (WINAPI *ticks)(void)=(void *)GetProcAddress(mm,"timeGetTime");
    MMRESULT (WINAPI *system_time)(MMTIME *,UINT)=(void *)GetProcAddress(mm,"timeGetSystemTime");
    MMRESULT (WINAPI *caps)(TIMECAPS *,UINT)=(void *)GetProcAddress(mm,"timeGetDevCaps");
    MMRESULT (WINAPI *begin)(UINT)=(void *)GetProcAddress(mm,"timeBeginPeriod");
    MMRESULT (WINAPI *end)(UINT)=(void *)GetProcAddress(mm,"timeEndPeriod");
    TIMECAPS range;
    MMTIME value;
    if (!ticks || !system_time || !caps || !begin || !end ||
        caps(&range,sizeof(range)-1)!=TIMERR_NOCANDO || caps(&range,sizeof(range)) ||
        range.wPeriodMin!=1 || range.wPeriodMax!=65535 ||
        begin(0)!=TIMERR_NOCANDO || end(65536)!=TIMERR_NOCANDO || begin(1) || end(1)) ExitProcess(286);
    DWORD first=ticks();
    if (system_time(&value,sizeof(value)) || value.wType!=TIME_MS ||
        (DWORD)(value.u.ms-first)>(DWORD)(ticks()-first)) ExitProcess(287);
    check_wave_output(mm);
    FreeLibrary(mm);
}

#include "waitable-timer-probe.h"

static void check_release_thread_module(void)
{
    HMODULE module=LoadLibraryW(L"kernelbase.dll");
    HANDLE worker=module ? CreateThread(NULL,0,release_thread_module,module,0,NULL) : NULL;
    DWORD code=0;
    if (!worker || WaitForSingleObject(worker,5000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&code) || code!=73 || !CloseHandle(worker)) ExitProcess(182);
}

static void check_alpc_attributes(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    SIZE_T (WINAPI *size)(ULONG)=(void *)GetProcAddress(ntdll,"AlpcGetHeaderSize");
    void *(WINAPI *get)(void *,ULONG)=(void *)GetProcAddress(ntdll,"AlpcGetMessageAttribute");
    LONG (WINAPI *initialize)(ULONG,void *,SIZE_T,SIZE_T *)=
        (void *)GetProcAddress(ntdll,"AlpcInitializeMessageAttribute");
    const ULONG security=0x80000000,context=0x20000000,handle=0x10000000,flags=security|context;
    ULONG buffer[32]={0xfeed,0xbeef};
    SIZE_T required=0;
    if (!size || !get || !initialize || size(0)!=8 || size(flags)<=size(security) ||
        initialize(flags,buffer,8,&required)!=(LONG)0xc0000023 || required!=size(flags) ||
        buffer[0]!=0xfeed || buffer[1]!=0xbeef || initialize(flags,buffer,sizeof(buffer),&required) ||
        buffer[0]!=flags || buffer[1] || get(buffer,security)!=(BYTE *)buffer+8 ||
        get(buffer,context)!=(BYTE *)buffer+size(security) || get(buffer,handle) || get(buffer,flags) ||
        get(buffer,0)) ExitProcess(152);
}

static void check_temp_path(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    DWORD (WINAPI *temp_path)(DWORD,LPWSTR)=(void *)GetProcAddress(kernel,"GetTempPathW");
    static const WCHAR expected[]=L"C:\\Temp\\Folder\\";
    WCHAR original[512],path[32];
    DWORD old_size=GetEnvironmentVariableW(L"TMP",original,ARRAYSIZE(original));
    if (!temp_path || old_size>=ARRAYSIZE(original) ||
        !SetEnvironmentVariableW(L"TMP",L"C:\\Temp\\Folder\\.")) ExitProcess(153);
    for (unsigned i=0;i<ARRAYSIZE(path);++i) path[i]=L'!';
    if (temp_path(0,NULL)!=ARRAYSIZE(expected) || temp_path(2,path)!=ARRAYSIZE(expected) || path[0] || path[1] ||
        temp_path(ARRAYSIZE(path),path)!=ARRAYSIZE(expected)-1 ||
        CompareStringOrdinal(path,-1,expected,-1,FALSE)!=CSTR_EQUAL || path[ARRAYSIZE(expected)] ||
        !SetEnvironmentVariableW(L"TMP",old_size ? original : NULL)) ExitProcess(154);
}

static void CALLBACK lifecycle_callback(HWINEVENTHOOK hook,DWORD event,HWND hwnd,LONG object,LONG child,
    DWORD thread,DWORD time)
{
    static const DWORD expected[]={EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,EVENT_OBJECT_HIDE,EVENT_OBJECT_DESTROY};
    if (hook!=event_hook || hwnd!=event_window || object!=OBJID_WINDOW || child || thread!=event_owner ||
        lifecycle_count>=ARRAYSIZE(expected) || event!=expected[lifecycle_count++]) ExitProcess(80);
}

static void CALLBACK event_callback(HWINEVENTHOOK hook,DWORD event,HWND hwnd,LONG object,LONG child,
    DWORD thread,DWORD time)
{
    if (hook!=event_hook || hwnd!=event_window || event!=EVENT_OBJECT_VALUECHANGE ||
        object!=OBJID_CLIENT || child!=(LONG)event_count+3 || thread!=event_sender ||
        GetCurrentThreadId()!=event_owner) ExitProcess(68);
    event_count++;
    if (event_count==2 && !PostMessageW(event_window,WM_APP+35,0,0)) ExitProcess(70);
}

static DWORD WINAPI send_event(void *delay)
{
    if (unhook_event(event_hook)) ExitProcess(69);
    if (WaitForSingleObject(delay,20)!=WAIT_TIMEOUT) ExitProcess(75);
    event_sender=GetCurrentThreadId();
    notify_event(EVENT_OBJECT_VALUECHANGE,event_window,OBJID_CLIENT,4);
    return 0;
}

static void check_events(HWND owner,ATOM atom)
{
    const HMODULE user=GetModuleHandleW(L"user32.dll");
    HWINEVENTHOOK (WINAPI *set)(DWORD,DWORD,HMODULE,WINEVENTPROC,DWORD,DWORD,DWORD)=
        (void *)GetProcAddress(user,"SetWinEventHook");
    notify_event=(void *)GetProcAddress(user,"NotifyWinEvent");
    unhook_event=(void *)GetProcAddress(user,"UnhookWinEvent");
    if (!set || !notify_event || !unhook_event) ExitProcess(71);
    event_window=owner;
    event_owner=event_sender=GetCurrentThreadId();
    event_hook=set(EVENT_OBJECT_VALUECHANGE,EVENT_OBJECT_VALUECHANGE,NULL,event_callback,
        GetCurrentProcessId(),0,WINEVENT_OUTOFCONTEXT);
    HWINEVENTHOOK skip=set(EVENT_OBJECT_VALUECHANGE,EVENT_OBJECT_VALUECHANGE,NULL,event_callback,
        0,0,WINEVENT_SKIPOWNPROCESS|WINEVENT_SKIPOWNTHREAD);
    if (!event_hook || !skip) ExitProcess(72);
    notify_event(EVENT_OBJECT_NAMECHANGE,owner,OBJID_CLIENT,99);
    notify_event(EVENT_OBJECT_VALUECHANGE,owner,OBJID_CLIENT,3);
    if (event_count) ExitProcess(73);
    MSG msg;
    PeekMessageW(&msg,owner,WM_APP+35,WM_APP+35,PM_NOREMOVE);
    if (event_count!=1) ExitProcess(74);
    HANDLE delay=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE worker=delay ? CreateThread(NULL,0,send_event,delay,0,NULL) : NULL;
    if (!worker) ExitProcess(75);
    do { if (GetMessageW(&msg,NULL,0,0)<=0) ExitProcess(76); }
    while (msg.message!=WM_APP+35);
    if (event_count!=2 || WaitForSingleObject(worker,5000)!=WAIT_OBJECT_0 ||
        !CloseHandle(worker) || !CloseHandle(delay)) ExitProcess(77);
    notify_event(EVENT_OBJECT_VALUECHANGE,owner,OBJID_CLIENT,99);
    if (!unhook_event(event_hook) || !unhook_event(skip) || unhook_event(event_hook)) ExitProcess(78);
    PeekMessageW(&msg,NULL,0,0,PM_REMOVE);
    if (event_count!=2) ExitProcess(79);

    event_hook=set(EVENT_OBJECT_CREATE,EVENT_OBJECT_HIDE,NULL,lifecycle_callback,0,event_owner,WINEVENT_OUTOFCONTEXT);
    if (!event_hook) ExitProcess(81);
    event_window=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Event lifecycle",WS_POPUP,3,3,20,20,
        NULL,NULL,NULL,NULL);
    visibility_window=event_window;
    if (!event_window || ShowWindow(event_window,SW_SHOWNOACTIVATE) || !IsWindowVisible(event_window) ||
        !ShowWindow(event_window,SW_HIDE) || visibility_changes!=4 || !DestroyWindow(event_window) ||
        lifecycle_count) ExitProcess(82);
    visibility_window=NULL;
    PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE);
    if (lifecycle_count!=4 || !unhook_event(event_hook)) ExitProcess(83);
}

static LRESULT CALLBACK owner_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (hwnd==visibility_window && (msg==WM_WINDOWPOSCHANGING || msg==WM_WINDOWPOSCHANGED)) {
        const WINDOWPOS *pos=(const WINDOWPOS *)lp;
        BOOL showing=visibility_changes<2, changed=msg==WM_WINDOWPOSCHANGED;
        if ((visibility_changes&1)!=changed || pos->hwnd!=hwnd ||
            (pos->flags&(SWP_SHOWWINDOW|SWP_HIDEWINDOW))!=(showing ? SWP_SHOWWINDOW : SWP_HIDEWINDOW) ||
            !!IsWindowVisible(hwnd)!=(changed==showing)) ExitProcess(820);
        visibility_changes++;
    }
    if (msg==WM_ENABLE) {
        if (!!wp!=!!(transitions&1)) ExitProcess(61);
        transitions++;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static LRESULT CALLBACK background_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        if (GetWindowLongPtrW(hwnd,0) || SetWindowLongPtrW(hwnd,0,(LONG_PTR)hwnd)) ExitProcess(121);
    }
    if (msg==WM_NCDESTROY && GetWindowLongPtrW(hwnd,0)!=(LONG_PTR)hwnd) ExitProcess(122);
    if (msg==WM_ERASEBKGND) class_erasures++;
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void check_class_background(void)
{
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=background_proc,.lpszClassName=L"Class background",
        .cbWndExtra=sizeof(LONG_PTR),
        .hInstance=GetModuleHandleW(NULL),.hbrBackground=(HBRUSH)(UINT_PTR)(COLOR_WINDOW+1),
        .hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32513))};
    ATOM atom=RegisterClassExW(&wc);
    if (!atom || !wc.hCursor) ExitProcess(96);
    BOOL (WINAPI *class_info)(HINSTANCE,LPCWSTR,WNDCLASSEXW *)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetClassInfoExW");
    WNDCLASSEXW found;
    if (!class_info || class_info(wc.hInstance,L"Class Background",&found)!=atom ||
        found.lpfnWndProc!=wc.lpfnWndProc || found.hCursor!=wc.hCursor || found.hbrBackground!=wc.hbrBackground ||
        class_info(wc.hInstance,MAKEINTRESOURCEW(atom),&found)!=atom || found.lpszClassName!=MAKEINTRESOURCEW(atom) ||
        class_info(NULL,L"Class Background",&found) || !class_info(NULL,L"EDIT",&found) ||
        !class_info(NULL,MAKEINTRESOURCEW(32770),&found) || !found.lpfnWndProc) ExitProcess(107);
    HWND hwnd=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Background",WS_POPUP,3,3,30,30,
        NULL,NULL,wc.hInstance,NULL);
    if (!hwnd || ShowWindow(hwnd,SW_SHOWNOACTIVATE) || !IsWindowVisible(hwnd)) ExitProcess(97);
    ULONG_PTR (WINAPI *class_long)(HWND,INT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetClassLongPtrW");
    SHORT (WINAPI *key_scan)(WCHAR,HKL)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"VkKeyScanExW");
    if (!class_long || class_long(hwnd,GCW_ATOM)!=atom || class_long(hwnd,GCLP_HCURSOR)!=(ULONG_PTR)wc.hCursor ||
        class_long(hwnd,GCLP_WNDPROC)!=(ULONG_PTR)wc.lpfnWndProc || class_long(hwnd,GCLP_HMODULE)!=(ULONG_PTR)wc.hInstance ||
        class_long(hwnd,0) || GetLastError()!=ERROR_INVALID_INDEX || !key_scan ||
        key_scan(L'@',NULL)!=MAKEWORD('2',1) || key_scan(L'a',NULL)!='A' || key_scan(0x03c0,NULL)!=-1) ExitProcess(109);
    COLORREF (WINAPI *pixel)(HDC,int,int)=(void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"),"GetPixel");
    PAINTSTRUCT paint;
    HDC dc=hwnd ? BeginPaint(hwnd,&paint) : NULL;
    if (!dc || !pixel || pixel(dc,13,13)!=GetSysColor(COLOR_WINDOW) || paint.fErase || class_erasures!=1 ||
        !EndPaint(hwnd,&paint)) ExitProcess(97);
    if (!InvalidateRect(hwnd,NULL,TRUE) || !BeginPaint(hwnd,&paint) || class_erasures!=2 || paint.fErase ||
        !EndPaint(hwnd,&paint)) ExitProcess(98);

    HMODULE user=GetModuleHandleW(L"user32.dll");
    HDWP (WINAPI *begin)(INT)=(void *)GetProcAddress(user,"BeginDeferWindowPos");
    HDWP (WINAPI *defer)(HDWP,HWND,HWND,INT,INT,INT,INT,UINT)=(void *)GetProcAddress(user,"DeferWindowPos");
    BOOL (WINAPI *end)(HDWP)=(void *)GetProcAddress(user,"EndDeferWindowPos");
    HWND second=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Second deferred window",WS_POPUP,4,5,30,30,
        NULL,NULL,wc.hInstance,NULL);
    if (class_long(hwnd,GCL_CBWNDEXTRA)!=sizeof(LONG_PTR) || GetWindowLongPtrW(second,0)!=(LONG_PTR)second ||
        SetWindowLongPtrW(hwnd,0,0x123456788abcdef0LL)!=(LONG_PTR)hwnd ||
        GetWindowLongW(hwnd,4)!=0x12345678 || SetWindowLongW(hwnd,4,0)!=0x12345678 ||
        SetWindowLongPtrW(hwnd,0,(LONG_PTR)hwnd)!=0x8abcdef0u || GetWindowLongPtrW(second,0)!=(LONG_PTR)second)
        ExitProcess(123);
    SetLastError(0);
    if (SetWindowLongPtrW(hwnd,1,1) || GetLastError()!=ERROR_INVALID_INDEX) ExitProcess(124);
    HWND (WINAPI *find)(HWND,HWND,LPCWSTR,LPCWSTR)=(void *)GetProcAddress(user,"FindWindowExW");
    if (!find || !second || find(NULL,NULL,L"class background",L"background")!=hwnd ||
        find(NULL,NULL,MAKEINTRESOURCEW(atom),L"Second deferred window")!=second ||
        find(NULL,NULL,L"",NULL) || find(hwnd,second,NULL,NULL) || find(NULL,NULL,NULL,L"Backgroun")) ExitProcess(110);
    RECT first_rect,second_rect;
    const UINT flags=SWP_NOACTIVATE|SWP_NOZORDER;
    HDWP batch=begin ? begin(1) : NULL;
    if (!defer || !end || !batch || !second || begin(-1) ||
        !defer(batch,hwnd,NULL,40,41,0,0,flags|SWP_NOSIZE) ||
        !defer(batch,hwnd,NULL,0,0,90,91,flags|SWP_NOMOVE) ||
        !defer(batch,second,NULL,30,31,35,36,flags) ||
        !GetWindowRect(hwnd,&first_rect) || first_rect.left!=3 ||
        !end(batch) || end(batch) || GetLastError()!=ERROR_INVALID_DWP_HANDLE ||
        !GetWindowRect(hwnd,&first_rect) || first_rect.left!=40 || first_rect.top!=41 ||
        first_rect.right!=130 || first_rect.bottom!=132 || !GetWindowRect(second,&second_rect) ||
        second_rect.left!=30 || second_rect.top!=31 || second_rect.right!=65 || second_rect.bottom!=67 ||
        !DestroyWindow(second) || !DestroyWindow(hwnd)) ExitProcess(108);
}

void start(void)
{
    check_process_memory();
    BOOL (WINAPI *allocate_luid)(PLUID) =
        (void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"AllocateLocallyUniqueId");
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *nt_luid)(PLUID)=(void *)GetProcAddress(ntdll,"NtAllocateLocallyUniqueId");
    LONG (WINAPI *zw_luid)(PLUID)=(void *)GetProcAddress(ntdll,"ZwAllocateLocallyUniqueId");
    LUID first,second,third;
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    ATOM (WINAPI *add)(LPCWSTR)=(void *)GetProcAddress(kernel,"AddAtomW");
    ATOM (WINAPI *find)(LPCWSTR)=(void *)GetProcAddress(kernel,"FindAtomW");
    ATOM (WINAPI *drop)(ATOM)=(void *)GetProcAddress(kernel,"DeleteAtom");
    ATOM (WINAPI *global_add)(LPCWSTR)=(void *)GetProcAddress(kernel,"GlobalAddAtomW");
    ATOM (WINAPI *global_find)(LPCWSTR)=(void *)GetProcAddress(kernel,"GlobalFindAtomW");
    ATOM (WINAPI *global_drop)(ATOM)=(void *)GetProcAddress(kernel,"GlobalDeleteAtom");
    if (!add || !find || !drop || !global_add || !global_find || !global_drop) ExitProcess(112);
    ATOM shared=global_add(L"GuestAtom");
    if (shared<0xc000 || global_add(L"GUESTATOM")!=shared || find(L"GuestAtom") ||
        global_drop(shared) || global_find(L"guestatom")!=shared) ExitProcess(113);
    ATOM local=add(L"GuestAtom");
    if (local<0xc000 || global_drop(shared) || global_find(L"guestatom") ||
        find(L"guestatom")!=local || drop(local) || find(L"GuestAtom") ||
        global_add(L"#101")!=101 || global_drop(101)) ExitProcess(114);
    SYSTEM_INFO system;
    void (WINAPI *query)(SYSTEM_INFO *)=(void *)GetProcAddress(kernel,"GetSystemInfo");
    if (!query) ExitProcess(115);
    query(&system);
    if (system.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_AMD64 || !system.dwNumberOfProcessors ||
        system.wProcessorLevel!=6 || system.wProcessorRevision!=0xa701 ||
        system.dwPageSize!=4096 || system.dwAllocationGranularity!=65536) ExitProcess(116);
    WCHAR processors[12];
    if (!GetEnvironmentVariableW(L"NUMBER_OF_PROCESSORS",processors,ARRAYSIZE(processors))) ExitProcess(117);
    DWORD count=0;
    for (const WCHAR *p=processors;*p;p++) count=count*10+(*p-'0');
    if (count!=system.dwNumberOfProcessors) ExitProcess(117);
    if (!allocate_luid || allocate_luid(NULL) || GetLastError()!=ERROR_NOACCESS ||
        !nt_luid || nt_luid!=zw_luid || (DWORD)nt_luid(NULL)!=0xc0000005 ||
        !allocate_luid(&first) || nt_luid(&second) || zw_luid(&third) ||
        (first.HighPart==second.HighPart && first.LowPart==second.LowPart) ||
        (first.HighPart==third.HighPart && first.LowPart==third.LowPart) ||
        (second.HighPart==third.HighPart && second.LowPart==third.LowPart)) ExitProcess(111);
    check_threadpool_timer();
    HMODULE compact=GetModuleHandleW(L"kernelbase.dll");
    LPVOID (WINAPI *vm_alloc)(LPVOID,SIZE_T,DWORD,DWORD)=(void *)GetProcAddress(compact,"VirtualAlloc");
    BOOL (WINAPI *vm_free)(LPVOID,SIZE_T,DWORD)=(void *)GetProcAddress(kernel,"VirtualFree");
    BOOL (WINAPI *codepage)(UINT,LPCPINFO)=(void *)GetProcAddress(kernel,"GetCPInfo");
    UINT (WINAPI *oem)(void)=(void *)GetProcAddress(compact,"GetOEMCP");
    BOOL (WINAPI *valid_codepage)(UINT)=(void *)GetProcAddress(compact,"IsValidCodePage");
    CPINFO cp;
    if (!vm_alloc || !vm_free || !codepage || !oem || !valid_codepage || oem()!=932 ||
        !codepage(932,&cp) || cp.MaxCharSize!=2 || cp.LeadByte[0]!=0x81 || cp.LeadByte[1]!=0x9f ||
        !codepage(CP_UTF8,&cp) || cp.MaxCharSize!=4 || !valid_codepage(CP_UTF8) || valid_codepage(CP_ACP) ||
        codepage(50000,&cp) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(133);
    volatile DWORD *page=vm_alloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!page || *page || vm_free((LPVOID)page,4096,MEM_RELEASE) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(134);
    *page=42;
    if (*page!=42 || !vm_free((LPVOID)page,0,MEM_RELEASE)) ExitProcess(135);
    if (!GetProcAddress(compact,"FlsAlloc") || GetProcAddress(compact,"FlsAlloc")!=GetProcAddress(kernel,"FlsAlloc") ||
        GetProcAddress(compact,"FlsSetValue")!=GetProcAddress(kernel,"FlsSetValue") ||
        GetProcAddress(compact,"FlsGetValue")!=GetProcAddress(kernel,"FlsGetValue") ||
        !GetProcAddress(compact,"FlsGetValue2") ||
        GetProcAddress(compact,"FlsGetValue2")!=GetProcAddress(kernel,"FlsGetValue2") ||
        !GetProcAddress(compact,"TlsGetValue2") ||
        GetProcAddress(compact,"TlsGetValue2")!=GetProcAddress(kernel,"TlsGetValue2") ||
        GetProcAddress(compact,"FlsFree")!=GetProcAddress(kernel,"FlsFree")) ExitProcess(136);
    HANDLE (WINAPI *open_event)(DWORD,BOOL,LPCWSTR)=(void *)GetProcAddress(kernel,"OpenEventW");
    LONG (WINAPI *nt_close)(HANDLE)=(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtClose");
    const WCHAR event_name[]=L"Local\\ExecuteNamedEventProbe";
    if (!open_event || !nt_close || open_event(SYNCHRONIZE,FALSE,event_name) ||
        GetLastError()!=ERROR_FILE_NOT_FOUND) ExitProcess(137);
    HANDLE original=CreateEventW(NULL,FALSE,FALSE,event_name);
    HANDLE existing=CreateEventW(NULL,TRUE,TRUE,event_name);
    if (!original || !existing || GetLastError()!=ERROR_ALREADY_EXISTS) ExitProcess(138);
    HANDLE opened=open_event(SYNCHRONIZE,FALSE,L"ExecuteNamedEventProbe");
    if (!opened || SetEvent(opened) || GetLastError()!=ERROR_ACCESS_DENIED ||
        WaitForSingleObject(opened,0)!=WAIT_TIMEOUT || !SetEvent(original) ||
        WaitForSingleObject(opened,0)!=WAIT_OBJECT_0 || WaitForSingleObject(existing,0)!=WAIT_TIMEOUT)
        ExitProcess(139);
    if (nt_close(opened) || nt_close(opened)!=(LONG)0xc0000008 ||
        !CloseHandle(original) || !CloseHandle(existing) ||
        open_event(SYNCHRONIZE,FALSE,event_name) || GetLastError()!=ERROR_FILE_NOT_FOUND) ExitProcess(140);
    check_io_completion();
    check_alpc_attributes();
    check_temp_path();
    check_threadpool_work();
    check_threadpool_pool();
    check_thread_dynamic_code_policy();
    check_threadpool_cleanup();
    check_thread_times();
    check_execution_state();
    check_thread_description();
    check_ansi_system_paths();
    check_process_priority();
    check_multiwait();
    check_alpc_port();
    check_alpc_transport();
    check_thread_handles();
    check_thread_suspend();
    check_multimedia_clock();
    check_release_thread_module();
    check_waitable_timers(GetModuleHandleW(L"kernelbase.dll"));
    check_extreme_waitable_timer_deadlines();
    check_class_background();
    WNDCLASSW cls={.lpfnWndProc=owner_proc,.lpszClassName=L"Wine MessageBox owner"};
    ATOM atom=RegisterClassW(&cls);
    HWND owner=CreateWindowExW(0,MAKEINTRESOURCEW(atom),L"Owner",WS_POPUP|WS_VISIBLE,10,10,120,90,
        NULL,NULL,NULL,NULL);
    if (!owner) ExitProcess(62);
    check_events(owner,atom);
    HKL (WINAPI *keyboard_layout)(DWORD)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetKeyboardLayout");
    DWORD locale=0;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_ILANGUAGE|LOCALE_RETURN_NUMBER,(WCHAR *)&locale,2) ||
        !locale || !keyboard_layout || (UINT_PTR)keyboard_layout(0)!=(DWORD)MAKELONG(locale,locale))
        ExitProcess(65);
    INT (WINAPI *layout_list)(INT,HKL *)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetKeyboardLayoutList");
    HKL layouts[]={NULL,(HKL)(UINT_PTR)99};
    if (!layout_list || layout_list(0,NULL)!=1 || layout_list(2,layouts)!=1 ||
        layouts[0]!=keyboard_layout(0) || layouts[1]!=(HKL)(UINT_PTR)99 || layout_list(-1,layouts)) ExitProcess(99);
    HMODULE user=GetModuleHandleW(L"user32.dll");
    UINT (WINAPI *map_key)(UINT,UINT,HKL)=(void *)GetProcAddress(user,"MapVirtualKeyExW");
    UINT (WINAPI *map_ansi)(UINT,UINT,HKL)=(void *)GetProcAddress(user,"MapVirtualKeyExA");
    UINT (WINAPI *map_default)(UINT,UINT)=(void *)GetProcAddress(user,"MapVirtualKeyA");
    if (!map_ansi || !map_default || map_default(VK_LCONTROL,MAPVK_VK_TO_VSC)!=0x1d ||
        map_default(0x2e,MAPVK_VSC_TO_VK)!='C' ||
        map_ansi(0xe01d,MAPVK_VSC_TO_VK_EX,layouts[0])!=VK_RCONTROL ||
        map_ansi('C',MAPVK_VK_TO_CHAR,layouts[0])!='C') ExitProcess(103);
    INT (WINAPI *unicode_key)(UINT,UINT,const BYTE *,LPWSTR,INT,UINT,HKL)=
        (void *)GetProcAddress(user,"ToUnicodeEx");
    if (!map_key || !unicode_key || map_key('A',MAPVK_VK_TO_VSC,layouts[0])!=0x1e ||
        map_key(0xe01d,MAPVK_VSC_TO_VK_EX,layouts[0])!=VK_RCONTROL ||
        map_key(0xe01d,MAPVK_VSC_TO_VK,layouts[0])!=VK_CONTROL ||
        map_key('A',MAPVK_VK_TO_CHAR,layouts[0])!='A') ExitProcess(103);
    static BYTE key_state[256];
    WCHAR character[2];
    if (unicode_key('A',0x1e,key_state,character,2,0,layouts[0])!=1 || character[0]!=L'a' || character[1])
        ExitProcess(104);
    key_state[VK_SHIFT]=0x80;
    if (unicode_key('A',0x1e,key_state,character,2,0,layouts[0])!=1 || character[0]!=L'A') ExitProcess(105);
    key_state[VK_SHIFT]=0;
    key_state[VK_CAPITAL]=1;
    if (unicode_key('A',0x1e,key_state,character,2,0,layouts[0])!=1 || character[0]!=L'A' ||
        unicode_key('A',0x1e,key_state,character,-1,0,layouts[0])) ExitProcess(106);
    BOOL (WINAPI *system_parameters)(UINT,UINT,void *,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SystemParametersInfoW");
    BOOL beep_enabled=FALSE;
    UINT menu_alignment=MAXDWORD;
    RECT work;
    if (!system_parameters || !system_parameters(SPI_GETBEEP,0,&beep_enabled,0) || !beep_enabled ||
        !system_parameters(SPI_GETMENUDROPALIGNMENT,0,&menu_alignment,0) || menu_alignment ||
        !system_parameters(SPI_GETWORKAREA,0,&work,0) || work.left || work.top ||
        work.right<=0 || work.bottom<=0 || system_parameters(SPI_SETBEEP,0,NULL,0)) ExitProcess(100);
    BOOL smooth=FALSE;
    UINT smooth_type=0, contrast=MAXDWORD, orientation=MAXDWORD;
    if (!system_parameters(SPI_GETFONTSMOOTHING,0,&smooth,0) || !smooth ||
        !system_parameters(SPI_GETFONTSMOOTHINGTYPE,0,&smooth_type,0) || smooth_type!=FE_FONTSMOOTHINGSTANDARD ||
        !system_parameters(SPI_GETFONTSMOOTHINGCONTRAST,0,&contrast,0) || contrast ||
        !system_parameters(SPI_GETFONTSMOOTHINGORIENTATION,0,&orientation,0) || orientation!=FE_FONTSMOOTHINGORIENTATIONRGB ||
        system_parameters(SPI_GETFONTSMOOTHING,0,NULL,0) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(100);
    HMODULE theme=LoadLibraryW(L"uxtheme.dll");
    HRESULT (WINAPI *theme_font)(HANDLE,int,LOGFONTW *)=(void *)GetProcAddress(theme,"GetThemeSysFont");
    LOGFONTW font;
    if (!theme_font || theme_font(NULL,801,&font)!=S_OK || font.lfWeight!=FW_BOLD ||
        theme_font(NULL,806,&font)!=S_OK || !font.lfFaceName[0] || theme_font(NULL,799,&font)>=0 ||
        theme_font((HANDLE)(UINT_PTR)1,801,&font)!=E_HANDLE) ExitProcess(101);
    HANDLE (WINAPI *theme_open)(HWND,LPCWSTR)=(void *)GetProcAddress(theme,"OpenThemeData");
    HRESULT (WINAPI *theme_close)(HANDLE)=(void *)GetProcAddress(theme,"CloseThemeData");
    HRESULT (WINAPI *theme_draw)(HANDLE,HDC,int,int,LPCWSTR,int,DWORD,RECT *,const void *)=
        (void *)GetProcAddress(theme,"DrawThemeTextEx");
    if (!theme_open || !theme_close || !theme_draw || theme_open(owner,L"Edit") ||
        GetLastError()!=0x80070490 || theme_open(owner,NULL) || GetLastError()!=(DWORD)E_POINTER ||
        theme_close(NULL)!=E_HANDLE || theme_draw(NULL,NULL,0,0,L"text",4,0,&work,NULL)!=E_HANDLE)
        ExitProcess(102);
    check_classic_theme_animation(theme);
    check_buffered_paint(theme,owner);
    HMENU first_menu=CreateMenu(),second_menu=CreateMenu();
    if (!first_menu || !second_menu || !AppendMenuW(first_menu,MF_STRING,10,L"First") ||
        !AppendMenuW(second_menu,MF_STRING,20,L"Second") ||
        !SetMenu(owner,first_menu) || GetMenu(owner)!=first_menu ||
        !SetMenu(owner,second_menu) || GetMenu(owner)!=second_menu ||
        GetMenuItemID(first_menu,0)!=10 || !DestroyMenu(first_menu) ||
        !SetMenu(owner,NULL) || GetMenu(owner) || !DestroyMenu(second_menu)) ExitProcess(303);
    BOOL (WINAPI *metrics)(UINT,UINT,void *,UINT,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SystemParametersInfoForDpi");
    static ICONMETRICSW low={.cbSize=sizeof(low)}, high={.cbSize=sizeof(high)};
    static NONCLIENTMETRICSW frame={.cbSize=FIELD_OFFSET(NONCLIENTMETRICSW,iPaddedBorderWidth),
        .iPaddedBorderWidth=12345};
    if (!metrics || !metrics(SPI_GETICONMETRICS,0,&low,0,96) || !metrics(SPI_GETICONMETRICS,0,&high,0,192) ||
        low.iHorzSpacing!=75 || high.iHorzSpacing!=150 || low.lfFont.lfHeight==0 ||
        high.lfFont.lfHeight!=2*low.lfFont.lfHeight ||
        !metrics(SPI_GETNONCLIENTMETRICS,0,&frame,0,96) || frame.iBorderWidth!=1 ||
        frame.lfCaptionFont.lfWeight!=FW_BOLD || frame.iPaddedBorderWidth!=12345 ||
        frame.lfMessageFont.lfWeight!=FW_NORMAL || frame.lfMessageFont.lfHeight!=-11 ||
        frame.lfMessageFont.lfWidth || frame.lfMessageFont.lfCharSet!=DEFAULT_CHARSET ||
        metrics(SPI_GETWORKAREA,0,&frame,0,96)) ExitProcess(67);
    INT (WINAPI *box)(HWND,LPCWSTR,LPCWSTR,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"MessageBoxW");
    if (!box || box(owner,L"Choose a response.",L"Guest question",MB_YESNOCANCEL|MB_DEFBUTTON2)!=IDNO ||
        !IsWindowEnabled(owner) || transitions!=2) ExitProcess(63);
    BOOL (WINAPI *beep)(UINT)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"MessageBeep");
    if (!beep || !beep(MB_ICONEXCLAMATION)) ExitProcess(66);
    if (box(NULL,L"Cancel with Escape.",NULL,MB_OKCANCEL|MB_TASKMODAL)!=IDCANCEL ||
        !IsWindowEnabled(owner) || transitions!=4 || !DestroyWindow(owner)) ExitProcess(64);
    ExitProcess(42);
}
