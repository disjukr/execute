/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Freeze each projected brush during sizing. A solid fill is a single white
 * coverage sample. A nine-grid retains its small tile and four insets. */
struct outline_context {
    struct projected_visual *p;
    UINT *commands,*pixels;
    struct composition_shadow_paint *shadow;
    float x,y,sx,sy;
    UINT *clip;
    UINT clip_bytes;
    float clip_matrix[6];
    const struct composition_paint *view;
};
static HRESULT WINAPI capture_clip(void *arg,const float *color,const float *matrix,const UINT *words,UINT bytes)
{
    struct outline_context *ctx=arg;
    ctx->clip=allocate(bytes);
    if (!ctx->clip) return E_OUTOFMEMORY;
    ctx->clip_bytes=bytes;
    for (UINT i=0;i<bytes/4;i++) ctx->clip[i]=words[i];
    for (UINT i=0;i<6;i+=2) {
        ctx->clip_matrix[i]=(matrix[i]+(i==4 ? ctx->x : 0))*ctx->sx;
        ctx->clip_matrix[i+1]=(matrix[i+1]+(i==4 ? ctx->y : 0))*ctx->sy;
    }
    return S_OK;
}
static HRESULT WINAPI emit_outline(void *arg,const float *color,const float *matrix,const UINT *words,UINT bytes)
{
    struct outline_context *ctx=arg;
    struct projected_visual *p=ctx->p;
    UINT slots=3+(bytes+15)/16;
    UINT clip_start=slots+1;
    if (ctx->clip_bytes) slots+=4+(ctx->clip_bytes+15)/16;
    UINT blur=!ctx->clip_bytes && ctx->shadow && ctx->shadow->sigma>0 ? 2 : 0;
    if ((*ctx->commands+=1+blur)>DCOMP_MAX_RECORDS || (*ctx->pixels+=slots)>DCOMP_MAX_PIXEL_SLOTS) return E_OUTOFMEMORY;
    struct layer *records=allocate(sizeof(*records)*(p->paint_count+slots+1+blur));
    if (!records) return E_OUTOFMEMORY;
    for (UINT i=0;i<p->paint_count;i++) records[i]=p->paint[i];
    if (p->paint) dispose(p->paint);
    p->paint=records;
    records+=p->paint_count;
    p->paint_count+=slots+1+blur;
    float tint[4],local[6];
    __builtin_memcpy(local,matrix,sizeof(local));
    local[4]+=ctx->x;
    local[5]+=ctx->y;
    if (ctx->shadow) {
        if (blur) {
            *records++=(struct layer){0,ctx->shadow->sigma,0,DCOMP_BEGIN_BLUR};
            records[slots+1]=(struct layer){0,0,0,DCOMP_END_BLUR};
        }
        __builtin_memcpy(tint,ctx->shadow->color,sizeof(tint));
        tint[3]*=color[3];
        color=tint;
        local[4]+=ctx->shadow->x;
        local[5]+=ctx->shadow->y;
    }
    if (ctx->sx && ctx->sy) for (UINT i=0;i<6;i+=2) {
        local[i]*=ctx->sx;
        local[i+1]*=ctx->sy;
    }
    matrix=local;
    records[0]=(struct layer){bytes,p->size.x,p->size.y,DCOMP_SOURCE_PATH};
    __builtin_memcpy(records+1,color,16);
    __builtin_memcpy(records+2,matrix,24);
    for (UINT i=0;i<bytes/4;i++) ((UINT *)(records+4))[i]=words[i];
    if (ctx->clip_bytes) {
        UINT *meta=(UINT *)(records+2);
        meta[6]=ctx->clip_bytes;
        if (ctx->shadow) __builtin_memcpy(meta+7,&ctx->shadow->sigma,4);
        __builtin_memcpy(records+clip_start,ctx->clip_matrix,24);
        __builtin_memcpy(records+clip_start+2,ctx->view->extent,8);
        __builtin_memcpy(records+clip_start+3,ctx->view->insets,16);
        for (UINT i=0;i<ctx->clip_bytes/4;i++) ((UINT *)(records+clip_start+4))[i]=ctx->clip[i];
    }
    return S_OK;
}
/* A visual surface can refer to an off-tree hierarchy. Walk just its
 * vector content here, without reentering a brush referring to itself. */
