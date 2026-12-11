#include <urlmon.h>
#include <roapi.h>

static BOOL mime_equal(const WCHAR *actual, const WCHAR *expected)
{
    if (!actual) return FALSE;
    while (*actual && *actual == *expected) { actual++; expected++; }
    return *actual == *expected;
}

typedef struct { IBindStatusCallback iface; ULONG references, progress; } urlmon_test_callback;

static ULONG WINAPI urlmon_test_addref(IBindStatusCallback *iface)
{
    return ++((urlmon_test_callback *)iface)->references;
}

static ULONG WINAPI urlmon_test_release(IBindStatusCallback *iface)
{
    return --((urlmon_test_callback *)iface)->references;
}

static HRESULT WINAPI urlmon_test_query(IBindStatusCallback *iface, REFIID iid, void **out)
{
    static const IID unknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    static const IID callback = {0x79eac9c1, 0xbaf9, 0x11ce, {0x8c, 0x82, 0, 0xaa, 0, 0x4b, 0xa9, 0x0b}};
    *out = NULL;
    if (!InlineIsEqualGUID(iid, &unknown) && !InlineIsEqualGUID(iid, &callback)) return E_NOINTERFACE;
    urlmon_test_addref(iface);
    *out = iface;
    return S_OK;
}

static HRESULT WINAPI urlmon_test_progress(IBindStatusCallback *iface, ULONG current, ULONG total,
                                           ULONG status, LPCWSTR text)
{
    ((urlmon_test_callback *)iface)->progress = current;
    return S_OK;
}

