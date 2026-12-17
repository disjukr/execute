/* SPDX-License-Identifier: LGPL-2.1-or-later
 * DirectSound software buffers for PE32 and PE32+. Reuse Wine's control,
 * descriptor and split-lock semantics. Web Audio owns the output mixer. */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <dsound.h>
unsigned DisplayAudio(unsigned,void *);
static const GUID endpoint={0x6ca195ec,0x919a,0x4b08,{0x88,0xbc,0x40,0x62,0x90,0x35,0xac,0xe9}};
static const GUID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

typedef struct {
    IDirectSound8 iface;
    LONG refs;
    struct device_info {
        DWORD priolevel,speaker_config;
        DSCAPS drvcaps;
    } caps,*device;
    BOOL ds8;
} IDirectSoundImpl;
struct storage {
    LONG refs,lockedbytes;
    BYTE memory[];
};
typedef struct {
    IDirectSoundBuffer8 iface;
    LONG refs;
    CRITICAL_SECTION lock;
    IDirectSoundImpl *owner;
    struct storage *buffer;
    DSBUFFERDESC dsbd;
    WAVEFORMATEX format,*pwfx;
    struct { LONG lVolume,lPan; } volpan;
    DWORD buflen,freq,ds3db_freq,state,playflags;
    DWORD sec_mixpos,sec_playpos,stamp,fraction;
} IDirectSoundBufferImpl;

static IDirectSoundImpl *impl_from_IDirectSound8(IDirectSound8 *iface)
{
    return CONTAINING_RECORD(iface,IDirectSoundImpl,iface);
}
static IDirectSoundBufferImpl *impl_from_IDirectSoundBuffer8(IDirectSoundBuffer8 *iface)
{
    return CONTAINING_RECORD(iface,IDirectSoundBufferImpl,iface);
}
static HRESULT WINAPI IDirectSoundBufferImpl_GetCurrentPosition(IDirectSoundBuffer8 *,DWORD *,DWORD *);
#define STATE_STOPPED 0
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define AcquireSRWLockShared EnterCriticalSection
#define ReleaseSRWLockShared LeaveCriticalSection
#define AcquireSRWLockExclusive EnterCriticalSection
#define ReleaseSRWLockExclusive LeaveCriticalSection
#undef CopyMemory
#define CopyMemory(dst,src,n) __movsb((BYTE *)(dst),(const BYTE *)(src),(n))
#include "wine-dsound.inc"

