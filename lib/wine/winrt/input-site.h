/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* FrameworkUdk obtains an InputSite from an existing guest input sink,
 * then asks the result for its IUnknown identity. */
static const WCHAR input_site_name[]=L"Windows.UI.Internal.Input.InputSite";
static const IID input_site_statics_iid={0x73f80911,0x7a51,0x5b0f,{0x90,0x6b,0xf6,0x40,0x2e,0xa6,0xc3,0xcb}};
static const IID input_sink_iid={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
static IInspectable input_site_factory;
struct guest_input_site {
    IInspectable iface;
    LONG refs;
    IUnknown *sink;
};

static ULONG WINAPI input_site_add(IInspectable *self)
{
    if (self==&input_site_factory) return 2;
    return InterlockedIncrement(&((struct guest_input_site *)self)->refs);
}
static ULONG WINAPI input_site_release(IInspectable *self)
{
    if (self==&input_site_factory) return 1;
    struct guest_input_site *site=(struct guest_input_site *)self;
    ULONG refs=InterlockedDecrement(&site->refs);
    if (!refs) {
        IUnknown_Release(site->sink);
        string_free(site);
    }
    return refs;
}
static HRESULT WINAPI input_site_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !(self==&input_site_factory && (agile_same_guid(iid,&input_site_statics_iid) ||
                                        agile_same_guid(iid,&agile_marker)))) return E_NOINTERFACE;
    *out=self;
    input_site_add(self);
    return S_OK;
}
static HRESULT WINAPI input_site_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    if (self==&input_site_factory) return dragdrop_copy_iids(&input_site_statics_iid,1,count,ids);
    *count=0;
    *ids=NULL;
    return S_OK;
}
static HRESULT WINAPI input_site_class(IInspectable *self,HSTRING *name)
{
    return WindowsCreateString(input_site_name,ARRAYSIZE(input_site_name)-1,name);
}
#define INPUT_SITE_BASE {input_site_query,input_site_add,input_site_release,input_site_iids,input_site_class,compositor_trust}
static const IInspectableVtbl input_site_vt=INPUT_SITE_BASE;
static HRESULT WINAPI input_site_for_sink(IInspectable *self,IUnknown *sink,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!sink) return E_INVALIDARG;
    IUnknown *retained=NULL;
    HRESULT hr=IUnknown_QueryInterface(sink,&input_sink_iid,(void **)&retained);
    if (FAILED(hr)) return hr;
    struct guest_input_site *site=string_alloc(sizeof(*site));
    if (!site) { IUnknown_Release(retained); return E_OUTOFMEMORY; }
    site->iface.lpVtbl=&input_site_vt;
    site->refs=1;
    site->sink=retained;
    *out=&site->iface;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *for_sink)(IInspectable *,IUnknown *,IInspectable **);
} input_site_factory_vt={INPUT_SITE_BASE,input_site_for_sink};
static IInspectable input_site_factory={&input_site_factory_vt.base};
#undef INPUT_SITE_BASE
