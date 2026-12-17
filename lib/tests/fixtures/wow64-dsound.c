#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <dsound.h>

static GUID device_id;
static BOOL CALLBACK enumerate(GUID *id,const char *description,const char *module,void *data)
{
    unsigned *count=data;
    if (!*description || !module || (!!id)!=!!*count) ExitProcess(1);
    ++*count;
    if (id) device_id=*id;
    return TRUE;
}

void start(void)
{
    unsigned count=0;
    IDirectSound8 *device;
    if (DirectSoundEnumerateA(enumerate,&count)!=DS_OK || count!=2 ||
        DirectSoundCreate8(&device_id,&device,NULL)!=DS_OK) ExitProcess(2);
    DSCAPS dcaps;
    dcaps.dwSize=sizeof(dcaps);
    DWORD speakers;
    if (IDirectSound8_GetCaps(device,&dcaps)!=DS_OK || !dcaps.dwPrimaryBuffers ||
        !(dcaps.dwFlags&DSCAPS_SECONDARY16BIT) ||
        IDirectSound8_GetSpeakerConfig(device,&speakers)!=DS_OK || speakers!=DSSPEAKER_STEREO ||
        IDirectSound8_Compact(device)!=DSERR_PRIOLEVELNEEDED ||
        IDirectSound8_SetCooperativeLevel(device,(HWND)1,DSSCL_PRIORITY)!=DS_OK ||
        IDirectSound8_Compact(device)!=DS_OK) ExitProcess(3);
    IDirectSoundBuffer *primary,*buffer,*copy;
    DSBUFFERDESC desc={.dwSize=sizeof(desc),.dwFlags=DSBCAPS_PRIMARYBUFFER};
    WAVEFORMATEX format={WAVE_FORMAT_PCM,2,8000,32000,4,16,0},out;
    DWORD size;
    desc.dwFlags|=DSBCAPS_CTRLFX;
    if (IDirectSound8_CreateSoundBuffer(device,&desc,&primary,NULL)!=DSERR_INVALIDPARAM || primary)
        ExitProcess(13);
    desc.dwFlags=DSBCAPS_PRIMARYBUFFER|DSBCAPS_CTRL3D;
    if (IDirectSound8_CreateSoundBuffer(device,&desc,&primary,NULL)!=DS_OK ||
        IDirectSoundBuffer_SetFormat(primary,&format)!=DS_OK ||
        IDirectSoundBuffer_GetFormat(primary,&out,sizeof(out),&size)!=DS_OK ||
        out.nSamplesPerSec!=8000 || size!=sizeof(out) || IDirectSoundBuffer_Release(primary))
        ExitProcess(4);
    desc.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPAN|DSBCAPS_CTRLFREQUENCY|DSBCAPS_GETCURRENTPOSITION2;
    desc.dwBufferBytes=3200;
    desc.lpwfxFormat=&format;
    if (IDirectSound8_CreateSoundBuffer(device,&desc,&buffer,NULL)!=DS_OK ||
        IDirectSound8_DuplicateSoundBuffer(device,buffer,&copy)!=DS_OK) ExitProcess(5);
    IDirectSoundBuffer8 *typed;
    DSBCAPS caps={.dwSize=sizeof(caps)};
    if (IDirectSoundBuffer_QueryInterface(buffer,&IID_IDirectSoundBuffer8,(void **)&typed)!=S_OK ||
        IDirectSoundBuffer8_GetCaps(typed,&caps)!=DS_OK || caps.dwBufferBytes!=3200 ||
        !(caps.dwFlags&DSBCAPS_LOCSOFTWARE) || IDirectSoundBuffer8_Release(typed)!=1) ExitProcess(6);
    void *a,*b;
    DWORD n,m;
    if (IDirectSoundBuffer_Lock(buffer,3196,12,&a,&n,&b,&m,0)!=DS_OK ||
        !a || !b || n!=4 || m!=8) ExitProcess(7);
    *(DWORD *)b=0x10008000;
#ifdef _WIN64
    if (IDirectSoundBuffer_Unlock(buffer,(void *)((UINT_PTR)a+0x100000000ull),n,b,m)!=DSERR_INVALIDPARAM)
        ExitProcess(12);
#endif
    if (IDirectSoundBuffer_Unlock(buffer,a,n,b,m)!=DS_OK ||
        IDirectSoundBuffer_Lock(copy,0,0,&a,&n,NULL,NULL,DSBLOCK_ENTIREBUFFER)!=DS_OK ||
        n!=3200 || *(DWORD *)a!=0x10008000 ||
        IDirectSoundBuffer_Unlock(copy,a,n,NULL,0)!=DS_OK || IDirectSoundBuffer_Release(copy))
        ExitProcess(8);
    LONG pan,volume;
    DWORD rate,play,write,status;
    if (IDirectSoundBuffer_SetPan(buffer,4000)!=DS_OK ||
        IDirectSoundBuffer_SetVolume(buffer,-500)!=DS_OK ||
        IDirectSoundBuffer_GetVolume(buffer,&volume)!=DS_OK || volume!=-500 ||
        IDirectSoundBuffer_GetPan(buffer,&pan)!=DS_OK || pan!=4000 ||
        IDirectSoundBuffer_SetCurrentPosition(buffer,19)!=DS_OK ||
        IDirectSoundBuffer_GetCurrentPosition(buffer,&play,&write)!=DS_OK ||
        play!=16 || write!=16 ||
        IDirectSoundBuffer_Play(buffer,0,0,DSBPLAY_LOOPING)!=DS_OK) ExitProcess(9);
    if (IDirectSoundBuffer_Lock(buffer,3196,12,&a,&n,&b,&m,0)!=DS_OK ||
        n!=4 || m!=8) ExitProcess(14);
    *(DWORD *)a=0x12345678;
    *(DWORD *)b=0x87654321;
    if (IDirectSoundBuffer_Unlock(buffer,a,n,b,m)!=DS_OK) ExitProcess(15);
    Sleep(24);
    if (IDirectSoundBuffer_GetCurrentPosition(buffer,&play,&write)!=DS_OK ||
        play>=3200 || play%4 || write!=(play+320)%3200 ||
        IDirectSoundBuffer_GetStatus(buffer,&status)!=DS_OK ||
        status!=(DSBSTATUS_PLAYING|DSBSTATUS_LOOPING) ||
        IDirectSoundBuffer_SetFrequency(buffer,16000)!=DS_OK ||
        IDirectSoundBuffer_GetFrequency(buffer,&rate)!=DS_OK || rate!=16000 ||
        IDirectSoundBuffer_Stop(buffer)!=DS_OK ||
        IDirectSoundBuffer_SetCurrentPosition(buffer,0)!=DS_OK ||
        IDirectSoundBuffer_Play(buffer,0,0,0)!=DS_OK) ExitProcess(10);
    Sleep(80);
    if (IDirectSoundBuffer_GetStatus(buffer,&status)!=DS_OK || status ||
        IDirectSoundBuffer_Release(buffer) || IDirectSound8_Release(device)) ExitProcess(11);
    ExitProcess(42);
}
