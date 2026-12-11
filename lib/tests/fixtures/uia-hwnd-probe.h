#include <oleauto.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>
#include <uiautomationclient.h>

static void check_uia_host_provider(HWND hwnd)
{
    HMODULE uia = LoadLibraryW(L"uiautomationcore.dll");
    if (!uia) ExitProcess(82);
    HRESULT (WINAPI *host_from_hwnd)(HWND, IRawElementProviderSimple **) =
        (void *)required(uia, "UiaHostProviderFromHwnd");
    IRawElementProviderSimple *provider = (void *)1;
    if (host_from_hwnd(NULL, &provider) != E_INVALIDARG || provider)
        ExitProcess(83);
    if (host_from_hwnd(hwnd, &provider) != S_OK || !provider)
        ExitProcess(84);
    enum ProviderOptions flags;
    if (IRawElementProviderSimple_get_ProviderOptions(provider, &flags) != S_OK ||
        flags != ProviderOptions_ServerSideProvider)
        ExitProcess(85);
    VARIANT property;
    if (IRawElementProviderSimple_GetPropertyValue(provider, UIA_NativeWindowHandlePropertyId, &property) != S_OK ||
        V_VT(&property) != VT_I4 || (ULONG)V_I4(&property) != HandleToUlong(hwnd))
        ExitProcess(86);
    if (IRawElementProviderSimple_GetPropertyValue(provider, UIA_ProviderDescriptionPropertyId, &property) != S_OK ||
        V_VT(&property) != VT_BSTR || !V_BSTR(&property) || V_BSTR(&property)[0] != L'W')
        ExitProcess(87);
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    HRESULT (WINAPI *node_from_provider)(IRawElementProviderSimple *,HUIANODE *) =
        (void *)required(uia,"UiaNodeFromProvider");
    HRESULT (WINAPI *runtime_id)(HUIANODE,SAFEARRAY **) = (void *)required(uia,"UiaGetRuntimeId");
    HRESULT (WINAPI *disconnect)(IRawElementProviderSimple *) = (void *)required(uia,"UiaDisconnectProvider");
    BOOL (WINAPI *release_node)(HUIANODE) = (void *)required(uia,"UiaNodeRelease");
    LRESULT (WINAPI *return_provider)(HWND,WPARAM,LPARAM,IRawElementProviderSimple *) =
        (void *)required(uia,"UiaReturnRawElementProvider");
    HRESULT (WINAPI *destroy_array)(SAFEARRAY *) = (void *)required(oleaut,"SafeArrayDestroy");
    HUIANODE node;
    SAFEARRAY *id=NULL;
    if (node_from_provider(provider,&node)!=S_OK || runtime_id(node,&id)!=S_OK ||
        !id || id->cDims!=1 || id->rgsabound[0].cElements!=2 ||
        ((DWORD *)id->pvData)[0]!=42 || ((DWORD *)id->pvData)[1]!=HandleToUlong(hwnd) ||
        destroy_array(id)!=S_OK || return_provider(hwnd,0,0,NULL) ||
        return_provider(hwnd,0,UiaRootObjectId,provider) || disconnect(provider)!=S_OK ||
        runtime_id(node,&id)!=UIA_E_ELEMENTNOTAVAILABLE || id || !release_node(node)) ExitProcess(89);
    HRESULT (WINAPI *clear)(VARIANTARG *) = (void *)required(oleaut, "VariantClear");
    if (clear(&property) != S_OK || IRawElementProviderSimple_Release(provider))
        ExitProcess(88);
}
