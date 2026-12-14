/* SPDX-License-Identifier: LGPL-2.1-or-later */
static composition_brush *paint_brush(IInspectable *value)
{
    if (!value) return NULL;
    brush_part *part=(void *)value;
    if (part->methods!=brush_base_methods && part->methods!=brush_color_methods &&
        part->methods!=mask_methods && part->methods!=nine_methods &&
        part->methods!=surface_brush_methods && part->methods!=linear_methods &&
        part->methods!=effect_brush_methods) return NULL;
    return part->owner->closed ? NULL : part->owner;
}
/* Resolve ColorRGB channels from live Vector4 properties. Parameter
 * names and component order belong to the animation expression. */
static BOOL paint_token(const WCHAR **text,const WCHAR *word)
{
    while (**text==' ') ++*text;
    while (*word) {
        if (**text!=*word++) return FALSE;
        ++*text;
    }
    return TRUE;
}
static struct composition_entry *paint_member(struct composition_properties *obj,const WCHAR **text)
{
    for (struct composition_entry *e=obj->head;e;e=e->next) {
        const WCHAR *ptr=*text;
        if (paint_token(&ptr,WindowsGetStringRawBuffer(e->name,NULL)) && paint_token(&ptr,L".")) {
            *text=ptr;
            return e;
        }
    }
    return NULL;
}
static BOOL paint_expression(composition_brush *brush,float *rgba)
{
    if (!brush->properties) return FALSE;
    struct composition_properties *properties=(void *)brush->properties;
    for (struct animation_binding *b=properties->bindings;b;b=b->next) {
        const WCHAR *key=WindowsGetStringRawBuffer(b->key,NULL);
        if (!paint_token(&key,L"Color") || *key) continue;
        struct retained_animation *a=b->controller->animation;
        const WCHAR *ptr=WindowsGetStringRawBuffer(a->expression,NULL);
        if (!paint_token(&ptr,L"ColorRGB(")) continue;
        for (UINT i=0;i<4;i++) {
            struct composition_entry *param=paint_member(&a->parameters,&ptr);
            if (!param || !param->reference) return FALSE;
            composition_member *member=(void *)param->reference;
            if (member->methods!=property_object_methods && member->methods!=property_set_methods) return FALSE;
            struct composition_entry *entry=paint_member((void *)member->owner,&ptr);
            if (!entry || entry->type!=8) return FALSE;
            composition_vector4 v=entry->data.vector4;
            FLOAT channel;
            switch (*ptr++) {
                case 'X': channel=v.x; break;
                case 'Y': channel=v.y; break;
                case 'Z': channel=v.z; break;
                case 'W': channel=v.w; break;
                default: return FALSE;
            }
            rgba[(i+3)%4]=channel<0 ? 0 : channel>255 ? 1 : channel/255;
            if (!paint_token(&ptr,i==3 ? L")" : L",")) return FALSE;
        }
        return !*ptr;
    }
    return FALSE;
}
static BOOL WINAPI resolve_paint(IUnknown *input,struct composition_paint *paint)
{
    composition_brush *brush=paint_brush((IInspectable *)input);
    if (!brush) return FALSE;
    composition_brush *image=brush,*color=NULL;
    if (brush->special==&mask_id) {
        image=paint_brush(brush->mask);
        color=paint_brush(brush->source);
        if (!image || !color) return FALSE;
        paint->masked=TRUE;
    } else if (brush->color.methods==brush_color_methods) {
        image=NULL;
        color=brush;
    }
    if (color && color->special==&effect_brush_id) {
        paint->effect=(IUnknown *)&color->color;
        color=NULL;
    }
    if (color) {
        if (color->color.methods!=brush_color_methods) return FALSE;
        if (!paint_expression(color,paint->color)) {
            UINT32 c=color->value;
            for (UINT i=0;i<4;i++) paint->color[i]=((c>>(((i+1)%4)*8))&255)/255.0f;
        }
        if (!paint->color[3]) return FALSE;
    } else for (UINT i=0;i<4;i++) paint->color[i]=1;
    if (!image) return TRUE;
    if (image->special==&nine_id) {
        paint->insets[0]=image->left;
        paint->insets[1]=image->top;
        paint->insets[2]=image->right;
        paint->insets[3]=image->bottom;
        image=paint_brush(image->source);
    }
    if (!image || !image->surface || !image->source) return FALSE;
    if (image->source->lpVtbl!=&winrt_surface_methods) {
        composition_member *member=(void *)image->source;
        if (member->methods!=surface_marker_methods && member->methods!=visual_source_methods) return FALSE;
        struct visual_surface *view=(void *)member->owner;
        if (!view->source || !(view->size.x>0 && view->size.y>0)) return FALSE;
        paint->visual=(IUnknown *)view->source;
        paint->origin[0]=view->offset.x;
        paint->origin[1]=view->offset.y;
        paint->extent[0]=view->size.x;
        paint->extent[1]=view->size.y;
        return TRUE;
    }
    paint->surface=((struct winrt_surface *)image->source)->native;
    return TRUE;
}
