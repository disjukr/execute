/* Offline guest web-account provider discovery.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "web-account-async.h"

static const WCHAR web_account_manager_name[]=
    L"Windows.Security.Authentication.Web.Core.WebAuthenticationCoreManager";
static const IID web_account_statics_iid =
    {0x6aca7c92,0xa581,0x4479,{0x9c,0x10,0x75,0x2e,0xff,0x44,0xfd,0x34}};
static IActivationFactory web_account_factory;
static IInspectable web_account_statics;
static IInspectable web_account_monitor_statics;
static const IID web_account_monitor_statics_iid;

static ULONG WINAPI web_account_add(IInspectable *self)
{
    return 2;
}

static ULONG WINAPI web_account_release(IInspectable *self)
{
    return 1;
}

static HRESULT WINAPI web_account_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&region_inspectable_iid) ||
        agile_same_guid(iid,&region_activation_iid) || agile_same_guid(iid,&agile_marker))
        *out=&web_account_factory;
    else if (agile_same_guid(iid,&web_account_statics_iid)) *out=&web_account_statics;
    else if (agile_same_guid(iid,&web_account_monitor_statics_iid)) *out=&web_account_monitor_statics;
    else return E_NOINTERFACE;
    web_account_add(*out);
    return S_OK;
}

static HRESULT WINAPI web_account_iids(IInspectable *self,ULONG *count,IID **ids)
{
    const IID supported[]={region_activation_iid,web_account_statics_iid,web_account_monitor_statics_iid};
    return dragdrop_copy_iids(supported,ARRAYSIZE(supported),count,ids);
}

static HRESULT WINAPI web_account_class(IInspectable *self,HSTRING *name)
{
    return WindowsCreateString(web_account_manager_name,ARRAYSIZE(web_account_manager_name)-1,name);
}

#include "web-account-monitor.h"

static HRESULT WINAPI web_account_activate(IActivationFactory *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_ILLEGAL_METHOD_CALL;
}

static HRESULT WINAPI web_account_unavailable(IInspectable *self,IInspectable *request,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI web_account_with_account_unavailable(IInspectable *self,IInspectable *request,
                                                           IInspectable *account,IInspectable **out)
{
    return web_account_unavailable(self,request,out);
}

static HRESULT WINAPI web_account_find_unavailable(IInspectable *self,IInspectable *provider,HSTRING id,
                                                   IInspectable **out)
{
    return web_account_unavailable(self,provider,out);
}

static HRESULT WINAPI web_account_find_provider(IInspectable *self,HSTRING id,IInspectable **out)
{
    return web_account_async_create(out);
}

static HRESULT WINAPI web_account_find_provider_authority(IInspectable *self,HSTRING id,HSTRING authority,
                                                          IInspectable **out)
{
    return web_account_async_create(out);
}

static const IActivationFactoryVtbl web_account_factory_vtable={
    (void *)web_account_query,(void *)web_account_add,(void *)web_account_release,
    (void *)web_account_iids,(void *)web_account_class,(void *)web_account_trust,web_account_activate
};

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *GetTokenSilentlyAsync)(IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *GetTokenSilentlyWithWebAccountAsync)(IInspectable *,IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *RequestTokenAsync)(IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *RequestTokenWithWebAccountAsync)(IInspectable *,IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *FindAccountAsync)(IInspectable *,IInspectable *,HSTRING,IInspectable **);
    HRESULT (WINAPI *FindAccountProviderAsync)(IInspectable *,HSTRING,IInspectable **);
    HRESULT (WINAPI *FindAccountProviderWithAuthorityAsync)(IInspectable *,HSTRING,HSTRING,IInspectable **);
} web_account_statics_vtable={
    {web_account_query,web_account_add,web_account_release,web_account_iids,web_account_class,web_account_trust},
    web_account_unavailable,web_account_with_account_unavailable,
    web_account_unavailable,web_account_with_account_unavailable,web_account_find_unavailable,
    web_account_find_provider,web_account_find_provider_authority
};

static IActivationFactory web_account_factory={&web_account_factory_vtable};
static IInspectable web_account_statics={&web_account_statics_vtable.base};
