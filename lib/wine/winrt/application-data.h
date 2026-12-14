/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* WinRT ABI from Wine windows.storage.idl and the Foundation collections IDL. */
#include <appmodel.h>

enum settings_interface {
    settings_activation, settings_statics, settings_data, settings_container,
    settings_property_set, settings_map, settings_view, lifetime_map, lifetime_view,
    core_property_set, core_property_map, core_property_view,
    view_property_set, view_property_map, view_property_view,
    private_view_set, private_view_map, private_view_view, settings_interface_count
};
static const IID settings_iids[settings_interface_count]={
    {0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}},
    {0x5612147b,0xe843,0x45e3,{0x94,0xd8,6,0x16,0x9e,0x3c,0x8e,0x17}},
    {0xc3da6fb7,0xb744,0x4b45,{0xb0,0xb8,0x22,0x3a,9,0x38,0xd0,0xdc}},
    {0xc5aefd1e,0xf467,0x40ba,{0x85,0x66,0xab,0x64,0x0a,0x44,0x1e,0x1d}},
    {0x8a43ed9f,0xf4e6,0x4421,{0xac,0xf9,0x1d,0xab,0x29,0x86,0x82,0x0c}},
    {0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}},
    {0xbb78502a,0xf79d,0x54fa,{0x92,0xc9,0x90,0xc5,0x03,0x9f,0xdf,0x7e}},
    {0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}},
    {0xbb78502a,0xf79d,0x54fa,{0x92,0xc9,0x90,0xc5,0x03,0x9f,0xdf,0x7e}},
    {0x8a43ed9f,0xf4e6,0x4421,{0xac,0xf9,0x1d,0xab,0x29,0x86,0x82,0x0c}},
    {0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}},
    {0xbb78502a,0xf79d,0x54fa,{0x92,0xc9,0x90,0xc5,0x03,0x9f,0xdf,0x7e}},
    {0x8a43ed9f,0xf4e6,0x4421,{0xac,0xf9,0x1d,0xab,0x29,0x86,0x82,0x0c}},
    {0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}},
    {0xbb78502a,0xf79d,0x54fa,{0x92,0xc9,0x90,0xc5,0x03,0x9f,0xdf,0x7e}},
    {0x8a43ed9f,0xf4e6,0x4421,{0xac,0xf9,0x1d,0xab,0x29,0x86,0x82,0x0c}},
    {0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}},
    {0xbb78502a,0xf79d,0x54fa,{0x92,0xc9,0x90,0xc5,0x03,0x9f,0xdf,0x7e}}
};
static const IID settings_inspectable_iid={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static const IID settings_value_iid={0x4bd682dd,0x7554,0x40e9,{0x9a,0x9b,0x82,0x65,0x4e,0xde,0x7e,0x62}};
static const WCHAR settings_data_name[]=L"Windows.Storage.ApplicationData";
static const WCHAR settings_container_name[]=L"Windows.Storage.ApplicationDataContainer";
static const WCHAR settings_set_name[]=L"Windows.Foundation.Collections.PropertySet";

static IInspectable settings_interfaces[settings_interface_count];
/* COM identity and reference count are shared between interfaces on each object. */
static LONG settings_refs[]={1,1,1,1,1,1,1,1,1,1,1,1,1};
static const unsigned settings_identity[]={settings_activation,settings_activation,settings_data,
    settings_container,settings_property_set,settings_property_set,settings_view,lifetime_map,lifetime_view,
    core_property_set,core_property_set,core_property_view,
    view_property_set,view_property_set,view_property_view,
    private_view_set,private_view_set,private_view_view};
static const unsigned settings_ref_index[]={0,0,1,2,3,3,4,5,6,7,7,8,9,9,10,11,11,12};
_Static_assert(ARRAYSIZE(settings_ref_index)==settings_interface_count,"missing settings refcount");
_Static_assert(ARRAYSIZE(settings_identity)==settings_interface_count,"missing settings identity");

static ULONG WINAPI settings_add(IInspectable *self)
{
    return InterlockedIncrement(&settings_refs[settings_ref_index[self-settings_interfaces]]);
}
static ULONG WINAPI settings_release(IInspectable *self)
{
    return InterlockedDecrement(&settings_refs[settings_ref_index[self-settings_interfaces]]);
}
static HRESULT WINAPI settings_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    unsigned identity=settings_identity[self-settings_interfaces];
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&agile_marker) ||
        agile_same_guid(iid,&settings_inspectable_iid))
        *out=&settings_interfaces[identity];
    else for (unsigned i=0;i<settings_interface_count;++i) {
        if (settings_identity[i]==identity && agile_same_guid(iid,&settings_iids[i])) {
            *out=&settings_interfaces[i];
            break;
        }
    }
    if (!*out) return E_NOINTERFACE;
    settings_add(*out);
    return S_OK;
}
static HRESULT WINAPI settings_get_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    unsigned identity=settings_identity[self-settings_interfaces];
    unsigned total=0;
    *count=0;
    *ids=CoTaskMemAlloc(2*sizeof(**ids));
    if (!*ids) return E_OUTOFMEMORY;
    for (unsigned i=0;i<settings_interface_count;++i)
        if (settings_identity[i]==identity) (*ids)[total++]=settings_iids[i];
    *count=total;
    return S_OK;
}
static HRESULT WINAPI settings_class(IInspectable *self,HSTRING *out)
{
    unsigned identity=settings_identity[self-settings_interfaces];
    if (identity==settings_container)
        return WindowsCreateString(settings_container_name,ARRAYSIZE(settings_container_name)-1,out);
    if (identity>=settings_property_set)
        return WindowsCreateString(settings_set_name,ARRAYSIZE(settings_set_name)-1,out);
    return WindowsCreateString(settings_data_name,ARRAYSIZE(settings_data_name)-1,out);
}
static HRESULT WINAPI settings_trust(IInspectable *self,TrustLevel *trust)
{
    if (!trust) return E_POINTER;
    *trust=BaseTrust;
    return S_OK;
}
#define SETTINGS_INSPECTABLE {settings_query,settings_add,settings_release,settings_get_iids,settings_class,settings_trust}
static HRESULT settings_get_interface(enum settings_interface which,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=&settings_interfaces[which];
    settings_add(*out);
    return S_OK;
}

