/* Progressive D3D11 video processing. DXVA surfaces can be shared with the
 * WebGPU compositor without an intermediate guest memory mapping.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct video_rect { BOOL enabled; RECT value; };
struct video_processor {
    VIDEO_CHILD_FIELDS(ID3D11VideoProcessor);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc;
    struct video_rect source,dest,target;
    DXGI_COLOR_SPACE_TYPE input,output;
    D3D11_VIDEO_FRAME_FORMAT format;
    BOOL automatic,ycbcr;
    D3D11_VIDEO_COLOR background;
};
static void video_processor_cleanup(struct video_processor *child) {}
VIDEO_CHILD(video_processor,ID3D11VideoProcessor,FALSE)

static HRESULT WINAPI video_enum_GetVideoProcessorRateConversionCaps(ID3D11VideoProcessorEnumerator *p,
        UINT index,D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS *out)
{
    if (index || !out) return E_INVALIDARG;
    *out=(D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS){0};
    return S_OK;
}
static void WINAPI video_processor_GetContentDesc(ID3D11VideoProcessor *p,D3D11_VIDEO_PROCESSOR_CONTENT_DESC *out)
{ *out=video_processor_impl(p)->desc; }
static void WINAPI video_processor_GetRateConversionCaps(ID3D11VideoProcessor *p,
        D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS *out)
{ *out=(D3D11_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS){0}; }

static BOOL video_processor_enum_matches(struct browser_device *device,ID3D11VideoProcessorEnumerator *e)
{
    return e && e->lpVtbl==&video_enum_vtbl && video_enum_impl(e)->device==device;
}
static HRESULT WINAPI video_device_CreateVideoProcessor(ID3D11VideoDevice1 *p,ID3D11VideoProcessorEnumerator *e,
        UINT index,ID3D11VideoProcessor **out)
{
    if (out) *out=NULL;
    struct browser_device *device=video_device_impl(p);
    if (!video_processor_enum_matches(device,e) || index || !out) return E_INVALIDARG;
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc=video_enum_impl(e)->desc;
    if (desc.InputFrameFormat!=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE) return DXGI_ERROR_UNSUPPORTED;
    struct video_processor *vp=video_processor_create(device);
    if (!vp) return E_OUTOFMEMORY;
    vp->desc=desc;
    vp->input=DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    vp->output=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    vp->automatic=TRUE;
    vp->background.RGBA.A=1;
    *out=&vp->iface;
    return S_OK;
}
#define VIDEO_PROCESSOR_VIEW(name,type,desc_type) \
    struct name { VIDEO_CHILD_FIELDS(type); struct browser_surface *surface; desc_type desc; }; \
    static void name##_cleanup(struct name *v) { IDXGISurface_Release(&v->surface->iface); } \
    VIDEO_CHILD(name,type,IsEqualIID(id,&IID_ID3D11View)) \
    static void WINAPI name##_GetResource(type *p,ID3D11Resource **out) { \
        *out=(ID3D11Resource *)&name##_impl(p)->surface->texture_iface; \
        ID3D11Resource_AddRef(*out); \
    } \
    static void WINAPI name##_GetDesc(type *p,desc_type *out) { *out=name##_impl(p)->desc; }
VIDEO_PROCESSOR_VIEW(video_input,ID3D11VideoProcessorInputView,D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC)
VIDEO_PROCESSOR_VIEW(video_output,ID3D11VideoProcessorOutputView,D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC)
#undef VIDEO_PROCESSOR_VIEW

static HRESULT WINAPI video_device_CreateVideoProcessorInputView(ID3D11VideoDevice1 *p,ID3D11Resource *resource,
        ID3D11VideoProcessorEnumerator *e,const D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC *desc,
        ID3D11VideoProcessorInputView **out)
{
    if (out) *out=NULL;
    struct browser_device *device=video_device_impl(p);
    struct browser_surface *s=video_texture(resource);
    if (!s || s->device!=device || !video_processor_enum_matches(device,e) || !desc || desc->FourCC ||
        desc->ViewDimension!=D3D11_VPIV_DIMENSION_TEXTURE2D || desc->Texture2D.MipSlice ||
        desc->Texture2D.ArraySlice>=s->video->count || s->texture_desc.Usage!=D3D11_USAGE_DEFAULT)
        return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct video_input *v=video_input_create(device);
    if (!v) return E_OUTOFMEMORY;
    v->surface=s;
    IDXGISurface_AddRef(&s->iface);
    v->desc=*desc;
    *out=&v->iface;
    return S_OK;
}
static HRESULT WINAPI video_device_CreateVideoProcessorOutputView(ID3D11VideoDevice1 *p,ID3D11Resource *resource,
        ID3D11VideoProcessorEnumerator *e,const D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC *desc,
        ID3D11VideoProcessorOutputView **out)
{
    if (out) *out=NULL;
    struct browser_device *device=video_device_impl(p);
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl ||
        !video_processor_enum_matches(device,e) || !desc ||
        desc->ViewDimension!=D3D11_VPOV_DIMENSION_TEXTURE2D || desc->Texture2D.MipSlice) return E_INVALIDARG;
    struct browser_surface *s=d3d_texture_impl((ID3D11Texture2D *)resource);
    if (s->device!=device || !(s->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET) ||
        s->desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || s->desc.SampleDesc.Count!=1 ||
        s->texture_desc.ArraySize!=1 || !s->resource) return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct video_output *v=video_output_create(device);
    if (!v) return E_OUTOFMEMORY;
    v->surface=s;
    IDXGISurface_AddRef(&s->iface);
    v->desc=*desc;
    *out=&v->iface;
    return S_OK;
}
static struct video_processor *video_processor_for(ID3D11VideoContext1 *p,ID3D11VideoProcessor *processor)
{
    if (!processor || processor->lpVtbl!=&video_processor_vtbl) return NULL;
    struct video_processor *vp=video_processor_impl(processor);
    return vp->device==video_context_impl(p)->device ? vp : NULL;
}

static void video_set_rect(struct video_rect *d,BOOL enabled,const RECT *rect)
{
    if (enabled && !rect) return;
    d->enabled=enabled;
    if (rect) d->value=*rect;
}
static void WINAPI video_context_VideoProcessorSetOutputTargetRect(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,BOOL enabled,const RECT *rect)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (vp) video_set_rect(&vp->target,enabled,rect);
}
static void WINAPI video_context_VideoProcessorGetOutputTargetRect(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,BOOL *enabled,RECT *rect)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (!vp) return;
    if (enabled) *enabled=vp->target.enabled;
    if (rect) *rect=vp->target.value;
}
#define VIDEO_STREAM_RECT(name,member) \
    static void WINAPI video_context_VideoProcessorSetStream##name(ID3D11VideoContext1 *p, \
        ID3D11VideoProcessor *processor,UINT index,BOOL enabled,const RECT *rect) { \
        struct video_processor *vp=video_processor_for(p,processor); \
        if (vp && !index) video_set_rect(&vp->member,enabled,rect); \
    } \
    static void WINAPI video_context_VideoProcessorGetStream##name(ID3D11VideoContext1 *p, \
        ID3D11VideoProcessor *processor,UINT index,BOOL *enabled,RECT *rect) { \
        struct video_processor *vp=video_processor_for(p,processor); \
        if (!vp || index) return; \
        if (enabled) *enabled=vp->member.enabled; \
        if (rect) *rect=vp->member.value; \
    }
VIDEO_STREAM_RECT(SourceRect,source)
VIDEO_STREAM_RECT(DestRect,dest)
#undef VIDEO_STREAM_RECT
#define VIDEO_STREAM_STATE(name,type,member) \
    static void WINAPI video_context_VideoProcessorSetStream##name(ID3D11VideoContext1 *p, \
        ID3D11VideoProcessor *processor,UINT index,type value) { \
        struct video_processor *vp=video_processor_for(p,processor); \
        if (vp && !index) vp->member=value; \
    } \
    static void WINAPI video_context_VideoProcessorGetStream##name(ID3D11VideoContext1 *p, \
        ID3D11VideoProcessor *processor,UINT index,type *out) { \
        struct video_processor *vp=video_processor_for(p,processor); \
        if (vp && !index && out) *out=vp->member; \
    }
VIDEO_STREAM_STATE(ColorSpace1,DXGI_COLOR_SPACE_TYPE,input)
VIDEO_STREAM_STATE(AutoProcessingMode,BOOL,automatic)
VIDEO_STREAM_STATE(FrameFormat,D3D11_VIDEO_FRAME_FORMAT,format)
#undef VIDEO_STREAM_STATE
static void WINAPI video_context_VideoProcessorSetOutputColorSpace1(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,DXGI_COLOR_SPACE_TYPE space)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (vp) vp->output=space;
}
static void WINAPI video_context_VideoProcessorGetOutputColorSpace1(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,DXGI_COLOR_SPACE_TYPE *space)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (vp && space) *space=vp->output;
}
static void WINAPI video_context_VideoProcessorSetOutputBackgroundColor(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,BOOL ycbcr,const D3D11_VIDEO_COLOR *color)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (vp && color) { vp->ycbcr=ycbcr; vp->background=*color; }
}
static void WINAPI video_context_VideoProcessorGetOutputBackgroundColor(ID3D11VideoContext1 *p,
        ID3D11VideoProcessor *processor,BOOL *ycbcr,D3D11_VIDEO_COLOR *color)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (vp && ycbcr) *ycbcr=vp->ycbcr;
    if (vp && color) *color=vp->background;
}

struct video_blt {
    RECT source,dest,target;
    D3D11_VIDEO_COLOR background;
};
_Static_assert(sizeof(struct video_blt)==64,"video processing layout");

static HRESULT video_blt(struct browser_surface *src,UINT index,struct browser_surface *dst,
        const struct video_processor *vp)
{
    const RECT full={0,0,dst->desc.Width,dst->desc.Height};
    struct video_blt blt={
        .source=vp->source.enabled ? vp->source.value : (RECT){0,0,src->desc.Width,src->desc.Height},
        .dest=vp->dest.enabled ? vp->dest.value : full,
        .target=vp->target.enabled ? vp->target.value : full,
        .background=vp->background};
    if (blt.source.left<0 || blt.source.top<0 || blt.source.right<=blt.source.left ||
        blt.source.bottom<=blt.source.top || blt.source.right>src->desc.Width ||
        blt.source.bottom>src->desc.Height || blt.dest.right<=blt.dest.left ||
        blt.dest.bottom<=blt.dest.top) return E_INVALIDARG;
    struct video_request q={.width=src->desc.Width,.height=src->desc.Height,
        .profile=vp->input,.level=vp->output,.resource=dst->resource,.flags=!!vp->ycbcr,
        .data=&blt,.length=sizeof(blt)};
    struct video_slice *slice=&src->video->slice[index];
    struct video_stream *stream=slice->stream;
    if (stream && blt.source.right<=stream->width && blt.source.bottom<=stream->height &&
        av1_access(stream,slice->serial,FALSE)) {
        q.handle=stream->handle;
        q.timestamp=slice->serial;
        q.width=stream->width;
        q.height=stream->height;
        return video_request(VIDEO_PROCESS_BLT,&q) ? S_OK : E_FAIL;
    }
    /* CPU-authored frames and padded regions use the same GPU conversion. */
    BYTE *pixels=video_pixels(src,index,FALSE);
    if (!pixels) return E_FAIL;
    q.length+=q.width*q.height/2*3;
    if (!(q.data=heap_alloc(q.length))) return E_OUTOFMEMORY;
    memcpy(q.data,&blt,sizeof(blt));
    video_blit((BYTE *)q.data+sizeof(blt),q.width,q.height,0,0,pixels,src->pitch,q.height,
        0,0,q.width,q.height);
    HRESULT hr=video_request(VIDEO_PROCESS_BLT,&q) ? S_OK : E_FAIL;
    heap_free(q.data);
    return hr;
}
static HRESULT WINAPI video_context_VideoProcessorBlt(ID3D11VideoContext1 *p,ID3D11VideoProcessor *processor,
        ID3D11VideoProcessorOutputView *out,UINT frame,UINT count,const D3D11_VIDEO_PROCESSOR_STREAM *streams)
{
    struct video_processor *vp=video_processor_for(p,processor);
    if (!vp || !out || out->lpVtbl!=&video_output_vtbl || video_output_impl(out)->device!=vp->device ||
        count!=1 || !streams || !streams->Enable) return E_INVALIDARG;
    ID3D11VideoProcessorInputView *in=streams->pInputSurface;
    if (!in || in->lpVtbl!=&video_input_vtbl || video_input_impl(in)->device!=vp->device) return E_INVALIDARG;
    if (streams->PastFrames || streams->FutureFrames || streams->OutputIndex ||
        vp->format!=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE ||
        vp->output!=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ||
        vp->input<DXGI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601 ||
        vp->input>DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709) return DXGI_ERROR_UNSUPPORTED;
    struct browser_surface *src=video_input_impl(in)->surface,*dst=video_output_impl(out)->surface;
    if (InterlockedCompareExchange(&dst->busy,2,0)) return DXGI_ERROR_WAS_STILL_DRAWING;
    UINT index=video_input_impl(in)->desc.Texture2D.ArraySlice;
    EnterCriticalSection(&src->video->lock);
    HRESULT hr=video_blt(src,index,dst,vp);
    LeaveCriticalSection(&src->video->lock);
    if (SUCCEEDED(hr)) dst->uploaded=TRUE;
    InterlockedExchange(&dst->busy,0);
    return hr;
}
