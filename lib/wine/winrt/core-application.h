/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* C++/WinRT base.h uses this interface to keep one factory per runtime class. */
static const IID static_lifetime_iid={0x17b0e613,0x942a,0x422d,{0x90,0x4c,0xf9,0x0d,0xc7,0x1a,0x7d,0xae}};
static const WCHAR core_app_name[]=L"Windows.ApplicationModel.Core.CoreApplication";
static const IID core_application_iid={0x0aacf7a4,0x5e1d,0x49df,{0x80,0x34,0xfb,0x6a,0x68,0xbc,0x5e,0xd1}};
static const IID core_application2_iid={0x998681fb,0x1ab6,0x4b7f,{0xbe,0x4a,0x9a,0x06,0x45,0x22,0x4c,0x04}};
static IInspectable static_lifetime,core_application,core_application2;
static const IID immersive_iid={0x1ada0e3e,0xe4a2,0x4123,{0xb4,0x51,0xdc,0x96,0xbf,0x80,0x04,0x19}};
static IInspectable immersive_app;
static const IID core_private2_iid={0x6090202d,0x2843,0x4ba5,{0x9b,0x0d,0xfc,0x88,0xee,0xcd,0x9c,0xe5}};
static IInspectable desktop_app;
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

static HRESULT WINAPI lifetime_get_window(IInspectable *self,DWORD tid,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!tid || tid!=(DWORD)InterlockedCompareExchange(&view_owner,0,0)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return view_window(&main_view,out);
}
static HRESULT WINAPI lifetime_get_view(IInspectable *self,DWORD tid,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!tid || tid!=(DWORD)InterlockedCompareExchange(&view_owner,0,0)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return view_query(&main_view,&internal_view_iid,(void **)out);
}
static HRESULT WINAPI lifetime_current_view(IInspectable *self,UINT options,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (GetCurrentThreadId()!=(DWORD)InterlockedCompareExchange(&view_owner,0,0))
        return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return view_query(&main_view,&main_view_iid,(void **)out);
}
static HRESULT WINAPI lifetime_window_created(IInspectable *self,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=guest_core_window!=NULL;
    return S_OK;
}

/* ICoreApplicationPrivate also supplies the in-process C++/WinRT
 * factory collection and the current view to Windows.Graphics. */
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *context)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *get_collection)(IInspectable *,IInspectable **);
    __typeof__(&lifetime_get_window) window;
    __typeof__(&lifetime_get_view) view;
    __typeof__(&core_application_id) display_name;
    __typeof__(&lifetime_register) register_handler;
    __typeof__(&lifetime_revoke) revoke_handler;
    HRESULT (WINAPI *dispatcher)(IInspectable *);
    __typeof__(&lifetime_window_created) window_created;
    HRESULT (WINAPI *component_site)(IInspectable *);
    __typeof__(&lifetime_current_view) current_view;
    HRESULT (WINAPI *view_hwnd)(IInspectable *);
    HRESULT (WINAPI *site_by_view)(IInspectable *);
} lifetime_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    core_application_properties,lifetime_collection,lifetime_get_window,lifetime_get_view,core_application_id,
    lifetime_register,lifetime_revoke,lifetime_reserved,lifetime_window_created,lifetime_reserved,
    lifetime_current_view,lifetime_reserved,lifetime_reserved
};
static IInspectable static_lifetime={&lifetime_methods.base};
#define CORE_EVENT(name) \
static struct list name##_handlers=LIST_INIT(name##_handlers); \
static HRESULT WINAPI name##_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token) \
{ \
    if (!handler || !token) return E_INVALIDARG; \
    return typed_event_handlers_append(&name##_handlers,handler,token); \
} \
static HRESULT WINAPI name##_revoke(IInspectable *self,struct lifetime_token token) \
{ return typed_event_handlers_remove(&name##_handlers,&token); }
CORE_EVENT(suspend)
CORE_EVENT(resume)
CORE_EVENT(background_activated)
CORE_EVENT(leaving_background)
CORE_EVENT(entered_background)
#undef CORE_EVENT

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

/* The guest has no prelaunch service. Remember the opt-in for this process. */
static LONG prelaunch_enabled;
static HRESULT WINAPI core_prelaunch(IInspectable *self,BYTE value)
{
    InterlockedExchange(&prelaunch_enabled,!!value);
    return S_OK;
}
static const struct {
    IInspectableVtbl base;
    struct {
        HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
        HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
    } events[3];
    HRESULT (WINAPI *enable_prelaunch)(IInspectable *,BYTE);
} core_application2_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    {{background_activated_register,background_activated_revoke},
     {leaving_background_register,leaving_background_revoke},
     {entered_background_register,entered_background_revoke}},
    core_prelaunch
};
static IInspectable core_application2={&core_application2_methods.base};

/* ICoreImmersiveApplication exposes the single view across apartments. */
static HRESULT WINAPI immersive_main(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!InterlockedCompareExchange(&view_owner,0,0)) return S_OK;
    return view_query(&main_view,&main_view_iid,(void **)out);
}
static HRESULT WINAPI immersive_views(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI immersive_create(IInspectable *self,HSTRING type,HSTRING entry,IInspectable **out)
{
    return immersive_views(self,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *views)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *create)(IInspectable *,HSTRING,HSTRING,IInspectable **);
    HRESULT (WINAPI *main)(IInspectable *,IInspectable **);
} immersive_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    immersive_views,immersive_create,immersive_main
};
static IInspectable immersive_app={&immersive_methods.base};

