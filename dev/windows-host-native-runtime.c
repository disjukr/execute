#define COBJMACROS
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <bcrypt.h>

__declspec(dllimport) HRESULT WINAPI Bcp47IsWellFormed(HSTRING,BOOL *);
__declspec(dllimport) HRESULT WINAPI Bcp47GetIsoScriptCode(HSTRING,HSTRING *);

static void check_language_tags(void)
{
    HSTRING tag=NULL,script=NULL;
    BOOL well_formed=FALSE;
    if (FAILED(WindowsCreateString(L"zh-hant-TW",10,&tag)) ||
        FAILED(Bcp47IsWellFormed(tag,&well_formed)) || !well_formed ||
        FAILED(Bcp47GetIsoScriptCode(tag,&script))) ExitProcess(21);
    UINT32 length=0;
    const WCHAR *text=WindowsGetStringRawBuffer(script,&length);
    if (length!=4 || text[0]!='H' || text[1]!='a' || text[2]!='n' || text[3]!='t') ExitProcess(22);
    WindowsDeleteString(script);
    WindowsDeleteString(tag);
    if (FAILED(WindowsCreateString(L"en--US",6,&tag)) ||
        FAILED(Bcp47IsWellFormed(tag,&well_formed)) || well_formed) ExitProcess(23);
    WindowsDeleteString(tag);
}

