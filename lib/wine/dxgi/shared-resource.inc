/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Single-subresource composition atlases share the texture's COM identity. */
#define SHARED(i) CONTAINING_RECORD(i,struct browser_surface,shared_iface)
#define SURFACE(i) (&SHARED(i)->iface)
static HRESULT WINAPI shared_query(IDXGIResource1 *i,REFIID id,void **out)
{ return IDXGISurface_QueryInterface(SURFACE(i),id,out); }
static ULONG WINAPI shared_addref(IDXGIResource1 *i)
{ return IDXGISurface_AddRef(SURFACE(i)); }
static ULONG WINAPI shared_release(IDXGIResource1 *i)
{ return IDXGISurface_Release(SURFACE(i)); }
static HRESULT WINAPI shared_set(IDXGIResource1 *i,REFGUID id,UINT size,const void *data)
{ return IDXGISurface_SetPrivateData(SURFACE(i),id,size,data); }
static HRESULT WINAPI shared_set_interface(IDXGIResource1 *i,REFGUID id,const IUnknown *value)
{ return IDXGISurface_SetPrivateDataInterface(SURFACE(i),id,value); }
static HRESULT WINAPI shared_get(IDXGIResource1 *i,REFGUID id,UINT *size,void *data)
{ return IDXGISurface_GetPrivateData(SURFACE(i),id,size,data); }
static HRESULT WINAPI shared_parent(IDXGIResource1 *i,REFIID id,void **out)
{ return IDXGISurface_GetParent(SURFACE(i),id,out); }
static HRESULT WINAPI shared_device(IDXGIResource1 *i,REFIID id,void **out)
{ return IDXGISurface_GetDevice(SURFACE(i),id,out); }
static HRESULT WINAPI shared_legacy(IDXGIResource1 *i,HANDLE *out)
{
    if (out) *out=NULL;
    return DXGI_ERROR_INVALID_CALL;
}
static HRESULT WINAPI shared_usage(IDXGIResource1 *i,DXGI_USAGE *out)
{
    if (!out) return E_INVALIDARG;
    const D3D11_TEXTURE2D_DESC *desc=&SHARED(i)->texture_desc;
    *out=(desc->MiscFlags&D3D11_RESOURCE_MISC_SHARED ? DXGI_USAGE_SHARED : 0) |
         (desc->BindFlags&D3D11_BIND_RENDER_TARGET ? DXGI_USAGE_RENDER_TARGET_OUTPUT : 0) |
         (desc->BindFlags&D3D11_BIND_SHADER_RESOURCE ? DXGI_USAGE_SHADER_INPUT : 0);
    return S_OK;
}
static HRESULT WINAPI shared_set_priority(IDXGIResource1 *i,UINT priority)
{ SHARED(i)->priority=priority; return S_OK; }
static HRESULT WINAPI shared_get_priority(IDXGIResource1 *i,UINT *out)
{
    if (!out) return E_INVALIDARG;
    *out=SHARED(i)->priority;
    return S_OK;
}
static HRESULT WINAPI shared_subresource(IDXGIResource1 *i,UINT index,IDXGISurface2 **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (index) return E_INVALIDARG;
    IDXGISurface_AddRef(SURFACE(i));
    *out=(IDXGISurface2 *)SURFACE(i);
    return S_OK;
}
static HRESULT WINAPI shared_create_handle(IDXGIResource1 *i,const SECURITY_ATTRIBUTES *attributes,
        DWORD access,LPCWSTR name,HANDLE *out)
{
    struct browser_surface *s=SHARED(i);
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!(s->texture_desc.MiscFlags&D3D11_RESOURCE_MISC_SHARED_NTHANDLE)) return DXGI_ERROR_INVALID_CALL;
    if (attributes || name) return E_NOTIMPL;
    if (!access || (access & ~(DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE))) return E_INVALIDARG;
    if (InterlockedCompareExchange(&s->exported,1,0)) return DXGI_ERROR_INVALID_CALL;
    struct gfx_request req={.command=4,.resource=s->atlas_handle,.width=access,.address=(UINT_PTR)s->atlas};
    UINT handle=GuiRequest(NULL,0xffff0101,5,&req);
    if (!handle || handle>0x7fffffff) {
        InterlockedExchange(&s->exported,0);
        return E_FAIL;
    }
    *out=(HANDLE)(UINT_PTR)handle;
    return S_OK;
}
static const IDXGIResource1Vtbl shared_resource_vtbl={
    shared_query,shared_addref,shared_release,shared_set,shared_set_interface,shared_get,shared_parent,
    shared_device,shared_legacy,shared_usage,shared_set_priority,shared_get_priority,
    shared_subresource,shared_create_handle
};
#undef SURFACE
#undef SHARED
