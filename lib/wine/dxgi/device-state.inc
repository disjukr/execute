/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct context_state {
    ID3DDeviceContextState iface;
    LONG refs;
    ID3D11Device *device;
    struct fixture_context saved;
    struct wined3d_private_store private_store;
};
static struct context_state *state_impl(ID3DDeviceContextState *i) {return (struct context_state *)i;}
static HRESULT WINAPI state_query(ID3DDeviceContextState *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild) &&
            !IsEqualGUID(iid,&IID_ID3DDeviceContextState)) return E_NOINTERFACE;
    *out=i;
    InterlockedIncrement(&state_impl(i)->refs);
    return S_OK;
}
static ULONG WINAPI state_add(ID3DDeviceContextState *i) {return InterlockedIncrement(&state_impl(i)->refs);}
static ULONG WINAPI state_release(ID3DDeviceContextState *i)
{
    struct context_state *s=state_impl(i);
    ULONG n=InterlockedDecrement(&s->refs);
    if (!n) {
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
        clear_bound_shaders(&s->saved);
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
        clear_bound_io(&s->saved);
#endif
        wined3d_private_store_cleanup(&s->private_store);
        ID3D11Device_Release(s->device);
        heap_free(s);
    }
    return n;
}
static void WINAPI state_device(ID3DDeviceContextState *i,ID3D11Device **out)
{ *out=state_impl(i)->device; ID3D11Device_AddRef(*out); }
D3D_PRIVATE_METHODS(state,ID3DDeviceContextState)
static const ID3DDeviceContextStateVtbl state_vtbl={
    state_query,state_add,state_release,state_device,state_GetPrivateData,state_SetPrivateData,state_SetPrivateDataInterface
};
static HRESULT WINAPI d3d_device_CreateDeviceContextState(ID3D11Device1 *iface,UINT flags,
        const D3D_FEATURE_LEVEL *levels,UINT count,UINT sdk,REFIID iid,D3D_FEATURE_LEVEL *chosen,
        ID3DDeviceContextState **out)
{
    if (out) *out=NULL;
    if (!out || !levels || !count || sdk!=D3D11_SDK_VERSION || (flags&~1u)) return E_INVALIDARG;
    if (!IsEqualGUID(iid,&IID_ID3D11Device) && !IsEqualGUID(iid,&IID_ID3D11Device1)) return E_NOINTERFACE;
    UINT j=0;
    D3D_FEATURE_LEVEL level=d3d_device_GetFeatureLevel((ID3D11Device *)iface);
    while (j<count && levels[j]!=level) ++j;
    if (j==count) return DXGI_ERROR_UNSUPPORTED;
    struct context_state *s=heap_alloc(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    memset(s,0,sizeof(*s));
    s->saved.device=d3d_device_impl((ID3D11Device *)iface);
    s->iface.lpVtbl=&state_vtbl;
    s->refs=1;
    s->device=(ID3D11Device *)iface;
    ID3D11Device_AddRef(s->device);
    wined3d_private_store_init(&s->private_store);
    if (chosen) *chosen=levels[j];
    *out=&s->iface;
    return S_OK;
}
static void WINAPI d3d_device_GetImmediateContext1(ID3D11Device1 *iface,ID3D11DeviceContext1 **out)
{ d3d_device_GetImmediateContext((ID3D11Device *)iface,(ID3D11DeviceContext **)out); }
static HRESULT WINAPI d3d_device_CheckFormatSupport(ID3D11Device *i,DXGI_FORMAT format,UINT *support)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (format==DXGI_FORMAT_NV12 && support) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_DECODER_OUTPUT|
            D3D11_FORMAT_SUPPORT_CPU_LOCKABLE|D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT|
            D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|D3D11_FORMAT_SUPPORT_SHADER_LOAD;
        return S_OK;
    }
#endif
    if (!support) return E_INVALIDARG;
    *support=0;
