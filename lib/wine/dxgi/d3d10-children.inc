/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Keep the same device, private data, bindings and ownership on both interfaces.
 * Conversions between embedded interfaces transfer the caller's reference. */
#include "wine-d3d10-children.inc"

static struct browser_device *d10_impl(ID3D10Device *i)
{ return CONTAINING_RECORD(i,struct browser_device,ten); }

#define D10_CHILD(T,owner,member10,member11) \
static ID3D11##T *as11_##T(ID3D10##T *i) \
{ return i ? &CONTAINING_RECORD(i,struct owner,member10)->member11 : NULL; } \
static ID3D10##T *as10_##T(ID3D11##T *i) \
{ return i ? &CONTAINING_RECORD(i,struct owner,member11)->member10 : NULL; } \
static HRESULT WINAPI d10_##T##_query(ID3D10##T *i,REFIID id,void **out) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->QueryInterface(p,id,out); } \
static ULONG WINAPI d10_##T##_add(ID3D10##T *i) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->AddRef(p); } \
static ULONG WINAPI d10_##T##_release(ID3D10##T *i) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->Release(p); } \
static void WINAPI d10_##T##_device(ID3D10##T *i,ID3D10Device **out) \
{ ID3D11##T *p=as11_##T(i); ID3D11Device *d; p->lpVtbl->GetDevice(p,&d); *out=&d3d_device_impl(d)->ten; } \
static HRESULT WINAPI d10_##T##_get(ID3D10##T *i,REFGUID id,UINT *size,void *data) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->GetPrivateData(p,id,size,data); } \
static HRESULT WINAPI d10_##T##_set(ID3D10##T *i,REFGUID id,UINT size,const void *data) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->SetPrivateData(p,id,size,data); } \
static HRESULT WINAPI d10_##T##_set_iface(ID3D10##T *i,REFGUID id,const IUnknown *value) \
{ ID3D11##T *p=as11_##T(i); return p->lpVtbl->SetPrivateDataInterface(p,id,value); }

#define D10_METHODS(T) d10_##T##_query,d10_##T##_add,d10_##T##_release,d10_##T##_device, \
    d10_##T##_get,d10_##T##_set,d10_##T##_set_iface

#define D10_SHADER(T,name) \
D10_CHILD(T,fixture_shader_child,ten.name,iface.name) \
static const ID3D10##T##Vtbl d10_##T##_vtbl={D10_METHODS(T)}
D10_SHADER(VertexShader,vs);
D10_SHADER(PixelShader,ps);
D10_SHADER(InputLayout,layout);

D10_CHILD(Buffer,fixture_buffer,ten,iface)
D10_CHILD(Texture2D,browser_surface,ten,texture_iface)
static ID3D11Resource *as11_resource(ID3D10Resource *i)
{
    if (!i) return NULL;
    if (i->lpVtbl==(const ID3D10ResourceVtbl *)&d10_Buffer_vtbl)
        return (ID3D11Resource *)as11_Buffer((ID3D10Buffer *)i);
    if (i->lpVtbl==(const ID3D10ResourceVtbl *)&d10_Texture2D_vtbl)
        return (ID3D11Resource *)as11_Texture2D((ID3D10Texture2D *)i);
    return NULL;
}

static HRESULT WINAPI d10_buffer_map(ID3D10Buffer *i,D3D10_MAP type,UINT flags,void **out)
{
    if (!out) return E_INVALIDARG;
    ID3D11Buffer *p=as11_Buffer(i);
    ID3D11Device *device=d3d_buffer_impl(p)->device;
    D3D11_MAPPED_SUBRESOURCE mapped;
    HRESULT hr=d3d_context_Map(&d3d_device_impl(device)->immediate.iface,(ID3D11Resource *)p,0,
            (D3D11_MAP)type,flags,&mapped);
    *out=SUCCEEDED(hr)?mapped.pData:NULL;
    return hr;
}
static void WINAPI d10_buffer_unmap(ID3D10Buffer *i)
{
    ID3D11Buffer *p=as11_Buffer(i);
    d3d_context_Unmap(&d3d_device_impl(d3d_buffer_impl(p)->device)->immediate.iface,(ID3D11Resource *)p,0);
}
static void WINAPI d10_buffer_desc(ID3D10Buffer *i,D3D10_BUFFER_DESC *out)
{
    D3D11_BUFFER_DESC d;
    d3d_buffer_GetDesc(as11_Buffer(i),&d);
    *out=(D3D10_BUFFER_DESC){d.ByteWidth,(D3D10_USAGE)d.Usage,d.BindFlags,d.CPUAccessFlags,
        d3d10_resource_misc_flags_from_d3d11_resource_misc_flags(d.MiscFlags)};
}
static const ID3D10BufferVtbl d10_Buffer_vtbl={
    D10_METHODS(Buffer),d3d10_buffer_GetType,d3d10_buffer_SetEvictionPriority,
    d3d10_buffer_GetEvictionPriority,d10_buffer_map,d10_buffer_unmap,d10_buffer_desc};

static HRESULT WINAPI d10_texture_map(ID3D10Texture2D *i,UINT index,D3D10_MAP type,UINT flags,D3D10_MAPPED_TEXTURE2D *out)
{
    if (!out) return E_INVALIDARG;
    ID3D11Texture2D *p=as11_Texture2D(i);
    D3D11_MAPPED_SUBRESOURCE mapped;
    HRESULT hr=d3d_context_Map(&d3d_texture_impl(p)->device->immediate.iface,(ID3D11Resource *)p,index,
            (D3D11_MAP)type,flags,&mapped);
    *out=SUCCEEDED(hr)?(D3D10_MAPPED_TEXTURE2D){mapped.pData,mapped.RowPitch}:(D3D10_MAPPED_TEXTURE2D){0};
    return hr;
}
static void WINAPI d10_texture_unmap(ID3D10Texture2D *i,UINT index)
{
    ID3D11Texture2D *p=as11_Texture2D(i);
    d3d_context_Unmap(&d3d_texture_impl(p)->device->immediate.iface,(ID3D11Resource *)p,index);
}
static void WINAPI d10_texture_desc(ID3D10Texture2D *i,D3D10_TEXTURE2D_DESC *out)
{
    D3D11_TEXTURE2D_DESC d;
    d3d_texture_GetDesc(as11_Texture2D(i),&d);
    _Static_assert(sizeof(d)==sizeof(*out),"texture descriptor ABI");
    memcpy(out,&d,sizeof(d));
    out->MiscFlags=d3d10_resource_misc_flags_from_d3d11_resource_misc_flags(d.MiscFlags);
}
static const ID3D10Texture2DVtbl d10_Texture2D_vtbl={
    D10_METHODS(Texture2D),d3d10_texture2d_GetType,d3d10_texture2d_SetEvictionPriority,
    d3d10_texture2d_GetEvictionPriority,d10_texture_map,d10_texture_unmap,d10_texture_desc};

#define D10_VIEW(T,member10,member11) \
D10_CHILD(T,fixture_target,member10,member11) \
static void WINAPI d10_##T##_resource(ID3D10##T *i,ID3D10Resource **out) \
{ \
    ID3D11##T *p=as11_##T(i); ID3D11Resource *r; \
    p->lpVtbl->GetResource(p,&r); \
    *out=(ID3D10Resource *)as10_Texture2D((ID3D11Texture2D *)r); \
}
D10_VIEW(RenderTargetView,ten.target,iface)
D10_VIEW(DepthStencilView,ten.depth,depth)
static void WINAPI d10_target_desc(ID3D10RenderTargetView *i,D3D10_RENDER_TARGET_VIEW_DESC *out)
{
    D3D11_RENDER_TARGET_VIEW_DESC d;
    d3d_target_GetDesc(as11_RenderTargetView(i),&d);
    _Static_assert(sizeof(d)==sizeof(*out),"render target descriptor ABI");
    memcpy(out,&d,sizeof(d));
}
static void WINAPI d10_depth_desc(ID3D10DepthStencilView *i,D3D10_DEPTH_STENCIL_VIEW_DESC *out)
{
    D3D11_DEPTH_STENCIL_VIEW_DESC d;
    d3d_dsv_GetDesc(as11_DepthStencilView(i),&d);
    *out=(D3D10_DEPTH_STENCIL_VIEW_DESC){.Format=d.Format,.ViewDimension=(D3D10_DSV_DIMENSION)d.ViewDimension,
        .Texture2D.MipSlice=d.Texture2D.MipSlice};
}
static const ID3D10RenderTargetViewVtbl d10_RenderTargetView_vtbl={
    D10_METHODS(RenderTargetView),d10_RenderTargetView_resource,d10_target_desc};
static const ID3D10DepthStencilViewVtbl d10_DepthStencilView_vtbl={
    D10_METHODS(DepthStencilView),d10_DepthStencilView_resource,d10_depth_desc};

#define D10_STATE(T,tag,Desc) \
D10_CHILD(T,tag,ten,iface) \
static void WINAPI d10_##T##_desc(ID3D10##T *i,D3D10_##Desc *out) \
{ D3D11_##Desc d; tag##_desc(as11_##T(i),&d); \
    _Static_assert(sizeof(d)==sizeof(*out),"state descriptor ABI"); memcpy(out,&d,sizeof(d)); } \
static const ID3D10##T##Vtbl d10_##T##_vtbl={D10_METHODS(T),d10_##T##_desc}
D10_STATE(RasterizerState,raster,RASTERIZER_DESC);
D10_STATE(DepthStencilState,depth,DEPTH_STENCIL_DESC);
D10_STATE(SamplerState,sampler,SAMPLER_DESC);
D10_CHILD(BlendState,blend,ten,iface)
static void WINAPI d10_blend_desc(ID3D10BlendState *i,D3D10_BLEND_DESC *out)
{
    const D3D11_BLEND_DESC *d=&blend_impl(as11_BlendState(i))->desc;
    const D3D11_RENDER_TARGET_BLEND_DESC *t=d->RenderTarget;
    *out=(D3D10_BLEND_DESC){.AlphaToCoverageEnable=d->AlphaToCoverageEnable,
        .SrcBlend=(D3D10_BLEND)t->SrcBlend,.DestBlend=(D3D10_BLEND)t->DestBlend,.BlendOp=(D3D10_BLEND_OP)t->BlendOp,
        .SrcBlendAlpha=(D3D10_BLEND)t->SrcBlendAlpha,.DestBlendAlpha=(D3D10_BLEND)t->DestBlendAlpha,
        .BlendOpAlpha=(D3D10_BLEND_OP)t->BlendOpAlpha};
    for (UINT j=0;j<8;j++) {
        out->BlendEnable[j]=t[j].BlendEnable;
        out->RenderTargetWriteMask[j]=t[j].RenderTargetWriteMask;
    }
}
static const ID3D10BlendStateVtbl d10_BlendState_vtbl={D10_METHODS(BlendState),d10_blend_desc};
#undef D10_STATE
#undef D10_VIEW
#undef D10_SHADER
#undef D10_CHILD
#undef D10_METHODS
