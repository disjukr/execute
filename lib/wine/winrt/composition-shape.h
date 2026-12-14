/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Preserve the app's geometry source, rather than converting paths into
 * a fixed-resolution bitmap when the shape is created. */
static const WCHAR composition_path_name[]=L"Windows.UI.Composition.CompositionPath";
static const IID path_factory_id={0x9c1e8c6a,0x0f33,0x4751,{0x94,0x37,0xeb,0x3f,0xb9,0xd3,0xab,7}};
static const IID shape_visual_id={0xf2bd13c3,0xba7e,0x4b0f,{0x91,0x26,0xff,0xb7,0x53,0x6b,0x81,0x76}};
struct composition_shape {
    composition_value value;
    composition_member objects[2];
    IInspectable *compositor,*geometry,*fill,*children,*properties;
    composition_point center,offset,scale,radius,size;
    composition_matrix32 matrix;
    FLOAT radians,trim_start,trim_end,trim_offset;
};
static void shape_destroy(composition_value *value)
{
    struct composition_shape *s=(void *)value;
    if (s->compositor) IInspectable_Release(s->compositor);
    if (s->geometry) IInspectable_Release(s->geometry);
    if (s->fill) IInspectable_Release(s->fill);
    if (s->children) IInspectable_Release(s->children);
    if (s->properties) IInspectable_Release(s->properties);
}
#define SHAPE_REF(field) \
static HRESULT WINAPI shape_get_##field(composition_member *part,IInspectable **out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct composition_shape *)part->owner)->field; \
    if (*out) IInspectable_AddRef(*out); \
    return S_OK; \
} \
static HRESULT WINAPI shape_put_##field(composition_member *part,IInspectable *value) \
{ \
    struct composition_shape *s=(void *)part->owner; \
    if (value) IInspectable_AddRef(value); \
    IInspectable *old=s->field; \
    s->field=value; \
    if (old) IInspectable_Release(old); \
    return S_OK; \
}
SHAPE_REF(geometry)
SHAPE_REF(fill)
SHAPE_REF(compositor)
#undef SHAPE_REF
#define SHAPE_FIELD(kind,field) \
static HRESULT WINAPI shape_get_##field(composition_member *part,kind *out) \
{ \
    if (!out) return E_POINTER; \
    *out=((struct composition_shape *)part->owner)->field; \
    return S_OK; \
} \
static HRESULT WINAPI shape_put_##field(composition_member *part,kind value) \
{ \
    ((struct composition_shape *)part->owner)->field=value; \
    return S_OK; \
}
SHAPE_FIELD(composition_point,center)
SHAPE_FIELD(composition_point,offset)
SHAPE_FIELD(composition_point,radius)
SHAPE_FIELD(composition_point,size)
SHAPE_FIELD(composition_point,scale)
SHAPE_FIELD(composition_matrix32,matrix)
SHAPE_FIELD(FLOAT,radians)
SHAPE_FIELD(FLOAT,trim_start)
SHAPE_FIELD(FLOAT,trim_end)
SHAPE_FIELD(FLOAT,trim_offset)
#undef SHAPE_FIELD
static HRESULT WINAPI shape_get_degrees(composition_member *part,FLOAT *out)
{
    HRESULT hr=shape_get_radians(part,out);
    if (SUCCEEDED(hr)) *out*=57.295779513f;
    return hr;
}
static HRESULT WINAPI shape_put_degrees(composition_member *part,FLOAT value)
{ return shape_put_radians(part,value*0.01745329252f); }
static HRESULT WINAPI shape_properties(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct composition_shape *s=(void *)part->owner;
    if (!s->properties) {
        HRESULT hr=new_composition_properties(s->compositor,&s->properties);
        if (FAILED(hr)) return hr;
    }
    *out=s->properties;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI shape_children(composition_member *part,IInspectable **out)
{
    static const IID vector={0x42d4219a,0xbe1b,0x5091,{0x8f,0x1e,0x90,0x27,8,0x40,0xfc,0x2d}};
    if (!out) return E_POINTER;
    *out=NULL;
    struct composition_shape *s=(void *)part->owner;
    if (!s->children) {
        HRESULT hr=create_composition_vector(&vector,L"Windows.UI.Composition.CompositionShapeCollection",&s->children);
        if (FAILED(hr)) return hr;
    }
    *out=s->children;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI shape_start(composition_member *part,HSTRING key,IInspectable *animation)
{
    IInspectable *properties;
    HRESULT hr=shape_properties(part,&properties);
    if (FAILED(hr)) return hr;
    hr=bind_animation(properties,key,animation);
    IInspectable_Release(properties);
    return hr;
}
static HRESULT WINAPI shape_stop(composition_member *part,HSTRING key)
{ return shape_start(part,key,NULL); }
static HRESULT WINAPI shape_unavailable(composition_member *part,...) { return E_NOTIMPL; }
#define SHAPE_ACCESS(field) shape_get_##field,shape_put_##field
static const void *const shape_common[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(center),SHAPE_ACCESS(offset),
    SHAPE_ACCESS(radians),SHAPE_ACCESS(degrees),SHAPE_ACCESS(scale),SHAPE_ACCESS(matrix)};
static const void *const rect_geometry[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(offset),SHAPE_ACCESS(size)};
static const void *const rounded_geometry[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(radius),SHAPE_ACCESS(offset),SHAPE_ACCESS(size)};
static const void *const path_geometry[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(geometry)};
static const void *const geometry_common[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(trim_end),
    SHAPE_ACCESS(trim_offset),SHAPE_ACCESS(trim_start)};
static const void *const sprite_shape[]={COMPOSITION_VALUE_METHODS,SHAPE_ACCESS(fill),
    SHAPE_ACCESS(geometry),[10 ... 35]=shape_unavailable};
#undef SHAPE_ACCESS
static const void *const container_shape[]={COMPOSITION_VALUE_METHODS,shape_children};
static HRESULT WINAPI shape_controller(composition_member *part,HSTRING key,IInspectable **out)
{
    IInspectable *properties;
    HRESULT hr=shape_properties(part,&properties);
    if (FAILED(hr)) return hr;
    hr=property_controller((composition_member *)properties,key,out);
    IInspectable_Release(properties);
    return hr;
}
static const void *const shape4_methods[]={COMPOSITION_VALUE_METHODS,shape_controller};
static const void *const shape_object[]={COMPOSITION_VALUE_METHODS,shape_get_compositor,
    shape_unavailable,shape_properties,shape_start,shape_stop};
static const void *const composition_path_methods[]={COMPOSITION_VALUE_METHODS};
static HRESULT WINAPI create_path(composition_member *part,IInspectable *source,IInspectable **out)
{
    static const IID path={0x66da1d5f,0x2e10,0x4f22,{0x8a,6,0xa,0x81,0x51,0x91,0x9e,0x60}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!source) return E_INVALIDARG;
    struct composition_shape *obj=composition_new(sizeof(*obj),composition_path_name,&path,composition_path_methods,shape_destroy);
    if (!obj) return E_OUTOFMEMORY;
    shape_put_geometry(&obj->value.primary,source);
    *out=(IInspectable *)obj;
    return S_OK;
}
static const void *const path_factory_methods[]={COMPOSITION_VALUE_METHODS,create_path};
static HRESULT create_shape(struct compositor_part *part,const void *const *methods,IInspectable *source,IInspectable **out)
{
    static const IID container={0x4f5e859b,0x2e5b,0x44a8,{0x98,0x2c,0xaa,0xf,0x69,0xc1,0x60,0x59}};
    static const IID sprite={0x401b61bb,7,0x4363,{0xb1,0xf3,0x6b,0xcc,0,0x3f,0xb8,0x3e}};
    static const IID path={0x0b6a417e,0x2c77,0x4c23,{0xaf,0x5e,0x63,4,0xc1,0x47,0xbb,0x61}};
    static const IID geometry={0xe985217c,0x6a17,0x4207,{0xab,0xd8,0x5f,0xd3,0xdd,0x61,0x2a,0x9d}};
    static const IID shape={0xb47ce2f7,0x9a88,0x42c4,{0x9e,0x87,0x2e,0x50,0xc,0xa8,0x68,0x8c}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (compositor_closed(&part->owner->main)) return RO_E_CLOSED;
    static const IID rect={0x0cd51428,0x5356,0x4246,{0xae,0xcf,0x7a,0x0b,0x76,0x97,0x54,0}};
    static const IID rounded={0x8770c822,0x1d50,0x4b8b,{0xb0,0x13,0x7c,0x9a,0x0e,0x46,0x93,0x5f}};
    BOOL is_path=methods==path_geometry,is_container=methods==container_shape;
    BOOL is_geometry=is_path || methods==rect_geometry || methods==rounded_geometry;
    const WCHAR *name=methods==rect_geometry ? L"Windows.UI.Composition.CompositionRectangleGeometry" :
        methods==rounded_geometry ? L"Windows.UI.Composition.CompositionRoundedRectangleGeometry" : is_path ? L"Windows.UI.Composition.CompositionPathGeometry" :
        is_container ? L"Windows.UI.Composition.CompositionContainerShape" : L"Windows.UI.Composition.CompositionSpriteShape";
    const IID *id=methods==rect_geometry ? &rect : methods==rounded_geometry ? &rounded :
        is_path ? &path : is_container ? &container : &sprite;
    struct composition_shape *s=composition_new(sizeof(*s),name,id,methods,shape_destroy);
    if (!s) return E_OUTOFMEMORY;
    s->value.secondary=(composition_member){is_geometry?geometry_common:shape_common,&s->value,is_geometry?&geometry:&shape};
    s->objects[0]=(composition_member){shape_object,&s->value,&composition_object_id};
    s->objects[1]=(composition_member){shape4_methods,&s->value,&composition_object4_id};
    s->value.extra=s->objects;
    s->value.extra_count=2;
    s->scale=(composition_point){1,1};
    s->matrix.v[0]=s->matrix.v[3]=s->trim_end=1;
    shape_put_compositor(&s->value.primary,&part->owner->main);
    shape_put_geometry(&s->value.primary,source);
    *out=(IInspectable *)s;
    return S_OK;
}
static HRESULT WINAPI new_path_geometry(struct compositor_part *part,IInspectable *source,IInspectable **out)
{ return create_shape(part,path_geometry,source,out); }
static HRESULT WINAPI empty_path_geometry(struct compositor_part *part,IInspectable **out)
{ return new_path_geometry(part,NULL,out); }
static HRESULT WINAPI new_sprite_shape(struct compositor_part *part,IInspectable *source,IInspectable **out)
{ return create_shape(part,sprite_shape,source,out); }
static HRESULT WINAPI empty_sprite_shape(struct compositor_part *part,IInspectable **out)
{ return new_sprite_shape(part,NULL,out); }
static HRESULT WINAPI new_container_shape(struct compositor_part *part,IInspectable **out)
{ return create_shape(part,container_shape,NULL,out); }
static HRESULT WINAPI new_shape_visual(struct compositor_part *part,IInspectable **out)
{ return new_projected_visual(&part->owner->main,&shape_visual_id,out); }
static HRESULT WINAPI new_rect_geometry(struct compositor_part *part,IInspectable **out)
{ return create_shape(part,rect_geometry,NULL,out); }
static HRESULT WINAPI new_rounded_geometry(struct compositor_part *part,IInspectable **out)
{ return create_shape(part,rounded_geometry,NULL,out); }
