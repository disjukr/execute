#define COBJMACROS
#include <windows.h>
#include <dsound.h>
unsigned DisplayAudio(unsigned,void *);
struct buffer {
    IDirectSoundBuffer iface;
    ULONG refs;
    DWORD flags,size,position,rate;
    WAVEFORMATEX format;
    LONG volume,pan;
    BOOL playing;
    BYTE data[];
};
struct audio_event { DWORD id,ptr,size,rate,channels,bits,position; LONG pan,volume; };
static void publish(struct buffer *b,unsigned op) {
    struct audio_event event={(DWORD)b,(DWORD)b->data,b->size,b->rate,b->format.nChannels,
                              b->format.wBitsPerSample,b->position,b->pan,b->volume};
    DisplayAudio(op,&event);
}
static HRESULT WINAPI query_buffer(IDirectSoundBuffer *iface,REFIID iid,void **out) {if(out)*out=NULL;return E_NOINTERFACE;}
static ULONG WINAPI retain(IDirectSoundBuffer *iface){return ++((struct buffer *)iface)->refs;}
static ULONG WINAPI release(IDirectSoundBuffer *iface){
    struct buffer *b=(void *)iface;ULONG refs=--b->refs;
    if(!refs){publish(b,2);HeapFree(GetProcessHeap(),0,b);}return refs;
}
static HRESULT WINAPI lock(IDirectSoundBuffer *iface,DWORD off,DWORD size,void **p,DWORD *n,void **q,DWORD *m,DWORD flags){
    struct buffer *b=(void *)iface;
    if(!p || !n || off>=b->size)return DSERR_INVALIDPARAM;
    if(flags&DSBLOCK_ENTIREBUFFER)size=b->size;
    if(size>b->size)return DSERR_INVALIDPARAM;
    *p=b->data+off;*n=min(size,b->size-off);
    if(q)*q=size>*n?b->data:NULL;if(m)*m=size-*n;
    return DS_OK;
}
static HRESULT WINAPI unlock(IDirectSoundBuffer *i,void *a,DWORD b,void *c,DWORD d){return DS_OK;}
static HRESULT WINAPI play(IDirectSoundBuffer *iface,DWORD reserved,DWORD priority,DWORD flags){
    struct buffer *b=(void *)iface;b->playing=TRUE;publish(b,(flags&DSBPLAY_LOOPING)?4:1);return DS_OK;
}
static HRESULT WINAPI stop(IDirectSoundBuffer *iface){struct buffer *b=(void *)iface;publish(b,2);b->playing=FALSE;return DS_OK;}
static HRESULT WINAPI seek(IDirectSoundBuffer *iface,DWORD pos){struct buffer *b=(void *)iface;if(pos>=b->size)return DSERR_INVALIDPARAM;b->position=pos;return DS_OK;}
static HRESULT WINAPI frequency(IDirectSoundBuffer *iface,DWORD *out){if(!out)return DSERR_INVALIDPARAM;*out=((struct buffer *)iface)->rate;return DS_OK;}
static HRESULT WINAPI set_frequency(IDirectSoundBuffer *iface,DWORD rate){struct buffer *b=(void *)iface;b->rate=rate?rate:b->format.nSamplesPerSec;return DS_OK;}
static HRESULT WINAPI set_pan(IDirectSoundBuffer *iface,LONG p){struct buffer *b=(void *)iface;b->pan=p;if(b->playing)publish(b,3);return DS_OK;}
static HRESULT WINAPI set_volume(IDirectSoundBuffer *iface,LONG v){struct buffer *b=(void *)iface;b->volume=v;if(b->playing)publish(b,3);return DS_OK;}
static HRESULT WINAPI set_format(IDirectSoundBuffer *iface,const WAVEFORMATEX *f){if(!f)return DSERR_INVALIDPARAM;((struct buffer *)iface)->format=*f;return DS_OK;}
static HRESULT WINAPI status(IDirectSoundBuffer *iface,DWORD *out){if(!out)return DSERR_INVALIDPARAM;*out=((struct buffer *)iface)->playing?DSBSTATUS_PLAYING:0;return DS_OK;}
static IDirectSoundBufferVtbl bv={.QueryInterface=query_buffer,.AddRef=retain,.Release=release,.Lock=lock,.Unlock=unlock,
    .Play=play,.Stop=stop,.SetCurrentPosition=seek,.GetFrequency=frequency,.SetFrequency=set_frequency,.SetPan=set_pan,
    .SetVolume=set_volume,.SetFormat=set_format,.GetStatus=status};
struct device { IDirectSound iface;ULONG refs; };
static HRESULT WINAPI query(IDirectSound *iface,REFIID iid,void **out){if(out)*out=NULL;return E_NOINTERFACE;}
static ULONG WINAPI add(IDirectSound *iface){return ++((struct device *)iface)->refs;}
static ULONG WINAPI drop(IDirectSound *iface){ULONG n=--((struct device *)iface)->refs;if(!n)HeapFree(GetProcessHeap(),0,iface);return n;}
static HRESULT WINAPI cooperative(IDirectSound *iface,HWND hwnd,DWORD level){return DS_OK;}
static HRESULT WINAPI create(IDirectSound *iface,const DSBUFFERDESC *d,IDirectSoundBuffer **out,IUnknown *outer){
    if(!d || !out || outer || d->dwBufferBytes>DSBSIZE_MAX)return DSERR_INVALIDPARAM;
    if(!(d->dwFlags&DSBCAPS_PRIMARYBUFFER) && (!d->lpwfxFormat || d->lpwfxFormat->wFormatTag!=WAVE_FORMAT_PCM))return DSERR_BADFORMAT;
    struct buffer *b=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*b)+d->dwBufferBytes);
    if(!b)return DSERR_OUTOFMEMORY;
    b->iface.lpVtbl=&bv;b->refs=1;b->flags=d->dwFlags;b->size=d->dwBufferBytes;
    if(d->lpwfxFormat){b->format=*d->lpwfxFormat;b->rate=b->format.nSamplesPerSec;}
    *out=&b->iface;return DS_OK;
}
static IDirectSoundVtbl dv={.QueryInterface=query,.AddRef=add,.Release=drop,.CreateSoundBuffer=create,.SetCooperativeLevel=cooperative};
HRESULT WINAPI DirectSoundCreate(const GUID *id,IDirectSound **out,IUnknown *outer){
    if(!out || outer)return DSERR_INVALIDPARAM;
    struct device *d=HeapAlloc(GetProcessHeap(),0,sizeof(*d));if(!d)return DSERR_OUTOFMEMORY;
    d->iface.lpVtbl=&dv;d->refs=1;*out=&d->iface;return DS_OK;
}
