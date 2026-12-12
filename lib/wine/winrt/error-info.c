#define COBJMACROS
#define CONST_VTABLE
#define _OLEAUT32_
#define INITGUID
#include <windows.h>
#include <oleauto.h>
#include <winstring.h>
#include <stdint.h>
#include "restricted-error-abi.h"

enum {
    error_suppress_exceptions=1, error_force_exceptions=2,
    error_use_seterrorinfo=4, error_suppress_seterrorinfo=8,
};
static LONG error_reporting_flags=error_use_seterrorinfo;

BOOL WINAPI IsErrorPropagationEnabled(void)
{
    LONG flags=InterlockedCompareExchange(&error_reporting_flags,0,0);
    return (flags & error_use_seterrorinfo) && !(flags & error_suppress_seterrorinfo);
}

HRESULT WINAPI RoGetErrorReportingFlags(UINT32 *flags)
{
    if (!flags) return E_POINTER;
    *flags=InterlockedCompareExchange(&error_reporting_flags,0,0);
    return S_OK;
}

HRESULT WINAPI RoSetErrorReportingFlags(UINT32 flags)
{
    if (flags & ~(error_suppress_exceptions|error_force_exceptions|
                  error_use_seterrorinfo|error_suppress_seterrorinfo))
        return E_INVALIDARG;
    if (flags & error_force_exceptions) return E_NOTIMPL;
    InterlockedExchange(&error_reporting_flags,flags);
    return S_OK;
}

/* Use the same FLS cleanup path as the rest of the guest runtime. */
static volatile LONG error_slot = FLS_OUT_OF_INDEXES;

static void WINAPI release_error_info(void *value)
{
    IErrorInfo *info = value;
    if (info) IErrorInfo_Release(info);
}

static DWORD get_error_slot(BOOL create)
{
    LONG slot = InterlockedCompareExchange(&error_slot, FLS_OUT_OF_INDEXES, FLS_OUT_OF_INDEXES);
    if ((DWORD)slot == FLS_OUT_OF_INDEXES && create)
    {
        DWORD candidate = FlsAlloc(release_error_info);
        if (candidate == FLS_OUT_OF_INDEXES) return candidate;
        slot = InterlockedCompareExchange(&error_slot, candidate, FLS_OUT_OF_INDEXES);
        if ((DWORD)slot == FLS_OUT_OF_INDEXES) return candidate;
        FlsFree(candidate);
    }
    return slot;
}

static void *error_alloc(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
}