/* ICoreApplicationPrivate2 is used by desktop XAML after the framework
 * has configured a CoreWindow on the calling thread. The view belongs to
 * that thread, without running the immersive IFrameworkView lifecycle. */
static HRESULT desktop_current_window(IInspectable **out)
{
    HMODULE ui=GetModuleHandleW(L"Windows.UI.dll");
    typedef HRESULT (WINAPI *get_factory_fn)(HSTRING,IActivationFactory **);
    get_factory_fn get=ui ? (get_factory_fn)GetProcAddress(ui,"DllGetActivationFactory") : NULL;
    if (!get) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    HSTRING name=NULL;
    HRESULT hr=WindowsCreateString(core_window_name,ARRAYSIZE(core_window_name)-1,&name);
    if (FAILED(hr)) return hr;
    IActivationFactory *factory=NULL;
    hr=get(name,&factory);
    WindowsDeleteString(name);
    if (FAILED(hr)) return hr;
    ICoreWindowStatic *statics=NULL;
    hr=IActivationFactory_QueryInterface(factory,&IID_ICoreWindowStatic,(void **)&statics);
    IActivationFactory_Release(factory);
    if (FAILED(hr)) return hr;
    hr=statics->lpVtbl->GetForCurrentThread(statics,(ICoreWindow **)out);
    statics->lpVtbl->Release(statics);
    return hr;
}

static HRESULT WINAPI desktop_view_create(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    const DWORD thread=GetCurrentThreadId();
    const DWORD previous=InterlockedCompareExchange(&view_owner,thread,0);
    if (previous && previous!=thread) return RPC_E_WRONG_THREAD;
    if (!guest_core_window) {
        HRESULT hr=desktop_current_window(&guest_core_window);
        if (FAILED(hr) || !guest_core_window) {
            if (!previous) InterlockedExchange(&view_owner,0);
            return FAILED(hr) ? hr : E_UNEXPECTED;
        }
    }
    return view_query(&main_view,&main_view_iid,(void **)out);
}
static HRESULT WINAPI desktop_wait_for_activate(IInspectable *self,IInspectable **out)
{
    return view_window(&main_view,out);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *initialize_for_attach)(IInspectable *);
    HRESULT (WINAPI *wait_for_activate)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *create_view)(IInspectable *,IInspectable **);
} desktop_app_methods={
    {lifetime_query,lifetime_add,lifetime_release,lifetime_iids,lifetime_name,settings_trust},
    lifetime_reserved,desktop_wait_for_activate,desktop_view_create
};
static IInspectable desktop_app={&desktop_app_methods.base};
