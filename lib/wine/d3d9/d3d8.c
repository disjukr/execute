/* SPDX-License-Identifier: LGPL-2.1-or-later
 * D3D8 frontend. Follow Wine's d3d8/device.c for the fixed-function
 * vertex shader and state mappings. Use the same D3D9 renderer as newer PEs. */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <intrin.h>
#include <initguid.h>
#include <d3d8.h>
#include "legacy-device.h"

static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IDirect3D8Vtbl factory_vtbl;
static const IDirect3DDevice8Vtbl device_vtbl;
struct factory {
    IDirect3D8 iface;
    LONG refs;
    IUnknown *backend;
};
static const IDirect3DSurface8Vtbl surface_vtbl;
struct surface {
    IDirect3DSurface8 iface;
    LONG refs;
    struct device *device;
    IUnknown *backend;
    BOOL implicit;
};
struct device {
    IDirect3DDevice8 iface;
    LONG refs;
    IUnknown *backend;
    struct factory *parent;
    D3DDEVICE_CREATION_PARAMETERS creation;
    struct surface back[3];
};
static struct factory *factory_impl(IDirect3D8 *iface)
{ return CONTAINING_RECORD(iface,struct factory,iface); }
static struct device *device_impl(IDirect3DDevice8 *iface)
{ return CONTAINING_RECORD(iface,struct device,iface); }
static BOOL same_guid(REFIID lhs,REFIID rhs)
{
    if (!lhs) return FALSE;
    const BYTE *l=(const BYTE *)lhs,*r=(const BYTE *)rhs;
    for (UINT i=0;i<sizeof(GUID);i++) if (l[i]!=r[i]) return FALSE;
    return TRUE;
}

static ULONG WINAPI factory_AddRef(IDirect3D8 *iface)
{ return InterlockedIncrement(&factory_impl(iface)->refs); }
static ULONG WINAPI factory_Release(IDirect3D8 *iface)
{
    struct factory *f=factory_impl(iface);
    ULONG n=InterlockedDecrement(&f->refs);
    if (!n) {
        IUnknown_Release(f->backend);
        HeapFree(GetProcessHeap(),0,f);
    }
    return n;
}
static HRESULT WINAPI factory_QueryInterface(IDirect3D8 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(iid,&IID_IDirect3D8) && !same_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    factory_AddRef(iface);
    *out=iface;
    return S_OK;
}
static UINT WINAPI factory_GetAdapterCount(IDirect3D8 *iface)
{ return legacy_adapter_count(factory_impl(iface)->backend); }
static HMONITOR WINAPI factory_GetAdapterMonitor(IDirect3D8 *iface,UINT a)
{ return legacy_monitor(factory_impl(iface)->backend,a); }
static HRESULT WINAPI factory_GetAdapterIdentifier(IDirect3D8 *iface,UINT a,DWORD flags,D3DADAPTER_IDENTIFIER8 *out)
{ return legacy_identifier(factory_impl(iface)->backend,a,flags,out,sizeof(*out)); }
static HRESULT WINAPI factory_GetAdapterDisplayMode(IDirect3D8 *iface,UINT a,D3DDISPLAYMODE *out)
{ return legacy_mode(factory_impl(iface)->backend,a,out); }
static UINT WINAPI factory_GetAdapterModeCount(IDirect3D8 *iface,UINT a)
{ return legacy_mode_count(factory_impl(iface)->backend,a,D3DFMT_X8R8G8B8); }
static HRESULT WINAPI factory_EnumAdapterModes(IDirect3D8 *iface,UINT a,UINT index,D3DDISPLAYMODE *out)
{ return legacy_enum_mode(factory_impl(iface)->backend,a,D3DFMT_X8R8G8B8,index,out); }
static HRESULT WINAPI factory_GetDeviceCaps(IDirect3D8 *iface,UINT a,D3DDEVTYPE type,D3DCAPS8 *out)
{ return legacy_caps(factory_impl(iface)->backend,a,type,out,sizeof(*out)); }
static HRESULT WINAPI factory_CheckDeviceType(IDirect3D8 *iface,UINT a,D3DDEVTYPE type,
                                              D3DFORMAT format,D3DFORMAT back,BOOL windowed)
{ return legacy_device_type(factory_impl(iface)->backend,a,type,format,back,windowed); }
static HRESULT WINAPI factory_CheckDeviceFormat(IDirect3D8 *iface,UINT a,D3DDEVTYPE type,
        D3DFORMAT format,DWORD usage,D3DRESOURCETYPE resource,D3DFORMAT check)
{ return legacy_device_format(factory_impl(iface)->backend,a,type,format,usage,resource,check); }
static HRESULT WINAPI factory_CheckDepthStencilMatch(IDirect3D8 *iface,UINT a,D3DDEVTYPE type,
                                                     D3DFORMAT format,D3DFORMAT rt,D3DFORMAT depth)
{ return legacy_depth_match(factory_impl(iface)->backend,a,type,format,rt,depth); }
static HRESULT WINAPI factory_CheckDeviceMultiSampleType(IDirect3D8 *iface,UINT a,D3DDEVTYPE type,
        D3DFORMAT format,BOOL windowed,D3DMULTISAMPLE_TYPE samples)
{ return legacy_multisample(factory_impl(iface)->backend,a,type,format,windowed,samples); }

