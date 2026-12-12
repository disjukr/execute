#define COBJMACROS
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <bcrypt.h>
#include <shobjidl.h>
#include <sddl.h>
#ifndef RO_E_CLOSED
#define RO_E_CLOSED ((HRESULT)0x80000013)
#endif
#include <urlmon.h>

__declspec(dllimport) HRESULT WINAPI Bcp47GetExtensionSubstring(HSTRING,WCHAR,HSTRING *);
__declspec(dllimport) HRESULT WINAPI Bcp47Normalize(HSTRING,HSTRING *);
__declspec(dllimport) HRESULT WINAPI Bcp47GetIsoLanguageCode(HSTRING,HSTRING *);
__declspec(dllimport) HRESULT WINAPI Bcp47IsWellFormed(HSTRING,BOOL *);
__declspec(dllimport) HRESULT WINAPI Bcp47GetIsoScriptCode(HSTRING,HSTRING *);

static IUnknown *activation_service(const WCHAR *name,REFIID iid)
{
    UINT32 n=0;
    while (name[n]) ++n;
    HSTRING id=NULL;
    IUnknown *object=NULL;
    if (FAILED(WindowsCreateString(name,n,&id)) ||
        FAILED(RoGetActivationFactory(id,iid,(void **)&object)) || !object) ExitProcess(79);
    WindowsDeleteString(id);
    return object;
}

