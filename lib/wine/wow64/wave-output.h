/* SPDX-License-Identifier: LGPL-2.1-or-later
 * PCM transport for Wine's WinMM callbacks and WAVEHDR contract. The guest
 * holds the headers until completion. Web Audio takes a snapshot of each
 * payload on submission, in advance of the previous header finishing. */
struct wave_callback {
    HWAVEOUT handle;
    DWORD flags;
    DWORD_PTR callback,user;
};
struct wave_output {
    struct wave_output *next;
    struct wave_callback cb;
    WAVEFORMATEX format;
    WAVEHDR *head,*tail;
    DWORD started,due,fraction,paused_at;
    DWORD start_fraction,completed;
    ULONGLONG queued;
    BOOL paused;
};
static struct wave_output *wave_outputs;
static UINT next_wave_id;

static struct wave_output *find_wave(HWAVEOUT handle)
{
    for (struct wave_output *d=wave_outputs;d;d=d->next)
        if (d->cb.handle==handle) return d;
    return NULL;
}

static MMRESULT prepare_wave_header(BOOL render,BOOL prepare,HWAVE handle,WAVEHDR *h)
{
    EnterCriticalSection(&WINMM_cs);
    MMRESULT result=MMSYSERR_INVALHANDLE;
    if (render && find_wave((HWAVEOUT)handle)) {
        result=MMSYSERR_NOERROR;
        if (prepare) h->dwFlags=(h->dwFlags|WHDR_PREPARED)&~(WHDR_DONE|WHDR_INQUEUE);
        else if (h->dwFlags&WHDR_INQUEUE) result=WAVERR_STILLPLAYING;
        else h->dwFlags&=~WHDR_PREPARED;
    }
    LeaveCriticalSection(&WINMM_cs);
    return result;
}
static MMRESULT wave_position(HWAVEOUT handle,MMTIME *time);
#include "wine-wave.inc"

static void wave_notify(struct wave_callback cb,UINT msg,WAVEHDR *h)
{
    DriverCallback(cb.callback,HIWORD(cb.flags),(HDRVR)cb.handle,msg,cb.user,(DWORD_PTR)h,0);
}

