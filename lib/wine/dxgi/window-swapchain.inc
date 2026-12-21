/*
 * Windowed bitblt swapchain. DISCARD exposes only buffer 0, including
 * chains with multiple back buffers. The host snapshots it on each present.
 * SDK lifetime and identity follow the corresponding Wine 11.23 DXGI
 * swapchain methods; browser ownership and raster presentation are local.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
enum { GFX_DXGI_WINDOW_ASSOCIATE=21 };

struct window_swapchain {
    IDXGISwapChain iface;
    LONG refs,presents,operation;
    IDXGIFactory1 *factory;
    IDXGIDevice *device;
    ID3D11Texture2D *texture;
    struct wined3d_private_store private_store;
    DXGI_SWAP_CHAIN_DESC desc;
#ifdef EXECUTE_DXGI_RUNTIME
    DXGI_RGBA background;
#endif
};

static struct window_swapchain *window_swapchain_impl(IDXGISwapChain *iface)
{
    return CONTAINING_RECORD(iface,struct window_swapchain,iface);
}

static UINT window_swapchain_call(struct window_swapchain *chain,UINT command,UINT bind)
{
    struct gfx_request request={.command=command,.resource=d3d_texture_impl(chain->texture)->resource,.width=bind};
    return GuiRequest(chain->desc.OutputWindow,0xffff0101,2,&request);
}

static HRESULT STDMETHODCALLTYPE window_swapchain_QueryInterface(IDXGISwapChain *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_IDXGIObject) &&
#ifdef EXECUTE_DXGI_RUNTIME
        !IsEqualGUID(iid,&IID_IDXGISwapChain1) &&
#endif
        !IsEqualGUID(iid,&IID_IDXGIDeviceSubObject) && !IsEqualGUID(iid,&IID_IDXGISwapChain))
        return E_NOINTERFACE;
    *out=iface;
    IDXGISwapChain_AddRef(iface);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE window_swapchain_AddRef(IDXGISwapChain *iface)
{
    return InterlockedIncrement(&window_swapchain_impl(iface)->refs);
}
static ULONG STDMETHODCALLTYPE window_swapchain_Release(IDXGISwapChain *iface)
{
    struct window_swapchain *chain=window_swapchain_impl(iface);
    const ULONG refs=InterlockedDecrement(&chain->refs);
    if (!refs)
    {
        // Revoke the HWND association independently of any external
        // backbuffer reference that continues to own the real GPU texture.
        window_swapchain_call(chain,GFX_DXGI_WINDOW_ASSOCIATE,0);
        wined3d_private_store_cleanup(&chain->private_store);
        ID3D11Texture2D_Release(chain->texture);
        IDXGIFactory1_Release(chain->factory);
        IDXGIDevice_Release(chain->device);
        heap_free(chain);
    }
    return refs;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_SetPrivateData(IDXGISwapChain *iface,REFGUID guid,UINT size,const void *data)
{
    return guid ? dxgi_set_private_data(&window_swapchain_impl(iface)->private_store,guid,size,data) : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_SetPrivateDataInterface(IDXGISwapChain *iface,REFGUID guid,const IUnknown *object)
{
    return guid ? dxgi_set_private_data_interface(&window_swapchain_impl(iface)->private_store,guid,object) : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetPrivateData(IDXGISwapChain *iface,REFGUID guid,UINT *size,void *data)
{
    return guid && size ? dxgi_get_private_data(&window_swapchain_impl(iface)->private_store,guid,size,data) : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetParent(IDXGISwapChain *iface,REFIID iid,void **out)
{
    return IDXGIFactory1_QueryInterface(window_swapchain_impl(iface)->factory,iid,out);
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetDevice(IDXGISwapChain *iface,REFIID iid,void **out)
{
    return IDXGIDevice_QueryInterface(window_swapchain_impl(iface)->device,iid,out);
}
static HRESULT window_resolve_desc(DXGI_SWAP_CHAIN_DESC *desc)
{
#ifdef EXECUTE_DXGI_RUNTIME
    if (!desc->BufferDesc.Width || !desc->BufferDesc.Height) {
        unsigned size[4]={0};
        if (!GuiRequest(desc->OutputWindow,GUI_CLIENT_RECT,0,size)) return DXGI_ERROR_INVALID_CALL;
        if (!desc->BufferDesc.Width) desc->BufferDesc.Width=size[0] ? size[0] : 1;
        if (!desc->BufferDesc.Height) desc->BufferDesc.Height=size[1] ? size[1] : 1;
    }
    if (desc->BufferCount>DXGI_MAX_SWAP_CHAIN_BUFFERS ||
        (desc->BufferCount!=1 && desc->SwapEffect!=DXGI_SWAP_EFFECT_DISCARD)) return DXGI_ERROR_UNSUPPORTED;
#else
    if (desc->BufferCount!=1) return DXGI_ERROR_UNSUPPORTED;
#endif
    /* ALLOW_MODE_SWITCH permits a later mode change. It does not request one
     * when creating a windowed swapchain. Preserve the requested SRV bind. */
    if (!desc->Windowed ||
#ifdef EXECUTE_DXGI_RUNTIME
        (desc->BufferUsage&~(DXGI_USAGE_SHADER_INPUT|DXGI_USAGE_BACK_BUFFER))!=DXGI_USAGE_RENDER_TARGET_OUTPUT ||
        (desc->Flags&~DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH) ||
#else
        desc->BufferUsage!=DXGI_USAGE_RENDER_TARGET_OUTPUT || desc->Flags ||
#endif
        desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
        !desc->BufferDesc.Width || !desc->BufferDesc.Height ||
#ifdef EXECUTE_DXGI_RUNTIME
        (desc->SwapEffect!=DXGI_SWAP_EFFECT_SEQUENTIAL && desc->SwapEffect!=DXGI_SWAP_EFFECT_DISCARD) ||
        desc->BufferDesc.Width>GRAPHICS_RENDER_TARGET_MAX_EDGE || desc->BufferDesc.Height>GRAPHICS_RENDER_TARGET_MAX_EDGE ||
        (desc->BufferDesc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && desc->BufferDesc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
#else
        desc->SwapEffect!=DXGI_SWAP_EFFECT_SEQUENTIAL || desc->BufferDesc.Width>128 || desc->BufferDesc.Height>128 ||
        desc->BufferDesc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
#endif
        desc->BufferDesc.RefreshRate.Numerator || desc->BufferDesc.RefreshRate.Denominator>1 ||
        desc->BufferDesc.ScanlineOrdering!=DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED ||
        desc->BufferDesc.Scaling!=DXGI_MODE_SCALING_UNSPECIFIED)
        return DXGI_ERROR_UNSUPPORTED;
    return S_OK;
}

