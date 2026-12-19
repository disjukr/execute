/* SPDX-License-Identifier: LGPL-2.1-or-later
 * A WinMM MIDI output driver for Execute's Web Audio synthesizer. Wine's
 * WinMM entry points validate IDs and dispatch driver messages. Only copies
 * of MIDI bytes leave the guest, never native device IDs or MIDIHDR pointers.
 * The synthesizer supplies no input devices. */
enum { MMDRV_MIDIOUT,MMDRV_MIDIIN };
typedef HANDLE LPWINE_MLD;
struct midi_port {
    struct midi_port *next;
    HMIDIOUT handle;
    DWORD flags;
    DWORD_PTR callback,user;
};
static struct midi_port *midi_ports;
static UINT_PTR next_midi_id;

static struct midi_port *find_midi_port(HMIDIOUT handle)
{
    for (struct midi_port *port=midi_ports;port;port=port->next)
        if (port->handle==handle) return port;
    return NULL;
}
static void midi_notify(const struct midi_port *port,UINT message,MIDIHDR *header)
{
    DriverCallback(port->callback,HIWORD(port->flags),(HDRVR)port->handle,message,
                   port->user,(DWORD_PTR)header,0);
}
static UINT MMDRV_GetNum(UINT type) { return type==MMDRV_MIDIOUT; }
static HANDLE MMDRV_Get(HANDLE handle,UINT type,BOOL by_id)
{
    if (type!=MMDRV_MIDIOUT) return NULL;
    if (by_id && (!handle || (UINT_PTR)handle==MIDI_MAPPER || handle==INVALID_HANDLE_VALUE))
        return INVALID_HANDLE_VALUE; /* identify the mapper separately from open handles */
    EnterCriticalSection(&WINMM_cs);
    BOOL valid=find_midi_port(handle)!=NULL;
    LeaveCriticalSection(&WINMM_cs);
    return valid ? handle : NULL;
}
static BOOL send_midi(DWORD message,const char *bytes,DWORD count)
{
    struct {
        UINT_PTR message;
        const char *bytes;
        DWORD size,unused[6];
    } event={message,bytes,count};
    return DisplayAudio(5|0x100,&event);
}
static UINT MMDRV_Message(HANDLE handle,UINT message,DWORD_PTR data,DWORD_PTR size)
{
    if (message==MODM_GETDEVCAPS) {
        static const MIDIOUTCAPSW caps={0xffff,1,0x0100,L"Execute Web Audio MIDI",MOD_SWSYNTH,64,64,0xffff,0};
        if (size>sizeof(caps)) size=sizeof(caps);
        for (UINT i=0;i<size;i++) ((BYTE *)data)[i]=((const BYTE *)&caps)[i];
        return MMSYSERR_NOERROR;
    }
    EnterCriticalSection(&WINMM_cs);
    struct midi_port *port=find_midi_port(handle),callback;
    MIDIHDR *header=(MIDIHDR *)data;
    UINT error=MMSYSERR_NOERROR;
    BOOL notify=FALSE;
    if (!port) error=MMSYSERR_INVALHANDLE;
    else if (message==MODM_DATA) {
        if (!send_midi((DWORD)data,NULL,0)) error=MMSYSERR_NODRIVER;
    } else if (message==MODM_RESET) {
        for (DWORD channel=0;channel<16;channel++)
            if (!send_midi((0xb0+channel)|(120<<8),NULL,0)) { error=MMSYSERR_NODRIVER; break; }
    } else if (message==MODM_PREPARE || message==MODM_UNPREPARE || message==MODM_LONGDATA) {
        if (!header || size<offsetof(MIDIHDR,dwOffset) || !header->lpData) error=MMSYSERR_INVALPARAM;
        else if (header->dwFlags&MHDR_INQUEUE) error=MIDIERR_STILLPLAYING;
        else if (message==MODM_PREPARE) header->dwFlags|=MHDR_PREPARED;
        else if (message==MODM_UNPREPARE) header->dwFlags&=~MHDR_PREPARED;
        else if (!(header->dwFlags&MHDR_PREPARED)) error=MIDIERR_UNPREPARED;
        else if (!header->dwBufferLength || header->dwBufferLength>65536) error=MMSYSERR_INVALPARAM;
        else if (!send_midi(0,header->lpData,header->dwBufferLength)) error=MMSYSERR_NODRIVER;
        else {
            /* The worker has copied the buffer. Release the lock before a
             * callback can close this port or return the header. */
            header->dwFlags|=MHDR_DONE;
            callback=*port;
            notify=TRUE;
        }
    } else error=MMSYSERR_NOTSUPPORTED;
    LeaveCriticalSection(&WINMM_cs);
    if (notify) midi_notify(&callback,MOM_DONE,header);
    return error;
}

#define memcpy(dst,src,count) __movsb((BYTE *)(dst),(const BYTE *)(src),count)
#include "wine-midi-device.inc"
#undef memcpy

MMRESULT WINAPI midiOutOpen(LPHMIDIOUT out,UINT id,DWORD_PTR callback,DWORD_PTR user,DWORD flags)
{
    if (!out) return MMSYSERR_INVALPARAM;
    *out=NULL;
    if (flags&~CALLBACK_TYPEMASK) return MMSYSERR_INVALFLAG;
    UINT error=WINMM_CheckCallback(callback,flags,FALSE);
    if (error) return error;
    if (id && id!=MIDI_MAPPER) return MMSYSERR_BADDEVICEID;
    struct midi_port *port=HeapAlloc(GetProcessHeap(),0,sizeof(*port));
    if (!port) return MMSYSERR_NOMEM;
    EnterCriticalSection(&WINMM_cs);
    do { *out=(HMIDIOUT)++next_midi_id; } while (!*out || find_midi_port(*out));
    struct midi_port opened={midi_ports,*out,flags,callback,user};
    *port=opened;
    midi_ports=port;
    LeaveCriticalSection(&WINMM_cs);
    midi_notify(&opened,MOM_OPEN,NULL);
    return MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiOutGetID(HMIDIOUT handle,UINT *id)
{
    if (!id) return MMSYSERR_INVALPARAM;
    if (!MMDRV_Get(handle,MMDRV_MIDIOUT,FALSE)) return MMSYSERR_INVALHANDLE;
    *id=0;
    return MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiOutClose(HMIDIOUT handle)
{
    EnterCriticalSection(&WINMM_cs);
    struct midi_port **p=&midi_ports;
    while (*p && (*p)->handle!=handle) p=&(*p)->next;
    struct midi_port *port=*p;
    if (port) *p=port->next;
    LeaveCriticalSection(&WINMM_cs);
    if (!port) return MMSYSERR_INVALHANDLE;
    midi_notify(port,MOM_CLOSE,NULL);
    HeapFree(GetProcessHeap(),0,port);
    return MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiInOpen(LPHMIDIIN out,UINT id,DWORD_PTR callback,DWORD_PTR user,DWORD flags)
{
    if (!out) return MMSYSERR_INVALPARAM;
    *out=NULL;
    UINT error=WINMM_CheckCallback(callback,flags,FALSE);
    return error ? error : MMSYSERR_BADDEVICEID;
}
MMRESULT WINAPI midiInClose(HMIDIIN handle) { return MMSYSERR_INVALHANDLE; }
