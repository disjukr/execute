/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct visual_surface {
    struct composition_properties state;
    IInspectable *source;
    composition_point size,offset,realization;
    UINT stretch;
    BOOL frozen;
};
static void visual_surface_destroy(composition_value *value)
{
    struct visual_surface *obj=(void *)value;
    if (obj->source) IInspectable_Release(obj->source);
    destroy_properties(value);
}
static HRESULT WINAPI source_visual(composition_member *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=((struct visual_surface *)self->owner)->source;
    if (*out) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI source_set_visual(composition_member *self,IInspectable *value)
{
    struct visual_surface *obj=(void *)self->owner;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=obj->source;
    obj->source=value;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI source_offset(composition_member *self,composition_point *out)
{
    if (!out) return E_POINTER;
    *out=((struct visual_surface *)self->owner)->offset;
    return S_OK;
}
static HRESULT WINAPI source_set_offset(composition_member *self,composition_point offset)
{
    ((struct visual_surface *)self->owner)->offset=offset;
    return S_OK;
}
static HRESULT WINAPI source_size(composition_member *self,composition_point *out)
{
    if (!out) return E_POINTER;
    *out=((struct visual_surface *)self->owner)->size;
    return S_OK;
}
static HRESULT WINAPI source_set_size(composition_member *self,composition_point size)
{
    if (!(size.x>=0 && size.y>=0 && size.x<=FLT_MAX && size.y<=FLT_MAX)) return E_INVALIDARG;
    ((struct visual_surface *)self->owner)->size=size;
    return S_OK;
}
static HRESULT WINAPI source_realization(composition_member *self,composition_point *out)
{
    if (!out) return E_POINTER;
    *out=((struct visual_surface *)self->owner)->realization;
    return S_OK;
}
static HRESULT WINAPI source_set_realization(composition_member *self,composition_point size)
{
    if (!(size.x>=0 && size.y>=0 && size.x<=FLT_MAX && size.y<=FLT_MAX)) return E_INVALIDARG;
    ((struct visual_surface *)self->owner)->realization=size;
    return S_OK;
}
static HRESULT WINAPI source_stretch(composition_member *self,UINT *out)
{
    if (!out) return E_POINTER;
    *out=((struct visual_surface *)self->owner)->stretch;
    return S_OK;
}
static HRESULT WINAPI source_set_stretch(composition_member *self,UINT value)
{
    if (value>3) return E_INVALIDARG;
    ((struct visual_surface *)self->owner)->stretch=value;
    return S_OK;
}
static HRESULT WINAPI source_freeze(composition_member *self)
{
    ((struct visual_surface *)self->owner)->frozen=TRUE;
    return S_OK;
}
static const void *const visual_partner_methods[]={COMPOSITION_VALUE_METHODS,source_realization,
    source_set_realization,source_stretch,source_set_stretch,source_freeze};
static const void *const visual_source_methods[]={COMPOSITION_VALUE_METHODS,source_visual,source_set_visual,
    source_offset,source_set_offset,source_size,source_set_size};
static const void *const surface_marker_methods[]={COMPOSITION_VALUE_METHODS};
static HRESULT WINAPI new_visual_surface(struct compositor_part *part,IInspectable **out)
{
    static const IID id={0xb224d803,0x4f6e,0x4a3f,{0x8c,0xae,0x3d,0xc1,0xcd,0xa7,0x4f,0xc6}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    struct visual_surface *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.CompositionVisualSurface",
        &id,visual_source_methods,visual_surface_destroy);
    if (!obj) return E_OUTOFMEMORY;
    struct composition_properties *s=&obj->state;
    s->value.secondary=(composition_member){surface_marker_methods,&s->value,&winrt_surface_id};
    s->interfaces[0]=(composition_member){property_object_methods,&s->value,&composition_object_id};
    s->interfaces[1]=(composition_member){property_object4_methods,&s->value,&composition_object4_id};
    s->value.extra=s->interfaces;
    static const IID partner={0xf26da89e,0x683d,0x4c67,{0xae,0xa7,0xba,0x29,0xb2,0x21,0x7a,0x70}};
    s->interfaces[2]=(composition_member){visual_partner_methods,&s->value,&partner};
    s->value.extra_count=3;
    obj->stretch=1;
    s->compositor=&part->owner->main;
    IInspectable_AddRef(s->compositor);
    *out=(IInspectable *)obj;
    return S_OK;
}
