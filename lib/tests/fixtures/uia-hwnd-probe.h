#include <oleauto.h>
#include <uiautomationcore.h>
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
    HRESULT (WINAPI *clear)(VARIANTARG *) = (void *)required(oleaut, "VariantClear");
    if (clear(&property) != S_OK || IRawElementProviderSimple_Release(provider))
        ExitProcess(88);
}
