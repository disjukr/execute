/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Stream ID2D1Geometry::Simplify into the line/cubic path format used by
 * the browser composition renderer. Each command starts with two words. */
struct outline_sink {
    const void *const *vt;
    UINT used,capacity;
    UINT *words;
    HRESULT error;
};
static void outline_append(struct outline_sink *s,UINT op,const composition_point *points,UINT count)
{
    if (FAILED(s->error)) return;
    UINT end=s->used+2+count*2;
    if (end>s->capacity) {
        if (end>16384) { s->error=E_BOUNDS; return; }
        UINT capacity=s->capacity ? s->capacity*2 : 64;
        UINT *words=string_alloc(capacity*sizeof(UINT));
        if (!words) { s->error=E_OUTOFMEMORY; return; }
        for (UINT i=0;i<s->used;i++) words[i]=s->words[i];
        if (s->words) string_free(s->words);
        s->words=words;
        s->capacity=capacity;
    }
    s->words[s->used++]=op;
    s->words[s->used++]=0;
    for (UINT i=0;i<count;i++) {
        __builtin_memcpy(s->words+s->used,points+i,8);
        s->used+=2;
    }
}
static void WINAPI outline_flags(struct outline_sink *s,UINT mode) {}
static void WINAPI outline_begin(struct outline_sink *s,composition_point p,UINT flags)
{ outline_append(s,0,&p,1); }
static void WINAPI outline_lines(struct outline_sink *s,const composition_point *points,UINT count)
{ for (UINT i=0;i<count;i++) outline_append(s,2,points+i,1); }
static void WINAPI outline_cubics(struct outline_sink *s,const composition_point *points,UINT count)
{ for (UINT i=0;i<count;i++) outline_append(s,5,points+i*3,3); }
static void WINAPI outline_end(struct outline_sink *s,UINT closed)
{ outline_append(s,closed ? 0x10001 : 1,NULL,0); }
static HRESULT WINAPI outline_close(struct outline_sink *s) { return s->error; }
static const void *const outline_methods[]={NULL,NULL,NULL,outline_flags,outline_flags,outline_begin,
    outline_lines,outline_cubics,outline_end,outline_close};
