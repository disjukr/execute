/*
 * Private browser COM fixture following Wine 11.23 d3d11/device.c and texture.c.
 * The existing live DXGI aggregate controls device/resource IUnknown. A
 * separate immediate context holds the device only while externally retained.
 * No public D3D11 factory, feature level, or default exposure.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
static struct browser_device *d3d_device_impl(ID3D11Device *iface)
{
    return CONTAINING_RECORD(iface,struct browser_device,d3d_iface);
}
static struct fixture_context *d3d_context_impl(ID3D11DeviceContext *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_context,iface);
}
static struct browser_surface *d3d_texture_impl(ID3D11Texture2D *iface)
{
    return CONTAINING_RECORD(iface,struct browser_surface,texture_iface);
}
static const ID3D11DeviceContextVtbl *context_table(void);
static const ID3D11Texture2DVtbl d3d_texture_vtbl;
static __attribute__((noreturn)) void d3d_fixture_unsupported(void)
{
    ExitProcess(0xe001d311u);
    __builtin_unreachable();
}
#include "wine-d3d11-fixture-com.inc"

static HRESULT WINAPI d3d_context_QueryInterface(ID3D11DeviceContext *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
#ifdef EXECUTE_ATLAS_DRAW
    if (IsEqualGUID(iid,&IID_ID3D11VideoContext) || IsEqualGUID(iid,&IID_ID3D11VideoContext1)) {
        *out=&d3d_context_impl(iface)->device->video_context;
        ID3D11DeviceContext_AddRef(iface);
        return S_OK;
    }
    if (IsEqualGUID(iid,&multithread_id))
        return ID3D11Device_QueryInterface(&d3d_context_impl(iface)->device->d3d_iface,iid,out);
#endif
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_ID3D11DeviceChild) &&
        !IsEqualGUID(iid,&IID_ID3D11DeviceContext) && !IsEqualGUID(iid,&IID_ID3D11DeviceContext1) &&
        !IsEqualGUID(iid,&IID_ID3D11DeviceContext2) && !IsEqualGUID(iid,&IID_ID3D11DeviceContext3) &&
        !IsEqualGUID(iid,&IID_ID3D11DeviceContext4)) return E_NOINTERFACE;
    *out=iface;
    ID3D11DeviceContext_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI d3d_context_Release(ID3D11DeviceContext *iface)
{
    struct fixture_context *context=d3d_context_impl(iface);
    const ULONG refs=InterlockedDecrement(&context->refcount);
    if (!refs) {
        ID3DDeviceContextState *state=context->active_state;
        context->active_state=NULL;
        if (state) ID3DDeviceContextState_Release(state);
        ID3D11Device_Release(&context->device->d3d_iface);
    }
    return refs;
}
static void WINAPI d3d_context_GetDevice(ID3D11DeviceContext *iface, ID3D11Device **out)
{
    if (!out) d3d_fixture_unsupported();
    *out=&d3d_context_impl(iface)->device->d3d_iface;
    ID3D11Device_AddRef(*out);
}
static D3D11_DEVICE_CONTEXT_TYPE WINAPI d3d_context_GetType(ID3D11DeviceContext *iface)
{
    return D3D11_DEVICE_CONTEXT_IMMEDIATE;
}
static UINT WINAPI d3d_context_GetContextFlags(ID3D11DeviceContext *iface) { return 0; }
static D3D_FEATURE_LEVEL WINAPI d3d_device_GetFeatureLevel(ID3D11Device *iface)
{
    D3D_FEATURE_LEVEL level=d3d_device_impl(iface)->feature_level;
    return level?level:D3D_FEATURE_LEVEL_10_0;
}
static UINT WINAPI d3d_device_GetCreationFlags(ID3D11Device *iface)
{
    return d3d_device_impl(iface)->creation_flags;
}
static HRESULT WINAPI d3d_device_GetDeviceRemovedReason(ID3D11Device *iface)
{
    // A retained ID3D11Device is not proof that its renderer is still alive.
    wined3d_mutex_lock();
    const BOOL current=!!find_browser_device(&d3d_device_impl(iface)->iface);
    wined3d_mutex_unlock();
    if (!current) return DXGI_ERROR_DEVICE_REMOVED;
    return bridge_status(gfx_call((struct gfx_request){.command=GFX_DEVICE_STATUS}));
}
static void WINAPI d3d_device_GetImmediateContext(ID3D11Device *iface, ID3D11DeviceContext **out)
{
    if (!out) d3d_fixture_unsupported();
    *out=&d3d_device_impl(iface)->immediate.iface;
    ID3D11DeviceContext_AddRef(*out);
}
static HRESULT WINAPI d3d_texture_QueryInterface(ID3D11Texture2D *iface,REFIID iid,void **out)
{
    return IDXGISurface_QueryInterface(&d3d_texture_impl(iface)->iface,iid,out);
}
static ULONG WINAPI d3d_texture_AddRef(ID3D11Texture2D *iface)
{
    return IDXGISurface_AddRef(&d3d_texture_impl(iface)->iface);
}
static ULONG WINAPI d3d_texture_Release(ID3D11Texture2D *iface)
{
    return IDXGISurface_Release(&d3d_texture_impl(iface)->iface);
}
static void WINAPI d3d_texture_GetDevice(ID3D11Texture2D *iface,ID3D11Device **out)
{
    if (!out) d3d_fixture_unsupported();
    *out=&d3d_texture_impl(iface)->device->d3d_iface;
    ID3D11Device_AddRef(*out);
}
static void WINAPI d3d_texture_GetDesc(ID3D11Texture2D *iface,D3D11_TEXTURE2D_DESC *out)
{
    if (!out) d3d_fixture_unsupported();
    *out=d3d_texture_impl(iface)->texture_desc;
}
#define D3D_PRIVATE_METHODS(prefix,iface_type) \
static HRESULT WINAPI prefix##_SetPrivateData(iface_type *iface,REFGUID guid,UINT size,const void *data) \
{ return guid ? dxgi_set_private_data(&prefix##_impl(iface)->private_store,guid,size,data) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_SetPrivateDataInterface(iface_type *iface,REFGUID guid,const IUnknown *object) \
{ return guid ? dxgi_set_private_data_interface(&prefix##_impl(iface)->private_store,guid,object) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_GetPrivateData(iface_type *iface,REFGUID guid,UINT *size,void *data) \
{ return guid && size ? dxgi_get_private_data(&prefix##_impl(iface)->private_store,guid,size,data) : E_INVALIDARG; }
D3D_PRIVATE_METHODS(d3d_device,ID3D11Device)
D3D_PRIVATE_METHODS(d3d_context,ID3D11DeviceContext)
D3D_PRIVATE_METHODS(d3d_texture,ID3D11Texture2D)
#ifdef EXECUTE_ATLAS_DRAW
#include "video-texture.inc"
#include "video-device.inc"
#include "d3d11-volume.inc"
#endif
#include "device-state.inc"
#include "shader-view.inc"
#ifdef EXECUTE_ATLAS_DRAW
#include "atlas-states.inc"
#endif


#ifdef EXECUTE_ATLAS_DRAW
/* Open a view on the importing device. Pin the producer's allocation so
 * both devices see the same pixels even after the NT handle closes. */
