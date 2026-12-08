/* WinMM stream output for the browser MIDI mapper. Process events on the guest
 * thread so that completion callbacks keep their original i386 calling convention. */
unsigned DisplayAudio(unsigned,void *);
typedef void (CALLBACK *MIDIOUTCALLBACK)(HMIDIOUT,UINT,DWORD_PTR,DWORD_PTR,DWORD_PTR);
struct midi_device {
    struct midi_device *next;
    MIDIOUTCALLBACK callback;
    DWORD_PTR instance;
    MIDIHDR *head,*tail;
    DWORD ppqn,tempo,offset;
    double due;
    BOOL running,scheduled;
};
static struct midi_device *devices;
static void emit_midi(DWORD msg) {
    DWORD words[9]={msg};DisplayAudio(5,words);
}
static struct midi_device *device(void *handle) {
    for(struct midi_device *d=devices;d;d=d->next) if(d==handle)return d;
    return NULL;
}
static MMRESULT open_device(void **out,DWORD_PTR cb,DWORD_PTR arg,DWORD flags)
{
    if(!out || ((flags&CALLBACK_TYPEMASK)!=CALLBACK_FUNCTION && (flags&CALLBACK_TYPEMASK)!=CALLBACK_NULL))return MMSYSERR_INVALPARAM;
    struct midi_device *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if(!d)return MMSYSERR_NOMEM;
    d->callback=(MIDIOUTCALLBACK)cb;d->instance=arg;d->ppqn=480;d->tempo=500000;
    d->next=devices;devices=d;*out=d;return MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiOutOpen(LPHMIDIOUT out,UINT id,DWORD_PTR cb,DWORD_PTR arg,DWORD flags){
    return id && id!=MIDI_MAPPER ? MMSYSERR_BADDEVICEID : open_device((void **)out,cb,arg,flags);
}
MMRESULT WINAPI midiStreamOpen(LPHMIDISTRM out,LPUINT id,DWORD count,DWORD_PTR cb,DWORD_PTR arg,DWORD flags){
    if(!id || count!=1)return MMSYSERR_INVALPARAM;
    return midiOutOpen((LPHMIDIOUT)out,*id,cb,arg,flags);
}
static void done(struct midi_device *d) {
    MIDIHDR *h=d->head;d->head=h->lpNext;if(!d->head)d->tail=NULL;
    d->offset=0;d->scheduled=FALSE;h->lpNext=NULL;h->dwFlags=(h->dwFlags&~MHDR_INQUEUE)|MHDR_DONE;
    if(d->callback)d->callback((HMIDIOUT)d,MOM_DONE,d->instance,(DWORD_PTR)h,0);
}
static void pump_midi(DWORD now) {
    static BOOL pumping;
    if(pumping)return;
    pumping=TRUE;
    for(struct midi_device *d=devices;d;d=d->next) while(d->running && d->head) {
        MIDIHDR *h=d->head;
        if(d->offset>h->dwBytesRecorded || h->dwBytesRecorded-d->offset<12) {
            done(d);goto finished; /* the callback may close or requeue the device */
        }
        MIDIEVENT *e=(void *)(h->lpData+d->offset);
        if(!d->scheduled) {d->due+=((double)e->dwDeltaTime*d->tempo)/(d->ppqn*1000.0);d->scheduled=TRUE;}
        if((double)now<d->due)break;
        DWORD event=e->dwEvent&~MEVT_F_CALLBACK, param=MEVT_EVENTPARM(event);
        UINT kind=MEVT_EVENTTYPE(event);
        if(kind==MEVT_SHORTMSG)emit_midi(param);
        else if(kind==MEVT_TEMPO && param)d->tempo=param;
        DWORD n=12+((event&MEVT_F_LONG)?((param+3)&~3u):0);
        d->offset+=n;d->scheduled=FALSE;
    }
finished:
    pumping=FALSE;
}
MMRESULT WINAPI midiStreamProperty(HMIDISTRM h,LPBYTE value,DWORD prop) {
    struct midi_device *d=device(h);if(!d || !value)return MMSYSERR_INVALPARAM;
    DWORD *v=(DWORD *)value;if(v[0]!=8)return MMSYSERR_INVALPARAM;
    DWORD *field=(prop&MIDIPROP_TIMEDIV)?&d->ppqn:&d->tempo;
    if(prop&MIDIPROP_GET)v[1]=*field;
    else if(v[1] && (!(prop&MIDIPROP_TIMEDIV)||v[1]<32768))*field=v[1];
    else return MMSYSERR_INVALPARAM;
    return 0;
}
MMRESULT WINAPI midiOutPrepareHeader(HMIDIOUT h,LPMIDIHDR hdr,UINT size){
    if(!device(h)||!hdr||!hdr->lpData)return MMSYSERR_INVALPARAM;
    hdr->dwFlags|=MHDR_PREPARED;return 0;
}
MMRESULT WINAPI midiOutUnprepareHeader(HMIDIOUT h,LPMIDIHDR hdr,UINT size){
    if(!device(h)||!hdr)return MMSYSERR_INVALPARAM;
    if(hdr->dwFlags&MHDR_INQUEUE)return MIDIERR_STILLPLAYING;
    hdr->dwFlags&=~MHDR_PREPARED;return 0;
}
MMRESULT WINAPI midiStreamOut(HMIDISTRM h,LPMIDIHDR hdr,UINT size) {
    struct midi_device *d=device(h);
    if(!d||!hdr||hdr->dwBytesRecorded>hdr->dwBufferLength)return MMSYSERR_INVALPARAM;
    if(!(hdr->dwFlags&MHDR_PREPARED))return MIDIERR_UNPREPARED;
    if(hdr->dwFlags&MHDR_INQUEUE)return MIDIERR_STILLPLAYING;
    hdr->dwFlags=(hdr->dwFlags&~MHDR_DONE)|MHDR_INQUEUE;hdr->lpNext=NULL;
    if(d->tail)d->tail->lpNext=hdr;else {d->head=hdr;d->due=DisplayTicks();}
    d->tail=hdr;return 0;
}
MMRESULT WINAPI midiStreamRestart(HMIDISTRM h) {
    struct midi_device *d=device(h);if(!d)return MMSYSERR_INVALHANDLE;
    if(!d->running)d->due=DisplayTicks();d->running=TRUE;return 0;
}
MMRESULT WINAPI midiOutReset(HMIDIOUT h) {
    struct midi_device *d=device(h);if(!d)return MMSYSERR_INVALHANDLE;
    d->running=FALSE;
    for(unsigned i=0;i<16;i++)emit_midi((0xb0+i)|(120<<8));
    while(device(h) && d->head) done(d);
    return 0;
}
MMRESULT WINAPI midiStreamStop(HMIDISTRM h){return midiOutReset((HMIDIOUT)h);}
MMRESULT WINAPI midiOutClose(HMIDIOUT h){
    struct midi_device **prev=&devices;
    while(*prev && *prev!=(void *)h)prev=&(*prev)->next;
    if(!*prev)return MMSYSERR_INVALHANDLE;
    struct midi_device *d=*prev;if(d->head)return MIDIERR_STILLPLAYING;
    *prev=d->next;HeapFree(GetProcessHeap(),0,d);return 0;
}
MMRESULT WINAPI midiStreamClose(HMIDISTRM h){return midiOutClose((HMIDIOUT)h);}
MMRESULT WINAPI midiOutGetVolume(HMIDIOUT h,LPDWORD v){if(!v)return MMSYSERR_INVALPARAM;*v=0xffffffff;return 0;}
MMRESULT WINAPI midiOutLongMsg(HMIDIOUT h,LPMIDIHDR hdr,UINT size){
    if(!device(h)||!hdr||!(hdr->dwFlags&MHDR_PREPARED))return MIDIERR_UNPREPARED;
    hdr->dwFlags|=MHDR_DONE;
    struct midi_device *d=device(h);if(d->callback)d->callback(h,MOM_DONE,d->instance,(DWORD_PTR)hdr,0);
    return 0;
}
