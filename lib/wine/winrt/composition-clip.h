/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Composition clips retain independent transforms and bounds.
 * The DComp visual resolves inset bounds against its current size at Commit. */
struct winrt_clip {
    struct composition_properties state;
    FLOAT left,top,right,bottom,radians;
    composition_point tl,tr,br,bl,anchor,center,offset,scale;
    composition_matrix32 matrix;
    IInspectable *geometry,*viewbox;
};
#define CLIP_COMPONENT(kind,field) \
static HRESULT WINAPI winrt_clip_get_##field(composition_member *self,kind *out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct winrt_clip *)self->owner)->field; \
    return S_OK; \
} \
static HRESULT WINAPI winrt_clip_set_##field(composition_member *self,kind value) \
{ \
    ((struct winrt_clip *)self->owner)->field=value; \
    return S_OK; \
}
CLIP_COMPONENT(FLOAT,left)
CLIP_COMPONENT(FLOAT,right)
CLIP_COMPONENT(FLOAT,top)
CLIP_COMPONENT(FLOAT,bottom)
CLIP_COMPONENT(FLOAT,radians)
CLIP_COMPONENT(composition_point,tl)
CLIP_COMPONENT(composition_point,tr)
CLIP_COMPONENT(composition_point,br)
CLIP_COMPONENT(composition_point,bl)
CLIP_COMPONENT(composition_point,anchor)
CLIP_COMPONENT(composition_point,center)
CLIP_COMPONENT(composition_point,offset)
CLIP_COMPONENT(composition_point,scale)
CLIP_COMPONENT(composition_matrix32,matrix)
#undef CLIP_COMPONENT
static HRESULT WINAPI winrt_clip_get_degrees(composition_member *self,FLOAT *out)
{
    HRESULT hr=winrt_clip_get_radians(self,out);
    if (SUCCEEDED(hr)) *out*=57.295779513f;
    return hr;
}
static HRESULT WINAPI winrt_clip_set_degrees(composition_member *self,FLOAT value)
{ return winrt_clip_set_radians(self,value*0.01745329252f); }
#define CLIP_PAIR(field) winrt_clip_get_##field,winrt_clip_set_##field
static const void *const inset_methods[]={COMPOSITION_VALUE_METHODS,CLIP_PAIR(bottom),CLIP_PAIR(left),
    CLIP_PAIR(right),CLIP_PAIR(top)};
static const void *const rectangle_methods[]={COMPOSITION_VALUE_METHODS,CLIP_PAIR(bottom),CLIP_PAIR(bl),
    CLIP_PAIR(br),CLIP_PAIR(left),CLIP_PAIR(right),CLIP_PAIR(top),CLIP_PAIR(tl),CLIP_PAIR(tr)};
static const void *const clip_transform_methods[]={COMPOSITION_VALUE_METHODS,CLIP_PAIR(anchor),
    CLIP_PAIR(center),CLIP_PAIR(offset),CLIP_PAIR(radians),CLIP_PAIR(degrees),CLIP_PAIR(scale),CLIP_PAIR(matrix)};
