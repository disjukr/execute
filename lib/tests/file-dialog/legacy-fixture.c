#include <windows.h>
#include <commdlg.h>
#include <cderr.h>

static const WCHAR root[]=L"C:\\Workspace";
static const WCHAR selected[]=L"C:\\Workspace\\\x65e5\x672c.txt";
static const WCHAR multiple[]=L"C:\\Workspace\0Existing.txt\0\x65e5\x672c.txt\0";
static const WCHAR save[]=L"C:\\Workspace\\Notes.md";
static const WCHAR filters[]=L"Text\0*.txt\0Notes\0*.md\0";
static const DWORD common=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_HIDEREADONLY;
static BOOL equal(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static void check(BOOL ok,UINT code) { if (!ok) ExitProcess(code); }

#ifdef LEGACY_BROWSER
static DWORD WINAPI isolated_error(void *unused)
{
    if (CommDlgExtendedError()) return 1;
    if (GetOpenFileNameW(NULL) || CommDlgExtendedError()!=CDERR_STRUCTSIZE) return 2;
    return 42;
}
#endif

void start(void)
{
    static WCHAR path[MAX_PATH]=L"unchanged", title[40]=L"untouched", tiny[3]=L"x";
    OPENFILENAMEW dialog={0};
    dialog.lpstrFile=path;
    dialog.nMaxFile=ARRAYSIZE(path);
    dialog.lpstrFileTitle=title;
    dialog.nMaxFileTitle=ARRAYSIZE(title);
    dialog.lpstrFilter=filters;
    dialog.nFilterIndex=1;
    dialog.lpstrInitialDir=root;
    dialog.lpstrTitle=L"Open legacy guest file";
    dialog.Flags=common|OFN_FILEMUSTEXIST;
    dialog.nFileOffset=0x7777;
    dialog.nFileExtension=0x8888;
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==CDERR_STRUCTSIZE,10);
    dialog.lStructSize=sizeof(dialog);
    dialog.Flags=(dialog.Flags|OFN_ALLOWMULTISELECT)&~OFN_EXPLORER; /* Old-style short names. */
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==CDERR_DIALOGFAILURE &&
          equal(path,L"unchanged") && dialog.nFileOffset==0x7777,11);
    dialog.Flags=common|OFN_FILEMUSTEXIST;

    /* First actual picker attempt is canceled; no output or extended error. */
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==0 &&
          equal(path,L"unchanged") && equal(title,L"untouched") && dialog.nFileExtension==0x8888,12);
    check(GetOpenFileNameW(&dialog) && !CommDlgExtendedError() && equal(path,selected) &&
          equal(title,L"\x65e5\x672c.txt") && dialog.nFilterIndex==1 &&
          dialog.nFileOffset==13 && dialog.nFileExtension==16,13);
    check(GetFileTitleW(path,NULL,0)==7 && GetFileTitleW(path,title,6)==7 &&
          GetFileTitleW(path,title,7)==0 && equal(title,L"\x65e5\x672c.txt"),14);

    dialog.lpstrFile=tiny;
    dialog.nMaxFile=ARRAYSIZE(tiny);
    dialog.nFileOffset=0x9999;
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==FNERR_BUFFERTOOSMALL &&
          tiny[0]==ARRAYSIZE(selected) && tiny[1]==0 && dialog.nFileOffset==0x9999,15);
    check(GetFileTitleW(selected,title,ARRAYSIZE(title))==0 &&
          CommDlgExtendedError()==FNERR_BUFFERTOOSMALL,16);

#ifdef LEGACY_BROWSER
    DWORD code;
    HANDLE thread=CreateThread(NULL,0,isolated_error,NULL,0,NULL);
    check(thread && WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
          GetExitCodeThread(thread,&code) && code==42 && CloseHandle(thread) &&
          CommDlgExtendedError()==FNERR_BUFFERTOOSMALL,19);
#endif
    dialog.lpstrFile=path;
    path[0]=0;
    dialog.nMaxFile=ARRAYSIZE(path);
    dialog.nMaxFileTitle=4; /* Wide title truncates and terminates, like pinned Wine. */
    dialog.lpstrTitle=L"Save legacy guest file";
    dialog.lpstrDefExt=L"txt";
    dialog.nFilterIndex=2;
    dialog.Flags=common|OFN_OVERWRITEPROMPT|OFN_NOREADONLYRETURN|OFN_NOTESTFILECREATE;
