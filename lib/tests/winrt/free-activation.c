#define COBJMACROS
#include <windows.h>
#include <objbase.h>

static const CLSID agile_class={0x873b7250,0x1411,0x450b,{0x87,0xd8,0xc3,0xfa,0x82,0x29,0xfa,0xbd}};
static const CLSID local_class={0x873b7251,0x1411,0x450b,{0x87,0xd8,0xc3,0xfa,0x82,0x29,0xfa,0xbd}};
static const IID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID agile_iid={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};

#ifdef FREE_SERVER
static const IID factory_iid={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static DWORD factory_thread, creation_thread, creations;
static LONG agile_refs, local_refs;
static IUnknown agile_object, local_object;
static IClassFactory agile_factory, local_factory;

static BOOL same_guid(REFGUID left,REFGUID right)
{
    if (left->Data1!=right->Data1 || left->Data2!=right->Data2 || left->Data3!=right->Data3)
        return FALSE;
    for (unsigned i=0;i<8;++i)
        if (left->Data4[i]!=right->Data4[i]) return FALSE;
    return TRUE;
}

static ULONG WINAPI object_addref(IUnknown *object)
{
    return InterlockedIncrement(object==&agile_object ? &agile_refs : &local_refs);
}
static ULONG WINAPI object_release(IUnknown *object)
{
    return InterlockedDecrement(object==&agile_object ? &agile_refs : &local_refs);
}
static HRESULT WINAPI object_query(IUnknown *object,REFIID iid,void **out)
{
    *out=NULL;
    if (!same_guid(iid,&unknown_iid) && !(object==&agile_object && same_guid(iid,&agile_iid)))
        return E_NOINTERFACE;
    object_addref(object);
    *out=object;
    return S_OK;
}
static IUnknownVtbl object_vtable={object_query,object_addref,object_release};
static IUnknown agile_object={&object_vtable}, local_object={&object_vtable};

static ULONG WINAPI factory_addref(IClassFactory *factory) { return 2; }
static ULONG WINAPI factory_release(IClassFactory *factory) { return 1; }
static HRESULT WINAPI factory_query(IClassFactory *factory,REFIID iid,void **out)
{
    *out=NULL;
    if (!same_guid(iid,&unknown_iid) && !same_guid(iid,&factory_iid)) return E_NOINTERFACE;
    *out=factory;
    return S_OK;
}
static HRESULT WINAPI create(IClassFactory *factory,IUnknown *outer,REFIID iid,void **out)
{
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MTA ||
        qualifier!=APTTYPEQUALIFIER_NONE) return E_UNEXPECTED;
    creation_thread=GetCurrentThreadId();
    if (creation_thread!=factory_thread) return E_UNEXPECTED;
    ++creations;
    return object_query(factory==&agile_factory ? &agile_object : &local_object,iid,out);
}
static HRESULT WINAPI lock_server(IClassFactory *factory,BOOL lock) { return S_OK; }
static IClassFactoryVtbl factory_vtable={factory_query,factory_addref,factory_release,create,lock_server};
static IClassFactory agile_factory={&factory_vtable}, local_factory={&factory_vtable};

HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void **out)
{
    *out=NULL;
    factory_thread=GetCurrentThreadId();
    if (same_guid(clsid,&agile_class)) return factory_query(&agile_factory,iid,out);
    if (same_guid(clsid,&local_class)) return factory_query(&local_factory,iid,out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

DWORD WINAPI ReadFreeActivation(DWORD *count)
{
    *count=creations;
    return creation_thread;
}
#else
static LONG registration_refs;
static ULONG WINAPI registration_add(IClassFactory *self) { return ++registration_refs; }
static ULONG WINAPI registration_drop(IClassFactory *self) { return --registration_refs; }
static HRESULT WINAPI registration_query(IClassFactory *self,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1!=1 && iid->Data1!=0) return E_NOINTERFACE;
    registration_add(self);
    *out=self;
    return S_OK;
}
static HRESULT WINAPI registration_create(IClassFactory *self,IUnknown *outer,REFIID iid,void **out)
{
    return registration_query(self,iid,out);
}
static IClassFactoryVtbl registration_methods={
    registration_query,registration_add,registration_drop,registration_create,NULL
};
static IClassFactory registration={&registration_methods};

static void check_registration(void)
{
    DWORD cookie=0, duplicate=0;
    IUnknown *object=NULL;
    if (CoRegisterClassObject(&local_class,(IUnknown *)&registration,CLSCTX_LOCAL_SERVER,
            REGCLS_MULTIPLEUSE,&cookie)!=S_OK || !cookie || registration_refs!=1) ExitProcess(8);
    if (CoRegisterClassObject(&local_class,(IUnknown *)&registration,CLSCTX_INPROC_SERVER,
            REGCLS_SINGLEUSE,&duplicate)!=CO_E_OBJISREG || duplicate || registration_refs!=1) ExitProcess(9);
    if (CoCreateInstance(&local_class,NULL,CLSCTX_INPROC_SERVER,&unknown_iid,(void **)&object)!=S_OK ||
        object!=(IUnknown *)&registration || IUnknown_Release(object)!=1) ExitProcess(10);
    if (CoRevokeClassObject(cookie)!=S_OK || registration_refs || CoRevokeClassObject(cookie)!=E_INVALIDARG)
        ExitProcess(11);
    if (CoRegisterClassObject(&local_class,(IUnknown *)&registration,CLSCTX_LOCAL_SERVER,
            REGCLS_SUSPENDED,&cookie)!=S_OK || registration_refs!=1) ExitProcess(12);
    if (CoCreateInstance(&local_class,NULL,CLSCTX_LOCAL_SERVER,&unknown_iid,(void **)&object)==S_OK ||
        CoResumeClassObjects()!=S_OK ||
        CoCreateInstance(&local_class,NULL,CLSCTX_LOCAL_SERVER,&unknown_iid,(void **)&object)!=S_OK ||
        object!=(IUnknown *)&registration || IUnknown_Release(object)!=1 ||
        CoSuspendClassObjects()!=S_OK ||
        CoCreateInstance(&local_class,NULL,CLSCTX_LOCAL_SERVER,&unknown_iid,(void **)&object)==S_OK ||
        CoResumeClassObjects()!=S_OK) ExitProcess(13);
}

static BOOL in_sta(void)
{
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    return CoGetApartmentType(&type,&qualifier)==S_OK && type==APTTYPE_MAINSTA &&
        qualifier==APTTYPEQUALIFIER_NONE;
}

void start(void)
{
    const DWORD caller=GetCurrentThreadId();
    if (CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)!=S_OK || !in_sta()) ExitProcess(1);
    IUnknown *object=NULL,*marker=NULL;
    if (CoCreateInstance(&agile_class,NULL,CLSCTX_INPROC_SERVER,&unknown_iid,(void **)&object)!=S_OK ||
        !object || !in_sta()) ExitProcess(2);
    if (IUnknown_QueryInterface(object,&agile_iid,(void **)&marker)!=S_OK || marker!=object)
        ExitProcess(3);
    IUnknown_Release(marker);
    if (IUnknown_Release(object)) ExitProcess(4);

    HMODULE server=GetModuleHandleW(L"execute-free-server.dll");
    DWORD (WINAPI *read_activation)(DWORD *)=server ? (void *)GetProcAddress(server,"ReadFreeActivation") : NULL;
    DWORD count=0, worker;
    if (!read_activation || !(worker=read_activation(&count)) || worker==caller || count!=1)
        ExitProcess(5);
    object=(IUnknown *)1;
    if (CoCreateInstance(&local_class,NULL,CLSCTX_INPROC_SERVER,&unknown_iid,(void **)&object)!=E_NOTIMPL ||
        object || !in_sta()) ExitProcess(6);
    if (!(worker=read_activation(&count)) || worker==caller || count!=2)
        ExitProcess(7);
    check_registration();
    CoUninitialize();
    if (registration_refs) ExitProcess(13);
    ExitProcess(42);
}
#endif