#undef CLIP_PAIR
static const void *const clip_marker_methods[]={COMPOSITION_VALUE_METHODS};
static HRESULT new_clip(IInspectable *iface,BOOL inset,FLOAT l,FLOAT t,FLOAT r,FLOAT b,IInspectable **out)
{
    static const IID base={0x1ccd2a52,0xcfc7,0x4ace,{0x99,0x83,0x14,0x6b,0xb8,0xeb,0x6a,0x3c}};
    static const IID transform={0x5893e069,0x3516,0x40e1,{0x89,0xe0,0x5b,0xa9,0x24,0x92,0x72,0x35}};
    static const IID insets={0x1e73e647,0x84c7,0x477a,{0xb4,0x74,0x58,0x80,0xe0,0x44,0x2e,0x15}};
    static const IID rectangle={0xb3e7549e,0x00b4,0x5b53,{0x8b,0xe8,0x35,0x3f,0x6c,0x43,0x31,0x01}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    struct winrt_clip *obj=composition_new(sizeof(*obj),inset ? L"Windows.UI.Composition.InsetClip" :
        L"Windows.UI.Composition.RectangleClip",inset ? &insets : &rectangle,
        inset ? inset_methods : rectangle_methods,destroy_properties);
    if (!obj) return E_OUTOFMEMORY;
    obj->state.value.secondary=(composition_member){clip_marker_methods,&obj->state.value,&base};
    obj->state.interfaces[0]=(composition_member){clip_transform_methods,&obj->state.value,&transform};
    obj->state.value.extra=&obj->state.interfaces[0];
    obj->state.interfaces[1]=(composition_member){property_object_methods,&obj->state.value,&composition_object_id};
    obj->state.interfaces[2]=(composition_member){property_object4_methods,&obj->state.value,&composition_object4_id};
    obj->state.value.extra_count=3;
    obj->left=l; obj->top=t; obj->right=r; obj->bottom=b;
    obj->matrix.v[0]=obj->matrix.v[3]=1;
    obj->scale=(composition_point){1,1};
    obj->state.compositor=iface;
    IInspectable_AddRef(iface);
    *out=(IInspectable *)obj;
    return S_OK;
}
static HRESULT WINAPI new_insets(IInspectable *iface,FLOAT l,FLOAT t,FLOAT r,FLOAT b,IInspectable **out)
{ return new_clip(iface,TRUE,l,t,r,b,out); }
static HRESULT WINAPI empty_insets(IInspectable *iface,IInspectable **out)
{ return new_insets(iface,0,0,0,0,out); }
static HRESULT WINAPI new_rectangle(struct compositor_part *part,FLOAT l,FLOAT t,FLOAT r,FLOAT b,IInspectable **out)
{ return new_clip(&part->owner->main,FALSE,l,t,r,b,out); }
static HRESULT WINAPI empty_rectangle(struct compositor_part *part,IInspectable **out)
{ return new_rectangle(part,0,0,0,0,out); }
static HRESULT WINAPI rounded_rectangle(struct compositor_part *part,FLOAT l,FLOAT t,FLOAT r,FLOAT b,
    composition_point tl,composition_point tr,composition_point br,composition_point bl,IInspectable **out)
{
    HRESULT hr=new_rectangle(part,l,t,r,b,out);
    if (FAILED(hr)) return hr;
    struct winrt_clip *obj=(void *)*out;
    obj->tl=tl; obj->tr=tr; obj->br=br; obj->bl=bl;
    return S_OK;
}
static void destroy_geometric_clip(composition_value *value)
{
    struct winrt_clip *clip=(void *)value;
    if (clip->geometry) IInspectable_Release(clip->geometry);
    if (clip->viewbox) IInspectable_Release(clip->viewbox);
    destroy_properties(value);
}
static HRESULT clip_read_ref(IInspectable *value,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=value;
    if (value) IInspectable_AddRef(value);
    return S_OK;
}
static HRESULT clip_replace_ref(IInspectable **field,IInspectable *value)
{
    if (value) IInspectable_AddRef(value);
    IInspectable *previous=*field;
    *field=value;
    if (previous) IInspectable_Release(previous);
    return S_OK;
}
static HRESULT WINAPI clip_geometry(composition_member *self,IInspectable **out)
{ return clip_read_ref(((struct winrt_clip *)self->owner)->geometry,out); }
static HRESULT WINAPI clip_set_geometry(composition_member *self,IInspectable *value)
{ return clip_replace_ref(&((struct winrt_clip *)self->owner)->geometry,value); }
static HRESULT WINAPI clip_viewbox(composition_member *self,IInspectable **out)
{ return clip_read_ref(((struct winrt_clip *)self->owner)->viewbox,out); }
static HRESULT WINAPI clip_set_viewbox(composition_member *self,IInspectable *value)
{ return clip_replace_ref(&((struct winrt_clip *)self->owner)->viewbox,value); }
static const void *const geometric_methods[]={COMPOSITION_VALUE_METHODS,
    clip_geometry,clip_set_geometry,clip_viewbox,clip_set_viewbox};
static HRESULT WINAPI new_geometric_clip(struct compositor_part *part,IInspectable *geometry,IInspectable **out)
{
    static const IID id={0xc840b581,0x81c9,0x4444,{0xa2,0xc1,0xcc,0xae,0xce,0x3a,0x50,0xe5}};
    HRESULT hr=empty_rectangle(part,out);
    if (FAILED(hr)) return hr;
    composition_value *v=(void *)*out;
    v->name=L"Windows.UI.Composition.CompositionGeometricClip";
    v->primary=(composition_member){geometric_methods,v,&id};
    v->destroy=destroy_geometric_clip;
    return clip_set_geometry(&v->primary,geometry);
}
static HRESULT WINAPI empty_geometric_clip(struct compositor_part *part,IInspectable **out)
{ return new_geometric_clip(part,NULL,out); }
