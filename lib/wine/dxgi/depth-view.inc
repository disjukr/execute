/* SPDX-License-Identifier: LGPL-2.1-or-later
 * D24S8 and render-target views share the resource, pin and private-data
 * lifetime rules. Each interface has its own SDK vtable and identity. */
static const ID3D11DepthStencilViewVtbl d3d_dsv_vtbl;
static struct fixture_target *dsv_impl(ID3D11DepthStencilView *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_target,depth);
}
static HRESULT WINAPI d3d_device_CreateDepthStencilView(ID3D11Device *iface,ID3D11Resource *resource,
        const D3D11_DEPTH_STENCIL_VIEW_DESC *desc,ID3D11DepthStencilView **out)
{
    if (out) *out=NULL;
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl) return E_INVALIDARG;
    struct browser_surface *surface=d3d_texture_impl((ID3D11Texture2D *)resource);
    if (surface->device!=d3d_device_impl(iface) || (surface->desc.Format!=DXGI_FORMAT_D24_UNORM_S8_UINT &&
        surface->desc.Format!=DXGI_FORMAT_D32_FLOAT && surface->desc.Format!=DXGI_FORMAT_D32_FLOAT_S8X24_UINT) ||
        ((!desc || !desc->Format) && surface->desc.Format!=surface->texture_desc.Format) ||
        !(surface->texture_desc.BindFlags&D3D11_BIND_DEPTH_STENCIL)) return E_INVALIDARG;
    const BOOL ms=surface->desc.SampleDesc.Count>1;
    if (desc && ((desc->Format && desc->Format!=surface->desc.Format) ||
        (desc->Flags&~(D3D11_DSV_READ_ONLY_DEPTH|D3D11_DSV_READ_ONLY_STENCIL)) ||
        desc->ViewDimension!=(ms ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D) ||
        (!ms && desc->Texture2D.MipSlice)))
        return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct fixture_target *view;
    HRESULT hr=create_target_view(surface,resource,&view);
    if (SUCCEEDED(hr)) {
        view->depth.lpVtbl=&d3d_dsv_vtbl;
        view->dsv_flags=desc ? desc->Flags : 0;
        D10_INIT(view->ten.depth,DepthStencilView);
        *out=&view->depth;
    }
    return hr;
}
static HRESULT WINAPI d3d_dsv_QueryInterface(ID3D11DepthStencilView *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    D10_QUERY(dsv_impl(iface)->ten.depth,DepthStencilView,View,iid,out);
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DepthStencilView) &&
        !IsEqualGUID(iid,&IID_ID3D11View) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild)) return E_NOINTERFACE;
    ID3D11DepthStencilView_AddRef(iface);
    *out=iface;
    return S_OK;
}
static ULONG WINAPI d3d_dsv_AddRef(ID3D11DepthStencilView *iface)
{ return d3d_target_AddRef(&dsv_impl(iface)->iface); }
static ULONG WINAPI d3d_dsv_Release(ID3D11DepthStencilView *iface)
{ return d3d_target_Release(&dsv_impl(iface)->iface); }
static void WINAPI d3d_dsv_GetDevice(ID3D11DepthStencilView *iface,ID3D11Device **out)
{ d3d_target_GetDevice(&dsv_impl(iface)->iface,out); }
static HRESULT WINAPI d3d_dsv_GetPrivateData(ID3D11DepthStencilView *iface,REFGUID key,UINT *size,void *data)
{ return d3d_target_GetPrivateData(&dsv_impl(iface)->iface,key,size,data); }
static HRESULT WINAPI d3d_dsv_SetPrivateData(ID3D11DepthStencilView *iface,REFGUID key,UINT size,const void *data)
{ return d3d_target_SetPrivateData(&dsv_impl(iface)->iface,key,size,data); }
static HRESULT WINAPI d3d_dsv_SetPrivateDataInterface(ID3D11DepthStencilView *iface,REFGUID key,const IUnknown *data)
{ return d3d_target_SetPrivateDataInterface(&dsv_impl(iface)->iface,key,data); }
static void WINAPI d3d_dsv_GetResource(ID3D11DepthStencilView *iface,ID3D11Resource **out)
{
    if (out) {
        *out=dsv_impl(iface)->resource;
        ID3D11Resource_AddRef(*out);
    }
}
static void WINAPI d3d_dsv_GetDesc(ID3D11DepthStencilView *iface,D3D11_DEPTH_STENCIL_VIEW_DESC *out)
{
    if (out) *out=(D3D11_DEPTH_STENCIL_VIEW_DESC){.Format=dsv_impl(iface)->surface->desc.Format,
        .Flags=dsv_impl(iface)->dsv_flags,
        .ViewDimension=dsv_impl(iface)->surface->desc.SampleDesc.Count>1 ?
            D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D};
}
static void WINAPI d3d_context_ClearDepthStencilView(ID3D11DeviceContext *iface,ID3D11DepthStencilView *view,
        UINT flags,FLOAT depth,UINT8 stencil)
{
    if (!view || view->lpVtbl!=&d3d_dsv_vtbl || !flags ||
        (flags&~(D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL))) return;
    struct browser_surface *surface=dsv_impl(view)->surface;
    if (surface->device!=d3d_context_impl(iface)->device || InterlockedCompareExchange(&surface->busy,2,0)) return;
    if (dsv_impl(view)->dsv_flags&D3D11_DSV_READ_ONLY_DEPTH) flags&=~D3D11_CLEAR_DEPTH;
    if (dsv_impl(view)->dsv_flags&D3D11_DSV_READ_ONLY_STENCIL) flags&=~D3D11_CLEAR_STENCIL;
    const BOOL no_stencil=surface->desc.Format==DXGI_FORMAT_D32_FLOAT;
    const BOOL fp=no_stencil || surface->desc.Format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    if (no_stencil) flags&=D3D11_CLEAR_DEPTH;
    if (!flags) { InterlockedExchange(&surface->busy,0); return; }
    union { FLOAT value; UINT bits; } z={!(depth>0.f) ? 0.f : depth>=1.f ? 1.f : depth};
    const UINT status=gfx_call((struct gfx_request){.command=GFX_CLEAR_DEPTH,.resource=surface->resource,
        .width=no_stencil ? flags : flags|((UINT)stencil<<8),.pitch=fp ? surface->desc.Format : 0,
        .height=fp ? z.bits : (UINT)((double)z.value*16777215.0+0.5)});
    InterlockedExchange(&surface->busy,0);
    if (status && status!=0xc0000008) d3d_fixture_unsupported();
}
