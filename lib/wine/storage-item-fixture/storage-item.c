/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "storage-item.h"
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
static unsigned live_objects;

struct Item {
    StorageItem iface;
    ULONG refs;
    const WCHAR *path;
    UINT32 length,basename;
    enum StorageItemKind kind;
};
_Static_assert(offsetof(struct Item,iface)==0,"single COM identity");

static BOOL guid_equal(REFIID left,REFIID right)
{
    const BYTE *a=(const BYTE *)left,*b=(const BYTE *)right;
    for (unsigned i=0;i<sizeof(IID);++i) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}

static ULONG WINAPI item_addref(StorageItem *iface)
{
    struct Item *item=(struct Item *)iface;
    return __atomic_add_fetch(&item->refs,1,__ATOMIC_RELAXED);
}

static ULONG WINAPI item_release(StorageItem *iface)
{
    struct Item *item=(struct Item *)iface;
    ULONG refs=__atomic_sub_fetch(&item->refs,1,__ATOMIC_ACQ_REL);
    if (!refs) {
        __atomic_sub_fetch(&live_objects,1,__ATOMIC_RELAXED);
        HeapFree(GetProcessHeap(),0,item);
    }
    return refs;
}

static HRESULT WINAPI item_query(StorageItem *iface,REFIID iid,void **output)
{
    if (!output) return E_POINTER;
    *output=NULL;
    if (!iid) return E_INVALIDARG;
    if (!guid_equal(iid,&storage_fixture_iunknown) && !guid_equal(iid,&storage_fixture_iinspectable) &&
        !guid_equal(iid,&storage_item_iid)) return E_NOINTERFACE;
    item_addref(iface);
    *output=iface;
    return S_OK;
}

static HRESULT WINAPI item_iids(StorageItem *iface,ULONG *count,IID **output)
{
    (void)iface;
    if (!count || !output) return E_POINTER;
    *count=0;
    *output=NULL;
    IID *ids=CoTaskMemAlloc(sizeof(*ids));
    if (!ids) return E_OUTOFMEMORY;
    *ids=storage_item_iid;
    *output=ids;
    *count=1;
    return S_OK;
}

static HRESULT WINAPI item_runtime_name(StorageItem *iface,HSTRING *out)
{
    (void)iface;
    static const WCHAR name[]=L"Execute.Fixture.GuestStorageItem";
    return out ? WindowsCreateString(name,ARRAYSIZE(name)-1,out) : E_POINTER;
}

static HRESULT WINAPI item_trust(StorageItem *iface,TrustLevel *out)
{
    (void)iface;
    if (!out) return E_POINTER;
    *out=BaseTrust;
    return S_OK;
}

static HRESULT unsupported_operation(IInspectable **operation)
{
    if (!operation) return E_POINTER;
    *operation=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI item_rename_default(StorageItem *item,HSTRING name,IInspectable **operation)
{
    (void)item;(void)name;
    return unsupported_operation(operation);
}
static HRESULT WINAPI item_rename(StorageItem *item,HSTRING name,INT32 collision,IInspectable **operation)
{
    (void)item;(void)name;(void)collision;
    return unsupported_operation(operation);
}
static HRESULT WINAPI item_delete_default(StorageItem *item,IInspectable **operation)
{
    (void)item;
    return unsupported_operation(operation);
}
static HRESULT WINAPI item_delete(StorageItem *item,INT32 options,IInspectable **operation)
{
    (void)item;(void)options;
    return unsupported_operation(operation);
}
static HRESULT WINAPI item_basic_props(StorageItem *item,IInspectable **operation)
{
    (void)item;
    return unsupported_operation(operation);
}

static HRESULT WINAPI item_name(StorageItem *iface,HSTRING *out)
{
    const struct Item *item=(const struct Item *)iface;
    return out ? WindowsCreateString(item->path+item->basename,item->length-item->basename,out) : E_POINTER;
}

static HRESULT WINAPI item_path(StorageItem *iface,HSTRING *out)
{
    const struct Item *item=(const struct Item *)iface;
    return out ? WindowsCreateString(item->path,item->length,out) : E_POINTER;
}

static HRESULT WINAPI item_attributes(StorageItem *iface,UINT32 *out)
{
    (void)iface;
    return out ? E_NOTIMPL : E_POINTER; /* Stat currently exposes kind, no flags. */
}
static HRESULT WINAPI item_date_created(StorageItem *iface,StorageDateTime *out)
{
    (void)iface;
    return out ? E_NOTIMPL : E_POINTER; /* No timestamp is available from guest stat. */
}

static HRESULT WINAPI item_is_of_type(StorageItem *iface,INT32 requested,BYTE *out)
{
    const struct Item *item=(const struct Item *)iface;
    if (!out) return E_POINTER;
    if (requested!=0 && requested!=StorageFileKind && requested!=StorageFolderKind) return E_INVALIDARG;
    *out=requested==item->kind;
    return S_OK;
}

static const struct StorageItemVtbl item_vtable={
    item_query,item_addref,item_release,item_iids,item_runtime_name,item_trust,
    item_rename_default,item_rename,item_delete_default,item_delete,item_basic_props,
    item_name,item_path,item_attributes,item_date_created,item_is_of_type
};

/* Test-host fixture admission, not Windows policy. These exact authored
 * paths exist only inside the test's synthetic provider. No roaming/host
 * mapping, aliases, namespace, caller-supplied policy, or ambient opt-in. */
struct AdmittedFixture { const WCHAR *path; enum StorageItemKind kind; };
static const struct AdmittedFixture catalog[]={
    {storage_fixture_file,StorageFileKind},
    {storage_fixture_directory,StorageFolderKind},
    {storage_fixture_missing,StorageFileKind},
    {storage_fixture_replaced,StorageFileKind},
};

static BOOL path_equal(const WCHAR *expected,const WCHAR *given)
{
    for (unsigned i=0;;++i) {
        if (expected[i]!=given[i]) return FALSE;
        if (!expected[i]) return TRUE;
    }
}

HRESULT WINAPI ExecuteCreateGuestStorageItemFixture(PCWSTR path,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!path || !iid) return E_INVALIDARG;
    if (!guid_equal(iid,&storage_fixture_iunknown) && !guid_equal(iid,&storage_fixture_iinspectable) &&
        !guid_equal(iid,&storage_item_iid)) return E_NOINTERFACE;
    const struct AdmittedFixture *entry=NULL;
    for (unsigned i=0;i<ARRAYSIZE(catalog);++i)
        if (path_equal(catalog[i].path,path)) { entry=&catalog[i]; break; }
    if (!entry) return E_ACCESSDENIED;

    const HRESULT stat=(HRESULT)GuiRequest(NULL,GUI_SHELL_STAT,1,(unsigned *)entry->path);
    if (FAILED(stat)) return stat;
    if (stat!=S_OK && stat!=S_FALSE) return E_UNEXPECTED;
    const enum StorageItemKind kind=stat==S_OK ? StorageFolderKind : StorageFileKind;
    if (kind!=entry->kind) return E_ACCESSDENIED;
    struct Item *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    UINT32 length=0,basename=0;
    while (entry->path[length]) {
        if (entry->path[length]==L'\\') basename=length+1;
        ++length;
    }
    *item=(struct Item){{&item_vtable},1,entry->path,length,basename,kind};
    __atomic_add_fetch(&live_objects,1,__ATOMIC_RELAXED);
    *out=&item->iface;
    return S_OK;
}

UINT WINAPI ExecuteGuestStorageItemFixtureLiveCount(void)
{
    return __atomic_load_n(&live_objects,__ATOMIC_RELAXED);
}
