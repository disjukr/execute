/* Adapted from Wine windows.globalization/geographic_region.c.
 * Copyright 2021 Rémi Bernon for CodeWeavers
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const WCHAR region_class_name[]=L"Windows.Globalization.GeographicRegion";
static const IID region_iid={0x01e9a621,0x4a64,0x4ed9,{0x95,0x4f,0x9e,0xde,0xb0,0x7b,0xd9,0x03}};
static const IID region_factory_iid={0x53425270,0x77b4,0x426b,{0x85,0x9f,0x81,0xe1,0x9d,0x51,0x25,0x46}};
static const IID region_activation_iid={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID region_inspectable_iid={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static IInspectable region_activation,region_factory;
static LONG region_factory_refs=1;

struct region_instance {
    IInspectable iface;
    LONG refs;
};

static BOOL region_is_factory(IInspectable *self)
{
    return self==&region_activation || self==&region_factory;
}

static ULONG WINAPI region_add(IInspectable *self)
{
    if (region_is_factory(self)) return InterlockedIncrement(&region_factory_refs);
    return InterlockedIncrement(&((struct region_instance *)self)->refs);
}

static ULONG WINAPI region_release(IInspectable *self)
{
    if (region_is_factory(self)) return InterlockedDecrement(&region_factory_refs);
    ULONG refs=InterlockedDecrement(&((struct region_instance *)self)->refs);
    if (!refs) string_free(self);
    return refs;
}

static HRESULT WINAPI region_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    const BOOL factory=region_is_factory(self);
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&agile_marker) ||
        agile_same_guid(iid,&region_inspectable_iid))
        *out=factory ? &region_activation : self;
    else if (factory && agile_same_guid(iid,&region_activation_iid)) *out=&region_activation;
    else if (factory && agile_same_guid(iid,&region_factory_iid)) *out=&region_factory;
    else if (!factory && agile_same_guid(iid,&region_iid)) *out=self;
    else return E_NOINTERFACE;
    region_add(*out);
    return S_OK;
}

static HRESULT WINAPI region_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    const BOOL factory=region_is_factory(self);
    *ids=CoTaskMemAlloc(sizeof(IID)*(factory ? 2 : 1));
    if (!*ids) return E_OUTOFMEMORY;
    (*ids)[0]=factory ? region_activation_iid : region_iid;
    if (factory) (*ids)[1]=region_factory_iid;
    *count=factory ? 2 : 1;
    return S_OK;
}

static HRESULT WINAPI region_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(region_class_name,ARRAYSIZE(region_class_name)-1,out);
}

static HRESULT WINAPI region_trust(IInspectable *self,TrustLevel *trust)
{
    if (!trust) return E_POINTER;
    *trust=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI region_two_letters(IInspectable *self,HSTRING *out)
{
    WCHAR code[LOCALE_NAME_MAX_LENGTH];
    if (!out) return E_POINTER;
    *out=NULL;
    int length=GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT,LOCALE_SISO3166CTRYNAME,code,ARRAYSIZE(code));
    if (!length) return E_INVALIDARG;
    return WindowsCreateString(code,length-1,out);
}

static HRESULT WINAPI region_unsupported_string(IInspectable *self,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI region_unsupported_vector(IInspectable *self,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *code)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *two_letters)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *three_letters)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *three_digits)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *display_name)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *native_name)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *currencies)(IInspectable *,void **);
} region_methods={
    {region_query,region_add,region_release,region_iids,region_class,region_trust},
    region_unsupported_string,region_two_letters,region_unsupported_string,region_unsupported_string,
    region_unsupported_string,region_unsupported_string,region_unsupported_vector
};

static HRESULT WINAPI region_activate(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct region_instance *region=string_alloc(sizeof(*region));
    if (!region) return E_OUTOFMEMORY;
    region->iface.lpVtbl=&region_methods.base;
    region->refs=1;
    *out=&region->iface;
    return S_OK;
}

static HRESULT WINAPI region_create(IInspectable *self,HSTRING code,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *activate)(IInspectable *,IInspectable **);
} region_activation_methods={{region_query,region_add,region_release,region_iids,region_class,region_trust},
                            region_activate};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *create)(IInspectable *,HSTRING,IInspectable **);
} region_factory_methods={{region_query,region_add,region_release,region_iids,region_class,region_trust},
                         region_create};
static IInspectable region_activation={&region_activation_methods.base};
static IInspectable region_factory={&region_factory_methods.base};

static BOOL is_geographic_region(HSTRING id)
{
    UINT32 length;
    const WCHAR *name=WindowsGetStringRawBuffer(id,&length);
    if (length!=ARRAYSIZE(region_class_name)-1) return FALSE;
    for (unsigned i=0;i<length;++i) if (name[i]!=region_class_name[i]) return FALSE;
    return TRUE;
}
