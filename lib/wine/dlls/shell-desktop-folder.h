/* Wine shfldr_desktop.c has an independent namespace root with an empty
 * PIDL, not the physical Desktop directory. Keep one process-owned COM
 * identity, using the existing scoped file provider only for its physical
 * subset. No host namespace enumeration or implicit activation. */
static const IID shell_desktop_folder2={0x93f2f68c,0x1d1b,0x11d3,{0xa3,0x0e,0,0xc0,0x4f,0x79,0xab,0xd1}};
static const CLSID shell_desktop_class={0x00021400,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID shell_desktop_storage_fmtid={0xb725f130,0x47ef,0x101a,{0xa5,0xf1,2,0x60,0x8c,0x9e,0xeb,0xac}};
static IShellFolder2 shell_desktop;
static IPersistFolder2 shell_desktop_persist;
static LONG shell_desktop_refs=1; /* Process-owned reference. */

static ULONG WINAPI shell_desktop_add(IShellFolder2 *iface)
{
    return InterlockedIncrement(&shell_desktop_refs);
}
static ULONG WINAPI shell_desktop_drop(IShellFolder2 *iface)
{
    return InterlockedDecrement(&shell_desktop_refs);
}
static HRESULT WINAPI shell_desktop_query(IShellFolder2 *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (shell_is_equal_id(id,&shell_iunknown) || shell_is_equal_id(id,&shell_ishellfolder) ||
        shell_is_equal_id(id,&shell_desktop_folder2))
        *out=&shell_desktop;
    else if (shell_folder_persist_iid(id))
        *out=&shell_desktop_persist;
    else return E_NOINTERFACE;
    shell_desktop_add(&shell_desktop);
    return S_OK;
}
static HRESULT WINAPI shell_desktop_persist_query(IPersistFolder2 *iface,REFIID id,void **out)
{ return shell_desktop_query(&shell_desktop,id,out); }
static ULONG WINAPI shell_desktop_persist_add(IPersistFolder2 *iface)
{ return shell_desktop_add(&shell_desktop); }
static ULONG WINAPI shell_desktop_persist_drop(IPersistFolder2 *iface)
{ return shell_desktop_drop(&shell_desktop); }
static HRESULT WINAPI shell_desktop_persist_class(IPersistFolder2 *iface,CLSID *id)
{
    if (!id) return E_POINTER;
    *id=shell_desktop_class;
    return S_OK;
}
static HRESULT WINAPI shell_desktop_persist_init(IPersistFolder2 *iface,PCIDLIST_ABSOLUTE pidl)
{ return E_NOTIMPL; }
static HRESULT WINAPI shell_desktop_persist_current(IPersistFolder2 *iface,PIDLIST_ABSOLUTE *out)
{
    if (!out) return E_POINTER;
    return SHGetKnownFolderIDList(&FOLDERID_Desktop,0,NULL,out);
}

static HRESULT shell_desktop_directory(WCHAR path[MAX_PATH])
{
    PWSTR configured=NULL;
    HRESULT status=SHGetKnownFolderPath(&FOLDERID_Desktop,0,NULL,&configured);
    if (FAILED(status)) return status;
    BOOL valid=shell_exec_path(configured,path,FALSE);
    shell_item_task_free(configured);
    return valid ? S_OK : E_INVALIDARG;
}

static HRESULT shell_desktop_child_path(PCUIDLIST_RELATIVE child,WCHAR path[MAX_PATH])
{
    enum pidl_identity kind=shell_pidl_identity((const BYTE *)child,path);
    if (kind==PIDL_DRIVE_PATH) return S_OK;
    if (kind!=PIDL_RELATIVE_PATH) return E_NOTIMPL;
    WCHAR root[MAX_PATH], relative[MAX_PATH];
    UINT length=shell_path_length(path);
    for (UINT i=0;i<=length;++i) relative[i]=path[i];
    HRESULT status=shell_desktop_directory(root);
    if (FAILED(status)) return status;
    return shell_item_join_path(root,relative+3,path) ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI shell_desktop_parse(IShellFolder2 *iface,HWND owner,IBindCtx *bind,LPWSTR name,
                                          ULONG *eaten,PIDLIST_RELATIVE *out,ULONG *attributes)
{
    if (eaten) *eaten=0;
    SFGAOF requested=attributes ? *attributes : 0;
    if (attributes) *attributes=0;
    if (!out) return E_POINTER;
    *out=NULL;
    if (bind) return E_NOTIMPL;
    if (!name || !*name) return E_INVALIDARG;
    if (name[1]==L':') {
        PIDLIST_ABSOLUTE absolute=NULL;
        HRESULT status=shell_parse_path(name,NULL,&absolute,requested,attributes,TRUE);
        if (SUCCEEDED(status)) {
            *out=(PIDLIST_RELATIVE)absolute;
            if (eaten) *eaten=shell_path_length(name);
        }
        return status;
    }
    if (*name==L'\\' || *name==L'/' || *name==L':') return E_NOTIMPL;
    WCHAR root[MAX_PATH], candidate[MAX_PATH];
    /* Validate the relative syntax before resolving the scoped Desktop. */
    if (!shell_item_join_path(L"C:\\",name,candidate)) return E_INVALIDARG;
    HRESULT status=shell_desktop_directory(root);
    if (FAILED(status)) return status;
    if (attributes) *attributes=requested;
    return shell_folder_parse_at(root,NULL,name,eaten,out,attributes);
}

static HRESULT WINAPI shell_desktop_bind(IShellFolder2 *iface,PCUIDLIST_RELATIVE child,IBindCtx *bind,
                                         REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!child || !id) return E_INVALIDARG;
    if (bind) return E_NOTIMPL;
    WCHAR path[MAX_PATH];
    if (shell_pidl_identity((const BYTE *)child,path)==PIDL_COMPUTER)
        return shell_folder_make(NULL,id,out);
    HRESULT status=shell_desktop_child_path(child,path);
    return FAILED(status) ? status : shell_folder_make(path,id,out);
}

static HRESULT WINAPI shell_desktop_compare(IShellFolder2 *iface,LPARAM flags,PCUIDLIST_RELATIVE a,
                                             PCUIDLIST_RELATIVE b)
{
    if ((ULONG_PTR)flags & ~(ULONG_PTR)SHCIDS_CANONICALONLY) return E_NOTIMPL;
    if (!a || !b) return E_INVALIDARG;
    BOOL root_a=!pidl_word((const BYTE *)a),root_b=!pidl_word((const BYTE *)b);
    WCHAR first[MAX_PATH], second[MAX_PATH];
    if (root_a || root_b) return (USHORT)(root_a==root_b ? 0 : root_a ? -1 : 1);
    BOOL computer_a=shell_pidl_identity((const BYTE *)a,first)==PIDL_COMPUTER;
    BOOL computer_b=shell_pidl_identity((const BYTE *)b,second)==PIDL_COMPUTER;
    if (computer_a || computer_b) return (USHORT)(computer_a==computer_b ? 0 : computer_a ? -1 : 1);
    HRESULT status=shell_desktop_child_path(a,first);
    if (FAILED(status)) return status;
    status=shell_desktop_child_path(b,second);
    if (FAILED(status)) return status;
    LONG order=RtlCompareUnicodeStrings(first,shell_path_length(first),second,shell_path_length(second),TRUE);
    return (USHORT)(order<0 ? -1 : order>0);
}
static HRESULT WINAPI shell_desktop_attributes(IShellFolder2 *iface,UINT count,PCUITEMID_CHILD_ARRAY children,
                                                SFGAOF *attrs)
{
    if (!attrs) return E_INVALIDARG;
    SFGAOF common=(*attrs ? *attrs : ~(SFGAOF)0)&~SFGAO_VALIDATE;
    *attrs=0;
    if (count && !children) return E_INVALIDARG;
    if (!count) common&=SFGAO_FOLDER;
    for (UINT i=0;i<count;++i) {
        if (!children[i]) return E_INVALIDARG;
        if (!pidl_word((const BYTE *)children[i])) {
            common&=SFGAO_FOLDER;
            continue;
        }
        WCHAR path[MAX_PATH];
        if (shell_pidl_identity((const BYTE *)children[i],path)==PIDL_COMPUTER) {
            common&=SFGAO_FOLDER|SFGAO_FILESYSANCESTOR|SFGAO_HASSUBFOLDER;
            continue;
        }
        HRESULT status=shell_desktop_child_path((PCUIDLIST_RELATIVE)children[i],path);
        BOOL folder;
        if (SUCCEEDED(status)) status=shell_item_stat(path,&folder);
        if (FAILED(status)) return status;
        common&=shell_item_attributes(folder);
    }
    *attrs=common;
    return S_OK;
}

static HRESULT WINAPI shell_desktop_name(IShellFolder2 *iface,PCUITEMID_CHILD child,SHGDNF flags,STRRET *out)
{
    if (!out) return E_INVALIDARG;
    out->uType=STRRET_WSTR;
    out->pOleStr=NULL;
    if (!child) return E_INVALIDARG;
    if (flags & ~(SHGDN_INFOLDER|SHGDN_FOREDITING|SHGDN_FORADDRESSBAR|SHGDN_FORPARSING))
        return E_NOTIMPL;
    WCHAR path[MAX_PATH];
    const WCHAR *name=path;
    LPCWSTR label=shell_virtual_label((const BYTE *)child);
    if (label && !(flags&SHGDN_FORPARSING)) name=label;
    else if (!pidl_word((const BYTE *)child)) {
        HRESULT status=shell_desktop_directory(path);
        if (FAILED(status)) return status;
    } else if (label) {
        name=L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";
    } else {
        WCHAR identity[MAX_PATH];
        enum pidl_identity kind=shell_pidl_identity((const BYTE *)child,identity);
        HRESULT status=shell_desktop_child_path((PCUIDLIST_RELATIVE)child,path);
        if (FAILED(status)) return status;
        if ((flags&(SHGDN_INFOLDER|SHGDN_FORPARSING))==(SHGDN_INFOLDER|SHGDN_FORPARSING) &&
            kind==PIDL_RELATIVE_PATH) name=identity+3;
        else if (!(flags&SHGDN_FORPARSING) || (flags&SHGDN_INFOLDER)) {
            if (shell_path_length(path)>3)
                for (LPCWSTR p=path;*p;++p) if (*p==L'\\') name=p+1;
        }
    }
    UINT length=shell_path_length(name);
    PWSTR copy=shell_item_task_alloc((length+1)*sizeof(WCHAR));
    if (!copy) return E_OUTOFMEMORY;
    for (UINT i=0;i<=length;++i) copy[i]=name[i];
    out->pOleStr=copy;
    return S_OK;
}

static HRESULT WINAPI shell_desktop_enum(IShellFolder2 *i,HWND w,SHCONTF f,IEnumIDList **out)
{
    if (!out) return E_POINTER;
    WCHAR path[MAX_PATH];
    BOOL physical=(f&(SHCONTF_FOLDERS|SHCONTF_NONFOLDERS)) && SUCCEEDED(shell_desktop_directory(path));
    return shell_enumerate(SHELL_DESKTOP,physical ? path : NULL,f,out);
}
static HRESULT WINAPI shell_desktop_storage(IShellFolder2 *i,PCUIDLIST_RELATIVE p,IBindCtx *b,REFIID r,void **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_view(IShellFolder2 *i,HWND w,REFIID r,void **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_ui(IShellFolder2 *i,HWND w,UINT n,PCUITEMID_CHILD_ARRAY p,REFIID r,UINT *x,void **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_rename(IShellFolder2 *i,HWND w,PCUITEMID_CHILD p,LPCWSTR s,SHGDNF f,PITEMID_CHILD *out)
{ if (out) *out=NULL; return E_NOTIMPL; }
static HRESULT WINAPI shell_desktop_search_guid(IShellFolder2 *i,GUID *out)
{ if (out) *out=(GUID){0}; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_searches(IShellFolder2 *i,IEnumExtraSearch **out)
{ if (out) *out=NULL; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_default_column(IShellFolder2 *i,DWORD r,ULONG *sort,ULONG *display)
{ if (sort) *sort=0; if (display) *display=0; return E_NOTIMPL; }
static HRESULT WINAPI shell_desktop_column_state(IShellFolder2 *i,UINT column,SHCOLSTATEF *out)
{
    if (!out) return E_INVALIDARG;
    *out=0;
    if (column) return E_NOTIMPL;
    *out=SHCOLSTATE_TYPE_STR|SHCOLSTATE_ONBYDEFAULT;
    return S_OK;
}
static HRESULT WINAPI shell_desktop_details_ex(IShellFolder2 *i,PCUITEMID_CHILD p,const SHCOLUMNID *c,VARIANT *out)
{ if (out) out->vt=VT_EMPTY; return out ? E_NOTIMPL : E_POINTER; }
static HRESULT WINAPI shell_desktop_details(IShellFolder2 *i,PCUITEMID_CHILD p,UINT column,SHELLDETAILS *out)
{
    if (!out) return E_INVALIDARG;
    out->fmt=0; out->cxChar=0;
    out->str.uType=STRRET_WSTR; out->str.pOleStr=NULL;
    if (column || !p) return E_NOTIMPL;
    HRESULT status=shell_desktop_name(i,p,SHGDN_NORMAL,&out->str);
    if (SUCCEEDED(status)) { out->fmt=1; out->cxChar=15; } /* Pinned Wine Name column. */
    return status;
}
static HRESULT WINAPI shell_desktop_map_column(IShellFolder2 *i,UINT column,SHCOLUMNID *out)
{
    if (!out) return E_INVALIDARG;
    *out=(SHCOLUMNID){0};
    if (column) return E_NOTIMPL;
    out->fmtid=shell_desktop_storage_fmtid;
    out->pid=10; /* PID_STG_NAME */
    return S_OK;
}

static IShellFolder2Vtbl shell_desktop_vtbl={
    shell_desktop_query,shell_desktop_add,shell_desktop_drop,shell_desktop_parse,shell_desktop_enum,
    shell_desktop_bind,shell_desktop_storage,shell_desktop_compare,shell_desktop_view,shell_desktop_attributes,
    shell_desktop_ui,shell_desktop_name,shell_desktop_rename,shell_desktop_search_guid,shell_desktop_searches,
    shell_desktop_default_column,shell_desktop_column_state,shell_desktop_details_ex,shell_desktop_details,
    shell_desktop_map_column,
};
static IPersistFolder2Vtbl shell_desktop_persist_vtbl={
    shell_desktop_persist_query,shell_desktop_persist_add,shell_desktop_persist_drop,
    shell_desktop_persist_class,shell_desktop_persist_init,shell_desktop_persist_current,
};
static IShellFolder2 shell_desktop={&shell_desktop_vtbl};
static IPersistFolder2 shell_desktop_persist={&shell_desktop_persist_vtbl};

HRESULT WINAPI SHGetDesktopFolder(IShellFolder **out)
{
    if (!out) return E_INVALIDARG;
    return shell_desktop_query(&shell_desktop,&shell_ishellfolder,(void **)out);
}

/* Bind the caller's relative list through its existing guest namespace;
 * a missing root means an absolute list in the canonical Desktop.
 * An empty list denotes the root itself. Do not treat a legitimate
 * single relative child as the parent just because it has one component. */
HRESULT WINAPI SHBindToObject(IShellFolder *root,PCUIDLIST_RELATIVE pidl,IBindCtx *context,
                               REFIID id,void **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!id || !scan_pidl((const BYTE *)pidl,NULL)) return E_INVALIDARG;
    const BOOL self=!pidl_word((const BYTE *)pidl);
    IShellFolder *desktop=NULL;
    void *bound=NULL;
    HRESULT status;
    if (!root) {
        WCHAR path[MAX_PATH];
        if (!self && shell_pidl_identity((const BYTE *)pidl,path)!=PIDL_DRIVE_PATH)
            return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        status=SHGetDesktopFolder(&desktop);
        if (FAILED(status)) return status;
        root=desktop;
    }
    if (self) status=IShellFolder_QueryInterface(root,id,&bound);
    else status=IShellFolder_BindToObject(root,pidl,context,id,&bound);
    if (desktop) IShellFolder_Release(desktop);
    if (FAILED(status)) return status;
    if (!bound) return E_UNEXPECTED;
    *out=bound;
    return status;
}
