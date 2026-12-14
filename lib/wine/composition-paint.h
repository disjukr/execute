/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Private, in-process ABI. The brush owns the surface for the duration of
 * the synchronous commit. No COM addresses cross into the browser. */
struct composition_paint {
    IUnknown *surface;
    float color[4],insets[4];
    BOOL masked;
};
typedef BOOL (WINAPI *resolve_paint_fn)(IUnknown *,struct composition_paint *);
typedef HRESULT (WINAPI *emit_outline_fn)(void *,const float *,const float *,const UINT *,UINT);
typedef HRESULT (WINAPI *resolve_outlines_fn)(IUnknown *,emit_outline_fn,void *);
struct composition_callbacks {
    void (WINAPI *complete)(IUnknown *);
    resolve_paint_fn paint;
    resolve_outlines_fn outlines;
    BOOL (WINAPI *transform)(IUnknown *,float *);
};