static HRESULT window_create_texture(struct browser_device *device,const DXGI_SWAP_CHAIN_DESC *desc,ID3D11Texture2D **out)
{
    const D3D11_TEXTURE2D_DESC texture={desc->BufferDesc.Width,desc->BufferDesc.Height,1,1,
        desc->BufferDesc.Format,desc->SampleDesc,D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET |
            (desc->BufferUsage&DXGI_USAGE_SHADER_INPUT ? D3D11_BIND_SHADER_RESOURCE : 0),0,0};
    return ID3D11Device_CreateTexture2D(&device->d3d_iface,&texture,NULL,out);
}

static HRESULT STDMETHODCALLTYPE window_swapchain_Present(IDXGISwapChain *iface,UINT sync,UINT flags)
{
#ifdef EXECUTE_DXGI_RUNTIME
    if (sync>4) return DXGI_ERROR_INVALID_CALL;
    if (flags==DXGI_PRESENT_TEST) return S_OK;
    if (flags) return DXGI_ERROR_UNSUPPORTED;
#else
    if (sync || flags) return DXGI_ERROR_UNSUPPORTED;
#endif
    struct window_swapchain *chain=window_swapchain_impl(iface);
    if (InterlockedCompareExchange(&chain->operation,1,0)) return DXGI_ERROR_INVALID_CALL;
    struct browser_surface *texture=d3d_texture_impl(chain->texture);
    UINT status=0xc000000d;
    if (!InterlockedCompareExchange(&texture->busy,3,0)) {
        if (texture->uploaded) status=window_swapchain_call(chain,GFX_PRESENT,sync);
        if (!status) InterlockedIncrement(&chain->presents);
        InterlockedExchange(&texture->busy,0);
    }
    InterlockedExchange(&chain->operation,0);
    return status==(UINT)DXGI_STATUS_OCCLUDED ? DXGI_STATUS_OCCLUDED : bridge_status(status);
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetBuffer(IDXGISwapChain *iface,UINT index,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (index) return DXGI_ERROR_INVALID_CALL;
    struct window_swapchain *chain=window_swapchain_impl(iface);
    wined3d_mutex_lock();
    HRESULT hr=InterlockedCompareExchange(&chain->operation,0,0)==2 ? DXGI_ERROR_INVALID_CALL :
        ID3D11Texture2D_QueryInterface(chain->texture,iid,out);
    wined3d_mutex_unlock();
    return hr;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_SetFullscreenState(IDXGISwapChain *iface,BOOL fullscreen,IDXGIOutput *target)
{
    if (!fullscreen && target) return DXGI_ERROR_INVALID_CALL;
    return fullscreen ? DXGI_ERROR_UNSUPPORTED : S_OK;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetFullscreenState(IDXGISwapChain *iface,BOOL *fullscreen,IDXGIOutput **target)
{
    if (fullscreen) *fullscreen=FALSE;
    if (target) *target=NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetDesc(IDXGISwapChain *iface,DXGI_SWAP_CHAIN_DESC *desc)
{
    if (!desc) return E_INVALIDARG;
    wined3d_mutex_lock();
    *desc=window_swapchain_impl(iface)->desc;
    wined3d_mutex_unlock();
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_ResizeBuffers(IDXGISwapChain *iface,UINT count,UINT width,UINT height,DXGI_FORMAT format,UINT flags)
{
#ifdef EXECUTE_DXGI_RUNTIME
    struct window_swapchain *chain=window_swapchain_impl(iface);
    if (InterlockedCompareExchange(&chain->operation,2,0)) return DXGI_ERROR_INVALID_CALL;
    // Windows drops the immediate context binding to this back buffer even
    // when an application-held view still prevents ResizeBuffers. Keep
    // unrelated render targets and the rest of the pipeline intact.
    struct browser_surface *old=d3d_texture_impl(chain->texture);
    wined3d_mutex_lock();
    struct fixture_context *context=&old->device->immediate;
    struct fixture_target *view=context->bound_target;
    BOOL retire=FALSE;
    if (view && view->surface==old) {
        context->bound_target=NULL;
        --view->pins;
        retire=target_can_retire_locked(view);
    }
    wined3d_mutex_unlock();
    if (retire) target_destroy(view);

    // GetBuffer is excluded by chain->operation. Private-data cleanup in
    // target_destroy may release further references, so recheck afterwards.
    wined3d_mutex_lock();
    BOOL available=old->refs==1 && !old->pins && !InterlockedCompareExchange(&old->busy,0,0);
    wined3d_mutex_unlock();

    DXGI_SWAP_CHAIN_DESC desc=chain->desc;
    if (count) desc.BufferCount=count;
    if (format!=DXGI_FORMAT_UNKNOWN) desc.BufferDesc.Format=format;
    desc.BufferDesc.Width=width;
    desc.BufferDesc.Height=height;
    desc.Flags=flags;
    ID3D11Texture2D *replacement=NULL;
    HRESULT hr=available ? window_resolve_desc(&desc) : DXGI_ERROR_INVALID_CALL;
    if (SUCCEEDED(hr)) hr=window_create_texture(device_impl(chain->device),&desc,&replacement);
    if (SUCCEEDED(hr)) {
        struct gfx_request request={.command=GFX_DXGI_WINDOW_ASSOCIATE,
            .resource=d3d_texture_impl(replacement)->resource,.width=2,.height=old->resource};
        hr=bridge_status(GuiRequest(desc.OutputWindow,0xffff0101,2,&request));
        if (SUCCEEDED(hr)) {
            wined3d_mutex_lock();
            ID3D11Texture2D *previous=chain->texture;
            chain->texture=replacement;
            chain->desc=desc;
            wined3d_mutex_unlock();
            ID3D11Texture2D_Release(previous);
        } else ID3D11Texture2D_Release(replacement);
    }
    InterlockedExchange(&chain->operation,0);
    return hr;
#else
    return DXGI_ERROR_UNSUPPORTED;
#endif
}
static HRESULT STDMETHODCALLTYPE window_swapchain_ResizeTarget(IDXGISwapChain *iface,const DXGI_MODE_DESC *desc)
{
#ifdef EXECUTE_DXGI_RUNTIME
    /* Wine wined3d_swapchain_state_resize_target, windowed path. The target
     * mode specifies the client area. Leave the back buffer alone until the
     * application calls ResizeBuffers, which can happen from WM_SIZE. */
    if (!desc || desc->Width>INT_MAX || desc->Height>INT_MAX) return DXGI_ERROR_INVALID_CALL;
    HWND hwnd=window_swapchain_impl(iface)->desc.OutputWindow;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) return DXGI_ERROR_INVALID_CALL;
    LONG (WINAPI *get_long)(HWND,INT)=(void *)GetProcAddress(user,"GetWindowLongW");
    BOOL (WINAPI *adjust)(RECT *,DWORD,BOOL,DWORD)=(void *)GetProcAddress(user,"AdjustWindowRectEx");
    BOOL (WINAPI *get_rect)(HWND,RECT *)=(void *)GetProcAddress(user,"GetWindowRect");
    BOOL (WINAPI *move)(HWND,int,int,int,int,BOOL)=(void *)GetProcAddress(user,"MoveWindow");
    if (!get_long || !adjust || !get_rect || !move) return DXGI_ERROR_UNSUPPORTED;
    RECT original,area={0,0,desc->Width,desc->Height};
    if (!adjust(&area,get_long(hwnd,GWL_STYLE),FALSE,get_long(hwnd,GWL_EXSTYLE)) ||
        !get_rect(hwnd,&original)) return DXGI_ERROR_INVALID_CALL;
    return move(hwnd,original.left,original.top,area.right-area.left,area.bottom-area.top,TRUE) ?
        S_OK : DXGI_ERROR_INVALID_CALL;
#else
    return DXGI_ERROR_UNSUPPORTED;
#endif
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetContainingOutput(IDXGISwapChain *iface,IDXGIOutput **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetFrameStatistics(IDXGISwapChain *iface,DXGI_FRAME_STATISTICS *stats)
{
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetLastPresentCount(IDXGISwapChain *iface,UINT *out)
{
    if (!out) return E_INVALIDARG;
    *out=InterlockedCompareExchange(&window_swapchain_impl(iface)->presents,0,0);
    return S_OK;
}
#ifdef EXECUTE_DXGI_RUNTIME
static HRESULT WINAPI window_desc1(IDXGISwapChain1 *iface,DXGI_SWAP_CHAIN_DESC1 *out)
{
    if (!out) return E_INVALIDARG;
    DXGI_SWAP_CHAIN_DESC d;
    window_swapchain_GetDesc((IDXGISwapChain *)iface,&d);
    *out=(DXGI_SWAP_CHAIN_DESC1){.Width=d.BufferDesc.Width,.Height=d.BufferDesc.Height,
        .Format=d.BufferDesc.Format,.SampleDesc=d.SampleDesc,.BufferUsage=d.BufferUsage,
        .BufferCount=d.BufferCount,.Scaling=DXGI_SCALING_STRETCH,.SwapEffect=d.SwapEffect,.Flags=d.Flags};
    return S_OK;
}
static HRESULT WINAPI window_fullscreen_desc(IDXGISwapChain1 *iface,DXGI_SWAP_CHAIN_FULLSCREEN_DESC *out)
{
    if (!out) return E_INVALIDARG;
    DXGI_SWAP_CHAIN_DESC d;
    window_swapchain_GetDesc((IDXGISwapChain *)iface,&d);
    *out=(DXGI_SWAP_CHAIN_FULLSCREEN_DESC){d.BufferDesc.RefreshRate,d.BufferDesc.ScanlineOrdering,
        d.BufferDesc.Scaling,d.Windowed};
    return S_OK;
}
static HRESULT WINAPI window_hwnd(IDXGISwapChain1 *iface,HWND *out)
{
    if (!out) return E_INVALIDARG;
    DXGI_SWAP_CHAIN_DESC d;
    window_swapchain_GetDesc((IDXGISwapChain *)iface,&d);
    *out=d.OutputWindow;
    return S_OK;
}
static HRESULT WINAPI window_core_window(IDXGISwapChain1 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_INVALID_CALL;
}
static HRESULT WINAPI window_present1(IDXGISwapChain1 *iface,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS *p)
{
    if (p && ((p->DirtyRectsCount && !p->pDirtyRects) || !!p->pScrollRect!=!!p->pScrollOffset))
        return DXGI_ERROR_INVALID_CALL;
    if (p && p->pScrollRect) return DXGI_ERROR_UNSUPPORTED;
    /* The bitblt back buffer is preserved between frames. Publish that complete
     * surface, including any unchanged pixels outside the damage rectangles. */
    return window_swapchain_Present((IDXGISwapChain *)iface,sync,flags);
}
static BOOL WINAPI window_mono(IDXGISwapChain1 *iface) { return FALSE; }
static HRESULT WINAPI window_restrict_output(IDXGISwapChain1 *iface,IDXGIOutput **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static HRESULT WINAPI window_set_color(IDXGISwapChain1 *iface,const DXGI_RGBA *color)
{
    if (!color) return E_INVALIDARG;
    wined3d_mutex_lock();
    window_swapchain_impl((IDXGISwapChain *)iface)->background=*color;
    wined3d_mutex_unlock();
    return S_OK;
}
static HRESULT WINAPI window_get_color(IDXGISwapChain1 *iface,DXGI_RGBA *color)
{
    if (!color) return E_INVALIDARG;
    wined3d_mutex_lock();
    *color=window_swapchain_impl((IDXGISwapChain *)iface)->background;
    wined3d_mutex_unlock();
    return S_OK;
}
static HRESULT WINAPI window_set_rotation(IDXGISwapChain1 *iface,DXGI_MODE_ROTATION rotation)
{
    return rotation==DXGI_MODE_ROTATION_IDENTITY ? S_OK : DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI window_get_rotation(IDXGISwapChain1 *iface,DXGI_MODE_ROTATION *rotation)
{
    if (!rotation) return E_INVALIDARG;
    *rotation=DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}
static const struct {
    IDXGISwapChainVtbl base;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetDesc1) GetDesc1;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetFullscreenDesc) GetFullscreenDesc;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetHwnd) GetHwnd;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetCoreWindow) GetCoreWindow;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->Present1) Present1;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->IsTemporaryMonoSupported) IsTemporaryMonoSupported;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetRestrictToOutput) GetRestrictToOutput;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->SetBackgroundColor) SetBackgroundColor;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetBackgroundColor) GetBackgroundColor;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->SetRotation) SetRotation;
    __typeof__(((IDXGISwapChain1Vtbl *)0)->GetRotation) GetRotation;
} window_swapchain1_vtbl={{
#else
static const IDXGISwapChainVtbl window_swapchain_vtbl={
#endif
    window_swapchain_QueryInterface,window_swapchain_AddRef,window_swapchain_Release,
    window_swapchain_SetPrivateData,window_swapchain_SetPrivateDataInterface,window_swapchain_GetPrivateData,
    window_swapchain_GetParent,window_swapchain_GetDevice,window_swapchain_Present,window_swapchain_GetBuffer,
    window_swapchain_SetFullscreenState,window_swapchain_GetFullscreenState,window_swapchain_GetDesc,
    window_swapchain_ResizeBuffers,window_swapchain_ResizeTarget,window_swapchain_GetContainingOutput,
    window_swapchain_GetFrameStatistics,window_swapchain_GetLastPresentCount,
#ifdef EXECUTE_DXGI_RUNTIME
    },window_desc1,window_fullscreen_desc,window_hwnd,window_core_window,window_present1,
    window_mono,window_restrict_output,window_set_color,window_get_color,window_set_rotation,window_get_rotation,
#endif
};
#ifdef EXECUTE_DXGI_RUNTIME
_Static_assert(sizeof(window_swapchain1_vtbl)==sizeof(IDXGISwapChain1Vtbl),"DXGI 1.2 swapchain ABI");
#define window_swapchain_vtbl window_swapchain1_vtbl.base
#endif

static HRESULT create_window_swapchain(IDXGIFactory1 *factory,IUnknown *unknown,
        const DXGI_SWAP_CHAIN_DESC *desc,IDXGISwapChain **out)
{
    if (!unknown || !desc || !desc->OutputWindow || !desc->BufferCount) return DXGI_ERROR_INVALID_CALL;
    DXGI_SWAP_CHAIN_DESC resolved=*desc;
    HRESULT hr=window_resolve_desc(&resolved);
    if (FAILED(hr)) return hr;
    desc=&resolved;
    IDXGIDevice *dxgi=NULL;
    if (FAILED(IUnknown_QueryInterface(unknown,&IID_IDXGIDevice,(void **)&dxgi)) || !dxgi)
        return DXGI_ERROR_INVALID_CALL;
    if (!ExecuteDxgiAttestDevice(unknown,dxgi))
    {
        IDXGIDevice_Release(dxgi);
        return DXGI_ERROR_INVALID_CALL;
    }
    struct browser_device *device=device_impl(dxgi);
    if (!device->d3d_iface.lpVtbl || dxgi_adapter_impl(device->adapter)->factory!=impl_from_IDXGIFactory1(factory))
    {
        IDXGIDevice_Release(dxgi);
        return DXGI_ERROR_INVALID_CALL;
    }
    struct window_swapchain *chain=heap_alloc(sizeof(*chain));
    if (!chain)
    {
        IDXGIDevice_Release(dxgi);
        return E_OUTOFMEMORY;
    }
    *chain=(struct window_swapchain){.iface={&window_swapchain_vtbl},.refs=1,.factory=factory,
        .device=dxgi,.desc=*desc};
    hr=window_create_texture(device,desc,&chain->texture);
    if (SUCCEEDED(hr))
    {
        const UINT status=window_swapchain_call(chain,GFX_DXGI_WINDOW_ASSOCIATE,1);
        hr=status==0xc0000008 ? DXGI_ERROR_INVALID_CALL : bridge_status(status);
    }
    if (FAILED(hr))
    {
        if (chain->texture) ID3D11Texture2D_Release(chain->texture);
        IDXGIDevice_Release(dxgi);
        heap_free(chain);
        return hr;
    }
    IDXGIFactory1_AddRef(factory);
    wined3d_private_store_init(&chain->private_store);
    *out=&chain->iface;
    return S_OK;
}
