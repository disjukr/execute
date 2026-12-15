/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Direct2D preview on a browser-owned DXGI render target.
 * Text layout is extracted from pinned Wine dlls/d2d1/device.c at build time.
 */
#define COBJMACROS
#define INITGUID
#define CONST_VTABLE
#include <windows.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <math.h>
#define TRACE(...)
#include "wine-compatible.inc"
#undef TRACE
#include <dwrite.h>
#include <d2derr.h>
#undef DrawText
typedef struct ID2D1Image ID2D1Image;

HRESULT WINAPI D2D1CreateDeviceContext(IDXGISurface *,const D2D1_CREATION_PROPERTIES *,ID2D1DeviceContext **);
HRESULT WINAPI ExecuteDxgiPaint(IDXGISurface *,const void *,UINT);
static void *allocate(SIZE_T n) {return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,n);}
static void dispose(void *p) {HeapFree(GetProcessHeap(),0,p);}
static BOOL equal(REFIID a,REFIID b)
{
    const DWORD *x=(const DWORD *)a,*y=(const DWORD *)b;
    return x[0]==y[0] && x[1]==y[1] && x[2]==y[2] && x[3]==y[3];
}
struct context {
    ID2D1DeviceContext iface;
    LONG refs;
    HDC dc;
    RECT bounds;
    D2D1_ALPHA_MODE dc_alpha;
    IDXGISurface *surface;
    ID2D1Device *device;
    ID2D1Image *target;
    struct d2d_bitmap_render_target *compatible;
    IUnknown *depth_buffer;
    IUnknown compositor;
    D2D1_TAG tags[2];
    D2D1_ANTIALIAS_MODE aa;
    IDWriteRenderingParams *params;
    FLOAT dpi_x,dpi_y;
    D2D1_UNIT_MODE units;
    D2D1_PRIMITIVE_BLEND blend;
    BOOL guarded,primitive;
    D2D1_RECT_F guard,primitive_rect;
    UINT depth;
    D2D1_RECT_F clips[16];
    IDWriteTextRenderer renderer;
    HRESULT error;
    BOOL drawing;
    D2D1_TEXT_ANTIALIAS_MODE text_mode;
    D2D1_MATRIX_3X2_F identity;
};
struct solid {
    ID2D1SolidColorBrush iface;
    LONG refs;
    struct context *owner;
    D2D1_COLOR_F color;
    FLOAT opacity;
    D2D1_MATRIX_3X2_F transform;
};
struct packet { FLOAT x,y,w,h; D2D1_COLOR_F color; BYTE mask[]; };
static const ID2D1SolidColorBrushVtbl solid_vt;
static const GUID context_ids[]={
    {0xd37f57e4,0x6908,0x459f,{0xa1,0x99,0xe7,0x2f,0x24,0xf7,0x99,0x87}},
    {0x394ea6a3,0x0c34,0x4321,{0x95,0x0b,0x6c,0xa2,0x0f,0x0b,0xe6,0xc7}},
    {0x235a7496,0x8351,0x414c,{0xbc,0xd4,0x66,0x72,0xab,0x2d,0x8e,0x00}},
    {0x8c427831,0x3d90,0x4476,{0xb6,0x47,0xc4,0xfa,0xe3,0x49,0xe4,0xdb}}
};
static HRESULT WINAPI context_unsupported(ID2D1DeviceContext *i,...)
{  ((struct context *)i)->error=E_NOTIMPL;return E_NOTIMPL; }
struct context_table4 {
    ID2D1DeviceContextVtbl base;
    __typeof__(&context_unsupported) extension[23];
};
static const struct context_table4 context_vt;
static const ID2D1DCRenderTargetVtbl dc_vt;
static const IDWriteTextRendererVtbl renderer_vt;
#include "d2d-dc.inc"

