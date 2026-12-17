/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Bound state keeps object identity via pins. Only application-visible
 * references retain the parent device, avoiding a cycle through the context. */
#define ATLAS_STATE(tag,Type,Desc) \
struct tag { ID3D11##Type iface; ID3D10##Type ten; UINT refs,pins; ID3D11Device *device; \
    struct wined3d_private_store private_store; Desc desc; }; \
static struct tag *tag##_impl(ID3D11##Type *i) {return (void *)i;} \
static void tag##_destroy(struct tag *s) { \
    wined3d_private_store_cleanup(&s->private_store); heap_free(s); } \
static ULONG WINAPI tag##_add(ID3D11##Type *i) { \
    struct tag *s=tag##_impl(i); wined3d_mutex_lock(); UINT n=++s->refs; \
    if (n==1) ID3D11Device_AddRef(s->device); \
    wined3d_mutex_unlock(); return n; } \
static ULONG WINAPI tag##_release(ID3D11##Type *i) { \
    struct tag *s=tag##_impl(i); ID3D11Device *device=s->device; \
    wined3d_mutex_lock(); UINT n=--s->refs; BOOL destroy=!n && !s->pins; wined3d_mutex_unlock(); \
    if (destroy) tag##_destroy(s); \
    if (!n) ID3D11Device_Release(device); \
    return n; } \
static void tag##_bind(struct tag **slot,ID3D11##Type *i) { \
    wined3d_mutex_lock(); struct tag *old=*slot; *slot=i ? tag##_impl(i) : NULL; \
    if (*slot) ++(*slot)->pins; \
    BOOL destroy=old && !--old->pins && !old->refs; wined3d_mutex_unlock(); \
    if (destroy) tag##_destroy(old); } \
