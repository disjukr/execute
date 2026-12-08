#define COBJMACROS
#include <windows.h>
#include <activation.h>
#include <roapi.h>
#include <winstring.h>
#include <objbase.h>
#include <stdint.h>

NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **,const ACTCTXW *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG,void *,ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG,ULONG_PTR);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);

static const IID iid_factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID wrong_iid={0x12345678,0x1234,0,{0,0,0,0,0,0,0,0}};
static const WCHAR class_name[]=L"Execute.Fixture.Counter", dll_name[]=L"execute-winrt-fixture.dll";

static void check(BOOL value,unsigned code) { if (!value) ExitProcess(code); }
static unsigned length(const WCHAR *p) { unsigned n=0; while (*p++) ++n; return n; }
static void result(const WCHAR *name,HRESULT expected,unsigned code)
{
    HSTRING id=NULL;
    void *factory=(void *)1;
    check(WindowsCreateString(name,length(name),&id)==S_OK,code);
    HRESULT hr=RoGetActivationFactory(id,&iid_factory,&factory);
    check(hr==expected && (!!factory==SUCCEEDED(expected)),code);
    if (factory) IActivationFactory_Release((IActivationFactory *)factory);
    check(WindowsDeleteString(id)==S_OK,code);
}
static HRESULT output(const WCHAR *name,IInspectable **instance)
{
    HSTRING id=NULL;
    HRESULT hr=WindowsCreateString(name,length(name),&id);
    if (SUCCEEDED(hr)) hr=RoActivateInstance(id,instance);
    WindowsDeleteString(id);
    return hr;
}
static void inspect(IInspectable *instance,unsigned code)
{
    static const WCHAR name[]=L"Execute.Fixture.\uc708\ub3c4";
    HSTRING s=NULL;
    UINT32 n;
    check(IInspectable_GetRuntimeClassName(instance,&s)==S_OK,code);
    const WCHAR *p=WindowsGetStringRawBuffer(s,&n);
    check(n==ARRAYSIZE(name)-1,code);
    for (unsigned i=0;i<=n;++i) check(p[i]==name[i],code);
    check(WindowsDeleteString(s)==S_OK,code);
}

static void hstring_self_test(void)
{
    static const WCHAR name[]=L"\uc2e4\ud589", embedded[]={L'X',0,L'Y',0};
    HSTRING_HEADER header;
    HSTRING reference=NULL,clone=NULL;
    BOOL has=FALSE;
    check(WindowsIsStringEmpty(NULL) && WindowsGetStringLen(NULL)==0,34);
    check(WindowsCreateStringReference(name,2,&header,&reference)==S_OK &&
          WindowsDuplicateString(reference,&clone)==S_OK && clone!=reference,35);
    check(WindowsGetStringLen(clone)==2 && WindowsGetStringRawBuffer(clone,NULL)[1]==name[1] &&
          WindowsDeleteString(reference)==S_OK && WindowsDeleteString(clone)==S_OK,36);
    check(WindowsCreateString(embedded,3,&clone)==S_OK &&
          WindowsStringHasEmbeddedNull(clone,&has)==S_OK && has,37);
    void *out=(void *)1;
    check(RoGetActivationFactory(clone,&iid_factory,&out)==E_INVALIDARG && !out &&
          WindowsDeleteString(clone)==S_OK,38);
    WCHAR *p=NULL;
    HSTRING_BUFFER b=NULL;
    check(WindowsPreallocateStringBuffer(2,&p,&b)==S_OK && p && b,39);
    p[0]=name[0]; p[1]=name[1];
    check(WindowsPromoteStringBuffer(b,&clone)==S_OK && WindowsGetStringLen(clone)==2 &&
          WindowsDeleteString(clone)==S_OK,40);
    check(WindowsPreallocateStringBuffer(2,&p,&b)==S_OK && WindowsDeleteStringBuffer(b)==S_OK,41);
}

/* The IAT alloc/free names are OLE32 forwards; realloc is from the COM
   API-set contract. Direct COMBASE entry points share actual guest blocks. */
