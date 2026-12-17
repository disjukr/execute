#include <oleacc.h>

static IAccessible *acc_published;
static const GUID *acc_iid;
static LRESULT (WINAPI *acc_result)(REFIID,WPARAM,IUnknown *);
static LRESULT acc_last;

static void check_acc_property_service(HMODULE acc)
{
    static const GUID clsid={0xb5f8350b,0x0548,0x48b1,{0xa6,0xee,0x88,0xbd,0x00,0xb4,0xa5,0xe7}};
    static const GUID service_id={0x6e26e776,0x04f0,0x495d,{0x80,0xe4,0x33,0x30,0x35,0x2e,0x31,0x69}};
    static const GUID factory_id={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HRESULT (WINAPI *get)(REFCLSID,REFIID,void **)=(void *)required(acc,"DllGetClassObject");
    HRESULT (WINAPI *unload)(void)=(void *)required(acc,"DllCanUnloadNow");
    IClassFactory *factory=NULL;
    IAccPropServices *service=NULL,*other=NULL;
    if (GetProcAddress(acc,MAKEINTRESOURCEA(14))!=(FARPROC)unload ||
        GetProcAddress(acc,MAKEINTRESOURCEA(15))!=(FARPROC)get ||
        get(&clsid,&factory_id,(void **)&factory)!=S_OK || !factory ||
        IClassFactory_CreateInstance(factory,NULL,&service_id,(void **)&service)!=S_OK ||
        !service || unload()!=S_FALSE) ExitProcess(45863);
    if (IAccPropServices_QueryInterface(service,&service_id,(void **)&other)!=S_OK ||
        other!=service) ExitProcess(45864);
    IAccPropServices_Release(other);
    if (IClassFactory_CreateInstance(factory,(IUnknown *)service,&service_id,(void **)&other)!=CLASS_E_NOAGGREGATION ||
        other || IClassFactory_CreateInstance(factory,NULL,&factory_id,(void **)&other)!=E_NOINTERFACE ||
        other) ExitProcess(45865);
    IAccPropServices_Release(service);
    IClassFactory_Release(factory);
    if (get(&service_id,&factory_id,(void **)&factory)!=CLASS_E_CLASSNOTAVAILABLE || factory)
        ExitProcess(45866);
}

static void check_oleacc(HWND parent,HWND child,const WCHAR *title)
{
    HMODULE acc=LoadLibraryW(L"oleacc.dll"),base=GetModuleHandleW(L"combase.dll");
    HRESULT (WINAPI *init)(void *,DWORD)=(void *)required(base,"CoInitializeEx");
    void (WINAPI *uninit)(void)=(void *)required(base,"CoUninitialize");
    void (WINAPI *free_string)(BSTR)=(void *)required(GetModuleHandleW(L"oleaut32.dll"),"SysFreeString");
    HRESULT (WINAPI *create)(HWND,LONG,REFIID,void **)=(void *)required(acc,"CreateStdAccessibleObject");
    HRESULT (WINAPI *proxy_a)(HWND,LPCSTR,LONG,REFIID,void **)=(void *)required(acc,"CreateStdAccessibleProxyA");
    HRESULT (WINAPI *proxy_w)(HWND,LPCWSTR,LONG,REFIID,void **)=(void *)required(acc,"CreateStdAccessibleProxyW");
    HRESULT (WINAPI *from)(HWND,DWORD,REFIID,void **)=(void *)required(acc,"AccessibleObjectFromWindow");
    HRESULT (WINAPI *window)(IAccessible *,HWND *)=(void *)required(acc,"WindowFromAccessibleObject");
    HRESULT (WINAPI *children)(IAccessible *,LONG,LONG,VARIANT *,LONG *)=(void *)required(acc,"AccessibleChildren");
    HRESULT (WINAPI *take)(LRESULT,REFIID,WPARAM,void **)=(void *)required(acc,"ObjectFromLresult");
    acc_result=(void *)required(acc,"LresultFromObject");
    acc_iid=(void *)required(acc,"IID_IAccessible");
    if (GetProcAddress(acc,MAKEINTRESOURCEA(11))!=(FARPROC)create ||
        GetProcAddress(acc,MAKEINTRESOURCEA(12))!=(FARPROC)proxy_a ||
        GetProcAddress(acc,MAKEINTRESOURCEA(13))!=(FARPROC)proxy_w ||
        GetProcAddress(acc,MAKEINTRESOURCEA(25))!=(FARPROC)acc_result ||
        GetProcAddress(acc,MAKEINTRESOURCEA(26))!=(FARPROC)take) ExitProcess(2185);
    HRESULT hr=init(NULL,COINIT_APARTMENTTHREADED);
    if (hr==RPC_E_CHANGED_MODE) hr=init(NULL,COINIT_MULTITHREADED);
    IAccessible *client,*received,*item;
    if (FAILED(hr) || create(parent,OBJID_CLIENT,acc_iid,(void **)&client)!=S_OK)
        ExitProcess(2180);
    check_acc_property_service(acc);
    VARIANT self={.vt=VT_I4},role,list[2];
    BSTR name=NULL;
    if (IAccessible_get_accRole(client,self,&role)!=S_OK || V_VT(&role)!=VT_I4 ||
        V_I4(&role)!=ROLE_SYSTEM_CLIENT || IAccessible_get_accName(client,self,&name)!=S_OK ||
        !name || lstrcmpW(name,title)) ExitProcess(2181);
    free_string(name);
    /* Proxy type comes from the caller, not the custom HWND's class. */
    BSTR value=NULL;
    if (proxy_w(parent,L"rIcHeDiT20W",OBJID_CLIENT,acc_iid,(void **)&item)!=S_OK ||
        IAccessible_get_accRole(item,self,&role)!=S_OK || V_VT(&role)!=VT_I4 ||
        V_I4(&role)!=ROLE_SYSTEM_TEXT || IAccessible_get_accValue(item,self,&value)!=S_OK ||
        !value || lstrcmpW(value,title) || IAccessible_Release(item)) ExitProcess(45860);
    free_string(value);
    if (proxy_a(parent,"Button",OBJID_WINDOW,acc_iid,(void **)&item)!=S_OK ||
        IAccessible_get_accRole(item,self,&role)!=S_OK || V_VT(&role)!=VT_I4 ||
        V_I4(&role)!=ROLE_SYSTEM_PUSHBUTTON || IAccessible_Release(item)) ExitProcess(45861);
    item=client;
    if (proxy_w(parent,L"Unknown class",OBJID_CLIENT,acc_iid,(void **)&item)!=E_FAIL ||
        item) ExitProcess(45862);
    LONG n=0;
    HWND hwnd=NULL;
    if (children(client,0,2,list,&n)!=S_FALSE || n!=1 || V_VT(list)!=VT_DISPATCH ||
        IDispatch_QueryInterface(V_DISPATCH(list),acc_iid,(void **)&item)!=S_OK ||
        window(item,&hwnd)!=S_OK || hwnd!=child) ExitProcess(2182);
    IAccessible_Release(item);
    IDispatch_Release(V_DISPATCH(list));
    acc_published=client;
    if (from(parent,OBJID_CLIENT,acc_iid,(void **)&received)!=S_OK || received!=client ||
        acc_last<0xc000 || acc_last>0xffff) ExitProcess(2183);
    acc_published=NULL;
    IAccessible_Release(received);
    if (take(acc_last,acc_iid,0,(void **)&received)!=E_FAIL || received ||
        take(acc_last+0x10000,acc_iid,0,(void **)&received)!=E_FAIL ||
        acc_result(acc_iid,0,NULL)!=E_INVALIDARG || IAccessible_Release(client)) ExitProcess(2184);
    uninit();
    FreeLibrary(acc);
}
