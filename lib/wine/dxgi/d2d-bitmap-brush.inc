/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct bitmap_brush {
    ID2D1BitmapBrush iface;
    LONG refs;
    struct context *owner;
    ID2D1Bitmap *bitmap;
    D2D1_BITMAP_BRUSH_PROPERTIES modes;
    D2D1_BRUSH_PROPERTIES props;
};
static HRESULT WINAPI bitmap_brush_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
        !equal(iid,&IID_ID2D1Brush) && !equal(iid,&IID_ID2D1BitmapBrush)) return E_NOINTERFACE;
    *out=i;
    IUnknown_AddRef(i);
    return S_OK;
}
static ULONG WINAPI bitmap_brush_add(IUnknown *i)
{ return InterlockedIncrement(&((struct bitmap_brush *)i)->refs); }
static ULONG WINAPI bitmap_brush_release(IUnknown *i)
{
    struct bitmap_brush *b=(void *)i;
    ULONG refs=InterlockedDecrement(&b->refs);
    if (!refs) {
        if (b->bitmap) IUnknown_Release((IUnknown *)b->bitmap);
        release((IUnknown *)b->owner);
        dispose(b);
    }
    return refs;
}
static void WINAPI bitmap_brush_factory(ID2D1Resource *i,ID2D1Factory **out)
{
    struct context *c=((struct bitmap_brush *)i)->owner;
    if (!out) return;
    *out=NULL;
    if (c->device) drawing_factory((ID2D1Resource *)c->device,out);
}
static void WINAPI bitmap_set_opacity(ID2D1Brush *b,FLOAT opacity)
{ ((struct bitmap_brush *)b)->props.opacity=opacity; }
static FLOAT WINAPI bitmap_get_opacity(ID2D1Brush *b)
{ return ((struct bitmap_brush *)b)->props.opacity; }
static void WINAPI bitmap_set_matrix(ID2D1Brush *b,const D2D1_MATRIX_3X2_F *m)
{ ((struct bitmap_brush *)b)->props.transform=*m; }
static void WINAPI bitmap_get_matrix(ID2D1Brush *b,D2D1_MATRIX_3X2_F *m)
{ *m=((struct bitmap_brush *)b)->props.transform; }
static void WINAPI set_extend_x(ID2D1BitmapBrush *i,D2D1_EXTEND_MODE mode)
{ ((struct bitmap_brush *)i)->modes.extendModeX=mode; }
static void WINAPI set_extend_y(ID2D1BitmapBrush *i,D2D1_EXTEND_MODE mode)
{ ((struct bitmap_brush *)i)->modes.extendModeY=mode; }
static void WINAPI set_filter(ID2D1BitmapBrush *i,D2D1_BITMAP_INTERPOLATION_MODE mode)
{ ((struct bitmap_brush *)i)->modes.interpolationMode=mode; }
static D2D1_EXTEND_MODE WINAPI get_extend_x(ID2D1BitmapBrush *i)
{ return ((struct bitmap_brush *)i)->modes.extendModeX; }
static D2D1_EXTEND_MODE WINAPI get_extend_y(ID2D1BitmapBrush *i)
{ return ((struct bitmap_brush *)i)->modes.extendModeY; }
static D2D1_BITMAP_INTERPOLATION_MODE WINAPI get_filter(ID2D1BitmapBrush *i)
{ return ((struct bitmap_brush *)i)->modes.interpolationMode; }
static void WINAPI set_bitmap(ID2D1BitmapBrush *i,ID2D1Bitmap *bitmap)
{
    struct bitmap_brush *b=(void *)i;
    if (bitmap) IUnknown_AddRef((IUnknown *)bitmap);
    if (b->bitmap) IUnknown_Release((IUnknown *)b->bitmap);
    b->bitmap=bitmap;
}
static void WINAPI get_bitmap(ID2D1BitmapBrush *i,ID2D1Bitmap **out)
{
    if (!out) return;
    *out=((struct bitmap_brush *)i)->bitmap;
    if (*out) IUnknown_AddRef((IUnknown *)*out);
}
static const ID2D1BitmapBrushVtbl bitmap_brush_vt={
    {{{bitmap_brush_query,bitmap_brush_add,bitmap_brush_release},bitmap_brush_factory},
        bitmap_set_opacity,bitmap_set_matrix,bitmap_get_opacity,bitmap_get_matrix},
    set_extend_x,set_extend_y,set_filter,set_bitmap,get_extend_x,get_extend_y,get_filter,get_bitmap
};
static HRESULT WINAPI make_bitmap_brush(ID2D1RenderTarget *rt,ID2D1Bitmap *image,
        const D2D1_BITMAP_BRUSH_PROPERTIES *modes,const D2D1_BRUSH_PROPERTIES *props,ID2D1BitmapBrush **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct bitmap_brush *b=allocate(sizeof(*b));
    if (!b) return E_OUTOFMEMORY;
    b->iface.lpVtbl=&bitmap_brush_vt;
    b->refs=1;
    b->owner=(struct context *)rt;
    retain((IUnknown *)rt);
    b->modes=modes ? *modes : (D2D1_BITMAP_BRUSH_PROPERTIES){.interpolationMode=D2D1_BITMAP_INTERPOLATION_MODE_LINEAR};
    b->props=props ? *props : (D2D1_BRUSH_PROPERTIES){1,{{1,0,0,1,0,0}}};
    set_bitmap(&b->iface,image);
    *out=&b->iface;
    return S_OK;
}
static void WINAPI set_blend(ID2D1DeviceContext *i,D2D1_PRIMITIVE_BLEND blend)
{ ((struct context *)i)->blend=blend; }
static D2D1_PRIMITIVE_BLEND WINAPI get_blend(ID2D1DeviceContext *i)
{ return ((struct context *)i)->blend; }
static HRESULT fill_bitmap_brush(struct context *c,ID2D1Brush *brush,const D2D1_RECT_F *rect)
{
    struct bitmap_brush *b=(void *)brush;
    struct image *image=(void *)b->bitmap;
    if (!c->drawing) return D2DERR_WRONG_STATE;
    if (!image) return S_OK;
    if (image->iface.lpVtbl!=&image_vt || (image->owner!=c && (!c->device || image->owner->device!=c->device)))
        return D2DERR_WRONG_RESOURCE_DOMAIN;
    const D2D1_MATRIX_3X2_F *m=&b->props.transform;
    if (m->_12 || m->_21 || !m->_11 || !m->_22 || b->modes.extendModeX || b->modes.extendModeY ||
        b->modes.interpolationMode>1 || c->blend>D2D1_PRIMITIVE_BLEND_COPY) return E_NOTIMPL;
    const FLOAT x=c->identity._31,y=c->identity._32;
    struct packet r={rect->left+x,rect->top+y,rect->right-rect->left,rect->bottom-rect->top};
    UINT unused=0;
    if (!clip_packet(c,&r,&unused)) return S_OK;
    const UINT w=image->size.width,h=image->size.height,n=w*h*4;
    if (n>65536-48) return E_NOTIMPL;
    struct brush_packet {FLOAT x,y,w,h;UINT sw,sh;FLOAT alpha;UINT mode;FLOAT u,v,du,dv;BYTE pixels[];};
    struct brush_packet *p=allocate(sizeof(*p)+n);
    if (!p) return E_OUTOFMEMORY;
    const FLOAT sx=m->_11*w*(c->units==D2D1_UNIT_MODE_PIXELS ? 1.0f : 96.0f/image->dpi_x);
    const FLOAT sy=m->_22*h*(c->units==D2D1_UNIT_MODE_PIXELS ? 1.0f : 96.0f/image->dpi_y);
    *p=(struct brush_packet){r.x,r.y,r.w,r.h,w,h,b->props.opacity,
        256u|b->modes.interpolationMode|(c->blend==D2D1_PRIMITIVE_BLEND_COPY ? 2u : 0u),
        (r.x-x-m->_31)/sx,(r.y-y-m->_32)/sy,r.w/sx,r.h/sy};
    memcpy(p->pixels,image->pixels,n);
    HRESULT hr=ExecuteDxgiBitmap(c->surface,p,sizeof(*p)+n);
    dispose(p);
    return hr;
}
