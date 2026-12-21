/*
 * Browser HWND composition port. Interface IIDs and slot order follow the
 * pinned Wine dcomp.idl (the C vtable, with its reversed overload slots).
 * No native Windows DComp channel or DXGI device is fabricated here.
 */
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
#define COBJMACROS
#include "../../tests/fixtures/dxgi-software/texture.h"
#include <dxgi1_2.h>
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
#define COBJMACROS
#define INITGUID
#include <dxgi1_2.h>
#ifdef EXECUTE_TEST_DCOMP_D3D11_COM
#include <d3d11.h>
#undef DrawText
#include <d2d1_1.h>
#endif
#include <initguid.h>
#else
#define COBJMACROS
#define INITGUID
#include <d3d11.h>
#include <dxgi1_2.h>
#endif
#include <windows.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);
struct layer { UINT32 handle; float x, y; unsigned kind; };
_Static_assert(sizeof(struct layer)==16, "Composition record ABI");
unsigned CompositionCommit(const struct layer *, unsigned);

typedef const void *const *vtbl;
typedef struct device device;
typedef struct target target;
typedef struct visual visual;
typedef struct source source;
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
typedef struct software_surface software_surface;
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
typedef struct browser_raster browser_raster;
#endif
typedef struct gaussian gaussian;
typedef struct effect_group effect_group;
enum {OPACITY_LAYER=0, OPACITY_MULTIPLY=1, OPACITY_INHERIT=2}; /* compact wire enum */
typedef struct rectangle_clip rectangle_clip;
typedef struct transform transform;
struct affine { float v[6]; };
static const struct affine identity_affine={{1,0,0,1,0,0}};
struct clip_rect { float left,top,right,bottom; };
typedef struct device_iface { vtbl vt; device *owner; } device_iface;
#include "../composition-paint.h"
struct device {
    device_iface v1, v2, v3, desktop, notification, interop, diagnostics;
    IUnknown *callback, *projection;
    const struct composition_callbacks *callbacks;
    IUnknown **controller;
    HANDLE commit_event;
    LONG refs;
    ULONGLONG commit_generation;
    UINT completed_batch;
    UINT atlas_hint_width, atlas_hint_height;
    DWORD readback_tick, callback_thread;
    BOOL optimize_white_pixel, disable_d2d_preservation;
    target *targets;
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
    IDXGIDevice *renderer;
    software_surface *drawing;
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    IDXGIDevice *renderer;
    browser_raster *browser_drawing;
#else
    software_surface *drawing;
#endif
};
struct backdrop_interface { vtbl vt; target *owner; };
struct target {
    vtbl vt;
    ULONG refs;
    device *dev;
    target *next, *binding_next;
    HWND hwnd;
    HANDLE retained_share;
    unsigned share_key, plane;
    visual *root;
    struct backdrop_interface backdrop;
    IUnknown *background;
};
typedef struct visual_private { vtbl vt; visual *owner; } visual_private;
static const void *const visual_private_vt[];
struct projected_visual;
static HRESULT projection_visual_query(visual *,REFIID,void **);
static void projection_visual_dispose(struct projected_visual *);
static float projection_opacity(const visual *);
static HRESULT projection_resolve_clip(visual *);
#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
static HRESULT prepare_paint(visual *,unsigned *,unsigned *);
static UINT emit_paint(visual *,struct layer *);
#endif
struct visual {
    vtbl vt;
    visual_private priv;
    struct projected_visual *projection;
    HANDLE input_sink;
    BOOL snap_pixels,transparent;
    IUnknown *interaction;
    float relative_width, relative_height;
    ULONG refs;
    device *dev;
    float x, y;
    struct affine matrix,animated;
    BOOL has_animation;
    transform *transform;
    BOOL matrix_set;
    target *root_of;
    visual *parent, *children, *next, *prev;
    source *content;
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    software_surface *raster;
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    browser_raster *browser_raster;
#endif
    gaussian *blur;
    effect_group *effect;
    float opacity;
    BOOL visible;
    unsigned opacity_mode;
    unsigned interpolation,border_mode;
    rectangle_clip *clip;
    struct clip_rect clip_bounds;
    BOOL static_clip;
    HANDLE retained_share;
};
struct source {
    vtbl vt;
    ULONG refs;
    device *dev;
    HWND hwnd;
    HANDLE surface;
    IUnknown *swapchain;
};
struct gaussian {
    vtbl vt;
    ULONG refs;
    device *dev;
    float sigma;
};
struct effect_group {
    vtbl vt;
    ULONG refs;
    device *dev;
    float opacity;
};
struct rectangle_clip {
    vtbl vt;
    ULONG refs;
    device *dev;
    struct clip_rect bounds;
    float radii[4][2]; /* TL, TR, BR, BL; independent x and y radii */
};
/* Groups are immutable ordered lists of older same-device transforms. */
struct transform {
    vtbl vt;
    ULONG refs;
    device *dev;
    struct affine matrix;
    ULONGLONG evaluated;
    BOOL valid;
    unsigned depth, count;
    transform *children[];
};
static const void *const effect_group_vt[], *const matrix_vt[], *const translation_vt[], *const transform_group_vt[], *const device1_vt[], *const device2_vt[], *const device3_vt[], *const desktop_vt[],
    *const target_vt[], *const visual_vt[], *const source_vt[], *const gaussian_vt[], *const rectangle_clip_vt[];
static target *bound_targets; /* Checked across all devices in this process. */

static const IID unknown_iid = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID device_iid = {0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,4,7,0xf3}};
static const IID device2_iid = {0x75f6468d,0x1b8e,0x447c,{0x9b,0xc6,0x75,0xfe,0xa8,0x0b,0x5b,0x25}};
static const IID device3_iid = {0x0987cb06,0xf916,0x48bf,{0x8d,0x35,0xce,0x76,0x41,0x78,0x1b,0xd9}};
static const IID effect_iid = {0xec81b08f,0xbfcb,0x4e8d,{0xb1,0x93,0xa9,0x15,0x58,0x79,0x99,0xe8}};
static const IID effect_group_iid = {0xa7929a74,0xe6b2,0x4bd6,{0x8b,0x95,0x40,0x40,0x11,0x9c,0xa3,0x4d}};
static const IID filter_iid = {0x30c421d5,0x8cb2,0x4e9f,{0xb1,0x33,0x37,0xbe,0x27,0x0d,0x4a,0xc2}};
static const IID transform3d_iid = {0x71185722,0x246b,0x41f2,{0xaa,0xd1,0x04,0x43,0xf7,0xf4,0xbf,0xc2}};
static const IID transform_iid = {0xfd55faa7,0x37e0,0x4c20,{0x95,0xd2,0x9b,0xe4,0x5b,0xc3,0x3f,0x55}};
static const IID translation_iid = {0x06791122,0xc6f0,0x417d,{0x83,0x23,0x26,0x9e,0x98,0x7f,0x59,0x54}};
static const IID matrix_iid = {0x16cdff07,0xc503,0x419c,{0x83,0xf2,0x09,0x65,0xc7,0xaf,0x1f,0xa6}};
static const IID clip_iid = {0x64ac3703,0x9d3f,0x45ec,{0xa1,0x09,0x7c,0xac,0x0e,0x7a,0x13,0xa7}};
static const IID rectangle_clip_iid = {0x9842ad7d,0xd9cf,0x4908,{0xae,0xd7,0x48,0xb5,0x1d,0xa5,0xe7,0xc2}};
static const IID gaussian_iid = {0x45d4d0b7,0x1bd4,0x454e,{0x88,0x94,0x2b,0xfa,0x68,0x44,0x30,0x33}};
static const IID desktop_iid = {0x5f4633fe,0x1e08,0x4cb8,{0x8c,0x75,0xce,0x24,0x33,0x3f,0x56,2}};
/* Wine staging b70caa17 patches 0024/0026 (native differential ABI). */
static const IID partner_iid = {0xd14b6158,0xc3fa,0x4bce,{0x9c,0x1f,0xb6,0x1d,0x86,0x65,0xea,0xb0}};
static const IID batch_partner_iid = {0x28d6ad3d,0xee2a,0x4bcd,{0x94,0x19,0x7d,0x54,0x80,0x04,0x35,0xb1}};
static const IID interop_iid={0xe7894c70,0xaf56,0x4f52,{0xb3,0x82,0x4b,0x3c,0xd2,0x63,0xdc,0x6f}};
static const IID notification_iid = {0x6b556968,0x2d25,0x11e2,{0x99,0xf6,0x8b,0xc3,0x60,0x88,0x70,0x9b}};
static const IID target_iid = {0xeacdd04c,0x117e,0x4e17,{0x88,0xf4,0xd1,0xb1,0x2b,0x0e,0x3d,0x89}};
static const IID visual_iid = {0x4d93059d,0x097b,0x4651,{0x9a,0x60,0xf0,0xf2,0x51,0x16,0xe2,0xf3}};
static const IID visual2_iid = {0xe8de1639,0x4331,0x4b26,{0xbc,0x5f,0x6a,0x32,0x1d,0x34,0x7a,0x85}};
static const IID visual_debug_iid = {0xfed2b808,0x5eb4,0x43a0,{0xae,0xa3,0x35,0xf6,0x52,0x80,0xf9,0x1b}};
static const IID visual3_iid = {0x2775f462,0xb6c1,0x4015,{0xb0,0xbe,0xb3,0xe7,0xd6,0xa4,0x97,0x6d}};

