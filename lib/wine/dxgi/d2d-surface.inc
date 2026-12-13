/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct target_image {
    ID2D1Bitmap1 iface;
    LONG refs;
    IDXGISurface *surface;
    ID2D1Device *device;
    DXGI_SURFACE_DESC desc;
    D2D1_BITMAP_OPTIONS options;
    D2D1_ALPHA_MODE alpha;
};
static HRESULT WINAPI target_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_ID2D1Bitmap1)) return image_query(i,iid,out);
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI target_release(IUnknown *i)
{
    struct target_image *t=(void *)i;
    ULONG n=InterlockedDecrement(&t->refs);
    if (!n) {
        IDXGISurface_Release(t->surface);
        if (t->device) IUnknown_Release((IUnknown *)t->device);
        dispose(t);
    }
    return n;
}
static D2D1_SIZE_U WINAPI target_size(ID2D1Bitmap *i)
{
    struct target_image *t=(void *)i;
    return (D2D1_SIZE_U){t->desc.Width,t->desc.Height};
}
static D2D1_SIZE_F WINAPI target_logical(ID2D1Bitmap *i)
{
    D2D1_SIZE_U s=target_size(i);
    return (D2D1_SIZE_F){s.width,s.height};
}
static D2D1_PIXEL_FORMAT WINAPI target_format(ID2D1Bitmap *i)
{
    struct target_image *t=(void *)i;
    return (D2D1_PIXEL_FORMAT){t->desc.Format,t->alpha};
}
static HRESULT WINAPI target_memory(ID2D1Bitmap *i,const D2D1_RECT_U *r,const void *p,UINT pitch)
{ return E_NOTIMPL; }
static void WINAPI target_color(ID2D1Bitmap1 *i,ID2D1ColorContext **out) { if (out) *out=NULL; }
static D2D1_BITMAP_OPTIONS WINAPI target_options(ID2D1Bitmap1 *i) { return ((struct target_image *)i)->options; }
static HRESULT WINAPI target_surface(ID2D1Bitmap1 *i,IDXGISurface **out)
{
    if (!out) return E_POINTER;
    *out=((struct target_image *)i)->surface;
    IDXGISurface_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI target_map(ID2D1Bitmap1 *i,D2D1_MAP_OPTIONS opts,D2D1_MAPPED_RECT *out)
{ return E_INVALIDARG; }
static HRESULT WINAPI target_unmap(ID2D1Bitmap1 *i) {return D2DERR_WRONG_STATE;}
static const ID2D1Bitmap1Vtbl target_vt={
    {{{{target_query,retain,target_release},factory}},target_logical,target_size,target_format,dpi,
        from_image,from_target,target_memory},
    target_color,target_options,target_surface,target_map,target_unmap
};
static HRESULT WINAPI surface_bitmap(ID2D1DeviceContext *i,IDXGISurface *s,
        const D2D1_BITMAP_PROPERTIES1 *props,ID2D1Bitmap1 **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!s) return E_INVALIDARG;
    DXGI_SURFACE_DESC desc;
    HRESULT hr=IDXGISurface_GetDesc(s,&desc);
    if (FAILED(hr)) return hr;
    if ((desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM && desc.Format!=DXGI_FORMAT_A8_UNORM && desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM) || desc.SampleDesc.Count!=1 ||
        (props && props->pixelFormat.format && props->pixelFormat.format!=desc.Format))
        return D2DERR_UNSUPPORTED_PIXEL_FORMAT;
    struct target_image *t=allocate(sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    t->iface.lpVtbl=&target_vt;
    t->refs=1;
    t->desc=desc;
    t->alpha=props && props->pixelFormat.alphaMode ? props->pixelFormat.alphaMode : D2D1_ALPHA_MODE_PREMULTIPLIED;
    t->options=props ? props->bitmapOptions : D2D1_BITMAP_OPTIONS_TARGET;
    t->device=((struct context *)i)->device;
    if (t->device) IUnknown_AddRef((IUnknown *)t->device);
    t->surface=s;
    IDXGISurface_AddRef(s);
    *out=&t->iface;
    return S_OK;
}
static void WINAPI set_target(ID2D1DeviceContext *i,ID2D1Image *image)
{
    struct context *c=(void *)i;
    struct target_image *t=(void *)image;
    if (t && (t->iface.lpVtbl!=&target_vt || !(t->options&D2D1_BITMAP_OPTIONS_TARGET) || c->device!=t->device)) {
        c->error=D2DERR_WRONG_RESOURCE_DOMAIN;
        return;
    }
    if (image) { IUnknown_AddRef((IUnknown *)image); IDXGISurface_AddRef(t->surface); }
    if (c->target) IUnknown_Release((IUnknown *)c->target);
    if (c->surface) IDXGISurface_Release(c->surface);
    c->surface=t?t->surface:NULL;
    c->target=image;
}
static void WINAPI get_target(ID2D1DeviceContext *i,ID2D1Image **out)
{
    *out=((struct context *)i)->target;
    if (*out) IUnknown_AddRef((IUnknown *)*out);
}
