/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <shlobj.h>

static const WCHAR root[]=L"C:\\Workspace\\Projects",child[]=L"C:\\Workspace\\Projects\\자료";
static HWND dialog;
static int changes;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static int CALLBACK select_folder(HWND hwnd,UINT message,LPARAM data,LPARAM cookie)
{
    if (!IsWindow(hwnd) || cookie!=0x87654321) ExitProcess(11);
    if (message==BFFM_INITIALIZED) {
        dialog=hwnd;
        if (SendMessageW(hwnd,BFFM_SETSELECTIONW,TRUE,(LPARAM)L"C:\\Workspace") ||
            SendMessageW(hwnd,BFFM_SETSELECTIONW,TRUE,(LPARAM)L"C:\\Workspace\\Projects\\日本어.txt"))
            ExitProcess(12);
        SendMessageW(hwnd,BFFM_SETSELECTIONW,TRUE,(LPARAM)child);
        SendMessageW(hwnd,BFFM_SETOKTEXT,0,(LPARAM)L"여기 선택");
        SendMessageW(hwnd,BFFM_ENABLEOK,0,FALSE);
    } else if (message==BFFM_SELCHANGED) {
        WCHAR path[MAX_PATH];
        if (hwnd!=dialog || !SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)data,path) ||
            !same(path,changes ? root : child)) ExitProcess(13);
        changes++;
        SendMessageW(hwnd,BFFM_ENABLEOK,0,TRUE);
    }
    return 0;
}

static int CALLBACK select_ansi(HWND hwnd,UINT message,LPARAM data,LPARAM cookie)
{
    if (message==BFFM_INITIALIZED) {
        dialog=hwnd;
        SendMessageW(hwnd,BFFM_SETSELECTIONA,TRUE,(LPARAM)"C:\\Workspace\\Projects");
    }
    return 0;
}

void start(void)
{
    WCHAR display[MAX_PATH],path[MAX_PATH];
    display[0]=0;
    PIDLIST_ABSOLUTE folder=NULL;
    if (SHParseDisplayName(root,NULL,&folder,0,NULL)!=S_OK || !folder) ExitProcess(1);
    BROWSEINFOW info={.pidlRoot=folder,.pszDisplayName=display,.lpszTitle=L"게스트 폴더",
        .ulFlags=BIF_NEWDIALOGSTYLE|BIF_RETURNONLYFSDIRS,.lpfn=select_folder,.lParam=0x87654321};
    PIDLIST_ABSOLUTE id=SHBrowseForFolderW(&info);
    if (!id || changes!=2 || IsWindow(dialog) || !SHGetPathFromIDListW(id,path) || !same(path,root) ||
        !same(display,L"Projects")) ExitProcess(2);
    ILFree(id);
    info.lpfn=NULL;
    info.lpszTitle=L"Cancel folder";
    if (SHBrowseForFolderW(&info) || !same(display,L"Projects")) ExitProcess(3);
    char label[MAX_PATH];
    BROWSEINFOA ansi={.pszDisplayName=label,.lpszTitle="ANSI folder",.lpfn=select_ansi};
    id=SHBrowseForFolderA(&ansi);
    if (!id || IsWindow(dialog) || !SHGetPathFromIDListW(id,path) || !same(path,root)) ExitProcess(4);
    for (int i=0;i<sizeof("Projects");i++) if (label[i]!="Projects"[i]) ExitProcess(5);
    ILFree(id);
    ILFree(folder);
    ExitProcess(42);
}
