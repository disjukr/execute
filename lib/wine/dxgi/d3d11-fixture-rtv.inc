/*
 * Isolated D3D11 render-target view over the already owned WebGPU texture.
 * Shape and child/resource lifetime follow pinned Wine dlls/d3d11/view.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
struct fixture_target {
    ID3D11RenderTargetView iface;
#ifdef EXECUTE_ATLAS_DRAW
    ID3D11DepthStencilView depth;
    UINT dsv_flags;
    union { ID3D10RenderTargetView target; ID3D10DepthStencilView depth; } ten;
#endif
    struct browser_surface *surface;
    ID3D11Resource *resource;
    D3D11_RENDER_TARGET_VIEW_DESC desc;
    struct wined3d_private_store private_store;
    LONG refs;
#ifdef EXECUTE_D3D11_IO_FIXTURE
    struct fixture_target *next;
    UINT pins;
    UINT64 generation;
#endif
};
static struct fixture_target *d3d_target_impl(ID3D11RenderTargetView *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_target,iface);
}
static const ID3D11RenderTargetViewVtbl d3d_target_vtbl;
#ifdef EXECUTE_ATLAS_DRAW
/* Wine's view normalizer needs the backing texture's layer count. A
 * volume uses its full depth here, before applying the selected mip. */
static HRESULT get_resource_properties(ID3D11Resource *resource,D3D11_RESOURCE_DIMENSION *dimension,
        DXGI_FORMAT *format,UINT *mips,UINT *layers)
{
    if (!is_volume(resource)) return E_INVALIDARG;
    const D3D11_TEXTURE3D_DESC *d=&d3d_volume_impl((ID3D11Texture3D *)resource)->volume_desc;
    *dimension=D3D11_RESOURCE_DIMENSION_TEXTURE3D;
    *format=d->Format;
    if (mips) *mips=d->MipLevels;
    *layers=d->Depth;
    return S_OK;
}
#endif
#include "wine-d3d11-rtv.inc"
#ifdef EXECUTE_D3D11_IO_FIXTURE
static ULONG target_retain_locked(struct fixture_target *view)
{
    if (++view->refs==1) surface_retain_locked(view->surface);
    return view->refs;
}
static BOOL target_can_retire_locked(struct fixture_target *view)
{
    if (view->refs || view->pins) return FALSE;
    struct fixture_target **entry=&view->surface->device->target_views;
    while (*entry!=view) entry=&(*entry)->next;
    *entry=view->next;
    return TRUE;
}
static void target_destroy(struct fixture_target *view)
{
    wined3d_private_store_cleanup(&view->private_store);
    surface_unpin(view->surface);
    heap_free(view);
}
#endif

static ULONG WINAPI d3d_target_AddRef(ID3D11RenderTargetView *iface)
{
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=target_retain_locked(d3d_target_impl(iface));
    wined3d_mutex_unlock();
    return refs;
#else
    return InterlockedIncrement(&d3d_target_impl(iface)->refs);
#endif
}
static ULONG WINAPI d3d_target_Release(ID3D11RenderTargetView *iface)
{
    struct fixture_target *view=d3d_target_impl(iface);
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=--view->refs;
    ID3D11Resource *resource=refs ? NULL : view->resource;
    BOOL destroy=target_can_retire_locked(view);
    wined3d_mutex_unlock();
    if (destroy) target_destroy(view);
    if (resource) ID3D11Resource_Release(resource);
#else
    ULONG refs=InterlockedDecrement(&view->refs);
    if (!refs)
    {
        wined3d_private_store_cleanup(&view->private_store);
        ID3D11Resource_Release(view->resource);
        heap_free(view);
    }
#endif
    return refs;
}
static HRESULT WINAPI d3d_target_QueryInterface(ID3D11RenderTargetView *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (d3d_target_impl(iface)->desc.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)
        D10_QUERY(d3d_target_impl(iface)->ten.target,RenderTargetView,View,iid,out);
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11RenderTargetView) &&
        !IsEqualGUID(iid,&IID_ID3D11View) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild))
        return E_NOINTERFACE;
    *out=iface;
    ID3D11RenderTargetView_AddRef(iface);
    return S_OK;
}
static void WINAPI d3d_target_GetDevice(ID3D11RenderTargetView *iface,ID3D11Device **device)
{
    if (!device) d3d_fixture_unsupported();
    *device=&d3d_target_impl(iface)->surface->device->d3d_iface;
    ID3D11Device_AddRef(*device);
}
static HRESULT WINAPI d3d_target_GetPrivateData(ID3D11RenderTargetView *iface,REFGUID key,UINT *size,void *data)
{
    return key && size ? dxgi_get_private_data(&d3d_target_impl(iface)->private_store,key,size,data) : E_INVALIDARG;
}
static HRESULT WINAPI d3d_target_SetPrivateData(ID3D11RenderTargetView *iface,REFGUID key,UINT size,const void *data)
{
    return key ? dxgi_set_private_data(&d3d_target_impl(iface)->private_store,key,size,data) : E_INVALIDARG;
}
static HRESULT WINAPI d3d_target_SetPrivateDataInterface(ID3D11RenderTargetView *iface,REFGUID key,const IUnknown *data)
{
    return key ? dxgi_set_private_data_interface(&d3d_target_impl(iface)->private_store,key,data) : E_INVALIDARG;
}

