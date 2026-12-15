/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The browser owns one presentation surface per HWND. Keep a separate
 * GPU texture per flip buffer and copy on the same WebGPU queue. */
struct swapchain {
    struct object obj;
    IDXGIFactory4 *factory;
    IDXGISwapChain *backend;
    ID3D11Texture2D *window;
    HWND hwnd;
    DXGI_SWAP_CHAIN_DESC1 desc;
    UINT index,presents;
    struct resource *buffers[16];
};
static void destroy_swap(struct object *o)
{
    struct swapchain *s=(struct swapchain *)o;
    for (UINT i=0;i<s->desc.BufferCount;++i) drop(s->buffers[i]);
    if (s->window) ID3D11Texture2D_Release(s->window);
    if (s->backend) IDXGISwapChain_Release(s->backend);
    IDXGIFactory4_Release(s->factory);
}
static struct queue *from_provider(struct queue_provider *p)
{ return CONTAINING_RECORD(p,struct queue,provider); }
static HRESULT WINAPI provider_query(struct queue_provider *p,REFIID id,void **out)
{ return queue_QueryInterface((ID3D12CommandQueue *)from_provider(p),id,out); }
static ULONG WINAPI provider_addref(struct queue_provider *p) { return retain(from_provider(p)); }
static ULONG WINAPI provider_release(struct queue_provider *p) { return drop(from_provider(p)); }
static HRESULT WINAPI provider_create(struct queue_provider *p,IDXGIFactory4 *factory,HWND hwnd,
                                     const DXGI_SWAP_CHAIN_DESC1 *desc,IDXGISwapChain1 **out)
{
    struct device *d=from_provider(p)->obj.device;
    if (!out || !desc) return E_INVALIDARG;
    *out=NULL;
    if (desc->BufferCount<2 || desc->BufferCount>16 || !desc->Width || !desc->Height) return DXGI_ERROR_INVALID_CALL;
    if (desc->Flags || desc->Stereo || desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
        desc->BufferUsage!=DXGI_USAGE_RENDER_TARGET_OUTPUT ||
        (desc->SwapEffect!=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL && desc->SwapEffect!=DXGI_SWAP_EFFECT_FLIP_DISCARD))
        return DXGI_ERROR_UNSUPPORTED;
    struct swapchain *s=new_object(d,sizeof(*s),&swap_vtbl,destroy_swap);
    if (!s) return E_OUTOFMEMORY;
    s->desc=*desc;
    s->hwnd=hwnd;
    s->factory=factory;
    IDXGIFactory4_AddRef(factory);
    DXGI_SWAP_CHAIN_DESC args={.BufferDesc={.Width=desc->Width,.Height=desc->Height,.Format=desc->Format},
        .SampleDesc=desc->SampleDesc,.BufferUsage=desc->BufferUsage,.BufferCount=1,.OutputWindow=hwnd,
        .Windowed=TRUE,.SwapEffect=DXGI_SWAP_EFFECT_DISCARD};
    IDXGIAdapter *adapter=NULL;
    IDXGIFactory1 *parent=NULL;
    HRESULT hr=IDXGIDevice3_GetAdapter(d->dxgi,&adapter);
    if (SUCCEEDED(hr)) hr=IDXGIAdapter_GetParent(adapter,&IID_IDXGIFactory1,(void **)&parent);
    if (SUCCEEDED(hr)) hr=IDXGIFactory1_CreateSwapChain(parent,(IUnknown *)d->gfx,&args,&s->backend);
    if (parent) IDXGIFactory1_Release(parent);
    if (adapter) IDXGIAdapter_Release(adapter);
    if (SUCCEEDED(hr)) hr=IDXGISwapChain_GetBuffer(s->backend,0,&IID_ID3D11Texture2D,(void **)&s->window);
    D3D12_HEAP_PROPERTIES hp={.Type=D3D12_HEAP_TYPE_DEFAULT,.CreationNodeMask=1,.VisibleNodeMask=1};
    D3D12_RESOURCE_DESC rd={.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,.Width=desc->Width,.Height=desc->Height,
        .Format=desc->Format,.SampleDesc={1,0},.DepthOrArraySize=1,.MipLevels=1,.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    for (UINT n=0;n<desc->BufferCount && SUCCEEDED(hr);++n)
        hr=dev_CreateCommittedResource((ID3D12Device *)d,&hp,0,&rd,D3D12_RESOURCE_STATE_PRESENT,NULL,
            &IID_ID3D12Resource,(void **)&s->buffers[n]);
    if (FAILED(hr)) { drop(s); return hr; }
    *out=(IDXGISwapChain1 *)s;
    return S_OK;
}
static const struct queue_provider_vtbl provider_vtbl={provider_query,provider_addref,provider_release,provider_create};

static ULONG WINAPI swap_AddRef(IDXGISwapChain3 *i) { return retain(i); }
static ULONG WINAPI swap_Release(IDXGISwapChain3 *i) { return drop(i); }
static HRESULT WINAPI swap_QueryInterface(IDXGISwapChain3 *i,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same(id,&IID_IUnknown) && !same(id,&IID_IDXGIObject) && !same(id,&IID_IDXGIDeviceSubObject) &&
        !same(id,&IID_IDXGISwapChain) && !same(id,&IID_IDXGISwapChain1) &&
        !same(id,&IID_IDXGISwapChain2) && !same(id,&IID_IDXGISwapChain3)) return E_NOINTERFACE;
    retain(i);
    *out=i;
    return S_OK;
}
static HRESULT WINAPI swap_GetParent(IDXGISwapChain3 *i,REFIID id,void **out)
{ return IDXGIFactory4_QueryInterface(((struct swapchain *)i)->factory,id,out); }
static HRESULT WINAPI swap_GetDevice(IDXGISwapChain3 *i,REFIID id,void **out)
{ return dev_QueryInterface((ID3D12Device *)((struct object *)i)->device,id,out); }
static HRESULT WINAPI swap_GetBuffer(IDXGISwapChain3 *i,UINT index,REFIID id,void **out)
{
    struct swapchain *s=(struct swapchain *)i;
    if (!out) return E_POINTER;
    *out=NULL;
    if (index>=s->desc.BufferCount) return DXGI_ERROR_INVALID_CALL;
    return res_QueryInterface((ID3D12Resource *)s->buffers[index],id,out);
}
static UINT WINAPI swap_GetCurrentBackBufferIndex(IDXGISwapChain3 *i) { return ((struct swapchain *)i)->index; }
static HRESULT WINAPI swap_GetLastPresentCount(IDXGISwapChain3 *i,UINT *out)
{ if (!out) return E_POINTER; *out=((struct swapchain *)i)->presents; return S_OK; }
static HRESULT WINAPI swap_GetHwnd(IDXGISwapChain3 *i,HWND *out)
{ if (!out) return E_POINTER; *out=((struct swapchain *)i)->hwnd; return S_OK; }
static HRESULT WINAPI swap_GetDesc1(IDXGISwapChain3 *i,DXGI_SWAP_CHAIN_DESC1 *out)
{ if (!out) return E_POINTER; *out=((struct swapchain *)i)->desc; return S_OK; }
static HRESULT WINAPI swap_GetDesc(IDXGISwapChain3 *i,DXGI_SWAP_CHAIN_DESC *out)
{
    struct swapchain *s=(struct swapchain *)i;
    if (!out) return E_POINTER;
    HRESULT hr=IDXGISwapChain_GetDesc(s->backend,out);
    if (SUCCEEDED(hr)) { out->BufferCount=s->desc.BufferCount; out->SwapEffect=s->desc.SwapEffect; }
    return hr;
}
static HRESULT WINAPI swap_GetFullscreenState(IDXGISwapChain3 *i,BOOL *full,IDXGIOutput **target)
{ if (full) *full=FALSE; if (target) *target=NULL; return S_OK; }
static HRESULT WINAPI swap_Present(IDXGISwapChain3 *i,UINT sync,UINT flags)
{
    struct swapchain *s=(struct swapchain *)i;
    struct device *d=s->obj.device;
    if (sync>4 || (flags&~DXGI_PRESENT_TEST)) return DXGI_ERROR_INVALID_CALL;
    if (d->removed) return DXGI_ERROR_DEVICE_REMOVED;
    if (flags&DXGI_PRESENT_TEST) return S_OK;
    AcquireSRWLockExclusive(&d->submit_lock);
    struct resource *r=s->buffers[s->index];
    HRESULT hr=DXGI_ERROR_INVALID_CALL;
    if (r->state==D3D12_RESOURCE_STATE_PRESENT) {
        ID3D11DeviceContext_CopyResource(d->context,(ID3D11Resource *)s->window,(ID3D11Resource *)r->texture);
        hr=IDXGISwapChain_Present(s->backend,0,0);
        if (SUCCEEDED(hr)) {
            s->index=(s->index+1)%s->desc.BufferCount;
            ++s->presents;
        }
    }
    ReleaseSRWLockExclusive(&d->submit_lock);
    return hr;
}
static HRESULT WINAPI swap_Present1(IDXGISwapChain3 *i,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS *params)
{
    if (params && (params->DirtyRectsCount || params->pScrollRect)) return DXGI_ERROR_UNSUPPORTED;
    return swap_Present(i,sync,flags);
}
