/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#include <windows.h>
#include <intrin.h>
#include <d3d9.h>
#include "legacy-device.h"

#define factory(p) ((IDirect3D9 *)(p))
#define device(p) ((IDirect3DDevice9 *)(p))
IUnknown *legacy_factory(void)
{ return (IUnknown *)Direct3DCreate9(D3D_SDK_VERSION); }
UINT legacy_adapter_count(IUnknown *p)
{ return IDirect3D9_GetAdapterCount(factory(p)); }
HMONITOR legacy_monitor(IUnknown *p,UINT adapter)
{ return IDirect3D9_GetAdapterMonitor(factory(p),adapter); }
HRESULT legacy_mode(IUnknown *p,UINT adapter,void *out)
{ return IDirect3D9_GetAdapterDisplayMode(factory(p),adapter,out); }
UINT legacy_mode_count(IUnknown *p,UINT adapter,UINT format)
{ return IDirect3D9_GetAdapterModeCount(factory(p),adapter,format); }
HRESULT legacy_enum_mode(IUnknown *p,UINT adapter,UINT format,UINT index,void *out)
{ return IDirect3D9_EnumAdapterModes(factory(p),adapter,format,index,out); }
HRESULT legacy_caps(IUnknown *p,UINT adapter,UINT type,void *out,UINT bytes)
{
    /* D3DCAPS8 ends immediately after PS1xMaxValue. */
    if (!out || bytes!=offsetof(D3DCAPS9,DevCaps2)) return D3DERR_INVALIDCALL;
    D3DCAPS9 caps;
    HRESULT hr=IDirect3D9_GetDeviceCaps(factory(p),adapter,type,&caps);
    if (SUCCEEDED(hr)) __movsb(out,(BYTE *)&caps,bytes);
    return hr;
}
HRESULT legacy_identifier(IUnknown *p,UINT adapter,DWORD flags,void *out,UINT bytes)
{
    D3DADAPTER_IDENTIFIER9 id;
    if (!out || bytes!=sizeof(id)-sizeof(id.DeviceName)) return D3DERR_INVALIDCALL;
    HRESULT hr=IDirect3D9_GetAdapterIdentifier(factory(p),adapter,flags,&id);
    if (SUCCEEDED(hr)) {
        UINT n=offsetof(D3DADAPTER_IDENTIFIER9,DeviceName);
        __movsb(out,(BYTE *)&id,n);
        __movsb((BYTE *)out+n,(BYTE *)&id.DriverVersion,bytes-n);
    }
    return hr;
}
HRESULT legacy_device_type(IUnknown *p,UINT a,UINT t,UINT f,UINT b,BOOL windowed)
{ return IDirect3D9_CheckDeviceType(factory(p),a,t,f,b,windowed); }
HRESULT legacy_device_format(IUnknown *p,UINT a,UINT t,UINT f,DWORD usage,UINT resource,UINT check)
{ return IDirect3D9_CheckDeviceFormat(factory(p),a,t,f,usage,resource,check); }
HRESULT legacy_depth_match(IUnknown *p,UINT a,UINT t,UINT f,UINT rt,UINT z)
{ return IDirect3D9_CheckDepthStencilMatch(factory(p),a,t,f,rt,z); }
HRESULT legacy_multisample(IUnknown *p,UINT a,UINT t,UINT f,BOOL windowed,UINT samples)
{ return IDirect3D9_CheckDeviceMultiSampleType(factory(p),a,t,f,windowed,samples,NULL); }