static HRESULT create_target_view(struct browser_surface *surface,ID3D11Resource *resource,struct fixture_target **out)
{
    struct fixture_target *view=heap_alloc(sizeof(*view));
    if (!view) return E_OUTOFMEMORY;
    view->iface.lpVtbl=&d3d_target_vtbl;
    D10_INIT(view->ten.target,RenderTargetView);
#ifdef EXECUTE_ATLAS_DRAW
    view->depth.lpVtbl=NULL;
#endif
    view->surface=surface; /* same resource held below, transitively retaining its device */
    view->resource=resource;
    view->desc=(D3D11_RENDER_TARGET_VIEW_DESC){surface->desc.Format,
        surface->desc.SampleDesc.Count>1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D,{0}};
    view->refs=1;
    wined3d_private_store_init(&view->private_store);
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    if (surface->device->view_generation==UINT64_MAX)
    {
        wined3d_mutex_unlock();
        wined3d_private_store_cleanup(&view->private_store);
        heap_free(view);
        return E_OUTOFMEMORY;
    }
    view->generation=++surface->device->view_generation;
    view->pins=0;
    ++surface->pins;
    surface_retain_locked(surface);
    view->next=surface->device->target_views;
    surface->device->target_views=view;
    wined3d_mutex_unlock();
#else
    ID3D11Resource_AddRef(resource);
#endif
    *out=view;
    return S_OK;
}

static HRESULT WINAPI d3d_device_CreateRenderTargetView(ID3D11Device *iface,ID3D11Resource *resource,
        const D3D11_RENDER_TARGET_VIEW_DESC *desc,ID3D11RenderTargetView **out)
{
    if (out) *out=NULL;
#ifdef EXECUTE_ATLAS_DRAW
    if (is_volume(resource)) {
        struct browser_surface *s=d3d_volume_impl((ID3D11Texture3D *)resource);
        const D3D11_TEXTURE3D_DESC *d=&s->volume_desc;
        if (s->device!=d3d_device_impl(iface) || !(d->BindFlags&D3D11_BIND_RENDER_TARGET)) return E_INVALIDARG;
        D3D11_RENDER_TARGET_VIEW_DESC r;
        if (desc) {
            r=*desc;
            if (r.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE3D || r.Texture3D.MipSlice>=d->MipLevels ||
                FAILED(normalize_rtv_desc(&r,resource))) return E_INVALIDARG;
        } else if (FAILED(set_rtv_desc_from_resource(&r,resource))) return E_INVALIDARG;
        const UINT depth=volume_extent(d,r.Texture3D.MipSlice).back;
        if (r.Format!=d->Format || r.Texture3D.FirstWSlice>=depth || !r.Texture3D.WSize ||
            r.Texture3D.WSize>depth-r.Texture3D.FirstWSlice) return E_INVALIDARG;
        if (!out) return S_FALSE;
        struct fixture_target *view;
        HRESULT hr=create_target_view(s,resource,&view);
        if (SUCCEEDED(hr)) {
            view->desc=r;
            *out=&view->iface;
        }
        return hr;
    }
#endif
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl) return E_INVALIDARG;
    struct browser_surface *surface=d3d_texture_impl((ID3D11Texture2D *)resource);
    if (surface->device!=d3d_device_impl(iface) || !(surface->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET))
        return E_INVALIDARG;
    DXGI_FORMAT format=desc && desc->Format ? desc->Format : surface->texture_desc.Format;
    const BOOL ms=surface->desc.SampleDesc.Count>1;
    if (format!=surface->desc.Format || (desc && (desc->ViewDimension!=
            (ms ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D) ||
            (!ms && desc->Texture2D.MipSlice)))) return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct fixture_target *view;
    HRESULT hr=create_target_view(surface,resource,&view);
    if (SUCCEEDED(hr)) *out=&view->iface;
    return hr;
}

#ifdef EXECUTE_ATLAS_DRAW
#include "depth-view.inc"
#endif

static BOOL target_renderable(const struct fixture_target *view)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (view->desc.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE3D)
        return !!(view->surface->volume_desc.BindFlags&D3D11_BIND_RENDER_TARGET);
#endif
    return !!(view->surface->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET);
}

#ifdef EXECUTE_ATLAS_DRAW
static D3D11_BOX target_extent(const struct fixture_target *view)
{
    if (view->desc.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE3D)
        return volume_extent(&view->surface->volume_desc,view->desc.Texture3D.MipSlice);
    return (D3D11_BOX){0,0,0,view->surface->desc.Width,view->surface->desc.Height,1};
}
#endif

/* Clear and draw have no upload dimensions. A nonzero slice count in
 * height identifies a volume view, validated again by its owning broker. */
static void set_target_slices(struct gfx_request *request,const struct fixture_target *view)
{
    if (view->desc.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE3D) return;
    request->width=view->desc.Texture3D.FirstWSlice;
    request->height=view->desc.Texture3D.WSize;
    request->pitch=view->desc.Texture3D.MipSlice;
}

static void WINAPI d3d_context_ClearRenderTargetView(ID3D11DeviceContext *iface,ID3D11RenderTargetView *view,
        const FLOAT color[4])
{
    if (!view || view->lpVtbl!=&d3d_target_vtbl || !color) d3d_fixture_unsupported();
    struct fixture_target *target=d3d_target_impl(view);
    struct browser_surface *surface=target->surface;
    if (surface->device!=d3d_context_impl(iface)->device || !target_renderable(target)) d3d_fixture_unsupported();
    if (InterlockedCompareExchange(&surface->busy,2,0)) d3d_fixture_unsupported();
    struct gfx_request request={.command=GFX_CLEAR_TARGET,.resource=surface->resource,
        .bytes=16,.address=(UINT64)(UINT_PTR)color};
    set_target_slices(&request,target);
    const UINT status=gfx_call(request);
    if (!status) surface->uploaded=TRUE;
    InterlockedExchange(&surface->busy,0);
    if (status) d3d_fixture_unsupported();
}
