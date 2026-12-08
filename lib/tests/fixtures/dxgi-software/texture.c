#define CONST_VTABLE
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include "texture.h"

const IID IID_ExecuteSoftwareResourceDevice={0x65eec910,0xdebc,0x4106,{0x9d,0x80,0x36,0xef,0x3f,0x8d,0xca,0x51}};
const IID IID_ExecuteSoftwareResourceTexture={0x011fa76d,0x3fb6,0x46d8,{0xad,0x87,0xdb,0xbd,0xdc,0xcb,0x8b,0x1c}};
const IID IID_ExecuteSoftwareResourceContext={0xf76f02fd,0x06f7,0x4ea0,{0xa4,0x28,0xbc,0x25,0xd4,0x81,0x07,0x44}};
struct device {
    IDXGIDevice iface;
    software_resource_device resource;
    software_resource_context context;
    ULONG refs;
};
struct texture {
    IDXGISurface iface;
    software_resource_texture resource;
    ULONG refs;
    IDXGIDevice *device;
    DXGI_SURFACE_DESC desc;
    UINT pitch;
    BOOL mapped, render_target, typed;
    BYTE pixels[];
};
static const IDXGIDeviceVtbl device_vtable;
static const IDXGISurfaceVtbl texture_vtable;
static const struct software_resource_device_vtable resource_device_vtable;
static const struct software_resource_texture_vtable resource_texture_vtable;
static const struct software_resource_context_vtable resource_context_vtable;

static BOOL same_iid(REFIID a, REFIID b)
{
    if (!a) return FALSE;
    const BYTE *x=(const BYTE *)a, *y=(const BYTE *)b;
    for (unsigned i=0;i<sizeof(*a);++i) if (x[i]!=y[i]) return FALSE;
    return TRUE;
}

static void *allocate(SIZE_T size) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size); }
static void dispose(void *pointer) { HeapFree(GetProcessHeap(), 0, pointer); }

static ULONG WINAPI device_retain(IDXGIDevice *iface) { return ++((struct device *)iface)->refs; }
static ULONG WINAPI device_release(IDXGIDevice *iface)
{
    ULONG refs=--((struct device *)iface)->refs;
    if (!refs) dispose(iface);
    return refs;
}
static HRESULT WINAPI device_query(IDXGIDevice *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_iid(iid,&IID_ExecuteSoftwareResourceDevice)) *out=&((struct device *)iface)->resource;
    else if (same_iid(iid,&IID_IUnknown) || same_iid(iid,&IID_IDXGIObject) ||
             same_iid(iid,&IID_IDXGIDevice)) *out=iface;
    else return E_NOINTERFACE;
    device_retain(iface);
    return S_OK;
}

static ULONG WINAPI texture_retain(IDXGISurface *iface) { return ++((struct texture *)iface)->refs; }
static ULONG WINAPI texture_release(IDXGISurface *iface)
{
    struct texture *s=(struct texture *)iface;
    ULONG refs=--s->refs;
    if (!refs) {
        IDXGIDevice_Release(s->device);
        dispose(s);
    }
    return refs;
}
static HRESULT WINAPI texture_query(IDXGISurface *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_iid(iid,&IID_ExecuteSoftwareResourceTexture) && ((struct texture *)iface)->typed)
        *out=&((struct texture *)iface)->resource;
    else if (same_iid(iid,&IID_IUnknown) || same_iid(iid,&IID_IDXGIObject) ||
             same_iid(iid,&IID_IDXGIDeviceSubObject) || same_iid(iid,&IID_IDXGISurface)) *out=iface;
    else return E_NOINTERFACE;
    texture_retain(iface);
    return S_OK;
}
static HRESULT WINAPI texture_device(IDXGISurface *iface, REFIID iid, void **out)
{
    return IDXGIDevice_QueryInterface(((struct texture *)iface)->device,iid,out);
}
static HRESULT WINAPI texture_desc(IDXGISurface *iface, DXGI_SURFACE_DESC *out)
{
    if (!out) return E_POINTER;
    *out=((struct texture *)iface)->desc;
    return S_OK;
}
static HRESULT WINAPI texture_map(IDXGISurface *iface, DXGI_MAPPED_RECT *out, UINT flags)
{
    if (!out) return E_POINTER;
    *out=(DXGI_MAPPED_RECT){0};
    struct texture *s=(struct texture *)iface;
    if (s->mapped || !flags || (flags&~(DXGI_MAP_READ|DXGI_MAP_WRITE)) ||
        (s->typed && !s->render_target && (flags&DXGI_MAP_WRITE))) return DXGI_ERROR_INVALID_CALL;
    s->mapped=TRUE;
    *out=(DXGI_MAPPED_RECT){.Pitch=s->pitch,.pBits=s->pixels};
    return S_OK;
}
static HRESULT WINAPI texture_unmap(IDXGISurface *iface)
{
    struct texture *s=(struct texture *)iface;
    if (!s->mapped) return DXGI_ERROR_INVALID_CALL;
    s->mapped=FALSE;
    return S_OK;
}