static struct composition_shape *as_shape(IInspectable *item)
{
    if (!item) return NULL;
    composition_member *m=(void *)item;
    if (m->methods!=shape_common && m->methods!=sprite_shape && m->methods!=container_shape &&
        m->methods!=rect_geometry && m->methods!=rounded_geometry &&
        m->methods!=geometry_common && m->methods!=path_geometry && m->methods!=composition_path_methods)
        return NULL;
    return (void *)m->owner;
}
static void outline_rectangle(struct outline_sink *sink,const struct composition_shape *g)
{
    float l=g->offset.x,t=g->offset.y,w=g->size.x,h=g->size.y;
    if (!(w>0 && h>0)) return;
    float r=l+w,b=t+h,x=g->radius.x,y=g->radius.y;
    if (x>w/2) x=w/2;
    if (y>h/2) y=h/2;
    if (!(x>0 && y>0)) x=y=0;
    /* Cubic approximation of each quarter ellipse. */
    float dx=x*0.55228475f,dy=y*0.55228475f;
    composition_point sides[]={{r-x,t},{r,b-y},{l+x,b},{l,t+y}};
    composition_point arcs[]={
        {r-x+dx,t},{r,t+y-dy},{r,t+y},
        {r,b-y+dy},{r-x+dx,b},{r-x,b},
        {l+x-dx,b},{l,b-y+dy},{l,b-y},
        {l,t+y-dy},{l+x-dx,t},{l+x,t}};
    outline_begin(sink,(composition_point){l+x,t},0);
    for (UINT i=0;i<4;i++) {
        outline_lines(sink,sides+i,1);
        if (x) outline_cubics(sink,arcs+3*i,1);
    }
    outline_end(sink,TRUE);
}
static HRESULT outline_geometry(struct outline_sink *sink,struct composition_shape *geometry)
{
    static const IID interop={0x0657af73,0x53fd,0x47cf,{0x84,0xff,0xc8,0x49,0x2d,0x2a,0x80,0xa3}};
    if (!geometry) return E_NOTIMPL;
    if (geometry->value.primary.methods==rect_geometry || geometry->value.primary.methods==rounded_geometry) {
        outline_rectangle(sink,geometry);
        return sink->error;
    }
    struct composition_shape *path=as_shape(geometry->geometry);
    if (!path || !path->geometry) return E_NOTIMPL;
    IUnknown *source,*d2d;
    HRESULT hr=IInspectable_QueryInterface(path->geometry,&interop,(void **)&source);
    if (FAILED(hr)) return hr;
    HRESULT (WINAPI *get)(IUnknown *,IUnknown **)=(void *)((const void *const *)source->lpVtbl)[3];
    hr=get(source,&d2d);
    IUnknown_Release(source);
    if (FAILED(hr) || !d2d) return E_NOTIMPL;
    HRESULT (WINAPI *simplify)(IUnknown *,UINT,const float *,FLOAT,struct outline_sink *)=
        (void *)((const void *const *)d2d->lpVtbl)[9];
    hr=simplify(d2d,0,NULL,0.0625f,sink);
    IUnknown_Release(d2d);
    return hr;
}
static HRESULT WINAPI resolve_clip_path(IUnknown *value,emit_outline_fn emit,void *context)
{
    composition_member *part=(void *)value;
    if (part->methods!=clip_marker_methods && part->methods!=geometric_methods) return E_NOTIMPL;
    struct winrt_clip *clip=(void *)part->owner;
    if (clip->state.value.primary.methods!=geometric_methods) return E_NOTIMPL;
    struct outline_sink sink={.vt=outline_methods};
    HRESULT hr=outline_geometry(&sink,as_shape(clip->geometry));
    if (SUCCEEDED(hr)) hr=sink.error;
    if (SUCCEEDED(hr) && sink.used) hr=emit(context,NULL,clip->matrix.v,sink.words,sink.used*4);
    if (sink.words) string_free(sink.words);
    return hr;
}
static HRESULT stream_shapes(struct composition_vector *items,const float *parent,UINT depth,
                              emit_outline_fn emit,void *context)
{
    if (items->value.primary.methods!=composition_vector_methods || depth>32) return E_INVALIDARG;
    for (UINT i=0;i<items->size;i++) {
        struct composition_shape *shape=as_shape(items->items[i]);
        if (!shape) continue;
        float *v=shape->matrix.v;
        composition_point offset=shape->offset,scale=shape->scale,center=shape->center;
        struct composition_properties *props=(void *)shape->properties;
        for (struct animation_binding *b=props ? props->bindings : NULL;b;b=b->next) {
            if (expression_key(L"Offset",b->key)) offset=sample_vector2(b->controller,offset);
            else if (expression_key(L"Scale",b->key)) scale=sample_vector2(b->controller,scale);
            else if (expression_key(L"CenterPoint",b->key)) center=sample_vector2(b->controller,center);
        }
        float local[]={v[0]*scale.x,v[1]*scale.x,v[2]*scale.y,v[3]*scale.y,
            v[4]+offset.x+center.x*(1-scale.x),v[5]+offset.y+center.y*(1-scale.y)};
        float matrix[6];
        for (UINT j=0;j<6;j+=2) {
            matrix[j]=local[j]*parent[0]+local[j+1]*parent[2]+(j==4?parent[4]:0);
            matrix[j+1]=local[j]*parent[1]+local[j+1]*parent[3]+(j==4?parent[5]:0);
        }
        if (shape->children) {
            HRESULT hr=stream_shapes((void *)shape->children,matrix,depth+1,emit,context);
            if (FAILED(hr)) return hr;
        }
        struct composition_shape *geometry=as_shape(shape->geometry);
        if (!geometry || !shape->fill) continue;
        struct composition_paint paint={0};
        if (!resolve_paint((IUnknown *)shape->fill,&paint) || paint.surface || paint.visual) continue;
        struct outline_sink sink={.vt=outline_methods};
        HRESULT hr=outline_geometry(&sink,geometry);
        if (SUCCEEDED(hr) && SUCCEEDED(sink.error) && sink.used)
            hr=emit(context,paint.color,matrix,sink.words,sink.used*4);
        if (sink.words) string_free(sink.words);
        if (FAILED(hr) && hr!=E_NOTIMPL) return hr;
    }
    return S_OK;
}
static HRESULT WINAPI resolve_outlines(IUnknown *items,emit_outline_fn emit,void *context)
{
    const float identity[]={1,0,0,1,0,0};
    return stream_shapes((void *)items,identity,0,emit,context);
}