static HRESULT WINAPI query(IUnknown *,REFIID,void **);
static ULONG WINAPI retain(IUnknown *);
static ULONG WINAPI release(IUnknown *);
#include "d2d-compositor.inc"
static HRESULT WINAPI query(IUnknown *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    BOOL brush=(const void *)iface->lpVtbl==&solid_vt;
    if ((const void *)iface->lpVtbl==&dc_vt) {
        if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
            !equal(iid,&IID_ID2D1RenderTarget) && !equal(iid,&IID_ID2D1DCRenderTarget)) return E_NOINTERFACE;
        *out=iface;
        retain(iface);
        return S_OK;
    }
    if (!brush && equal(iid,&IID_ID2D1BitmapRenderTarget) && ((struct context *)iface)->compatible) {
        *out=&((struct context *)iface)->compatible->ID2D1BitmapRenderTarget_iface;
        retain(iface);
        return S_OK;
    }
    if (!brush) for (unsigned j=0;j<4;j++) if (equal(iid,context_ids+j)) {
        *out=iface;
        retain(iface);
        return S_OK;
    }
    if (!brush && equal(iid,&compositor_id)) {
        struct context *c=(void *)iface;
        c->compositor.lpVtbl=&compositor_vt.base;
        *out=&c->compositor;
        retain(iface);
        return S_OK;
    }
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_ID2D1Resource) &&
        !(brush ? equal(iid,&IID_ID2D1Brush)||equal(iid,&IID_ID2D1SolidColorBrush) :
            equal(iid,&IID_ID2D1DeviceContext)||equal(iid,&IID_ID2D1RenderTarget))) {
        return E_NOINTERFACE;
    }
    *out=iface;
    IUnknown_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI retain(IUnknown *iface) {return InterlockedIncrement(&((struct context *)iface)->refs);}
