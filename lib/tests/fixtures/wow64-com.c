#define COBJMACROS
#include <windows.h>
#include <winstring.h>
#include <propidl.h>
#include <objbase.h>
#include <roapi.h>
#include <rpc.h>

static const GUID test_class={0xfabcb123,0x3124,0x4426,{0xaa,0x2d,0x38,0x08,0x46,0x51,0x72,0x12}};
static const GUID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static LONG refs=1;
static ULONG WINAPI add(IClassFactory *factory) { return InterlockedIncrement(&refs); }
static ULONG WINAPI drop(IClassFactory *factory) { return InterlockedDecrement(&refs); }
static HRESULT WINAPI query(IClassFactory *factory,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1>1) return E_NOINTERFACE;
    add(factory);
    *out=factory;
    return S_OK;
}
static HRESULT WINAPI create(IClassFactory *factory,IUnknown *outer,REFIID iid,void **out)
{
    if (outer) return CLASS_E_NOAGGREGATION;
    return query(factory,iid,out);
}
static HRESULT WINAPI lock(IClassFactory *factory,BOOL locked) { return S_OK; }
static IClassFactoryVtbl vtbl={query,add,drop,create,lock};
static IClassFactory factory={&vtbl};
static void activation(void)
{
    DWORD cookie=0;
    void *obj=(void *)1;
    if (CoCreateInstance(&test_class,NULL,CLSCTX_INPROC_SERVER,&unknown,&obj)!=REGDB_E_CLASSNOTREG ||
        obj || CoRegisterClassObject(&test_class,(IUnknown *)&factory,CLSCTX_LOCAL_SERVER,
        REGCLS_MULTIPLEUSE,&cookie)!=S_OK || !cookie || refs!=2) ExitProcess(10);
    if (CoCreateInstance(&test_class,NULL,CLSCTX_INPROC_SERVER,&unknown,&obj)!=S_OK ||
        obj!=&factory || refs!=3 || drop(obj)!=2) ExitProcess(11);
    MULTI_QI results[2]={{.pIID=&unknown},{.pIID=&test_class}};
    if (CoCreateInstanceEx(&test_class,NULL,CLSCTX_LOCAL_SERVER,NULL,2,results)!=CO_S_NOTALLINTERFACES ||
        results[0].hr!=S_OK || results[0].pItf!=(IUnknown *)&factory || results[1].hr!=E_NOINTERFACE ||
        results[1].pItf || drop((IClassFactory *)results[0].pItf)!=2) ExitProcess(12);
    if (CoRevokeClassObject(cookie)!=S_OK || refs!=1 ||
        CoCreateInstance(&test_class,NULL,CLSCTX_LOCAL_SERVER,&unknown,&obj)!=REGDB_E_CLASSNOTREG || obj)
        ExitProcess(13);
}

static void com_data(void)
{
    HMODULE com=LoadLibraryW(L"combase.dll");
    HRESULT (WINAPI *create)(PCWSTR,UINT32,HSTRING *)=(void *)GetProcAddress(com,"WindowsCreateString");
    PCWSTR (WINAPI *get)(HSTRING,UINT32 *)=(void *)GetProcAddress(com,"WindowsGetStringRawBuffer");
    HRESULT (WINAPI *release)(HSTRING)=(void *)GetProcAddress(com,"WindowsDeleteString");
    HRESULT (WINAPI *stream)(HGLOBAL,BOOL,IStream **)=(void *)GetProcAddress(com,"CreateStreamOnHGlobal");
    HSTRING text;
    UINT32 count=0;
    if (!com || !create || !get || !release || !stream || create(L"A\x03b2Z",3,&text)!=S_OK ||
        get(text,&count)[1]!=0x3b2 || count!=3 || release(text)!=S_OK) ExitProcess(27);
    IStream *s;
    ULONG written;
    HGLOBAL handle;
    if (stream(NULL,TRUE,&s)!=S_OK || IStream_Write(s,"abc",3,&written)!=S_OK || written!=3 ||
        GetHGlobalFromStream(s,&handle)!=S_OK || GlobalSize(handle)<3) ExitProcess(28);
    BYTE *data=GlobalLock(handle);
    if (!data || data[2]!='c') ExitProcess(29);
    GlobalUnlock(handle);
    if (IStream_Release(s)) ExitProcess(30);
    WCHAR guid[39];
    IID value;
    if (StringFromGUID2(&test_class,guid,39)!=39 || IIDFromString(guid,&value)!=S_OK ||
        value.Data1!=test_class.Data1 || value.Data4[7]!=test_class.Data4[7]) ExitProcess(31);
    PROPVARIANT src={.vt=VT_LPWSTR},dst;
    src.pwszVal=L"test";
    if (PropVariantCopy(&dst,&src)!=S_OK || dst.pwszVal==src.pwszVal ||
        lstrcmpW(dst.pwszVal,src.pwszVal) || PropVariantClear(&dst)!=S_OK || dst.vt!=VT_EMPTY)
        ExitProcess(32);
    FreeLibrary(com);
}

