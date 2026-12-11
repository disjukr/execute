#include <roapi.h>
#include "language-probe.h"

static void check_application_languages(HMODULE com)
{
    static const IID id={0x75b40847,0xa4c,0x4a92,{0x95,0x65,0xfd,0x63,0xc9,0x5f,0x7a,0xed}};
    static const WCHAR name[]=L"Windows.Globalization.ApplicationLanguages";
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(com,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    HSTRING cls,language;
    IInspectable *statics,*view;
    if (make(name,ARRAYSIZE(name)-1,&cls) || activate(cls,&id,(void **)&statics)) ExitProcess(208);
    drop(cls);
    HRESULT (WINAPI *languages)(IInspectable *,IInspectable **)=(void *)((void **)statics->lpVtbl)[8];
    if (languages(statics,&view)) ExitProcess(209);
    statics->lpVtbl->Release(statics);
    HRESULT (WINAPI *get)(IInspectable *,UINT32,HSTRING *)=(void *)((void **)view->lpVtbl)[6];
    HRESULT (WINAPI *size)(IInspectable *,UINT32 *)=(void *)((void **)view->lpVtbl)[7];
    UINT32 count,length;
    if (size(view,&count) || !count || get(view,count,&language)!=E_BOUNDS || get(view,0,&language))
        ExitProcess(210);
    view->lpVtbl->Release(view);
    if (!raw(language,&length) || !length) ExitProcess(211);
    drop(language);
}

static void check_api_information(HMODULE com)
{
    check_winrt_language(com);
    check_application_languages(com);
    static const IID statics_id={0x997439fe,0xf681,0x4a11,{0xb4,0x16,0xc1,0x3a,0x47,0xe8,0xba,0x36}};
    static const IID activation_id={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(com,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    void (WINAPI *free_memory)(void *)=(void *)required(com,"CoTaskMemFree");
    const WCHAR *names[]={
        L"Windows.Foundation.Metadata.ApiInformation", L"Windows.Globalization.GeographicRegion",
        L"Windows.Foundation.UniversalApiContract", L"Windows.Foundation.PropertyValue",
        L"Windows.Foundation.PropertyType", L"Windows.Devices.Enumeration.DeviceWatcher",
        L"IsMethodPresent", L"CodeTwoLetter", L"CodeThreeLetter", L"CreateInspectable", L"String",
        L"windows.Globalization.GeographicRegion"
    };
    enum { cls,region,contract,property,property_type,unknown_type,method,code_two,code_three,stub_method,
           enum_value,bad_case };
    HSTRING ids[ARRAYSIZE(names)];
    for (unsigned i=0;i<ARRAYSIZE(names);++i) {
        UINT32 length=0;
        while (names[i][length]) ++length;
        if (make(names[i],length,&ids[i])) ExitProcess(203);
    }
    IInspectable *factory=NULL,*statics=NULL,*identity=NULL;
    if (activate(ids[cls],&activation_id,(void **)&factory) ||
        factory->lpVtbl->QueryInterface(factory,&statics_id,(void **)&statics) ||
        statics->lpVtbl->QueryInterface(statics,&unknown_id,(void **)&identity) || identity!=factory)
        ExitProcess(204);
    HSTRING class_name;
    UINT32 actual_length,expected_length;
    IID *iids;
    ULONG count;
    if (statics->lpVtbl->GetRuntimeClassName(statics,&class_name) ||
        statics->lpVtbl->GetIids(statics,&count,&iids) || count!=1 || iids[0].Data1!=statics_id.Data1)
        ExitProcess(205);
    const WCHAR *actual=raw(class_name,&actual_length),*expected=raw(ids[cls],&expected_length);
    if (actual_length!=expected_length) ExitProcess(205);
    for (UINT32 i=0;i<actual_length;++i) if (actual[i]!=expected[i]) ExitProcess(205);
    free_memory(iids);
    drop(class_name);
    const void *const *methods=(const void *const *)statics->lpVtbl;
    HRESULT (WINAPI *type)(IInspectable *,HSTRING,BOOLEAN *)=(void *)methods[6];
    HRESULT (WINAPI *member)(IInspectable *,HSTRING,HSTRING,BOOLEAN *)=(void *)methods[7];
    HRESULT (WINAPI *arity)(IInspectable *,HSTRING,HSTRING,UINT32,BOOLEAN *)=(void *)methods[8];
    HRESULT (WINAPI *read_only)(IInspectable *,HSTRING,HSTRING,BOOLEAN *)=(void *)methods[11];
    HRESULT (WINAPI *writeable)(IInspectable *,HSTRING,HSTRING,BOOLEAN *)=(void *)methods[12];
    HRESULT (WINAPI *enum_present)(IInspectable *,HSTRING,HSTRING,BOOLEAN *)=(void *)methods[13];
    HRESULT (WINAPI *major)(IInspectable *,HSTRING,UINT16,BOOLEAN *)=(void *)methods[14];
    HRESULT (WINAPI *version)(IInspectable *,HSTRING,UINT16,UINT16,BOOLEAN *)=(void *)methods[15];
    BOOLEAN result=FALSE;
    if (type(statics,ids[region],&result) || !result ||
        type(statics,ids[unknown_type],&result) || result ||
        type(statics,ids[bad_case],&result) || result ||
        type(statics,NULL,&result)!=E_INVALIDARG ||
        member(statics,ids[property],ids[stub_method],&result) || result ||
        arity(statics,ids[cls],ids[method],2,&result) || !result ||
        arity(statics,ids[cls],ids[method],3,&result) || !result ||
        arity(statics,ids[cls],ids[method],1,&result) || result)
        ExitProcess(206);
    if (read_only(statics,ids[region],ids[code_two],&result) || !result ||
        read_only(statics,ids[region],ids[code_three],&result) || result ||
        writeable(statics,ids[region],ids[code_two],&result) || result ||
        enum_present(statics,ids[property_type],ids[enum_value],&result) || !result ||
        major(statics,ids[contract],1,&result) || !result ||
        major(statics,ids[contract],10,&result) || !result ||
        major(statics,ids[contract],11,&result) || result ||
        major(statics,ids[unknown_type],1,&result) || result ||
        version(statics,ids[contract],10,0,&result) || !result ||
        version(statics,ids[contract],10,1,&result) || result ||
        version(statics,ids[contract],99,1,&result) || result)
        ExitProcess(207);
    identity->lpVtbl->Release(identity);
    statics->lpVtbl->Release(statics);
    factory->lpVtbl->Release(factory);
    for (unsigned i=0;i<ARRAYSIZE(ids);++i) drop(ids[i]);
}