static HRESULT WINAPI d3d_device_OpenSharedResource(ID3D11Device *device,HANDLE handle,REFIID iid,void **out)
{
    if (!out || !iid) return E_INVALIDARG;
    *out=NULL;
    if (!handle || (UINT_PTR)handle>UINT_MAX) return E_INVALIDARG;
    struct gfx_request req={.command=5,.resource=(UINT_PTR)handle};
    UINT id=GuiRequest(NULL,0xffff0101,5,&req);
    if (!id) return E_INVALIDARG;
    struct browser_surface *source=NULL;
    wined3d_mutex_lock();
    for (struct browser_device *p=live_browser_device;p && !source;p=p->next_device)
        for (struct browser_surface *s=p->surfaces;s;s=s->next)
            if (s->atlas_handle==id && s->atlas && s->refs && s->exported) {
                source=s;
                IDXGISurface_AddRef(&s->iface);
                break;
            }
    wined3d_mutex_unlock();
    if (!source) return E_INVALIDARG;
    struct browser_surface *s=heap_alloc(sizeof(*s));
    if (!s) {IDXGISurface_Release(&source->iface);return E_OUTOFMEMORY;}
    memset(s,0,sizeof(*s));
    s->iface.lpVtbl=&surface_vtbl;
    s->texture_iface.lpVtbl=&d3d_texture_vtbl;
    D10_INIT(s->ten,Texture2D);
    s->shared_iface.lpVtbl=&shared_resource_vtbl;
    s->refs=1;
    s->exported=1;
    s->priority=DXGI_RESOURCE_PRIORITY_NORMAL;
    s->device=d3d_device_impl(device);
    s->desc=source->desc;
    s->texture_desc=source->texture_desc;
    s->pitch=source->pitch;
    s->span=source->span;
    s->atlas=source->atlas;
    s->atlas_owner=source;
    s->video=source->video;
    s->resource=source->resource;
    wined3d_private_store_init(&s->private_store);
    ID3D11Device_AddRef(device);
    wined3d_mutex_lock();
    s->next=s->device->surfaces;
    s->device->surfaces=s;
    wined3d_mutex_unlock();
    HRESULT hr=IDXGISurface_QueryInterface(&s->iface,iid,out);
    IDXGISurface_Release(&s->iface);
    return hr;
}
static HRESULT WINAPI d3d_device_OpenSharedResource1(ID3D11Device1 *device,HANDLE handle,REFIID iid,void **out)
{ return d3d_device_OpenSharedResource((ID3D11Device *)device,handle,iid,out); }
#endif

