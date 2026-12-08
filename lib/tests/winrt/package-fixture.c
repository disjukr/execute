#define COBJMACROS
#include <windows.h>
#include <activation.h>
#include <roapi.h>
#include <winstring.h>

HRESULT WINAPI ExecuteInstallWinRtPackageCatalog(const void *, UINT32);
NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **,const ACTCTXW *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG,void *,ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG,ULONG_PTR);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);

static const IID iid_factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const WCHAR counter[]=L"Execute.Fixture.Counter", sta[]=L"Execute.Fixture.StaOnly";
static const WCHAR missing[]=L"Execute.Fixture.MtaOnly", ambiguous[]=L"Execute.Fixture.ServerRejects";
static const WCHAR path[]=L"C:\\WinRtPackage\\Notepad\\fixture-activation.bin";
static BYTE bytes[8192];

static void check(BOOL value,unsigned code) { if (!value) ExitProcess(code); }
static unsigned length(const WCHAR *p) { unsigned n=0; while (*p++) ++n; return n; }
static void result(const WCHAR *name,HRESULT expected,unsigned code)
{
    HSTRING id=NULL;
    void *factory=(void *)1;
    check(WindowsCreateString(name,length(name),&id)==S_OK,code);
    HRESULT status=RoGetActivationFactory(id,&iid_factory,&factory);
    check(status==expected && (!!factory==SUCCEEDED(expected)),code);
    if (factory) IActivationFactory_Release((IActivationFactory *)factory);
    check(WindowsDeleteString(id)==S_OK,code);
}
static unsigned word(const BYTE *p) { return p[0] | (unsigned)p[1]<<8; }
static unsigned skip_text(unsigned i) { return i+4+2*word(bytes+i); }
static void check_declared_mode(unsigned size)
{
    unsigned first=skip_text(16), second=skip_text(skip_text(skip_text(first+2)))+2;
    /* Host codec sorts class IDs. Counter and ServerGone are different
     * lengths, so compare Counter and StaOnly in record 3 for the duplicate. */
    unsigned third=skip_text(skip_text(skip_text(second)))+2;
    unsigned n=word(bytes+first+2);
    check(word(bytes+third)==n && third+2+2*n<size,79);
    BYTE saved[512];
    for (unsigned j=0;j<2*n;++j) {
        saved[j]=bytes[third+2+j];
        bytes[third+2+j]=bytes[first+4+j];
    }
    check(ExecuteInstallWinRtPackageCatalog(bytes,size)==E_INVALIDARG,80);
    for (unsigned j=0;j<2*n;++j) bytes[third+2+j]=saved[j];
    unsigned dll=skip_text(skip_text(first+2));
    unsigned ext=dll+2+2*(word(bytes+dll)-3);
    BYTE old=bytes[ext];
    bytes[ext]='x';
    check(ExecuteInstallWinRtPackageCatalog(bytes,size)==E_INVALIDARG,81);
    bytes[ext]=old;
}
void start(void)
{
    check(RoInitialize(RO_INIT_MULTITHREADED)==S_OK,60);
    result(counter,REGDB_E_CLASSNOTREG,61);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'0') ExitProcess(42);

    HANDLE catalog=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    DWORD size=0;
    check(catalog!=INVALID_HANDLE_VALUE && ReadFile(catalog,bytes,sizeof(bytes),&size,NULL) &&
          CloseHandle(catalog) && size>32 && size<sizeof(bytes),62);
    check(ExecuteInstallWinRtPackageCatalog(bytes,size-2)==E_INVALIDARG,63);
    BYTE old=bytes[18]; /* first code unit of the exact EXE drive path */
    bytes[18]='Z';
    check(ExecuteInstallWinRtPackageCatalog(bytes,size)==E_ACCESSDENIED,64);
    bytes[18]=old;
    check_declared_mode(size);
    result(counter,REGDB_E_CLASSNOTREG,65); /* bad installs did not publish */
    check(ExecuteInstallWinRtPackageCatalog(bytes,size)==S_OK,66);
    check(ExecuteInstallWinRtPackageCatalog(bytes,size)==HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED),67);
    for (unsigned i=0;i<size;++i) bytes[i]=0xfe; /* must not mutate installed state */
    result(sta,E_NOTIMPL,68);
    result(missing,REGDB_E_CLASSNOTREG,69);
    result(ambiguous,REGDB_E_CLASSNOTREG,70);
    result(L"Execute.Fixture.OutOfGraph",REGDB_E_CLASSNOTREG,71);
    result(L"execute.fixture.counter",REGDB_E_CLASSNOTREG,72);
    result(L"Execute.Fixture.ServerGone",HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND),73);

    /* The same class name from an active reg-free context does not leak
       into the opted-in package catalog (including an ambiguous class). */
    ACTCTXW spec={.cbSize=sizeof(spec),.dwFlags=ACTCTX_FLAG_HMODULE_VALID|ACTCTX_FLAG_RESOURCE_NAME_VALID,
                  .lpResourceName=MAKEINTRESOURCEW(2),.hModule=GetModuleHandleW(NULL)};
    void *context=NULL;
    ULONG_PTR cookie=0;
    check(!RtlCreateActivationContext(&context,&spec) && context &&
          !RtlActivateActivationContext(0,context,&cookie) && cookie,74);
    RtlReleaseActivationContext(context);
    result(missing,REGDB_E_CLASSNOTREG,75);
    result(ambiguous,REGDB_E_CLASSNOTREG,76);

    HSTRING cname=NULL,native_name=NULL;
    IInspectable *obj=NULL;
    check(WindowsCreateString(counter,ARRAYSIZE(counter)-1,&cname)==S_OK &&
          RoActivateInstance(cname,&obj)==S_OK && obj,77);
    UINT32 chars=0;
    check(IInspectable_GetRuntimeClassName(obj,&native_name)==S_OK &&
          WindowsGetStringRawBuffer(native_name,&chars)[chars-1]==L'\ub3c4' &&
          IInspectable_Release(obj)==0,78);
    WindowsDeleteString(cname);
    WindowsDeleteString(native_name);
    RtlDeactivateActivationContext(0,cookie);
    RoUninitialize();
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_OK,82);
    result(sta,S_OK,83);
    RoUninitialize();
    ExitProcess(42);
}
