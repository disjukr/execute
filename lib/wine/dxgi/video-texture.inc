/* NV12 surfaces for the D3D11 video device. The Y and interleaved UV planes
 * share a row pitch. Each array slice can refer to a pending decoder picture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct video_stream {
    LONG refs;
    UINT handle;
    INT64 serial;
    UINT width,height;
    struct av1_state *av1;
};
static struct av1_state *av1_create(void);
static void av1_free(struct av1_state *);
static BOOL av1_access(struct video_stream *,INT64,BOOL);
struct video_slice {
    struct video_stream *stream;
    INT64 serial;
    BYTE *data;
    LONG mapped;
    UINT64 revision;
};
struct video_planes {
    UINT count;
    CRITICAL_SECTION lock;
    struct video_slice slice[];
};
static void video_stream_release(struct video_stream *stream)
{
    if (stream && !InterlockedDecrement(&stream->refs)) {
        av1_free(stream->av1);
        video_close(stream->handle);
        heap_free(stream);
    }
}
static void video_discard(struct video_slice *slice)
{
    if (!slice->stream) return;
    if (av1_access(slice->stream,slice->serial,TRUE))
        video_request(VIDEO_DROP_FRAME,&(struct video_request){
            .handle=slice->stream->handle,.timestamp=slice->serial});
    video_stream_release(slice->stream);
    slice->stream=NULL;
}
static void video_free_planes(struct video_planes *planes)
{
    for (UINT i=0;i<planes->count;i++) {
        video_discard(&planes->slice[i]);
        heap_free(planes->slice[i].data);
    }
    DeleteCriticalSection(&planes->lock);
    heap_free(planes);
}
static struct browser_surface *video_texture(ID3D11Resource *resource)
{
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl) return NULL;
    struct browser_surface *s=d3d_texture_impl((ID3D11Texture2D *)resource);
    return s->video ? s : NULL;
}
static void video_blit(BYTE *dst,UINT dst_pitch,UINT dst_height,UINT x,UINT y,
        const BYTE *src,UINT src_pitch,UINT src_height,UINT left,UINT top,UINT w,UINT h)
{
    for (UINT i=0;i<h;i++)
        memcpy(dst+(SIZE_T)(y+i)*dst_pitch+x,src+(SIZE_T)(top+i)*src_pitch+left,w);
    dst+=(SIZE_T)dst_height*dst_pitch;
    src+=(SIZE_T)src_height*src_pitch;
    for (UINT i=0;i<h/2;i++)
        memcpy(dst+(SIZE_T)(y/2+i)*dst_pitch+x,src+(SIZE_T)(top/2+i)*src_pitch+left,w);
}
/* Caller holds the planes lock. Materialize only on actual CPU/GPU use.
 * D3D can submit an entire prediction sequence before reading the first frame. */
