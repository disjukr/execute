/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The guest provider list is empty. Monitor subscriptions still have WinRT
 * token and lifetime semantics, with independent lists for each event. */
static const IID web_account_monitor_statics_iid={0x2404eeb2,0x8924,0x4d93,{0xab,0x3a,0x99,0x68,0x8b,0x41,0x9d,0x56}};
static const IID web_monitor_iid={0x7445f5fd,0xaa9d,0x4619,{0x8d,0x5d,0xc1,0x38,0xa4,0xed,0xe3,0xe5}};
static const WCHAR web_monitor_name[]=L"Windows.Security.Authentication.Web.Core.WebAccountMonitor";

struct web_monitor {
    IInspectable iface;
    LONG refs;
    struct list handlers[3];
};

static HRESULT WINAPI web_monitor_query(IInspectable *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&web_monitor_iid))
        return E_NOINTERFACE;
    *out=iface;
    IInspectable_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI web_monitor_addref(IInspectable *iface)
{
    return InterlockedIncrement(&((struct web_monitor *)iface)->refs);
}
static ULONG WINAPI web_monitor_release(IInspectable *iface)
{
    struct web_monitor *obj=(struct web_monitor *)iface;
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) {
        for (unsigned i=0;i<ARRAYSIZE(obj->handlers);i++) release_typed_handlers(&obj->handlers[i]);
        string_free(obj);
    }
    return refs;
}
static HRESULT WINAPI web_monitor_iids(IInspectable *iface,ULONG *count,IID **out)
{
    return dragdrop_copy_iids(&web_monitor_iid,1,count,out);
}
static HRESULT WINAPI web_monitor_class(IInspectable *iface,HSTRING *out)
{
    return WindowsCreateString(web_monitor_name,ARRAYSIZE(web_monitor_name)-1,out);
}
#define WEB_MONITOR_EVENT(name,index) \
static HRESULT WINAPI web_monitor_add_##name(IInspectable *iface,IUnknown *handler,struct lifetime_token *token) \
{ \
    if (!token) return E_POINTER; \
    token->value=0; \
    if (!handler) return E_INVALIDARG; \
    return typed_event_handlers_append(&((struct web_monitor *)iface)->handlers[index],handler,token); \
} \
static HRESULT WINAPI web_monitor_remove_##name(IInspectable *iface,struct lifetime_token token) \
{ \
    return typed_event_handlers_remove(&((struct web_monitor *)iface)->handlers[index],&token); \
}
WEB_MONITOR_EVENT(updated,0)
WEB_MONITOR_EVENT(removed,1)
WEB_MONITOR_EVENT(default_changed,2)
#undef WEB_MONITOR_EVENT
static const struct {
    IInspectableVtbl base;
    struct {
        HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
        HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
    } events[3];
} web_monitor_vtbl={
    {web_monitor_query,web_monitor_addref,web_monitor_release,web_monitor_iids,web_monitor_class,web_account_trust},
    {{web_monitor_add_updated,web_monitor_remove_updated},
     {web_monitor_add_removed,web_monitor_remove_removed},
     {web_monitor_add_default_changed,web_monitor_remove_default_changed}}
};

struct web_account_iterable_vtbl {
    IInspectableVtbl base;
    HRESULT (WINAPI *first)(IInspectable *,IInspectable **);
};
struct web_account_iterator_vtbl {
    IInspectableVtbl base;
    HRESULT (WINAPI *current)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *has_current)(IInspectable *,boolean *);
};
static HRESULT WINAPI web_monitor_create(IInspectable *iface,IInspectable *accounts,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!accounts) return E_INVALIDARG;
    IInspectable *it=NULL;
    HRESULT hr=((const struct web_account_iterable_vtbl *)accounts->lpVtbl)->first(accounts,&it);
    if (FAILED(hr)) return hr;
    if (!it) return E_UNEXPECTED;
    boolean present=FALSE;
    hr=((const struct web_account_iterator_vtbl *)it->lpVtbl)->has_current(it,&present);
    IInspectable_Release(it);
    if (FAILED(hr)) return hr;
    if (present) return E_NOTIMPL;
    struct web_monitor *obj=string_alloc(sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->iface.lpVtbl=&web_monitor_vtbl.base;
    obj->refs=1;
    for (unsigned i=0;i<ARRAYSIZE(obj->handlers);i++) list_init(&obj->handlers[i]);
    *out=&obj->iface;
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *create)(IInspectable *,IInspectable *,IInspectable **);
} web_monitor_factory_vtbl={
    {web_account_query,web_account_add,web_account_release,
     web_account_iids,web_account_class,web_account_trust},web_monitor_create
};
static IInspectable web_account_monitor_statics={&web_monitor_factory_vtbl.base};