static void tag##_get(struct tag **slot,ID3D11##Type **out) { \
    if (!out) return; \
    wined3d_mutex_lock(); *out=*slot ? &(*slot)->iface : NULL; \
    if (*out) tag##_add(*out); \
    wined3d_mutex_unlock(); } \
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
    s->iface.lpVtbl=&tag##_vt;s->refs=1;s->pins=0;s->device=device;s->desc=*desc; \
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
    return (!(d->Filter&~0x15u) || d->Filter==D3D11_FILTER_ANISOTROPIC) &&
        d->AddressU>=D3D11_TEXTURE_ADDRESS_WRAP && d->AddressU<=D3D11_TEXTURE_ADDRESS_CLAMP &&
        d->AddressV>=D3D11_TEXTURE_ADDRESS_WRAP && d->AddressV<=D3D11_TEXTURE_ADDRESS_CLAMP &&
        d->AddressW>=D3D11_TEXTURE_ADDRESS_WRAP && d->AddressW<=D3D11_TEXTURE_ADDRESS_CLAMP;
}
static BOOL raster_supports(const D3D11_RASTERIZER_DESC *d)
{
    /* The triangle pipeline carries culling and winding separately. A
     * single-sample render target is valid with MultisampleEnable set. */
    return d->FillMode==D3D11_FILL_SOLID &&
        d->CullMode>=D3D11_CULL_NONE && d->CullMode<=D3D11_CULL_BACK;
}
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
    blend_bind(&c->blend_object,state);
    c->blend=state?blend_impl(state)->desc.RenderTarget[0]:(D3D11_RENDER_TARGET_BLEND_DESC){
        FALSE,D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_BLEND_ONE,
        D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_COLOR_WRITE_ENABLE_ALL};
    c->sample_mask=mask;
    for (UINT j=0;j<4;j++) c->blend_factor[j]=factor?factor[j]:1;
}
static void set_samplers(struct fixture_context *c,UINT stage,UINT start,UINT count,
        ID3D11SamplerState *const *states)
{
    if (!states || start>=D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT ||
        count>D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT-start) return;
    for (UINT j=0;j<count;j++) {
        ID3D11SamplerState *s=states[j];
        if (s && (s->lpVtbl!=&sampler_vt || sampler_impl(s)->device!=&c->device->d3d_iface)) continue;
        sampler_bind(&c->samplers[stage][start+j],s);
        if (stage==STAGE_PS && start+j==1) c->linear_mask=s && sampler_impl(s)->desc.Filter==D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        if (stage==STAGE_PS && !start && !j) c->point_clamp=s && sampler_impl(s)->desc.Filter==D3D11_FILTER_MIN_MAG_MIP_POINT;
    }
}
static void WINAPI d3d_context_RSSetState(ID3D11DeviceContext *i,ID3D11RasterizerState *state)
{
    struct fixture_context *c=d3d_context_impl(i);
    if (!state || (state->lpVtbl==&raster_vt && raster_impl(state)->device==&c->device->d3d_iface))
    {
        raster_bind(&c->raster_object,state);
        c->raster_state=state ? raster_impl(state)->desc : (D3D11_RASTERIZER_DESC){0};
        c->scissoring=c->raster_state.ScissorEnable;
    }
}
static void WINAPI d3d_context_RSSetScissorRects(ID3D11DeviceContext *i,UINT count,const D3D11_RECT *r)
{
    if (!count || (count==1 && r)) {
        d3d_context_impl(i)->has_scissor=!!count;
        d3d_context_impl(i)->scissor=count?*r:(D3D11_RECT){0};
    }
}
static void WINAPI d3d_context_OMSetDepthStencilState(ID3D11DeviceContext *i,ID3D11DepthStencilState *state,UINT ref)
{
    struct fixture_context *c=d3d_context_impl(i);
    if (!state || (state->lpVtbl==&depth_vt && depth_impl(state)->device==&c->device->d3d_iface))
    {
        depth_bind(&c->depth_object,state);
        c->depth_state=state ? depth_impl(state)->desc : (D3D11_DEPTH_STENCIL_DESC){0};
        if (state && !c->depth_state.DepthEnable) c->depth_state.DepthFunc=D3D11_COMPARISON_ALWAYS;
        c->stencil_ref=ref;
    }
}
static void set_resources(struct fixture_context *c,UINT stage,UINT start,UINT count,
        ID3D11ShaderResourceView *const *views)
{
    if (!views || start>=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT ||
        count>D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT-start) return;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        const UINT slot=start+j;
        struct shader_view *prior=c->resources[stage][slot];
        if (views[j]==(prior ? &prior->iface : NULL)) continue;
        struct shader_view *view=NULL;
        struct browser_surface *s=NULL;
        if (views[j]) {
            if (views[j]->lpVtbl!=&srv_vtbl) continue;
            view=srv_impl(views[j]);
            s=d3d_texture_impl((ID3D11Texture2D *)view->resource);
            if (s->device!=c->device) continue;
            ++view->pins;
            ++s->pins;
        }
        c->resources[stage][slot]=view;
        if (stage==STAGE_PS && slot==0) c->sampled=s;
        if (stage==STAGE_PS && slot==1) c->mask=s;
        if (prior) {
            struct browser_surface *old=d3d_texture_impl((ID3D11Texture2D *)prior->resource);
            BOOL retire=!--prior->pins && !prior->refs;
            wined3d_mutex_unlock();
            if (retire) srv_destroy(prior);
            surface_unpin(old);
            wined3d_mutex_lock();
        }
    }
    wined3d_mutex_unlock();
}
static void WINAPI d3d_context_OMGetBlendState(ID3D11DeviceContext *i,ID3D11BlendState **out,FLOAT factor[4],UINT *mask)
{
    struct fixture_context *c=d3d_context_impl(i);
    blend_get(&c->blend_object,out);
    if (factor) for (UINT j=0;j<4;j++) factor[j]=c->blend_factor[j];
    if (mask) *mask=c->sample_mask;
}
static void WINAPI d3d_context_OMGetDepthStencilState(ID3D11DeviceContext *i,ID3D11DepthStencilState **out,UINT *ref)
{
    struct fixture_context *c=d3d_context_impl(i);
    depth_get(&c->depth_object,out);
    if (ref) *ref=c->stencil_ref;
}
static void WINAPI d3d_context_RSGetState(ID3D11DeviceContext *i,ID3D11RasterizerState **out)
{
    raster_get(&d3d_context_impl(i)->raster_object,out);
}
static void WINAPI d3d_context_RSGetScissorRects(ID3D11DeviceContext *i,UINT *count,D3D11_RECT *out)
{
    if (!count) return;
    struct fixture_context *c=d3d_context_impl(i);
    if (out && *count) *out=c->scissor;
    *count=c->has_scissor;
}
static void WINAPI d3d_context_RSGetViewports(ID3D11DeviceContext *i,UINT *count,D3D11_VIEWPORT *out)
{
    if (!count) return;
    struct fixture_context *c=d3d_context_impl(i);
    if (out && *count) *out=(D3D11_VIEWPORT){0,0,c->viewport_width,c->viewport_height,0,c->viewport_width ? 1 : 0};
    *count=!!c->viewport_width;
}
static void get_samplers(struct fixture_context *c,UINT stage,UINT start,UINT count,ID3D11SamplerState **out)
{
    if (!out || start>=D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT || count>D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT-start) return;
    for (UINT j=0;j<count;j++) sampler_get(&c->samplers[stage][start+j],out+j);
}
static void get_resources(struct fixture_context *c,UINT stage,UINT start,UINT count,
        ID3D11ShaderResourceView **out)
{
    if (!out || start>=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT ||
        count>D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT-start) return;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        struct shader_view *v=c->resources[stage][start+j];
        out[j]=v ? &v->iface : NULL;
        if (v) srv_add(out[j]);
    }
    wined3d_mutex_unlock();
}

/* Clearing an unused stage is valid even on a device without support for
 * creating a shader for it. Never accept a non-null shader on that path. */
#define UNBOUND_STAGE(stage,name) \
static void WINAPI d3d_context_##stage##SetShader(ID3D11DeviceContext *i,ID3D11##name##Shader *shader, \
        ID3D11ClassInstance *const *instances,UINT count) \
{ if (shader || count) d3d_fixture_unsupported(); } \
static void WINAPI d3d_context_##stage##GetShader(ID3D11DeviceContext *i,ID3D11##name##Shader **shader, \
        ID3D11ClassInstance **instances,UINT *count) \
{ if (shader) *shader=NULL; if (count) *count=0; }
UNBOUND_STAGE(GS,Geometry)
UNBOUND_STAGE(HS,Hull)
UNBOUND_STAGE(DS,Domain)
UNBOUND_STAGE(CS,Compute)
#undef UNBOUND_STAGE
