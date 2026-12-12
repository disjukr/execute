static void check_winrt_type_and_error_reporting(HMODULE com)
{
    HMODULE types=LoadLibraryW(L"wintypes.dll");
    HRESULT (WINAPI *parse)(HSTRING,DWORD *,HSTRING **)=(void *)required(types,"RoParseTypeName");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(com,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(com,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(com,"WindowsGetStringRawBuffer");
    void (WINAPI *free_memory)(void *)=(void *)required(com,"CoTaskMemFree");
    if (!types || GetProcAddress(types,MAKEINTRESOURCEA(10))!=(FARPROC)parse) ExitProcess(260);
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
