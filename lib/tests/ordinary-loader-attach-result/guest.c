/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllimport) int _cputs(const char *);
static volatile LONG worker_ready, primary_loaded;
static HMODULE control_module;
static DWORD primary_tid;

static BOOL rendezvous(volatile LONG *flag)
{
    for (unsigned i=0;i<6000;++i) {
        if (InterlockedCompareExchange(flag,0,0)) return TRUE;
        if (WaitForSingleObject(GetCurrentThread(),1)!=WAIT_TIMEOUT) return FALSE;
    }
    return FALSE;
}

static DWORD WINAPI ObserveControl(void *unused)
{
    static const WCHAR name[]=L"attach-control.dll";
    if (GetCurrentThreadId()==primary_tid || GetModuleHandleW(name) ||
        GetLastError()!=ERROR_MOD_NOT_FOUND) return 21;
    InterlockedExchange(&worker_ready,1);

    /* Compete with an ordinary load without ever waiting from DllMain.
       Every successful query, if observed before final publication, must
       name the same successfully attached image as the final query. */
    HMODULE around_load=NULL;
    for (unsigned i=0;i<6000 && !InterlockedCompareExchange(&primary_loaded,0,0);++i) {
        HMODULE image=GetModuleHandleW(name);
        if (image && around_load && around_load!=image) return 22;
        if (image) around_load=image;
        else if (GetLastError()!=ERROR_MOD_NOT_FOUND) return 23;
        if (WaitForSingleObject(GetCurrentThread(),1)!=WAIT_TIMEOUT) return 24;
    }
    if (!InterlockedCompareExchange(&primary_loaded,0,0) ||
        !control_module || GetModuleHandleW(name)!=control_module ||
        (around_load && around_load!=control_module)) return 25;
    return 61;
}

/* All observations use documented borrowed name lookup, never a private
 * loader list or backing image. Query both encodings in each process. */
static BOOL lookup_absent(const WCHAR *wide,const char *ansi)
{
    return !GetModuleHandleW(wide) && GetLastError()==ERROR_MOD_NOT_FOUND &&
           !GetModuleHandleA(ansi) && GetLastError()==ERROR_MOD_NOT_FOUND;
}

static BOOL control_is(HMODULE expected)
{
    return expected && GetModuleHandleW(L"attach-control.dll")==expected &&
           GetModuleHandleA("attach-control.dll")==expected;
}

static BOOL reject_load_is_hidden(void)
{
    return lookup_absent(L"attach-reject.dll","attach-reject.dll") &&
           !LoadLibraryW(L"C:\\Fixture\\attach-reject.dll") &&
           GetLastError()==ERROR_DLL_INIT_FAILED &&
           lookup_absent(L"attach-reject.dll","attach-reject.dll");
}

static DWORD WINAPI RejectOnWorker(void *unused)
{
    (void)unused;
    if (GetCurrentThreadId()==primary_tid || !control_is(control_module)) return 26;
    if (!reject_load_is_hidden()) return 27;
    return control_is(control_module) ? 62 : 28;
}

