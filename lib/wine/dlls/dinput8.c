/* SPDX-License-Identifier: LGPL-2.1-or-later
 * DirectInput 8 buffered and immediate keyboard and pointer input from the guest desktop.
 * Core enumeration, version checks, A/W callbacks and device metadata are
 * supplied by Wine. Raw HID and force feedback have no worker provider. */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#define DIRECTINPUT_VERSION 0x0800
#define DECLSPEC_HOTPATCH
#include <windows.h>
#include <ole2.h>
#include <dinput.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define _dump_cooperativelevel_DI(flags) ((void)0)
#define enum_callback_wrapper(callback,instance,ref) (callback)((instance),(ref))
static const GUID empty_guid;
#define GUID_NULL empty_guid
enum { STATUS_ACQUIRED=1,STATUS_UNPLUGGED=2 };

struct dinput {
    IDirectInput8W IDirectInput8W_iface;
    IDirectInput8A IDirectInput8A_iface;
    LONG ref;
    DWORD dwVersion,evsequence;
};
struct dinput_device {
    IDirectInputDevice8W IDirectInputDevice8W_iface;
    IDirectInputDevice8A IDirectInputDevice8A_iface;
    LONG ref;
    GUID guid;
    DIDEVICEINSTANCEW instance;
    DIDEVCAPS caps;
    CRITICAL_SECTION crit;
    HWND win;
    DWORD dwCoopLevel,status;
    BOOL keyboard,absolute;
    POINT last,position;
    DWORD sequence,buffersize,queue_len,queue_head,queue_tail;
    BOOL overflow;
    DIDEVICEOBJECTDATA *data_queue;
    DWORD size,objects;
    struct input_field { DWORD offset; BYTE index; } fields[256];
};
static struct dinput *impl_from_IDirectInput8W(IDirectInput8W *p)
{ return CONTAINING_RECORD(p,struct dinput,IDirectInput8W_iface); }
static struct dinput *impl_from_IDirectInput8A(IDirectInput8A *p)
{ return CONTAINING_RECORD(p,struct dinput,IDirectInput8A_iface); }
static IDirectInput8W *IDirectInput8W_from_impl(struct dinput *impl)
{ return &impl->IDirectInput8W_iface; }
static struct dinput_device *impl_from_IDirectInputDevice8W(IDirectInputDevice8W *p)
{ return CONTAINING_RECORD(p,struct dinput_device,IDirectInputDevice8W_iface); }
static IDirectInputDevice8W *device_w(IDirectInputDevice8A *p)
{ return &CONTAINING_RECORD(p,struct dinput_device,IDirectInputDevice8A_iface)->IDirectInputDevice8W_iface; }

static const IDirectInput8WVtbl dinput8_vtbl;
static const IDirectInput8AVtbl dinput8_a_vtbl;
static const IDirectInputDevice8WVtbl dinput_device_vtbl;
static const IDirectInputDevice8AVtbl dinput_device_a_vtbl;

static HRESULT dinput_create(IUnknown **out)
{
    struct dinput *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->ref=1;
    obj->IDirectInput8W_iface.lpVtbl=&dinput8_vtbl;
    obj->IDirectInput8A_iface.lpVtbl=&dinput8_a_vtbl;
    *out=(IUnknown *)&obj->IDirectInput8W_iface;
    return S_OK;
}

#include "wine-dinput8.inc"

