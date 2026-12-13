#define COBJMACROS
#include <windows.h>
#include <activation.h>
#include <roapi.h>
#include <winstring.h>
#include <objbase.h>
#include <ctxtcall.h>
#include <oleauto.h>
#include <ole2.h>
#include <stdint.h>
#include "../../wine/winrt/restricted-error-abi.h"

NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **,const ACTCTXW *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG,void *,ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG,ULONG_PTR);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);

static const IID iid_factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID wrong_iid={0x12345678,0x1234,0,{0,0,0,0,0,0,0,0}};
static const WCHAR class_name[]=L"Execute.Fixture.Counter", dll_name[]=L"execute-winrt-fixture.dll";

static void check(BOOL value,unsigned code) { if (!value) ExitProcess(code); }
static unsigned length(const WCHAR *p) { unsigned n=0; while (*p++) ++n; return n; }

struct convert_test_input {
    OLESTREAM stream;
    ILockBytes *bytes;
    ULONG position, size;
    DWORD header[7], presentation[2];
};

static DWORD CALLBACK convert_test_get(LPOLESTREAM input,void *output,DWORD size)
{
    struct convert_test_input *test=(void *)input;
    BYTE *buffer=output;
    ULONG position=test->position;
    ULONG header=sizeof(test->header);
    if (position<header && size<=header-position) {
        for (ULONG i=0;i<size;++i) buffer[i]=((BYTE *)test->header)[position+i];
    } else if (position>=header && position<header+test->size && size<=header+test->size-position) {
        ULARGE_INTEGER offset={.QuadPart=position-header};
        ULONG read=0;
        if (FAILED(ILockBytes_ReadAt(test->bytes,offset,buffer,size,&read))) return 0;
        size=read;
    } else if (position>=header+test->size) {
        position-=header+test->size;
        if (position>sizeof(test->presentation) || size>sizeof(test->presentation)-position) return 0;
        for (ULONG i=0;i<size;++i) buffer[i]=((BYTE *)test->presentation)[position+i];
    } else return 0;
    test->position+=size;
    return size;
}

static void test_embedded_conversion(void)
{
    HMODULE ole=GetModuleHandleW(L"ole32.dll");
    HRESULT (WINAPI *lock)(HGLOBAL,BOOL,ILockBytes **)=(void *)GetProcAddress(ole,"CreateILockBytesOnHGlobal");
    HRESULT (WINAPI *create)(ILockBytes *,DWORD,DWORD,IStorage **)=(void *)GetProcAddress(ole,"StgCreateDocfileOnILockBytes");
    HRESULT (WINAPI *convert)(LPOLESTREAM,LPSTORAGE,const DVTARGETDEVICE *)=
        (void *)GetProcAddress(ole,"OleConvertOLESTREAMToIStorage");
    check(lock && create && convert,190);
    const DWORD mode=STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE;
    ILockBytes *input,*output;
    IStorage *source,*destination;
    check(lock(NULL,TRUE,&input)==S_OK && create(input,mode,0,&source)==S_OK,191);
    check(lock(NULL,TRUE,&output)==S_OK && create(output,mode,0,&destination)==S_OK,192);
    IStream *stream;
    check(IStorage_CreateStream(source,L"\1CompObj",mode,0,0,&stream)==S_OK,193);
    check(IStream_Write(stream,"metadata",8,NULL)==S_OK,194);
    IStream_Release(stream);
    check(IStorage_CreateStream(source,L"Sample",mode,0,0,&stream)==S_OK,195);
    check(IStream_Write(stream,"data",4,NULL)==S_OK,196);
    IStream_Release(stream);
    IStorage_Release(source);
    STATSTG stat;
    check(ILockBytes_Stat(input,&stat,STATFLAG_NONAME)==S_OK && stat.cbSize.HighPart==0,197);
    OLESTREAMVTBL callbacks={convert_test_get,NULL};
    struct convert_test_input fixture={
        {&callbacks},input,0,stat.cbSize.LowPart,
        {0x501,2,4,0x006a624f,0,0,stat.cbSize.LowPart},{0x501,0}
    };
    check(convert(NULL,destination,NULL)==E_INVALIDARG,198);
    fixture.header[2]=256;
    check(convert(&fixture.stream,destination,NULL)==CONVERT10_E_OLESTREAM_FMT,199);
    fixture.header[2]=4;
    fixture.position=0;
    check(convert(&fixture.stream,destination,NULL)==S_OK,200);
    check(IStorage_OpenStream(destination,L"Sample",NULL,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&stream)==S_OK,201);
    char text[4];
    ULONG read;
    check(IStream_Read(stream,text,4,&read)==S_OK && read==4 && text[0]=='d' && text[3]=='a',202);
    IStream_Release(stream);
    check(IStorage_OpenStream(destination,L"\2OlePres000",NULL,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&stream)==S_OK,203);
    IStream_Release(stream);
    check(IStorage_OpenStream(destination,L"\1Ole",NULL,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&stream)==S_OK,204);
    IStream_Release(stream);
    IStorage_Release(destination);
    ILockBytes_Release(output);
    ILockBytes_Release(input);
}
static ULONG language_refs=1;
static HRESULT WINAPI language_test_query(IUnknown *object,REFIID iid,void **out)
{
    if (iid->Data1!=0x94ea2b94) return E_NOINTERFACE;
    *out=object;
    ++language_refs;
    return S_OK;
}
static ULONG WINAPI language_test_add(IUnknown *object) { return ++language_refs; }
static ULONG WINAPI language_test_drop(IUnknown *object) { return --language_refs; }
static IUnknownVtbl language_test_vtbl={language_test_query,language_test_add,language_test_drop};
static IUnknown language_test_object={&language_test_vtbl};
static HRESULT WINAPI apartment_test_query(IUnknown *object,REFIID iid,void **out)
{
    *out=NULL;
    if (iid->Data1) return E_NOINTERFACE;
    *out=object;
    IUnknown_AddRef(object);
    return S_OK;
}
static IUnknownVtbl apartment_test_vtbl={apartment_test_query,language_test_add,language_test_drop};
static IUnknown apartment_test_object={&apartment_test_vtbl};

