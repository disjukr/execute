#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const GUID iid_unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID iid_shell_item = {0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const GUID iid_persist = {0x1079acfc,0x29bd,0x11d3,{0x8e,0x0d,0x00,0xc0,0x4f,0x68,0x37,0xd5}};
static const GUID iid_shell_item2 = {0x7e9fb0d3,0x919f,0x4307,{0xab,0x2e,0x9b,0x18,0x60,0x31,0x0c,0x93}};
static const WCHAR target[] = L"C:\\Tools\\日本.ExE";
__declspec(dllimport) HRESULT WINAPI SHGetIDListFromObject(IUnknown *,PIDLIST_ABSOLUTE *);
typedef void (WINAPI *free_fn)(void *);
typedef unsigned (WINAPI *releases_fn)(void);
static free_fn task_free;
static releases_fn releases;
static unsigned released;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    do {if (*a!=*b++) return FALSE;} while (*a++);
    return TRUE;
}
static void drop_task(void *value)
{
    if (task_free) {
        task_free(value);
        if (releases()!=++released) ExitProcess(40);
    } else if (!HeapFree(GetProcessHeap(),0,value)) ExitProcess(41);
}
static void check_name(IShellItem *item,SIGDN type,LPCWSTR expected,UINT error)
{
    LPWSTR name=NULL;
    if (IShellItem_GetDisplayName(item,type,&name)!=S_OK || !name || !same(name,expected))
        ExitProcess(error);
    drop_task(name);
}

void start(void)
{
    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]==L'2') {
        HMODULE com=LoadLibraryW(L"combase.dll");
        task_free=(free_fn)GetProcAddress(com,"CoTaskMemFree");
        releases=(releases_fn)GetProcAddress(com,"fixtureReleases");
        if (!task_free || !releases) ExitProcess(1);
    }

    void *none=(void *)(UINT_PTR)1;
    PIDLIST_ABSOLUTE pidl=(PIDLIST_ABSOLUTE)(UINT_PTR)1;
    SFGAOF attributes=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    if (SHParseDisplayName(NULL,NULL,&pidl,attributes,&attributes)!=E_INVALIDARG || pidl || attributes ||
        SHParseDisplayName(L"https://example.invalid/one.txt",NULL,&pidl,0,NULL)!=HRESULT_FROM_WIN32(ERROR_INVALID_NAME) || pidl ||
        SHCreateItemFromParsingName(L"C:\\Tools\\..\\secret",NULL,&iid_shell_item,&none)!=HRESULT_FROM_WIN32(ERROR_INVALID_NAME) || none ||
        SHCreateItemFromParsingName(target,(IBindCtx *)(UINT_PTR)1,&iid_shell_item,&none)!=E_NOTIMPL || none)
        ExitProcess(2);

    IShellItem *item=NULL;
    HRESULT status=SHCreateItemFromParsingName(target,NULL,&iid_shell_item,(void **)&item);
    if (mode[-1]==L'0') {
        if (status!=E_NOTIMPL || item) ExitProcess(3);
        ExitProcess(42);
    }
    if (status!=S_OK || !item) ExitProcess(4);
    check_name(item,SIGDN_FILESYSPATH,target,5);
    check_name(item,SIGDN_NORMALDISPLAY,L"日本.ExE",6);
    check_name(item,SIGDN_PARENTRELATIVEPARSING,L"日本.ExE",7);
    check_name(item,SIGDN_DESKTOPABSOLUTEPARSING,target,8);
    LPWSTR bad=(LPWSTR)(UINT_PTR)1;
    if (IShellItem_GetDisplayName(item,SIGDN_URL,&bad)!=E_NOTIMPL || bad ||
        IShellItem_GetAttributes(item,SFGAO_FILESYSTEM|SFGAO_FOLDER,&attributes)!=S_FALSE ||
        attributes!=SFGAO_FILESYSTEM) ExitProcess(9);

    IPersistIDList *persist=NULL;
    IUnknown *identity=NULL;
    if (IShellItem_QueryInterface(item,&iid_persist,(void **)&persist)!=S_OK || !persist ||
        IPersistIDList_QueryInterface(persist,&iid_unknown,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)item || IUnknown_Release(identity)!=2 ||
        IShellItem_QueryInterface(item,&iid_shell_item2,&none)!=E_NOINTERFACE || none) ExitProcess(10);
    CLSID clsid;
    if (IPersistIDList_GetClassID(persist,&clsid)!=S_OK || clsid.Data1!=0x9ac9fbe1) ExitProcess(11);
    if (SHGetIDListFromObject((IUnknown *)item,&pidl)!=S_OK || !pidl) ExitProcess(12);
    IShellItem *again=NULL;
    if (SHCreateItemFromIDList(pidl,&iid_shell_item,(void **)&again)!=S_OK || !again ||
        IPersistIDList_SetIDList(persist,pidl)!=E_NOTIMPL) ExitProcess(13);
    drop_task(pidl);
    if (IPersistIDList_Release(persist)!=1) ExitProcess(14);
    int order=9;
    unsigned previous=released;
    if (IShellItem_Compare(item,again,SICHINT_CANONICAL,&order)!=S_OK || order ||
        (releases && releases()!=previous+1)) ExitProcess(15);
    if (releases) ++released;
    if (IShellItem_Release(again)!=0) ExitProcess(16);

    DWORD requested=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    if (SHParseDisplayName(target,NULL,&pidl,requested,&attributes)!=S_OK || !pidl ||
        attributes!=SFGAO_FILESYSTEM) ExitProcess(17);
    SHFILEINFOW fileinfo;
    if (!SHGetFileInfoW((LPCWSTR)pidl,0,&fileinfo,sizeof(fileinfo),SHGFI_ICONLOCATION|SHGFI_PIDL) ||
        !same(fileinfo.szDisplayName,target)) ExitProcess(18);
    drop_task(pidl);

    IShellItem *parent=NULL, *drive=NULL;
    if (IShellItem_GetParent(item,&parent)!=S_OK || !parent ||
        IShellItem_GetAttributes(parent,requested,&attributes)!=S_OK || attributes!=requested) ExitProcess(19);
    check_name(parent,SIGDN_NORMALDISPLAY,L"Tools",20);
    if (IShellItem_GetParent(parent,&drive)!=S_OK || !drive) ExitProcess(21);
    check_name(drive,SIGDN_FILESYSPATH,L"C:\\",22);
    if (IShellItem_GetParent(drive,&again)!=MK_E_NOOBJECT || again ||
        IShellItem_Release(drive)!=0 || IShellItem_Release(parent)!=0 || IShellItem_Release(item)!=0)
        ExitProcess(23);

    if (SHCreateItemFromParsingName(L"C:\\Tools\\missing.exe",NULL,&iid_shell_item,&none)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || none)
        ExitProcess(24);
    ExitProcess(42);
}
