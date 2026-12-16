/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windowed DirectDraw 7 surfaces. The primary surface is the guest desktop,
 * clipped to the HWND. Keep ownership of the render target on the surface,
 * so releasing the immediate-mode device before the final Blt is legal. */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <intrin.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>
#include "legacy-device.h"

static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IDirectDraw7Vtbl dd_vtbl;
static const IDirect3D7Vtbl d3d_vtbl;
static const IDirectDrawClipperVtbl clipper_vtbl;
static const IDirectDrawSurface7Vtbl surface_vtbl;
static const IDirect3DDevice7Vtbl device_vtbl;
struct dd {
    IDirectDraw7 iface;
    IDirect3D7 d3d;
    LONG refs;
    HWND window;
    IUnknown *factory;
};
struct clipper {
    IDirectDrawClipper iface;
    LONG refs;
    HWND window;
};
struct surface {
    IDirectDrawSurface7 iface;
    LONG refs;
    struct dd *parent;
    DDSURFACEDESC2 desc;
    IDirectDrawClipper *clipper;
    IDirectDrawSurface7 *depth;
    IUnknown *backend,*staging;
    HDC dc;
    HBITMAP bitmap,old;
    void *pixels;
    BOOL busy;
};
struct device {
    IDirect3DDevice7 iface;
    LONG refs;
    struct surface *target;
    IUnknown *backend;
};
static struct dd *dd_impl(IDirectDraw7 *i) { return CONTAINING_RECORD(i,struct dd,iface); }
static struct dd *d3d_impl(IDirect3D7 *i) { return CONTAINING_RECORD(i,struct dd,d3d); }
static struct surface *surface_impl(IDirectDrawSurface7 *i) { return CONTAINING_RECORD(i,struct surface,iface); }
static struct clipper *clipper_impl(IDirectDrawClipper *i) { return CONTAINING_RECORD(i,struct clipper,iface); }
static struct device *device_impl(IDirect3DDevice7 *i) { return CONTAINING_RECORD(i,struct device,iface); }
static BOOL same(REFIID a,REFIID b)
{
    if (!a) return FALSE;
    for (UINT n=0;n<sizeof(GUID);n++) if (((BYTE *)a)[n]!=((BYTE *)b)[n]) return FALSE;
    return TRUE;
}
static HRESULT acquire(void *iface,REFIID id,REFIID supported,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same(id,supported) && !same(id,&unknown_iid)) return E_NOINTERFACE;
    IUnknown_AddRef((IUnknown *)iface);
    *out=iface;
    return DD_OK;
}
static ULONG WINAPI dd_AddRef(IDirectDraw7 *i)
{ return InterlockedIncrement(&dd_impl(i)->refs); }
static ULONG WINAPI dd_Release(IDirectDraw7 *i)
{
    struct dd *p=dd_impl(i);
    ULONG n=InterlockedDecrement(&p->refs);
    if (!n) {
        if (p->factory) IUnknown_Release(p->factory);
        HeapFree(GetProcessHeap(),0,p);
    }
    return n;
}
static HRESULT WINAPI dd_QueryInterface(IDirectDraw7 *i,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    if (!same(id,&IID_IDirect3D7)) return acquire(i,id,&IID_IDirectDraw7,out);
    dd_AddRef(i);
    *out=&dd_impl(i)->d3d;
    return DD_OK;
}
static ULONG WINAPI d3d_AddRef(IDirect3D7 *i) { return dd_AddRef(&d3d_impl(i)->iface); }
static ULONG WINAPI d3d_Release(IDirect3D7 *i) { return dd_Release(&d3d_impl(i)->iface); }
static HRESULT WINAPI d3d_QueryInterface(IDirect3D7 *i,REFIID id,void **out)
{ return dd_QueryInterface(&d3d_impl(i)->iface,id,out); }

