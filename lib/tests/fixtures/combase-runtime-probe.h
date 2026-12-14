#include <propidl.h>
#include "../../wine/winrt/restricted-error-abi.h"
#include "api-information-probe.h"
#include "winrt-type-error-probe.h"
#include "core-window-probe.h"
#include "design-mode-probe.h"
#include "compositor-probe.h"

static void check_wide_origination(HMODULE com,HMODULE automation)
{
    BOOL (WINAPI *originate)(HRESULT,UINT,const WCHAR *)=(void *)required(com,"RoOriginateErrorW");
    HRESULT (WINAPI *get)(IRestrictedErrorInfo **)=(void *)required(com,"GetRestrictedErrorInfo");
    UINT (WINAPI *length)(BSTR)=(void *)required(automation,"SysStringLen");
    void (WINAPI *drop)(BSTR)=(void *)required(automation,"SysFreeString");
    WCHAR text[514];
    for (unsigned i=0;i<513;i++) text[i]=L'x';
    text[513]=0;
    for (unsigned test=0;test<3;test++) {
        if (test==2) text[1]=0;
        if (!originate(E_FAIL,test==1 ? 3 : 0,text)) ExitProcess(72);
        IRestrictedErrorInfo *info=NULL;
        BSTR description=NULL,message=NULL,sid=NULL;
        HRESULT code=S_OK;
        if (get(&info)!=S_OK || !info ||
            info->lpVtbl->GetErrorDetails(info,&description,&code,&message,&sid)!=S_OK ||
            code!=E_FAIL || length(message)!=(test==0 ? 512 : test==1 ? 3 : 1) ||
            !message || message[0]!=L'x') ExitProcess(73);
        drop(description); drop(message); drop(sid);
        info->lpVtbl->Release(info);
    }
    if (originate(S_OK,0,NULL)) ExitProcess(74);
}

