#include <windows.h>
#include <shlobj.h>

/* Real Windows 11 comdlg32.dll 10.0.26100.9949:
 * #2 IAT call RVAs 0x96df0 and 0xb20ba use these sources, masks and messages.
 * The same COMDLG file uses #644/#645 to lock/unlock NewDelivery cookies. */
#define COMDLG_SOURCES (SHCNRF_InterruptLevel|SHCNRF_ShellLevel|SHCNRF_NewDelivery)
#define COMDLG_ITEM_MASK 0x00002807L
#define COMDLG_VIEW_MASK 0x7ffffff8L
#define COMDLG_ITEM_MESSAGE 0x052f
#define COMDLG_VIEW_MESSAGE 0x052d

__declspec(dllimport) ULONG WINAPI OrdinalWatchRegister(HWND,int,LONG,UINT,int,const SHChangeNotifyEntry *);
__declspec(dllimport) BOOL WINAPI OrdinalWatchDeregister(ULONG);
__declspec(dllimport) HANDLE WINAPI OrdinalWatchLock(HANDLE,DWORD,PIDLIST_ABSOLUTE **,LONG *);
__declspec(dllimport) BOOL WINAPI OrdinalWatchUnlock(HANDLE);
__declspec(dllimport) int __cdecl _cputs(const char *);

static const WCHAR class_name[]=L"GuestComdlgNotifyWatchFixture";
static const WCHAR directory[]=L"C:\\Watch";
static const WCHAR file[]=L"C:\\Watch\\更新.txt";
static HWND window;
static HANDLE last_packet;
static unsigned item_events, view_events;

_Static_assert(COMDLG_SOURCES==0x8003,"Windows COMDLG source mask");
_Static_assert((COMDLG_ITEM_MASK&SHCNE_UPDATEDIR)==0 && (COMDLG_ITEM_MASK&SHCNE_CREATE)!=0,
               "An item-message watch must not receive a directory rescan");
_Static_assert((COMDLG_VIEW_MASK&SHCNE_UPDATEDIR)!=0 && (COMDLG_VIEW_MASK&SHCNE_CREATE)==0,
               "The view-message watch consumes directory rescans, not item creates");

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static LRESULT CALLBACK handler(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_NCCREATE) return TRUE;
    if (message!=COMDLG_ITEM_MESSAGE && message!=COMDLG_VIEW_MESSAGE) return 0;

    PIDLIST_ABSOLUTE *items=NULL;
    LONG event=0;
    if (hwnd!=window || (DWORD)lp!=GetCurrentProcessId() || !wp ||
        OrdinalWatchLock((HANDLE)wp,(DWORD)lp+1,&items,&event)) ExitProcess(1);
    HANDLE lock=OrdinalWatchLock((HANDLE)wp,(DWORD)lp,&items,&event);
    WCHAR path[MAX_PATH];
    if (!lock || !items || !items[0] || items[1] ||
        !SHGetPathFromIDListW(items[0],path)) ExitProcess(2);
    if (message==COMDLG_ITEM_MESSAGE) {
        if (event!=SHCNE_CREATE || !same(path,file)) ExitProcess(3);
        if (++item_events!=1) ExitProcess(4);
    } else {
        if (event!=SHCNE_UPDATEDIR || !same(path,directory)) ExitProcess(5);
        if (++view_events!=1) ExitProcess(6);
    }
    if (!OrdinalWatchUnlock(lock) || OrdinalWatchUnlock(lock)) ExitProcess(7);
    last_packet=(HANDLE)wp;
    return 0;
}

static int prepare(HWND *out,PIDLIST_ABSOLUTE *pidl)
{
    const WNDCLASSW cls={.lpszClassName=class_name,.lpfnWndProc=handler};
    if (!RegisterClassW(&cls)) return 10;
    *out=CreateWindowExW(0,class_name,class_name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!*out) return 11;
    if (SHParseDisplayName(directory,NULL,pidl,0,NULL)!=S_OK || !*pidl) return 12;
    return 0;
}