static void check_language_tags(void)
{
    HSTRING tag=NULL,script=NULL;
    static const IID statics={0xb23cd557,0x0865,0x46d4,{0x89,0xb8,0xd5,0x9b,0xe8,0x99,0x0f,0x0d}};
    static const IID prefs={0x01bf4326,0xed37,0x4e96,{0xb0,0xe9,0xc1,0x34,0x0d,0x1e,0xa1,0x58}};
    IUnknown *lang=activation_service(L"Windows.Globalization.Language",&statics);
    IUnknown *profile=activation_service(L"Windows.System.UserProfile.GlobalizationPreferences",&prefs);
    HRESULT (WINAPI *valid)(IUnknown *,HSTRING,BOOLEAN *)=((void **)lang->lpVtbl)[6];
    HRESULT (WINAPI *languages)(IUnknown *,IUnknown **)=((void **)profile->lpVtbl)[9];
    IUnknown *list=NULL;
    if (FAILED(languages(profile,&list)) || !list) ExitProcess(80);
    HRESULT (WINAPI *first)(IUnknown *,UINT32,HSTRING *)=((void **)list->lpVtbl)[6];
    BOOLEAN accepted=FALSE;
    if (FAILED(first(list,0,&tag)) || FAILED(valid(lang,tag,&accepted)) || !accepted) ExitProcess(81);
    WindowsDeleteString(tag);
    IUnknown_Release(list);
    IUnknown_Release(profile);
    BOOL well_formed=FALSE;
    if (FAILED(WindowsCreateString(L"zh-hant-TW",10,&tag)) ||
        FAILED(Bcp47IsWellFormed(tag,&well_formed)) || !well_formed ||
        FAILED(Bcp47GetIsoScriptCode(tag,&script))) ExitProcess(21);
    UINT32 length=0;
    const WCHAR *text=WindowsGetStringRawBuffer(script,&length);
    if (length!=4 || text[0]!='H' || text[1]!='a' || text[2]!='n' || text[3]!='t') ExitProcess(22);
    WindowsDeleteString(script);
    if (Bcp47GetExtensionSubstring(tag,'u',&script)!=S_OK || script) ExitProcess(82);
    WindowsDeleteString(tag);
    const WCHAR extended[]=L"ko-KR-U-NU-Kore-x-a-b";
    if (FAILED(WindowsCreateString(extended,ARRAYSIZE(extended)-1,&tag)) ||
        Bcp47GetExtensionSubstring(tag,'U',&script)!=S_OK) ExitProcess(83);
    text=WindowsGetStringRawBuffer(script,&length);
    if (length!=7) ExitProcess(84);
    for (UINT32 i=0;i<length;++i) if (text[i]!=L"nu-kore"[i]) ExitProcess(84);
    WindowsDeleteString(script);
    if (Bcp47Normalize(tag,&script)!=S_OK) ExitProcess(87);
    text=WindowsGetStringRawBuffer(script,&length);
    if (length!=ARRAYSIZE(extended)-1) ExitProcess(87);
    for (UINT32 i=0;i<length;++i) if (text[i]!=L"ko-KR-u-nu-kore-x-a-b"[i]) ExitProcess(87);
    WindowsDeleteString(script);
    if (Bcp47GetIsoLanguageCode(tag,&script)!=S_OK) ExitProcess(88);
    text=WindowsGetStringRawBuffer(script,&length);
    if (length!=2 || text[0]!='k' || text[1]!='o') ExitProcess(88);
    WindowsDeleteString(script);
    if (Bcp47GetExtensionSubstring(tag,'x',&script)!=S_OK) ExitProcess(85);
    text=WindowsGetStringRawBuffer(script,&length);
    if (length!=3 || text[0]!='a' || text[1]!='-' || text[2]!='b') ExitProcess(85);
    WindowsDeleteString(script);
    WindowsDeleteString(tag);
    if (FAILED(WindowsCreateString(L"en--US",6,&tag)) ||
        FAILED(Bcp47IsWellFormed(tag,&well_formed)) || well_formed ||
        FAILED(valid(lang,tag,&accepted)) || accepted) ExitProcess(23);
    IUnknown_Release(lang);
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

__declspec(dllimport) LONG WINAPI TpAllocWork(PTP_WORK *,PTP_WORK_CALLBACK,void *,PTP_CALLBACK_ENVIRON);
__declspec(dllimport) void WINAPI TpPostWork(PTP_WORK);
__declspec(dllimport) void WINAPI TpWaitForWork(PTP_WORK,BOOL);
__declspec(dllimport) void WINAPI TpReleaseWork(PTP_WORK);

static void CALLBACK native_work(PTP_CALLBACK_INSTANCE instance,void *context,PTP_WORK work)
{
    SetEvent((HANDLE)context);
}

static void check_native_work(void)
{
    HANDLE done=CreateEventW(NULL,FALSE,FALSE,NULL);
    PTP_WORK work=NULL;
    if (!done || TpAllocWork(&work,native_work,done,NULL)!=0 || !work) ExitProcess(63);
    TpPostWork(work);
    if (WaitForSingleObject(done,5000)!=WAIT_OBJECT_0) ExitProcess(64);
    TpWaitForWork(work,FALSE);
    TpReleaseWork(work);
    CloseHandle(done);
    if ((DWORD)TpAllocWork(&work,NULL,NULL,NULL)!=0xc000000d || work) ExitProcess(65);
}

static ULONG observer_refs=1;
static unsigned notifications;
static ULARGE_INTEGER registration;
static ULONG WINAPI observer_add(IInitializeSpy *self) { return ++observer_refs; }
static ULONG WINAPI observer_release(IInitializeSpy *self) { return --observer_refs; }
static HRESULT WINAPI observer_query(IInitializeSpy *self,REFIID id,void **out)
{
    *out=NULL;
    if (id->Data1 && id->Data1!=0x34) return E_NOINTERFACE;
    *out=self;
    observer_add(self);
    return S_OK;
}
static HRESULT WINAPI observer_before(IInitializeSpy *self,DWORD model,DWORD refs)
{
    if (refs!=1 || !(model&COINIT_APARTMENTTHREADED)) ExitProcess(66);
    notifications=1;
    return S_OK;
}
static HRESULT WINAPI observer_after(IInitializeSpy *self,HRESULT hr,DWORD model,DWORD refs)
{
    if (notifications!=1 || refs!=2 || hr!=S_FALSE) ExitProcess(67);
    notifications=2;
    return hr;
}
static HRESULT WINAPI observer_leaving(IInitializeSpy *self,DWORD refs)
{
    if (notifications!=2 || refs!=2) ExitProcess(68);
    notifications=3;
    return S_OK;
}
static HRESULT WINAPI observer_left(IInitializeSpy *self,DWORD refs)
{
    if (notifications!=3 || refs!=1 || CoRevokeInitializeSpy(registration)!=S_OK) ExitProcess(69);
    notifications=4;
    return S_OK;
}
static void check_apartment_observer(void)
{
    static IInitializeSpyVtbl methods={observer_query,observer_add,observer_release,observer_before,
        observer_after,observer_leaving,observer_left};
    static IInitializeSpy observer={&methods};
    if (CoRegisterInitializeSpy(&observer,&registration)!=S_OK) ExitProcess(70);
    if (RoInitialize(RO_INIT_SINGLETHREADED)!=S_FALSE) ExitProcess(71);
    RoUninitialize();
    if (notifications!=4 || observer_refs!=1) ExitProcess(72);
}

static void check_local_service(IGlobalInterfaceTable *service)
{
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    IStream *stream=NULL;
    LARGE_INTEGER start={0};
    ULONG size=0,read=0;
    DWORD prefix[2];
    if (CoGetMarshalSizeMax(&size,&unknown,(IUnknown *)service,MSHCTX_LOCAL,NULL,MSHLFLAGS_TABLESTRONG)!=S_OK ||
        size!=68 || CreateStreamOnHGlobal(NULL,TRUE,&stream)!=S_OK ||
        CoMarshalInterface(stream,&unknown,(IUnknown *)service,MSHCTX_LOCAL,NULL,MSHLFLAGS_TABLESTRONG)!=S_OK)
        ExitProcess(73);
    if (IStream_Seek(stream,start,STREAM_SEEK_SET,NULL)!=S_OK ||
        IStream_Read(stream,prefix,sizeof(prefix),&read)!=S_OK || read!=sizeof(prefix) ||
        prefix[0]!=0x574f454d || prefix[1]!=1) ExitProcess(77);
    for (unsigned i=0;i<2;++i) {
        IUnknown *copy=NULL;
        if (IStream_Seek(stream,start,STREAM_SEEK_SET,NULL)!=S_OK ||
            CoUnmarshalInterface(stream,&unknown,(void **)&copy)!=S_OK ||
            copy!=(IUnknown *)service) ExitProcess(74);
        IUnknown_Release(copy);
    }
    if (IStream_Seek(stream,start,STREAM_SEEK_SET,NULL)!=S_OK ||
        CoReleaseMarshalData(stream)!=S_OK) ExitProcess(75);
    IUnknown *stale=NULL;
    if (IStream_Seek(stream,start,STREAM_SEEK_SET,NULL)!=S_OK ||
        CoUnmarshalInterface(stream,&unknown,(void **)&stale)!=RPC_E_INVALID_OBJREF || stale) ExitProcess(76);
    IStream_Release(stream);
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

__declspec(dllimport) HRESULT WINAPI CreateStorageItemFromShellItem_FullTrustCaller_ForPackage(
    IShellItem *,DWORD,const void *,REFIID,void **);

static void check_child_lookup(IInspectable *folder,const WCHAR *name,UINT32 length,HRESULT expected)
{
    struct folder_methods {
        IInspectableVtbl base;
        void *operations[6];
        HRESULT (WINAPI *get_item)(IInspectable *,HSTRING,IInspectable **);
    };
    struct async_methods {
        IInspectableVtbl base;
        void *put_completed,*get_completed;
        HRESULT (WINAPI *results)(IInspectable *,IInspectable **);
    };
    IInspectable *op=NULL,*child=NULL;
    HSTRING value=NULL;
    if (FAILED(WindowsCreateString(name,length,&value))) ExitProcess(54);
    HRESULT hr=((const struct folder_methods *)folder->lpVtbl)->get_item(folder,value,&op);
    WindowsDeleteString(value);
    if (expected==E_INVALIDARG) {
        if (hr!=expected || op) ExitProcess(55);
        return;
    }
    if (FAILED(hr) || !op) ExitProcess(56);
    hr=((const struct async_methods *)op->lpVtbl)->results(op,&child);
    IInspectable_Release(op);
    if (hr!=expected || (!!child)!=SUCCEEDED(hr)) ExitProcess(57);
    if (child) IInspectable_Release(child);
}

__declspec(dllimport) HRESULT WINAPI PrivateCoInternetCombineIUri(IUri *,IUri *,DWORD,IUri **,DWORD_PTR);

static void check_resource_uri(void)
{
    IUri *base=NULL,*relative=NULL,*result=NULL;
    static const WCHAR expected[]=L"ms-resource:///Resources/AppName";
    BSTR absolute=NULL;
    if (FAILED(CreateUri(L"ms-resource:///Resources/",Uri_CREATE_CRACK_UNKNOWN_SCHEMES,0,&base)) ||
        FAILED(CreateUri(L"AppName",Uri_CREATE_ALLOW_RELATIVE,0,&relative)) ||
        FAILED(PrivateCoInternetCombineIUri(base,relative,0,&result,0))) ExitProcess(58);
    IUri_Release(relative);
    IUri_Release(base);
    if (IUri_GetAbsoluteUri(result,&absolute)!=S_OK || !absolute) ExitProcess(59);
    for (unsigned i=0;i<ARRAYSIZE(expected);i++) if (absolute[i]!=expected[i]) ExitProcess(60);
    SysFreeString(absolute);
    IUri_Release(result);
}

static void check_storage_folder(void)
{
    static const IID shell={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
    static const IID folder={0x72d1cb78,0xb3ef,0x4f75,{0xa8,0xb,0x6f,0xd9,0xda,0xe2,0x94,0x4b}};
    static const IID item={0x4207a996,0xca2f,0x42f7,{0xbd,0xe8,0x8b,0x10,0x45,0x7a,0x7f,0x30}};
    static const WCHAR path[]=L"C:\\Windows\\System32";
    IShellItem *source=NULL;
    IInspectable *view=NULL,*storage=NULL;
    if (FAILED(SHCreateItemFromParsingName(path,NULL,&shell,(void **)&source))) ExitProcess(45);
    if (FAILED(CreateStorageItemFromShellItem_FullTrustCaller_ForPackage(
        source,0,NULL,&folder,(void **)&view))) ExitProcess(46);
    IShellItem_Release(source);
    check_child_lookup(view,L"calc.exe",8,S_OK);
    check_child_lookup(view,L"execute-missing.file",20,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    check_child_lookup(view,L"..\\Test",7,E_INVALIDARG);
    if (FAILED(IInspectable_QueryInterface(view,&item,(void **)&storage))) ExitProcess(47);
    IInspectable_Release(view);
    struct item_methods {
        IInspectableVtbl base;
        void *operations[5];
        HRESULT (WINAPI *name)(IInspectable *,HSTRING *);
        HRESULT (WINAPI *path)(IInspectable *,HSTRING *);
    };
    const struct item_methods *methods=(const struct item_methods *)storage->lpVtbl;
    HSTRING value=NULL;
    UINT32 length=0;
    if (FAILED(methods->path(storage,&value))) ExitProcess(48);
    const WCHAR *text=WindowsGetStringRawBuffer(value,&length);
    if (length!=ARRAYSIZE(path)-1) ExitProcess(49);
    for (unsigned i=0;i<length;i++) if (text[i]!=path[i]) ExitProcess(50);
    WindowsDeleteString(value);
    if (FAILED(methods->name(storage,&value))) ExitProcess(51);
    text=WindowsGetStringRawBuffer(value,&length);
    if (length!=8 || text[0]!='S' || text[7]!='2') ExitProcess(52);
    WindowsDeleteString(value);
    if (IInspectable_Release(storage)) ExitProcess(53);
}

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

static unsigned nations;
static BOOL CALLBACK visit_nation(GEOID id)
{
    ++nations;
    return id!=134;
}

typedef void (WINAPI *service_cleanup)(HWND);
__declspec(dllimport) BOOL WINAPI SetWindowServicesDestroyCallback(HWND,service_cleanup);
static HWND retired;
static unsigned calls;
static void WINAPI cleanup_service(HWND hwnd) { retired=hwnd; ++calls; }
static void WINAPI unexpected_cleanup(HWND hwnd) { ExitProcess(94); }

static void check_window_services(void)
{
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"ViewServiceTest"};
    if (!RegisterClassW(&cls)) ExitProcess(95);
    HWND first=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    HWND second=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!first || !second || !SetWindowServicesDestroyCallback(first,cleanup_service) ||
        !SetWindowServicesDestroyCallback(first,cleanup_service) ||
        SetWindowServicesDestroyCallback(second,unexpected_cleanup) ||
        !SetWindowServicesDestroyCallback(second,cleanup_service) ||
        !SetWindowServicesDestroyCallback(second,NULL)) ExitProcess(96);
    if (!DestroyWindow(second) || calls || !DestroyWindow(first) || calls!=1 || retired!=first)
        ExitProcess(97);
}

static void check_memory_stream(void)
{
    static const IID random_id={0x905a0fe1,0xbc53,0x11df,{0x8c,0x49,0,0x1e,0x4f,0xc6,0x86,0xda}};
    IID input_id=random_id,output_id=random_id;
    input_id.Data1=0x905a0fe2;
    output_id.Data1=0x905a0fe6;
    HSTRING id=NULL;
    static const WCHAR name[]=L"Windows.Storage.Streams.InMemoryRandomAccessStream";
    IInspectable *instance=NULL;
    IUnknown *stream=NULL,*input=NULL,*output=NULL,*operation=NULL,*copy=NULL;
    if (FAILED(WindowsCreateString(name,ARRAYSIZE(name)-1,&id)) ||
        FAILED(RoActivateInstance(id,&instance)) ||
        FAILED(IInspectable_QueryInterface(instance,&random_id,(void **)&stream)) ||
        FAILED(IInspectable_QueryInterface(instance,&input_id,(void **)&input)) ||
        FAILED(IInspectable_QueryInterface(instance,&output_id,(void **)&output))) ExitProcess(98);
    static const IID writer_factory_id={0x338c67c2,0x8b84,0x4c2b,{0x9c,0x50,0x7b,0x87,0x67,0x84,0x7a,0x1f}};
    static const IID buffer_factory_id={0x71af914d,0xc10f,0x484b,{0xbc,0x50,0x14,0xbc,0x62,0x3b,0x3a,0x27}};
    static const IID byte_access_id={0x905a0fef,0xbc53,0x11df,{0x8c,0x49,0,0x1e,0x4f,0xc6,0x86,0xda}};
    IUnknown *writer_factory=activation_service(L"Windows.Storage.Streams.DataWriter",&writer_factory_id);
    IUnknown *buffer_factory=activation_service(L"Windows.Storage.Streams.Buffer",&buffer_factory_id);
    IUnknown *writer=NULL,*buffer=NULL,*access=NULL;
    typedef HRESULT (WINAPI *writer_fn)(IUnknown *,IUnknown *,IUnknown **);
    typedef HRESULT (WINAPI *buffer_fn)(IUnknown *,UINT32,IUnknown **);
    typedef HRESULT (WINAPI *write_fn)(IUnknown *,UINT32,BYTE *);
    typedef HRESULT (WINAPI *read_fn)(IUnknown *,IUnknown *,UINT32,int,IUnknown **);
    typedef HRESULT (WINAPI *result_fn)(IUnknown *,void *);
    typedef HRESULT (WINAPI *seek_fn)(IUnknown *,UINT64);
    BYTE bytes[160],*data=NULL;
    for (unsigned i=0;i<sizeof(bytes);++i) bytes[i]=(BYTE)i;
    UINT32 written=0,length=0;
    /* Two writes force the Wine buffer to grow beyond its initial capacity. */
    if (FAILED(((writer_fn *)writer_factory->lpVtbl)[6](writer_factory,output,&writer)) ||
        FAILED(((buffer_fn *)buffer_factory->lpVtbl)[6](buffer_factory,200,&buffer)) ||
        FAILED(((write_fn *)writer->lpVtbl)[12](writer,100,bytes)) ||
        FAILED(((write_fn *)writer->lpVtbl)[12](writer,60,bytes+100)) ||
        FAILED(((result_fn *)writer->lpVtbl)[29](writer,&operation)) ||
        FAILED(((result_fn *)operation->lpVtbl)[8](operation,&written)) || written!=160) ExitProcess(99);
    IUnknown_Release(operation);
    BYTE flushed[4]={0,2,3,4};
    if (FAILED(((result_fn *)writer->lpVtbl)[30](writer,&operation)) ||
        FAILED(((result_fn *)operation->lpVtbl)[8](operation,flushed)) ||
        !flushed[0] || flushed[1]!=2 || flushed[2]!=3 || flushed[3]!=4) ExitProcess(103);
    IUnknown_Release(operation);
    if (FAILED(((seek_fn *)stream->lpVtbl)[11](stream,0)) ||
        FAILED(((read_fn *)input->lpVtbl)[6](input,buffer,200,0,&operation)) ||
        FAILED(((result_fn *)operation->lpVtbl)[10](operation,&copy)) || copy!=buffer ||
        FAILED(((result_fn *)buffer->lpVtbl)[7](buffer,&length)) || length!=written ||
        FAILED(IUnknown_QueryInterface(buffer,&byte_access_id,(void **)&access)) ||
        FAILED(((result_fn *)access->lpVtbl)[3](access,&data))) ExitProcess(100);
    for (unsigned i=0;i<length;++i) if (data[i]!=bytes[i]) ExitProcess(101);
    IUnknown_Release(access);
    IUnknown_Release(copy);
    IUnknown_Release(operation);
    if (IUnknown_Release(buffer)) ExitProcess(102);
    static const IID close_id={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
    IUnknown *close=NULL;
    typedef HRESULT (WINAPI *close_fn)(IUnknown *);
    if (FAILED(IUnknown_QueryInterface(writer,&close_id,(void **)&close)) ||
        FAILED(((close_fn *)close->lpVtbl)[6](close)) || FAILED(((close_fn *)close->lpVtbl)[6](close)) ||
        ((write_fn *)writer->lpVtbl)[12](writer,1,bytes)!=RO_E_CLOSED ||
        ((seek_fn *)stream->lpVtbl)[11](stream,0)!=RO_E_CLOSED) ExitProcess(104);
    IUnknown_Release(close);
    IUnknown_Release(writer);
    IUnknown_Release(writer_factory);
    IUnknown_Release(buffer_factory);
    IUnknown_Release(input);
    IUnknown_Release(output);
    IUnknown_Release(stream);
    IInspectable_Release(instance);
    WindowsDeleteString(id);
}

static void check_view_section(void)
{
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,FALSE};
    const WCHAR name[]=L"Local\\GuestViewService";
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"S:(ML;CIOI;NXNWNR;;;S-1-16-8192)D:(A;;GA;;;S-1-5-21-0-0-0-1000)",
            SDDL_REVISION_1,&sa.lpSecurityDescriptor,NULL)) ExitProcess(89);
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,2048,name);
    LocalFree(sa.lpSecurityDescriptor);
    if (!section) ExitProcess(90);
    HANDLE copy=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    if (!copy || !CloseHandle(copy) || !CloseHandle(section)) ExitProcess(91);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;S-1-5-21-0-0-0-1001)",SDDL_REVISION_1,&sa.lpSecurityDescriptor,NULL))
        ExitProcess(92);
    if (CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,2048,name) ||
        GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(93);
    LocalFree(sa.lpSecurityDescriptor);
}