static ULONG WINAPI release(IUnknown *iface)
{
    struct context *c=(struct context *)iface;
    ULONG n=InterlockedDecrement(&c->refs);
    if (!n) {
        if ((const void *)iface->lpVtbl==&solid_vt) release((IUnknown *)((struct solid *)iface)->owner);
        else {
            if (c->compatible) {
                IUnknown_Release((IUnknown *)c->compatible->bitmap);
                dispose(c->compatible);
            }
            if (c->surface) IDXGISurface_Release(c->surface);
            if (c->params) IUnknown_Release((IUnknown *)c->params);
            if (c->target) IUnknown_Release((IUnknown *)c->target);
            if (c->depth_buffer) IUnknown_Release(c->depth_buffer);
            if (c->device) IUnknown_Release((IUnknown *)c->device);
        }
        dispose(c);
    }
    return n;
}
static void WINAPI factory(ID2D1Resource *iface,ID2D1Factory **out) {if (out) *out=NULL;}
static void WINAPI set_opacity(ID2D1Brush *b,FLOAT opacity) {((struct solid *)b)->opacity=opacity;}
static FLOAT WINAPI get_opacity(ID2D1Brush *b) {return ((struct solid *)b)->opacity;}
static void WINAPI set_matrix(ID2D1Brush *b,const D2D1_MATRIX_3X2_F *m) {((struct solid *)b)->transform=*m;}
static void WINAPI get_matrix(ID2D1Brush *b,D2D1_MATRIX_3X2_F *m) {*m=((struct solid *)b)->transform;}
static void WINAPI set_color(ID2D1SolidColorBrush *b,const D2D1_COLOR_F *v) {((struct solid *)b)->color=*v;}
static D2D1_COLOR_F WINAPI get_color(ID2D1SolidColorBrush *b) {return ((struct solid *)b)->color;}
static const ID2D1SolidColorBrushVtbl solid_vt={
    {{{query,retain,release},factory},set_opacity,set_matrix,get_opacity,get_matrix},set_color,get_color
};
static HRESULT WINAPI create_solid(ID2D1RenderTarget *rt,const D2D1_COLOR_F *color,
        const D2D1_BRUSH_PROPERTIES *props,ID2D1SolidColorBrush **out)
{
    if (!out || !color) return E_INVALIDARG;
    *out=NULL;
    struct solid *b=allocate(sizeof(*b));
    if (!b) return E_OUTOFMEMORY;
    b->iface.lpVtbl=&solid_vt;
    b->refs=1;
    b->owner=(struct context *)rt;
    retain((IUnknown *)rt);
    b->color=*color;
    b->opacity=props ? props->opacity : 1;
    b->transform=props ? props->transform : b->owner->identity;
    *out=&b->iface;
    return S_OK;
}
static void WINAPI push_clip(ID2D1RenderTarget *rt,const D2D1_RECT_F *rect,D2D1_ANTIALIAS_MODE mode)
{
    struct context *c=(void *)rt;
    if (!rect || c->depth>=16) {c->error=E_INVALIDARG;return;}
    D2D1_RECT_F r=*rect;
    if (c->depth) {
        D2D1_RECT_F a=c->clips[c->depth-1];
        r.left=max(a.left,r.left); r.top=max(a.top,r.top);
        r.right=min(a.right,r.right); r.bottom=min(a.bottom,r.bottom);
    }
    c->clips[c->depth++]=r;
}
static void WINAPI pop_clip(ID2D1RenderTarget *rt)
{
    struct context *c=(void *)rt;
    if (c->depth) --c->depth;
    else c->error=D2DERR_POP_CALL_DID_NOT_MATCH_PUSH;
}
static BOOL clip_packet(struct context *c,struct packet *p,UINT *n)
{
    if (!c->depth && !c->guarded && !c->primitive) return TRUE;
    D2D1_RECT_F r=c->depth?c->clips[c->depth-1]:(D2D1_RECT_F){-65536,-65536,65536,65536};
    if (c->guarded) {
        r.left=max(r.left,c->guard.left);r.top=max(r.top,c->guard.top);
        r.right=min(r.right,c->guard.right);r.bottom=min(r.bottom,c->guard.bottom);
    }
    if (c->primitive) {
        r.left=max(r.left,c->primitive_rect.left);r.top=max(r.top,c->primitive_rect.top);
        r.right=min(r.right,c->primitive_rect.right);r.bottom=min(r.bottom,c->primitive_rect.bottom);
    }
    FLOAT x=max(p->x,r.left),y=max(p->y,r.top);
    FLOAT w=min(p->x+p->w,r.right)-x,h=min(p->y+p->h,r.bottom)-y;
    if (w<=0 || h<=0) return FALSE;
    if (*n) {
        UINT dx=(UINT)(x-p->x),dy=(UINT)(y-p->y),pitch=(UINT)p->w;
        w=(UINT)w; h=(UINT)h;
        if (!w || !h || !pitch || dx+w>pitch || dy+h>*n/pitch) return FALSE;
        for (UINT j=0;j<(UINT)h;j++)
            for (UINT i=0;i<(UINT)w;i++)
                p->mask[j*(UINT)w+i]=p->mask[(j+dy)*pitch+i+dx];
        *n=(UINT)w*(UINT)h;
    }
    p->x=x; p->y=y; p->w=w; p->h=h;
    return TRUE;
}
static HRESULT paint_device(struct context *c,ID2D1Brush *brush,struct packet *p,UINT n)
{
    struct solid *b=(struct solid *)brush;
    if (!c->drawing) return D2DERR_WRONG_STATE;
    if (!b || b->iface.lpVtbl!=&solid_vt ||
        (b->owner!=c && (!c->device || b->owner->device!=c->device))) return D2DERR_WRONG_RESOURCE_DOMAIN;
    if (!clip_packet(c,p,&n)) return S_OK;
    p->color=b->color;
    p->color.a*=b->opacity;
    if (c->dc) return dc_paint(c,p,n,FALSE);
    return ExecuteDxgiPaint(c->surface,p,sizeof(*p)+n);
}
static HRESULT paint(struct context *c,ID2D1Brush *brush,struct packet *p,UINT n)
{
    p->x+=c->identity._31;
    p->y+=c->identity._32;
    return paint_device(c,brush,p,n);
}
static const ID2D1BitmapBrushVtbl bitmap_brush_vt;
static HRESULT fill_bitmap_brush(struct context *,ID2D1Brush *,const D2D1_RECT_F *);
static void WINAPI fill_rect(ID2D1RenderTarget *rt,const D2D1_RECT_F *r,ID2D1Brush *brush)
{
    struct context *c=(struct context *)rt;
    if (FAILED(c->error) || r->right<=r->left || r->bottom<=r->top) return;
    if (brush && (const void *)brush->lpVtbl==&bitmap_brush_vt) {
        c->error=fill_bitmap_brush(c,brush,r);
        return;
    }
    struct packet p={r->left,r->top,r->right-r->left,r->bottom-r->top};
    c->error=paint(c,brush,&p,0);
}
static void WINAPI clear(ID2D1RenderTarget *rt,const D2D1_COLOR_F *v)
{
    struct context *c=(struct context *)rt;
    if (!c->drawing || FAILED(c->error)) return;
    if (c->dc) {
        struct packet p={0,0,(LONGLONG)c->bounds.right-c->bounds.left,(LONGLONG)c->bounds.bottom-c->bounds.top};
        if (v) p.color=*v;
        UINT n=0;
        if (clip_packet(c,&p,&n)) c->error=dc_paint(c,&p,0,TRUE);
        return;
    }
    D2D1_COLOR_F color={0};
    if (v) color=(D2D1_COLOR_F){v->r*v->a,v->g*v->a,v->b*v->a,v->a};
    if (c->depth) {
        D2D1_RECT_F r=c->clips[c->depth-1];
        if (r.right<=r.left || r.bottom<=r.top) return;
        DXGI_SURFACE_DESC desc;
        if (c->surface && r.left<=0 && r.top<=0 && SUCCEEDED(IDXGISurface_GetDesc(c->surface,&desc)) &&
            r.right>=desc.Width && r.bottom>=desc.Height) {
            c->error=ExecuteDxgiPaint(c->surface,&color,sizeof(color));
            return;
        }
        if (color.a!=1) { c->error=E_NOTIMPL;return; }
        struct packet p={r.left,r.top,r.right-r.left,r.bottom-r.top,color};
        c->error=ExecuteDxgiPaint(c->surface,&p,sizeof(p));
        return;
    }
    c->error=ExecuteDxgiPaint(c->surface,&color,sizeof(color));
}
static void WINAPI begin(ID2D1RenderTarget *rt)
{
    struct context *c=(struct context *)rt;
    /* Device contexts may bind the target after BeginDraw. */
    c->error=c->drawing ? D2DERR_WRONG_STATE : S_OK;
    if ((const void *)rt->lpVtbl==&dc_vt && !c->dc) c->error=D2DERR_WRONG_STATE;
    c->drawing=TRUE;
}
static HRESULT WINAPI end(ID2D1RenderTarget *rt,D2D1_TAG *a,D2D1_TAG *b)
{
    struct context *c=(struct context *)rt;
    if (a) *a=0;
    if (b) *b=0;
    if (!c->drawing) return D2DERR_WRONG_STATE;
    c->drawing=FALSE;
    return c->error;
}

