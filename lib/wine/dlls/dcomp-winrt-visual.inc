/* SPDX-License-Identifier: LGPL-2.1-or-later
 * A Windows.UI.Composition.Visual is another view of the retained DComp
 * visual. XAML routinely drops the original interface after this query. */
struct visual_point { float x,y; };
struct visual_vector { float x,y,z; };
struct visual_matrix4 { float m[16]; };
struct projected_visual {
    visual_private main,observer,object,metadata,object4;
    visual_private container,sprite,sprite2,collection,iterable;
    visual_private shape,partner,animations,treatment,closable,internal;
    FLOAT scale_override;
    BOOL suppress_implicit,is_layer,closed;
    IUnknown *shapes,*brush,*shadow,*background;
#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    struct layer *paint;
    UINT paint_count;
#endif
    void *comment;
    IUnknown *implicit;
    IUnknown *properties;
    struct visual_point size;
    struct visual_vector scale;
    struct visual_matrix4 matrix;
    float opacity,z;
    BOOLEAN visible;
    IUnknown *clip;
    IUnknown *listeners[16];
};
static void free_visual_comment(void *comment)
{
    if (!comment) return;
    HRESULT (WINAPI *drop)(void *)=(void *)GetProcAddress(GetModuleHandleW(L"combase.dll"),"WindowsDeleteString");
    if (drop) drop(comment);
}
static HRESULT copy_visual_comment(void *comment,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!comment) return S_OK;
    HRESULT (WINAPI *copy)(void *,void **)=(void *)GetProcAddress(GetModuleHandleW(L"combase.dll"),"WindowsDuplicateString");
    return copy ? copy(comment,out) : E_NOTIMPL;
}
static void projection_visual_dispose(struct projected_visual *p)
{
#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    if (p->paint) dispose(p->paint);
#endif
    if (p->shapes) IUnknown_Release(p->shapes);
    if (p->background) IUnknown_Release(p->background);
    if (p->shadow) IUnknown_Release(p->shadow);
    if (p->brush) IUnknown_Release(p->brush);
    free_visual_comment(p->comment);
    if (p->implicit) IUnknown_Release(p->implicit);
    if (p->properties) IUnknown_Release(p->properties);
    if (p->clip) IUnknown_Release(p->clip);
    for (unsigned i=0;i<ARRAYSIZE(p->listeners);i++)
        if (p->listeners[i]) IUnknown_Release(p->listeners[i]);
    dispose(p);
}
static float projection_opacity(const visual *v)
{
    float opacity=v->visible ? v->opacity : 0;
    if (v->effect) opacity*=v->effect->opacity;
    if (v->projection) opacity*=v->projection->visible ? v->projection->opacity : 0;
    return opacity;
}
static HRESULT WINAPI projected_observe(visual_private *self,UINT index,IUnknown *listener)
{
    struct projected_visual *p=self->owner->projection;
    if (index>=ARRAYSIZE(p->listeners)) return E_INVALIDARG;
    if (listener) IUnknown_AddRef(listener);
    IUnknown *old=p->listeners[index];
    p->listeners[index]=listener;
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT WINAPI projected_clip(visual_private *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=self->owner->projection->clip;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI projected_set_clip(visual_private *self,IUnknown *clip)
{
    struct projected_visual *p=self->owner->projection;
    if (clip) IUnknown_AddRef(clip);
    IUnknown *old=p->clip;
    p->clip=clip;
    if (!clip && old) visual_clip_object(self->owner,NULL);
    if (old) IUnknown_Release(old);
    return S_OK;
}
/* Resolve mutable clip properties once per commit. Each visual keeps
 * separate native bounds even if multiple visuals share the same insets. */
static HRESULT projection_resolve_clip(visual *v)
{
    static const IID inset_id={0x1e73e647,0x84c7,0x477a,{0xb4,0x74,0x58,0x80,0xe0,0x44,0x2e,0x15}};
    static const IID rectangle_id={0xb3e7549e,0xb4,0x5b53,{0x8b,0xe8,0x35,0x3f,0x6c,0x43,0x31,0x01}};
    static const IID transform_id={0x5893e069,0x3516,0x40e1,{0x89,0xe0,0x5b,0xa9,0x24,0x92,0x72,0x35}};
    struct projected_visual *p=v->projection;
    if (!p->clip) return S_OK;
    IUnknown *shape,*transform;
    BOOL inset=SUCCEEDED(IUnknown_QueryInterface(p->clip,&inset_id,(void **)&shape));
    BOOL geometric=!inset && FAILED(IUnknown_QueryInterface(p->clip,&rectangle_id,(void **)&shape));
    HRESULT hr;
    vtbl methods;
    typedef HRESULT (WINAPI *read_float)(IUnknown *,float *);
    typedef HRESULT (WINAPI *read_point)(IUnknown *,struct visual_point *);
    struct clip_rect bounds;
    struct visual_point radii[4]={0};
    if (geometric) {
        static const IID id={0xc840b581,0x81c9,0x4444,{0xa2,0xc1,0xcc,0xae,0xce,0x3a,0x50,0xe5}};
        static const IID rounded={0x8770c822,0x1d50,0x4b8b,{0xb0,0x13,0x7c,0x9a,0x0e,0x46,0x93,0x5f}};
        static const IID rect={0x0cd51428,0x5356,0x4246,{0xae,0xcf,0x7a,0x0b,0x76,0x97,0x54,0}};
        IUnknown *clip,*geometry=NULL;
        hr=IUnknown_QueryInterface(p->clip,&id,(void **)&clip);
        if (FAILED(hr)) return hr;
        HRESULT (WINAPI *get)(IUnknown *,IUnknown **)=(void *)((vtbl)clip->lpVtbl)[6];
        hr=get(clip,&geometry);
        IUnknown_Release(clip);
        if (FAILED(hr)) return hr;
        if (!geometry) return visual_clip_object(v,NULL);
        BOOL curved=SUCCEEDED(IUnknown_QueryInterface(geometry,&rounded,(void **)&shape));
        if (!curved) hr=IUnknown_QueryInterface(geometry,&rect,(void **)&shape);
        IUnknown_Release(geometry);
        if (FAILED(hr)) return visual_clip_object(v,NULL);
        struct visual_point origin,size,radius={0};
        vtbl table=(vtbl)shape->lpVtbl;
        if (curved) hr=((read_point)table[6])(shape,&radius);
        if (SUCCEEDED(hr)) hr=((read_point)table[curved?8:6])(shape,&origin);
        if (SUCCEEDED(hr)) hr=((read_point)table[curved?10:8])(shape,&size);
        IUnknown_Release(shape);
        if (FAILED(hr)) return hr;
        bounds=(struct clip_rect){origin.x,origin.y,origin.x+size.x,origin.y+size.y};
        for (UINT i=0;i<4;i++) {
            radii[i].x=min(radius.x,size.x/2);
            radii[i].y=min(radius.y,size.y/2);
        }
    } else {
        methods=(vtbl)shape->lpVtbl;
        hr=((read_float)methods[6])(shape,&bounds.bottom);
        if (SUCCEEDED(hr)) hr=((read_float)methods[inset?8:12])(shape,&bounds.left);
        if (SUCCEEDED(hr)) hr=((read_float)methods[inset?10:14])(shape,&bounds.right);
        if (SUCCEEDED(hr)) hr=((read_float)methods[inset?12:16])(shape,&bounds.top);
        if (!inset) {
            static const UINT corners[]={18,20,10,8};
            for (UINT i=0;i<4 && SUCCEEDED(hr);++i)
                hr=((read_point)methods[corners[i]])(shape,&radii[i]);
        }
        IUnknown_Release(shape);
        if (FAILED(hr)) return hr;
        if (inset) {
            bounds.right=p->size.x-bounds.right;
            bounds.bottom=p->size.y-bounds.bottom;
        }
    }
    if (SUCCEEDED(IUnknown_QueryInterface(p->clip,&transform_id,(void **)&transform))) {
        methods=(const void *const *)transform->lpVtbl;
        HRESULT (WINAPI *matrix)(IUnknown *,struct affine *)=(void *)methods[18];
        struct affine m;
        hr=matrix(transform,&m);
        IUnknown_Release(transform);
        if (FAILED(hr)) return hr;
        if (m.v[1]!=0 || m.v[2]!=0 || m.v[0]<0 || m.v[3]<0) return E_NOTIMPL;
        bounds.left=bounds.left*m.v[0]+m.v[4];
        bounds.right=bounds.right*m.v[0]+m.v[4];
        bounds.top=bounds.top*m.v[3]+m.v[5];
        bounds.bottom=bounds.bottom*m.v[3]+m.v[5];
        for (UINT i=0;i<4;++i) {
            radii[i].x*=m.v[0];
            radii[i].y*=m.v[3];
        }
    }
    if (inset) return visual_clip_rect(v,&bounds);
    rectangle_clip *clip;
    hr=create_rectangle_clip(&v->dev->v1,&clip);
    if (FAILED(hr)) return hr;
    clip->bounds=bounds;
    for (UINT i=0;i<4;++i) {
        clip->radii[i][0]=radii[i].x;
        clip->radii[i][1]=radii[i].y;
    }
    hr=visual_clip_object(v,clip);
    clip_release(clip);
    return hr;
}
static HRESULT visual_implicit_change(visual_private *,const WCHAR *);
static HRESULT WINAPI projected_set_offset(visual_private *self,struct visual_vector offset)
{
    if (!finite_float(offset.x) || !finite_float(offset.y) || !finite_float(offset.z)) return E_INVALIDARG;
    self->owner->x=offset.x;
    self->owner->y=offset.y;
    self->owner->projection->z=offset.z;
    return visual_implicit_change(self,L"Offset");
}
static HRESULT WINAPI projected_offset(visual_private *self,struct visual_vector *out)
{
    if (!out) return E_POINTER;
    visual *v=self->owner;
    *out=(struct visual_vector){v->x,v->y,v->projection->z};
    return S_OK;
}
static HRESULT WINAPI projected_parent(visual_private *self,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!self->owner->parent) return S_OK;
    static const IID container={0x02f6bc74,0xed20,0x4773,{0xaf,0xe6,0xd4,0x9b,0x4a,0x93,0xdb,0x32}};
    return visual_query(self->owner->parent,&container,out);
}
static HRESULT projected_transform(visual *v,struct visual_vector scale,const struct visual_matrix4 *matrix)
{
    const float *m=matrix->m;
    for (UINT i=0;i<16;i++) if (!finite_float(m[i])) return E_INVALIDARG;
    if (!finite_float(scale.z)) return E_INVALIDARG;
    struct affine a={{m[0]*scale.x,m[1]*scale.x,m[4]*scale.y,m[5]*scale.y,m[12],m[13]}};
    HRESULT hr=visual_matrix(v,&a);
    if (SUCCEEDED(hr)) {
        v->projection->scale=scale;
        v->projection->matrix=*matrix;
    }
    return hr;
}
static HRESULT WINAPI projected_set_scale(visual_private *self,struct visual_vector scale)
{ return projected_transform(self->owner,scale,&self->owner->projection->matrix); }
static HRESULT WINAPI projected_set_matrix(visual_private *self,struct visual_matrix4 matrix)
{ return projected_transform(self->owner,self->owner->projection->scale,&matrix); }
static HRESULT WINAPI projected_set_size(visual_private *self,struct visual_point size)
{
    if (!finite_float(size.x) || !finite_float(size.y)) return E_INVALIDARG;
    self->owner->projection->size=size;
    return visual_implicit_change(self,L"Size");
}
static HRESULT WINAPI projected_set_opacity(visual_private *self,float value)
{
    if (!finite_float(value)) return E_INVALIDARG;
    self->owner->projection->opacity=value<0?0:value>1?1:value;
    return visual_implicit_change(self,L"Opacity");
}
static HRESULT WINAPI projected_set_visible(visual_private *self,BOOLEAN value)
{
    self->owner->projection->visible=!!value;
    return visual_implicit_change(self,L"IsVisible");
}
static HRESULT WINAPI projected_set_border(visual_private *self,UINT mode)
{ return mode<=2 ? visual_border_mode(self->owner,mode-1) : E_INVALIDARG; }
static HRESULT WINAPI projected_border(visual_private *self,UINT *out)
{
    if (!out) return E_POINTER;
    *out=self->owner->border_mode+1;
    return S_OK;
}
#define PROJECTED_GET(field,type) static HRESULT WINAPI projected_##field(visual_private *self,type *out) \
    { if (!out) return E_POINTER; *out=self->owner->projection->field; return S_OK; }
PROJECTED_GET(visible,BOOLEAN)
PROJECTED_GET(opacity,float)
PROJECTED_GET(size,struct visual_point)
PROJECTED_GET(scale,struct visual_vector)
PROJECTED_GET(matrix,struct visual_matrix4)
#undef PROJECTED_GET
static HRESULT WINAPI projected_compositor(visual_private *self,void **out)
{
    static const IID compositor={0xb403ca50,0x7f8c,0x4e83,{0x98,0x5f,0xcc,0x45,6,0,0x36,0xd8}};
    return device_query(&self->owner->dev->v1,&compositor,out);
}
static HRESULT WINAPI projected_properties(visual_private *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct projected_visual *p=self->owner->projection;
    if (!p->properties) {
        IUnknown *compositor;
        HRESULT hr=projected_compositor(self,(void **)&compositor);
        if (FAILED(hr)) return hr;
        const void *const *methods=(const void *const *)compositor->lpVtbl;
        HRESULT (WINAPI *create)(IUnknown *,IUnknown **)=(void *)methods[18];
        hr=create(compositor,&p->properties);
        IUnknown_Release(compositor);
        if (FAILED(hr)) return hr;
    }
    IUnknown_AddRef(p->properties);
    *out=p->properties;
    return S_OK;
}
static HRESULT WINAPI projected_comment(visual_private *self,void **out)
{ return copy_visual_comment(self->owner->projection->comment,out); }
static HRESULT WINAPI projected_set_comment(visual_private *self,void *value)
{
    void *copy;
    HRESULT hr=copy_visual_comment(value,&copy);
    if (FAILED(hr)) return hr;
    free_visual_comment(self->owner->projection->comment);
    self->owner->projection->comment=copy;
    return S_OK;
}
static HRESULT WINAPI projected_implicit(visual_private *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=self->owner->projection->implicit;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI projected_set_implicit(visual_private *self,IUnknown *value)
{
    if (value) IUnknown_AddRef(value);
    IUnknown *previous=self->owner->projection->implicit;
    self->owner->projection->implicit=value;
    if (previous) IUnknown_Release(previous);
    return S_OK;
}
static const void *const projected_metadata_methods[]={
    private_query,private_addref,private_release,[3 ... 5]=not_implemented,
    projected_comment,projected_set_comment,projected_implicit,projected_set_implicit,not_implemented,not_implemented
};
static const IID object4_id={0x0bb3784c,0x346b,0x4a7c,{0x96,0x6b,0x73,0x10,0x96,0x65,0x53,0xd5}};
static HRESULT projected_binding(visual_private *self,void *name,IUnknown *animation,IUnknown **out)
{
    static const IID object_id={0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0,0x2a,0x68,0xfd,0xed}};
    IUnknown *properties,*object;
    HRESULT hr=projected_properties(self,&properties);
    if (FAILED(hr)) return hr;
    hr=IUnknown_QueryInterface(properties,out ? &object4_id : &object_id,(void **)&object);
    IUnknown_Release(properties);
    if (FAILED(hr)) return hr;
    const void *const *methods=(const void *const *)object->lpVtbl;
    typedef HRESULT (WINAPI *control_fn)(IUnknown *,void *,IUnknown **);
    typedef HRESULT (WINAPI *start_fn)(IUnknown *,void *,IUnknown *);
    typedef HRESULT (WINAPI *stop_fn)(IUnknown *,void *);
    if (out) hr=((control_fn)methods[6])(object,name,out);
    else if (animation) hr=((start_fn)methods[9])(object,name,animation);
    else hr=((stop_fn)methods[10])(object,name);
    IUnknown_Release(object);
    return hr;
}
static HRESULT WINAPI projected_start(visual_private *self,void *name,IUnknown *animation)
{ return animation ? projected_binding(self,name,animation,NULL) : E_INVALIDARG; }
static HRESULT WINAPI projected_stop(visual_private *self,void *name);
#include "dcomp-visual-animation.inc"
static HRESULT WINAPI projected_stop(visual_private *self,void *name)
{ return projected_binding(self,name,NULL,NULL); }
static HRESULT WINAPI projected_controller(visual_private *self,void *name,IUnknown **out)
{ return out ? projected_binding(self,name,NULL,out) : E_POINTER; }
static const void *const projected_object4_methods[]={
    private_query,private_addref,private_release,[3 ... 5]=not_implemented,projected_controller
};
static const void *const projected_object_methods[]={
    private_query,private_addref,private_release,[3 ... 5]=not_implemented,
    projected_compositor,not_implemented,projected_properties,projected_start,projected_stop
};
static const void *const projected_visual_methods[]={
    private_query,private_addref,private_release,[3 ... 9]=not_implemented,
    projected_border,projected_set_border,not_implemented,not_implemented,
    projected_clip,projected_set_clip,not_implemented,not_implemented,
    projected_visible,projected_set_visible,projected_offset,projected_set_offset,
    projected_opacity,projected_set_opacity,not_implemented,not_implemented,
    projected_parent,[27 ... 32]=not_implemented,projected_scale,projected_set_scale,
    projected_size,projected_set_size,projected_matrix,projected_set_matrix
};
static const void *const projected_observer_methods[]={
    private_query,private_addref,private_release,projected_observe
};
static HRESULT WINAPI projected_shapes(visual_private *self,IUnknown **out)
{
    static const IID compositor5={0x48ea31ad,0x7fcd,0x4076,{0xa7,0x9c,0x90,0xcc,0x4b,0x85,0x2c,0x9b}};
    if (!out) return E_POINTER;
    *out=NULL;
    struct projected_visual *p=self->owner->projection;
    if (!p->shapes) {
        IUnknown *factory,*container;
        HRESULT hr=device_query(&self->owner->dev->v1,&compositor5,(void **)&factory);
        if (FAILED(hr)) return hr;
        typedef HRESULT (WINAPI *get_fn)(IUnknown *,IUnknown **);
        hr=((get_fn)((const void *const *)factory->lpVtbl)[13])(factory,&container);
        IUnknown_Release(factory);
        if (FAILED(hr)) return hr;
        hr=((get_fn)((const void *const *)container->lpVtbl)[6])(container,&p->shapes);
        IUnknown_Release(container);
        if (FAILED(hr)) return hr;
    }
    IUnknown_AddRef(p->shapes);
    *out=p->shapes;
    return S_OK;
}
static const void *const projected_shape_methods[]={
    private_query,private_addref,private_release,[3 ... 5]=not_implemented,projected_shapes,not_implemented,not_implemented
};
#include "dcomp-visual-collection.inc"
static HRESULT WINAPI visual_collection(visual *v,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    visual_private *container;
    HRESULT hr=visual_query(v,&container_visual_id,(void **)&container);
    if (FAILED(hr)) return hr;
    hr=projected_children(container,out);
    private_release(container);
    return hr;
}
static HRESULT WINAPI projected_transparent(visual_private *self,BOOLEAN value)
{ return visual_transparent(self->owner,value); }
static HRESULT WINAPI projected_get_transparent(visual_private *self,BOOLEAN *value)
{
    if (!value) return E_POINTER;
    *value=self->owner->transparent;
    return S_OK;
}
static HRESULT WINAPI projected_close(visual_private *self)
{
    visual *v=self->owner;
    struct projected_visual *p=v->projection;
    if (p->closed) return S_OK;
    p->closed=TRUE;
    p->visible=FALSE;
    if (v->parent) visual_remove(v->parent,v);
    visual_clear(v);
    IUnknown **refs[]={&p->clip,&p->brush,&p->background,&p->shadow,&p->shapes,
        &p->implicit,&p->properties,&v->interaction};
    for (UINT i=0;i<ARRAYSIZE(refs);++i) {
        IUnknown *old=*refs[i];
        *refs[i]=NULL;
        if (old) IUnknown_Release(old);
    }
    return S_OK;
}
static const void *const visual_close_methods[]={private_query,private_addref,private_release,
    [3 ... 5]=not_implemented,projected_close};
static HRESULT WINAPI projected_background(visual_private *self,IUnknown *brush)
{
    struct projected_visual *p=self->owner->projection;
    if (brush) IUnknown_AddRef(brush);
    IUnknown *old=p->background;
    p->background=brush;
    if (old) IUnknown_Release(old);
    return S_OK;
}
static const void *const treatment_methods[]={private_query,private_addref,private_release,
    [3 ... 5]=not_implemented,projected_background,[7 ... 9]=not_implemented};
static const void *const projected_partner_methods[]={private_query,private_addref,private_release,
    [3 ... 9]=not_implemented,projected_get_transparent,projected_transparent,[12 ... 31]=not_implemented};
static HRESULT WINAPI projected_get_scale_override(visual_private *self,FLOAT *out)
{
    if (!out) return E_POINTER;
    *out=self->owner->projection->scale_override;
    return S_OK;
}
static HRESULT WINAPI projected_set_scale_override(visual_private *self,FLOAT scale)
{
    if (!(scale>=0 && scale<=__FLT_MAX__)) return E_INVALIDARG;
    self->owner->projection->scale_override=scale;
    return S_OK;
}
static HRESULT WINAPI projected_input_sink(visual_private *self,HANDLE *out)
{
    if (!out) return E_POINTER;
    *out=self->owner->input_sink;
    return S_OK;
}
/* IVisualInternal reads the same retained input handle as the desktop API. */
static const void *const projected_internal_methods[]={private_query,private_addref,private_release,
    [3 ... 5]=not_implemented,projected_get_scale_override,projected_set_scale_override,not_implemented,
    projected_input_sink,visual_input,not_implemented};
static HRESULT projection_visual_query(visual *v,REFIID iid,void **out)
{
    static const IID main_id={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
    static const IID inspectable_id={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    static const IID observer_id={0xfa92376b,0x164b,0x432a,{0xbf,0x53,0xc7,0xfe,0x2d,0x51,0xca,0xbc}};
    static const IID object_id={0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0,0x2a,0x68,0xfd,0xed}};
    static const IID metadata_id={0xef874ea1,0x5cff,0x4b68,{0x9e,0x30,0xa1,0x51,0x9d,8,0xba,3}};
    static const IID shape_id={0xf2bd13c3,0xba7e,0x4b0f,{0x91,0x26,0xff,0xb7,0x53,0x6b,0x81,0x76}};
    BOOL object4=same_iid(iid,&object4_id);
    static const IID partner_id={0x3b3e3dcf,0xf20f,0x4a83,{0x9b,0xf2,0x76,0x84,0xcd,0xe0,0x78,0x61}};
    static const IID animations_id={0x83112a11,0x8e47,0x4b0c,{0xa5,0x61,0x9e,0x33,0x4d,0x8f,0x88,0xe3}};
    BOOL animations=same_iid(iid,&animations_id);
    static const IID treatment_id={0x01dc794b,0x4ff5,0x4491,{0x99,0x42,0xb9,0xe7,0xb8,0x89,0x3b,0xe4}};
    static const IID close_id={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
    BOOL closable=same_iid(iid,&close_id);
    BOOL treatment=same_iid(iid,&treatment_id);
    static const IID internal_id={0x92179cc0,0xae1f,0x48bc,{0xa3,0x54,0x8f,0x7a,0x88,0x00,0xf2,0xfb}};
    BOOL internal=same_iid(iid,&internal_id);
    BOOL partner=same_iid(iid,&partner_id);
    static const IID sprite2={0x588c9664,0x997a,0x4850,{0x91,0xfe,0x53,0xcb,0x58,0xf8,0x1c,0xe9}};
    static const IID layer_id={0xaf843985,0x0444,0x4887,{0x8e,0x83,0xb4,0x0b,0x25,0x3f,0x82,0x2c}};
    static const IID layer2={0x98f9aeeb,0x6f23,0x49f1,{0x90,0xb1,0x1f,0x59,0xa1,0x4f,0xbc,0xe3}};
    BOOL layer=v->projection ? v->projection->is_layer : same_iid(iid,&execute_layer_creation_id);
    BOOL shadow=same_iid(iid,layer ? &layer2 : &sprite2);
    BOOL shape=same_iid(iid,&shape_id);
    BOOL container=same_iid(iid,&container_visual_id),sprite=layer ? same_iid(iid,&layer_id) || same_iid(iid,&execute_layer_creation_id) : same_iid(iid,&sprite_visual_id);
    BOOL metadata=same_iid(iid,&metadata_id);
    BOOL observer=same_iid(iid,&observer_id),object=same_iid(iid,&object_id);
    if (!internal && !closable && !treatment && !shadow && !animations && !partner && !object4 && !shape && !container && !sprite && !metadata && !observer && !object && !same_iid(iid,&main_id) && !same_iid(iid,&inspectable_id)) return E_NOINTERFACE;
    if (!v->projection) {
        struct projected_visual *p=allocate(sizeof(*p));
        if (!p) return E_OUTOFMEMORY;
        p->object4=(visual_private){projected_object4_methods,v};
        p->animations=(visual_private){animation_partner_methods,v};
        p->closable=(visual_private){visual_close_methods,v};
        p->treatment=(visual_private){treatment_methods,v};
        p->internal=(visual_private){projected_internal_methods,v};
        p->partner=(visual_private){projected_partner_methods,v};
        p->shape=(visual_private){projected_shape_methods,v};
        p->container=(visual_private){projected_container_methods,v};
        p->is_layer=layer;
        p->sprite2=(visual_private){projected_shadow_methods,v};
        p->sprite=(visual_private){projected_sprite_methods,v};
        p->collection=(visual_private){projected_collection_methods,v};
        p->iterable=(visual_private){projected_iterable_methods,v};
        p->main=(visual_private){projected_visual_methods,v};
        p->observer=(visual_private){projected_observer_methods,v};
        p->metadata=(visual_private){projected_metadata_methods,v};
        p->object=(visual_private){projected_object_methods,v};
        p->opacity=1;
        p->visible=TRUE;
        p->scale=(struct visual_vector){1,1,1};
        p->matrix.m[0]=p->matrix.m[5]=p->matrix.m[10]=p->matrix.m[15]=1;
        v->projection=p;
    }
    *out=internal ? &v->projection->internal : closable ? &v->projection->closable : treatment ? &v->projection->treatment : shadow ? &v->projection->sprite2 : animations ? &v->projection->animations : partner ? &v->projection->partner : object4 ? &v->projection->object4 : shape ? &v->projection->shape : container ? &v->projection->container : sprite ? &v->projection->sprite :
        metadata ? &v->projection->metadata : observer ? &v->projection->observer : object ? &v->projection->object : &v->projection->main;
    visual_addref(v);
    return S_OK;
}

#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
#include "dcomp-paint.inc"
#endif