static BYTE *video_pixels(struct browser_surface *s,UINT index,BOOL discard)
{
    struct video_slice *slice=&s->video->slice[index];
    if (discard) video_discard(slice);
    if (!slice->data) {
        if (!(slice->data=heap_alloc(s->span))) return NULL;
        memset(slice->data,0,s->span);
    }
    if (slice->stream) {
        struct video_stream *stream=slice->stream;
        if (!av1_access(stream,slice->serial,FALSE)) return NULL;
        UINT n=stream->width*stream->height/2*3;
        BYTE *data=s->span==n ? slice->data : heap_alloc(n);
        if (!data) return NULL;
        BOOL ok=video_request(VIDEO_GET_FRAME,&(struct video_request){.handle=stream->handle,
            .timestamp=slice->serial,.length=n,.data=data});
        if (data!=slice->data) {
            if (ok) video_blit(slice->data,s->pitch,s->desc.Height,0,0,data,stream->width,
                stream->height,0,0,stream->width,stream->height);
            heap_free(data);
        }
        video_stream_release(stream);
        slice->stream=NULL;
        if (!ok) return NULL;
    }
    return slice->data;
}
static BOOL video_box(const struct browser_surface *s,const D3D11_BOX *box)
{
    return box->left<box->right && box->top<box->bottom && !box->front && box->back==1 &&
        box->right<=s->desc.Width && box->bottom<=s->desc.Height &&
        !((box->left|box->top|box->right|box->bottom)&1);
}
static BOOL video_update(struct browser_surface *s,UINT index,const D3D11_BOX *region,const void *data,UINT pitch)
{
    const D3D11_BOX b=region ? *region : (D3D11_BOX){0,0,0,s->desc.Width,s->desc.Height,1};
    if (index>=s->video->count || !data || !video_box(s,&b) || pitch<b.right-b.left) return FALSE;
    EnterCriticalSection(&s->video->lock);
    BYTE *dst=video_pixels(s,index,!region);
    if (dst) video_blit(dst,s->pitch,s->desc.Height,b.left,b.top,data,pitch,b.bottom-b.top,
        0,0,b.right-b.left,b.bottom-b.top);
    if (dst) ++s->video->slice[index].revision;
    LeaveCriticalSection(&s->video->lock);
    return !!dst;
}
static HRESULT video_texture_create(ID3D11Device *device,const D3D11_TEXTURE2D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *initial,ID3D11Texture2D **out)
{
    UINT w=desc->Width,h=desc->Height,count=desc->ArraySize;
    if (!w || !h || (w|h)&1 || w>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        h>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || !count || count>D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION ||
        desc->MipLevels>1 || desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
        desc->MiscFlags&~(D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_NTHANDLE) ||
        desc->BindFlags&~(D3D11_BIND_DECODER|D3D11_BIND_VIDEO_ENCODER|D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET))
        return E_INVALIDARG;
    if (desc->Usage==D3D11_USAGE_STAGING) {
        if (desc->BindFlags || desc->MiscFlags || !desc->CPUAccessFlags ||
            desc->CPUAccessFlags&~(D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE)) return E_INVALIDARG;
    } else if (desc->Usage!=D3D11_USAGE_DEFAULT || desc->CPUAccessFlags) return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct browser_surface *s=heap_alloc(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    memset(s,0,sizeof(*s));
    size_t bytes=sizeof(*s->video)+count*sizeof(struct video_slice);
    if (!(s->video=heap_alloc(bytes))) { heap_free(s); return E_OUTOFMEMORY; }
    memset(s->video,0,bytes);
    s->video->count=count;
    InitializeCriticalSection(&s->video->lock);
    s->texture_desc=*desc;
    s->texture_desc.MipLevels=1;
    s->texture_iface.lpVtbl=&d3d_texture_vtbl;
    s->shared_iface.lpVtbl=&shared_resource_vtbl;
    s->priority=DXGI_RESOURCE_PRIORITY_NORMAL;
    s->pitch=w;
    s->span=w*h/2*3;
    DXGI_SURFACE_DESC info={w,h,DXGI_FORMAT_NV12,{1,0}};
    register_surface(s,&d3d_device_impl(device)->iface,&info,0,desc->Usage==D3D11_USAGE_STAGING);
    if (initial) for (UINT i=0;i<count;i++) {
        if (!video_update(s,i,NULL,initial[i].pSysMem,initial[i].SysMemPitch)) {
            IDXGISurface_Release(&s->iface);
            return E_INVALIDARG;
        }
    }
    *out=&s->texture_iface;
    return S_OK;
}
static HRESULT video_map(ID3D11DeviceContext *ctx,struct browser_surface *s,UINT index,D3D11_MAP mode,
        UINT flags,D3D11_MAPPED_SUBRESOURCE *mapped)
{
    if (s->device!=d3d_context_impl(ctx)->device || index>=s->video->count ||
        flags&~D3D11_MAP_FLAG_DO_NOT_WAIT || mode<D3D11_MAP_READ || mode>D3D11_MAP_READ_WRITE ||
        (mode!=D3D11_MAP_WRITE && !(s->texture_desc.CPUAccessFlags&D3D11_CPU_ACCESS_READ)) ||
        (mode!=D3D11_MAP_READ && !(s->texture_desc.CPUAccessFlags&D3D11_CPU_ACCESS_WRITE))) return E_INVALIDARG;
    struct video_slice *slice=&s->video->slice[index];
    if (InterlockedCompareExchange(&slice->mapped,1,0)) return DXGI_ERROR_INVALID_CALL;
    EnterCriticalSection(&s->video->lock);
    BYTE *data=video_pixels(s,index,FALSE);
    LeaveCriticalSection(&s->video->lock);
    if (!data) {
        InterlockedExchange(&slice->mapped,0);
        return E_FAIL;
    }
    *mapped=(D3D11_MAPPED_SUBRESOURCE){data,s->pitch,s->span};
    return S_OK;
}
static BOOL video_copy(ID3D11DeviceContext *ctx,ID3D11Resource *destination,UINT di,UINT x,UINT y,UINT z,
        ID3D11Resource *source,UINT si,const D3D11_BOX *region,BOOL all)
{
    struct browser_surface *dst=video_texture(destination),*src=video_texture(source);
    if (!src && !dst) return FALSE;
    if (!src || !dst || z || ((x|y)&1) || dst->device!=src->device || dst->device!=d3d_context_impl(ctx)->device ||
        di>=dst->video->count || si>=src->video->count || (all && (src->video->count!=dst->video->count ||
        dst->desc.Width!=src->desc.Width || dst->desc.Height!=src->desc.Height))) return TRUE;
    D3D11_BOX box=region ? *region : (D3D11_BOX){0,0,0,src->desc.Width,src->desc.Height,1};
    if (!video_box(src,&box)) return TRUE;
    UINT w=box.right-box.left,h=box.bottom-box.top;
    if (w>dst->desc.Width || x>dst->desc.Width-w || h>dst->desc.Height || y>dst->desc.Height-h) return TRUE;
    struct video_planes *first=(UINT_PTR)src->video<(UINT_PTR)dst->video ? src->video : dst->video;
    struct video_planes *second=first==src->video ? dst->video : src->video;
    EnterCriticalSection(&first->lock);
    EnterCriticalSection(&second->lock);
    for (UINT i=0;i<(all ? src->video->count : 1);i++) {
        if (src->video==dst->video && si==di) break;
        BYTE *from=video_pixels(src,si+i,FALSE);
        BYTE *to=video_pixels(dst,di+i,w==dst->desc.Width && h==dst->desc.Height);
        if (!from || !to) break;
        video_blit(to,dst->pitch,dst->desc.Height,x,y,from,src->pitch,src->desc.Height,box.left,box.top,w,h);
        ++dst->video->slice[di+i].revision;
    }
    LeaveCriticalSection(&second->lock);
    LeaveCriticalSection(&first->lock);
    return TRUE;
}
