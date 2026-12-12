/* A guest HWND already gets activation from the Wine window server. Keep
 * controller lifetime local instead of opening a system input connection. */
static const WCHAR controller_name[]=L"Windows.UI.Internal.Input.ActivationController";
static const IID controller_statics={0xd91fd4d4,0x4fb2,0x516f,{0x93,0x8c,0xc2,0x7e,0x3a,0x1a,0xdd,0xd7}};
static const IID controller_closable={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
static const WCHAR delivery_name[]=L"Windows.UI.Internal.Input.WindowsMessageDelivery";
static const IID delivery_statics={0x51344833,0xa92f,0x5989,{0x87,0xed,0xe1,0x28,0x25,0,0xd7,0xc8}};
static const WCHAR delegation_name[]=L"Windows.UI.Internal.Input.InputDelegationInputObject";
static const IID delegation_statics={0x9f03be69,0xe03a,0x55d5,{0x81,0xf0,0xe4,0xff,0x27,0x65,0xd7,0x5c}};
static IInspectable controller_factory,delivery_factory,delegation_factory;
static BOOL controller_is_factory(IInspectable *self)
{
    return self==&delegation_factory || self==&controller_factory || self==&delivery_factory;
}
static const IID *controller_iid(IInspectable *self)
{
    if (self==&delegation_factory) return &delegation_statics;
    if (self==&delivery_factory) return &delivery_statics;
    return self==&controller_factory ? &controller_statics : &controller_closable;
}
struct window_controller {
    IInspectable iface;
    LONG refs;
    HWND window;
    IInspectable *factory;
    struct list events[3];
    LONG options[3];
};
static ULONG WINAPI controller_add(IInspectable *self)
{
    return controller_is_factory(self) ? 2 : InterlockedIncrement(&((struct window_controller *)self)->refs);
}
static ULONG WINAPI controller_release(IInspectable *self)
{
    if (controller_is_factory(self)) return 1;
    ULONG refs=InterlockedDecrement(&((struct window_controller *)self)->refs);
    if (!refs) {
        struct window_controller *object=(struct window_controller *)self;
        for (int i=0;i<3;i++) release_typed_handlers(&object->events[i]);
        string_free(self);
    }
    return refs;
}
static HRESULT WINAPI controller_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,controller_iid(self)))
        return E_NOINTERFACE;
    if (!controller_is_factory(self) && ((struct window_controller *)self)->factory==&delegation_factory && agile_same_guid(iid,&controller_closable)) return E_NOINTERFACE;
    *out=self;
    controller_add(self);
    return S_OK;
}
static HRESULT WINAPI controller_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!controller_is_factory(self) && ((struct window_controller *)self)->factory==&delegation_factory) {
        if (!count || !ids) return E_POINTER;
        *count=0;
        *ids=NULL;
        return S_OK;
    }
    return dragdrop_copy_iids(controller_iid(self),1,count,ids);
}
static HRESULT WINAPI controller_class(IInspectable *self,HSTRING *name)
{
    if (!controller_is_factory(self)) self=((struct window_controller *)self)->factory;
    if (self==&delegation_factory)
        return WindowsCreateString(delegation_name,ARRAYSIZE(delegation_name)-1,name);
    if (self==&delivery_factory)
        return WindowsCreateString(delivery_name,ARRAYSIZE(delivery_name)-1,name);
    return WindowsCreateString(controller_name,ARRAYSIZE(controller_name)-1,name);
}
static HRESULT WINAPI controller_close(IInspectable *self)
{
    InterlockedExchangePointer((void **)&((struct window_controller *)self)->window,NULL);
    return S_OK;
}
#define CONTROLLER_BASE {controller_query,controller_add,controller_release,controller_iids,controller_class,compositor_trust}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *close)(IInspectable *);
} controller_methods={CONTROLLER_BASE,controller_close};
static HRESULT WINAPI controller_try(IInspectable *self,HWND hwnd,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!hwnd || !GuiRequest(hwnd,GUI_IS_WINDOW,0,NULL)) return S_OK;
    struct window_controller *controller=string_alloc(sizeof(*controller));
    if (!controller) return E_OUTOFMEMORY;
    controller->iface.lpVtbl=&controller_methods.base;
    controller->refs=1;
    controller->window=hwnd;
    controller->factory=self;
    for (int i=0;i<3;i++) {
        list_init(&controller->events[i]);
        controller->options[i]=0;
    }
    *out=&controller->iface;
    return S_OK;
}
static HRESULT WINAPI controller_get(IInspectable *self,HWND hwnd,IInspectable **out)
{
    HRESULT hr=controller_try(self,hwnd,out);
    return SUCCEEDED(hr) && !*out ? HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) : hr;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,HWND,IInspectable **);
    HRESULT (WINAPI *try_get)(IInspectable *,HWND,IInspectable **);
} controller_statics_methods={CONTROLLER_BASE,controller_get,controller_try};
static IInspectable controller_factory={&controller_statics_methods.base};
/* Wine already delivers window messages for every live HWND. Expose that
 * existing association through the site's WindowsMessageDelivery object. */