HRESULT WINAPI DirectDrawCreateEx(GUID *adapter,void **out,REFIID id,IUnknown *outer)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (!same(id,&IID_IDirectDraw7)) return DDERR_INVALIDPARAMS;
    if (adapter && (UINT_PTR)adapter!=DDCREATE_HARDWAREONLY && (UINT_PTR)adapter!=DDCREATE_EMULATIONONLY)
        return DDERR_INVALIDDIRECTDRAWGUID;
    struct dd *p=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*p));
    if (!p) return DDERR_OUTOFMEMORY;
    p->iface.lpVtbl=&dd_vtbl;
    p->d3d.lpVtbl=&d3d_vtbl;
    p->refs=1;
    *out=&p->iface;
    return DD_OK;
}
static HRESULT WINAPI dd_SetCooperativeLevel(IDirectDraw7 *i,HWND hwnd,DWORD flags)
{
    if (!(flags&DDSCL_NORMAL) || (flags&(DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN))) return DDERR_UNSUPPORTED;
    if (hwnd && !IsWindow(hwnd)) return DDERR_INVALIDPARAMS;
    dd_impl(i)->window=hwnd;
    return DD_OK;
}
static HRESULT WINAPI dd_TestCooperativeLevel(IDirectDraw7 *i) { return DD_OK; }
static DDPIXELFORMAT display_format(void)
{
    return (DDPIXELFORMAT){.dwSize=sizeof(DDPIXELFORMAT),.dwFlags=DDPF_RGB,.dwRGBBitCount=32,
        .dwRBitMask=0xff0000,.dwGBitMask=0xff00,.dwBBitMask=0xff};
}
static HRESULT WINAPI dd_GetDisplayMode(IDirectDraw7 *i,DDSURFACEDESC2 *out)
{
    if (!out || out->dwSize!=sizeof(*out)) return DDERR_INVALIDPARAMS;
    *out=(DDSURFACEDESC2){.dwSize=sizeof(*out),.dwFlags=DDSD_PIXELFORMAT|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PITCH,
        .dwWidth=GetSystemMetrics(SM_CXSCREEN),.dwHeight=GetSystemMetrics(SM_CYSCREEN),.ddpfPixelFormat=display_format()};
    out->lPitch=out->dwWidth*4;
    return DD_OK;
}

static HRESULT WINAPI clipper_QueryInterface(IDirectDrawClipper *i,REFIID id,void **out)
{ return acquire(i,id,&IID_IDirectDrawClipper,out); }
static ULONG WINAPI clipper_AddRef(IDirectDrawClipper *i)
{ return InterlockedIncrement(&clipper_impl(i)->refs); }
static ULONG WINAPI clipper_Release(IDirectDrawClipper *i)
{
    struct clipper *c=clipper_impl(i);
    ULONG n=InterlockedDecrement(&c->refs);
    if (!n) HeapFree(GetProcessHeap(),0,c);
    return n;
}
HRESULT WINAPI DirectDrawCreateClipper(DWORD flags,IDirectDrawClipper **out,IUnknown *outer)
{
    if (!out || flags) return DDERR_INVALIDPARAMS;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    struct clipper *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));
    if (!c) return DDERR_OUTOFMEMORY;
    c->iface.lpVtbl=&clipper_vtbl;
    c->refs=1;
    *out=&c->iface;
    return DD_OK;
}
static HRESULT WINAPI dd_CreateClipper(IDirectDraw7 *i,DWORD flags,IDirectDrawClipper **out,IUnknown *outer)
{ return DirectDrawCreateClipper(flags,out,outer); }
static HRESULT WINAPI clipper_Initialize(IDirectDrawClipper *i,IDirectDraw *dd,DWORD flags)
{ return DDERR_ALREADYINITIALIZED; }
static HRESULT WINAPI clipper_SetHWnd(IDirectDrawClipper *i,DWORD flags,HWND hwnd)
{
    if (flags || (hwnd && !IsWindow(hwnd))) return DDERR_INVALIDPARAMS;
    clipper_impl(i)->window=hwnd;
    return DD_OK;
}
static HRESULT WINAPI clipper_GetHWnd(IDirectDrawClipper *i,HWND *out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=clipper_impl(i)->window;
    return DD_OK;
}

