/*
 * Handle-backed composition swap chains for the browser D3D11 device.
 * D3D11 references stay attached to their buffer index across flips.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
struct composition_chain {
    struct window_swapchain base;
    DXGI_SWAP_CHAIN_DESC1 desc;
    ID3D11Texture2D *history[DXGI_MAX_SWAP_CHAIN_BUFFERS-1];
    HANDLE surface, ready;
    UINT snapshot, latency, back_buffer;
    BOOL has_history;
    DXGI_MATRIX_3X2_F matrix;
    DXGI_RGBA background;
};

static struct composition_chain *composition_chain_impl(IDXGISwapChain3 *iface)
{
    return (struct composition_chain *)window_swapchain_impl((IDXGISwapChain *)iface);
}
static HRESULT WINAPI composition_query(IDXGISwapChain3 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid,&IID_IDXGISwapChain1) || IsEqualGUID(iid,&IID_IDXGISwapChain2) ||
        IsEqualGUID(iid,&IID_IDXGISwapChain3)) {
        *out=iface;
        IDXGISwapChain3_AddRef(iface);
        return S_OK;
    }
    return window_swapchain_QueryInterface((IDXGISwapChain *)iface,iid,out);
}
static ULONG WINAPI composition_release(IDXGISwapChain3 *iface)
{
    struct composition_chain *chain=composition_chain_impl(iface);
    struct window_swapchain *base=&chain->base;
    ULONG refs=InterlockedDecrement(&base->refs);
    if (!refs) {
        if (chain->snapshot) {
            GuiRequest(chain->surface,GUI_DCOMP_PRESENT_SURFACE,0,NULL);
            ExecuteDxgiDropSnapshot(chain->snapshot);
        }
        if (chain->ready) CloseHandle(chain->ready);
        if (chain->surface) CloseHandle(chain->surface);
        if (base->texture) ID3D11Texture2D_Release(base->texture);
        for (UINT i=1;i<DXGI_MAX_SWAP_CHAIN_BUFFERS;i++)
            if (chain->history[i-1]) ID3D11Texture2D_Release(chain->history[i-1]);
        wined3d_private_store_cleanup(&base->private_store);
        IDXGIFactory1_Release(base->factory);
        IDXGIDevice_Release(base->device);
        heap_free(chain);
    }
    return refs;
}
static HRESULT WINAPI composition_buffer(IDXGISwapChain3 *iface,UINT index,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct composition_chain *chain=composition_chain_impl(iface);
    wined3d_mutex_lock();
    ID3D11Texture2D *texture=index>=chain->desc.BufferCount ? NULL :
        index ? chain->history[index-1] : chain->base.texture;
    HRESULT hr=texture ? ID3D11Texture2D_QueryInterface(texture,iid,out) : DXGI_ERROR_INVALID_CALL;
    wined3d_mutex_unlock();
    return hr;
}
static void composition_flip(struct composition_chain *chain)
{
    /* Rotate the GPU allocations, keeping existing views and private data
     * on their D3D11 identities. GetBuffer(1) now sees the last present. */
    wined3d_mutex_lock();
    struct browser_surface *front=d3d_texture_impl(chain->base.texture);
    for (UINT i=1;i<chain->desc.BufferCount;i++) {
        struct browser_surface *prev=d3d_texture_impl(chain->history[i-1]);
        UINT resource=prev->resource;
        BOOL uploaded=prev->uploaded;
        prev->resource=front->resource;
        prev->uploaded=front->uploaded;
        front->resource=resource;
        front->uploaded=uploaded;
    }
    chain->has_history=TRUE;
    chain->back_buffer=(chain->back_buffer+1)%chain->desc.BufferCount;
    wined3d_mutex_unlock();
}
static BOOL composition_in_bounds(const RECT *r,LONG width,LONG height)
{
    return r->left>=0 && r->top>=0 && r->left<r->right && r->top<r->bottom &&
            r->right<=width && r->bottom<=height;
}

