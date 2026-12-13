/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct browser_factory {
    ID2D1Factory1 iface;
    LONG refs;
    ID2D1Multithread thread;
    IUnknown private_factory;
    BOOL multi;
    CRITICAL_SECTION lock;
};
struct drawing_device {
    ID2D1Device iface;
    LONG refs;
    ID2D1Factory1 *factory;
    IDXGIDevice *dxgi;
    IUnknown private_device;
    UINT64 budget,color_budget;
    UINT priority;
};
static const ID2D1Factory1Vtbl factory_vt;
/* SDK Device1 and Device2 slots following the Device base. */
static const GUID device1_id={0xd21768e1,0x23a4,0x4823,{0xa1,0x4b,0x7c,0x3e,0xba,0x85,0xd6,0x58}};
static const GUID device2_id={0xa44472e1,0x8dfb,0x4e60,{0x84,0x92,0x6e,0x28,0x61,0xc9,0xca,0x8b}};
static const GUID device3_id={0x852f2087,0x802c,0x4037,{0xab,0x60,0xff,0x2e,0x7e,0xe6,0xfc,0x01}};
static const GUID device4_id={0xd7bdb159,0x5683,0x4a46,{0xbc,0x9c,0x72,0xdc,0x72,0x0b,0x85,0x8b}};
static void WINAPI set_color_budget(ID2D1Device *i,UINT64 n) { ((struct drawing_device *)i)->color_budget=n; }
static UINT64 WINAPI get_color_budget(ID2D1Device *i) {return ((struct drawing_device *)i)->color_budget;}
struct drawing_table {
    ID2D1DeviceVtbl base;
    UINT (WINAPI *priority)(ID2D1Device *);
    void (WINAPI *set_priority)(ID2D1Device *,UINT);
    HRESULT (WINAPI *context1)(ID2D1Device *,UINT,void **);
    HRESULT (WINAPI *context2)(ID2D1Device *,UINT,void **);
    void (WINAPI *flush)(ID2D1Device *,ID2D1Bitmap *);
    HRESULT (WINAPI *dxgi)(ID2D1Device *,IDXGIDevice **);
    HRESULT (WINAPI *context3)(ID2D1Device *,UINT,void **);
    HRESULT (WINAPI *context4)(ID2D1Device *,UINT,void **);
    void (WINAPI *set_color)(ID2D1Device *,UINT64);
    UINT64 (WINAPI *get_color)(ID2D1Device *);
};
static const struct drawing_table drawing_vt;
static UINT WINAPI drawing_priority(ID2D1Device *i) { return ((struct drawing_device *)i)->priority; }
static void WINAPI set_drawing_priority(ID2D1Device *i,UINT p) { ((struct drawing_device *)i)->priority=p; }
static HRESULT WINAPI drawing_context(ID2D1Device *,D2D1_DEVICE_CONTEXT_OPTIONS,ID2D1DeviceContext **);
static HRESULT WINAPI newer_context(ID2D1Device *i,UINT opts,void **out)
{ return drawing_context(i,opts,(ID2D1DeviceContext **)out); }
static void WINAPI flush_drawing(ID2D1Device *i,ID2D1Bitmap *b) { /* Synchronous submission. */ }
static HRESULT WINAPI drawing_dxgi(ID2D1Device *i,IDXGIDevice **out)
{
    if (!out) return E_POINTER;
    *out=((struct drawing_device *)i)->dxgi;
    IDXGIDevice_AddRef(*out);
    return S_OK;
}
static const GUID private_factory_id={0x6f72c0a2,0x6db7,0x46e9,{0x9b,0x62,0xb5,0x8a,0x23,0xf4,0x92,0x8b}};
static HRESULT WINAPI factory_query(IUnknown *iface,REFIID iid,void **out)
{
    struct browser_factory *f=(void *)iface;
    if (!out) return E_POINTER;
    *out=NULL;
    if (equal(iid,&IID_IUnknown) || equal(iid,&IID_ID2D1Factory) || equal(iid,&IID_ID2D1Factory1)) *out=iface;
    else if (equal(iid,&private_factory_id)) *out=&f->private_factory;
    else if (equal(iid,&IID_ID2D1Multithread)) *out=&f->thread;
    else return E_NOINTERFACE;
    retain(iface);
    return S_OK;
}
static ULONG WINAPI factory_release(IUnknown *iface)
{
    struct browser_factory *f=(void *)iface;
    ULONG n=InterlockedDecrement(&f->refs);
    if (!n) dispose(f);
    return n;
}
/* DwmCoreI disables automatic offer/reclaim during startup. Our retained
 * CPU atlas buffers are resident until the surface is released. */
