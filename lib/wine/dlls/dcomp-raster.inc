#define SURFACE_IN_DRAW ((HRESULT)0x88980801)
#define SURFACE_NOT_IN_DRAW ((HRESULT)0x88980802)
static const IID surface_iid={0xbb8a4953,0x2c99,0x4f5a,{0x96,0xf5,0x48,0x19,2,0x7f,0xa3,0xac}};
struct software_surface {
    vtbl vt;
    ULONG refs;
    device *dev;
    UINT width,height;
    BOOL opaque, initialized, rgba;
#ifndef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
    ID3D11Device *renderer;
#endif
    IDXGISurface *update;
    RECT rect;
    BYTE pixels[];
};
static const void *const raster_vt[];
static HRESULT WINAPI no_surface(device_iface *,UINT,UINT,unsigned,unsigned,void **);

static ULONG WINAPI raster_retain(software_surface *s) { return ++s->refs; }

static void release_update(software_surface *s)
{
    s->dev->drawing=NULL;
    IDXGISurface_Release(s->update);
    s->update=NULL;
}
static ULONG WINAPI raster_release(software_surface *s)
{
    ULONG refs=--s->refs;
    if (!refs) {
        if (s->update) release_update(s);
#ifndef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
        ID3D11Device_Release(s->renderer);
#endif
        drop(s->dev);
        dispose(s);
    }
    return refs;
}
static HRESULT WINAPI raster_query(software_surface *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&surface_iid)) return E_NOINTERFACE;
    *out=s;
    raster_retain(s);
    return S_OK;
}

static void copy_pixels(software_surface *s,const BYTE *bits,UINT pitch)
{
    const RECT r=s->rect;
    for (LONG y=r.top;y<r.bottom;++y) {
        const BYTE *from=bits+(y-r.top)*pitch;
        BYTE *to=s->pixels+((UINT)y*s->width+r.left)*4;
        if (s->rgba) {
            /* The composition wire format is always BGRA. */
            for (LONG x=r.left;x<r.right;++x,from+=4,to+=4) {
                to[0]=from[2]; to[1]=from[1]; to[2]=from[0]; to[3]=from[3];
            }
        } else {
            for (UINT i=0;i<(UINT)(r.right-r.left)*4;++i) to[i]=from[i];
        }
    }
}
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
#include "dcomp-software-test.inc"
#else
#include "dcomp-d3d11.inc"
#endif

static HRESULT WINAPI raster_begin(software_surface *s,const RECT *rect,REFIID iid,void **out,POINT *offset)
{
    if (!out || !offset) return E_POINTER;
    *out=NULL;
    BOOL supported=same_iid(iid,&IID_IDXGISurface);
#ifndef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
    supported|=same_iid(iid,&IID_ID3D11Texture2D);
#endif
    if (!supported) return E_NOINTERFACE;
    if (s->dev->drawing) return SURFACE_IN_DRAW;
    RECT r=rect ? *rect : (RECT){0,0,s->width,s->height};
    if (r.left<0 || r.top<0 || r.right<=r.left || r.bottom<=r.top ||
        (UINT)r.right>s->width || (UINT)r.bottom>s->height) return E_INVALIDARG;
    if (!s->initialized && (r.left || r.top || (UINT)r.right!=s->width || (UINT)r.bottom!=s->height))
        return E_INVALIDARG;
    HRESULT hr=allocate_update(s,r);
    if (FAILED(hr)) return hr;
    hr=IDXGISurface_QueryInterface(s->update,iid,out);
    if (FAILED(hr)) {
        release_update(s);
        return hr;
    }
    s->rect=r;
    s->dev->drawing=s;
    *offset=(POINT){0,0}; /* Dedicated dirty-rectangle texture, not an atlas. */
    return S_OK;
}
static HRESULT WINAPI raster_end(software_surface *s)
{
    if (!s->update) return SURFACE_NOT_IN_DRAW;
    HRESULT hr=read_update(s);
    if (FAILED(hr)) return hr;
    release_update(s);
    s->initialized=TRUE;
    return S_OK;
}
static HRESULT WINAPI raster_suspend(software_surface *s) { return E_NOTIMPL; }
static HRESULT WINAPI raster_scroll(software_surface *s,const RECT *scroll,const RECT *clip,int x,int y)
{
    return E_NOTIMPL;
}
static const void *const raster_vt[]={
    raster_query,raster_retain,raster_release,raster_begin,raster_end,raster_suspend,raster_suspend,raster_scroll
};
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
static HRESULT WINAPI create_raster_surface(device_iface *iface,UINT width,UINT height,
                                             unsigned format,unsigned alpha,void **out)
{
    if (!iface->owner->renderer) return no_surface(iface,width,height,format,alpha,out);
    device *owner=iface->owner;
    const UINT limit=DCOMP_RASTER_MAX_EDGE;
    const BOOL rgba=FALSE;
#else
static HRESULT WINAPI create_raster_surface(surface_factory *factory,UINT width,UINT height,
                                             unsigned format,unsigned alpha,void **out)
{
    device *owner=factory->dev;
    const UINT limit=DCOMP_INLINE_RASTER_MAX_EDGE;
    const BOOL rgba=format==DXGI_FORMAT_R8G8B8A8_UNORM;
#endif
    if (!out) return E_POINTER;
    *out=NULL;
    if (!width || !height) return E_INVALIDARG;
    if (width>limit || height>limit || (!rgba && format!=DXGI_FORMAT_B8G8R8A8_UNORM) ||
        (alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED && alpha!=DXGI_ALPHA_MODE_IGNORE &&
         alpha!=DXGI_ALPHA_MODE_UNSPECIFIED)) return E_NOTIMPL;
    software_surface *s=allocate(sizeof(*s)+(SIZE_T)width*height*4);
    if (!s) return E_OUTOFMEMORY;
    s->vt=raster_vt;
    s->refs=1;
    s->dev=owner;
#ifndef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
    s->renderer=factory->renderer;
    ID3D11Device_AddRef(s->renderer);
#endif
    s->rgba=rgba;
    s->width=width;
    s->height=height;
    s->opaque=alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED;
    retain(s->dev);
    *out=s;
    return S_OK;
}
static unsigned raster_records(const software_surface *s)
{
    return s && s->initialized ? 1+(s->width*s->height*4+15)/16 : 0;
}
static unsigned write_raster_records(const software_surface *s,struct layer *out)
{
    const unsigned count=raster_records(s);
    if (!count) return 0;
    *out=(struct layer){s->width,s->height,s->opaque,DCOMP_SOURCE_RASTER};
    BYTE *payload=(BYTE *)(out+1);
    for (unsigned i=0;i<s->width*s->height*4;++i) payload[i]=s->pixels[i];
    return count;
}
