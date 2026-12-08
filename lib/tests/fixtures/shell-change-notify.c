#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) ULONG WINAPI OrdinalNotifyRegister(HWND,int,LONG,UINT,int,const SHChangeNotifyEntry *);
__declspec(dllimport) BOOL WINAPI OrdinalNotifyDeregister(ULONG);
__declspec(dllimport) HANDLE WINAPI OrdinalNotifyLock(HANDLE,DWORD,PIDLIST_ABSOLUTE **,LONG *);
__declspec(dllimport) BOOL WINAPI OrdinalNotifyUnlock(HANDLE);
static const WCHAR class_name[]=L"GuestShellNotificationFixture";
static const WCHAR directory[]=L"C:\\Watch";
static const WCHAR same[]=L"C:\\wATCH";
static const WCHAR first[]=L"C:\\Watch\\Nested\\日本.txt";
static const WCHAR second[]=L"C:\\Else\\한국.txt";
static ULONG main_subscription;
static HWND main_window;
static DWORD sequence, last_error;
static HANDLE last_change;
static const UINT delivery=WM_APP+7, legacy=WM_APP+8;

static BOOL equal(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static void check_item(PCIDLIST_ABSOLUTE pidl,LPCWSTR expect)
{
    WCHAR value[MAX_PATH];
    if (!SHGetPathFromIDListW(pidl,value) || !equal(value,expect)) ExitProcess(1);
}

static LRESULT CALLBACK notify_window(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_NCCREATE) return TRUE;
    if (message==delivery) {
        PIDLIST_ABSOLUTE *items=(void *)1;
        LONG event=1;
        if (window!=main_window || (DWORD)lp!=GetCurrentProcessId() ||
            OrdinalNotifyLock((HANDLE)wp,(DWORD)lp+1,&items,&event) || items || event)
            ExitProcess(2);
        HANDLE handle=OrdinalNotifyLock((HANDLE)wp,(DWORD)lp,&items,&event);
        if (!handle || !items || OrdinalNotifyLock((HANDLE)wp,(DWORD)lp,NULL,NULL)) ExitProcess(3);
        ++sequence;
        if (sequence==1 && event!=SHCNE_CREATE) ExitProcess(4);
        if (sequence==2 && event!=SHCNE_RENAMEITEM) ExitProcess(5);
        check_item(items[0],first);
        if (sequence==2) check_item(items[1],second);
        else if (items[1]) ExitProcess(6);
        if (!OrdinalNotifyUnlock(handle) || OrdinalNotifyUnlock(handle)) ExitProcess(7);
        last_change=(HANDLE)wp;
    } else if (message==legacy) {
        PIDLIST_ABSOLUTE *items=(void *)wp;
        if (lp!=SHCNE_UPDATEDIR || items[1]) ExitProcess(8);
        check_item(items[0],same);
        sequence+=10;
    }
    return 0;
}

static HWND make_window(void)
{
    return CreateWindowExW(0,class_name,class_name,WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
}

static DWORD WINAPI outsider(void *argument)
{
    const SHChangeNotifyEntry *request=argument;
    SHChangeNotifyRegisterThread(SCNRT_ENABLE);
    if (OrdinalNotifyDeregister(main_subscription) ||
        OrdinalNotifyRegister(main_window,SHCNRF_ShellLevel,SHCNE_CREATE,legacy,1,request)) return 1;
    HWND window=make_window();
    ULONG own=window?OrdinalNotifyRegister(window,SHCNRF_ShellLevel,SHCNE_UPDATEDIR,legacy,1,request):0;
    SHChangeNotifyRegisterThread(SCNRT_DISABLE);
    if (!own) return 2;
    /* The other thread has a real independent subscription; its windows
     * are never called on the primary guest thread. */
    SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW,same,NULL);
    if (sequence!=22 || !OrdinalNotifyDeregister(own) || !DestroyWindow(window)) return 3;
    SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,first,NULL);
    return sequence==22 ? 42 : 4;
}

