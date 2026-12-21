/* Single input, single output asynchronous video MFT.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static HRESULT WINAPI encoder_limits(IMFTransform *p,DWORD *amin,DWORD *amax,DWORD *bmin,DWORD *bmax)
{
    if (!amin || !amax || !bmin || !bmax) return E_POINTER;
    *amin=*amax=*bmin=*bmax=1;
    return S_OK;
}
static HRESULT WINAPI encoder_count(IMFTransform *p,DWORD *inputs,DWORD *outputs)
{
    if (!inputs || !outputs) return E_POINTER;
    *inputs=*outputs=1;
    return S_OK;
}
static HRESULT WINAPI encoder_ids(IMFTransform *p,DWORD ni,DWORD *input,DWORD no,DWORD *output)
{
    if (!ni || !no) return MF_E_BUFFERTOOSMALL;
    if (!input || !output) return E_POINTER;
    *input=*output=0;
    return S_OK;
}
static BOOL encoder_size(IMFMediaType *type,UINT *width,UINT *height)
{
    UINT64 size;
    if (!type || FAILED(IMFMediaType_GetUINT64(type,&MF_MT_FRAME_SIZE,&size))) return FALSE;
    *width=size>>32;
    *height=(UINT)size;
    return *width && *height && !((*width|*height)&1) && (UINT64)(*width)*(*height)<=UINT_MAX*2ULL/3;
}
static HRESULT WINAPI encoder_input_info(IMFTransform *p,DWORD id,MFT_INPUT_STREAM_INFO *info)
{
    struct video_encoder *e=encoder_from_transform(p);
    UINT w,h;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!info) return E_POINTER;
    if (!encoder_size(e->input,&w,&h)) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *info=(MFT_INPUT_STREAM_INFO){.dwFlags=MFT_INPUT_STREAM_WHOLE_SAMPLES|
        MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER|MFT_INPUT_STREAM_DOES_NOT_ADDREF,.cbSize=w*h/2*3};
    return S_OK;
}
static HRESULT WINAPI encoder_output_info(IMFTransform *p,DWORD id,MFT_OUTPUT_STREAM_INFO *info)
{
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!info) return E_POINTER;
    *info=(MFT_OUTPUT_STREAM_INFO){.dwFlags=MFT_OUTPUT_STREAM_WHOLE_SAMPLES|
        MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER|MFT_OUTPUT_STREAM_PROVIDES_SAMPLES};
    return S_OK;
}
static HRESULT WINAPI encoder_attrs(IMFTransform *p,IMFAttributes **attrs)
{
    if (!attrs) return E_POINTER;
    *attrs=encoder_from_transform(p)->attrs;
    IMFAttributes_AddRef(*attrs);
    return S_OK;
}
static HRESULT WINAPI encoder_stream_attrs(IMFTransform *p,DWORD id,IMFAttributes **attrs) { return E_NOTIMPL; }
static HRESULT WINAPI encoder_delete(IMFTransform *p,DWORD id) { return E_NOTIMPL; }
static HRESULT WINAPI encoder_add(IMFTransform *p,DWORD n,DWORD *ids) { return E_NOTIMPL; }
static HRESULT encoder_type(DWORD id,DWORD index,REFGUID subtype,IMFMediaType **type)
{
    HRESULT hr;
    if (!type) return E_POINTER;
    *type=NULL;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (index) return MF_E_NO_MORE_TYPES;
    if (FAILED(hr=MFCreateMediaType(type))) return hr;
    if (FAILED(hr=IMFMediaType_SetGUID(*type,&MF_MT_MAJOR_TYPE,&MFMediaType_Video)) ||
        FAILED(hr=IMFMediaType_SetGUID(*type,&MF_MT_SUBTYPE,subtype))) {
        IMFMediaType_Release(*type);
        *type=NULL;
    }
    return hr;
}
static HRESULT WINAPI encoder_input_type(IMFTransform *p,DWORD id,DWORD index,IMFMediaType **type)
{
    return encoder_type(id,index,&MFVideoFormat_NV12,type);
}
static HRESULT WINAPI encoder_output_type(IMFTransform *p,DWORD id,DWORD index,IMFMediaType **type)
{
    return encoder_type(id,index,encoder_subtypes[encoder_from_transform(p)->codec],type);
}
static HRESULT encoder_set_type(IMFTransform *p,DWORD id,IMFMediaType *type,DWORD flags,BOOL input)
{
    struct video_encoder *e=encoder_from_transform(p);
    IMFMediaType **slot=input ? &e->input : &e->output;
    GUID major,subtype;
    UINT w,h;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (flags&~MFT_SET_TYPE_TEST_ONLY) return E_INVALIDARG;
    if (type && (FAILED(IMFMediaType_GetMajorType(type,&major)) ||
        !IsEqualGUID(&major,&MFMediaType_Video) ||
        FAILED(IMFMediaType_GetGUID(type,&MF_MT_SUBTYPE,&subtype)) ||
        !IsEqualGUID(&subtype,input ? &MFVideoFormat_NV12 : encoder_subtypes[e->codec]) ||
        !encoder_size(type,&w,&h))) return MF_E_INVALIDMEDIATYPE;
    if (flags&MFT_SET_TYPE_TEST_ONLY) return S_OK;
    EnterCriticalSection(&e->lock);
    if (e->packet) {
        LeaveCriticalSection(&e->lock);
        return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
    }
    encoder_reset(e);
    if (type) IMFMediaType_AddRef(type);
    if (*slot) IMFMediaType_Release(*slot);
    *slot=type;
    LeaveCriticalSection(&e->lock);
    return S_OK;
}
static HRESULT WINAPI encoder_set_input(IMFTransform *p,DWORD id,IMFMediaType *type,DWORD flags)
{
    return encoder_set_type(p,id,type,flags,TRUE);
}
static HRESULT WINAPI encoder_set_output(IMFTransform *p,DWORD id,IMFMediaType *type,DWORD flags)
{
    return encoder_set_type(p,id,type,flags,FALSE);
}
static HRESULT encoder_current(IMFTransform *p,DWORD id,IMFMediaType **out,BOOL input)
{
    struct video_encoder *e=encoder_from_transform(p);
    if (!out) return E_POINTER;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&e->lock);
    *out=input ? e->input : e->output;
    if (*out) IMFMediaType_AddRef(*out);
    LeaveCriticalSection(&e->lock);
    return *out ? S_OK : MF_E_TRANSFORM_TYPE_NOT_SET;
}
static HRESULT WINAPI encoder_current_input(IMFTransform *p,DWORD id,IMFMediaType **out)
{
    return encoder_current(p,id,out,TRUE);
}
static HRESULT WINAPI encoder_current_output(IMFTransform *p,DWORD id,IMFMediaType **out)
{
    return encoder_current(p,id,out,FALSE);
}
static HRESULT WINAPI encoder_input_status(IMFTransform *p,DWORD id,DWORD *status)
{
    struct video_encoder *e=encoder_from_transform(p);
    if (!status) return E_POINTER;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    *status=e->started && !e->draining && !e->packet ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
    return S_OK;
}
static HRESULT WINAPI encoder_output_status(IMFTransform *p,DWORD *status)
{
    if (!status) return E_POINTER;
    *status=encoder_from_transform(p)->packet ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
    return S_OK;
}
static HRESULT WINAPI encoder_bounds(IMFTransform *p,LONGLONG lower,LONGLONG upper) { return E_NOTIMPL; }
static HRESULT WINAPI encoder_event(IMFTransform *p,DWORD id,IMFMediaEvent *event) { return E_NOTIMPL; }

static HRESULT encoder_open(struct video_encoder *e)
{
    struct video_request r={.codec=e->codec,.rate=30,.scale=1};
    UINT w,h;
    UINT64 ratio;
    if (!encoder_size(e->input,&r.width,&r.height) || !encoder_size(e->output,&w,&h))
        return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (w!=r.width || h!=r.height) return MF_E_INVALIDMEDIATYPE;
    if (e->handle) return S_OK;
    if (SUCCEEDED(IMFMediaType_GetUINT64(e->output,&MF_MT_FRAME_RATE,&ratio))) {
        r.rate=ratio>>32;
        r.scale=(UINT)ratio;
    }
    if (e->codec==VIDEO_AVC) {
        IMFMediaType_GetUINT32(e->output,&MF_MT_MPEG2_PROFILE,&r.profile);
        IMFMediaType_GetUINT32(e->output,&MF_MT_MPEG2_LEVEL,&r.level);
    }
    if (e->mode==eAVEncCommonRateControlMode_CBR) r.flags=VIDEO_CBR;
    if (!(r.bitrate=e->bitrate)) IMFMediaType_GetUINT32(e->output,&MF_MT_AVG_BITRATE,&r.bitrate);
    if (!r.bitrate || !r.rate || !r.scale) return MF_E_INVALIDMEDIATYPE;
    if (e->peak && r.bitrate>e->peak) r.bitrate=e->peak;
    e->handle=video_request(VIDEO_OPEN_ENCODER,&r);
    return e->handle ? S_OK : MF_E_INVALIDMEDIATYPE;
}

static HRESULT WINAPI encoder_message(IMFTransform *p,MFT_MESSAGE_TYPE message,ULONG_PTR arg)
{
    struct video_encoder *e=encoder_from_transform(p);
    HRESULT hr=S_OK;
    EnterCriticalSection(&e->lock);
    if (e->shutdown) hr=MF_E_SHUTDOWN;
    else switch (message) {
        case MFT_MESSAGE_COMMAND_FLUSH:
        case MFT_MESSAGE_NOTIFY_END_STREAMING:
            encoder_reset(e);
            break;
        case MFT_MESSAGE_NOTIFY_BEGIN_STREAMING:
            hr=encoder_open(e);
            break;
        case MFT_MESSAGE_NOTIFY_START_OF_STREAM:
            if (SUCCEEDED(hr=encoder_open(e))) {
                e->started=TRUE;
                e->draining=FALSE;
                hr=encoder_notify(e,METransformNeedInput);
            }
            break;
        case MFT_MESSAGE_NOTIFY_END_OF_STREAM:
            e->started=FALSE;
            break;
        case MFT_MESSAGE_COMMAND_DRAIN:
            e->draining=TRUE;
            if (!e->packet) hr=encoder_notify(e,METransformDrainComplete);
            break;
        default:
            hr=E_NOTIMPL;
    }
    LeaveCriticalSection(&e->lock);
    return hr;
}

static HRESULT encoder_submit(struct video_encoder *e,IMFSample *sample)
{
    IMFMediaBuffer *input,*output=NULL;
    IMFSample *packet=NULL;
    LONGLONG time,duration;
    BYTE *src,*dst;
    DWORD size;
    UINT w,h;
    HRESULT hr;
    if (e->shutdown) return MF_E_SHUTDOWN;
    if (!e->started || e->draining || e->packet) return MF_E_NOTACCEPTING;
    if (FAILED(hr=encoder_open(e)) || FAILED(hr=IMFSample_GetSampleTime(sample,&time)) ||
        FAILED(hr=IMFSample_ConvertToContiguousBuffer(sample,&input))) return hr;
    hr=IMFMediaBuffer_Lock(input,&src,NULL,&size);
    if (FAILED(hr)) { IMFMediaBuffer_Release(input); return hr; }
    struct video_request r={.handle=e->handle,.data=src,.timestamp=time/10};
    if (!e->frame || e->force_key || (e->gop && !(e->frame%e->gop))) r.flags=VIDEO_KEY_FRAME;
    encoder_size(e->input,&w,&h);
    r.length=w*h/2*3;
    const UINT bytes=size>=r.length ? video_request(VIDEO_ENCODE,&r) : 0;
    IMFMediaBuffer_Unlock(input);
    IMFMediaBuffer_Release(input);
    if (!bytes) return size<r.length ? MF_E_BUFFERTOOSMALL : E_FAIL;

    if (FAILED(hr=MFCreateMemoryBuffer(bytes,&output)) ||
        FAILED(hr=IMFMediaBuffer_Lock(output,&dst,NULL,NULL))) goto done;
    struct video_request get={.handle=e->handle,.data=dst,.length=bytes};
    if (!video_request(VIDEO_GET_PACKET,&get)) hr=E_FAIL;
    IMFMediaBuffer_Unlock(output);
    if (FAILED(hr) || FAILED(hr=IMFMediaBuffer_SetCurrentLength(output,bytes)) ||
        FAILED(hr=MFCreateSample(&packet)) || FAILED(hr=IMFSample_AddBuffer(packet,output)) ||
        FAILED(hr=IMFSample_SetSampleTime(packet,time)) ||
        FAILED(hr=IMFSample_SetUINT32(packet,&MFSampleExtension_CleanPoint,!!(r.flags&VIDEO_KEY_FRAME)))) goto done;
    if (SUCCEEDED(IMFSample_GetSampleDuration(sample,&duration))) IMFSample_SetSampleDuration(packet,duration);
    e->packet=packet;
    packet=NULL;
    e->frame++;
    e->force_key=FALSE;
    hr=encoder_notify(e,METransformHaveOutput);
done:
    if (packet) IMFSample_Release(packet);
    if (output) IMFMediaBuffer_Release(output);
    if (FAILED(hr)) encoder_reset(e);
    return hr;
}
static HRESULT WINAPI encoder_process_input(IMFTransform *p,DWORD id,IMFSample *sample,DWORD flags)
{
    struct video_encoder *e=encoder_from_transform(p);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!sample) return E_POINTER;
    if (flags) return E_INVALIDARG;
    EnterCriticalSection(&e->lock);
    HRESULT hr=encoder_submit(e,sample);
    LeaveCriticalSection(&e->lock);
    return hr;
}
static HRESULT WINAPI encoder_process_output(IMFTransform *p,DWORD flags,DWORD count,
        MFT_OUTPUT_DATA_BUFFER *data,DWORD *status)
{
    struct video_encoder *e=encoder_from_transform(p);
    HRESULT hr=S_OK;
    if (!data || !status) return E_POINTER;
    if (count!=1 || flags || data->pSample) return E_INVALIDARG;
    if (data->dwStreamID) return MF_E_INVALIDSTREAMNUMBER;
    *status=0;
    EnterCriticalSection(&e->lock);
    if (e->shutdown) hr=MF_E_SHUTDOWN;
    else if (!e->packet) hr=MF_E_TRANSFORM_NEED_MORE_INPUT;
    else {
        *data=(MFT_OUTPUT_DATA_BUFFER){.pSample=e->packet};
        e->packet=NULL;
        if (e->draining) hr=encoder_notify(e,METransformDrainComplete);
        else if (e->started) hr=encoder_notify(e,METransformNeedInput);
    }
    LeaveCriticalSection(&e->lock);
    return hr;
}
static const IMFTransformVtbl encoder_vtbl={
    encoder_query,encoder_addref,encoder_release,encoder_limits,encoder_count,encoder_ids,
    encoder_input_info,encoder_output_info,encoder_attrs,encoder_stream_attrs,encoder_stream_attrs,
    encoder_delete,encoder_add,encoder_input_type,encoder_output_type,encoder_set_input,encoder_set_output,
    encoder_current_input,encoder_current_output,encoder_input_status,encoder_output_status,encoder_bounds,
    encoder_event,encoder_message,encoder_process_input,encoder_process_output,
};
