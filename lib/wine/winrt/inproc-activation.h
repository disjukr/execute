/* Registered in-process branch of Wine combase/combase.c and apartment.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "wine-list.h"
static const IID guest_git_iid={0x146,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const CLSID guest_git_class={0x323,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define malloc string_alloc
#define free string_free
#include "wine-global-interface-table.inc"
#undef free
#undef malloc
#undef WARN
#undef FIXME
#undef TRACE

/* Windows can defer GIT publication. Wine publishes synchronously under
 * git_section, so synchronizing with writers completes outstanding inserts. */
HRESULT WINAPI CoSignalPendingGitRegistrationWaits(void)
{
    AcquireSRWLockShared(&git_section);
    ReleaseSRWLockShared(&git_section);
    return S_OK;
}

typedef struct {
    LSTATUS (WINAPI *open)(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY);
    LSTATUS (WINAPI *query)(HKEY,LPCWSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
    LSTATUS (WINAPI *close)(HKEY);
} com_registry;

static BOOL read_class_string(com_registry *registry, HKEY key, LPCWSTR name,
                              WCHAR *text, DWORD chars, DWORD *type)
{
    DWORD bytes = (chars - 1) * sizeof(WCHAR);
    if (registry->query(key, name, NULL, type, (BYTE *)text, &bytes) || bytes % sizeof(WCHAR) ||
        bytes >= chars * sizeof(WCHAR) || (*type != REG_SZ && *type != REG_EXPAND_SZ)) return FALSE;
    text[bytes / sizeof(WCHAR)] = 0;
    return TRUE;
}

static BOOL open_class_key(com_registry *registry, REFCLSID id, LPCWSTR leaf, HKEY *key)
{
    WCHAR path[64] = L"CLSID\\";
    StringFromGUID2(id, path + 6, GUID_TEXT_UNITS);
    WCHAR *suffix = path + 6 + GUID_TEXT_UNITS - 1;
    *suffix++ = L'\\';
    while ((*suffix++ = *leaf++));
    return !registry->open(HKEY_CLASSES_ROOT, path, 0, KEY_READ, key);
}

static BOOL class_library_path(com_registry *registry, HKEY key, WCHAR path[MAX_PATH])
{
    WCHAR text[MAX_PATH + 1];
    DWORD type;
    if (!read_class_string(registry, key, NULL, text, ARRAYSIZE(text), &type)) return FALSE;
    if (type == REG_EXPAND_SZ) {
        DWORD chars = ExpandEnvironmentStringsW(text, path, MAX_PATH);
        return chars && chars <= MAX_PATH && *path;
    }

    /* As in Wine, allow a registry value containing a quoted DLL path. */
    WCHAR *begin = text, *end = text;
    while (*end && *end != L'"') end++;
    if (*end) {
        WCHAR *quoted = ++end;
        while (*end && *end != L'"') end++;
        if (*end) { *end = 0; begin = quoted; }
    }
    DWORD i = 0;
    do {
        if (i == MAX_PATH) return FALSE;
        path[i] = begin[i];
    } while (begin[i++]);
    return *path != 0;
}

static HRESULT create_in_apartment(LPCWSTR path, REFCLSID clsid, IUnknown *outer, REFIID iid, void **object)
{
    static const GUID factory_iid = {1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HMODULE module = LoadLibraryW(path); /* Guest modules stay resident for the process lifetime. */
    HRESULT (WINAPI *get_factory)(REFCLSID,REFIID,void **) =
        module ? (void *)GetProcAddress(module, "DllGetClassObject") : NULL;
    if (!get_factory) return E_ACCESSDENIED;
    IClassFactory *factory = NULL;
    HRESULT status = get_factory(clsid, &factory_iid, (void **)&factory);
    if (FAILED(status)) return status;
    if (!factory) return E_UNEXPECTED;
    status = IClassFactory_CreateInstance(factory, outer, iid, object);
    IClassFactory_Release(factory);
    return status;
}

/* Wine hosts Free servers in the MTA. Transfer only marshaled interfaces
 * to the STA. The caller's implicit hold keeps the MTA alive after exit. */
struct mta_activation {
    WCHAR path[MAX_PATH];
    CLSID clsid;
    IID iid;
    HRESULT status;
    IStream *stream;
    LONG refs;
};

static void release_activation(struct mta_activation *request)
{
    if (InterlockedDecrement(&request->refs)) return;
    if (request->stream) {
        CoReleaseMarshalData(request->stream);
        IStream_Release(request->stream);
    }
    HeapFree(GetProcessHeap(), 0, request);
}

static DWORD WINAPI activate_in_mta(void *arg)
{
    struct mta_activation *request = arg;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        IUnknown *instance = NULL;
        hr = create_in_apartment(request->path, &request->clsid, NULL, &request->iid, (void **)&instance);
        if (SUCCEEDED(hr)) {
            hr = instance ? CoMarshalInterThreadInterfaceInStream(&request->iid, instance, &request->stream) : E_UNEXPECTED;
            if (hr == E_NOTIMPL && agile_same_guid(&request->iid, &spell_factory_iid))
                hr = marshal_spell_factory(instance, &request->stream);
            if (instance) IUnknown_Release(instance);
        }
        CoUninitialize();
    }
    request->status = hr;
    release_activation(request);
    return 0;
}

static HRESULT host_free_server(LPCWSTR path, REFCLSID clsid, REFIID iid, void **object)
{
    HRESULT hr = guest_mta_thread_hold(MTA_HOLD_IMPLICIT, FALSE);
    if (FAILED(hr)) return hr;
    struct mta_activation *request = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*request));
    if (!request) return E_OUTOFMEMORY;
    for (DWORD i = 0; (request->path[i] = path[i]); i++);
    request->clsid = *clsid;
    request->iid = *iid;
    request->status = E_UNEXPECTED;
    request->refs = 2;
    HANDLE worker = CreateThread(NULL, 0, activate_in_mta, request, 0, NULL);
    if (!worker) {
        hr = HRESULT_FROM_WIN32(GetLastError());
        release_activation(request);
    } else {
        if (WaitForSingleObject(worker, INFINITE) == WAIT_OBJECT_0) {
            hr = request->status;
            if (SUCCEEDED(hr)) {
                hr = CoGetInterfaceAndReleaseStream(request->stream, iid, object);
                request->stream = NULL;
            }
        } else hr = HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(worker);
    }
    release_activation(request);
    return hr;
}

