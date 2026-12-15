/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CoreWindow owns its UIContext. The public IUIContext is an opaque
 * identity, with no methods beyond IInspectable. */
static const WCHAR ui_context_name[]=L"Windows.UI.UIContext";
static const IID ui_context_statics_id={0x97473389,0x5b37,0x5c96,{0x9c,0x2b,0x0f,0xd2,0x9d,0x43,0xa6,0xc1}};
static const IID ui_context_id={0xbb5cfacd,0x5bd8,0x59d0,{0xa5,0x9e,0x1c,0x17,0xa4,0xd6,0xd2,0x43}};
static IInspectable ui_context_factory,ui_context_statics;
struct ui_context {
    IInspectable iface;
    LONG refs;
};
static BOOL ui_context_static(IInspectable *self) { return self==&ui_context_factory || self==&ui_context_statics; }
static ULONG WINAPI ui_context_addref(IInspectable *self)
{
    return ui_context_static(self) ? 2 : InterlockedIncrement(&((struct ui_context *)self)->refs);
}
static ULONG WINAPI ui_context_release(IInspectable *self)
{
    if (ui_context_static(self)) return 1;
    struct ui_context *ui_context=(void *)self;
    ULONG refs=InterlockedDecrement(&ui_context->refs);
    if (!refs) {
        string_free(ui_context);
    }
    return refs;
}
static HRESULT WINAPI ui_context_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    BOOL factory=ui_context_static(self);
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker) || agile_same_guid(iid,factory ? &property_factory : &ui_context_id))
        *out=factory ? &ui_context_factory : self;
    else if (factory && agile_same_guid(iid,&ui_context_statics_id)) *out=&ui_context_statics;
    else return E_NOINTERFACE;
    ui_context_addref(self);
    return S_OK;
}
static HRESULT WINAPI ui_context_ids(IInspectable *self,ULONG *count,IID **out)
{
    if (!out || !count) return E_POINTER;
    *count=0;
    BOOL factory=ui_context_static(self);
    if (!(*out=CoTaskMemAlloc(sizeof(IID)*(factory?2:1)))) return E_OUTOFMEMORY;
    (*out)[0]=factory ? property_factory : ui_context_id;
    if (factory) (*out)[1]=ui_context_statics_id;
    *count=factory?2:1;
    return S_OK;
}
static HRESULT WINAPI ui_context_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(ui_context_name,ARRAYSIZE(ui_context_name)-1,out);
}
#define CONTEXT_BASE {ui_context_query,ui_context_addref,ui_context_release,ui_context_ids,ui_context_class,compositor_trust}
static const IInspectableVtbl ui_context_methods=CONTEXT_BASE;
static HRESULT WINAPI ui_context_for_window(IInspectable *self,IUnknown *window,INT flags,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!window) return E_INVALIDARG;
    if (flags) return E_NOTIMPL;
    struct ui_context *context=string_alloc(sizeof(*context));
    if (!context) return E_OUTOFMEMORY;
    context->iface.lpVtbl=&ui_context_methods;
    context->refs=1;
    *out=&context->iface;
    return S_OK;
}
static HRESULT WINAPI context_activate(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static const struct { IInspectableVtbl base; composition_create create; }
    ui_context_factory_methods={CONTEXT_BASE,context_activate};
static HRESULT WINAPI ui_context_for_content(IInspectable *self,IInspectable *root,IInspectable **out);
static const struct {
    IInspectableVtbl base;
    __typeof__(&ui_context_for_content) for_content;
    __typeof__(&ui_context_for_window) for_window;
} ui_context_statics_methods={CONTEXT_BASE,ui_context_for_content,ui_context_for_window};
static IInspectable ui_context_factory={&ui_context_factory_methods.base},ui_context_statics={&ui_context_statics_methods.base};
#undef CONTEXT_BASE
