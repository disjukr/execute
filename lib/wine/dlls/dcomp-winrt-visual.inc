/* SPDX-License-Identifier: LGPL-2.1-or-later
 * A Windows.UI.Composition.Visual is another view of the retained DComp
 * visual. XAML routinely drops the original interface after this query. */
struct visual_point { float x,y; };
struct visual_vector { float x,y,z; };
struct visual_matrix4 { float m[16]; };
struct projected_visual {
    visual_private main,observer,object,metadata;
    visual_private container,sprite,collection,iterable;
    IUnknown *brush;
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
    float opacity=v->effect ? v->effect->opacity : 1;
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
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT WINAPI projected_set_offset(visual_private *self,struct visual_vector offset)
{
    if (!finite_float(offset.x) || !finite_float(offset.y) || !finite_float(offset.z)) return E_INVALIDARG;
    self->owner->x=offset.x;
    self->owner->y=offset.y;
    self->owner->projection->z=offset.z;
    return S_OK;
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
    return S_OK;
}
static HRESULT WINAPI projected_set_opacity(visual_private *self,float value)
{
    if (!finite_float(value)) return E_INVALIDARG;
    self->owner->projection->opacity=value<0?0:value>1?1:value;
    return S_OK;
}
static HRESULT WINAPI projected_set_visible(visual_private *self,BOOLEAN value)
{
    self->owner->projection->visible=!!value;
    return S_OK;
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
static const void *const projected_object_methods[]={
    private_query,private_addref,private_release,[3 ... 5]=not_implemented,
    projected_compositor,not_implemented,projected_properties,not_implemented,not_implemented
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
#include "dcomp-visual-collection.inc"
static HRESULT projection_visual_query(visual *v,REFIID iid,void **out)
{
    static const IID main_id={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
    static const IID inspectable_id={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    static const IID observer_id={0xfa92376b,0x164b,0x432a,{0xbf,0x53,0xc7,0xfe,0x2d,0x51,0xca,0xbc}};
    static const IID object_id={0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0,0x2a,0x68,0xfd,0xed}};
    static const IID metadata_id={0xef874ea1,0x5cff,0x4b68,{0x9e,0x30,0xa1,0x51,0x9d,8,0xba,3}};
    BOOL container=same_iid(iid,&container_visual_id),sprite=same_iid(iid,&sprite_visual_id);
    BOOL metadata=same_iid(iid,&metadata_id);
    BOOL observer=same_iid(iid,&observer_id),object=same_iid(iid,&object_id);
    if (!container && !sprite && !metadata && !observer && !object && !same_iid(iid,&main_id) && !same_iid(iid,&inspectable_id)) return E_NOINTERFACE;
    if (!v->projection) {
        struct projected_visual *p=allocate(sizeof(*p));
        if (!p) return E_OUTOFMEMORY;
        p->container=(visual_private){projected_container_methods,v};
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
    *out=container ? &v->projection->container : sprite ? &v->projection->sprite :
        metadata ? &v->projection->metadata : observer ? &v->projection->observer : object ? &v->projection->object : &v->projection->main;
    visual_addref(v);
    return S_OK;
}