void start(void)
{
    LPCWSTR args=GetCommandLineW();
    while (*args) ++args;
    const BOOL provider_active=args[-1]==L'1';
    PIDLIST_ABSOLUTE root=NULL;
    int result=prepare(&window,&root);
    if (result) ExitProcess(result);
    const SHChangeNotifyEntry item={root,FALSE};
    // A nonrecursive host watch is enough. The guest shell subscription's
    // recursive flag is independent; this browser test uses a direct child.
    SHChangeNotifyRegisterThread(SCNRT_ENABLE);
    ULONG item_id=OrdinalWatchRegister(window,COMDLG_SOURCES,COMDLG_ITEM_MASK,
        COMDLG_ITEM_MESSAGE,1,&item);
    DWORD item_error=GetLastError();
    ULONG view_id=OrdinalWatchRegister(window,COMDLG_SOURCES,COMDLG_VIEW_MASK,
        COMDLG_VIEW_MESSAGE,1,&item);
    DWORD view_error=GetLastError();
    SHChangeNotifyRegisterThread(SCNRT_DISABLE); // registration batch finished
    ILFree(root);
    if (!provider_active) {
        if (item_id || view_id || item_error!=ERROR_NOT_SUPPORTED ||
            view_error!=ERROR_NOT_SUPPORTED) ExitProcess(13);
        SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW,directory,NULL);
        SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,file,NULL);
        if (item_events || view_events || !DestroyWindow(window)) ExitProcess(14);
        if (FindFirstChangeNotificationW(directory,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME)!=INVALID_HANDLE_VALUE ||
            GetLastError()!=ERROR_NOT_SUPPORTED) ExitProcess(20);
        ExitProcess(42);
    }

    /* Enable only after an actual optional provider wired to this browser
     * fixture acknowledges open. The parent emits a true scoped rescan
     * after the marker; we deliberately do not synthesize it in the EXE. */
    if (!item_id || !view_id || item_id==view_id) ExitProcess(15);
    _cputs("COMDLG directory notification fixtures ready");
    MSG message;
    while (!view_events && GetMessageW(&message,NULL,0,0)>0) DispatchMessageW(&message);
    if (view_events!=1 || item_events ||
        OrdinalWatchLock(last_packet,GetCurrentProcessId(),NULL,NULL)) ExitProcess(16);
    if (!OrdinalWatchDeregister(item_id) || !OrdinalWatchDeregister(view_id)) ExitProcess(17);
    if (SHParseDisplayName(directory,NULL,&root,0,NULL)!=S_OK || !root) ExitProcess(18);
    const SHChangeNotifyEntry last={root,FALSE};
    // Not inside an SCNRT bracket: a synchronous registration must wait for
    // the third provider to acknowledge readiness, then HWND destruction
    // must close that upstream watch without an explicit Deregister.
    ULONG destroyed=OrdinalWatchRegister(window,COMDLG_SOURCES,COMDLG_VIEW_MASK,
        COMDLG_VIEW_MESSAGE,1,&last);
    ILFree(root);
    if (!destroyed || !DestroyWindow(window)) ExitProcess(19);
    _cputs("COMDLG directory watch window destroyed");

    HANDLE changes=FindFirstChangeNotificationW(directory,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME);
    if (changes==INVALID_HANDLE_VALUE || WaitForSingleObject(changes,0)!=WAIT_TIMEOUT) ExitProcess(21);
    _cputs("Waitable directory watch ready");
    if (WaitForSingleObject(changes,2000)!=WAIT_OBJECT_0 ||
        WaitForSingleObject(changes,0)!=WAIT_OBJECT_0 || !FindNextChangeNotification(changes) ||
        WaitForSingleObject(changes,0)!=WAIT_TIMEOUT) ExitProcess(22);
    _cputs("Waitable directory watch rearmed");
    if (WaitForSingleObject(changes,2000)!=WAIT_OBJECT_0 || !FindCloseChangeNotification(changes) ||
        FindNextChangeNotification(changes) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(23);
    ExitProcess(42);
}