static struct legacy_swap swap(const D3DPRESENT_PARAMETERS *p)
{
    return (struct legacy_swap){p->BackBufferWidth,p->BackBufferHeight,p->BackBufferFormat,p->BackBufferCount,
        p->MultiSampleType,p->SwapEffect,p->hDeviceWindow,p->Windowed,p->EnableAutoDepthStencil,
        p->AutoDepthStencilFormat,p->Flags,p->FullScreen_RefreshRateInHz,p->FullScreen_PresentationInterval};
}
static void copy_params(D3DPRESENT_PARAMETERS *p,const struct legacy_swap *s)
{
    p->BackBufferWidth=s->width;
    p->BackBufferHeight=s->height;
    p->BackBufferFormat=s->format;
    p->BackBufferCount=s->count;
}
static HRESULT WINAPI factory_CreateDevice(IDirect3D8 *iface,UINT adapter,D3DDEVTYPE type,HWND focus,
        DWORD flags,D3DPRESENT_PARAMETERS *pp,IDirect3DDevice8 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!pp) return D3DERR_INVALIDCALL;
    struct device *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    struct legacy_swap s=swap(pp);
    d->parent=factory_impl(iface);
    HRESULT hr=legacy_create(d->parent->backend,adapter,type,focus,flags,&s,&d->backend);
    if (FAILED(hr)) {
        HeapFree(GetProcessHeap(),0,d);
        return hr;
    }
    copy_params(pp,&s);
    factory_AddRef(iface);
    d->iface.lpVtbl=&device_vtbl;
    d->refs=1;
    d->creation=(D3DDEVICE_CREATION_PARAMETERS){adapter,type,focus,flags};
    *out=&d->iface;
    return D3D_OK;
}

