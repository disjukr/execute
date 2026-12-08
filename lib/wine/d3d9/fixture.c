/*
 * Private test-only D3D9 frontend, not part of the installed runtime.
 * API ordering follows pinned Wine dlls/d3d9/{d3d9_main,device}.c and SDK d3d9.h.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <initguid.h>
#include <d3d9.h>
static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#include <stddef.h>

unsigned GuiRequest(HWND,unsigned,unsigned,const void *);
enum legacy_cmd { LEGACY_OPEN=1, LEGACY_CLEAR, LEGACY_DRAW, LEGACY_PRESENT, LEGACY_STATUS, LEGACY_CLOSE, LEGACY_RESET, LEGACY_VERTEX_UPLOAD, LEGACY_VERTEX_DRAW, LEGACY_VERTEX_RETIRE };
struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
_Static_assert(sizeof(struct legacy_request)==32 && offsetof(struct legacy_request,address)==24,"private gfx v3");
static UINT legacy_send(HWND hwnd,struct legacy_request request)
{
    return GuiRequest(hwnd,0xffff0101u,3,&request);
}
static HRESULT legacy_status(UINT status)
{
    switch (status) {
        case 0: return D3D_OK;
        case 0xc0000008: return D3DERR_DEVICELOST;
        case 0xc000000d:
        case 0xc0000005: return D3DERR_INVALIDCALL;
        case 0xc0000017: return E_OUTOFMEMORY;
        default: return D3DERR_NOTAVAILABLE;
    }
}
static __attribute__((noreturn)) void fixture_unsupported(void)
{
    ExitProcess(0xe001d309u);
    __builtin_unreachable();
}
#define LEGACY_FVF (D3DFVF_XYZRHW|D3DFVF_DIFFUSE)
#define LEGACY_VERTEX_SLOTS 8u
#define LEGACY_VERTEX_TOKEN_FIRST 0x40000000u
#define LEGACY_VERTEX_TOKEN_LAST 0x7fffffffu
struct fixture_factory { IDirect3D9 iface; LONG refs; };
struct fixture_vertex;
struct fixture_device {
    IDirect3DDevice9 iface;
    IDirect3D9 *parent;
    LONG refs;
    UINT target;
    HWND hwnd;
    BOOL scene,fvf,cull_none,initialized;
    UINT stream_offset,stream_stride,external_buffers;
    struct fixture_vertex *stream,*buffers[LEGACY_VERTEX_SLOTS];
};
struct fixture_vertex {
    IDirect3DVertexBuffer9 iface;
    struct fixture_device *owner;
    LONG refs;
    UINT slot, size, token, fvf;
    BOOL locked;
    BYTE *staging;
};
static const IDirect3D9Vtbl factory_vtbl;
static const IDirect3DDevice9Vtbl device_vtbl;
static const IDirect3DVertexBuffer9Vtbl vertex_vtbl;

static struct fixture_device *device_impl(IDirect3DDevice9 *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_device,iface);
}
static BOOL equal_guid(REFIID lhs,REFIID rhs)
{
    if (!lhs) return FALSE;
    const BYTE *l=(const BYTE *)lhs,*r=(const BYTE *)rhs;
    for (UINT i=0;i<sizeof(GUID);i++) if (l[i]!=r[i]) return FALSE;
    return TRUE;
}
static ULONG WINAPI factory_AddRef(IDirect3D9 *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface,struct fixture_factory,iface)->refs);
}
static ULONG WINAPI factory_Release(IDirect3D9 *iface)
{
    struct fixture_factory *factory=CONTAINING_RECORD(iface,struct fixture_factory,iface);
    const ULONG refs=InterlockedDecrement(&factory->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,factory);
    return refs;
}
static HRESULT WINAPI factory_QueryInterface(IDirect3D9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&IID_IDirect3D9) && !equal_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    *out=iface;
    factory_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI device_AddRef(IDirect3DDevice9 *iface)
{
    return InterlockedIncrement(&device_impl(iface)->refs);
}
static void destroy_vertex(struct fixture_vertex *vertex)
{
    struct fixture_device *device=vertex->owner;
    if (vertex->token) legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VERTEX_RETIRE,.resource=device->target,.width=vertex->token});
    device->buffers[vertex->slot]=NULL;
    HeapFree(GetProcessHeap(),0,vertex->staging);
    HeapFree(GetProcessHeap(),0,vertex);
}
static void bind_stream(struct fixture_device *device,struct fixture_vertex *new)
{
    struct fixture_vertex *previous=device->stream;
    device->stream=new;
    if (previous && previous!=new && !previous->refs) destroy_vertex(previous);
}
static ULONG WINAPI device_Release(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    const ULONG refs=InterlockedDecrement(&device->refs);
    if (!refs) {
        bind_stream(device,NULL);
        legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_CLOSE,.resource=device->target});
        IDirect3D9_Release(device->parent);
        HeapFree(GetProcessHeap(),0,device);
    }
    return refs;
}
static HRESULT WINAPI device_QueryInterface(IDirect3DDevice9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&IID_IDirect3DDevice9) && !equal_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    *out=iface;
    device_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI device_GetDirect3D(IDirect3DDevice9 *iface,IDirect3D9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=device_impl(iface)->parent;
    IDirect3D9_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI factory_CreateDevice(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,HWND focus,
        DWORD behavior,D3DPRESENT_PARAMETERS *parameters,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!parameters || !focus || !IsWindow(focus) ||
        (parameters->hDeviceWindow && parameters->hDeviceWindow!=focus)) return D3DERR_INVALIDCALL;
    const D3DPRESENT_PARAMETERS p=*parameters;
    if (adapter!=D3DADAPTER_DEFAULT || type!=D3DDEVTYPE_HAL || behavior!=D3DCREATE_SOFTWARE_VERTEXPROCESSING ||
            p.Windowed!=TRUE || !p.BackBufferWidth || p.BackBufferWidth>128 ||
            !p.BackBufferHeight || p.BackBufferHeight>128 || p.BackBufferFormat!=D3DFMT_X8R8G8B8 ||
            p.BackBufferCount!=1 || p.MultiSampleType!=D3DMULTISAMPLE_NONE || p.MultiSampleQuality ||
            p.SwapEffect!=D3DSWAPEFFECT_DISCARD || p.EnableAutoDepthStencil || p.AutoDepthStencilFormat ||
            p.Flags || p.FullScreen_RefreshRateInHz || p.PresentationInterval!=D3DPRESENT_INTERVAL_IMMEDIATE)
        return D3DERR_NOTAVAILABLE;
    struct fixture_device *device=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*device));
    if (!device) return E_OUTOFMEMORY;
    const UINT target=legacy_send(focus,(struct legacy_request){.command=LEGACY_OPEN,
        .width=p.BackBufferWidth,.height=p.BackBufferHeight});
    if (!target || target>=LEGACY_VERTEX_TOKEN_FIRST) {
        HeapFree(GetProcessHeap(),0,device);
        return target ? legacy_status(target) : D3DERR_NOTAVAILABLE;
    }
    device->iface.lpVtbl=&device_vtbl;
    device->parent=iface;
    device->refs=1;
    device->target=target;
    device->hwnd=focus;
    IDirect3D9_AddRef(iface);
    *out=&device->iface;
    return D3D_OK;
}
static HRESULT WINAPI device_TestCooperativeLevel(IDirect3DDevice9 *iface)
{
    const struct fixture_device *device=device_impl(iface);
    return legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_STATUS,.resource=device->target}));
}
static struct fixture_vertex *vertex_impl(IDirect3DVertexBuffer9 *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_vertex,iface);
}
static ULONG WINAPI vertex_AddRef(IDirect3DVertexBuffer9 *iface)
{
    struct fixture_vertex *vertex=vertex_impl(iface);
    const ULONG refs=InterlockedIncrement(&vertex->refs);
    if (refs==1) {
        ++vertex->owner->external_buffers;
        IDirect3DDevice9_AddRef(&vertex->owner->iface);
    }
    return refs;
}
static ULONG WINAPI vertex_Release(IDirect3DVertexBuffer9 *iface)
{
    struct fixture_vertex *vertex=vertex_impl(iface);
    struct fixture_device *device=vertex->owner;
    const ULONG refs=InterlockedDecrement(&vertex->refs);
    if (!refs) {
        --device->external_buffers;
        vertex->locked=FALSE;
        if (device->stream!=vertex) destroy_vertex(vertex);
        IDirect3DDevice9_Release(&device->iface);
    }
    return refs;
}
static HRESULT WINAPI vertex_QueryInterface(IDirect3DVertexBuffer9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DResource9) &&
        !equal_guid(iid,&IID_IDirect3DVertexBuffer9)) return E_NOINTERFACE;
    *out=iface;
    vertex_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI vertex_GetDevice(IDirect3DVertexBuffer9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&vertex_impl(iface)->owner->iface;
    IDirect3DDevice9_AddRef(*out);
    return D3D_OK;
}
static D3DRESOURCETYPE WINAPI vertex_GetType(IDirect3DVertexBuffer9 *iface)
{
    return D3DRTYPE_VERTEXBUFFER;
}
static HRESULT WINAPI vertex_GetDesc(IDirect3DVertexBuffer9 *iface,D3DVERTEXBUFFER_DESC *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    const struct fixture_vertex *vertex=vertex_impl(iface);
    *out=(D3DVERTEXBUFFER_DESC){.Format=D3DFMT_VERTEXDATA,.Type=D3DRTYPE_VERTEXBUFFER,.Usage=D3DUSAGE_WRITEONLY,
        .Pool=D3DPOOL_DEFAULT,.Size=vertex->size,.FVF=vertex->fvf};
    return D3D_OK;
}
static HRESULT WINAPI vertex_Lock(IDirect3DVertexBuffer9 *iface,UINT offset,UINT size,void **data,DWORD flags)
{
    struct fixture_vertex *vertex=vertex_impl(iface);
    if (!data) return D3DERR_INVALIDCALL;
    *data=NULL;
    if (offset || (size && size!=vertex->size) || flags || vertex->locked) return D3DERR_INVALIDCALL;
    const HRESULT status=device_TestCooperativeLevel(&vertex->owner->iface);
    if (FAILED(status)) return status;
    vertex->locked=TRUE;
    *data=vertex->staging;
    return D3D_OK;
}
static HRESULT WINAPI vertex_Unlock(IDirect3DVertexBuffer9 *iface)
{
    struct fixture_vertex *vertex=vertex_impl(iface);
    const struct fixture_device *device=vertex->owner;
    if (!vertex->locked) return D3DERR_INVALIDCALL;
    const UINT token=legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VERTEX_UPLOAD,.resource=device->target,.width=vertex->size,.height=vertex->token,
        .bytes=vertex->size,.address=(UINT64)(UINT_PTR)vertex->staging});
    if (token<LEGACY_VERTEX_TOKEN_FIRST || token>LEGACY_VERTEX_TOKEN_LAST)
        return token>LEGACY_VERTEX_TOKEN_LAST ? legacy_status(token) : D3DERR_INVALIDCALL;
    vertex->token=token;
    vertex->locked=FALSE;
    return D3D_OK;
}
static HRESULT WINAPI device_CreateVertexBuffer(IDirect3DDevice9 *iface,UINT size,DWORD usage,DWORD fvf,D3DPOOL pool,
        IDirect3DVertexBuffer9 **out,HANDLE *shared)
{
    struct fixture_device *device=device_impl(iface);
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (shared) return E_NOTIMPL;
    if (size<60 || size>65536 || size%4 || usage!=D3DUSAGE_WRITEONLY ||
            (fvf && fvf!=LEGACY_FVF) || pool!=D3DPOOL_DEFAULT) return D3DERR_INVALIDCALL;
    const HRESULT status=device_TestCooperativeLevel(iface);
    if (FAILED(status)) return status;
    UINT slot=0;
    while (slot<LEGACY_VERTEX_SLOTS && device->buffers[slot]) ++slot;
    if (slot==LEGACY_VERTEX_SLOTS) return D3DERR_OUTOFVIDEOMEMORY;
    struct fixture_vertex *vertex=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*vertex));
    if (!vertex) return E_OUTOFMEMORY;
    vertex->staging=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size);
    if (!vertex->staging) {
        HeapFree(GetProcessHeap(),0,vertex);
        return E_OUTOFMEMORY;
    }
    vertex->iface.lpVtbl=&vertex_vtbl;
    vertex->owner=device; vertex->size=size; vertex->fvf=fvf; vertex->slot=slot;
    device->buffers[slot]=vertex;
    vertex_AddRef(&vertex->iface);
    *out=&vertex->iface;
    return D3D_OK;
}
static HRESULT WINAPI device_SetStreamSource(IDirect3DDevice9 *iface,UINT stream,IDirect3DVertexBuffer9 *buffer,
        UINT offset,UINT stride)
{
    struct fixture_device *device=device_impl(iface);
    if (stream) return D3DERR_INVALIDCALL;
    const HRESULT status=device_TestCooperativeLevel(iface);
    if (FAILED(status)) return status;
    if (!buffer) {
        bind_stream(device,NULL);
        return D3D_OK;
    }
    struct fixture_vertex *candidate=NULL;
    for (UINT i=0;i<LEGACY_VERTEX_SLOTS;++i) {
        struct fixture_vertex *vertex=device->buffers[i];
        if (vertex && &vertex->iface==buffer) { candidate=vertex; break; }
    }
    if (!candidate || !candidate->refs || offset%4 || stride!=20 || offset>candidate->size-60) return D3DERR_INVALIDCALL;
    bind_stream(device,candidate);
    device->stream_offset=offset;
    device->stream_stride=stride;
    return D3D_OK;
}
static HRESULT WINAPI device_GetStreamSource(IDirect3DDevice9 *iface,UINT stream,IDirect3DVertexBuffer9 **buffer,
        UINT *offset,UINT *stride)
{
    const struct fixture_device *device=device_impl(iface);
    if (stream || !buffer || !stride) return D3DERR_INVALIDCALL;
    *buffer=device->stream ? &device->stream->iface : NULL;
    if (*buffer) IDirect3DVertexBuffer9_AddRef(*buffer);
    if (offset) *offset=device->stream_offset;
    *stride=device->stream_stride;
    return D3D_OK;
}
static HRESULT WINAPI device_DrawPrimitive(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,UINT first,UINT count)
{
    struct fixture_device *device=device_impl(iface);
    const struct fixture_vertex *vertex=device->stream;
    if (!device->scene || !device->fvf || !device->cull_none || !device->initialized ||
        kind!=D3DPT_TRIANGLELIST || count!=1 || !vertex || vertex->locked || !vertex->token ||
        device->stream_offset>vertex->size-60 || first>(vertex->size-device->stream_offset-60)/20)
        return D3DERR_INVALIDCALL;
    return legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VERTEX_DRAW,.resource=device->target,.width=vertex->token,
        .height=device->stream_offset,.color=first}));
}
static HRESULT WINAPI device_Reset(IDirect3DDevice9 *iface,D3DPRESENT_PARAMETERS *parameters)
{
    struct fixture_device *device=device_impl(iface);
    if (!parameters || device->scene) return D3DERR_INVALIDCALL;
    const D3DPRESENT_PARAMETERS p=*parameters;
    if ((p.hDeviceWindow && p.hDeviceWindow!=device->hwnd) ||
            p.Windowed!=TRUE || p.BackBufferWidth>128 || p.BackBufferHeight>128 ||
            (p.BackBufferFormat!=D3DFMT_X8R8G8B8 && p.BackBufferFormat!=D3DFMT_UNKNOWN) ||
            p.BackBufferCount>1 || p.MultiSampleType!=D3DMULTISAMPLE_NONE || p.MultiSampleQuality ||
            p.SwapEffect!=D3DSWAPEFFECT_DISCARD || p.EnableAutoDepthStencil || p.AutoDepthStencilFormat ||
            p.Flags || p.FullScreen_RefreshRateInHz || p.PresentationInterval!=D3DPRESENT_INTERVAL_IMMEDIATE)
        return D3DERR_INVALIDCALL;
    HRESULT hr=device_TestCooperativeLevel(iface);
    if (FAILED(hr)) return hr;
    if (device->external_buffers) return D3DERR_INVALIDCALL;
    RECT client;
    if ((!p.BackBufferWidth || !p.BackBufferHeight) && !GetClientRect(device->hwnd,&client)) return D3DERR_INVALIDCALL;
    const UINT width=p.BackBufferWidth?p.BackBufferWidth:(UINT)(client.right-client.left);
    const UINT height=p.BackBufferHeight?p.BackBufferHeight:(UINT)(client.bottom-client.top);
    if (!width || width>128 || !height || height>128) return D3DERR_INVALIDCALL;
    const UINT next=legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_RESET,.resource=device->target,.width=width,.height=height});
    if (next<=device->target || next>=LEGACY_VERTEX_TOKEN_FIRST)
        return next>LEGACY_VERTEX_TOKEN_LAST ? legacy_status(next) : D3DERR_INVALIDCALL;
    device->target=next;
    if (device->stream) device->stream->token=0; /* renderer retired all old buffers atomically */
    bind_stream(device,NULL);
    device->stream_offset=device->stream_stride=0;
    device->scene=device->fvf=device->cull_none=device->initialized=FALSE;
    parameters->BackBufferWidth=width;
    parameters->BackBufferHeight=height;
    parameters->BackBufferCount=1;
    parameters->BackBufferFormat=D3DFMT_X8R8G8B8;
    return D3D_OK;
}
static HRESULT WINAPI device_BeginScene(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    if (device->scene) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device->scene=TRUE;
    return hr;
}
static HRESULT WINAPI device_EndScene(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    if (!device->scene) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device->scene=FALSE;
    return hr;
}
static HRESULT WINAPI device_SetFVF(IDirect3DDevice9 *iface,DWORD fvf)
{
    if (fvf!=LEGACY_FVF) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device_impl(iface)->fvf=TRUE;
    return hr;
}
static HRESULT WINAPI device_SetRenderState(IDirect3DDevice9 *iface,D3DRENDERSTATETYPE state,DWORD value)
{
    if (state!=D3DRS_CULLMODE || value!=D3DCULL_NONE) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device_impl(iface)->cull_none=TRUE;
    return hr;
}
static HRESULT WINAPI device_Clear(IDirect3DDevice9 *iface,DWORD count,const D3DRECT *rects,DWORD flags,
        D3DCOLOR color,float z,DWORD stencil)
{
    if (count || rects || flags!=D3DCLEAR_TARGET) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_CLEAR,.resource=device->target,
        .color=color}));
    if (SUCCEEDED(hr)) device->initialized=TRUE;
    return hr;
}
static HRESULT WINAPI device_DrawPrimitiveUP(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,UINT count,
        const void *vertices,UINT stride)
{
    struct fixture_device *device=device_impl(iface);
    if (!device->scene || !device->fvf || !device->cull_none || !device->initialized ||
        kind!=D3DPT_TRIANGLELIST || count!=1 || stride!=20 || !vertices) return D3DERR_INVALIDCALL;
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_DRAW,
        .resource=device->target,.bytes=60,.address=(UINT64)(UINT_PTR)vertices}));
    if (SUCCEEDED(hr)) {
        bind_stream(device,NULL);
        device->stream_offset=device->stream_stride=0;
    }
    return hr;
}
static HRESULT WINAPI device_Present(IDirect3DDevice9 *iface,const RECT *src,const RECT *dst,HWND override,
        const RGNDATA *dirty)
{
    struct fixture_device *device=device_impl(iface);
    if (device->scene || src || dst || override || dirty || !device->initialized) return D3DERR_INVALIDCALL;
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_PRESENT,.resource=device->target}));
    if (SUCCEEDED(hr)) device->initialized=FALSE; /* private DISCARD: caller must clear before next draw */
    return hr;
}
#include "d3d9-vtables.inc"

IDirect3D9 *WINAPI Direct3DCreate9(UINT sdk)
{
    if (sdk!=D3D_SDK_VERSION) return NULL;
    struct fixture_factory *factory=HeapAlloc(GetProcessHeap(),0,sizeof(*factory));
    if (!factory) return NULL;
    factory->iface.lpVtbl=&factory_vtbl;
    factory->refs=1;
    return &factory->iface;
}