static BOOL equal(REFGUID a,REFGUID b)
{
    for (unsigned i=0;i<sizeof(GUID);i++) if (((BYTE *)a)[i]!=((BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static void publish_region(IDirectSoundBufferImpl *b,UINT op,DWORD offset,DWORD length)
{
    /* Keep the object identity and the sample address at the calling
       DLL's pointer width. The mixer only receives a copy of the samples. */
    struct {
        const void *id, *samples;
        DWORD size, rate, channels, bits, position;
        LONG pan, volume;
        DWORD offset, length;
    } data={b,b->buffer->memory,b->buflen,b->freq,b->format.nChannels,
            b->format.wBitsPerSample,b->sec_playpos,b->volpan.lPan,b->volpan.lVolume,offset,length};
    DisplayAudio(op | (sizeof(void *) == 8 ? 0x100 : 0), &data);
}

static void publish(IDirectSoundBufferImpl *b,UINT op)
{
    publish_region(b,op,0,b->buflen);
}

/* Advance by complete sample frames. Keep fractional frames across polls
 * so a 44.1 kHz cursor does not drift, even when polled every millisecond. */
static void advance(IDirectSoundBufferImpl *b)
{
    DWORD now=DisplayAudio(8,NULL),elapsed=now-b->stamp;
    b->stamp=now;
    DWORD align=b->format.nBlockAlign,len=b->buflen/align;
    while (elapsed && b->state) {
        DWORD step=min(elapsed,10000),units=step*b->freq+b->fraction;
        DWORD cursor=b->sec_playpos/align+units/1000;
        b->fraction=units%1000;
        elapsed-=step;
        if (cursor>=len && !(b->playflags&DSBPLAY_LOOPING)) {
            b->state=STATE_STOPPED;
            b->fraction=cursor=0;
        }
        b->sec_playpos=cursor%len*align;
    }
}
static HRESULT WINAPI IDirectSoundBufferImpl_GetCurrentPosition(IDirectSoundBuffer8 *iface,DWORD *play,DWORD *write)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    EnterCriticalSection(&b->lock);
    advance(b);
    if (play) *play=b->sec_playpos;
    /* The mixer reports a 10 ms write lead while playing. */
    DWORD lead=b->state ? (b->freq/100)*b->format.nBlockAlign : 0;
    if (write) *write=(b->sec_playpos+lead)%b->buflen;
    LeaveCriticalSection(&b->lock);
    return DS_OK;
}
static HRESULT WINAPI buffer_query(IDirectSoundBuffer8 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!equal(iid,&unknown) && !equal(iid,&IID_IDirectSoundBuffer) &&
        (!equal(iid,&IID_IDirectSoundBuffer8) || (b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER)))
        return E_NOINTERFACE;
    IDirectSoundBuffer8_AddRef(iface);
    *out=iface;
    return S_OK;
}
static ULONG WINAPI retain(IDirectSoundBuffer8 *iface)
{
    return InterlockedIncrement(&impl_from_IDirectSoundBuffer8(iface)->refs);
}
static ULONG WINAPI release(IDirectSoundBuffer8 *iface)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    LONG refs=InterlockedDecrement(&b->refs);
    if (!refs) {
        if (b->state) publish(b,2);
        if (!InterlockedDecrement(&b->buffer->refs)) HeapFree(GetProcessHeap(),0,b->buffer);
        IDirectSound8_Release(&b->owner->iface);
        DeleteCriticalSection(&b->lock);
        HeapFree(GetProcessHeap(),0,b);
    }
    return refs;
}
static HRESULT WINAPI lock_buffer(IDirectSoundBuffer8 *iface,DWORD off,DWORD size,void **p,DWORD *n,
                                  void **q,DWORD *m,DWORD flags)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if ((b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER) && b->owner->device->priolevel!=DSSCL_WRITEPRIMARY)
        return DSERR_PRIOLEVELNEEDED;
    return IDirectSoundBufferImpl_Lock(iface,off,size,p,n,q,m,flags);
}
static BOOL valid_region(IDirectSoundBufferImpl *b,void *p,DWORD n)
{
    UINT_PTR offset=(UINT_PTR)p-(UINT_PTR)b->buffer->memory;
    return (!p && !n) || (offset<b->buflen && n<=b->buflen-offset);
}
static HRESULT WINAPI unlock_buffer(IDirectSoundBuffer8 *iface,void *p,DWORD n,void *q,DWORD m)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!q) m=0;
    if (!valid_region(b,p,n) || !valid_region(b,q,m)) return DSERR_INVALIDPARAM;
    EnterCriticalSection(&b->lock);
    b->buffer->lockedbytes-=n+m;
    advance(b);
    if (b->state && (n || m)) {
        /* A streaming lock can straddle the end of the looping buffer.
         * Send one wrapped patch, preserving the original playback clock. */
        DWORD offset=(BYTE *)(n ? p : q)-b->buffer->memory;
        if (!(b->playflags&DSBPLAY_LOOPING)) publish(b,1);
        else if (!n || !m || (q==b->buffer->memory && offset+n==b->buflen && m<=offset))
            publish_region(b,10,offset,n+m);
        else publish(b,4);
    }
    LeaveCriticalSection(&b->lock);
    return DS_OK;
}
static HRESULT WINAPI play_buffer(IDirectSoundBuffer8 *iface,DWORD reserved,DWORD priority,DWORD flags)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if ((b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER) && !(flags&DSBPLAY_LOOPING)) return DSERR_INVALIDPARAM;
    EnterCriticalSection(&b->lock);
    advance(b);
    if (!b->state || ((flags^b->playflags)&DSBPLAY_LOOPING)) {
        b->playflags=flags;
        b->state=1;
        publish(b,flags&DSBPLAY_LOOPING ? 4 : 1);
    }
    LeaveCriticalSection(&b->lock);
    return DS_OK;
}
static HRESULT WINAPI stop_buffer(IDirectSoundBuffer8 *iface)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    EnterCriticalSection(&b->lock);
    advance(b);
    if (b->state) publish(b,2);
    b->state=STATE_STOPPED;
    LeaveCriticalSection(&b->lock);
    return DS_OK;
}
static HRESULT WINAPI seek_buffer(IDirectSoundBuffer8 *iface,DWORD pos)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER) return DSERR_INVALIDCALL;
    HRESULT hr=IDirectSoundBufferImpl_SetCurrentPosition(iface,pos);
    if (SUCCEEDED(hr)) {
        b->stamp=DisplayAudio(8,NULL);
        b->fraction=0;
        if (b->state) publish(b,b->playflags&DSBPLAY_LOOPING ? 4 : 1);
    }
    return hr;
}
static HRESULT WINAPI buffer_status(IDirectSoundBuffer8 *iface,DWORD *out)
{
    IDirectSoundBufferImpl_GetCurrentPosition(iface,NULL,NULL);
    return IDirectSoundBufferImpl_GetStatus(iface,out);
}
static HRESULT WINAPI set_frequency(IDirectSoundBuffer8 *iface,DWORD rate)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!(b->dsbd.dwFlags&DSBCAPS_CTRLFREQUENCY)) return DSERR_CONTROLUNAVAIL;
    if (!rate) rate=b->format.nSamplesPerSec;
    if (rate<DSBFREQUENCY_MIN || rate>DSBFREQUENCY_MAX) return DSERR_INVALIDPARAM;
    EnterCriticalSection(&b->lock);
    advance(b);
    if (b->freq!=rate) {
        b->freq=rate;
        if (b->state) publish(b,3);
    }
    LeaveCriticalSection(&b->lock);
    return DS_OK;
}
static HRESULT WINAPI set_pan(IDirectSoundBuffer8 *iface,LONG pan)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!(b->dsbd.dwFlags&DSBCAPS_CTRLPAN)) return DSERR_CONTROLUNAVAIL;
    if (pan<DSBPAN_LEFT || pan>DSBPAN_RIGHT) return DSERR_INVALIDPARAM;
    b->volpan.lPan=pan;
    if (b->state) publish(b,3);
    return DS_OK;
}
static HRESULT WINAPI set_volume(IDirectSoundBuffer8 *iface,LONG volume)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!(b->dsbd.dwFlags&DSBCAPS_CTRLVOLUME)) return DSERR_CONTROLUNAVAIL;
    if (volume<DSBVOLUME_MIN || volume>DSBVOLUME_MAX) return DSERR_INVALIDPARAM;
    b->volpan.lVolume=volume;
    if (b->state) publish(b,3);
    return DS_OK;
}
static BOOL pcm_format(const WAVEFORMATEX *f)
{
    return f && f->wFormatTag==WAVE_FORMAT_PCM && (f->nChannels==1 || f->nChannels==2) &&
        (f->wBitsPerSample==8 || f->wBitsPerSample==16) &&
        f->nSamplesPerSec>=3000 && f->nSamplesPerSec<=192000 &&
        f->nBlockAlign==f->nChannels*f->wBitsPerSample/8 &&
        f->nAvgBytesPerSec==f->nBlockAlign*f->nSamplesPerSec;
}
static void use_format(IDirectSoundBufferImpl *b,const WAVEFORMATEX *f)
{
    b->format=(WAVEFORMATEX){WAVE_FORMAT_PCM,f->nChannels,f->nSamplesPerSec,f->nAvgBytesPerSec,
        f->nBlockAlign,f->wBitsPerSample,0};
    b->pwfx=&b->format;
    b->freq=f->nSamplesPerSec;
}
static HRESULT WINAPI set_format(IDirectSoundBuffer8 *iface,const WAVEFORMATEX *f)
{
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    if (!(b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER)) return DSERR_INVALIDCALL;
    if (b->owner->device->priolevel<DSSCL_PRIORITY) return DSERR_PRIOLEVELNEEDED;
    if (!pcm_format(f)) return DSERR_BADFORMAT;
    use_format(b,f);
    return DS_OK;
}
static HRESULT WINAPI set_fx(IDirectSoundBuffer8 *iface,DWORD count,DSEFFECTDESC *effects,DWORD *results)
{
    if (count && !effects) return DSERR_INVALIDPARAM;
    if (results) for (DWORD i=0;i<count;i++) results[i]=DSFXR_UNKNOWN;
    return count ? DSERR_FXUNAVAILABLE : DS_OK;
}
static HRESULT WINAPI acquire(IDirectSoundBuffer8 *iface,DWORD flags,DWORD count,DWORD *results)
{
    if (results) for (DWORD i=0;i<count;i++) results[i]=DSFXR_UNALLOCATED;
    return count ? DSERR_FXUNAVAILABLE : DS_OK;
}
static HRESULT WINAPI object_in_path(IDirectSoundBuffer8 *iface,REFGUID cls,DWORD index,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DSERR_OBJECTNOTFOUND;
}
static HRESULT WINAPI restore(IDirectSoundBuffer8 *iface)
{
    /* The guest's CPU-backed storage survives changes to browser focus. */
    IDirectSoundBufferImpl *b=impl_from_IDirectSoundBuffer8(iface);
    return b->buffer ? DS_OK : DSERR_BUFFERLOST;
}
static IDirectSoundBuffer8Vtbl buffer_vtbl={
    .QueryInterface=buffer_query,.AddRef=retain,.Release=release,
    .GetCaps=IDirectSoundBufferImpl_GetCaps,.GetCurrentPosition=IDirectSoundBufferImpl_GetCurrentPosition,
    .GetFormat=IDirectSoundBufferImpl_GetFormat,.GetVolume=IDirectSoundBufferImpl_GetVolume,
    .GetPan=IDirectSoundBufferImpl_GetPan,.GetFrequency=IDirectSoundBufferImpl_GetFrequency,
    .GetStatus=buffer_status,.Initialize=IDirectSoundBufferImpl_Initialize,
    .Lock=lock_buffer,.Play=play_buffer,.SetCurrentPosition=seek_buffer,.SetFormat=set_format,
    .SetVolume=set_volume,.SetPan=set_pan,.SetFrequency=set_frequency,.Stop=stop_buffer,
    .Unlock=unlock_buffer,.Restore=restore,.SetFX=set_fx,.AcquireResources=acquire,
    .GetObjectInPath=object_in_path
};

