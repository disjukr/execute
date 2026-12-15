/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Capture an independent animation for each target property. The source
 * object can be reused immediately after StartAnimation returns. */
#include <float.h>
struct animation_controller {
    struct composition_properties state;
    struct retained_animation *animation;
    DWORD tick;
    FLOAT progress,rate;
    INT32 behavior;
    BOOL paused;
};
struct animation_binding {
    struct animation_binding *next;
    HSTRING key;
    struct animation_controller *controller;
};
static void release_bindings(struct animation_binding *binding)
{
    while (binding) {
        struct animation_binding *next=binding->next;
        WindowsDeleteString(binding->key);
        value_drop(&binding->controller->state.value.primary);
        string_free(binding);
        binding=next;
    }
}
static HRESULT copy_animation(struct retained_animation *source,struct retained_animation **out)
{
    IInspectable *copy;
    HRESULT hr=create_animation(source->compositor,source->value.primary.id,source->value.name,
                                source->value.primary.methods,&copy);
    if (FAILED(hr)) return hr;
    struct retained_animation *obj=(void *)copy;
    obj->delay=source->delay;
    obj->duration=source->duration;
    obj->behavior=source->behavior;
    obj->iterations=source->iterations;
    obj->iteration_count=source->iteration_count;
    obj->stop=source->stop;
    hr=WindowsDuplicateString(source->target,&obj->target);
    if (SUCCEEDED(hr)) hr=WindowsDuplicateString(source->expression,&obj->expression);
    for (struct animation_frame *f=source->frames;f && SUCCEEDED(hr);f=f->next)
        hr=animation_insert(&obj->value.primary,f->key,f->sample,f->expression,f->easing);
    for (struct composition_entry *e=source->parameters.head;e && SUCCEEDED(hr);e=e->next) {
        struct composition_entry *dst;
        hr=lookup_property(&obj->parameters.value.primary,e->name,TRUE,&dst);
        if (SUCCEEDED(hr)) {
            dst->type=e->type;
            dst->data=e->data;
            dst->reference=e->reference;
            if (dst->reference) IInspectable_AddRef(dst->reference);
        }
    }
    if (FAILED(hr)) IInspectable_Release(copy);
    else *out=obj;
    return hr;
}
static void controller_destroy(composition_value *value)
{
    struct animation_controller *controller=(void *)value;
    if (controller->animation) value_drop(&controller->animation->value.primary);
    destroy_properties(value);
}
static void sample_controller(struct animation_controller *c)
{
    DWORD now=GetTickCount();
    if (!c->paused && c->animation->duration>0) {
        double delta=(double)(now-c->tick)*10000.0*c->rate/c->animation->duration;
        double progress=c->progress+delta;
        c->progress=progress>1 ? 1 : progress<0 ? 0 : (FLOAT)progress;
    }
    c->tick=now;
}
static composition_point sample_vector2(struct animation_controller *c,composition_point base)
{
    if (c->animation->value.primary.methods!=vector2_frame_methods) return base;
    sample_controller(c);
    composition_point start=base;
    FLOAT key=0;
    for (struct animation_frame *f=c->animation->frames;f;f=f->next) {
        if (f->expression) return base;
        if (c->progress<f->key) {
            FLOAT t=eased_progress(f->easing,(c->progress-key)/(f->key-key));
            return (composition_point){start.x+t*(f->sample.vector2.x-start.x),
                                       start.y+t*(f->sample.vector2.y-start.y)};
        }
        start=f->sample.vector2;
        key=f->key;
        if (c->progress==key) break;
    }
    return start;
}
static HRESULT WINAPI controller_pause(composition_member *part)
{
    struct animation_controller *c=(void *)part->owner;
    sample_controller(c);
    c->paused=TRUE;
    return S_OK;
}
static HRESULT WINAPI controller_resume(composition_member *part)
{
    struct animation_controller *c=(void *)part->owner;
    sample_controller(c);
    c->paused=FALSE;
    return S_OK;
}
#define CONTROL_FIELD(type,field,valid) \
static HRESULT WINAPI control_get_##field(composition_member *part,type *out) \
{ \
    if (!out) return E_POINTER; \
    struct animation_controller *c=(void *)part->owner; \
    sample_controller(c); \
    *out=c->field; \
    return S_OK; \
} \
static HRESULT WINAPI control_put_##field(composition_member *part,type value) \
{ \
    if (!(valid)) return E_INVALIDARG; \
    struct animation_controller *c=(void *)part->owner; \
    sample_controller(c); \
    c->field=value; \
    return S_OK; \
}
CONTROL_FIELD(FLOAT,rate,value>=-FLT_MAX && value<=FLT_MAX)
CONTROL_FIELD(FLOAT,progress,value>=0 && value<=1)
CONTROL_FIELD(INT32,behavior,value>=0 && value<=1)
#undef CONTROL_FIELD
static const void *const control_methods[]={COMPOSITION_VALUE_METHODS,control_get_rate,control_put_rate,
    control_get_progress,control_put_progress,control_get_behavior,control_put_behavior,controller_pause,controller_resume};
