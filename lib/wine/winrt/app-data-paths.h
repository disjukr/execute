/* Windows.Storage.AppDataPaths over the guest's package known-folder backend.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const WCHAR app_data_paths_name[]=L"Windows.Storage.AppDataPaths";
static const IID app_data_paths_iid={0x7301d60a,0x79a2,0x48c9,{0x9e,0xc0,0x3f,0xda,9,0x2f,0x79,0xe1}};
static const IID app_data_paths_statics_iid={0xd8eb2afe,0xa9d9,0x4b14,{0xb9,0x99,0xe3,0x92,0x13,0x79,0xd9,3}};

static IInspectable app_data_paths_factory;
static IInspectable app_data_paths_statics;
static IInspectable app_data_paths_default;

static ULONG WINAPI app_data_paths_addref(IInspectable *iface) { return 2; }
static ULONG WINAPI app_data_paths_release(IInspectable *iface) { return 1; }

static HRESULT WINAPI app_data_paths_query(IInspectable *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker))
        *out=iface==&app_data_paths_default ? iface : &app_data_paths_factory;
    else if (iface==&app_data_paths_default && agile_same_guid(iid,&app_data_paths_iid))
        *out=iface;
    else if (iface!=&app_data_paths_default && agile_same_guid(iid,&property_factory))
        *out=&app_data_paths_factory;
    else if (iface!=&app_data_paths_default && agile_same_guid(iid,&app_data_paths_statics_iid))
        *out=&app_data_paths_statics;
    if (!*out) return E_NOINTERFACE;
    IInspectable_AddRef((IInspectable *)*out);
    return S_OK;
}

static HRESULT WINAPI app_data_paths_get_iids(IInspectable *iface,ULONG *count,IID **out)
{
    if (!count || !out) return E_POINTER;
    *count=0;
    *out=CoTaskMemAlloc(sizeof(**out));
    if (!*out) return E_OUTOFMEMORY;
    **out=iface==&app_data_paths_default ? app_data_paths_iid : app_data_paths_statics_iid;
    *count=1;
    return S_OK;
}

static HRESULT WINAPI app_data_paths_class(IInspectable *iface,HSTRING *out)
{
    return WindowsCreateString(app_data_paths_name,ARRAYSIZE(app_data_paths_name)-1,out);
}

static HRESULT WINAPI app_data_paths_trust(IInspectable *iface,TrustLevel *level)
{
    if (!level) return E_POINTER;
    *level=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI app_data_paths_activate(IInspectable *iface,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static HRESULT WINAPI app_data_paths_get_default(IInspectable *iface,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=&app_data_paths_default;
    IInspectable_AddRef(*out);
    return S_OK;
}

static HRESULT WINAPI app_data_paths_get_for_user(IInspectable *iface,IInspectable *user,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return user ? E_NOTIMPL : E_INVALIDARG;
}

static HRESULT app_data_paths_get_package_folder(unsigned kind,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR path[MAX_PATH];
    path[0]=0;
    HRESULT hr=(HRESULT)GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,kind,(unsigned *)path);
    if (FAILED(hr)) return hr;
    const WCHAR *end=string_find_unit(path,0,ARRAYSIZE(path));
    if (!end || end-path<3 || path[1]!=L':' || path[2]!=L'\\')
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    return WindowsCreateString(path,end-path,out);
}

static HRESULT WINAPI app_data_paths_local(IInspectable *iface,HSTRING *out)
{
    return app_data_paths_get_package_folder(0,out);
}

static HRESULT WINAPI app_data_paths_roaming(IInspectable *iface,HSTRING *out)
{
    return app_data_paths_get_package_folder(1,out);
}

static HRESULT WINAPI app_data_paths_unconfigured(IInspectable *iface,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

#define APP_DATA_PATHS_INSPECTABLE {app_data_paths_query,app_data_paths_addref,app_data_paths_release, \
                                   app_data_paths_get_iids,app_data_paths_class,app_data_paths_trust}
static const struct {
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *activate)(IInspectable *,IInspectable **);
} app_data_paths_factory_vtbl={APP_DATA_PATHS_INSPECTABLE,app_data_paths_activate};
static const struct {
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *get_for_user)(IInspectable *,IInspectable *,IInspectable **);
    HRESULT (WINAPI *get_default)(IInspectable *,IInspectable **);
} app_data_paths_statics_vtbl={APP_DATA_PATHS_INSPECTABLE,app_data_paths_get_for_user,app_data_paths_get_default};
static const struct {
    IInspectableVtbl inspectable;
    HRESULT (WINAPI *folders[9])(IInspectable *,HSTRING *);
} app_data_paths_default_vtbl={APP_DATA_PATHS_INSPECTABLE,{
    app_data_paths_unconfigured, /* Cookies */
    app_data_paths_unconfigured, /* Desktop */
    app_data_paths_unconfigured, /* Documents */
    app_data_paths_unconfigured, /* Favorites */
    app_data_paths_unconfigured, /* History */
    app_data_paths_unconfigured, /* InternetCache */
    app_data_paths_local,
    app_data_paths_unconfigured, /* ProgramData */
    app_data_paths_roaming,
}};
#undef APP_DATA_PATHS_INSPECTABLE
static IInspectable app_data_paths_factory={&app_data_paths_factory_vtbl.inspectable};
static IInspectable app_data_paths_statics={&app_data_paths_statics_vtbl.inspectable};
static IInspectable app_data_paths_default={&app_data_paths_default_vtbl.inspectable};