/* Operations outside the fixture's actual memory-backed resource contract. */
#define OBJECT_METHODS(prefix,type) \
static HRESULT WINAPI prefix##_set_data(type *self, REFGUID name, UINT size, const void *data) { return E_NOTIMPL; } \
static HRESULT WINAPI prefix##_set_unknown(type *self, REFGUID name, const IUnknown *value) { return E_NOTIMPL; } \
static HRESULT WINAPI prefix##_get_data(type *self, REFGUID name, UINT *size, void *data) { return E_NOTIMPL; } \
static HRESULT WINAPI prefix##_parent(type *self, REFIID iid, void **out) { \
    if (!out) return E_POINTER; *out=NULL; return E_NOINTERFACE; \
}
OBJECT_METHODS(device,IDXGIDevice)
OBJECT_METHODS(texture,IDXGISurface)

static HRESULT WINAPI device_adapter(IDXGIDevice *device, IDXGIAdapter **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI device_surface(IDXGIDevice *iface, const DXGI_SURFACE_DESC *desc, UINT count,
                                     DXGI_USAGE usage, const DXGI_SHARED_RESOURCE *share, IDXGISurface **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!desc || count!=1) return E_INVALIDARG;
    /* CPU-only staging resource; do not advertise render-target bindings. */
    if (usage || share || desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality) return DXGI_ERROR_UNSUPPORTED;
    return create_software_texture(iface,desc->Width,desc->Height,out);
}
static HRESULT WINAPI device_residency(IDXGIDevice *device, IUnknown *const *resources,
                                       DXGI_RESIDENCY *residency, UINT count)
{
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI device_set_priority(IDXGIDevice *device, INT value) { return DXGI_ERROR_UNSUPPORTED; }
static HRESULT WINAPI device_get_priority(IDXGIDevice *device, INT *value) { return DXGI_ERROR_UNSUPPORTED; }

static const IDXGIDeviceVtbl device_vtable={
    device_query,device_retain,device_release,device_set_data,device_set_unknown,device_get_data,
    device_parent,device_adapter,device_surface,device_residency,device_set_priority,device_get_priority
};
static const IDXGISurfaceVtbl texture_vtable={
    texture_query,texture_retain,texture_release,texture_set_data,texture_set_unknown,texture_get_data,
    texture_parent,texture_device,texture_desc,texture_map,texture_unmap
};
HRESULT create_software_texture_device(IDXGIDevice **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct device *d=allocate(sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->iface.lpVtbl=&device_vtable;
    d->resource.lpVtbl=&resource_device_vtable;
    d->context.lpVtbl=&resource_context_vtable;
    d->refs=1;
    *out=&d->iface;
    return S_OK;
}

BOOL is_software_texture_device(const IDXGIDevice *device)
{
    return device && device->lpVtbl==&device_vtable;
}
static HRESULT create_texture(IDXGIDevice *device, UINT width, UINT height, BOOL render_target,
                              IDXGISurface **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!device || device->lpVtbl!=&device_vtable || !width || !height) return E_INVALIDARG;
    if (width>4096 || height>4096) return DXGI_ERROR_UNSUPPORTED;
    const UINT pitch=(width*4+63)&~63u;
    struct texture *s=allocate(sizeof(*s)+(SIZE_T)pitch*height);
    if (!s) return E_OUTOFMEMORY;
    s->iface.lpVtbl=&texture_vtable;
    s->resource.lpVtbl=&resource_texture_vtable;
    s->refs=1;
    s->device=device;
    s->desc=(DXGI_SURFACE_DESC){.Width=width,.Height=height,.Format=DXGI_FORMAT_B8G8R8A8_UNORM,
                               .SampleDesc={1,0}};
    s->pitch=pitch;
    s->render_target=render_target;
    IDXGIDevice_AddRef(device);
    *out=&s->iface;
    return S_OK;
}

HRESULT create_software_texture(IDXGIDevice *device, UINT width, UINT height, IDXGISurface **out)
{
    return create_texture(device,width,height,FALSE,out);
}

HRESULT create_software_render_texture(IDXGIDevice *device, UINT width, UINT height, IDXGISurface **out)
{
    return create_texture(device,width,height,TRUE,out);
}

static BOOL enough_bytes(SIZE_T size, UINT pitch, UINT row_bytes, UINT height)
{
    return pitch>=row_bytes && size>=row_bytes && (size-row_bytes)/pitch>=height-1;
}
static void copy_pixel_rows(BYTE *dst, UINT dst_pitch, const BYTE *src, UINT src_pitch,
                            UINT row_bytes, UINT height)
{
    for (UINT y=0;y<height;++y) {
        for (UINT x=0;x<row_bytes;++x) dst[x]=src[x];
        if (y+1<height) { dst+=dst_pitch; src+=src_pitch; }
    }
}
static struct texture *from_surface(IDXGISurface *surface)
{
    return surface && surface->lpVtbl==&texture_vtable ? (struct texture *)surface : NULL;
}
HRESULT get_software_resource_texture(IDXGISurface *surface, software_resource_texture **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!from_surface(surface)) return E_INVALIDARG;
    return IDXGISurface_QueryInterface(surface,&IID_ExecuteSoftwareResourceTexture,(void **)out);
}
HRESULT upload_software_texture(IDXGISurface *surface, const RECT *rect, const void *pixels,
                                SIZE_T size, UINT pitch)
{
    struct texture *s=from_surface(surface);
    if (!s || !pixels) return E_INVALIDARG;
    if (s->mapped) return DXGI_ERROR_INVALID_CALL;
    RECT r=rect ? *rect : (RECT){0,0,s->desc.Width,s->desc.Height};
    if (r.left<0 || r.top<0 || r.right<=r.left || r.bottom<=r.top ||
        (UINT)r.right>s->desc.Width || (UINT)r.bottom>s->desc.Height) return E_INVALIDARG;
    const UINT row_bytes=(r.right-r.left)*4, height=r.bottom-r.top;
    if (!enough_bytes(size,pitch,row_bytes,height)) return E_INVALIDARG;
    copy_pixel_rows(s->pixels+r.top*s->pitch+r.left*4,s->pitch,pixels,pitch,row_bytes,height);
    return S_OK;
}
HRESULT snapshot_software_texture(IDXGISurface *surface, void *pixels, SIZE_T size, UINT pitch)
{
    struct texture *s=from_surface(surface);
    if (!s || !pixels) return E_INVALIDARG;
    if (s->mapped) return DXGI_ERROR_INVALID_CALL;
    const UINT row_bytes=s->desc.Width*4;
    if (!enough_bytes(size,pitch,row_bytes,s->desc.Height)) return E_INVALIDARG;
    copy_pixel_rows(pixels,pitch,s->pixels,s->pitch,row_bytes,s->desc.Height);
    return S_OK;
}