static HRESULT WINAPI d3d_device_CreateTexture2D(ID3D11Device *iface,const D3D11_TEXTURE2D_DESC *desc,
        const D3D11_SUBRESOURCE_DATA *initial,ID3D11Texture2D **out)
{
    if (out) *out=NULL;
    IDXGISurface *surface=NULL;
    HRESULT hr;
#ifdef EXECUTE_D3D11_READBACK_FIXTURE
#ifdef EXECUTE_DXGI_RUNTIME
#ifdef EXECUTE_ATLAS_DRAW
    if (desc && d3d_device_GetFeatureLevel(iface)<D3D_FEATURE_LEVEL_11_0 &&
        (desc->Width>D3D10_REQ_TEXTURE2D_U_OR_V_DIMENSION || desc->Height>D3D10_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
         desc->ArraySize>D3D10_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION)) return E_INVALIDARG;
    if (desc && desc->Format==DXGI_FORMAT_NV12)
        return video_texture_create(iface,desc,initial,out);
    /* Keep the resource format for GetDesc and default view validation.
     * The renderer currently exposes one typed view per typeless family. */
    if (desc && !desc->MiscFlags) {
        D3D11_TEXTURE2D_DESC typed=*desc;
        if (desc->Format==DXGI_FORMAT_BC1_TYPELESS) typed.Format=DXGI_FORMAT_BC1_UNORM;
        if (desc->Format==DXGI_FORMAT_BC2_TYPELESS) typed.Format=DXGI_FORMAT_BC2_UNORM;
        if (desc->Format==DXGI_FORMAT_BC3_TYPELESS) typed.Format=DXGI_FORMAT_BC3_UNORM;
        if (desc->Format==DXGI_FORMAT_R8G8B8A8_TYPELESS) typed.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        if (desc->Format==DXGI_FORMAT_B8G8R8A8_TYPELESS) typed.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        if ((desc->BindFlags&~D3D11_BIND_SHADER_RESOURCE)==D3D11_BIND_DEPTH_STENCIL) {
            if (desc->Format==DXGI_FORMAT_R32G8X24_TYPELESS) typed.Format=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
            if (desc->Format==DXGI_FORMAT_R24G8_TYPELESS) typed.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
            if (desc->Format==DXGI_FORMAT_R32_TYPELESS) typed.Format=DXGI_FORMAT_D32_FLOAT;
            /* The backing attachment has a typed DSV format. Only the
             * typeless resource can also be bound through a depth SRV. */
            if (typed.Format!=desc->Format) typed.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        }
        if (typed.Format!=desc->Format) {
            hr=d3d_device_CreateTexture2D(iface,&typed,initial,out);
            if (hr==S_OK) {
                d3d_texture_impl(*out)->texture_desc.Format=desc->Format;
                d3d_texture_impl(*out)->texture_desc.BindFlags=desc->BindFlags;
            }
            return hr;
        }
    }
    if (desc && (desc->Format==DXGI_FORMAT_A8_UNORM || desc->Format==DXGI_FORMAT_B8G8R8X8_UNORM) &&
        !desc->MiscFlags && !initial &&
        desc->BindFlags==(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE)) {
        D3D11_TEXTURE2D_DESC storage=*desc;
        storage.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        hr=d3d_device_CreateTexture2D(iface,&storage,NULL,out);
        if (hr==S_OK) {
            struct browser_surface *s=d3d_texture_impl(*out);
            s->texture_desc.Format=s->desc.Format=desc->Format;
        }
        return hr;
    }
#endif
    if (desc && desc->MiscFlags==(D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_NTHANDLE) &&
        desc->BindFlags==(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE) &&
        desc->Usage==D3D11_USAGE_DEFAULT && !desc->CPUAccessFlags && !initial &&
        desc->MipLevels==1 && desc->ArraySize==1 && desc->SampleDesc.Count==1 && !desc->SampleDesc.Quality &&
        (desc->Format==DXGI_FORMAT_A8_UNORM || desc->Format==DXGI_FORMAT_B8G8R8A8_UNORM)) {
        if (!desc->Width || !desc->Height) return E_INVALIDARG;
        if (desc->Width>2048 || desc->Height>2048) return DXGI_ERROR_UNSUPPORTED;
        if (!out) return S_FALSE;
        void *handle;
        hr=create_atlas(&d3d_device_impl(iface)->partner,desc->Width,desc->Height,desc->Format,
                FALSE,desc->BindFlags,desc->MiscFlags,&IID_ID3D11Texture2D,&handle,(void **)out);
        if (SUCCEEDED(hr)) {
            struct browser_surface *s=d3d_texture_impl(*out);
            s->texture_desc=*desc;
            s->shared_iface.lpVtbl=&shared_resource_vtbl;
            s->priority=DXGI_RESOURCE_PRIORITY_NORMAL;
        }
        return hr;
    }
#endif
    if (desc && desc->Usage==D3D11_USAGE_STAGING)
    {
        if (!desc->Width || !desc->Height || desc->BindFlags || !desc->CPUAccessFlags || initial ||
            !desc->SampleDesc.Count || !desc->ArraySize) return E_INVALIDARG;
        UINT limit=128;
        BOOL writable=FALSE;
#ifdef EXECUTE_DXGI_RUNTIME
        limit=GRAPHICS_RENDER_TARGET_MAX_EDGE;
        writable=desc->CPUAccessFlags==D3D11_CPU_ACCESS_WRITE ||
            desc->CPUAccessFlags==(D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE);
#endif
        if (desc->Width>limit || desc->Height>limit || desc->MipLevels!=1 || desc->ArraySize!=1 ||
            (desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM && desc->Format!=DXGI_FORMAT_R8G8B8A8_UNORM && !(writable && desc->Format==DXGI_FORMAT_A8_UNORM)) ||
            desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality ||
            desc->MiscFlags || (!writable && desc->CPUAccessFlags!=D3D11_CPU_ACCESS_READ)) return DXGI_ERROR_UNSUPPORTED;
        if (!out) return S_FALSE;
        const DXGI_SURFACE_DESC native_desc={desc->Width,desc->Height,desc->Format,desc->SampleDesc};
        hr=create_surface_texture(&d3d_device_impl(iface)->iface,&native_desc,writable,FALSE,TRUE,1,1,&surface);
    }
    else
#endif
        hr=ExecuteDxgiCreateD3D11Texture2D(&d3d_device_impl(iface)->iface,desc,initial,out ? &surface : NULL);
    if (hr!=S_OK) return hr;
    struct browser_surface *impl=surface_impl(surface);
    impl->texture_desc=*desc;
    impl->texture_desc.MipLevels=texture_mip_count(desc);
    impl->texture_iface.lpVtbl=&d3d_texture_vtbl;
    D10_INIT(impl->ten,Texture2D);
#ifdef EXECUTE_DXGI_RUNTIME
    impl->shared_iface.lpVtbl=&shared_resource_vtbl;
    impl->priority=DXGI_RESOURCE_PRIORITY_NORMAL;
#endif
    *out=&impl->texture_iface; // transfer initial resource reference
    return S_OK;
}
#ifdef EXECUTE_ATLAS_DRAW
static BOOL update_buffer(ID3D11DeviceContext *,ID3D11Resource *,const D3D11_BOX *,const void *);
#endif
#ifdef EXECUTE_DXGI_RUNTIME
/* The caller owns the destination's busy flag. A full sampled upload can
 * borrow the mapped bytes directly, including row padding. Partial boxes
 * and A8 need an origin and tightly packed, four-channel GPU storage. */
