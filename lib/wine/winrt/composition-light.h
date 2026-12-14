/* SPDX-License-Identifier: LGPL-2.1-or-later
 * An ambient light owns two independent, unordered sets of visuals. */
struct ambient_light {
    struct composition_properties state;
    composition_member interfaces[5];
    IInspectable *targets,*exclusions;
    UINT32 color;
    FLOAT intensity;
    BOOLEAN enabled;
};
static void light_destroy(composition_value *value)
{
    struct ambient_light *light=(void *)value;
    if (light->targets) IInspectable_Release(light->targets);
    if (light->exclusions) IInspectable_Release(light->exclusions);
    destroy_properties(value);
}
static HRESULT WINAPI light_add_visual(composition_member *part,IInspectable *visual)
{
    if (!visual) return E_INVALIDARG;
    UINT32 index;
    BOOLEAN found;
    vector_index(part,visual,&index,&found);
    return found ? S_OK : vector_append(part,visual);
}
static HRESULT WINAPI light_remove_visual(composition_member *part,IInspectable *visual)
{
    if (!visual) return E_INVALIDARG;
    UINT32 index;
    BOOLEAN found;
    vector_index(part,visual,&index,&found);
    return found ? vector_remove(part,index) : S_OK;
}
static HRESULT light_collection(IInspectable **slot,IInspectable **out)
{
    static const IID id={0x338faa70,0x54c8,0x40a7,{0x80,0x29,0xc9,0xce,0xeb,0x0a,0xa2,0x50}};
    static const void *const methods[]={COMPOSITION_VALUE_METHODS,
        vector_size,light_add_visual,light_remove_visual,vector_clear};
    if (!out) return E_POINTER;
    if (!*slot) *slot=composition_new(sizeof(struct composition_vector),
        L"Windows.UI.Composition.VisualUnorderedCollection",&id,methods,vector_destroy);
    if (!(*out=*slot)) return E_OUTOFMEMORY;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI light_targets(composition_member *part,IInspectable **out)
{ return light_collection(&((struct ambient_light *)part->owner)->targets,out); }
static HRESULT WINAPI light_exclusions(composition_member *part,IInspectable **out)
{ return light_collection(&((struct ambient_light *)part->owner)->exclusions,out); }
#define LIGHT_FIELD(type,field,valid) \
static HRESULT WINAPI light_get_##field(composition_member *part,type *out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct ambient_light *)part->owner)->field; \
    return S_OK; \
} \
static HRESULT WINAPI light_set_##field(composition_member *part,type x) \
{ \
    if (!(valid)) return E_INVALIDARG; \
    ((struct ambient_light *)part->owner)->field=x; \
    return S_OK; \
}
LIGHT_FIELD(UINT32,color,TRUE)
LIGHT_FIELD(FLOAT,intensity,x>=0 && x<=FLT_MAX)
LIGHT_FIELD(BOOLEAN,enabled,TRUE)
#undef LIGHT_FIELD
static HRESULT WINAPI new_ambient_light(compositor_part *part,IInspectable **out)
{
    static const IID id={0xa48130a1,0xb7c4,0x46f7,{0xb9,0xbf,0xda,0xf4,0x3a,0x44,0xe6,0xee}};
    static const IID id2={0x3b64a6bf,0x5f97,0x4c94,{0x86,0xe5,0x04,0x2d,0xd3,0x86,0xb2,0x7d}};
    static const IID base={0x41a6d7c2,0x2e5d,0x4bc1,{0xb0,0x9e,0x8f,0x0a,0x03,0xe3,0xd8,0xd3}};
    static const IID base2={0xa7bcda72,0xf35d,0x425d,{0x9b,0x98,0x23,0xf4,0x20,0x5f,0x66,0x69}};
    static const IID base3={0x4b0b00e4,0xdf07,0x4959,{0xb7,0xa4,0x4f,0x7e,0x42,0x33,0xf8,0x38}};
    static const void *const methods[]={COMPOSITION_VALUE_METHODS,light_get_color,light_set_color};
    static const void *const methods2[]={COMPOSITION_VALUE_METHODS,light_get_intensity,light_set_intensity};
    static const void *const targets[]={COMPOSITION_VALUE_METHODS,light_targets};
    static const void *const exclusions[]={COMPOSITION_VALUE_METHODS,light_exclusions};
    static const void *const enabled[]={COMPOSITION_VALUE_METHODS,light_get_enabled,light_set_enabled};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    struct ambient_light *light=composition_new(sizeof(*light),L"Windows.UI.Composition.AmbientLight",
                                                &id,methods,light_destroy);
    if (!light) return E_OUTOFMEMORY;
    composition_value *v=&light->state.value;
    v->secondary=(composition_member){methods2,v,&id2};
    v->extra=light->interfaces;
    v->extra_count=ARRAYSIZE(light->interfaces);
    v->extra[0]=(composition_member){targets,v,&base};
    v->extra[1]=(composition_member){exclusions,v,&base2};
    v->extra[2]=(composition_member){enabled,v,&base3};
    v->extra[3]=(composition_member){property_object_methods,v,&composition_object_id};
    v->extra[4]=(composition_member){property_object4_methods,v,&composition_object4_id};
    light->state.compositor=&part->owner->main;
    IInspectable_AddRef(light->state.compositor);
    light->enabled=TRUE;
    light->color=0xffffffff;
    light->intensity=1;
    *out=(IInspectable *)light;
    return S_OK;
}
