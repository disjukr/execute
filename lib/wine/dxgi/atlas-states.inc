/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Immutable D3D11 state for point-sampled, unblended composition draws. */
#define ATLAS_STATE(tag,Type,Desc) \
struct tag { ID3D11##Type iface; ID3D10##Type ten; LONG refs; ID3D11Device *device; \
    struct wined3d_private_store private_store; Desc desc; }; \
static struct tag *tag##_impl(ID3D11##Type *i) {return (void *)i;} \
static ULONG WINAPI tag##_add(ID3D11##Type *i) {return InterlockedIncrement(&tag##_impl(i)->refs);} \
static ULONG WINAPI tag##_release(ID3D11##Type *i) { \
    struct tag *s=tag##_impl(i); ULONG n=InterlockedDecrement(&s->refs); \
    if (!n) {wined3d_private_store_cleanup(&s->private_store); ID3D11Device_Release(s->device);heap_free(s);} \
    return n; } \
static HRESULT WINAPI tag##_query(ID3D11##Type *i,REFIID id,void **out) { \
    if (!out) return E_POINTER; \
    *out=NULL; \
    D10_QUERY(tag##_impl(i)->ten,Type,DeviceChild,id,out); \
    if (!IsEqualGUID(id,&IID_IUnknown) && !IsEqualGUID(id,&IID_ID3D11DeviceChild) && \
        !IsEqualGUID(id,&IID_ID3D11##Type)) return E_NOINTERFACE; \
    tag##_add(i); *out=i;return S_OK; } \
static void WINAPI tag##_device(ID3D11##Type *i,ID3D11Device **out) \
{ *out=tag##_impl(i)->device; ID3D11Device_AddRef(*out); } \
static void WINAPI tag##_desc(ID3D11##Type *i,Desc *out) {*out=tag##_impl(i)->desc;} \
D3D_PRIVATE_METHODS(tag,ID3D11##Type) \
static const ID3D11##Type##Vtbl tag##_vt={tag##_query,tag##_add,tag##_release,tag##_device, \
    tag##_GetPrivateData,tag##_SetPrivateData,tag##_SetPrivateDataInterface,tag##_desc}; \
static HRESULT WINAPI d3d_device_Create##Type(ID3D11Device *device,const Desc *desc,ID3D11##Type **out) { \
    if (out) *out=NULL; \
    if (!desc) return E_INVALIDARG; \
    if (!tag##_supports(desc)) return DXGI_ERROR_UNSUPPORTED; \
    if (!out) return S_FALSE; \
    struct tag *s=heap_alloc(sizeof(*s)); \
    if (!s) return E_OUTOFMEMORY; \
    D10_INIT(s->ten,Type); \
    s->iface.lpVtbl=&tag##_vt;s->refs=1;s->device=device;s->desc=*desc; \
    wined3d_private_store_init(&s->private_store);ID3D11Device_AddRef(device); \
    *out=&s->iface;return S_OK; }
static BOOL blend_factor(UINT factor)
{
    return (factor>=D3D11_BLEND_ZERO && factor<=D3D11_BLEND_SRC_ALPHA_SAT) ||
        (factor>=D3D11_BLEND_BLEND_FACTOR && factor<=D3D11_BLEND_INV_SRC1_ALPHA);
}
static BOOL blend_supports(const D3D11_BLEND_DESC *desc)
{
    for (UINT j=0;j<(desc->IndependentBlendEnable?8:1);j++) {
        const D3D11_RENDER_TARGET_BLEND_DESC *d=desc->RenderTarget+j;
        if (!d->BlendEnable) continue;
        if (!blend_factor(d->SrcBlend) || !blend_factor(d->DestBlend) ||
            !blend_factor(d->SrcBlendAlpha) || !blend_factor(d->DestBlendAlpha) ||
            d->BlendOp<D3D11_BLEND_OP_ADD || d->BlendOp>D3D11_BLEND_OP_MAX ||
            d->BlendOpAlpha<D3D11_BLEND_OP_ADD || d->BlendOpAlpha>D3D11_BLEND_OP_MAX) return FALSE;
    }
    return TRUE;
}
static BOOL sampler_supports(const D3D11_SAMPLER_DESC *d)
{
    return (d->Filter==D3D11_FILTER_MIN_MAG_MIP_POINT || d->Filter==D3D11_FILTER_MIN_MAG_MIP_LINEAR) && d->AddressU==D3D11_TEXTURE_ADDRESS_CLAMP &&
        d->AddressV==D3D11_TEXTURE_ADDRESS_CLAMP && d->AddressW==D3D11_TEXTURE_ADDRESS_CLAMP;
}
static BOOL raster_supports(const D3D11_RASTERIZER_DESC *d)
{ return d->FillMode==D3D11_FILL_SOLID && d->CullMode==D3D11_CULL_NONE && !d->MultisampleEnable; }
static BOOL depth_supports(const D3D11_DEPTH_STENCIL_DESC *d)
{
    if (d->DepthEnable && (d->DepthFunc<D3D11_COMPARISON_NEVER || d->DepthFunc>D3D11_COMPARISON_ALWAYS ||
        d->DepthWriteMask>D3D11_DEPTH_WRITE_MASK_ALL)) return FALSE;
    return !d->StencilEnable || (d->FrontFace.StencilFunc>=1 && d->FrontFace.StencilFunc<=8 &&
        d->BackFace.StencilFunc>=1 && d->BackFace.StencilFunc<=8);
}
ATLAS_STATE(blend,BlendState,D3D11_BLEND_DESC)
ATLAS_STATE(sampler,SamplerState,D3D11_SAMPLER_DESC)
ATLAS_STATE(raster,RasterizerState,D3D11_RASTERIZER_DESC)
ATLAS_STATE(depth,DepthStencilState,D3D11_DEPTH_STENCIL_DESC)
#undef ATLAS_STATE

static void WINAPI d3d_context_OMSetBlendState(ID3D11DeviceContext *i,ID3D11BlendState *state,
        const FLOAT factor[4],UINT mask)
{
    struct fixture_context *c=d3d_context_impl(i);
    if (state && (state->lpVtbl!=&blend_vt || blend_impl(state)->device!=&c->device->d3d_iface)) return;
    c->blend=state?blend_impl(state)->desc.RenderTarget[0]:(D3D11_RENDER_TARGET_BLEND_DESC){
        FALSE,D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_BLEND_ONE,
        D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_COLOR_WRITE_ENABLE_ALL};
    c->sample_mask=mask;
    for (UINT j=0;j<4;j++) c->blend_factor[j]=factor?factor[j]:1;
}
static void WINAPI d3d_context_PSSetSamplers(ID3D11DeviceContext *i,UINT start,UINT count,
        ID3D11SamplerState *const *states)
{
    if (start>=2 || !states) return;
    struct fixture_context *c=d3d_context_impl(i);
    for (UINT j=0;j<count && j+start<2;j++) {
        ID3D11SamplerState *s=states[j];
        if (s && (s->lpVtbl!=&sampler_vt || sampler_impl(s)->device!=&c->device->d3d_iface)) continue;
        if (j+start) c->linear_mask=s && sampler_impl(s)->desc.Filter==D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        else c->point_clamp=s && sampler_impl(s)->desc.Filter==D3D11_FILTER_MIN_MAG_MIP_POINT;
    }
}
static void WINAPI d3d_context_RSSetState(ID3D11DeviceContext *i,ID3D11RasterizerState *state)
{
    struct fixture_context *c=d3d_context_impl(i);
    if (!state || (state->lpVtbl==&raster_vt && raster_impl(state)->device==&c->device->d3d_iface))
    {
        c->raster_state=state ? raster_impl(state)->desc : (D3D11_RASTERIZER_DESC){0};
        c->scissoring=c->raster_state.ScissorEnable;
    }
}
static void WINAPI d3d_context_RSSetScissorRects(ID3D11DeviceContext *i,UINT count,const D3D11_RECT *r)
{
    if (!count || (count==1 && r)) d3d_context_impl(i)->scissor=count?*r:(D3D11_RECT){0};
}
static void WINAPI d3d_context_OMSetDepthStencilState(ID3D11DeviceContext *i,ID3D11DepthStencilState *state,UINT ref)
{
    struct fixture_context *c=d3d_context_impl(i);
    if (!state || (state->lpVtbl==&depth_vt && depth_impl(state)->device==&c->device->d3d_iface))
    {
        c->depth_state=state ? depth_impl(state)->desc : (D3D11_DEPTH_STENCIL_DESC){0};
        if (state && !c->depth_state.DepthEnable) c->depth_state.DepthFunc=D3D11_COMPARISON_ALWAYS;
        c->stencil_ref=ref;
    }
}
static void WINAPI d3d_context_PSSetShaderResources(ID3D11DeviceContext *i,UINT start,UINT count,
        ID3D11ShaderResourceView *const *views)
{
    if (!count || start>=2 || !views) return;
    if (count>1 && !start) d3d_context_PSSetShaderResources(i,1,1,views+1);
    struct fixture_context *c=d3d_context_impl(i);
    struct browser_surface *s=NULL;
    if (*views) {
        if ((*views)->lpVtbl!=&srv_vtbl) return;
        s=d3d_texture_impl((ID3D11Texture2D *)srv_impl(*views)->resource);
        if (s->device!=c->device) return;
    }
    wined3d_mutex_lock();
    if (s) ++s->pins;
    struct browser_surface **slot=start?&c->mask:&c->sampled;
    struct browser_surface *old=*slot;
    *slot=s;
    wined3d_mutex_unlock();
    if (old) surface_unpin(old);
}