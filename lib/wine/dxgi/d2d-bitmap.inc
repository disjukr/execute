/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct image {
    ID2D1Bitmap iface;
    LONG refs;
    struct context *owner;
    D2D1_SIZE_U size;
    D2D1_PIXEL_FORMAT format;
    FLOAT dpi_x,dpi_y;
    BYTE pixels[];
};
static const ID2D1BitmapVtbl image_vt;
static HRESULT WINAPI image_query(IUnknown *b,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
        !equal(iid,&IID_ID2D1Image) && !equal(iid,&IID_ID2D1Bitmap)) return E_NOINTERFACE;
    *out=b;
    IUnknown_AddRef(b);
    return S_OK;
}
static ULONG WINAPI image_add(IUnknown *b) {return InterlockedIncrement(&((struct image *)b)->refs);}
static ULONG WINAPI image_release(IUnknown *b)
{
    struct image *im=(struct image *)b;
    ULONG refs=InterlockedDecrement(&im->refs);
    if (!refs) {release((IUnknown *)im->owner);dispose(im);}
    return refs;
}
static D2D1_SIZE_U WINAPI dimensions(ID2D1Bitmap *b) {return ((struct image *)b)->size;}
static D2D1_SIZE_F WINAPI logical_size(ID2D1Bitmap *b)
{
    D2D1_SIZE_U size=dimensions(b);
    struct image *im=(struct image *)b;
    return (D2D1_SIZE_F){size.width*96.0f/im->dpi_x,size.height*96.0f/im->dpi_y};
}
static D2D1_PIXEL_FORMAT WINAPI image_format(ID2D1Bitmap *b) {return ((struct image *)b)->format;}
static void WINAPI dpi(ID2D1Bitmap *b,FLOAT *x,FLOAT *y) {if (x) *x=((struct image *)b)->dpi_x;if (y) *y=((struct image *)b)->dpi_y;}
static HRESULT WINAPI from_image(ID2D1Bitmap *b,const D2D1_POINT_2U *p,ID2D1Bitmap *src,const D2D1_RECT_U *r)
{return E_NOTIMPL;}
static HRESULT WINAPI from_target(ID2D1Bitmap *b,const D2D1_POINT_2U *p,ID2D1RenderTarget *src,const D2D1_RECT_U *r)
{return E_NOTIMPL;}
static HRESULT WINAPI from_memory(ID2D1Bitmap *b,const D2D1_RECT_U *rect,const void *data,UINT32 pitch)
{
    struct image *im=(struct image *)b;
    D2D1_RECT_U r=rect ? *rect : (D2D1_RECT_U){0,0,im->size.width,im->size.height};
    if (!data || r.right<=r.left || r.bottom<=r.top || r.right>im->size.width || r.bottom>im->size.height ||
        pitch<4*(r.right-r.left)) return E_INVALIDARG;
    for (UINT y=r.top;y<r.bottom;y++) {
        const BYTE *src=(const BYTE *)data+(SIZE_T)(y-r.top)*pitch;
        BYTE *dst=im->pixels+4*(y*im->size.width+r.left);
        if (im->format.format==DXGI_FORMAT_R8G8B8A8_UNORM) {
            for (UINT i=0;i<4*(r.right-r.left);i+=4) {
                dst[i]=src[i+2]; dst[i+1]=src[i+1]; dst[i+2]=src[i]; dst[i+3]=src[i+3];
            }
        } else memcpy(dst,src,4*(r.right-r.left));
    }
    return S_OK;
}
static const ID2D1BitmapVtbl image_vt={
    {{{image_query,image_add,image_release},factory}},logical_size,dimensions,image_format,dpi,
    from_image,from_target,from_memory
};
static HRESULT WINAPI create_bitmap(ID2D1RenderTarget *rt,D2D1_SIZE_U size,const void *data,UINT pitch,
        const D2D1_BITMAP_PROPERTIES *props,ID2D1Bitmap **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!props || !size.width || !size.height) return E_INVALIDARG;
    if ((props->pixelFormat.format!=DXGI_FORMAT_B8G8R8A8_UNORM && props->pixelFormat.format!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
        props->pixelFormat.alphaMode!=D2D1_ALPHA_MODE_PREMULTIPLIED) return D2DERR_UNSUPPORTED_PIXEL_FORMAT;
    if (props->dpiX<0 || props->dpiY<0 || !props->dpiX!=!props->dpiY) return E_INVALIDARG;
    if (size.width>2048 || size.height>2048 || size.width*size.height>(65536-32)/4) return E_NOTIMPL;
    struct image *im=allocate(sizeof(*im)+size.width*size.height*4);
    if (!im) return E_OUTOFMEMORY;
    im->iface.lpVtbl=&image_vt;
    im->refs=1;
    im->owner=(struct context *)rt;
    im->size=size;
    im->format=props->pixelFormat;
    im->dpi_x=props->dpiX ? props->dpiX : 96;
    im->dpi_y=props->dpiY ? props->dpiY : 96;
    if (data && FAILED(from_memory(&im->iface,NULL,data,pitch))) {dispose(im);return E_INVALIDARG;}
    retain((IUnknown *)rt);
    *out=&im->iface;
    return S_OK;
}
HRESULT WINAPI ExecuteDxgiBitmap(IDXGISurface *,const void *,UINT);
static void WINAPI draw_bitmap(ID2D1RenderTarget *rt,ID2D1Bitmap *bitmap,const D2D1_RECT_F *dst,
        FLOAT opacity,D2D1_BITMAP_INTERPOLATION_MODE mode,const D2D1_RECT_F *src)
{
    struct context *c=(struct context *)rt;
    if (FAILED(c->error)) return;
    struct image *im=(struct image *)bitmap;
    if (!c->drawing) {c->error=D2DERR_WRONG_STATE;return;}
    if (!im || im->iface.lpVtbl!=&image_vt || im->owner!=c) {c->error=D2DERR_WRONG_RESOURCE_DOMAIN;return;}
    UINT w=im->size.width,h=im->size.height;
    if (src || mode>1) {c->error=E_NOTIMPL;return;}
    struct image_packet {FLOAT x,y,width,height; UINT sw,sh; FLOAT alpha; UINT mode; BYTE pixels[];};
    const UINT n=w*h*4;
    struct image_packet *p=allocate(sizeof(*p)+n);
    if (!p) {c->error=E_OUTOFMEMORY;return;}
    p->x=dst ? dst->left : 0;
    p->y=dst ? dst->top : 0;
    p->width=dst ? dst->right-dst->left : w;
    p->height=dst ? dst->bottom-dst->top : h;
    p->sw=w;
    p->sh=h;
    p->alpha=opacity;
    p->mode=mode;
    for (UINT i=0;i<n;i++) p->pixels[i]=im->pixels[i];
    if (p->width>0 && p->height>0) c->error=ExecuteDxgiBitmap(c->surface,p,sizeof(*p)+n);
    dispose(p);
}