static ULONG WINAPI device_AddRef(IDirect3DDevice8 *iface)
{ return InterlockedIncrement(&device_impl(iface)->refs); }
static ULONG WINAPI device_Release(IDirect3DDevice8 *iface)
{
    struct device *d=device_impl(iface);
    ULONG n=InterlockedDecrement(&d->refs);
    if (!n) {
        IUnknown_Release(d->backend);
        factory_Release(&d->parent->iface);
        HeapFree(GetProcessHeap(),0,d);
    }
    return n;
}
static HRESULT WINAPI device_QueryInterface(IDirect3DDevice8 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(iid,&IID_IDirect3DDevice8) && !same_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    device_AddRef(iface);
    *out=iface;
    return D3D_OK;
}
static HRESULT WINAPI device_GetDirect3D(IDirect3DDevice8 *iface,IDirect3D8 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&device_impl(iface)->parent->iface;
    factory_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI device_TestCooperativeLevel(IDirect3DDevice8 *iface)
{ return legacy_test(device_impl(iface)->backend); }
static HRESULT WINAPI device_GetDeviceCaps(IDirect3DDevice8 *iface,D3DCAPS8 *caps)
{
    struct device *d=device_impl(iface);
    return factory_GetDeviceCaps(&d->parent->iface,d->creation.AdapterOrdinal,d->creation.DeviceType,caps);
}
static HRESULT WINAPI device_GetDisplayMode(IDirect3DDevice8 *iface,D3DDISPLAYMODE *out)
{
    struct device *d=device_impl(iface);
    return factory_GetAdapterDisplayMode(&d->parent->iface,d->creation.AdapterOrdinal,out);
}
static HRESULT WINAPI device_GetCreationParameters(IDirect3DDevice8 *iface,D3DDEVICE_CREATION_PARAMETERS *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=device_impl(iface)->creation;
    return D3D_OK;
}
static UINT WINAPI device_GetAvailableTextureMem(IDirect3DDevice8 *iface)
{ return legacy_texture_memory(device_impl(iface)->backend); }
static HRESULT WINAPI device_Reset(IDirect3DDevice8 *iface,D3DPRESENT_PARAMETERS *pp)
{
    if (!pp) return D3DERR_INVALIDCALL;
    struct legacy_swap s=swap(pp);
    HRESULT hr=legacy_reset(device_impl(iface)->backend,&s);
    if (SUCCEEDED(hr)) copy_params(pp,&s);
    return hr;
}
static HRESULT WINAPI device_Present(IDirect3DDevice8 *iface,const RECT *src,const RECT *dst,HWND hwnd,const RGNDATA *dirty)
{ return legacy_present(device_impl(iface)->backend,src,dst,hwnd,dirty); }
static HRESULT WINAPI device_SetVertexShader(IDirect3DDevice8 *iface,DWORD shader)
{ return legacy_layout(device_impl(iface)->backend,TRUE,&shader); }
static HRESULT WINAPI device_GetVertexShader(IDirect3DDevice8 *iface,DWORD *out)
{ return legacy_layout(device_impl(iface)->backend,FALSE,out); }
static HRESULT WINAPI device_SetPixelShader(IDirect3DDevice8 *iface,DWORD shader)
{ return shader ? D3DERR_INVALIDCALL : D3D_OK; }
static HRESULT WINAPI device_GetPixelShader(IDirect3DDevice8 *iface,DWORD *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=0;
    return D3D_OK;
}
static HRESULT WINAPI device_DrawPrimitiveUP(IDirect3DDevice8 *iface,D3DPRIMITIVETYPE type,UINT count,
                                             const void *vertices,UINT stride)
{ return legacy_draw(device_impl(iface)->backend,type,count,vertices,stride); }
static HRESULT WINAPI device_DrawIndexedPrimitiveUP(IDirect3DDevice8 *iface,D3DPRIMITIVETYPE type,
        UINT min,UINT count,UINT primitives,const void *indices,D3DFORMAT format,const void *vertices,UINT stride)
{ return legacy_draw_indexed(device_impl(iface)->backend,type,min,count,primitives,indices,format,vertices,stride); }

typedef IDirect3DDevice8 legacy_iface;
typedef D3DVIEWPORT8 legacy_view;
typedef D3DMATERIAL8 legacy_mat;
typedef D3DLIGHT8 legacy_lamp;
#define READONLY_D3D const
static DWORD transform_index(D3DTRANSFORMSTATETYPE type) { return type; }
#include "legacy-states.h"
#include "d3d8-surface.h"
#include "d3d8-vtables.inc"

void WINAPI DebugSetMute(void) {}
IDirect3D8 *WINAPI Direct3DCreate8(UINT sdk)
{
    struct factory *f=HeapAlloc(GetProcessHeap(),0,sizeof(*f));
    if (!f) return NULL;
    f->backend=legacy_factory();
    if (!f->backend) { HeapFree(GetProcessHeap(),0,f); return NULL; }
    f->iface.lpVtbl=&factory_vtbl;
    f->refs=1;
    return &f->iface;
}
