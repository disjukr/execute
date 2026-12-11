/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* C++/WinRT base.h uses this interface to keep one factory per runtime class. */
static const IID static_lifetime_iid={0x17b0e613,0x942a,0x422d,{0x90,0x4c,0xf9,0x0d,0xc7,0x1a,0x7d,0xae}};
static const WCHAR core_app_name[]=L"Windows.ApplicationModel.Core.CoreApplication";
static IInspectable static_lifetime;
#include "wine-core-application.inc"

static HRESULT WINAPI lifetime_query(IInspectable *self,REFIID iid,void **out)
{
    return IActivationFactory_QueryInterface(&core_app_factory.IActivationFactory_iface,iid,out);
}
static ULONG WINAPI lifetime_add(IInspectable *self)
{
    return IActivationFactory_AddRef(&core_app_factory.IActivationFactory_iface);
}
static ULONG WINAPI lifetime_release(IInspectable *self)
{
    return IActivationFactory_Release(&core_app_factory.IActivationFactory_iface);
}
static HRESULT WINAPI lifetime_iids(IInspectable *self,ULONG *count,IID **ids)
{
    return core_app_factory_GetIids(&core_app_factory.IActivationFactory_iface,count,ids);
}
static HRESULT WINAPI lifetime_name(IInspectable *self,HSTRING *name)
{
    return core_app_factory_GetRuntimeClassName(&core_app_factory.IActivationFactory_iface,name);
}
static HRESULT WINAPI lifetime_reserved(IInspectable *self) { return E_NOTIMPL; }
static HRESULT WINAPI lifetime_collection(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(lifetime_map,out);
}

/* FrameworkUdk registers and removes FinalUnhandledErrorDetected handlers
 * on the same statics interface as the C++/WinRT factory collection. */
#include "wine-list.h"
struct lifetime_token { INT64 value; };
static SRWLOCK handlers_cs=SRWLOCK_INIT;
static struct list final_error_handlers=LIST_INIT(final_error_handlers);
#include "wine-lifetime-events.inc"

static HRESULT WINAPI lifetime_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!token) return E_POINTER;
    if (!handler) return E_INVALIDARG;
    return typed_event_handlers_append(&final_error_handlers,handler,token);
}
static HRESULT WINAPI lifetime_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&final_error_handlers,&token);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *reserved)(IInspectable *);
    HRESULT (WINAPI *get_collection)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *other[3])(IInspectable *);
    HRESULT (WINAPI *register_handler)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *revoke_handler)(IInspectable *,struct lifetime_token);
} lifetime_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    lifetime_reserved,lifetime_collection,{lifetime_reserved,lifetime_reserved,lifetime_reserved},
    lifetime_register,lifetime_revoke
};
static IInspectable static_lifetime={&lifetime_methods.base};