static void check_managed_group(void)
{
    struct { SID sid; DWORD rid; } group;
    DWORD bytes=sizeof(group);
    if (!CreateWellKnownSid(WinBuiltinDefaultSystemManagedGroupSid,NULL,&group,&bytes) ||
        bytes!=16 || group.sid.SubAuthorityCount!=2 || group.sid.IdentifierAuthority.Value[5]!=5 ||
        group.sid.SubAuthority[0]!=32 || group.rid!=581 ||
        !IsWellKnownSid(&group,WinBuiltinDefaultSystemManagedGroupSid)) ExitProcess(78);
}

void start(void) {
    check_managed_group();
    check_view_section();
    check_window_services();
    if (!EnumSystemGeoID(GEOCLASS_NATION,0,visit_nation) || !nations ||
        EnumSystemGeoID(0xffff,0,visit_nation) || GetLastError()!=ERROR_INVALID_FLAGS) ExitProcess(86);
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
    DWORD token=0;
    IGlobalInterfaceTable *roundtrip=NULL;
    if (IGlobalInterfaceTable_RegisterInterfaceInGlobal(git,(IUnknown *)git,&iid,&token)!=S_OK ||
        IGlobalInterfaceTable_GetInterfaceFromGlobal(git,token,&iid,(void **)&roundtrip)!=S_OK ||
        roundtrip!=git) ExitProcess(61);
    IGlobalInterfaceTable_Release(roundtrip);
    if (IGlobalInterfaceTable_RevokeInterfaceFromGlobal(git,token)!=S_OK ||
        IGlobalInterfaceTable_GetInterfaceFromGlobal(git,token,&iid,(void **)&roundtrip)!=E_INVALIDARG)
        ExitProcess(62);
    check_local_service(git);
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
    check_memory_stream();
    check_apartment_observer();
    check_native_work();
    check_resource_uri();
    check_storage_folder();
    RoUninitialize();
    ExitProcess(0);
}