#define PRIVATE_OWNER(i) CONTAINING_RECORD(i,struct browser_factory,private_factory)
static HRESULT WINAPI private_factory_query(IUnknown *i,REFIID id,void **out)
{ return factory_query((IUnknown *)PRIVATE_OWNER(i),id,out); }
static ULONG WINAPI private_factory_add(IUnknown *i)
{ return retain((IUnknown *)PRIVATE_OWNER(i)); }
static ULONG WINAPI private_factory_release(IUnknown *i)
{ return factory_release((IUnknown *)PRIVATE_OWNER(i)); }
static HRESULT WINAPI drawing_create(ID2D1Factory1 *,IDXGIDevice *,ID2D1Device **);
static HRESULT WINAPI private_create(IUnknown *i,UINT flags,IDXGIDevice *dxgi,ID2D1Device **out)
{
    return drawing_create(&PRIVATE_OWNER(i)->iface,dxgi,out);
}
static void WINAPI control_offer(IUnknown *i,BOOL enable) {}
static HRESULT WINAPI private_unavailable(IUnknown *i,...) {return E_NOTIMPL;}
static const struct {
    IUnknownVtbl base;
    __typeof__(&private_unavailable) rectangles,combine,gradient;
    __typeof__(&control_offer) offer,fast_strokes,dpi_optimizations;
    __typeof__(&private_unavailable) reserved[6];
    __typeof__(&private_create) create;
    __typeof__(&private_unavailable) extra[5];
} private_factory_vt={
    {private_factory_query,private_factory_add,private_factory_release},
    private_unavailable,private_unavailable,private_unavailable,control_offer,control_offer,control_offer,
    {[0 ... 5]=private_unavailable},private_create,{[0 ... 4]=private_unavailable}
};
#define FACTORY_OWNER(i) CONTAINING_RECORD(i,struct browser_factory,thread)
static HRESULT WINAPI thread_query(IUnknown *i,REFIID iid,void **out)
{ return factory_query((IUnknown *)FACTORY_OWNER(i),iid,out); }
static ULONG WINAPI thread_add(IUnknown *i) { return retain((IUnknown *)FACTORY_OWNER(i)); }
static ULONG WINAPI thread_release(IUnknown *i) { return factory_release((IUnknown *)FACTORY_OWNER(i)); }
static BOOL WINAPI thread_multi(ID2D1Multithread *i) {return FACTORY_OWNER(i)->multi;}
static void WINAPI thread_enter(ID2D1Multithread *i)
{ if (thread_multi(i)) EnterCriticalSection(&FACTORY_OWNER(i)->lock); }
static void WINAPI thread_leave(ID2D1Multithread *i)
{ if (thread_multi(i)) LeaveCriticalSection(&FACTORY_OWNER(i)->lock); }
static ID2D1MultithreadVtbl thread_vt={{thread_query,thread_add,thread_release},thread_multi,thread_enter,thread_leave};
static void WINAPI desktop_dpi(ID2D1Factory *i,FLOAT *x,FLOAT *y)
{ if (x) *x=96; if (y) *y=96; }

