/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* ID3D11Texture3D has one subresource per mip. Share the browser resource
 * lifetime and context pins, without exposing a volume as IDXGISurface. */
static const ID3D11Texture3DVtbl d3d_volume_vtbl;
static struct browser_surface *d3d_volume_impl(ID3D11Texture3D *iface)
{
    return CONTAINING_RECORD(iface,struct browser_surface,volume_iface);
}
static BOOL is_volume(ID3D11Resource *r)
{
    return r && r->lpVtbl==(const ID3D11ResourceVtbl *)&d3d_volume_vtbl;
}
static ULONG WINAPI d3d_volume_AddRef(ID3D11Texture3D *iface)
{
    return IDXGISurface_AddRef(&d3d_volume_impl(iface)->iface);
}
static ULONG WINAPI d3d_volume_Release(ID3D11Texture3D *iface)
{
    return IDXGISurface_Release(&d3d_volume_impl(iface)->iface);
}
static HRESULT WINAPI d3d_volume_QueryInterface(ID3D11Texture3D *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild) &&
        !IsEqualGUID(iid,&IID_ID3D11Resource) && !IsEqualGUID(iid,&IID_ID3D11Texture3D)) return E_NOINTERFACE;
    *out=iface;
    d3d_volume_AddRef(iface);
    return S_OK;
}
static void WINAPI d3d_volume_GetDevice(ID3D11Texture3D *iface,ID3D11Device **out)
{
    *out=&d3d_volume_impl(iface)->device->d3d_iface;
    ID3D11Device_AddRef(*out);
}
static void WINAPI d3d_volume_GetType(ID3D11Texture3D *iface,D3D11_RESOURCE_DIMENSION *out)
{
    *out=D3D11_RESOURCE_DIMENSION_TEXTURE3D;
}
static void WINAPI d3d_volume_GetDesc(ID3D11Texture3D *iface,D3D11_TEXTURE3D_DESC *out)
{
    *out=d3d_volume_impl(iface)->volume_desc;
}
static void WINAPI d3d_volume_SetEvictionPriority(ID3D11Texture3D *iface,UINT priority)
{
    d3d_volume_impl(iface)->priority=priority;
}
static UINT WINAPI d3d_volume_GetEvictionPriority(ID3D11Texture3D *iface)
{
    return d3d_volume_impl(iface)->priority;
}
D3D_PRIVATE_METHODS(d3d_volume,ID3D11Texture3D)