static HRESULT WINAPI settings_current(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    UINT32 length=0;
    LONG error=GetCurrentPackageFullName(&length,NULL);
    if (error!=ERROR_INSUFFICIENT_BUFFER) return error ? HRESULT_FROM_WIN32(error) : E_UNEXPECTED;
    return settings_get_interface(settings_data,out);
}
static HRESULT WINAPI settings_local(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(settings_container,out);
}
static HRESULT WINAPI settings_values(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(settings_property_set,out);
}
static HRESULT WINAPI settings_name(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(L"LocalSettings",13,out);
}
static HRESULT WINAPI settings_locality(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=0; /* ApplicationDataLocality_Local */
    return S_OK;
}
static HRESULT WINAPI settings_unavailable(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI settings_version(IInspectable *self,UINT32 *version)
{
    if (!version) return E_POINTER;
    *version=0;
    return S_OK;
}
static HRESULT WINAPI settings_set_version(IInspectable *self,UINT32 version,IInspectable *handler,IInspectable **out)
{
    return settings_unavailable(self,out);
}
static HRESULT WINAPI settings_clear_locality(IInspectable *self,INT locality,IInspectable **out)
{
    return settings_unavailable(self,out);
}
static HRESULT WINAPI settings_add_changed(IInspectable *self,IInspectable *handler,INT64 *token)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI settings_remove_changed(IInspectable *self,INT64 token) { return E_NOTIMPL; }
static HRESULT WINAPI settings_signal_changed(IInspectable *self) { return E_NOTIMPL; }
static HRESULT WINAPI settings_quota(IInspectable *self,UINT64 *quota) { return E_NOTIMPL; }
static HRESULT WINAPI settings_create_container(IInspectable *self,HSTRING name,INT disposition,IInspectable **out)
{
    return settings_unavailable(self,out);
}
static HRESULT WINAPI settings_delete_container(IInspectable *self,HSTRING name) { return E_NOTIMPL; }

struct settings_entry {
    struct settings_entry *next;
    LONG refs;
    HSTRING key;
    IInspectable *value;
};

/* The C++/WinRT static factory cache accepts arbitrary inspectables. It has
 * process lifetime and must not expose or overwrite LocalSettings entries. */
static struct property_store {
    SRWLOCK lock;
    struct settings_entry *entries;
    UINT32 size;
} local_settings, static_factories, core_properties, view_properties, private_view_properties;

static struct property_store *property_store_for(IInspectable *self)
{
    if (self>=&settings_interfaces[private_view_set]) return &private_view_properties;
    if (self>=&settings_interfaces[view_property_set]) return &view_properties;
    if (self>=&settings_interfaces[core_property_set]) return &core_properties;
    return self>=&settings_interfaces[lifetime_map] ? &static_factories : &local_settings;
}

static void settings_entry_release(struct settings_entry *entry)
{
    if (!entry || InterlockedDecrement(&entry->refs)) return;
    WindowsDeleteString(entry->key);
    IInspectable_Release(entry->value);
    string_free(entry);
}

static struct settings_entry **settings_find(struct property_store *store,HSTRING key)
{
    struct settings_entry **entry=&store->entries;
    while (*entry) {
        INT32 order;
        if (SUCCEEDED(WindowsCompareStringOrdinal(key,(*entry)->key,&order)) && !order) break;
        entry=&(*entry)->next;
    }
    return entry;
}

static HRESULT WINAPI settings_lookup(IInspectable *self,HSTRING key,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct property_store *store=property_store_for(self);
    AcquireSRWLockShared(&store->lock);
    struct settings_entry *entry=*settings_find(store,key);
    if (entry) InterlockedIncrement(&entry->refs);
    ReleaseSRWLockShared(&store->lock);
    /* ApplicationDataContainerSettings consumers test the returned object
     * for null before unboxing an optional setting. */
    if (!entry) return store==&local_settings ? S_OK : E_BOUNDS;
    IInspectable_AddRef(entry->value);
    *out=entry->value;
    settings_entry_release(entry);
    return S_OK;
}
static HRESULT WINAPI settings_count(IInspectable *self,UINT32 *out)
{
    if (!out) return E_POINTER;
    struct property_store *store=property_store_for(self);
    AcquireSRWLockShared(&store->lock);
    *out=store->size;
    ReleaseSRWLockShared(&store->lock);
    return S_OK;
}
static HRESULT WINAPI settings_has_key(IInspectable *self,HSTRING key,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    struct property_store *store=property_store_for(self);
    AcquireSRWLockShared(&store->lock);
    *out=*settings_find(store,key)!=NULL;
    ReleaseSRWLockShared(&store->lock);
    return S_OK;
}
static HRESULT WINAPI settings_get_view(IInspectable *self,IInspectable **out)
{
    if (self==&settings_interfaces[private_view_map]) return settings_get_interface(private_view_view,out);
    if (self==&settings_interfaces[view_property_map]) return settings_get_interface(view_property_view,out);
    if (self==&settings_interfaces[core_property_map]) return settings_get_interface(core_property_view,out);
    return settings_get_interface(property_store_for(self)==&static_factories ? lifetime_view : settings_view,out);
}
static HRESULT WINAPI settings_split(IInspectable *self,IInspectable **left,IInspectable **right)
{
    if (!left || !right) return E_POINTER;
    *left=NULL;
    *right=NULL;
    return S_OK;
}
static HRESULT WINAPI settings_insert(IInspectable *self,HSTRING key,IInspectable *value,BOOLEAN *replaced)
{
    if (!replaced) return E_POINTER;
    *replaced=FALSE;
    if (!value) return E_INVALIDARG;
    if (property_store_for(self)==&local_settings) {
        IInspectable *property;
        if (WindowsGetStringLen(key)>255 ||
            FAILED(IInspectable_QueryInterface(value,&settings_value_iid,(void **)&property))) return E_INVALIDARG;
        IInspectable_Release(property);
    }
    struct settings_entry *entry=string_alloc(sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    HRESULT hr=WindowsDuplicateString(key,&entry->key);
    if (FAILED(hr)) {
        string_free(entry);
        return hr;
    }
    entry->value=value;
    entry->refs=1;
    IInspectable_AddRef(value);
    struct property_store *store=property_store_for(self);
    AcquireSRWLockExclusive(&store->lock);
    struct settings_entry **slot=settings_find(store,key),*old=*slot;
    *replaced=old!=NULL;
    entry->next=old ? old->next : NULL;
    *slot=entry;
    if (!old) ++store->size;
    ReleaseSRWLockExclusive(&store->lock);
    settings_entry_release(old);
    return S_OK;
}
static HRESULT WINAPI settings_remove(IInspectable *self,HSTRING key)
{
    struct property_store *store=property_store_for(self);
    AcquireSRWLockExclusive(&store->lock);
    struct settings_entry **slot=settings_find(store,key),*old=*slot;
    if (old) {
        *slot=old->next;
        --store->size;
    }
    ReleaseSRWLockExclusive(&store->lock);
    if (!old) return E_BOUNDS;
    settings_entry_release(old);
    return S_OK;
}
static HRESULT WINAPI settings_clear(IInspectable *self)
{
    struct property_store *store=property_store_for(self);
    AcquireSRWLockExclusive(&store->lock);
    struct settings_entry *entry=store->entries;
    store->entries=NULL;
    store->size=0;
    ReleaseSRWLockExclusive(&store->lock);
    while (entry) {
        struct settings_entry *next=entry->next;
        settings_entry_release(entry);
        entry=next;
    }
    return S_OK;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *activate)(IInspectable *,IInspectable **);
} settings_activation_methods={SETTINGS_INSPECTABLE,settings_unavailable};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *current)(IInspectable *,IInspectable **);
} settings_statics_methods={SETTINGS_INSPECTABLE,settings_current};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *version)(IInspectable *,UINT32 *);
    HRESULT (WINAPI *set_version)(IInspectable *,UINT32,IInspectable *,IInspectable **);
    HRESULT (WINAPI *clear_all)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *clear_locality)(IInspectable *,INT,IInspectable **);
    HRESULT (WINAPI *local_settings)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *roaming_settings)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *local_folder)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *roaming_folder)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *temporary_folder)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *add_changed)(IInspectable *,IInspectable *,INT64 *);
    HRESULT (WINAPI *remove_changed)(IInspectable *,INT64);
    HRESULT (WINAPI *signal_changed)(IInspectable *);
    HRESULT (WINAPI *quota)(IInspectable *,UINT64 *);
} settings_data_methods={SETTINGS_INSPECTABLE,settings_version,settings_set_version,
    settings_unavailable,settings_clear_locality,settings_local,settings_unavailable,settings_unavailable,
    settings_unavailable,settings_unavailable,settings_add_changed,settings_remove_changed,
    settings_signal_changed,settings_quota};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *name)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *locality)(IInspectable *,INT *);
    HRESULT (WINAPI *values)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *containers)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *create_container)(IInspectable *,HSTRING,INT,IInspectable **);
    HRESULT (WINAPI *delete_container)(IInspectable *,HSTRING);
} settings_container_methods={SETTINGS_INSPECTABLE,settings_name,settings_locality,settings_values,
    settings_unavailable,settings_create_container,settings_delete_container};
