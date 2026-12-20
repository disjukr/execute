/* IShellFolder and IPersistFolder2 for This PC and its filesystem descendants. */
static const IID shell_ishellfolder={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID shell_ipersistfolder={0x000214ea,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID shell_ipersistfolder2={0x1ac3d9f0,0x175c,0x11d1,{0x95,0xbe,0x00,0x60,0x97,0x97,0xea,0x4f}};
static const CLSID shell_fs_folder_class={0xf3364ba0,0x65b9,0x11ce,{0xa9,0xba,0x00,0xaa,0x00,0x4a,0xe8,0x37}};

struct shell_fs_folder {
    IShellFolder iface;
    IPersistFolder2 persist;
    LONG refs;
    BOOL computer;
    WCHAR path[MAX_PATH];
#ifdef EXECUTE_SHELL_RECENT_STATES
    IUnknown *volatile recent_visual;
#endif
};

static struct shell_fs_folder *shell_folder_object(IShellFolder *iface)
{
    return CONTAINING_RECORD(iface,struct shell_fs_folder,iface);
}
static BOOL shell_folder_persist_iid(REFIID id)
{
    return shell_is_equal_id(id,&shell_ipersist) || shell_is_equal_id(id,&shell_ipersistfolder) ||
           shell_is_equal_id(id,&shell_ipersistfolder2);
}
static BOOL shell_folder_iid(REFIID id)
{
    return id && (shell_is_equal_id(id,&shell_iunknown) || shell_is_equal_id(id,&shell_ishellfolder) ||
                  shell_folder_persist_iid(id));
}
static ULONG WINAPI shell_folder_add(IShellFolder *iface)
{
    return InterlockedIncrement(&shell_folder_object(iface)->refs);
}
static ULONG WINAPI shell_folder_drop(IShellFolder *iface)
{
    struct shell_fs_folder *obj=shell_folder_object(iface);
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) {
#ifdef EXECUTE_SHELL_RECENT_STATES
        if (obj->recent_visual) IUnknown_Release(obj->recent_visual);
#endif
        HeapFree(GetProcessHeap(),0,obj);
    }
    return refs;
}
static HRESULT WINAPI shell_folder_query(IShellFolder *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (!shell_folder_iid(id)) return E_NOINTERFACE;
    *out=shell_folder_persist_iid(id) ? (void *)&shell_folder_object(iface)->persist : (void *)iface;
    shell_folder_add(iface);
    return S_OK;
}

static IShellFolder *shell_folder_from_persist(IPersistFolder2 *iface)
{
    return &CONTAINING_RECORD(iface,struct shell_fs_folder,persist)->iface;
}
static HRESULT WINAPI shell_folder_persist_query(IPersistFolder2 *iface,REFIID id,void **out)
{ return shell_folder_query(shell_folder_from_persist(iface),id,out); }
static ULONG WINAPI shell_folder_persist_add(IPersistFolder2 *iface)
{ return shell_folder_add(shell_folder_from_persist(iface)); }
static ULONG WINAPI shell_folder_persist_drop(IPersistFolder2 *iface)
{ return shell_folder_drop(shell_folder_from_persist(iface)); }
static HRESULT WINAPI shell_folder_persist_class(IPersistFolder2 *iface,CLSID *out)
{
    if (!out) return E_POINTER;
    *out=shell_folder_object(shell_folder_from_persist(iface))->computer ?
        shell_computer_class : shell_fs_folder_class;
    return S_OK;
}
static HRESULT WINAPI shell_folder_persist_init(IPersistFolder2 *iface,PCIDLIST_ABSOLUTE pidl)
{ return E_NOTIMPL; } /* A folder bound by the Shell has a fixed filesystem identity. */
static HRESULT WINAPI shell_folder_persist_current(IPersistFolder2 *iface,PIDLIST_ABSOLUTE *out)
{
    if (!out) return E_POINTER;
    struct shell_fs_folder *folder=shell_folder_object(shell_folder_from_persist(iface));
    *out=folder->computer ? shell_computer_pidl() : shell_item_path_pidl(folder->path,TRUE);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static IPersistFolder2Vtbl shell_folder_persist_vtbl={
    shell_folder_persist_query,shell_folder_persist_add,shell_folder_persist_drop,
    shell_folder_persist_class,shell_folder_persist_init,shell_folder_persist_current,
};

static BOOL shell_folder_join(IShellFolder *iface,LPCWSTR suffix,WCHAR path[MAX_PATH])
{
    return shell_item_join_path(shell_folder_object(iface)->path,suffix,path);
}
static HRESULT shell_folder_child_path(IShellFolder *iface,PCUIDLIST_RELATIVE child,WCHAR path[MAX_PATH])
{
    if (shell_folder_object(iface)->computer)
        return shell_pidl_identity((const BYTE *)child,path)==PIDL_DRIVE_PATH ?
            S_OK : HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    WCHAR relative[MAX_PATH];
    if (shell_pidl_identity((const BYTE *)child,relative)!=PIDL_RELATIVE_PATH ||
        !shell_folder_join(iface,relative+3,path)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    return S_OK;
}
static HRESULT shell_folder_make(LPCWSTR path,REFIID id,void **out);

static HRESULT shell_folder_parse_at(LPCWSTR root,IBindCtx *ctx,LPWSTR name,
                                     ULONG *eaten,PIDLIST_RELATIVE *out,ULONG *attributes)
{
    if (eaten) *eaten=0;
    SFGAOF requested=attributes ? *attributes : 0, got=0;
    if (attributes) *attributes=0;
    if (!out) return E_POINTER;
    *out=NULL;
    if (ctx) return E_NOTIMPL;
    WCHAR joined[MAX_PATH];
    if (!shell_item_join_path(root,name,joined)) return E_INVALIDARG;
    PIDLIST_ABSOLUTE absolute=NULL;
    HRESULT status=SHParseDisplayName(joined,NULL,&absolute,requested,&got);
    if (FAILED(status)) return status;

    UINT components=1; /* Always skip the drive item, then this folder's components. */
    for (UINT i=3;root[i];++i) if (i==3 || root[i-1]==L'\\') ++components;
    const BYTE *child=(const BYTE *)absolute;
    while (components-- && pidl_word(child)) child+=pidl_word(child);
    PIDLIST_RELATIVE relative=pidl_word(child) ? ILClone((PCUIDLIST_RELATIVE)child) : NULL;
    ILFree((PIDLIST_RELATIVE)absolute);
    if (!relative) return E_OUTOFMEMORY;
    *out=relative;
    if (eaten) *eaten=shell_path_length(name);
    if (attributes) *attributes=got;
    return S_OK;
}

static HRESULT WINAPI shell_folder_parse(IShellFolder *iface,HWND owner,IBindCtx *ctx,LPWSTR name,
                                         ULONG *eaten,PIDLIST_RELATIVE *out,ULONG *attributes)
{
    if (shell_folder_object(iface)->computer) {
        if (eaten) *eaten=0;
        HRESULT status=SHParseDisplayName(name,ctx,(PIDLIST_ABSOLUTE *)out,attributes ? *attributes : 0,attributes);
        if (eaten && SUCCEEDED(status)) *eaten=shell_path_length(name);
        return status;
    }
    return shell_folder_parse_at(shell_folder_object(iface)->path,ctx,name,eaten,out,attributes);
}

static HRESULT WINAPI shell_folder_bind(IShellFolder *iface,PCUIDLIST_RELATIVE child,IBindCtx *ctx,
                                         REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (ctx) return E_NOTIMPL;
    WCHAR path[MAX_PATH];
    HRESULT status=shell_folder_child_path(iface,child,path);
    return FAILED(status) ? status : shell_folder_make(path,id,out);
}
static HRESULT WINAPI shell_folder_compare(IShellFolder *iface,LPARAM flags,PCUIDLIST_RELATIVE a,
                                            PCUIDLIST_RELATIVE b)
{
    if ((ULONG_PTR)flags & ~(ULONG_PTR)SHCIDS_CANONICALONLY) return E_NOTIMPL;
    WCHAR first[MAX_PATH], second[MAX_PATH];
    HRESULT status=shell_folder_child_path(iface,a,first);
    if (FAILED(status)) return status;
    status=shell_folder_child_path(iface,b,second);
    if (FAILED(status)) return status;
    LONG order=RtlCompareUnicodeStrings(first,shell_path_length(first),second,shell_path_length(second),TRUE);
    return (USHORT)(order<0 ? -1 : order>0);
}
static HRESULT WINAPI shell_folder_attributes(IShellFolder *iface,UINT count,PCUITEMID_CHILD_ARRAY ids,
                                               SFGAOF *attributes)
{
    if (!attributes) return E_POINTER;
    SFGAOF common=(*attributes ? *attributes : ~(SFGAOF)0) & ~SFGAO_VALIDATE;
    *attributes=0;
    if (count && !ids) return E_INVALIDARG;
    if (!count) common&=shell_folder_object(iface)->computer ?
        SFGAO_FOLDER|SFGAO_FILESYSANCESTOR|SFGAO_HASSUBFOLDER : shell_item_attributes(TRUE);
    for (UINT i=0;i<count;++i) {
        WCHAR path[MAX_PATH];
        HRESULT status=shell_folder_child_path(iface,(PCUIDLIST_RELATIVE)ids[i],path);
        if (FAILED(status)) return status;
        BOOL dir;
        status=shell_item_stat(path,&dir);
        if (FAILED(status)) return status;
        common&=shell_item_attributes(dir);
    }
    *attributes=common;
    return S_OK;
}
static HRESULT WINAPI shell_folder_name(IShellFolder *iface,PCUITEMID_CHILD child,SHGDNF flags,STRRET *out)
{
    if (!out) return E_POINTER;
    out->uType=STRRET_WSTR;
    out->pOleStr=NULL;
    if (flags & ~(SHGDN_INFOLDER|SHGDN_FOREDITING|SHGDN_FORADDRESSBAR|SHGDN_FORPARSING))
        return E_NOTIMPL;
    WCHAR path[MAX_PATH];
    HRESULT status=shell_folder_child_path(iface,(PCUIDLIST_RELATIVE)child,path);
    if (FAILED(status)) return status;
    LPCWSTR name=path;
    if (flags&SHGDN_FORPARSING) {
        if (flags&SHGDN_INFOLDER) {
            name=path+shell_path_length(shell_folder_object(iface)->path);
            if (*name==L'\\') ++name;
        }
    } else if (path[3]) {
        for (LPCWSTR p=path;*p;++p) if (*p==L'\\') name=p+1;
    }
    UINT length=shell_path_length(name);
    WCHAR *text=shell_item_task_alloc((length+1)*sizeof(WCHAR));
    if (!text) return E_OUTOFMEMORY;
    for (UINT i=0;i<=length;++i) text[i]=name[i];
    out->pOleStr=text;
    return S_OK;
}

static HRESULT WINAPI shell_folder_enum(IShellFolder *i,HWND w,SHCONTF f,IEnumIDList **out)
{
    struct shell_fs_folder *folder=shell_folder_object(i);
    return folder->computer ? shell_enumerate(SHELL_COMPUTER,NULL,f,out) :
                              shell_enumerate(SHELL_DIRECTORY,folder->path,f,out);
}
static HRESULT WINAPI shell_folder_storage(IShellFolder *i,PCUIDLIST_RELATIVE p,IBindCtx *b,REFIID r,void **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_folder_view(IShellFolder *i,HWND w,REFIID r,void **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
#ifdef EXECUTE_SHELL_RECENT_ICON
HRESULT execute_recent_folder_default_icon(IExtractIconW **out);
static const IID shell_iextracticonw={0x000214fa,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static HRESULT shell_recent_visual_identity(IShellFolder *folder,PCUITEMID_CHILD child)
{
    if (!child) return E_INVALIDARG;
    const BYTE *first=(const BYTE *)child;
    UINT span=pidl_word(first);
    WCHAR relative[MAX_PATH];
    if (span<sizeof(WORD)+1 || span>65536-sizeof(WORD) || pidl_word(first+span) ||
        shell_pidl_identity(first,relative)!=PIDL_RELATIVE_PATH)
        return E_NOTIMPL;
    PIDLIST_ABSOLUTE recent=NULL,parent=NULL,absolute=NULL;
    HRESULT hr=SHGetSpecialFolderLocation(NULL,CSIDL_RECENT,&recent);
    if (FAILED(hr)) return hr;
    parent=shell_item_path_pidl(shell_folder_object(folder)->path,TRUE);
    if (parent) absolute=ILCombine(parent,(PCUIDLIST_RELATIVE)child);
    if (!absolute) hr=E_OUTOFMEMORY;
    else {
        WCHAR path[MAX_PATH],ini[MAX_PATH];
        BOOL directory=FALSE,ini_is_dir=FALSE;
        if (!shell_pidl_path(absolute,path,&directory) || !directory || !ILIsEqual(recent,absolute))
            hr=E_NOTIMPL;
        else if (!shell_item_join_path(path,L"desktop.ini",ini)) hr=E_INVALIDARG;
        else {
            hr=shell_item_stat(ini,&ini_is_dir);
            if (hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
                hr=S_OK;
            else if (SUCCEEDED(hr)) hr=E_NOTIMPL; /* Real override takes precedence. */
        }
    }
    ILFree((PIDLIST_RELATIVE)absolute);
    ILFree((PIDLIST_RELATIVE)parent);
    ILFree((PIDLIST_RELATIVE)recent);
    return hr;
}
static HRESULT shell_recent_icon(IShellFolder *folder,PCUITEMID_CHILD child,IExtractIconW **out)
{
    const HRESULT hr=shell_recent_visual_identity(folder,child);
    if (hr!=S_OK) return hr;
#ifdef EXECUTE_SHELL_RECENT_STATES
    IUnknown *icon=InterlockedCompareExchangePointer(
        (void *volatile *)&shell_folder_object(folder)->recent_visual,NULL,NULL);
    if (icon) return IUnknown_QueryInterface(icon,&shell_iextracticonw,(void **)out);
#endif
    return execute_recent_folder_default_icon(out);
}
#endif
static HRESULT WINAPI shell_folder_ui(IShellFolder *i,HWND w,UINT n,PCUITEMID_CHILD_ARRAY p,REFIID r,UINT *x,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
#ifdef EXECUTE_SHELL_RECENT_ICON
    if (!r) return E_INVALIDARG;
    if (!shell_is_equal_id(r,&shell_iextracticonw)) return E_NOINTERFACE;
    if (w || x || n!=1 || !p) return E_NOTIMPL;
    return shell_recent_icon(i,p[0],(IExtractIconW **)out);
#else
    return E_NOTIMPL;
#endif
}
static HRESULT WINAPI shell_folder_rename(IShellFolder *i,HWND w,PCUITEMID_CHILD p,LPCWSTR s,SHGDNF f,PITEMID_CHILD *out)
{ if (out) *out=NULL; return E_NOTIMPL; }

static IShellFolderVtbl shell_fs_folder_vtbl={
    shell_folder_query,shell_folder_add,shell_folder_drop,shell_folder_parse,shell_folder_enum,
    shell_folder_bind,shell_folder_storage,shell_folder_compare,shell_folder_view,
    shell_folder_attributes,shell_folder_ui,shell_folder_name,shell_folder_rename,
};

#ifdef EXECUTE_SHELL_RECENT_STATES
HRESULT WINAPI ExecuteTestCreateShellVisualStates(PCWSTR,INT,PCWSTR,INT,IExtractIconW **);

/* Explicit guest fixture designation; never applies to a second bound
 * instance or an unverified/customized Recent item. Exactly one publish. */
HRESULT WINAPI ExecuteTestDesignateRecentVisualStates(IShellFolder *folder,PCUITEMID_CHILD child,
                                                      PCWSTR normal,INT normal_index,
                                                      PCWSTR open,INT open_index)
{
    if (!folder || folder->lpVtbl!=&shell_fs_folder_vtbl) return E_INVALIDARG;
    HRESULT hr=shell_recent_visual_identity(folder,child);
    if (hr!=S_OK) return hr;
    IUnknown *volatile *slot=&shell_folder_object(folder)->recent_visual;
    if (InterlockedCompareExchangePointer((void *volatile *)slot,NULL,NULL))
        return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    IExtractIconW *icon=NULL;
    hr=ExecuteTestCreateShellVisualStates(normal,normal_index,open,open_index,&icon);
    if (FAILED(hr)) return hr;
    /* Opening guest PE sources can yield. Never publish against a changed
     * or denied namespace identity / higher-priority source. */
    hr=shell_recent_visual_identity(folder,child);
    if (hr==S_OK && InterlockedCompareExchangePointer((void *volatile *)slot,icon,NULL))
        hr=HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    if (hr!=S_OK) IUnknown_Release((IUnknown *)icon);
    return hr;
}
#endif

static HRESULT shell_folder_make(LPCWSTR path,REFIID id,void **out)
{
    if (!id) return E_INVALIDARG;
    if (!shell_folder_iid(id)) return E_NOINTERFACE;
    HRESULT status;
    if (path) {
        BOOL dir;
        status=shell_item_stat(path,&dir);
        if (FAILED(status)) return status;
        if (!dir) return HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    }
    struct shell_fs_folder *obj=HeapAlloc(GetProcessHeap(),0,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->iface.lpVtbl=&shell_fs_folder_vtbl;
    obj->persist.lpVtbl=&shell_folder_persist_vtbl;
    obj->refs=1;
#ifdef EXECUTE_SHELL_RECENT_STATES
    obj->recent_visual=NULL;
#endif
    obj->computer=!path;
    if (!path) path=L"";
    UINT len=shell_path_length(path);
    for (UINT i=0;i<=len;++i) obj->path[i]=path[i];
    status=shell_folder_query(&obj->iface,id,out);
    shell_folder_drop(&obj->iface);
    return status;
}

HRESULT WINAPI SHBindToParent(PCIDLIST_ABSOLUTE pidl,REFIID id,void **out,PCUITEMID_CHILD *last)
{
    if (last) *last=NULL;
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!pidl || !id) return E_INVALIDARG;
    if (!shell_folder_iid(id)) return E_NOINTERFACE;
    WCHAR path[MAX_PATH], parent[MAX_PATH];
    if (!shell_pidl_path(pidl,path,NULL) || !shell_exec_path(path,parent,FALSE))
        return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    UINT n=shell_path_length(parent);
    if (n<=3) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED); /* Namespace parent of a drive. */
    while (parent[n-1]!=L'\\') --n;
    parent[n>3 ? n-1 : n]=0;
    const BYTE *child=scan_pidl((const BYTE *)pidl,NULL);
    if (!child || !pidl_word(child)) return E_INVALIDARG;
    HRESULT status=shell_folder_make(parent,id,out);
    if (status==S_OK && last) *last=(PCUITEMID_CHILD)child; /* Borrowed from input. */
    return status;
}

/* Wine pidl.c: the supplied root owns the relative namespace. Bind a
 * temporary copy of its parent, while returning a borrowed pointer into
 * the original input list. An implicit root is supported for physical
 * guest PIDLs only, through the existing SHBindToParent adapter. */
HRESULT WINAPI SHBindToFolderIDListParentEx(IShellFolder *root,PCUIDLIST_RELATIVE pidl,IBindCtx *context,
                                           REFIID id,void **out,PCUITEMID_CHILD *last)
{
    if (last) *last=NULL;
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!pidl || !id) return E_INVALIDARG;
    if (!root) {
        /* The implicit physical fallback does not implement bind contexts.
         * Never discard one merely to return a successful physical bind. */
        return context ? E_NOTIMPL : SHBindToParent((PCIDLIST_ABSOLUTE)pidl,id,out,last);
    }

    const BYTE *first=(const BYTE *)pidl, *child=scan_pidl(first,NULL);
    if (!child) return E_INVALIDARG;

    void *result=NULL;
    HRESULT status;
    if (child==first) status=root->lpVtbl->QueryInterface(root,id,&result);
    else {
        PIDLIST_RELATIVE parent=ILClone(pidl);
        if (!parent) return E_OUTOFMEMORY;
        /* A validated, non-simple PIDL always has a parent prefix. */
        if (!ILRemoveLastID(parent)) { ILFree(parent); return E_INVALIDARG; }
        status=root->lpVtbl->BindToObject(root,parent,context,id,&result);
        ILFree(parent);
    }
    if (FAILED(status)) return status;
    if (!result) return E_UNEXPECTED;
    *out=result;
    if (last) *last=(PCUITEMID_CHILD)child;
    return status;
}


HRESULT WINAPI SHBindToFolderIDListParent(IShellFolder *root,PCUIDLIST_RELATIVE pidl,
                                         REFIID id,void **out,PCUITEMID_CHILD *last)
{
    return SHBindToFolderIDListParentEx(root,pidl,NULL,id,out,last);
}
