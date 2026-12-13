/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct rectangle {
    union { ID2D1RectangleGeometry plain; ID2D1RoundedRectangleGeometry rounded; } iface;
    LONG refs;
    ID2D1Factory *owner;
    D2D1_ROUNDED_RECT shape;
};
static const ID2D1RectangleGeometryVtbl rect_vt;
static const ID2D1RoundedRectangleGeometryVtbl rounded_vt;
static BOOL is_rectangle(ID2D1Geometry *g)
{ return g && (g->lpVtbl==&rect_vt.Base || g->lpVtbl==&rounded_vt.Base); }
static HRESULT WINAPI rect_query(IUnknown *i,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    REFIID specific=((ID2D1Geometry *)i)->lpVtbl==&rect_vt.Base ?
        &IID_ID2D1RectangleGeometry : &IID_ID2D1RoundedRectangleGeometry;
    if (!equal(id,&IID_IUnknown) && !equal(id,&IID_ID2D1Resource) &&
        !equal(id,&IID_ID2D1Geometry) && !equal(id,specific)) return E_NOINTERFACE;
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI rect_release(IUnknown *i)
{
    struct rectangle *r=(void *)i;
    ULONG n=InterlockedDecrement(&r->refs);
    if (!n) { IUnknown_Release((IUnknown *)r->owner);dispose(r); }
    return n;
}
static HRESULT WINAPI make_rounded(ID2D1Factory *owner,const D2D1_ROUNDED_RECT *shape,
        ID2D1RoundedRectangleGeometry **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!shape) return E_INVALIDARG;
    struct rectangle *r=allocate(sizeof(*r));
    if (!r) return E_OUTOFMEMORY;
    r->iface.rounded.lpVtbl=&rounded_vt;
    r->refs=1;
    r->owner=owner;
    r->shape=*shape;
    IUnknown_AddRef((IUnknown *)owner);
    *out=&r->iface.rounded;
    return S_OK;
}
static HRESULT WINAPI make_rectangle(ID2D1Factory *owner,const D2D1_RECT_F *rect,ID2D1RectangleGeometry **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!rect) return E_INVALIDARG;
    ID2D1RoundedRectangleGeometry *rounded;
    HRESULT hr=make_rounded(owner,&(D2D1_ROUNDED_RECT){*rect,0,0},&rounded);
    if (FAILED(hr)) return hr;
    struct rectangle *r=(void *)rounded;
    r->iface.plain.lpVtbl=&rect_vt;
    *out=&r->iface.plain;
    return S_OK;
}
static void WINAPI get_rectangle(ID2D1RectangleGeometry *i,D2D1_RECT_F *out)
{ *out=((struct rectangle *)i)->shape.rect; }
static void WINAPI get_rounded(ID2D1RoundedRectangleGeometry *i,D2D1_ROUNDED_RECT *out)
{ *out=((struct rectangle *)i)->shape; }

static HRESULT emit_rect(struct rectangle *r,D2D1_GEOMETRY_SIMPLIFICATION_OPTION mode,
        const D2D1_MATRIX_3X2_F *m,FLOAT tol,simple_sink *s,UINT depth)
{
    D2D1_RECT_F b=r->shape.rect;
    FLOAT l=b.left,t=b.top,h=b.bottom,w=b.right;
    if (l>w || t>h) return E_INVALIDARG;
    FLOAT x=min((w-l)*.5f,max(0,r->shape.radiusX)),y=min((h-t)*.5f,max(0,r->shape.radiusY));
    if (!x || !y) x=y=0;
    /* Tangent distances for quarter ellipses. */
    FLOAT u=x*.44771525f,v=y*.44771525f;
    D2D1_POINT_2F p[]={{l+x,t},{w-x,t},{w-u,t},{w,t+v},{w,t+y},
        {w,h-y},{w,h-v},{w-u,h},{w-x,h},{l+x,h},{l+u,h},{l,h-v},{l,h-y},
        {l,t+y},{l,t+v},{l+u,t},{l+x,t}};
    for (UINT j=0;j<17;j++) p[j]=path_transform(p[j],m);
    if (!depth) s->lpVtbl->SetFillMode(s,D2D1_FILL_MODE_ALTERNATE);
    s->lpVtbl->BeginFigure(s,p[0],D2D1_FIGURE_BEGIN_FILLED);
    for (UINT j=1;j<17;j+=4) {
        s->lpVtbl->AddLines(s,&p[j],1);
        if (!x) continue;
        if (mode==D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES)
            path_flatten(s,p[j],p[j+1],p[j+2],p[j+3],tol*tol,0);
        else {
            D2D1_BEZIER_SEGMENT curve={p[j+1],p[j+2],p[j+3]};
            s->lpVtbl->AddBeziers(s,&curve,1);
        }
    }
    s->lpVtbl->EndFigure(s,D2D1_FIGURE_END_CLOSED);
    return S_OK;
}
static HRESULT WINAPI rect_combine(ID2D1Geometry *i,ID2D1Geometry *other,D2D1_COMBINE_MODE mode,
        const D2D1_MATRIX_3X2_F *m,FLOAT tolerance,simple_sink *s)
{
    if (!other || !s) return E_INVALIDARG;
    if (mode!=D2D1_COMBINE_MODE_EXCLUDE || m || !is_rectangle(other) || i->lpVtbl!=&rect_vt.Base)
        return E_NOTIMPL;
    /* For a contained hole the even-odd fill is exactly A minus B. */
    D2D1_RECT_F a=((struct rectangle *)i)->shape.rect,b=((struct rectangle *)other)->shape.rect;
    if (b.left<a.left || b.top<a.top || b.right>a.right || b.bottom>a.bottom) return E_NOTIMPL;
    s->lpVtbl->SetFillMode(s,D2D1_FILL_MODE_ALTERNATE);
    HRESULT hr=emit_rect((void *)i,0,NULL,tolerance,s,1);
    return FAILED(hr)?hr:emit_rect((void *)other,0,NULL,tolerance,s,1);
}
