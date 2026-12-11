/* Registered in-process branch of Wine combase/combase.c and apartment.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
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

HRESULT WINAPI CoCreateInstance(REFCLSID id, IUnknown *outer, DWORD context, REFIID iid, void **object)
{
    static const GUID factory_iid = {1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!object) return E_POINTER;
    *object = NULL;
    if (!id || !iid) return E_INVALIDARG;
    uintptr_t apartment = effective_apartment_state();
    if (!apartment) return CO_E_NOTINITIALIZED;
    if (!(context & CLSCTX_INPROC_SERVER)) return E_NOTIMPL;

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
    if (!open_class_key(&registry, &clsid, L"InprocServer32", &key))
        return context & (CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER | CLSCTX_REMOTE_SERVER) ?
            E_NOTIMPL : REGDB_E_CLASSNOTREG;
    WCHAR model[11];
    WCHAR path[MAX_PATH];
    BOOL have_model = read_class_string(&registry, key, L"ThreadingModel", model, ARRAYSIZE(model), &type) &&
        type == REG_SZ;
    BOOL have_path = class_library_path(&registry, key, path);
    registry.close(key);
    if (!have_path) return REGDB_E_CLASSNOTREG;
    BOOL mta = apartment & 1;
    if (!(context & CLSCTX_PS_DLL) &&
        (!have_model || (CompareStringOrdinal(model, -1, L"Both", -1, TRUE) != CSTR_EQUAL &&
        CompareStringOrdinal(model, -1, mta ? L"Free" : L"Apartment", -1, TRUE) != CSTR_EQUAL)))
        return E_NOTIMPL;

    HMODULE module = LoadLibraryW(path); /* Guest modules stay resident for the process lifetime. */
    HRESULT (WINAPI *get_factory)(REFCLSID,REFIID,void **) =
        module ? (void *)GetProcAddress(module, "DllGetClassObject") : NULL;
    if (!get_factory) return E_ACCESSDENIED;
    IClassFactory *factory = NULL;
    HRESULT status = get_factory(&clsid, &factory_iid, (void **)&factory);
    if (FAILED(status)) return status;
    if (!factory) return E_UNEXPECTED;
    status = IClassFactory_CreateInstance(factory, outer, iid, object);
    IClassFactory_Release(factory);
    return status;
}
