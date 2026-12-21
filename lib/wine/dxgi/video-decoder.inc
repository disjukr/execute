/* D3D11/DXVA clear compressed bitstreams. SPDX-License-Identifier: LGPL-2.1-or-later */
enum {
    VIDEO_PICTURE=D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS,
    VIDEO_MATRIX=D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX,
    VIDEO_SLICE=D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL,
    VIDEO_BITS=D3D11_VIDEO_DECODER_BUFFER_BITSTREAM,
    VIDEO_BUFFERS=VIDEO_BITS+1
};
struct video_buffer {
    BYTE *data;
    UINT size,offset,used;
    BOOL locked;
};
struct video_decoder {
    VIDEO_CHILD_FIELDS(ID3D11VideoDecoder);
    D3D11_VIDEO_DECODER_DESC desc;
    D3D11_VIDEO_DECODER_CONFIG config;
    struct video_stream *stream;
    struct video_view *target;
    struct video_buffer buffers[VIDEO_BUFFERS];
    UINT codec;
    BYTE *packet;
    UINT length,capacity;
};
static void video_decoder_cleanup(struct video_decoder *d)
{
    if (d->target) ID3D11VideoDecoderOutputView_Release(&d->target->iface);
    for (UINT i=0;i<VIDEO_BUFFERS;i++) heap_free(d->buffers[i].data);
    heap_free(d->packet);
    video_stream_release(d->stream);
}
VIDEO_CHILD(video_decoder,ID3D11VideoDecoder,FALSE)
static HRESULT WINAPI video_device_CreateVideoDecoder(ID3D11VideoDevice1 *p,
        const D3D11_VIDEO_DECODER_DESC *desc,const D3D11_VIDEO_DECODER_CONFIG *config,ID3D11VideoDecoder **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    D3D11_VIDEO_DECODER_CONFIG supported;
    if (!config || FAILED(video_device_GetVideoDecoderConfig(p,desc,0,&supported)) ||
        supported.ConfigBitstreamRaw!=config->ConfigBitstreamRaw ||
        !IsEqualGUID(&config->guidConfigBitstreamEncryption,&DXVA_NoEncrypt)) return E_INVALIDARG;
    struct video_decoder *d=video_decoder_create(video_device_impl(p));
    if (!d) return E_OUTOFMEMORY;
    d->codec=video_profile(p,&desc->Guid)->codec;
    d->desc=*desc;
    d->config=*config;
    struct video_request r={.codec=d->codec,.width=(desc->SampleWidth+1)&~1u,.height=(desc->SampleHeight+1)&~1u};
    if (!(d->stream=heap_alloc(sizeof(*d->stream)))) {
        video_decoder_Release(&d->iface);
        return E_OUTOFMEMORY;
    }
    *d->stream=(struct video_stream){.refs=1,.width=r.width,.height=r.height};
    if (d->codec==VIDEO_AV1 && !(d->stream->av1=av1_create())) {
        video_decoder_Release(&d->iface);
        return E_OUTOFMEMORY;
    }
    if (!(d->stream->handle=video_request(VIDEO_OPEN_DECODER,&r))) {
        video_decoder_Release(&d->iface);
        return DXGI_ERROR_UNSUPPORTED;
    }
    *out=&d->iface;
    return S_OK;
}
static HRESULT WINAPI video_decoder_GetCreationParameters(ID3D11VideoDecoder *p,
        D3D11_VIDEO_DECODER_DESC *desc,D3D11_VIDEO_DECODER_CONFIG *config)
{
    if (!desc || !config) return E_INVALIDARG;
    *desc=video_decoder_impl(p)->desc;
    *config=video_decoder_impl(p)->config;
    return S_OK;
}
static HRESULT WINAPI video_decoder_GetDriverHandle(ID3D11VideoDecoder *p,HANDLE *handle)
{
    if (handle) *handle=NULL;
    return E_NOTIMPL;
}
static struct video_decoder *video_decoder_for(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder)
{
    if (!decoder || decoder->lpVtbl!=&video_decoder_vtbl) return NULL;
    struct video_decoder *d=video_decoder_impl(decoder);
    return d->device==video_context_impl(p)->device ? d : NULL;
}
static HRESULT WINAPI video_context_DecoderBeginFrame(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder,
        ID3D11VideoDecoderOutputView *view,UINT key_size,const void *key)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!d || !view || view->lpVtbl!=&video_view_vtbl || key_size || key) return E_INVALIDARG;
    struct video_view *v=video_view_impl(view);
    if (d->device!=v->device || v->surface->desc.Width<d->stream->width ||
        v->surface->desc.Height<d->stream->height ||
        !IsEqualGUID(&d->desc.Guid,&v->desc.DecodeProfile)) return E_INVALIDARG;
    if (d->target) return DXGI_ERROR_INVALID_CALL;
    ID3D11VideoDecoderOutputView_AddRef(view);
    d->target=v;
    d->length=0;
    for (UINT i=0;i<VIDEO_BUFFERS;i++) d->buffers[i].used=0;
    return S_OK;
}
static HRESULT WINAPI video_context_GetDecoderBuffer(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder,
        D3D11_VIDEO_DECODER_BUFFER_TYPE type,UINT *size,void **data)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!d || !size || !data || (UINT)type>=VIDEO_BUFFERS) return E_INVALIDARG;
    struct video_buffer *b=&d->buffers[type];
    if (b->locked) return DXGI_ERROR_INVALID_CALL;
    if (!b->data) {
        UINT w=d->stream->width,h=d->stream->height;
        switch (type) {
            case VIDEO_BITS: b->size=max(4096u,w*h/2*3); break;
            case VIDEO_SLICE: b->size=max(4096u,((w+15)/16)*((h+15)/16)*16); break;
            case VIDEO_MATRIX: case VIDEO_PICTURE: b->size=4096; break;
            default: return E_INVALIDARG;
        }
        if (!(b->data=heap_alloc(b->size))) return E_OUTOFMEMORY;
        memset(b->data,0,b->size);
    }
    b->locked=TRUE;
    *size=b->size;
    *data=b->data;
    return S_OK;
}
static HRESULT WINAPI video_context_ReleaseDecoderBuffer(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder,
        D3D11_VIDEO_DECODER_BUFFER_TYPE type)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!d || (UINT)type>=VIDEO_BUFFERS || !d->buffers[type].locked) return E_INVALIDARG;
    d->buffers[type].locked=FALSE;
    return S_OK;
}
/* SubmitDecoderBuffers may split a single access unit across several
 * rentals of the bitstream buffer. Keep a snapshot of each submitted part. */
