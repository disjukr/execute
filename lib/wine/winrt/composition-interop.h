/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The device owns one private reference to the projection. Every public
 * interface, including IClosable, shares the device's controlling IUnknown.
 * ABI reference https://gist.github.com/ahmed605/df3991e254da4825b4313dc9c8a8d6dd */
#include "../composition-paint.h"
#include "composition-extensions.h"
#include "composition-paint.inc"
#include "composition-program.inc"
#include "composition-matrix.inc"
#include "composition-outline.inc"
static HRESULT WINAPI projection_query(IUnknown *inner,REFIID iid,void **out)
{
    guest_compositor *obj=CONTAINING_RECORD(inner,guest_compositor,inner);
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (agile_same_guid(iid,&property_inspectable) || agile_same_guid(iid,&agile_marker) ||
        agile_same_guid(iid,&compositor_iid)) *out=&obj->main;
    else if (agile_same_guid(iid,&compositor_close_iid)) *out=&obj->closable;
    else {
        for (UINT i=0;i<ARRAYSIZE(compositor_parts);++i)
            if (agile_same_guid(iid,&compositor_parts[i].iid)) { *out=&obj->parts[i]; break; }
        if (!*out) return E_NOINTERFACE;
    }
    IUnknown_AddRef(obj->controller);
    return S_OK;
}
static ULONG WINAPI projection_add(IUnknown *inner)
{
    return InterlockedIncrement(&CONTAINING_RECORD(inner,guest_compositor,inner)->refs);
}
static ULONG WINAPI projection_drop(IUnknown *inner)
{
    guest_compositor *obj=CONTAINING_RECORD(inner,guest_compositor,inner);
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) { WindowsDeleteString(obj->comment); string_free(obj); }
    return refs;
}
static const IUnknownVtbl projection_methods={projection_query,projection_add,projection_drop};
static HRESULT WINAPI create_interop(IInspectable *factory,IUnknown *renderer,IUnknown *callback,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    HMODULE mod=GetModuleHandleW(L"dcomp.dll");
    HRESULT (WINAPI *create)(IUnknown *,IUnknown *,IUnknown *,IUnknown **,REFIID,void **,const struct composition_callbacks *)=
        mod ? (void *)GetProcAddress(mod,"ExecuteCreateInteropCompositor") : NULL;
    if (!create) return E_NOINTERFACE;
    guest_compositor *obj=string_alloc(sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->main.lpVtbl=&compositor_vtbl.base;
    obj->closable.lpVtbl=&compositor_close_vtbl.base;
    obj->batches=NULL;
    obj->tid=GetCurrentThreadId();
    obj->sites=NULL;
    obj->comment=NULL;
    obj->rate=1.0f;
    for (UINT i=0;i<ARRAYSIZE(compositor_parts);++i)
        obj->parts[i]=(struct compositor_part){compositor_parts[i].methods,obj};
    obj->inner.lpVtbl=&projection_methods;
    obj->controller=NULL;
    obj->device=NULL;
    obj->refs=1;
    static const struct composition_callbacks callbacks={complete_batches,resolve_paint,resolve_outlines,resolve_clip_path,resolve_transform,compile_effect,resolve_shadow};
    HRESULT hr=create(renderer,callback,&obj->inner,&obj->controller,iid,out,&callbacks);
    if (FAILED(hr)) projection_drop(&obj->inner);
    else obj->device=obj->controller;
    return hr;
}
static HRESULT WINAPI interop_enabled(IInspectable *self,BOOLEAN *interop,BOOLEAN *expose)
{
    if (!interop || !expose) return E_POINTER;
    HMODULE mod=GetModuleHandleW(L"dcomp.dll");
    *interop=mod && GetProcAddress(mod,"ExecuteCreateInteropCompositor")!=NULL;
    *expose=FALSE;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    __typeof__(&create_interop) create;
    __typeof__(&interop_enabled) enabled;
} interop_methods={COMPOSITOR_BASE,create_interop,interop_enabled};
static IInspectable interop_factory={&interop_methods.base};