static int same_iid(REFIID a, REFIID b)
{
    if (!a) return 0;
    const unsigned char *x=(const void *)a, *y=(const void *)b;
    for (unsigned i=0;i<sizeof(IID);++i) if (x[i]!=y[i]) return 0;
    return 1;
}
static void *allocate(SIZE_T size) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size); }
static void dispose(void *obj) { HeapFree(GetProcessHeap(), 0, obj); }
static ULONG retain(device *d) { return InterlockedIncrement(&d->refs); }
static ULONG drop(device *d)
{
    ULONG refs=InterlockedDecrement(&d->refs);
    if (!refs) {
        if (d->projection) {
            *d->controller=NULL;
            IUnknown_Release(d->projection);
        }
        if (d->callback) IUnknown_Release(d->callback);
        if (d->commit_event) CloseHandle(d->commit_event);
#if defined(EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE) || defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
        if (d->renderer) IDXGIDevice_Release(d->renderer);
#endif
        dispose(d);
    }
    return refs;
}
static ULONG WINAPI device_addref(device_iface *iface) { return retain(iface->owner); }
static ULONG WINAPI device_release(device_iface *iface) { return drop(iface->owner); }
static const IID diagnostics_id={0xa1a3c64a,0x224f,0x4a81,{0x97,0x73,0x4f,0x03,0xa8,0x9d,0x3c,0x6c}};
static HRESULT WINAPI device_query(device_iface *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    device *d=iface->owner;
    *out=NULL;
    if (same_iid(iid,&unknown_iid) || same_iid(iid,&device_iid)) *out=&d->v1;
    else if (same_iid(iid,&device2_iid)) *out=&d->v2;
    else if (d->projection && same_iid(iid,&interop_iid)) *out=&d->interop;
    else if (same_iid(iid,&diagnostics_id)) *out=&d->diagnostics;
    else if (same_iid(iid,&notification_iid)) *out=&d->notification;
    else if (d->v3.vt && same_iid(iid,&device3_iid)) *out=&d->v3;
    else if (same_iid(iid,&desktop_iid) || same_iid(iid,&partner_iid) ||
             same_iid(iid,&batch_partner_iid)) *out=&d->desktop;
    else if (d->projection) return IUnknown_QueryInterface(d->projection,iid,out);
    else return E_NOINTERFACE;
    retain(d);
    return S_OK;
}
static ULONG WINAPI source_addref(source *s) { return ++s->refs; }
static ULONG WINAPI source_release(source *s)
{
    ULONG refs=--s->refs;
    if (!refs) {
        if (s->surface) CloseHandle(s->surface);
        if (s->swapchain) IUnknown_Release(s->swapchain);
        drop(s->dev);
        dispose(s);
    }
    return refs;
}
static HRESULT WINAPI source_query(source *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid)) return E_NOINTERFACE;
    source_addref(s);
    *out=s;
    return S_OK;
}
static ULONG WINAPI gaussian_addref(gaussian *effect) { return ++effect->refs; }
static ULONG WINAPI gaussian_release(gaussian *effect)
{
    ULONG refs=--effect->refs;
    if (!refs) {
        drop(effect->dev);
        dispose(effect);
    }
    return refs;
}
static HRESULT WINAPI gaussian_query(gaussian *effect, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&effect_iid) &&
        !same_iid(iid,&filter_iid) && !same_iid(iid,&gaussian_iid)) return E_NOINTERFACE;
    gaussian_addref(effect);
    *out=effect;
    return S_OK;
}
static ULONG WINAPI effect_group_addref(effect_group *effect) { return ++effect->refs; }
static ULONG WINAPI effect_group_release(effect_group *effect)
{
    ULONG refs=--effect->refs;
    if (!refs) {
        drop(effect->dev);
        dispose(effect);
    }
    return refs;
}
static HRESULT WINAPI effect_group_query(effect_group *effect, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&effect_iid) &&
        !same_iid(iid,&effect_group_iid)) return E_NOINTERFACE;
    effect_group_addref(effect);
    *out=effect;
    return S_OK;
}
static ULONG WINAPI clip_addref(rectangle_clip *clip) { return ++clip->refs; }
static ULONG WINAPI clip_release(rectangle_clip *clip)
{
    ULONG refs=--clip->refs;
    if (!refs) {
        drop(clip->dev);
        dispose(clip);
    }
    return refs;
}
static HRESULT WINAPI clip_query(rectangle_clip *clip, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&clip_iid) && !same_iid(iid,&rectangle_clip_iid))
        return E_NOINTERFACE;
    clip_addref(clip);
    *out=clip;
    return S_OK;
}
static ULONG WINAPI transform_addref(transform *m) { return ++m->refs; }
static ULONG WINAPI transform_release(transform *m)
{
    ULONG refs=--m->refs;
    if (!refs) {
        for (unsigned i=0;i<m->count;++i) transform_release(m->children[i]);
        drop(m->dev);
        dispose(m);
    }
    return refs;
}
static HRESULT WINAPI transform_query(transform *m, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&effect_iid) &&
        !same_iid(iid,&transform3d_iid) && !same_iid(iid,&transform_iid) &&
        !(m->vt==matrix_vt && same_iid(iid,&matrix_iid)) &&
        !(m->vt==translation_vt && same_iid(iid,&translation_iid)))
        return E_NOINTERFACE;
    transform_addref(m);
    *out=m;
    return S_OK;
}
#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
#include "dcomp-browser-test.inc"
#else
#include "dcomp-raster.inc"
#endif
static ULONG WINAPI visual_addref(visual *v) { return ++v->refs; }
static HRESULT WINAPI visual_clear(visual *);
static ULONG WINAPI visual_release(visual *v)
{
    ULONG refs=--v->refs;
    if (!refs) {
        visual_clear(v);
        if (v->interaction) IUnknown_Release(v->interaction);
        if (v->projection) projection_visual_dispose(v->projection);
        if (v->content) source_release(v->content);
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
        if (v->raster) raster_release(v->raster);
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
        if (v->browser_raster) browser_raster_release(v->browser_raster);
#endif
        if (v->blur) gaussian_release(v->blur);
        if (v->effect) effect_group_release(v->effect);
        if (v->clip) clip_release(v->clip);
        if (v->transform) transform_release(v->transform);
        if (v->retained_share) CloseHandle(v->retained_share);
        if (v->input_sink) CloseHandle(v->input_sink);
        drop(v->dev);
        dispose(v);
    }
    return refs;
}
/* FrameworkUdk.System table 7 uses this separate visual interface for
 * layout. Its factors are relative to the parent, not a content transform. */
static const IID visual_private_iid = {0x2c4eef28,0x1bc0,0x4736,{0xb7,0xdd,0xb6,0x26,0x92,0xf9,0xbd,0x67}};
static HRESULT WINAPI visual_query(visual *v, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_iid(iid,&visual_private_iid)) *out=&v->priv;
    else if (same_iid(iid,&unknown_iid) || same_iid(iid,&visual_iid) || same_iid(iid,&visual2_iid) ||
             same_iid(iid,&visual_debug_iid) || same_iid(iid,&visual3_iid)) *out=v;
    else if (v->dev->projection) {
        static const IID partners[]={
            {0xfe93b735,0xe574,0x4a5d,{0xa2,0x1a,0xf7,0x05,0xc2,0x19,0x45,0xfa}},
            {0xf2011fdf,0x3a34,0x4ec6,{0xae,0x59,0x2d,0xdd,0x1b,0xc9,0xb6,0xa1}},
            {0xc12a8aa7,0x363a,0x4145,{0x9c,0xc4,0xb0,0x11,0xda,0x24,0x7d,0x4e}}
        };
        for (UINT i=0;i<ARRAYSIZE(partners);i++) {
            if (same_iid(iid,&partners[i])) {
                *out=v;
                visual_addref(v);
                return S_OK;
            }
        }
        return projection_visual_query(v,iid,out);
    }
    else return E_NOINTERFACE;
    visual_addref(v);
    return S_OK;
}
static BOOL finite_float(float value)
{
    union {float f; unsigned u;} bits={.f=value};
    return (bits.u & 0x7f800000)!=0x7f800000;
}
static HRESULT WINAPI private_query(visual_private *p, REFIID iid, void **out)
{ return visual_query(p->owner,iid,out); }
static ULONG WINAPI private_addref(visual_private *p) { return visual_addref(p->owner); }
static ULONG WINAPI private_release(visual_private *p) { return visual_release(p->owner); }
/* FrameworkUdk DCompPrivates_SetVisualInput uses private visual slot 35.
 * Keep the old input route alive until the replacement has been validated. */
