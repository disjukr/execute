/* Read-only WinRT view of an existing guest filesystem shell folder.
 * The package association grants no additional filesystem access. */
#include <inspectable.h>

static const IID storage_folder_id={0x72d1cb78,0xb3ef,0x4f75,{0xa8,0xb,0x6f,0xd9,0xda,0xe2,0x94,0x4b}};
static const IID storage_item_id={0x4207a996,0xca2f,0x42f7,{0xbd,0xe8,0x8b,0x10,0x45,0x7a,0x7f,0x30}};
static const IID storage_inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static const IID storage_agile={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};

struct storage_view {
    IInspectable iface;
    struct storage_object *base;
};
struct storage_object {
    struct storage_view folder,item;
    struct shell_item *source;
    LONG refs;
};

static struct storage_object *storage_base(IInspectable *iface)
{
    return ((struct storage_view *)iface)->base;
}

static ULONG WINAPI storage_addref(IInspectable *iface)
{
    return InterlockedIncrement(&storage_base(iface)->refs);
}

static ULONG WINAPI storage_release(IInspectable *iface)
{
    struct storage_object *base=storage_base(iface);
    LONG refs=InterlockedDecrement(&base->refs);
    if (!refs) {
        shell_item_release(&base->source->item);
        HeapFree(GetProcessHeap(),0,base);
    }
    return refs;
}

static HRESULT WINAPI storage_query(IInspectable *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    struct storage_object *base=storage_base(iface);
    if (shell_is_equal_id(id,&storage_item_id)) *out=&base->item.iface;
    else if (shell_is_equal_id(id,&storage_folder_id) && base->source->folder) *out=&base->folder.iface;
    else if (shell_is_equal_id(id,&shell_iunknown) ||
             shell_is_equal_id(id,&storage_inspectable) || shell_is_equal_id(id,&storage_agile))
        *out=base->source->folder ? &base->folder.iface : &base->item.iface;
    else return E_NOINTERFACE;
    storage_addref(iface);
    return S_OK;
}

static HRESULT WINAPI storage_iids(IInspectable *iface,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    *out=shell_item_task_alloc(2*sizeof(IID));
    if (!*out) return E_OUTOFMEMORY;
    (*out)[0]=storage_item_id;
    (*out)[1]=storage_folder_id;
    *count=storage_base(iface)->source->folder ? 2 : 1;
    return S_OK;
}

static HRESULT storage_string(const WCHAR *text,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    typedef HRESULT (WINAPI *create_fn)(const WCHAR *,UINT32,HSTRING *);
    HMODULE module=GetModuleHandleW(L"combase.dll");
    create_fn create=module ? (create_fn)GetProcAddress(module,"WindowsCreateString") : NULL;
    return create ? create(text,shell_strlen(text),out) : E_UNEXPECTED;
}

static HRESULT WINAPI storage_class(IInspectable *iface,HSTRING *out)
{
    return storage_string(storage_base(iface)->source->folder ? L"Windows.Storage.StorageFolder" : L"Windows.Storage.StorageFile",out);
}

