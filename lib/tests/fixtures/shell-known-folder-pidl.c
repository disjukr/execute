#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <shlobj.h>
#include <knownfolders.h>

typedef UINT (WINAPI *releases_fn)(void);
typedef void (WINAPI *task_free_fn)(void *);
static releases_fn releases;
static task_free_fn task_free;
static const IID item_id={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const IID persist_id={0x1079acfc,0x29bd,0x11d3,{0x8e,0x0d,0,0xc0,0x4f,0x68,0x37,0xd5}};
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}},unsupported={0x123456,0,0,{0}};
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

static void bad_item(REFKNOWNFOLDERID folder,KNOWN_FOLDER_FLAG flags,HANDLE token,
                     REFIID id,HRESULT error,UINT exit)
{
    void *result=(void *)1;
    if (SHGetKnownFolderItem(folder,flags,token,id,&result)!=error || result) ExitProcess(exit);
}

static void known_item(REFKNOWNFOLDERID folder,KNOWN_FOLDER_FLAG flags,PCWSTR name,UINT exit)
{
    IPersistIDList *persist=NULL;
    if (SHGetKnownFolderItem(folder,flags,NULL,&persist_id,(void **)&persist)!=S_OK || !persist)
        ExitProcess(exit);
    expected_releases+=2; /* Temporary provider path and absolute PIDL. */
    if (releases && releases()!=expected_releases) ExitProcess(exit+1);
    IShellItem *item=NULL;
    IUnknown *identity=NULL;
    if (IPersistIDList_QueryInterface(persist,&item_id,(void **)&item)!=S_OK || !item ||
        IPersistIDList_QueryInterface(persist,&unknown_id,(void **)&identity)!=S_OK ||
        identity!=(void *)item || IUnknown_Release(identity)!=2) ExitProcess(exit+2);
    PWSTR display=NULL;
    PIDLIST_ABSOLUTE pidl=NULL;
    const SFGAOF expected=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    SFGAOF attributes=0;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&display)!=S_OK || !display ||
        !same(display,name) || IShellItem_GetAttributes(item,expected,&attributes)!=S_OK ||
        attributes!=expected) ExitProcess(exit+3);
    /* The deliberate single-slot fixture allocator cannot hold both. */
    if (task_free) task_free(display);
    else if (!HeapFree(GetProcessHeap(),0,display)) ExitProcess(exit+7);
    if (IPersistIDList_GetIDList(persist,&pidl)!=S_OK || !pidl ||
        IPersistIDList_Release(persist)!=1 || IShellItem_Release(item)) ExitProcess(exit+4);
    /* The owned PIDL survives its source and retains desktop ancestry. */
    WCHAR path[MAX_PATH];
    if (!SHGetPathFromIDListW(pidl,path) || !same(path,name) ||
        (BYTE *)ILFindChild((PIDLIST_ABSOLUTE)computer,pidl)!=(BYTE *)pidl+20)
        ExitProcess(exit+5);
    for (UINT i=0;i<20;++i) if (((BYTE *)pidl)[i]!=computer[i]) ExitProcess(exit+6);
    ILFree((PIDLIST_RELATIVE)pidl);
    expected_releases+=2;
    if (releases && releases()!=expected_releases) ExitProcess(exit+8);
}

void start(void)
{
    LPCWSTR cmd=GetCommandLineW(),end=cmd;
    while (*end) ++end;
    WCHAR mode=end>cmd ? end[-1] : L'0';
    if (mode==L'2') {
        HMODULE combase=LoadLibraryW(L"combase.dll");
        releases=(releases_fn)GetProcAddress(combase,"fixtureReleases");
        task_free=(task_free_fn)GetProcAddress(combase,"CoTaskMemFree");
        if (!combase || !releases || !task_free || releases()) ExitProcess(1);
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

    if (SHGetKnownFolderItem(&FOLDERID_Windows,0,NULL,&item_id,NULL)!=E_INVALIDARG)
        ExitProcess(70);
    bad_item(NULL,0,NULL,&item_id,E_INVALIDARG,71);
    bad_item(&FOLDERID_Windows,0,NULL,NULL,E_INVALIDARG,72);
    bad_item(&FOLDERID_Windows,0,NULL,&unsupported,E_NOINTERFACE,73);
    bad_item(&FOLDERID_Desktop,0,NULL,&item_id,E_NOTIMPL,74);
    if (releases && releases()!=++expected_releases) ExitProcess(75);
    bad_item(&FOLDERID_DocumentsLibrary,0,NULL,&item_id,E_NOTIMPL,76);
    bad_item(&FOLDERID_UsersFiles,0,NULL,&item_id,E_NOTIMPL,77);
    bad_item(&FOLDERID_PrintersFolder,0,NULL,&item_id,E_NOTIMPL,78);
    bad_item(&FOLDERID_Windows,KF_FLAG_CREATE,NULL,&item_id,E_NOTIMPL,79);
    bad_item(&FOLDERID_Windows,0,(HANDLE)(UINT_PTR)-1,&item_id,E_NOTIMPL,80);
    known_item(&FOLDERID_Windows,skip,L"C:\\windows",90);
    physical(&FOLDERID_Windows,no_alias|skip,L"C:\\windows",16);
    if (mode==L'0') {
        invalid(&FOLDERID_Windows,0,NULL,E_NOTIMPL,20);
        bad_item(&FOLDERID_Windows,0,NULL,&item_id,E_NOTIMPL,81);
        ExitProcess(42);
    }
    physical(&FOLDERID_Windows,0,L"C:\\windows",21);
    physical(&FOLDERID_Public,no_alias|skip,L"E:\\共有\\Public",25);
    physical(&FOLDERID_Public,no_alias,L"E:\\共有\\Public",29);
    known_item(&FOLDERID_Windows,0,L"C:\\windows",110);
    bad_item(&FOLDERID_Public,0,NULL,&item_id,E_NOTIMPL,82);
    bad_item(&FOLDERID_Public,no_alias,NULL,&item_id,E_ACCESSDENIED,83);
    known_item(&FOLDERID_Public,no_alias|skip,L"E:\\共有\\Public",130);
    ExitProcess(42);
}
