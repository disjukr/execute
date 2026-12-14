#define WINRT_SLOT(obj,slot,fn) ((fn)((void **)(obj)->lpVtbl)[slot])
static void check_property_maps_and_text(HMODULE com,HMODULE types)
{
    typedef HRESULT (WINAPI *get_object)(IInspectable *,IInspectable **);
    typedef HRESULT (WINAPI *set_string)(IInspectable *,HSTRING);
    typedef HRESULT (WINAPI *get_string)(IInspectable *,HSTRING *);
    typedef HRESULT (WINAPI *insert)(IInspectable *,HSTRING,IInspectable *,BOOLEAN *);
    typedef HRESULT (WINAPI *lookup)(IInspectable *,HSTRING,IInspectable **);
    typedef HRESULT (WINAPI *action)(IInspectable *);
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    HRESULT (WINAPI *factory)(HSTRING,void **)=(void *)required(types,"DllGetActivationFactory");
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(com,"RoGetActivationFactory");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    static const IID map_id={0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}};
    static const WCHAR *names[]={L"Windows.Foundation.Collections.PropertySet",L"Windows.Foundation.Collections.ValueSet"};
    HSTRING key,name;
    if (make(L"Key",3,&key)) ExitProcess(293);
    for (int i=0;i<2;i++) {
        UINT len=0;
        while (names[i][len]) ++len;
        IInspectable *f,*obj,*map,*got;
        BOOLEAN replaced=TRUE;
        if (make(names[i],len,&name) || factory(name,(void **)&f) ||
            WINRT_SLOT(f,6,get_object)(f,&obj) || obj->lpVtbl->QueryInterface(obj,&map_id,(void **)&map))
            ExitProcess(294);
        drop(name);
        if (WINRT_SLOT(map,10,insert)(map,key,f,&replaced) || replaced ||
            WINRT_SLOT(map,10,insert)(map,key,f,&replaced) || !replaced ||
            WINRT_SLOT(map,6,lookup)(map,key,&got) || got!=f) ExitProcess(295);
        got->lpVtbl->Release(got);
        if (WINRT_SLOT(map,12,action)(map) || WINRT_SLOT(map,6,lookup)(map,key,&got)!=(HRESULT)0x8000000b)
            ExitProcess(296);
        map->lpVtbl->Release(map);
        obj->lpVtbl->Release(obj);
        f->lpVtbl->Release(f);
    }

    static const WCHAR manager[]=L"Windows.UI.Text.Core.CoreTextServicesManager";
    static const IID statics_id={0x1520a388,0xe2cf,0x4d65,{0xae,0xb9,0xb3,0x2d,0x86,0xfe,0x39,0xb9}};
    IInspectable *statics,*service,*edit,*language;
    if (make(manager,ARRAYSIZE(manager)-1,&name) || activate(name,&statics_id,(void **)&statics) ||
        WINRT_SLOT(statics,6,get_object)(statics,&service) || WINRT_SLOT(service,6,get_object)(service,&language) ||
        !language || WINRT_SLOT(service,9,get_object)(service,&edit)) ExitProcess(297);
    drop(name);
    if (WINRT_SLOT(edit,7,set_string)(edit,key) || WINRT_SLOT(edit,6,get_string)(edit,&name) ||
        raw(name,NULL)[0]!=L'K' || WINRT_SLOT(edit,32,action)(edit) || WINRT_SLOT(edit,33,action)(edit))
        ExitProcess(298);
    drop(key);
    drop(name);
    edit->lpVtbl->Release(edit);
    language->lpVtbl->Release(language);
    service->lpVtbl->Release(service);
    statics->lpVtbl->Release(statics);
}
#undef WINRT_SLOT

static void check_winrt_type_and_error_reporting(HMODULE com)
{
    HMODULE types=LoadLibraryW(L"wintypes.dll");
    HRESULT (WINAPI *parse)(HSTRING,DWORD *,HSTRING **)=(void *)required(types,"RoParseTypeName");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    void (WINAPI *free_memory)(void *)=(void *)required(com,"CoTaskMemFree");
    if (!types || GetProcAddress(types,MAKEINTRESOURCEA(10))!=(FARPROC)parse) ExitProcess(260);
    check_property_maps_and_text(com,types);
    static const WCHAR query[]=L"Windows.Foundation.Collections.IMap`2<String, Windows.Foundation.IReference`1<Int32>>";
    static const WCHAR *expected[]={
        L"Windows.Foundation.Collections.IMap`2",L"String",L"Windows.Foundation.IReference`1",L"Int32"
    };
    HSTRING input,*parts=NULL;
    DWORD count=0;
    if (make(query,ARRAYSIZE(query)-1,&input) || parse(input,&count,&parts) || count!=ARRAYSIZE(expected))
        ExitProcess(261);
    for (DWORD i=0;i<count;++i) {
        UINT32 length,j=0;
        const WCHAR *name=raw(parts[i],&length);
        while (expected[i][j] && j<length && name[j]==expected[i][j]) ++j;
        if (j!=length || expected[i][j]) ExitProcess(262);
        drop(parts[i]);
    }
    free_memory(parts);
    drop(input);
    static const WCHAR malformed[]=L"Nested`2<String>";
    if (make(malformed,ARRAYSIZE(malformed)-1,&input) || parse(input,&count,&parts)!=(HRESULT)0x80000011L ||
        count || parts || parse(input,NULL,&parts)!=E_INVALIDARG)
        ExitProcess(263);
    drop(input);
    static const WCHAR embedded[]={L'I',0,L'X'};
    if (make(embedded,ARRAYSIZE(embedded),&input) || parse(input,&count,&parts)!=E_INVALIDARG)
        ExitProcess(264);
    drop(input);

    HRESULT (WINAPI *get_flags)(UINT32 *)=(void *)required(com,"RoGetErrorReportingFlags");
    HRESULT (WINAPI *set_flags)(UINT32)=(void *)required(com,"RoSetErrorReportingFlags");
    BOOL (WINAPI *originate)(HRESULT,UINT,LPCWSTR)=(void *)required(com,"RoOriginateErrorW");
    HRESULT (WINAPI *restricted)(IRestrictedErrorInfo **)=(void *)required(com,"GetRestrictedErrorInfo");
    HRESULT (WINAPI *report)(IRestrictedErrorInfo *)=(void *)required(com,"RoReportUnhandledError");
    BOOL (WINAPI *enabled)(void)=(void *)required(com,"IsErrorPropagationEnabled");
    HRESULT (WINAPI *delegate)(IUnknown *,IRestrictedErrorInfo *)=(void *)required(com,"RoReportFailedDelegate");
    UINT32 flags;
    IRestrictedErrorInfo *info=NULL;
    if (get_flags(NULL)!=E_POINTER || get_flags(&flags) || flags!=4 || set_flags(0x10)!=E_INVALIDARG ||
        !enabled() || set_flags(8) || get_flags(&flags) || flags!=8 || enabled() ||
        !originate(E_FAIL,0,L"Suppressed probe") || restricted(&info)!=S_FALSE || info)
        ExitProcess(265);
    if (set_flags(4) || !originate(E_FAIL,0,L"Guest report probe") ||
        restricted(&info)!=S_OK || !info || report(info)!=S_OK ||
        delegate(NULL,info)!=E_INVALIDARG || delegate((IUnknown *)info,info)!=S_OK)
        ExitProcess(266);
    info->lpVtbl->Release(info);
}
