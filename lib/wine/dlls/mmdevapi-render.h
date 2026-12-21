/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Shared-mode WASAPI rendering. WinMM owns the audio clock and queued
 * header completion, including while the guest CPU is running slowly. */
#define RENDER_RATE 48000
/* A browser worker may miss a scheduling turn while graphics or other
 * guest processes are busy. Keep enough shared-mode packets in flight. */
#define PERIOD_MS 20

static const GUID pcm_subtype={WAVE_FORMAT_PCM,0,0x10,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
static const GUID float_subtype={WAVE_FORMAT_IEEE_FLOAT,0,0x10,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
static HRESULT WINAPI mix_format(IAudioClient *iface,WAVEFORMATEX **out)
{
    if (!out) return E_POINTER;
    WAVEFORMATEXTENSIBLE *format=CoTaskMemAlloc(sizeof(*format));
    if (!format) { *out=NULL; return E_OUTOFMEMORY; }
    format->Format=(WAVEFORMATEX){WAVE_FORMAT_EXTENSIBLE,2,RENDER_RATE,RENDER_RATE*8,8,32,22};
    format->Samples.wValidBitsPerSample=32;
    format->dwChannelMask=3;
    format->SubFormat=float_subtype;
    *out=&format->Format;
    return S_OK;
}

static BOOL render_supported(const WAVEFORMATEX *format,DWORD flags)
{
    unsigned bits=format->wBitsPerSample,rate=format->nSamplesPerSec;
    /* WinMM and the browser mixer play each stream at its source rate.
     * IsFormatSupported still describes the endpoint's native mix rate. */
    if (rate!=RENDER_RATE && !(flags&(AUDCLNT_STREAMFLAGS_RATEADJUST|AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM)))
        return FALSE;
    if (format->nChannels!=2 || !rate ||
        (bits!=16 && bits!=32) || format->nBlockAlign!=bits/4 ||
        format->nAvgBytesPerSec!=rate*format->nBlockAlign) return FALSE;
    if (format->wFormatTag!=WAVE_FORMAT_EXTENSIBLE)
        return format->wFormatTag==(bits==16 ? WAVE_FORMAT_PCM : WAVE_FORMAT_IEEE_FLOAT);
    const WAVEFORMATEXTENSIBLE *ext=(const WAVEFORMATEXTENSIBLE *)format;
    return format->cbSize>=22 && (!ext->dwChannelMask || ext->dwChannelMask==3) &&
        (!ext->Samples.wValidBitsPerSample || ext->Samples.wValidBitsPerSample==bits) &&
        same_guid(&ext->SubFormat,bits==16 ? &pcm_subtype : &float_subtype);
}
static HRESULT WINAPI supported(IAudioClient *iface,AUDCLNT_SHAREMODE mode,
                                const WAVEFORMATEX *format,WAVEFORMATEX **closest)
{
    if (closest) *closest=NULL;
    if (!format) return E_POINTER;
    if (mode==AUDCLNT_SHAREMODE_EXCLUSIVE) return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;
    if (mode!=AUDCLNT_SHAREMODE_SHARED) return E_INVALIDARG;
    if (!closest) return E_POINTER;
    if (render_supported(format,0)) return S_OK;
    HRESULT hr=mix_format(iface,closest);
    return FAILED(hr) ? hr : S_FALSE;
}

struct render_packet {
    WAVEHDR header;
    struct render_packet *next;
    short samples[];
};
struct render_stream {
    IAudioClient client;
    IAudioRenderClient render;
    IAudioClock clock;
    LONG refs;
    SRWLOCK lock;
    HWAVEOUT device;
    BOOL started,floating,event_driven;
    HANDLE event;
    UINT timer;
    BYTE *buffer;
    UINT rate,capacity,padding,reserved;
    UINT64 position;
    struct render_packet *head,*tail;
};
static struct render_stream *stream(IAudioClient *iface)
{ return CONTAINING_RECORD(iface,struct render_stream,client); }

static void reap_packets(struct render_stream *s)
{
    while (s->head && (s->head->header.dwFlags&WHDR_DONE)) {
        struct render_packet *p=s->head;
        if (waveOutUnprepareHeader(s->device,&p->header,sizeof(p->header))) break;
        s->head=p->next;
        if (!s->head) s->tail=NULL;
        s->padding-=p->header.dwBufferLength/4;
        s->position+=p->header.dwBufferLength/4;
        HeapFree(GetProcessHeap(),0,p);
    }
}

/* The timer owns a packet until the entire WAVEHDR is returned. The
 * device clock and free space advance inside the packet as well. Extend
 * WinMM's 32-bit position relative to the last completed header. */
static UINT unplayed_frames(struct render_stream *s)
{
    MMTIME now={TIME_SAMPLES};
    if (!s->head || waveOutGetPosition(s->device,&now,sizeof(now)) || now.wType!=TIME_SAMPLES)
        return s->padding;
    DWORD consumed=now.u.sample-(DWORD)s->position;
    return consumed<=s->padding ? s->padding-consumed : s->padding;
}
static ULONG release_stream(struct render_stream *s)
{
    ULONG refs=InterlockedDecrement(&s->refs);
    if (!refs) {
        if (s->timer) timeKillEvent(s->timer);
        if (s->device) {
            waveOutReset(s->device);
            reap_packets(s);
            waveOutClose(s->device);
        }
        if (s->buffer) HeapFree(GetProcessHeap(),0,s->buffer);
        HeapFree(GetProcessHeap(),0,s);
    }
    return refs;
}
#define STREAM_INTERFACE(type,member) \
static ULONG WINAPI type##_addref(type *iface) \
{ return InterlockedIncrement(&CONTAINING_RECORD(iface,struct render_stream,member)->refs); } \
static ULONG WINAPI type##_release(type *iface) \
{ return release_stream(CONTAINING_RECORD(iface,struct render_stream,member)); } \
static HRESULT WINAPI type##_query(type *iface,REFIID iid,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!same_guid(iid,&IID_IUnknown) && !same_guid(iid,&IID_##type)) return E_NOINTERFACE; \
    type##_addref(iface); \
    *out=iface; \
    return S_OK; \
}
STREAM_INTERFACE(IAudioClient,client)
STREAM_INTERFACE(IAudioClock,clock)
STREAM_INTERFACE(IAudioRenderClient,render)
#undef STREAM_INTERFACE

static HRESULT WINAPI initialize(IAudioClient *iface,AUDCLNT_SHAREMODE mode,DWORD flags,
                                 REFERENCE_TIME duration,REFERENCE_TIME period,
                                 const WAVEFORMATEX *format,LPCGUID session)
{
    if (!format) return E_POINTER;
    if (mode==AUDCLNT_SHAREMODE_EXCLUSIVE) return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;
    if (mode!=AUDCLNT_SHAREMODE_SHARED || duration<0 || duration>20000000 || period<0) return E_INVALIDARG;
    if (flags&AUDCLNT_STREAMFLAGS_LOOPBACK) return AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    if (!render_supported(format,flags)) return AUDCLNT_E_UNSUPPORTED_FORMAT;
    struct render_stream *s=stream(iface);
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    if (s->device) { hr=AUDCLNT_E_ALREADY_INITIALIZED; goto done; }
    UINT rate=format->nSamplesPerSec;
    WAVEFORMATEX pcm={WAVE_FORMAT_PCM,2,rate,rate*4,4,16,0};
    if (waveOutOpen(NULL,WAVE_MAPPER,&pcm,0,0,WAVE_FORMAT_QUERY)) {
        hr=AUDCLNT_E_UNSUPPORTED_FORMAT;
        goto done;
    }
    UINT frames=(UINT)((duration*rate+9999999)/10000000);
    UINT minimum=(4*PERIOD_MS*rate+999)/1000;
    if (frames<minimum) frames=minimum;
    BYTE *data=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,frames*format->nBlockAlign);
    if (!data) { hr=E_OUTOFMEMORY; goto done; }
    HWAVEOUT device=NULL;
    if (waveOutOpen(&device,WAVE_MAPPER,&pcm,0,0,CALLBACK_NULL) || waveOutPause(device)) {
        if (device) waveOutClose(device);
        HeapFree(GetProcessHeap(),0,data);
        hr=AUDCLNT_E_DEVICE_INVALIDATED;
        goto done;
    }
    s->floating=format->wBitsPerSample==32;
    s->event_driven=(flags&AUDCLNT_STREAMFLAGS_EVENTCALLBACK)!=0;
    s->rate=rate;
    s->capacity=frames;
    s->buffer=data;
    s->device=device;
done:
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static HRESULT WINAPI buffer_size(IAudioClient *iface,UINT32 *out)
{
    if (!out) return E_POINTER;
    if (!stream(iface)->device) return AUDCLNT_E_NOT_INITIALIZED;
    *out=stream(iface)->capacity;
    return S_OK;
}
static HRESULT WINAPI latency(IAudioClient *iface,REFERENCE_TIME *out)
{
    if (!out) return E_POINTER;
    if (!stream(iface)->device) return AUDCLNT_E_NOT_INITIALIZED;
    *out=PERIOD_MS*10000;
    return S_OK;
}
static HRESULT WINAPI padding(IAudioClient *iface,UINT32 *out)
{
    if (!out) return E_POINTER;
    struct render_stream *s=stream(iface);
    if (!s->device) return AUDCLNT_E_NOT_INITIALIZED;
    AcquireSRWLockExclusive(&s->lock);
    reap_packets(s);
    *out=unplayed_frames(s);
    ReleaseSRWLockExclusive(&s->lock);
    return S_OK;
}
static HRESULT WINAPI device_period(IAudioClient *iface,REFERENCE_TIME *normal,REFERENCE_TIME *minimum)
{
    if (!normal && !minimum) return E_POINTER;
    if (normal) *normal=PERIOD_MS*10000;
    if (minimum) *minimum=PERIOD_MS*10000;
    return S_OK;
}
static HRESULT WINAPI start_stream(IAudioClient *iface)
{
    struct render_stream *s=stream(iface);
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    if (!s->device) hr=AUDCLNT_E_NOT_INITIALIZED;
    else if (s->started) hr=AUDCLNT_E_NOT_STOPPED;
    else if (s->event_driven && !s->event) hr=AUDCLNT_E_EVENTHANDLE_NOT_SET;
    else {
        if (s->event) {
            s->timer=timeSetEvent(PERIOD_MS,1,(LPTIMECALLBACK)s->event,0,
                                  TIME_CALLBACK_EVENT_SET|TIME_PERIODIC|TIME_KILL_SYNCHRONOUS);
            if (!s->timer) hr=E_OUTOFMEMORY;
        }
        if (SUCCEEDED(hr)) {
            if (waveOutRestart(s->device)) {
                if (s->timer) timeKillEvent(s->timer);
                s->timer=0;
                hr=AUDCLNT_E_DEVICE_INVALIDATED;
            } else s->started=TRUE;
        }
    }
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static HRESULT WINAPI stop_stream(IAudioClient *iface)
{
    struct render_stream *s=stream(iface);
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    if (!s->device) hr=AUDCLNT_E_NOT_INITIALIZED;
    else if (!s->started) hr=S_FALSE;
    else {
        if (s->timer) timeKillEvent(s->timer);
        s->timer=0;
        s->started=FALSE;
        if (waveOutPause(s->device)) hr=AUDCLNT_E_DEVICE_INVALIDATED;
    }
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static HRESULT WINAPI reset_stream(IAudioClient *iface)
{
    struct render_stream *s=stream(iface);
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    if (!s->device) hr=AUDCLNT_E_NOT_INITIALIZED;
    else if (s->started) hr=AUDCLNT_E_NOT_STOPPED;
    else if (s->reserved) hr=AUDCLNT_E_BUFFER_OPERATION_PENDING;
    else if (waveOutReset(s->device) || waveOutPause(s->device)) hr=AUDCLNT_E_DEVICE_INVALIDATED;
    else { reap_packets(s); s->position=0; }
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static HRESULT WINAPI set_event(IAudioClient *iface,HANDLE event)
{
    struct render_stream *s=stream(iface);
    if (!s->device) return AUDCLNT_E_NOT_INITIALIZED;
    if (!s->event_driven) return AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED;
    if (!event) return E_INVALIDARG;
    return InterlockedCompareExchangePointer(&s->event,event,NULL) ? HRESULT_FROM_WIN32(ERROR_INVALID_NAME) : S_OK;
}
static HRESULT WINAPI service(IAudioClient *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct render_stream *s=stream(iface);
    if (!s->device) return AUDCLNT_E_NOT_INITIALIZED;
    if (same_guid(iid,&IID_IAudioRenderClient)) *out=&s->render;
    else if (same_guid(iid,&IID_IAudioClock)) *out=&s->clock;
    else return E_NOINTERFACE;
    IAudioClient_addref(iface);
    return S_OK;
}

static HRESULT WINAPI get_buffer(IAudioRenderClient *iface,UINT32 frames,BYTE **out)
{
    struct render_stream *s=CONTAINING_RECORD(iface,struct render_stream,render);
    if (!out) return E_POINTER;
    *out=NULL;
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    reap_packets(s);
    if (s->reserved) hr=AUDCLNT_E_OUT_OF_ORDER;
    else if (frames>s->capacity-unplayed_frames(s)) hr=AUDCLNT_E_BUFFER_TOO_LARGE;
    else if (frames) {
        s->reserved=frames;
        *out=s->buffer;
    }
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static short pcm_sample(float sample)
{
    if (sample!=sample) return 0;
    if (sample>=1.0f) return 32767;
    if (sample<=-1.0f) return -32768;
    return (short)(sample*32768.0f);
}
static HRESULT WINAPI release_buffer(IAudioRenderClient *iface,UINT32 frames,DWORD flags)
{
    struct render_stream *s=CONTAINING_RECORD(iface,struct render_stream,render);
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&s->lock);
    if (!frames) s->reserved=0;
    else if (!s->reserved) hr=AUDCLNT_E_OUT_OF_ORDER;
    else if (frames!=s->reserved) hr=AUDCLNT_E_INVALID_SIZE;
    else if (flags&~AUDCLNT_BUFFERFLAGS_SILENT) hr=E_INVALIDARG;
    else {
        struct render_packet *packet=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*packet)+frames*4);
        if (!packet) { hr=E_OUTOFMEMORY; goto done; }
        if (!(flags&AUDCLNT_BUFFERFLAGS_SILENT)) {
            for (UINT i=0;i<frames*2;i++)
                packet->samples[i]=s->floating ? pcm_sample(((float *)s->buffer)[i]) : ((short *)s->buffer)[i];
        }
        WAVEHDR *header=&packet->header;
        header->lpData=(LPSTR)packet->samples;
        header->dwBufferLength=frames*4;
        if (waveOutPrepareHeader(s->device,header,sizeof(*header)) ||
            waveOutWrite(s->device,header,sizeof(*header))) {
            waveOutUnprepareHeader(s->device,header,sizeof(*header));
            HeapFree(GetProcessHeap(),0,packet);
            hr=AUDCLNT_E_DEVICE_INVALIDATED;
        } else {
            if (s->tail) s->tail->next=packet;
            else s->head=packet;
            s->tail=packet;
            s->padding+=frames;
            s->reserved=0;
        }
    }
done:
    ReleaseSRWLockExclusive(&s->lock);
    return hr;
}
static HRESULT WINAPI frequency(IAudioClock *iface,UINT64 *out)
{
    if (!out) return E_POINTER;
    *out=CONTAINING_RECORD(iface,struct render_stream,clock)->rate;
    return S_OK;
}
static HRESULT WINAPI position(IAudioClock *iface,UINT64 *frames,UINT64 *time)
{
    if (!frames) return E_POINTER;
    struct render_stream *s=CONTAINING_RECORD(iface,struct render_stream,clock);
    AcquireSRWLockExclusive(&s->lock);
    reap_packets(s);
    *frames=s->position+s->padding-unplayed_frames(s);
    if (time) {
        LARGE_INTEGER now,hz;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&now);
        *time=now.QuadPart/hz.QuadPart*10000000 + now.QuadPart%hz.QuadPart*10000000/hz.QuadPart;
    }
    ReleaseSRWLockExclusive(&s->lock);
    return S_OK;
}
static HRESULT WINAPI characteristics(IAudioClock *iface,DWORD *out)
{
    if (!out) return E_POINTER;
    *out=AUDIOCLOCK_CHARACTERISTIC_FIXED_FREQ;
    return S_OK;
}

static const IAudioClientVtbl client_methods={
    INTERFACE_METHODS(IAudioClient),initialize,buffer_size,latency,padding,supported,mix_format,
    device_period,start_stream,stop_stream,reset_stream,set_event,service,
};
static const IAudioRenderClientVtbl render_methods={
    INTERFACE_METHODS(IAudioRenderClient),get_buffer,release_buffer,
};
static const IAudioClockVtbl clock_methods={
    INTERFACE_METHODS(IAudioClock),frequency,position,characteristics,
};
static HRESULT create_client(void **out)
{
    struct render_stream *s=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    s->client.lpVtbl=&client_methods;
    s->render.lpVtbl=&render_methods;
    s->clock.lpVtbl=&clock_methods;
    s->refs=1;
    *out=&s->client;
    return S_OK;
}
