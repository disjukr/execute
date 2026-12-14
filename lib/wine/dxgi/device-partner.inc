/* SPDX-License-Identifier: LGPL-2.1-or-later
 * DirectComposition's ID3D11PartnerDevice guard rectangle protocol. */
static const GUID partner_id={0x26c5dc23,0xe49c,0x4b0a,{0x8f,0x79,0xe7,0xb1,0xac,0x80,0x4d,0x32}};
static HRESULT WINAPI begin_guards(IUnknown *iface)
{
    InterlockedIncrement(&OWNER(partner)->guards);
    return S_OK;
}
static void WINAPI end_guards(IUnknown *iface) { InterlockedDecrement(&OWNER(partner)->guards); }
static HRESULT WINAPI guard_texture(IUnknown *iface,const D3D11_TEXTURE2D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *data,ID3D11Texture2D **out)
{
    if (!OWNER(partner)->guards) return DXGI_ERROR_INVALID_CALL;
    return ID3D11Device_CreateTexture2D(&OWNER(partner)->d3d_iface,desc,data,out);
}
static struct browser_surface *guard_owner(IUnknown *iface,ID3D11Texture2D *texture)
{
    struct browser_surface *s;
    for (s=OWNER(partner)->surfaces;s;s=s->next)
        if (&s->texture_iface==texture) return s;
    return NULL;
}
static void WINAPI set_guard(IUnknown *iface,ID3D11Texture2D *texture,RECT rect)
{
    wined3d_mutex_lock();
    struct browser_surface *s=guard_owner(iface,texture);
    if (s) { s->guard=rect; s->guarded=TRUE; }
    wined3d_mutex_unlock();
}
static void WINAPI empty_guard(IUnknown *iface,ID3D11Texture2D *texture)
{ set_guard(iface,texture,(RECT){0}); }
static void WINAPI reset_guard(IUnknown *iface,ID3D11Texture2D *texture)
{
    wined3d_mutex_lock();
    struct browser_surface *s=guard_owner(iface,texture);
    if (s) s->guarded=FALSE;
    wined3d_mutex_unlock();
}
static HRESULT WINAPI partner_unsupported(IUnknown *iface,...) {return DXGI_ERROR_UNSUPPORTED;}
static UINT WINAPI partner_caps(IUnknown *iface) {return 0;}
static HRESULT allocate_atlas(IUnknown *iface,UINT w,UINT h,DXGI_FORMAT format,BOOL stereo,
        REFIID iid,void **handle,void **texture)
{
    if (!texture) return E_INVALIDARG;
    *texture=NULL;
    if (handle) *handle=NULL;
    if (stereo || !w || !h || w>2048 || h>2048 ||
        (format!=DXGI_FORMAT_B8G8R8A8_UNORM && format!=DXGI_FORMAT_R8G8B8A8_UNORM && format!=DXGI_FORMAT_A8_UNORM))
        return DXGI_ERROR_UNSUPPORTED;
    D3D11_TEXTURE2D_DESC desc={w,h,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET,0,0};
    ID3D11Texture2D *tex=NULL;
    HRESULT hr=ID3D11Device_CreateTexture2D(&OWNER(partner)->d3d_iface,&desc,NULL,&tex);
    if (FAILED(hr)) return hr;
    struct browser_surface *s=CONTAINING_RECORD(tex,struct browser_surface,texture_iface);
    s->desc.Format=s->texture_desc.Format=format;
    UINT bytes=w*h*(format==DXGI_FORMAT_A8_UNORM?1:4);
    s->atlas=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);
    if (!s->atlas) hr=E_OUTOFMEMORY;
    else if (!handle) hr=ID3D11Texture2D_QueryInterface(tex,iid,texture);
    else {
        struct gfx_request req={.command=1,.width=w,.height=h,.pitch=format,.address=(UINT_PTR)s->atlas};
        s->atlas_handle=GuiRequest(NULL,0xffff0101,5,&req);
        if (!s->atlas_handle || s->atlas_handle>0x7fffffff) hr=E_FAIL;
        else if (SUCCEEDED(hr=ID3D11Texture2D_QueryInterface(tex,iid,texture)))
            *handle=(void *)(UINT_PTR)s->atlas_handle;
    }
    ID3D11Texture2D_Release(tex);
    return hr;
}
static HRESULT WINAPI create_atlas(IUnknown *iface,UINT w,UINT h,DXGI_FORMAT format,BOOL stereo,
        UINT bind,UINT flags,REFIID iid,void **handle,void **texture)
{
    if (!handle) return E_INVALIDARG;
    return allocate_atlas(iface,w,h,format,stereo,iid,handle,texture);
}
/* Private surfaces never leave the rendering device. Do not occupy a slot
 * in the process's shared atlas table for each glyph or image. */
HRESULT WINAPI ExecuteDxgiCreateLocalAtlas(IDXGIDevice *device,UINT w,UINT h,DXGI_FORMAT format,IDXGISurface **out)
{
    IUnknown *partner;
    HRESULT hr=IDXGIDevice_QueryInterface(device,&partner_id,(void **)&partner);
    if (FAILED(hr)) return hr;
    hr=allocate_atlas(partner,w,h,format,FALSE,&IID_IDXGISurface,NULL,(void **)out);
    IUnknown_Release(partner);
    return hr;
}
static HRESULT WINAPI present_atlases(IUnknown *iface,HANDLE token,IUnknown *const *buffers,UINT count)
{
    if (!token || !count || !buffers) return E_INVALIDARG;
    struct gfx_request req={.command=3,.resource=(UINT)(UINT_PTR)token};
    return bridge_status(GuiRequest(NULL,0xffff0101,5,&req));
}
static void WINAPI get_guard(IUnknown *iface,ID3D11Texture2D *tex,BOOL *enabled,RECT *r)
{
    wined3d_mutex_lock();
    struct browser_surface *s=guard_owner(iface,tex);
    if (enabled) *enabled=s && s->guarded;
    if (r) *r=s?s->guard:(RECT){0};
    wined3d_mutex_unlock();
}
static const struct {
    IUnknownVtbl base;
    __typeof__(&begin_guards) begin;
    __typeof__(&end_guards) end;
    __typeof__(&guard_texture) create;
    __typeof__(&set_guard) set;
    __typeof__(&empty_guard) empty;
    __typeof__(&reset_guard) reset;
    __typeof__(&partner_unsupported) offer,reclaim;
    __typeof__(&partner_caps) caps;
    __typeof__(&create_atlas) create_atlas;
    __typeof__(&present_atlases) present;
    __typeof__(&get_guard) get;
} partner_table={{partner_query,partner_add,partner_release},begin_guards,end_guards,guard_texture,set_guard,empty_guard,reset_guard,
    partner_unsupported,partner_unsupported,partner_caps,create_atlas,present_atlases,get_guard};
