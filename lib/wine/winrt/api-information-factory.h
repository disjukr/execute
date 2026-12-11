/* SPDX-License-Identifier: LGPL-2.1-or-later */
static const WCHAR api_information_name[]=L"Windows.Foundation.Metadata.ApiInformation";

static HRESULT WINAPI api_information_statics_factory_GetIids(IActivationFactory *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(sizeof(**ids));
    if (!*ids) return E_OUTOFMEMORY;
    **ids=IID_IApiInformationStatics;
    *count=1;
    return S_OK;
}

static HRESULT WINAPI api_information_statics_factory_GetRuntimeClassName(IActivationFactory *self,HSTRING *name)
{
    return WindowsCreateString(api_information_name,ARRAYSIZE(api_information_name)-1,name);
}

static HRESULT WINAPI api_information_statics_factory_GetTrustLevel(IActivationFactory *self,TrustLevel *level)
{
    if (!level) return E_POINTER;
    *level=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI api_information_statics_factory_ActivateInstance(IActivationFactory *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