static HRESULT WINAPI surface_QueryInterface(IDirectDrawSurface7 *i,REFIID id,void **out)
{ return acquire(i,id,&IID_IDirectDrawSurface7,out); }
static ULONG WINAPI surface_AddRef(IDirectDrawSurface7 *i)
{ return InterlockedIncrement(&surface_impl(i)->refs); }
static ULONG WINAPI surface_Release(IDirectDrawSurface7 *i)
{
    struct surface *s=surface_impl(i);
    ULONG n=InterlockedDecrement(&s->refs);
    if (!n) {
        if (s->clipper) IDirectDrawClipper_Release(s->clipper);
        if (s->depth) IDirectDrawSurface7_Release(s->depth);
        if (s->staging) IUnknown_Release(s->staging);
        if (s->backend) IUnknown_Release(s->backend);
        if (s->dc) {
            SelectObject(s->dc,s->old);
            DeleteObject(s->bitmap);
            DeleteDC(s->dc);
        }
        dd_Release(&s->parent->iface);
        HeapFree(GetProcessHeap(),0,s);
    }
    return n;
}
static HRESULT WINAPI dd_CreateSurface(IDirectDraw7 *i,DDSURFACEDESC2 *desc,IDirectDrawSurface7 **out,IUnknown *outer)
{
    if (!out || !desc || desc->dwSize!=sizeof(*desc) || !(desc->dwFlags&DDSD_CAPS)) return DDERR_INVALIDPARAMS;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    DWORD caps=desc->ddsCaps.dwCaps;
    if (caps&(DDSCAPS_COMPLEX|DDSCAPS_FLIP|DDSCAPS_TEXTURE) || (desc->dwFlags&DDSD_LPSURFACE)) return DDERR_UNSUPPORTED;
    DDSURFACEDESC2 d={.dwSize=sizeof(d)};
    if (caps&DDSCAPS_PRIMARYSURFACE) {
        if (desc->dwFlags&(DDSD_WIDTH|DDSD_HEIGHT)) return DDERR_INVALIDPARAMS;
        dd_GetDisplayMode(i,&d);
    } else {
        if ((desc->dwFlags&(DDSD_WIDTH|DDSD_HEIGHT))!=(DDSD_WIDTH|DDSD_HEIGHT) ||
            !desc->dwWidth || !desc->dwHeight || desc->dwWidth>8192 || desc->dwHeight>8192)
            return DDERR_INVALIDPARAMS;
        d.dwWidth=desc->dwWidth;
        d.dwHeight=desc->dwHeight;
        d.ddpfPixelFormat=desc->dwFlags&DDSD_PIXELFORMAT ? desc->ddpfPixelFormat : display_format();
        if (caps&DDSCAPS_ZBUFFER) {
            if (!(d.ddpfPixelFormat.dwFlags&DDPF_ZBUFFER)) return DDERR_INVALIDPIXELFORMAT;
        } else if (!(d.ddpfPixelFormat.dwFlags&DDPF_RGB) || d.ddpfPixelFormat.dwRGBBitCount!=32 ||
                  d.ddpfPixelFormat.dwRBitMask!=0xff0000 || d.ddpfPixelFormat.dwGBitMask!=0xff00 ||
                  d.ddpfPixelFormat.dwBBitMask!=0xff) return DDERR_INVALIDPIXELFORMAT;
        d.lPitch=d.dwWidth*(d.ddpfPixelFormat.dwRGBBitCount==16 ? 2 : 4);
    }
    d.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT|DDSD_PITCH;
    d.ddsCaps=desc->ddsCaps;
    struct surface *s=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*s));
    if (!s) return DDERR_OUTOFMEMORY;
    s->iface.lpVtbl=&surface_vtbl;
    s->refs=1;
    __movsb((BYTE *)&s->desc,(BYTE *)&d,sizeof(d));
    s->parent=dd_impl(i);
    dd_AddRef(i);
    *out=&s->iface;
    return DD_OK;
}
static HRESULT WINAPI surface_GetDDInterface(IDirectDrawSurface7 *i,void **out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    struct dd *parent=surface_impl(i)->parent;
    *out=&parent->iface;
    dd_AddRef(&parent->iface);
    return DD_OK;
}
static HRESULT WINAPI surface_GetSurfaceDesc(IDirectDrawSurface7 *i,DDSURFACEDESC2 *out)
{
    if (!out || out->dwSize!=sizeof(*out)) return DDERR_INVALIDPARAMS;
    __movsb((BYTE *)out,(BYTE *)&surface_impl(i)->desc,sizeof(*out));
    return DD_OK;
}
static HRESULT WINAPI surface_GetCaps(IDirectDrawSurface7 *i,DDSCAPS2 *out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=surface_impl(i)->desc.ddsCaps;
    return DD_OK;
}
static HRESULT WINAPI surface_GetPixelFormat(IDirectDrawSurface7 *i,DDPIXELFORMAT *out)
{
    if (!out || out->dwSize!=sizeof(*out)) return DDERR_INVALIDPARAMS;
    *out=surface_impl(i)->desc.ddpfPixelFormat;
    return DD_OK;
}
static HRESULT WINAPI surface_IsLost(IDirectDrawSurface7 *i) { return DD_OK; }
static HRESULT WINAPI surface_Restore(IDirectDrawSurface7 *i) { return DD_OK; }
static HRESULT WINAPI surface_SetClipper(IDirectDrawSurface7 *i,IDirectDrawClipper *clip)
{
    struct surface *s=surface_impl(i);
    if (clip) IDirectDrawClipper_AddRef(clip);
    if (s->clipper) IDirectDrawClipper_Release(s->clipper);
    s->clipper=clip;
    return DD_OK;
}
static HRESULT WINAPI surface_GetClipper(IDirectDrawSurface7 *i,IDirectDrawClipper **out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    if (!(*out=surface_impl(i)->clipper)) return DDERR_NOCLIPPERATTACHED;
    IDirectDrawClipper_AddRef(*out);
    return DD_OK;
}
static HRESULT WINAPI surface_AddAttachedSurface(IDirectDrawSurface7 *i,IDirectDrawSurface7 *depth)
{
    struct surface *s=surface_impl(i);
    if (!depth || depth==i || depth->lpVtbl!=&surface_vtbl) return DDERR_INVALIDPARAMS;
    struct surface *z=surface_impl(depth);
    if (s->depth) return DDERR_SURFACEALREADYATTACHED;
    if (s->parent!=z->parent || s->desc.dwWidth!=z->desc.dwWidth || s->desc.dwHeight!=z->desc.dwHeight ||
        !(z->desc.ddsCaps.dwCaps&DDSCAPS_ZBUFFER) || (s->desc.ddsCaps.dwCaps&DDSCAPS_ZBUFFER))
        return DDERR_CANNOTATTACHSURFACE;
    s->depth=depth;
    surface_AddRef(depth);
    return DD_OK;
}
static HRESULT WINAPI surface_DeleteAttachedSurface(IDirectDrawSurface7 *i,DWORD flags,IDirectDrawSurface7 *other)
{
    struct surface *s=surface_impl(i);
    if (!other || flags) return DDERR_INVALIDPARAMS;
    if (s->depth!=other) return DDERR_SURFACENOTATTACHED;
    s->depth=NULL;
    surface_Release(other);
    return DD_OK;
}
static HRESULT WINAPI surface_GetAttachedSurface(IDirectDrawSurface7 *i,DDSCAPS2 *caps,IDirectDrawSurface7 **out)
{
    if (!out || !caps) return DDERR_INVALIDPARAMS;
    *out=NULL;
    IDirectDrawSurface7 *z=surface_impl(i)->depth;
    if (!z || (surface_impl(z)->desc.ddsCaps.dwCaps&caps->dwCaps)!=caps->dwCaps) return DDERR_NOTFOUND;
    *out=z;
    surface_AddRef(z);
    return DD_OK;
}

