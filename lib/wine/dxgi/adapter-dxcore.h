/* DXCore facet over the same snapshot and COM identity as the DXGI adapter.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static struct dxgi_adapter *core_adapter_impl(IDXCoreAdapter *iface)
{
    return CONTAINING_RECORD(iface,struct dxgi_adapter,core_iface);
}

static HRESULT STDMETHODCALLTYPE core_adapter_query(IDXCoreAdapter *iface,REFIID iid,void **out)
{
    return IDXGIAdapter4_QueryInterface(&core_adapter_impl(iface)->iface,iid,out);
}

static ULONG STDMETHODCALLTYPE core_adapter_add_ref(IDXCoreAdapter *iface)
{
    return IDXGIAdapter4_AddRef(&core_adapter_impl(iface)->iface);
}

static ULONG STDMETHODCALLTYPE core_adapter_release(IDXCoreAdapter *iface)
{
    return IDXGIAdapter4_Release(&core_adapter_impl(iface)->iface);
}

static BOOL STDMETHODCALLTYPE core_adapter_valid(IDXCoreAdapter *iface)
{
    return dxgi_factory_IsCurrent(&core_adapter_impl(iface)->factory->IDXGIFactory1_iface);
}

static BOOL STDMETHODCALLTYPE core_adapter_has_attribute(IDXCoreAdapter *iface,REFGUID attr)
{
    /* A browser adapter alone makes no D3D driver or feature-level claim. */
    return FALSE;
}

static HRESULT core_adapter_property(IDXCoreAdapter *iface,DXCoreAdapterProperty property,
    const void **value,size_t *size)
{
    const struct adapter_snapshot *snapshot=&core_adapter_impl(iface)->factory->snapshot;
    static const char software[]="Execute WebGPU (software)",browser[]="Execute WebGPU";
    static const BYTE software_is_hardware=0;
    switch (property)
    {
    case InstanceLuid:
        *value=&snapshot->luid;
        *size=sizeof(snapshot->luid);
        return S_OK;
    case DriverDescription:
        *value=snapshot->kind==BROWSER_SOFTWARE ? software : browser;
        *size=snapshot->kind==BROWSER_SOFTWARE ? sizeof(software) : sizeof(browser);
        return S_OK;
    case IsHardware:
        if (snapshot->kind!=BROWSER_SOFTWARE) return DXGI_ERROR_UNSUPPORTED;
        *value=&software_is_hardware;
        *size=sizeof(software_is_hardware);
        return S_OK;
    default:
        return DXGI_ERROR_UNSUPPORTED;
    }
}

static BOOL STDMETHODCALLTYPE core_adapter_has_property(IDXCoreAdapter *iface,DXCoreAdapterProperty property)
{
    const void *value;
    size_t size;
    return SUCCEEDED(core_adapter_property(iface,property,&value,&size));
}

static HRESULT STDMETHODCALLTYPE core_adapter_get_property(IDXCoreAdapter *iface,DXCoreAdapterProperty property,
    size_t capacity,void *out)
{
    if (!out) return E_POINTER;
    const void *value;
    size_t size;
    HRESULT hr=core_adapter_property(iface,property,&value,&size);
    if (FAILED(hr)) return hr;
    if (capacity<size) return E_INVALIDARG;
    memcpy(out,value,size);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE core_adapter_property_size(IDXCoreAdapter *iface,DXCoreAdapterProperty property,
    size_t *size)
{
    if (!size) return E_POINTER;
    const void *value;
    return core_adapter_property(iface,property,&value,size);
}

static BOOL STDMETHODCALLTYPE core_adapter_has_state(IDXCoreAdapter *iface,DXCoreAdapterState state)
{
    return FALSE;
}

static HRESULT STDMETHODCALLTYPE core_adapter_query_state(IDXCoreAdapter *iface,DXCoreAdapterState state,
    size_t details_size,const void *details,size_t size,void *out)
{
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE core_adapter_set_state(IDXCoreAdapter *iface,DXCoreAdapterState state,
    size_t details_size,const void *details,size_t size,const void *data)
{
    return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE core_adapter_get_factory(IDXCoreAdapter *iface,REFIID iid,void **out)
{
    return IDXGIFactory1_QueryInterface(&core_adapter_impl(iface)->factory->IDXGIFactory1_iface,iid,out);
}

static const IDXCoreAdapterVtbl core_adapter_vtbl={
    core_adapter_query,core_adapter_add_ref,core_adapter_release,
    core_adapter_valid,core_adapter_has_attribute,core_adapter_has_property,
    core_adapter_get_property,core_adapter_property_size,
    core_adapter_has_state,core_adapter_query_state,core_adapter_has_state,core_adapter_set_state,
    core_adapter_get_factory,
};