static void WINAPI text_mode(ID2D1RenderTarget *rt,D2D1_TEXT_ANTIALIAS_MODE mode)
{
    ((struct context *)rt)->text_mode=mode;
}
static D2D1_TEXT_ANTIALIAS_MODE WINAPI get_text_mode(ID2D1RenderTarget *rt)
{
    return ((struct context *)rt)->text_mode;
}
static struct context *owner(IDWriteTextRenderer *r) {return CONTAINING_RECORD(r,struct context,renderer);}
static ULONG WINAPI renderer_retain(IDWriteTextRenderer *r) {return retain((IUnknown *)owner(r));}
static ULONG WINAPI renderer_release(IDWriteTextRenderer *r) {return release((IUnknown *)owner(r));}
static HRESULT WINAPI renderer_query(IDWriteTextRenderer *r,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal(iid,&IID_IUnknown) && !equal(iid,&IID_IDWriteTextRenderer) &&
        !equal(iid,&IID_IDWritePixelSnapping)) return E_NOINTERFACE;
    *out=r;
    renderer_retain(r);
    return S_OK;
}
static HRESULT WINAPI snapping(IDWriteTextRenderer *r,void *client,BOOL *disabled) {*disabled=FALSE;return S_OK;}
static HRESULT WINAPI matrix(IDWriteTextRenderer *r,void *client,DWRITE_MATRIX *m)
{__builtin_memcpy(m,&owner(r)->identity,sizeof(*m));return S_OK;}
static HRESULT WINAPI dip(IDWriteTextRenderer *r,void *client,FLOAT *d) {*d=1;return S_OK;}