static HRESULT dc_for_surface(struct surface *s)
{
    if (s->busy) return DDERR_SURFACEBUSY;
    if (s->dc) return DD_OK;
    if (s->backend || (s->desc.ddsCaps.dwCaps&(DDSCAPS_PRIMARYSURFACE|DDSCAPS_ZBUFFER))) return DDERR_UNSUPPORTED;
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=s->desc.dwWidth,
        .biHeight=-(LONG)s->desc.dwHeight,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    if (!(s->dc=CreateCompatibleDC(NULL))) return DDERR_OUTOFMEMORY;
    if (!(s->bitmap=CreateDIBSection(s->dc,&info,DIB_RGB_COLORS,&s->pixels,NULL,0)) ||
        !(s->old=SelectObject(s->dc,s->bitmap))) {
        if (s->bitmap) DeleteObject(s->bitmap);
        DeleteDC(s->dc);
        s->dc=NULL;
        return DDERR_OUTOFMEMORY;
    }
    return DD_OK;
}
static HRESULT WINAPI surface_GetDC(IDirectDrawSurface7 *i,HDC *out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    struct surface *s=surface_impl(i);
    HRESULT hr=dc_for_surface(s);
    if (FAILED(hr)) return hr;
    *out=s->dc;
    s->busy=1;
    return DD_OK;
}
static HRESULT WINAPI surface_ReleaseDC(IDirectDrawSurface7 *i,HDC dc)
{
    struct surface *s=surface_impl(i);
    if (s->busy!=1 || dc!=s->dc) return DDERR_NODC;
    s->busy=0;
    return DD_OK;
}
static BOOL inside(const RECT *r,struct surface *s)
{
    return r->left>=0 && r->top>=0 && r->left<r->right && r->top<r->bottom &&
        r->right<=(LONG)s->desc.dwWidth && r->bottom<=(LONG)s->desc.dwHeight;
}
static HRESULT WINAPI surface_Lock(IDirectDrawSurface7 *i,RECT *r,DDSURFACEDESC2 *out,DWORD flags,HANDLE event)
{
    struct surface *s=surface_impl(i);
    if (!out || out->dwSize!=sizeof(*out)) return DDERR_INVALIDPARAMS;
    if (r && !inside(r,s)) return DDERR_INVALIDRECT;
    if (s->backend) {
        if (s->busy) return DDERR_SURFACEBUSY;
        if (!(flags&DDLOCK_READONLY) || flags&~(DDLOCK_READONLY|DDLOCK_WAIT|DDLOCK_NOSYSLOCK))
            return DDERR_UNSUPPORTED;
        struct legacy_lock lock;
        HRESULT hr=legacy_read_frame(s->backend,&s->staging,r,&lock);
        if (FAILED(hr)) return hr;
        __movsb((BYTE *)out,(BYTE *)&s->desc,sizeof(*out));
        out->dwFlags|=DDSD_LPSURFACE;
        out->lPitch=lock.pitch;
        out->lpSurface=lock.bits;
        s->busy=2;
        return DD_OK;
    }
    HRESULT hr=dc_for_surface(s);
    if (FAILED(hr)) return hr;
    __movsb((BYTE *)out,(BYTE *)&s->desc,sizeof(*out));
    out->dwFlags|=DDSD_LPSURFACE;
    out->lpSurface=(BYTE *)s->pixels+(r ? r->top*out->lPitch+r->left*4 : 0);
    s->busy=2;
    return DD_OK;
}
static HRESULT WINAPI surface_Unlock(IDirectDrawSurface7 *i,RECT *r)
{
    struct surface *s=surface_impl(i);
    if (s->busy!=2) return DDERR_NOTLOCKED;
    if (s->backend && FAILED(legacy_unlock(s->staging))) return DDERR_GENERIC;
    s->busy=0;
    return DD_OK;
}
static HRESULT WINAPI surface_Blt(IDirectDrawSurface7 *i,RECT *to,IDirectDrawSurface7 *source,
                                  RECT *from,DWORD flags,DDBLTFX *fx)
{
    struct surface *s=surface_impl(i);
    BOOL primary=(s->desc.ddsCaps.dwCaps&DDSCAPS_PRIMARYSURFACE)!=0;
    HWND hwnd=s->parent->window;
    HRESULT hr;
    RECT dst=to ? *to : (RECT){0,0,s->desc.dwWidth,s->desc.dwHeight};
    if (flags&~(DDBLT_WAIT|DDBLT_DONOTWAIT|DDBLT_COLORFILL)) return DDERR_UNSUPPORTED;
    if (primary) {
        if (s->clipper && FAILED(IDirectDrawClipper_GetHWnd(s->clipper,&hwnd))) return DDERR_NOCLIPLIST;
        if (!hwnd) return DDERR_NOCLIPLIST;
        POINT origin={0};
        if (!ClientToScreen(hwnd,&origin)) return DDERR_INVALIDOBJECT;
        OffsetRect(&dst,-origin.x,-origin.y);
    } else {
        if (!inside(&dst,s)) return DDERR_INVALIDRECT;
        if (FAILED(hr=dc_for_surface(s))) return hr;
    }
    LONG w=dst.right-dst.left,h=dst.bottom-dst.top;
    if (w<=0 || h<=0) return DDERR_INVALIDRECT;
    struct surface *src=NULL;
    RECT r={0};
    if (flags&DDBLT_COLORFILL) {
        if (source || !fx || fx->dwSize!=sizeof(*fx)) return DDERR_INVALIDPARAMS;
    } else {
        if (!source || source->lpVtbl!=&surface_vtbl) return DDERR_INVALIDPARAMS;
        src=surface_impl(source);
        r=from ? *from : (RECT){0,0,src->desc.dwWidth,src->desc.dwHeight};
        if (!inside(&r,src)) return DDERR_INVALIDRECT;
        if (src->backend) {
            if (src->busy) return DDERR_SURFACEBUSY;
            RECT client;
            if (!primary || hwnd!=src->parent->window || !GetClientRect(hwnd,&client) ||
                !EqualRect(&dst,&client) || r.left || r.top || r.right!=src->desc.dwWidth || r.bottom!=src->desc.dwHeight)
                return DDERR_UNSUPPORTED;
            return legacy_present(src->backend,NULL,NULL,hwnd,NULL);
        }
        if (FAILED(hr=dc_for_surface(src))) return hr;
    }
    HDC dc=primary ? GetDC(hwnd) : s->dc;
    if (!dc) return DDERR_NODC;
    BOOL ok;
    if (src) {
        ok=StretchBlt(dc,dst.left,dst.top,w,h,src->dc,r.left,r.top,r.right-r.left,r.bottom-r.top,SRCCOPY);
    } else {
        DWORD rgb=fx->dwFillColor;
        HGDIOBJ old=SelectObject(dc,GetStockObject(DC_BRUSH));
        COLORREF prev=SetDCBrushColor(dc,RGB(rgb>>16,rgb>>8,rgb));
        ok=PatBlt(dc,dst.left,dst.top,w,h,PATCOPY);
        SetDCBrushColor(dc,prev);
        SelectObject(dc,old);
    }
    if (primary) ReleaseDC(hwnd,dc);
    return ok ? DD_OK : DDERR_GENERIC;
}

