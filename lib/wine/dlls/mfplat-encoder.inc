/* Hardware video encoders. SPDX-License-Identifier: LGPL-2.1-or-later */
static const GUID *const encoder_subtypes[]={
    NULL,&MFVideoFormat_H264,&MFVideoFormat_VP90,&MFVideoFormat_AV1,&MFVideoFormat_HEVC,
};

static HRESULT encoder_activation(UINT codec,IMFActivate **out)
{
    static const WCHAR *const names[]={
        NULL,L"Execute H.264 Encoder",L"Execute VP9 Encoder",L"Execute AV1 Encoder",L"Execute HEVC Encoder",
    };
    GUID clsid={0x6a296800,0xcc65,0x44fe,{0x99,0x45,0x71,0x91,0x6b,0x0a,0x8b,0xb5}};
    MFT_REGISTER_TYPE_INFO input={MFMediaType_Video,MFVideoFormat_NV12};
    MFT_REGISTER_TYPE_INFO output={MFMediaType_Video,*encoder_subtypes[codec]};
    IMFActivate *activate;
    HRESULT hr=create_transform_activate(codec,&activate);
    if (FAILED(hr)) return hr;
    clsid.Data1+=codec;
    if (FAILED(hr=IMFActivate_SetGUID(activate,&MFT_TRANSFORM_CLSID_Attribute,&clsid)) ||
        FAILED(hr=IMFActivate_SetGUID(activate,&MF_TRANSFORM_CATEGORY_Attribute,&MFT_CATEGORY_VIDEO_ENCODER)) ||
        FAILED(hr=IMFActivate_SetUINT32(activate,&MF_TRANSFORM_FLAGS_Attribute,
            MFT_ENUM_FLAG_HARDWARE|MFT_ENUM_FLAG_ASYNCMFT)) ||
        FAILED(hr=IMFActivate_SetString(activate,&MFT_FRIENDLY_NAME_Attribute,names[codec])) ||
        FAILED(hr=IMFActivate_SetString(activate,&MFT_ENUM_HARDWARE_VENDOR_ID_Attribute,L"Execute")) ||
        FAILED(hr=IMFActivate_SetBlob(activate,&MFT_INPUT_TYPES_Attributes,(BYTE *)&input,sizeof(input))) ||
        FAILED(hr=IMFActivate_SetBlob(activate,&MFT_OUTPUT_TYPES_Attributes,(BYTE *)&output,sizeof(output)))) {
        IMFActivate_Release(activate);
        return hr;
    }
    *out=activate;
    return S_OK;
}

HRESULT WINAPI MFTEnumEx(GUID category,UINT32 flags,const MFT_REGISTER_TYPE_INFO *input,
        const MFT_REGISTER_TYPE_INFO *output,IMFActivate ***objects,UINT32 *count)
{
    if (!objects || !count) return E_POINTER;
    *objects=NULL;
    *count=0;
    if (!IsEqualGUID(&category,&MFT_CATEGORY_VIDEO_ENCODER) || !(flags&MFT_ENUM_FLAG_HARDWARE) ||
        (input && (!IsEqualGUID(&input->guidMajorType,&MFMediaType_Video) ||
            !IsEqualGUID(&input->guidSubtype,&MFVideoFormat_NV12))) ||
        (output && !IsEqualGUID(&output->guidMajorType,&MFMediaType_Video))) return S_OK;
    IMFActivate **list=NULL;
    UINT32 n=0;
    for (UINT codec=1;codec<ARRAY_SIZE(encoder_subtypes);codec++) {
        if (output && !IsEqualGUID(&output->guidSubtype,encoder_subtypes[codec])) continue;
        struct video_request query={.codec=codec,.width=640,.height=360,.rate=30,.scale=1,
            .bitrate=1000000,.flags=VIDEO_QUERY_ENCODER};
        if (!video_request(VIDEO_SUPPORTED,&query)) continue;
        if (!list && !(list=CoTaskMemAlloc((ARRAY_SIZE(encoder_subtypes)-1)*sizeof(*list)))) return E_OUTOFMEMORY;
        HRESULT hr=encoder_activation(codec,&list[n]);
        if (FAILED(hr)) {
            while (n) { n--; IMFActivate_Release(list[n]); }
            CoTaskMemFree(list);
            return hr;
        }
        n++;
    }
    *objects=list;
    *count=n;
    return S_OK;
}

