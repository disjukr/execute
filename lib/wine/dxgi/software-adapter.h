/* AMD64 D3D10.2 user-mode driver ABI. Only the in-process guest driver
 * is opened here. Device creation and kernel-mode submission are separate. */
struct software_functions {
    void *calc_device_size, *create_device;
    HRESULT (WINAPI *close)(void *);
    HRESULT (WINAPI *get_versions)(void *,UINT *,UINT64 *);
    void *get_caps;
};

struct software_callbacks {
    HRESULT (WINAPI *query)(void *,void *);
    void *get_multisample_method_list;
};

struct software_adapter {
    HMODULE module;
    void *handle;
    struct software_functions functions;
};

struct software_open_args {
    void *runtime, *driver;
    UINT interface_id, version;
    const struct software_callbacks *callbacks;
    struct software_functions *functions;
};

static HRESULT WINAPI software_query(void *runtime,void *data)
{
    /* No kernel driver private data is available in the browser. */
    return E_NOTIMPL;
}

static void software_close(struct software_adapter *software)
{
    if (software->handle && software->functions.close)
        software->functions.close(software->handle);
    FreeLibrary(software->module);
    heap_free(software);
}

static HRESULT software_open(HMODULE driver,struct software_adapter **out)
{
    static const struct software_callbacks callbacks={software_query,NULL};
    static const WCHAR name[]=L"d3d10warp.dll";
    if (!driver || driver!=GetModuleHandleW(name)) return DXGI_ERROR_UNSUPPORTED;
    HMODULE module=LoadLibraryW(name);
    if (!module) return DXGI_ERROR_UNSUPPORTED;
    HRESULT (WINAPI *open_driver)(struct software_open_args *)=
        (void *)GetProcAddress(module,"OpenAdapter10_2");
    if (module!=driver || !open_driver)
    {
        FreeLibrary(module);
        return DXGI_ERROR_UNSUPPORTED;
    }
    struct software_adapter *software=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*software));
    if (!software)
    {
        FreeLibrary(module);
        return E_OUTOFMEMORY;
    }
    software->module=module;
    struct software_open_args args={software,NULL,0xb0011,0x60000,&callbacks,&software->functions};
    HRESULT hr=open_driver(&args);
    if (SUCCEEDED(hr))
    {
        software->handle=args.driver;
        UINT64 versions[128];
        UINT count=sizeof(versions)/sizeof(*versions);
        if (!args.driver || !software->functions.close || !software->functions.get_versions)
            hr=DXGI_ERROR_UNSUPPORTED;
        else if (SUCCEEDED(hr=software->functions.get_versions(args.driver,&count,versions))
                && (!count || count>sizeof(versions)/sizeof(*versions) || !versions[0]))
            hr=DXGI_ERROR_UNSUPPORTED;
    }
    if (FAILED(hr))
    {
        software_close(software);
        return hr;
    }
    *out=software;
    return S_OK;
}
