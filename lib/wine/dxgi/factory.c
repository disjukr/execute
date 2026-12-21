/*
 * Browser-bound subset of Wine DXGI factory/adapter enumeration.
 * Derived from Wine 11.23 dlls/dxgi/{factory,adapter,dxgi_main,utils}.c
 * and include/wine/{wined3d,list}.h. See generated includes for the
 * original copyright and license headers.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <dxgi1_6.h>
#include <dxcore.h>
#ifdef EXECUTE_D3D11_COM_FIXTURE
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_DRAW_FIXTURE)
#include <d3d10.h>
#endif
#include <d3d11_4.h>
#endif
#include <initguid.h>
#include <stdint.h>
#if defined(EXECUTE_DXGI_RUNTIME) || defined(EXECUTE_D3D11_RTV_FIXTURE)
#include "../../process/process-services.h"
#endif
#ifdef EXECUTE_DXGI_RUNTIME
unsigned GuiRequest(HWND,unsigned,unsigned,const void *);
#endif
#include <wine/list.h>

void *memcpy(void *dest,const void *source,size_t size)
{
    BYTE *dst=dest;
    const BYTE *src=source;
    for(size_t i=0;i<size;++i) dst[i]=src[i];
    return dest;
}

void *memset(void *dest,int value,size_t size)
{
    BYTE *dst=dest;
    for(size_t i=0;i<size;++i) dst[i]=(BYTE)value;
    return dest;
}

static BOOL equal_guid(REFGUID a,REFGUID b)
{
    return a && b && a->Data1==b->Data1 && a->Data2==b->Data2 && a->Data3==b->Data3 &&
        a->Data4[0]==b->Data4[0] && a->Data4[1]==b->Data4[1] && a->Data4[2]==b->Data4[2] &&
        a->Data4[3]==b->Data4[3] && a->Data4[4]==b->Data4[4] && a->Data4[5]==b->Data4[5] &&
        a->Data4[6]==b->Data4[6] && a->Data4[7]==b->Data4[7];
}
#undef IsEqualGUID
#define IsEqualGUID equal_guid
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)

static CRITICAL_SECTION lock={.LockCount=-1};
static void wined3d_mutex_lock(void) { EnterCriticalSection(&lock); }
static void wined3d_mutex_unlock(void) { LeaveCriticalSection(&lock); }
#define WINED3D_OK S_OK
#define WINED3DERR_INVALIDCALL MAKE_HRESULT(1,0x876,2156)
#define WINED3DSPD_IUNKNOWN 1
static void *heap_alloc(size_t size) { return HeapAlloc(GetProcessHeap(),0,size); }
static void heap_free(void *data) { if(data) HeapFree(GetProcessHeap(),0,data); }
#define malloc heap_alloc
#define free heap_free
#include "wine-dxgi-private.inc"
#undef malloc
#undef free

enum adapter_kind { NO_ADAPTER=0, BROWSER_ADAPTER=1, BROWSER_SOFTWARE=2 };
struct adapter_snapshot { LUID luid; enum adapter_kind kind; UINT64 generation; };
static struct adapter_snapshot current;
enum notification_kind { ADAPTER_CHANGE, STEREO_CHANGE, OCCLUSION_CHANGE };
struct adapter_registration {
    enum notification_kind kind;
    struct list entry;
    struct dxgi_factory *factory;
    HANDLE event;
    DWORD cookie;
};
static struct list adapter_registrations=LIST_INIT(adapter_registrations);
static DWORD last_adapter_cookie;

#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_DXGI_HWND_FIXTURE)
#define EXECUTE_DXGI_MEDIA
#include "d3d12-bridge.h"
static const IDXGIFactoryMediaVtbl factory_media_vtbl;
#endif
struct dxgi_factory {
    IDXGIFactory1 IDXGIFactory1_iface;
#ifdef EXECUTE_DXGI_MEDIA
    IDXGIFactoryMedia media;
#endif
    LONG refcount;
    BOOL extended;
    struct adapter_snapshot snapshot;
    struct wined3d_private_store private_store;
};
#ifdef EXECUTE_DXGI_RUNTIME
#include "software-adapter.h"
#endif
struct dxgi_adapter {
    IDXGIAdapter4 iface;
    IDXCoreAdapter core_iface;
    LONG refcount;
    struct dxgi_factory *factory;
    struct wined3d_private_store private_store;
#ifdef EXECUTE_DXGI_RUNTIME
    struct software_adapter *software;
#endif
};
static inline struct dxgi_factory *impl_from_IDXGIFactory1(IDXGIFactory1 *iface)
{
    return CONTAINING_RECORD(iface,struct dxgi_factory,IDXGIFactory1_iface);
}
static inline struct dxgi_adapter *dxgi_adapter_impl(void *iface)
{
    return CONTAINING_RECORD(iface,struct dxgi_adapter,iface);
}

static HRESULT dxgi_factory_create(REFIID iid,void **out,BOOL extended);
static HRESULT STDMETHODCALLTYPE dxgi_factory_EnumAdapters1(IDXGIFactory1 *iface,UINT idx,IDXGIAdapter1 **out);
static HRESULT dxgi_adapter_get_desc(struct dxgi_adapter *adapter,DXGI_ADAPTER_DESC3 *out);
#include "wine-dxgi-com.inc"

/* Private opt-in registration by the future Wine browser adapter seam. These
 * IDs are scoped aliases, not a Windows hardware LUID or raw host metadata.
 * Returning NO_ADAPTER invalidates existing factory snapshots. */
