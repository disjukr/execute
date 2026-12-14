/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Retained descriptions of composition animations. Frames are sorted by
 * normalized progress. Reinserting a key replaces the earlier value. */
typedef union {
    FLOAT scalar;
    composition_point vector2;
    composition_vector3 vector3;
    composition_vector4 vector4;
    BOOLEAN boolean_value;
} animation_sample;
struct animation_frame {
    struct animation_frame *next;
    FLOAT key;
    animation_sample sample;
    HSTRING expression;
    IInspectable *easing;
};
struct retained_animation {
    composition_value value;
    composition_member interfaces[3];
    IInspectable *compositor;
    HSTRING target,expression;
    struct animation_frame *frames;
    INT64 delay,duration;
    INT32 behavior,iterations,count,stop;
};
static void dispose_frame(struct animation_frame *frame)
{
    if (frame->easing) IInspectable_Release(frame->easing);
    WindowsDeleteString(frame->expression);
    string_free(frame);
}
static void animation_destroy(composition_value *value)
{
    struct retained_animation *obj=(void *)value;
    while (obj->frames) {
        struct animation_frame *frame=obj->frames;
        obj->frames=frame->next;
        dispose_frame(frame);
    }
    WindowsDeleteString(obj->expression);
    WindowsDeleteString(obj->target);
    IInspectable_Release(obj->compositor);
}
static HRESULT animation_insert(composition_member *part,FLOAT key,animation_sample sample,
                                HSTRING expression,IInspectable *easing)
{
    if (!(key>=0 && key<=1)) return E_INVALIDARG;
    struct retained_animation *obj=(void *)part->owner;
    struct animation_frame *frame=string_alloc(sizeof(*frame));
    if (!frame) return E_OUTOFMEMORY;
    HRESULT hr=WindowsDuplicateString(expression,&frame->expression);
    if (FAILED(hr)) { string_free(frame); return hr; }
    if (easing) IInspectable_AddRef(easing);
    frame->easing=easing;
    frame->sample=sample;
    frame->key=key;
    struct animation_frame **slot=&obj->frames;
    while (*slot && (*slot)->key<key) slot=&(*slot)->next;
    struct animation_frame *previous=*slot;
    BOOL replace=previous && previous->key==key;
    frame->next=replace ? previous->next : previous;
    *slot=frame;
    if (replace) dispose_frame(previous);
    else ++obj->count;
    return S_OK;
}
static HRESULT WINAPI insert_expression_eased(composition_member *part,FLOAT key,HSTRING value,IInspectable *easing)
{
    if (!WindowsGetStringLen(value)) return E_INVALIDARG;
    return animation_insert(part,key,(animation_sample){0},value,easing);
}
static HRESULT WINAPI insert_expression(composition_member *part,FLOAT key,HSTRING value)
{ return insert_expression_eased(part,key,value,NULL); }
#define ANIMATION_PROPERTY(type,field) \
static HRESULT WINAPI animation_get_##field(composition_member *part,type *out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct retained_animation *)part->owner)->field; \
    return S_OK; \
} \
static HRESULT WINAPI animation_put_##field(composition_member *part,type value) \
{ \
    ((struct retained_animation *)part->owner)->field=value; \
    return S_OK; \
}
ANIMATION_PROPERTY(INT64,delay)
ANIMATION_PROPERTY(INT64,duration)
ANIMATION_PROPERTY(INT32,behavior)
ANIMATION_PROPERTY(INT32,iterations)
ANIMATION_PROPERTY(INT32,stop)
#undef ANIMATION_PROPERTY
static HRESULT WINAPI animation_get_count(composition_member *part,INT32 *out)
{
    if (!out) return E_POINTER;
    *out=((struct retained_animation *)part->owner)->count;
    return S_OK;
}
static HRESULT WINAPI animation_string(composition_member *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    struct retained_animation *obj=(void *)part->owner;
    return WindowsDuplicateString(part==&obj->value.primary ? obj->expression : obj->target,out);
}
static HRESULT WINAPI animation_put_string(composition_member *part,HSTRING value)
{
    struct retained_animation *obj=(void *)part->owner;
    HSTRING *slot=part==&obj->value.primary ? &obj->expression : &obj->target,copy;
    HRESULT hr=WindowsDuplicateString(value,&copy);
    if (FAILED(hr)) return hr;
    WindowsDeleteString(*slot);
    *slot=copy;
    return S_OK;
}
static HRESULT WINAPI animation_unsupported(composition_member *part,...) { return E_NOTIMPL; }
#define TIMING(field) animation_get_##field,animation_put_##field
static const void *const keyframe_methods[]={COMPOSITION_VALUE_METHODS,TIMING(delay),TIMING(duration),
    TIMING(behavior),TIMING(iterations),animation_get_count,TIMING(stop),insert_expression,insert_expression_eased};
