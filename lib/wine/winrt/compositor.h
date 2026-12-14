/* Windows.UI.Composition.Compositor. ABI from Wine windows.ui.composition.idl.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef RO_E_CLOSED
#define RO_E_CLOSED ((HRESULT)0x80000013)
#endif
static const WCHAR compositor_name[]=L"Windows.UI.Composition.Compositor";
static const IID compositor_iid={0xb403ca50,0x7f8c,0x4e83,{0x98,0x5f,0xcc,0x45,6,0,0x36,0xd8}};
static const IID compositor_close_iid={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
static IInspectable compositor_factory,interop_factory;
static const IID interop_factory_id={0x22118adf,0x23f1,0x4801,{0xbc,0xfa,0x66,0xcb,0xf4,0x8c,0xc5,0x1b}};
static BOOL is_compositor_factory(IInspectable *iface)
{
    return iface==&compositor_factory || iface==&interop_factory;
}
typedef struct { FLOAT x,y; } composition_point;
struct compositor_part { const void *const *methods; struct guest_compositor *owner; };
typedef struct guest_compositor {
    IInspectable main,closable;
    struct compositor_part parts[9];
    HSTRING comment;
    FLOAT rate;
    LONG refs;
    IUnknown *device;
    IUnknown inner;
    IUnknown *controller;
} guest_compositor;

static HRESULT WINAPI compositor_close(IInspectable *iface);
static const struct compositor_close_table {
    IInspectableVtbl base;
    HRESULT (WINAPI *close)(IInspectable *);
} compositor_close_vtbl;

static guest_compositor *compositor_object(IInspectable *iface)
{
    return iface->lpVtbl==&compositor_close_vtbl.base ?
        CONTAINING_RECORD(iface,guest_compositor,closable) : CONTAINING_RECORD(iface,guest_compositor,main);
}

static ULONG WINAPI compositor_addref(IInspectable *iface)
{
    if (is_compositor_factory(iface)) return 2;
    guest_compositor *obj=compositor_object(iface);
    return obj->controller ? IUnknown_AddRef(obj->controller) : InterlockedIncrement(&obj->refs);
}

static HRESULT WINAPI compositor_close(IInspectable *iface)
{
    IUnknown *device=InterlockedExchangePointer((void **)&compositor_object(iface)->device,NULL);
    if (device && !compositor_object(iface)->controller) IUnknown_Release(device);
    return S_OK;
}

static BOOL compositor_closed(IInspectable *iface)
{
    return !InterlockedCompareExchangePointer((void **)&compositor_object(iface)->device,NULL,NULL);
}

static ULONG WINAPI compositor_release(IInspectable *iface)
{
    if (is_compositor_factory(iface)) return 1;
    guest_compositor *obj=compositor_object(iface);
    if (obj->controller) return IUnknown_Release(obj->controller);
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) {
        compositor_close(iface);
        string_free(obj);
    }
    return refs;
}

static HRESULT WINAPI compositor_query(IInspectable *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    BOOL factory=is_compositor_factory(iface);
    if (!factory && compositor_object(iface)->controller)
        return IUnknown_QueryInterface(compositor_object(iface)->controller,iid,out);
    if (factory && agile_same_guid(iid,&interop_factory_id)) *out=&interop_factory;
    else if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker) || agile_same_guid(iid,factory ? &property_factory : &compositor_iid))
        *out=factory ? &compositor_factory : &compositor_object(iface)->main;
    else if (!factory && agile_same_guid(iid,&compositor_close_iid))
        *out=&compositor_object(iface)->closable;
    if (!*out) return E_NOINTERFACE;
    compositor_addref(iface);
    return S_OK;
}

static HRESULT WINAPI compositor_iids(IInspectable *iface,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    BOOL factory=is_compositor_factory(iface);
    *out=CoTaskMemAlloc(2*sizeof(IID));
    if (!*out) return E_OUTOFMEMORY;
    (*out)[0]=factory ? property_factory : compositor_iid;
    (*out)[1]=factory ? interop_factory_id : compositor_close_iid;
    *count=2;
    return S_OK;
}

static HRESULT WINAPI compositor_class(IInspectable *iface,HSTRING *out)
{
    return WindowsCreateString(compositor_name,ARRAYSIZE(compositor_name)-1,out);
}

static HRESULT WINAPI compositor_trust(IInspectable *iface,TrustLevel *level)
{
    if (!level) return E_POINTER;
    *level=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI compositor_unsupported(IInspectable *iface,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return compositor_closed(iface) ? RO_E_CLOSED : E_NOTIMPL;
}
static HRESULT WINAPI compositor_enum(IInspectable *iface,UINT32 value,IInspectable **out)
{ return compositor_unsupported(iface,out); }
static HRESULT WINAPI compositor_arg(IInspectable *iface,void *arg,IInspectable **out)
{ return compositor_unsupported(iface,out); }
static HRESULT WINAPI compositor_args(IInspectable *iface,void *a,void *b,IInspectable **out)
{ return compositor_unsupported(iface,out); }
static HRESULT WINAPI compositor_insets(IInspectable *iface,FLOAT l,FLOAT t,FLOAT r,FLOAT b,IInspectable **out)
{ return compositor_unsupported(iface,out); }

static HRESULT new_projected_visual(IInspectable *iface,REFIID type,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    guest_compositor *obj=compositor_object(iface);
    if (compositor_closed(iface)) return RO_E_CLOSED;
    if (!obj->controller) return E_NOTIMPL;
    /* controller is the IDCompositionDevice v1 identity. */
    const void *const *methods=(const void *const *)obj->controller->lpVtbl;
    HRESULT (WINAPI *create)(IUnknown *,IUnknown **)=(void *)methods[7];
    IUnknown *native;
    HRESULT hr=create(obj->controller,&native);
    if (FAILED(hr)) return hr;
    hr=IUnknown_QueryInterface(native,type,(void **)out);
    IUnknown_Release(native);
    return hr;
}
static HRESULT WINAPI new_container(IInspectable *iface,IInspectable **out)
{
    static const IID id={0x02f6bc74,0xed20,0x4773,{0xaf,0xe6,0xd4,0x9b,0x4a,0x93,0xdb,0x32}};
    return new_projected_visual(iface,&id,out);
}
static HRESULT WINAPI new_sprite(IInspectable *iface,IInspectable **out)
{
    static const IID id={0x08e05581,0x1ad1,0x4f97,{0x97,0x57,0x40,0x2d,0x76,0xe4,0x23,0x3b}};
    return new_projected_visual(iface,&id,out);
}
#include "composition-easing.h"
#include "composition-value.h"
#include "composition-properties.h"
#include "composition-surface.h"
#include "composition-brush.h"
#include "composition-surface-brush.h"
#include "composition-effects.h"
#include "composition-animation.h"

