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
        m->methods!=geometry_common && m->methods!=path_geometry && m->methods!=composition_path_methods)
        return NULL;
    return (void *)m->owner;
}
static HRESULT stream_shapes(struct composition_vector *items,const float *parent,UINT depth,
                              emit_outline_fn emit,void *context)
{
    static const IID interop={0x0657af73,0x53fd,0x47cf,{0x84,0xff,0xc8,0x49,0x2d,0x2a,0x80,0xa3}};
    if (items->value.primary.methods!=composition_vector_methods || depth>32) return E_INVALIDARG;
    for (UINT i=0;i<items->size;i++) {
        struct composition_shape *shape=as_shape(items->items[i]);
        if (!shape) continue;
        float *v=shape->matrix.v;
        float local[]={v[0]*shape->scale.x,v[1]*shape->scale.x,v[2]*shape->scale.y,v[3]*shape->scale.y,
            v[4]+shape->offset.x+shape->center.x*(1-shape->scale.x),
            v[5]+shape->offset.y+shape->center.y*(1-shape->scale.y)};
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
        struct composition_shape *path=geometry ? as_shape(geometry->geometry) : NULL;
        if (!path || !path->geometry || !shape->fill) continue;
        struct composition_paint paint={0};
        if (!resolve_paint((IUnknown *)shape->fill,&paint) || paint.surface) continue;
        IUnknown *source,*d2d;
        HRESULT hr=IInspectable_QueryInterface(path->geometry,&interop,(void **)&source);
        if (FAILED(hr)) continue;
        HRESULT (WINAPI *get)(IUnknown *,IUnknown **)=(void *)((const void *const *)source->lpVtbl)[3];
        hr=get(source,&d2d);
        IUnknown_Release(source);
        if (FAILED(hr) || !d2d) continue;
        struct outline_sink sink={.vt=outline_methods};
        HRESULT (WINAPI *simplify)(IUnknown *,UINT,const float *,FLOAT,struct outline_sink *)=
            (void *)((const void *const *)d2d->lpVtbl)[9];
        hr=simplify(d2d,0,NULL,0.0625f,&sink);
        IUnknown_Release(d2d);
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
