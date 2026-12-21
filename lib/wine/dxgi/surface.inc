/*
 * Opt-in browser-backed IDXGIDevice / IDXGISurface staging.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Included by the isolated Wine DXGI port, not the default runtime. This
 * does not enable the optional COM fixture, a feature level or a swapchain by itself.
 */
unsigned GuiRequest(HWND owner,unsigned op,unsigned version,const void *request);
enum gfx_cmd { GFX_OPEN=1,GFX_ALLOCATE,GFX_UPLOAD,GFX_DESTROY,GFX_PRESENT,GFX_CLOSE,GFX_FREEZE,GFX_DROP_SNAPSHOT,
    GFX_ALLOCATE_TARGET,GFX_CLEAR_TARGET,GFX_DEVICE_STATUS,GFX_ALLOCATE_VERTEX_BUFFER,
    GFX_CREATE_SHADER,GFX_CREATE_LAYOUT,GFX_VALIDATE_BOUND_SHADERS,GFX_DRAW_TRIANGLE,GFX_COPY_RESOURCE,GFX_COPY_REGION,GFX_ALLOCATE_READBACK,GFX_READBACK,GFX_WAIT=24,GFX_UPLOAD_REGION=25,GFX_DRAW_TEXTURE=26,
    GFX_ALLOCATE_DEPTH,GFX_CLEAR_DEPTH,GFX_DRAW_GEOMETRY,GFX_DRAW_INDEXED,GFX_DRAW_INLINE,
    GFX_ALLOCATE_VOLUME,GFX_UPLOAD_VOLUME,GFX_COPY_VOLUME,GFX_GENERATE_VOLUME_MIPS,GFX_QUERY };
struct gfx_request { UINT command,resource,width,height,pitch,bytes; UINT64 address; };
_Static_assert(sizeof(struct gfx_request)==32 && offsetof(struct gfx_request,address)==24,"test graphics v2");
static unsigned gfx_call(struct gfx_request req)
{
    return GuiRequest(NULL,0xffff0101,2,&req);
}
static HRESULT bridge_status(UINT status)
{
    if (!status) return S_OK;
    switch (status)
    {
        case 0xc00000bb: return DXGI_ERROR_UNSUPPORTED;
        case 0xc000000d: return DXGI_ERROR_INVALID_CALL;
        case 0xc0000008: return DXGI_ERROR_DEVICE_REMOVED;
        case 0xc0000017: return E_OUTOFMEMORY;
        default: return E_FAIL;
    }
}