static HRESULT WINAPI visual_input(visual_private *p, HANDLE sink)
{
    HANDLE retained=NULL;
    if (sink) {
        unsigned reply[4];
        if ((UINT_PTR)sink>UINT_MAX) return E_INVALIDARG;
        if (!GuiRequest((HWND)sink,GUI_DCOMP_RETAIN_SHARED_TARGET,2,reply)) return E_NOTIMPL;
        if (reply[0]) return HRESULT_FROM_NT(reply[0]);
        retained=(HANDLE)(UINT_PTR)reply[1];
    }
    if (p->owner->input_sink) CloseHandle(p->owner->input_sink);
    p->owner->input_sink=retained;
    return S_OK;
}
static HRESULT WINAPI relative_width(visual_private *p, float width)
{
    if (!finite_float(width)) return E_INVALIDARG;
    p->owner->relative_width=width;
    return S_OK;
}
static HRESULT WINAPI relative_height(visual_private *p, float height)
{
    if (!finite_float(height)) return E_INVALIDARG;
    p->owner->relative_height=height;
    return S_OK;
}
static HRESULT WINAPI visual_x(visual *v, float x)
{
    if (!finite_float(x)) return E_INVALIDARG;
    v->x=x;
    return S_OK;
}
static HRESULT WINAPI visual_y(visual *v, float y)
{
    if (!finite_float(y)) return E_INVALIDARG;
    v->y=y;
    return S_OK;
}
static BOOL valid_matrix(const struct affine *matrix)
{
    if (!matrix) return FALSE;
    for (unsigned i=0;i<6;++i) if (!finite_float(matrix->v[i])) return FALSE;
    return TRUE;
}
static HRESULT create_transform(device_iface *iface, vtbl table, transform **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    transform *m=allocate(sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    m->vt=table;
    m->refs=1;
    m->dev=iface->owner;
    m->matrix=identity_affine;
    retain(m->dev);
    *out=m;
    return S_OK;
}
static HRESULT WINAPI create_matrix(device_iface *iface, transform **out)
{
    return create_transform(iface,matrix_vt,out);
}
static HRESULT WINAPI create_translation(device_iface *iface, transform **out)
{
    return create_transform(iface,translation_vt,out);
}
static BOOL owned_transform(const device *dev, const transform *m)
{
    return m && (m->vt==matrix_vt || m->vt==translation_vt || m->vt==transform_group_vt) && m->dev==dev;
}
static HRESULT set_translation(transform *m, unsigned component, float value)
{
    if (!finite_float(value)) return E_INVALIDARG;
    m->matrix.v[component]=value;
    return S_OK;
}
static HRESULT WINAPI transform_x(transform *m, float x) { return set_translation(m,4,x); }
static HRESULT WINAPI transform_y(transform *m, float y) { return set_translation(m,5,y); }
static HRESULT WINAPI create_transform_group(device_iface *iface, transform *const *members,
                                             unsigned count, transform **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!members || !count) return E_INVALIDARG;
    if (count>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
    unsigned depth=0;
    device *d=iface->owner;
    for (unsigned i=0;i<count;++i) {
        const transform *m=members[i];
        if (!owned_transform(d,m)) return E_INVALIDARG;
        if (depth<=m->depth) depth=m->depth+1;
    }
    /* Reconstruction and last-release only recurse over this bounded DAG. */
    if (depth>64) return E_OUTOFMEMORY;
    transform *group=allocate(sizeof(*group)+sizeof(*group->children)*count);
    if (!group) return E_OUTOFMEMORY;
    group->vt=transform_group_vt;
    group->refs=1;
    group->dev=d;
    group->depth=depth;
    group->count=count;
    retain(d);
    for (unsigned i=0;i<count;++i) {
        group->children[i]=members[i];
        transform_addref(members[i]);
    }
    *out=group;
    return S_OK;
}
static HRESULT WINAPI matrix_set(transform *m, const struct affine *matrix)
{
    if (!valid_matrix(matrix)) return E_INVALIDARG;
    m->matrix=*matrix;
    return S_OK;
}
static HRESULT WINAPI matrix_set_element(transform *m, unsigned row, unsigned column, float value)
{
    if (row>=3 || column>=2 || !finite_float(value)) return E_INVALIDARG;
    m->matrix.v[row*2+column]=value;
    return S_OK;
}
static HRESULT WINAPI visual_transform(visual *v, transform *m)
{
    if (m && !owned_transform(v->dev,m)) return E_INVALIDARG;
    if (m) transform_addref(m);
    if (v->transform) transform_release(v->transform);
    v->transform=m;
    v->matrix_set=FALSE;
    return S_OK;
}
static HRESULT WINAPI visual_matrix(visual *v, const struct affine *matrix)
{
    if (!valid_matrix(matrix)) return E_INVALIDARG;
    v->matrix=*matrix;
    if (v->transform) transform_release(v->transform);
    v->transform=NULL;
    v->matrix_set=TRUE;
    return S_OK;
}
/* The public clip APIs clamp finite local coordinates to ±2^21. */
#define CLIP_LIMIT 2097152.0f
static float clamp_clip(float value)
{
    return value<-CLIP_LIMIT ? -CLIP_LIMIT : value>CLIP_LIMIT ? CLIP_LIMIT : value;
}
static HRESULT WINAPI create_rectangle_clip(device_iface *iface, rectangle_clip **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    rectangle_clip *clip=allocate(sizeof(*clip));
    if (!clip) return E_OUTOFMEMORY;
    *clip=(rectangle_clip){.vt=rectangle_clip_vt,.refs=1,.dev=iface->owner,
                           .bounds={-CLIP_LIMIT,-CLIP_LIMIT,CLIP_LIMIT,CLIP_LIMIT}};
    retain(clip->dev);
    *out=clip;
    return S_OK;
}
static HRESULT set_clip_edge(float *edge, float value)
{
    if (!finite_float(value)) return E_INVALIDARG;
    *edge=clamp_clip(value);
    return S_OK;
}
static HRESULT WINAPI clip_left(rectangle_clip *clip, float value) { return set_clip_edge(&clip->bounds.left,value); }
static HRESULT WINAPI clip_top(rectangle_clip *clip, float value) { return set_clip_edge(&clip->bounds.top,value); }
static HRESULT WINAPI clip_right(rectangle_clip *clip, float value) { return set_clip_edge(&clip->bounds.right,value); }
static HRESULT WINAPI clip_bottom(rectangle_clip *clip, float value) { return set_clip_edge(&clip->bounds.bottom,value); }
static HRESULT set_clip_radius(rectangle_clip *clip, unsigned corner, unsigned axis, float value)
{
    if (!finite_float(value)) return E_INVALIDARG;
    if (value<0) return E_NOTIMPL; /* No verified negative-radius geometry. */
    clip->radii[corner][axis]=clamp_clip(value);
    return S_OK;
}
#define RADIUS(name,corner,axis) \
    static HRESULT WINAPI clip_##name(rectangle_clip *clip, float v) { return set_clip_radius(clip,corner,axis,v); }
RADIUS(tlx,0,0) RADIUS(tly,0,1)
RADIUS(trx,1,0) RADIUS(try,1,1)
RADIUS(brx,2,0) RADIUS(bry,2,1)
RADIUS(blx,3,0) RADIUS(bly,3,1)
#undef RADIUS
static BOOL has_rounded_corners(const rectangle_clip *clip)
{
    if (!clip) return FALSE;
    for (unsigned i=0;i<4;++i) if (clip->radii[i][0]>0 && clip->radii[i][1]>0) return TRUE;
    return FALSE;
}
static BOOL nonoverlapping_corners(const rectangle_clip *clip)
{
    const double width=(double)clip->bounds.right-clip->bounds.left;
    const double height=(double)clip->bounds.bottom-clip->bounds.top;
    if (width<=0 || height<=0) return TRUE; /* Existing empty-clip semantics. */
    double rx[4],ry[4];
    for (unsigned i=0;i<4;++i) {
        BOOL active=clip->radii[i][0]>0 && clip->radii[i][1]>0;
        rx[i]=active ? clip->radii[i][0] : 0;
        ry[i]=active ? clip->radii[i][1] : 0;
    }
    return rx[0]+rx[1]<=width && rx[3]+rx[2]<=width &&
           ry[0]+ry[3]<=height && ry[1]+ry[2]<=height;
}
static HRESULT WINAPI visual_clip_object(visual *v, rectangle_clip *clip)
{
    if (clip && (clip->vt!=rectangle_clip_vt || clip->dev!=v->dev)) return E_INVALIDARG;
    if (clip) clip_addref(clip);
    if (v->clip) clip_release(v->clip);
    v->clip=clip;
    v->static_clip=FALSE;
    return S_OK;
}
static HRESULT WINAPI visual_clip_rect(visual *v, const struct clip_rect *bounds)
{
    if (!bounds || !finite_float(bounds->left) || !finite_float(bounds->top) ||
        !finite_float(bounds->right) || !finite_float(bounds->bottom)) return E_INVALIDARG;
    v->clip_bounds=(struct clip_rect){clamp_clip(bounds->left),clamp_clip(bounds->top),
                                     clamp_clip(bounds->right),clamp_clip(bounds->bottom)};
    if (v->clip) clip_release(v->clip);
    v->clip=NULL;
    v->static_clip=TRUE;
    return S_OK;
}
static HRESULT WINAPI visual_set_effect(visual *v, void *effect)
{
    gaussian *blur=NULL;
    effect_group *group=NULL;
    if (effect) {
        const vtbl table=*(const vtbl *)effect;
        if (table==gaussian_vt) {
            blur=effect;
            if (blur->dev!=v->dev) return E_INVALIDARG;
            gaussian_addref(blur);
        } else if (table==effect_group_vt) {
            group=effect;
            if (group->dev!=v->dev) return E_INVALIDARG;
            effect_group_addref(group);
        } else return E_INVALIDARG;
    }
    if (v->blur) gaussian_release(v->blur);
    if (v->effect) effect_group_release(v->effect);
    v->blur=blur;
    v->effect=group;
    return S_OK;
}
static HRESULT WINAPI visual_interpolation(visual *v, unsigned mode)
{
    if (mode!=0 && mode!=1 && mode!=UINT_MAX) return E_INVALIDARG;
    v->interpolation=mode;
    return S_OK;
}
static HRESULT WINAPI visual_border_mode(visual *v, unsigned mode)
{
    if (mode!=0 && mode!=1 && mode!=UINT_MAX) return E_INVALIDARG;
    v->border_mode=mode;
    return S_OK;
}
static HRESULT WINAPI visual_opacity_mode(visual *v, unsigned mode)
{
    if (mode!=OPACITY_LAYER && mode!=OPACITY_MULTIPLY && mode!=UINT_MAX) return E_INVALIDARG;
    v->opacity_mode=mode==UINT_MAX ? OPACITY_INHERIT : mode;
    return S_OK;
}
static HRESULT WINAPI visual_opacity(visual *v, float opacity)
{
    if (!finite_float(opacity)) return E_INVALIDARG;
    v->opacity=opacity<0 ? 0 : opacity>1 ? 1 : opacity;
    return S_OK;
}
static HRESULT WINAPI visual_visible(visual *v, BOOL visible)
{
    v->visible=!!visible;
    return S_OK;
}
static HRESULT WINAPI visual_depth(visual *v, unsigned mode)
{
    if (!mode || mode==UINT_MAX) return S_OK; /* tree order */
    return mode==1 || mode==3 ? E_NOTIMPL : E_INVALIDARG;
}
static HRESULT WINAPI visual_z(visual *v, float z)
{
    if (!finite_float(z)) return E_INVALIDARG;
    return z ? E_NOTIMPL : S_OK;
}
static HRESULT WINAPI visual_matrix_3d(visual *v, const float *m)
{
    if (!m) return E_INVALIDARG;
    for (unsigned i=0;i<16;i++) if (!finite_float(m[i])) return E_INVALIDARG;
    if (m[2] || m[3] || m[6] || m[7] || m[8] || m[9] || m[10]!=1 || m[11] || m[14] || m[15]!=1)
        return E_NOTIMPL;
    const struct affine matrix={{m[0],m[1],m[4],m[5],m[12],m[13]}};
    return visual_matrix(v,&matrix);
}
static HRESULT WINAPI visual_backface_visibility(visual *v, unsigned visibility)
{
    /* The desktop compositor draws both faces. Inheritance resolves to
     * visible because a hidden back face is not yet supported. */
    if (visibility==0 || visibility==UINT_MAX) return S_OK;
    return visibility==1 ? E_NOTIMPL : E_INVALIDARG;
}
static HRESULT WINAPI create_effect_group(device_iface *iface, effect_group **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    effect_group *effect=allocate(sizeof(*effect));
    if (!effect) return E_OUTOFMEMORY;
    *effect=(effect_group){effect_group_vt,1,iface->owner,1.0f};
    retain(effect->dev);
    *out=effect;
    return S_OK;
}
static HRESULT WINAPI effect_group_opacity(effect_group *effect, float opacity)
{
    if (!finite_float(opacity)) return E_INVALIDARG;
    effect->opacity=opacity<0 ? 0 : opacity>1 ? 1 : opacity;
    return S_OK;
}
static HRESULT WINAPI effect_group_transform_3d(effect_group *effect, IUnknown *transform)
{
    return transform ? E_NOTIMPL : S_OK; /* Null leaves the actual group transform disabled. */
}
static HRESULT WINAPI create_gaussian(device_iface *iface, gaussian **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    gaussian *effect=allocate(sizeof(*effect));
    if (!effect) return E_OUTOFMEMORY;
    *effect=(gaussian){gaussian_vt,1,iface->owner,3.0f};
    retain(effect->dev);
    *out=effect;
    return S_OK;
}
static HRESULT WINAPI gaussian_sigma(gaussian *effect, float amount)
{
    if (!finite_float(amount)) return E_INVALIDARG;
    /* Native accepts negative values, but the raster behavior for them has
     * not been verified. Support the documented nonnegative D2D range. */
    if (amount<0.0f || amount>250.0f) return E_NOTIMPL;
    effect->sigma=amount;
    return S_OK;
}
static HRESULT WINAPI gaussian_border(gaussian *effect, unsigned mode)
{
    if (!mode) return S_OK; /* D2D1_BORDER_MODE_SOFT */
    return mode==1 ? E_NOTIMPL : E_INVALIDARG;
}
#ifdef EXECUTE_DCOMP_SWAPCHAIN
__declspec(dllimport) HANDLE WINAPI ExecuteDxgiCompositionSurface(IUnknown *);
static HRESULT WINAPI create_handle_surface(device_iface *,HANDLE,void **);
#endif
static HRESULT WINAPI visual_set_content(visual *v, source *s)
{
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    software_surface *raster=s && s->vt==raster_vt ? (software_surface *)s : NULL;
    if (raster) {
        if (raster->dev!=v->dev) return E_INVALIDARG;
        s=NULL;
    }
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    browser_raster *raster=s && s->vt==browser_raster_vt ? (browser_raster *)s : NULL;
    if (raster) {
        if (raster->dev!=v->dev) return E_INVALIDARG;
        s=NULL;
    }
#endif
    BOOL owned=FALSE;
#ifdef EXECUTE_DCOMP_SWAPCHAIN
    if (s && s->vt!=source_vt) {
        IUnknown *content=(IUnknown *)s;
        HANDLE handle=ExecuteDxgiCompositionSurface(content);
        if (!handle) return E_INVALIDARG;
        HRESULT hr=create_handle_surface(&v->dev->v1,handle,(void **)&s);
        if (FAILED(hr)) return hr;
        IUnknown_AddRef(content);
        s->swapchain=content;
        owned=TRUE;
    }
#endif
    if (s && (s->vt!=source_vt || s->dev!=v->dev)) return E_INVALIDARG;
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    if (raster) raster_retain(raster);
    if (v->raster) raster_release(v->raster);
    v->raster=raster;
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    if (raster) browser_raster_retain(raster);
    if (v->browser_raster) browser_raster_release(v->browser_raster);
    v->browser_raster=raster;
#endif
    if (s && !owned) source_addref(s);
    if (v->content) source_release(v->content);
    v->content=s;
    return S_OK;
}
static HRESULT WINAPI visual_insert(visual *v, visual *child, BOOL above, visual *reference)
{
    if (!child || child->vt!=visual_vt || child->dev!=v->dev || child->parent || child->root_of ||
        (reference && (reference->vt!=visual_vt || reference->parent!=v))) return E_INVALIDARG;
    for (visual *p=v;p;p=p->parent) if (child==p) return E_INVALIDARG;
    visual *previous;
    if (reference) previous=above ? reference : reference->prev;
    /* With no reference, "above" means above no siblings (bottom).
     * The list is traversed back to front when composing a frame. */
    else if (!above) {
        previous=v->children;
        while (previous && previous->next) previous=previous->next;
    } else previous=NULL;
    child->parent=v;
    child->prev=previous;
    child->next=previous ? previous->next : v->children;
    if (child->next) child->next->prev=child;
    if (previous) previous->next=child;
    else v->children=child;
    visual_addref(child);
    return S_OK;
}
static HRESULT WINAPI visual_remove(visual *v, visual *child)
{
    if (!child || child->vt!=visual_vt || child->parent!=v) return E_INVALIDARG;
    if (child->prev) child->prev->next=child->next;
    else v->children=child->next;
    if (child->next) child->next->prev=child->prev;
    child->parent=child->next=child->prev=NULL;
    visual_release(child);
    return S_OK;
}
static HRESULT WINAPI visual_clear(visual *v)
{
    while (v->children) visual_remove(v,v->children);
    return S_OK;
}

static ULONG WINAPI target_addref(target *t) { return ++t->refs; }
static HRESULT WINAPI target_set_root(target *t, visual *v)
{
    if (v && (v->vt!=visual_vt || v->dev!=t->dev || v->parent ||
        (v->root_of && v->root_of!=t))) return E_INVALIDARG;
    if (v==t->root) return S_OK;
    if (t->root) {
        t->root->root_of=NULL;
        visual_release(t->root);
    }
    t->root=v;
    if (v) {
        v->root_of=t;
        visual_addref(v);
    }
    return S_OK;
}
static struct layer target_record(const target *t)
{
    return t->retained_share ? (struct layer){(UINT_PTR)t->retained_share,0,0,DCOMP_TARGET_SHARE}
                             : (struct layer){(UINT_PTR)t->hwnd,0,0,t->plane};
}
static ULONG WINAPI target_release(target *t)
{
    ULONG refs=--t->refs;
    if (!refs) {
        target **link=&t->dev->targets;
        while (*link!=t) link=&(*link)->next;
        *link=t->next;
        const struct layer clear=target_record(t);
        /* Hold the binding and handle through the broker round trip. A
         * competing new producer cannot publish before this clear. */
        CompositionCommit(&clear,1);
        link=&bound_targets;
        while (*link!=t) link=&(*link)->binding_next;
        *link=t->binding_next;
        target_set_root(t,NULL);
        if (t->background) IUnknown_Release(t->background);
        if (t->retained_share) CloseHandle(t->retained_share);
        drop(t->dev);
        dispose(t);
    }
    return refs;
}
static HRESULT WINAPI target_query(target *,REFIID,void **);
static HRESULT WINAPI backdrop_query(struct backdrop_interface *self,REFIID id,void **out)
{ return target_query(self->owner,id,out); }
static ULONG WINAPI backdrop_retain(struct backdrop_interface *self)
{ return target_addref(self->owner); }
static ULONG WINAPI backdrop_release(struct backdrop_interface *self)
{ return target_release(self->owner); }
static HRESULT WINAPI backdrop_get(struct backdrop_interface *self,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=self->owner->background;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI backdrop_set(struct backdrop_interface *self,IUnknown *brush)
{
    if (brush) IUnknown_AddRef(brush);
    IUnknown *previous=self->owner->background;
    self->owner->background=brush;
    if (previous) IUnknown_Release(previous);
    return S_OK;
}
static HRESULT WINAPI not_implemented(void *);
static const void *const backdrop_methods[]={backdrop_query,backdrop_retain,backdrop_release,
    not_implemented,not_implemented,not_implemented,backdrop_get,backdrop_set};
static HRESULT WINAPI target_query(target *t, REFIID iid, void **out)
{
    static const IID backdrop={0x397dafe4,0xb6c2,0x5bb9,{0x95,0x1d,0xf5,0x70,0x7d,0xe8,0xb7,0xbc}};
    static const IID inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (same_iid(iid,&unknown_iid) || same_iid(iid,&target_iid)) *out=t;
    else if (t->dev->projection && (same_iid(iid,&backdrop) || same_iid(iid,&inspectable))) {
        t->backdrop=(struct backdrop_interface){backdrop_methods,t};
        *out=&t->backdrop;
    } else return E_NOINTERFACE;
    target_addref(t);
    return S_OK;
}
static HRESULT WINAPI create_target(device_iface *iface, HWND hwnd, BOOL topmost, target **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!hwnd || (UINT_PTR)hwnd>UINT_MAX || !GuiRequest(hwnd,GUI_DCOMP_TARGET,0,NULL))
        return E_INVALIDARG;
    const unsigned plane=topmost ? DCOMP_TARGET_UPPER : DCOMP_TARGET_LOWER;
    for (target *t=bound_targets;t;t=t->binding_next)
        if (t->hwnd==hwnd && t->plane==plane) return E_ACCESSDENIED;
    target *t=allocate(sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    device *d=iface->owner;
    *t=(target){.vt=target_vt,.refs=1,.dev=d,.next=d->targets,
                .binding_next=bound_targets,.hwnd=hwnd,.plane=plane};
    bound_targets=d->targets=t;
    retain(d);
    *out=t;
    return S_OK;
}
static HRESULT WINAPI create_visual(device_iface *iface, visual **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    visual *v=allocate(sizeof(*v));
    if (!v) return E_OUTOFMEMORY;
    v->vt=visual_vt;
    v->priv=(visual_private){visual_private_vt,v};
    v->refs=1;
    v->opacity=1;
    v->visible=TRUE;
    v->opacity_mode=OPACITY_INHERIT;
    v->interpolation=UINT_MAX;
    v->border_mode=UINT_MAX;
    v->dev=iface->owner;
    retain(v->dev);
    *out=v;
    return S_OK;
}
static HRESULT WINAPI create_source(device_iface *iface, HWND hwnd, source **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!hwnd || (UINT_PTR)hwnd>UINT_MAX || !GuiRequest(hwnd,GUI_DCOMP_SOURCE,0,NULL))
        return E_INVALIDARG;
    source *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    *s=(source){source_vt,1,iface->owner,hwnd,NULL};
    retain(s->dev);
    *out=s;
    return S_OK;
}

static visual *next_visual(visual *v)
{
    if (v->children) return v->children;
    while (v && !v->next) v=v->parent;
    return v ? v->next : NULL;
}
/* D2D uses row vectors: a followed by b multiplies a * b. */
static struct affine follow_affine(struct affine a, struct affine b)
{
    const float *x=a.v,*y=b.v;
    return (struct affine){{
        (double)x[0]*y[0]+(double)x[1]*y[2], (double)x[0]*y[1]+(double)x[1]*y[3],
        (double)x[2]*y[0]+(double)x[3]*y[2], (double)x[2]*y[1]+(double)x[3]*y[3],
        (double)x[4]*y[0]+(double)x[5]*y[2]+y[4], (double)x[4]*y[1]+(double)x[5]*y[3]+y[5]
    }};
}
static BOOL evaluate_transform(transform *m, ULONGLONG generation)
{
    if (m->vt!=transform_group_vt) return TRUE;
    if (m->evaluated==generation) return m->valid;
    m->evaluated=generation;
    m->valid=FALSE;
    struct affine matrix=identity_affine;
    for (unsigned i=0;i<m->count;++i) {
        transform *child=m->children[i];
        if (!evaluate_transform(child,generation)) return FALSE;
        matrix=follow_affine(matrix,child->matrix);
        if (!valid_matrix(&matrix)) return FALSE;
    }
    m->matrix=matrix;
    return m->valid=TRUE;
}
static const struct affine *visual_affine(const visual *v)
{
    if (v->has_animation) return &v->animated;
    return v->transform ? &v->transform->matrix : v->matrix_set ? &v->matrix : &identity_affine;
}
static BOOL has_linear_transform(const visual *v)
{
    const float *m=visual_affine(v)->v;
    return m[0]!=1 || m[1]!=0 || m[2]!=0 || m[3]!=1;
}
static BOOL has_translation(const visual *v)
{
    const float *m=visual_affine(v)->v;
    return v->x!=0 || v->y!=0 || m[4]!=0 || m[5]!=0;
}
static BOOL has_opacity(const visual *v)
{
    return v->opacity_mode!=OPACITY_INHERIT || projection_opacity(v)!=1;
}
static HRESULT WINAPI commit(device_iface *iface)
{
    device *d=iface->owner;
    const ULONGLONG generation=++d->commit_generation;
    unsigned count=0, index=0, pixels=0;
    for (target *t=d->targets;t;t=t->next) {
        if (++count>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
        for (visual *v=t->root;v;v=next_visual(v)) {
            if (v->transform && !evaluate_transform(v->transform,generation)) return E_INVALIDARG;
            if (v->projection) {
                HRESULT hr=projection_resolve_clip(v);
                if (FAILED(hr)) return hr;
            }
            if (has_rounded_corners(v->clip)) {
                if (!nonoverlapping_corners(v->clip)) return E_NOTIMPL;
                if ((count+=4)>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
            }
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
            unsigned records=raster_records(v->raster);
            if (records && (++count>DCOMP_MAX_RECORDS ||
                (pixels+=records-1)>DCOMP_MAX_PIXEL_SLOTS)) return E_OUTOFMEMORY;
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
            if (v->projection && v->dev->callbacks) {
                HRESULT hr=prepare_paint(v,&count,&pixels);
                if (FAILED(hr)) return hr;
            }
            if (v->browser_raster && v->browser_raster->snapshot && ++count>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
#endif
            if ((has_linear_transform(v) && (count+=4)>DCOMP_MAX_RECORDS) ||
                (!has_linear_transform(v) && has_translation(v) && (count+=2)>DCOMP_MAX_RECORDS) ||
                ((v->clip || v->static_clip) && (count+=3)>DCOMP_MAX_RECORDS) ||
                (has_opacity(v) && (count+=2)>DCOMP_MAX_RECORDS) ||
                (v->interpolation!=UINT_MAX && (count+=2)>DCOMP_MAX_RECORDS) ||
                (v->border_mode!=UINT_MAX && (count+=2)>DCOMP_MAX_RECORDS) ||
                (v->retained_share && ++count>DCOMP_MAX_RECORDS) ||
                (v->content && ++count>DCOMP_MAX_RECORDS) ||
                (v->blur && v->blur->sigma>0 && (count+=2)>DCOMP_MAX_RECORDS)) return E_OUTOFMEMORY;
        }
    }
    if (!count) {
        if (d->callbacks) d->callbacks->complete(d->projection);
        return S_OK;
    }
    count+=pixels;
    struct layer *layers=allocate(sizeof(*layers)*count);
    if (!layers) return E_OUTOFMEMORY;
    for (target *t=d->targets;t;t=t->next) {
        layers[index++]=target_record(t);
        visual *v=t->root;
        while (v) {
            const float *m=visual_affine(v)->v;
            if (has_linear_transform(v) || has_translation(v)) {
                /* Local OffsetX/Y are applied BEFORE the 2D matrix. */
                float x=(double)m[0]*v->x+(double)m[2]*v->y+m[4];
                float y=(double)m[1]*v->x+(double)m[3]*v->y+m[5];
                if (v->snap_pixels) {
                    if (x>-8388608 && x<8388608) x=(INT)(x+(x<0?-0.5f:0.5f));
                    if (y>-8388608 && y<8388608) y=(INT)(y+(y<0?-0.5f:0.5f));
                }
                if (!finite_float(x) || !finite_float(y)) { dispose(layers); return E_INVALIDARG; }
                if (has_linear_transform(v)) {
                    layers[index++]=(struct layer){0,m[0],m[1],DCOMP_BEGIN_MATRIX};
                    layers[index++]=(struct layer){0,m[2],m[3],DCOMP_MATRIX_ROW_TWO};
                    layers[index++]=(struct layer){0,x,y,DCOMP_MATRIX_ROW_THREE};
                } else layers[index++]=(struct layer){0,x,y,DCOMP_BEGIN_TRANSLATION};
            }
            if (v->border_mode!=UINT_MAX)
                layers[index++]=(struct layer){0,v->border_mode,0,DCOMP_BEGIN_BORDER};
            if (v->clip || v->static_clip) {
                const struct clip_rect *bounds=v->clip ? &v->clip->bounds : &v->clip_bounds;
                const BOOL rounded=has_rounded_corners(v->clip);
                layers[index++]=(struct layer){0,bounds->left,bounds->top,rounded ? DCOMP_BEGIN_ROUNDED_CLIP : DCOMP_BEGIN_CLIP};
                layers[index++]=(struct layer){0,bounds->right,bounds->bottom,DCOMP_CLIP_BOUNDS};
                if (rounded) for (unsigned corner=0;corner<4;++corner)
                    layers[index++]=(struct layer){0,v->clip->radii[corner][0],v->clip->radii[corner][1],
                                                  DCOMP_CLIP_RADIUS_TL+corner};
            }
            if (v->interpolation!=UINT_MAX)
                layers[index++]=(struct layer){0,v->interpolation,0,DCOMP_BEGIN_INTERPOLATION};
            if (has_opacity(v))
                layers[index++]=(struct layer){0,projection_opacity(v),v->opacity_mode,DCOMP_BEGIN_OPACITY};
            if (v->blur && v->blur->sigma>0)
                layers[index++]=(struct layer){0,v->blur->sigma,0,DCOMP_BEGIN_BLUR};
            if (v->retained_share)
                layers[index++]=(struct layer){(UINT_PTR)v->retained_share,0,0,DCOMP_SOURCE_SHARE};
            if (v->content) {
                source *s=v->content;
                layers[index++]=s->surface ? (struct layer){(UINT_PTR)s->surface,0,0,DCOMP_SOURCE_SURFACE}
                                           : (struct layer){(UINT_PTR)s->hwnd,0,0,DCOMP_SOURCE_HWND};
            }
#ifndef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
            index+=write_raster_records(v->raster,layers+index);
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
            if (v->projection && v->dev->callbacks) index+=emit_paint(v,layers+index);
            if (v->browser_raster && v->browser_raster->snapshot)
                layers[index++]=(struct layer){v->browser_raster->snapshot,0,0,DCOMP_SOURCE_BROWSER_SNAPSHOT};
#endif
            if (v->children) { v=v->children; continue; }
            while (v) {
                if (v->blur && v->blur->sigma>0)
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_BLUR};
                if (has_opacity(v))
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_OPACITY};
                if (v->interpolation!=UINT_MAX)
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_INTERPOLATION};
                if (v->clip || v->static_clip)
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_CLIP};
                if (v->border_mode!=UINT_MAX)
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_BORDER};
                if (has_linear_transform(v) || has_translation(v))
                    layers[index++]=(struct layer){0,0,0,DCOMP_END_TRANSFORM};
                if (v->next) { v=v->next; break; }
                v=v->parent;
            }
        }
    }
    BOOL ok=CompositionCommit(layers,count);
    dispose(layers);
    if (ok) {
        ++d->completed_batch;
        if (d->commit_event) SetEvent(d->commit_event);
        if (d->callbacks) d->callbacks->complete(d->projection);
    }
    return ok ? S_OK : E_FAIL;
}
/* FrameworkUdk's batch query forwards the submitted and processed batch
 * IDs to partner slots 45 and 46. CompositionCommit is synchronous here.
 * Failed validation and empty commits never submit a batch. */