static ULONG WINAPI dinput8_AddRef(IDirectInput8W *iface)
{ return InterlockedIncrement(&impl_from_IDirectInput8W(iface)->ref); }
static ULONG WINAPI dinput8_Release(IDirectInput8W *iface)
{
    struct dinput *obj=impl_from_IDirectInput8W(iface);
    LONG count=InterlockedDecrement(&obj->ref);
    if (!count) HeapFree(GetProcessHeap(),0,obj);
    return count;
}
static HRESULT WINAPI dinput8_QueryInterface(IDirectInput8W *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_IDirectInput8W)) *out=iface;
    else if (IsEqualIID(iid,&IID_IDirectInput8A)) *out=&impl_from_IDirectInput8W(iface)->IDirectInput8A_iface;
    else { *out=NULL; return E_NOINTERFACE; }
    dinput8_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI dinput8_GetDeviceStatus(IDirectInput8W *iface,REFGUID id)
{
    if (!id) return E_POINTER;
    if (!impl_from_IDirectInput8W(iface)->dwVersion) return DIERR_NOTINITIALIZED;
    return IsEqualGUID(id,&GUID_SysMouse) || IsEqualGUID(id,&GUID_SysKeyboard) ? DI_OK : DI_NOTATTACHED;
}

static HRESULT WINAPI dinput8_CreateDevice(IDirectInput8W *iface,REFGUID id,IDirectInputDevice8W **out,IUnknown *outer)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_POINTER;
    if (outer) return CLASS_E_NOAGGREGATION;
    HRESULT hr=dinput8_GetDeviceStatus(iface,id);
    if (FAILED(hr)) return hr;
    if (hr!=DI_OK) return DIERR_DEVICENOTREG;
    struct dinput_device *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->ref=1;
    obj->IDirectInputDevice8W_iface.lpVtbl=&dinput_device_vtbl;
    obj->IDirectInputDevice8A_iface.lpVtbl=&dinput_device_a_vtbl;
    obj->guid=*id;
    obj->keyboard=IsEqualGUID(id,&GUID_SysKeyboard);
    obj->instance.dwSize=sizeof(obj->instance);
    (obj->keyboard ? keyboard_enum_device : mouse_enum_device)(0,0,&obj->instance,DIRECTINPUT_VERSION);
    obj->caps=(DIDEVCAPS){sizeof(DIDEVCAPS),DIDC_ATTACHED,obj->instance.dwDevType,
                          obj->keyboard?0:2,obj->keyboard?256:5};
    InitializeCriticalSection(&obj->crit);
    *out=&obj->IDirectInputDevice8W_iface;
    return DI_OK;
}
static HRESULT WINAPI dinput8_a_CreateDevice(IDirectInput8A *iface,REFGUID id,IDirectInputDevice8A **out,IUnknown *outer)
{
    if (!out) return E_POINTER;
    IDirectInputDevice8W *device;
    HRESULT hr=dinput8_CreateDevice(IDirectInput8W_from_impl(impl_from_IDirectInput8A(iface)),id,&device,outer);
    *out=FAILED(hr) ? NULL : &impl_from_IDirectInputDevice8W(device)->IDirectInputDevice8A_iface;
    return hr;
}
static ULONG WINAPI dinput_device_AddRef(IDirectInputDevice8W *iface)
{ return InterlockedIncrement(&impl_from_IDirectInputDevice8W(iface)->ref); }
static HRESULT WINAPI dinput_device_Poll(IDirectInputDevice8W *iface);
#include "wine-dinput8-queue.inc"

/* Records originate in the guest's accepted hardware input stream.
 * A zero sequence subscribes at the current position. The current cursor
 * is also returned so the first relative motion has the right origin. */
