/* SPDX-License-Identifier: LGPL-2.1-or-later
 * One guest render endpoint, backed by Execute's WinMM PCM device.
 * Wine's MMDevAPI class factory creates this process-local enumerator.
 * The guest has no access to host device names or capture endpoints. */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <ole2.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define NOT_FOUND HRESULT_FROM_WIN32(ERROR_NOT_FOUND)
static BOOL same_guid(const GUID *a,const GUID *b)
{
    if (a->Data1!=b->Data1 || a->Data2!=b->Data2 || a->Data3!=b->Data3) return FALSE;
    for (unsigned i=0;i<8;i++) if (a->Data4[i]!=b->Data4[i]) return FALSE;
    return TRUE;
}
#undef IsEqualGUID
#undef IsEqualIID
#define IsEqualGUID same_guid
#define IsEqualIID same_guid

/* Endpoint objects and the two possible collections never change during
 * the process lifetime. Stream interfaces have their own reference counts. */
#define STATIC_REFS(type) \
static ULONG WINAPI type##_addref(type *iface) { return 2; } \
static ULONG WINAPI type##_release(type *iface) { return 1; }

#define STATIC_INTERFACE(type) \
STATIC_REFS(type) \
static HRESULT WINAPI type##_query(type *iface,REFIID iid,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!same_guid(iid,&IID_IUnknown) && !same_guid(iid,&IID_##type)) return E_NOINTERFACE; \
    *out=iface; \
    return S_OK; \
}
#define INTERFACE_METHODS(type) type##_query,type##_addref,type##_release

static const WCHAR endpoint_guid[]=L"{c3e7b133-546f-43fc-8aee-d3c54cb118e5}";
static const WCHAR endpoint_id[]=L"{0.0.0.00000000}.{c3e7b133-546f-43fc-8aee-d3c54cb118e5}";
static const WCHAR device_name[]=L"Speakers (Web Audio)";
static HRESULT copy_string(PCWSTR source,PWSTR *out)
{
    if (!out) return E_POINTER;
    unsigned n=0;
    while (source[n]) n++;
    *out=CoTaskMemAlloc((n+1)*sizeof(WCHAR));
    if (!*out) return E_OUTOFMEMORY;
    for (unsigned i=0;i<=n;i++) (*out)[i]=source[i];
    return S_OK;
}

#include "mmdevapi-render.h"

static const PROPERTYKEY *const property_keys[]={
    &PKEY_Device_FriendlyName,&PKEY_DeviceInterface_FriendlyName,&PKEY_Device_DeviceDesc,
    &PKEY_Device_InstanceId,&PKEY_AudioEndpoint_GUID,&PKEY_AudioEndpoint_FormFactor,
    &PKEY_AudioEndpoint_PhysicalSpeakers,&PKEY_AudioEngine_DeviceFormat,
};
STATIC_INTERFACE(IPropertyStore)
static HRESULT WINAPI store_count(IPropertyStore *iface,DWORD *count)
{
    if (!count) return E_POINTER;
    *count=ARRAY_SIZE(property_keys);
    return S_OK;
}
static HRESULT WINAPI store_at(IPropertyStore *iface,DWORD index,PROPERTYKEY *key)
{
    if (!key) return E_POINTER;
    if (index>=ARRAY_SIZE(property_keys)) return E_INVALIDARG;
    *key=*property_keys[index];
    return S_OK;
}
static HRESULT WINAPI store_value(IPropertyStore *iface,REFPROPERTYKEY key,PROPVARIANT *value)
{
    if (!value || !key) return E_POINTER;
    *value=(PROPVARIANT){0};
    for (unsigned i=0;i<ARRAY_SIZE(property_keys);i++) {
        const PROPERTYKEY *known=property_keys[i];
        if (known->pid!=key->pid || !same_guid(&known->fmtid,&key->fmtid)) continue;
        if (known==&PKEY_AudioEndpoint_FormFactor || known==&PKEY_AudioEndpoint_PhysicalSpeakers) {
            value->vt=VT_UI4;
            value->ulVal=known==&PKEY_AudioEndpoint_FormFactor ? Speakers : 3;
        } else if (known==&PKEY_AudioEngine_DeviceFormat) {
            WAVEFORMATEX *format;
            HRESULT hr=mix_format(NULL,&format);
            if (FAILED(hr)) return hr;
            value->vt=VT_BLOB;
            value->blob.cbSize=sizeof(WAVEFORMATEX)+format->cbSize;
            value->blob.pBlobData=(BYTE *)format;
        } else {
            PCWSTR text=known==&PKEY_AudioEndpoint_GUID ? endpoint_guid :
                        known==&PKEY_Device_InstanceId ? endpoint_id : device_name;
            HRESULT hr=copy_string(text,&value->pwszVal);
            if (FAILED(hr)) return hr;
            value->vt=VT_LPWSTR;
        }
        break;
    }
    return S_OK;
}
static HRESULT WINAPI store_set(IPropertyStore *iface,REFPROPERTYKEY key,REFPROPVARIANT value)
{ return STG_E_ACCESSDENIED; }
static HRESULT WINAPI store_commit(IPropertyStore *iface) { return STG_E_ACCESSDENIED; }
static const IPropertyStoreVtbl store_methods={
    INTERFACE_METHODS(IPropertyStore),store_count,store_at,store_value,store_set,store_commit,
};
static IPropertyStore properties={&store_methods};

