/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Retain the application's effect graph, its named sources and the list
 * of animatable properties separately for each brush instance. */
static const WCHAR source_parameter_name[]=L"Windows.UI.Composition.CompositionEffectSourceParameter";
static const IID source_factory_id={0xb3d9f276,0xaba3,0x4724,{0xac,0xf3,0xd0,0x39,0x74,0x64,0xdb,0x1c}};
static const IID parameter_id={0x858ab13a,0x3292,0x4e4e,{0xb3,0xbb,0x2b,0x6c,0x65,0x44,0xa6,0xee}};
static const IID effect_source_id={0x2d8f9ddc,0x4339,0x4eb9,{0x92,0x16,0xf9,0xde,0xb7,0x56,0x58,0xa2}};
struct source_parameter {
    composition_value value;
    HSTRING name;
};
static void destroy_parameter(composition_value *obj)
{ WindowsDeleteString(((struct source_parameter *)obj)->name); }
static HRESULT WINAPI parameter_name(composition_member *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    return WindowsDuplicateString(((struct source_parameter *)part->owner)->name,out);
}
static const void *const parameter_methods[]={COMPOSITION_VALUE_METHODS,parameter_name};
static const void *const source_methods[]={COMPOSITION_VALUE_METHODS};
static HRESULT WINAPI parameter_create(composition_member *part,HSTRING name,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!WindowsGetStringLen(name)) return E_INVALIDARG;
    struct source_parameter *obj=composition_new(sizeof(*obj),source_parameter_name,&parameter_id,
                                                  parameter_methods,destroy_parameter);
    if (!obj) return E_OUTOFMEMORY;
    obj->value.secondary=(composition_member){source_methods,&obj->value,&effect_source_id};
    HRESULT hr=WindowsDuplicateString(name,&obj->name);
    if (FAILED(hr)) value_drop(&obj->value.primary);
    else *out=(IInspectable *)obj;
    return hr;
}
static const void *const parameter_factory_methods[]={COMPOSITION_VALUE_METHODS,parameter_create};

static const IID effect_factory_id={0xbe5624af,0xba7e,0x4510,{0x98,0x50,0x41,0xc0,0xb4,0xff,0x74,0xdf}};
struct composition_effect {
    composition_value value;
    IInspectable *compositor,*graph,*properties;
};
static void destroy_effect(composition_value *value)
{
    struct composition_effect *obj=(void *)value;
    IInspectable_Release(obj->compositor);
    IInspectable_Release(obj->graph);
    if (obj->properties) IInspectable_Release(obj->properties);
}
static HRESULT WINAPI effect_get(brush_part *part,HSTRING name,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (part->owner->closed) return RO_E_CLOSED;
    struct brush_input *entry=*brush_input_slot(part->owner,name);
    if (entry) {
        *out=entry->brush;
        IInspectable_AddRef(*out);
    }
    return S_OK;
}
static HRESULT WINAPI effect_set(brush_part *part,HSTRING name,IInspectable *source)
{
    if (part->owner->closed) return RO_E_CLOSED;
    if (!WindowsGetStringLen(name)) return E_INVALIDARG;
    struct brush_input **slot=brush_input_slot(part->owner,name),*entry=*slot;
    if (!source) {
        if (entry) {
            *slot=entry->next;
            drop_brush_input(entry);
        }
        return S_OK;
    }
    if (!entry) {
        entry=string_alloc(sizeof(*entry));
        if (!entry) return E_OUTOFMEMORY;
        HRESULT hr=WindowsDuplicateString(name,&entry->name);
        if (FAILED(hr)) { string_free(entry); return hr; }
        entry->next=NULL;
        entry->brush=NULL;
        *slot=entry;
    }
    IInspectable_AddRef(source);
    IInspectable *old=entry->brush;
    entry->brush=source;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static const void *const effect_brush_methods[]={brush_query,brush_add,brush_drop,brush_ids,brush_class,
                                                brush_trust,effect_get,effect_set};
static HRESULT WINAPI effect_brush(composition_member *part,IInspectable **out)
{
    struct composition_effect *effect=(void *)part->owner;
    HRESULT hr=compositor_color(effect->compositor,0,out);
    if (FAILED(hr)) return hr;
    composition_brush *obj=(void *)*out;
    obj->color.methods=effect_brush_methods;
    obj->special=&effect_brush_id;
    obj->source=(IInspectable *)part;
    value_retain(part);
    return S_OK;
}
static HRESULT WINAPI effect_status(composition_member *part,INT32 *out)
{
    if (!out) return E_POINTER;
    *out=0;
    return S_OK;
}
static const void *const effect_methods[]={COMPOSITION_VALUE_METHODS,effect_brush,effect_status,effect_status};
static HRESULT WINAPI new_effect(IInspectable *iface,void *graph,void *properties,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    if (!graph) return E_INVALIDARG;
    struct composition_effect *obj=composition_new(sizeof(*obj),L"Windows.UI.Composition.CompositionEffectFactory",
                                                   &effect_factory_id,effect_methods,destroy_effect);
    if (!obj) return E_OUTOFMEMORY;
    obj->compositor=iface;
    obj->graph=graph;
    obj->properties=properties;
    IInspectable_AddRef(iface);
    IInspectable_AddRef(obj->graph);
    if (obj->properties) IInspectable_AddRef(obj->properties);
    *out=(IInspectable *)obj;
    return S_OK;
}
static HRESULT WINAPI simple_effect(IInspectable *iface,void *graph,IInspectable **out)
{ return new_effect(iface,graph,NULL,out); }
static HRESULT WINAPI new_backdrop(struct compositor_part *part,IInspectable **out)
{
    HRESULT hr=compositor_color(&part->owner->main,0,out);
    if (FAILED(hr)) return hr;
    composition_brush *obj=(void *)*out;
    obj->color.methods=brush_base_methods;
    obj->special=&backdrop_id;
    return S_OK;
}
