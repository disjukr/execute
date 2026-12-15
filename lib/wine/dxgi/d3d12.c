/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Direct command queues for the browser graphics preview. Record commands
 * in the guest and issue them in submission order to the shared WebGPU
 * device. No native D3D12 object or GPU address crosses the process boundary. */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <intrin.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include "d3d12-bridge.h"

static void *allocate(SIZE_T bytes) { return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes); }
static void release_mem(void *p) { if (p) HeapFree(GetProcessHeap(),0,p); }
static BOOL same(REFIID a,REFIID b)
{
    if (!a) return FALSE;
    for (UINT i=0;i<sizeof(GUID);i++) if (((BYTE *)a)[i]!=((BYTE *)b)[i]) return FALSE;
    return TRUE;
}
#include "d3d12-root.inc"

struct device;
struct object {
    const void *vtbl;
    LONG refs;
    struct device *device;
    void (*destroy)(struct object *);
    WCHAR *name;
};
struct device {
    struct object obj;
    ID3D11Device *gfx;
    ID3D11DeviceContext *context;
    IDXGIDevice3 *dxgi;
    HANDLE submitted;
    SRWLOCK lock,submit_lock;
    struct resource *buffers;
    struct heap *heaps;
    UINT64 address;
    LONG removed;
};
struct queue {
    struct object obj;
    struct queue_provider provider;
    D3D12_COMMAND_QUEUE_DESC desc;
};
struct allocator { struct object obj; LONG recording; };
struct root { struct object obj; UINT cbv; };
static const ID3D12DeviceVtbl dev_vtbl;
static const ID3D12CommandQueueVtbl queue_vtbl;
static const ID3D12CommandAllocatorVtbl alloc_vtbl;
static const ID3D12GraphicsCommandListVtbl list_vtbl;
static const ID3D12ResourceVtbl res_vtbl;
static const ID3D12DescriptorHeapVtbl heap_vtbl;
static const ID3D12RootSignatureVtbl root_vtbl;
static const ID3D12PipelineStateVtbl pso_vtbl;
static const ID3D12FenceVtbl fence_vtbl;
static const IDXGISwapChain3Vtbl swap_vtbl;
static const struct queue_provider_vtbl provider_vtbl;
static ULONG retain(void *ptr) { return InterlockedIncrement(&((struct object *)ptr)->refs); }
static ULONG drop(void *ptr)
{
    struct object *o=ptr;
    if (!o) return 0;
    ULONG n=InterlockedDecrement(&o->refs);
    if (!n) {
        struct device *d=o->device;
        if (o->destroy) o->destroy(o);
        release_mem(o->name);
        release_mem(o);
        if ((void *)d!=ptr) drop(d);
    }
    return n;
}
static void *new_object(struct device *d,SIZE_T bytes,const void *vt,void (*destroy)(struct object *))
{
    struct object *o=allocate(bytes);
    if (!o) return NULL;
    o->vtbl=vt;
    o->refs=1;
    o->destroy=destroy;
    o->device=d ? d : (struct device *)o;
    if (d) retain(d);
    return o;
}
static HRESULT fail_device(struct device *d,HRESULT error)
{
    if (FAILED(error)) InterlockedCompareExchange(&d->removed,error,S_OK);
    return error;
}
static void unsupported(void *i) { fail_device(((struct object *)i)->device,E_NOTIMPL); }
static BOOL valid_child(struct device *d,const void *ptr,const void *vt)
{ const struct object *o=ptr; return o && o->vtbl==vt && o->device==d; }
static HRESULT query(void *ptr,REFIID iid,void **out,REFIID own)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    struct object *o=ptr;
    BOOL child=o->vtbl!=&dev_vtbl;
    if (o->vtbl==&queue_vtbl && same(iid,&queue_provider_id))
        *out=&((struct queue *)ptr)->provider;
    else if (same(iid,own) || same(iid,&IID_IUnknown) || same(iid,&IID_ID3D12Object) ||
        (child && same(iid,&IID_ID3D12DeviceChild)) ||
        (child && o->vtbl!=&root_vtbl && o->vtbl!=&list_vtbl && same(iid,&IID_ID3D12Pageable)) ||
        (o->vtbl==&list_vtbl && same(iid,&IID_ID3D12CommandList))) *out=ptr;
    else return E_NOINTERFACE;
    retain(ptr);
    return S_OK;
}
static HRESULT publish(void *ptr,REFIID id,void **out)
{
    if (!ptr) return E_OUTOFMEMORY;
    void *probe=NULL;
    HRESULT hr=IUnknown_QueryInterface((IUnknown *)ptr,id,out ? out : &probe);
    if (probe) IUnknown_Release((IUnknown *)probe);
    drop(ptr);
    return !out && SUCCEEDED(hr) ? S_FALSE : hr;
}
static HRESULT set_name(void *ptr,LPCWSTR name)
{
    struct object *o=ptr;
    WCHAR *copy=NULL;
    if (name) {
        SIZE_T size=(lstrlenW(name)+1ull)*sizeof(*copy);
        if (!(copy=allocate(size))) return E_OUTOFMEMORY;
        __movsb((BYTE *)copy,(const BYTE *)name,size);
    }
    release_mem(InterlockedExchangePointer((void **)&o->name,copy));
    return S_OK;
}
#define OBJECT(prefix,iface) \
static HRESULT WINAPI prefix##_QueryInterface(iface *i,REFIID id,void **out) { return query(i,id,out,&IID_##iface); } \
static ULONG WINAPI prefix##_AddRef(iface *i) { return retain(i); } \
static ULONG WINAPI prefix##_Release(iface *i) { return drop(i); } \
static HRESULT WINAPI prefix##_SetName(iface *i,LPCWSTR name) { return set_name(i,name); }
#define CHILD(prefix,iface) \
OBJECT(prefix,iface) \
static HRESULT WINAPI prefix##_GetDevice(iface *i,REFIID id,void **out) \
{ return dev_QueryInterface((ID3D12Device *)((struct object *)i)->device,id,out); }
OBJECT(dev,ID3D12Device)
CHILD(queue,ID3D12CommandQueue)
CHILD(list,ID3D12GraphicsCommandList)
CHILD(alloc,ID3D12CommandAllocator)
CHILD(res,ID3D12Resource)
CHILD(heap,ID3D12DescriptorHeap)
CHILD(fence,ID3D12Fence)
CHILD(root,ID3D12RootSignature)
CHILD(pso,ID3D12PipelineState)

