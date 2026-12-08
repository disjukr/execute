#include <windows.h>
#include <initguid.h>
#include <shlobj.h>
#include <knownfolders.h>

typedef UINT (WINAPI *releases_fn)(void);
static releases_fn releases;
static UINT expected_releases;

static BYTE desktop_root[]={0,0};
static BYTE computer[]={20,0,0x1f,0,
    0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d,0,0};

static BOOL same(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static void invalid(REFKNOWNFOLDERID folder,DWORD flags,HANDLE token,HRESULT error,UINT exit)
{
    PIDLIST_ABSOLUTE out=(PIDLIST_ABSOLUTE)1;
    if (SHGetKnownFolderIDList(folder,flags,token,&out)!=error || out) ExitProcess(exit);
}
static void physical(REFKNOWNFOLDERID folder,DWORD flags,PCWSTR name,UINT exit)
{
    PIDLIST_ABSOLUTE out=NULL;
    if (SHGetKnownFolderIDList(folder,flags,NULL,&out)!=S_OK || !out) ExitProcess(exit);
    BYTE *start=(BYTE *)out;
    for (UINT i=0;i<20;++i) if (start[i]!=computer[i]) ExitProcess(exit+1);
    PUIDLIST_RELATIVE drive=ILFindChild((PIDLIST_ABSOLUTE)computer,out);
    WCHAR path[MAX_PATH];
    if ((BYTE *)drive!=start+20 || !ILIsParent((PCIDLIST_ABSOLUTE)desktop_root,out,FALSE) ||
        !SHGetPathFromIDListW(out,path) || !same(path,name)) ExitProcess(exit+2);
    ILFree((PIDLIST_RELATIVE)out);
    expected_releases+=2; /* Resolved path then the independently owned result. */
    if (releases && releases()!=expected_releases) ExitProcess(exit+3);
}

void start(void)
{
    LPCWSTR cmd=GetCommandLineW(),end=cmd;
    while (*end) ++end;
    WCHAR mode=end>cmd ? end[-1] : L'0';
    if (mode==L'2') {
        HMODULE combase=LoadLibraryW(L"combase.dll");
        releases=(releases_fn)GetProcAddress(combase,"fixtureReleases");
        if (!combase || !releases || releases()) ExitProcess(1);
    }
    if (!GetProcAddress(GetModuleHandleW(L"shell32.dll"),"SHGetKnownFolderIDList") ||
        SHGetKnownFolderIDList(&FOLDERID_Desktop,0,NULL,NULL)!=E_INVALIDARG) ExitProcess(2);
    PIDLIST_ABSOLUTE desktop=NULL;
    if (SHGetKnownFolderIDList(&FOLDERID_Desktop,0,NULL,&desktop)!=S_OK ||
        !desktop || (BYTE *)desktop==desktop_root ||
        ILGetSize((PCUIDLIST_RELATIVE)desktop)!=2 ||
        !ILIsEqual((PCIDLIST_ABSOLUTE)desktop_root,desktop)) ExitProcess(3);
    ILFree((PIDLIST_RELATIVE)desktop);
    if (releases && releases()!=++expected_releases) ExitProcess(4);

    const DWORD no_alias=KF_FLAG_NO_ALIAS, skip=KF_FLAG_DONT_VERIFY;
    invalid(NULL,0,NULL,E_INVALIDARG,5);
    invalid(&FOLDERID_UsersFiles,0,NULL,E_NOTIMPL,6);
    invalid(&FOLDERID_PrintersFolder,0,NULL,E_NOTIMPL,7);
    invalid(&FOLDERID_DocumentsLibrary,0,NULL,E_NOTIMPL,8);
    invalid(&FOLDERID_Documents,skip|no_alias,NULL,E_NOTIMPL,9);
    invalid(&FOLDERID_Desktop,no_alias,NULL,E_NOTIMPL,10);
    invalid(&FOLDERID_Public,0,NULL,E_NOTIMPL,11);
    invalid(&FOLDERID_Windows,0x80000000,NULL,E_NOTIMPL,12); /* Alias-only. */
    invalid(&FOLDERID_Windows,KF_FLAG_CREATE,NULL,E_NOTIMPL,13);
    invalid(&FOLDERID_Windows,skip,(HANDLE)(UINT_PTR)-1,E_NOTIMPL,14);
    invalid(&FOLDERID_AppsFolder,0,NULL,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),15);

    physical(&FOLDERID_Windows,no_alias|skip,L"C:\\windows",16);
    if (mode==L'0') {
        invalid(&FOLDERID_Windows,0,NULL,E_NOTIMPL,20);
        ExitProcess(42);
    }
    physical(&FOLDERID_Windows,0,L"C:\\windows",21);
    physical(&FOLDERID_Public,no_alias|skip,L"E:\\共有\\Public",25);
    physical(&FOLDERID_Public,no_alias,L"E:\\共有\\Public",29);
    ExitProcess(42);
}
