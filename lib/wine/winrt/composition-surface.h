/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The composition surface is a live reference, not a snapshot of one draw. */
static const IID winrt_surface_id={0x1527540d,0x42c7,0x47a6,{0xa4,8,0x66,0x8f,0x79,0xa9,0x0d,0xfb}};
static const IID native_surface_id={0xbb8a4953,0x2c99,0x4f5a,{0x96,0xf5,0x48,0x19,2,0x7f,0xa3,0xac}};
struct winrt_surface {
    IInspectable iface;
    LONG refs;
    IUnknown *native;
};
static ULONG WINAPI winrt_surface_add(IInspectable *self)
{ return InterlockedIncrement(&((struct winrt_surface *)self)->refs); }
static ULONG WINAPI winrt_surface_drop(IInspectable *self)
{
    struct winrt_surface *surface=(void *)self;
    ULONG n=InterlockedDecrement(&surface->refs);
    if (!n) {
        IUnknown_Release(surface->native);
        string_free(surface);
    }
    return n;
}
static HRESULT WINAPI winrt_surface_query(IInspectable *self,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (!agile_same_guid(id,&agile_unknown) && !agile_same_guid(id,&property_inspectable) &&
        !agile_same_guid(id,&agile_marker) && !agile_same_guid(id,&winrt_surface_id)) return E_NOINTERFACE;
    winrt_surface_add(self);
    *out=self;
    return S_OK;
}
static HRESULT WINAPI winrt_surface_ids(IInspectable *self,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    if (!(*out=CoTaskMemAlloc(sizeof(IID)))) return E_OUTOFMEMORY;
    **out=winrt_surface_id;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI winrt_surface_class(IInspectable *self,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.UI.Composition.CompositionSurface";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static const IInspectableVtbl winrt_surface_methods={winrt_surface_query,winrt_surface_add,
    winrt_surface_drop,winrt_surface_ids,winrt_surface_class,compositor_trust};
static HRESULT WINAPI surface_from_dcomp(struct compositor_part *part,IUnknown *source,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!source) return E_INVALIDARG;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    IUnknown *native;
    HRESULT hr=IUnknown_QueryInterface(source,&native_surface_id,(void **)&native);
    if (FAILED(hr)) return hr;
    struct winrt_surface *surface=string_alloc(sizeof(*surface));
    if (!surface) { IUnknown_Release(native); return E_OUTOFMEMORY; }
    surface->iface.lpVtbl=&winrt_surface_methods;
    surface->refs=1;
    surface->native=native;
    *out=&surface->iface;
    return S_OK;
}