static void test_task_memory(void)
{
    typedef void *(WINAPI *Alloc)(SIZE_T);
    typedef void (WINAPI *Free)(void *);
    HMODULE module=GetModuleHandleW(L"combase.dll");
    check(module!=NULL,101);
    Alloc direct_alloc=(Alloc)GetProcAddress(module,"CoTaskMemAlloc");
    Free direct_free=(Free)GetProcAddress(module,"CoTaskMemFree");
    check(direct_alloc && direct_free,102);
    BYTE *a=CoTaskMemAlloc(0), *b=CoTaskMemRealloc(NULL,0), *c=direct_alloc(17);
    check(a && b && c && a!=b && b!=c && a!=c,103);
    check(!((uintptr_t)a&15) && !((uintptr_t)b&15) && !((uintptr_t)c&15),104);
    CoTaskMemFree(b);
    CoTaskMemFree(c);
    direct_free(a);
    CoTaskMemFree(NULL);

    BYTE *buffer=CoTaskMemRealloc(NULL,39);
    check(buffer!=NULL,105);
    for (unsigned j=0;j<39;++j) buffer[j]=(BYTE)(j*7);
    BYTE *grown=CoTaskMemRealloc(buffer,571);
    check(grown!=NULL,106);
    for (unsigned j=0;j<39;++j) check(grown[j]==(BYTE)(j*7),107);
    BYTE *shrunk=CoTaskMemRealloc(grown,13);
    check(shrunk!=NULL,108);
    for (unsigned j=0;j<13;++j) check(shrunk[j]==(BYTE)(j*7),109);
    check(!CoTaskMemRealloc(shrunk,(SIZE_T)-1),110);
    for (unsigned j=0;j<13;++j) check(shrunk[j]==(BYTE)(j*7),111);
    check(HeapValidate(GetProcessHeap(),0,shrunk),112);
    check(!CoTaskMemRealloc(shrunk,0),113);
    check(!HeapValidate(GetProcessHeap(),0,shrunk),114);
}
static DWORD WINAPI fresh_thread(void *unused)
{
    result(class_name,CO_E_NOTINITIALIZED,51);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_OK,52);
    check(RoInitialize(RO_INIT_MULTITHREADED)==RPC_E_CHANGED_MODE,53);
    result(class_name,REGDB_E_CLASSNOTREG,54);
    RoUninitialize();
    return 42;
}

void start(void)
{
    test_task_memory(); /* Allocation does not require a COM apartment. */
    result(class_name,CO_E_NOTINITIALIZED,1);
    check(RoInitialize((RO_INIT_TYPE)77)==E_INVALIDARG,2);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_OK,3);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_FALSE,4);
    check(RoInitialize(RO_INIT_MULTITHREADED)==RPC_E_CHANGED_MODE,5);
    hstring_self_test();
    result(class_name,REGDB_E_CLASSNOTREG,6);
    check(!GetModuleHandleW(dll_name),7);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'0') ExitProcess(42);

    ACTCTXW spec={.cbSize=sizeof(spec),.dwFlags=ACTCTX_FLAG_HMODULE_VALID|ACTCTX_FLAG_RESOURCE_NAME_VALID,
                  .lpResourceName=MAKEINTRESOURCEW(2),.hModule=GetModuleHandleW(NULL)};
    void *context=NULL;
    ULONG_PTR cookie=0;
    check(!RtlCreateActivationContext(&context,&spec) && context,8);
    result(class_name,REGDB_E_CLASSNOTREG,9); /* create alone ≠ activate */
    check(!RtlActivateActivationContext(0,context,&cookie) && cookie,10);
    RtlReleaseActivationContext(context);
    result(L"Execute.Fixture.Unregistered",REGDB_E_CLASSNOTREG,11);
    result(L"Execute.Fixture.MtaOnly",E_NOTIMPL,12);
    check(!GetModuleHandleW(dll_name),13); /* wrong apartment cannot load */
    result(L"Execute.Fixture.MissingImage",HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND),14);
    result(L"Execute.Fixture.NoFactory",E_FAIL,15);
    result(L"Execute.Fixture.ServerRejects",CLASS_E_CLASSNOTAVAILABLE,16);
    HMODULE module=GetModuleHandleW(dll_name);
    typedef LONG (WINAPI *count_fn)(void);
    count_fn count=(count_fn)GetProcAddress(module,"ExecuteFixtureGetLiveCount");
    check(module && count && !count(),17);
    HSTRING id=NULL;
    check(WindowsCreateString(class_name,ARRAYSIZE(class_name)-1,&id)==S_OK,18);
    void *wrong=(void *)1;
    check(RoGetActivationFactory(id,&wrong_iid,&wrong)==E_NOINTERFACE && !wrong && !count(),19);
    WindowsDeleteString(id);
    RoUninitialize(); /* nested STA still active */
    result(L"Execute.Fixture.StaOnly",S_OK,20);
    IInspectable *instance=NULL;
    check(output(class_name,&instance)==S_OK && instance && count()==1,21);
    inspect(instance,22);
    RoUninitialize();
    result(class_name,CO_E_NOTINITIALIZED,23);
    check(RoInitialize(RO_INIT_MULTITHREADED)==S_OK,24);
    result(L"Execute.Fixture.StaOnly",E_NOTIMPL,25);
    result(L"Execute.Fixture.MtaOnly",S_OK,26);
    RtlDeactivateActivationContext(0,cookie);
    result(class_name,REGDB_E_CLASSNOTREG,27);
    inspect(instance,28); /* live object survives class de-registration */
    check(IInspectable_Release(instance)==0 && !count(),29);
    if (cmd[-1]==L'2') {
        HANDLE thread=CreateThread(NULL,0,fresh_thread,NULL,0,NULL);
        DWORD code=0;
        check(thread && WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
              GetExitCodeThread(thread,&code) && code==42 && CloseHandle(thread),55);
        /* The worker's STA does not change the parent's live MTA. */
        check(RoInitialize(RO_INIT_SINGLETHREADED)==RPC_E_CHANGED_MODE,56);
    }
    RoUninitialize();
    result(class_name,CO_E_NOTINITIALIZED,30);
    ExitProcess(42);
}