static HRESULT WINAPI storage_trust(IInspectable *iface,TrustLevel *out)
{
    if (!out) return E_POINTER;
    *out=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI storage_path(IInspectable *iface,HSTRING *out)
{
    return storage_string(storage_base(iface)->source->path,out);
}

static HRESULT WINAPI storage_name(IInspectable *iface,HSTRING *out)
{
    const WCHAR *path=storage_base(iface)->source->path,*name=path;
    for (const WCHAR *c=path;*c;++c) if (*c=='\\' && c[1]) name=c+1;
    return storage_string(name,out);
}

static HRESULT WINAPI storage_kind(IInspectable *iface,INT32 type,BYTE *out)
{
    if (!out) return E_POINTER;
    if (type<0 || type>2) return E_INVALIDARG;
    *out=type==(storage_base(iface)->source->folder ? 2 : 1);
    return S_OK;
}

static HRESULT WINAPI storage_async(IInspectable *iface,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI storage_async_one(IInspectable *iface,ULONG_PTR arg,void **out)
{
    return storage_async(iface,out);
}
static HRESULT WINAPI storage_async_two(IInspectable *iface,ULONG_PTR arg,INT32 options,void **out)
{
    return storage_async(iface,out);
}
static HRESULT WINAPI storage_metadata(IInspectable *iface,void *out)
{
    return out ? E_NOTIMPL : E_POINTER;
}

static const IID completed_result_iid={0x5fc9c137,0xebb7,0x5e6c,{0x9c,0xba,0x68,0x6f,0x2e,0xc2,0xb0,0xbb}};
static HRESULT completed_class_name(HSTRING *name)
{
    return storage_string(L"Windows.Foundation.IAsyncOperation`1<Windows.Storage.IStorageItem>",name);
}

static HRESULT completed_copy_iids(const IID *source,ULONG length,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=shell_item_task_alloc(length*sizeof(IID));
    if (!*ids) return E_OUTOFMEMORY;
    for (ULONG i=0;i<length;i++) (*ids)[i]=source[i];
    *count=length;
    return S_OK;
}
#define completed_alloc(size) HeapAlloc(GetProcessHeap(),0,size)
#define completed_free(ptr) HeapFree(GetProcessHeap(),0,ptr)
#define completed_guid shell_is_equal_id
#define completed_unknown shell_iunknown
#define completed_marker storage_agile
#define completed_inspectable storage_inspectable
#include "../winrt/completed-operation.h"
#undef completed_inspectable
#undef completed_marker
#undef completed_unknown
#undef completed_guid
#undef completed_free
#undef completed_alloc

static HRESULT storage_wrap(IShellItem *item,REFIID id,void **out);

static HRESULT WINAPI storage_get_item(IInspectable *iface,ULONG_PTR name,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!name) return E_INVALIDARG;
    typedef const WCHAR *(WINAPI *raw_fn)(HSTRING,UINT32 *);
    HMODULE module=GetModuleHandleW(L"combase.dll");
    raw_fn raw=module ? (raw_fn)GetProcAddress(module,"WindowsGetStringRawBuffer") : NULL;
    if (!raw) return E_UNEXPECTED;
    UINT32 length=0;
    const WCHAR *text=raw((HSTRING)name,&length);
    WCHAR path[MAX_PATH];
    if (!text || length>=MAX_PATH || shell_strlen(text)!=length ||
        !shell_item_join_path(storage_base(iface)->source->path,text,path)) return E_INVALIDARG;
    IShellItem *child=NULL;
    IInspectable *result=NULL;
    HRESULT hr=SHCreateItemFromParsingName(path,NULL,&shell_ishellitem,(void **)&child);
    if (SUCCEEDED(hr)) {
        hr=storage_wrap(child,&storage_item_id,(void **)&result);
        IShellItem_Release(child);
    }
    HRESULT status=completed_async_create(hr,result,(IInspectable **)out);
    if (result) IInspectable_Release(result);
    return status;
}

#define STORAGE_BASE {storage_query,storage_addref,storage_release,storage_iids,storage_class,storage_trust}
typedef HRESULT (WINAPI *storage_one_fn)(IInspectable *,ULONG_PTR,void **);
typedef HRESULT (WINAPI *storage_two_fn)(IInspectable *,ULONG_PTR,INT32,void **);
typedef HRESULT (WINAPI *storage_no_args_fn)(IInspectable *,void **);
static struct {
    IInspectableVtbl inspectable;
    storage_one_fn create_file;
    storage_two_fn create_file_options;
    storage_one_fn create_folder;
    storage_two_fn create_folder_options;
    storage_one_fn get[3];
    storage_no_args_fn list[3];
} storage_folder_vtbl={STORAGE_BASE,storage_async_one,storage_async_two,storage_async_one,storage_async_two,
    {storage_async_one,storage_async_one,storage_get_item},{storage_async,storage_async,storage_async}};
static struct {
    IInspectableVtbl inspectable;
    storage_one_fn rename;
    storage_two_fn rename_options;
    storage_no_args_fn remove;
    storage_one_fn remove_options;
    storage_no_args_fn properties;
    HRESULT (WINAPI *name)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *path)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *metadata[2])(IInspectable *,void *);
    HRESULT (WINAPI *kind)(IInspectable *,INT32,BYTE *);
} storage_item_vtbl={STORAGE_BASE,storage_async_one,storage_async_two,storage_async,storage_async_one,
    storage_async,storage_name,storage_path,{storage_metadata,storage_metadata},storage_kind};
#undef STORAGE_BASE

HRESULT WINAPI CreateStorageItemFromShellItem_FullTrustCaller_ForPackage(
    IShellItem *item,DWORD flags,const void *package,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!item || !id) return E_INVALIDARG;
    if (flags || item->lpVtbl!=&shell_item_vtable) return E_NOTIMPL;
    return storage_wrap(item,id,out);
}

static HRESULT storage_wrap(IShellItem *item,REFIID id,void **out)
{
    struct shell_item *source=shell_item_from_item(item);
    if (!source->folder && !shell_is_equal_id(id,&storage_item_id)) return E_NOINTERFACE;
    struct storage_object *base=HeapAlloc(GetProcessHeap(),0,sizeof(*base));
    if (!base) return E_OUTOFMEMORY;
    base->folder=(struct storage_view){{&storage_folder_vtbl.inspectable},base};
    base->item=(struct storage_view){{&storage_item_vtbl.inspectable},base};
    base->source=source;
    base->refs=1;
    shell_item_addref(item);
    HRESULT hr=storage_query(&base->folder.iface,id,out);
    storage_release(&base->folder.iface);
    return hr;
}