static void start_input_queue(struct dinput_device *obj)
{
    unsigned state[4];
    obj->queue_tail=obj->queue_head=obj->overflow=0;
    if (obj->queue_len && GuiRequest(NULL,GUI_DIRECT_INPUT,0,state)) {
        obj->sequence=state[0];
        obj->position=(POINT){state[1],state[2]};
    }
}
static void stop_input_queue(struct dinput_device *obj)
{
    if (obj->sequence) GuiRequest(NULL,GUI_DIRECT_INPUT,~0u,NULL);
    obj->sequence=0;
    obj->queue_tail=obj->queue_head=obj->overflow=0;
}
static void poll_input_queue(struct dinput_device *obj)
{
    unsigned r[4];
    for (unsigned n=0;obj->sequence && n<1024;++n) {
        if (!GuiRequest(NULL,GUI_DIRECT_INPUT,obj->sequence,r) || !r[0] || r[0]==obj->sequence) return;
        obj->sequence=r[0];
        DWORD type=r[1],value=r[2];
        if (type==~0u) {
            obj->overflow=TRUE;
            obj->position=(POINT){r[2],r[3]};
            return;
        }
        if (obj->keyboard) {
            if (!(type&0x1000000)) continue;
            type=map_dik_code(type&511,(type>>16)&255,obj->instance.dwDevType>>8,DIRECTINPUT_VERSION);
        } else {
            if (type>=8) continue;
            if (type<2) {
                LONG *coord=type ? &obj->position.y : &obj->position.x;
                if (!obj->absolute) value-=(DWORD)*coord;
                *coord=r[2];
                if (!obj->absolute && !value) continue;
            }
        }
        for (DWORD i=0;i<obj->objects;i++) {
            if (obj->fields[i].index!=type) continue;
            queue_event(obj,i,value,r[3],obj->sequence);
            break;
        }
    }
}
static ULONG WINAPI dinput_device_Release(IDirectInputDevice8W *iface)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    LONG count=InterlockedDecrement(&obj->ref);
    if (!count) {
        stop_input_queue(obj);
        if (obj->data_queue) HeapFree(GetProcessHeap(),0,obj->data_queue);
        DeleteCriticalSection(&obj->crit);
        HeapFree(GetProcessHeap(),0,obj);
    }
    return count;
}
static HRESULT WINAPI dinput_device_QueryInterface(IDirectInputDevice8W *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_IDirectInputDevice8W)) *out=iface;
    else if (IsEqualIID(iid,&IID_IDirectInputDevice8A)) *out=&impl_from_IDirectInputDevice8W(iface)->IDirectInputDevice8A_iface;
    else { *out=NULL; return E_NOINTERFACE; }
    dinput_device_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI dinput_device_a_QueryInterface(IDirectInputDevice8A *iface,REFIID iid,void **out)
{ return dinput_device_QueryInterface(device_w(iface),iid,out); }
static ULONG WINAPI dinput_device_a_AddRef(IDirectInputDevice8A *iface)
{ return dinput_device_AddRef(device_w(iface)); }
static ULONG WINAPI dinput_device_a_Release(IDirectInputDevice8A *iface)
{ return dinput_device_Release(device_w(iface)); }
static HRESULT WINAPI dinput_device_a_GetDeviceInfo(IDirectInputDevice8A *iface,DIDEVICEINSTANCEA *out)
{
    if (!out) return E_POINTER;
    if (out->dwSize!=sizeof(*out) && out->dwSize!=sizeof(DIDEVICEINSTANCE_DX3A)) return DIERR_INVALIDPARAM;
    dideviceinstance_wtoa(&impl_from_IDirectInputDevice8W(device_w(iface))->instance,out);
    return DI_OK;
}