/* Wine's D2D text renderer passes the drawing transform to DirectWrite.
 * Measure and rasterize with the same matrix. The returned pixel bounds
 * already include the baseline translation. */
static HRESULT analyze_run(struct context *c,const DWRITE_GLYPH_RUN *run,DWRITE_MEASURING_MODE mode,
                           FLOAT x,FLOAT y,IDWriteGlyphRunAnalysis **out)
{
    IDWriteFactory *f=NULL;
    HRESULT hr=DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,&IID_IDWriteFactory,(IUnknown **)&f);
    if (FAILED(hr)) return hr;
    DWRITE_MATRIX transform;
    matrix(&c->renderer,NULL,&transform);
    hr=IDWriteFactory_CreateGlyphRunAnalysis(f,run,1,&transform,DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
            mode,x,y,out);
    IDWriteFactory_Release(f);
    return hr;
}
static HRESULT WINAPI glyphs(IDWriteTextRenderer *r,void *client,FLOAT x,FLOAT y,
        DWRITE_MEASURING_MODE mode,const DWRITE_GLYPH_RUN *run,const DWRITE_GLYPH_RUN_DESCRIPTION *desc,
        IUnknown *effect)
{
    IDWriteGlyphRunAnalysis *analysis=NULL;
    HRESULT hr=analyze_run(owner(r),run,mode,x,y,&analysis);
    if (FAILED(hr)) return hr;
    RECT rect;
    const DWRITE_TEXTURE_TYPE type=DWRITE_TEXTURE_CLEARTYPE_3x1;
    hr=IDWriteGlyphRunAnalysis_GetAlphaTextureBounds(analysis,type,&rect);
    if (SUCCEEDED(hr) && rect.right>rect.left && rect.bottom>rect.top) {
        UINT w=(UINT)rect.right-rect.left,h=(UINT)rect.bottom-rect.top;
        if (w>2048 || h>2048 || w*h>65536-sizeof(struct packet)) hr=E_NOTIMPL;
        else {
            UINT count=w*h;
            struct packet *p=allocate(sizeof(*p)+3*count);
            if (!p) hr=E_OUTOFMEMORY;
            else {
                hr=IDWriteGlyphRunAnalysis_CreateAlphaTexture(analysis,type,&rect,p->mask,3*count);
                if (SUCCEEDED(hr)) {
                    p->x=rect.left; p->y=rect.top; p->w=w; p->h=h;
                    for (UINT i=0;i<count;i++)
                        p->mask[i]=(p->mask[3*i]+p->mask[3*i+1]+p->mask[3*i+2]+1)/3;
                    hr=paint_device(owner(r),client,p,count);
                }
                dispose(p);
            }
        }
    }
    IDWriteGlyphRunAnalysis_Release(analysis);
    return hr;
}
static HRESULT WINAPI underline(IDWriteTextRenderer *r,void *p,FLOAT x,FLOAT y,const DWRITE_UNDERLINE *u,IUnknown *e)
{return E_NOTIMPL;}
static HRESULT WINAPI strike(IDWriteTextRenderer *r,void *p,FLOAT x,FLOAT y,const DWRITE_STRIKETHROUGH *s,IUnknown *e)
{return E_NOTIMPL;}
static HRESULT WINAPI object(IDWriteTextRenderer *r,void *p,FLOAT x,FLOAT y,IDWriteInlineObject *o,BOOL s,BOOL rtl,IUnknown *e)
{return E_NOTIMPL;}
static const IDWriteTextRendererVtbl renderer_vt={
    renderer_query,renderer_retain,renderer_release,snapping,matrix,dip,glyphs,underline,strike,object
};
static void WINAPI draw_layout(ID2D1RenderTarget *rt,D2D1_POINT_2F point,IDWriteTextLayout *layout,
        ID2D1Brush *brush,D2D1_DRAW_TEXT_OPTIONS options)
{
    struct context *c=(struct context *)rt;
    if (FAILED(c->error)) return;
    if (options) {c->error=E_NOTIMPL;return;}
    c->error=IDWriteTextLayout_Draw(layout,brush,&c->renderer,point.x,point.y);
}
static void WINAPI draw_run(ID2D1RenderTarget *rt,D2D1_POINT_2F p,const DWRITE_GLYPH_RUN *run,
        ID2D1Brush *brush,DWRITE_MEASURING_MODE mode)
{
    struct context *c=(struct context *)rt;
    if (SUCCEEDED(c->error)) c->error=glyphs(&c->renderer,brush,p.x,p.y,mode,run,NULL,NULL);
}

