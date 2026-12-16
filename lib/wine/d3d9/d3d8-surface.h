/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "surface-formats.h"

static struct surface *surface_impl(IDirect3DSurface8 *iface)
{ return CONTAINING_RECORD(iface,struct surface,iface); }
static ULONG WINAPI surface_AddRef(IDirect3DSurface8 *iface)
{ return InterlockedIncrement(&surface_impl(iface)->refs); }
static ULONG WINAPI surface_Release(IDirect3DSurface8 *iface)
{
    struct surface *s=surface_impl(iface);
    ULONG refs=InterlockedDecrement(&s->refs);
    if (!refs) {
        struct device *d=s->device;
        IUnknown_Release(s->backend);
        if (!s->implicit) HeapFree(GetProcessHeap(),0,s);
        device_Release(&d->iface);
    }
    return refs;
}
static HRESULT WINAPI surface_QueryInterface(IDirect3DSurface8 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_guid(iid,&IID_IDirect3DSurface8) && !same_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    surface_AddRef(iface);
    *out=iface;
    return D3D_OK;
}
static HRESULT WINAPI surface_GetDevice(IDirect3DSurface8 *iface,IDirect3DDevice8 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&surface_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI surface_GetContainer(IDirect3DSurface8 *iface,REFIID iid,void **out)
{
    struct surface *s=surface_impl(iface);
    if (!s->implicit) return E_NOINTERFACE;
    return device_QueryInterface(&s->device->iface,iid,out);
}
static HRESULT WINAPI surface_GetDesc(IDirect3DSurface8 *iface,D3DSURFACE_DESC *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    struct legacy_desc desc;
    HRESULT hr=legacy_surface_desc(surface_impl(iface)->backend,&desc);
    if (FAILED(hr)) return hr;
    UINT block=surface_block_bytes(desc.format);
    UINT size=block ? ((desc.width+3)/4)*((desc.height+3)/4)*block :
        ((desc.width*texture_pixel_bytes(desc.format)+3)&~3u)*desc.height;
    *out=(D3DSURFACE_DESC){desc.format,D3DRTYPE_SURFACE,desc.usage,desc.pool,size,
        desc.samples,desc.width,desc.height};
    return D3D_OK;
}
static HRESULT WINAPI surface_LockRect(IDirect3DSurface8 *iface,D3DLOCKED_RECT *out,const RECT *rect,DWORD flags)
{
    if (!out) return D3DERR_INVALIDCALL;
    struct legacy_lock data;
    HRESULT hr=legacy_lock(surface_impl(iface)->backend,&data,rect,flags);
    if (SUCCEEDED(hr)) *out=(D3DLOCKED_RECT){data.pitch,data.bits};
    return hr;
}
static HRESULT WINAPI surface_UnlockRect(IDirect3DSurface8 *iface)
{ return legacy_unlock(surface_impl(iface)->backend); }

static HRESULT WINAPI device_GetBackBuffer(IDirect3DDevice8 *iface,UINT index,D3DBACKBUFFER_TYPE type,
                                           IDirect3DSurface8 **out)
{
    struct device *d=device_impl(iface);
    if (!out || index>=ARRAYSIZE(d->back) || type!=D3DBACKBUFFER_TYPE_MONO) return D3DERR_INVALIDCALL;
    struct surface *s=d->back+index;
    if (!s->refs) {
        HRESULT hr=legacy_back_buffer(d->backend,index,type,&s->backend);
        if (FAILED(hr)) return hr;
        s->iface.lpVtbl=&surface_vtbl;
        s->device=d;
        s->implicit=TRUE;
        device_AddRef(iface);
    }
    surface_AddRef(&s->iface);
    *out=&s->iface;
    return D3D_OK;
}
static HRESULT WINAPI device_GetRenderTarget(IDirect3DDevice8 *iface,IDirect3DSurface8 **out)
{ return device_GetBackBuffer(iface,0,D3DBACKBUFFER_TYPE_MONO,out); }
static HRESULT WINAPI device_CreateImageSurface(IDirect3DDevice8 *iface,UINT width,UINT height,
                                                D3DFORMAT format,IDirect3DSurface8 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    struct surface *s=HeapAlloc(GetProcessHeap(),0,sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    s->device=device_impl(iface);
    HRESULT hr=legacy_image_surface(s->device->backend,width,height,format,&s->backend);
    if (FAILED(hr)) {
        HeapFree(GetProcessHeap(),0,s);
        return hr;
    }
    s->iface.lpVtbl=&surface_vtbl;
    s->refs=1;
    s->implicit=FALSE;
    device_AddRef(iface);
    *out=&s->iface;
    return D3D_OK;
}

/* Follow Wine d3d8/device.c's whole-image fast path. Region lists use
 * one snapshot of the render target and preserve untouched destination pixels. */
static HRESULT WINAPI device_CopyRects(IDirect3DDevice8 *iface,IDirect3DSurface8 *source,
        const RECT *rects,UINT count,IDirect3DSurface8 *dest,const POINT *points)
{
    struct device *d=device_impl(iface);
    if (!source || !dest || source==dest || source->lpVtbl!=&surface_vtbl || dest->lpVtbl!=&surface_vtbl)
        return D3DERR_INVALIDCALL;
    struct surface *src=surface_impl(source),*dst=surface_impl(dest);
    if (src->device!=d || dst->device!=d) return D3DERR_INVALIDCALL;
    if (dst->implicit) return D3DERR_NOTAVAILABLE;
    D3DSURFACE_DESC a,b;
    if (FAILED(surface_GetDesc(source,&a)) || FAILED(surface_GetDesc(dest,&b)) || a.Format!=b.Format)
        return D3DERR_INVALIDCALL;
    RECT full={0,0,a.Width,a.Height};
    if (!count && !rects && !points) {
        if (src->implicit && a.Width==b.Width && a.Height==b.Height)
            return legacy_copy_frame(d->backend,src->backend,dst->backend);
        rects=&full;
        count=1;
    }
    if (!count) return D3D_OK;
    if (!rects) return D3DERR_INVALIDCALL;
    UINT block=surface_block_bytes(a.Format),unit=block ? 4 : 1;
    UINT bytes=block ? block : texture_pixel_bytes(a.Format);
    if (!bytes) return D3DERR_NOTAVAILABLE;
    for (UINT i=0;i<count;i++) {
        RECT r=rects[i];
        POINT p=points ? points[i] : (POINT){0,0};
        if (r.left<0 || r.top<0 || r.left>=r.right || r.top>=r.bottom ||
            r.right>a.Width || r.bottom>a.Height || p.x<0 || p.y<0 ||
            (UINT)p.x+(r.right-r.left)>b.Width || (UINT)p.y+(r.bottom-r.top)>b.Height ||
            (block && ((r.left|r.top|r.right|r.bottom|p.x|p.y)&3))) return D3DERR_INVALIDCALL;
    }
    IUnknown *image=src->backend;
    HRESULT hr;
    if (src->implicit) {
        hr=legacy_image_surface(d->backend,a.Width,a.Height,a.Format,&image);
        if (FAILED(hr)) return hr;
        hr=legacy_copy_frame(d->backend,src->backend,image);
    } else hr=D3D_OK;
    struct legacy_lock from,to;
    if (SUCCEEDED(hr)) hr=legacy_lock(image,&from,NULL,D3DLOCK_READONLY);
    if (SUCCEEDED(hr)) {
        hr=legacy_lock(dst->backend,&to,NULL,0);
        if (SUCCEEDED(hr)) {
            for (UINT i=0;i<count;i++) {
                RECT r=rects[i];
                POINT p=points ? points[i] : (POINT){0,0};
                UINT length=(r.right-r.left)/unit*bytes;
                for (UINT y=0;y<(r.bottom-r.top)/unit;y++)
                    __movsb((BYTE *)to.bits+(p.y/unit+y)*to.pitch+p.x/unit*bytes,
                        (BYTE *)from.bits+(r.top/unit+y)*from.pitch+r.left/unit*bytes,length);
            }
            hr=legacy_unlock(dst->backend);
        }
        legacy_unlock(image);
    }
    if (src->implicit) IUnknown_Release(image);
    return hr;
}
