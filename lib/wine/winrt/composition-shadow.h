/* SPDX-License-Identifier: LGPL-2.1-or-later */
struct composition_shadow {
    struct composition_properties state;
    FLOAT radius,opacity;
    UINT32 color,policy;
    composition_vector3 offset;
    IInspectable *mask;
};
static void destroy_shadow(composition_value *value)
{
    struct composition_shadow *obj=(void *)value;
    if (obj->mask) IInspectable_Release(obj->mask);
    destroy_properties(value);
}
#define SHADOW_FIELD(type,field,valid) \
static HRESULT WINAPI shadow_get_##field(composition_member *part,type *out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct composition_shadow *)part->owner)->field; \
    return S_OK; \
} \
static HRESULT WINAPI shadow_set_##field(composition_member *part,type x) \
{ \
    if (!(valid)) return E_INVALIDARG; \
    ((struct composition_shadow *)part->owner)->field=x; \
    return S_OK; \
}
SHADOW_FIELD(FLOAT,radius,x>=0 && x<=FLT_MAX)
SHADOW_FIELD(UINT32,color,TRUE)
SHADOW_FIELD(composition_vector3,offset,TRUE)
SHADOW_FIELD(FLOAT,opacity,x>=0 && x<=1)
SHADOW_FIELD(UINT32,policy,x<=1)
#undef SHADOW_FIELD
static HRESULT WINAPI shadow_get_mask(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=((struct composition_shadow *)part->owner)->mask;
    if (*out) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI shadow_set_mask(composition_member *part,IInspectable *mask)
{
    struct composition_shadow *obj=(void *)part->owner;
    if (mask) IInspectable_AddRef(mask);
    IInspectable *old=obj->mask;
    obj->mask=mask;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static const void *const shadow_methods[]={COMPOSITION_VALUE_METHODS,
    shadow_get_radius,shadow_set_radius,shadow_get_color,shadow_set_color,shadow_get_mask,shadow_set_mask,
    shadow_get_offset,shadow_set_offset,shadow_get_opacity,shadow_set_opacity};
static const void *const shadow_policy_methods[]={COMPOSITION_VALUE_METHODS,shadow_get_policy,shadow_set_policy};
static const void *const shadow_base_methods[]={COMPOSITION_VALUE_METHODS};
static HRESULT WINAPI new_shadow(struct compositor_part *part,IInspectable **out)
{
    static const IID drop={0xcb977c07,0xa154,0x4851,{0x85,0xe7,0xa8,0x92,0x4c,0x84,0xfa,0xd8}};
    static const IID base={0x329e52e2,0x4335,0x49cc,{0xb1,0x4a,0x37,0x78,0x2d,0x10,0xf0,0xc4}};
    static const IID policy={0x6c4218bc,0x15b9,0x4c2d,{0x8d,0x4a,7,0x67,0xdf,0x11,0x97,0x7a}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    struct composition_shadow *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.DropShadow",
        &drop,shadow_methods,destroy_shadow);
    if (!obj) return E_OUTOFMEMORY;
    struct composition_properties *s=&obj->state;
    s->value.secondary=(composition_member){shadow_base_methods,&s->value,&base};
    s->interfaces[0]=(composition_member){shadow_policy_methods,&s->value,&policy};
    s->interfaces[1]=(composition_member){property_object_methods,&s->value,&composition_object_id};
    s->interfaces[2]=(composition_member){property_object4_methods,&s->value,&composition_object4_id};
    s->value.extra=s->interfaces;
    s->value.extra_count=3;
    s->compositor=&part->owner->main;
    IInspectable_AddRef(s->compositor);
    obj->color=255;
    obj->radius=9;
    obj->opacity=1;
    *out=(IInspectable *)obj;
    return S_OK;
}
static BOOL WINAPI resolve_shadow(IUnknown *input,struct composition_shadow_paint *out)
{
    composition_member *part=(void *)input;
    if (part->methods!=shadow_base_methods && part->methods!=shadow_methods) return FALSE;
    struct composition_shadow *obj=(void *)part->owner;
    if (!obj->opacity || obj->mask) return FALSE;
    for (UINT i=0;i<4;i++) out->color[i]=((obj->color>>(((i+1)%4)*8))&255)/255.0f;
    out->color[3]*=obj->opacity;
    out->x=obj->offset.x;
    out->y=obj->offset.y;
    out->sigma=min(obj->radius/3,250.0f);
    return out->color[3]>0;
}