static BOOL device_type(REFCLSID id)
{
    return same(id,&IID_IDirect3DTnLHalDevice) || same(id,&IID_IDirect3DHALDevice) || same(id,&IID_IDirect3DRGBDevice);
}
static HRESULT WINAPI d3d_EnumZBufferFormats(IDirect3D7 *i,REFCLSID id,LPD3DENUMPIXELFORMATSCALLBACK cb,void *ctx)
{
    if (!cb || !device_type(id)) return DDERR_INVALIDPARAMS;
    DDPIXELFORMAT z={.dwSize=sizeof(z),.dwFlags=DDPF_ZBUFFER|DDPF_STENCILBUFFER,
        .dwZBufferBitDepth=32,.dwStencilBitDepth=8,.dwZBitMask=0xffffff00,.dwStencilBitMask=0xff};
    cb(&z,ctx);
    return DD_OK;
}
static HRESULT WINAPI d3d_CreateDevice(IDirect3D7 *i,REFCLSID id,IDirectDrawSurface7 *target,IDirect3DDevice7 **out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=NULL;
    if (!target || target->lpVtbl!=&surface_vtbl || !device_type(id)) return DDERR_INVALIDPARAMS;
    struct surface *s=surface_impl(target);
    struct dd *p=d3d_impl(i);
    if (s->parent!=p || !p->window || !(s->desc.ddsCaps.dwCaps&DDSCAPS_3DDEVICE)) return DDERR_INVALIDPARAMS;
    if (s->dc) return DDERR_UNSUPPORTED;
    if (!p->factory && !(p->factory=legacy_factory())) return DDERR_NODIRECTDRAWHW;
    if (!s->backend) {
        struct legacy_swap swap={.width=s->desc.dwWidth,.height=s->desc.dwHeight,.format=22,.count=1,
            .effect=1,.window=p->window,.windowed=TRUE,.depth=!!s->depth,.depth_format=75,.interval=0x80000000};
        HRESULT hr=legacy_create(p->factory,0,1,p->window,0x40,&swap,&s->backend);
        if (FAILED(hr)) return hr;
    }
    struct device *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d));
    if (!d) return DDERR_OUTOFMEMORY;
    d->iface.lpVtbl=&device_vtbl;
    d->refs=1;
    d->target=s;
    d->backend=s->backend;
    surface_AddRef(target);
    *out=&d->iface;
    return DD_OK;
}
static ULONG WINAPI device_AddRef(IDirect3DDevice7 *i) { return InterlockedIncrement(&device_impl(i)->refs); }
static ULONG WINAPI device_Release(IDirect3DDevice7 *i)
{
    struct device *d=device_impl(i);
    ULONG n=InterlockedDecrement(&d->refs);
    if (!n) {
        surface_Release(&d->target->iface);
        HeapFree(GetProcessHeap(),0,d);
    }
    return n;
}
static HRESULT WINAPI device_QueryInterface(IDirect3DDevice7 *i,REFIID id,void **out)
{ return acquire(i,id,&IID_IDirect3DDevice7,out); }
static HRESULT WINAPI device_GetRenderTarget(IDirect3DDevice7 *i,IDirectDrawSurface7 **out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=&device_impl(i)->target->iface;
    surface_AddRef(*out);
    return DD_OK;
}
static HRESULT WINAPI device_GetDirect3D(IDirect3DDevice7 *i,IDirect3D7 **out)
{
    if (!out) return DDERR_INVALIDPARAMS;
    *out=&device_impl(i)->target->parent->d3d;
    d3d_AddRef(*out);
    return DD_OK;
}
static UINT vertex_stride(DWORD fvf)
{
    UINT stride=(fvf&D3DFVF_POSITION_MASK)==D3DFVF_XYZRHW ? 16 : 12;
    if (fvf&D3DFVF_NORMAL) stride+=12;
    if (fvf&D3DFVF_RESERVED1) stride+=4;
    if (fvf&D3DFVF_DIFFUSE) stride+=4;
    if (fvf&D3DFVF_SPECULAR) stride+=4;
    UINT count=(fvf&D3DFVF_TEXCOUNT_MASK)>>D3DFVF_TEXCOUNT_SHIFT;
    if (count>8) return 0;
    for (UINT n=0;n<count;n++) stride+=(((1+(fvf>>(16+n*2)))&3)+1)*4;
    return stride;
}
static UINT primitive_count(D3DPRIMITIVETYPE type,UINT vertices)
{
    switch (type) {
    case D3DPT_POINTLIST: return vertices;
    case D3DPT_LINELIST: return vertices/2;
    case D3DPT_LINESTRIP: return vertices ? vertices-1 : 0;
    case D3DPT_TRIANGLELIST: return vertices/3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return vertices>2 ? vertices-2 : 0;
    default: return 0;
    }
}
static HRESULT WINAPI device_DrawPrimitive(IDirect3DDevice7 *i,D3DPRIMITIVETYPE type,DWORD fvf,
                                            void *data,DWORD n,DWORD flags)
{
    IUnknown *b=device_impl(i)->backend;
    HRESULT hr=legacy_layout(b,TRUE,&fvf);
    if (FAILED(hr)) return hr;
    return legacy_draw(b,type,primitive_count(type,n),data,vertex_stride(fvf));
}
static HRESULT WINAPI device_DrawIndexedPrimitive(IDirect3DDevice7 *i,D3DPRIMITIVETYPE type,DWORD fvf,
        void *data,DWORD n,WORD *indices,DWORD count,DWORD flags)
{
    IUnknown *b=device_impl(i)->backend;
    HRESULT hr=legacy_layout(b,TRUE,&fvf);
    if (FAILED(hr)) return hr;
    return legacy_draw_indexed(b,type,0,n,primitive_count(type,count),indices,101,data,vertex_stride(fvf));
}
typedef IDirect3DDevice7 legacy_iface;
typedef D3DVIEWPORT7 legacy_view;
typedef D3DMATERIAL7 legacy_mat;
typedef D3DLIGHT7 legacy_lamp;
#define READONLY_D3D
static DWORD transform_index(D3DTRANSFORMSTATETYPE type)
{ return type>=D3DTRANSFORMSTATE_WORLD1 && type<=D3DTRANSFORMSTATE_WORLD3 ? type-D3DTRANSFORMSTATE_WORLD1+257 :
         type==D3DTRANSFORMSTATE_WORLD ? 256 : type; }
#include "legacy-states.h"
#include "ddraw-vtables.inc"
