/* Included only by the opt-in test PE; this is not a production renderer. */
#define SURFACE_IN_DRAW ((HRESULT)0x88980801)
#define SURFACE_NOT_IN_DRAW ((HRESULT)0x88980802)
static const IID surface_iid={0xbb8a4953,0x2c99,0x4f5a,{0x96,0xf5,0x48,0x19,2,0x7f,0xa3,0xac}};
struct software_surface {
    vtbl vt;
    ULONG refs;
    device *dev;
    UINT width,height;
    BOOL opaque, initialized;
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

static HRESULT WINAPI raster_begin(software_surface *s,const RECT *rect,REFIID iid,void **out,POINT *offset)
{
    if (!out || !offset) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&IID_IDXGISurface)) return E_NOINTERFACE;
    if (s->dev->drawing) return SURFACE_IN_DRAW;
    RECT r=rect ? *rect : (RECT){0,0,s->width,s->height};
    if (r.left<0 || r.top<0 || r.right<=r.left || r.bottom<=r.top ||
        (UINT)r.right>s->width || (UINT)r.bottom>s->height) return E_INVALIDARG;
    if (!s->initialized && (r.left || r.top || (UINT)r.right!=s->width || (UINT)r.bottom!=s->height))
        return E_INVALIDARG;
    software_resource_device *allocator;
    HRESULT hr=IDXGIDevice_QueryInterface(s->dev->renderer,&IID_ExecuteSoftwareResourceDevice,(void **)&allocator);
    if (FAILED(hr)) return hr;
    const D3D11_TEXTURE2D_DESC desc={.Width=r.right-r.left,.Height=r.bottom-r.top,.MipLevels=1,.ArraySize=1,
        .Format=DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,
        .BindFlags=D3D11_BIND_RENDER_TARGET};
    software_resource_texture *texture=NULL;
    hr=allocator->lpVtbl->CreateTexture2D(allocator,&desc,NULL,0,&texture);
    allocator->lpVtbl->Release(allocator);
    if (FAILED(hr)) return hr;
    hr=texture->lpVtbl->QueryInterface(texture,&IID_IDXGISurface,(void **)&s->update);
    texture->lpVtbl->Release(texture);
    if (FAILED(hr)) return hr;
    s->rect=r;
    s->dev->drawing=s;
    IDXGISurface_AddRef(s->update);
    *out=s->update;
    *offset=(POINT){0,0}; /* Dedicated dirty-rectangle texture, not an atlas. */
    return S_OK;
}
static HRESULT WINAPI raster_end(software_surface *s)
{
    if (!s->update) return SURFACE_NOT_IN_DRAW;
    DXGI_MAPPED_RECT source;
    HRESULT hr=IDXGISurface_Map(s->update,&source,DXGI_MAP_READ);
    if (FAILED(hr)) return hr;
    const RECT r=s->rect;
    for (LONG y=r.top;y<r.bottom;++y) {
        const BYTE *from=source.pBits+(y-r.top)*source.Pitch;
        BYTE *to=s->pixels+((UINT)y*s->width+r.left)*4;
        for (UINT i=0;i<(UINT)(r.right-r.left)*4;++i) to[i]=from[i];
    }
    IDXGISurface_Unmap(s->update);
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
static HRESULT WINAPI create_raster_surface(device_iface *iface,UINT width,UINT height,
                                             unsigned format,unsigned alpha,void **out)
{
    if (!iface->owner->renderer) return no_surface(iface,width,height,format,alpha,out);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!width || !height) return E_INVALIDARG;
    if (width>DCOMP_RASTER_MAX_EDGE || height>DCOMP_RASTER_MAX_EDGE || format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        (alpha!=DXGI_ALPHA_MODE_PREMULTIPLIED && alpha!=DXGI_ALPHA_MODE_IGNORE &&
         alpha!=DXGI_ALPHA_MODE_UNSPECIFIED)) return E_NOTIMPL;
    software_surface *s=allocate(sizeof(*s)+(SIZE_T)width*height*4);
    if (!s) return E_OUTOFMEMORY;
    s->vt=raster_vt;
    s->refs=1;
    s->dev=iface->owner;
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