static void check_free_threaded_marshaler(HMODULE com)
{
    static const GUID unknown_iid = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const GUID marshal_iid = {3,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HRESULT (WINAPI *create)(IUnknown *, IUnknown **) =
        (void *)required(com, "CoCreateFreeThreadedMarshaler");
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    IStream *(WINAPI *create_stream)(const BYTE *,UINT) =
        (void *)required(shcore, "SHCreateMemStream");
    IUnknown *object = NULL, *unmarshaled = NULL;
    IMarshal *marshal = NULL;
    if (create(NULL, NULL) != E_INVALIDARG || create(NULL, &object) != S_OK ||
        IUnknown_QueryInterface(object, &marshal_iid, (void **)&marshal) != S_OK)
        ExitProcess(191);
    DWORD size = 0;
    CLSID clsid;
    IStream *stream = create_stream(NULL, 0);
    if (!stream || IMarshal_GetUnmarshalClass(marshal, &unknown_iid, object, MSHCTX_INPROC,
        NULL, MSHLFLAGS_NORMAL, &clsid) != S_OK || clsid.Data1 != 0x33a ||
        IMarshal_GetMarshalSizeMax(marshal, &unknown_iid, object, MSHCTX_INPROC, NULL,
            MSHLFLAGS_NORMAL, &size) != S_OK || size != 28 ||
        IMarshal_GetMarshalSizeMax(marshal, &unknown_iid, object, MSHCTX_LOCAL, NULL,
            MSHLFLAGS_NORMAL, &size) != E_NOTIMPL)
        ExitProcess(192);
    LARGE_INTEGER origin = {0};
    if (IMarshal_MarshalInterface(marshal, stream, &unknown_iid, object, MSHCTX_INPROC, NULL,
            MSHLFLAGS_NORMAL) != S_OK || IStream_Seek(stream, origin, STREAM_SEEK_SET, NULL) != S_OK ||
        IMarshal_UnmarshalInterface(marshal, stream, &unknown_iid, (void **)&unmarshaled) != S_OK ||
        unmarshaled != object || IUnknown_Release(unmarshaled) != 2)
        ExitProcess(193);
    IStream_Release(stream);
    HRESULT (WINAPI *pack)(REFIID,IUnknown *,IStream **) =
        (void *)required(com,"CoMarshalInterThreadInterfaceInStream");
    HRESULT (WINAPI *unpack)(IStream *,REFIID,void **) =
        (void *)required(com,"CoGetInterfaceAndReleaseStream");
    stream=NULL;
    unmarshaled=NULL;
    if (unpack(NULL,&unknown_iid,(void **)&unmarshaled)!=E_INVALIDARG ||
        pack(&unknown_iid,object,&stream)!=S_OK || !stream || IStream_AddRef(stream)!=2 ||
        unpack(stream,&unknown_iid,(void **)&unmarshaled)!=S_OK || unmarshaled!=object ||
        IStream_Release(stream)!=0 || IUnknown_Release(unmarshaled)!=2) ExitProcess(194);
    if (IMarshal_Release(marshal) != 1 || IUnknown_Release(object) != 0) ExitProcess(194);
}

static void check_registered_com_class(HMODULE com)
{
    static const GUID file_open = {0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
    static const GUID unknown_iid = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const GUID missing = {0xcd131027,8,31,{1,2,3,4,5,6,7,8}};
    HRESULT (WINAPI *create)(REFCLSID,IUnknown *,DWORD,REFIID,void **) =
        (void *)required(com, "CoCreateInstance");
    HRESULT (WINAPI *initialize)(void *, DWORD) = (void *)required(com, "CoInitializeEx");
    void (WINAPI *uninitialize)(void) = (void *)required(com, "CoUninitialize");
    IUnknown *dialog = (IUnknown *)1;
    HRESULT (WINAPI *enable)(void *)=(void *)required(com,"CoEnableCallCancellation");
    HRESULT (WINAPI *disable)(void *)=(void *)required(com,"CoDisableCallCancellation");
    HRESULT (WINAPI *cancel)(DWORD,ULONG)=(void *)required(com,"CoCancelCall");
    if (disable(NULL)!=CO_E_CANCEL_DISABLED || enable(NULL) || enable(NULL) ||
        cancel(0,0)!=RPC_E_CALL_COMPLETE || disable(NULL) || disable(NULL) ||
        disable(NULL)!=CO_E_CANCEL_DISABLED) ExitProcess(203);
    if (create(&file_open, NULL, CLSCTX_INPROC_SERVER, &unknown_iid, (void **)&dialog) != CO_E_NOTINITIALIZED ||
        dialog || initialize(NULL, COINIT_MULTITHREADED) != S_OK ||
        create(&file_open, NULL, CLSCTX_INPROC_SERVER, &unknown_iid, (void **)&dialog) != E_NOTIMPL ||
        dialog) ExitProcess(200);
    uninitialize();
    if (initialize(NULL, COINIT_APARTMENTTHREADED) != S_OK ||
        create(&missing, NULL, CLSCTX_INPROC_SERVER, &unknown_iid, (void **)&dialog) != REGDB_E_CLASSNOTREG ||
        dialog || create(&file_open, NULL, CLSCTX_INPROC_SERVER, &unknown_iid, (void **)&dialog) != S_OK ||
        !dialog || IUnknown_Release(dialog) != 0) ExitProcess(201);
    uninitialize();
}

static void check_guid_helper(HMODULE com)
{
    static const GUID iid={0x59c7966b,0xae52,0x5283,{0xad,0x7f,0xa1,0xb9,0xe9,0x67,0x8a,0xdd}};
    static const WCHAR name[]=L"Windows.Foundation.GuidHelper";
    HRESULT (WINAPI *make)(const WCHAR *,UINT,void **)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(void *)=(void *)required(com,"WindowsDeleteString");
    HRESULT (WINAPI *factory)(void *,REFIID,void **)=(void *)required(com,"RoGetActivationFactory");
    struct helper_methods {
        IUnknownVtbl unknown;
        FARPROC inspectable[3];
        HRESULT (WINAPI *create)(void *,GUID *);
        HRESULT (WINAPI *empty)(void *,GUID *);
        HRESULT (WINAPI *equals)(void *,const GUID *,const GUID *,BOOLEAN *);
    };
    void *id=NULL;
    const struct helper_methods **helper=NULL;
    GUID created,empty,zero={0};
    BOOLEAN equal;
    if (make(name,ARRAYSIZE(name)-1,&id) || factory(id,&iid,(void **)&helper) || !helper ||
        (*helper)->create(helper,&created) || (created.Data3>>12)!=4 ||
        (*helper)->empty(helper,&empty) || (*helper)->equals(helper,&empty,&zero,&equal) || !equal ||
        (*helper)->equals(helper,&empty,&created,&equal) || equal || drop(id)) ExitProcess(202);
    IUnknown_Release((IUnknown *)helper);
}

static void CALLBACK signal_com_apc(ULONG_PTR param)
{
    *(volatile DWORD *)param=42;
}

static void check_apartment_waits(HRESULT (WINAPI *wait)(DWORD,DWORD,ULONG,HANDLE *,DWORD *))
{
    HMODULE user=LoadLibraryW(L"user32.dll");
    BOOL (WINAPI *post)(HWND,UINT,WPARAM,LPARAM)=(void *)required(user,"PostMessageW");
    BOOL (WINAPI *peek)(MSG *,HWND,UINT,UINT,UINT)=(void *)required(user,"PeekMessageW");
    HANDLE objects[2]={CreateEventW(NULL,TRUE,FALSE,NULL),CreateEventW(NULL,TRUE,TRUE,NULL)};
    DWORD index;
    if (!objects[0] || !objects[1] || wait(0,10,2,objects,&index)!=S_OK || index!=1 ||
        wait(COWAIT_WAITALL,0,2,objects,&index)!=RPC_S_CALLPENDING ||
        !SetEvent(objects[0]) || wait(COWAIT_WAITALL,0,2,objects,&index)!=S_OK || index!=0 ||
        !ResetEvent(objects[0])) ExitProcess(2289);
    MSG msg;
    if (!post(NULL,WM_APP+73,6,7) || wait(COWAIT_INPUTAVAILABLE,10,1,objects,&index)!=RPC_S_CALLPENDING ||
        !peek(&msg,NULL,WM_APP+73,WM_APP+73,PM_REMOVE) || msg.wParam!=6 || msg.lParam!=7) ExitProcess(2290);
    volatile DWORD called=0;
    if (!QueueUserAPC(signal_com_apc,GetCurrentThread(),(ULONG_PTR)&called) ||
        wait(COWAIT_ALERTABLE,2000,1,objects,&index)!=S_OK ||
        index!=WAIT_IO_COMPLETION || called!=42) ExitProcess(2291);
    CloseHandle(objects[0]);
    CloseHandle(objects[1]);
    FreeLibrary(user);
}

static void check_combase_runtime(void)
{
    HMODULE com = LoadLibraryW(L"combase.dll");
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    HMODULE automation = LoadLibraryW(L"oleaut32.dll");
    HRESULT (WINAPI *initialize)(void *, DWORD) = (void *)required(com, "CoInitializeEx");
    void (WINAPI *uninitialize)(void) = (void *)required(ole, "CoUninitialize");
    HRESULT (WINAPI *ro_initialize)(DWORD) = (void *)required(com, "RoInitialize");
    HRESULT (WINAPI *guid_create)(GUID *) = (void *)required(ole, "CoCreateGuid");
    HRESULT (WINAPI *wait)(DWORD,DWORD,ULONG,HANDLE *,DWORD *) =
        (void *)required(com, "CoWaitForMultipleHandles");
    HRESULT (WINAPI *clear)(PROPVARIANT *) = (void *)required(com, "PropVariantClear");
    void *(WINAPI *allocate)(SIZE_T) = (void *)required(com, "CoTaskMemAlloc");
    SAFEARRAY *(WINAPI *array_create)(VARTYPE,LONG,ULONG) =
        (void *)required(automation, "SafeArrayCreateVector");
    BSTR (WINAPI *string_create)(const WCHAR *) = (void *)required(automation, "SysAllocString");
    if (initialize(NULL, COINIT_APARTMENTTHREADED) != S_OK ||
        initialize(NULL, COINIT_MULTITHREADED) != RPC_E_CHANGED_MODE || ro_initialize(0) != S_FALSE)
        ExitProcess(181);
    check_apartment_waits(wait);
    uninitialize();
    if (initialize(NULL, COINIT_MULTITHREADED) != RPC_E_CHANGED_MODE) ExitProcess(182);
    uninitialize();
    if (initialize(NULL, COINIT_MULTITHREADED) != S_OK) ExitProcess(183);
    HRESULT (WINAPI *lock)(IUnknown *,BOOL,BOOL) = (void *)required(com, "CoLockObjectExternal");
    HRESULT (WINAPI *make)(IUnknown *,IUnknown **) = (void *)required(com, "CoCreateFreeThreadedMarshaler");
    IUnknown *held = NULL;
    if (make(NULL,&held)!=S_OK || lock(held,TRUE,FALSE)!=S_OK ||
        lock(held,TRUE,FALSE)!=S_OK || IUnknown_Release(held)!=2 ||
        lock(held,FALSE,FALSE)!=S_OK || lock(held,FALSE,TRUE)!=S_OK) ExitProcess(192);
    ULONG flags=MSHCTX_INPROC;
    ULONG (WINAPI *size)(ULONG *,ULONG,HICON *)=(void *)required(com,"HICON_UserSize");
    BYTE *(WINAPI *put)(ULONG *,BYTE *,HICON *)=(void *)required(com,"HICON_UserMarshal");
    BYTE *(WINAPI *get)(ULONG *,BYTE *,HICON *)=(void *)required(com,"HICON_UserUnmarshal");
    DWORD wire[3]={0};
    HICON original=(HICON)(UINT_PTR)0x1234, restored=NULL;
    if (size(&flags,1,&original)!=12 || put(&flags,(BYTE *)wire+1,&original)!=(BYTE *)(wire+3) ||
        get(&flags,(BYTE *)wire+1,&restored)!=(BYTE *)(wire+3) || restored!=original)
        ExitProcess(193);
    check_guid_helper(com);
    check_api_information(com);
    check_classic_core_window(com);
    check_design_mode(com);
    check_compositor(com);
    check_winrt_type_and_error_reporting(com);
    check_wide_origination(com,automation);
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *event_create)(void *,BOOL,BOOL,LPCWSTR) =
        (void *)required(kernel, "CreateEventW");
    BOOL (WINAPI *event_close)(HANDLE) = (void *)required(kernel, "CloseHandle");
    HANDLE event = event_create(NULL, FALSE, TRUE, NULL);
    DWORD index = 7;
    if (!event || wait(COWAIT_WAITALL, 0, 1, &event, &index) != S_OK || index != 0 ||
        wait(0, 0, 1, &event, &index) != RPC_S_CALLPENDING ||
        wait(0, 0, 0, &event, &index) != RPC_E_NO_SYNC || !event_close(event))
        ExitProcess(189);
    uninitialize();

    GUID first, second;
    if (guid_create(NULL) != E_INVALIDARG || guid_create(&first) != S_OK ||
        guid_create(&second) != S_OK || (first.Data3 >> 12) != 4 ||
        (first.Data4[0] >> 6) != 2 || (second.Data3 >> 12) != 4 || (second.Data4[0] >> 6) != 2)
        ExitProcess(184);
    BOOL identical = TRUE;
    for (unsigned i = 0; i < sizeof(first); i++)
        if (((BYTE *)&first)[i] != ((BYTE *)&second)[i]) identical = FALSE;
    if (identical) ExitProcess(185);

    HRESULT (WINAPI *parse_iid)(LPCOLESTR, IID *) = (void *)required(com, "IIDFromString");
    HRESULT (WINAPI *copy)(PROPVARIANT *,const PROPVARIANT *) = (void *)required(com, "PropVariantCopy");
    if (parse_iid(L"invalid", &first) != E_INVALIDARG ||
        parse_iid(L"{01234567-89AB-CDEF-0102-030405060708}", &first) != S_OK ||
        first.Data1 != 0x01234567 || first.Data4[7] != 8) ExitProcess(186);
    PROPVARIANT variant = {0}, source = {0};
    source.vt = VT_LPWSTR;
    source.pwszVal = L"metadata";
    if (copy(&variant,&source) != S_OK || variant.vt != VT_LPWSTR ||
        !variant.pwszVal || variant.pwszVal == source.pwszVal || variant.pwszVal[7] != 'a' ||
        variant.pwszVal[8] || clear(&variant) != S_OK) ExitProcess(186);
    variant.vt = VT_ARRAY | VT_I4;
    variant.parray = array_create(VT_I4, -1, 2);
    if (!variant.parray || clear(&variant) != S_OK || variant.vt != VT_EMPTY || variant.parray)
        ExitProcess(186);
    variant.vt = VT_VECTOR | VT_BSTR;
    variant.cabstr.cElems = 1;
    variant.cabstr.pElems = allocate(sizeof(BSTR));
    if (!variant.cabstr.pElems || !(variant.cabstr.pElems[0] = string_create(L"owned")) ||
        clear(&variant) != S_OK || variant.vt != VT_EMPTY || variant.cabstr.pElems)
        ExitProcess(187);
    variant.vt = 0x7fff;
    if (clear(NULL) != S_OK || clear(&variant) != STG_E_INVALIDPARAMETER || variant.vt != VT_EMPTY)
        ExitProcess(188);
    check_free_threaded_marshaler(com);
    check_registered_com_class(com);
}