static struct animation_binding **binding_slot(struct composition_properties *obj,HSTRING key)
{
    struct animation_binding **slot=&obj->bindings;
    while (*slot) {
        INT32 order;
        if (SUCCEEDED(WindowsCompareStringOrdinal(key,(*slot)->key,&order)) && !order) break;
        slot=&(*slot)->next;
    }
    return slot;
}
static void batch_track(IInspectable *,struct retained_animation *);
static HRESULT bind_animation(IInspectable *properties,HSTRING key,IInspectable *animation)
{
    static const IID id={0xc934efd2,0x722,0x4f5f,{0xa4,0xe2,0x95,0x10,0xf3,0xd4,0x3b,0xf7}};
    if (!WindowsGetStringLen(key)) return E_INVALIDARG;
    struct composition_properties *obj=(void *)properties;
    struct animation_binding **slot=binding_slot(obj,key),*old=*slot,*binding=NULL;
    if (animation) {
        composition_member *part=(void *)animation;
        if (part->methods!=animation_methods) return E_NOINTERFACE;
        struct retained_animation *source=(void *)part->owner;
        if (source->compositor!=obj->compositor) return E_INVALIDARG;
        struct animation_controller *c=composition_new(sizeof(*c),L"Windows.UI.Composition.AnimationController",
                                                       &id,control_methods,controller_destroy);
        if (!c) return E_OUTOFMEMORY;
        c->state.compositor=obj->compositor;
        IInspectable_AddRef(c->state.compositor);
        c->state.value.secondary=(composition_member){property_object_methods,&c->state.value,&composition_object_id};
        c->rate=1;
        c->tick=GetTickCount();
        HRESULT hr=copy_animation(source,&c->animation);
        if (SUCCEEDED(hr) && !(binding=string_alloc(sizeof(*binding)))) hr=E_OUTOFMEMORY;
        if (SUCCEEDED(hr)) hr=WindowsDuplicateString(key,&binding->key);
        if (FAILED(hr)) {
            if (binding) string_free(binding);
            value_drop(&c->state.value.primary);
            return hr;
        }
        binding->controller=c;
        batch_track(obj->compositor,source);
    }
    if (old) {
        *slot=old->next;
        old->next=NULL;
    }
    if (binding) {
        binding->next=*slot;
        *slot=binding;
    }
    release_bindings(old);
    return S_OK;
}
static HRESULT WINAPI property_compositor(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=((struct composition_properties *)part->owner)->compositor;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI property_self(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (part->owner->primary.methods!=property_set_methods) {
        struct composition_properties *obj=(void *)part->owner;
        if (!obj->custom) {
            HRESULT hr=new_composition_properties(obj->compositor,&obj->custom);
            if (FAILED(hr)) return hr;
        }
        *out=obj->custom;
        IInspectable_AddRef(*out);
        return S_OK;
    }
    value_retain(part);
    *out=(IInspectable *)part->owner;
    return S_OK;
}
static HRESULT WINAPI property_start(composition_member *part,HSTRING key,IInspectable *animation)
{ return bind_animation((IInspectable *)part->owner,key,animation); }
static HRESULT WINAPI property_stop(composition_member *part,HSTRING key)
{ return property_start(part,key,NULL); }
static HRESULT WINAPI property_controller(composition_member *part,HSTRING key,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct animation_binding *binding=*binding_slot((void *)part->owner,key);
    if (binding) {
        *out=(IInspectable *)binding->controller;
        IInspectable_AddRef(*out);
    }
    return S_OK;
}
static const void *const property_object_methods[]={COMPOSITION_VALUE_METHODS,property_compositor,
    value_no_activation,property_self,property_start,property_stop};
static const void *const property_object4_methods[]={COMPOSITION_VALUE_METHODS,property_controller};