static void check_urlmon_binding(HMODULE urlmon, void (WINAPI *free_string)(BSTR),
                                 void (WINAPI *free_task_memory)(void *))
{
    static IBindStatusCallbackVtbl callback_vtable = {
        .QueryInterface = urlmon_test_query, .AddRef = urlmon_test_addref,
        .Release = urlmon_test_release, .OnProgress = urlmon_test_progress,
    };
    static const IID stream_iid = {0xc, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    HRESULT (WINAPI *create_uri)(LPCWSTR, DWORD, DWORD_PTR, IUri **) =
        (void *)required(urlmon, "CreateUri");
    HRESULT (WINAPI *make_builder)(IUri *, DWORD, DWORD_PTR, IUriBuilder **) =
        (void *)required(urlmon, "CreateIUriBuilder");
    HRESULT (WINAPI *make_context)(DWORD, IBindCtx **) =
        (void *)required(LoadLibraryW(L"ole32.dll"), "CreateBindCtx");
    HRESULT (WINAPI *register_callback)(IBindCtx *, IBindStatusCallback *, IBindStatusCallback **, DWORD) =
        (void *)required(urlmon, "RegisterBindStatusCallback");
    HRESULT (WINAPI *revoke_callback)(IBindCtx *, IBindStatusCallback *) =
        (void *)required(urlmon, "RevokeBindStatusCallback");
    HRESULT (WINAPI *make_moniker)(IMoniker *, LPCWSTR, IMoniker **, DWORD) =
        (void *)required(urlmon, "CreateURLMonikerEx");
    IUri *uri, *new_uri;
    IUriBuilder *builder;
    BSTR host;
    if (create_uri(L"https://example.test/a", 0, 0, &uri) ||
        make_builder(uri, 0, 0, &builder) || IUriBuilder_SetHost(builder, L"other.test") ||
        IUriBuilder_CreateUriSimple(builder, 0, 0, &new_uri) ||
        IUri_GetHost(new_uri, &host) || !mime_equal(host, L"other.test"))
        ExitProcess(437);
    free_string(host);
    IUri_Release(new_uri);
    IUriBuilder_Release(builder);
    IUri_Release(uri);

    IBindCtx *context;
    IBindStatusCallback *holder, *previous;
    urlmon_test_callback first = {{&callback_vtable}, 1, 0}, second = {{&callback_vtable}, 1, 0};
    if (make_context(0, &context) || register_callback(context, &first.iface, &previous, 0) ||
        previous || IBindCtx_GetObjectParam(context, L"_BSCB_Holder_", (IUnknown **)&holder) ||
        IBindStatusCallback_OnProgress(holder, 5, 10, 0, NULL) || first.progress != 5 ||
        register_callback(context, &second.iface, &previous, 0) || previous != &first.iface ||
        IBindStatusCallback_OnProgress(holder, 7, 10, 0, NULL) || second.progress != 7)
        ExitProcess(438);
    IBindStatusCallback_Release(previous);
    IBindStatusCallback_Release(holder);
    if (revoke_callback(context, &second.iface) || first.references != 1 || second.references != 1)
        ExitProcess(439);

    IMoniker *base, *relative;
    LPWSTR display;
    if (make_moniker(NULL, L"https://example.test/dir/base", &base, URL_MK_UNIFORM) ||
        make_moniker(base, L"../new", &relative, URL_MK_UNIFORM) ||
        IMoniker_GetDisplayName(relative, context, NULL, &display) ||
        !mime_equal(display, L"https://example.test/new"))
        ExitProcess(440);
    free_task_memory(display);
    IMoniker_Release(relative);
    IMoniker_Release(base);

    IStream *stream;
    BYTE signature[2];
    ULONG count;
    if (make_moniker(NULL, L"file:///C:/Apps/bundled-dlls.exe", &base, URL_MK_UNIFORM) ||
        IMoniker_BindToStorage(base, context, NULL, &stream_iid, (void **)&stream))
        ExitProcess(441);
    IMoniker_Release(base);
    if (IStream_Read(stream, signature, sizeof(signature), &count) || count != 2 ||
        signature[0] != 'M' || signature[1] != 'Z')
        ExitProcess(442);
    IStream_Release(stream);
    IBindCtx_Release(context);
}

static void check_runtime_uri(HMODULE combase)
{
    static const IID factory_iid={0x44a9796f,0x723e,0x4fdf,{0xa2,0x18,0x03,0x3e,0x75,0xb0,0xc0,0x84}};
    static const WCHAR name[]=L"Windows.Foundation.Uri", text[]=L"ms-appx:///Assets/icon.png";
    HRESULT (WINAPI *initialize)(DWORD)=(void *)required(combase,"RoInitialize");
    void (WINAPI *uninitialize)(void)=(void *)required(combase,"RoUninitialize");
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(combase,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(combase,"WindowsDeleteString");
    LPCWSTR (WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(combase,"WindowsGetStringRawBuffer");
    HSTRING cls,input,value;
    IInspectable *factory,*uri;
    if (FAILED(initialize(1)) || make(name,ARRAYSIZE(name)-1,&cls) ||
        activate(cls,&factory_iid,(void **)&factory) || make(text,ARRAYSIZE(text)-1,&input)) ExitProcess(477);
    HRESULT (WINAPI *create)(IInspectable *,HSTRING,IInspectable **)=(void *)((void **)factory->lpVtbl)[6];
    if (create(factory,input,&uri) || !uri) ExitProcess(478);
    drop(input);
    drop(cls);
    factory->lpVtbl->Release(factory);
    HRESULT (WINAPI *absolute)(IInspectable *,HSTRING *)=(void *)((void **)uri->lpVtbl)[6];
    HRESULT (WINAPI *path)(IInspectable *,HSTRING *)=(void *)((void **)uri->lpVtbl)[13];
    if (absolute(uri,&value) || !mime_equal(raw(value,NULL),text)) ExitProcess(479);
    drop(value);
    if (path(uri,&value) || !mime_equal(raw(value,NULL),L"/Assets/icon.png")) ExitProcess(480);
    drop(value);
    uri->lpVtbl->Release(uri);
    uninitialize();
}

static void check_urlmon_mime(void)
{
    HMODULE urlmon = LoadLibraryW(L"urlmon.dll");
    HMODULE combase = GetModuleHandleW(L"combase.dll");
    if (!urlmon || !combase) ExitProcess(115);
    check_runtime_uri(combase);
    HRESULT (WINAPI *create)(LPCWSTR, DWORD, DWORD_PTR, IUri **) =
        (void *)required(urlmon, "CreateUri");
    void (WINAPI *free_string)(BSTR) =
        (void *)required(GetModuleHandleW(L"oleaut32.dll"), "SysFreeString");
    IUri *uri = NULL;
    BSTR value = NULL;
    if (create(L"HTTPS://Example.COM:443/one/../doc?q=1#top", 0, 0, &uri) != S_OK ||
        !uri || IUri_GetAbsoluteUri(uri, &value) != S_OK ||
        !mime_equal(value, L"https://example.com/doc?q=1#top")) ExitProcess(120);
    free_string(value);
    if (IUri_Release(uri) || create(L"path", 0, 0, &uri) != E_INVALIDARG || uri)
        ExitProcess(121);
    const WCHAR *uris[] = {L"ms-appx:///Assets/icon.png", L"https://example.com/doc"};
    for (unsigned int i = 0; i < sizeof(uris) / sizeof(*uris); ++i)
    {
        DWORD ordinary_length, flagged_length;
        BSTR ordinary;
        if (create(uris[i], 0, 0, &uri) != S_OK ||
            IUri_GetAbsoluteUri(uri, &ordinary) != S_OK ||
            IUri_GetPropertyBSTR(uri, Uri_PROPERTY_ABSOLUTE_URI, &value, Uri_PUNYCODE_IDN_HOST) != S_OK ||
            !mime_equal(value, ordinary) ||
            IUri_GetPropertyLength(uri, Uri_PROPERTY_ABSOLUTE_URI, &ordinary_length, 0) != S_OK ||
            IUri_GetPropertyLength(uri, Uri_PROPERTY_ABSOLUTE_URI, &flagged_length, Uri_PUNYCODE_IDN_HOST) != S_OK ||
            ordinary_length != flagged_length)
            ExitProcess(443);
        free_string(ordinary);
        free_string(value);
        IUri_Release(uri);
    }
    if (create(L"https://b\u00fccher.example/doc", 0, 0, &uri) != S_OK)
        ExitProcess(444);
    DWORD length;
    HRESULT hr = IUri_GetPropertyBSTR(uri, Uri_PROPERTY_HOST, &value, Uri_PUNYCODE_IDN_HOST);
    if (GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IdnToAscii"))
    {
        if (hr != S_OK || !mime_equal(value, L"xn--bcher-kva.example") ||
            IUri_GetPropertyLength(uri, Uri_PROPERTY_HOST, &length, Uri_PUNYCODE_IDN_HOST) != S_OK ||
            length != 21)
            ExitProcess(445);
        free_string(value);
    }
    else if (hr != E_NOTIMPL || value ||
             IUri_GetPropertyLength(uri, Uri_PROPERTY_HOST, &length, Uri_PUNYCODE_IDN_HOST) != E_NOTIMPL || length)
        ExitProcess(446);
    IUri_Release(uri);
    HRESULT (WINAPI *find)(LPBC, LPCWSTR, void *, DWORD, LPCWSTR, DWORD, LPWSTR *, DWORD) =
        (void *)required(urlmon, "FindMimeFromData");
    void (WINAPI *release)(void *) = (void *)required(combase, "CoTaskMemFree");
    static BYTE png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0};
    WCHAR *mime;
    if (find(NULL, NULL, png, sizeof(png), NULL, 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"image/x-png"))
        ExitProcess(116);
    release(mime);
    if (find(NULL, L"file:///sample", NULL, 0, L"text/plain; charset=utf-8", 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"text/plain"))
        ExitProcess(117);
    release(mime);
    if (find(NULL, L"file:///sample.execmime?query=1", NULL, 0, NULL, 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"application/x-execute-probe"))
        ExitProcess(118);
    release(mime);
    if (find(NULL, NULL, NULL, 0, NULL, 0, &mime, 0) != E_INVALIDARG ||
        find(NULL, L"file:///sample.unknown", NULL, 0, NULL, 0, &mime, 0) != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        ExitProcess(119);
    check_urlmon_binding(urlmon, free_string, release);
}