static HRESULT surface_outlines(visual *v,struct outline_context context,UINT depth)
{
    if (depth>=64) return E_BOUNDS;
    struct projected_visual *p=v->projection;
    if (p && (!p->visible || p->opacity<=0)) return S_OK;
    if (p && p->shapes) {
        HRESULT hr=v->dev->callbacks->outlines(p->shapes,emit_outline,&context);
        if (FAILED(hr)) return hr;
    }
    struct composition_shadow_paint shadow;
    BOOL casts=p && p->shadow && v->dev->callbacks->shadow(p->shadow,&shadow);
    for (visual *child=v->children;child;child=child->next) {
        struct outline_context next=context;
        next.x+=child->x;
        next.y+=child->y;
        if (casts && !context.shadow) {
            next.shadow=&shadow;
            HRESULT hr=surface_outlines(child,next,depth+1);
            if (FAILED(hr)) return hr;
            next.shadow=NULL;
        }
        HRESULT hr=surface_outlines(child,next,depth+1);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}
#include "dcomp-effect.inc"
static HRESULT prepare_paint(visual *v,unsigned *commands,unsigned *pixels)
{
    struct projected_visual *p=v->projection;
    v->has_animation=p->properties && v->dev->callbacks->transform(p->properties,v->animated.v);
    if (v->has_animation) {
        for (UINT j=0;j<6;j++) if (!finite_float(v->animated.v[j])) return E_INVALIDARG;
        v->animated.v[0]*=p->scale.x;
        v->animated.v[1]*=p->scale.x;
        v->animated.v[2]*=p->scale.y;
        v->animated.v[3]*=p->scale.y;
    }
    if (p->paint) { dispose(p->paint); p->paint=NULL; }
    p->paint_count=0;
    if (!p->visible || p->opacity<=0 || p->size.x<=0 || p->size.y<=0 ||
        p->size.x>DCOMP_INLINE_RASTER_MAX_EDGE || p->size.y>DCOMP_INLINE_RASTER_MAX_EDGE) return S_OK;
    if (p->is_layer && p->shadow && !p->brush) {
        struct composition_shadow_paint shadow;
        if (v->dev->callbacks->shadow(p->shadow,&shadow)) {
            for (visual *c=v->children;c;c=c->next) {
                struct projected_visual *child=c->projection;
                if (!child || !child->visible || !child->shapes) continue;
                struct outline_context context={p,commands,pixels,&shadow,c->x,c->y};
                HRESULT hr=v->dev->callbacks->outlines(child->shapes,emit_outline,&context);
                if (FAILED(hr)) return hr;
            }
        }
    }
    if (p->shapes && v->dev->callbacks->outlines) {
        struct outline_context context={p,commands,pixels};
        return v->dev->callbacks->outlines(p->shapes,emit_outline,&context);
    }
    IUnknown *brush=p->brush ? p->brush : p->background;
    if (!brush) return S_OK;
    struct composition_paint paint={0};
    if (!v->dev->callbacks->paint(brush,&paint)) return S_OK;
    UINT w=(UINT)(p->size.x+0.5f),h=(UINT)(p->size.y+0.5f),sw=1,sh=1;
    if (!w || !h) return S_OK;
    if (paint.visual) {
        visual_private *source=(void *)paint.visual;
        if (source->vt!=projected_visual_methods || source->owner->dev!=v->dev) return S_OK;
        struct outline_context context={p,commands,pixels,NULL,-paint.origin[0],-paint.origin[1],
            w/paint.extent[0],h/paint.extent[1]};
        IUnknown *clip=source->owner->projection->clip;
        if (clip) {
            context.view=&paint;
            context.sx=context.sy=1;
            HRESULT hr=v->dev->callbacks->clip_path(clip,capture_clip,&context);
            if (FAILED(hr)) return hr==E_OUTOFMEMORY ? hr : S_OK;
        }
        HRESULT hr=surface_outlines(source->owner,context,0);
        if (context.clip) dispose(context.clip);
        return hr;
    }
    browser_raster *s=(void *)paint.surface;
    if (s) {
        if (s->vt!=browser_raster_vt || !s->snapshot) return S_OK;
        if (!paint.masked && s->format!=DXGI_FORMAT_A8_UNORM) {
            if (++*commands>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
            p->paint=allocate(sizeof(struct layer));
            if (!p->paint) return E_OUTOFMEMORY;
            p->paint_count=1;
            p->paint[0]=(struct layer){s->snapshot,0,0,DCOMP_SOURCE_BROWSER_SNAPSHOT};
            return S_OK;
        }
        if (!s->backing || s->update) return S_OK;
        sw=min(w,s->width);
        sh=min(h,s->height);
    }
    UINT inset[4];
    for (UINT i=0;i<4;i++) {
        if (!(paint.insets[i]>=0 && paint.insets[i]<=DCOMP_INLINE_RASTER_MAX_EDGE)) return E_INVALIDARG;
        inset[i]=(UINT)(paint.insets[i]+0.5f);
    }
    if (inset[0]+inset[2]>=sw || inset[1]+inset[3]>=sh) return S_OK;
    UINT slots=2+(sw*sh+15)/16;
    if (++*commands>DCOMP_MAX_RECORDS || (*pixels+=slots)>DCOMP_MAX_PIXEL_SLOTS) return E_OUTOFMEMORY;
    struct layer *records=allocate(sizeof(*records)*(slots+1));
    if (!records) return E_OUTOFMEMORY;
    records[0]=(struct layer){w,h,0,DCOMP_SOURCE_COVERAGE};
    __builtin_memcpy(records+1,paint.color,16);
    UINT meta[4]={sw,sh,inset[0]|(inset[1]<<16),inset[2]|(inset[3]<<16)};
    __builtin_memcpy(records+2,meta,16);
    BYTE *dst=(BYTE *)(records+3);
    if (!s) *dst=255;
    else {
        HRESULT (WINAPI *copy)(IDXGIDevice *,IDXGISurface *,BYTE *,UINT,UINT)=
            (void *)GetProcAddress(GetModuleHandleW(L"dxgi.dll"),"ExecuteDxgiCopyCoverage");
        HRESULT hr=copy ? copy(s->renderer,s->backing,dst,sw,sh) : E_NOTIMPL;
        if (FAILED(hr)) { dispose(records); return hr; }
    }
    p->paint_count=slots+1;
    p->paint=records;
    if (paint.effect) {
        struct composition_program *program=allocate(sizeof(*program));
        if (!program) return E_OUTOFMEMORY;
        HRESULT hr=v->dev->callbacks->effect(paint.effect,program) ?
            pack_effect(p,program,w,h,pixels) : E_NOTIMPL;
        dispose(program);
        if (FAILED(hr)) {
            dispose(p->paint);
            p->paint=NULL;
            p->paint_count=0;
            --*commands;
            *pixels-=slots;
            if (hr==E_OUTOFMEMORY) return hr;
        }
    }
    return S_OK;
}
static UINT emit_paint(visual *v,struct layer *layers)
{
    struct projected_visual *p=v->projection;
    UINT count=p->paint_count;
    if (!count) return 0;
    for (UINT i=0;i<count;i++) layers[i]=p->paint[i];
    dispose(p->paint);
    p->paint=NULL;
    p->paint_count=0;
    return count;
}
