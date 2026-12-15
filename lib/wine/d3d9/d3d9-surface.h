/* SPDX-License-Identifier: LGPL-2.1-or-later
 * As in Wine, implicit D3D9 surfaces can have zero external references.
 * Keep their COM identities in the owning device and pin it on 0 -> 1. */
static ULONG WINAPI texture_AddRef(IDirect3DTexture9 *);
static ULONG WINAPI texture_Release(IDirect3DTexture9 *);
static HRESULT WINAPI texture_QueryInterface(IDirect3DTexture9 *,REFIID,void **);
static const IDirect3DSurface9Vtbl surface_vtbl;
static const IDirect3DSwapChain9Vtbl swap_vtbl;

static struct fixture_surface *surface_impl(IDirect3DSurface9 *iface)
{ return CONTAINING_RECORD(iface,struct fixture_surface,iface); }
static struct fixture_swap *swap_impl(IDirect3DSwapChain9 *iface)
{ return CONTAINING_RECORD(iface,struct fixture_swap,iface); }

static void bind_surfaces(struct fixture_device *device,const D3DPRESENT_PARAMETERS *p)
{
    device->swap.iface.lpVtbl=&swap_vtbl;
    device->swap.params=*p;
    if (!device->swap.params.hDeviceWindow) device->swap.params.hDeviceWindow=device->hwnd;
    device->swap.device=device;
    device->depth_bound=!!p->EnableAutoDepthStencil;
    for (UINT i=0;i<=p->BackBufferCount;i++) {
        BOOL depth=i==p->BackBufferCount;
        struct fixture_surface *s=depth ? &device->depth : &device->back[i];
        s->iface.lpVtbl=&surface_vtbl;
        s->device=device;
        s->desc=(D3DSURFACE_DESC){
            depth?p->AutoDepthStencilFormat:p->BackBufferFormat,D3DRTYPE_SURFACE,
            depth?D3DUSAGE_DEPTHSTENCIL:D3DUSAGE_RENDERTARGET,D3DPOOL_DEFAULT,
            p->MultiSampleType,p->MultiSampleQuality,p->BackBufferWidth,p->BackBufferHeight};
    }
}

