/* The D3D11 device and immediate context own the corresponding video
 * interfaces. Decoder objects and output views are ordinary device children.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static struct browser_device *video_device_impl(ID3D11VideoDevice1 *p)
{
    return CONTAINING_RECORD(p,struct browser_device,video_device);
}
static struct fixture_context *video_context_impl(ID3D11VideoContext1 *p)
{
    return &CONTAINING_RECORD(p,struct browser_device,video_context)->immediate;
}
static HRESULT WINAPI video_device_QueryInterface(ID3D11VideoDevice1 *p,REFIID id,void **out)
{ return IDXGIDevice_QueryInterface(&video_device_impl(p)->iface,id,out); }
static ULONG WINAPI video_device_AddRef(ID3D11VideoDevice1 *p)
{ return IDXGIDevice_AddRef(&video_device_impl(p)->iface); }
static ULONG WINAPI video_device_Release(ID3D11VideoDevice1 *p)
{ return IDXGIDevice_Release(&video_device_impl(p)->iface); }
static HRESULT WINAPI video_device_SetPrivateData(ID3D11VideoDevice1 *p,REFGUID key,UINT n,const void *data)
{ return d3d_device_SetPrivateData(&video_device_impl(p)->d3d_iface,key,n,data); }
static HRESULT WINAPI video_device_SetPrivateDataInterface(ID3D11VideoDevice1 *p,REFGUID key,const IUnknown *data)
{ return d3d_device_SetPrivateDataInterface(&video_device_impl(p)->d3d_iface,key,data); }
static HRESULT WINAPI video_context_QueryInterface(ID3D11VideoContext1 *p,REFIID id,void **out)
{ return d3d_context_QueryInterface(&video_context_impl(p)->iface,id,out); }
static ULONG WINAPI video_context_AddRef(ID3D11VideoContext1 *p)
{ return ID3D11DeviceContext_AddRef(&video_context_impl(p)->iface); }
static ULONG WINAPI video_context_Release(ID3D11VideoContext1 *p)
{ return ID3D11DeviceContext_Release(&video_context_impl(p)->iface); }
static void WINAPI video_context_GetDevice(ID3D11VideoContext1 *p,ID3D11Device **out)
{ d3d_context_GetDevice(&video_context_impl(p)->iface,out); }
D3D_PRIVATE_METHODS(video_context,ID3D11VideoContext1)

struct video_profile {
    UINT codec;
    const GUID *guid;
    UINT raw;
};
static const struct video_profile video_profiles[]={
    {VIDEO_AVC,&D3D11_DECODER_PROFILE_H264_VLD_NOFGT,2},
    {VIDEO_VP9,&D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0,1},
    {VIDEO_HEVC,&D3D11_DECODER_PROFILE_HEVC_VLD_MAIN,1},
    {VIDEO_AV1,&DXVA_ModeAV1_VLD_Profile0,1},
};
#define VIDEO_PROFILE_COUNT (sizeof(video_profiles)/sizeof(*video_profiles))
static BOOL video_supported(UINT codec,UINT w,UINT h)
{
    if (!w || !h || w>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        h>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return FALSE;
    struct video_request q={.codec=codec,.width=(w+1)&~1u,.height=(h+1)&~1u};
    return !!video_request(VIDEO_SUPPORTED,&q);
}
static UINT video_profile_mask(ID3D11VideoDevice1 *p)
{
    LONG *cache=&video_device_impl(p)->video_profiles;
    UINT mask=InterlockedCompareExchange(cache,0,0);
    if (!mask) {
        mask=1u<<31;
        for (UINT i=0;i<VIDEO_PROFILE_COUNT;i++)
            if (video_supported(video_profiles[i].codec,640,360)) mask|=1u<<i;
        InterlockedExchange(cache,mask);
    }
    return mask&0x7fffffff;
}
static const struct video_profile *video_profile(ID3D11VideoDevice1 *p,const GUID *id)
{
    UINT mask=video_profile_mask(p);
    for (UINT i=0;i<VIDEO_PROFILE_COUNT;i++)
        if ((mask&(1u<<i)) && IsEqualGUID(id,video_profiles[i].guid)) return video_profiles+i;
    return NULL;
}
static UINT WINAPI video_device_GetVideoDecoderProfileCount(ID3D11VideoDevice1 *p)
{
    UINT m=video_profile_mask(p),n=0;
    while (m) { n+=m&1; m>>=1; }
    return n;
}
static HRESULT WINAPI video_device_GetVideoDecoderProfile(ID3D11VideoDevice1 *p,UINT index,GUID *out)
{
    if (!out) return E_INVALIDARG;
    UINT mask=video_profile_mask(p);
    for (UINT i=0;i<VIDEO_PROFILE_COUNT;i++) if (mask&(1u<<i)) {
        if (!index) { *out=*video_profiles[i].guid; return S_OK; }
        index--;
    }
    return E_INVALIDARG;
}
static HRESULT WINAPI video_device_CheckVideoDecoderFormat(ID3D11VideoDevice1 *p,const GUID *id,
        DXGI_FORMAT format,BOOL *out)
{
    if (!out || !id) return E_INVALIDARG;
    *out=format==DXGI_FORMAT_NV12 && video_profile(p,id);
    return S_OK;
}
static HRESULT WINAPI video_device_GetVideoDecoderConfigCount(ID3D11VideoDevice1 *p,
        const D3D11_VIDEO_DECODER_DESC *desc,UINT *out)
{
    if (!desc || !out) return E_INVALIDARG;
    const struct video_profile *profile=video_profile(p,&desc->Guid);
    *out=profile && desc->OutputFormat==DXGI_FORMAT_NV12 &&
        video_supported(profile->codec,desc->SampleWidth,desc->SampleHeight);
    return S_OK;
}
static HRESULT WINAPI video_device_GetVideoDecoderConfig(ID3D11VideoDevice1 *p,
        const D3D11_VIDEO_DECODER_DESC *desc,UINT index,D3D11_VIDEO_DECODER_CONFIG *out)
{
    UINT n;
    if (!out || FAILED(video_device_GetVideoDecoderConfigCount(p,desc,&n)) || index>=n) return E_INVALIDARG;
    *out=(D3D11_VIDEO_DECODER_CONFIG){.guidConfigBitstreamEncryption=DXVA_NoEncrypt,
        .guidConfigMBcontrolEncryption=DXVA_NoEncrypt,.guidConfigResidDiffEncryption=DXVA_NoEncrypt,
        .ConfigBitstreamRaw=video_profile(p,&desc->Guid)->raw,.ConfigMinRenderTargetBuffCount=1};
    return S_OK;
}
static HRESULT WINAPI video_device_GetVideoDecoderCaps(ID3D11VideoDevice1 *p,const GUID *id,UINT width,UINT height,
        const DXGI_RATIONAL *rate,UINT bitrate,const GUID *crypto,UINT *caps)
{
    if (!id || !caps) return E_INVALIDARG;
    const struct video_profile *profile=video_profile(p,id);
    *caps=profile && video_supported(profile->codec,width,height) &&
        (!crypto || IsEqualGUID(crypto,&DXVA_NoEncrypt)) ? 0 : D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED;
    return S_OK;
}

/* Each child owns its device and private data store independently. */
#define VIDEO_CHILD(name,type,extra) \
    static const type##Vtbl name##_vtbl; \
    static struct name *name##_impl(type *iface) { return CONTAINING_RECORD(iface,struct name,iface); } \
    static HRESULT WINAPI name##_QueryInterface(type *p,REFIID id,void **out) { \
        if (!out) return E_POINTER; \
        *out=NULL; \
        if (!IsEqualIID(id,&IID_IUnknown) && !IsEqualIID(id,&IID_ID3D11DeviceChild) && \
            !IsEqualIID(id,&IID_##type) && !(extra)) return E_NOINTERFACE; \
        *out=p; InterlockedIncrement(&name##_impl(p)->refs); return S_OK; \
    } \
    static ULONG WINAPI name##_AddRef(type *p) { return InterlockedIncrement(&name##_impl(p)->refs); } \
    static ULONG WINAPI name##_Release(type *p) { \
        struct name *child=name##_impl(p); \
        ULONG refs=InterlockedDecrement(&child->refs); \
        if (!refs) { \
            name##_cleanup(child); \
            wined3d_private_store_cleanup(&child->private_store); \
            IDXGIDevice_Release(&child->device->iface); \
            heap_free(child); \
        } \
        return refs; \
    } \
    static void WINAPI name##_GetDevice(type *p,ID3D11Device **out) { \
        *out=&name##_impl(p)->device->d3d_iface; ID3D11Device_AddRef(*out); \
    } \
    static struct name *name##_create(struct browser_device *device) { \
        struct name *child=heap_alloc(sizeof(*child)); \
        if (!child) return NULL; \
        memset(child,0,sizeof(*child)); \
        child->iface.lpVtbl=&name##_vtbl; \
        child->refs=1; child->device=device; \
        IDXGIDevice_AddRef(&device->iface); \
        wined3d_private_store_init(&child->private_store); \
        return child; \
    } \
    D3D_PRIVATE_METHODS(name,type)