static void error_free(void *p)
{
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

static WCHAR *error_strdup(const WCHAR *value)
{
    if (!value) return NULL;
    SIZE_T count = 1;
    while (value[count - 1]) ++count;
    WCHAR *copy = error_alloc(count * sizeof(*copy));
    if (copy)
        for (SIZE_T i = 0; i < count; ++i) copy[i] = value[i];
    return copy;
}

/* Wine delay-imports OleAut32. Resolve its allocator when a getter needs it. */
static BSTR error_alloc_bstr(const WCHAR *value)
{
    if (!value) return NULL;
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    if (!oleaut) oleaut = LoadLibraryW(L"oleaut32.dll");
    if (!oleaut) return NULL;
    BSTR (WINAPI *alloc)(LPCOLESTR) = (void *)GetProcAddress(oleaut, "SysAllocString");
    return alloc ? alloc(value) : NULL;
}

static BOOL equal_iid(REFIID left, REFIID right)
{
    const BYTE *a = (const BYTE *)left, *b = (const BYTE *)right;
    for (SIZE_T i = 0; i < sizeof(IID); ++i)
        if (a[i] != b[i]) return FALSE;
    return TRUE;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define malloc error_alloc
#define free error_free
#define wcsdup error_strdup
#define SysAllocString error_alloc_bstr
#undef IsEqualIID
#define IsEqualIID equal_iid
#include "wine-errorinfo.inc"

HRESULT WINAPI GetErrorInfo(ULONG reserved, IErrorInfo **info)
{
    if (reserved || !info) return E_INVALIDARG;
    *info = NULL;
    DWORD slot = get_error_slot(FALSE);
    if (slot == FLS_OUT_OF_INDEXES) return S_FALSE;
    IErrorInfo *value = FlsGetValue(slot);
    if (!value) return S_FALSE;
    if (!FlsSetValue(slot, NULL)) return E_OUTOFMEMORY;
    *info = value;
    return S_OK;
}

HRESULT WINAPI SetErrorInfo(ULONG reserved, IErrorInfo *info)
{
    if (reserved) return E_INVALIDARG;
    DWORD slot = get_error_slot(info != NULL);
    if (slot == FLS_OUT_OF_INDEXES) return info ? E_OUTOFMEMORY : S_OK;
    IErrorInfo *prev = FlsGetValue(slot);
    if (info) IErrorInfo_AddRef(info);
    if (!FlsSetValue(slot, info))
    {
        release_error_info(info);
        return E_OUTOFMEMORY;
    }
    release_error_info(prev);
    return S_OK;
}

static const IID restricted_error_id={0x82ba7092,0x4c88,0x427d,{0xa7,0xbc,0x16,0xdd,0x93,0xfe,0xb6,0x7e}};
static const IID language_error_id={0x04a2dbf3,0xdf83,0x116c,{0x09,0x46,0x08,0x12,0xab,0xf6,0xe0,0x7d}};
static const IID agile_object_id={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
static const IRestrictedErrorInfoVtbl restricted_error_vtbl;
static const IErrorInfoVtbl classic_restricted_vtbl;
static const ILanguageExceptionErrorInfoVtbl language_error_vtbl;

struct restricted_error {
    IRestrictedErrorInfo iface;
    IErrorInfo classic;
    ILanguageExceptionErrorInfo language;
    IUnknown *exception;
    LONG refs;
    HRESULT code;
    UINT chars;
    WCHAR generic[512];
    WCHAR message[512];
};

static struct restricted_error *restricted_from_classic(IErrorInfo *classic)
{
    return CONTAINING_RECORD(classic,struct restricted_error,classic);
}

static HRESULT WINAPI restricted_query(IRestrictedErrorInfo *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct restricted_error *object=(struct restricted_error *)iface;
    if (equal_iid(iid,&IID_IUnknown) || equal_iid(iid,&IID_IErrorInfo))
        *out=&object->classic;
    else if (equal_iid(iid,&restricted_error_id))
        *out=iface;
    else if (object->language.lpVtbl && equal_iid(iid,&language_error_id))
        *out=&object->language;
    else return E_NOINTERFACE;
    InterlockedIncrement(&object->refs);
    return S_OK;
}

static ULONG WINAPI restricted_add(IRestrictedErrorInfo *iface)
{
    return InterlockedIncrement(&((struct restricted_error *)iface)->refs);
}

static ULONG WINAPI restricted_drop(IRestrictedErrorInfo *iface)
{
    struct restricted_error *object=(struct restricted_error *)iface;
    ULONG remaining=InterlockedDecrement(&object->refs);
    if (!remaining) {
        if (object->exception) IUnknown_Release(object->exception);
        error_free(object);
    }
    return remaining;
}

static HMODULE restricted_automation(void)
{
    HMODULE module=GetModuleHandleW(L"oleaut32.dll");
    return module ? module : LoadLibraryW(L"oleaut32.dll");
}

static HRESULT WINAPI restricted_details(IRestrictedErrorInfo *iface,BSTR *description,HRESULT *code,
                                         BSTR *message,BSTR *capability_sid)
{
    if (!description || !code || !message || !capability_sid) return E_POINTER;
    struct restricted_error *object=(struct restricted_error *)iface;
    *description=*message=*capability_sid=NULL;
    *code=object->code;
    HMODULE module=restricted_automation();
    if (!module) return E_NOTIMPL;
    BSTR (WINAPI *alloc)(LPCOLESTR,UINT)=(void *)GetProcAddress(module,"SysAllocStringLen");
    void (WINAPI *release)(BSTR)=(void *)GetProcAddress(module,"SysFreeString");
    if (!alloc || !release) return E_NOTIMPL;
    BSTR generic=error_alloc_bstr(object->generic);
    if (!generic) return E_OUTOFMEMORY;
    BSTR text=alloc(object->message,object->chars);
    if (!text) { release(generic); return E_OUTOFMEMORY; }
    *description=generic;
    *message=text;
    return S_OK;
}

static HRESULT WINAPI restricted_reference(IRestrictedErrorInfo *iface,BSTR *reference)
{
    if (!reference) return E_POINTER;
    *reference=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI restricted_classic_query(IErrorInfo *iface,REFIID iid,void **out)
{ return restricted_query(&restricted_from_classic(iface)->iface,iid,out); }
static ULONG WINAPI restricted_classic_add(IErrorInfo *iface)
{ return restricted_add(&restricted_from_classic(iface)->iface); }
static ULONG WINAPI restricted_classic_drop(IErrorInfo *iface)
{ return restricted_drop(&restricted_from_classic(iface)->iface); }
static HRESULT WINAPI restricted_classic_guid(IErrorInfo *iface,GUID *guid)
{
    if (!guid) return E_POINTER;
    *guid=(GUID){0};
    return S_OK;
}
static HRESULT WINAPI restricted_classic_empty(IErrorInfo *iface,BSTR *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static HRESULT WINAPI restricted_classic_description(IErrorInfo *iface,BSTR *out)
{
    if (!out) return E_POINTER;
    *out=error_alloc_bstr(restricted_from_classic(iface)->generic);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI restricted_classic_context(IErrorInfo *iface,DWORD *context)
{
    if (!context) return E_POINTER;
    *context=0;
    return S_OK;
}
static const IRestrictedErrorInfoVtbl restricted_error_vtbl={
    restricted_query,restricted_add,restricted_drop,restricted_details,restricted_reference,
};
static const IErrorInfoVtbl classic_restricted_vtbl={
    restricted_classic_query,restricted_classic_add,restricted_classic_drop,restricted_classic_guid,
    restricted_classic_empty,restricted_classic_description,restricted_classic_empty,restricted_classic_context,
};

static struct restricted_error *restricted_from_language(ILanguageExceptionErrorInfo *iface)
{ return CONTAINING_RECORD(iface,struct restricted_error,language); }
static HRESULT WINAPI language_query(ILanguageExceptionErrorInfo *iface,REFIID iid,void **out)
{ return restricted_query(&restricted_from_language(iface)->iface,iid,out); }
static ULONG WINAPI language_add(ILanguageExceptionErrorInfo *iface)
{ return restricted_add(&restricted_from_language(iface)->iface); }
static ULONG WINAPI language_drop(ILanguageExceptionErrorInfo *iface)
{ return restricted_drop(&restricted_from_language(iface)->iface); }
static HRESULT WINAPI language_exception(ILanguageExceptionErrorInfo *iface,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=restricted_from_language(iface)->exception;
    if (*out) IUnknown_AddRef(*out);
    return S_OK;
}
static const ILanguageExceptionErrorInfoVtbl language_error_vtbl={
    language_query,language_add,language_drop,language_exception,
};

HRESULT WINAPI SetRestrictedErrorInfo(IRestrictedErrorInfo *info)
{
    if (!info) return SetErrorInfo(0,NULL);
    if (info->lpVtbl!=&restricted_error_vtbl) return E_INVALIDARG;
    return SetErrorInfo(0,&((struct restricted_error *)info)->classic);
}

HRESULT WINAPI GetRestrictedErrorInfo(IRestrictedErrorInfo **info)
{
    if (!info) return E_INVALIDARG;
    *info=NULL;
    IErrorInfo *classic;
    HRESULT status=GetErrorInfo(0,&classic);
    if (status!=S_OK) return status;
    if (classic->lpVtbl==&classic_restricted_vtbl) {
        *info=&restricted_from_classic(classic)->iface;
        return S_OK; /* Transfer the reference that GetErrorInfo returned. */
    }
    IErrorInfo_Release(classic);
    return S_FALSE;
}

static BOOL originate_restricted_error_full(HRESULT error,const WCHAR *text,UINT length,
                                            BOOL language,IUnknown *exception)
{
    if (!IsErrorPropagationEnabled()) return TRUE;
    struct restricted_error *object=error_alloc(sizeof(*object));
    if (!object) return FALSE;
    object->iface.lpVtbl=&restricted_error_vtbl;
    object->classic.lpVtbl=&classic_restricted_vtbl;
    object->code=error;
    object->refs=1;
    if (language) object->language.lpVtbl=&language_error_vtbl;
    if (exception) {
        IUnknown_AddRef(exception);
        object->exception=exception;
    }
    DWORD flags=FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS|FORMAT_MESSAGE_MAX_WIDTH_MASK;
    UINT chars=FormatMessageW(flags,NULL,error,0,object->generic,ARRAYSIZE(object->generic),NULL);
    if (!chars) chars=FormatMessageW(flags,NULL,E_FAIL,0,object->generic,ARRAYSIZE(object->generic),NULL);
    if (!length) { text=object->generic; length=chars; }
    object->chars=min(length,ARRAYSIZE(object->message));
    for (UINT i=0;i<object->chars;++i) object->message[i]=text[i];
    HRESULT status=SetRestrictedErrorInfo(&object->iface);
    restricted_drop(&object->iface);
    return SUCCEEDED(status);
}

static BOOL originate_restricted_error(HRESULT error,const WCHAR *text,UINT length)
{
    return originate_restricted_error_full(error,text,length,FALSE,NULL);
}

/* Keep the captured error and guest stack separate from the consumable
 * GetErrorInfo slot. The browser reports it through its debug channel. */
struct captured_error {
    IErrorInfo *info;
    HRESULT code;
    USHORT frame_count;
    void *frames[16];
};
static LONG captured_slot=FLS_OUT_OF_INDEXES;

static void CALLBACK release_capture(void *value)
{
    struct captured_error *capture=value;
    if (capture) {
        release_error_info(capture->info);
        error_free(capture);
    }
}

static DWORD capture_slot(BOOL create)
{
    DWORD slot=InterlockedCompareExchange(&captured_slot,FLS_OUT_OF_INDEXES,FLS_OUT_OF_INDEXES);
    if (slot==FLS_OUT_OF_INDEXES && create) {
        DWORD candidate=FlsAlloc(release_capture);
        if (candidate==FLS_OUT_OF_INDEXES) return candidate;
        slot=InterlockedCompareExchange(&captured_slot,candidate,FLS_OUT_OF_INDEXES);
        if (slot==FLS_OUT_OF_INDEXES) return candidate;
        FlsFree(candidate);
    }
    return slot;
}

HRESULT WINAPI RoCaptureErrorContext(HRESULT error)
{
    if (SUCCEEDED(error)) return E_INVALIDARG;
    DWORD slot=capture_slot(TRUE);
    if (slot==FLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
    struct captured_error *capture=error_alloc(sizeof(*capture));
    if (!capture) return E_OUTOFMEMORY;
    capture->code=error;
    DWORD current_slot=get_error_slot(FALSE);
    IErrorInfo *current=current_slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(current_slot);
    if (current && current->lpVtbl==&classic_restricted_vtbl && restricted_from_classic(current)->code==error) {
        capture->info=current;
        IErrorInfo_AddRef(current);
    }
    capture->frame_count=RtlCaptureStackBackTrace(1,ARRAYSIZE(capture->frames),capture->frames,NULL);
    if (!capture->frame_count) capture->frames[capture->frame_count++]=__builtin_return_address(0);
    void *previous=FlsGetValue(slot);
    if (!FlsSetValue(slot,capture)) {
        release_capture(capture);
        return E_OUTOFMEMORY;
    }
    release_capture(previous);
    return S_OK;
}

static WCHAR *append_hex(WCHAR *buffer,UINT_PTR value,UINT digits)
{
    static const WCHAR hex[]=L"0123456789abcdef";
    *buffer++=L'0';
    *buffer++=L'x';
    while (digits) *buffer++=hex[(value>>(--digits*4))&15];
    return buffer;
}

void report_captured_error(HRESULT error)
{
    DWORD slot=capture_slot(FALSE);
    struct captured_error *capture=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!capture || capture->code!=error) return;
    WCHAR line[64+ARRAYSIZE(capture->frames)*(3+2*sizeof(UINT_PTR))];
    WCHAR *end=line;
    const WCHAR *prefix=L"WinRT error ";
    while (*prefix) *end++=*prefix++;
    end=append_hex(end,(DWORD)error,8);
    prefix=L" captured guest stack:";
    while (*prefix) *end++=*prefix++;
    for (USHORT i=0;i<capture->frame_count;i++) {
        *end++=L' ';
        end=append_hex(end,(UINT_PTR)capture->frames[i],2*sizeof(UINT_PTR));
    }
    *end=0;
    OutputDebugStringW(line);
}

typedef BOOL (WINAPI *winrt_stowed_reader)(void *,const void *,SIZE_T);

/* The WinRT ABI passes an array of guest pointers to SE02 records. Only the
 * fixed fields and frame words are needed for a local diagnostic. */
struct stowed_exception_prefix {
    DWORD size,signature;
    HRESULT result;
    DWORD form_and_thread;
    UINT_PTR address;
    ULONG word_size,word_count;
    UINT_PTR stack;
};
_Static_assert(sizeof(struct stowed_exception_prefix)==40,"AMD64 stowed exception prefix");

static WCHAR *append_error_text(WCHAR *end,const WCHAR *text)
{
    while (*text) *end++=*text++;
    return end;
}

void report_stowed_error(HRESULT error,ULONG count,const void *const *entries,winrt_stowed_reader read)
{
    enum { max_entries=8,max_frames=16,se02=0x53453032 };
    WCHAR line[128+max_frames*(3+2*sizeof(UINT_PTR))];
    WCHAR *end=append_error_text(line,L"WinRT fail-fast HRESULT ");
    end=append_hex(end,(DWORD)error,8);
    end=append_error_text(end,L" stowed records ");
    end=append_hex(end,count,8);
    *end=0;
    OutputDebugStringW(line);
    report_captured_error(error);

    BOOL has_frames=FALSE;
    const UINT_PTR array=(UINT_PTR)entries;
    for (ULONG i=0;read && array && i<count && i<max_entries;++i) {
        UINT_PTR slot,entry;
        struct stowed_exception_prefix record;
        if (__builtin_add_overflow(array,i*sizeof(entry),&slot) ||
            !read(&entry,(const void *)slot,sizeof(entry))) break;
        if (!read(&record,(const void *)entry,sizeof(record)) ||
            record.size<56 || record.signature!=se02) continue;
        const DWORD form=record.form_and_thread&3;
        if (form!=1 && form!=2) continue;
        end=append_error_text(line,L"WinRT stowed HRESULT ");
        end=append_hex(end,(DWORD)record.result,8);
        if (form==1) {
            end=append_error_text(end,L" at ");
            end=append_hex(end,record.address,2*sizeof(UINT_PTR));
            end=append_error_text(end,L" guest stack:");
            if (record.word_size==4 || record.word_size==8) {
                for (ULONG j=0;j<record.word_count && j<max_frames;++j) {
                    UINT_PTR location,frame=0;
                    if (__builtin_add_overflow(record.stack,(SIZE_T)j*record.word_size,&location) ||
                        !read(&frame,(const void *)location,record.word_size)) break;
                    *end++=L' ';
                    end=append_hex(end,frame,2*sizeof(UINT_PTR));
                    has_frames=TRUE;
                }
            }
        }
        *end=0;
        OutputDebugStringW(line);
    }
    if (!has_frames) {
        void *frames[max_frames];
        USHORT frame_count=RtlCaptureStackBackTrace(1,ARRAYSIZE(frames),frames,NULL);
        if (!frame_count) frames[frame_count++]=__builtin_return_address(0);
        end=append_error_text(line,L"WinRT fail-fast guest stack:");
        for (USHORT i=0;i<frame_count;++i) {
            *end++=L' ';
            end=append_hex(end,(UINT_PTR)frames[i],2*sizeof(UINT_PTR));
        }
        *end=0;
        OutputDebugStringW(line);
    }
}

HRESULT WINAPI RoReportUnhandledError(IRestrictedErrorInfo *info);

/* Delegate failures use the same guest diagnostic sink as unhandled errors. */
HRESULT WINAPI RoReportFailedDelegate(IUnknown *delegate,IRestrictedErrorInfo *info)
{
    if (!delegate || !info) return E_INVALIDARG;
    return RoReportUnhandledError(info);
}

HRESULT WINAPI RoReportUnhandledError(IRestrictedErrorInfo *info)
{
    if (!info) return E_INVALIDARG;
    HMODULE automation=restricted_automation();
    void (WINAPI *release)(BSTR)=automation ? (void *)GetProcAddress(automation,"SysFreeString") : NULL;
    if (!release) return E_NOTIMPL;
    BSTR description=NULL,message=NULL,sid=NULL;
    HRESULT error=E_FAIL;
    HRESULT result=info->lpVtbl->GetErrorDetails(info,&description,&error,&message,&sid);
    if (SUCCEEDED(result)) {
        WCHAR line[640],*end=line;
        const WCHAR *prefix=L"Unhandled WinRT error ";
        const WCHAR *text=message && *message ? message : description;
        while (*prefix) *end++=*prefix++;
        end=append_hex(end,(DWORD)error,8);
        if (text && *text) {
            *end++=L':';
            *end++=L' ';
            while (*text && end<line+ARRAYSIZE(line)-1) *end++=*text++;
        }
        *end=0;
        OutputDebugStringW(line);
        report_captured_error(error);
    }
    release(description);
    release(message);
    release(sid);
    return SUCCEEDED(result) ? S_OK : result;
}

BOOL WINAPI RoOriginateError(HRESULT error,HSTRING message)
{
    if (SUCCEEDED(error)) return FALSE;
    UINT length=0;
    const WCHAR *text=message ? WindowsGetStringRawBuffer(message,&length) : NULL;
    return originate_restricted_error(error,text,length);
}

BOOL WINAPI RoOriginateErrorW(HRESULT error,UINT max_length,const WCHAR *message)
{
    if (SUCCEEDED(error)) return FALSE;
    UINT length=0,limit=ARRAYSIZE(((struct restricted_error *)0)->message);
    if (max_length && max_length<limit) limit=max_length;
    while (message && length<limit && message[length]) ++length;
    return originate_restricted_error(error,message,length);
}

BOOL WINAPI RoOriginateLanguageException(HRESULT error,HSTRING message,IUnknown *exception)
{
    if (SUCCEEDED(error)) return FALSE;
    if (exception) {
        IUnknown *agile=NULL;
        if (FAILED(IUnknown_QueryInterface(exception,&agile_object_id,(void **)&agile)) || !agile)
            return FALSE;
        IUnknown_Release(agile);
    }
    UINT length=0;
    const WCHAR *text=message ? WindowsGetStringRawBuffer(message,&length) : NULL;
    for (UINT i=0;i<length;++i) if (!text[i]) { length=i; break; }
    return originate_restricted_error_full(error,text,length,TRUE,exception);
}

BOOL WINAPI RoTransformError(HRESULT original,HRESULT changed,HSTRING message)
{
    if (original==changed || (SUCCEEDED(original) && SUCCEEDED(changed))) return FALSE;
    if (SUCCEEDED(changed)) return SUCCEEDED(SetRestrictedErrorInfo(NULL));
    UINT length=0;
    const WCHAR *text=message ? WindowsGetStringRawBuffer(message,&length) : NULL;
    for (UINT i=0;i<length;++i) if (!text[i]) { length=i; break; }
    return originate_restricted_error(changed,text,length);
}

HRESULT WINAPI RoGetMatchingRestrictedErrorInfo(HRESULT error,IRestrictedErrorInfo **info)
{
    if (!info) return E_INVALIDARG;
    HRESULT status=GetRestrictedErrorInfo(info);
    if (FAILED(status)) return status;
    if (*info) {
        if (((struct restricted_error *)*info)->code==error) return S_OK;
        restricted_drop(*info);
        *info=NULL;
    }
    if (SUCCEEDED(error)) return E_UNEXPECTED;
    if (!originate_restricted_error(error,NULL,0)) return E_OUTOFMEMORY;
    return GetRestrictedErrorInfo(info);
}