static HRESULT WINAPI query_batch(device_iface *iface,UINT *out)
{
    if (!out) return E_INVALIDARG;
    *out=iface->owner->completed_batch;
    return S_OK;
}

static HRESULT WINAPI set_commit_event(device_iface *iface,HANDLE event)
{
    device *d=iface->owner;
    HANDLE retained=NULL;
    if (event) {
        unsigned reply[4];
        if ((UINT_PTR)event>UINT_MAX) return E_INVALIDARG;
        if (!GuiRequest((HWND)event,GUI_DCOMP_RETAIN_SHARED_TARGET,1,reply)) return E_NOTIMPL;
        if (reply[0]) return HRESULT_FROM_NT(reply[0]);
        retained=(HANDLE)(UINT_PTR)reply[1];
    }
    if (d->commit_event) CloseHandle(d->commit_event);
    d->commit_event=retained;
    return S_OK;
}
static HRESULT WINAPI device_valid(device_iface *iface, BOOL *out)
{
    if (!out) return E_POINTER;
    *out=TRUE; /* Synchronous software backend, no device-loss state. */
    return S_OK;
}
static HRESULT WINAPI not_implemented(void *iface) { return E_NOTIMPL; }
static const void *const visual_private_vt[] = {
    private_query, private_addref, private_release,
    [3 ... 34]=not_implemented,
    [35]=visual_input,
    [36 ... 39]=not_implemented,
    [40]=relative_width, [41]=relative_height,
    [42 ... 63]=not_implemented
};
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
static HRESULT WINAPI create_factory(device_iface *iface, IUnknown *renderer, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
#endif
static HRESULT WINAPI no_surface(device_iface *iface, UINT width, UINT height, unsigned format, unsigned alpha, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_INVALIDARG; /* Direct surface creation requires a rendering device. */
}
static HRESULT WINAPI no_object(device_iface *iface, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI create_handle_surface(device_iface *iface, HANDLE handle, void **out)
{
    unsigned reply[4];
    if (!out) return E_POINTER;
    *out=NULL;
    if (!handle || (UINT_PTR)handle>UINT_MAX || !GuiRequest(handle,GUI_DCOMP_SURFACE_KEY,1,reply))
        return E_INVALIDARG;
    if (reply[0]) return HRESULT_FROM_NT(reply[0]);
    source *s=allocate(sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    *s=(source){source_vt,1,iface->owner,NULL,NULL};
    if (!DuplicateHandle((HANDLE)-1,handle,(HANDLE)-1,&s->surface,0,FALSE,DUPLICATE_SAME_ACCESS)) {
        dispose(s);
        return E_HANDLE;
    }
    retain(s->dev);
    *out=s;
    return S_OK;
}
static HRESULT WINAPI no_group(device_iface *iface, void **objects, UINT count, void **out)
{
    return no_object(iface,out);
}
typedef struct manipulation manipulation;
static HRESULT WINAPI create_shared_resource(device_iface *,REFIID,void **);
static HRESULT WINAPI resource_handle(device_iface *,manipulation *,HANDLE *);
static HRESULT WINAPI open_manipulation(device_iface *,HANDLE,BOOL,REFIID,void **);
static HRESULT WINAPI touch_config(device_iface *,UINT,UINT,UINT,manipulation **);
static HRESULT WINAPI touchpad_config(device_iface *,UINT,UINT,UINT,manipulation **);
static HRESULT WINAPI pen_config(device_iface *,UINT,UINT,UINT,manipulation **);
static HRESULT WINAPI from_shared_visual(device_iface *iface, HANDLE handle, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    const BOOL produce=same_iid(iid,&target_iid);
    if (!produce && !same_iid(iid,&visual_iid)) return open_manipulation(iface,handle,FALSE,iid,out);
    if (!handle || (UINT_PTR)handle>UINT_MAX) return E_INVALIDARG;
    unsigned reply[4];
    if (!GuiRequest((HWND)handle,GUI_DCOMP_OPEN_SHARE_GRAPH,0,reply)) return E_NOTIMPL;
    if (reply[0]) return HRESULT_FROM_NT(reply[0]);
    HANDLE retained=(HANDLE)(UINT_PTR)reply[1];
    if (!produce) {
        visual *v;
        HRESULT hr=create_visual(iface,&v);
        if (FAILED(hr)) { CloseHandle(retained); return hr; }
        v->retained_share=retained;
        *out=v;
        return S_OK;
    }
    /* One producer per share; any number of consumers can attach it. */
    for (target *t=bound_targets;t;t=t->binding_next) {
        if (t->share_key==reply[2]) { CloseHandle(retained); return E_ACCESSDENIED; }
    }
    target *t=allocate(sizeof(*t));
    if (!t) { CloseHandle(retained); return E_OUTOFMEMORY; }
    device *d=iface->owner;
    *t=(target){.vt=target_vt,.refs=1,.dev=d,.next=d->targets,
                .binding_next=bound_targets,.retained_share=retained,.share_key=reply[2]};
    bound_targets=d->targets=t;
    retain(d);
    *out=t;
    return S_OK;
}

#define TRANSFORMS create_translation,no_object,no_object,no_object,create_matrix,create_transform_group, \
    no_object,no_object,no_object,no_object,no_group,create_effect_group,create_rectangle_clip,no_object
/* Guest composition is synchronous. Frame boundaries and clock waits
 * share the performance counter epoch and a 60 Hz virtual desktop. */
typedef struct {
    LARGE_INTEGER last;
    DXGI_RATIONAL rate;
    LARGE_INTEGER current,frequency,next;
} frame_statistics;
static HRESULT WINAPI frame_times(device_iface *iface,frame_statistics *stats)
{
    if (!stats) return E_POINTER;
    if (!QueryPerformanceFrequency(&stats->frequency) || !QueryPerformanceCounter(&stats->current))
        return E_FAIL;
    const LONGLONG hz=stats->frequency.QuadPart,now=stats->current.QuadPart;
    if (hz<60) return E_FAIL;
    const LONGLONG phase=now%hz,second=now-phase,frame=phase*60/hz;
    stats->last.QuadPart=second+(frame*hz+59)/60;
    stats->next.QuadPart=second+((frame+1)*hz+59)/60;
    stats->rate=(DXGI_RATIONAL){60,1};
    return S_OK;
}
static HRESULT WINAPI flush_composition(device_iface *iface) { return S_OK; }
#define DEVICE_PREFIX device_query,device_addref,device_release,commit,flush_composition,frame_times
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
#define CREATE_SURFACE create_raster_surface
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
#define CREATE_SURFACE create_browser_surface
#else
#define CREATE_SURFACE no_surface
#endif
#define DEVICE2_PREFIX DEVICE_PREFIX,create_visual,create_factory,CREATE_SURFACE,no_surface,TRANSFORMS
static const void *const device1_vt[] = {
    DEVICE_PREFIX,create_target,create_visual,CREATE_SURFACE,no_surface,create_handle_surface,create_source,
    TRANSFORMS,device_valid
};
static const void *const device2_vt[] = {DEVICE2_PREFIX};
static const void *const device3_vt[] = {
    DEVICE2_PREFIX,create_gaussian,
    no_object,no_object,no_object,no_object,no_object,no_object,
    no_object,no_object,no_object,no_object,no_object,no_object
};
/* Inbox XAML uses the extended desktop partner ABI. The guest supplies a
 * synchronous channel, so Flush has no pending packets after Commit. */
static HRESULT WINAPI snap_animation_time(device_iface *iface)
{
    iface->owner->readback_tick=GetTickCount();
    return S_OK;
}
static HRESULT WINAPI register_callback_thread(device_iface *iface)
{
    iface->owner->callback_thread=GetCurrentThreadId();
    return S_OK;
}
static HRESULT WINAPI optimize_white(device_iface *iface,BOOL enable)
{
    iface->owner->optimize_white_pixel=!!enable;
    return S_OK;
}
static HRESULT WINAPI disable_preservation(device_iface *iface)
{
    iface->owner->disable_d2d_preservation=TRUE;
    return S_OK;
}
static UINT WINAPI maximum_texture_size(device_iface *iface)
{
#ifdef EXECUTE_TEST_DCOMP_BROWSER_TEXTURE
    return GRAPHICS_RENDER_TARGET_MAX_EDGE;
#else
    return DCOMP_RASTER_MAX_EDGE;
#endif
}
static HRESULT WINAPI synchronized_commit(device_iface *iface,HANDLE sync)
{
    if (sync) return E_NOTIMPL;
    return commit(iface);
}
static const void *const desktop_vt[] = {
    DEVICE2_PREFIX,create_target,create_handle_surface,create_source,
    create_shared_resource,resource_handle,from_shared_visual,
    [30 ... 31]=not_implemented,[32]=optimize_white,
    [33 ... 34]=not_implemented,[35]=disable_preservation,[36]=flush_composition,
    [37 ... 38]=not_implemented,touch_config,touchpad_config,pen_config,not_implemented,open_manipulation,not_implemented,[45]=query_batch,[46]=query_batch,
    [47 ... 56]=not_implemented,[57]=register_callback_thread,[58]=not_implemented,
    [59]=snap_animation_time,[60]=maximum_texture_size,
    [61 ... 68]=not_implemented,[69]=synchronized_commit
};
_Static_assert(sizeof(desktop_vt)/sizeof(*desktop_vt)==70,"Desktop partner method table");
/* XAML can reset the atlas hint to (0,0) on a size change. Dedicated
 * dirty-rectangle textures still use the exact requested extent. */
static HRESULT WINAPI hint_size(device_iface *iface, UINT width, UINT height)
{
    iface->owner->atlas_hint_width=width;
    iface->owner->atlas_hint_height=height;
    return S_OK;
}
/* IDCompositionDeviceDebug. Counters are off in the browser compositor. */
static HRESULT WINAPI disable_counters(device_iface *iface) { return S_OK; }
static const void *const diagnostics_vt[]={
    device_query,device_addref,device_release,not_implemented,disable_counters
};
static const void *const notification_vt[] = {
    device_query,device_addref,device_release,
    hint_size,not_implemented,set_commit_event,not_implemented,not_implemented,
    set_commit_event,not_implemented,not_implemented,not_implemented,not_implemented
};
static const void *const target_vt[] = {target_query,target_addref,target_release,target_set_root};
static const void *const source_vt[] = {source_query,source_addref,source_release};
static HRESULT WINAPI visual_set_interaction(visual *v,IUnknown *value)
{
    if (value) IUnknown_AddRef(value);
    IUnknown *old=v->interaction;
    v->interaction=value;
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT WINAPI visual_transparent(visual *v,BOOL value)
{ v->transparent=!!value; return S_OK; }
static HRESULT WINAPI visual_snap(visual *v,BOOL value)
{ v->snap_pixels=!!value; return S_OK; }
static HRESULT WINAPI visual_collection(visual *v,void **out);
static HRESULT WINAPI visual_disable_diagnostics(visual *v)
{ return S_OK; /* Neither diagnostic overlay is enabled by this backend. */ }
static const void *const visual_vt[] = {
    visual_query,visual_addref,visual_release,
    not_implemented,visual_x,not_implemented,visual_y, /* animated offset, constant offset */
    visual_transform,visual_matrix, /* transform object and matrix */
    not_implemented,visual_set_effect,visual_interpolation,visual_border_mode, /* parent, effect, interpolation, border */
    visual_clip_object,visual_clip_rect, /* clip object and rectangle */
    visual_set_content,visual_insert,visual_remove,visual_clear,
    not_implemented, /* composite mode */
    visual_opacity_mode,visual_backface_visibility,
    not_implemented,visual_disable_diagnostics,not_implemented,visual_disable_diagnostics,
    /* IDCompositionVisual3 inherits the four IDCompositionVisualDebug slots.
     * The SDK emits animated overloads before their constant counterparts. */
    visual_depth,not_implemented,visual_z,not_implemented,visual_opacity,
    visual_transform,visual_matrix_3d,visual_visible,
    [34 ... 41]=not_implemented,visual_set_interaction,visual_transparent,
    not_implemented,visual_collection,not_implemented,visual_snap
};
static const void *const matrix_vt[] = {
    transform_query,transform_addref,transform_release,
    matrix_set,not_implemented,matrix_set_element /* animated element, constant element */
};
static const void *const translation_vt[] = {
    transform_query,transform_addref,transform_release,
    not_implemented,transform_x,not_implemented,transform_y
};
static const void *const transform_group_vt[] = {
    transform_query,transform_addref,transform_release
};
static const void *const rectangle_clip_vt[] = {
    clip_query,clip_addref,clip_release,
    not_implemented,clip_left,not_implemented,clip_top,
    not_implemented,clip_right,not_implemented,clip_bottom,
    /* Animated overloads are separate; Win32 enumerates bottom-left first. */
    not_implemented,clip_tlx,not_implemented,clip_tly,
    not_implemented,clip_trx,not_implemented,clip_try,
    not_implemented,clip_blx,not_implemented,clip_bly,
    not_implemented,clip_brx,not_implemented,clip_bry
};
static const void *const effect_group_vt[] = {
    effect_group_query,effect_group_addref,effect_group_release,
    not_implemented,effect_group_opacity,effect_group_transform_3d
};
static const void *const gaussian_vt[] = {
    gaussian_query,gaussian_addref,gaussian_release,
    not_implemented, /* explicit filter inputs */
    not_implemented,gaussian_sigma,gaussian_border
};
static HRESULT make_device(IUnknown *renderer, REFIID iid, void **out, BOOL version3)
{
    if (!out) return E_POINTER;
    *out=NULL;
#if !defined(EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE) && !defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    if (renderer) return E_NOTIMPL; /* Requires real DXGI/D2D interop. */
#endif
    if (!same_iid(iid,&unknown_iid) && !same_iid(iid,&device_iid) &&
        !same_iid(iid,&device2_iid) && !same_iid(iid,&desktop_iid) &&
        !same_iid(iid,&partner_iid) && !same_iid(iid,&batch_partner_iid)) return E_NOINTERFACE;
    device *d=allocate(sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
#ifdef EXECUTE_TEST_DCOMP_SOFTWARE_TEXTURE
    if (renderer) {
        IDXGIDevice *dxgi=NULL;
        HRESULT hr=IUnknown_QueryInterface(renderer,&IID_IDXGIDevice,(void **)&dxgi);
        if (FAILED(hr) || !is_software_texture_device(dxgi)) {
            if (dxgi) IDXGIDevice_Release(dxgi);
            dispose(d);
            return E_NOTIMPL;
        }
        d->renderer=dxgi;
    }
#elif defined(EXECUTE_TEST_DCOMP_BROWSER_TEXTURE)
    if (renderer) {
        IDXGIDevice *dxgi=NULL;
        HRESULT hr=IUnknown_QueryInterface(renderer,&IID_IDXGIDevice,(void **)&dxgi);
        if (FAILED(hr) || !ExecuteDxgiAttestDevice(renderer,dxgi)) {
            if (dxgi) IDXGIDevice_Release(dxgi);
            dispose(d);
            return E_NOTIMPL;
        }
        d->renderer=dxgi;
    }
#endif
    d->v1=(device_iface){device1_vt,d};
    d->v2=(device_iface){device2_vt,d};
    if (version3) d->v3=(device_iface){device3_vt,d};
    d->desktop=(device_iface){desktop_vt,d};
    d->diagnostics=(device_iface){diagnostics_vt,d};
    d->notification=(device_iface){notification_vt,d};
    d->refs=1;
    HRESULT hr=device_query(&d->v1,iid,out);
    drop(d);
    return hr;
}
HRESULT WINAPI DCompositionCreateSurfaceHandle(DWORD access,SECURITY_ATTRIBUTES *attributes,HANDLE *out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (attributes) {
        if (attributes->nLength!=sizeof(*attributes)) return E_INVALIDARG;
        if (attributes->lpSecurityDescriptor || attributes->bInheritHandle)
            return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    }
    /* The same server-side object backs the native composition syscall. */
    LONG status=GuiRequest(NULL,GUI_DCOMP_CREATE_SURFACE,access,(unsigned *)out);
    return status<0 ? HRESULT_FROM_NT(status) : S_OK;
}

HRESULT WINAPI DCompositionCreateDevice(IUnknown *renderer, REFIID iid, void **out)
{
    return make_device(renderer,iid,out,FALSE);
}
HRESULT WINAPI DCompositionCreateDevice2(IUnknown *renderer, REFIID iid, void **out)
{
    return make_device(renderer,iid,out,FALSE);
}
HRESULT WINAPI DCompositionCreateDevice3(IUnknown *renderer, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    /* Native accepts the legacy Device and Desktop factory selectors;
     * consumers obtain the effects interface by QueryInterface. */
    if (!same_iid(iid,&device_iid) && !same_iid(iid,&desktop_iid)) return E_NOINTERFACE;
    return make_device(renderer,iid,out,TRUE);
}

/* Windows exposes this as ordinal 1040, not as a named export. Wine staging
 * dcomp tests 0019/0062 document the status, close and object type contract. */
HRESULT WINAPI DCompositionCreateSharedVisualHandle(HANDLE *out)
{
    if (!out) return (HRESULT)0xc000000d; /* STATUS_INVALID_PARAMETER */
    unsigned reply[4];
    *out=NULL;
    if (!GuiRequest(NULL,GUI_DCOMP_CREATE_SHARED,0,reply)) return (HRESULT)0xc00000bb;
    if (!reply[0]) *out=(HANDLE)(UINT_PTR)reply[1];
    return (HRESULT)reply[0];
}

/* Native ordinal 1038 returns Windows::UI::Composition::CSharedTarget.
 * For Event and Composition handles its observed contract is IUnknown
 * identity plus a duplicate that is closed on the final Release. It is
 * not IDCompositionTarget or a WinRT composition target. */
struct shared_target {
    vtbl vt;
    ULONG refs;
    HANDLE retained;
};
static ULONG WINAPI shared_target_retain(struct shared_target *target)
{
    return ++target->refs;
}
static ULONG WINAPI shared_target_drop(struct shared_target *target)
{
    ULONG refs=--target->refs;
    if (!refs) {
        CloseHandle(target->retained);
        dispose(target);
    }
    return refs;
}
static HRESULT WINAPI shared_target_query(struct shared_target *target, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&unknown_iid)) return E_NOINTERFACE;
    shared_target_retain(target);
    *out=target;
    return S_OK;
}
static const void *const shared_target_vt[] = {
    shared_target_query,shared_target_retain,shared_target_drop
};
HRESULT WINAPI DCompositionCreateTargetForHandle(HANDLE handle, void **out)
{
    if (!handle || !out) return E_INVALIDARG; /* Leave the out parameter untouched. */
    *out=NULL;
    unsigned reply[4];
    if ((UINT_PTR)handle>UINT_MAX ||
        !GuiRequest((HWND)handle,GUI_DCOMP_RETAIN_SHARED_TARGET,0,reply)) return E_NOTIMPL;
    if (reply[0]==0xc0000008) return S_OK; /* Native stale-handle case: no object. */
    if (reply[0]==0xc00000bb) return E_NOTIMPL; /* Other handle classes are not covered. */
    if (reply[0]) return HRESULT_FROM_NT(reply[0]);
    HANDLE retained=(HANDLE)(UINT_PTR)reply[1];
    struct shared_target *target=allocate(sizeof(*target));
    if (!target) {
        CloseHandle(retained);
        return E_OUTOFMEMORY;
    }
    *target=(struct shared_target){shared_target_vt,1,retained};
    *out=target;
    return S_OK;
}

/* The browser compositor uses a 60 Hz virtual desktop clock. A caller's
 * wait handles precede the clock in the returned wait index. */
DWORD WINAPI DCompositionWaitForCompositorClock(UINT count,const HANDLE *handles,DWORD timeout)
{
    if (count>=MAXIMUM_WAIT_OBJECTS || (count && !handles)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    frame_statistics stats;
    if (FAILED(frame_times(NULL,&stats))) { SetLastError(ERROR_GEN_FAILURE); return WAIT_FAILED; }
    LONGLONG hz=stats.frequency.QuadPart;
    DWORD tick=(DWORD)(((stats.next.QuadPart-stats.current.QuadPart)*1000+hz-1)/hz);
    DWORD wait=min(tick,timeout);
    if (count) {
        DWORD result=WaitForMultipleObjects(count,handles,FALSE,wait);
        if (result!=WAIT_TIMEOUT) return result;
    } else Sleep(wait);
    return timeout<tick ? WAIT_TIMEOUT : WAIT_OBJECT_0+count;
}

#include "dcomp-winrt-visual.inc"
#include "dcomp-manipulation.inc"
#include "dcomp-interop.inc"
