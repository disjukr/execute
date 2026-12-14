/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ABI order from ICompositionSurfaceBrush and ICompositionSurfaceBrush2. */
#define SURFACE_PROPERTY(type,field) \
static HRESULT WINAPI surface_get_##field(brush_part *part,type *out) \
{ \
    if (!out) return E_POINTER; \
    if (part->owner->closed) return RO_E_CLOSED; \
    *out=part->owner->field; \
    return S_OK; \
} \
static HRESULT WINAPI surface_put_##field(brush_part *part,type value) \
{ \
    if (part->owner->closed) return RO_E_CLOSED; \
    part->owner->field=value; \
    return S_OK; \
}
SURFACE_PROPERTY(UINT32,interpolation)
SURFACE_PROPERTY(UINT32,stretch)
SURFACE_PROPERTY(FLOAT,horizontal)
SURFACE_PROPERTY(FLOAT,vertical)
SURFACE_PROPERTY(FLOAT,radians)
SURFACE_PROPERTY(composition_point,anchor)
SURFACE_PROPERTY(composition_point,center)
SURFACE_PROPERTY(composition_point,translation)
SURFACE_PROPERTY(composition_point,scale)
SURFACE_PROPERTY(struct brush_matrix,matrix)
SURFACE_PROPERTY(composition_point,start)
SURFACE_PROPERTY(composition_point,end)
SURFACE_PROPERTY(UINT32,extend)
SURFACE_PROPERTY(BOOLEAN,hollow)
SURFACE_PROPERTY(FLOAT,left)
SURFACE_PROPERTY(FLOAT,right)
SURFACE_PROPERTY(FLOAT,top)
SURFACE_PROPERTY(FLOAT,bottom)
SURFACE_PROPERTY(FLOAT,left_scale)
SURFACE_PROPERTY(FLOAT,right_scale)
SURFACE_PROPERTY(FLOAT,top_scale)
SURFACE_PROPERTY(FLOAT,bottom_scale)
#undef SURFACE_PROPERTY
static HRESULT WINAPI surface_get_degrees(brush_part *part,FLOAT *out)
{
    HRESULT hr=surface_get_radians(part,out);
    if (SUCCEEDED(hr)) *out*=57.295779513f;
    return hr;
}
static HRESULT WINAPI surface_put_degrees(brush_part *part,FLOAT degrees)
{ return surface_put_radians(part,degrees*0.01745329252f); }
static HRESULT WINAPI surface_get_source(brush_part *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (part->owner->closed) return RO_E_CLOSED;
    *out=part->owner->source;
    if (*out) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI surface_put_source(brush_part *part,IInspectable *source)
{
    if (part->owner->closed) return RO_E_CLOSED;
    if (source) IInspectable_AddRef(source);
    IInspectable *old=part->owner->source;
    part->owner->source=source;
    IInspectable *real=part->owner->real_surface;
    part->owner->real_surface=NULL;
    if (real) IInspectable_Release(real);
    if (old) IInspectable_Release(old);
    return S_OK;
}
#define BRUSH_METHODS brush_query,brush_add,brush_drop,brush_ids,brush_class,brush_trust
#define PAIR(field) surface_get_##field,surface_put_##field
static const void *const surface_brush_methods[]={BRUSH_METHODS,PAIR(interpolation),PAIR(horizontal),
    PAIR(stretch),PAIR(source),PAIR(vertical)};
static const void *const surface_transform_methods[]={BRUSH_METHODS,PAIR(anchor),PAIR(center),
    PAIR(translation),PAIR(radians),PAIR(degrees),PAIR(scale),PAIR(matrix)};
#undef PAIR
#undef BRUSH_METHODS
static HRESULT WINAPI new_surface_brush(IInspectable *iface,void *source,IInspectable **out)
{
    HRESULT hr=compositor_color(iface,0,out);
    if (FAILED(hr)) return hr;
    composition_brush *obj=(void *)*out;
    obj->color.methods=surface_brush_methods;
    obj->transform=(brush_part){surface_transform_methods,obj};
    obj->surface=TRUE;
    obj->interpolation=1; /* Linear */
    obj->stretch=1; /* Fill */
    obj->horizontal=obj->vertical=0.5f;
    obj->scale=(composition_point){1,1};
    obj->matrix=(struct brush_matrix){1,0,0,1,0,0};
    return surface_put_source(&obj->color,source);
}
static HRESULT WINAPI empty_surface_brush(IInspectable *iface,IInspectable **out)
{ return new_surface_brush(iface,NULL,out); }