#define COMPOSITOR_BASE {compositor_query,compositor_addref,compositor_release,compositor_iids,compositor_class,compositor_trust}
static const struct compositor_close_table compositor_close_vtbl={COMPOSITOR_BASE,compositor_close};
typedef HRESULT (WINAPI *composition_create)(IInspectable *,IInspectable **);
static const struct {
    IInspectableVtbl base;
    composition_create color_animation,color_brush;
    HRESULT (WINAPI *color)(IInspectable *,UINT32,IInspectable **);
    composition_create container;
    HRESULT (WINAPI *bezier)(IInspectable *,composition_point,composition_point,IInspectable **);
    HRESULT (WINAPI *effect)(IInspectable *,void *,IInspectable **);
    HRESULT (WINAPI *effects)(IInspectable *,void *,void *,IInspectable **);
    composition_create expression;
    HRESULT (WINAPI *expression_string)(IInspectable *,void *,IInspectable **);
    composition_create clip;
    HRESULT (WINAPI *insets)(IInspectable *,FLOAT,FLOAT,FLOAT,FLOAT,IInspectable **);
    composition_create linear,properties,quaternion,scalar;
    HRESULT (WINAPI *batch)(IInspectable *,UINT32,IInspectable **);
    composition_create sprite,surface;
    HRESULT (WINAPI *surface_brush)(IInspectable *,void *,IInspectable **);
    composition_create target,vector2,vector3,vector4;
    HRESULT (WINAPI *commit_batch)(IInspectable *,UINT32,IInspectable **);
} compositor_vtbl={
    COMPOSITOR_BASE,compositor_unsupported,compositor_empty_color,compositor_color,new_container,
    compositor_bezier,simple_effect,new_effect,empty_expression,new_expression,
    compositor_unsupported,compositor_insets,compositor_linear,new_composition_properties,compositor_unsupported,
    new_scalar_animation,compositor_enum,new_sprite,empty_surface_brush,new_surface_brush,
    compositor_unsupported,new_vector2_animation,new_vector3_animation,new_vector4_animation,compositor_enum
};

static HRESULT WINAPI compositor_activate(IInspectable *iface,IInspectable **out)
{
    static const IID device_iid={0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,4,7,0xf3}};
    if (!out) return E_POINTER;
    *out=NULL;
    HMODULE mod=GetModuleHandleW(L"dcomp.dll");
    if (!mod) mod=LoadLibraryW(L"dcomp.dll");
    if (!mod) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *create)(IUnknown *,REFIID,void **)=(void *)GetProcAddress(mod,"DCompositionCreateDevice");
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    guest_compositor *obj=string_alloc(sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    HRESULT hr=create(NULL,&device_iid,(void **)&obj->device);
    if (FAILED(hr)) { string_free(obj); return hr; }
    obj->controller=NULL;
    obj->main.lpVtbl=&compositor_vtbl.base;
    obj->closable.lpVtbl=&compositor_close_vtbl.base;
    obj->refs=1;
    *out=&obj->main;
    return S_OK;
}

static const struct {
    IInspectableVtbl base;
    composition_create activate;
} compositor_factory_vtbl={COMPOSITOR_BASE,compositor_activate};
static IInspectable compositor_factory={&compositor_factory_vtbl.base};
#include "composition-interop.h"
#undef COMPOSITOR_BASE
