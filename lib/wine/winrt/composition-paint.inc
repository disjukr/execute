/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../composition-paint.h"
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
    if (color) {
        if (color->color.methods!=brush_color_methods) return FALSE;
        UINT32 c=color->value;
        if (!(c&255)) return FALSE;
        for (UINT i=0;i<4;i++) paint->color[i]=((c>>(((i+1)%4)*8))&255)/255.0f;
    } else for (UINT i=0;i<4;i++) paint->color[i]=1;
    if (!image) return TRUE;
    if (image->special==&nine_id) {
        paint->insets[0]=image->left;
        paint->insets[1]=image->top;
        paint->insets[2]=image->right;
        paint->insets[3]=image->bottom;
        image=paint_brush(image->source);
    }
    if (!image || !image->surface || !image->source || image->source->lpVtbl!=&winrt_surface_methods) return FALSE;
    paint->surface=((struct winrt_surface *)image->source)->native;
    return TRUE;
}
