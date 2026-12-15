/* SPDX-License-Identifier: LGPL-2.1-or-later */
HRESULT WINAPI ExecuteDxgiSampleBitmap(IDXGISurface *,IDXGISurface *,const void *,UINT);
struct bitmap_packet {
    FLOAT x,y,width,height;
    UINT sw,sh;
    FLOAT alpha;
    UINT mode;
    FLOAT u,v,du,dv;
};
_Static_assert(sizeof(struct bitmap_packet)==48,"Direct2D bitmap descriptor");

static HRESULT emit_bitmap(struct context *c,ID2D1Bitmap *bitmap,const D2D1_RECT_F *dst,FLOAT opacity,
        UINT interpolation,const D2D1_RECT_F *source,UINT composite)
{
    if (!c->drawing || !c->surface) return D2DERR_WRONG_STATE;
    if (!bitmap) return E_INVALIDARG;
    if (interpolation>1 || (composite!=D2D1_COMPOSITE_MODE_SOURCE_OVER &&
        composite!=D2D1_COMPOSITE_MODE_BOUNDED_SOURCE_COPY && composite!=D2D1_COMPOSITE_MODE_MASK_INVERT))
        return D2DERR_UNSUPPORTED_OPERATION;
    const D2D1_MATRIX_3X2_F *m=&c->identity;
    if (m->_12 || m->_21 || m->_11<0 || m->_22<0) return D2DERR_UNSUPPORTED_OPERATION;
    const BOOL pixels=c->units==D2D1_UNIT_MODE_PIXELS;
    D2D1_SIZE_U extent;
    FLOAT sx,sy;
    struct target_image *texture=NULL;
    struct image *im=NULL;
    if ((const void *)bitmap->lpVtbl==&target_vt) {
        texture=(void *)bitmap;
        if (texture->device!=c->device) return D2DERR_WRONG_RESOURCE_DOMAIN;
        if (texture->surface==c->surface) return (HRESULT)0x88990025; /* D2DERR_BITMAP_BOUND_AS_TARGET */
        if (texture->options&D2D1_BITMAP_OPTIONS_CANNOT_DRAW)
            return (HRESULT)0x88990021; /* D2DERR_BITMAP_CANNOT_DRAW */
        extent=target_size(bitmap);
        sx=texture->dpi_x;
        sy=texture->dpi_y;
    } else {
        im=(void *)bitmap;
        if (im->iface.lpVtbl!=&image_vt || (im->owner!=c && (!c->device || im->owner->device!=c->device)))
            return D2DERR_WRONG_RESOURCE_DOMAIN;
        extent=im->size;
        sx=im->dpi_x;
        sy=im->dpi_y;
    }
    const FLOAT w=extent.width*(pixels ? 1.f : 96.f/sx),h=extent.height*(pixels ? 1.f : 96.f/sy);
    const D2D1_RECT_F src=source ? *source : (D2D1_RECT_F){0,0,w,h};
    const D2D1_RECT_F dest=dst ? *dst : (D2D1_RECT_F){0,0,src.right-src.left,src.bottom-src.top};
    const FLOAT dx=!pixels && c->dpi_x ? c->dpi_x/96 : 1,dy=!pixels && c->dpi_y ? c->dpi_y/96 : 1;
    const FLOAT x=(dest.left*m->_11+m->_31)*dx,y=(dest.top*m->_22+m->_32)*dy;
    const FLOAT dw=(dest.right-dest.left)*m->_11*dx,dh=(dest.bottom-dest.top)*m->_22*dy;
    if (dw<=0 || dh<=0 || src.right<=src.left || src.bottom<=src.top) return S_OK;
    struct packet r={x,y,dw,dh};
    UINT unused=0;
    if (!clip_packet(c,&r,&unused)) return S_OK;
    const FLOAT u=(src.right-src.left)/dw,v=(src.bottom-src.top)/dh;
    UINT mode=256u|interpolation;
    if (composite==D2D1_COMPOSITE_MODE_BOUNDED_SOURCE_COPY) mode|=2;
    if (composite==D2D1_COMPOSITE_MODE_MASK_INVERT) mode|=4;
    const struct bitmap_packet desc={r.x,r.y,r.w,r.h,extent.width,extent.height,opacity,mode,
        (src.left+(r.x-x)*u)/w,(src.top+(r.y-y)*v)/h,r.w*u/w,r.h*v/h};
    if (texture) return ExecuteDxgiSampleBitmap(c->surface,texture->surface,&desc,sizeof(desc));

    const UINT n=extent.width*extent.height*4;
    const BOOL full=mode<258 && desc.u==0 && desc.v==0 && desc.du==1 && desc.dv==1;
    const UINT header=full ? 32 : sizeof(desc);
    if (n>65536-header) return E_NOTIMPL;
    BYTE *data=allocate(header+n);
    if (!data) return E_OUTOFMEMORY;
    memcpy(data,&desc,header);
    if (full) ((struct bitmap_packet *)data)->mode=interpolation;
    memcpy(data+header,im->pixels,n);
    HRESULT hr=ExecuteDxgiBitmap(c->surface,data,header+n);
    dispose(data);
    return hr;
}
static void WINAPI draw_bitmap(ID2D1RenderTarget *rt,ID2D1Bitmap *bitmap,const D2D1_RECT_F *dst,
        FLOAT opacity,D2D1_BITMAP_INTERPOLATION_MODE mode,const D2D1_RECT_F *src)
{
    struct context *c=(void *)rt;
    if (SUCCEEDED(c->error))
        c->error=emit_bitmap(c,bitmap,dst,opacity,mode,src,c->blend==D2D1_PRIMITIVE_BLEND_COPY ?
            D2D1_COMPOSITE_MODE_BOUNDED_SOURCE_COPY : D2D1_COMPOSITE_MODE_SOURCE_OVER);
}
static void WINAPI context_bitmap(ID2D1DeviceContext *i,ID2D1Bitmap *bitmap,const D2D1_RECT_F *dst,
        FLOAT opacity,D2D1_INTERPOLATION_MODE mode,const D2D1_RECT_F *src,const D2D1_MATRIX_4X4_F *perspective)
{
    struct context *c=(void *)i;
    if (FAILED(c->error)) return;
    if (perspective) c->error=D2DERR_UNSUPPORTED_OPERATION;
    else draw_bitmap((ID2D1RenderTarget *)i,bitmap,dst,opacity,(D2D1_BITMAP_INTERPOLATION_MODE)mode,src);
}
static void WINAPI draw_image(ID2D1DeviceContext *i,ID2D1Image *image,const D2D1_POINT_2F *offset,
        const D2D1_RECT_F *src,D2D1_INTERPOLATION_MODE mode,D2D1_COMPOSITE_MODE composite)
{
    struct context *c=(void *)i;
    if (FAILED(c->error)) return;
    ID2D1Bitmap *bitmap=NULL;
    if (!image || FAILED(IUnknown_QueryInterface((IUnknown *)image,&IID_ID2D1Bitmap,(void **)&bitmap))) {
        c->error=D2DERR_UNSUPPORTED_OPERATION;
        return;
    }
    D2D1_RECT_F dst={0};
    if (offset) {
        dst.left=offset->x;
        dst.top=offset->y;
    }
    if (src) {
        dst.right=dst.left+src->right-src->left;
        dst.bottom=dst.top+src->bottom-src->top;
    } else {
        D2D1_SIZE_U size=bitmap->lpVtbl->GetPixelSize(bitmap);
        FLOAT x=96,y=96;
        if (c->units!=D2D1_UNIT_MODE_PIXELS) bitmap->lpVtbl->GetDpi(bitmap,&x,&y);
        dst.right=dst.left+size.width*96/x;
        dst.bottom=dst.top+size.height*96/y;
    }
    c->error=emit_bitmap(c,bitmap,&dst,1,mode,src,composite);
    IUnknown_Release((IUnknown *)bitmap);
}