#include "wine-d2d-draw.inc"
#include <math.h>
#include "wine-d2d-matrix.inc"
#define WARN(...)
#define FIXME(...)
#include "wine-stroke.inc"
static HRESULT WINAPI make_stroke1(ID2D1Factory1 *factory,const D2D1_STROKE_STYLE_PROPERTIES1 *props,
        const FLOAT *dashes,UINT count,ID2D1StrokeStyle1 **out)
{
    if (!out || !props) return E_INVALIDARG;
    *out=NULL;
    struct d2d_stroke_style *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    HRESULT hr=d2d_stroke_style_init(s,(ID2D1Factory *)factory,props,dashes,count);
    if (FAILED(hr)) dispose(s);
    else *out=&s->ID2D1StrokeStyle1_iface;
    return hr;
}
static HRESULT WINAPI make_stroke(ID2D1Factory *factory,const D2D1_STROKE_STYLE_PROPERTIES *props,
        const FLOAT *dashes,UINT count,ID2D1StrokeStyle **out)
{
    if (!props) return E_INVALIDARG;
    D2D1_STROKE_STYLE_PROPERTIES1 desc={props->startCap,props->endCap,props->dashCap,
        props->lineJoin,props->miterLimit,props->dashStyle,props->dashOffset,D2D1_STROKE_TRANSFORM_TYPE_NORMAL};
    return make_stroke1((ID2D1Factory1 *)factory,&desc,dashes,count,(ID2D1StrokeStyle1 **)out);
}
#include "d2d-bitmap.inc"
#include "d2d-factory.inc"
#include "d2d-bitmap-brush.inc"
#include "d2d-state.inc"
#include "d2d-path.inc"
#include "d2d-group.inc"
#include "d2d-simplify.inc"
#include "wine-d2d-area.inc"
#include <float.h>
#include "d2d-fill.inc"
#include "d2d-surface.inc"
#include "d2d-compatible.inc"
#include "d2d-image.inc"
#include "d2d-sprites.inc"
#include "d2d-context.inc"

HRESULT WINAPI D2D1CreateDeviceContext(IDXGISurface *surface,const D2D1_CREATION_PROPERTIES *props,
        ID2D1DeviceContext **out)
{
    if (!surface || !out) return E_INVALIDARG;
    *out=NULL;
    if (props) return E_NOTIMPL;
    DXGI_SURFACE_DESC desc;
    HRESULT hr=IDXGISurface_GetDesc(surface,&desc);
    if (FAILED(hr)) return hr;
    if (desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || desc.SampleDesc.Count!=1) return D2DERR_UNSUPPORTED_PIXEL_FORMAT;
    struct context *c=allocate(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->iface.lpVtbl=&context_vt.base;
    c->renderer.lpVtbl=&renderer_vt;
    c->surface=surface;
    c->refs=1;
    c->identity._11=c->identity._22=1;
    IDXGISurface_AddRef(surface);
    *out=&c->iface;
    return S_OK;
}
