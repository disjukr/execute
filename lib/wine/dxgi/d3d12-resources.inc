/* SPDX-License-Identifier: LGPL-2.1-or-later
 * GPU virtual addresses are per-device ranges. Resolve each view against a
 * live resource and check its complete extent before reading upload memory. */
/* Keep Wine vkd3d's layout math, including the unpadded last row, mip/layer
 * order and separate depth and stencil planes. No VkDevice is involved. */
struct vkd3d_format {
    DXGI_FORMAT format;
    UINT byte_count,block_width,block_height,block_byte_count,plane_count;
};
static const struct vkd3d_format *vkd3d_get_format(struct device *,DXGI_FORMAT,bool);
static HRESULT d3d12_resource_validate_desc(const D3D12_RESOURCE_DESC *desc,struct device *d,UINT flags)
{
    if (!desc->Width || !desc->Height || !desc->DepthOrArraySize || !desc->MipLevels ||
        desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality) return E_INVALIDARG;
    if (desc->Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)
        return desc->Width<=268435456 && desc->Format==DXGI_FORMAT_UNKNOWN && desc->Height==1 &&
            desc->DepthOrArraySize==1 && desc->MipLevels==1 && desc->Layout==D3D12_TEXTURE_LAYOUT_ROW_MAJOR ?
            S_OK : E_INVALIDARG;
    if (desc->Format==DXGI_FORMAT_UNKNOWN || desc->Dimension<D3D12_RESOURCE_DIMENSION_TEXTURE1D ||
        desc->Dimension>D3D12_RESOURCE_DIMENSION_TEXTURE3D ||
        (desc->Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE1D && desc->Height!=1) ||
        desc->Width>16384 || desc->Height>16384 || desc->DepthOrArraySize>2048) return E_INVALIDARG;
    UINT edge=max(desc->Width,desc->Height);
    if (desc->Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D) {
        edge=max(edge,desc->DepthOrArraySize);
        if (edge>2048) return E_INVALIDARG;
    }
    return desc->MipLevels>32-__builtin_clz(edge) ? E_INVALIDARG : S_OK;
}
#define VKD3D_VALIDATE_FORCE_ALLOW_DS 1
#define WARN(...)
#include "vkd3d-footprints.inc"
#undef WARN
#undef VKD3D_VALIDATE_FORCE_ALLOW_DS
static const struct vkd3d_format *vkd3d_get_format(struct device *d,DXGI_FORMAT format,bool depth)
{
    for (UINT n=0;n<ARRAYSIZE(copy_formats);n++)
        if (copy_formats[n].format==format) return &copy_formats[n];
    return NULL;
}
static void WINAPI dev_GetCopyableFootprints(ID3D12Device *device,const D3D12_RESOURCE_DESC *desc,
        UINT first,UINT count,UINT64 base,D3D12_PLACED_SUBRESOURCE_FOOTPRINT *layouts,
        UINT *rows,UINT64 *sizes,UINT64 *total)
{
    if (!desc) { if (total) *total=UINT64_MAX; return; }
    d3d12_device_get_copyable_footprints((struct device *)device,desc,first,count,base,layouts,rows,sizes,total);
}

