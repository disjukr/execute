/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* C++/WinRT base.h uses this interface to keep one factory per runtime class. */
static const IID static_lifetime_iid={0x17b0e613,0x942a,0x422d,{0x90,0x4c,0xf9,0x0d,0xc7,0x1a,0x7d,0xae}};
static const WCHAR core_app_name[]=L"Windows.ApplicationModel.Core.CoreApplication";
static const IID core_application_iid={0x0aacf7a4,0x5e1d,0x49df,{0x80,0x34,0xfb,0x6a,0x68,0xbc,0x5e,0xd1}};
static IInspectable static_lifetime,core_application;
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

static HRESULT WINAPI core_application_id(IInspectable *self,HSTRING *id)
{
    if (!id) return E_POINTER;
    *id=NULL;
    WCHAR name[MAX_PATH];
    UINT32 length=ARRAYSIZE(name);
    LONG status=GetCurrentApplicationUserModelId(&length,name);
    if (status) return HRESULT_FROM_WIN32(status);
    return WindowsCreateString(name,length-1,id);
}
static HRESULT WINAPI core_application_properties(IInspectable *self,IInspectable **out)
{
    return settings_get_interface(core_property_set,out);
}
#include "framework-view.h"
static struct list suspend_handlers=LIST_INIT(suspend_handlers);
static HRESULT WINAPI suspend_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&suspend_handlers,handler,token);
}
static HRESULT WINAPI suspend_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&suspend_handlers,&token);
}
static struct list resume_handlers=LIST_INIT(resume_handlers);
static HRESULT WINAPI resume_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&resume_handlers,handler,token);
}
static HRESULT WINAPI resume_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&resume_handlers,&token);
}

static HRESULT WINAPI core_application_view(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)!=GetCurrentThreadId()) return E_NOTIMPL;
    return view_query(&main_view,&main_view_iid,(void **)out);
}

/* ICoreApplication and IStaticLifetime share the Wine activation factory.
 * Application properties have their own map, separate from cached factories. */
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_id)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *add_suspend)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove_suspend)(IInspectable *,struct lifetime_token);
    HRESULT (WINAPI *add_resume)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove_resume)(IInspectable *,struct lifetime_token);
    HRESULT (WINAPI *get_properties)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *get_current_view)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *run)(IInspectable *,struct framework_source *);
    HRESULT (WINAPI *run_with_factories)(IInspectable *);
} core_application_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    core_application_id,suspend_register,suspend_revoke,resume_register,resume_revoke,
    core_application_properties,core_application_view,core_run,lifetime_reserved
};
static IInspectable core_application={&core_application_methods.base};