static ULONG WINAPI surface_AddRef(IDirect3DSurface9 *iface)
{
    struct fixture_surface *s=surface_impl(iface);
    LONG refs=InterlockedIncrement(&s->refs);
    if (refs==1) {
        if (s->texture) texture_AddRef((IDirect3DTexture9 *)s->texture);
        else device_AddRef(&s->device->iface);
    }
    return refs;
}
static ULONG WINAPI surface_Release(IDirect3DSurface9 *iface)
{
    struct fixture_surface *s=surface_impl(iface);
    LONG refs=InterlockedDecrement(&s->refs);
    if (!refs) {
        if (s->texture) texture_Release((IDirect3DTexture9 *)s->texture);
        else device_Release(&s->device->iface);
    }
    return refs;
}
static HRESULT WINAPI surface_QueryInterface(IDirect3DSurface9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DResource9) &&
        !equal_guid(iid,&IID_IDirect3DSurface9)) return E_NOINTERFACE;
    *out=iface;
    surface_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI surface_GetDevice(IDirect3DSurface9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&surface_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI surface_GetContainer(IDirect3DSurface9 *iface,REFIID iid,void **out)
{
    struct fixture_surface *s=surface_impl(iface);
    if (s->texture) return texture_QueryInterface((IDirect3DTexture9 *)s->texture,iid,out);
    if (s==&s->device->depth) return device_QueryInterface(&s->device->iface,iid,out);
    return IDirect3DSwapChain9_QueryInterface(&s->device->swap.iface,iid,out);
}
static D3DRESOURCETYPE WINAPI surface_GetType(IDirect3DSurface9 *iface)
{ return D3DRTYPE_SURFACE; }
static HRESULT WINAPI surface_GetDesc(IDirect3DSurface9 *iface,D3DSURFACE_DESC *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=surface_impl(iface)->desc;
    return D3D_OK;
}

static ULONG WINAPI swap_AddRef(IDirect3DSwapChain9 *iface)
{
    struct fixture_swap *chain=swap_impl(iface);
    LONG refs=InterlockedIncrement(&chain->refs);
    if (refs==1) device_AddRef(&chain->device->iface);
    return refs;
}
static ULONG WINAPI swap_Release(IDirect3DSwapChain9 *iface)
{
    struct fixture_swap *chain=swap_impl(iface);
    LONG refs=InterlockedDecrement(&chain->refs);
    if (!refs) device_Release(&chain->device->iface);
    return refs;
}
static HRESULT WINAPI swap_QueryInterface(IDirect3DSwapChain9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DSwapChain9)) return E_NOINTERFACE;
    *out=iface;
    swap_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI swap_GetDevice(IDirect3DSwapChain9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&swap_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI swap_GetPresentParameters(IDirect3DSwapChain9 *iface,D3DPRESENT_PARAMETERS *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=swap_impl(iface)->params;
    return D3D_OK;
}
static HRESULT WINAPI swap_GetBackBuffer(IDirect3DSwapChain9 *iface,UINT index,D3DBACKBUFFER_TYPE type,
        IDirect3DSurface9 **out)
{
    struct fixture_swap *chain=swap_impl(iface);
    if (!out || index>=chain->params.BackBufferCount || type!=D3DBACKBUFFER_TYPE_MONO)
        return D3DERR_INVALIDCALL;
    *out=&chain->device->back[index].iface;
    surface_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI swap_GetDisplayMode(IDirect3DSwapChain9 *iface,D3DDISPLAYMODE *out)
{ return device_GetDisplayMode(&swap_impl(iface)->device->iface,0,out); }
static HRESULT WINAPI swap_Present(IDirect3DSwapChain9 *iface,const RECT *source,const RECT *dest,
        HWND override,const RGNDATA *dirty,DWORD flags)
{
    if (flags) return D3DERR_INVALIDCALL;
    return IDirect3DDevice9_Present(&swap_impl(iface)->device->iface,source,dest,override,dirty);
}

static UINT WINAPI device_GetNumberOfSwapChains(IDirect3DDevice9 *iface) { return 1; }
static HRESULT WINAPI device_GetSwapChain(IDirect3DDevice9 *iface,UINT index,IDirect3DSwapChain9 **out)
{
    if (!out || index) return D3DERR_INVALIDCALL;
    *out=&device_impl(iface)->swap.iface;
    swap_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI device_GetBackBuffer(IDirect3DDevice9 *iface,UINT chain,UINT index,
        D3DBACKBUFFER_TYPE type,IDirect3DSurface9 **out)
{
    if (chain) return D3DERR_INVALIDCALL;
    return swap_GetBackBuffer(&device_impl(iface)->swap.iface,index,type,out);
}
static HRESULT WINAPI device_GetRenderTarget(IDirect3DDevice9 *iface,DWORD index,IDirect3DSurface9 **out)
{
    if (index) return D3DERR_INVALIDCALL;
    return device_GetBackBuffer(iface,0,0,D3DBACKBUFFER_TYPE_MONO,out);
}
static HRESULT WINAPI device_SetRenderTarget(IDirect3DDevice9 *iface,DWORD index,IDirect3DSurface9 *target)
{
    struct fixture_device *dev=device_impl(iface);
    if (index || target!=&dev->back[0].iface) return D3DERR_INVALIDCALL;
    D3DVIEWPORT9 viewport={0,0,dev->target_width,dev->target_height,0,1};
    return IDirect3DDevice9_SetViewport(iface,&viewport);
}
static HRESULT WINAPI device_GetDepthStencilSurface(IDirect3DDevice9 *iface,IDirect3DSurface9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    struct fixture_device *dev=device_impl(iface);
    *out=dev->depth_bound ? &dev->depth.iface : NULL;
    if (!*out) return D3DERR_NOTFOUND;
    surface_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI device_SetDepthStencilSurface(IDirect3DDevice9 *iface,IDirect3DSurface9 *depth)
{
    struct fixture_device *dev=device_impl(iface);
    if (depth && (!dev->auto_depth || depth!=&dev->depth.iface)) return D3DERR_INVALIDCALL;
    dev->depth_bound=!!depth;
    return D3D_OK;
}