struct resource {
    struct object obj;
    D3D12_HEAP_PROPERTIES props;
    D3D12_RESOURCE_DESC desc;
    D3D12_RESOURCE_STATES state;
    ID3D11Texture2D *texture,*staging;
    ID3D11RenderTargetView *rtv;
    ID3D11DepthStencilView *dsv;
    BYTE *bytes;
    LONG maps;
    UINT64 address;
    struct resource *next;
    ID3D11Buffer *stream;
    UINT stream_offset,stream_bytes;
    BOOL dirty;
};
struct heap {
    struct object obj;
    D3D12_DESCRIPTOR_HEAP_DESC desc;
    struct heap *next;
    struct resource *slots[];
};
static void destroy_res(struct object *o)
{
    struct resource *r=(struct resource *)o;
    struct device *d=o->device;
    if (r->address) {
        AcquireSRWLockExclusive(&d->lock);
        struct resource **p=&d->buffers;
        while (*p && *p!=r) p=&(*p)->next;
        if (*p) *p=r->next;
        ReleaseSRWLockExclusive(&d->lock);
    }
    if (r->stream) ID3D11Buffer_Release(r->stream);
    if (r->rtv) ID3D11RenderTargetView_Release(r->rtv);
    if (r->dsv) ID3D11DepthStencilView_Release(r->dsv);
    if (r->texture) ID3D11Texture2D_Release(r->texture);
    if (r->staging) ID3D11Texture2D_Release(r->staging);
    release_mem(r->bytes);
}
static HRESULT make_texture(struct resource *r)
{
    const D3D12_RESOURCE_DESC *p=&r->desc;
    if (r->props.Type!=D3D12_HEAP_TYPE_DEFAULT || p->Width>2048 || p->Height>2048 ||
        p->Layout!=D3D12_TEXTURE_LAYOUT_UNKNOWN) return E_NOTIMPL;
    BOOL depth=p->Flags==D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    if (!depth && p->Flags!=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) return E_NOTIMPL;
    D3D11_TEXTURE2D_DESC t={.Width=p->Width,.Height=p->Height,.ArraySize=1,.MipLevels=1,.Format=p->Format,
        .SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,.BindFlags=depth?D3D11_BIND_DEPTH_STENCIL:D3D11_BIND_RENDER_TARGET};
    return ID3D11Device_CreateTexture2D(r->obj.device->gfx,&t,NULL,&r->texture);
}
static HRESULT WINAPI dev_CreateCommittedResource(ID3D12Device *i,const D3D12_HEAP_PROPERTIES *hp,
        D3D12_HEAP_FLAGS flags,const D3D12_RESOURCE_DESC *p,D3D12_RESOURCE_STATES initial,
        const D3D12_CLEAR_VALUE *clear,REFIID id,void **out)
{
    struct device *d=(struct device *)i;
    if (out) *out=NULL;
    if (!p || !hp || !p->Width || !p->Height || (clear && clear->Format!=p->Format)) return E_INVALIDARG;
    if (flags || p->DepthOrArraySize!=1 || p->MipLevels!=1 || p->SampleDesc.Count!=1 || p->SampleDesc.Quality ||
        hp->CreationNodeMask>1 || hp->VisibleNodeMask>1) return E_NOTIMPL;
    struct resource *r=new_object(d,sizeof(*r),&res_vtbl,destroy_res);
    if (!r) return E_OUTOFMEMORY;
    r->desc=*p;
    r->props=*hp;
    r->state=initial;
    HRESULT hr=E_NOTIMPL;
    if (p->Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D) hr=make_texture(r);
    if (p->Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && p->Height==1 && !clear && !p->Flags &&
        p->Format==DXGI_FORMAT_UNKNOWN && p->Layout==D3D12_TEXTURE_LAYOUT_ROW_MAJOR &&
        ((hp->Type==D3D12_HEAP_TYPE_UPLOAD && initial==D3D12_RESOURCE_STATE_GENERIC_READ) ||
         (hp->Type==D3D12_HEAP_TYPE_READBACK && initial==D3D12_RESOURCE_STATE_COPY_DEST))) {
        if (p->Width>268435456 || !(r->bytes=allocate(p->Width))) hr=E_OUTOFMEMORY;
        else {
            AcquireSRWLockExclusive(&d->lock);
            r->address=d->address;
            d->address+=(p->Width+65535)&~65535ull;
            r->next=d->buffers;
            d->buffers=r;
            ReleaseSRWLockExclusive(&d->lock);
            hr=S_OK;
        }
    }
    if (FAILED(hr)) { drop(r); return hr; }
    return publish(r,id,out);
}
static D3D12_RESOURCE_DESC *WINAPI res_GetDesc(ID3D12Resource *i,D3D12_RESOURCE_DESC *out)
{ *out=((struct resource *)i)->desc; return out; }
static D3D12_GPU_VIRTUAL_ADDRESS WINAPI res_GetGPUVirtualAddress(ID3D12Resource *i)
{ return ((struct resource *)i)->address; }
static HRESULT WINAPI res_GetHeapProperties(ID3D12Resource *i,D3D12_HEAP_PROPERTIES *props,D3D12_HEAP_FLAGS *flags)
{
    if (props) *props=((struct resource *)i)->props;
    if (flags) *flags=D3D12_HEAP_FLAG_NONE;
    return S_OK;
}
static HRESULT WINAPI res_Map(ID3D12Resource *i,UINT sub,const D3D12_RANGE *range,void **out)
{
    struct resource *r=(struct resource *)i;
    if (out) *out=NULL;
    if (!r->bytes || sub || (range && range->End>range->Begin && range->End>r->desc.Width)) return E_INVALIDARG;
    InterlockedIncrement(&r->maps);
    if (out) *out=r->bytes;
    return S_OK;
}
static void WINAPI res_Unmap(ID3D12Resource *i,UINT sub,const D3D12_RANGE *range)
{
    struct resource *r=(struct resource *)i;
    if (!r->bytes || sub || !r->maps) return;
    if (!range || range->End>range->Begin) r->dirty=TRUE;
    InterlockedDecrement(&r->maps);
}
static struct resource *find_buffer(struct device *d,UINT64 base,UINT64 length)
{
    AcquireSRWLockShared(&d->lock);
    struct resource *r=d->buffers;
    while (r && (r->props.Type!=D3D12_HEAP_TYPE_UPLOAD || base<r->address ||
            length>r->desc.Width || base-r->address>r->desc.Width-length))
        r=r->next;
    if (r) retain(r);
    ReleaseSRWLockShared(&d->lock);
    return r;
}
/* A mapped upload can change after Close. Read it when the queue executes,
 * not when recording the command. Unmapped static streams stay GPU-resident. */
