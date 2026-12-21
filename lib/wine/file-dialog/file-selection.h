static const GUID d_enum={0x70629033,0xe363,0x4a28,{0xa5,0x67,0x0d,0xb7,0x80,0x06,0xe6,0xd7}};
struct selected_item { IShellItem iface; LONG refs; BOOL folder; WCHAR path[MAX_PATH]; };
static struct selected_item *as_item(IShellItem *iface)
{
    return CONTAINING_RECORD(iface,struct selected_item,iface);
}
static ULONG WINAPI item_add(IShellItem *iface) { return InterlockedIncrement(&as_item(iface)->refs); }
static ULONG WINAPI item_drop(IShellItem *iface)
{
    struct selected_item *item=as_item(iface);
    ULONG refs=InterlockedDecrement(&item->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,item);
    return refs;
}
static HRESULT WINAPI item_query(IShellItem *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(id,&d_iunknown) && !same_guid(id,&d_item)) return E_NOINTERFACE;
    *out=iface; item_add(iface); return S_OK;
}
static HRESULT no_object(void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI item_bind(IShellItem *iface,IBindCtx *ctx,REFGUID bhid,REFIID iid,void **out)
{
    return no_object(out);
}
static HRESULT make_item(LPCWSTR path,BOOL folder,IShellItem **out);
static HRESULT WINAPI item_parent(IShellItem *iface,IShellItem **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR parent[MAX_PATH];
    if (!parent_path(as_item(iface)->path,parent)) return MK_E_NOOBJECT;
    HRESULT status=stat_path(parent);
    if (status!=S_OK) return FAILED(status) ? status : HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    return make_item(parent,TRUE,out);
}
static HRESULT WINAPI item_name(IShellItem *iface,SIGDN type,LPWSTR *out)
{
    LPCWSTR path=as_item(iface)->path;
    switch(type) {
    case SIGDN_FILESYSPATH:
    case SIGDN_DESKTOPABSOLUTEPARSING: return result_string(path,out);
    case SIGDN_NORMALDISPLAY:
    case SIGDN_PARENTRELATIVE:
    case SIGDN_PARENTRELATIVEPARSING: return result_string(leaf_name(path),out);
    default: return no_object((void **)out);
    }
}
static HRESULT WINAPI item_attrs(IShellItem *iface,SFGAOF mask,SFGAOF *flags)
{
    if (!flags) return E_POINTER;
    SFGAOF supported=SFGAO_FILESYSTEM | (as_item(iface)->folder ? SFGAO_FOLDER|SFGAO_FILESYSANCESTOR : 0);
    *flags=mask & supported;
    return *flags==mask ? S_OK : S_FALSE;
}
static HRESULT WINAPI item_compare(IShellItem *iface,IShellItem *other,SICHINTF hint,int *order)
{
    if (!order || !other) return E_POINTER;
    *order=0;
    if (hint!=SICHINT_CANONICAL && hint!=SICHINT_DISPLAY) return E_NOTIMPL;
    LPWSTR other_path=NULL;
    HRESULT status=IShellItem_GetDisplayName(other,SIGDN_FILESYSPATH,&other_path);
    if (FAILED(status)) return status;
    if (!other_path) return E_FAIL;
    LPCWSTR a=as_item(iface)->path,b=other_path;
    while (*a && upper_ascii(*a)==upper_ascii(*b)) { ++a; ++b; }
    WCHAR x=upper_ascii(*a),y=upper_ascii(*b);
    *order=x<y ? -1 : x>y ? 1 : 0;
    free_com(other_path);
    return *order ? S_FALSE : S_OK;
}
static IShellItemVtbl item_vtable={item_query,item_add,item_drop,item_bind,item_parent,item_name,item_attrs,item_compare};
static HRESULT make_item(LPCWSTR path,BOOL folder,IShellItem **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!path || !*path) return MK_E_NOOBJECT;
    struct selected_item *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    item->iface.lpVtbl=&item_vtable;
    item->refs=1;
    item->folder=folder;
    HRESULT status=copy_string(path,item->path,ARRAYSIZE(item->path));
    if (FAILED(status)) { HeapFree(GetProcessHeap(),0,item);return status; }
    *out=&item->iface;
    return S_OK;
}
struct selected_array { IShellItemArray iface; LONG refs; DWORD count; IShellItem *items[]; };
struct selected_enum { IEnumShellItems iface; LONG refs; ULONG index; struct selected_array *array; };
static struct selected_enum *as_enum(IEnumShellItems *iface)
{
    return CONTAINING_RECORD(iface,struct selected_enum,iface);
}
static ULONG WINAPI enum_add(IEnumShellItems *iface) { return InterlockedIncrement(&as_enum(iface)->refs); }
static ULONG WINAPI enum_drop(IEnumShellItems *iface)
{
    struct selected_enum *e=as_enum(iface);
    ULONG refs=InterlockedDecrement(&e->refs);
    if (!refs) { IShellItemArray_Release(&e->array->iface);HeapFree(GetProcessHeap(),0,e); }
    return refs;
}
static HRESULT WINAPI enum_query(IEnumShellItems *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(id,&d_iunknown) && !same_guid(id,&d_enum)) return E_NOINTERFACE;
    *out=iface; enum_add(iface); return S_OK;
}
static HRESULT WINAPI enum_next(IEnumShellItems *iface,ULONG count,IShellItem **out,ULONG *fetched)
{
    if (fetched) *fetched=0;
    if (!count) return S_OK;
    if (!out || (count>1 && !fetched)) return E_POINTER;
    struct selected_enum *e=as_enum(iface);
    ULONG n=min(count,e->array->count-e->index);
    for (ULONG i=0;i<n;i++) {
        out[i]=e->array->items[e->index++];
        IShellItem_AddRef(out[i]);
    }
    if (fetched) *fetched=n;
    return n==count ? S_OK : S_FALSE;
}
static HRESULT WINAPI enum_skip(IEnumShellItems *iface,ULONG count)
{
    struct selected_enum *e=as_enum(iface);
    ULONG n=min(count,e->array->count-e->index);
    e->index+=n;
    return n==count ? S_OK : S_FALSE;
}
static HRESULT WINAPI enum_reset(IEnumShellItems *iface) { as_enum(iface)->index=0;return S_OK; }
static HRESULT make_enum(struct selected_array *array,ULONG index,IEnumShellItems **out);
static HRESULT WINAPI enum_clone(IEnumShellItems *iface,IEnumShellItems **out)
{
    return make_enum(as_enum(iface)->array,as_enum(iface)->index,out);
}
static IEnumShellItemsVtbl enum_vtable={enum_query,enum_add,enum_drop,enum_next,enum_skip,enum_reset,enum_clone};
static HRESULT make_enum(struct selected_array *array,ULONG index,IEnumShellItems **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct selected_enum *e=HeapAlloc(GetProcessHeap(),0,sizeof(*e));
    if (!e) return E_OUTOFMEMORY;
    e->iface.lpVtbl=&enum_vtable;
    e->refs=1;
    e->index=index;
    e->array=array;
    IShellItemArray_AddRef(&array->iface);
    *out=&e->iface;
    return S_OK;
}
static struct selected_array *as_array(IShellItemArray *iface)
{
    return CONTAINING_RECORD(iface,struct selected_array,iface);
}
static ULONG WINAPI array_add(IShellItemArray *iface) { return InterlockedIncrement(&as_array(iface)->refs); }
static ULONG WINAPI array_drop(IShellItemArray *iface)
{
    struct selected_array *a=as_array(iface);
    ULONG refs=InterlockedDecrement(&a->refs);
    if (!refs) {
        for (DWORD i=0;i<a->count;i++) IShellItem_Release(a->items[i]);
        HeapFree(GetProcessHeap(),0,a);
    }
    return refs;
}
static HRESULT WINAPI array_query(IShellItemArray *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(id,&d_iunknown) && !same_guid(id,&d_array)) return E_NOINTERFACE;
    *out=iface; array_add(iface); return S_OK;
}
static HRESULT WINAPI array_bind(IShellItemArray *iface,IBindCtx *context,REFGUID bhid,REFIID id,void **out)
{
    return no_object(out);
}
static HRESULT WINAPI array_store(IShellItemArray *iface,GETPROPERTYSTOREFLAGS flags,REFIID id,void **out)
{
    return no_object(out);
}
static HRESULT WINAPI array_desc(IShellItemArray *iface,REFPROPERTYKEY key,REFIID id,void **out)
{
    return no_object(out);
}
static HRESULT WINAPI array_attrs(IShellItemArray *iface,SIATTRIBFLAGS flags,SFGAOF mask,SFGAOF *out)
{
    if (!out) return E_POINTER;
    if (flags!=SIATTRIBFLAGS_AND && flags!=SIATTRIBFLAGS_OR) { *out=0;return E_NOTIMPL; }
    struct selected_array *a=as_array(iface);
    SFGAOF attrs=flags==SIATTRIBFLAGS_AND ? mask : 0;
    for (DWORD i=0;i<a->count;i++) {
        SFGAOF value=0;
        HRESULT hr=IShellItem_GetAttributes(a->items[i],mask,&value);
        if (FAILED(hr)) return hr;
        if (flags==SIATTRIBFLAGS_AND) attrs&=value;
        else attrs|=value;
    }
    *out=attrs;
    return attrs==mask ? S_OK : S_FALSE;
}
static HRESULT WINAPI array_count(IShellItemArray *iface,DWORD *out)
{
    if (!out) return E_POINTER;
    *out=as_array(iface)->count;
    return S_OK;
}
static HRESULT WINAPI array_item(IShellItemArray *iface,DWORD index,IShellItem **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (index>=as_array(iface)->count) return E_FAIL;
    *out=as_array(iface)->items[index];
    IShellItem_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI array_enum(IShellItemArray *iface,IEnumShellItems **out)
{
    return make_enum(as_array(iface),0,out);
}
static IShellItemArrayVtbl array_vtable={
    array_query,array_add,array_drop,array_bind,array_store,array_desc,array_attrs,array_count,array_item,array_enum
};
static struct selected_array *make_array(DWORD capacity)
{
    struct selected_array *a=HeapAlloc(GetProcessHeap(),0,sizeof(*a)+(SIZE_T)capacity*sizeof(*a->items));
    if (!a) return NULL;
    a->iface.lpVtbl=&array_vtable;
    a->refs=1;
    a->count=0;
    return a;
}
