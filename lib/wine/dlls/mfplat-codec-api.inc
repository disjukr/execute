/* ICodecAPI controls for the WebCodecs encoder. SPDX-License-Identifier: LGPL-2.1-or-later */
ENCODER_INTERFACE(codec,ICodecAPI,codec_api)
#undef ENCODER_INTERFACE

static const GUID codec_mode={STATIC_CODECAPI_AVEncCommonRateControlMode};
static const GUID codec_bitrate={STATIC_CODECAPI_AVEncCommonMeanBitRate};
static const GUID codec_peak={STATIC_CODECAPI_AVEncCommonMaxBitRate};
static const GUID codec_gop={STATIC_CODECAPI_AVEncMPVGOPSize};
static const GUID codec_key={STATIC_CODECAPI_AVEncVideoForceKeyFrame};

static UINT *codec_field(struct video_encoder *e,const GUID *key)
{
    if (IsEqualGUID(key,&codec_mode)) return &e->mode;
    if (IsEqualGUID(key,&codec_bitrate)) return &e->bitrate;
    if (IsEqualGUID(key,&codec_peak)) return &e->peak;
    if (IsEqualGUID(key,&codec_gop)) return &e->gop;
    return NULL;
}
static HRESULT WINAPI codec_supported(ICodecAPI *p,const GUID *key)
{
    if (!key) return E_POINTER;
    return codec_field(codec_encoder(p),key) || IsEqualGUID(key,&codec_key) ? S_OK : S_FALSE;
}
static HRESULT WINAPI codec_get(ICodecAPI *p,const GUID *key,VARIANT *v)
{
    struct video_encoder *e=codec_encoder(p);
    if (!v || !key) return E_POINTER;
    UINT *field=codec_field(e,key);
    if (!field && !IsEqualGUID(key,&codec_key)) return E_NOTIMPL;
    EnterCriticalSection(&e->lock);
    V_VT(v)=VT_UI4;
    V_UI4(v)=field ? *field : e->force_key;
    LeaveCriticalSection(&e->lock);
    return S_OK;
}
static HRESULT WINAPI codec_set(ICodecAPI *p,const GUID *key,VARIANT *v)
{
    struct video_encoder *e=codec_encoder(p);
    if (!v || !key) return E_POINTER;
    if (V_VT(v)!=VT_UI4) return E_INVALIDARG;
    UINT value=V_UI4(v),*field=codec_field(e,key);
    if (!field && !IsEqualGUID(key,&codec_key)) return E_NOTIMPL;
    if (field==&e->mode && value>eAVEncCommonRateControlMode_UnconstrainedVBR) return E_INVALIDARG;
    EnterCriticalSection(&e->lock);
    if (!field) e->force_key=!!value;
    else if (value!=*field) {
        *field=value;
        if (field==&e->mode || field==&e->bitrate || field==&e->peak) {
            video_close(e->handle);
            e->handle=0;
        }
    }
    LeaveCriticalSection(&e->lock);
    return S_OK;
}
static HRESULT WINAPI codec_range(ICodecAPI *p,const GUID *key,VARIANT *min,VARIANT *max,VARIANT *step)
{
    if (codec_supported(p,key)!=S_OK) return E_NOTIMPL;
    if (!min || !max || !step) return E_POINTER;
    V_VT(min)=V_VT(max)=V_VT(step)=VT_UI4;
    V_UI4(min)=0;
    V_UI4(max)=IsEqualGUID(key,&codec_mode) ? eAVEncCommonRateControlMode_UnconstrainedVBR :
        IsEqualGUID(key,&codec_key) ? 1 : UINT_MAX;
    V_UI4(step)=1;
    return S_OK;
}
static HRESULT WINAPI codec_values(ICodecAPI *p,const GUID *key,VARIANT **values,ULONG *count) { return E_NOTIMPL; }
static HRESULT WINAPI codec_default(ICodecAPI *p,const GUID *key,VARIANT *v) { return E_NOTIMPL; }
static HRESULT WINAPI codec_register(ICodecAPI *p,const GUID *key,LONG_PTR data) { return E_NOTIMPL; }
static HRESULT WINAPI codec_unregister(ICodecAPI *p,const GUID *key) { return E_NOTIMPL; }
static HRESULT WINAPI codec_defaults(ICodecAPI *p) { return E_NOTIMPL; }
static HRESULT WINAPI codec_notify(ICodecAPI *p,const GUID *key,VARIANT *v,GUID **keys,ULONG *count) { return E_NOTIMPL; }
static HRESULT WINAPI codec_notify_defaults(ICodecAPI *p,GUID **keys,ULONG *count) { return E_NOTIMPL; }
static HRESULT WINAPI codec_settings(ICodecAPI *p,IStream *stream) { return E_NOTIMPL; }
static HRESULT WINAPI codec_notify_settings(ICodecAPI *p,IStream *stream,GUID **keys,ULONG *count) { return E_NOTIMPL; }
static const ICodecAPIVtbl encoder_codec_vtbl={
    codec_query,codec_addref,codec_release,codec_supported,codec_supported,codec_range,codec_values,
    codec_default,codec_get,codec_set,codec_register,codec_unregister,codec_defaults,codec_notify,
    codec_notify_defaults,codec_settings,codec_settings,codec_notify_settings
};
