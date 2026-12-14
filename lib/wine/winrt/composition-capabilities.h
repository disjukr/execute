/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Composition.CompositionCapabilities. The guest graphics
 * backend is selected once for a process; no capability changes are sent
 * while that backend remains bound. */
static const WCHAR caps_name[]=L"Windows.UI.Composition.CompositionCapabilities";
static const IID caps_statics_id={0xf7b7a86e,0x6416,0x49e5,{0x8d,0xdf,0xaf,0xe9,0x49,0xe2,0x05,0x62}};
static const IID caps_id={0x8253353e,0xb517,0x48bc,{0xb1,0xe8,0x4b,0x35,0x61,0xa2,0xe1,0x81}};
static IInspectable caps_factory,caps_statics;
struct composition_caps {
    IInspectable iface;
    LONG refs;
    struct list changed;
    BOOLEAN effects;
};
static BOOL caps_static(IInspectable *self) { return self==&caps_factory || self==&caps_statics; }
static ULONG WINAPI caps_addref(IInspectable *self)
{
    return caps_static(self) ? 2 : InterlockedIncrement(&((struct composition_caps *)self)->refs);
}
static ULONG WINAPI caps_release(IInspectable *self)
{
    if (caps_static(self)) return 1;
    struct composition_caps *caps=(void *)self;
    ULONG refs=InterlockedDecrement(&caps->refs);
    if (!refs) {
        release_typed_handlers(&caps->changed);
        string_free(caps);
    }
    return refs;
}
static HRESULT WINAPI caps_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    BOOL factory=caps_static(self);
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker) || agile_same_guid(iid,factory ? &property_factory : &caps_id))
        *out=factory ? &caps_factory : self;
    else if (factory && agile_same_guid(iid,&caps_statics_id)) *out=&caps_statics;
    else return E_NOINTERFACE;
    caps_addref(self);
    return S_OK;
}
static HRESULT WINAPI caps_ids(IInspectable *self,ULONG *count,IID **out)
{
    if (!out || !count) return E_POINTER;
    *count=0;
    BOOL factory=caps_static(self);
    if (!(*out=CoTaskMemAlloc(sizeof(IID)*(factory?2:1)))) return E_OUTOFMEMORY;
    (*out)[0]=factory ? property_factory : caps_id;
    if (factory) (*out)[1]=caps_statics_id;
    *count=factory?2:1;
    return S_OK;
}
static HRESULT WINAPI caps_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(caps_name,ARRAYSIZE(caps_name)-1,out);
}
static HRESULT WINAPI caps_add(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&((struct composition_caps *)self)->changed,handler,token);
}
static HRESULT WINAPI caps_remove(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&((struct composition_caps *)self)->changed,&token);
}
static HRESULT WINAPI caps_effects(IInspectable *self,BOOLEAN *result)
{
    if (!result) return E_POINTER;
    *result=((struct composition_caps *)self)->effects;
    return S_OK;
}
#define CAPS_BASE {caps_query,caps_addref,caps_release,caps_ids,caps_class,compositor_trust}
static const struct {
    IInspectableVtbl base;
    __typeof__(&caps_effects) supported,fast;
    __typeof__(&caps_add) add;
    __typeof__(&caps_remove) remove;
} caps_methods={CAPS_BASE,caps_effects,caps_effects,caps_add,caps_remove};

static HRESULT WINAPI caps_current(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct composition_caps *caps=string_alloc(sizeof(*caps));
    if (!caps) return E_OUTOFMEMORY;
    caps->iface.lpVtbl=&caps_methods.base;
    caps->refs=1;
    list_init(&caps->changed);
    HMODULE dxgi=GetModuleHandleW(L"dxgi.dll");
    caps->effects=dxgi && GetProcAddress(dxgi,"ExecuteDxgiFreezeSurfaceWithAlpha")!=NULL;
    *out=&caps->iface;
    return S_OK;
}
static HRESULT WINAPI caps_activate(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static const struct { IInspectableVtbl base; composition_create create; }
    caps_factory_methods={CAPS_BASE,caps_activate},caps_statics_methods={CAPS_BASE,caps_current};
static IInspectable caps_factory={&caps_factory_methods.base},caps_statics={&caps_statics_methods.base};
#undef CAPS_BASE