static D3DPRESENT_PARAMETERS present_params(const struct legacy_swap *s)
{
    return (D3DPRESENT_PARAMETERS){s->width,s->height,s->format,s->count,s->samples,0,
        s->effect,s->window,s->windowed,s->depth,s->depth_format,s->flags,s->hz,s->interval};
}
static void copy_swap(struct legacy_swap *s,const D3DPRESENT_PARAMETERS *p)
{
    s->width=p->BackBufferWidth;
    s->height=p->BackBufferHeight;
    s->format=p->BackBufferFormat;
    s->count=p->BackBufferCount;
}
HRESULT legacy_create(IUnknown *p,UINT a,UINT type,HWND focus,DWORD behavior,
                      struct legacy_swap *s,IUnknown **out)
{
    D3DPRESENT_PARAMETERS params=present_params(s);
    HRESULT hr=IDirect3D9_CreateDevice(factory(p),a,type,focus,behavior,&params,(IDirect3DDevice9 **)out);
    if (SUCCEEDED(hr)) copy_swap(s,&params);
    return hr;
}
HRESULT legacy_reset(IUnknown *p,struct legacy_swap *s)
{
    D3DPRESENT_PARAMETERS params=present_params(s);
    HRESULT hr=IDirect3DDevice9_Reset(device(p),&params);
    if (SUCCEEDED(hr)) copy_swap(s,&params);
    return hr;
}
HRESULT legacy_test(IUnknown *p)
{ return IDirect3DDevice9_TestCooperativeLevel(device(p)); }
HRESULT legacy_present(IUnknown *p,const RECT *src,const RECT *dst,HWND window,const RGNDATA *dirty)
{ return IDirect3DDevice9_Present(device(p),src,dst,window,dirty); }
HRESULT legacy_back_buffer(IUnknown *p,UINT index,UINT type,IUnknown **out)
{ return IDirect3DDevice9_GetBackBuffer(device(p),0,index,type,(IDirect3DSurface9 **)out); }
HRESULT legacy_image_surface(IUnknown *p,UINT width,UINT height,UINT format,IUnknown **out)
{
    return IDirect3DDevice9_CreateOffscreenPlainSurface(device(p),width,height,format,
        D3DPOOL_SYSTEMMEM,(IDirect3DSurface9 **)out,NULL);
}
HRESULT legacy_surface_desc(IUnknown *surface,struct legacy_desc *out)
{
    D3DSURFACE_DESC desc;
    HRESULT hr=IDirect3DSurface9_GetDesc((IDirect3DSurface9 *)surface,&desc);
    if (SUCCEEDED(hr)) *out=(struct legacy_desc){desc.Width,desc.Height,desc.Format,
        desc.Usage,desc.Pool,desc.MultiSampleType};
    return hr;
}
HRESULT legacy_copy_frame(IUnknown *p,IUnknown *src,IUnknown *dst)
{
    return IDirect3DDevice9_GetRenderTargetData(device(p),(IDirect3DSurface9 *)src,
        (IDirect3DSurface9 *)dst);
}
HRESULT legacy_lock(IUnknown *surface,struct legacy_lock *out,const RECT *rect,DWORD flags)
{
    D3DLOCKED_RECT data;
    HRESULT hr=IDirect3DSurface9_LockRect((IDirect3DSurface9 *)surface,&data,rect,flags);
    if (SUCCEEDED(hr)) *out=(struct legacy_lock){data.Pitch,data.pBits};
    return hr;
}
/* Copy the current color buffer without presenting the hidden window.
 * A caller keeps its staging surface between locks and drops it on resize. */