HRESULT WINAPI CoCreateInstance(REFCLSID id, IUnknown *outer, DWORD context, REFIID iid, void **object)
{
    if (!object) return E_POINTER;
    *object = NULL;
    if (!id || !iid) return E_INVALIDARG;
    uintptr_t apartment = effective_apartment_state();
    if (!apartment) return CO_E_NOTINITIALIZED;
    static const IID factory_iid={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    IClassFactory *factory=NULL;
    HRESULT hr=query_registered_class(apartment,id,context,&factory_iid,(void **)&factory);
    if (hr!=REGDB_E_CLASSNOTREG) {
        if (FAILED(hr)) return hr;
        if (!factory) return E_UNEXPECTED;
        hr=IClassFactory_CreateInstance(factory,outer,iid,object);
        IClassFactory_Release(factory);
        return hr;
    }
    if (!(context & CLSCTX_INPROC_SERVER)) return E_NOTIMPL;

    if (agile_same_guid(id,&guest_git_class))
        return outer ? CLASS_E_NOAGGREGATION :
            GlobalInterfaceTable_CreateInstance(NULL,NULL,iid,object);

#if defined(_WIN64) && defined(EXECUTE_WINRT_RUNTIME_CATALOG)
    /* Only an explicit provider grants the guest picker. Match the
     * original class on the calling apartment before any TreatAs lookup.
     * Do not create registry keys or keep an activation context active. */
    static const CLSID file_open={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
    static const CLSID file_save={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
    if ((agile_same_guid(id,&file_open) || agile_same_guid(id,&file_save)) &&
        GuiRequest(NULL,GUI_FILE_DIALOG_PICK,2,NULL)==1)
        return create_in_apartment(L"comdlg32.dll",id,outer,iid,object);
#endif

    HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
    if (!advapi) advapi = LoadLibraryW(L"advapi32.dll");
    if (!advapi) return REGDB_E_CLASSNOTREG;
    com_registry registry = {
        (void *)GetProcAddress(advapi,"RegOpenKeyExW"),
        (void *)GetProcAddress(advapi,"RegQueryValueExW"),
        (void *)GetProcAddress(advapi,"RegCloseKey"),
    };
    if (!registry.open || !registry.query || !registry.close) return REGDB_E_CLASSNOTREG;
    CLSID clsid = *id;
    HKEY key;
    DWORD type;
    if (!(context & CLSCTX_APPCONTAINER) && open_class_key(&registry, id, L"TreatAs", &key)) {
        WCHAR treat_as[GUID_TEXT_UNITS + 1];
        CLSID redirected;
        if (read_class_string(&registry, key, NULL, treat_as, ARRAYSIZE(treat_as), &type) &&
            type == REG_SZ && SUCCEEDED(CLSIDFromString(treat_as, &redirected))) clsid = redirected;
        registry.close(key);
    }
    if (!open_class_key(&registry, &clsid, L"InprocServer32", &key)) {
        /* A bare guest has no installed COM registry. Retain precedence of
         * registered objects, TreatAs redirects and explicit servers. */
        static const CLSID explorer={0x9a5ea990,0x3034,0x4d6f,{0x91,0x28,0x01,0xf3,0xc6,0x10,0x22,0xbc}};
        if (agile_same_guid(&clsid,&explorer))
            return create_in_apartment(L"gameux.dll",&clsid,outer,iid,object);
#ifdef _WIN64
        static const CLSID imaging={0xcacaf262,0x9370,0x4615,{0xa1,0x3b,0x9f,0x55,0x39,0xda,0x4c,0x0a}};
        static const CLSID converter={0x1a3f11dc,0xb514,0x4b17,{0x8c,0x5f,0x21,0x54,0x51,0x38,0x52,0xf1}};
        static const CLSID png={0x389ea17b,0x5078,0x4cde,{0xb6,0xef,0x25,0xc1,0x51,0x75,0xc7,0x51}};
        static const CLSID bmp={0x6b462062,0x7cbf,0x400d,{0x9f,0xdb,0x81,0x3d,0xd1,0x0f,0x27,0x78}};
        if (agile_same_guid(&clsid,&imaging) || agile_same_guid(&clsid,&converter) ||
            agile_same_guid(&clsid,&png) || agile_same_guid(&clsid,&bmp))
            return create_in_apartment(L"windowscodecs.dll",&clsid,outer,iid,object);
        static const CLSID audio={0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
        if (agile_same_guid(&clsid,&audio))
            return create_in_apartment(L"mmdevapi.dll",&clsid,outer,iid,object);
        static const CLSID file_operation={0x3ad05575,0x8857,0x4850,{0x92,0x77,0x11,0xb8,0x5b,0xdb,0x8e,0x09}};
        if (agile_same_guid(&clsid,&file_operation))
            return create_in_apartment(L"shell32.dll",&clsid,outer,iid,object);
#endif
        return context & (CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER | CLSCTX_REMOTE_SERVER) ?
            E_NOTIMPL : REGDB_E_CLASSNOTREG;
    }
    WCHAR model[11];
    WCHAR path[MAX_PATH];
    BOOL have_model = read_class_string(&registry, key, L"ThreadingModel", model, ARRAYSIZE(model), &type) &&
        type == REG_SZ;
    BOOL have_path = class_library_path(&registry, key, path);
    registry.close(key);
    if (!have_path) return REGDB_E_CLASSNOTREG;
    BOOL mta = apartment & 1;
    if (!mta && !(context & CLSCTX_PS_DLL) && have_model &&
        CompareStringOrdinal(model, -1, L"Free", -1, TRUE) == CSTR_EQUAL)
        return outer ? CLASS_E_NOAGGREGATION : host_free_server(path, &clsid, iid, object);
    if (!(context & CLSCTX_PS_DLL) &&
        (!have_model || (CompareStringOrdinal(model, -1, L"Both", -1, TRUE) != CSTR_EQUAL &&
        CompareStringOrdinal(model, -1, mta ? L"Free" : L"Apartment", -1, TRUE) != CSTR_EQUAL)))
        return E_NOTIMPL;

    return create_in_apartment(path, &clsid, outer, iid, object);
}

HRESULT WINAPI CoCreateInstanceFromApp(REFCLSID id,IUnknown *outer,DWORD context,
                                       void *server,ULONG count,MULTI_QI *results)
{
    if (!id || !count || !results) return E_INVALIDARG;
    if (server) return E_NOTIMPL;
    for (ULONG i=0;i<count;++i)
        if (!results[i].pIID || results[i].pItf) return E_INVALIDARG;
    IUnknown *object=NULL;
    HRESULT status=CoCreateInstance(id,outer,context | CLSCTX_APPCONTAINER,&IID_IUnknown,(void **)&object);
    ULONG obtained=0;
    for (ULONG i=0;i<count;++i) {
        results[i].hr=FAILED(status) ? status :
            IUnknown_QueryInterface(object,results[i].pIID,(void **)&results[i].pItf);
        if (SUCCEEDED(results[i].hr)) ++obtained;
    }
    if (object) IUnknown_Release(object);
    if (FAILED(status)) return status;
    return obtained==count ? S_OK : obtained ? CO_S_NOTALLINTERFACES : E_NOINTERFACE;
}