static HRESULT WINAPI dinput_device_SetDataFormat(IDirectInputDevice8W *iface,LPCDIDATAFORMAT format)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    if (!format || format->dwSize!=sizeof(*format) || format->dwObjSize!=sizeof(DIOBJECTDATAFORMAT) ||
        !format->dwDataSize || format->dwDataSize>65536 || !format->rgodf || format->dwNumObjs>256)
        return DIERR_INVALIDPARAM;
    struct input_field fields[256];
    UINT count=0,next_button=0,next_axis=0;
    for (UINT i=0;i<format->dwNumObjs;++i) {
        const DIOBJECTDATAFORMAT *item=format->rgodf+i;
        DWORD index=DIDFT_GETINSTANCE(item->dwType);
        BOOL any=(item->dwType&DIDFT_INSTANCEMASK)==DIDFT_ANYINSTANCE;
        BOOL axis=(item->dwType&DIDFT_AXIS)!=0;
        DWORD bytes=axis ? 4 : 1;
        if (bytes>format->dwDataSize || item->dwOfs>format->dwDataSize-bytes) return DIERR_INVALIDPARAM;
        BOOL found=FALSE;
        if (axis && !obj->keyboard) {
            if (item->pguid && IsEqualGUID(item->pguid,&GUID_XAxis)) index=0;
            else if (item->pguid && IsEqualGUID(item->pguid,&GUID_YAxis)) index=1;
            else if (item->pguid && IsEqualGUID(item->pguid,&GUID_ZAxis)) index=2;
            else if (any) index=next_axis++;
            found=index<2;
        } else if (item->dwType&DIDFT_BUTTON) {
            if (any) index=next_button++;
            found=index<(obj->keyboard?256:5);
            if (!obj->keyboard) index+=3;
        }
        if (found) fields[count++]=(struct input_field){item->dwOfs,(BYTE)index};
        else if (!(item->dwType&DIDFT_OPTIONAL)) return DIERR_INVALIDPARAM;
    }
    EnterCriticalSection(&obj->crit);
    HRESULT hr=DIERR_ACQUIRED;
    if (!obj->status) {
        memcpy(obj->fields,fields,count*sizeof(fields[0]));
        obj->absolute=!!(format->dwFlags&DIDF_ABSAXIS);
        obj->size=format->dwDataSize;
        obj->objects=count;
        hr=DI_OK;
    }
    LeaveCriticalSection(&obj->crit);
    return hr;
}
static HRESULT WINAPI dinput_device_Acquire(IDirectInputDevice8W *iface)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    HRESULT hr=DI_OK;
    EnterCriticalSection(&obj->crit);
    if (obj->status) hr=S_FALSE;
    else if (!obj->size) hr=DIERR_INVALIDPARAM;
    else if ((obj->dwCoopLevel&DISCL_FOREGROUND) && GetForegroundWindow()!=obj->win) hr=DIERR_OTHERAPPHASPRIO;
    else {
        if (!obj->keyboard) GetCursorPos(&obj->last);
        start_input_queue(obj);
        obj->status=STATUS_ACQUIRED;
    }
    LeaveCriticalSection(&obj->crit);
    return hr;
}
static HRESULT WINAPI dinput_device_Unacquire(IDirectInputDevice8W *iface)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    EnterCriticalSection(&obj->crit);
    HRESULT hr=obj->status ? DI_OK : S_FALSE;
    stop_input_queue(obj);
    obj->status=0;
    LeaveCriticalSection(&obj->crit);
    return hr;
}
static HRESULT WINAPI dinput_device_Poll(IDirectInputDevice8W *iface)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    EnterCriticalSection(&obj->crit);
    HRESULT hr=DI_NOEFFECT;
    if (!obj->status) hr=DIERR_NOTACQUIRED;
    else if ((obj->dwCoopLevel&DISCL_FOREGROUND) && GetForegroundWindow()!=obj->win) hr=DIERR_INPUTLOST;
    else poll_input_queue(obj);
    LeaveCriticalSection(&obj->crit);
    return hr;
}
static HRESULT WINAPI dinput_device_GetDeviceState(IDirectInputDevice8W *iface,DWORD size,void *data)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    if (!data) return E_POINTER;
    EnterCriticalSection(&obj->crit);
    HRESULT hr=dinput_device_Poll(iface);
    if (FAILED(hr)) goto done;
    if (size!=obj->size) { hr=DIERR_INVALIDPARAM; goto done; }
    BYTE keys[256],state[256]={0};
    if (!GetKeyboardState(keys)) { hr=DIERR_INPUTLOST; goto done; }
    memset(data,0,size);
    POINT cursor;
    if (obj->keyboard) {
        for (UINT k=8;k<256;++k) if (keys[k]&0x80) {
            UINT scan=MapVirtualKeyW(k,MAPVK_VK_TO_VSC_EX);
            if (scan) state[map_dik_code((scan&255)|(scan>255?0x100:0),k,
                obj->instance.dwDevType>>8,DIRECTINPUT_VERSION)]=0x80;
        }
    } else {
        if (!GetCursorPos(&cursor)) { hr=DIERR_INPUTLOST; goto done; }
        static const BYTE buttons[]={VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2};
        for (UINT j=0;j<5;++j) state[3+j]=keys[buttons[j]]&0x80;
    }
    for (UINT i=0;i<obj->objects;++i) {
        BYTE *dest=(BYTE *)data+obj->fields[i].offset;
        UINT index=obj->fields[i].index;
        if (obj->keyboard || index>=3) *dest=state[index];
        else {
            LONG value=index ? cursor.y : cursor.x;
            if (!obj->absolute) value-=index ? obj->last.y : obj->last.x;
            memcpy(dest,&value,4);
        }
    }
    if (!obj->keyboard) obj->last=cursor;
    hr=DI_OK;
