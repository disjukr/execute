#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID item_id={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const IID persist_id={0x1079acfc,0x29bd,0x11d3,{0x8e,0x0d,0x00,0xc0,0x4f,0x68,0x37,0xd5}};
static const IID item2_id={0x7e9fb0d3,0x919f,0x4307,{0xab,0x2e,0x9b,0x18,0x60,0x31,0x0c,0x93}};
static const WCHAR root[]=L"C:\\Workspace\\Projects";
static const WCHAR target[]=L"C:\\Workspace\\Projects\\資料.txt";
static const BYTE empty[]={0,0};
static const BYTE malformed[]={1,0,0,0};
typedef ULONG (WINAPI *live_fn)(void);
typedef void (WINAPI *free_fn)(void *);
static live_fn live;
static free_fn free_task;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    for (;;++a,++b) { if (*a!=*b) return FALSE; if (!*a) return TRUE; }
}
static BOOL identical(PCIDLIST_ABSOLUTE item,PCIDLIST_ABSOLUTE expected)
{
    UINT count=ILGetSize((PCUIDLIST_RELATIVE)expected);
    if (!item || ILGetSize((PCUIDLIST_RELATIVE)item)!=count) return FALSE;
    for (UINT i=0;i<count;++i) if (((const BYTE *)item)[i]!=((const BYTE *)expected)[i]) return FALSE;
    return TRUE;
}
static PIDLIST_ABSOLUTE absolute(LPCWSTR path,UINT error)
{
    PIDLIST_ABSOLUTE pidl=NULL;
    if (SHILCreateFromPath(path,&pidl,NULL)!=S_OK || !pidl) ExitProcess(error);
    return pidl;
}
static PIDLIST_RELATIVE relative(IShellFolder *folder,LPWSTR name,UINT error)
{
    PIDLIST_RELATIVE pidl=NULL;
    if (IShellFolder_ParseDisplayName(folder,NULL,NULL,name,NULL,&pidl,NULL)!=S_OK || !pidl)
        ExitProcess(error);
    return pidl;
}
static BOOL fails(PCIDLIST_ABSOLUTE parent,IShellFolder *folder,PCUIDLIST_RELATIVE child,
                  REFIID id,HRESULT expected)
{
    void *out=(void *)1;
    return SHCreateItemWithParent(parent,folder,(PCUITEMID_CHILD)child,id,&out)==expected && !out;
}
static void item_name(IShellItem *item,LPCWSTR name,UINT error)
{
    PWSTR text=NULL;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&text)!=S_OK || !text || !same(text,name))
        ExitProcess(error);
    free_task(text);
}
void start(void)
{
    LPCWSTR args=GetCommandLineW();
    while (*args) ++args;
    if (SHCreateItemWithParent(NULL,NULL,NULL,&item_id,NULL)!=E_POINTER ||
        !fails(NULL,NULL,NULL,&item_id,E_INVALIDARG)) ExitProcess(1);
    if (args[-1]==L'0') ExitProcess(42);
    HMODULE lib=LoadLibraryW(L"combase.dll");
    live=(live_fn)GetProcAddress(lib,"TestComLive");
    free_task=(free_fn)GetProcAddress(lib,"CoTaskMemFree");
    if (!live || !free_task || live()) ExitProcess(2);

    PIDLIST_ABSOLUTE parent=absolute(root,3);
    IShellFolder *desktop=NULL,*folder=NULL;
    if (SHGetDesktopFolder(&desktop)!=S_OK || !desktop ||
        IShellFolder_BindToObject(desktop,(PCUIDLIST_RELATIVE)parent,NULL,&folder_id,(void **)&folder)!=S_OK ||
        !folder || folder==desktop) ExitProcess(4);
    WCHAR doc[]=L"資料.txt", gone_name[]=L"Gone.txt", denied_name[]=L"Denied.txt", deep[]=L"Nested\\Leaf.txt";
    PIDLIST_RELATIVE child=relative(folder,doc,5),gone=relative(folder,gone_name,6);
    PIDLIST_RELATIVE denied=relative(folder,denied_name,7),multi=relative(folder,deep,8);
    PIDLIST_ABSOLUTE wrong=absolute(L"C:\\Workspace\\Other",9),file_parent=absolute(target,10);
    PIDLIST_ABSOLUTE expected=ILCombine(parent,child);
    if (!expected || expected->mkid.cb!=20 || live()!=8) ExitProcess(11);

    const HRESULT unsupported=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if (!fails(parent,NULL,(PCUIDLIST_RELATIVE)parent,&item_id,unsupported) ||
        !fails(parent,NULL,(PCUIDLIST_RELATIVE)empty,&item_id,unsupported) ||
        !fails(parent,NULL,(PCUIDLIST_RELATIVE)malformed,&item_id,unsupported) ||
        !fails(parent,NULL,multi,&item_id,unsupported) ||
        !fails((PCIDLIST_ABSOLUTE)empty,NULL,child,&item_id,unsupported) ||
        !fails(NULL,desktop,child,&item_id,E_NOTIMPL) ||
        !fails(wrong,folder,child,&item_id,E_INVALIDARG) ||
        !fails(parent,NULL,child,&item2_id,E_NOINTERFACE) ||
        !fails(file_parent,NULL,child,&item_id,HRESULT_FROM_WIN32(ERROR_DIRECTORY)) ||
        !fails(parent,NULL,gone,&item_id,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) ||
        !fails(parent,NULL,denied,&item_id,E_ACCESSDENIED) || live()!=8)
        ExitProcess(12);

    IShellItem *item=NULL,*from_both=NULL;
    IPersistIDList *persist=NULL,*from_folder=NULL;
    IUnknown *identity=NULL;
    if (SHCreateItemWithParent(parent,NULL,(PCUITEMID_CHILD)child,&item_id,(void **)&item)!=S_OK || !item ||
        IShellItem_QueryInterface(item,&persist_id,(void **)&persist)!=S_OK || !persist ||
        IPersistIDList_QueryInterface(persist,&unknown_id,(void **)&identity)!=S_OK || (void *)identity!=(void *)item ||
        IUnknown_Release(identity)!=2 ||
        SHCreateItemWithParent(NULL,folder,(PCUITEMID_CHILD)child,&persist_id,(void **)&from_folder)!=S_OK ||
        !from_folder || SHCreateItemWithParent(parent,folder,(PCUITEMID_CHILD)child,&item_id,(void **)&from_both)!=S_OK ||
        !from_both || from_both==item) ExitProcess(13);

    if (IShellFolder_Release(folder)!=0 || IShellFolder_Release(desktop)!=1) ExitProcess(14);
    ILFree((PIDLIST_RELATIVE)parent); ILFree((PIDLIST_RELATIVE)wrong); ILFree((PIDLIST_RELATIVE)file_parent);
    ILFree(child); ILFree(gone); ILFree(denied); ILFree(multi);
    if (live()!=1) ExitProcess(15);

    PIDLIST_ABSOLUTE id1=NULL,id2=NULL,id3=NULL;
    IPersistIDList *persist_both=NULL;
    if (IPersistIDList_GetIDList(persist,&id1)!=S_OK || !identical(id1,expected) ||
        IPersistIDList_GetIDList(from_folder,&id2)!=S_OK || !id2 || !ILIsEqual(id2,expected) ||
        IShellItem_QueryInterface(from_both,&persist_id,(void **)&persist_both)!=S_OK ||
        IPersistIDList_GetIDList(persist_both,&id3)!=S_OK || !identical(id3,expected) ||
        !id1 || !id2 || !id3 || id1==id2 || id2==id3 || id3==id1 || live()!=4)
        ExitProcess(16);
    ILFree((PIDLIST_RELATIVE)expected); ILFree((PIDLIST_RELATIVE)id1);
    ILFree((PIDLIST_RELATIVE)id2); ILFree((PIDLIST_RELATIVE)id3);
    item_name(item,target,17);
    item_name(from_both,target,18);
    IShellItem *last_parent=NULL;
    if (IShellItem_GetParent(item,&last_parent)!=S_OK || !last_parent) ExitProcess(19);
    item_name(last_parent,root,20);
    if (live() || IShellItem_Release(last_parent)!=0 ||
        IPersistIDList_Release(persist)!=1 || IShellItem_Release(item)!=0 ||
        IPersistIDList_Release(from_folder)!=0 || IPersistIDList_Release(persist_both)!=1 ||
        IShellItem_Release(from_both)!=0) ExitProcess(21);
    ExitProcess(42);
}
