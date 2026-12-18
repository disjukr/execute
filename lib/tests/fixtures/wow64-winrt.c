/* Runtime class registrations override a registry-backed in-process server.
 * Both callbacks and all vtables execute using the guest's x86 ABI. */
#define COBJMACROS
#include <windows.h>
#include <roapi.h>
#include <winstring.h>

static LONG refs=1;
static ULONG WINAPI add(IActivationFactory *factory) { return InterlockedIncrement(&refs); }
static ULONG WINAPI release(IActivationFactory *factory) { return InterlockedDecrement(&refs); }
static HRESULT WINAPI query(IActivationFactory *factory,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1!=0 && iid->Data1!=0x35) return E_NOINTERFACE;
    add(factory);
    *out=factory;
    return S_OK;
}
static HRESULT WINAPI activate(IActivationFactory *factory,IInspectable **out)
{
    add(factory);
    *out=(IInspectable *)factory;
    return S_OK;
}
static IActivationFactoryVtbl vtbl={query,add,release,NULL,NULL,NULL,activate};
static IActivationFactory factory={&vtbl};
HRESULT WINAPI DllGetActivationFactory(HSTRING name,IActivationFactory **out)
{
    if (!name) return E_INVALIDARG;
    add(&factory);
    *out=&factory;
    return S_OK;
}

#ifndef TEST_CLASS_SERVER
void start(void)
{
    static const IID iid={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const IID invalid={0x31415926};
    static const WCHAR name[]=L"Execute.Test.InProcess";
    HMODULE com=LoadLibraryW(L"combase.dll");
#define API(n) __typeof__(&n) p##n=(void *)GetProcAddress(com,#n); if (!p##n) ExitProcess(1)
    API(RoInitialize);
    API(RoUninitialize);
    API(RoRegisterActivationFactories);
    API(RoRevokeActivationFactories);
    API(RoActivateInstance);
    API(RoGetActivationFactory);
    API(WindowsCreateString);
    API(WindowsDeleteString);
#undef API
    HSTRING id;
    IActivationFactory *out=(void *)1;
    IInspectable *object=NULL;
    if (pWindowsCreateString(name,ARRAYSIZE(name)-1,&id)!=S_OK ||
        pRoGetActivationFactory(id,&iid,(void **)&out)!=CO_E_NOTINITIALIZED || out) ExitProcess(2);
    if (pRoInitialize(RO_INIT_MULTITHREADED)!=S_OK) ExitProcess(3);
    RO_REGISTRATION_COOKIE cookie=NULL;
    PFNGETACTIVATIONFACTORY callback=DllGetActivationFactory;
    if (pRoRegisterActivationFactories(&id,&callback,MAXDWORD,&cookie)!=E_OUTOFMEMORY || cookie)
        ExitProcess(10);
    if (pRoRegisterActivationFactories(&id,&callback,1,&cookie)!=S_OK || !cookie ||
        pWindowsDeleteString(id)!=S_OK || pWindowsCreateString(name,ARRAYSIZE(name)-1,&id)!=S_OK) ExitProcess(4);
    if (pRoGetActivationFactory(id,&invalid,(void **)&out)!=E_NOINTERFACE || out || refs!=1 ||
        pRoGetActivationFactory(id,&iid,(void **)&out)!=S_OK || out!=&factory || refs!=2 ||
        IActivationFactory_Release(out)!=1) ExitProcess(5);
    if (pRoActivateInstance(id,&object)!=S_OK || object!=(IInspectable *)&factory ||
        IInspectable_Release(object)!=1) ExitProcess(6);
    pRoRevokeActivationFactories(cookie);
    out=NULL;
    if (pRoGetActivationFactory(id,&iid,(void **)&out)!=S_OK || !out || out==&factory) ExitProcess(7);
    if (pRoActivateInstance(id,&object)!=S_OK || object!=(IInspectable *)out ||
        IInspectable_Release(object)!=2 || IActivationFactory_Release(out)!=1) ExitProcess(8);
    if (pWindowsDeleteString(id)!=S_OK) ExitProcess(9);
    static const WCHAR missing[]=L"Execute.Test.Missing";
    if (pWindowsCreateString(missing,ARRAYSIZE(missing)-1,&id)!=S_OK ||
        pRoGetActivationFactory(id,&iid,(void **)&out)!=REGDB_E_CLASSNOTREG || out ||
        pWindowsDeleteString(id)!=S_OK) ExitProcess(11);
    static const WCHAR embedded[]=L"Execute.Test.InProcess\0Extra";
    if (pWindowsCreateString(embedded,ARRAYSIZE(embedded)-1,&id)!=S_OK ||
        pRoGetActivationFactory(id,&iid,(void **)&out)!=REGDB_E_CLASSNOTREG || out ||
        pWindowsDeleteString(id)!=S_OK) ExitProcess(12);
    pRoUninitialize();
    ExitProcess(42);
}
#endif