static HRESULT stream_buffer(struct resource *r,UINT offset,UINT bytes,ID3D11Buffer **out)
{
    if (!bytes || offset>r->desc.Width || bytes>r->desc.Width-offset) return E_INVALIDARG;
    if (r->stream && (r->maps || r->dirty || offset!=r->stream_offset || bytes!=r->stream_bytes)) {
        ID3D11Buffer_Release(r->stream);
        r->stream=NULL;
    }
    if (!r->stream) {
        D3D11_BUFFER_DESC desc={.ByteWidth=bytes,.Usage=D3D11_USAGE_IMMUTABLE,.BindFlags=D3D11_BIND_VERTEX_BUFFER};
        D3D11_SUBRESOURCE_DATA data={.pSysMem=r->bytes+offset};
        HRESULT hr=ID3D11Device_CreateBuffer(r->obj.device->gfx,&desc,&data,&r->stream);
        if (FAILED(hr)) return hr;
        r->stream_offset=offset;
        r->stream_bytes=bytes;
        r->dirty=FALSE;
    }
    *out=r->stream;
    return S_OK;
}
static void destroy_heap(struct object *o)
{
    struct heap *h=(struct heap *)o;
    struct device *d=o->device;
    AcquireSRWLockExclusive(&d->lock);
    struct heap **p=&d->heaps;
    while (*p && *p!=h) p=&(*p)->next;
    if (*p) *p=h->next;
    ReleaseSRWLockExclusive(&d->lock);
    for (UINT i=0;i<h->desc.NumDescriptors;++i) drop(h->slots[i]);
}
static HRESULT WINAPI dev_CreateDescriptorHeap(ID3D12Device *i,const D3D12_DESCRIPTOR_HEAP_DESC *desc,
                                               REFIID id,void **out)
{
    struct device *d=(struct device *)i;
    if (out) *out=NULL;
    if (!desc || !desc->NumDescriptors || desc->NumDescriptors>1048576 || desc->NodeMask>1) return E_INVALIDARG;
    if (desc->Flags || (desc->Type!=D3D12_DESCRIPTOR_HEAP_TYPE_RTV && desc->Type!=D3D12_DESCRIPTOR_HEAP_TYPE_DSV))
        return E_NOTIMPL;
    struct heap *h=new_object(d,sizeof(*h)+desc->NumDescriptors*sizeof(h->slots[0]),&heap_vtbl,destroy_heap);
    if (!h) return E_OUTOFMEMORY;
    h->desc=*desc;
    AcquireSRWLockExclusive(&d->lock);
    h->next=d->heaps;
    d->heaps=h;
    ReleaseSRWLockExclusive(&d->lock);
    return publish(h,id,out);
}
static D3D12_DESCRIPTOR_HEAP_DESC *WINAPI heap_GetDesc(ID3D12DescriptorHeap *i,D3D12_DESCRIPTOR_HEAP_DESC *out)
{ *out=((struct heap *)i)->desc; return out; }
static D3D12_CPU_DESCRIPTOR_HANDLE *WINAPI heap_GetCPUDescriptorHandleForHeapStart(ID3D12DescriptorHeap *i,
        D3D12_CPU_DESCRIPTOR_HANDLE *out)
{ out->ptr=(SIZE_T)((struct heap *)i)->slots; return out; }
static UINT WINAPI dev_GetDescriptorHandleIncrementSize(ID3D12Device *i,D3D12_DESCRIPTOR_HEAP_TYPE type)
{ return type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV || type==D3D12_DESCRIPTOR_HEAP_TYPE_DSV ? sizeof(void *) : 0; }
static struct resource **descriptor(struct device *d,D3D12_CPU_DESCRIPTOR_HANDLE at,D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    if (!at.ptr || at.ptr%sizeof(void *)) return NULL;
    for (struct heap *h=d->heaps;h;h=h->next) {
        SIZE_T n=(at.ptr-(SIZE_T)h->slots)/sizeof(void *);
        if (type==h->desc.Type && n<h->desc.NumDescriptors) return &h->slots[n];
    }
    return NULL;
}
static struct resource *read_view(struct device *d,D3D12_CPU_DESCRIPTOR_HANDLE handle,BOOL depth)
{
    AcquireSRWLockShared(&d->lock);
    struct resource **ptr=descriptor(d,handle,depth ? D3D12_DESCRIPTOR_HEAP_TYPE_DSV : D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    struct resource *r=ptr ? *ptr : NULL;
    if (r) retain(r);
    ReleaseSRWLockShared(&d->lock);
    return r;
}
static void write_view(struct device *d,ID3D12Resource *i,D3D12_CPU_DESCRIPTOR_HANDLE handle,BOOL depth)
{
    struct resource *r=(struct resource *)i,*old=NULL;
    if (r && (!valid_child(d,r,&res_vtbl) || !r->texture)) { fail_device(d,E_INVALIDARG); return; }
    AcquireSRWLockExclusive(&d->lock);
    struct resource **ptr=descriptor(d,handle,depth ? D3D12_DESCRIPTOR_HEAP_TYPE_DSV : D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    HRESULT hr=ptr ? S_OK : E_INVALIDARG;
    if (SUCCEEDED(hr) && r) {
        if (depth && !r->dsv)
            hr=ID3D11Device_CreateDepthStencilView(d->gfx,(ID3D11Resource *)r->texture,NULL,&r->dsv);
        if (!depth && !r->rtv)
            hr=ID3D11Device_CreateRenderTargetView(d->gfx,(ID3D11Resource *)r->texture,NULL,&r->rtv);
    }
    if (SUCCEEDED(hr)) {
        if (r) retain(r);
        old=*ptr;
        *ptr=r;
    }
    ReleaseSRWLockExclusive(&d->lock);
    drop(old);
    if (FAILED(hr)) fail_device(d,hr);
}
static void WINAPI dev_CreateRenderTargetView(ID3D12Device *i,ID3D12Resource *r,
        const D3D12_RENDER_TARGET_VIEW_DESC *desc,D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (desc && (desc->ViewDimension!=D3D12_RTV_DIMENSION_TEXTURE2D || desc->Texture2D.MipSlice ||
        desc->Texture2D.PlaneSlice || (r && desc->Format && desc->Format!=((struct resource *)r)->desc.Format)))
        return unsupported(i);
    write_view((struct device *)i,r,h,FALSE);
}
static void WINAPI dev_CreateDepthStencilView(ID3D12Device *i,ID3D12Resource *r,
        const D3D12_DEPTH_STENCIL_VIEW_DESC *desc,D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (desc && (desc->ViewDimension!=D3D12_DSV_DIMENSION_TEXTURE2D || desc->Texture2D.MipSlice ||
        desc->Flags || (r && desc->Format && desc->Format!=((struct resource *)r)->desc.Format)))
        return unsupported(i);
    write_view((struct device *)i,r,h,TRUE);
}
