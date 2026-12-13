/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct drawing_state {
    ID2D1DrawingStateBlock iface;
    LONG refs;
    ID2D1Factory *owner;
    D2D1_DRAWING_STATE_DESCRIPTION desc;
    IDWriteRenderingParams *params;
};
static void replace_params(IDWriteRenderingParams **out,IDWriteRenderingParams *p)
{
    if (p) IUnknown_AddRef((IUnknown *)p);
    if (*out) IUnknown_Release((IUnknown *)*out);
    *out=p;
}
static HRESULT WINAPI state_qi(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
        !equal(iid,&IID_ID2D1DrawingStateBlock)) return E_NOINTERFACE;
    *out=i;
    retain(i);
    return S_OK;
}
static ULONG WINAPI state_unref(IUnknown *i)
{
    struct drawing_state *s=(void *)i;
    ULONG n=InterlockedDecrement(&s->refs);
    if (!n) {
        replace_params(&s->params,NULL);
        IUnknown_Release((IUnknown *)s->owner);
        dispose(s);
    }
    return n;
}
static void WINAPI state_factory(ID2D1Resource *i,ID2D1Factory **out)
{ *out=((struct drawing_state *)i)->owner; IUnknown_AddRef((IUnknown *)*out); }
static void WINAPI read_state(ID2D1DrawingStateBlock *i,D2D1_DRAWING_STATE_DESCRIPTION *out)
{ *out=((struct drawing_state *)i)->desc; }
static void WINAPI write_state(ID2D1DrawingStateBlock *i,const D2D1_DRAWING_STATE_DESCRIPTION *desc)
{ ((struct drawing_state *)i)->desc=*desc; }
static void WINAPI state_set_params(ID2D1DrawingStateBlock *i,IDWriteRenderingParams *p)
{ replace_params(&((struct drawing_state *)i)->params,p); }
static void WINAPI state_get_params(ID2D1DrawingStateBlock *i,IDWriteRenderingParams **p)
{ *p=NULL;replace_params(p,((struct drawing_state *)i)->params); }
static const ID2D1DrawingStateBlockVtbl state_table={
    {{state_qi,retain,state_unref},state_factory},read_state,write_state,state_set_params,state_get_params
};
static HRESULT WINAPI make_state(ID2D1Factory *owner,const D2D1_DRAWING_STATE_DESCRIPTION *desc,
        IDWriteRenderingParams *params,ID2D1DrawingStateBlock **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct drawing_state *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    s->iface.lpVtbl=&state_table;
    s->refs=1;
    s->owner=owner;
    IUnknown_AddRef((IUnknown *)owner);
    if (desc) s->desc=*desc;
    else s->desc.transform._11=s->desc.transform._22=1;
    replace_params(&s->params,params);
    *out=&s->iface;
    return S_OK;
}
static void WINAPI save_state(ID2D1RenderTarget *i,ID2D1DrawingStateBlock *block)
{
    struct context *c=(void *)i;
    D2D1_DRAWING_STATE_DESCRIPTION desc={c->aa,c->text_mode,c->tags[0],c->tags[1],c->identity};
    block->lpVtbl->SetDescription(block,&desc);
    block->lpVtbl->SetTextRenderingParams(block,c->params);
}
static void WINAPI restore_state(ID2D1RenderTarget *i,ID2D1DrawingStateBlock *block)
{
    struct context *c=(void *)i;
    D2D1_DRAWING_STATE_DESCRIPTION desc;
    block->lpVtbl->GetDescription(block,&desc);
    replace_params(&c->params,NULL);
    block->lpVtbl->GetTextRenderingParams(block,&c->params);
    c->aa=desc.antialiasMode;
    c->text_mode=desc.textAntialiasMode;
    c->tags[0]=desc.tag1;
    c->tags[1]=desc.tag2;
    c->identity=desc.transform;
}
static void WINAPI set_transform(ID2D1RenderTarget *i,const D2D1_MATRIX_3X2_F *m) { ((struct context *)i)->identity=*m; }
static void WINAPI get_transform(ID2D1RenderTarget *i,D2D1_MATRIX_3X2_F *m) { *m=((struct context *)i)->identity; }
static void WINAPI set_tags(ID2D1RenderTarget *i,D2D1_TAG a,D2D1_TAG b)
{ struct context *c=(void *)i;c->tags[0]=a;c->tags[1]=b; }
static void WINAPI get_tags(ID2D1RenderTarget *i,D2D1_TAG *a,D2D1_TAG *b)
{ struct context *c=(void *)i;if (a) *a=c->tags[0]; if (b) *b=c->tags[1]; }
static void WINAPI set_aa(ID2D1RenderTarget *i,D2D1_ANTIALIAS_MODE mode) { ((struct context *)i)->aa=mode; }
static D2D1_ANTIALIAS_MODE WINAPI get_aa(ID2D1RenderTarget *i) { return ((struct context *)i)->aa; }
static void WINAPI set_text_params(ID2D1RenderTarget *i,IDWriteRenderingParams *p)
{ replace_params(&((struct context *)i)->params,p); }
static void WINAPI get_text_params(ID2D1RenderTarget *i,IDWriteRenderingParams **p)
{ *p=NULL;replace_params(p,((struct context *)i)->params); }
static void WINAPI set_dpi(ID2D1RenderTarget *i,FLOAT x,FLOAT y)
{
    struct context *c=(void *)i;
    if (!x && !y) x=y=96;
    if (x>0 && y>0) { c->dpi_x=x;c->dpi_y=y; }
}
static void WINAPI get_dpi(ID2D1RenderTarget *i,FLOAT *x,FLOAT *y)
{
    struct context *c=(void *)i;
    if (x) *x=c->dpi_x?c->dpi_x:96;
    if (y) *y=c->dpi_y?c->dpi_y:96;
}
static HRESULT WINAPI flush_context(ID2D1RenderTarget *i,D2D1_TAG *a,D2D1_TAG *b)
{ get_tags(i,a,b);return ((struct context *)i)->error; }