struct browser_surface;
#ifdef EXECUTE_D3D11_COM_FIXTURE
struct browser_device;
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
struct fixture_shader_child;
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
struct fixture_buffer;
struct fixture_target;
#endif
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_DRAW_FIXTURE)
#define EXECUTE_ATLAS_DRAW
#include <dxva.h>
#include "../video-codec.h"
struct video_planes;
static void video_free_planes(struct video_planes *);
enum shader_stage { STAGE_VS, STAGE_PS, STAGE_GS, STAGE_HS, STAGE_DS, STAGE_CS, STAGE_COUNT };
#endif
#include "d3d10-interfaces.inc"
#ifdef EXECUTE_ATLAS_DRAW
#define VERTEX_SLOTS D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT
#else
#define VERTEX_SLOTS 1
#endif
struct vertex_binding {
    struct fixture_buffer *buffer;
    UINT stride,offset;
};
struct fixture_context {
    ID3D11DeviceContext iface;
    struct browser_device *device;
    struct wined3d_private_store private_store;
    LONG refcount;
    ID3DDeviceContextState *active_state;
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    struct fixture_shader_child *bound_shaders[3];
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
    struct vertex_binding vertices[VERTEX_SLOTS];
    struct fixture_target *bound_target;
    D3D11_PRIMITIVE_TOPOLOGY topology;
#ifdef EXECUTE_D3D11_DRAW_FIXTURE
    D3D11_VIEWPORT viewport;
    BOOL has_viewport;
#ifdef EXECUTE_ATLAS_DRAW
    struct fixture_buffer *index,*constants[STAGE_COUNT][D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT];
    struct fixture_buffer *stream_output[D3D11_SO_BUFFER_SLOT_COUNT];
    UINT stream_offset[D3D11_SO_BUFFER_SLOT_COUNT];
    UINT index_offset,sample_mask;
    DXGI_FORMAT index_format;
    D3D11_RENDER_TARGET_BLEND_DESC blend;
    FLOAT blend_factor[4];
    struct blend *blend_object;
    struct raster *raster_object;
    struct depth *depth_object;
    struct sampler *samplers[STAGE_COUNT][D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
    struct shader_view *resources[STAGE_COUNT][D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
    struct browser_surface *sampled,*mask,*compositor_target;
    BOOL linear_mask;
    RECT compositor_clip;
    D3D11_RECT scissor;
    BOOL scissoring,has_scissor,point_clamp;
    UINT stencil_ref;
    struct fixture_target *bound_depth;
    D3D11_DEPTH_STENCIL_DESC depth_state;
    D3D11_RASTERIZER_DESC raster_state;
#endif
#endif
#endif
};
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
static void clear_bound_shaders(struct fixture_context *);
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
static void clear_bound_io(struct fixture_context *);
#endif
#endif
struct browser_device {
    IDXGIDevice iface;
    struct browser_device *next_device;
#ifdef EXECUTE_D3D11_COM_FIXTURE
    ID3D11Device d3d_iface;
#ifdef EXECUTE_ATLAS_DRAW
    ID3D10Device ten;
#endif
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    IUnknown xaml,threading,partner;
#ifdef EXECUTE_ATLAS_DRAW
    ID3D11VideoDevice1 video_device;
    ID3D11VideoContext1 video_context;
    LONG video_profiles;
#endif
    LONG guards;
    LONG priority,protected,latency;
#endif
    DWORD removal_cookies[16];
    UINT creation_flags;
    D3D_FEATURE_LEVEL feature_level;
    struct fixture_context immediate;
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
    struct fixture_shader_child *shader_children;
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
    struct fixture_buffer *vertex_buffers;
    struct fixture_target *target_views;
    UINT64 view_generation;
#endif
#endif
    LONG refs;
    IDXGIAdapter1 *adapter;
    struct browser_surface *surfaces;
    struct wined3d_private_store private_store;
};
struct browser_surface {
    IDXGISurface iface;
#ifdef EXECUTE_D3D11_COM_FIXTURE
    ID3D11Texture2D texture_iface;
#ifdef EXECUTE_ATLAS_DRAW
    ID3D10Texture2D ten;
    ID3D11Texture3D volume_iface;
    D3D11_TEXTURE3D_DESC volume_desc;
    UINT volume_map;
    D3D11_MAP volume_mode;
    struct video_planes *video;
#endif
#ifdef EXECUTE_DXGI_RUNTIME
    RECT guard;
    BOOL guarded;
    IDXGIResource1 shared_iface;
    LONG exported;
    UINT priority;
    UINT atlas_handle;
    struct browser_surface *atlas_owner;
    BYTE *atlas;
    BYTE *scratch;
#endif
    D3D11_TEXTURE2D_DESC texture_desc;
#endif
    LONG refs;
#ifdef EXECUTE_D3D11_IO_FIXTURE
    UINT pins;
#endif
    struct browser_device *device;
    struct browser_surface *next;
    struct wined3d_private_store private_store;
    DXGI_SURFACE_DESC desc;
    UINT resource,pitch,span;
    BYTE *staging;
    LONG busy;
    BOOL uploaded,readback;
    BYTE *readback_pixels;
};
/* Independent D3D devices share one process-owned browser queue. Resource
 * and context validation still use the individual issuing COM object. */
static struct browser_device *live_browser_device;
static UINT queue_users;
static struct browser_device *find_browser_device(IDXGIDevice *iface)
{
    for (struct browser_device *p=live_browser_device;p;p=p->next_device)
        if (&p->iface==iface) return p;
    return NULL;
}
#ifdef EXECUTE_D3D11_COM_FIXTURE
static void d3d_fixture_initialize(struct browser_device *);
#endif
static struct browser_device *device_impl(IDXGIDevice *iface)
{
    return CONTAINING_RECORD(iface,struct browser_device,iface);
}
static struct browser_surface *surface_impl(IDXGISurface *iface)
{
    return CONTAINING_RECORD(iface,struct browser_surface,iface);
}

#define PRIVATE_DATA_METHODS(prefix,iface_type) \
static HRESULT WINAPI prefix##_set(iface_type *iface,REFGUID guid,UINT size,const void *data) \
{ return guid ? dxgi_set_private_data(&prefix##_impl(iface)->private_store,guid,size,data) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_set_interface(iface_type *iface,REFGUID guid,const IUnknown *object) \
{ return guid ? dxgi_set_private_data_interface(&prefix##_impl(iface)->private_store,guid,object) : E_INVALIDARG; } \
static HRESULT WINAPI prefix##_get(iface_type *iface,REFGUID guid,UINT *size,void *data) \
{ return guid ? dxgi_get_private_data(&prefix##_impl(iface)->private_store,guid,size,data) : E_INVALIDARG; }
PRIVATE_DATA_METHODS(device,IDXGIDevice)
PRIVATE_DATA_METHODS(surface,IDXGISurface)
#undef PRIVATE_DATA_METHODS

static ULONG WINAPI device_addref(IDXGIDevice *iface) { return InterlockedIncrement(&device_impl(iface)->refs); }
static ULONG WINAPI device_release(IDXGIDevice *iface)
{
    struct browser_device *device=device_impl(iface);
    ULONG refs=InterlockedDecrement(&device->refs);
    if (!refs)
    {
        wined3d_mutex_lock();
        struct browser_device **entry=&live_browser_device;
        while (*entry && *entry!=device) entry=&(*entry)->next_device;
        if (*entry) *entry=device->next_device;
        wined3d_mutex_unlock();
#ifdef EXECUTE_D3D11_BINDING_FIXTURE
        if (device->d3d_iface.lpVtbl) clear_bound_shaders(&device->immediate);
#endif
#ifdef EXECUTE_D3D11_IO_FIXTURE
        if (device->d3d_iface.lpVtbl) clear_bound_io(&device->immediate);
#endif
        wined3d_mutex_lock();
        if (!--queue_users) gfx_call((struct gfx_request){.command=GFX_CLOSE});
        wined3d_mutex_unlock();
#ifdef EXECUTE_D3D11_COM_FIXTURE
        if (device->d3d_iface.lpVtbl) wined3d_private_store_cleanup(&device->immediate.private_store);
#endif
        wined3d_private_store_cleanup(&device->private_store);
#ifdef EXECUTE_D3D11_COM_FIXTURE
        for (UINT i=0;i<16;i++) if (device->removal_cookies[i])
            dxgi_factory_UnregisterAdaptersChangedEvent((IDXGIFactory7 *)dxgi_adapter_impl(device->adapter)->factory,device->removal_cookies[i]);
#endif
        IDXGIAdapter1_Release(device->adapter);
        heap_free(device);
    }
    return refs;
}
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
#include "device-xaml.inc"
#endif
static HRESULT WINAPI device_query(IDXGIDevice *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
#ifdef EXECUTE_D3D11_COM_FIXTURE
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    struct browser_device *device=device_impl(iface);
    if (device->d3d_iface.lpVtbl)
    {
#ifdef EXECUTE_ATLAS_DRAW
        if (IsEqualGUID(iid,&IID_ID3D10Device))
            *out=&device->ten;
        else if (IsEqualGUID(iid,&IID_ID3D11VideoDevice) || IsEqualGUID(iid,&IID_ID3D11VideoDevice1))
            *out=&device->video_device;
        else
#endif
        if (IsEqualGUID(iid,&partner_id)) *out=&device->partner;
        else if (IsEqualGUID(iid,&IID_ID3D11Device1) || IsEqualGUID(iid,&IID_ID3D11Device2) ||
                IsEqualGUID(iid,&IID_ID3D11Device3) || IsEqualGUID(iid,&IID_ID3D11Device4) ||
                IsEqualGUID(iid,&IID_ID3D11Device5)) *out=&device->d3d_iface;
        else if (IsEqualGUID(iid,&xaml_device_id)) *out=&device->xaml;
        else if (IsEqualGUID(iid,&multithread_id)) *out=&device->threading;
        else if (IsEqualGUID(iid,&IID_IDXGIDevice1) || IsEqualGUID(iid,&IID_IDXGIDevice2) || IsEqualGUID(iid,&IID_IDXGIDevice3)) *out=iface;
        if (*out) { IDXGIDevice_AddRef(iface); return S_OK; }
    }
#endif
    if (IsEqualGUID(iid,&IID_ID3D11Device) && device_impl(iface)->d3d_iface.lpVtbl)
    {
        IDXGIDevice_AddRef(iface);
        *out=&device_impl(iface)->d3d_iface;
        return S_OK;
    }
#endif
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_IDXGIObject) && !IsEqualGUID(iid,&IID_IDXGIDevice))
        return E_NOINTERFACE;
    IDXGIDevice_AddRef(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI device_parent(IDXGIDevice *iface,REFIID iid,void **out)
{
    return IDXGIAdapter1_QueryInterface(device_impl(iface)->adapter,iid,out);
}
static HRESULT WINAPI device_adapter(IDXGIDevice *iface,IDXGIAdapter **out)
{
    return device_parent(iface,&IID_IDXGIAdapter,(void **)out);
}
static HRESULT WINAPI device_residency(IDXGIDevice *iface,IUnknown *const *resources,DXGI_RESIDENCY *residency,UINT count)
{
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT WINAPI device_set_priority(IDXGIDevice *iface,INT priority) { return DXGI_ERROR_UNSUPPORTED; }
static HRESULT WINAPI device_get_priority(IDXGIDevice *iface,INT *priority) { return DXGI_ERROR_UNSUPPORTED; }

#ifdef EXECUTE_D3D11_IO_FIXTURE
static ULONG surface_retain_locked(struct browser_surface *surface)
{
    if (++surface->refs==1) IDXGIDevice_AddRef(&surface->device->iface);
    return surface->refs;
}
static BOOL surface_can_retire_locked(struct browser_surface *surface)
{
    if (surface->refs || surface->pins) return FALSE;
    struct browser_surface **entry=&surface->device->surfaces;
    while (*entry!=surface) entry=&(*entry)->next;
    *entry=surface->next;
    return TRUE;
}
static void surface_destroy(struct browser_surface *surface)
{
#ifdef EXECUTE_ATLAS_DRAW
    if (surface->video && !surface->atlas_owner) video_free_planes(surface->video);
#endif
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    if (surface->scratch) heap_free(surface->scratch);
    if (surface->atlas_owner) {
        surface->resource=0;
        IDXGISurface_Release(&surface->atlas_owner->iface);
    } else if (surface->atlas) {
        if (surface->atlas_handle) {
            struct gfx_request req={.command=2,.resource=surface->atlas_handle,.address=(UINT_PTR)surface->atlas};
            GuiRequest(NULL,0xffff0101,5,&req);
            CloseHandle((HANDLE)(UINT_PTR)surface->atlas_handle);
        }
        heap_free(surface->atlas);
    }
#endif
    if (surface->resource) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=surface->resource});
    wined3d_private_store_cleanup(&surface->private_store);
    heap_free(surface->staging);
    heap_free(surface->readback_pixels);
    heap_free(surface);
}
static void surface_unpin(struct browser_surface *surface)
{
    wined3d_mutex_lock();
    --surface->pins;
    BOOL destroy=surface_can_retire_locked(surface);
    wined3d_mutex_unlock();
    if (destroy) surface_destroy(surface);
}
#endif
static ULONG WINAPI surface_addref(IDXGISurface *iface)
{
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=surface_retain_locked(surface_impl(iface));
    wined3d_mutex_unlock();
    return refs;
#else
    return InterlockedIncrement(&surface_impl(iface)->refs);
#endif
}
static ULONG WINAPI surface_release(IDXGISurface *iface)
{
    struct browser_surface *surface=surface_impl(iface);
#ifdef EXECUTE_D3D11_IO_FIXTURE
    wined3d_mutex_lock();
    ULONG refs=--surface->refs;
    struct browser_device *device=refs ? NULL : surface->device;
    BOOL destroy=surface_can_retire_locked(surface);
    wined3d_mutex_unlock();
    if (destroy) surface_destroy(surface);
    if (device) IDXGIDevice_Release(&device->iface);
#else
    ULONG refs=InterlockedDecrement(&surface->refs);
    if (!refs)
    {
        wined3d_mutex_lock();
        struct browser_surface **entry=&surface->device->surfaces;
        while (*entry!=surface) entry=&(*entry)->next;
        *entry=surface->next;
        wined3d_mutex_unlock();
        if (surface->resource) gfx_call((struct gfx_request){.command=GFX_DESTROY,.resource=surface->resource});
        wined3d_private_store_cleanup(&surface->private_store);
        IDXGIDevice_Release(&surface->device->iface);
        heap_free(surface->staging);
        heap_free(surface->readback_pixels);
        heap_free(surface);
    }
#endif
    return refs;
}
#if defined(EXECUTE_D3D11_COM_FIXTURE) && defined(EXECUTE_DXGI_RUNTIME)
#include "shared-resource.inc"
#endif
static HRESULT WINAPI surface_query(IDXGISurface *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
#ifdef EXECUTE_D3D11_COM_FIXTURE
#ifdef EXECUTE_DXGI_RUNTIME
    if (surface_impl(iface)->shared_iface.lpVtbl &&
        (IsEqualGUID(iid,&IID_IDXGISurface1) || IsEqualGUID(iid,&IID_IDXGISurface2))) {
        IDXGISurface_AddRef(iface);
        *out=iface;
        return S_OK;
    }
    if (surface_impl(iface)->shared_iface.lpVtbl &&
        (IsEqualGUID(iid,&IID_IDXGIResource1) || IsEqualGUID(iid,&IID_IDXGIResource))) {
        IDXGISurface_AddRef(iface);
        *out=&surface_impl(iface)->shared_iface;
        return S_OK;
    }
#endif
    if (surface_impl(iface)->texture_iface.lpVtbl)
        D10_QUERY(surface_impl(iface)->ten,Texture2D,Resource,iid,out);
    if (surface_impl(iface)->texture_iface.lpVtbl &&
            (IsEqualGUID(iid,&IID_ID3D11Texture2D) || IsEqualGUID(iid,&IID_ID3D11Resource) ||
                IsEqualGUID(iid,&IID_ID3D11DeviceChild)))
    {
        IDXGISurface_AddRef(iface);
        *out=&surface_impl(iface)->texture_iface;
        return S_OK;
    }
#endif
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_IDXGIObject) &&
        !IsEqualGUID(iid,&IID_IDXGIDeviceSubObject) && !IsEqualGUID(iid,&IID_IDXGISurface)) return E_NOINTERFACE;
    IDXGISurface_AddRef(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI surface_device(IDXGISurface *iface,REFIID iid,void **out)
{
    return IDXGIDevice_QueryInterface(&surface_impl(iface)->device->iface,iid,out);
}
static HRESULT WINAPI surface_desc(IDXGISurface *iface,DXGI_SURFACE_DESC *out)
{
    if (!out) return E_INVALIDARG;
    struct browser_surface *s=surface_impl(iface);
    *out=s->desc;
#ifdef EXECUTE_D3D11_COM_FIXTURE
    if (s->texture_desc.Format!=DXGI_FORMAT_UNKNOWN) out->Format=s->texture_desc.Format;
#endif
    return S_OK;
}
static HRESULT WINAPI surface_map(IDXGISurface *iface,DXGI_MAPPED_RECT *out,UINT flags)
{
    if (!out) return E_INVALIDARG;
    *out=(DXGI_MAPPED_RECT){0};
    if (flags!=DXGI_MAP_WRITE && flags!=(DXGI_MAP_WRITE|DXGI_MAP_DISCARD)) return DXGI_ERROR_UNSUPPORTED;
    struct browser_surface *surface=surface_impl(iface);
    if (!surface->staging) return DXGI_ERROR_UNSUPPORTED;
    if (InterlockedCompareExchange(&surface->busy,1,0)) return DXGI_ERROR_INVALID_CALL;
    if (flags&DXGI_MAP_DISCARD) memset(surface->staging,0,surface->pitch*surface->desc.Height);
    *out=(DXGI_MAPPED_RECT){(INT)surface->pitch,surface->staging};
    return S_OK;
}
static HRESULT WINAPI surface_unmap(IDXGISurface *iface)
{
    struct browser_surface *surface=surface_impl(iface);
    if (InterlockedCompareExchange(&surface->busy,2,1)!=1) return DXGI_ERROR_INVALID_CALL;
    const UINT status=gfx_call((struct gfx_request){GFX_UPLOAD,surface->resource,surface->desc.Width,
        surface->desc.Height,surface->pitch,surface->span,(UINT64)(UINT_PTR)surface->staging});
    if (!status) surface->uploaded=TRUE;
    InterlockedExchange(&surface->busy,0);
    return bridge_status(status);
}
/* IDXGISurface2 appends the GDI methods and GetResource to IDXGISurface.
 * Keep the base address stable for the D2D renderer. */
#if defined(EXECUTE_D3D11_COM_FIXTURE) && defined(EXECUTE_DXGI_RUNTIME)
static HRESULT WINAPI surface_dc(IDXGISurface2 *i,BOOL discard,HDC *out)
{ if (out) *out=NULL; return DXGI_ERROR_INVALID_CALL; }
static HRESULT WINAPI surface_release_dc(IDXGISurface2 *i,RECT *dirty)
{ return DXGI_ERROR_INVALID_CALL; }
static HRESULT WINAPI surface_resource(IDXGISurface2 *i,REFIID id,void **out,UINT *index)
{
    if (!index || !out) return E_INVALIDARG;
    *index=0;
    return IDXGISurface_QueryInterface((IDXGISurface *)i,id,out);
}
static const struct {
    IDXGISurfaceVtbl base;
    __typeof__(&surface_dc) dc;
    __typeof__(&surface_release_dc) release_dc;
    __typeof__(&surface_resource) resource;
} surface2_vtbl={{
#define surface_vtbl surface2_vtbl.base
#else
static const IDXGISurfaceVtbl surface_vtbl={
#endif
    surface_query,surface_addref,surface_release,surface_set,surface_set_interface,surface_get,
    surface_device,surface_device,surface_desc,surface_map,surface_unmap,
#if defined(EXECUTE_D3D11_COM_FIXTURE) && defined(EXECUTE_DXGI_RUNTIME)
    },surface_dc,surface_release_dc,surface_resource
#endif
};

static BOOL srgb_color(DXGI_FORMAT format)
{
    return format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

/* BC1, BC2 and BC3 store one 8- or 16-byte block per 4x4 texels.
 * Keep the block storage visible across the bridge, including tiny mips. */
static UINT bc_block_size(DXGI_FORMAT format)
{
    if (format==DXGI_FORMAT_BC1_UNORM || format==DXGI_FORMAT_BC1_UNORM_SRGB) return 8;
    if (format==DXGI_FORMAT_BC2_UNORM || format==DXGI_FORMAT_BC3_UNORM ||
        format==DXGI_FORMAT_BC2_UNORM_SRGB || format==DXGI_FORMAT_BC3_UNORM_SRGB) return 16;
    return 0;
}

static void register_surface(struct browser_surface *surface,IDXGIDevice *iface,
        const DXGI_SURFACE_DESC *desc,UINT resource,BOOL readback)
{
    surface->iface.lpVtbl=&surface_vtbl;
    surface->refs=1;
#ifdef EXECUTE_D3D11_IO_FIXTURE
    surface->pins=0;
#endif
    surface->device=device_impl(iface);
    surface->desc=*desc;
    surface->resource=resource;
    surface->readback=readback;
    wined3d_private_store_init(&surface->private_store);
    IDXGIDevice_AddRef(iface);
    wined3d_mutex_lock();
    surface->next=surface->device->surfaces;
    surface->device->surfaces=surface;
    wined3d_mutex_unlock();
}

static HRESULT create_surface_texture(IDXGIDevice *iface,const DXGI_SURFACE_DESC *desc,BOOL staged,BOOL render_target,BOOL readback,
        UINT levels,UINT layers,IDXGISurface **out)
{
    struct browser_surface *surface=heap_alloc(sizeof(*surface));
    if (!surface) return E_OUTOFMEMORY;
    memset(surface,0,sizeof(*surface));
    surface->pitch=(desc->Width*4+63)&~63u;
    surface->span=(desc->Height-1)*surface->pitch+desc->Width*4;
    if (staged && !(surface->staging=heap_alloc(surface->pitch*desc->Height)))
    {
        heap_free(surface);
        return E_OUTOFMEMORY;
    }
    const UINT resource=(staged && readback) ? 0 : gfx_call((struct gfx_request){.command=readback ? GFX_ALLOCATE_READBACK :
        (desc->Format==DXGI_FORMAT_D24_UNORM_S8_UINT || desc->Format==DXGI_FORMAT_D32_FLOAT ||
         desc->Format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT) ? GFX_ALLOCATE_DEPTH :
        render_target ? GFX_ALLOCATE_TARGET : GFX_ALLOCATE,.width=desc->Width,.height=desc->Height,
        /* Sampled resources encode mip and layer indices, render and
         * depth attachments carry the 4x sample flag in bit 24. */
        .pitch=((desc->SampleDesc.Count==4)<<24) | ((layers-1)<<16) | ((levels-1)<<8) |
            (desc->Format==DXGI_FORMAT_A8_UNORM ? DXGI_FORMAT_R8G8B8A8_UNORM :
             desc->Format==DXGI_FORMAT_R8G8B8A8_UNORM || desc->Format==DXGI_FORMAT_D32_FLOAT ||
             desc->Format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT || srgb_color(desc->Format) ||
             desc->Format==DXGI_FORMAT_R8_UNORM || desc->Format==DXGI_FORMAT_R8G8_UNORM ||
             bc_block_size(desc->Format) ? desc->Format : 0)});
    if ((!resource && !(staged && readback)) || resource>0x7fffffffu)
    {
        heap_free(surface->staging);
        heap_free(surface);
        return resource ? bridge_status(resource) : E_FAIL;
    }
    if (surface->staging) memset(surface->staging,0,surface->pitch*desc->Height);
    register_surface(surface,iface,desc,resource,readback);
    *out=&surface->iface;
    return S_OK;
}

static HRESULT WINAPI device_surface(IDXGIDevice *iface,const DXGI_SURFACE_DESC *desc,UINT count,
        DXGI_USAGE usage,const DXGI_SHARED_RESOURCE *shared,IDXGISurface **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!desc || !count || !desc->Width || !desc->Height) return E_INVALIDARG;
    if (count!=1 || shared || desc->Format!=DXGI_FORMAT_B8G8R8A8_UNORM || desc->SampleDesc.Count!=1 ||
        desc->SampleDesc.Quality || usage!=DXGI_CPU_ACCESS_DYNAMIC || desc->Width>128 || desc->Height>128)
        return DXGI_ERROR_UNSUPPORTED;
    return create_surface_texture(iface,desc,TRUE,FALSE,FALSE,1,1,out);
}

#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
static const struct {
    IDXGIDeviceVtbl base;
    __typeof__(&latency_set) set;
    __typeof__(&latency_get) get;
    __typeof__(&offer_resources) offer;
    __typeof__(&reclaim_resources) reclaim;
    __typeof__(&enqueue_event) enqueue;
    void (WINAPI *trim)(IDXGIDevice *);
} device3_vtbl={{
#else
static const IDXGIDeviceVtbl device_vtbl={
#endif
    device_query,device_addref,device_release,device_set,device_set_interface,device_get,device_parent,
    device_adapter,device_surface,device_residency,device_set_priority,device_get_priority,
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
},latency_set,latency_get,offer_resources,reclaim_resources,enqueue_event,trim_device
#endif
};

/* Private browser device attach. HWND presentation/D3D11 creation are not
 * inferred from DXGI adapter enumeration alone. */
static HRESULT create_browser_device(IDXGIAdapter1 *adapter,IDXGIDevice **out,BOOL d3d_fixture)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!adapter || (const void *)adapter->lpVtbl!=&adapter_vtbl) return E_INVALIDARG;
    if (!IDXGIFactory1_IsCurrent(&dxgi_adapter_impl(adapter)->factory->IDXGIFactory1_iface))
        return DXGI_ERROR_DEVICE_REMOVED;
    struct browser_device *device=heap_alloc(sizeof(*device));
    if (!device) return E_OUTOFMEMORY;
    wined3d_mutex_lock();
    UINT command=GFX_OPEN;
#ifdef EXECUTE_DXGI_RUNTIME
    if (queue_users) command=GFX_DEVICE_STATUS;
#endif
    const UINT status=gfx_call((struct gfx_request){.command=command});
    if (!status) ++queue_users;
    wined3d_mutex_unlock();
    if (status) { heap_free(device); return bridge_status(status); }
#ifdef EXECUTE_D3D11_COM_FIXTURE
    memset(device,0,sizeof(*device));
#endif
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    device->iface.lpVtbl=&device3_vtbl.base;
    device->partner.lpVtbl=&partner_table.base;
    device->xaml.lpVtbl=&xaml_table.base;
    device->threading.lpVtbl=&threading_table.base;
    device->latency=3;
    device->protected=TRUE;
#else
    device->iface.lpVtbl=&device_vtbl;
#endif
    device->refs=1;
    device->adapter=adapter;
    device->surfaces=NULL;
    wined3d_private_store_init(&device->private_store);
#ifdef EXECUTE_D3D11_COM_FIXTURE
    if (d3d_fixture) d3d_fixture_initialize(device);
#endif
    IDXGIAdapter1_AddRef(adapter);
    wined3d_mutex_lock();
    device->next_device=live_browser_device;
    live_browser_device=device;
    wined3d_mutex_unlock();
    *out=&device->iface;
    return S_OK;
}

HRESULT WINAPI ExecuteDxgiCreateDevice(IDXGIAdapter1 *adapter,IDXGIDevice **out)
{
    return create_browser_device(adapter,out,FALSE);
}

HRESULT WINAPI ExecuteDxgiPresentSurface(IDXGISurface *iface)
{
    if (!iface || iface->lpVtbl!=&surface_vtbl) return E_INVALIDARG;
    struct browser_surface *surface=surface_impl(iface);
    if (surface->readback || InterlockedCompareExchange(&surface->busy,3,0)) return DXGI_ERROR_INVALID_CALL;
    const HRESULT hr=surface->uploaded ?
        bridge_status(gfx_call((struct gfx_request){.command=GFX_PRESENT,.resource=surface->resource})) :
        DXGI_ERROR_INVALID_CALL;
    InterlockedExchange(&surface->busy,0);
    return hr;
}

/* Verify both COM projections belong to the actually issued browser device.
 * Checking just an interface GUID, or permitting IUnknown proxies to pass on
 * any renderer pointer, could admit a foreign device to this private path. */
BOOL WINAPI ExecuteDxgiAttestDevice(IUnknown *renderer,IDXGIDevice *device)
{
    wined3d_mutex_lock();
    BOOL present=!!find_browser_device(device);
    wined3d_mutex_unlock();
    if (!renderer || !present) return FALSE;
    IUnknown *renderer_identity=NULL,*device_identity=NULL;
    HRESULT a=IUnknown_QueryInterface(renderer,&IID_IUnknown,(void **)&renderer_identity);
    HRESULT b=IDXGIDevice_QueryInterface(device,&IID_IUnknown,(void **)&device_identity);
    BOOL same=SUCCEEDED(a) && SUCCEEDED(b) && renderer_identity && renderer_identity==device_identity;
    if (renderer_identity) IUnknown_Release(renderer_identity);
    if (device_identity) IUnknown_Release(device_identity);
    return same;
}

static struct browser_surface *retain_issued_surface(IDXGIDevice *device,IDXGISurface *iface)
{
    struct browser_surface *found=NULL;
    wined3d_mutex_lock();
    struct browser_device *owner=find_browser_device(device);
    if (owner)
        for (struct browser_surface *s=owner->surfaces;s;s=s->next)
            if (iface==&s->iface)
            {
                found=s;
                IDXGISurface_AddRef(iface);
                break;
            }
    wined3d_mutex_unlock();
    return found;
}
static HRESULT copy_atlas(IDXGIDevice *device,IDXGISurface *iface,BYTE *dst,UINT width,UINT height,BOOL bgra)
{
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    struct browser_surface *s=retain_issued_surface(device,iface);
    if (!s) return E_INVALIDARG;
    HRESULT hr=DXGI_ERROR_INVALID_CALL;
    if (dst && s->atlas && (!bgra || s->desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM) && width<=s->desc.Width && height<=s->desc.Height &&
        !InterlockedCompareExchange(&s->busy,3,0)) {
        for (UINT y=0;y<height;y++) {
            if (bgra) memcpy(dst+4*y*width,s->atlas+4*y*s->desc.Width,4*width);
            else if (s->desc.Format==DXGI_FORMAT_A8_UNORM) memcpy(dst+y*width,s->atlas+y*s->desc.Width,width);
            else for (UINT x=0;x<width;x++) dst[y*width+x]=s->atlas[4*(y*s->desc.Width+x)+3];
        }
        InterlockedExchange(&s->busy,0);
        hr=S_OK;
    }
    IDXGISurface_Release(iface);
    return hr;
#else
    return E_NOTIMPL;
#endif
}
HRESULT WINAPI ExecuteDxgiCopyCoverage(IDXGIDevice *device,IDXGISurface *iface,BYTE *dst,UINT width,UINT height)
{ return copy_atlas(device,iface,dst,width,height,FALSE); }
HRESULT WINAPI ExecuteDxgiCopyBgra(IDXGIDevice *device,IDXGISurface *iface,BYTE *dst,UINT width,UINT height)
{ return copy_atlas(device,iface,dst,width,height,TRUE); }
HRESULT WINAPI ExecuteDxgiFreezeSurfaceWithAlpha(IDXGIDevice *device,IDXGISurface *iface,BOOL opaque,UINT *snapshot)
{
    if (!snapshot) return E_POINTER;
    *snapshot=0;
    if (opaque!=FALSE && opaque!=TRUE) return E_INVALIDARG;
    struct browser_surface *found=retain_issued_surface(device,iface);
    if (!found) return E_INVALIDARG;
    HRESULT hr=DXGI_ERROR_INVALID_CALL;
    if (!found->readback && !InterlockedCompareExchange(&found->busy,3,0))
    {
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
        if (found->atlas || (found->uploaded && found->scratch && found->desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM)) {
            UINT width=found->desc.Width,height=found->desc.Height,pitch=width*4,rows=65536/pitch;
            if (!rows) { hr=DXGI_ERROR_UNSUPPORTED; goto done; }
            UINT *packet=heap_alloc(16+min(rows,height)*pitch);
            if (!packet) { hr=E_OUTOFMEMORY; goto done; }
            for (UINT y=0;y<height;y+=rows) {
                UINT n=min(rows,height-y);
                packet[0]=0; packet[1]=y; packet[2]=width; packet[3]=n;
                if (found->atlas && found->desc.Format==DXGI_FORMAT_A8_UNORM) {
                    /* A8 coverage becomes premultiplied white in the BGRA snapshot. */
                    const BYTE *coverage=found->atlas+y*width;
                    for (UINT k=0;k<n*width;k++) packet[4+k]=coverage[k]*0x01010101u;
                } else {
                    const BYTE *pixels=found->atlas ? found->atlas : found->scratch;
                    memcpy(packet+4,pixels+y*pitch,n*pitch);
                }
                UINT status=gfx_call((struct gfx_request){.command=GFX_UPLOAD_REGION,.resource=found->resource,
                    .bytes=16+n*pitch,.address=(UINT_PTR)packet});
                if (status) { heap_free(packet); hr=bridge_status(status); goto done; }
            }
            heap_free(packet);
            found->uploaded=TRUE;
        }
#endif
        if (found->uploaded)
        {
            UINT result=gfx_call((struct gfx_request){.command=GFX_FREEZE,.resource=found->resource,.width=(UINT)opaque});
            if (result && result<=0x7fffffff)
            {
                *snapshot=result;
                hr=S_OK;
            }
            else hr=result ? bridge_status(result) : E_FAIL;
        }
#if defined(EXECUTE_DXGI_RUNTIME) && defined(EXECUTE_D3D11_COM_FIXTURE)
    done:
#endif
        InterlockedExchange(&found->busy,0);
    }
    IDXGISurface_Release(iface);
    return hr;
}

HRESULT WINAPI ExecuteDxgiFreezeSurface(IDXGIDevice *device,IDXGISurface *iface,UINT *snapshot)
{
    return ExecuteDxgiFreezeSurfaceWithAlpha(device,iface,FALSE,snapshot);
}

void WINAPI ExecuteDxgiDropSnapshot(UINT snapshot)
{
    if (snapshot) gfx_call((struct gfx_request){.command=GFX_DROP_SNAPSHOT,.resource=snapshot});
}
