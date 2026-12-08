/* The private interfaces are implemented by the same controlling objects,
 * not by stand-in devices, borrowed views or unowned wrapper pointers. */
static IDXGIDevice *device_dxgi(software_resource_device *self)
{
    return &CONTAINING_RECORD(self,struct device,resource)->iface;
}
static struct texture *owned_resource(software_resource_texture *self)
{
    return CONTAINING_RECORD(self,struct texture,resource);
}
static HRESULT WINAPI resource_device_query(software_resource_device *self,REFIID iid,void **out)
{
    return device_query(device_dxgi(self),iid,out);
}
static ULONG WINAPI resource_device_retain(software_resource_device *self)
{
    return device_retain(device_dxgi(self));
}
static ULONG WINAPI resource_device_release(software_resource_device *self)
{
    return device_release(device_dxgi(self));
}
static HRESULT WINAPI resource_device_create(software_resource_device *self,const D3D11_TEXTURE2D_DESC *desc,
                                               const D3D11_SUBRESOURCE_DATA *initial,SIZE_T size,
                                               software_resource_texture **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!desc || !desc->Width || !desc->Height || (!initial && size)) return E_INVALIDARG;
    if (desc->MipLevels!=1 || desc->ArraySize!=1 || desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality || desc->MiscFlags)
        return DXGI_ERROR_UNSUPPORTED;
    const BOOL render=desc->Usage==D3D11_USAGE_DEFAULT && desc->BindFlags==D3D11_BIND_RENDER_TARGET &&
                      !desc->CPUAccessFlags;
    const BOOL staging=desc->Usage==D3D11_USAGE_STAGING && !desc->BindFlags &&
                       desc->CPUAccessFlags==D3D11_CPU_ACCESS_READ;
    if (!render && !staging) return DXGI_ERROR_UNSUPPORTED;
    IDXGISurface *surface;
    HRESULT hr=create_texture(device_dxgi(self),desc->Width,desc->Height,render,&surface);
    if (FAILED(hr)) return hr;
    ((struct texture *)surface)->typed=TRUE;
    if (initial) hr=upload_software_texture(surface,NULL,initial->pSysMem,size,initial->SysMemPitch);
    if (SUCCEEDED(hr))
        hr=IDXGISurface_QueryInterface(surface,&IID_ExecuteSoftwareResourceTexture,(void **)out);
    IDXGISurface_Release(surface);
    return hr;
}
static HRESULT WINAPI resource_device_clear(software_resource_device *self,software_resource_texture *resource,
                                              const FLOAT rgba[4])
{
    if (!resource || resource->lpVtbl!=&resource_texture_vtable || !rgba) return E_INVALIDARG;
    struct texture *s=owned_resource(resource);
    IDXGIDevice *device=device_dxgi(self);
    software_texture_view *view;
    HRESULT hr=create_software_texture_view(device,&s->iface,s->desc.Format,&view);
    if (FAILED(hr)) return hr;
    hr=clear_software_texture_view(device,view,rgba);
    release_software_texture_view(view);
    return hr;
}
static HRESULT WINAPI resource_texture_query(software_resource_texture *self,REFIID iid,void **out)
{
    return texture_query(&owned_resource(self)->iface,iid,out);
}
static ULONG WINAPI resource_texture_retain(software_resource_texture *self)
{
    return texture_retain(&owned_resource(self)->iface);
}
static ULONG WINAPI resource_texture_release(software_resource_texture *self)
{
    return texture_release(&owned_resource(self)->iface);
}
static HRESULT WINAPI resource_texture_device(software_resource_texture *self,software_resource_device **out)
{
    return IDXGIDevice_QueryInterface(owned_resource(self)->device,&IID_ExecuteSoftwareResourceDevice,(void **)out);
}
static HRESULT WINAPI resource_texture_desc(software_resource_texture *self,D3D11_TEXTURE2D_DESC *out)
{
    if (!out) return E_POINTER;
    const struct texture *texture=owned_resource(self);
    const DXGI_SURFACE_DESC *desc=&texture->desc;
    const BOOL render=texture->render_target;
    *out=(D3D11_TEXTURE2D_DESC){.Width=desc->Width,.Height=desc->Height,.MipLevels=1,.ArraySize=1,
        .Format=desc->Format,.SampleDesc=desc->SampleDesc,.Usage=render ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING,
        .BindFlags=render ? D3D11_BIND_RENDER_TARGET : 0,.CPUAccessFlags=render ? 0 : D3D11_CPU_ACCESS_READ};
    return S_OK;
}
static HRESULT WINAPI resource_device_context(software_resource_device *self,software_resource_context **out)
{
    if (!out) return E_POINTER;
    struct device *d=CONTAINING_RECORD(self,struct device,resource);
    device_retain(&d->iface);
    *out=&d->context;
    return S_OK;
}
static const struct software_resource_device_vtable resource_device_vtable={
    resource_device_query,resource_device_retain,resource_device_release,resource_device_create,resource_device_clear,
    resource_device_context
};
static const struct software_resource_texture_vtable resource_texture_vtable={
    resource_texture_query,resource_texture_retain,resource_texture_release,resource_texture_device,resource_texture_desc
};
