/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Windows.Foundation.GuidHelper is a system class, independent of the
 * application package catalog. Its GUID source is Wine's CoCreateGuid. */
static const WCHAR guid_helper_name[]=L"Windows.Foundation.GuidHelper";
static const IID guid_helper_id={0x59c7966b,0xae52,0x5283,{0xad,0x7f,0xa1,0xb9,0xe9,0x67,0x8a,0xdd}};
static IActivationFactory guid_factory;
static IInspectable guid_statics;
static LONG guid_refs=1; /* Module-owned singleton, shared by both interfaces. */

static HRESULT WINAPI helper_query(IInspectable *self,REFIID iid,void **out)
{
    static const IID factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const IID inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (agile_same_guid(iid,&guid_helper_id)) *out=&guid_statics;
    else if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&agile_marker) ||
             agile_same_guid(iid,&inspectable) || agile_same_guid(iid,&factory)) *out=&guid_factory;
    else return E_NOINTERFACE;
    InterlockedIncrement(&guid_refs);
    return S_OK;
}

static ULONG WINAPI helper_add(IInspectable *self) { return InterlockedIncrement(&guid_refs); }
static ULONG WINAPI helper_release(IInspectable *self) { return InterlockedDecrement(&guid_refs); }
static HRESULT WINAPI helper_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(sizeof(IID));
    if (!*ids) return E_OUTOFMEMORY;
    **ids=guid_helper_id;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI helper_name(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(guid_helper_name,ARRAYSIZE(guid_helper_name)-1,out);
}
static HRESULT WINAPI helper_trust(IInspectable *self,TrustLevel *level)
{
    if (!level) return E_POINTER;
    *level=BaseTrust;
    return S_OK;
}
static HRESULT WINAPI helper_activate(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI helper_create(IInspectable *self,GUID *out)
{
    return out ? CoCreateGuid(out) : E_POINTER;
}
static HRESULT WINAPI helper_empty(IInspectable *self,GUID *out)
{
    if (!out) return E_POINTER;
    *out=(GUID){0};
    return S_OK;
}
static HRESULT WINAPI helper_equals(IInspectable *self,const GUID *a,const GUID *b,BOOLEAN *out)
{
    if (!a || !b || !out) return E_POINTER;
    *out=agile_same_guid(a,b);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *create)(IInspectable *,GUID *);
    HRESULT (WINAPI *empty)(IInspectable *,GUID *);
    HRESULT (WINAPI *equals)(IInspectable *,const GUID *,const GUID *,BOOLEAN *);
} helper_methods={{helper_query,helper_add,helper_release,helper_iids,helper_name,helper_trust},
                  helper_create,helper_empty,helper_equals};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *activate)(IInspectable *,IInspectable **);
} helper_factory_methods={{helper_query,helper_add,helper_release,helper_iids,helper_name,helper_trust},
                          helper_activate};
static IInspectable guid_statics={&helper_methods.base};
static IActivationFactory guid_factory={(const IActivationFactoryVtbl *)&helper_factory_methods};

static BOOL runtime_name_is(HSTRING id,const WCHAR *expected)
{
    UINT32 length;
    const WCHAR *name=WindowsGetStringRawBuffer(id,&length);
    for (unsigned i=0;i<length;++i) if (!expected[i] || name[i]!=expected[i]) return FALSE;
    return !expected[length];
}

static BOOL runtime_namespace_is(HSTRING id,const WCHAR *prefix)
{
    UINT32 length;
    const WCHAR *name=WindowsGetStringRawBuffer(id,&length);
    UINT32 i=0;
    while (prefix[i] && i<length && name[i]==prefix[i]) ++i;
    return !prefix[i] && i<length;
}