static void destroy_device(struct object *o)
{
    struct device *d=(struct device *)o;
    if (d->submitted) CloseHandle(d->submitted);
    if (d->dxgi) IDXGIDevice3_Release(d->dxgi);
    if (d->context) {
        ID3D11DeviceContext_ClearState(d->context);
        ID3D11DeviceContext_Release(d->context);
    }
    if (d->gfx) ID3D11Device_Release(d->gfx);
}
static UINT WINAPI dev_GetNodeCount(ID3D12Device *i) { return 1; }
static HRESULT WINAPI dev_GetDeviceRemovedReason(ID3D12Device *i)
{
    struct device *d=(struct device *)i;
    return d->removed ? d->removed : ID3D11Device_GetDeviceRemovedReason(d->gfx);
}

HRESULT WINAPI D3D12CreateDevice(IUnknown *adapter,D3D_FEATURE_LEVEL level,REFIID id,void **out)
{
    if (out) *out=NULL;
    if (level!=D3D_FEATURE_LEVEL_11_0) return DXGI_ERROR_UNSUPPORTED;
    IDXGIAdapter *selected=NULL;
    if (adapter && FAILED(IUnknown_QueryInterface(adapter,&IID_IDXGIAdapter,(void **)&selected))) return E_INVALIDARG;
    struct device *d=new_object(NULL,sizeof(*d),&dev_vtbl,destroy_device);
    if (!d) { if (selected) IDXGIAdapter_Release(selected); return E_OUTOFMEMORY; }
    d->address=0x10000;
    HRESULT hr=D3D11CreateDevice(selected,selected ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        NULL,0,NULL,0,D3D11_SDK_VERSION,&d->gfx,NULL,&d->context);
    if (selected) IDXGIAdapter_Release(selected);
    if (SUCCEEDED(hr)) hr=ID3D11Device_QueryInterface(d->gfx,&IID_IDXGIDevice3,(void **)&d->dxgi);
    if (SUCCEEDED(hr) && !(d->submitted=CreateEventW(NULL,FALSE,FALSE,NULL))) hr=E_OUTOFMEMORY;
    if (FAILED(hr)) { drop(d); return hr; }
    return publish(d,id,out);
}
static HRESULT WINAPI dev_CreateRootSignature(ID3D12Device *i,UINT mask,const void *bytes,SIZE_T length,
                                               REFIID id,void **out)
{
    if (out) *out=NULL;
    if (mask>1) return E_INVALIDARG;
    UINT index;
    HRESULT hr=parse_root(bytes,length,&index);
    if (FAILED(hr)) return hr;
    struct root *root=new_object((struct device *)i,sizeof(*root),&root_vtbl,NULL);
    if (root) root->cbv=index;
    return publish(root,id,out);
}
static HRESULT WINAPI dev_CreateCommandQueue(ID3D12Device *i,const D3D12_COMMAND_QUEUE_DESC *desc,
                                             REFIID id,void **out)
{
    if (out) *out=NULL;
    if (!desc || desc->NodeMask>1) return E_INVALIDARG;
    if (desc->Type!=D3D12_COMMAND_LIST_TYPE_DIRECT || desc->Flags) return E_NOTIMPL;
    struct queue *q=new_object((struct device *)i,sizeof(*q),&queue_vtbl,NULL);
    if (q) { q->desc=*desc; q->provider.lpVtbl=&provider_vtbl; }
    return publish(q,id,out);
}
static D3D12_COMMAND_QUEUE_DESC *WINAPI queue_GetDesc(ID3D12CommandQueue *i,D3D12_COMMAND_QUEUE_DESC *out)
{ *out=((struct queue *)i)->desc; return out; }
static HRESULT WINAPI dev_CreateCommandAllocator(ID3D12Device *i,D3D12_COMMAND_LIST_TYPE type,REFIID id,void **out)
{
    if (out) *out=NULL;
    if (type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_NOTIMPL;
    return publish(new_object((struct device *)i,sizeof(struct allocator),&alloc_vtbl,NULL),id,out);
}
static HRESULT WINAPI alloc_Reset(ID3D12CommandAllocator *i)
{ return ((struct allocator *)i)->recording ? E_FAIL : S_OK; }

#include "d3d12-resources.inc"
#include "d3d12-swap.inc"
#include "d3d12-commands.inc"
#include "d3d12-fence.inc"
#include "d3d12-vtables.inc"
