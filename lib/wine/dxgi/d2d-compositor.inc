/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Per-context clipping supplied by DirectComposition for an atlas tile. */
static const GUID compositor_id={0x2ea67ed7,0xd42e,0x4c07,{0x9d,0xd5,0xa9,0x1e,0xa2,0x3e,0x01,0xd2}};
static struct context *compositor_owner(IUnknown *i) {return CONTAINING_RECORD(i,struct context,compositor);}
static HRESULT WINAPI compositor_query(IUnknown *i,REFIID iid,void **out)
{ return query((IUnknown *)compositor_owner(i),iid,out); }
static ULONG WINAPI compositor_add(IUnknown *i) {return retain((IUnknown *)compositor_owner(i));}
static ULONG WINAPI compositor_release(IUnknown *i) {return release((IUnknown *)compositor_owner(i));}
static HRESULT WINAPI compositor_unsupported(IUnknown *i,...) {return E_NOTIMPL;}
static void WINAPI compositor_guard(IUnknown *i,ID2D1Bitmap *b,const RECT *r)
{
    struct context *c=compositor_owner(i);
    c->guarded=r!=NULL;
    if (r) c->guard=(D2D1_RECT_F){r->left,r->top,r->right,r->bottom};
}
static void WINAPI compositor_clip(IUnknown *i,const D2D1_RECT_F *r,D2D1_ANTIALIAS_MODE mode)
{
    struct context *c=compositor_owner(i);
    c->primitive=r!=NULL;
    if (r) c->primitive_rect=*r;
}
static HRESULT WINAPI shared_atlas_bitmap(IUnknown *i,ID2D1Bitmap1 *source,
        const D2D1_BITMAP_PROPERTIES1 *props,ID2D1Bitmap1 **out)
{
    if (!source || !out) return E_INVALIDARG;
    *out=NULL;
    IDXGISurface *surface=NULL;
    HRESULT hr=source->lpVtbl->GetSurface(source,&surface);
    if (FAILED(hr)) return hr;
    ID2D1DeviceContext *ctx=&compositor_owner(i)->iface;
    hr=ctx->lpVtbl->CreateBitmapFromDxgiSurface(ctx,surface,props,out);
    IDXGISurface_Release(surface);
    return hr;
}
typedef HRESULT (WINAPI *unsupported_compositor_op)(IUnknown *,...);
static const struct {
    IUnknownVtbl base;
    unsupported_compositor_op unused[6];
    __typeof__(&compositor_guard) guard;
    __typeof__(&compositor_clip) clip;
    unsupported_compositor_op batching;
    __typeof__(&shared_atlas_bitmap) shared_bitmap;
    unsupported_compositor_op extra[8];
} compositor_vt={{compositor_query,compositor_add,compositor_release},
    {[0 ... 5]=compositor_unsupported},compositor_guard,compositor_clip,
    compositor_unsupported,shared_atlas_bitmap,{[0 ... 7]=compositor_unsupported}};