#ifdef EXECUTE_ATLAS_DRAW
    if (format==DXGI_FORMAT_P010 || format==DXGI_FORMAT_YUY2 || format==DXGI_FORMAT_P016) return S_OK;
    if (format==DXGI_FORMAT_D24_UNORM_S8_UINT || format==DXGI_FORMAT_D32_FLOAT ||
        format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_DEPTH_STENCIL|
            D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET;
        return S_OK;
    }
    if (format==DXGI_FORMAT_R24G8_TYPELESS || format==DXGI_FORMAT_R32_TYPELESS ||
        format==DXGI_FORMAT_R32G8X24_TYPELESS) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D;
        return S_OK;
    }
    if (format==DXGI_FORMAT_R8_UNORM || format==DXGI_FORMAT_R8G8_UNORM || format==DXGI_FORMAT_R16_FLOAT ||
        format==DXGI_FORMAT_R16G16_FLOAT || format==DXGI_FORMAT_R16G16B16A16_FLOAT) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE3D|D3D11_FORMAT_SUPPORT_MIP|
            D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|D3D11_FORMAT_SUPPORT_SHADER_LOAD|
            D3D11_FORMAT_SUPPORT_RENDER_TARGET|D3D11_FORMAT_SUPPORT_BLENDABLE|D3D11_FORMAT_SUPPORT_MIP_AUTOGEN;
        return S_OK;
    }
    if (bc_block_size(format) || srgb_color(format)) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_TEXTURE3D | D3D11_FORMAT_SUPPORT_TEXTURECUBE |
            D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_MIP;
        return S_OK;
    }
    if (format==DXGI_FORMAT_BC1_TYPELESS || format==DXGI_FORMAT_BC2_TYPELESS || format==DXGI_FORMAT_BC3_TYPELESS ||
        format==DXGI_FORMAT_R8G8B8A8_TYPELESS || format==DXGI_FORMAT_B8G8R8A8_TYPELESS) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_TEXTURECUBE;
        return S_OK;
    }
    if (format==DXGI_FORMAT_B8G8R8A8_UNORM || format==DXGI_FORMAT_B8G8R8X8_UNORM ||
        format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_A8_UNORM) {
        *support=D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
            D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE;
        if (format==DXGI_FORMAT_B8G8R8A8_UNORM) *support|=D3D11_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT;
        if (format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM)
            *support|=D3D11_FORMAT_SUPPORT_TEXTURECUBE | D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET |
                D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE;
        /* MIP_AUTOGEN applies across advertised dimensions. Keep it off
         * for formats also exposing 2D until 2D targets support mip chains. */
        if (volume_pixel_size(format)) *support|=D3D11_FORMAT_SUPPORT_TEXTURE3D|
            D3D11_FORMAT_SUPPORT_MIP|D3D11_FORMAT_SUPPORT_SHADER_LOAD;
        return S_OK;
    }