#undef TIMING
static const void *const animation_methods[]={COMPOSITION_VALUE_METHODS,[6 ... 16]=animation_unsupported};
static const void *const animation2_methods[]={COMPOSITION_VALUE_METHODS,animation_unsupported,animation_string,animation_put_string};
static const void *const animation_marker[]={COMPOSITION_VALUE_METHODS};
static const void *const expression_methods[]={COMPOSITION_VALUE_METHODS,animation_string,animation_put_string};
static HRESULT create_animation(IInspectable *iface,const IID *type,const WCHAR *name,const void *const *methods,
                                IInspectable **out)
{
    static const IID keyframes={0x126e7f22,0x3ae9,0x4540,{0x9a,0x8a,0xde,0xae,0x8a,0x4a,0x4a,0x84}};
    static const IID animation={0x464c4c2c,0x1caa,0x4061,{0x9b,0x40,0xe1,0x3f,0xde,0x15,3,0xca}};
    static const IID second={0x369b603e,0xa80f,0x4948,{0x93,0xe3,0xed,0x23,0xfb,0x38,0xc6,0xcb}};
    static const IID marker={0x1c2c2999,0xe818,0x48d3,{0xa6,0xdd,0xd7,0x8c,0x82,0xf8,0xac,0xe9}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(iface)) return RO_E_CLOSED;
    struct retained_animation *obj=composition_new(sizeof(*obj),name,type,methods,animation_destroy);
    if (!obj) return E_OUTOFMEMORY;
    obj->value.secondary=(composition_member){animation_methods,&obj->value,&animation};
    obj->interfaces[0]=(composition_member){animation2_methods,&obj->value,&second};
    obj->interfaces[1]=(composition_member){animation_marker,&obj->value,&marker};
    obj->interfaces[2]=(composition_member){keyframe_methods,&obj->value,&keyframes};
    obj->value.extra=obj->interfaces;
    obj->value.extra_count=methods==expression_methods ? 2 : 3;
    obj->compositor=iface;
    obj->iterations=1;
    IInspectable_AddRef(iface);
    *out=(IInspectable *)obj;
    return S_OK;
}
static HRESULT WINAPI new_expression(IInspectable *iface,void *expression,IInspectable **out)
{
    static const IID type={0x6acc5431,0x7d3d,0x4bf3,{0xab,0xb6,0xf4,0x4d,0xbc,0x48,0x88,0xc1}};
    HRESULT hr=create_animation(iface,&type,L"Windows.UI.Composition.ExpressionAnimation",expression_methods,out);
    if (FAILED(hr)) return hr;
    hr=animation_put_string((void *)*out,expression);
    if (FAILED(hr)) { IInspectable_Release(*out); *out=NULL; }
    return hr;
}
static HRESULT WINAPI empty_expression(IInspectable *iface,IInspectable **out)
{ return new_expression(iface,NULL,out); }
#define FRAME_TYPE(kind,field,title,...) \
static HRESULT WINAPI field##_eased(composition_member *part,FLOAT key,kind value,IInspectable *easing) \
{ return animation_insert(part,key,(animation_sample){.field=value},NULL,easing); } \
static HRESULT WINAPI field##_frame(composition_member *part,FLOAT key,kind value) \
{ return field##_eased(part,key,value,NULL); } \
static HRESULT WINAPI new_##field##_animation(IInspectable *iface,IInspectable **out) \
{ \
    static const IID type={__VA_ARGS__}; \
    static const void *const methods[]={COMPOSITION_VALUE_METHODS,field##_frame,field##_eased}; \
    return create_animation(iface,&type,L"Windows.UI.Composition." title L"KeyFrameAnimation",methods,out); \
}
FRAME_TYPE(FLOAT,scalar,L"Scalar",0xae288fa9,0x252c,0x4b95,{0xa7,0x25,0xbf,0x85,0xe3,0x80,0,0xa1})
FRAME_TYPE(composition_point,vector2,L"Vector2",0xdf414515,0x4e29,0x4f11,{0xb5,0x5e,0xbf,0x2a,0x6e,0xb3,0x62,0x94})
FRAME_TYPE(composition_vector3,vector3,L"Vector3",0xc8039daa,0xa281,0x43c2,{0xa7,0x3d,0xb6,0x8e,0x3c,0x53,0x3c,0x40})
FRAME_TYPE(composition_vector4,vector4,L"Vector4",0x2457945b,0xaddd,0x4385,{0x96,6,0xb6,0xa3,0xd5,0xe4,0xe1,0xb9})
FRAME_TYPE(BOOLEAN,boolean_value,L"Boolean",0x95e23a08,0xd1f4,0x4972,{0x97,0x70,0x3e,0xfe,0x68,0xd8,0x2e,0x14})
#undef FRAME_TYPE
static HRESULT WINAPI boolean_animation(struct compositor_part *part,IInspectable **out)
{ return new_boolean_value_animation(&part->owner->main,out); }
