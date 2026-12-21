/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define INITGUID
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmsystem.h>
#include "midi-output-probe.h"

void start(void)
{
    HMODULE ole=LoadLibraryW(L"ole32.dll");
#define LOAD_COM(name) __typeof__(&name) p##name=(void *)GetProcAddress(ole,#name); if (!p##name) ExitProcess(1)
    LOAD_COM(CoInitializeEx);
    LOAD_COM(CoUninitialize);
    LOAD_COM(CoCreateInstance);
    LOAD_COM(CoTaskMemFree);
    if (FAILED(pCoInitializeEx(NULL,COINIT_MULTITHREADED))) ExitProcess(2);
    IMMDeviceEnumerator *enumerator;
    if (pCoCreateInstance(&CLSID_MMDeviceEnumerator,NULL,CLSCTX_INPROC_SERVER,
                          &IID_IMMDeviceEnumerator,(void **)&enumerator)) ExitProcess(3);
    IMMDeviceCollection *collection;
    IMMDevice *device;
    UINT count;
    if (IMMDeviceEnumerator_EnumAudioEndpoints(enumerator,eCapture,DEVICE_STATE_ACTIVE,&collection) ||
        IMMDeviceCollection_GetCount(collection,&count) || count ||
        SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator,eCapture,eConsole,&device)))
        ExitProcess(4);
    IMMDeviceCollection_Release(collection);
    if (IMMDeviceEnumerator_EnumAudioEndpoints(enumerator,eRender,DEVICE_STATE_ACTIVE,&collection) ||
        IMMDeviceCollection_GetCount(collection,&count) || count!=1 ||
        IMMDeviceCollection_Item(collection,0,&device)) ExitProcess(5);
    IMMDeviceCollection_Release(collection);
    LPWSTR id;
    if (IMMDevice_GetId(device,&id) || !id || !*id) ExitProcess(6);
    IMMDevice_Release(device);
    if (IMMDeviceEnumerator_GetDevice(enumerator,id,&device)) ExitProcess(7);
    pCoTaskMemFree(id);
    IPropertyStore *store;
    PROPVARIANT value;
    if (IMMDevice_OpenPropertyStore(device,STGM_READ,&store) ||
        IPropertyStore_GetValue(store,&PKEY_Device_FriendlyName,&value) ||
        value.vt!=VT_LPWSTR || !*value.pwszVal) ExitProcess(8);
    pCoTaskMemFree(value.pwszVal);
    IPropertyStore_Release(store);
    IMMDevice_Release(device);
    if (IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator,eRender,eMultimedia,&device)) ExitProcess(9);
    IMMDeviceEnumerator_Release(enumerator);
    IAudioClient *client;
    if (IMMDevice_Activate(device,&IID_IAudioClient,CLSCTX_INPROC_SERVER,NULL,(void **)&client))
        ExitProcess(10);
    IAudioClient *adjust;
    if (IMMDevice_Activate(device,&IID_IAudioClient,CLSCTX_INPROC_SERVER,NULL,(void **)&adjust))
        ExitProcess(23);
    IMMDevice_Release(device);
    WAVEFORMATEX *format,*closest;
    if (IAudioClient_GetBufferSize(client,&count)!=AUDCLNT_E_NOT_INITIALIZED ||
        IAudioClient_GetMixFormat(client,&format) || format->nChannels!=2 ||
        format->wBitsPerSample!=32 || format->nSamplesPerSec!=48000 ||
        IAudioClient_IsFormatSupported(client,AUDCLNT_SHAREMODE_SHARED,format,&closest)!=S_OK ||
        closest) ExitProcess(11);
    WAVEFORMATEXTENSIBLE source=*(WAVEFORMATEXTENSIBLE *)format;
    source.Format.nSamplesPerSec=44100;
    source.Format.nAvgBytesPerSec=44100*source.Format.nBlockAlign;
    IAudioClock *adjusted_clock;
    UINT64 adjusted_hz;
    if (IAudioClient_Initialize(adjust,AUDCLNT_SHAREMODE_SHARED,0,10000000,0,&source.Format,NULL)
            !=AUDCLNT_E_UNSUPPORTED_FORMAT ||
        IAudioClient_Initialize(adjust,AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_RATEADJUST,
                                10000000,0,&source.Format,NULL) ||
        IAudioClient_GetBufferSize(adjust,&count) || count!=44100 ||
        IAudioClient_GetService(adjust,&IID_IAudioClock,(void **)&adjusted_clock) ||
        IAudioClock_GetFrequency(adjusted_clock,&adjusted_hz) || adjusted_hz!=44100) ExitProcess(22);
    IAudioClock_Release(adjusted_clock);
    IAudioClient_Release(adjust);
    if (IAudioClient_Initialize(client,AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                10000000,0,format,NULL) ||
        IAudioClient_Start(client)!=AUDCLNT_E_EVENTHANDLE_NOT_SET) ExitProcess(12);
    pCoTaskMemFree(format);
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    IAudioRenderClient *render;
    IAudioClock *clock;
    if (!event || IAudioClient_SetEventHandle(client,event) ||
        IAudioClient_GetService(client,&IID_IAudioRenderClient,(void **)&render) ||
        IAudioClient_GetService(client,&IID_IAudioClock,(void **)&clock) ||
        IAudioClient_GetBufferSize(client,&count) || count<480) ExitProcess(13);
    BYTE *buffer,*other;
    if (IAudioRenderClient_GetBuffer(render,count+1,&buffer)!=AUDCLNT_E_BUFFER_TOO_LARGE ||
        IAudioRenderClient_GetBuffer(render,480,&buffer) ||
        IAudioRenderClient_GetBuffer(render,1,&other)!=AUDCLNT_E_OUT_OF_ORDER ||
        IAudioClient_Reset(client)!=AUDCLNT_E_BUFFER_OPERATION_PENDING) ExitProcess(14);
    for (UINT i=0;i<480;i++) {
        ((float *)buffer)[2*i]=0.25f;
        ((float *)buffer)[2*i+1]=-0.5f;
    }
    if (IAudioRenderClient_ReleaseBuffer(render,480,0) ||
        IAudioClient_GetCurrentPadding(client,&count) || count!=480 ||
        IAudioClient_Start(client) || IAudioClient_Reset(client)!=AUDCLNT_E_NOT_STOPPED) ExitProcess(15);
    DWORD begin=GetTickCount();
    do {
        if ((DWORD)(GetTickCount()-begin)>3000 || WaitForSingleObject(event,3000)!=WAIT_OBJECT_0 ||
            IAudioClient_GetCurrentPadding(client,&count)) ExitProcess(16);
    } while (count);
    UINT64 hz,frames,qpc;
    if (IAudioClock_GetFrequency(clock,&hz) || hz!=48000 ||
        IAudioClock_GetPosition(clock,&frames,&qpc) || frames!=480 || !qpc ||
        IAudioClient_Stop(client) || IAudioClient_Stop(client)!=S_FALSE ||
        IAudioClient_Reset(client) || IAudioClock_GetPosition(clock,&frames,NULL) || frames)
        ExitProcess(17);
    /* Freeze in the middle of one long packet. A completion-only clock
     * reports zero here and the entire buffer remains unavailable. */
    if (IAudioRenderClient_GetBuffer(render,48000,&buffer) ||
        IAudioRenderClient_ReleaseBuffer(render,48000,AUDCLNT_BUFFERFLAGS_SILENT) ||
        IAudioClient_Start(client)) ExitProcess(19);
    Sleep(40);
    if (IAudioClient_Stop(client) || IAudioClock_GetPosition(clock,&frames,NULL) ||
        !frames || frames>=48000 || IAudioClient_GetCurrentPadding(client,&count) ||
        frames+count!=48000) ExitProcess(20);
    Sleep(25);
    UINT64 stopped;
    if (IAudioClock_GetPosition(clock,&stopped,NULL) || stopped!=frames ||
        IAudioRenderClient_GetBuffer(render,(UINT32)frames,&buffer) ||
        IAudioRenderClient_ReleaseBuffer(render,(UINT32)frames,AUDCLNT_BUFFERFLAGS_SILENT) ||
        IAudioClient_GetCurrentPadding(client,&count) || count!=48000 ||
        IAudioClient_Reset(client) || IAudioClock_GetPosition(clock,&frames,NULL) || frames)
        ExitProcess(21);
    IAudioClient_Release(client);
    IAudioClock_Release(clock);
    if (IAudioRenderClient_Release(render)) ExitProcess(18);
    CloseHandle(event);
    check_midi_output();
    pCoUninitialize();
    ExitProcess(42);
}