static BOOL upload_texture_rows(struct browser_surface *surface,UINT index,UINT left,UINT top,
                                UINT width,UINT height,const BYTE *src,UINT row_pitch)
{
    const BOOL alpha=surface->desc.Format==DXGI_FORMAT_A8_UNORM;
    const UINT block=bc_block_size(surface->desc.Format);
    const UINT pitch=block ? ((width+3)/4)*block : width*4;
    const UINT level=index%surface->texture_desc.MipLevels;
    const UINT w=max(1,surface->desc.Width>>level),h=max(1,surface->desc.Height>>level);
    if (!width || !height || !src || row_pitch<(alpha ? width : pitch)) return FALSE;
    if (block && ((left|top)&3 || ((width&3) && left+width!=w) || ((height&3) && top+height!=h))) return FALSE;
    const UINT step=block ? 4 : 1,row_count=(height+step-1)/step;
    if (!left && !top && width==w && height==h && surface->texture_desc.BindFlags==D3D11_BIND_SHADER_RESOURCE) {
        UINT64 size=(UINT64)(row_count-1)*row_pitch+(alpha ? width : pitch);
        if (size<=(UINT64)GRAPHICS_RENDER_TARGET_MAX_EDGE*GRAPHICS_RENDER_TARGET_MAX_EDGE*4)
            return SUCCEEDED(upload_texture_level(surface,index,width,height,src,row_pitch));
    }
    /* One row at the D3D11 texture limit occupies the entire payload.
     * The region header has its own 16 bytes. */
    const UINT rows=65536/pitch;
    if (!rows) return FALSE;
    UINT *packet=heap_alloc(16+min(rows,row_count)*pitch);
    if (!packet) return FALSE;
    BOOL ok=TRUE;
    for (UINT y=0;y<row_count;y+=rows) {
        UINT n=min(rows,row_count-y);
        packet[0]=left|(index<<16); packet[1]=top+y*step; packet[2]=width; packet[3]=min(n*step,height-y*step);
        for (UINT j=0;j<n;j++) {
            const BYTE *row=src+(SIZE_T)(y+j)*row_pitch;
            UINT *dst=packet+4+j*(pitch/4);
            if (alpha) {
                for (UINT x=0;x<width;x++) dst[x]=(UINT)row[x]<<24;
            } else memcpy(dst,row,pitch);
        }
        if (gfx_call((struct gfx_request){.command=GFX_UPLOAD_REGION,.resource=surface->resource,
                     .bytes=16+n*pitch,.address=(UINT_PTR)packet})) { ok=FALSE; break; }
    }
    heap_free(packet);
    return ok;
}
#endif

