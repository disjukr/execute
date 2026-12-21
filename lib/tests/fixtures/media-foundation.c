/* Media samples, events and device activation in an isolated guest. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

void start(void)
{
    IMFAttributes *attrs;
    IMFMediaType *type;
    IMFSample *sample;
    IMFMediaBuffer *buf,*joined;
    IMFActivate **sources=(void *)1;
    IMFMediaEventQueue *queue;
    IMFMediaEvent *event;
    IMFDXGIDeviceManager *device,*shared;
    UINT32 count,token,other;
    UINT64 size;
    GUID guid;
    const GUID empty={0};
    LONGLONG time;
    DWORD length;
    BYTE *data;
    MediaEventType kind;
    PROPVARIANT value;
    if (MFStartup(0,MFSTARTUP_LITE)!=MF_E_BAD_STARTUP_VERSION ||
        MFStartup(MF_VERSION,MFSTARTUP_LITE)!=S_OK ||
        MFCreateAttributes(&attrs,1)!=S_OK || MFCreateMediaType(&type)!=S_OK) ExitProcess(1);
    if (IMFAttributes_SetGUID(attrs,&MF_MT_MAJOR_TYPE,&MFMediaType_Video)!=S_OK ||
        IMFAttributes_SetUINT64(attrs,&MF_MT_FRAME_SIZE,((UINT64)640<<32)|360)!=S_OK ||
        IMFAttributes_SetBlob(attrs,&MF_MT_USER_DATA,(const BYTE *)"bgr",3)!=S_OK ||
        IMFAttributes_CopyAllItems(attrs,(IMFAttributes *)type)!=S_OK ||
        IMFAttributes_DeleteAllItems(attrs)!=S_OK ||
        IMFMediaType_GetMajorType(type,&guid)!=S_OK || !IsEqualGUID(&guid,&MFMediaType_Video) ||
        IMFMediaType_GetUINT64(type,&MF_MT_FRAME_SIZE,&size)!=S_OK || size!=(((UINT64)640<<32)|360) ||
        IMFMediaType_GetBlob(type,&MF_MT_USER_DATA,(BYTE *)&guid,sizeof(guid),&count)!=S_OK ||
        count!=3 || ((BYTE *)&guid)[2]!='r') ExitProcess(2);
    if (IMFAttributes_SetGUID(attrs,&MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
            &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)!=S_OK ||
        MFEnumDeviceSources(attrs,&sources,&count)!=S_OK || sources || count) ExitProcess(3);
    IMFAttributes_Release(attrs);
    IMFMediaType_Release(type);
    /* The non-graphical test runtime has no hardware session. */
    MFT_REGISTER_TYPE_INFO in={MFMediaType_Video,MFVideoFormat_NV12};
    MFT_REGISTER_TYPE_INFO out={MFMediaType_Video,MFVideoFormat_H264};
    if (MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER,MFT_ENUM_FLAG_HARDWARE,&in,&out,
            &sources,&count)!=S_OK || sources || count) ExitProcess(11);
    if (MFCreateSample(&sample)!=S_OK ||
        IMFSample_GetSampleTime(sample,&time)!=MF_E_NO_SAMPLE_TIMESTAMP ||
        IMFSample_SetSampleTime(sample,12345678901LL)!=S_OK ||
        IMFSample_GetSampleTime(sample,&time)!=S_OK || time!=12345678901LL ||
        MFCreateMemoryBuffer(4,&buf)!=S_OK ||
        IMFMediaBuffer_Lock(buf,&data,NULL,NULL)!=S_OK) ExitProcess(4);
    data[0]=37;
    if (IMFMediaBuffer_Unlock(buf)!=S_OK || IMFMediaBuffer_SetCurrentLength(buf,1)!=S_OK ||
        IMFSample_AddBuffer(sample,buf)!=S_OK || IMFSample_AddBuffer(sample,buf)!=S_OK ||
        IMFSample_ConvertToContiguousBuffer(sample,&joined)!=S_OK ||
        IMFMediaBuffer_Lock(joined,&data,NULL,&length)!=S_OK ||
        length!=2 || data[0]!=37 || data[1]!=37) ExitProcess(5);
    IMFMediaBuffer_Unlock(joined);
    IMFMediaBuffer_Release(joined);
    IMFMediaBuffer_Release(buf);
    IMFSample_Release(sample);
    if (MFCreateEventQueue(&queue)!=S_OK ||
        IMFMediaEventQueue_GetEvent(queue,MF_EVENT_FLAG_NO_WAIT,&event)!=MF_E_NO_EVENTS_AVAILABLE)
        ExitProcess(6);
    value.vt=VT_UI4;
    value.ulVal=19;
    if (IMFMediaEventQueue_QueueEventParamVar(queue,METransformHaveOutput,&empty,S_OK,&value)!=S_OK ||
        IMFMediaEventQueue_GetEvent(queue,MF_EVENT_FLAG_NO_WAIT,&event)!=S_OK ||
        IMFMediaEvent_GetType(event,&kind)!=S_OK || kind!=METransformHaveOutput ||
        IMFMediaEvent_GetValue(event,&value)!=S_OK || value.vt!=VT_UI4 || value.ulVal!=19)
        ExitProcess(7);
    IMFMediaEvent_Release(event);
    if (IMFMediaEventQueue_Shutdown(queue)!=S_OK ||
        IMFMediaEventQueue_GetEvent(queue,MF_EVENT_FLAG_NO_WAIT,&event)!=MF_E_SHUTDOWN) ExitProcess(8);
    IMFMediaEventQueue_Release(queue);
    if (MFLockDXGIDeviceManager(&token,&device)!=S_OK || MFLockDXGIDeviceManager(&other,&shared)!=S_OK ||
        token!=other || device!=shared || MFUnlockDXGIDeviceManager()!=S_OK ||
        MFUnlockDXGIDeviceManager()!=S_OK) ExitProcess(9);
    IMFDXGIDeviceManager_Release(device);
    IMFDXGIDeviceManager_Release(shared);
    ExitProcess(MFShutdown()==S_OK ? 42 : 10);
}
