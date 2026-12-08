#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID model_iid={0x12341234,0x5678,0x5678,{1,2,3,4,5,6,7,8}};
static const WCHAR physical_path[]=L"C:\\Root\\Projects\\日本語.txt";
static const WCHAR deep_path[]=L"C:\\Root\\Projects\\Next\\Grand.txt";
static const BYTE packed[]={4,0,0xab,0xcd, 3,0,0xee, 0,0};
static const BYTE one[]={4,0,0xab,0xcd, 0,0};
static const BYTE empty[]={0,0};
static const BYTE malformed[]={1,0,0,0};
typedef ULONG (WINAPI *live_fn)(void);
typedef void (WINAPI *free_fn)(void *);
static live_fn live;
static free_fn task_free;
static IShellFolder root, target;
static ULONG root_refs=1,target_refs=1,queries,binds;
static HRESULT result_status=S_OK;

#ifdef EXECUTE_TEST_BIND_PARENT_EX
static IBindCtx bind_ctx;
static ULONG context_reads, context_refs=1;
static IBindCtx *expected_context;
static ULONG WINAPI ctx_add(IBindCtx *ctx) { return ++context_refs; }
static ULONG WINAPI ctx_drop(IBindCtx *ctx) { return --context_refs; }
static HRESULT WINAPI ctx_options(IBindCtx *ctx,BIND_OPTS *opts)
{
    if (ctx!=&bind_ctx || !opts || opts->cbStruct!=sizeof(*opts)) return E_INVALIDARG;
    ++context_reads;
    opts->grfFlags=BIND_JUSTTESTEXISTENCE;
    return S_OK;
}
static IBindCtxVtbl ctx_vtable={.AddRef=ctx_add,.Release=ctx_drop,.GetBindOptions=ctx_options};
static IBindCtx bind_ctx={&ctx_vtable};
#define parent_bind(root,pidl,id,out,last) SHBindToFolderIDListParentEx(root,pidl,NULL,id,out,last)
#else
#define parent_bind SHBindToFolderIDListParent
#endif