static void WINAPI d3d_context_UpdateSubresource(ID3D11DeviceContext *iface,ID3D11Resource *resource,
        UINT index,const D3D11_BOX *box,const void *bytes,UINT row_pitch,UINT depth_pitch)
{
#ifdef EXECUTE_ATLAS_DRAW
    struct browser_surface *video=video_texture(resource);
    if (video) {
        if (video->device==d3d_context_impl(iface)->device && video->texture_desc.Usage==D3D11_USAGE_DEFAULT)
            video_update(video,index,box,bytes,row_pitch);
        return;
    }
    if (is_volume(resource)) {
        struct browser_surface *s=d3d_volume_impl((ID3D11Texture3D *)resource);
        if (s->device!=d3d_context_impl(iface)->device || s->volume_desc.Usage!=D3D11_USAGE_DEFAULT ||
            index>=s->volume_desc.MipLevels || InterlockedCompareExchange(&s->busy,2,0)) return;
        HRESULT hr=upload_volume(s,index,box,bytes,row_pitch,depth_pitch);
        InterlockedExchange(&s->busy,0);
        if (FAILED(hr) && hr!=E_INVALIDARG) d3d_fixture_unsupported();
        return;
    }
    if (!index && update_buffer(iface,resource,box,bytes)) return;
#endif
    if (!resource || resource->lpVtbl!=(const ID3D11ResourceVtbl *)&d3d_texture_vtbl)
        d3d_fixture_unsupported();
    struct browser_surface *surface=d3d_texture_impl((ID3D11Texture2D *)resource);
    if (surface->device!=d3d_context_impl(iface)->device ||
        index>=surface->texture_desc.MipLevels*surface->texture_desc.ArraySize) d3d_fixture_unsupported();
#ifdef EXECUTE_DXGI_RUNTIME
    if (surface->atlas) {
        UINT width=surface->desc.Width,height=surface->desc.Height;
        D3D11_BOX area=box ? *box : (D3D11_BOX){0,0,0,width,height,1};
        if (area.left>=area.right || area.top>=area.bottom || area.front>=area.back) return;
        UINT pixel=surface->desc.Format==DXGI_FORMAT_A8_UNORM ? 1 : 4;
        if (area.right>width || area.bottom>height || area.front || area.back!=1 ||
            !bytes || row_pitch<(area.right-area.left)*pixel) return;
        if (InterlockedCompareExchange(&surface->busy,2,0)) d3d_fixture_unsupported();
        for (UINT y=area.top;y<area.bottom;y++) {
            BYTE *dst=surface->atlas+(y*width+area.left)*pixel;
            memcpy(dst,(const BYTE *)bytes+(SIZE_T)(y-area.top)*row_pitch,(area.right-area.left)*pixel);
        }
        surface->uploaded=TRUE;
        InterlockedExchange(&surface->busy,0);
        return;
    }
    if (surface->resource && (surface->texture_desc.BindFlags&(D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE))) {
        const UINT level=index%surface->texture_desc.MipLevels;
        UINT width=max(1,surface->desc.Width>>level),height=max(1,surface->desc.Height>>level);
        D3D11_BOX a=box ? *box : (D3D11_BOX){0,0,0,width,height,1};
        if (a.left>=a.right || a.top>=a.bottom || a.right>width || a.bottom>height ||
            a.front || a.back!=1 || InterlockedCompareExchange(&surface->busy,2,0)) return;
        if (upload_texture_rows(surface,index,a.left,a.top,a.right-a.left,a.bottom-a.top,bytes,row_pitch))
            surface->uploaded=TRUE;
        InterlockedExchange(&surface->busy,0);
        return;
    }
#endif
    if (box) d3d_fixture_unsupported();
    const D3D11_SUBRESOURCE_DATA input={bytes,row_pitch,depth_pitch};
    if (FAILED(ExecuteDxgiUploadD3D11Texture2D(&surface->device->iface,&surface->iface,&surface->texture_desc,&input)))
        d3d_fixture_unsupported();
}
#ifdef EXECUTE_D3D11_VERTEX_FIXTURE
#include "d3d11-fixture-buffer.inc"
#endif
#ifdef EXECUTE_D3D11_RTV_FIXTURE
#include "d3d11-fixture-rtv.inc"

/* Non-I/O variants decrement outside the list lock. A concurrent final
 * Release may be waiting for this lock to unlink an already-dead surface.
 * Never resurrect that zero reference, even for an untrusted pointer. */
static BOOL retain_copy_surface_locked(struct browser_surface *surface)
{
#ifdef EXECUTE_D3D11_IO_FIXTURE
    if (surface->refs<=0 || surface->refs==MAXLONG) return FALSE;
    surface_retain_locked(surface);
    return TRUE;
#else
    LONG refs=InterlockedCompareExchange(&surface->refs,0,0);
    while (refs>0 && refs<MAXLONG)
    {
        LONG observed=InterlockedCompareExchange(&surface->refs,refs+1,refs);
        if (observed==refs) return TRUE;
        refs=observed;
    }
    return FALSE;
#endif
}

/* Copy between distinct, compatible single-subresource resources from
 * this fixture. Invalid void calls do not change either resource.
 * Look up issued COM pointers without dereferencing foreign interfaces. */
struct fixture_copy_region { UINT src_x,src_y,width,height,dst_x,dst_y; };
_Static_assert(sizeof(struct fixture_copy_region)==24,"test graphics v2 copy box");

