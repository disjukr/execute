/* Included only by the opt-in test PE; this is not a production renderer. */
static HRESULT allocate_update(software_surface *s,RECT r)
{
    software_resource_device *allocator;
    HRESULT hr=IDXGIDevice_QueryInterface(s->dev->renderer,&IID_ExecuteSoftwareResourceDevice,(void **)&allocator);
    if (FAILED(hr)) return hr;
    const D3D11_TEXTURE2D_DESC desc={.Width=r.right-r.left,.Height=r.bottom-r.top,.MipLevels=1,.ArraySize=1,
        .Format=DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,
        .BindFlags=D3D11_BIND_RENDER_TARGET};
    software_resource_texture *texture=NULL;
    hr=allocator->lpVtbl->CreateTexture2D(allocator,&desc,NULL,0,&texture);
    allocator->lpVtbl->Release(allocator);
    if (FAILED(hr)) return hr;
    hr=texture->lpVtbl->QueryInterface(texture,&IID_IDXGISurface,(void **)&s->update);
    texture->lpVtbl->Release(texture);
    if (FAILED(hr)) return hr;
    return S_OK;
}
static HRESULT read_update(software_surface *s)
{
    DXGI_MAPPED_RECT source;
    HRESULT hr=IDXGISurface_Map(s->update,&source,DXGI_MAP_READ);
    if (FAILED(hr)) return hr;
    copy_pixels(s,source.pBits,source.Pitch);
    IDXGISurface_Unmap(s->update);
    return S_OK;
}