#endif
    return E_FAIL;
}
#ifdef EXECUTE_ATLAS_DRAW
#include "d3d11-query.inc"
static HRESULT WINAPI d3d_device_CheckMultisampleQualityLevels(ID3D11Device *device,
        DXGI_FORMAT format,UINT samples,UINT *levels)
{
    UINT support;
    if (!levels) return E_INVALIDARG;
    *levels=0;
    if (!samples || samples>D3D11_MAX_MULTISAMPLE_SAMPLE_COUNT) return E_INVALIDARG;
    /* WebGPU provides a single standard sample pattern for 4x attachments. */
    if (SUCCEEDED(d3d_device_CheckFormatSupport(device,format,&support)) &&
        ((samples==1 && (support&D3D11_FORMAT_SUPPORT_TEXTURE2D)) ||
         (samples==4 && (support&D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET)))) *levels=1;
    return S_OK;
}
#endif
static HRESULT WINAPI d3d_device_CheckFeatureSupport(ID3D11Device *i,D3D11_FEATURE feature,void *data,UINT bytes)
{
    if (!data) return E_INVALIDARG;
    if (feature==D3D11_FEATURE_D3D11_OPTIONS && bytes==sizeof(D3D11_FEATURE_DATA_D3D11_OPTIONS)) {
        memset(data,0,bytes);
        return S_OK;
    }
    return E_NOTIMPL;
}
static void WINAPI d3d_context_SwapDeviceContextState(ID3D11DeviceContext1 *iface,
        ID3DDeviceContextState *state,ID3DDeviceContextState **previous)
{
    struct fixture_context *c=d3d_context_impl((ID3D11DeviceContext *)iface);
    if (previous) *previous=NULL;
    if (!state) return;
    if (state->lpVtbl!=&state_vtbl || state_impl(state)->device!=&c->device->d3d_iface)
        d3d_fixture_unsupported();
    wined3d_mutex_lock();
    ID3DDeviceContextState *old=c->active_state;
    if (!old) {
        const D3D_FEATURE_LEVEL level=d3d_device_GetFeatureLevel(&c->device->d3d_iface);
        if (FAILED(d3d_device_CreateDeviceContextState((ID3D11Device1 *)&c->device->d3d_iface,0,&level,
                1,D3D11_SDK_VERSION,&IID_ID3D11Device,NULL,&old))) d3d_fixture_unsupported();
    }
    state_add(state);
#if defined(EXECUTE_D3D11_BINDING_FIXTURE)
    const SIZE_T offset=offsetof(struct fixture_context,bound_shaders);
#elif defined(EXECUTE_D3D11_IO_FIXTURE)
    const SIZE_T offset=offsetof(struct fixture_context,vertices);
#else
    const SIZE_T offset=sizeof(*c);
#endif
    struct fixture_context *before=&state_impl(old)->saved,*after=&state_impl(state)->saved;
    if (offset<sizeof(*c)) {
        memcpy((BYTE *)before+offset,(BYTE *)c+offset,sizeof(*c)-offset);
        memcpy((BYTE *)c+offset,(BYTE *)after+offset,sizeof(*c)-offset);
        memset((BYTE *)after+offset,0,sizeof(*c)-offset);
    }
    c->active_state=state;
    wined3d_mutex_unlock();
    if (previous) *previous=old;
    else state_release(old);
}
static void WINAPI d3d_context_Flush(ID3D11DeviceContext *iface)
{
    /* Every command is submitted to the browser queue synchronously. */
}

static HRESULT WINAPI d3d_device_RegisterDeviceRemovedEvent(ID3D11Device4 *i,HANDLE event,DWORD *cookie)
{
    struct browser_device *d=d3d_device_impl((ID3D11Device *)i);
    if (!event || !cookie) return E_INVALIDARG;
    HRESULT hr=E_OUTOFMEMORY;
    wined3d_mutex_lock();
    for (UINT n=0;n<16;n++) if (!d->removal_cookies[n]) {
        hr=dxgi_factory_RegisterAdaptersChangedEvent((IDXGIFactory7 *)dxgi_adapter_impl(d->adapter)->factory,event,cookie);
        if (SUCCEEDED(hr)) d->removal_cookies[n]=*cookie;
        break;
    }
    wined3d_mutex_unlock();
    return hr;
}
static void WINAPI d3d_device_UnregisterDeviceRemoved(ID3D11Device4 *i,DWORD cookie)
{
    struct browser_device *d=d3d_device_impl((ID3D11Device *)i);
    wined3d_mutex_lock();
    for (UINT n=0;n<16;n++) if (cookie && cookie==d->removal_cookies[n]) {
        dxgi_factory_UnregisterAdaptersChangedEvent((IDXGIFactory7 *)dxgi_adapter_impl(d->adapter)->factory,cookie);
        d->removal_cookies[n]=0;
        break;
    }
    wined3d_mutex_unlock();
}

/* Discard permits the driver to keep the current contents. No pooled
 * allocations are recycled until their references have retired. */
static void WINAPI d3d_context_DiscardResource(ID3D11DeviceContext1 *i,ID3D11Resource *r) {}
static void WINAPI d3d_context_DiscardView(ID3D11DeviceContext1 *i,ID3D11View *view) {}