HRESULT legacy_read_frame(IUnknown *p,IUnknown **storage,const RECT *rect,struct legacy_lock *out)
{
    IUnknown *source;
    HRESULT hr=legacy_back_buffer(p,0,D3DBACKBUFFER_TYPE_MONO,&source);
    if (FAILED(hr)) return hr;
    if (!*storage) {
        struct legacy_desc desc;
        hr=legacy_surface_desc(source,&desc);
        if (SUCCEEDED(hr)) hr=legacy_image_surface(p,desc.width,desc.height,desc.format,storage);
    }
    if (SUCCEEDED(hr)) hr=legacy_copy_frame(p,source,*storage);
    IUnknown_Release(source);
    return FAILED(hr) ? hr : legacy_lock(*storage,out,rect,D3DLOCK_READONLY);
}
HRESULT legacy_unlock(IUnknown *surface)
{ return IDirect3DSurface9_UnlockRect((IDirect3DSurface9 *)surface); }
HRESULT legacy_finish(IUnknown *p,IUnknown **event)
{
    if (!*event) {
        HRESULT hr=IDirect3DDevice9_CreateQuery(device(p),D3DQUERYTYPE_EVENT,(IDirect3DQuery9 **)event);
        if (FAILED(hr)) return hr;
    }
    IDirect3DQuery9 *query=(IDirect3DQuery9 *)*event;
    HRESULT hr=IDirect3DQuery9_Issue(query,D3DISSUE_END);
    if (FAILED(hr)) return hr;
    while ((hr=IDirect3DQuery9_GetData(query,NULL,0,D3DGETDATA_FLUSH))==S_FALSE) Sleep(1);
    return hr;
}
HRESULT legacy_begin(IUnknown *p)
{ return IDirect3DDevice9_BeginScene(device(p)); }
HRESULT legacy_end(IUnknown *p)
{ return IDirect3DDevice9_EndScene(device(p)); }
HRESULT legacy_clear(IUnknown *p,DWORD n,const void *rects,DWORD flags,DWORD color,float z,DWORD stencil)
{ return IDirect3DDevice9_Clear(device(p),n,rects,flags,color,z,stencil); }
HRESULT legacy_render_state(IUnknown *p,BOOL set,DWORD state,DWORD *v)
{
    if (!v) return D3DERR_INVALIDCALL;
    return set ? IDirect3DDevice9_SetRenderState(device(p),state,*v) :
                 IDirect3DDevice9_GetRenderState(device(p),state,v);
}
HRESULT legacy_stage_state(IUnknown *p,BOOL set,DWORD stage,DWORD type,DWORD *v)
{
    if (!v) return D3DERR_INVALIDCALL;
    /* Wine dlls/d3d8/device.c maps the old combined texture-stage enum
     * onto disjoint wined3d sampler and texture stage state groups. */
    static const BYTE samplers[]={
        [13]=D3DSAMP_ADDRESSU,[14]=D3DSAMP_ADDRESSV,[15]=D3DSAMP_BORDERCOLOR,
        [16]=D3DSAMP_MAGFILTER,[17]=D3DSAMP_MINFILTER,[18]=D3DSAMP_MIPFILTER,
        [19]=D3DSAMP_MIPMAPLODBIAS,[20]=D3DSAMP_MAXMIPLEVEL,[21]=D3DSAMP_MAXANISOTROPY,
        [25]=D3DSAMP_ADDRESSW,
    };
    if (type<ARRAYSIZE(samplers) && samplers[type])
        return set ? IDirect3DDevice9_SetSamplerState(device(p),stage,samplers[type],*v) :
                     IDirect3DDevice9_GetSamplerState(device(p),stage,samplers[type],v);
    return set ? IDirect3DDevice9_SetTextureStageState(device(p),stage,type,*v) :
                 IDirect3DDevice9_GetTextureStageState(device(p),stage,type,v);
}
HRESULT legacy_transform(IUnknown *p,BOOL set,DWORD type,void *m)
{
    return set ? IDirect3DDevice9_SetTransform(device(p),type,m) :
                 IDirect3DDevice9_GetTransform(device(p),type,m);
}
HRESULT legacy_viewport(IUnknown *p,BOOL set,void *v)
{ return set ? IDirect3DDevice9_SetViewport(device(p),v) : IDirect3DDevice9_GetViewport(device(p),v); }
HRESULT legacy_material(IUnknown *p,BOOL set,void *v)
{ return set ? IDirect3DDevice9_SetMaterial(device(p),v) : IDirect3DDevice9_GetMaterial(device(p),v); }
HRESULT legacy_light(IUnknown *p,BOOL set,DWORD index,void *v)
{ return set ? IDirect3DDevice9_SetLight(device(p),index,v) : IDirect3DDevice9_GetLight(device(p),index,v); }
HRESULT legacy_light_enable(IUnknown *p,BOOL set,DWORD index,BOOL *v)
{
    if (!v) return D3DERR_INVALIDCALL;
    return set ? IDirect3DDevice9_LightEnable(device(p),index,*v) :
                 IDirect3DDevice9_GetLightEnable(device(p),index,v);
}
HRESULT legacy_layout(IUnknown *p,BOOL set,DWORD *v)
{
    if (!v) return D3DERR_INVALIDCALL;
    return set ? IDirect3DDevice9_SetFVF(device(p),*v) : IDirect3DDevice9_GetFVF(device(p),v);
}
HRESULT legacy_draw(IUnknown *p,UINT type,UINT count,const void *vertices,UINT stride)
{ return IDirect3DDevice9_DrawPrimitiveUP(device(p),type,count,vertices,stride); }
HRESULT legacy_draw_indexed(IUnknown *p,UINT type,UINT min,UINT count,UINT primitives,
                            const void *indices,UINT format,const void *vertices,UINT stride)
{ return IDirect3DDevice9_DrawIndexedPrimitiveUP(device(p),type,min,count,primitives,indices,format,vertices,stride); }
UINT legacy_texture_memory(IUnknown *p)
{ return IDirect3DDevice9_GetAvailableTextureMem(device(p)); }
