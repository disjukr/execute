/* SPDX-License-Identifier: LGPL-2.1-or-later
 * XAML uses a mask over a nine-grid or gradient source. Hold live brush
 * references so edits to a source are visible without replacing the mask. */
static HRESULT brush_read_input(brush_part *part,IInspectable *value,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (part->owner->closed) return RO_E_CLOSED;
    if (value) IInspectable_AddRef(value);
    *out=value;
    return S_OK;
}
static HRESULT WINAPI mask_get(brush_part *part,IInspectable **out)
{ return brush_read_input(part,part->owner->mask,out); }
static HRESULT WINAPI mask_put(brush_part *part,IInspectable *value)
{
    if (part->owner->closed) return RO_E_CLOSED;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=part->owner->mask;
    part->owner->mask=value;
    if (old) IInspectable_Release(old);
    return S_OK;
}
static HRESULT WINAPI gradient_stops(brush_part *part,IInspectable **out)
{ return brush_read_input(part,part->owner->stops,out); }
static HRESULT WINAPI grid_insets(brush_part *part,FLOAT left,FLOAT top,FLOAT right,FLOAT bottom)
{
    composition_brush *b=part->owner;
    if (b->closed) return RO_E_CLOSED;
    b->left=left; b->top=top; b->right=right; b->bottom=bottom;
    return S_OK;
}
static HRESULT WINAPI grid_inset(brush_part *part,FLOAT f)
{ return grid_insets(part,f,f,f,f); }
static HRESULT WINAPI grid_scales(brush_part *part,FLOAT left,FLOAT top,FLOAT right,FLOAT bottom)
{
    composition_brush *b=part->owner;
    if (b->closed) return RO_E_CLOSED;
    b->left_scale=left; b->top_scale=top; b->right_scale=right; b->bottom_scale=bottom;
    return S_OK;
}
static HRESULT WINAPI grid_scale(brush_part *part,FLOAT f)
{ return grid_scales(part,f,f,f,f); }
#define BASE_BRUSH brush_query,brush_add,brush_drop,brush_ids,brush_class,brush_trust
#define PAIR(field) surface_get_##field,surface_put_##field
static const void *const mask_methods[]={BASE_BRUSH,mask_get,mask_put,PAIR(source)};
static const void *const nine_methods[]={BASE_BRUSH,PAIR(bottom),PAIR(bottom_scale),PAIR(hollow),
    PAIR(left),PAIR(left_scale),PAIR(right),PAIR(right_scale),PAIR(source),PAIR(top),PAIR(top_scale),
    grid_inset,grid_insets,grid_scale,grid_scales};
static const void *const linear_methods[]={BASE_BRUSH,PAIR(end),PAIR(start)};
static const void *const gradient_methods[]={BASE_BRUSH,PAIR(anchor),PAIR(center),gradient_stops,
    PAIR(extend),PAIR(interpolation),PAIR(translation),PAIR(radians),PAIR(degrees),PAIR(scale),PAIR(matrix)};
#undef PAIR
#undef BASE_BRUSH
static HRESULT composite_brush(compositor_part *part,const IID *iid,const void *const *methods,IInspectable **out)
{
    HRESULT hr=compositor_empty_color(&part->owner->main,out);
    if (FAILED(hr)) return hr;
    composition_brush *b=(void *)*out;
    b->special=iid;
    b->color.methods=methods;
    return S_OK;
}
static HRESULT WINAPI new_mask(compositor_part *part,IInspectable **out)
{ return composite_brush(part,&mask_id,mask_methods,out); }
static HRESULT WINAPI new_nine(compositor_part *part,IInspectable **out)
{
    HRESULT hr=composite_brush(part,&nine_id,nine_methods,out);
    return FAILED(hr) ? hr : grid_scale((brush_part *)*out,1);
}
static HRESULT WINAPI new_linear(compositor_part *part,IInspectable **out)
{
    static const IID vector={0xbf2e107e,0xf3db,0x56cd,{0x91,0xed,0xc1,0x12,0x94,6,0xd5,0x52}};
    HRESULT hr=composite_brush(part,&linear_id,linear_methods,out);
    if (FAILED(hr)) return hr;
    composition_brush *b=(void *)*out;
    b->transform=(brush_part){gradient_methods,b};
    b->end=(composition_point){1,0};
    b->scale=(composition_point){1,1};
    b->matrix=(struct brush_matrix){1,0,0,1,0,0};
    hr=create_composition_vector(&vector,L"Windows.UI.Composition.CompositionColorGradientStopCollection",&b->stops);
    if (FAILED(hr)) { brush_drop(&b->color); *out=NULL; }
    return hr;
}
