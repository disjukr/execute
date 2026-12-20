#include <windows.h>
#include <shlobj.h>

static const WCHAR roaming[]=L"E:\\Workspaces\\Roaming";
static const WCHAR desktop[]=L"E:\\Workspaces\\Desktop";
static const WCHAR recent[]=L"E:\\Workspaces\\Roaming\\Microsoft\\Windows\\Recent";
static const WCHAR missing[]=L"E:\\Workspaces\\Missing";

static BOOL path_eq(LPCWSTR a,LPCWSTR b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
void start(void)
{
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    BOOL configured=command[-1]==L'1';
    WCHAR path[MAX_PATH];
    if (SHGetFolderPathW(NULL,CSIDL_FONTS|CSIDL_FLAG_DONT_VERIFY,NULL,SHGFP_TYPE_CURRENT,path)!=S_OK ||
        !path_eq(path,L"C:\\windows\\Fonts")) ExitProcess(14);
    path[0]=L'X';
    if (SHGetSpecialFolderPathW(NULL,path,CSIDL_DRIVES,FALSE) || path[0]) ExitProcess(1);
    if (SHGetSpecialFolderPathW(NULL,NULL,CSIDL_APPDATA,FALSE)) ExitProcess(2);
    PIDLIST_ABSOLUTE id=(void *)(UINT_PTR)1;
    if (SHGetSpecialFolderLocation(NULL,CSIDL_DRIVES,&id)!=E_NOTIMPL || id) ExitProcess(3);
    if (SHGetFolderLocation(NULL,CSIDL_DESKTOP,NULL,1,&id)!=E_INVALIDARG || id) ExitProcess(4);
    if (SHGetFolderPathW(NULL,CSIDL_APPDATA,(HANDLE)(UINT_PTR)1,SHGFP_TYPE_CURRENT,path)!=E_NOTIMPL ||
        path[0] || SHGetFolderPathW(NULL,CSIDL_APPDATA,NULL,99,path)!=E_INVALIDARG)
        ExitProcess(5);
    if (SHGetSpecialFolderPathW(NULL,path,CSIDL_APPDATA,TRUE)!=configured ||
        (configured ? !path_eq(path,roaming) : !!path[0])) ExitProcess(6);
    if (configured) {
        if (SHGetFolderPathW(NULL,CSIDL_PERSONAL|CSIDL_FLAG_DONT_VERIFY,NULL,SHGFP_TYPE_CURRENT,path)!=S_OK ||
            !path_eq(path,missing)) ExitProcess(7);
        if (SHGetSpecialFolderPathW(NULL,path,CSIDL_PERSONAL,TRUE) || path[0]) ExitProcess(8);
        if (SHGetFolderPathW(NULL,CSIDL_PERSONAL|CSIDL_FLAG_CREATE|CSIDL_FLAG_DONT_VERIFY,
                            NULL,SHGFP_TYPE_CURRENT,path)!=HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ||
            path[0]) ExitProcess(9);
    }
    if (SHGetSpecialFolderLocation(NULL,CSIDL_DESKTOP,&id)!=S_OK || !id || id->mkid.cb)
        ExitProcess(10);
    if (SHGetPathFromIDListW(id,path)!=configured || (configured ? !path_eq(path,desktop) : !!path[0]))
        ExitProcess(11);
    ILFree(id);
    if (configured) {
        if (SHGetSpecialFolderLocation(NULL,CSIDL_DESKTOPDIRECTORY,&id)!=S_OK || !id || !id->mkid.cb ||
            !SHGetPathFromIDListW(id,path) || !path_eq(path,desktop)) ExitProcess(12);
        ILFree(id);
        if (SHGetSpecialFolderLocation(NULL,CSIDL_RECENT,&id)!=S_OK || !id ||
            !SHGetPathFromIDListW(id,path) || !path_eq(path,recent)) ExitProcess(13);
        ILFree(id);
    }
    ExitProcess(42);
}