/* The native framework queries topology before starting the managed app. */
static volatile int hits;
static LONG WINAPI handler(EXCEPTION_POINTERS *p) {
    if(p->ExceptionRecord->ExceptionCode!=0xe0000001) return EXCEPTION_CONTINUE_SEARCH;
    ++hits;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void CALLBACK signal_wait(void *context, BOOLEAN timed_out)
{
    if (!timed_out) SetEvent((HANDLE)context);
}

static int requested;
static HRESULT WINAPI requested_factory(HSTRING name,IActivationFactory **out)
{
    ++requested;
    *out=NULL;
    return E_ABORT;
}

__declspec(dllimport) ULONG WINAPI RtlIsDosDeviceName_U(const WCHAR *);
__declspec(dllimport) char WINAPI RtlQueryThreadPlaceholderCompatibilityMode(void);
__declspec(dllimport) char WINAPI RtlSetThreadPlaceholderCompatibilityMode(char);
__declspec(dllimport) BOOL WINAPI PathIsRootW(const WCHAR *);
__declspec(dllimport) void WINAPI PathQuoteSpacesW(WCHAR *);
__declspec(dllimport) void WINAPI PathUnquoteSpacesW(WCHAR *);

static void check_storage_paths(void)
{
    static WCHAR path[MAX_PATH]=L"C:\\Program Files";
    if (!PathIsRootW(L"C:\\") || PathIsRootW(path)) ExitProcess(40);
    PathQuoteSpacesW(path);
    if (path[0]!='"' || path[17]!='"') ExitProcess(41);
    PathUnquoteSpacesW(path);
    if (path[0]!='C' || path[16]) ExitProcess(42);
    if (RtlIsDosDeviceName_U(path) || RtlIsDosDeviceName_U(L"C:\\NUL")!=0x60006) ExitProcess(43);
    char old=RtlQueryThreadPlaceholderCompatibilityMode();
    if (RtlSetThreadPlaceholderCompatibilityMode(2)!=old ||
        RtlQueryThreadPlaceholderCompatibilityMode()!=2 ||
        RtlSetThreadPlaceholderCompatibilityMode(4)!=-1 ||
        RtlSetThreadPlaceholderCompatibilityMode(old)!=2) ExitProcess(44);
}

static void check_volume_and_case(void)
{
    WCHAR drives[105];
    DWORD mask=GetLogicalDrives();
    if (!(mask&4)) ExitProcess(35);
    DWORD count=GetLogicalDriveStringsW(105,drives);
    if (!count || count>104 || count%4 || drives[count]) ExitProcess(36);
    for (unsigned i=0;i<count;i+=4) {
        if (drives[i]<'A' || drives[i]>'Z' || drives[i+3]) ExitProcess(37);
        mask&=~(1u<<(drives[i]-'A'));
    }
    if (mask) ExitProcess(38);
    WCHAR volume[50],paths[5],text[]={L'Z',0,L'B',0};
    DWORD needed=0;
    if (!GetVolumeNameForVolumeMountPointW(L"c:\\",volume,50) || volume[48]!='\\' || volume[49])
        ExitProcess(31);
    if (GetVolumePathNamesForVolumeNameW(volume,NULL,0,&needed) || needed!=5 || GetLastError()!=ERROR_MORE_DATA)
        ExitProcess(32);
    if (!GetVolumePathNamesForVolumeNameW(volume,paths,5,&needed) || paths[0]!='C' ||
        paths[1]!=':' || paths[2]!='\\' || paths[3] || paths[4]) ExitProcess(33);
    if (CharLowerBuffW(text,3)!=3 || text[0]!='z' || text[2]!='b' ||
        CharLowerW((LPWSTR)(ULONG_PTR)'A')!=(LPWSTR)(ULONG_PTR)'a' ||
        CharPrevW(text,text+2)!=text+1) ExitProcess(34);
}

void start(void) {
    check_storage_paths();
    check_volume_and_case();
    DWORD bytes=0;
    if(GetLogicalProcessorInformation(NULL,&bytes)||!bytes||GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(1);
    HANDLE h=CreateMemoryResourceNotification(LowMemoryResourceNotification);
    if (!h || !CloseHandle(h)) ExitProcess(2);
    PVOID v=AddVectoredExceptionHandler(1,handler);
    if (!v) ExitProcess(3);
    RaiseException(0xe0000001,0,0,NULL);
    if (hits!=1||!RemoveVectoredExceptionHandler(v)||RemoveVectoredExceptionHandler(v)) ExitProcess(4);
    UCHAR data[32];
    if (BCryptGenRandom(NULL,data,sizeof(data),BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ExitProcess(5);
    ULONG len=0,size=0;
    if (BCryptGetProperty(BCRYPT_SHA256_ALG_HANDLE,BCRYPT_HASH_LENGTH,(PUCHAR)&len,4,&size,0)||size!=4||len!=32) ExitProcess(6);
    HANDLE ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE done=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE wait=NULL;
    if (!ready || !done || !RegisterWaitForSingleObject(&wait,ready,signal_wait,done,
                                                        INFINITE,WT_EXECUTEONLYONCE)) ExitProcess(7);
    if (!SetEvent(ready) || WaitForSingleObject(done,5000)!=WAIT_OBJECT_0) ExitProcess(8);
    if (!UnregisterWaitEx(wait,INVALID_HANDLE_VALUE)) ExitProcess(9);
    CloseHandle(ready);
    CloseHandle(done);
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) ExitProcess(10);
    UINT64 id=0,other=0;
    if (FAILED(RoGetApartmentIdentifier(&id)) || !id ||
        FAILED(RoGetApartmentIdentifier(&other)) || id!=other) ExitProcess(11);
    const CLSID table={0x323,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    const IID iid={0x146,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    IGlobalInterfaceTable *git=NULL;
    if (FAILED(CoCreateInstance(&table,NULL,CLSCTX_INPROC_SERVER,&iid,(void **)&git)) || !git)
        ExitProcess(12);
    IGlobalInterfaceTable_Release(git);
    HSTRING name=NULL;
    if (FAILED(WindowsCreateString(L"Test.Factory",12,&name))) ExitProcess(13);
    PFNGETACTIVATIONFACTORY callback=requested_factory;
    RO_REGISTRATION_COOKIE cookie=NULL;
    if (FAILED(RoRegisterActivationFactories(&name,&callback,1,&cookie)) || !cookie) ExitProcess(14);
    void *object=NULL;
    if (RoGetActivationFactory(name,&iid,&object)!=E_ABORT || requested!=1) ExitProcess(15);
    RoRevokeActivationFactories(cookie);
    if (SUCCEEDED(RoGetActivationFactory(name,&iid,&object)) || requested!=1) ExitProcess(16);
    WindowsDeleteString(name);
    check_language_tags();
    RoUninitialize();
    ExitProcess(0);
}