void start(void)
{
    WNDCLASSW cls={.lpszClassName=class_name,.lpfnWndProc=notify_window};
    if (!RegisterClassW(&cls) || !(main_window=make_window())) ExitProcess(10);
    PIDLIST_ABSOLUTE pidl;
    if (SHParseDisplayName(directory,NULL,&pidl,0,NULL)) ExitProcess(11);
    const SHChangeNotifyEntry request={pidl,TRUE}, nonrecursive={pidl,FALSE};
    if (OrdinalNotifyRegister(main_window,SHCNRF_InterruptLevel|SHCNRF_ShellLevel|SHCNRF_NewDelivery,
                              SHCNE_CREATE,WM_APP,1,&request) ||
        GetLastError()!=ERROR_NOT_SUPPORTED ||
        OrdinalNotifyRegister(main_window,SHCNRF_ShellLevel,SHCNE_CREATE,WM_APP,0,&request))
        ExitProcess(12);

    SetLastError(0x391);
    SHChangeNotifyRegisterThread(SCNRT_DISABLE); /* unmatched must not allocate or reset another thread */
    SHChangeNotifyRegisterThread(SCNRT_ENABLE);
    SHChangeNotifyRegisterThread(SCNRT_ENABLE);
    if (GetLastError()!=0x391) ExitProcess(13);
    main_subscription=OrdinalNotifyRegister(main_window,SHCNRF_ShellLevel|SHCNRF_NewDelivery,
                                           SHCNE_CREATE|SHCNE_RENAMEITEM,delivery,1,&request);
    ULONG second_id=OrdinalNotifyRegister(main_window,SHCNRF_ShellLevel,SHCNE_UPDATEDIR,legacy,1,&nonrecursive);
    if (!main_subscription || !second_id || main_subscription>=second_id) ExitProcess(14);
    SHChangeNotifyRegisterThread(SCNRT_DISABLE);
    ULONG cancelled=OrdinalNotifyRegister(main_window,SHCNRF_ShellLevel,SHCNE_CREATE,legacy,1,&request);
    if (!cancelled || !OrdinalNotifyDeregister(cancelled) || OrdinalNotifyDeregister(cancelled)) ExitProcess(15);
    SHChangeNotifyRegisterThread(SCNRT_DISABLE); /* join both async registry updates */
    ILFree(pidl);
    SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,L"C:\\Watcher\\Nested\\日本.txt",NULL);
    SHChangeNotify(SHCNE_DELETE,SHCNF_PATHW,first,NULL);
    SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW,L"C:\\Watch\\Nested",NULL);
    if (sequence) ExitProcess(16);
    SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,first,NULL);
    if (sequence!=1 || OrdinalNotifyLock(last_change,GetCurrentProcessId(),NULL,NULL)) ExitProcess(17);
    SHChangeNotify(SHCNE_RENAMEITEM,SHCNF_PATHW|SHCNF_FLUSH,first,second);
    if (sequence!=2 || OrdinalNotifyLock(last_change,GetCurrentProcessId(),NULL,NULL)) ExitProcess(18);
    if (SHParseDisplayName(same,NULL,&pidl,0,NULL)) ExitProcess(19);
    SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_IDLIST,pidl,NULL);
    if (sequence!=12) ExitProcess(20);
    const SHChangeNotifyEntry child_request={pidl,FALSE};
    HANDLE worker=CreateThread(NULL,0,outsider,(void *)&child_request,0,NULL);
    if (!worker || WaitForSingleObject(worker,15000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&last_error) || last_error!=42 || !CloseHandle(worker)) ExitProcess(21);
    ILFree(pidl);
    if (sequence!=22 || !OrdinalNotifyDeregister(main_subscription) || !DestroyWindow(main_window)) ExitProcess(22);
    SHChangeNotify(SHCNE_UPDATEDIR,SHCNF_PATHW,same,NULL); /* stale HWND is swept */
    if (sequence!=22 || OrdinalNotifyDeregister(second_id)) ExitProcess(23);
    ExitProcess(42);
}