static HRESULT WINAPI test_context_callback(ComCallData *call)
{
    ++*(unsigned *)call->pUserDefined;
    return S_FALSE;
}

static void test_com_context(void)
{
    static const IID callback_id={0x1da,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HMODULE ole=GetModuleHandleW(L"ole32.dll");
    HRESULT (WINAPI *get)(REFIID,void **)=(void *)GetProcAddress(ole,"CoGetObjectContext");
    HRESULT (WINAPI *register_filter)(IMessageFilter *,IMessageFilter **)=(void *)GetProcAddress(ole,"CoRegisterMessageFilter");
    IContextCallback *context=NULL;
    check(get && get(&callback_id,(void **)&context)==S_OK && context,187);
    unsigned calls=0;
    ComCallData call={.pUserDefined=&calls};
    check(IContextCallback_ContextCallback(context,test_context_callback,&call,&callback_id,0,NULL)==S_FALSE &&
        calls==1,188);
    IContextCallback_Release(context);
    IMessageFilter *previous=(void *)1;
    check(register_filter && register_filter(NULL,&previous)==S_OK && !previous,189);
}

static void restricted_error_test(void)
{
    HMODULE combase=GetModuleHandleW(L"combase.dll");
    BOOL (WINAPI *originate)(HRESULT,HSTRING)=(void *)GetProcAddress(combase,"RoOriginateError");
    BOOL (WINAPI *originate_w)(HRESULT,UINT,const WCHAR *)=(void *)GetProcAddress(combase,"RoOriginateErrorW");
    HRESULT (WINAPI *set)(IRestrictedErrorInfo *)=(void *)GetProcAddress(combase,"SetRestrictedErrorInfo");
    HRESULT (WINAPI *get)(IRestrictedErrorInfo **)=(void *)GetProcAddress(combase,"GetRestrictedErrorInfo");
    HRESULT (WINAPI *get_classic)(ULONG,IErrorInfo **)=(void *)GetProcAddress(combase,"GetErrorInfo");
    HRESULT (WINAPI *set_classic)(ULONG,IErrorInfo *)=(void *)GetProcAddress(combase,"SetErrorInfo");
    HRESULT (WINAPI *matching)(HRESULT,IRestrictedErrorInfo **)=(void *)GetProcAddress(combase,"RoGetMatchingRestrictedErrorInfo");
    HRESULT (WINAPI *get_agile)(enum AgileReferenceOptions,REFIID,IUnknown *,IAgileReference **)=
        (void *)GetProcAddress(combase,"RoGetAgileReference");
    BOOL (WINAPI *transform)(HRESULT,HRESULT,HSTRING)=(void *)GetProcAddress(combase,"RoTransformError");
    BOOL (WINAPI *originate_language)(HRESULT,HSTRING,IUnknown *)=(void *)GetProcAddress(combase,"RoOriginateLanguageException");
    check(originate && set && get && get_classic && set_classic && matching,153);
    IRestrictedErrorInfo *restricted=(void *)1;
    check(set(NULL)==S_OK && get(&restricted)==S_FALSE && !restricted,154);
    HSTRING message=NULL;
    check(WindowsCreateString(L"guest error",11,&message)==S_OK &&
          !originate(S_OK,message) && originate(E_ACCESSDENIED,message) &&
          WindowsDeleteString(message)==S_OK,155);
    check(get(&restricted)==S_OK && restricted && set(restricted)==S_OK,156);
    restricted->lpVtbl->Release(restricted);
    IErrorInfo *classic=NULL;
    check(get_classic(0,&classic)==S_OK && classic && set_classic(0,classic)==S_OK,157);
    IErrorInfo_Release(classic);
    check(get(&restricted)==S_OK && restricted,158);
    restricted->lpVtbl->Release(restricted);
    check(get(&restricted)==S_FALSE && !restricted,159);
    check(matching(E_ACCESSDENIED,&restricted)==S_OK && restricted && set(restricted)==S_OK,160);
    IRestrictedErrorInfo *same=NULL;
    check(matching(E_ACCESSDENIED,&same)==S_OK && same==restricted,161);
    same->lpVtbl->Release(same);
    check(set(restricted)==S_OK && matching(E_FAIL,&same)==S_OK && same && same!=restricted,162);
    restricted->lpVtbl->Release(restricted);
    same->lpVtbl->Release(same);
    check(matching(S_OK,&same)==E_UNEXPECTED && !same && get(&same)==S_FALSE,163);
    check(originate_w && originate_w(E_FAIL,5,L"wide! rest") &&
        matching(E_FAIL,&same)==S_OK && same,164);
    same->lpVtbl->Release(same);
    check(transform && !transform(E_FAIL,E_FAIL,NULL) && transform(E_FAIL,E_ACCESSDENIED,NULL),165);
    check(matching(E_ACCESSDENIED,&same)==S_OK && same,166);
    same->lpVtbl->Release(same);
    check(transform(E_FAIL,S_OK,NULL) && get(&same)==S_FALSE,167);
    check(originate_language && originate_language(E_FAIL,NULL,NULL) &&
        get(&same)==S_OK && same,168);
    const IID language_id={0x04a2dbf3,0xdf83,0x116c,{0x09,0x46,0x08,0x12,0xab,0xf6,0xe0,0x7d}};
    ILanguageExceptionErrorInfo *language=NULL;
    IUnknown *exception=(void *)1;
    check(same->lpVtbl->QueryInterface(same,&language_id,(void **)&language)==S_OK && language &&
        language->lpVtbl->GetLanguageException(language,&exception)==S_OK && !exception,169);
    language->lpVtbl->Release(language);
    same->lpVtbl->Release(same);
    check(originate_language(E_FAIL,NULL,&language_test_object) && language_refs==2 &&
        get(&same)==S_OK && same,181);
    check(same->lpVtbl->QueryInterface(same,&language_id,(void **)&language)==S_OK &&
        language->lpVtbl->GetLanguageException(language,&exception)==S_OK &&
        exception==&language_test_object && language_refs==3,182);
    IUnknown_Release(exception);
    language->lpVtbl->Release(language);
    same->lpVtbl->Release(same);
    check(language_refs==1,183);
    const IID agile_marker={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
    IAgileReference *reference=NULL;
    check(get_agile && get_agile(AGILEREFERENCE_DEFAULT,&agile_marker,&language_test_object,&reference)==S_OK &&
        reference && language_refs==2,184);
    check(IAgileReference_Resolve(reference,&agile_marker,(void **)&exception)==S_OK &&
        exception==&language_test_object && language_refs==3,185);
    IUnknown_Release(exception);
    IAgileReference_Release(reference);
    check(language_refs==1,186);
}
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

static void check_string_units(HSTRING value,const WCHAR *expected,UINT32 len,UINT code)
{
    UINT32 actual;
    const WCHAR *data=WindowsGetStringRawBuffer(value,&actual);
    check(actual==len,code);
    for (UINT32 i=0;i<len;++i) check(data[i]==expected[i],code);
    check(!data[len],code);
}

static void hstring_text_ops(void)
{
    static const WCHAR input[]={L'x',0,0xd83d,0xde00,0x00e9,L'y',L'x',0};
    static const WCHAR suffix[]={L'A',0,L'B',0};
    static const WCHAR concat[]={L'x',0,0xd83d,0xde00,0x00e9,L'y',L'x',L'A',0,L'B'};
    static const WCHAR trim[]={L'x',L'y',0,0};
    static const WCHAR before[]={L'A',0,L'Y',0},after[]={L'A',0,L'Z',0};
    static const WCHAR composed[]={0x00e9,0},decomposed[]={L'e',0x0301,0};
    static const WCHAR private_use[]={0xe000,0};
    HSTRING_HEADER input_header, trim_header;
    HSTRING left=NULL,right=NULL,trimset=NULL,joined=NULL,cut=NULL,found=NULL;
    check(WindowsCreateStringReference(input,7,&input_header,&left)==S_OK &&
          WindowsCreateString(suffix,3,&right)==S_OK,120);
    check(WindowsConcatString(left,right,&joined)==S_OK,121);
    check_string_units(joined,concat,10,122);
    check(WindowsDeleteString(right)==S_OK && WindowsDeleteString(left)==S_OK,123);
    check(WindowsSubstring(joined,7,&cut)==S_OK,124);
    check_string_units(cut,suffix,3,125);
    check(WindowsDeleteString(cut)==S_OK,126);
    check(WindowsSubstringWithSpecifiedLength(joined,2,2,&cut)==S_OK,127);
    check_string_units(cut,input+2,2,128);
    check(WindowsDeleteString(cut)==S_OK,129);
    check(WindowsSubstringWithSpecifiedLength(joined,3,1,&cut)==S_OK,130);
    check_string_units(cut,input+3,1,131); /* UTF-16 units, not scalar positions */
    check(WindowsDeleteString(cut)==S_OK,132);
    check(WindowsSubstring(joined,10,&cut)==S_OK && !cut,133);
    check(WindowsSubstring(joined,11,&cut)==E_BOUNDS &&
          WindowsSubstringWithSpecifiedLength(joined,3,UINT32_MAX,&cut)==E_BOUNDS &&
          WindowsSubstringWithSpecifiedLength(joined,0,1,NULL)==E_INVALIDARG,134);

    check(WindowsCreateStringReference(trim,3,&trim_header,&trimset)==S_OK,135);
    check(WindowsSubstringWithSpecifiedLength(joined,0,7,&left)==S_OK,136);
    check(WindowsTrimStringStart(left,trimset,&cut)==S_OK,137);
    check_string_units(cut,input+2,5,138); /* trim set includes embedded NUL */
    check(WindowsTrimStringEnd(cut,trimset,&found)==S_OK,139);
    check_string_units(found,input+2,3,140);
    check(WindowsDeleteString(cut)==S_OK && WindowsDeleteString(found)==S_OK &&
          WindowsDeleteString(left)==S_OK,141);
    check(WindowsTrimStringEnd(trimset,trimset,&found)==S_OK && !found &&
          WindowsTrimStringStart(trimset,trimset,&found)==S_OK && !found &&
          WindowsTrimStringEnd(NULL,NULL,&found)==E_INVALIDARG,142);

    INT32 order;
    check(WindowsCreateString(before,3,&left)==S_OK && WindowsCreateString(after,3,&right)==S_OK,143);
    check(WindowsCompareStringOrdinal(left,right,&order)==S_OK && order==-1 &&
          WindowsCompareStringOrdinal(right,left,&order)==S_OK && order==1,144);
    check(WindowsCompareStringOrdinal(left,left,&order)==S_OK && order==0 &&
          WindowsCompareStringOrdinal(left,NULL,&order)==S_OK && order==1 &&
          WindowsCompareStringOrdinal(left,left,NULL)==E_INVALIDARG,145);
    WindowsDeleteString(left);
    WindowsDeleteString(right);
    check(WindowsCreateString(composed,1,&left)==S_OK && WindowsCreateString(decomposed,2,&right)==S_OK,146);
    check(WindowsCompareStringOrdinal(left,right,&order)==S_OK && order==1,147); /* no normalization */
    WindowsDeleteString(left);
    WindowsDeleteString(right);
    check(WindowsSubstringWithSpecifiedLength(joined,2,2,&left)==S_OK &&
          WindowsCreateString(private_use,1,&right)==S_OK,148);
    check(WindowsCompareStringOrdinal(left,right,&order)==S_OK && order==-1,149); /* raw surrogate order */
    check(WindowsConcatString(NULL,left,&found)==S_OK && found==left &&
          WindowsDeleteString(left)==S_OK,150);
    check_string_units(found,input+2,2,151); /* independent lifetime after the other ref's release */
    check(WindowsDeleteString(found)==S_OK && WindowsDeleteString(right)==S_OK &&
          WindowsDeleteString(joined)==S_OK && WindowsDeleteString(trimset)==S_OK,152);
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
    HRESULT (WINAPI *get_malloc)(DWORD,IMalloc **)=(void *)GetProcAddress(module,"CoGetMalloc");
    IMalloc *allocator=NULL;
    check(get_malloc && get_malloc(0,&allocator)==E_INVALIDARG && !allocator,102);
    check(get_malloc(MEMCTX_TASK,&allocator)==S_OK && allocator,102);
    void *owned=IMalloc_Alloc(allocator,23);
    check(owned && IMalloc_GetSize(allocator,owned)==23 && IMalloc_DidAlloc(allocator,owned),102);
    direct_free(owned);
    owned=IMalloc_Realloc(allocator,direct_alloc(5),29);
    check(owned && IMalloc_GetSize(allocator,owned)==29,102);
    IMalloc_Free(allocator,owned);
    IMalloc_Release(allocator);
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
static BOOL same_units(const WCHAR *a,const WCHAR *b,UINT length)
{
    for (UINT i=0;i<length;++i) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}

static void test_guid_text(void)
{
    const CLSID model={0x0123abcd,0x89ab,0xcdef,{0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef}};
    const CLSID zero={0};
    static const WCHAR upper[]=L"{0123ABCD-89AB-CDEF-0123-456789ABCDEF}";
    static const WCHAR mixed[]=L"{0123AbCd-89aB-CdEf-0123-456789abCDef}";
    static const WCHAR too_long[]=L"{0123ABCD-89AB-CDEF-0123-456789ABCDEF}tail";
    static const WCHAR bad_first_dash[]=L"{0123ABCD*89AB-CDEF-0123-456789ABCDEF}";
    static const WCHAR bad_first_field[]=L"{0123ABqD-89AB-CDEF-0123-456789ABCDEF}";
    WCHAR buf[40];
    for (UINT i=0;i<ARRAYSIZE(buf);++i) buf[i]=L'!';
    SetLastError(0xdeadbeef);
    check(!StringFromGUID2(NULL,buf,39) && GetLastError()==0xdeadbeef,160);
    check(!StringFromGUID2(&model,buf,38) && !StringFromGUID2(&model,buf,-1) &&
          !StringFromGUID2(&model,NULL,39),161);
    for (UINT i=0;i<ARRAYSIZE(buf);++i) check(buf[i]==L'!',162);
    check(StringFromGUID2(&model,buf,39)==39 && same_units(buf,upper,39) && buf[39]==L'!',163);

    LPOLESTR text=NULL;
    check(StringFromCLSID(&model,&text)==S_OK && text && same_units(text,upper,39) &&
          HeapValidate(GetProcessHeap(),0,text),164);
    CLSID parsed;
    check(CLSIDFromString(text,&parsed)==S_OK &&
          !StringFromGUID2(&parsed,buf,38) && StringFromGUID2(&parsed,buf,39)==39 &&
          same_units(text,buf,39),165);
    CoTaskMemFree(text);
    check(!HeapValidate(GetProcessHeap(),0,text),166);
    check(CLSIDFromString(mixed,&parsed)==S_OK && StringFromGUID2(&parsed,buf,39)==39 &&
          same_units(buf,upper,39),167);
    check(CLSIDFromString(NULL,&parsed)==S_OK && parsed.Data1==0 && parsed.Data2==0 &&
          parsed.Data3==0 && StringFromGUID2(&parsed,buf,39)==39,168);
    WCHAR zero_text[39];
    check(StringFromGUID2(&zero,zero_text,39)==39 && same_units(buf,zero_text,39),169);

    parsed=zero;
    check(CLSIDFromString(too_long,&parsed)==CO_E_CLASSSTRING &&
          StringFromGUID2(&parsed,buf,39)==39 && same_units(buf,upper,39),170);
    parsed=model;
    check(CLSIDFromString(L"Execute.NoRegistry.ProgId",&parsed)==CO_E_CLASSSTRING &&
          StringFromGUID2(&parsed,buf,39)==39 && same_units(buf,zero_text,39),171);
    parsed.Data2=0xcccc;
    check(CLSIDFromString(bad_first_dash,&parsed)==CO_E_CLASSSTRING &&
          parsed.Data1==model.Data1 && parsed.Data2==0xcccc,172);
    check(CLSIDFromString(bad_first_field,&parsed)==CO_E_CLASSSTRING &&
          parsed.Data1==0x0123ab && parsed.Data2==0xcccc,173);
    check(CLSIDFromString(L"{",&parsed)==CO_E_CLASSSTRING && parsed.Data1==0 &&
          CLSIDFromString(upper,NULL)==E_INVALIDARG && StringFromCLSID(&model,NULL)==E_INVALIDARG,174);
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
    HMODULE ole=GetModuleHandleW(L"ole32.dll");
    HRESULT (WINAPI *new_stream)(HGLOBAL,BOOL,IStream **)=(void *)GetProcAddress(ole,"CreateStreamOnHGlobal");
    HRESULT (WINAPI *apartment_type)(APTTYPE *,APTTYPEQUALIFIER *)=(void *)GetProcAddress(ole,"CoGetApartmentType");
    void (WINAPI *release_medium)(STGMEDIUM *)=(void *)GetProcAddress(ole,"ReleaseStgMedium");
    APTTYPE apartment;
    APTTYPEQUALIFIER qualifier;
    check(apartment_type && apartment_type(&apartment,&qualifier)==CO_E_NOTINITIALIZED,171);
    IStream *stream=NULL,*clone=NULL;
    ULONG copied=0;
    BYTE buffer[4]={0};
    check(new_stream && new_stream(NULL,TRUE,&stream)==S_OK && stream,172);
    check(IStream_Write(stream,"MUI",3,&copied)==S_OK && copied==3,173);
    check(IStream_Clone(stream,&clone)==S_OK && clone,174);
    check(IStream_Seek(clone,(LARGE_INTEGER){.QuadPart=0},STREAM_SEEK_SET,NULL)==S_OK,175);
    check(IStream_Read(clone,buffer,3,&copied)==S_OK && copied==3 && buffer[2]=='I',176);
    check(IStream_Read(stream,buffer,1,&copied)==S_OK && !copied,177);
    IStream_Release(clone);
    STGMEDIUM medium={.tymed=TYMED_ISTREAM,.pstm=stream};
    check(release_medium!=NULL,179);
    release_medium(&medium);
    check(medium.tymed==TYMED_NULL,180);
    test_embedded_conversion();
    test_guid_text();
    result(class_name,CO_E_NOTINITIALIZED,1);
    check(RoInitialize((RO_INIT_TYPE)77)==E_INVALIDARG,2);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_OK,3);
    check(apartment_type(&apartment,&qualifier)==S_OK && apartment==APTTYPE_MAINSTA &&
        qualifier==APTTYPEQUALIFIER_NONE,178);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_FALSE,4);
    test_com_context();
    check(RoInitialize(RO_INIT_MULTITHREADED)==RPC_E_CHANGED_MODE,5);
    hstring_self_test();
    restricted_error_test();
    hstring_text_ops();
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'3') {
        result(class_name,S_OK,181);
        result(L"Execute.Fixture.Unregistered",REGDB_E_CLASSNOTREG,182);
        ExitProcess(42);
    }
    result(class_name,REGDB_E_CLASSNOTREG,6);
    check(!GetModuleHandleW(dll_name),7);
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
    const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HRESULT (WINAPI *get_agile)(enum AgileReferenceOptions,REFIID,IUnknown *,IAgileReference **)=
        (void *)GetProcAddress(GetModuleHandleW(L"combase.dll"),"RoGetAgileReference");
    IAgileReference *local=NULL;
    IUnknown *resolved=NULL;
    check(get_agile && get_agile(AGILEREFERENCE_DEFAULT,&unknown,&apartment_test_object,&local)==S_OK &&
          local && language_refs==2,187);
    check(IAgileReference_Resolve(local,&unknown,(void **)&resolved)==S_OK &&
          resolved==&apartment_test_object && language_refs==3,188);
    IUnknown_Release(resolved);
    RoUninitialize();
    result(class_name,CO_E_NOTINITIALIZED,23);
    check(RoInitialize(RO_INIT_MULTITHREADED)==S_OK,24);
    check(IAgileReference_Resolve(local,&unknown,(void **)&resolved)==RPC_E_WRONG_THREAD && !resolved,189);
    IAgileReference_Release(local);
    check(language_refs==1,190);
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