#define VIDEO_CHILD_FIELDS(type) type iface; LONG refs; struct browser_device *device; \
    struct wined3d_private_store private_store
struct video_enum {
    VIDEO_CHILD_FIELDS(ID3D11VideoProcessorEnumerator);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc;
};
static void video_enum_cleanup(struct video_enum *child) {}
VIDEO_CHILD(video_enum,ID3D11VideoProcessorEnumerator,FALSE)
static HRESULT WINAPI video_device_CreateVideoProcessorEnumerator(ID3D11VideoDevice1 *p,
        const D3D11_VIDEO_PROCESSOR_CONTENT_DESC *desc,ID3D11VideoProcessorEnumerator **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!desc || !desc->InputWidth || !desc->InputHeight || !desc->OutputWidth || !desc->OutputHeight)
        return E_INVALIDARG;
    struct video_enum *e=video_enum_create(video_device_impl(p));
    if (!e) return E_OUTOFMEMORY;
    e->desc=*desc;
    *out=&e->iface;
    return S_OK;
}
static HRESULT WINAPI video_enum_GetVideoProcessorContentDesc(ID3D11VideoProcessorEnumerator *p,
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC *out)
{
    if (!out) return E_INVALIDARG;
    *out=video_enum_impl(p)->desc;
    return S_OK;
}
static HRESULT WINAPI video_enum_CheckVideoProcessorFormat(ID3D11VideoProcessorEnumerator *p,
        DXGI_FORMAT format,UINT *out)
{
    if (!out) return E_INVALIDARG;
    *out=format==DXGI_FORMAT_NV12 ? D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT :
        format==DXGI_FORMAT_B8G8R8A8_UNORM ? D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT : 0;
    return S_OK;
}
static HRESULT WINAPI video_enum_GetVideoProcessorCaps(ID3D11VideoProcessorEnumerator *p,
        D3D11_VIDEO_PROCESSOR_CAPS *caps)
{
    if (!caps) return E_INVALIDARG;
    *caps=(D3D11_VIDEO_PROCESSOR_CAPS){.MaxInputStreams=1,.MaxStreamStates=1,.RateConversionCapsCount=1,
        .DeviceCaps=D3D11_VIDEO_PROCESSOR_DEVICE_CAPS_YCbCr_MATRIX_CONVERSION|
            D3D11_VIDEO_PROCESSOR_DEVICE_CAPS_NOMINAL_RANGE};
    return S_OK;
}
struct video_view {
    VIDEO_CHILD_FIELDS(ID3D11VideoDecoderOutputView);
    struct browser_surface *surface;
    D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC desc;
};
static void video_view_cleanup(struct video_view *child)
{
    IDXGISurface_Release(&child->surface->iface);
}
VIDEO_CHILD(video_view,ID3D11VideoDecoderOutputView,IsEqualIID(id,&IID_ID3D11View))
static HRESULT WINAPI video_device_CreateVideoDecoderOutputView(ID3D11VideoDevice1 *p,ID3D11Resource *resource,
        const D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC *desc,ID3D11VideoDecoderOutputView **out)
{
    if (out) *out=NULL;
    struct browser_surface *s=video_texture(resource);
    if (!s || s->device!=video_device_impl(p) || !(s->texture_desc.BindFlags&D3D11_BIND_DECODER) ||
        !desc || !video_profile(p,&desc->DecodeProfile) || desc->ViewDimension!=D3D11_VDOV_DIMENSION_TEXTURE2D ||
        desc->Texture2D.ArraySlice>=s->video->count) return E_INVALIDARG;
    if (!out) return S_FALSE;
    struct video_view *view=video_view_create(s->device);
    if (!view) return E_OUTOFMEMORY;
    view->surface=s;
    IDXGISurface_AddRef(&s->iface);
    view->desc=*desc;
    *out=&view->iface;
    return S_OK;
}
static void WINAPI video_view_GetResource(ID3D11VideoDecoderOutputView *p,ID3D11Resource **out)
{
    *out=(ID3D11Resource *)&video_view_impl(p)->surface->texture_iface;
    ID3D11Resource_AddRef(*out);
}
static void WINAPI video_view_GetDesc(ID3D11VideoDecoderOutputView *p,D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC *out)
{ *out=video_view_impl(p)->desc; }
#include "video-decoder.inc"
#include "video-processor.inc"
#undef VIDEO_CHILD_FIELDS
#undef VIDEO_CHILD
