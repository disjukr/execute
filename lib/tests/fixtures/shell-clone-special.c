#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI OrdinalCloneSpecial(HWND,int,BOOL);
typedef unsigned (WINAPI *release_count)(void);
static const WCHAR roaming[]=L"E:\\Workspaces\\共有\\Roaming";

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    for (;;++a,++b) {
        if (*a!=*b) return FALSE;
        if (!*a) return TRUE;
    }
}

static BOOL desktop(BOOL create)
{
    PIDLIST_ABSOLUTE pidl=OrdinalCloneSpecial(NULL,CSIDL_DESKTOP,create);
    BOOL ok=pidl && !pidl->mkid.cb;
    ILFree(pidl);
    return ok;
}

static BOOL physical(BOOL create)
{
    PIDLIST_ABSOLUTE pidl=OrdinalCloneSpecial(NULL,CSIDL_APPDATA,create);
    if (!pidl) return FALSE;
    WCHAR path[MAX_PATH];
    BOOL ok=pidl->mkid.cb==20 && pidl->mkid.abID[0]==0x1f &&
        SHGetPathFromIDListW(pidl,path) && same(path,roaming);
    ILFree(pidl);
    return ok;
}

void start(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC ordinal=GetProcAddress(shell,MAKEINTRESOURCEA(89));
    if (!ordinal || ordinal!=(FARPROC)OrdinalCloneSpecial ||
        ordinal!=GetProcAddress(shell,"SHCloneSpecialIDList")) ExitProcess(1);
    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    release_count releases=NULL;
    if (mode[-1]==L'2') {
        HMODULE com=LoadLibraryW(L"combase.dll");
        releases=(release_count)GetProcAddress(com,"fixtureReleases");
        if (!releases || releases()) ExitProcess(2);
    }

    if (!desktop(FALSE) || !desktop(TRUE)) ExitProcess(3);
    if (OrdinalCloneSpecial(NULL,CSIDL_DRIVES,FALSE) ||
        OrdinalCloneSpecial(NULL,CSIDL_PERSONAL,FALSE) ||
        OrdinalCloneSpecial(NULL,CSIDL_APPDATA|0x100000,FALSE) ||
        OrdinalCloneSpecial(NULL,CSIDL_APPDATA|CSIDL_FLAG_DONT_VERIFY,FALSE)) ExitProcess(4);

    if (mode[-1]==L'0') {
        if (OrdinalCloneSpecial(NULL,CSIDL_APPDATA,FALSE) ||
            OrdinalCloneSpecial(NULL,CSIDL_APPDATA,TRUE)) ExitProcess(5);
        ExitProcess(42);
    }

    if (!physical(FALSE) || !physical(TRUE)) ExitProcess(6);
    if (OrdinalCloneSpecial(NULL,CSIDL_MYMUSIC,FALSE) ||
        OrdinalCloneSpecial(NULL,CSIDL_MYMUSIC|CSIDL_FLAG_DONT_VERIFY,TRUE) ||
        OrdinalCloneSpecial(NULL,CSIDL_MYVIDEO,TRUE) ||
        OrdinalCloneSpecial(NULL,CSIDL_MYPICTURES,TRUE)) ExitProcess(7);
    /* Two desktop PIDLs plus two path-string/PIDL allocation pairs. */
    if (releases && releases()!=6) ExitProcess(8);
    ExitProcess(42);
}
