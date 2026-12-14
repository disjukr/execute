/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Secondary interfaces of the interop compositor. */
#include <float.h>
#include "composition-graphics.h"
typedef struct compositor_part compositor_part;
#include "composition-implicit.h"
#include "composition-composite-brush.h"
static HRESULT WINAPI part_query(compositor_part *part,REFIID iid,void **out)
{ return IUnknown_QueryInterface(part->owner->controller,iid,out); }
static ULONG WINAPI part_add(compositor_part *part)
{ return IUnknown_AddRef(part->owner->controller); }
static ULONG WINAPI part_drop(compositor_part *part)
{ return IUnknown_Release(part->owner->controller); }
static HRESULT WINAPI part_ids(compositor_part *part,ULONG *count,IID **out)
{ return compositor_iids(&part->owner->main,count,out); }
static HRESULT WINAPI part_class(compositor_part *part,HSTRING *out)
{ return compositor_class(&part->owner->main,out); }
static HRESULT WINAPI part_trust(compositor_part *part,TrustLevel *out)
{ return compositor_trust(&part->owner->main,out); }
static HRESULT WINAPI part_unavailable(compositor_part *part,...)
{ return compositor_closed(&part->owner->main) ? RO_E_CLOSED : E_NOTIMPL; }
static HRESULT WINAPI part_comment(compositor_part *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    return WindowsDuplicateString(part->owner->comment,out);
}
static HRESULT WINAPI part_set_comment(compositor_part *part,HSTRING value)
{
    HSTRING copy;
    HRESULT hr=WindowsDuplicateString(value,&copy);
    if (FAILED(hr)) return hr;
    WindowsDeleteString(part->owner->comment);
    part->owner->comment=copy;
    return S_OK;
}
static HRESULT WINAPI part_rate(compositor_part *part,FLOAT *out)
{
    if (!out) return E_POINTER;
    *out=part->owner->rate;
    return S_OK;
}
static HRESULT WINAPI part_set_rate(compositor_part *part,FLOAT value)
{
    if (!(value>=0 && value<=FLT_MAX)) return E_INVALIDARG;
    part->owner->rate=value;
    return S_OK;
}
static HRESULT WINAPI part_wallpaper(compositor_part *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    /* TryCreate returns null when there is no wallpaper source. */
    *out=NULL;
    return compositor_closed(&part->owner->main) ? RO_E_CLOSED : S_OK;
}
#include "composition-shadow.h"
#include "composition-light.h"
#include "composition-visual-surface.h"
static HRESULT WINAPI new_layer(struct compositor_part *part,IInspectable **out)
{
    return new_projected_visual(&part->owner->main,&execute_layer_creation_id,out);
}
#define PART_UNKNOWN part_query,part_add,part_drop
#define PART_BASE PART_UNKNOWN,part_ids,part_class,part_trust
static const void *const visual_surface_factory[]={PART_BASE,new_visual_surface};
static const void *const compositor2_methods[]={PART_BASE,new_ambient_light,part_unavailable,new_backdrop,part_unavailable,new_shadow,new_implicit,new_layer,new_mask,new_nine,part_unavailable,part_unavailable,new_step,step_with_count};
static const void *const compositor5_methods[]={PART_BASE,part_comment,part_set_comment,part_rate,part_set_rate,
                                                [10 ... 12]=part_unavailable,new_container_shape,part_unavailable,part_unavailable,
    empty_path_geometry,new_path_geometry,part_unavailable,new_rect_geometry,new_rounded_geometry,new_shape_visual,
    empty_sprite_shape,new_sprite_shape,part_unavailable,part_unavailable};
static const void *const compositor6_methods[]={PART_BASE,empty_geometric_clip,new_geometric_clip,part_unavailable,part_unavailable,boolean_animation};
static const void *const compositor_interop_methods[]={PART_UNKNOWN,part_unavailable,part_unavailable,create_graphics_device};
static const void *const wallpaper_methods[]={PART_BASE,part_wallpaper};
static const void *const surface_partner_methods[]={PART_UNKNOWN,[3 ... 5]=part_unavailable,surface_from_dcomp,[7 ... 63]=part_unavailable};
static const void *const partner_methods[]={PART_UNKNOWN,[3 ... 63]=part_unavailable};
static const void *const compositor4_methods[]={PART_BASE,compositor_empty_stop,compositor_stop,new_linear,[9 ... 11]=part_unavailable};
static const void *const compositor7_methods[]={PART_BASE,part_unavailable,part_unavailable,empty_rectangle,
    new_rectangle,rounded_rectangle};
#include "composition-island.h"
#include "composition-desktop.h"
#undef PART_BASE
#undef PART_UNKNOWN
static const struct { IID iid; const void *const *methods; } compositor_parts[]={
    {{0x29e691fa,0x4567,0x4dca,{0xb3,0x19,0xd0,0xf2,0x07,0xeb,0x68,0x07}},compositor_desktop_methods},
    {{0xd1d6b44a,0x72fa,0x4fa1,{0xba,0x27,0xa5,0xf2,0x07,0xcb,0x37,0xca}},compositor_islands_methods},
    {{0xcfa1658b,0x0123,0x4551,{0x88,0x91,0x89,0xbd,0xcc,0x40,0x32,0x2b}},visual_surface_factory},
    {{0x735081dc,0x5e24,0x45da,{0xa3,0x8f,0xe3,0x2c,0xc3,0x49,0xa9,0xa0}},compositor2_methods},
    {{0xae47e78a,0x7910,0x4425,{0xa4,0x82,0xa0,0x5b,0x75,0x8a,0xdc,0xe9}},compositor4_methods},
    {{0x48ea31ad,0x7fcd,0x4076,{0xa7,0x9c,0x90,0xcc,0x4b,0x85,0x2c,0x9b}},compositor5_methods},
    {{0x7a38b2bd,0xcec8,0x4eeb,{0x83,0x0f,0xd8,0xd0,0x7a,0xed,0xeb,0xc3}},compositor6_methods},
    {{0xd3483fad,0x9a12,0x53ba,{0xbf,0xc8,0x88,0xb7,0xff,0x79,0x77,0xc6}},compositor7_methods},
    {{0x25297d5c,0x3ad4,0x4c9c,{0xb5,0xcf,0xe3,0x6a,0x38,0x51,0x23,0x30}},compositor_interop_methods},
    {{0x0d8fb190,0xf122,0x5b8d,{0x9f,0xdd,0x54,0x3b,0x0d,0x8e,0xb7,0xf3}},wallpaper_methods},
    {{0x7bd36c9a,0x56ee,0x4fdd,{0xac,0x4e,0x76,0xbb,0xd1,0x6e,0xc8,0xe4}},partner_methods},
    {{0x9cbd9312,0x070d,0x4588,{0x9b,0xf3,0xbb,0xf5,0x28,0xcf,0x3e,0x84}},partner_methods},
    {{0x509eab63,0x6a73,0x4493,{0xb7,0xfe,0x80,0x00,0x6d,0xf8,0x79,0xc2}},surface_partner_methods},
};
_Static_assert(ARRAYSIZE(compositor_parts)<=ARRAYSIZE(((guest_compositor *)0)->parts),"projection capacity");