static HRESULT WINAPI query(IDirectSound8 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&unknown) && !equal(iid,&IID_IDirectSound) &&
        !(impl_from_IDirectSound8(iface)->ds8 && equal(iid,&IID_IDirectSound8))) return E_NOINTERFACE;
    IDirectSound8_AddRef(iface);
    *out=iface;
    return S_OK;
}
static ULONG WINAPI add(IDirectSound8 *iface)
{
    return InterlockedIncrement(&impl_from_IDirectSound8(iface)->refs);
}
static ULONG WINAPI drop(IDirectSound8 *iface)
{
    LONG refs=InterlockedDecrement(&impl_from_IDirectSound8(iface)->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,iface);
    return refs;
}
static HRESULT WINAPI cooperative(IDirectSound8 *iface,HWND hwnd,DWORD level)
{
    if (level<DSSCL_NORMAL || level>DSSCL_WRITEPRIMARY) return DSERR_INVALIDPARAM;
    impl_from_IDirectSound8(iface)->device->priolevel=level;
    return DS_OK;
}
static HRESULT WINAPI caps(IDirectSound8 *iface,DSCAPS *out)
{
    if (!out || out->dwSize<sizeof(*out)) return DSERR_INVALIDPARAM;
    CopyMemory(out,&impl_from_IDirectSound8(iface)->device->drvcaps,sizeof(*out));
    return DS_OK;
}
static HRESULT WINAPI initialize(IDirectSound8 *iface,const GUID *id)
{
    if (impl_from_IDirectSound8(iface)->device) return DSERR_ALREADYINITIALIZED;
    return DSERR_UNINITIALIZED;
}
static HRESULT allocate_buffer(IDirectSound8 *iface,const WAVEFORMATEX *f,DWORD flags,DWORD size,
                               struct storage *share,IDirectSoundBuffer **out)
{
    IDirectSoundBufferImpl *b=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*b));
    if (!b) return DSERR_OUTOFMEMORY;
    if (share) {
        InterlockedIncrement(&share->refs);
        b->buffer=share;
    } else {
        b->buffer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*b->buffer)+size);
        if (!b->buffer) {
            HeapFree(GetProcessHeap(),0,b);
            return DSERR_OUTOFMEMORY;
        }
        b->buffer->refs=1;
        if (f->wBitsPerSample==8) __stosb(b->buffer->memory,128,size);
    }
    b->iface.lpVtbl=&buffer_vtbl;
    b->owner=impl_from_IDirectSound8(iface);
    IDirectSound8_AddRef(iface);
    b->refs=1;
    b->buflen=size;
    b->dsbd.dwFlags=flags;
    use_format(b,f);
    InitializeCriticalSection(&b->lock);
    *out=(IDirectSoundBuffer *)&b->iface;
    return DS_OK;
}
static HRESULT WINAPI create(IDirectSound8 *iface,const DSBUFFERDESC *d,IDirectSoundBuffer **out,IUnknown *outer)
{
    if (!out) return DSERR_INVALIDPARAM;
    *out=NULL;
    if (!d || d->dwSize<sizeof(DSBUFFERDESC1) || outer || d->dwBufferBytes>DSBSIZE_MAX)
        return DSERR_INVALIDPARAM;
    if (d->dwFlags&DSBCAPS_PRIMARYBUFFER) {
        /* Like Wine, accept CTRL3D on the primary (listener) buffer.
         * Only secondary buffers represent positional sound sources. */
        static const WAVEFORMATEX primary={WAVE_FORMAT_PCM,2,48000,192000,4,16,0};
        if (d->lpwfxFormat || d->dwBufferBytes || (d->dwFlags&DSBCAPS_CTRLFX)) return DSERR_INVALIDPARAM;
        DWORD flags=(d->dwFlags&~DSBCAPS_LOCHARDWARE)|DSBCAPS_LOCSOFTWARE;
        return allocate_buffer(iface,&primary,flags,32768,NULL,out);
    }
    if (d->dwFlags&DSBCAPS_LOCHARDWARE) return DSERR_ALLOCATED;
    if (d->dwFlags&DSBCAPS_CTRL3D) return DSERR_CONTROLUNAVAIL;
    if (d->dwBufferBytes<DSBSIZE_MIN) return DSERR_INVALIDPARAM;
    if (!pcm_format(d->lpwfxFormat)) return DSERR_BADFORMAT;
    DWORD align=d->lpwfxFormat->nBlockAlign;
    return allocate_buffer(iface,d->lpwfxFormat,d->dwFlags,(d->dwBufferBytes+align-1)/align*align,NULL,out);
}
static HRESULT WINAPI duplicate(IDirectSound8 *iface,IDirectSoundBuffer *input,IDirectSoundBuffer **out)
{
    if (!out) return DSERR_INVALIDPARAM;
    *out=NULL;
    if (!input || (void *)input->lpVtbl!=&buffer_vtbl) return DSERR_INVALIDPARAM;
    IDirectSoundBufferImpl *b=(void *)input;
    if (b->owner!=impl_from_IDirectSound8(iface) || b->dsbd.dwFlags&DSBCAPS_PRIMARYBUFFER)
        return DSERR_INVALIDCALL;
    return allocate_buffer(iface,b->pwfx,b->dsbd.dwFlags,b->buflen,b->buffer,out);
}
static IDirectSound8Vtbl device_vtbl={
    .QueryInterface=query,.AddRef=add,.Release=drop,.CreateSoundBuffer=create,.GetCaps=caps,
    .DuplicateSoundBuffer=duplicate,.SetCooperativeLevel=cooperative,.Compact=IDirectSound8Impl_Compact,
    .GetSpeakerConfig=IDirectSound8Impl_GetSpeakerConfig,.SetSpeakerConfig=IDirectSound8Impl_SetSpeakerConfig,
    .Initialize=initialize,.VerifyCertification=IDirectSound8Impl_VerifyCertification
};