static IMMDevice device;
static IMMEndpoint endpoint;
STATIC_REFS(IMMDevice)
STATIC_REFS(IMMEndpoint)
static HRESULT WINAPI IMMDevice_query(IMMDevice *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_guid(iid,&IID_IMMDevice) || same_guid(iid,&IID_IUnknown)) *out=iface;
    else if (same_guid(iid,&IID_IMMEndpoint)) *out=&endpoint;
    return *out ? S_OK : E_NOINTERFACE;
}
static HRESULT WINAPI IMMEndpoint_query(IMMEndpoint *iface,REFIID iid,void **out)
{ return IMMDevice_query(&device,iid,out); }
static HRESULT WINAPI device_activate(IMMDevice *iface,REFIID iid,DWORD context,PROPVARIANT *params,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(iid,&IID_IAudioClient)) return E_NOINTERFACE;
    return create_client(out);
}
static HRESULT WINAPI device_properties(IMMDevice *iface,DWORD mode,IPropertyStore **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (mode!=STGM_READ) return STG_E_ACCESSDENIED;
    *out=&properties;
    return S_OK;
}
static HRESULT WINAPI device_id(IMMDevice *iface,WCHAR **out) { return copy_string(endpoint_id,out); }
static HRESULT WINAPI device_state(IMMDevice *iface,DWORD *state)
{
    if (!state) return E_POINTER;
    *state=DEVICE_STATE_ACTIVE;
    return S_OK;
}
static HRESULT WINAPI endpoint_flow(IMMEndpoint *iface,EDataFlow *flow)
{
    if (!flow) return E_POINTER;
    *flow=eRender;
    return S_OK;
}
static const IMMEndpointVtbl endpoint_methods={INTERFACE_METHODS(IMMEndpoint),endpoint_flow};
static IMMEndpoint endpoint={&endpoint_methods};
static const IMMDeviceVtbl device_methods={
    INTERFACE_METHODS(IMMDevice),device_activate,device_properties,device_id,device_state,
};
static IMMDevice device={&device_methods};

static IMMDeviceCollection outputs,empty;
STATIC_INTERFACE(IMMDeviceCollection)
static HRESULT WINAPI collection_count(IMMDeviceCollection *iface,UINT *count)
{
    if (!count) return E_POINTER;
    *count=iface==&outputs;
    return S_OK;
}
static HRESULT WINAPI collection_item(IMMDeviceCollection *iface,UINT index,IMMDevice **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (index || iface!=&outputs) return E_INVALIDARG;
    *out=&device;
    return S_OK;
}
static const IMMDeviceCollectionVtbl collection_methods={
    INTERFACE_METHODS(IMMDeviceCollection),collection_count,collection_item,
};
static IMMDeviceCollection outputs={&collection_methods}, empty={&collection_methods};

STATIC_INTERFACE(IMMDeviceEnumerator)
static HRESULT WINAPI enumerate(IMMDeviceEnumerator *iface,EDataFlow flow,DWORD mask,IMMDeviceCollection **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((unsigned)flow>eAll) return E_INVALIDARG;
    *out=flow!=eCapture && (mask&DEVICE_STATE_ACTIVE) ? &outputs : &empty;
    return S_OK;
}
static HRESULT WINAPI default_endpoint(IMMDeviceEnumerator *iface,EDataFlow flow,ERole role,IMMDevice **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((unsigned)flow>eCapture || (unsigned)role>eCommunications) return E_INVALIDARG;
    if (flow==eCapture) return NOT_FOUND;
    *out=&device;
    return S_OK;
}
static HRESULT WINAPI find_device(IMMDeviceEnumerator *iface,PCWSTR id,IMMDevice **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_POINTER;
    if (lstrcmpiW(id,endpoint_id)) return NOT_FOUND;
    *out=&device;
    return S_OK;
}

/* Endpoint membership is fixed. Registration uses non-owning pointers,
 * as required by IMMDeviceEnumerator. */
struct observer { IMMNotificationClient *callback; struct observer *next; };
static struct observer *observers;
static SRWLOCK observers_lock=SRWLOCK_INIT;
static HRESULT WINAPI subscribe(IMMDeviceEnumerator *iface,IMMNotificationClient *callback)
{
    if (!callback) return E_POINTER;
    struct observer *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    AcquireSRWLockExclusive(&observers_lock);
    *item=(struct observer){callback,observers};
    observers=item;
    ReleaseSRWLockExclusive(&observers_lock);
    return S_OK;
}
static HRESULT WINAPI unsubscribe(IMMDeviceEnumerator *iface,IMMNotificationClient *callback)
{
    if (!callback) return E_POINTER;
    AcquireSRWLockExclusive(&observers_lock);
    struct observer **p=&observers,*item;
    while (*p && (*p)->callback!=callback) p=&(*p)->next;
    item=*p;
    if (item) *p=item->next;
    ReleaseSRWLockExclusive(&observers_lock);
    if (!item) return NOT_FOUND;
    HeapFree(GetProcessHeap(),0,item);
    return S_OK;
}
static const IMMDeviceEnumeratorVtbl enumerator_methods={
    INTERFACE_METHODS(IMMDeviceEnumerator),enumerate,default_endpoint,find_device,subscribe,unsubscribe,
};
static IMMDeviceEnumerator enumerator={&enumerator_methods};
static HRESULT MMDevEnum_Create(REFIID iid,void **out)
{
    return IMMDeviceEnumerator_query(&enumerator,iid,out);
}
#include "wine-mmdevapi.inc"
HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