#ifdef LEGACY_BROWSER
    const DWORD first_error=0;
#else
    const DWORD first_error=CDERR_DIALOGFAILURE;
#endif
    check(!GetSaveFileNameW(&dialog) && CommDlgExtendedError()==first_error &&
          !path[0] && dialog.nFileOffset==0x9999,17);
    check(GetSaveFileNameW(&dialog) && !CommDlgExtendedError() &&
          equal(path,save) && equal(title,L"Not") && dialog.nFilterIndex==2 &&
          (dialog.Flags&OFN_EXTENSIONDIFFERENT) && dialog.nFileOffset==13 &&
          dialog.nFileExtension==19,18);

    static WCHAR group[4096];
    dialog.lpstrFile=group;
    dialog.nMaxFile=ARRAYSIZE(group);
    dialog.nMaxFileTitle=ARRAYSIZE(title);
    dialog.lpstrTitle=L"Open several guest files";
    dialog.lpstrDefExt=NULL;
    dialog.nFilterIndex=1;
    dialog.Flags=common|OFN_FILEMUSTEXIST|OFN_ALLOWMULTISELECT;
    group[ARRAYSIZE(selected)]=0x7777;
    check(GetOpenFileNameW(&dialog) && !CommDlgExtendedError() && equal(group,selected) &&
          !group[ARRAYSIZE(selected)] && equal(title,L"\x65e5\x672c.txt") &&
          dialog.nFileOffset==13 && dialog.nFileExtension==16,20);

    dialog.lpstrFile=tiny;
    dialog.nMaxFile=ARRAYSIZE(tiny);
    tiny[0]=0;
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==FNERR_BUFFERTOOSMALL &&
          tiny[0]==ARRAYSIZE(multiple) && !tiny[1] && dialog.nFileOffset==13 &&
          dialog.nFileExtension==16 && equal(title,L"\x65e5\x672c.txt"),21);

    group[0]=0;
    group[ARRAYSIZE(multiple)-1]=0x7777;
    dialog.lpstrFile=group;
    dialog.nMaxFile=ARRAYSIZE(group);
#ifdef LEGACY_BROWSER
    dialog.Flags&=~(OFN_NOCHANGEDIR|OFN_DONTADDTORECENT);
#else
    /* An invalid second item cannot commit a valid first item. */
    check(!GetOpenFileNameW(&dialog) && CommDlgExtendedError()==FNERR_INVALIDFILENAME &&
          !group[0] && dialog.nFileExtension==16,25);
#endif
    check(GetOpenFileNameW(&dialog) && !CommDlgExtendedError() && dialog.nFilterIndex==1 &&
          dialog.nFileOffset==13 && !dialog.nFileExtension && equal(title,L"\x65e5\x672c.txt"),22);
    for (UINT i=0;i<ARRAYSIZE(multiple);++i) check(group[i]==multiple[i],23);
#ifdef LEGACY_BROWSER
    check(GetCurrentDirectoryW(ARRAYSIZE(path),path)==ARRAYSIZE(root)-1 && equal(path,root),24);
#endif

    /* Common Save As flags without OFN_NOTESTFILECREATE. The provider checks
     * its guest workspace for write access before committing the name. */
    static WCHAR copy[MAX_PATH]=L"\x65b0\x3057\x3044";
    dialog.lpstrFile=copy;
    dialog.nMaxFile=ARRAYSIZE(copy);
    dialog.lpstrTitle=L"Save a guest copy";
    dialog.lpstrDefExt=L"md";
    dialog.nFilterIndex=2;
    dialog.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY;
#ifndef LEGACY_BROWSER
    dialog.Flags|=OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    check(!GetSaveFileNameW(&dialog) && CommDlgExtendedError()==CDERR_DIALOGFAILURE &&
          equal(copy,L"\x65b0\x3057\x3044") && !dialog.nFileExtension,26);
#endif
    check(GetSaveFileNameW(&dialog) && !CommDlgExtendedError() &&
          equal(copy,L"C:\\Workspace\\\x65b0\x3057\x3044.md") &&
          equal(title,L"\x65b0\x3057\x3044.md") && dialog.nFileOffset==13 &&
          dialog.nFileExtension==17 && !(dialog.Flags&OFN_EXTENSIONDIFFERENT),27);
    ExitProcess(42);
}