static void WINAPI context_device(ID2D1DeviceContext *i,ID2D1Device **out)
{
    if (!out) return;
    *out=((struct context *)i)->device;
    if (*out) IUnknown_AddRef((IUnknown *)*out);
}
static void WINAPI context_factory(ID2D1Resource *i,ID2D1Factory **out)
{
    struct context *c=(void *)i;
    if (!out) return;
    *out=NULL;
    if (c->device) drawing_factory((ID2D1Resource *)c->device,out);
}
static void WINAPI context_run(ID2D1DeviceContext *i,D2D1_POINT_2F point,const DWRITE_GLYPH_RUN *run,
        const DWRITE_GLYPH_RUN_DESCRIPTION *desc,ID2D1Brush *brush,DWRITE_MEASURING_MODE mode)
{
    struct context *c=(void *)i;
    if (SUCCEEDED(c->error)) c->error=glyphs(&c->renderer,brush,point.x,point.y,mode,run,desc,NULL);
}

static void WINAPI set_units(ID2D1DeviceContext *i,D2D1_UNIT_MODE mode)
{ ((struct context *)i)->units=mode; }
static D2D1_UNIT_MODE WINAPI get_units(ID2D1DeviceContext *i)
{ return ((struct context *)i)->units; }
static HRESULT WINAPI glyph_bounds(ID2D1DeviceContext *i,D2D1_POINT_2F origin,const DWRITE_GLYPH_RUN *run,
        DWRITE_MEASURING_MODE mode,D2D1_RECT_F *out)
{
    if (!out || !run) return E_INVALIDARG;
    *out=(D2D1_RECT_F){0};
    struct context *c=(void *)i;
    IDWriteFactory *f=NULL;
    HRESULT hr=DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,&IID_IDWriteFactory,(IUnknown **)&f);
    if (FAILED(hr)) return hr;
    IDWriteGlyphRunAnalysis *analysis=NULL;
    hr=IDWriteFactory_CreateGlyphRunAnalysis(f,run,1,(const DWRITE_MATRIX *)&c->identity,
            DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,mode,origin.x,origin.y,&analysis);
    IDWriteFactory_Release(f);
    if (FAILED(hr)) return hr;
    RECT r;
    hr=IDWriteGlyphRunAnalysis_GetAlphaTextureBounds(analysis,DWRITE_TEXTURE_CLEARTYPE_3x1,&r);
    if (SUCCEEDED(hr)) *out=(D2D1_RECT_F){r.left,r.top,r.right,r.bottom};
    IDWriteGlyphRunAnalysis_Release(analysis);
    return hr;
}