static HRESULT video_append(struct video_decoder *d,const BYTE *data,UINT length)
{
    if (length>UINT_MAX-d->length) return E_OUTOFMEMORY;
    if (d->length+length>d->capacity) {
        UINT capacity=max(d->length+length,d->capacity<=UINT_MAX/2 ? d->capacity*2 : d->capacity);
        BYTE *next=heap_alloc(capacity);
        if (!next) return E_OUTOFMEMORY;
        if (d->length) memcpy(next,d->packet,d->length);
        heap_free(d->packet);
        d->packet=next;
        d->capacity=capacity;
    }
    memcpy(d->packet+d->length,data,length);
    d->length+=length;
    return S_OK;
}
static HRESULT video_submit(struct video_decoder *d,UINT type,UINT offset,UINT size)
{
    if (!d || !d->target || type>=VIDEO_BUFFERS) return E_INVALIDARG;
    struct video_buffer *b=&d->buffers[type];
    if (!b->data || b->locked || offset>b->size || size>b->size-offset) return E_INVALIDARG;
    b->offset=offset;
    b->used=size;
    return type==VIDEO_BITS ? video_append(d,b->data+offset,size) : S_OK;
}
static HRESULT WINAPI video_context_SubmitDecoderBuffers(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder,
        UINT count,const D3D11_VIDEO_DECODER_BUFFER_DESC *buffers)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!buffers || !count) return E_INVALIDARG;
    for (UINT i=0;i<count;i++) {
        const D3D11_VIDEO_DECODER_BUFFER_DESC *b=&buffers[i];
        if (b->IVSize || b->PartialEncryption) return E_NOTIMPL;
        HRESULT hr=video_submit(d,b->BufferType,b->DataOffset,b->DataSize);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}
static HRESULT WINAPI video_context_SubmitDecoderBuffers1(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder,
        UINT count,const D3D11_VIDEO_DECODER_BUFFER_DESC1 *buffers)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!buffers || !count) return E_INVALIDARG;
    for (UINT i=0;i<count;i++) {
        const D3D11_VIDEO_DECODER_BUFFER_DESC1 *b=&buffers[i];
        if (b->IVSize || b->SubSampleMappingCount) return E_NOTIMPL;
        HRESULT hr=video_submit(d,b->BufferType,b->DataOffset,b->DataSize);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}
#include "video-nal.inc"
#include "video-avc.inc"
#include "video-hevc.inc"
#include "video-av1.inc"
static HRESULT video_decode(struct video_decoder *d)
{
    struct video_buffer *params=&d->buffers[VIDEO_PICTURE];
    struct video_stream *stream=d->stream;
    struct video_request r={.handle=stream->handle,.data=d->packet,.length=d->length,.timestamp=++stream->serial};
    if (!params->used || !r.length) return E_INVALIDARG;
    if (d->codec==VIDEO_AVC) {
        HRESULT hr=avc_decode(d,&r);
        if (FAILED(hr)) return hr;
    } else if (d->codec==VIDEO_HEVC) {
        HRESULT hr=hevc_decode(d,&r);
        if (FAILED(hr)) return hr;
    } else if (d->codec==VIDEO_AV1) {
        EnterCriticalSection(&stream->av1->lock);
        HRESULT hr=av1_decode(d,&r);
        LeaveCriticalSection(&stream->av1->lock);
        if (FAILED(hr)) return hr;
    } else if (d->codec==VIDEO_VP9) {
        if (params->used<sizeof(DXVA_PicParams_VP9)) return E_INVALIDARG;
        const DXVA_PicParams_VP9 *pic=(void *)(params->data+params->offset);
        if (!pic->frame_type) r.flags=VIDEO_KEY_FRAME;
        if (!video_request(VIDEO_DECODE,&r)) return E_FAIL;
    } else return E_NOTIMPL;
    struct video_planes *planes=d->target->surface->video;
    struct video_slice *slice=&planes->slice[d->target->desc.Texture2D.ArraySlice];
    EnterCriticalSection(&planes->lock);
    video_discard(slice);
    slice->serial=r.timestamp;
    slice->stream=stream;
    ++slice->revision;
    InterlockedIncrement(&stream->refs);
    LeaveCriticalSection(&planes->lock);
    return S_OK;
}
static HRESULT WINAPI video_context_DecoderEndFrame(ID3D11VideoContext1 *p,ID3D11VideoDecoder *decoder)
{
    struct video_decoder *d=video_decoder_for(p,decoder);
    if (!d || !d->target) return E_INVALIDARG;
    HRESULT hr=video_decode(d);
    ID3D11VideoDecoderOutputView_Release(&d->target->iface);
    d->target=NULL;
    return hr;
}
