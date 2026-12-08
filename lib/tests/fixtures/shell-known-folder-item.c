#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <shlobj.h>
#include <knownfolders.h>

static BOOL same(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static void invalid(REFKNOWNFOLDERID folder,DWORD flags,PCWSTR name,REFIID iid,HRESULT error,UINT exit)
{
    void *out=(void *)1;
    if (SHCreateItemInKnownFolder(folder,flags,name,iid,&out)!=error || out) ExitProcess(exit);
}
static void item(REFKNOWNFOLDERID folder,DWORD flags,PCWSTR name,PCWSTR expected,BOOL directory,UINT exit)
{
    IShellItem *item=NULL;
    if (SHCreateItemInKnownFolder(folder,flags,name,&IID_IShellItem,(void **)&item)!=S_OK || !item) ExitProcess(exit);
    PWSTR path=NULL;
    SFGAOF attributes=0;
    const SFGAOF requested=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&path)!=S_OK || !same(path,expected) ||
        IShellItem_GetAttributes(item,requested,&attributes)!=(directory?S_OK:S_FALSE) ||
        attributes!=(directory?requested:SFGAO_FILESYSTEM)) ExitProcess(exit+1);
    if (!HeapFree(GetProcessHeap(),0,path)) ExitProcess(exit+2);

    IPersistIDList *persist=NULL;
    if (IShellItem_QueryInterface(item,&IID_IPersistIDList,(void **)&persist)!=S_OK || !persist ||
        IShellItem_Release(item)!=1) ExitProcess(exit+3);
    PIDLIST_ABSOLUTE id=NULL;
    WCHAR decoded[MAX_PATH];
    if (IPersistIDList_GetIDList(persist,&id)!=S_OK || IPersistIDList_Release(persist)!=0 ||
        !SHGetPathFromIDListW(id,decoded) || !same(decoded,expected)) ExitProcess(exit+4);
    ILFree((PIDLIST_RELATIVE)id);
}

void start(void)
{
    if (!GetProcAddress(GetModuleHandleW(L"shell32.dll"),"SHCreateItemInKnownFolder") ||
        SHCreateItemInKnownFolder(&FOLDERID_Windows,0,NULL,&IID_IShellItem,NULL)!=E_INVALIDARG)
        ExitProcess(1);
    const DWORD skip=KF_FLAG_DONT_VERIFY;
    invalid(NULL,skip,NULL,&IID_IShellItem,E_INVALIDARG,2);
    invalid(&FOLDERID_Windows,skip,NULL,NULL,E_INVALIDARG,3);
    invalid(&FOLDERID_Windows,skip,L"",&IID_IShellItem,E_INVALIDARG,4);
    invalid(&FOLDERID_Windows,0x80000000,NULL,&IID_IShellItem,E_INVALIDARG,5);
    invalid(&FOLDERID_Windows,skip|KF_FLAG_CREATE,NULL,&IID_IShellItem,E_NOTIMPL,6);
    invalid(&FOLDERID_AppsFolder,skip,NULL,&IID_IShellItem,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),7);
    invalid(&FOLDERID_Windows,skip,NULL,&IID_IShellItem2,E_NOINTERFACE,8);
    invalid(&FOLDERID_Windows,skip,L"..\\Escape.txt",&IID_IShellItem,E_INVALIDARG,9);
    invalid(&FOLDERID_Windows,skip,L"D:\\Escape.txt",&IID_IShellItem,E_INVALIDARG,10);
    invalid(&FOLDERID_Windows,skip,L"\\\\server\\share\\x",&IID_IShellItem,E_INVALIDARG,11);
    invalid(&FOLDERID_Windows,skip,L"Foo\\..\\Escape.txt",&IID_IShellItem,E_INVALIDARG,12);
    invalid(&FOLDERID_Windows,skip,L"NUL.txt",&IID_IShellItem,E_INVALIDARG,13);
    item(&FOLDERID_Windows,skip,NULL,L"C:\\windows",TRUE,14);

    LPCWSTR cmd=GetCommandLineW(),end=cmd;
    while (*end) ++end;
    if (!(end>cmd && end[-1]==L'1')) {
        invalid(&FOLDERID_Windows,0,NULL,&IID_IShellItem,E_NOTIMPL,19);
        invalid(&FOLDERID_Windows,skip,L"Test.exe",&IID_IShellItem,E_NOTIMPL,20);
        ExitProcess(42);
    }
    item(&FOLDERID_Documents,0,NULL,L"E:\\Docs",TRUE,22);
    item(&FOLDERID_Documents,0,L"日本語.txt",L"E:\\Docs\\日本語.txt",FALSE,27);
    item(&FOLDERID_Documents,skip,L"Nested\\資料",L"E:\\Docs\\Nested\\資料",TRUE,32);
    invalid(&FOLDERID_Documents,skip,L"Gone.txt",&IID_IShellItem,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),37);
    invalid(&FOLDERID_Documents,skip,L"Denied.txt",&IID_IShellItem,E_ACCESSDENIED,38);
    ExitProcess(42);
}