static void CheckProcessIsolation(BOOL child)
{
    if (!lookup_absent(L"attach-control.dll","attach-control.dll") ||
        !lookup_absent(L"attach-reject.dll","attach-reject.dll")) ExitProcess(30);
    const HMODULE good=LoadLibraryW(L"C:\\Fixture\\attach-control.dll");
    if (!control_is(good)) ExitProcess(31);

    if (child) {
        if (!reject_load_is_hidden() || !control_is(good)) ExitProcess(32);
        _cputs("isolation:child-started-with-neither-name\n");
        _cputs("isolation:child-attached-control-and-hid-rejection\n");
        ExitProcess(63);
    }

    primary_tid=GetCurrentThreadId();
    control_module=good;
    HANDLE worker=CreateThread(NULL,0,RejectOnWorker,NULL,0,NULL);
    DWORD code=0;
    if (!worker || WaitForSingleObject(worker,6000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(worker,&code)) ExitProcess(33);
    if (code!=62) ExitProcess(code);
    if (!CloseHandle(worker) || !control_is(good) ||
        !lookup_absent(L"attach-reject.dll","attach-reject.dll")) ExitProcess(34);
    _cputs("isolation:worker-rejected-owner-kept-control\n");

    STARTUPINFOW startup={.cb=sizeof(startup)};
    PROCESS_INFORMATION created;
    WCHAR command[]=L"I";
    if (!CreateProcessW(L"C:\\Fixture\\attach-child.exe",command,NULL,NULL,FALSE,0,
                        NULL,NULL,&startup,&created)) ExitProcess(35);
    if (WaitForSingleObject(created.hProcess,6000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(created.hProcess,&code)) ExitProcess(36);
    if (code!=63) ExitProcess(code);
    if (!CloseHandle(created.hThread) || !CloseHandle(created.hProcess) ||
        !control_is(good) || !lookup_absent(L"attach-reject.dll","attach-reject.dll"))
        ExitProcess(37);
    _cputs("isolation:owner-unchanged-after-child\n");
    ExitProcess(42);
}

static void report_error(DWORD error)
{
    static const char digits[]="0123456789abcdef";
    char line[]="last-error:00000000\n";
    for (unsigned i=0;i<8;i++) line[11+i]=digits[(error>>(28-4*i))&15];
    _cputs(line);
}

void Start(void)
{
    const WCHAR mode=*GetCommandLineW();
    if (mode==L'U') {
        static const WCHAR path[]=L"C:\\Fixture\\attach-control.dll";
        HMODULE kernelbase=LoadLibraryW(L"kernelbase.dll");
        BOOL (WINAPI *free_library)(HMODULE)=(void *)GetProcAddress(kernelbase,"FreeLibrary");
        HMODULE first=LoadLibraryW(path),second=LoadLibraryW(path);
        if (!free_library || !first || first!=second) ExitProcess(71);
        void (WINAPI *watch)(unsigned *)=(void *)GetProcAddress(first,"WatchDetach");
        unsigned count=0;
        if (!watch) ExitProcess(72);
        watch(&count);
        if (!free_library(first) || !control_is(second) || count) ExitProcess(73);
        if (!free_library(second) || count!=1 ||
            !lookup_absent(L"attach-control.dll","attach-control.dll")) ExitProcess(74);
        DWORD protection;
        BOOL (WINAPI *protect)(LPVOID,SIZE_T,DWORD,PDWORD)=(void *)GetProcAddress(kernelbase,"VirtualProtect");
        if (!protect || protect(second,4096,PAGE_READONLY,&protection)) ExitProcess(75);
        HMODULE reloaded=LoadLibraryW(path);
        if (!control_is(reloaded) || !free_library(reloaded) || count!=1) ExitProcess(76);
        _cputs("unload:references-detach-release-reload\n");
        ExitProcess(42);
    }
    if (mode==L'S' || mode==L'I') CheckProcessIsolation(mode==L'I');
    const BOOL rejecting=mode==L'R';
    const WCHAR *name=rejecting ? L"attach-reject.dll" : L"attach-control.dll";
    const char *ansi_name=rejecting ? "attach-reject.dll" : "attach-control.dll";
    const WCHAR *path=rejecting ? L"C:\\Fixture\\attach-reject.dll" : L"C:\\Fixture\\attach-control.dll";
    if (GetModuleHandleW(name) || GetLastError()!=ERROR_MOD_NOT_FOUND)
        ExitProcess(10);

    HANDLE worker=NULL;
    if (!rejecting) {
        primary_tid=GetCurrentThreadId();
        worker=CreateThread(NULL,0,ObserveControl,NULL,0,NULL);
        if (!worker || !rendezvous(&worker_ready)) ExitProcess(14);
    }
    SetLastError(0);
    const HMODULE loaded=LoadLibraryW(path);
    const DWORD load_error=GetLastError();
    _cputs(loaded ? "load:returned-handle\n" : "load:returned-null\n");
    report_error(load_error);

    SetLastError(0);
    const HMODULE visible=GetModuleHandleW(name);
    const DWORD lookup_error=GetLastError();
    /* Compare only NULL/identity; do not dereference or otherwise use a handle. */
    _cputs(visible ? "lookup:returned-handle\n" : "lookup:returned-null\n");
    report_error(lookup_error);
    SetLastError(0);
    const HMODULE visible_ansi=GetModuleHandleA(ansi_name);
    const DWORD ansi_error=GetLastError();
    _cputs(visible_ansi ? "lookup-ansi:returned-handle\n" : "lookup-ansi:returned-null\n");
    report_error(ansi_error);
    if (rejecting) {
        if (loaded || load_error!=ERROR_DLL_INIT_FAILED) ExitProcess(11);
        if (visible || lookup_error!=ERROR_MOD_NOT_FOUND || visible_ansi || ansi_error!=ERROR_MOD_NOT_FOUND)
            ExitProcess(12);
    } else {
        if (!loaded || loaded!=visible || loaded!=visible_ansi) ExitProcess(13);
        _cputs("control:reentrant-self-lookup\n");
        control_module=loaded;
        InterlockedExchange(&primary_loaded,1);
        DWORD code;
        if (WaitForSingleObject(worker,6000)!=WAIT_OBJECT_0 ||
            !GetExitCodeThread(worker,&code) || code!=61 || !CloseHandle(worker)) ExitProcess(15);
        _cputs("control:worker-before-and-after\n");
    }
    ExitProcess(42);
}