static HRESULT WINAPI delivery_try(IInspectable *self,IInspectable *site,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!site || site->lpVtbl!=&input_site_vt) return E_INVALIDARG;
    return controller_try(self,input_site_owner(site)->hwnd,out);
}
static HRESULT WINAPI delivery_create(IInspectable *self,IInspectable *site,HWND hwnd,DWORD type,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!site || site->lpVtbl!=&input_site_vt) return E_INVALIDARG;
    if (input_site_owner(site)->hwnd!=hwnd) return E_NOTIMPL;
    return controller_get(self,hwnd,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *create)(IInspectable *,IInspectable *,HWND,DWORD,IInspectable **);
    HRESULT (WINAPI *try_get)(IInspectable *,IInspectable *,IInspectable **);
} delivery_methods={CONTROLLER_BASE,delivery_create,delivery_try};
static IInspectable delivery_factory={&delivery_methods.base};
/* In-process subscriptions for the Windows.UI window server. */
#define DELEGATION_PROPERTY(n) \
static HRESULT WINAPI delegation_get_##n(IInspectable *self,BYTE *out) \
{ if (!out) return E_POINTER; *out=InterlockedCompareExchange(&((struct window_controller *)self)->options[n],0,0); return S_OK; } \
static HRESULT WINAPI delegation_set_##n(IInspectable *self,BYTE value) \
{ InterlockedExchange(&((struct window_controller *)self)->options[n],!!value); return S_OK; } \
static HRESULT WINAPI delegation_add_##n(IInspectable *self,IUnknown *handler,struct lifetime_token *token) \
{ if (!handler || !token) return E_INVALIDARG; return typed_event_handlers_append(&((struct window_controller *)self)->events[n],handler,token); } \
static HRESULT WINAPI delegation_remove_##n(IInspectable *self,struct lifetime_token token) \
{ return typed_event_handlers_remove(&((struct window_controller *)self)->events[n],&token); }
DELEGATION_PROPERTY(0)
DELEGATION_PROPERTY(1)
DELEGATION_PROPERTY(2)
#undef DELEGATION_PROPERTY
static HRESULT WINAPI delegation_target(IInspectable *self,DWORD target) { return E_NOTIMPL; }
struct delegation_option {
    HRESULT (WINAPI *get)(IInspectable *,BYTE *);
    HRESULT (WINAPI *set)(IInspectable *,BYTE);
};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *targets[2])(IInspectable *,DWORD);
    struct delegation_option interception;
    struct {
        HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
        HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
    } events[3];
    struct delegation_option routing,mouse_mode;
} delegation_methods={
    CONTROLLER_BASE,{delegation_target,delegation_target},
    {delegation_get_0,delegation_set_0},
    {{delegation_add_0,delegation_remove_0},{delegation_add_1,delegation_remove_1},
     {delegation_add_2,delegation_remove_2}},
    {delegation_get_1,delegation_set_1},{delegation_get_2,delegation_set_2}
};
static HRESULT WINAPI delegation_for_site(IInspectable *self,IInspectable *site,IInspectable **out)
{
    HRESULT hr=delivery_try(self,site,out);
    if (FAILED(hr)) return hr;
    if (!*out) return E_INVALIDARG;
    (*out)->lpVtbl=&delegation_methods.base;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,IInspectable *,IInspectable **);
} delegation_factory_methods={CONTROLLER_BASE,delegation_for_site};
static IInspectable delegation_factory={&delegation_factory_methods.base};
#undef CONTROLLER_BASE