static void d3d_context_copy(ID3D11DeviceContext *iface,ID3D11Resource *destination,
        UINT dst_x,UINT dst_y,ID3D11Resource *source,const D3D11_BOX *box,BOOL full_resource,DXGI_FORMAT resolve)
{
    if (!source || !destination || destination==source) return;
    struct browser_device *device=d3d_context_impl(iface)->device;
    struct browser_surface *src=NULL,*dst=NULL;
    wined3d_mutex_lock();
    if (!!find_browser_device(&device->iface))
        for (struct browser_surface *s=device->surfaces;s;s=s->next)
        {
            if (s->texture_iface.lpVtbl!=&d3d_texture_vtbl) continue;
            BOOL target=(s->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET) || s->readback;
            if (source==(ID3D11Resource *)&s->texture_iface &&
                (target || (full_resource && (s->texture_desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)))) src=s;
            if (destination==(ID3D11Resource *)&s->texture_iface &&
                (target || (s->texture_desc.BindFlags==D3D11_BIND_SHADER_RESOURCE &&
                            s->texture_desc.Usage==D3D11_USAGE_DEFAULT))) dst=s;
        }
    if (!src || !dst || src->desc.Format!=dst->desc.Format || (src->readback && !src->staging) ||
        dst->desc.SampleDesc.Count!=1 || (resolve ? src->desc.SampleDesc.Count!=4 ||
            resolve!=src->desc.Format || dst->texture_desc.Usage!=D3D11_USAGE_DEFAULT : src->desc.SampleDesc.Count!=1) ||
        (full_resource &&
        (src->desc.Width!=dst->desc.Width || src->desc.Height!=dst->desc.Height)) ||
        !retain_copy_surface_locked(src))
    {
        wined3d_mutex_unlock();
        return;
    }
    const BOOL retained=retain_copy_surface_locked(dst);
    wined3d_mutex_unlock();
    if (!retained)
    {
        IDXGISurface_Release(&src->iface);
        return;
    }
    struct fixture_copy_region region={0,0,src->desc.Width,src->desc.Height,dst_x,dst_y};
    if (box)
    {
        const D3D11_BOX bounds=*box;
        if (bounds.front || bounds.back!=1 || bounds.left>=bounds.right || bounds.top>=bounds.bottom ||
            bounds.right>src->desc.Width || bounds.bottom>src->desc.Height) goto done;
        region.src_x=bounds.left;
        region.src_y=bounds.top;
        region.width=bounds.right-bounds.left;
        region.height=bounds.bottom-bounds.top;
    }
    if (region.width>dst->desc.Width || region.height>dst->desc.Height ||
        dst_x>dst->desc.Width-region.width || dst_y>dst->desc.Height-region.height) goto done;
    const BOOL fills=region.width==dst->desc.Width && region.height==dst->desc.Height;
    if (!InterlockedCompareExchange(&src->busy,2,0))
    {
        if (!InterlockedCompareExchange(&dst->busy,2,0))
        {
#ifdef EXECUTE_DXGI_RUNTIME
            if (src->staging && dst->atlas) {
                UINT bpp=dst->desc.Format==DXGI_FORMAT_A8_UNORM?1:4;
                for (UINT j=0;j<region.height;j++)
                    memcpy(dst->atlas+((j+dst_y)*dst->desc.Width+dst_x)*bpp,
                        src->staging+(j+region.src_y)*src->pitch+region.src_x*bpp,region.width*bpp);
                dst->uploaded=TRUE;
            } else if (src->staging && dst->resource && !dst->readback) {
                UINT pixel=dst->desc.Format==DXGI_FORMAT_A8_UNORM ? 1 : 4;
                if (upload_texture_rows(dst,0,dst_x,dst_y,region.width,region.height,
                        src->staging+(SIZE_T)region.src_y*src->pitch+region.src_x*pixel,src->pitch))
                    dst->uploaded=TRUE;
            } else
#endif
            if (src->resource && dst->resource && src->uploaded && (dst->uploaded || fills) &&
                !gfx_call((struct gfx_request){.command=full_resource ? GFX_COPY_RESOURCE : GFX_COPY_REGION,
                    .resource=dst->resource,.width=src->resource,
                    .bytes=full_resource ? 0 : sizeof(region),
                    .address=full_resource ? 0 : (UINT64)(UINT_PTR)&region}))
                dst->uploaded=TRUE;
            InterlockedExchange(&dst->busy,0);
        }
        InterlockedExchange(&src->busy,0);
    }
done:
    IDXGISurface_Release(&dst->iface);
    IDXGISurface_Release(&src->iface);
}

static void WINAPI d3d_context_CopyResource(ID3D11DeviceContext *iface,
        ID3D11Resource *destination,ID3D11Resource *source)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (video_copy(iface,destination,0,0,0,0,source,0,NULL,TRUE)) return;
    if (copy_buffer(iface,destination,0,source,NULL,TRUE)) return;
    if (is_volume(destination) || is_volume(source)) {
        copy_volume(iface,destination,0,0,0,0,source,0,NULL,TRUE);
        return;
    }
#endif
    d3d_context_copy(iface,destination,0,0,source,NULL,TRUE,DXGI_FORMAT_UNKNOWN);
}

#ifdef EXECUTE_ATLAS_DRAW
static void WINAPI d3d_context_ResolveSubresource(ID3D11DeviceContext *iface,
        ID3D11Resource *dst,UINT dst_index,ID3D11Resource *src,UINT src_index,DXGI_FORMAT format)
{
    /* Each MS render pass resolves into a private single-sample texture.
     * Make that result visible to the destination only on this call. */
    if (!dst_index && !src_index && format!=DXGI_FORMAT_UNKNOWN)
        d3d_context_copy(iface,dst,0,0,src,NULL,TRUE,format);
}
#endif

static void WINAPI d3d_context_CopySubresourceRegion(ID3D11DeviceContext *iface,
        ID3D11Resource *destination,UINT dst_subresource,UINT dst_x,UINT dst_y,UINT dst_z,
        ID3D11Resource *source,UINT src_subresource,const D3D11_BOX *box)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (video_copy(iface,destination,dst_subresource,dst_x,dst_y,dst_z,source,src_subresource,box,FALSE)) return;
    if (!dst_subresource && !src_subresource && !dst_y && !dst_z &&
        copy_buffer(iface,destination,dst_x,source,box,FALSE)) return;
    if (is_volume(destination) || is_volume(source)) {
        copy_volume(iface,destination,dst_subresource,dst_x,dst_y,dst_z,source,src_subresource,box,FALSE);
        return;
    }
