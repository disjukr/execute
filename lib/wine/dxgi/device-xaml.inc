/* SPDX-License-Identifier: LGPL-2.1-or-later
 * XAML uses a per-process priority hint independent of SetGPUThreadPriority.
 * WebGPU exposes a single ordered queue. Preserve hints on the owning device.
 */
static const GUID xaml_device_id={0xf898b024,0xb5c8,0x42cd,{0xa1,0x4f,0xac,0x5a,0xdb,0xf4,0xbe,0x22}};
static const GUID multithread_id={0x9b7e4e00,0x342c,0x4106,{0xa1,0x9f,0x4f,0x27,0x04,0xf6,0x89,0xf0}};
#define OWNER(field) CONTAINING_RECORD(iface,struct browser_device,field)
#define DEVICE_IDENTITY(field) \
static HRESULT WINAPI field##_query(IUnknown *iface,REFIID iid,void **out) \
{ return IDXGIDevice_QueryInterface(&OWNER(field)->iface,iid,out); } \
static ULONG WINAPI field##_add(IUnknown *iface) { return IDXGIDevice_AddRef(&OWNER(field)->iface); } \
static ULONG WINAPI field##_release(IUnknown *iface) { return IDXGIDevice_Release(&OWNER(field)->iface); }
DEVICE_IDENTITY(xaml)
DEVICE_IDENTITY(threading)
DEVICE_IDENTITY(partner)
#undef DEVICE_IDENTITY
static HRESULT WINAPI xaml_set(IUnknown *iface,INT value)
{
    InterlockedExchange(&OWNER(xaml)->priority,value);
    return S_OK;
}
static HRESULT WINAPI xaml_get(IUnknown *iface,INT *value)
{
    if (!value) return E_INVALIDARG;
    *value=InterlockedCompareExchange(&OWNER(xaml)->priority,0,0);
    return S_OK;
}
static const struct {
    IUnknownVtbl base;
    HRESULT (WINAPI *set)(IUnknown *,INT);
    HRESULT (WINAPI *get)(IUnknown *,INT *);
} xaml_table={{xaml_query,xaml_add,xaml_release},xaml_set,xaml_get};

static void WINAPI threading_enter(IUnknown *iface) { wined3d_mutex_lock(); }
static void WINAPI threading_leave(IUnknown *iface) { wined3d_mutex_unlock(); }
static BOOL WINAPI threading_set(IUnknown *iface,BOOL enable)
{ return InterlockedExchange(&OWNER(threading)->protected,!!enable); }
static BOOL WINAPI threading_get(IUnknown *iface)
{ return InterlockedCompareExchange(&OWNER(threading)->protected,0,0); }
static const struct {
    IUnknownVtbl base;
    void (WINAPI *enter)(IUnknown *);
    void (WINAPI *leave)(IUnknown *);
    BOOL (WINAPI *set)(IUnknown *,BOOL);
    BOOL (WINAPI *get)(IUnknown *);
} threading_table={{threading_query,threading_add,threading_release},threading_enter,threading_leave,threading_set,threading_get};
#include "device-partner.inc"
#undef OWNER

static HRESULT WINAPI latency_set(IDXGIDevice *iface,UINT n)
{
    if (n>16) return DXGI_ERROR_INVALID_CALL;
    InterlockedExchange(&device_impl(iface)->latency,n?n:3);
    return S_OK;
}
static HRESULT WINAPI latency_get(IDXGIDevice *iface,UINT *out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=InterlockedCompareExchange(&device_impl(iface)->latency,0,0);
    return S_OK;
}
static HRESULT WINAPI offer_resources(IDXGIDevice *iface,UINT n,IDXGIResource *const *items,DXGI_OFFER_RESOURCE_PRIORITY priority)
{ return DXGI_ERROR_UNSUPPORTED; }
static HRESULT WINAPI reclaim_resources(IDXGIDevice *iface,UINT n,IDXGIResource *const *items,BOOL *discarded)
{ return DXGI_ERROR_UNSUPPORTED; }
static HRESULT WINAPI enqueue_event(IDXGIDevice *iface,HANDLE event)
{
    if (!event) return E_INVALIDARG;
    /* The bridge waits for previously submitted GPU work before signaling. */
    UINT status=gfx_call((struct gfx_request){.command=GFX_WAIT});
    if (status) return bridge_status(status);
    return SetEvent(event) ? S_OK : E_INVALIDARG;
}

static void WINAPI trim_device(IDXGIDevice *i) { /* No pool of unbound textures. */ }