static const IInspectableVtbl settings_set_methods=SETTINGS_INSPECTABLE;
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *lookup)(IInspectable *,HSTRING,IInspectable **);
    HRESULT (WINAPI *size)(IInspectable *,UINT32 *);
    HRESULT (WINAPI *has_key)(IInspectable *,HSTRING,BOOLEAN *);
    HRESULT (WINAPI *get_view)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *insert)(IInspectable *,HSTRING,IInspectable *,BOOLEAN *);
    HRESULT (WINAPI *remove)(IInspectable *,HSTRING);
    HRESULT (WINAPI *clear)(IInspectable *);
} settings_map_methods={SETTINGS_INSPECTABLE,settings_lookup,settings_count,settings_has_key,
    settings_get_view,settings_insert,settings_remove,settings_clear};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *lookup)(IInspectable *,HSTRING,IInspectable **);
    HRESULT (WINAPI *size)(IInspectable *,UINT32 *);
    HRESULT (WINAPI *has_key)(IInspectable *,HSTRING,BOOLEAN *);
    HRESULT (WINAPI *split)(IInspectable *,IInspectable **,IInspectable **);
} settings_view_methods={SETTINGS_INSPECTABLE,settings_lookup,settings_count,settings_has_key,settings_split};
#undef SETTINGS_INSPECTABLE
static IInspectable settings_interfaces[settings_interface_count]={
    {&settings_activation_methods.base},{&settings_statics_methods.base},{&settings_data_methods.base},
    {&settings_container_methods.base},{&settings_set_methods},{&settings_map_methods.base},{&settings_view_methods.base},
    {&settings_map_methods.base},{&settings_view_methods.base},
    {&settings_set_methods},{&settings_map_methods.base},{&settings_view_methods.base},
    {&settings_set_methods},{&settings_map_methods.base},{&settings_view_methods.base},
    {&settings_set_methods},{&settings_map_methods.base},{&settings_view_methods.base}
};

static BOOL is_application_data(HSTRING id)
{
    UINT32 length;
    const WCHAR *name=WindowsGetStringRawBuffer(id,&length);
    if (length!=ARRAYSIZE(settings_data_name)-1) return FALSE;
    for (unsigned i=0;i<length;++i) if (name[i]!=settings_data_name[i]) return FALSE;
    return TRUE;
}