#endif
    if (dst_subresource || src_subresource || dst_z) return;
    d3d_context_copy(iface,destination,dst_x,dst_y,source,box,FALSE,DXGI_FORMAT_UNKNOWN);
}

#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_DRAW_FIXTURE)
static void WINAPI d3d_context_UpdateSubresource1(ID3D11DeviceContext4 *iface,ID3D11Resource *dst,
        UINT index,const D3D11_BOX *box,const void *data,UINT pitch,UINT depth,UINT flags)
{
    if (flags & ~(D3D11_COPY_DISCARD|D3D11_COPY_NO_OVERWRITE)) return;
    d3d_context_UpdateSubresource((ID3D11DeviceContext *)iface,dst,index,box,data,pitch,depth);
}
static void WINAPI d3d_context_CopySubresourceRegion1(ID3D11DeviceContext4 *iface,ID3D11Resource *dst,
        UINT index,UINT x,UINT y,UINT z,ID3D11Resource *src,UINT src_index,const D3D11_BOX *box,UINT flags)
{
    if (flags & ~(D3D11_COPY_DISCARD|D3D11_COPY_NO_OVERWRITE)) return;
    d3d_context_CopySubresourceRegion((ID3D11DeviceContext *)iface,dst,index,x,y,z,src,src_index,box);
}
#endif

#ifdef EXECUTE_D3D11_READBACK_FIXTURE
/* Only CPU-accessible textures issued by this context's device. The guest
 * pointer is valid until Unmap or final COM Release. */