void start(void)
{
    com_data();
    void *out=(void *)1;
    if (CoCreateInstance(&test_class,NULL,CLSCTX_INPROC_SERVER,&unknown,&out)!=CO_E_NOTINITIALIZED || out)
        ExitProcess(8);
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    if (CoInitialize(NULL)!=S_OK || CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)!=S_FALSE ||
        CoInitializeEx(NULL,COINIT_MULTITHREADED)!=RPC_E_CHANGED_MODE) ExitProcess(1);
    HMODULE combase=LoadLibraryW(L"combase.dll");
    HRESULT (WINAPI *initialize)(RO_INIT_TYPE)=(void *)GetProcAddress(combase,"RoInitialize");
    void (WINAPI *uninitialize)(void)=(void *)GetProcAddress(combase,"RoUninitialize");
    HRESULT (WINAPI *apartment)(UINT64 *)=(void *)GetProcAddress(combase,"RoGetApartmentIdentifier");
    HRESULT (WINAPI *agile)(enum AgileReferenceOptions,REFIID,IUnknown *,IAgileReference **)=
        (void *)GetProcAddress(combase,"RoGetAgileReference");
    UINT64 before=0,after=0;
    if (!initialize || !uninitialize || !apartment || !agile || apartment(&before)!=S_OK || !before ||
        initialize(RO_INIT_MULTITHREADED)!=RPC_E_CHANGED_MODE ||
        initialize(RO_INIT_SINGLETHREADED)!=S_FALSE || apartment(&after)!=S_OK || before!=after) ExitProcess(30);
    IAgileReference *reference=NULL;
    IUnknown *resolved=NULL;
    if (agile(AGILEREFERENCE_DEFAULT,&unknown,(IUnknown *)&factory,&reference)!=S_OK || refs!=2 ||
        IAgileReference_Resolve(reference,&unknown,(void **)&resolved)!=S_OK || resolved!=(IUnknown *)&factory ||
        IUnknown_Release(resolved)!=2 || IAgileReference_Release(reference) || refs!=1) ExitProcess(31);
    uninitialize();
    if (OleInitialize(NULL)!=S_OK || OleInitialize(NULL)!=S_FALSE) ExitProcess(25);
    OleUninitialize();
    OleUninitialize();
    struct { ULONG_PTR value; DWORD guard; } token={0,42};
    IUnknown *identity=NULL;
    if (CoGetContextToken(&token.value)!=S_OK || !token.value || token.guard!=42 ||
        CoGetObjectContext(&unknown,(void **)&identity)!=S_OK || (ULONG_PTR)identity!=token.value)
        ExitProcess(21);
    /* Invoke the borrowed object's vtable in PE32. */
    IUnknown *again=NULL;
    if (identity->lpVtbl->QueryInterface(identity,&unknown,(void **)&again)!=S_OK || again!=identity)
        ExitProcess(22);
    again->lpVtbl->Release(again);
    CoUninitialize();
    if (CoGetContextToken(&token.value)!=S_OK || (ULONG_PTR)identity!=token.value) ExitProcess(23);
    identity->lpVtbl->Release(identity);
    if (CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MAINSTA) ExitProcess(2);
    activation();
    GUID guid;
    if (CoCreateGuid(&guid)!=S_OK || (guid.Data3>>12)!=4) ExitProcess(3);
    struct { RPC_CSTR a; RPC_WSTR w; DWORD end; } strings={NULL,NULL,42};
    GUID parsed;
    if (UuidCreate(&guid) || (guid.Data3>>12)!=4 || (guid.Data4[0]&0xc0)!=0x80 ||
        UuidToStringA(&guid,&strings.a) || !strings.a || strings.w ||
        UuidFromStringA(strings.a,&parsed) || parsed.Data1!=guid.Data1 ||
        UuidToStringW(&guid,&strings.w) || !strings.w || strings.end!=42 ||
        UuidFromStringW(strings.w,&parsed) || parsed.Data3!=guid.Data3) ExitProcess(7);
    for (unsigned i=0;i<=36;i++) if (strings.a[i]!=strings.w[i]) ExitProcess(8);
    if (RpcStringFreeA(&strings.a) || RpcStringFreeW(&strings.w) || strings.end!=42)
        ExitProcess(9);
    BYTE *p=CoTaskMemAlloc(8);
    if (!p) ExitProcess(4);
    p[7]=42;
    p=CoTaskMemRealloc(p,256);
    if (!p || p[7]!=42) ExitProcess(5);
    CoTaskMemFree(p);
    CoUninitialize();
    if (CoGetContextToken(&token.value)!=CO_E_NOTINITIALIZED || token.guard!=42) ExitProcess(24);
    if (CoInitializeEx(NULL,COINIT_MULTITHREADED)!=S_OK ||
        CoGetApartmentType(&type,&qualifier)!=S_OK || type!=APTTYPE_MTA) ExitProcess(6);
    if (OleInitialize(NULL)!=RPC_E_CHANGED_MODE) ExitProcess(26);
    CoUninitialize();
    ExitProcess(42);
}