static HRESULT composition_copy_gap(const struct browser_surface *src,struct browser_surface *dst,
        LONG left,LONG top,LONG right,LONG bottom,const DXGI_PRESENT_PARAMETERS *p)
{
    /* The scroll rectangle is in destination coordinates. Split at its
     * edges so that dirty pixels always win, including inside the scroll. */
    const RECT *scroll=p->pScrollRect;
    while (left<right) {
        LONG end=right,dx=0,dy=0;
        if (scroll && top>=scroll->top && top<scroll->bottom) {
            if (left<scroll->left) end=min(right,scroll->left);
            else if (left<scroll->right) {
                end=min(right,scroll->right);
                dx=p->pScrollOffset->x;
                dy=p->pScrollOffset->y;
            }
        }
        const struct fixture_copy_region region={left-dx,top-dy,end-left,bottom-top,left,top};
        HRESULT hr=bridge_status(gfx_call((struct gfx_request){.command=GFX_COPY_REGION,
            .resource=dst->resource,.width=src->resource,.bytes=sizeof(region),.address=(UINT_PTR)&region}));
        if (FAILED(hr)) return hr;
        left=end;
    }
    return S_OK;
}

static HRESULT composition_restore(struct composition_chain *chain,const DXGI_PRESENT_PARAMETERS *p)
{
    const LONG width=chain->desc.Width,height=chain->desc.Height;
    const RECT *scroll=p->pScrollRect;
    const UINT count=p->DirtyRectsCount;
    struct browser_surface *src=d3d_texture_impl(chain->history[0]);
    struct browser_surface *dst=d3d_texture_impl(chain->base.texture);
    HRESULT hr=DXGI_ERROR_INVALID_CALL;
    if (InterlockedCompareExchange(&src->busy,2,0)) return hr;
    if (InterlockedCompareExchange(&dst->busy,2,0)) {
        InterlockedExchange(&src->busy,0);
        return hr;
    }
    if (!src->uploaded || !dst->uploaded) goto done;

    /* Across each horizontal band the union of dirty spans is constant.
     * Walk those spans from left to right and copy only the gaps from
     * the last present. Never sample the recycled allocation as history. */
    RECT *rects=p->pDirtyRects;
    if (count>1) {
        rects=heap_alloc(sizeof(*rects)*(SIZE_T)count);
        if (!rects) { hr=E_OUTOFMEMORY; goto done; }
        for (UINT i=0;i<count;i++) {
            UINT j=i;
            while (j && rects[j-1].left>p->pDirtyRects[i].left) {
                rects[j]=rects[j-1];
                j--;
            }
            rects[j]=p->pDirtyRects[i];
        }
    }
    hr=S_OK;
    for (LONG top=0,bottom;top<height && SUCCEEDED(hr);top=bottom) {
        bottom=height;
        if (scroll && top<scroll->bottom) bottom=top<scroll->top ? scroll->top : scroll->bottom;
        for (UINT i=0;i<count;i++) {
            if (rects[i].top>top) bottom=min(bottom,rects[i].top);
            else if (rects[i].bottom>top) bottom=min(bottom,rects[i].bottom);
        }
        LONG x=0;
        for (UINT i=0;i<count && SUCCEEDED(hr);i++) {
            if (top<rects[i].top || top>=rects[i].bottom) continue;
            if (x<rects[i].left) hr=composition_copy_gap(src,dst,x,top,rects[i].left,bottom,p);
            x=max(x,rects[i].right);
        }
        if (x<width && SUCCEEDED(hr)) hr=composition_copy_gap(src,dst,x,top,width,bottom,p);
    }
    if (count>1) heap_free(rects);
done:
    InterlockedExchange(&dst->busy,0);
    InterlockedExchange(&src->busy,0);
    return hr;
}

