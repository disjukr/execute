/*
 * Opt-in windowed swapchain with one same-device buffer.
 * SDK lifetime and identity follow the corresponding Wine 11.23 DXGI
 * swapchain methods; browser ownership and raster presentation are local.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
enum { GFX_DXGI_WINDOW_ASSOCIATE=21 };

struct window_swapchain {
    IDXGISwapChain iface;
    LONG refs,presents;
    IDXGIFactory1 *factory;
    IDXGIDevice *device;
    ID3D11Texture2D *texture;
    struct wined3d_private_store private_store;
    DXGI_SWAP_CHAIN_DESC desc;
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
static HRESULT STDMETHODCALLTYPE window_swapchain_Present(IDXGISwapChain *iface,UINT sync,UINT flags)
{
    if (sync || flags) return DXGI_ERROR_UNSUPPORTED;
    struct window_swapchain *chain=window_swapchain_impl(iface);
    struct browser_surface *texture=d3d_texture_impl(chain->texture);
    if (InterlockedCompareExchange(&texture->busy,3,0)) return DXGI_ERROR_INVALID_CALL;
    const UINT status=texture->uploaded ? window_swapchain_call(chain,GFX_PRESENT,0) : 0xc000000d;
    if (!status) InterlockedIncrement(&chain->presents);
    InterlockedExchange(&texture->busy,0);
    return status==(UINT)DXGI_STATUS_OCCLUDED ? DXGI_STATUS_OCCLUDED : bridge_status(status);
}
static HRESULT STDMETHODCALLTYPE window_swapchain_GetBuffer(IDXGISwapChain *iface,UINT index,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (index) return DXGI_ERROR_INVALID_CALL;
    return ID3D11Texture2D_QueryInterface(window_swapchain_impl(iface)->texture,iid,out);
}
static HRESULT STDMETHODCALLTYPE window_swapchain_SetFullscreenState(IDXGISwapChain *iface,BOOL fullscreen,IDXGIOutput *target)
{
    return DXGI_ERROR_UNSUPPORTED;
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
    *desc=window_swapchain_impl(iface)->desc;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_ResizeBuffers(IDXGISwapChain *iface,UINT count,UINT width,UINT height,DXGI_FORMAT format,UINT flags)
{
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE window_swapchain_ResizeTarget(IDXGISwapChain *iface,const DXGI_MODE_DESC *desc)
{
    return DXGI_ERROR_UNSUPPORTED;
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
static const IDXGISwapChainVtbl window_swapchain_vtbl={
    window_swapchain_QueryInterface,window_swapchain_AddRef,window_swapchain_Release,
    window_swapchain_SetPrivateData,window_swapchain_SetPrivateDataInterface,window_swapchain_GetPrivateData,
    window_swapchain_GetParent,window_swapchain_GetDevice,window_swapchain_Present,window_swapchain_GetBuffer,
    window_swapchain_SetFullscreenState,window_swapchain_GetFullscreenState,window_swapchain_GetDesc,
    window_swapchain_ResizeBuffers,window_swapchain_ResizeTarget,window_swapchain_GetContainingOutput,
    window_swapchain_GetFrameStatistics,window_swapchain_GetLastPresentCount,
};

static HRESULT create_window_swapchain(IDXGIFactory1 *factory,IUnknown *unknown,
        const DXGI_SWAP_CHAIN_DESC *desc,IDXGISwapChain **out)
{
    if (!unknown || !desc || !desc->OutputWindow || !desc->BufferCount) return DXGI_ERROR_INVALID_CALL;
    if (!desc->Windowed || desc->BufferCount!=1 || desc->BufferUsage!=DXGI_USAGE_RENDER_TARGET_OUTPUT ||
        desc->Flags || desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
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
    const D3D11_TEXTURE2D_DESC texture={desc->BufferDesc.Width,desc->BufferDesc.Height,1,1,
        desc->BufferDesc.Format,desc->SampleDesc,D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
    HRESULT hr=ID3D11Device_CreateTexture2D(&device->d3d_iface,&texture,NULL,&chain->texture);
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