HRESULT WINAPI D2D1CreateFactory(D2D1_FACTORY_TYPE type,REFIID iid,const D2D1_FACTORY_OPTIONS *options,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (type!=D2D1_FACTORY_TYPE_SINGLE_THREADED && type!=D2D1_FACTORY_TYPE_MULTI_THREADED) return E_INVALIDARG;
    struct browser_factory *f=allocate(sizeof(*f));
    if (!f) return E_OUTOFMEMORY;
    f->iface.lpVtbl=&factory_vt;
    f->thread.lpVtbl=&thread_vt;
    f->private_factory.lpVtbl=&private_factory_vt.base;
    f->multi=type==D2D1_FACTORY_TYPE_MULTI_THREADED;
    f->lock.LockCount=-1;
    f->refs=1;
    HRESULT hr=factory_query((IUnknown *)f,iid,out);
    factory_release((IUnknown *)f);
    return hr;
}
static const GUID private_device_id={0x46fdbfea,0x53f8,0x440c,{0xb9,0xe2,0x81,0xdf,0xec,0x61,0x2a,0x72}};
static HRESULT WINAPI drawing_query(IUnknown *,REFIID,void **);
static ULONG WINAPI drawing_release(IUnknown *);
static IUnknown *drawing_owner(IUnknown *i)
{ return (IUnknown *)CONTAINING_RECORD(i,struct drawing_device,private_device); }
static HRESULT WINAPI private_device_query(IUnknown *i,REFIID id,void **out)
{ return drawing_query(drawing_owner(i),id,out); }
static ULONG WINAPI private_device_add(IUnknown *i) {return retain(drawing_owner(i));}
static ULONG WINAPI private_device_release(IUnknown *i) {return drawing_release(drawing_owner(i));}
static const struct {
    IUnknownVtbl base;
    __typeof__(&private_unavailable) methods[11];
} private_device_vt={
    {private_device_query,private_device_add,private_device_release},
    {[0 ... 10]=private_unavailable}
};
static HRESULT WINAPI drawing_query(IUnknown *i,REFIID iid,void **out)
{
    if (out && equal(iid,&private_device_id)) {
        *out=&((struct drawing_device *)i)->private_device;
        retain(i);
        return S_OK;
    }
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Device) && !equal(iid,&device1_id) &&
        !equal(iid,&device2_id) && !equal(iid,&device3_id) && !equal(iid,&device4_id) && !equal(iid,&IID_ID2D1Resource)) {
        return E_NOINTERFACE;
    }
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI drawing_release(IUnknown *i)
{
    struct drawing_device *d=(void *)i;
    ULONG n=InterlockedDecrement(&d->refs);
    if (!n) {
        IDXGIDevice_Release(d->dxgi);
        IUnknown_Release((IUnknown *)d->factory);
        dispose(d);
    }
    return n;
}
static void WINAPI drawing_factory(ID2D1Resource *i,ID2D1Factory **out)
{
    *out=(ID2D1Factory *)((struct drawing_device *)i)->factory;
    IUnknown_AddRef((IUnknown *)*out);
}
static HRESULT WINAPI drawing_create(ID2D1Factory1 *i,IDXGIDevice *dxgi,ID2D1Device **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!dxgi) return E_INVALIDARG;
    struct drawing_device *d=allocate(sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->iface.lpVtbl=&drawing_vt.base;
    d->private_device.lpVtbl=&private_device_vt.base;
    d->refs=1;
    d->factory=i;
    d->dxgi=dxgi;
    IDXGIDevice_AddRef(dxgi);
    retain((IUnknown *)i);
    *out=&d->iface;
    return S_OK;
}
static HRESULT WINAPI drawing_context(ID2D1Device *i,D2D1_DEVICE_CONTEXT_OPTIONS options,ID2D1DeviceContext **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (options & ~D2D1_DEVICE_CONTEXT_OPTIONS_ENABLE_MULTITHREADED_OPTIMIZATIONS) return E_INVALIDARG;
    struct context *c=allocate(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->iface.lpVtbl=&context_vt.base;
    c->renderer.lpVtbl=&renderer_vt;
    c->device=i;
    retain((IUnknown *)i);
    c->refs=1;
    c->identity._11=c->identity._22=1;
    *out=&c->iface;
    return S_OK;
}
static void WINAPI set_budget(ID2D1Device *i,UINT64 n) { ((struct drawing_device *)i)->budget=n; }
static UINT64 WINAPI get_budget(ID2D1Device *i) { return ((struct drawing_device *)i)->budget; }
static void WINAPI clear_resources(ID2D1Device *i,UINT32 ms) { /* No device-local free list. */ }