done:
    LeaveCriticalSection(&obj->crit);
    return hr;
}
static HRESULT WINAPI dinput_device_SetEventNotification(IDirectInputDevice8W *iface,HANDLE event)
{ return event ? DIERR_UNSUPPORTED : DI_OK; }
static HRESULT WINAPI dinput_device_GetProperty(IDirectInputDevice8W *iface,REFGUID prop,DIPROPHEADER *property)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    if (!property || property->dwHeaderSize!=sizeof(*property)) return DIERR_INVALIDPARAM;
    if (prop!=DIPROP_AXISMODE && prop!=DIPROP_BUFFERSIZE) return DIERR_UNSUPPORTED;
    if (property->dwSize!=sizeof(DIPROPDWORD)) return DIERR_INVALIDPARAM;
    ((DIPROPDWORD *)property)->dwData=prop==DIPROP_BUFFERSIZE ? obj->buffersize :
        obj->absolute ? DIPROPAXISMODE_ABS : DIPROPAXISMODE_REL;
    return DI_OK;
}
static HRESULT WINAPI dinput_device_SetProperty(IDirectInputDevice8W *iface,REFGUID prop,const DIPROPHEADER *property)
{
    struct dinput_device *obj=impl_from_IDirectInputDevice8W(iface);
    if (!property || property->dwHeaderSize!=sizeof(*property)) return DIERR_INVALIDPARAM;
    if (prop!=DIPROP_AXISMODE && prop!=DIPROP_BUFFERSIZE) return DIERR_UNSUPPORTED;
    if (property->dwSize!=sizeof(DIPROPDWORD)) return DIERR_INVALIDPARAM;
    if (obj->status) return DIERR_ACQUIRED;
    DWORD value=((const DIPROPDWORD *)property)->dwData;
    if (prop==DIPROP_BUFFERSIZE) {
        if (property->dwHow!=DIPH_DEVICE || property->dwObj) return DIERR_INVALIDPARAM;
        const DWORD limit=min(value,1024);
        DIDEVICEOBJECTDATA *next=limit ? HeapAlloc(GetProcessHeap(),0,limit*sizeof(*next)) : NULL;
        if (limit && !next) return DIERR_OUTOFMEMORY;
        EnterCriticalSection(&obj->crit);
        HRESULT hr=DIERR_ACQUIRED;
        if (!obj->status) {
            DIDEVICEOBJECTDATA *old=obj->data_queue;
            obj->data_queue=next;
            next=old;
            obj->buffersize=value;
            obj->queue_len=limit;
            obj->queue_head=obj->queue_tail=obj->overflow=0;
            hr=DI_OK;
        }
        LeaveCriticalSection(&obj->crit);
        if (next) HeapFree(GetProcessHeap(),0,next);
        return hr;
    }
    if (value!=DIPROPAXISMODE_ABS && value!=DIPROPAXISMODE_REL) return DIERR_INVALIDPARAM;
    obj->absolute=value==DIPROPAXISMODE_ABS;
    return DI_OK;
}
#include "dinput8-vtables.inc"