static BOOL wave_pcm(LPCWAVEFORMATEX f)
{
    if (f->wFormatTag==WAVE_FORMAT_EXTENSIBLE) {
        const WAVEFORMATEXTENSIBLE *ext=(const WAVEFORMATEXTENSIBLE *)f;
        static const GUID pcm={WAVE_FORMAT_PCM,0,0x10,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
        if (f->cbSize<22 || (ext->Samples.wValidBitsPerSample &&
            ext->Samples.wValidBitsPerSample!=f->wBitsPerSample)) return FALSE;
        for (unsigned n=0;n<sizeof(GUID);++n)
            if (((const BYTE *)&ext->SubFormat)[n]!=((const BYTE *)&pcm)[n]) return FALSE;
    } else if (f->wFormatTag!=WAVE_FORMAT_PCM) return FALSE;
    return (f->nChannels==1 || f->nChannels==2) && (f->wBitsPerSample==8 || f->wBitsPerSample==16) &&
        f->nSamplesPerSec>=3000 && f->nSamplesPerSec<=192000 &&
        f->nBlockAlign==f->nChannels*f->wBitsPerSample/8 &&
        f->nAvgBytesPerSec==f->nSamplesPerSec*f->nBlockAlign;
}

MMRESULT WINAPI waveOutOpen(LPHWAVEOUT out,UINT id,LPCWAVEFORMATEX format,DWORD_PTR callback,
                            DWORD_PTR user,DWORD flags)
{
    if ((!out && !(flags&WAVE_FORMAT_QUERY)) || !format) return MMSYSERR_INVALPARAM;
    MMRESULT mr=WINMM_CheckCallback(callback,flags,FALSE);
    if (mr) return mr;
    if (id && id!=WAVE_MAPPER) return MMSYSERR_BADDEVICEID;
    if (!wave_pcm(format)) return WAVERR_BADFORMAT;
    if (flags&WAVE_FORMAT_QUERY) return MMSYSERR_NOERROR;
    struct wave_output *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if (!d) return MMSYSERR_NOMEM;
    /* PCMWAVEFORMAT does not have a cbSize field. */
    d->format=(WAVEFORMATEX){WAVE_FORMAT_PCM,format->nChannels,format->nSamplesPerSec,
        format->nAvgBytesPerSec,format->nBlockAlign,format->wBitsPerSample,0};
    EnterCriticalSection(&WINMM_cs);
    do { *out=(HWAVEOUT)(UINT_PTR)++next_wave_id; } while (!*out || find_wave(*out));
    struct wave_callback cb={*out,flags,callback,user};
    d->cb=cb;
    d->next=wave_outputs;
    wave_outputs=d;
    LeaveCriticalSection(&WINMM_cs);
    wave_notify(cb,WOM_OPEN,NULL);
    return MMSYSERR_NOERROR;
}

static void wave_end_time(struct wave_output *d)
{
    /* Preserve fractions of a millisecond across adjacent headers. */
    DWORD rate=d->format.nSamplesPerSec,n=d->head->dwBufferLength/d->format.nBlockAlign;
    DWORD rem=(n%rate)*1000+d->fraction;
    d->started=d->due;
    d->start_fraction=d->fraction;
    d->due+=(n/rate)*1000+rem/rate;
    d->fraction=rem%rate;
}

/* Count frames already played even if the timer thread has not returned
 * their headers. The preceding header can end partway into a millisecond.
 * Subtract that fraction before rounding down to a sample boundary. */
static ULONGLONG played_in_queue(const struct wave_output *d,DWORD now)
{
    DWORD elapsed=now-d->started,rate=d->format.nSamplesPerSec;
    if (!d->head || (LONG)elapsed<=0) return 0;
    DWORD seconds=elapsed/1000,rem=(elapsed%1000)*rate;
    if (rem<d->start_fraction) {
        if (!seconds) return 0;
        seconds--;
        rem+=1000*rate;
    }
    ULONGLONG frames=(ULONGLONG)seconds*rate+(rem-d->start_fraction)/1000;
    return frames<d->queued ? frames : d->queued;
}

static MMRESULT wave_position(HWAVEOUT handle,MMTIME *time)
{
    MMRESULT result=MMSYSERR_INVALHANDLE;
    EnterCriticalSection(&WINMM_cs);
    const struct wave_output *d=find_wave(handle);
    if (d) {
        DWORD now=d->paused ? d->paused_at : DisplayAudio(8,NULL);
        DWORD frames=d->completed+(DWORD)played_in_queue(d,now);
        result=WINMM_FramesToMMTime(time,frames,d->format.nSamplesPerSec,d->format.nAvgBytesPerSec);
    }
    LeaveCriticalSection(&WINMM_cs);
    return result;
}

static WAVEHDR *wave_done(struct wave_output *d)
{
    WAVEHDR *h=d->head;
    DWORD frames=h->dwBufferLength/d->format.nBlockAlign;
    d->queued-=frames;
    d->completed+=frames;
    d->head=h->lpNext;
    if (!d->head) d->tail=NULL;
    h->lpNext=NULL;
    h->dwFlags=(h->dwFlags|WHDR_DONE)&~WHDR_INQUEUE;
    return h;
}

/* Called with WINMM_cs held. A callback may submit another header, close
 * this device, or register a new timer. Rescan both queues after it runs. */
static int complete_wave_headers(void)
{
    if (!wave_outputs) return -1;
    /* Keep the worker parked between headers until the last device closes. */
    int delay=INT_MAX;
    DWORD now=DisplayAudio(8,NULL);
    for (struct wave_output *d=wave_outputs;d;d=d->next) {
        if (d->paused || !d->head) continue;
        int delta=d->due-now;
        if (delta>0) {
            if (delta<delay) delay=delta;
            continue;
        }
        struct wave_callback cb=d->cb;
        WAVEHDR *h=wave_done(d);
        if (d->head) wave_end_time(d);
        LeaveCriticalSection(&WINMM_cs);
        wave_notify(cb,WOM_DONE,h);
        EnterCriticalSection(&WINMM_cs);
        return 0;
    }
    return delay;
}

/* Keep both pointer fields at guest width, as for DirectSound. */
static BOOL wave_packet(struct wave_output *d,WAVEHDR *h,DWORD offset)
{
    struct {
        HWAVEOUT device;
        const char *data;
        DWORD size,rate,channels,bits,position,pan,volume;
    } packet={d->cb.handle,h ? h->lpData+offset : NULL,h ? h->dwBufferLength-offset : 0,
              d->format.nSamplesPerSec,d->format.nChannels,d->format.wBitsPerSample,0,0,0};
    return DisplayAudio((h ? 6 : 7) | (sizeof(void *)==8 ? 0x100 : 0),&packet);
}

MMRESULT WINAPI waveOutWrite(HWAVEOUT handle,WAVEHDR *h,UINT size)
{
    EnterCriticalSection(&WINMM_cs);
    struct wave_output *d=find_wave(handle);
    MMRESULT mr=MMSYSERR_NOERROR;
    if (!d) mr=MMSYSERR_INVALHANDLE;
    else if (!h || size<sizeof(*h)) mr=MMSYSERR_INVALPARAM;
    else if (!h->lpData || !(h->dwFlags&WHDR_PREPARED)) mr=WAVERR_UNPREPARED;
    else if (h->dwFlags&WHDR_INQUEUE) mr=WAVERR_STILLPLAYING;
    else if ((h->dwFlags&WHDR_BEGINLOOP) && h->dwLoops>1) mr=MMSYSERR_NOTSUPPORTED;
    else if (!d->head && !start_timer_thread()) mr=MMSYSERR_NOMEM;
    else {
        if (h->dwBufferLength>0x10000000 || (!d->paused && !wave_packet(d,h,0))) mr=MMSYSERR_NODRIVER;
        else {
            h->lpNext=NULL;
            h->dwFlags=(h->dwFlags&~WHDR_DONE)|WHDR_INQUEUE;
            d->queued+=h->dwBufferLength/d->format.nBlockAlign;
            if (d->tail) d->tail->lpNext=h;
            else {
                d->head=h;
                d->due=d->paused ? d->paused_at : DisplayAudio(8,NULL);
                d->fraction=0;
                wave_end_time(d);
            }
            d->tail=h;
        }
    }
    LeaveCriticalSection(&WINMM_cs);
    return mr;
}

MMRESULT WINAPI waveOutPause(HWAVEOUT handle)
{
    EnterCriticalSection(&WINMM_cs);
    struct wave_output *d=find_wave(handle);
    if (d && !d->paused) {
        d->paused=TRUE;
        d->paused_at=DisplayAudio(8,NULL);
        if (d->head) wave_packet(d,NULL,0);
    }
    LeaveCriticalSection(&WINMM_cs);
    return d ? MMSYSERR_NOERROR : MMSYSERR_INVALHANDLE;
}

MMRESULT WINAPI waveOutRestart(HWAVEOUT handle)
{
    MMRESULT mr=MMSYSERR_NOERROR;
    EnterCriticalSection(&WINMM_cs);
    struct wave_output *d=find_wave(handle);
    if (!d) mr=MMSYSERR_INVALHANDLE;
    else if (d->paused) {
        /* The application must keep queued headers valid until WOM_DONE.
         * Resubmit just the unplayed frames, including headers added while
         * paused. The timer worker still owns all completion callbacks. */
        ULONGLONG skip=played_in_queue(d,d->paused_at);
        for (WAVEHDR *h=d->head;h;h=h->lpNext) {
            DWORD frames=h->dwBufferLength/d->format.nBlockAlign;
            if (skip>=frames) { skip-=frames; continue; }
            if (!wave_packet(d,h,skip*d->format.nBlockAlign)) {
                wave_packet(d,NULL,0);
                mr=MMSYSERR_NODRIVER;
                break;
            }
            skip=0;
        }
        if (!mr) {
            DWORD paused=DisplayAudio(8,NULL)-d->paused_at;
            d->started+=paused;
            d->due+=paused;
            d->paused=FALSE;
            if (timer_wake) SetEvent(timer_wake);
        }
    }
    LeaveCriticalSection(&WINMM_cs);
    return mr;
}

MMRESULT WINAPI waveOutReset(HWAVEOUT handle)
{
    EnterCriticalSection(&WINMM_cs);
    struct wave_output *d=find_wave(handle);
    if (!d) {
        LeaveCriticalSection(&WINMM_cs);
        return MMSYSERR_INVALHANDLE;
    }
    struct wave_callback cb=d->cb;
    wave_packet(d,NULL,0);
    WAVEHDR *head=d->head;
    d->head=d->tail=NULL;
    d->completed=0;
    d->queued=0;
    d->paused=FALSE;
    if (timer_wake) SetEvent(timer_wake);
    LeaveCriticalSection(&WINMM_cs);
    while (head) {
        WAVEHDR *h=head;
        head=h->lpNext;
        h->lpNext=NULL;
        h->dwFlags=(h->dwFlags|WHDR_DONE)&~WHDR_INQUEUE;
        wave_notify(cb,WOM_DONE,h);
    }
    return MMSYSERR_NOERROR;
}

MMRESULT WINAPI waveOutClose(HWAVEOUT handle)
{
    EnterCriticalSection(&WINMM_cs);
    struct wave_output **link=&wave_outputs;
    while (*link && (*link)->cb.handle!=handle) link=&(*link)->next;
    struct wave_output *d=*link;
    if (!d || d->head) {
        LeaveCriticalSection(&WINMM_cs);
        return d ? WAVERR_STILLPLAYING : MMSYSERR_INVALHANDLE;
    }
    /* The browser also tracks the end of a stream containing only silence. */
    wave_packet(d,NULL,0);
    *link=d->next;
    if (timer_wake) SetEvent(timer_wake);
    struct wave_callback cb=d->cb;
    LeaveCriticalSection(&WINMM_cs);
    HeapFree(GetProcessHeap(),0,d);
    wave_notify(cb,WOM_CLOSE,NULL);
    return MMSYSERR_NOERROR;
}

/* No microphone endpoint. Keep the zero-device contract for programs
 * that import both halves of the waveform API. */
MMRESULT WINAPI waveInGetDevCapsW(UINT_PTR id,LPWAVEINCAPSW caps,UINT size)
{
    return MMSYSERR_BADDEVICEID;
}
MMRESULT WINAPI waveInOpen(LPHWAVEIN out,UINT id,LPCWAVEFORMATEX format,DWORD_PTR callback,
                           DWORD_PTR user,DWORD flags)
{
    if ((!out && !(flags&WAVE_FORMAT_QUERY)) || !format) return MMSYSERR_INVALPARAM;
    MMRESULT mr=WINMM_CheckCallback(callback,flags,FALSE);
    return mr ? mr : MMSYSERR_BADDEVICEID;
}
MMRESULT WINAPI waveInAddBuffer(HWAVEIN device,WAVEHDR *h,UINT size)
{
    if (!h || size<sizeof(*h)) return MMSYSERR_INVALPARAM;
    if (!(h->dwFlags&WHDR_PREPARED)) return WAVERR_UNPREPARED;
    return MMSYSERR_INVALHANDLE;
}
MMRESULT WINAPI waveInStart(HWAVEIN device) { return MMSYSERR_INVALHANDLE; }
MMRESULT WINAPI waveInStop(HWAVEIN device) { return MMSYSERR_INVALHANDLE; }
MMRESULT WINAPI waveInReset(HWAVEIN device) { return MMSYSERR_INVALHANDLE; }
MMRESULT WINAPI waveInClose(HWAVEIN device) { return MMSYSERR_INVALHANDLE; }
