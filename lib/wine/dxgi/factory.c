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
#include <d3d11.h>
#endif
#include <initguid.h>
#include <stdint.h>
#if defined(EXECUTE_DXGI_RUNTIME) || defined(EXECUTE_D3D11_RTV_FIXTURE)
#include "../../process/process-services.h"
#endif
#ifdef EXECUTE_DXGI_RUNTIME
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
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
struct dxgi_factory {
    IDXGIFactory1 IDXGIFactory1_iface;
    LONG refcount;
    BOOL extended;
    struct adapter_snapshot snapshot;
    struct wined3d_private_store private_store;
};
struct dxgi_adapter {
    IDXGIAdapter4 iface;
    IDXCoreAdapter core_iface;
    LONG refcount;
    struct dxgi_factory *factory;
    struct wined3d_private_store private_store;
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
    if (current.generation==UINT64_MAX)
    {
        wined3d_mutex_unlock();
        return E_FAIL;
    }
    current.luid=(LUID){low,high};
    current.kind=kind;
    ++current.generation;
    wined3d_mutex_unlock();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dxgi_factory_QueryInterface(IDXGIFactory1 *iface,REFIID iid,void **out)
{
    struct dxgi_factory *factory=impl_from_IDXGIFactory1(iface);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!(IsEqualGUID(iid,&IID_IUnknown) || IsEqualGUID(iid,&IID_IDXGIObject) ||
          IsEqualGUID(iid,&IID_IDXGIFactory) || (factory->extended &&
          (IsEqualGUID(iid,&IID_IDXGIFactory1) || IsEqualGUID(iid,&IID_IDXGIFactory2) ||
           IsEqualGUID(iid,&IID_IDXGIFactory3) || IsEqualGUID(iid,&IID_IDXGIFactory4)))))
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

static HRESULT STDMETHODCALLTYPE dxgi_factory_EnumAdapters1(IDXGIFactory1 *iface,UINT idx,IDXGIAdapter1 **out)
{
    if (!out) return DXGI_ERROR_INVALID_CALL;
    *out=NULL;
    if (idx || !impl_from_IDXGIFactory1(iface)->snapshot.kind) return DXGI_ERROR_NOT_FOUND;
    struct dxgi_adapter *adapter=heap_alloc(sizeof(*adapter));
    if (!adapter) return E_OUTOFMEMORY;
    adapter->iface.lpVtbl=&adapter_vtbl;
    adapter->core_iface.lpVtbl=&core_adapter_vtbl;
    adapter->refcount=1;
    adapter->factory=impl_from_IDXGIFactory1(iface);
    wined3d_private_store_init(&adapter->private_store);
    IDXGIFactory1_AddRef(iface);
    *out=(IDXGIAdapter1 *)&adapter->iface;
    return S_OK;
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
    return DXGI_ERROR_UNSUPPORTED;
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
    return dxgi_factory_no_swapchain(out);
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

static HRESULT STDMETHODCALLTYPE dxgi_factory_register_event(IDXGIFactory4 *iface,HANDLE event,DWORD *cookie)
{
    if (!cookie) return DXGI_ERROR_INVALID_CALL;
    *cookie=0;
    return DXGI_ERROR_UNSUPPORTED;
}

static void STDMETHODCALLTYPE dxgi_factory_unregister(IDXGIFactory4 *iface,DWORD cookie)
{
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

#define PREFIX(method) .method=(__typeof__(((IDXGIFactory4Vtbl *)0)->method))dxgi_factory_##method
static const IDXGIFactory4Vtbl factory_vtbl={
    PREFIX(QueryInterface),PREFIX(AddRef),PREFIX(Release),
    PREFIX(SetPrivateData),PREFIX(SetPrivateDataInterface),PREFIX(GetPrivateData),
    PREFIX(GetParent),PREFIX(EnumAdapters),PREFIX(MakeWindowAssociation),
    PREFIX(GetWindowAssociation),PREFIX(CreateSwapChain),PREFIX(CreateSoftwareAdapter),
    PREFIX(EnumAdapters1),PREFIX(IsCurrent),
    .IsWindowedStereoEnabled=dxgi_factory_stereo_enabled,
    .CreateSwapChainForHwnd=dxgi_factory_swapchain_hwnd,
    .CreateSwapChainForCoreWindow=dxgi_factory_swapchain_core,
    .GetSharedResourceAdapterLuid=dxgi_factory_shared_luid,
    .RegisterStereoStatusWindow=dxgi_factory_register_window,
    .RegisterStereoStatusEvent=dxgi_factory_register_event,
    .UnregisterStereoStatus=dxgi_factory_unregister,
    .RegisterOcclusionStatusWindow=dxgi_factory_register_window,
    .RegisterOcclusionStatusEvent=dxgi_factory_register_event,
    .UnregisterOcclusionStatus=dxgi_factory_unregister,
    .CreateSwapChainForComposition=dxgi_factory_swapchain_composition,
    .GetCreationFlags=dxgi_factory_GetCreationFlags,
    PREFIX(EnumAdapterByLuid),
    .EnumWarpAdapter=dxgi_factory_enum_warp,
};
#undef PREFIX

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
#endif
#endif
#endif
#endif