static struct browser_surface *retain_cpu_texture(ID3D11DeviceContext *iface,
        ID3D11Resource *resource)
{
    struct browser_device *device=d3d_context_impl(iface)->device;
    struct browser_surface *result=NULL;
    wined3d_mutex_lock();
    if (!!find_browser_device(&device->iface))
        for (struct browser_surface *s=device->surfaces;s;s=s->next)
            if ((s->readback || (s->staging && s->texture_desc.Usage==D3D11_USAGE_DYNAMIC)) &&
                resource==(ID3D11Resource *)&s->texture_iface &&
                s->texture_iface.lpVtbl==&d3d_texture_vtbl)
            {
                if (retain_copy_surface_locked(s)) result=s;
                break;
            }
    wined3d_mutex_unlock();
    return result;
}
static HRESULT WINAPI d3d_context_Map(ID3D11DeviceContext *iface,ID3D11Resource *resource,
        UINT index,D3D11_MAP mode,UINT flags,D3D11_MAPPED_SUBRESOURCE *mapped)
{
    if (!mapped) return E_INVALIDARG;
    *mapped=(D3D11_MAPPED_SUBRESOURCE){0};
#ifdef EXECUTE_ATLAS_DRAW
    struct browser_surface *v=video_texture(resource);
    if (v) return video_map(iface,v,index,mode,flags,mapped);
    if (is_volume(resource))
        return map_volume(iface,d3d_volume_impl((ID3D11Texture3D *)resource),index,mode,flags,mapped);
    if (resource && resource->lpVtbl==(const ID3D11ResourceVtbl *)&d3d_buffer_vtbl) {
        if (index || (flags&~D3D11_MAP_FLAG_DO_NOT_WAIT)) return E_INVALIDARG;
        return map_vertices(iface,resource,mode,mapped);
    }
    if (!index && !flags && mode==D3D11_MAP_WRITE_DISCARD) {
        HRESULT hr=E_INVALIDARG;
        struct browser_surface *s=retain_cpu_texture(iface,resource);
        if (!s) return E_INVALIDARG;
        if (s->texture_desc.Usage==D3D11_USAGE_DYNAMIC) {
            /* Unmap snapshots the upload before releasing busy. The next
             * DISCARD can reuse this allocation even with GPU work pending. */
            if (InterlockedCompareExchange(&s->busy,1,0)) hr=DXGI_ERROR_INVALID_CALL;
            else {
                *mapped=(D3D11_MAPPED_SUBRESOURCE){s->staging,s->pitch,s->pitch*s->desc.Height};
                hr=S_OK;
            }
        }
        IDXGISurface_Release(&s->iface);
        return hr;
    }
#endif
    if (index || (mode!=D3D11_MAP_READ && mode!=D3D11_MAP_WRITE && mode!=D3D11_MAP_READ_WRITE)) return E_INVALIDARG;
    if (flags) return DXGI_ERROR_UNSUPPORTED;
    struct browser_surface *s=retain_cpu_texture(iface,resource);
    if (!s) return E_INVALIDARG;
    if (!s->readback || (!s->staging && mode!=D3D11_MAP_READ) ||
        (mode!=D3D11_MAP_WRITE && !(s->texture_desc.CPUAccessFlags&D3D11_CPU_ACCESS_READ))) {
        IDXGISurface_Release(&s->iface);
        return E_INVALIDARG;
    }
    HRESULT hr=DXGI_ERROR_INVALID_CALL;
    if (!InterlockedCompareExchange(&s->busy,2,0))
    {
        if (s->staging) {
            *mapped=(D3D11_MAPPED_SUBRESOURCE){s->staging,s->pitch,s->pitch*s->desc.Height};
            InterlockedExchange(&s->busy,4);
            hr=S_OK;
        } else if (s->uploaded)
        {
            const UINT pitch=s->desc.Width*4;
            const UINT size=pitch*s->desc.Height;
            BYTE *bytes=heap_alloc(size);
            hr=bytes ? bridge_status(gfx_call((struct gfx_request){.command=GFX_READBACK,
                    .resource=s->resource,.bytes=size,.address=(UINT64)(UINT_PTR)bytes})) : E_OUTOFMEMORY;
            if (SUCCEEDED(hr)) hr=bridge_status(gfx_call((struct gfx_request){.command=GFX_DEVICE_STATUS}));
            if (SUCCEEDED(hr))
            {
                s->readback_pixels=bytes;
                *mapped=(D3D11_MAPPED_SUBRESOURCE){bytes,pitch,size};
                InterlockedExchange(&s->busy,4);
            }
            else heap_free(bytes);
        }
        if (FAILED(hr)) InterlockedExchange(&s->busy,0);
    }
    IDXGISurface_Release(&s->iface);
    return hr;
}
static void WINAPI d3d_context_Unmap(ID3D11DeviceContext *iface,ID3D11Resource *resource,UINT index)
{
#ifdef EXECUTE_ATLAS_DRAW
    struct browser_surface *v=video_texture(resource);
    if (v) {
        if (v->device==d3d_context_impl(iface)->device && index<v->texture_desc.ArraySize)
            InterlockedExchange(&v->video->slice[index].mapped,0);
        return;
    }
    if (is_volume(resource)) {
        unmap_volume(iface,d3d_volume_impl((ID3D11Texture3D *)resource),index);
        return;
    }
    if (!index && unmap_vertices(iface,resource)) return;
#endif
    struct browser_surface *s=index ? NULL : retain_cpu_texture(iface,resource);
    if (!s) return;
    if (s->texture_desc.Usage==D3D11_USAGE_DYNAMIC) surface_unmap(&s->iface);
    else if (InterlockedCompareExchange(&s->busy,2,4)==4)
    {
        heap_free(s->readback_pixels);
        s->readback_pixels=NULL;
        InterlockedExchange(&s->busy,0);
    }
    IDXGISurface_Release(&s->iface);
}
#endif
#endif
#ifdef EXECUTE_D3D11_SHADER_FIXTURE
#include "d3d11-fixture-shader.inc"
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
#include "d3d11-fixture-bindings.inc"
#endif
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
#include "d3d11-fixture-io.inc"
#endif
#ifdef EXECUTE_D3D11_DRAW_FIXTURE
#include "d3d11-fixture-draw.inc"
#endif
#if defined(EXECUTE_D3D11_BINDING_FIXTURE) || defined(EXECUTE_D3D11_IO_FIXTURE)
static void WINAPI d3d_context_ClearState(ID3D11DeviceContext *iface)
{
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    clear_bound_shaders(d3d_context_impl(iface));
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
    clear_bound_io(d3d_context_impl(iface));
#endif
}
#endif
#ifdef EXECUTE_ATLAS_DRAW
#include "d3d10-children.inc"
#include "d3d10-device.inc"
#endif
#undef D3D_PRIVATE_METHODS
#include "d3d11-fixture-vtables.inc"

static const ID3D11DeviceContextVtbl *context_table(void) {return &d3d_context_extended.base;}
static void d3d_fixture_initialize(struct browser_device *device)
{
    device->immediate.iface.lpVtbl=context_table();
    device->immediate.device=device;
#ifdef EXECUTE_ATLAS_DRAW
    d3d_context_OMSetBlendState(&device->immediate.iface,NULL,NULL,UINT_MAX);
#endif
    wined3d_private_store_init(&device->immediate.private_store);
    device->d3d_iface.lpVtbl=&d3d_device_extended.base;
#ifdef EXECUTE_ATLAS_DRAW
    device->ten.lpVtbl=&d10_vtbl;
    device->video_device.lpVtbl=&video_device_vtbl;
    device->video_context.lpVtbl=&video_context_vtbl;
#endif
}

HRESULT WINAPI ExecuteDxgiCreateD3D11FixtureDevice(IDXGIAdapter1 *adapter,ID3D11Device **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    IDXGIDevice *owner;
    HRESULT hr=create_browser_device(adapter,&owner,TRUE);
    if (FAILED(hr)) return hr;
    // Transfer the one initial ref. The QI set is already immutable.
    *out=&device_impl(owner)->d3d_iface;
    return S_OK;
}

#ifdef EXECUTE_DXGI_RUNTIME
HRESULT WINAPI ExecuteDxgiCreateBrowserDevice(IDXGIAdapter1 *adapter,UINT flags,D3D_FEATURE_LEVEL level,ID3D11Device **out)
{
    HRESULT hr=ExecuteDxgiCreateD3D11FixtureDevice(adapter,out);
    if (SUCCEEDED(hr)) {
        d3d_device_impl(*out)->creation_flags=flags;
        d3d_device_impl(*out)->feature_level=level;
    }
    return hr;
}
#endif