struct software_texture_view { struct texture *resource; };

HRESULT create_software_texture_view(IDXGIDevice *device, IDXGISurface *texture, DXGI_FORMAT format,
                                     software_texture_view **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct texture *resource=from_surface(texture);
    if (!resource || !device || resource->device!=device) return E_INVALIDARG;
    if (!resource->render_target || format!=resource->desc.Format) return DXGI_ERROR_UNSUPPORTED;
    software_texture_view *view=allocate(sizeof(*view));
    if (!view) return E_OUTOFMEMORY;
    view->resource=resource;
    texture_retain(&resource->iface);
    *out=view;
    return S_OK;
}

void release_software_texture_view(software_texture_view *view)
{
    if (!view) return;
    texture_release(&view->resource->iface);
    dispose(view);
}

/* D3D11.3 Functional Specification §3.2.3.6: NaN becomes zero, then
 * saturate, scale, add half and truncate for linear UNORM. */
static BYTE unorm8(FLOAT channel)
{
    if (!(channel>0.0f)) return 0;
    if (channel>=1.0f) return 255;
    return (BYTE)((double)channel*255.0+0.5);
}

HRESULT clear_software_texture_view(IDXGIDevice *device, software_texture_view *view, const FLOAT rgba[4])
{
    if (!view || !device || view->resource->device!=device || !rgba) return E_INVALIDARG;
    struct texture *resource=view->resource;
    if (resource->mapped) return DXGI_ERROR_INVALID_CALL;
    const BYTE bgra[4]={unorm8(rgba[2]),unorm8(rgba[1]),unorm8(rgba[0]),unorm8(rgba[3])};
    for (UINT y=0;y<resource->desc.Height;++y) {
        BYTE *dst=resource->pixels+y*resource->pitch;
        for (UINT x=0;x<resource->desc.Width;++x)
            for (UINT channel=0;channel<4;++channel) dst[4*x+channel]=bgra[channel];
    }
    return S_OK;
}

#include "resource-device.inc"
#include "resource-context.inc"
