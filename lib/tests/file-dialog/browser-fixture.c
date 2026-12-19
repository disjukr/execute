#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

static const GUID b_factory={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID b_clsopen={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID b_clssave={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const GUID b_open={0xd57c7288,0xd4ad,0x4768,{0xbe,0x02,0x9d,0x96,0x95,0x32,0xd9,0x60}};
static const GUID b_save={0x84bccd23,0x5fde,0x4cdb,{0xae,0xa4,0xaf,0x64,0xb8,0x3d,0x78,0xab}};
static const GUID b_item={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const COMDLG_FILTERSPEC filter[]={{L"Text documents",L"*.txt;*.md"},{L"Plain text",L"*.txt"}};
static const COMDLG_FILTERSPEC save_filter[]={{L"Plain text",L"*.txt"},{L"Markdown",L"*.md"}};

static void *create(REFCLSID cls,REFIID iid,UINT code)
{
    IClassFactory *f=NULL;
    void *out=NULL;
    if (DllGetClassObject(cls,&b_factory,(void **)&f)!=S_OK ||
        IClassFactory_CreateInstance(f,NULL,iid,&out)!=S_OK || !out) ExitProcess(code);
    IClassFactory_Release(f);
    return out;
}
static BOOL same(LPCWSTR a,LPCWSTR b)
{
    if (!a) return FALSE;
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void verify_item(IShellItem *item,LPCWSTR path,UINT code)
{
    LPWSTR value=NULL;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&value)!=S_OK || !same(value,path) ||
        !HeapFree(GetProcessHeap(),0,value)) ExitProcess(code);
    IShellItem_Release(item);
}

static ULONG refs=1, confirmed, type_changes;
static HRESULT WINAPI event_query(IFileDialogEvents *s,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOINTERFACE; /* The fixture publishes only its direct event interface. */
}
static ULONG WINAPI event_add(IFileDialogEvents *s) { return ++refs; }
static ULONG WINAPI event_release(IFileDialogEvents *s) { return --refs; }
static HRESULT WINAPI event_ok(IFileDialogEvents *s,IFileDialog *d)
{
    IShellItem *selected=NULL;
    if (IFileDialog_GetResult(d,&selected)!=S_OK || !selected) ExitProcess(13);
    verify_item(selected,L"C:\\Workspace\\Projects\\日本어.txt",14);
    return ++confirmed==1 ? S_FALSE : S_OK;
}
static HRESULT WINAPI event_changing(IFileDialogEvents *s,IFileDialog *d,IShellItem *i) { return E_NOTIMPL; }
static HRESULT WINAPI event_change(IFileDialogEvents *s,IFileDialog *d) { return E_NOTIMPL; }
static HRESULT WINAPI type_change(IFileDialogEvents *s,IFileDialog *d)
{
    UINT index=0;
    if (IFileDialog_GetFileTypeIndex(d,&index)!=S_OK || index!=2 || confirmed) ExitProcess(17);
    ++type_changes;
    return S_OK;
}
static HRESULT WINAPI event_share(IFileDialogEvents *s,IFileDialog *d,IShellItem *i,FDE_SHAREVIOLATION_RESPONSE *r)
{ return E_NOTIMPL; }
static HRESULT WINAPI event_overwrite(IFileDialogEvents *s,IFileDialog *d,IShellItem *i,FDE_OVERWRITE_RESPONSE *r)
{ return E_NOTIMPL; }
static IFileDialogEventsVtbl event_vtable={event_query,event_add,event_release,event_ok,event_changing,
    event_change,event_change,event_share,type_change,event_overwrite};
static IFileDialogEvents event_client={&event_vtable};

void start(void)
{
    IFileOpenDialog *open=create(&b_clsopen,&b_open,1);
    IShellItem *folder=NULL,*result=NULL;
    if (SHCreateItemFromParsingName(L"C:\\Workspace",NULL,&b_item,(void **)&folder)!=S_OK)
        ExitProcess(2);
    if (IFileOpenDialog_SetDefaultFolder(open,folder)!=S_OK ||
        IFileOpenDialog_SetTitle(open,L"Open guest text")!=S_OK ||
        IFileOpenDialog_SetFileTypes(open,ARRAYSIZE(filter),filter)!=S_OK ||
        IFileOpenDialog_SetOptions(open,FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_STRICTFILETYPES)!=S_OK)
        ExitProcess(3);
    DWORD cookie=0;
    if (IFileOpenDialog_Advise(open,&event_client,&cookie)!=S_OK || !cookie || refs!=2) ExitProcess(15);
    if (IFileOpenDialog_Show(open,NULL)!=S_OK || confirmed!=2 || type_changes!=1 ||
        IFileOpenDialog_GetResult(open,&result)!=S_OK || !result) ExitProcess(4);
    verify_item(result,L"C:\\Workspace\\Projects\\日本어.txt",5);
    if (IFileOpenDialog_Show(open,NULL)!=HRESULT_FROM_WIN32(ERROR_CANCELLED) ||
        IFileOpenDialog_GetResult(open,&result)!=E_UNEXPECTED || result) ExitProcess(6);
    if (IFileOpenDialog_Unadvise(open,cookie)!=S_OK || refs!=1 || confirmed!=2) ExitProcess(16);
    IFileOpenDialog_Release(open);

    IFileSaveDialog *save=create(&b_clssave,&b_save,7);
    if (IFileSaveDialog_SetDefaultFolder(save,folder)!=S_OK ||
        IFileSaveDialog_SetTitle(save,L"Save guest text")!=S_OK ||
        IFileSaveDialog_SetFileName(save,L"Existing.txt")!=S_OK ||
        IFileSaveDialog_SetDefaultExtension(save,L"txt")!=S_OK ||
        IFileSaveDialog_SetFileTypes(save,ARRAYSIZE(save_filter),save_filter)!=S_OK ||
        IFileSaveDialog_SetOptions(save,FOS_FORCEFILESYSTEM|FOS_STRICTFILETYPES|FOS_PATHMUSTEXIST|
                                      FOS_OVERWRITEPROMPT|FOS_NOREADONLYRETURN)!=S_OK)
        ExitProcess(8);
    IShellItem_Release(folder);
    if (IFileSaveDialog_Show(save,NULL)!=S_OK ||
        IFileSaveDialog_GetResult(save,&result)!=S_OK || !result) ExitProcess(9);
    verify_item(result,L"C:\\Workspace\\Existing.txt",10);
    UINT index=0;
    if (IFileSaveDialog_Show(save,NULL)!=S_OK || IFileSaveDialog_GetFileTypeIndex(save,&index)!=S_OK ||
        index!=2 || IFileSaveDialog_GetResult(save,&result)!=S_OK || !result) ExitProcess(11);
    verify_item(result,L"C:\\Workspace\\新しい.md",12);
    IFileSaveDialog_Release(save);
    ExitProcess(42);
}
