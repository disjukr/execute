/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct browser_factory {
    ID2D1Factory1 iface;
    LONG refs;
    ID2D1Multithread thread;
    BOOL multi;
    CRITICAL_SECTION lock;
};
struct drawing_device {
    ID2D1Device iface;
    LONG refs;
    ID2D1Factory1 *factory;
    IDXGIDevice *dxgi;
    UINT64 budget;
};
static const ID2D1Factory1Vtbl factory_vt;
static const ID2D1DeviceVtbl drawing_vt;
static HRESULT WINAPI factory_query(IUnknown *iface,REFIID iid,void **out)
{
    struct browser_factory *f=(void *)iface;
    if (!out) return E_POINTER;
    *out=NULL;
    if (equal(iid,&IID_IUnknown) || equal(iid,&IID_ID2D1Factory) || equal(iid,&IID_ID2D1Factory1)) *out=iface;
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
    f->multi=type==D2D1_FACTORY_TYPE_MULTI_THREADED;
    f->lock.LockCount=-1;
    f->refs=1;
    HRESULT hr=factory_query((IUnknown *)f,iid,out);
    factory_release((IUnknown *)f);
    return hr;
}
static HRESULT WINAPI drawing_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Device) && !equal(iid,&IID_ID2D1Resource))
        return E_NOINTERFACE;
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
    d->iface.lpVtbl=&drawing_vt;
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
    c->iface.lpVtbl=&context_vt;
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
