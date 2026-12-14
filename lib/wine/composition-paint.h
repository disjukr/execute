/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Private, in-process ABI. The brush owns the surface for the duration of
 * the synchronous commit. No COM addresses cross into the browser. */
struct composition_paint {
    IUnknown *surface,*visual,*effect;
    float origin[2],extent[2];
    float color[4],insets[4];
    BOOL masked;
};
typedef BOOL (WINAPI *resolve_paint_fn)(IUnknown *,struct composition_paint *);
typedef HRESULT (WINAPI *emit_outline_fn)(void *,const float *,const float *,const UINT *,UINT);
typedef HRESULT (WINAPI *resolve_outlines_fn)(IUnknown *,emit_outline_fn,void *);
struct composition_shadow_paint {
    float color[4],x,y,sigma;
};
struct composition_program {
    UINT length,inputs;
    IUnknown *surfaces[8];
    BYTE data[4096];
};
struct composition_callbacks {
    void (WINAPI *complete)(IUnknown *);
    resolve_paint_fn paint;
    resolve_outlines_fn outlines,clip_path;
    BOOL (WINAPI *transform)(IUnknown *,float *);
    BOOL (WINAPI *effect)(IUnknown *,struct composition_program *);
    BOOL (WINAPI *shadow)(IUnknown *,struct composition_shadow_paint *);
};

/* Private creation tag. Only layer visuals expose ILayerVisual. */
static const IID execute_layer_creation_id={0x87132c17,0x0ca3,0x4c08,{0xbe,0x4d,0xd3,0x2f,0x63,0x31,0x88,0xb8}};
