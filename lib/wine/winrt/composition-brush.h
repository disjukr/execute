/* SPDX-License-Identifier: LGPL-2.1-or-later
 * WinRT brush projections. Color is the ABI byte tuple A,R,G,B, kept
 * unpremultiplied until the color is consumed by a drawing operation. */
typedef struct brush_part {
    const void *const *methods;
    struct composition_brush *owner;
} brush_part;
typedef struct composition_brush {
    brush_part color,base,object,metadata,closable;
    LONG refs;
    IInspectable *compositor,*implicit;
    HSTRING comment;
    UINT32 value;
    BOOL closed,stop,surface;
    const IID *special;
    struct brush_input *inputs;
    brush_part transform;
    IInspectable *source,*properties,*real_surface;
    UINT32 stretch,interpolation;
    FLOAT horizontal,vertical,radians;
    composition_point anchor,center,translation,scale;
    struct brush_matrix { FLOAT a,b,c,d,x,y; } matrix;
    IInspectable *mask,*stops;
    composition_point start,end;
    FLOAT left,top,right,bottom,left_scale,top_scale,right_scale,bottom_scale;
    BOOLEAN hollow;
    UINT32 extend;
    FLOAT offset;
} composition_brush;
struct brush_input {
    struct brush_input *next;
    HSTRING name;
    IInspectable *brush;
};
static void drop_brush_input(struct brush_input *entry)
{
    WindowsDeleteString(entry->name);
    IInspectable_Release(entry->brush);
    string_free(entry);
}
static struct brush_input **brush_input_slot(composition_brush *obj,HSTRING name)
{
    struct brush_input **slot=&obj->inputs;
    while (*slot) {
        INT32 order;
        if (SUCCEEDED(WindowsCompareStringOrdinal(name,(*slot)->name,&order)) && !order) break;
        slot=&(*slot)->next;
    }
    return slot;
}
static const IID mask_id={0x522cf09e,0xbe6b,0x4f41,{0xbe,0x49,0xf9,0x22,0x6d,0x47,0x1b,0x4a}};
static const IID nine_id={0xf25154e4,0xbc8c,0x4be7,{0xb8,0x0f,0x86,0x85,0xb8,0x3c,1,0x86}};
static const IID linear_id={0x983bc519,0xa9db,0x413c,{0xa2,0xd8,0x2a,0x90,0x56,0xfc,0x52,0x5e}};
static const IID gradient_id={0x1d9709e0,0xffc6,0x4c0e,{0xa9,0xab,0x34,0x14,0x4d,0x4c,0x90,0x98}};
static const IID effect_brush_id={0xbf7f795e,0x83cc,0x44bf,{0xa4,0x47,0x3e,0x3c,7,0x17,0x89,0xec}};
static const IID backdrop_id={0xc5acae58,0x3898,0x499e,{0x8d,0x7f,0x22,0x4e,0x91,0x28,0x6a,0x5d}};
static const IID surface_brush_id={0xad016d79,0x1e4c,0x4c0d,{0x9c,0x29,0x83,0x33,0x8c,0x87,0xc1,0x62}};
static const IID surface_transform_id={0xd27174d5,0x64f5,0x4692,{0x9d,0xc7,0x71,0xb6,0x1d,0x7e,0x58,0x80}};
static const IID stop_type={0x6f00ca92,0xc801,0x4e41,{0x9a,0x8f,0xa5,0x3e,0x20,0xf5,0x77,0x78}};
static const IID brush_types[]={
    {0x2b264c5e,0xbf35,0x4831,{0x86,0x42,0xcf,0x70,0xc2,0x0f,0xff,0x2f}},
    {0xab0d7608,0x30c0,0x40e9,{0xb5,0x68,0xb6,0x0a,0x6b,0xd1,0xfb,0x46}},
    {0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0x00,0x2a,0x68,0xfd,0xed}},
    {0xef874ea1,0x5cff,0x4b68,{0x9e,0x30,0xa1,0x51,0x9d,0x08,0xba,0x03}},
};
static ULONG WINAPI brush_add(brush_part *part)
{ return InterlockedIncrement(&part->owner->refs); }
static HRESULT WINAPI brush_close(brush_part *part)
{
    composition_brush *obj=part->owner;
    if (!obj->closed) {
        obj->closed=TRUE;
        WindowsDeleteString(obj->comment);
        while (obj->inputs) {
            struct brush_input *entry=obj->inputs;
            obj->inputs=entry->next;
            drop_brush_input(entry);
        }
        if (obj->properties) IInspectable_Release(obj->properties);
        if (obj->mask) IInspectable_Release(obj->mask);
        if (obj->stops) IInspectable_Release(obj->stops);
        if (obj->real_surface) IInspectable_Release(obj->real_surface);
        if (obj->source) IInspectable_Release(obj->source);
        if (obj->implicit) IInspectable_Release(obj->implicit);
        IInspectable_Release(obj->compositor);
    }
    return S_OK;
}
static ULONG WINAPI brush_drop(brush_part *part)
{
    composition_brush *obj=part->owner;
    LONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) {
        brush_close(part);
        string_free(obj);
    }
    return refs;
}
static HRESULT WINAPI brush_query(brush_part *part,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    composition_brush *obj=part->owner;
    if (agile_same_guid(id,&agile_unknown) || agile_same_guid(id,&property_inspectable) ||
        agile_same_guid(id,&agile_marker) || agile_same_guid(id,obj->special ? obj->special : obj->stop ? &stop_type : obj->surface ? &surface_brush_id : &brush_types[0])) *out=&obj->color;
    else if (obj->special==&linear_id && agile_same_guid(id,&gradient_id)) *out=&obj->transform;
    else if (obj->surface && agile_same_guid(id,&surface_transform_id)) *out=&obj->transform;
    else if (!obj->stop && agile_same_guid(id,&brush_types[1])) *out=&obj->base;
    else if (agile_same_guid(id,&brush_types[2])) *out=&obj->object;
    else if (agile_same_guid(id,&brush_types[3])) *out=&obj->metadata;
    else if (agile_same_guid(id,&compositor_close_iid)) *out=&obj->closable;
    else return E_NOINTERFACE;
    brush_add(part);
    return S_OK;
}
static HRESULT WINAPI brush_ids(brush_part *part,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    if (!(*out=CoTaskMemAlloc(sizeof(brush_types)+2*sizeof(IID)))) return E_OUTOFMEMORY;
    if (part->owner->special==&linear_id) (*out)[(*count)++]=gradient_id;
    if (part->owner->special) (*out)[(*count)++]=*part->owner->special;
    if (part->owner->stop) (*out)[(*count)++]=stop_type;
    if (part->owner->surface) {
        (*out)[(*count)++]=surface_brush_id;
        (*out)[(*count)++]=surface_transform_id;
    }
    for (UINT i=part->owner->stop ? 2 : (part->owner->surface || part->owner->special) ? 1 : 0;i<ARRAYSIZE(brush_types);i++) (*out)[(*count)++]=brush_types[i];
    (*out)[(*count)++]=compositor_close_iid;
    return S_OK;
}
static HRESULT WINAPI brush_class(brush_part *part,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.UI.Composition.CompositionColorBrush";
    static const WCHAR mask[]=L"Windows.UI.Composition.CompositionMaskBrush";
    static const WCHAR nine[]=L"Windows.UI.Composition.CompositionNineGridBrush";
    static const WCHAR linear[]=L"Windows.UI.Composition.CompositionLinearGradientBrush";
    if (part->owner->special==&mask_id) return WindowsCreateString(mask,ARRAYSIZE(mask)-1,out);
    if (part->owner->special==&nine_id) return WindowsCreateString(nine,ARRAYSIZE(nine)-1,out);
    if (part->owner->special==&linear_id) return WindowsCreateString(linear,ARRAYSIZE(linear)-1,out);
    static const WCHAR effect[]=L"Windows.UI.Composition.CompositionEffectBrush";
    static const WCHAR backdrop[]=L"Windows.UI.Composition.CompositionBackdropBrush";
    if (part->owner->special==&effect_brush_id) return WindowsCreateString(effect,ARRAYSIZE(effect)-1,out);
    if (part->owner->special==&backdrop_id) return WindowsCreateString(backdrop,ARRAYSIZE(backdrop)-1,out);
    static const WCHAR stop[]=L"Windows.UI.Composition.CompositionColorGradientStop";
    static const WCHAR surface[]=L"Windows.UI.Composition.CompositionSurfaceBrush";
    if (part->owner->surface) return WindowsCreateString(surface,ARRAYSIZE(surface)-1,out);
    if (part->owner->stop) return WindowsCreateString(stop,ARRAYSIZE(stop)-1,out);
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static HRESULT WINAPI brush_trust(brush_part *part,TrustLevel *level)
{ return compositor_trust(NULL,level); }
static HRESULT WINAPI brush_get_color(brush_part *part,UINT32 *out)
{
    if (!out) return E_POINTER;
    if (part->owner->closed) return RO_E_CLOSED;
    *out=part->owner->value;
    return S_OK;
}
static HRESULT WINAPI brush_set_color(brush_part *part,UINT32 value)
{
    if (part->owner->closed) return RO_E_CLOSED;
    part->owner->value=value;
    return S_OK;
}
static HRESULT WINAPI brush_comment(brush_part *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    if (part->owner->closed) return RO_E_CLOSED;
    return WindowsDuplicateString(part->owner->comment,out);
}
static HRESULT WINAPI brush_set_comment(brush_part *part,HSTRING value)
{
    if (part->owner->closed) return RO_E_CLOSED;
    HSTRING copy;
    HRESULT hr=WindowsDuplicateString(value,&copy);
    if (FAILED(hr)) return hr;
    WindowsDeleteString(part->owner->comment);
    part->owner->comment=copy;
    return S_OK;
}
static HRESULT WINAPI brush_get_reference(brush_part *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (part->owner->closed) return RO_E_CLOSED;
    *out=part==&part->owner->object ? part->owner->compositor : part->owner->implicit;
    if (*out) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI brush_set_implicit(brush_part *part,IInspectable *value)
{
    if (part->owner->closed) return RO_E_CLOSED;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=part->owner->implicit;
    part->owner->implicit=value;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI brush_properties(brush_part *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    composition_brush *obj=part->owner;
    if (obj->closed) return RO_E_CLOSED;
    if (!obj->properties) {
        HRESULT hr=new_composition_properties(obj->compositor,&obj->properties);
        if (FAILED(hr)) return hr;
    }
    IInspectable_AddRef(obj->properties);
    *out=obj->properties;
    return S_OK;
}
static HRESULT bind_animation(IInspectable *,HSTRING,IInspectable *);
static HRESULT WINAPI brush_start(brush_part *part,HSTRING key,IInspectable *animation)
{
    IInspectable *properties;
    HRESULT hr=brush_properties(part,&properties);
    if (FAILED(hr)) return hr;
    hr=bind_animation(properties,key,animation);
    IInspectable_Release(properties);
    return hr;
}
static HRESULT WINAPI brush_stop(brush_part *part,HSTRING key)
{ return brush_start(part,key,NULL); }
static HRESULT WINAPI brush_unavailable(brush_part *part,...)
{ return part->owner->closed ? RO_E_CLOSED : E_NOTIMPL; }
static HRESULT WINAPI stop_get_offset(brush_part *part,FLOAT *out)
{
    if (!out) return E_POINTER;
    if (part->owner->closed) return RO_E_CLOSED;
    *out=part->owner->offset;
    return S_OK;
}
static HRESULT WINAPI stop_set_offset(brush_part *part,FLOAT value)
{
    if (part->owner->closed) return RO_E_CLOSED;
    part->owner->offset=value;
    return S_OK;
}
#define BRUSH_BASE brush_query,brush_add,brush_drop,brush_ids,brush_class,brush_trust
static const void *const brush_base_methods[]={BRUSH_BASE};
static const void *const brush_color_methods[]={BRUSH_BASE,brush_get_color,brush_set_color};
static const void *const brush_close_methods[]={BRUSH_BASE,brush_close};
static const void *const brush_object_methods[]={BRUSH_BASE,brush_get_reference,brush_unavailable,brush_properties,brush_start,brush_stop};
static const void *const brush_metadata_methods[]={BRUSH_BASE,brush_comment,brush_set_comment,
    brush_get_reference,brush_set_implicit,brush_unavailable,brush_unavailable};
static const void *const stop_methods[]={BRUSH_BASE,brush_get_color,brush_set_color,stop_get_offset,stop_set_offset};
#undef BRUSH_BASE
static HRESULT WINAPI compositor_color(IInspectable *iface,UINT32 value,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    composition_brush *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->color=(brush_part){brush_color_methods,obj};
    obj->base=(brush_part){brush_base_methods,obj};
    obj->object=(brush_part){brush_object_methods,obj};
    obj->metadata=(brush_part){brush_metadata_methods,obj};
    obj->closable=(brush_part){brush_close_methods,obj};
    obj->refs=1;
    obj->value=value;
    obj->compositor=iface;
    IInspectable_AddRef(iface);
    *out=(IInspectable *)&obj->color;
    return S_OK;
}
static HRESULT WINAPI compositor_empty_color(IInspectable *iface,IInspectable **out)
{ return compositor_color(iface,0,out); }
static HRESULT WINAPI compositor_stop(struct compositor_part *part,FLOAT offset,UINT32 color,IInspectable **out)
{
    HRESULT hr=compositor_color(&part->owner->main,color,out);
    if (FAILED(hr)) return hr;
    composition_brush *obj=(void *)*out;
    obj->color.methods=stop_methods;
    obj->stop=TRUE;
    obj->offset=offset;
    return S_OK;
}
static HRESULT WINAPI compositor_empty_stop(struct compositor_part *part,IInspectable **out)
{ return compositor_stop(part,0,0,out); }
