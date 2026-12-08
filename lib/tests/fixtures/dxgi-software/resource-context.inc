static struct device *context_owner(software_resource_context *self)
{
    return CONTAINING_RECORD(self,struct device,context);
}
static ULONG WINAPI context_retain(software_resource_context *self)
{
    return device_retain(&context_owner(self)->iface);
}
static ULONG WINAPI context_release(software_resource_context *self)
{
    return device_release(&context_owner(self)->iface);
}
static HRESULT WINAPI context_query(software_resource_context *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!same_iid(iid,&IID_IUnknown) && !same_iid(iid,&IID_ExecuteSoftwareResourceContext))
        return E_NOINTERFACE;
    *out=self;
    context_retain(self);
    return S_OK;
}
static HRESULT WINAPI context_device(software_resource_context *self,software_resource_device **out)
{
    return device_query(&context_owner(self)->iface,&IID_ExecuteSoftwareResourceDevice,(void **)out);
}
static struct texture *context_resource(software_resource_context *self,software_resource_texture *resource)
{
    if (!resource || resource->lpVtbl!=&resource_texture_vtable) return NULL;
    struct texture *s=owned_resource(resource);
    return s->device==&context_owner(self)->iface ? s : NULL;
}
static HRESULT WINAPI context_update(software_resource_context *self,software_resource_texture *dst,
                                       const RECT *rect,const D3D11_SUBRESOURCE_DATA *data,SIZE_T size)
{
    struct texture *target=context_resource(self,dst);
    if (!target || !data) return E_INVALIDARG;
    if (!target->render_target) return DXGI_ERROR_UNSUPPORTED;
    return upload_software_texture(&target->iface,rect,data->pSysMem,size,data->SysMemPitch);
}
static HRESULT WINAPI context_copy(software_resource_context *self,software_resource_texture *dst,UINT x,UINT y,
                                     software_resource_texture *src,const RECT *rect)
{
    struct texture *target=context_resource(self,dst), *source=context_resource(self,src);
    if (!target || !source || source==target) return E_INVALIDARG;
    if (source->desc.Format!=target->desc.Format) return DXGI_ERROR_UNSUPPORTED;
    if (target->mapped || source->mapped) return DXGI_ERROR_INVALID_CALL;
    const RECT r=rect ? *rect : (RECT){0,0,source->desc.Width,source->desc.Height};
    if (r.left<0 || r.top<0 || r.right<=r.left || r.bottom<=r.top ||
        (UINT)r.right>source->desc.Width || (UINT)r.bottom>source->desc.Height)
        return E_INVALIDARG;
    const UINT width=r.right-r.left, height=r.bottom-r.top;
    if (x>target->desc.Width || width>target->desc.Width-x ||
        y>target->desc.Height || height>target->desc.Height-y) return E_INVALIDARG;
    copy_pixel_rows(target->pixels+y*target->pitch+x*4,target->pitch,
                    source->pixels+r.top*source->pitch+r.left*4,source->pitch,width*4,height);
    return S_OK;
}
static HRESULT WINAPI context_readback(software_resource_context *self,software_resource_texture *src,
                                         void *pixels,SIZE_T size,UINT pitch)
{
    struct texture *source=context_resource(self,src);
    if (!source) return E_INVALIDARG;
    if (source->render_target) return DXGI_ERROR_UNSUPPORTED;
    return snapshot_software_texture(&source->iface,pixels,size,pitch);
}
static const struct software_resource_context_vtable resource_context_vtable={
    context_query,context_retain,context_release,context_device,context_update,context_copy,context_readback
};