static HRESULT WINAPI composition_present1(IDXGISwapChain3 *iface,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS *p)
{
    struct composition_chain *chain=composition_chain_impl(iface);
    struct window_swapchain *base=&chain->base;
    IDXGISurface *surface;
    UINT snapshot;
    UINT allowed=DXGI_PRESENT_TEST|DXGI_PRESENT_DO_NOT_WAIT|DXGI_PRESENT_RESTART|DXGI_PRESENT_USE_DURATION;
    if (!sync && (chain->desc.Flags&DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)) allowed|=DXGI_PRESENT_ALLOW_TEARING;
    if (sync>4 || flags&~allowed)
        return DXGI_ERROR_INVALID_CALL;
    BOOL restore=FALSE;
    if (p) {
        const LONG width=chain->desc.Width,height=chain->desc.Height;
        const RECT *scroll=p->pScrollRect;
        const POINT *delta=p->pScrollOffset;
        if ((p->DirtyRectsCount && !p->pDirtyRects) || !!scroll!=!!delta ||
            (chain->desc.SwapEffect==DXGI_SWAP_EFFECT_FLIP_DISCARD && (p->DirtyRectsCount || scroll)))
            return DXGI_ERROR_INVALID_CALL;
        if (scroll && (!composition_in_bounds(scroll,width,height) ||
            delta->x<scroll->right-width || delta->x>scroll->left ||
            delta->y<scroll->bottom-height || delta->y>scroll->top))
            return DXGI_ERROR_INVALID_CALL;
        restore=chain->has_history && p->DirtyRectsCount;
        for (UINT i=0;i<p->DirtyRectsCount;i++) {
            const RECT *r=&p->pDirtyRects[i];
            if (!composition_in_bounds(r,width,height)) return DXGI_ERROR_INVALID_CALL;
            if (!r->left && !r->top && r->right==width && r->bottom==height) restore=FALSE;
        }
    }
    if (flags&DXGI_PRESENT_TEST) return S_OK;
    if (restore) {
        HRESULT result=composition_restore(chain,p);
        if (FAILED(result)) return result;
    }
    HRESULT hr=ID3D11Texture2D_QueryInterface(base->texture,&IID_IDXGISurface,(void **)&surface);
    if (SUCCEEDED(hr)) {
        hr=ExecuteDxgiFreezeSurfaceWithAlpha(base->device,surface,chain->desc.AlphaMode==DXGI_ALPHA_MODE_IGNORE,&snapshot);
        IDXGISurface_Release(surface);
        if (SUCCEEDED(hr)) {
            hr=bridge_status(GuiRequest(chain->surface,GUI_DCOMP_PRESENT_SURFACE,snapshot,&chain->matrix));
            if (SUCCEEDED(hr)) {
                const UINT previous=chain->snapshot;
                chain->snapshot=snapshot;
                composition_flip(chain);
                InterlockedIncrement(&base->presents);
                if (previous) ExecuteDxgiDropSnapshot(previous);
            } else ExecuteDxgiDropSnapshot(snapshot);
        }
    }
    /* Publication above is synchronous. No frames are queued when it returns. */
    if (chain->ready) SetEvent(chain->ready);
    return hr;
}
static HRESULT WINAPI composition_present(IDXGISwapChain3 *iface,UINT sync,UINT flags)
{
    return composition_present1(iface,sync,flags,NULL);
}
static HRESULT WINAPI composition_resize(IDXGISwapChain3 *iface,UINT count,UINT width,UINT height,DXGI_FORMAT format,UINT flags)
{
    struct composition_chain *chain=composition_chain_impl(iface);
    struct window_swapchain *base=&chain->base;
    if (!count) count=chain->desc.BufferCount;
    if (!width || !height || count<2 || count>DXGI_MAX_SWAP_CHAIN_BUFFERS ||
        flags!=chain->desc.Flags || (format!=DXGI_FORMAT_UNKNOWN && format!=chain->desc.Format))
        return DXGI_ERROR_INVALID_CALL;
    if (width>GRAPHICS_RENDER_TARGET_MAX_EDGE || height>GRAPHICS_RENDER_TARGET_MAX_EDGE)
        return DXGI_ERROR_UNSUPPORTED;
    ID3D11Texture2D *buffers[DXGI_MAX_SWAP_CHAIN_BUFFERS]={0};
    const D3D11_TEXTURE2D_DESC desc={width,height,1,1,chain->desc.Format,chain->desc.SampleDesc,
        D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET|
        (chain->desc.BufferUsage&DXGI_USAGE_SHADER_INPUT ? D3D11_BIND_SHADER_RESOURCE : 0),0,0};
    for (UINT i=0;i<count;i++) {
        HRESULT hr=ID3D11Device_CreateTexture2D(&device_impl(base->device)->d3d_iface,&desc,NULL,&buffers[i]);
        if (FAILED(hr)) {
            for (UINT j=0;j<i;j++) ID3D11Texture2D_Release(buffers[j]);
            return hr;
        }
    }
    wined3d_mutex_lock();
    for (UINT i=0;i<DXGI_MAX_SWAP_CHAIN_BUFFERS;i++) {
        ID3D11Texture2D **slot=i ? &chain->history[i-1] : &base->texture;
        ID3D11Texture2D *previous=*slot;
        *slot=buffers[i];
        buffers[i]=previous;
    }
    base->desc.BufferDesc.Width=chain->desc.Width=width;
    base->desc.BufferDesc.Height=chain->desc.Height=height;
    base->desc.BufferCount=chain->desc.BufferCount=count;
    chain->back_buffer=0;
    chain->has_history=FALSE;
    wined3d_mutex_unlock();
    for (UINT i=0;i<DXGI_MAX_SWAP_CHAIN_BUFFERS;i++)
        if (buffers[i]) ID3D11Texture2D_Release(buffers[i]);
    return S_OK;
}
static HRESULT WINAPI composition_desc(IDXGISwapChain3 *iface,DXGI_SWAP_CHAIN_DESC1 *desc)
{
    if (!desc) return E_INVALIDARG;
    *desc=composition_chain_impl(iface)->desc;
    return S_OK;
}
static HRESULT WINAPI composition_fullscreen(IDXGISwapChain3 *iface,DXGI_SWAP_CHAIN_FULLSCREEN_DESC *desc)
{
    if (!desc) return E_INVALIDARG;
    *desc=(DXGI_SWAP_CHAIN_FULLSCREEN_DESC){.Windowed=TRUE};
    return S_OK;
}
static HRESULT WINAPI composition_hwnd(IDXGISwapChain3 *iface,HWND *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_INVALID_CALL;
}
static HRESULT WINAPI composition_core_window(IDXGISwapChain3 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_INVALID_CALL;
}
static BOOL WINAPI composition_mono(IDXGISwapChain3 *iface) { return FALSE; }
static HRESULT WINAPI composition_output(IDXGISwapChain3 *iface,IDXGIOutput **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static HRESULT WINAPI composition_set_color(IDXGISwapChain3 *iface,const DXGI_RGBA *color)
{
    if (!color) return E_INVALIDARG;
    composition_chain_impl(iface)->background=*color;
    return S_OK;
}
static HRESULT WINAPI composition_get_color(IDXGISwapChain3 *iface,DXGI_RGBA *color)
{
    if (!color) return E_INVALIDARG;
    *color=composition_chain_impl(iface)->background;
    return S_OK;
}
static HRESULT WINAPI composition_set_rotation(IDXGISwapChain3 *iface,DXGI_MODE_ROTATION rotation)
{
    return rotation==DXGI_MODE_ROTATION_IDENTITY ? S_OK : DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI composition_get_rotation(IDXGISwapChain3 *iface,DXGI_MODE_ROTATION *rotation)
{
    if (!rotation) return E_INVALIDARG;
    *rotation=DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}
static HRESULT WINAPI composition_set_size(IDXGISwapChain3 *iface,UINT width,UINT height)
{
    const DXGI_SWAP_CHAIN_DESC1 *desc=&composition_chain_impl(iface)->desc;
    return width==desc->Width && height==desc->Height ? S_OK : DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI composition_get_size(IDXGISwapChain3 *iface,UINT *width,UINT *height)
{
    if (!width || !height) return E_INVALIDARG;
    const DXGI_SWAP_CHAIN_DESC1 *desc=&composition_chain_impl(iface)->desc;
    *width=desc->Width;
    *height=desc->Height;
    return S_OK;
}
static HRESULT WINAPI composition_set_latency(IDXGISwapChain3 *iface,UINT latency)
{
    struct composition_chain *chain=composition_chain_impl(iface);
    if (!chain->ready || !latency || latency>16) return DXGI_ERROR_INVALID_CALL;
    chain->latency=latency;
    return S_OK;
}
static HRESULT WINAPI composition_get_latency(IDXGISwapChain3 *iface,UINT *latency)
{
    if (!latency) return E_INVALIDARG;
    struct composition_chain *chain=composition_chain_impl(iface);
    if (!chain->ready) return DXGI_ERROR_INVALID_CALL;
    *latency=chain->latency;
    return S_OK;
}
static HANDLE WINAPI composition_waitable(IDXGISwapChain3 *iface)
{
    HANDLE ready=composition_chain_impl(iface)->ready,copy=NULL;
    if (ready) DuplicateHandle((HANDLE)-1,ready,(HANDLE)-1,&copy,0,FALSE,DUPLICATE_SAME_ACCESS);
    return copy;
}
static HRESULT WINAPI composition_set_matrix(IDXGISwapChain3 *iface,const DXGI_MATRIX_3X2_F *matrix)
{
    if (!matrix || matrix->_12 || matrix->_21 || !__builtin_isfinite(matrix->_11) ||
        !__builtin_isfinite(matrix->_22) || !__builtin_isfinite(matrix->_31) ||
        !__builtin_isfinite(matrix->_32)) return E_INVALIDARG;
    composition_chain_impl(iface)->matrix=*matrix;
    return S_OK;
}
static HRESULT WINAPI composition_get_matrix(IDXGISwapChain3 *iface,DXGI_MATRIX_3X2_F *matrix)
{
    if (!matrix) return E_INVALIDARG;
    *matrix=composition_chain_impl(iface)->matrix;
    return S_OK;
}

static UINT WINAPI composition_back_buffer(IDXGISwapChain3 *iface)
{
    return composition_chain_impl(iface)->back_buffer;
}
static HRESULT WINAPI composition_color_support(IDXGISwapChain3 *iface,DXGI_COLOR_SPACE_TYPE color,UINT *support)
{
    if (!support) return E_INVALIDARG;
    *support=color==DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
    return S_OK;
}
static HRESULT WINAPI composition_color_space(IDXGISwapChain3 *iface,DXGI_COLOR_SPACE_TYPE color)
{
    /* BGRA8 composition targets use the native SDR color space. */
    return color==DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? S_OK : E_INVALIDARG;
}
static HRESULT WINAPI composition_resize1(IDXGISwapChain3 *iface,UINT count,UINT width,UINT height,
        DXGI_FORMAT format,UINT flags,const UINT *nodes,IUnknown *const *queues)
{
    if (nodes || queues) return DXGI_ERROR_INVALID_CALL;
    return composition_resize(iface,count,width,height,format,flags);
}

#define BASE_METHOD(name) (__typeof__(((IDXGISwapChain3Vtbl *)0)->name))window_swapchain_##name
static const IDXGISwapChain3Vtbl composition_chain_vtbl={
    composition_query,BASE_METHOD(AddRef),composition_release,
    BASE_METHOD(SetPrivateData),BASE_METHOD(SetPrivateDataInterface),BASE_METHOD(GetPrivateData),
    BASE_METHOD(GetParent),BASE_METHOD(GetDevice),composition_present,composition_buffer,
    BASE_METHOD(SetFullscreenState),BASE_METHOD(GetFullscreenState),BASE_METHOD(GetDesc),
    composition_resize,BASE_METHOD(ResizeTarget),BASE_METHOD(GetContainingOutput),
    BASE_METHOD(GetFrameStatistics),BASE_METHOD(GetLastPresentCount),
    composition_desc,composition_fullscreen,composition_hwnd,composition_core_window,
    composition_present1,composition_mono,composition_output,composition_set_color,composition_get_color,
    composition_set_rotation,composition_get_rotation,composition_set_size,composition_get_size,
    composition_set_latency,composition_get_latency,composition_waitable,composition_set_matrix,composition_get_matrix,
    composition_back_buffer,composition_color_support,composition_color_space,composition_resize1
};
#undef BASE_METHOD

/* Private DLL boundary. The caller holds an IUnknown reference while
 * duplicating the surface handle into its own DirectComposition visual. */
HANDLE WINAPI ExecuteDxgiCompositionSurface(IUnknown *content)
{
    if (!content || content->lpVtbl!=(const IUnknownVtbl *)&composition_chain_vtbl) return NULL;
    return composition_chain_impl((IDXGISwapChain3 *)content)->surface;
}

static IDXGIFactory1 *media_factory(IDXGIFactoryMedia *iface)
{
    return &CONTAINING_RECORD(iface,struct dxgi_factory,media)->IDXGIFactory1_iface;
}
static HRESULT WINAPI factory_media_query(IDXGIFactoryMedia *iface,REFIID iid,void **out)
{
    return IDXGIFactory1_QueryInterface(media_factory(iface),iid,out);
}
static ULONG WINAPI factory_media_addref(IDXGIFactoryMedia *iface)
{
    return IDXGIFactory1_AddRef(media_factory(iface));
}
static ULONG WINAPI factory_media_release(IDXGIFactoryMedia *iface)
{
    return IDXGIFactory1_Release(media_factory(iface));
}
static HRESULT WINAPI factory_media_create(IDXGIFactoryMedia *iface,IUnknown *unknown,HANDLE handle,
        const DXGI_SWAP_CHAIN_DESC1 *desc,IDXGIOutput *output,IDXGISwapChain1 **out)
{
    unsigned reply[4];
    if (!out) return E_POINTER;
    *out=NULL;
    if (!unknown || !desc || !handle || (UINT_PTR)handle>UINT_MAX ||
        !GuiRequest(handle,GUI_DCOMP_SURFACE_KEY,2,reply) || reply[0])
        return DXGI_ERROR_INVALID_CALL;
    if (output || desc->Stereo || desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
        desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        (desc->BufferUsage&~DXGI_USAGE_SHADER_INPUT)!=DXGI_USAGE_RENDER_TARGET_OUTPUT ||
        (desc->SwapEffect!=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL && desc->SwapEffect!=DXGI_SWAP_EFFECT_FLIP_DISCARD) ||
        (desc->AlphaMode!=DXGI_ALPHA_MODE_PREMULTIPLIED && desc->AlphaMode!=DXGI_ALPHA_MODE_IGNORE) ||
        (desc->Flags&~(DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT|
            DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO|DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)))
        return DXGI_ERROR_UNSUPPORTED;
    IDXGIDevice *device=NULL;
    if (FAILED(IUnknown_QueryInterface(unknown,&IID_IDXGIDevice,(void **)&device)) || !device)
        return DXGI_ERROR_INVALID_CALL;
    if (!ExecuteDxgiAttestDevice(unknown,device) || !device_impl(device)->d3d_iface.lpVtbl) {
        IDXGIDevice_Release(device);
        return DXGI_ERROR_INVALID_CALL;
    }
    struct composition_chain *chain=heap_alloc(sizeof(*chain));
    if (!chain) {
        IDXGIDevice_Release(device);
        return E_OUTOFMEMORY;
    }
    *chain=(struct composition_chain){
        .base={.iface={(const IDXGISwapChainVtbl *)&composition_chain_vtbl},.refs=1,
            .device=device,.factory=media_factory(iface),
            .desc={.BufferDesc={.Format=desc->Format},.SampleDesc=desc->SampleDesc,
                .BufferUsage=desc->BufferUsage,.Windowed=TRUE,.SwapEffect=desc->SwapEffect,.Flags=desc->Flags}},
        .desc=*desc,.matrix={1,0,0,1,0,0},.latency=1};
    factory_media_addref(iface);
    wined3d_private_store_init(&chain->base.private_store);
    HRESULT hr=E_HANDLE;
    if (DuplicateHandle((HANDLE)-1,handle,(HANDLE)-1,&chain->surface,0,FALSE,DUPLICATE_SAME_ACCESS)) {
        if (!(desc->Flags&DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) ||
            (chain->ready=CreateEventW(NULL,FALSE,TRUE,NULL)))
            hr=composition_resize((IDXGISwapChain3 *)chain,desc->BufferCount,desc->Width,desc->Height,desc->Format,desc->Flags);
        else hr=E_OUTOFMEMORY;
    }
    if (FAILED(hr)) composition_release((IDXGISwapChain3 *)chain);
    else *out=(IDXGISwapChain1 *)chain;
    return hr;
}
static HRESULT WINAPI factory_media_decode(IDXGIFactoryMedia *iface,IUnknown *device,HANDLE handle,
        DXGI_DECODE_SWAP_CHAIN_DESC *desc,IDXGIResource *buffers,IDXGIOutput *output,IDXGIDecodeSwapChain **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
static const IDXGIFactoryMediaVtbl factory_media_vtbl={
    factory_media_query,factory_media_addref,factory_media_release,factory_media_create,factory_media_decode
};
