/* SPDX-License-Identifier: LGPL-2.1-or-later
 * IInteropCompositorPartner. The controller is the DComp device's IUnknown.
 * The WinRT projection delegates its public references to this controller.
 * Its initial private reference lasts until the device detaches it. */
static HRESULT WINAPI interop_clear(device_iface *iface)
{
    IUnknown *old=InterlockedExchangePointer((void **)&iface->owner->callback,NULL);
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT WINAPI interop_dirty(device_iface *iface)
{
    IUnknown *callback=iface->owner->callback;
    if (!callback) return S_OK;
    const void *const *methods=(const void *const *)callback->lpVtbl;
    HRESULT (WINAPI *notify)(IUnknown *)=(void *)methods[3];
    IUnknown_AddRef(callback);
    HRESULT hr=notify(callback);
    IUnknown_Release(callback);
    return hr;
}
static HRESULT WINAPI interop_transform(device_iface *iface,IUnknown *transform,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!transform || !iid) return E_INVALIDARG;
    if ((vtbl)transform->lpVtbl!=transform_methods) return IUnknown_QueryInterface(transform,iid,out);
    manipulation *m=(manipulation *)transform;
    if (!m->properties) {
        static const IID compositor={0xb403ca50,0x7f8c,0x4e83,{0x98,0x5f,0xcc,0x45,6,0,0x36,0xd8}};
        IUnknown *factory;
        HRESULT hr=device_query(iface,&compositor,(void **)&factory);
        if (FAILED(hr)) return hr;
        HRESULT (WINAPI *create)(IUnknown *,IUnknown **)=(void *)((vtbl)factory->lpVtbl)[18];
        hr=create(factory,&m->properties);
        IUnknown_Release(factory);
        if (FAILED(hr)) return hr;
        for (UINT i=0;i<4;i++) {
            hr=manipulation_update(m,i,m->values[i]);
            if (FAILED(hr)) {
                IUnknown_Release(m->properties);
                m->properties=NULL;
                return hr;
            }
        }
    }
    return IUnknown_QueryInterface(m->properties,iid,out);
}
static HRESULT WINAPI interop_close(device_iface *iface)
{
    static const IID closable={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
    IUnknown *close;
    HRESULT hr=device_query(iface,&closable,(void **)&close);
    if (FAILED(hr)) return hr;
    interop_clear(iface);
    const void *const *methods=(const void *const *)close->lpVtbl;
    HRESULT (WINAPI *invoke)(IUnknown *)=(void *)methods[6];
    hr=invoke(close);
    IUnknown_Release(close);
    return hr;
}
static const void *const interop_vt[]={
    device_query,device_addref,device_release,interop_dirty,interop_clear,interop_transform,interop_close
};

HRESULT WINAPI ExecuteCreateInteropCompositor(IUnknown *renderer,IUnknown *callback,IUnknown *projection,
                                              IUnknown **controller,REFIID iid,void **out,
                                              void (WINAPI *complete)(IUnknown *),resolve_paint_fn paint,
                                              resolve_outlines_fn outlines)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid || !controller || !projection) return E_INVALIDARG;
    device_iface *desktop;
    HRESULT hr=make_device(renderer,&desktop_iid,(void **)&desktop,TRUE);
    if (FAILED(hr)) return hr;
    device *d=desktop->owner;
    d->interop=(device_iface){interop_vt,d};
    if (callback) IUnknown_AddRef(callback);
    d->callback=callback;
    d->projection=projection;
    d->complete_batches=complete;
    d->resolve_paint=paint;
    d->resolve_outlines=outlines;
    d->controller=controller;
    *controller=(IUnknown *)&d->v1;
    hr=device_query(desktop,iid,out);
    if (FAILED(hr)) {
        *controller=NULL;
        d->projection=NULL;
    }
    device_release(desktop);
    return hr;
}
