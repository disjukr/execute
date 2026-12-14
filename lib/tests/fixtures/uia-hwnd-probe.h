#include <oleauto.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>
#include <uiautomationclient.h>

static void check_uia_host_provider(HWND hwnd)
{
    HMODULE uia = LoadLibraryW(L"uiautomationcore.dll");
    if (!uia) ExitProcess(82);
    int (WINAPI *lookup)(enum AutomationIdentifierType,const GUID *)=(void *)required(uia,"UiaLookupId");
    static const GUID name={0xc3a6921b,0x4a99,0x44f1,{0xbc,0xa6,0x61,0x18,0x70,0x52,0xc4,0x31}};
    static const GUID invoke={0xd976c2fc,0x66ea,0x4a6e,{0xb2,0x8f,0xc2,0x4c,0x75,0x46,0xad,0x37}};
    static const GUID focus={0xb68a1f17,0xf60d,0x41a7,{0xa3,0xcc,0xb0,0x52,0x92,0x15,0x5f,0xe0}};
    static const GUID button={0x5a78e369,0xc6a1,0x4f33,{0xa9,0xd7,0x79,0xf2,0x0d,0x0c,0x78,0x8e}};
    if (lookup(AutomationIdentifierType_Property,&name)!=UIA_NamePropertyId ||
        lookup(AutomationIdentifierType_Pattern,&invoke)!=UIA_InvokePatternId ||
        lookup(AutomationIdentifierType_Event,&focus)!=UIA_AutomationFocusChangedEventId ||
        lookup(AutomationIdentifierType_ControlType,&button)!=UIA_ButtonControlTypeId ||
        lookup(AutomationIdentifierType_Event,&name)) ExitProcess(288);
    HRESULT (WINAPI *factory)(REFCLSID,REFIID,void **)=(void *)required(uia,"DllGetClassObject");
    static const GUID registrar_class={0x6e29fabf,0x9977,0x42d1,{0x8d,0x0e,0xca,0x7e,0x61,0xad,0x87,0xe6}};
    static const GUID registrar_id={0x8609c4ec,0x4a1a,0x4d88,{0xa3,0x57,0x5a,0x66,0xe0,0x60,0xe1,0xcf}};
    static const GUID factory_id={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const struct UIAutomationPropertyInfo info={
        {0xcd09fdeb,0xd455,0x4a63,{0x93,0x2a,0x12,0x93,0xd1,0x42,0x61,0x17}},L"Probe",UIAutomationType_String};
    IClassFactory *classes;
    PROPERTYID custom=0;
    if (factory(&registrar_class,&factory_id,(void **)&classes)!=S_OK) ExitProcess(289);
    for (int i=0;i<2;i++) {
        IUIAutomationRegistrar *registrar;
        PROPERTYID id=0;
        if (IClassFactory_CreateInstance(classes,NULL,&registrar_id,(void **)&registrar)!=S_OK ||
            IUIAutomationRegistrar_RegisterProperty(registrar,&info,&id)!=S_OK || !id ||
            IUIAutomationRegistrar_Release(registrar) || (custom && id!=custom) ||
            lookup(AutomationIdentifierType_Property,&info.guid)!=id) ExitProcess(290);
        custom=id;
    }
    IClassFactory_Release(classes);
    HRESULT (WINAPI *mixed)(IUnknown **)=(void *)required(uia,"UiaGetReservedMixedAttributeValue");
    HRESULT (WINAPI *unsupported)(IUnknown **)=(void *)required(uia,"UiaGetReservedNotSupportedValue");
    IUnknown *a,*b,*again;
    if (mixed(&a) || unsupported(&b) || mixed(&again) || !a || !b || a==b || a!=again) ExitProcess(291);
    IUnknown_Release(a);
    IUnknown_Release(b);
    IUnknown_Release(again);
    HRESULT (WINAPI *host_from_hwnd)(HWND, IRawElementProviderSimple **) =
        (void *)required(uia, "UiaHostProviderFromHwnd");
    IRawElementProviderSimple *provider = (void *)1;
    if (host_from_hwnd(NULL, &provider) != E_INVALIDARG || provider)
        ExitProcess(83);
    if (host_from_hwnd(hwnd, &provider) != S_OK || !provider)
        ExitProcess(84);
    HRESULT (WINAPI *raise)(IRawElementProviderSimple *,EVENTID)=(void *)required(uia,"UiaRaiseAutomationEvent");
    if (raise(NULL,UIA_AutomationFocusChangedEventId)!=E_INVALIDARG ||
        raise(provider,UIA_AutomationFocusChangedEventId)!=S_OK) ExitProcess(292);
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
