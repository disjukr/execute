/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ICompositorDesktopInterop and DesktopWindowTarget are projections of
 * the device's existing HWND target. Present through the same DComp tree. */
static const IID desktop_target_id={0x6329d6ca,0x3366,0x490e,{0x9d,0xb3,0x25,0x31,0x29,0x29,0xac,0x51}};
static const IID composition_target_id={0xda5d6502,0x31dd,0x5bfe,{0xbd,0x07,0x99,0xf4,0xe5,0xbb,0x50,0x98}};
static const IID target_hwnd_id={0x35dbf59e,0xe3f9,0x45b0,{0x81,0xe7,0xfe,0x75,0xf4,0x14,0x5d,0xc9}};
static const IID target_backdrop_id={0x397dafe4,0xb6c2,0x5bb9,{0x95,0x1d,0xf5,0x70,0x7d,0xe8,0xb7,0xbc}};
struct desktop_target {
    composition_value value;
    composition_member interfaces[3];
    guest_compositor *owner;
    IUnknown *target;
    IInspectable *root;
    HWND hwnd;
    BOOLEAN top;
};
static HRESULT WINAPI desktop_target_close(composition_member *part)
{
    struct desktop_target *obj=(void *)part->owner;
    IUnknown *target=obj->target;
    if (!target) return S_OK;
    obj->target=NULL;
    IUnknown_Release(target);
    if (obj->root) IInspectable_Release(obj->root);
    IInspectable_Release(&obj->owner->main);
    return S_OK;
}
static void desktop_target_destroy(composition_value *value)
{ desktop_target_close(&value->primary); }
static HRESULT WINAPI desktop_target_top(composition_member *part,BOOLEAN *out)
{
    struct desktop_target *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (!obj->target) return RO_E_CLOSED;
    *out=obj->top;
    return S_OK;
}
static HRESULT WINAPI desktop_target_hwnd(composition_member *part,HWND *out)
{
    struct desktop_target *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (!obj->target) return RO_E_CLOSED;
    *out=obj->hwnd;
    return S_OK;
}
static HRESULT WINAPI desktop_target_root(composition_member *part,IInspectable **out)
{
    struct desktop_target *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    *out=NULL;
    if (!obj->target) return RO_E_CLOSED;
    if ((*out=obj->root)) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI desktop_target_set_root(composition_member *part,IInspectable *value)
{
    static const IID visual={0x4d93059d,0x097b,0x4651,{0x9a,0x60,0xf0,0xf2,0x51,0x16,0xe2,0xf3}};
    struct desktop_target *obj=(void *)part->owner;
    if (!obj->target) return RO_E_CLOSED;
    IUnknown *native=NULL;
    HRESULT hr=S_OK;
    if (value) hr=IInspectable_QueryInterface(value,&visual,(void **)&native);
    if (FAILED(hr)) return hr;
    HRESULT (WINAPI *set)(IUnknown *,IUnknown *)=(void *)((const void *const *)obj->target->lpVtbl)[3];
    hr=set(obj->target,native);
    if (native) IUnknown_Release(native);
    if (FAILED(hr)) return hr;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=obj->root;
    obj->root=value;
    /* Sites and targets are dispatcher-bound. Associate their shared
     * visual with the real child window for input and sizing. */
    for (struct composition_island *site=obj->owner->sites;site;site=site->next) {
        if (site->visual==value && value) site->hwnd=obj->hwnd;
        else if (site->visual==old && old && site->hwnd==obj->hwnd) site->hwnd=NULL;
    }
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI desktop_target_backdrop(composition_member *part,IInspectable *value,UINT slot)
{
    struct desktop_target *obj=(void *)part->owner;
    if (!obj->target) return RO_E_CLOSED;
    IUnknown *backdrop;
    HRESULT hr=IUnknown_QueryInterface(obj->target,&target_backdrop_id,(void **)&backdrop);
    if (FAILED(hr)) return hr;
    HRESULT (WINAPI *method)(IUnknown *,void *)=(void *)((const void *const *)backdrop->lpVtbl)[slot];
    hr=method(backdrop,value);
    IUnknown_Release(backdrop);
    return hr;
}
static HRESULT WINAPI desktop_target_get_brush(composition_member *part,IInspectable **out)
{ return desktop_target_backdrop(part,(void *)out,6); }
static HRESULT WINAPI desktop_target_set_brush(composition_member *part,IInspectable *value)
{ return desktop_target_backdrop(part,value,7); }
static const void *const desktop_target_methods[]={COMPOSITION_VALUE_METHODS,desktop_target_top};
static const void *const composition_target_methods[]={COMPOSITION_VALUE_METHODS,desktop_target_root,desktop_target_set_root};
static const void *const target_hwnd_methods[]={value_query,value_retain,value_drop,desktop_target_hwnd};
static const void *const target_backdrop_methods[]={COMPOSITION_VALUE_METHODS,desktop_target_get_brush,desktop_target_set_brush};
static const void *const target_close_methods[]={COMPOSITION_VALUE_METHODS,desktop_target_close};
static HRESULT WINAPI new_desktop_target(compositor_part *part,HWND hwnd,BOOL top,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    IUnknown *device=part->owner->controller,*target;
    HRESULT (WINAPI *create)(IUnknown *,HWND,BOOL,IUnknown **)=(void *)((const void *const *)device->lpVtbl)[6];
    HRESULT hr=create(device,hwnd,top,&target);
    if (FAILED(hr)) return hr;
    struct desktop_target *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.Desktop.DesktopWindowTarget",
                                               &desktop_target_id,desktop_target_methods,desktop_target_destroy);
    if (!obj) { IUnknown_Release(target); return E_OUTOFMEMORY; }
    obj->hwnd=hwnd;
    obj->top=!!top;
    obj->target=target;
    obj->owner=part->owner;
    IInspectable_AddRef(&obj->owner->main);
    obj->value.secondary=(composition_member){composition_target_methods,&obj->value,&composition_target_id};
    obj->value.extra=obj->interfaces;
    obj->value.extra_count=ARRAYSIZE(obj->interfaces);
    obj->interfaces[0]=(composition_member){target_hwnd_methods,&obj->value,&target_hwnd_id};
    obj->interfaces[1]=(composition_member){target_close_methods,&obj->value,&compositor_close_iid};
    obj->interfaces[2]=(composition_member){target_backdrop_methods,&obj->value,&target_backdrop_id};
    *out=(IInspectable *)obj;
    return S_OK;
}
static HRESULT WINAPI compositor_ensure_thread(compositor_part *part,DWORD tid)
{
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    return part->owner->tid==tid ? S_OK : RPC_E_WRONG_THREAD;
}
static const void *const compositor_desktop_methods[]={PART_UNKNOWN,new_desktop_target,compositor_ensure_thread};