HRESULT WINAPI ExecuteDxgiSetAdapter(DWORD low,LONG high,UINT kind)
{
    if (kind>BROWSER_SOFTWARE || (kind==NO_ADAPTER)!=(low==0 && high==0)) return E_INVALIDARG;
    wined3d_mutex_lock();
    if (current.kind==kind && current.luid.LowPart==low && current.luid.HighPart==high)
    {
        wined3d_mutex_unlock();
        return S_OK;
    }
    if (current.generation==UINT64_MAX)
    {
        wined3d_mutex_unlock();
        return E_FAIL;
    }
    current.luid=(LUID){low,high};
    current.kind=kind;
    ++current.generation;
    struct adapter_registration *registration;
    LIST_FOR_EACH_ENTRY(registration,&adapter_registrations,struct adapter_registration,entry)
        if (registration->kind==ADAPTER_CHANGE) SetEvent(registration->event);
    wined3d_mutex_unlock();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_QueryInterface(IDXGIFactory1 *iface,REFIID iid,void **out)
{
    struct dxgi_factory *factory=impl_from_IDXGIFactory1(iface);
    if (!out) return E_POINTER;
    *out=NULL;
#ifdef EXECUTE_DXGI_MEDIA
    if (factory->extended && IsEqualGUID(iid,&IID_IDXGIFactoryMedia)) {
        IDXGIFactory1_AddRef(iface);
        *out=&factory->media;
        return S_OK;
    }
#endif
    if (!(IsEqualGUID(iid,&IID_IUnknown) || IsEqualGUID(iid,&IID_IDXGIObject) ||
          IsEqualGUID(iid,&IID_IDXGIFactory) || (factory->extended &&
          (IsEqualGUID(iid,&IID_IDXGIFactory1) || IsEqualGUID(iid,&IID_IDXGIFactory2) ||
           IsEqualGUID(iid,&IID_IDXGIFactory3) || IsEqualGUID(iid,&IID_IDXGIFactory4) ||
           IsEqualGUID(iid,&IID_IDXGIFactory5) || IsEqualGUID(iid,&IID_IDXGIFactory6) ||
           IsEqualGUID(iid,&IID_IDXGIFactory7)))))
        return E_NOINTERFACE;
    IDXGIFactory1_AddRef(iface);
    *out=iface;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE dxgi_factory_Release(IDXGIFactory1 *iface)
{
    struct dxgi_factory *factory=impl_from_IDXGIFactory1(iface);
    ULONG count=InterlockedDecrement(&factory->refcount);
    if (!count)
    {
        struct adapter_registration *registration,*next;
        wined3d_mutex_lock();
        LIST_FOR_EACH_ENTRY_SAFE(registration,next,&adapter_registrations,struct adapter_registration,entry)
        {
            if (registration->factory!=factory) continue;
            list_remove(&registration->entry);
            CloseHandle(registration->event);
            heap_free(registration);
        }
        wined3d_mutex_unlock();
        wined3d_private_store_cleanup(&factory->private_store);
        heap_free(factory);
    }
    return count;
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_QueryInterface(IDXGIAdapter4 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (IsEqualGUID(iid,&IID_IDXCoreAdapter))
    {
#ifdef EXECUTE_DXGI_RUNTIME
        if (dxgi_adapter_impl(iface)->software) return E_NOINTERFACE;
#endif
        IDXGIAdapter4_AddRef(iface);
        *out=&dxgi_adapter_impl(iface)->core_iface;
        return S_OK;
    }
    if (!(IsEqualGUID(iid,&IID_IUnknown) || IsEqualGUID(iid,&IID_IDXGIObject) ||
          IsEqualGUID(iid,&IID_IDXGIAdapter) || IsEqualGUID(iid,&IID_IDXGIAdapter1) ||
          IsEqualGUID(iid,&IID_IDXGIAdapter2) || IsEqualGUID(iid,&IID_IDXGIAdapter3) ||
          IsEqualGUID(iid,&IID_IDXGIAdapter4)))
        return E_NOINTERFACE;
    IDXGIAdapter4_AddRef(iface);
    *out=iface;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE dxgi_adapter_Release(IDXGIAdapter4 *iface)
{
    struct dxgi_adapter *adapter=dxgi_adapter_impl(iface);
    ULONG count=InterlockedDecrement(&adapter->refcount);
    if (!count)
    {
        wined3d_private_store_cleanup(&adapter->private_store);
#ifdef EXECUTE_DXGI_RUNTIME
        if (adapter->software) software_close(adapter->software);
#endif
        IDXGIFactory1_Release(&adapter->factory->IDXGIFactory1_iface);
        heap_free(adapter);
    }
    return count;
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_EnumOutputs(IDXGIAdapter4 *iface,UINT ordinal,IDXGIOutput **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    return DXGI_ERROR_NOT_FOUND; /* The browser backend has no DXGI monitor outputs. */
}

static HRESULT dxgi_adapter_get_desc(struct dxgi_adapter *adapter,DXGI_ADAPTER_DESC3 *out)
{
    const struct adapter_snapshot *snapshot=&adapter->factory->snapshot;
    memset(out,0,sizeof(*out));
    static const WCHAR software[]=L"Execute WebGPU (software)";
    static const WCHAR browser[]=L"Execute WebGPU";
#ifdef EXECUTE_DXGI_RUNTIME
    if (adapter->software)
    {
        static const WCHAR warp[]=L"Microsoft Basic Render Driver";
        memcpy(out->Description,warp,sizeof(warp));
        out->Flags=DXGI_ADAPTER_FLAG3_SOFTWARE;
        out->AdapterLuid.LowPart=0x57415250; /* Guest-local WARP identifier. */
        return S_OK;
    }
#endif
    if (snapshot->kind==BROWSER_SOFTWARE)
    {
        memcpy(out->Description,software,sizeof(software));
        out->Flags=DXGI_ADAPTER_FLAG3_SOFTWARE;
    }
    else memcpy(out->Description,browser,sizeof(browser));
    out->AdapterLuid=snapshot->luid;
    // WebGPU does not expose authoritative DXGI driver/PCI or memory values.
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_CheckInterfaceSupport(IDXGIAdapter4 *iface,REFGUID iid,LARGE_INTEGER *version)
{
    return DXGI_ERROR_UNSUPPORTED; // No public D3D device/feature level is registered.
}

/* Browser adapters expose identity and kind. The provider has no DXGI
 * residency budgets or hardware content protection notification service. */
static HRESULT STDMETHODCALLTYPE dxgi_adapter_register_teardown(IDXGIAdapter4 *iface,HANDLE event,DWORD *cookie)
{
    return DXGI_ERROR_UNSUPPORTED;
}

static void STDMETHODCALLTYPE dxgi_adapter_unregister_notification(IDXGIAdapter4 *iface,DWORD cookie)
{
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_query_memory(IDXGIAdapter4 *iface,UINT node,
        DXGI_MEMORY_SEGMENT_GROUP group,DXGI_QUERY_VIDEO_MEMORY_INFO *info)
{
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_reserve_memory(IDXGIAdapter4 *iface,UINT node,
        DXGI_MEMORY_SEGMENT_GROUP group,UINT64 bytes)
{
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dxgi_adapter_register_budget(IDXGIAdapter4 *iface,HANDLE event,DWORD *cookie)
{
    if (!event || !cookie) return DXGI_ERROR_INVALID_CALL;
    return DXGI_ERROR_UNSUPPORTED;
}

static const IDXGIAdapter4Vtbl adapter_vtbl={
    dxgi_adapter_QueryInterface,dxgi_adapter_AddRef,dxgi_adapter_Release,
    dxgi_adapter_SetPrivateData,dxgi_adapter_SetPrivateDataInterface,dxgi_adapter_GetPrivateData,
    dxgi_adapter_GetParent,dxgi_adapter_EnumOutputs,dxgi_adapter_GetDesc,dxgi_adapter_CheckInterfaceSupport,
    dxgi_adapter_GetDesc1,dxgi_adapter_GetDesc2,
    dxgi_adapter_register_teardown,dxgi_adapter_unregister_notification,
    dxgi_adapter_query_memory,dxgi_adapter_reserve_memory,
    dxgi_adapter_register_budget,dxgi_adapter_unregister_notification,
    dxgi_adapter_GetDesc3,
};

static BOOL STDMETHODCALLTYPE dxgi_factory_IsCurrent(IDXGIFactory1 *iface);
#include "adapter-dxcore.h"

static HRESULT create_adapter(IDXGIFactory1 *iface,IDXGIAdapter1 **out)
{
    struct dxgi_adapter *adapter=heap_alloc(sizeof(*adapter));
    if (!adapter) return E_OUTOFMEMORY;
#ifdef EXECUTE_DXGI_RUNTIME
    adapter->software=NULL;
#endif
    adapter->iface.lpVtbl=&adapter_vtbl;
    adapter->core_iface.lpVtbl=&core_adapter_vtbl;
    adapter->refcount=1;
    adapter->factory=impl_from_IDXGIFactory1(iface);
    wined3d_private_store_init(&adapter->private_store);
    IDXGIFactory1_AddRef(iface);
    *out=(IDXGIAdapter1 *)&adapter->iface;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_EnumAdapters1(IDXGIFactory1 *iface,UINT idx,IDXGIAdapter1 **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    if (idx || !impl_from_IDXGIFactory1(iface)->snapshot.kind) return DXGI_ERROR_NOT_FOUND;
    return create_adapter(iface,out);
}

static BOOL STDMETHODCALLTYPE dxgi_factory_IsCurrent(IDXGIFactory1 *iface)
{
    const struct dxgi_factory *factory=impl_from_IDXGIFactory1(iface);
    wined3d_mutex_lock();
    BOOL is_current=current.generation==factory->snapshot.generation;
    wined3d_mutex_unlock();
    return is_current;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_MakeWindowAssociation(IDXGIFactory1 *iface,HWND hwnd,UINT flags)
{
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE dxgi_factory_GetWindowAssociation(IDXGIFactory1 *iface,HWND *out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
#ifdef EXECUTE_DXGI_HWND_FIXTURE
static HRESULT create_window_swapchain(IDXGIFactory1 *,IUnknown *,const DXGI_SWAP_CHAIN_DESC *,IDXGISwapChain **);
#endif
static HRESULT STDMETHODCALLTYPE dxgi_factory_CreateSwapChain(IDXGIFactory1 *iface,IUnknown *device,
        DXGI_SWAP_CHAIN_DESC *desc,IDXGISwapChain **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
#ifdef EXECUTE_DXGI_HWND_FIXTURE
    return create_window_swapchain(iface,device,desc,out);
#else
    return DXGI_ERROR_UNSUPPORTED;
#endif
}
static HRESULT STDMETHODCALLTYPE dxgi_factory_CreateSoftwareAdapter(IDXGIFactory1 *iface,HMODULE driver,IDXGIAdapter **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
#ifdef EXECUTE_DXGI_RUNTIME
    struct software_adapter *software;
    HRESULT hr=software_open(driver,&software);
    if (FAILED(hr)) return hr;
    IDXGIAdapter1 *adapter;
    if (FAILED(hr=create_adapter(iface,&adapter)))
    {
        software_close(software);
        return hr;
    }
    dxgi_adapter_impl(adapter)->software=software;
    *out=(IDXGIAdapter *)adapter;
    return S_OK;
#else
    return DXGI_ERROR_UNSUPPORTED;
#endif
}

static BOOL STDMETHODCALLTYPE dxgi_factory_stereo_enabled(IDXGIFactory4 *iface)
{
    return FALSE;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_no_swapchain(IDXGISwapChain1 **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_swapchain_hwnd(IDXGIFactory4 *iface,IUnknown *device,HWND hwnd,
        const DXGI_SWAP_CHAIN_DESC1 *desc,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fullscreen,
        IDXGIOutput *output,IDXGISwapChain1 **out)
{
#ifdef EXECUTE_DXGI_MEDIA
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!device || !hwnd || !desc) return DXGI_ERROR_INVALID_CALL;
    if (!output && (!fullscreen || fullscreen->Windowed)) {
        struct queue_provider *provider=NULL;
        if (SUCCEEDED(IUnknown_QueryInterface(device,&queue_provider_id,(void **)&provider)) && provider) {
            HRESULT hr=provider->lpVtbl->CreateSwapChain(provider,iface,hwnd,desc,out);
            provider->lpVtbl->Release(provider);
            return hr;
        }
        if (desc->Stereo || desc->Scaling!=DXGI_SCALING_STRETCH ||
            desc->AlphaMode!=DXGI_ALPHA_MODE_UNSPECIFIED) return DXGI_ERROR_UNSUPPORTED;
        DXGI_SWAP_CHAIN_DESC legacy={
            .BufferDesc={.Width=desc->Width,.Height=desc->Height,.Format=desc->Format},
            .SampleDesc=desc->SampleDesc,.BufferUsage=desc->BufferUsage,
            .BufferCount=desc->BufferCount,.OutputWindow=hwnd,.Windowed=TRUE,
            .SwapEffect=desc->SwapEffect,.Flags=desc->Flags,
        };
        if (fullscreen) {
            legacy.BufferDesc.RefreshRate=fullscreen->RefreshRate;
            legacy.BufferDesc.ScanlineOrdering=fullscreen->ScanlineOrdering;
            legacy.BufferDesc.Scaling=fullscreen->Scaling;
        }
        IDXGISwapChain *chain;
        HRESULT hr=create_window_swapchain((IDXGIFactory1 *)iface,device,&legacy,&chain);
        if (SUCCEEDED(hr)) *out=(IDXGISwapChain1 *)chain;
        return hr;
    }
#endif
    return dxgi_factory_no_swapchain(out);
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_swapchain_core(IDXGIFactory4 *iface,IUnknown *device,
        IUnknown *window,const DXGI_SWAP_CHAIN_DESC1 *desc,IDXGIOutput *output,IDXGISwapChain1 **out)
{
    return dxgi_factory_no_swapchain(out);
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_swapchain_composition(IDXGIFactory4 *iface,IUnknown *device,
        const DXGI_SWAP_CHAIN_DESC1 *desc,IDXGIOutput *output,IDXGISwapChain1 **out)
{
#ifdef EXECUTE_DXGI_MEDIA
    if (!out) return E_POINTER;
    *out=NULL;
    if (!device || !desc || !desc->Width || !desc->Height || desc->Scaling!=DXGI_SCALING_STRETCH)
        return DXGI_ERROR_INVALID_CALL;
    /* Unlike the media entry point the surface belongs to this chain.
     * The visual keeps a read handle and the chain publishes to the same
     * server-side composition object on each Present. */
    HANDLE handle=NULL;
    LONG status=GuiRequest(NULL,GUI_DCOMP_CREATE_SURFACE,3,&handle);
    if (status<0) return HRESULT_FROM_NT(status);
    IDXGIFactoryMedia *media=&impl_from_IDXGIFactory1((IDXGIFactory1 *)iface)->media;
    HRESULT hr=IDXGIFactoryMedia_CreateSwapChainForCompositionSurfaceHandle(media,device,handle,desc,output,out);
    CloseHandle(handle);
    return hr;
#else
    return dxgi_factory_no_swapchain(out);
#endif
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_shared_luid(IDXGIFactory4 *iface,HANDLE resource,LUID *luid)
{
    if (!luid) return DXGI_ERROR_INVALID_CALL;
    *luid=(LUID){0};
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_register_window(IDXGIFactory4 *iface,HWND window,UINT msg,DWORD *cookie)
{
    if (!cookie) return DXGI_ERROR_INVALID_CALL;
    *cookie=0;
    return DXGI_ERROR_UNSUPPORTED;
}

static UINT STDMETHODCALLTYPE dxgi_factory_GetCreationFlags(IDXGIFactory4 *iface)
{
    return 0;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_enum_warp(IDXGIFactory4 *iface,REFIID iid,void **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    return DXGI_ERROR_NOT_FOUND;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_CheckFeatureSupport(IDXGIFactory7 *iface,
        DXGI_FEATURE feature,void *data,UINT size)
{
    if (feature!=DXGI_FEATURE_PRESENT_ALLOW_TEARING || !data || size!=sizeof(BOOL))
        return DXGI_ERROR_INVALID_CALL;
    *(BOOL *)data=FALSE;
    return S_OK;
}

/* With a single adapter, all valid sort orders produce the same enumeration. */
static HRESULT STDMETHODCALLTYPE dxgi_factory_EnumAdapterByGpuPreference(IDXGIFactory7 *iface,
        UINT index,DXGI_GPU_PREFERENCE preference,REFIID iid,void **out)
{
    IDXGIAdapter1 *adapter;
    HRESULT hr;
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    if (preference<DXGI_GPU_PREFERENCE_UNSPECIFIED || preference>DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE)
        return DXGI_ERROR_INVALID_CALL;
    if (FAILED(hr=dxgi_factory_EnumAdapters1((IDXGIFactory1 *)iface,index,&adapter))) return hr;
    hr=IDXGIAdapter1_QueryInterface(adapter,iid,out);
    IDXGIAdapter1_Release(adapter);
    return hr;
}

static HRESULT register_notification(IDXGIFactory7 *iface,HANDLE event,DWORD *cookie,enum notification_kind kind)
{
    struct dxgi_factory *factory=impl_from_IDXGIFactory1((IDXGIFactory1 *)iface);
    struct adapter_registration *registration;
    const HANDLE process=(HANDLE)(LONG_PTR)-1;
    HANDLE duplicate;

    if (!cookie || !event) return DXGI_ERROR_INVALID_CALL;
    /* Native DXGI retains a duplicate with the caller's granted access. */
    if (!DuplicateHandle(process,event,process,&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS))
        return DXGI_ERROR_INVALID_CALL;
    if (!(registration=heap_alloc(sizeof(*registration))))
    {
        CloseHandle(duplicate);
        return E_OUTOFMEMORY;
    }

    wined3d_mutex_lock();
    if (last_adapter_cookie==MAXDWORD)
    {
        wined3d_mutex_unlock();
        CloseHandle(duplicate);
        heap_free(registration);
        return E_OUTOFMEMORY;
    }
    registration->kind=kind;
    registration->factory=factory;
    registration->event=duplicate;
    *cookie=registration->cookie=++last_adapter_cookie;
    list_add_tail(&adapter_registrations,&registration->entry);
    wined3d_mutex_unlock();
    return S_OK;
}

static HRESULT unregister_notification(IDXGIFactory7 *iface,DWORD cookie,enum notification_kind kind)
{
    struct dxgi_factory *factory=impl_from_IDXGIFactory1((IDXGIFactory1 *)iface);
    struct adapter_registration *registration;
    wined3d_mutex_lock();
    LIST_FOR_EACH_ENTRY(registration,&adapter_registrations,struct adapter_registration,entry)
    {
        if (registration->factory!=factory || registration->kind!=kind || registration->cookie!=cookie) continue;
        list_remove(&registration->entry);
        CloseHandle(registration->event);
        heap_free(registration);
        wined3d_mutex_unlock();
        return S_OK;
    }
    wined3d_mutex_unlock();
    return DXGI_ERROR_NOT_FOUND;
}

/* The virtual desktop has fixed stereo and occlusion state. Keep event
 * references until the matching unregister call or factory teardown. */
static HRESULT STDMETHODCALLTYPE dxgi_factory_RegisterAdaptersChangedEvent(IDXGIFactory7 *iface,HANDLE event,DWORD *cookie)
{ return register_notification(iface,event,cookie,ADAPTER_CHANGE); }
static HRESULT STDMETHODCALLTYPE dxgi_factory_UnregisterAdaptersChangedEvent(IDXGIFactory7 *iface,DWORD cookie)
{ return unregister_notification(iface,cookie,ADAPTER_CHANGE); }
static HRESULT STDMETHODCALLTYPE dxgi_factory_RegisterStereoStatusEvent(IDXGIFactory7 *iface,HANDLE event,DWORD *cookie)
{ return register_notification(iface,event,cookie,STEREO_CHANGE); }
static void STDMETHODCALLTYPE dxgi_factory_UnregisterStereoStatus(IDXGIFactory7 *iface,DWORD cookie)
{ unregister_notification(iface,cookie,STEREO_CHANGE); }
static HRESULT STDMETHODCALLTYPE dxgi_factory_RegisterOcclusionStatusEvent(IDXGIFactory7 *iface,HANDLE event,DWORD *cookie)
{ return register_notification(iface,event,cookie,OCCLUSION_CHANGE); }
static void STDMETHODCALLTYPE dxgi_factory_UnregisterOcclusionStatus(IDXGIFactory7 *iface,DWORD cookie)
{ unregister_notification(iface,cookie,OCCLUSION_CHANGE); }

#define VTABLE_CAST(method,fn) .method=(__typeof__(((IDXGIFactory7Vtbl *)0)->method))fn
#define PREFIX(method) VTABLE_CAST(method,dxgi_factory_##method)
static const IDXGIFactory7Vtbl factory_vtbl={
    PREFIX(QueryInterface),PREFIX(AddRef),PREFIX(Release),
    PREFIX(SetPrivateData),PREFIX(SetPrivateDataInterface),PREFIX(GetPrivateData),
    PREFIX(GetParent),PREFIX(EnumAdapters),PREFIX(MakeWindowAssociation),
    PREFIX(GetWindowAssociation),PREFIX(CreateSwapChain),PREFIX(CreateSoftwareAdapter),
    PREFIX(EnumAdapters1),PREFIX(IsCurrent),
    VTABLE_CAST(IsWindowedStereoEnabled,dxgi_factory_stereo_enabled),
    VTABLE_CAST(CreateSwapChainForHwnd,dxgi_factory_swapchain_hwnd),
    VTABLE_CAST(CreateSwapChainForCoreWindow,dxgi_factory_swapchain_core),
    VTABLE_CAST(GetSharedResourceAdapterLuid,dxgi_factory_shared_luid),
    VTABLE_CAST(RegisterStereoStatusWindow,dxgi_factory_register_window),
    PREFIX(RegisterStereoStatusEvent),
    PREFIX(UnregisterStereoStatus),
    VTABLE_CAST(RegisterOcclusionStatusWindow,dxgi_factory_register_window),
    PREFIX(RegisterOcclusionStatusEvent),
    PREFIX(UnregisterOcclusionStatus),
    VTABLE_CAST(CreateSwapChainForComposition,dxgi_factory_swapchain_composition),
    VTABLE_CAST(GetCreationFlags,dxgi_factory_GetCreationFlags),
    PREFIX(EnumAdapterByLuid),
    VTABLE_CAST(EnumWarpAdapter,dxgi_factory_enum_warp),
    PREFIX(CheckFeatureSupport),PREFIX(EnumAdapterByGpuPreference),
    PREFIX(RegisterAdaptersChangedEvent),PREFIX(UnregisterAdaptersChangedEvent),
};
#undef PREFIX
#undef VTABLE_CAST

static HRESULT dxgi_factory_create(REFIID iid,void **out,BOOL extended)
{
    if (!out) return E_POINTER;
    *out=NULL;
    wined3d_mutex_lock();
#ifdef EXECUTE_DXGI_RUNTIME
    if (!current.generation) {
        unsigned kind=GuiRequest(NULL,GUI_DXGI_ADAPTER_KIND,0,NULL);
        current.kind=kind<=BROWSER_SOFTWARE ? kind : NO_ADAPTER;
        current.luid.LowPart=current.kind ? 1 : 0;
        current.generation=1;
    }
#endif
    const struct adapter_snapshot snapshot=current;
    wined3d_mutex_unlock();
#ifndef EXECUTE_DXGI_RUNTIME
    if (!snapshot.kind) return DXGI_ERROR_UNSUPPORTED;
#endif
    struct dxgi_factory *factory=heap_alloc(sizeof(*factory));
    if (!factory) return E_OUTOFMEMORY;
    factory->IDXGIFactory1_iface.lpVtbl=(const IDXGIFactory1Vtbl *)&factory_vtbl;
#ifdef EXECUTE_DXGI_MEDIA
    factory->media.lpVtbl=&factory_media_vtbl;
#endif
    factory->refcount=1;
    factory->extended=extended;
    factory->snapshot=snapshot;
    wined3d_private_store_init(&factory->private_store);
    const HRESULT hr=IDXGIFactory1_QueryInterface(&factory->IDXGIFactory1_iface,iid,out);
    IDXGIFactory1_Release(&factory->IDXGIFactory1_iface);
    return hr;
}

#ifdef EXECUTE_DXGI_BROWSER_SURFACE
#include "surface.inc"
#ifdef EXECUTE_DXGI_TYPED_TEXTURE
#include "d3d11-texture.inc"
#ifdef EXECUTE_D3D11_COM_FIXTURE
#include "d3d11-fixture-com.inc"
#ifdef EXECUTE_DXGI_HWND_FIXTURE
#include "window-swapchain.inc"
#ifdef EXECUTE_DXGI_MEDIA
#include "composition-swapchain.inc"
#endif
#endif
#endif
#endif
#endif

#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_RTV_FIXTURE)
#include "atlas-paint.inc"
/* Non-shared RGBA targets combine D2D paints and indexed meshes in draw
 * order. Keep their pixels until the browser captures the completed frame. */
static HRESULT ensure_composition_pixels(struct browser_surface *s)
{
    if (s->atlas) return S_OK;
    if (s->desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM ||
        !(s->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET)) return DXGI_ERROR_UNSUPPORTED;
    if (!s->scratch) {
        SIZE_T bytes=(SIZE_T)s->desc.Width*s->desc.Height*4;
        s->scratch=heap_alloc(bytes);
        if (!s->scratch) return E_OUTOFMEMORY;
        memset(s->scratch,0,bytes);
    }
    return S_OK;
}
static HRESULT submit_paint(IDXGISurface *iface,const void *bytes,UINT size,UINT command)
{
    if (!iface || iface->lpVtbl!=&surface_vtbl || !bytes || size<16 || size>65536) return E_INVALIDARG;
    struct browser_surface *surface=surface_impl(iface);
    if (surface->atlas || surface->desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM) {
        if (InterlockedCompareExchange(&surface->busy,2,0)) return DXGI_ERROR_INVALID_CALL;
        HRESULT hr=ensure_composition_pixels(surface);
        if (SUCCEEDED(hr)) hr=atlas_paint(surface,bytes,size,command);
        if (SUCCEEDED(hr)) surface->uploaded=TRUE;
        InterlockedExchange(&surface->busy,0);
        return hr;
    }
    if (!(surface->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET) ||
            surface->desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM) return DXGI_ERROR_UNSUPPORTED;
    if (InterlockedCompareExchange(&surface->busy,2,0)) return DXGI_ERROR_INVALID_CALL;
    const UINT status=gfx_call((struct gfx_request){.command=command,
        .resource=surface->resource,.bytes=size,.address=(UINT64)(UINT_PTR)bytes});
    if (!status) surface->uploaded=TRUE;
    InterlockedExchange(&surface->busy,0);
    return bridge_status(status);
}
struct compositor_renderer {
    const struct {
        IUnknownVtbl base;
        HRESULT (WINAPI *render)(struct compositor_renderer *);
    } *lpVtbl;
};
HRESULT WINAPI ExecuteDxgiComposite(IDXGISurface *iface,struct compositor_renderer *renderer,const FLOAT *clip)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (!iface || iface->lpVtbl!=&surface_vtbl || !renderer || !clip) return E_INVALIDARG;
    struct browser_surface *s=surface_impl(iface);
    struct fixture_context *c=&s->device->immediate;
    IDXGISurface_AddRef(iface);
    /* BGRA surfaces render directly on the GPU and still need the callback. */
    HRESULT hr=s->desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM ? ensure_composition_pixels(s) : S_OK;
    if (FAILED(hr)) { IDXGISurface_Release(iface); return hr; }
    struct browser_surface *previous=c->compositor_target;
    RECT previous_clip=c->compositor_clip;
    c->compositor_clip=(RECT){max(0,min(s->desc.Width,clip[0])),max(0,min(s->desc.Height,clip[1])),
        max(0,min(s->desc.Width,clip[2])),max(0,min(s->desc.Height,clip[3]))};
    if (s->guarded) {
        RECT *r=&c->compositor_clip;
        r->left=max(r->left,s->guard.left); r->right=min(r->right,s->guard.right);
        r->top=max(r->top,s->guard.top); r->bottom=min(r->bottom,s->guard.bottom);
    }
    c->compositor_target=s;
    hr=renderer->lpVtbl->render(renderer);
    if (SUCCEEDED(hr) && s->scratch && !s->atlas && s->desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM)
        s->uploaded=TRUE;
    c->compositor_target=previous;
    c->compositor_clip=previous_clip;
    IDXGISurface_Release(iface);
    return hr;
#else
    return E_NOTIMPL;
#endif
}
/* Keep GDI authoritative. A DC may be read immediately after EndDraw, so
 * retire each small render target through the normal staging fence. */
BOOL WINAPI ExecuteDxgiPaintDib(BYTE *pixels,UINT w,UINT h,const void *packet,UINT size)
{
    if (!pixels || !packet || !w || !h || w>128 || h>128 || size<=32 || size>65536) return FALSE;
    wined3d_mutex_lock();
    UINT status=gfx_call((struct gfx_request){.command=queue_users ? GFX_DEVICE_STATUS : GFX_OPEN});
    if (!status) ++queue_users;
    wined3d_mutex_unlock();
    if (status) return FALSE;
    UINT target=gfx_call((struct gfx_request){.command=GFX_ALLOCATE_TARGET,.width=w,.height=h});
    UINT staging=0;
    BOOL ok=FALSE;
    if (target && target<=0x7fffffff) {
        staging=gfx_call((struct gfx_request){.command=GFX_ALLOCATE_READBACK,.width=w,.height=h});
        if (staging && staging<=0x7fffffff) {
            ok=!gfx_call((struct gfx_request){GFX_UPLOAD,target,w,h,w*4,w*h*4,(UINT_PTR)pixels}) &&
               !gfx_call((struct gfx_request){.command=22,.resource=target,.bytes=size,.address=(UINT_PTR)packet}) &&
               !gfx_call((struct gfx_request){.command=GFX_COPY_RESOURCE,.resource=staging,.width=target}) &&
               !gfx_call((struct gfx_request){.command=GFX_READBACK,.resource=staging,.bytes=w*h*4,.address=(UINT_PTR)pixels});
            gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=staging});
        }
        gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=target});
    }
    wined3d_mutex_lock();
    if (!--queue_users) gfx_call((struct gfx_request){.command=GFX_CLOSE});
    wined3d_mutex_unlock();
    return ok;
}
HRESULT WINAPI ExecuteDxgiPaint(IDXGISurface *iface,const void *bytes,UINT size)
{
    return submit_paint(iface,bytes,size,size==16 ? GFX_CLEAR_TARGET : 22);
}
HRESULT WINAPI ExecuteDxgiSampleBitmap(IDXGISurface *dest,IDXGISurface *source,const void *bytes,UINT size)
{
    if (!dest || !source || dest==source || dest->lpVtbl!=&surface_vtbl ||
        source->lpVtbl!=&surface_vtbl || !bytes || size!=48) return E_INVALIDARG;
    struct browser_surface *out=surface_impl(dest),*in=surface_impl(source);
    if (out->device!=in->device || out->atlas || in->atlas ||
        out->desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || in->desc.Format!=out->desc.Format ||
        !(out->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET) ||
        !(in->texture_desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)) return DXGI_ERROR_UNSUPPORTED;
    if (InterlockedCompareExchange(&out->busy,2,0)) return DXGI_ERROR_INVALID_CALL;
    if (InterlockedCompareExchange(&in->busy,2,0)) {
        InterlockedExchange(&out->busy,0);
        return DXGI_ERROR_INVALID_CALL;
    }
    const UINT status=gfx_call((struct gfx_request){.command=GFX_DRAW_TEXTURE,.resource=out->resource,
        .width=in->resource,.bytes=size,.address=(UINT64)(UINT_PTR)bytes});
    if (!status) out->uploaded=TRUE;
    InterlockedExchange(&in->busy,0);
    InterlockedExchange(&out->busy,0);
    return bridge_status(status);
}
HRESULT WINAPI ExecuteDxgiBitmap(IDXGISurface *iface,const void *bytes,UINT size)
{
    return submit_paint(iface,bytes,size,23);
}
#endif