static HRESULT make_device(const GUID *id,IDirectSound8 **out,IUnknown *outer,BOOL ds8)
{
    static const GUID zero={0};
    if (!out) return DSERR_INVALIDPARAM;
    *out=NULL;
    if (outer) return DSERR_NOAGGREGATION;
    if (id && !equal(id,&zero) && !equal(id,&endpoint) && !equal(id,&DSDEVID_DefaultPlayback) &&
        !equal(id,&DSDEVID_DefaultVoicePlayback)) return DSERR_NODRIVER;
    IDirectSoundImpl *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if (!d) return DSERR_OUTOFMEMORY;
    d->iface.lpVtbl=&device_vtbl;
    d->device=&d->caps;
    d->ds8=ds8;
    d->refs=1;
    d->caps.priolevel=DSSCL_NORMAL;
    d->caps.speaker_config=DSSPEAKER_STEREO;
    d->caps.drvcaps.dwSize=sizeof(DSCAPS);
    d->caps.drvcaps.dwFlags=DSCAPS_CONTINUOUSRATE|DSCAPS_PRIMARYMONO|DSCAPS_PRIMARYSTEREO|
        DSCAPS_PRIMARY8BIT|DSCAPS_PRIMARY16BIT|DSCAPS_SECONDARYMONO|DSCAPS_SECONDARYSTEREO|
        DSCAPS_SECONDARY8BIT|DSCAPS_SECONDARY16BIT;
    d->caps.drvcaps.dwMinSecondarySampleRate=DSBFREQUENCY_MIN;
    d->caps.drvcaps.dwMaxSecondarySampleRate=DSBFREQUENCY_MAX;
    d->caps.drvcaps.dwPrimaryBuffers=1;
    *out=&d->iface;
    return DS_OK;
}
HRESULT WINAPI DirectSoundCreate(const GUID *id,IDirectSound **out,IUnknown *outer)
{
    return make_device(id,(IDirectSound8 **)out,outer,FALSE);
}
HRESULT WINAPI DirectSoundCreate8(const GUID *id,IDirectSound8 **out,IUnknown *outer)
{
    return make_device(id,out,outer,TRUE);
}
HRESULT WINAPI DirectSoundEnumerateA(LPDSENUMCALLBACKA callback,void *user)
{
    if (!callback) return DSERR_INVALIDPARAM;
    GUID id=endpoint;
    if (callback(NULL,"Primary Sound Driver","",user)) callback(&id,"Web Audio","dsound.dll",user);
    return DS_OK;
}
HRESULT WINAPI DirectSoundEnumerateW(LPDSENUMCALLBACKW callback,void *user)
{
    if (!callback) return DSERR_INVALIDPARAM;
    GUID id=endpoint;
    if (callback(NULL,L"Primary Sound Driver",L"",user)) callback(&id,L"Web Audio",L"dsound.dll",user);
    return DS_OK;
}