static UINT volume_pixel_size(DXGI_FORMAT format)
{
    if (format==DXGI_FORMAT_R8_UNORM || format==DXGI_FORMAT_A8_UNORM) return 1;
    if (format==DXGI_FORMAT_R8G8_UNORM || format==DXGI_FORMAT_R16_FLOAT) return 2;
    if (format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM ||
        format==DXGI_FORMAT_R16G16_FLOAT || srgb_color(format)) return 4;
    if (format==DXGI_FORMAT_R16G16B16A16_FLOAT) return 8;
    return 0;
}
static D3D11_BOX volume_extent(const D3D11_TEXTURE3D_DESC *d,UINT level)
{
    return (D3D11_BOX){0,0,0,max(1,d->Width>>level),max(1,d->Height>>level),max(1,d->Depth>>level)};
}
static UINT volume_row(DXGI_FORMAT format,UINT width)
{
    const UINT block=bc_block_size(format);
    return block ? ((width+3)/4)*block : width*volume_pixel_size(format);
}
static UINT volume_rows(DXGI_FORMAT format,UINT height)
{
    return bc_block_size(format) ? (height+3)/4 : height;
}
static BOOL volume_box_aligned(DXGI_FORMAT format,D3D11_BOX extent,D3D11_BOX r)
{
    return !bc_block_size(format) || (!(r.left%4 || r.top%4) &&
        (!(r.right%4) || r.right==extent.right) && (!(r.bottom%4) || r.bottom==extent.bottom));
}
static UINT volume_span(UINT w,UINT h,UINT depth,DXGI_FORMAT format,UINT row_pitch,UINT slice_pitch)
{
    const UINT64 row=volume_row(format,w),slice=(UINT64)(volume_rows(format,h)-1)*row_pitch+row;
    if (row_pitch<row || (depth>1 && slice_pitch<slice)) return 0;
    const UINT64 span=(UINT64)(depth-1)*slice_pitch+slice;
    return span<=67108864 ? (UINT)span : 0;
}
static HRESULT upload_volume(struct browser_surface *s,UINT level,const D3D11_BOX *box,
        const void *data,UINT row_pitch,UINT slice_pitch)
{
    const D3D11_TEXTURE3D_DESC *d=&s->volume_desc;
    const D3D11_BOX extent=volume_extent(d,level),r=box ? *box : extent;
    if (r.left>=r.right || r.top>=r.bottom || r.front>=r.back) return S_OK;
    if (!data || r.right>extent.right || r.bottom>extent.bottom || r.back>extent.back) return E_INVALIDARG;
    const UINT w=r.right-r.left,h=r.bottom-r.top,depth=r.back-r.front;
    if (!volume_box_aligned(d->Format,extent,r)) return E_INVALIDARG;
    const UINT span=volume_span(w,h,depth,d->Format,row_pitch,slice_pitch);
    if (!span) return E_INVALIDARG;
    const struct { UINT x,y,z,depth,level_format,slice_pitch; UINT64 pixels; } upload={
        r.left,r.top,r.front,depth,level|(d->Format<<16),slice_pitch,(UINT_PTR)data};
    _Static_assert(sizeof(upload)==32,"volume upload descriptor");
    const UINT status=gfx_call((struct gfx_request){GFX_UPLOAD_VOLUME,s->resource,w,h,row_pitch,span,(UINT_PTR)&upload});
    if (!status) s->uploaded=TRUE;
    return bridge_status(status);
}
static HRESULT WINAPI d3d_device_CreateTexture3D(ID3D11Device *iface,const D3D11_TEXTURE3D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *initial,ID3D11Texture3D **out)
{
    if (out) *out=NULL;
    if (!desc || !desc->Width || !desc->Height || !desc->Depth || desc->Format==DXGI_FORMAT_UNKNOWN)
        return E_INVALIDARG;
    D3D11_TEXTURE3D_DESC d=*desc;
    const UINT largest=max(max(d.Width,d.Height),d.Depth);
    const UINT64 texels=(UINT64)d.Width*d.Height*d.Depth;
    if (largest>D3D11_REQ_TEXTURE3D_U_V_OR_W_DIMENSION || texels>16777216 ||
        texels*volume_pixel_size(d.Format)>67108864)
        return DXGI_ERROR_UNSUPPORTED;
    const UINT full=wined3d_log2i(largest)+1;
    if (d.MipLevels>full) return E_INVALIDARG;
    if (!d.MipLevels) d.MipLevels=full;
    const UINT block=bc_block_size(d.Format);
    if ((!block && !volume_pixel_size(d.Format)) || (d.MiscFlags&~D3D11_RESOURCE_MISC_GENERATE_MIPS) ||
        (d.BindFlags&~(D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET))) return DXGI_ERROR_UNSUPPORTED;
    const BOOL target=(d.BindFlags&D3D11_BIND_RENDER_TARGET)!=0;
    const BOOL generate=(d.MiscFlags&D3D11_RESOURCE_MISC_GENERATE_MIPS)!=0;
    if (generate && (!target || !(d.BindFlags&D3D11_BIND_SHADER_RESOURCE))) return E_INVALIDARG;
    if (target && (block || d.Format==DXGI_FORMAT_A8_UNORM || srgb_color(d.Format))) return DXGI_ERROR_UNSUPPORTED;
    if (target && d.Usage!=D3D11_USAGE_DEFAULT) return E_INVALIDARG;
    if (block && (d.Width%4 || d.Height%4)) return E_INVALIDARG;
    if (d.Usage==D3D11_USAGE_STAGING) {
        if (d.BindFlags || !d.CPUAccessFlags || (d.CPUAccessFlags&~(D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE)))
            return E_INVALIDARG;
    } else if (d.Usage==D3D11_USAGE_DYNAMIC) {
        if (d.CPUAccessFlags!=D3D11_CPU_ACCESS_WRITE || d.MipLevels!=1) return E_INVALIDARG;
    } else if (d.Usage==D3D11_USAGE_IMMUTABLE || d.Usage==D3D11_USAGE_DEFAULT) {
        if (d.CPUAccessFlags || (d.Usage==D3D11_USAGE_IMMUTABLE && !initial)) return E_INVALIDARG;
    } else return E_INVALIDARG;

    if (initial) for (UINT i=0;i<d.MipLevels;i++) {
        D3D11_BOX r=volume_extent(&d,i);
        if (!initial[i].pSysMem || !volume_span(r.right,r.bottom,r.back,d.Format,
            initial[i].SysMemPitch,initial[i].SysMemSlicePitch)) return E_INVALIDARG;
    }
    if (!out) return S_FALSE;
    struct browser_surface *s=heap_alloc(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    memset(s,0,sizeof(*s));
    s->volume_desc=d;
    s->volume_iface.lpVtbl=&d3d_volume_vtbl;
    s->priority=DXGI_RESOURCE_PRIORITY_NORMAL;
    s->pitch=volume_row(d.Format,d.Width);
    s->span=s->pitch*volume_rows(d.Format,d.Height);
    if (d.Usage==D3D11_USAGE_DYNAMIC && !(s->staging=heap_alloc(s->span*d.Depth))) {
        heap_free(s);
        return E_OUTOFMEMORY;
    }
    const UINT resource=gfx_call((struct gfx_request){.command=GFX_ALLOCATE_VOLUME,
        .width=d.Width,.height=d.Height,.pitch=d.Depth|(target ? 0x8000 : 0)|(generate ? 0x4000 : 0)|
            (d.MipLevels<<16)|((UINT)d.Format<<24)});
    if (!resource || resource>0x7fffffffu) {
        heap_free(s->staging);
        heap_free(s);
        return resource ? bridge_status(resource) : E_FAIL;
    }
    const DXGI_SURFACE_DESC size={d.Width,d.Height,d.Format,{1,0}};
    register_surface(s,&d3d_device_impl(iface)->iface,&size,resource,FALSE);
    if (initial) for (UINT i=0;i<d.MipLevels;i++) {
        HRESULT hr=upload_volume(s,i,NULL,initial[i].pSysMem,initial[i].SysMemPitch,initial[i].SysMemSlicePitch);
        if (FAILED(hr)) {
            d3d_volume_Release(&s->volume_iface);
            return hr;
        }
    }
    *out=&s->volume_iface;
    return S_OK;
}

/* One source/destination pair per level keeps the WebGPU copy on the GPU.
 * A slice is a Z coordinate within the subresource, not an array index. */
static void copy_volume(ID3D11DeviceContext *iface,ID3D11Resource *destination,UINT level,
        UINT x,UINT y,UINT z,ID3D11Resource *source,UINT from,const D3D11_BOX *box,BOOL entire)
{
    if (!is_volume(source) || !is_volume(destination)) return;
    struct browser_surface *src=d3d_volume_impl((ID3D11Texture3D *)source);
    struct browser_surface *dst=d3d_volume_impl((ID3D11Texture3D *)destination);
    const D3D11_TEXTURE3D_DESC *s=&src->volume_desc,*d=&dst->volume_desc;
    if (src->device!=d3d_context_impl(iface)->device || src->device!=dst->device ||
        d->Usage==D3D11_USAGE_IMMUTABLE || d->Format!=s->Format || from>=s->MipLevels ||
        level>=d->MipLevels || (src==dst && from==level)) return;
    if (entire && (s->Width!=d->Width || s->Height!=d->Height || s->Depth!=d->Depth ||
                   s->MipLevels!=d->MipLevels)) return;
    if (InterlockedCompareExchange(&src->busy,2,0)) return;
    if (src!=dst && InterlockedCompareExchange(&dst->busy,2,0)) {
        InterlockedExchange(&src->busy,0);
        return;
    }
    for (UINT i=0;i<(entire ? s->MipLevels : 1);i++) {
        const D3D11_BOX a=volume_extent(s,from+i),b=volume_extent(d,level+i),r=box ? *box : a;
        if (r.left>=r.right || r.top>=r.bottom || r.front>=r.back ||
            r.right>a.right || r.bottom>a.bottom || r.back>a.back) break;
        const UINT w=r.right-r.left,h=r.bottom-r.top,depth=r.back-r.front;
        if (w>b.right || h>b.bottom || depth>b.back || x>b.right-w || y>b.bottom-h || z>b.back-depth) break;
        if (!volume_box_aligned(s->Format,a,r) ||
            !volume_box_aligned(d->Format,b,(D3D11_BOX){x,y,z,x+w,y+h,z+depth})) break;
        const UINT region[]={from+i,r.left,r.top,r.front,w,h,depth,level+i,x,y,z};
        if (gfx_call((struct gfx_request){.command=GFX_COPY_VOLUME,.resource=dst->resource,
                .width=src->resource,.bytes=sizeof(region),.address=(UINT_PTR)region})) break;
        dst->uploaded=TRUE;
    }
    if (src!=dst) InterlockedExchange(&dst->busy,0);
    InterlockedExchange(&src->busy,0);
}

static HRESULT map_volume(ID3D11DeviceContext *iface,struct browser_surface *s,UINT index,D3D11_MAP mode,
        UINT flags,D3D11_MAPPED_SUBRESOURCE *mapped)
{
    const D3D11_TEXTURE3D_DESC *d=&s->volume_desc;
    if (index>=d->MipLevels || flags || s->device!=d3d_context_impl(iface)->device) return E_INVALIDARG;
    if (d->Usage==D3D11_USAGE_STAGING) {
        if ((mode!=D3D11_MAP_READ && mode!=D3D11_MAP_WRITE && mode!=D3D11_MAP_READ_WRITE) ||
            (mode!=D3D11_MAP_WRITE && !(d->CPUAccessFlags&D3D11_CPU_ACCESS_READ)) ||
            (mode!=D3D11_MAP_READ && !(d->CPUAccessFlags&D3D11_CPU_ACCESS_WRITE))) return E_INVALIDARG;
    } else if (d->Usage!=D3D11_USAGE_DYNAMIC || mode!=D3D11_MAP_WRITE_DISCARD) return E_INVALIDARG;
    if (InterlockedCompareExchange(&s->busy,2,0)) return DXGI_ERROR_INVALID_CALL;
    D3D11_BOX r=volume_extent(d,index);
    UINT row=volume_row(d->Format,r.right),slice=volume_rows(d->Format,r.bottom)*row,bytes=r.back*slice;
    HRESULT hr=S_OK;
    if (d->Usage==D3D11_USAGE_STAGING) {
        s->staging=heap_alloc(bytes);
        if (!s->staging) hr=E_OUTOFMEMORY;
        else if (s->uploaded) hr=bridge_status(gfx_call((struct gfx_request){.command=GFX_READBACK,
            .resource=s->resource,.width=index+1,.bytes=bytes,.address=(UINT_PTR)s->staging}));
        else memset(s->staging,0,bytes);
        if (FAILED(hr)) {
            heap_free(s->staging);
            s->staging=NULL;
            InterlockedExchange(&s->busy,0);
            return hr;
        }
    }
    s->volume_map=index;
    s->volume_mode=mode;
    *mapped=(D3D11_MAPPED_SUBRESOURCE){s->staging,row,slice};
    InterlockedExchange(&s->busy,1);
    return S_OK;
}
static void unmap_volume(ID3D11DeviceContext *iface,struct browser_surface *s,UINT index)
{
    if (s->device!=d3d_context_impl(iface)->device || InterlockedCompareExchange(&s->busy,2,1)!=1)
        return;
    if (index!=s->volume_map) {
        InterlockedExchange(&s->busy,1);
        return;
    }
    HRESULT hr=S_OK;
    if (s->volume_mode!=D3D11_MAP_READ) {
        D3D11_BOX r=volume_extent(&s->volume_desc,index);
        UINT pitch=volume_row(s->volume_desc.Format,r.right);
        hr=upload_volume(s,index,NULL,s->staging,pitch,pitch*volume_rows(s->volume_desc.Format,r.bottom));
    }
    if (s->volume_desc.Usage==D3D11_USAGE_STAGING) {
        heap_free(s->staging);
        s->staging=NULL;
    }
    InterlockedExchange(&s->busy,0);
    if (FAILED(hr)) d3d_fixture_unsupported();
}
