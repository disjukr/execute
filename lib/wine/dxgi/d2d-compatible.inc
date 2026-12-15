/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The bitmap target adds GetBitmap where a device context adds CreateBitmap.
 * Give it its own vtable and delegate to the same context and refcount. */
static const ID2D1BitmapRenderTargetVtbl compatible_vt;
static ID2D1RenderTarget *compatible_target(void *iface)
{
    return impl_from_ID2D1BitmapRenderTarget(iface)->dxgi_target;
}
static HRESULT WINAPI compatible_query(IUnknown *i,REFIID id,void **out)
{ return query((IUnknown *)compatible_target(i),id,out); }
static ULONG WINAPI compatible_retain(IUnknown *i)
{ return retain((IUnknown *)compatible_target(i)); }
static ULONG WINAPI compatible_release(IUnknown *i)
{ return release((IUnknown *)compatible_target(i)); }
static void WINAPI compatible_factory(ID2D1Resource *i,ID2D1Factory **out)
{ context_factory((ID2D1Resource *)compatible_target(i),out); }

static UINT32 WINAPI context_limit(ID2D1RenderTarget *i) { return 2048; }
static D2D1_SIZE_U WINAPI context_pixels(ID2D1RenderTarget *i)
{
    struct context *c=(void *)i;
    if (c->target) return target_size((ID2D1Bitmap *)c->target);
    DXGI_SURFACE_DESC desc;
    if (c->surface && SUCCEEDED(IDXGISurface_GetDesc(c->surface,&desc)))
        return (D2D1_SIZE_U){desc.Width,desc.Height};
    return (D2D1_SIZE_U){c->bounds.right-c->bounds.left,c->bounds.bottom-c->bounds.top};
}
static D2D1_SIZE_F WINAPI context_size(ID2D1RenderTarget *i)
{
    D2D1_SIZE_U size=context_pixels(i);
    FLOAT x,y;
    get_dpi(i,&x,&y);
    return (D2D1_SIZE_F){size.width*96/x,size.height*96/y};
}
static D2D1_PIXEL_FORMAT WINAPI context_format(ID2D1RenderTarget *i)
{
    struct context *c=(void *)i;
    if (c->target) return target_format((ID2D1Bitmap *)c->target);
    return (D2D1_PIXEL_FORMAT){DXGI_FORMAT_B8G8R8A8_UNORM,
        c->dc_alpha ? c->dc_alpha : D2D1_ALPHA_MODE_PREMULTIPLIED};
}

static HRESULT target_texture(struct context *parent,D2D1_SIZE_U size,DXGI_FORMAT format,IDXGISurface **surface)
{
    IDXGIDevice *dxgi=NULL;
    ID3D11Device *device=NULL;
    ID3D11Texture2D *texture=NULL;
    const D3D11_TEXTURE2D_DESC desc={size.width,size.height,1,1,format,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,0};
    if (!parent->device && !parent->surface) return D2DERR_WRONG_STATE;
    HRESULT hr=parent->device ? drawing_dxgi(parent->device,&dxgi) :
        IDXGISurface_GetDevice(parent->surface,&IID_IDXGIDevice,(void **)&dxgi);
    if (SUCCEEDED(hr)) hr=IDXGIDevice_QueryInterface(dxgi,&IID_ID3D11Device,(void **)&device);
    if (SUCCEEDED(hr)) hr=ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture);
    if (SUCCEEDED(hr)) hr=ID3D11Texture2D_QueryInterface(texture,&IID_IDXGISurface,(void **)surface);
    if (texture) ID3D11Texture2D_Release(texture);
    if (device) ID3D11Device_Release(device);
    if (dxgi) IDXGIDevice_Release(dxgi);
    return hr;
}

static HRESULT WINAPI make_compatible(ID2D1RenderTarget *i,const D2D1_SIZE_F *size,
        const D2D1_SIZE_U *pixels,const D2D1_PIXEL_FORMAT *format,D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS options,
        ID2D1BitmapRenderTarget **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct context *parent=(void *)i;
    if (options) return D2DERR_UNSUPPORTED_OPERATION;
    struct compatible_parent props={.desc.pixelFormat=context_format(i),.pixel_size=context_pixels(i)};
    get_dpi(i,&props.desc.dpiX,&props.desc.dpiY);
    if (size && (!(size->width>0) || !(size->height>0) || !isfinite(size->width) || !isfinite(size->height)))
        return E_INVALIDARG;
    if (size && !pixels && (size->width*props.desc.dpiX>96*context_limit(i) ||
        size->height*props.desc.dpiY>96*context_limit(i))) return D2DERR_EXCEEDS_MAX_BITMAP_SIZE;
    D2D1_RENDER_TARGET_PROPERTIES desc;
    D2D1_SIZE_U extent;
    compatible_description(&props,size,pixels,format,&desc,&extent);
    if (!extent.width || !extent.height || !isfinite(desc.dpiX) || !isfinite(desc.dpiY)) return E_INVALIDARG;
    if (extent.width>context_limit(i) || extent.height>context_limit(i)) return D2DERR_EXCEEDS_MAX_BITMAP_SIZE;
    if (desc.pixelFormat.format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        (desc.pixelFormat.alphaMode!=D2D1_ALPHA_MODE_PREMULTIPLIED &&
         desc.pixelFormat.alphaMode!=D2D1_ALPHA_MODE_IGNORE)) return D2DERR_UNSUPPORTED_PIXEL_FORMAT;

    IDXGISurface *surface=NULL;
    ID2D1DeviceContext *dc=NULL;
    ID2D1Bitmap1 *bitmap=NULL;
    HRESULT hr=target_texture(parent,extent,desc.pixelFormat.format,&surface);
    if (SUCCEEDED(hr)) hr=parent->device ? drawing_context(parent->device,D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&dc) :
        D2D1CreateDeviceContext(surface,NULL,&dc);
    const D2D1_BITMAP_PROPERTIES1 bitmap_desc={.pixelFormat=desc.pixelFormat,.dpiX=desc.dpiX,
        .dpiY=desc.dpiY,.bitmapOptions=D2D1_BITMAP_OPTIONS_TARGET};
    if (SUCCEEDED(hr)) hr=surface_bitmap(dc,surface,&bitmap_desc,&bitmap);
    if (SUCCEEDED(hr)) {
        struct context *c=(void *)dc;
        struct d2d_bitmap_render_target *rt=allocate(sizeof(*rt));
        if (!rt) hr=E_OUTOFMEMORY;
        else {
            c->compatible=rt;
            rt->ID2D1BitmapRenderTarget_iface.lpVtbl=&compatible_vt;
            rt->dxgi_target=(ID2D1RenderTarget *)dc;
            rt->bitmap=(ID2D1Bitmap *)bitmap;
            set_target(dc,(ID2D1Image *)bitmap);
            set_dpi(rt->dxgi_target,desc.dpiX,desc.dpiY);
            *out=&rt->ID2D1BitmapRenderTarget_iface;
        }
    }
    if (FAILED(hr)) {
        if (bitmap) IUnknown_Release((IUnknown *)bitmap);
        if (dc) release((IUnknown *)dc);
    }
    if (surface) IDXGISurface_Release(surface);
    return hr;
}
