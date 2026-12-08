#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) void WINAPI StorageRecordRecent(PCIDLIST_ABSOLUTE,PCWSTR,PCWSTR,PCWSTR,
                                                    DWORD,DWORD,DWORD,BOOL);
__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);

static const WCHAR file[]=L"C:\\Books\\日本.TXT";
static const WCHAR lower[]=L"c:\\books\\日本.txt";
static const WCHAR missing[]=L"C:\\Books\\Missing.txt";
static const WCHAR denied[]=L"C:\\Books\\Denied.txt";
static const WCHAR folder[]=L"C:\\Books\\Folder.txt";
static const WCHAR foreign[]=L"C:\\Books\\Child.txt";
static const WCHAR canceled[]=L"C:\\Books\\Canceled.txt";
static const WCHAR executable[]=L"C:\\Books\\Skip.exe";
static const BYTE desktop[]={0,0};
static const BYTE broken[]={1,0,0,0};

static PIDLIST_ABSOLUTE make(PCWSTR path)
{
    PIDLIST_ABSOLUTE pidl=SHSimpleIDListFromPath(path);
    if (!pidl) ExitProcess(5);
    return pidl;
}
static void recent(PCWSTR path)
{
    PIDLIST_ABSOLUTE pidl=make(path);
    StorageRecordRecent(pidl,path,NULL,NULL,1,2,0,TRUE);
    ILFree(pidl);
}
static void run_child(void)
{
    STARTUPINFOW startup={0};
    PROCESS_INFORMATION info={0};
    static WCHAR command[]=L"\"C:\\Fixtures\\storage-recent.exe\" c";
    startup.cb=sizeof(startup);
    if (!CreateProcessW(L"C:\\Fixtures\\storage-recent.exe",command,NULL,NULL,FALSE,
                        0,NULL,NULL,&startup,&info)) ExitProcess(8);
    DWORD status;
    if (WaitForSingleObject(info.hProcess,15000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(info.hProcess,&status) || status!=42) ExitProcess(9);
    if (!CloseHandle(info.hThread) || !CloseHandle(info.hProcess)) ExitProcess(10);
}
void start(void)
{
    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]==L'c') { recent(foreign); ExitProcess(42); }
    if (mode[-1]==L'x') { recent(canceled); ExitProcess(42); }
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC ordinal=GetProcAddress(shell,MAKEINTRESOURCEA(903));
    if (!ordinal || ordinal!=(FARPROC)StorageRecordRecent || GetProcAddress(shell,"StorageRecordRecent"))
        ExitProcess(1);

    PIDLIST_ABSOLUTE primary=make(file);
    StorageRecordRecent(primary,file,NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,file,NULL,NULL,0,3,0,TRUE);
    StorageRecordRecent(primary,lower,NULL,NULL,1,2,0,TRUE); /* same doc/mode, different case */
    StorageRecordRecent(primary,missing,NULL,NULL,1,2,0,TRUE); /* mismatch */
    StorageRecordRecent(primary,file,NULL,NULL,0,2,0,TRUE);
    StorageRecordRecent(primary,file,NULL,NULL,1,3,0,TRUE);
    StorageRecordRecent(primary,file,NULL,NULL,0,4,0,TRUE);
    StorageRecordRecent(primary,file,L"OtherApp",NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,file,NULL,L"Unknown",1,2,0,TRUE);
    StorageRecordRecent(primary,file,NULL,NULL,1,2,1,TRUE);
    StorageRecordRecent(primary,file,NULL,NULL,1,2,0,FALSE);
    StorageRecordRecent(primary,file,NULL,NULL,1,2,0,2);
    StorageRecordRecent(primary,NULL,NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(NULL,file,NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent((PCIDLIST_ABSOLUTE)desktop,file,NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent((PCIDLIST_ABSOLUTE)broken,file,NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,L"C:\\Books\\..\\Books\\日本.TXT",NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,L"C:\\Books\\日本.TXT:stream",NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,L"C:\\Books\\NUL.TXT",NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,L"\\\\device\\path\\file.TXT",NULL,NULL,1,2,0,TRUE);
    StorageRecordRecent(primary,L"Books\\日本.TXT",NULL,NULL,1,2,0,TRUE);
    ILFree(primary);

    recent(missing);
    recent(denied);
    recent(folder);
    recent(executable);
    if (mode[-1]==L'1') run_child();
    ExitProcess(42);
}