static BOOL same(LPCWSTR a,LPCWSTR b)
{
    for (;;++a,++b) { if (*a!=*b) return FALSE; if (!*a) return TRUE; }
}
static ULONG WINAPI add(IShellFolder *folder)
{
    return folder==&root ? ++root_refs : ++target_refs;
}
static ULONG WINAPI release(IShellFolder *folder)
{
    return folder==&root ? --root_refs : --target_refs;
}
static HRESULT WINAPI query(IShellFolder *iface,REFIID id,void **out)
{
    if (iface!=&root || !out) ExitProcess(50);
    ++queries;
    if (id!=&model_iid && id!=&unknown_id) return E_NOINTERFACE;
    add(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI folder_bind(IShellFolder *iface,PCUIDLIST_RELATIVE parent,IBindCtx *context,REFIID id,void **out)
{
    if (iface!=&root || !parent || parent==(PCUIDLIST_RELATIVE)packed ||
        id!=&model_iid || !out || ILGetSize(parent)!=sizeof(one)) ExitProcess(51);
#ifdef EXECUTE_TEST_BIND_PARENT_EX
    if (context!=expected_context) ExitProcess(54);
    if (context) {
        BIND_OPTS opts={sizeof(opts),0,0,0};
        if (IBindCtx_GetBindOptions(context,&opts)!=S_OK ||
            opts.grfFlags!=BIND_JUSTTESTEXISTENCE) ExitProcess(55);
    }
#else
    if (context) ExitProcess(54);
#endif
    for (unsigned i=0;i<sizeof(one);++i) if (((const BYTE *)parent)[i]!=one[i]) ExitProcess(52);
    if (live && live()!=1) ExitProcess(53);
    ++binds;
    if (result_status!=S_OK) return result_status;
    add(&target);
    *out=&target;
    return S_OK;
}
static IShellFolderVtbl root_vtable={.QueryInterface=query,.AddRef=add,.Release=release,.BindToObject=folder_bind};
static IShellFolder root={&root_vtable}, target={&root_vtable};

static void physical(void)
{
    PIDLIST_ABSOLUTE selected=SHSimpleIDListFromPath(physical_path);
    IShellFolder *parent=NULL, *further=NULL;
    PCUITEMID_CHILD last=NULL;
    if (!selected || parent_bind(NULL,(PCUIDLIST_RELATIVE)selected,&folder_id,
        (void **)&parent,&last)!=S_OK || !parent ||
        last!=(PCUITEMID_CHILD)ILFindLastID((PCUIDLIST_RELATIVE)selected)) ExitProcess(20);
    WCHAR relative_name[]=L"Next\\Grand.txt";
    PIDLIST_RELATIVE relative=NULL;
    if (IShellFolder_ParseDisplayName(parent,NULL,NULL,relative_name,NULL,&relative,NULL)!=S_OK || !relative)
        ExitProcess(21);
#ifdef EXECUTE_TEST_BIND_PARENT_EX
    last=(void *)1; further=(void *)1;
    if (SHBindToFolderIDListParentEx(parent,relative,&bind_ctx,&folder_id,(void **)&further,&last)!=E_NOTIMPL ||
        further || last || context_reads!=2 || context_refs!=1) ExitProcess(27);
#endif
    if (parent_bind(parent,relative,&folder_id,(void **)&further,&last)!=S_OK ||
        !further || last!=(PCUITEMID_CHILD)ILFindLastID(relative)) ExitProcess(22);
    STRRET value;
    if (IShellFolder_GetDisplayNameOf(further,last,SHGDN_FORPARSING,&value)!=S_OK ||
        value.uType!=STRRET_WSTR || !value.pOleStr || !same(value.pOleStr,deep_path)) ExitProcess(23);
    if (task_free) task_free(value.pOleStr);
    else if (!HeapFree(GetProcessHeap(),0,value.pOleStr)) ExitProcess(24);
    if (IShellFolder_Release(further) || IShellFolder_Release(parent)) ExitProcess(25);
    ILFree(relative);
    ILFree((PIDLIST_RELATIVE)selected);
    if (live && live()) ExitProcess(26);
}

void start(void)
{
    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]==L'1') {
        HMODULE com=LoadLibraryW(L"combase.dll");
        live=(live_fn)GetProcAddress(com,"TestComLive");
        task_free=(free_fn)GetProcAddress(com,"CoTaskMemFree");
        if (!live || !task_free || live()) ExitProcess(1);
    }
    IShellFolder *out=(void *)1;
    PCUITEMID_CHILD last=(void *)1;
    if (parent_bind(&root,NULL,&model_iid,(void **)&out,&last)!=E_INVALIDARG || out || last)
        ExitProcess(2);
    last=(void *)1;
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)one,&model_iid,NULL,&last)!=E_INVALIDARG || last ||
        parent_bind(&root,(PCUIDLIST_RELATIVE)malformed,&model_iid,(void **)&out,&last)!=E_INVALIDARG ||
        out || last || queries || binds) ExitProcess(3);
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)empty,&model_iid,(void **)&out,&last)!=S_OK ||
        out!=&root || last!=(const void *)empty || IShellFolder_Release(out)!=1) ExitProcess(4);
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)one,&model_iid,(void **)&out,&last)!=S_OK ||
        out!=&root || last!=(const void *)one || IShellFolder_Release(out)!=1) ExitProcess(5);
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)one,&folder_id,(void **)&out,&last)!=E_NOINTERFACE ||
        out || last) ExitProcess(6);
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)packed,&model_iid,(void **)&out,&last)!=S_OK ||
        out!=&target || last!=(const void *)(packed+4) || (live && live()) ||
        IShellFolder_Release(out)!=1) ExitProcess(7);
    result_status=E_ACCESSDENIED;
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)packed,&model_iid,(void **)&out,&last)!=E_ACCESSDENIED ||
        out || last || (live && live()) || queries!=3 || binds!=2 || root_refs!=1 || target_refs!=1)
        ExitProcess(8);
    result_status=S_FALSE;
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)packed,&model_iid,(void **)&out,&last)!=E_UNEXPECTED ||
        out || last || (live && live())) ExitProcess(9);
    if (parent_bind(&root,(PCUIDLIST_RELATIVE)one,&model_iid,(void **)&out,NULL)!=S_OK ||
        out!=&root || IShellFolder_Release(out)!=1) ExitProcess(10);
    if (parent_bind(NULL,(PCUIDLIST_RELATIVE)empty,&folder_id,(void **)&out,&last)
        !=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) || out || last) ExitProcess(11);
#ifdef EXECUTE_TEST_BIND_PARENT_EX
    expected_context=&bind_ctx;
    ++context_refs; /* caller makes the context live for the binding */
    result_status=S_OK;
    if (SHBindToFolderIDListParentEx(&root,(PCUIDLIST_RELATIVE)packed,&bind_ctx,&model_iid,(void **)&out,&last)!=S_OK ||
        out!=&target || last!=(const void *)(packed+4) || (live && live()) ||
        context_reads!=1 || context_refs!=2 || IShellFolder_Release(out)!=1) ExitProcess(12);
    result_status=E_ACCESSDENIED;
    out=(void *)1; last=(void *)1;
    if (SHBindToFolderIDListParentEx(&root,(PCUIDLIST_RELATIVE)packed,&bind_ctx,&model_iid,(void **)&out,&last)!=E_ACCESSDENIED ||
        out || last || (live && live()) || context_reads!=2 || context_refs!=2) ExitProcess(13);
    out=(void *)1; last=(void *)1;
    if (SHBindToFolderIDListParentEx(NULL,(PCUIDLIST_RELATIVE)one,&bind_ctx,&model_iid,(void **)&out,&last)!=E_NOTIMPL ||
        out || last || context_reads!=2 || IBindCtx_Release(&bind_ctx)!=1) ExitProcess(14);
#endif
    if (mode[-1]!=L'0') physical();
    ExitProcess(42);
}