struct video_encoder {
    IMFTransform transform;
    IMFMediaEventGenerator events;
    ICodecAPI codec_api;
    LONG refs;
    CRITICAL_SECTION lock;
    IMFAttributes *attrs;
    IMFMediaEventQueue *queue;
    IMFMediaType *input,*output;
    IMFSample *packet;
    UINT codec,handle,bitrate,peak,mode,gop,frame;
    BOOL force_key,started,draining,shutdown;
};
static struct video_encoder *encoder_from_transform(IMFTransform *iface)
{
    return CONTAINING_RECORD(iface,struct video_encoder,transform);
}
static HRESULT WINAPI encoder_query(IMFTransform *iface,REFIID iid,void **out)
{
    struct video_encoder *e=encoder_from_transform(iface);
    if (!out) return E_POINTER;
    *out=NULL;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_IMFTransform)) *out=iface;
    else if (IsEqualIID(iid,&IID_IMFMediaEventGenerator)) *out=&e->events;
    else if (IsEqualIID(iid,&IID_ICodecAPI)) *out=&e->codec_api;
    else return E_NOINTERFACE;
    IMFTransform_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI encoder_addref(IMFTransform *iface)
{
    return InterlockedIncrement(&encoder_from_transform(iface)->refs);
}
static void encoder_reset(struct video_encoder *e)
{
    video_close(e->handle);
    e->handle=0;
    e->frame=0;
    if (e->packet) IMFSample_Release(e->packet);
    e->packet=NULL;
    e->started=e->draining=e->force_key=FALSE;
}
static void shutdown_encoder(IMFTransform *iface)
{
    struct video_encoder *e=encoder_from_transform(iface);
    EnterCriticalSection(&e->lock);
    e->shutdown=TRUE;
    encoder_reset(e);
    IMFMediaEventQueue_Shutdown(e->queue);
    LeaveCriticalSection(&e->lock);
    IMFTransform_Release(iface);
}
static ULONG WINAPI encoder_release(IMFTransform *iface)
{
    struct video_encoder *e=encoder_from_transform(iface);
    LONG refs=InterlockedDecrement(&e->refs);
    if (!refs) {
        encoder_reset(e);
        if (e->input) IMFMediaType_Release(e->input);
        if (e->output) IMFMediaType_Release(e->output);
        if (e->queue) IMFMediaEventQueue_Release(e->queue);
        if (e->attrs) IMFAttributes_Release(e->attrs);
        DeleteCriticalSection(&e->lock);
        free(e);
    }
    return refs;
}
#define ENCODER_INTERFACE(name,iface,field) \
    static struct video_encoder *name##_encoder(iface *p) { return CONTAINING_RECORD(p,struct video_encoder,field); } \
    static HRESULT WINAPI name##_query(iface *p,REFIID id,void **out) { return encoder_query(&name##_encoder(p)->transform,id,out); } \
    static ULONG WINAPI name##_addref(iface *p) { return encoder_addref(&name##_encoder(p)->transform); } \
    static ULONG WINAPI name##_release(iface *p) { return encoder_release(&name##_encoder(p)->transform); }

ENCODER_INTERFACE(events,IMFMediaEventGenerator,events)
static HRESULT WINAPI events_get(IMFMediaEventGenerator *p,DWORD flags,IMFMediaEvent **event)
{
    return IMFMediaEventQueue_GetEvent(events_encoder(p)->queue,flags,event);
}
static HRESULT WINAPI events_begin(IMFMediaEventGenerator *p,IMFAsyncCallback *callback,IUnknown *state)
{
    return IMFMediaEventQueue_BeginGetEvent(events_encoder(p)->queue,callback,state);
}
static HRESULT WINAPI events_end(IMFMediaEventGenerator *p,IMFAsyncResult *result,IMFMediaEvent **event)
{
    return IMFMediaEventQueue_EndGetEvent(events_encoder(p)->queue,result,event);
}
static HRESULT WINAPI events_queue(IMFMediaEventGenerator *p,MediaEventType type,REFGUID guid,
        HRESULT status,const PROPVARIANT *value)
{
    return IMFMediaEventQueue_QueueEventParamVar(events_encoder(p)->queue,type,guid,status,value);
}
static const IMFMediaEventGeneratorVtbl encoder_events_vtbl={
    events_query,events_addref,events_release,events_get,events_begin,events_end,events_queue
};
static HRESULT encoder_notify(struct video_encoder *e,MediaEventType type)
{
    const GUID empty={0};
    IMFMediaEvent *event;
    HRESULT hr=MFCreateMediaEvent(type,&empty,S_OK,NULL,&event);
    if (FAILED(hr)) return hr;
    if (type==METransformNeedInput) hr=IMFMediaEvent_SetUINT32(event,&MF_EVENT_MFT_INPUT_STREAM_ID,0);
    if (SUCCEEDED(hr)) hr=IMFMediaEventQueue_QueueEvent(e->queue,event);
    IMFMediaEvent_Release(event);
    return hr;
}
#include "mfplat-codec-api.inc"
#include "mfplat-transform.inc"

static HRESULT create_encoder(UINT codec,IMFTransform **out)
{
    struct video_encoder *e=calloc(1,sizeof(*e));
    HRESULT hr;
    if (!e) return E_OUTOFMEMORY;
    e->transform.lpVtbl=&encoder_vtbl;
    e->events.lpVtbl=&encoder_events_vtbl;
    e->codec_api.lpVtbl=&encoder_codec_vtbl;
    e->refs=1;
    e->codec=codec;
    InitializeCriticalSection(&e->lock);
    if (FAILED(hr=MFCreateAttributes(&e->attrs,3)) || FAILED(hr=MFCreateEventQueue(&e->queue)) ||
        FAILED(hr=IMFAttributes_SetUINT32(e->attrs,&MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE,TRUE)) ||
        FAILED(hr=IMFAttributes_SetUINT32(e->attrs,&MF_TRANSFORM_ASYNC,TRUE))) {
        encoder_release(&e->transform);
        return hr;
    }
    *out=&e->transform;
    return S_OK;
}
