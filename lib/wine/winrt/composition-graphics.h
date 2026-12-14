/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ICompositionGraphicsDevice and its Win32 rendering-device interface. */
static const IID graphics_device_id={0xfb22c6e1,0x80a2,0x4667,{0x99,0x36,0xdb,0xea,0xf6,0xee,0xfe,0x95}};
static const IID graphics_interop_id={0xa116ff71,0xf8bf,0x4c8a,{0x9c,0x98,0x70,0x77,0x9a,0x32,0xa9,0xc8}};
struct composition_graphics {
    IInspectable main;
    IUnknown interop;
    LONG refs;
    IInspectable *compositor;
    IUnknown *renderer;
    struct list replaced;
};
static HRESULT WINAPI graphics_query(IInspectable *self,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    struct composition_graphics *obj=(void *)self;
    if (agile_same_guid(id,&agile_unknown) || agile_same_guid(id,&property_inspectable) ||
        agile_same_guid(id,&graphics_device_id) || agile_same_guid(id,&agile_marker)) *out=self;
    else if (agile_same_guid(id,&graphics_interop_id)) *out=&obj->interop;
    else return E_NOINTERFACE;
    IInspectable_AddRef(self);
    return S_OK;
}
static ULONG WINAPI graphics_add(IInspectable *self)
{
    return InterlockedIncrement(&((struct composition_graphics *)self)->refs);
}
static ULONG WINAPI graphics_drop(IInspectable *self)
{
    struct composition_graphics *obj=(void *)self;
    ULONG n=InterlockedDecrement(&obj->refs);
    if (!n) {
        release_typed_handlers(&obj->replaced);
        IUnknown_Release(obj->renderer);
        IInspectable_Release(obj->compositor);
        string_free(obj);
    }
    return n;
}
static HRESULT WINAPI graphics_ids(IInspectable *self,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    if (!(*out=CoTaskMemAlloc(sizeof(IID)))) return E_OUTOFMEMORY;
    **out=graphics_device_id;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI graphics_name(IInspectable *self,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.UI.Composition.CompositionGraphicsDevice";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static HRESULT WINAPI graphics_surface(IInspectable *self,composition_point size,UINT format,UINT alpha,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI graphics_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&((struct composition_graphics *)self)->replaced,handler,token);
}
static HRESULT WINAPI graphics_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&((struct composition_graphics *)self)->replaced,&token);
}
static struct composition_graphics *graphics_owner(IUnknown *iface)
{
    return CONTAINING_RECORD(iface,struct composition_graphics,interop);
}
static HRESULT WINAPI rendering_query(IUnknown *self,REFIID id,void **out)
{ return graphics_query(&graphics_owner(self)->main,id,out); }
static ULONG WINAPI rendering_add(IUnknown *self) { return graphics_add(&graphics_owner(self)->main); }
static ULONG WINAPI rendering_drop(IUnknown *self) { return graphics_drop(&graphics_owner(self)->main); }
static HRESULT WINAPI rendering_get(IUnknown *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=graphics_owner(self)->renderer;
    IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT rendering_validate(IUnknown *device)
{
    static const IID d2d={0x47dd575d,0xac05,0x4cdd,{0x80,0x49,0x9b,0x02,0xcd,0x16,0xf4,0x4c}};
    static const IID dxgi={0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
    IUnknown *probe;
    if (!device) return E_INVALIDARG;
    if (FAILED(IUnknown_QueryInterface(device,&d2d,(void **)&probe)) &&
        FAILED(IUnknown_QueryInterface(device,&dxgi,(void **)&probe))) return E_NOINTERFACE;
    IUnknown_Release(probe);
    return S_OK;
}
static HRESULT WINAPI rendering_set(IUnknown *self,IUnknown *device)
{
    struct composition_graphics *obj=graphics_owner(self);
    HRESULT hr=rendering_validate(device);
    if (FAILED(hr)) return hr;
    if (obj->renderer==device) return S_OK;
    IUnknown_AddRef(device);
    IUnknown *old=obj->renderer;
    obj->renderer=device;
    IUnknown_Release(old);
    typed_event_handlers_notify(&obj->replaced,&obj->main,NULL);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    __typeof__(&graphics_surface) surface;
    __typeof__(&graphics_subscribe) add;
    __typeof__(&graphics_unsubscribe) remove;
} graphics_methods={{graphics_query,graphics_add,graphics_drop,graphics_ids,graphics_name,compositor_trust},
                    graphics_surface,graphics_subscribe,graphics_unsubscribe};
static const struct {
    IUnknownVtbl base;
    __typeof__(&rendering_get) get;
    __typeof__(&rendering_set) set;
} rendering_methods={{rendering_query,rendering_add,rendering_drop},rendering_get,rendering_set};
static HRESULT WINAPI create_graphics_device(struct compositor_part *part,IUnknown *renderer,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    IInspectable *compositor=&part->owner->main;
    if (compositor_closed(compositor)) return RO_E_CLOSED;
    HRESULT hr=rendering_validate(renderer);
    if (FAILED(hr)) return hr;
    struct composition_graphics *obj=string_alloc(sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->main.lpVtbl=&graphics_methods.base;
    obj->interop.lpVtbl=&rendering_methods.base;
    obj->refs=1;
    obj->compositor=compositor;
    IInspectable_AddRef(compositor);
    obj->renderer=renderer;
    IUnknown_AddRef(renderer);
    list_init(&obj->replaced);
    *out=&obj->main;
    return S_OK;
}
