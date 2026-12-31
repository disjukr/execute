/*
 * Win32 D3D9 frontend for the browser WebGL2 renderer.
 * API ordering follows pinned Wine dlls/d3d9/{d3d9_main,device}.c and SDK d3d9.h.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <intrin.h>
#include <initguid.h>
#include <d3d9.h>
static const GUID unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#include <stddef.h>
#include <stdint.h>

unsigned GuiRequest(HWND,unsigned,unsigned,const void *);
enum legacy_cmd { LEGACY_OPEN=1, LEGACY_CLEAR, LEGACY_DRAW, LEGACY_PRESENT, LEGACY_STATUS, LEGACY_CLOSE, LEGACY_RESET, LEGACY_VERTEX_UPLOAD, LEGACY_VERTEX_DRAW, LEGACY_VERTEX_RETIRE,
    LEGACY_INDEX_UPLOAD, LEGACY_INDEX_DRAW, LEGACY_INDEX_RETIRE, LEGACY_INDEX32, LEGACY_INDEX_STRIP, LEGACY_SCISSOR, LEGACY_VIEWPORT, LEGACY_CLEAR_DEPTH, LEGACY_DRAW_XYZ, LEGACY_BLEND,
    LEGACY_FIXED_UPLOAD, LEGACY_FIXED_RELEASE, LEGACY_FIXED_DRAW, LEGACY_FIXED_TARGET, LEGACY_FIXED_UPDATE, LEGACY_READBACK, LEGACY_EVENT };
struct legacy_request { UINT command,resource,width,height,color,bytes; UINT64 address; };
_Static_assert(sizeof(struct legacy_request)==32 && offsetof(struct legacy_request,address)==24,"private gfx v3");
static UINT legacy_send(HWND hwnd,struct legacy_request request)
{
    return GuiRequest(hwnd,0xffff0101u,3,&request);
}
enum color_write_mode { COLOR_WRITE_QUERY=1, COLOR_WRITE_SET };
struct legacy_color_write { UINT mode,target,mask,reserved; };
_Static_assert(sizeof(struct legacy_color_write)==16 && offsetof(struct legacy_color_write,mask)==8,
        "private D3D9 raster-state v4");
#define COLOR_WRITE_ALL (D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_GREEN|D3DCOLORWRITEENABLE_BLUE|D3DCOLORWRITEENABLE_ALPHA)
static HRESULT legacy_status(UINT status)
{
    switch (status) {
        case 0: return D3D_OK;
        case 0xc0000008: return D3DERR_DEVICELOST;
        case 0xc000000d:
        case 0xc0000005: return D3DERR_INVALIDCALL;
        case 0xc0000017: return E_OUTOFMEMORY;
        default: return D3DERR_NOTAVAILABLE;
    }
}
static __attribute__((noreturn)) void fixture_unsupported(void)
{
    ExitProcess(0xe001d309u);
    __builtin_unreachable();
}
#define LEGACY_FVF (D3DFVF_XYZRHW|D3DFVF_DIFFUSE)
#define XYZ_FVF (D3DFVF_XYZ|D3DFVF_DIFFUSE)
/* One command captures the three row-major matrices and the vertex span.
 * The browser consumes both before returning from DrawPrimitiveUP. */
struct legacy_xyz_draw { UINT64 vertices; D3DMATRIX matrix[3]; };
_Static_assert(sizeof(struct legacy_xyz_draw)==200 && offsetof(struct legacy_xyz_draw,matrix)==8,
        "D3D9 fixed-function transforms");
#define BUFFER_BUDGET (256u*1024*1024)
#define LEGACY_VERTEX_TOKEN_FIRST 0x40000000u
#define LEGACY_INDEX_TOKEN_FIRST 0x60000000u
#define LEGACY_BUFFER_TOKEN_LAST 0x7fffffffu
enum fixture_buffer_kind { VERTEX_BUFFER, INDEX_BUFFER };
struct legacy_index_draw { UINT offset; INT base; UINT min,count,start; };
_Static_assert(sizeof(struct legacy_index_draw)==20 && offsetof(struct legacy_index_draw,base)==4,
        "private D3D9 indexed list payload");
struct legacy_strip_draw { struct legacy_index_draw range; UINT primitives; };
_Static_assert(sizeof(struct legacy_strip_draw)==24 && offsetof(struct legacy_strip_draw,primitives)==20,
        "private D3D9 indexed strip payload");
struct legacy_scissor { UINT enabled; RECT rect; };
_Static_assert(sizeof(struct legacy_scissor)==20 && offsetof(struct legacy_scissor,rect)==4,
        "private D3D9 scissor state payload");
struct legacy_viewport { DWORD x,y,width,height; };
_Static_assert(sizeof(struct legacy_viewport)==16,"private D3D9 viewport payload");
struct fixture_factory { IDirect3D9 iface; LONG refs; };
struct fixture_buffer;
struct fixture_surface {
    IDirect3DSurface9 iface;
    LONG refs;
    struct fixture_device *device;
    D3DSURFACE_DESC desc;
    struct fixture_texture *texture;
    BOOL standalone;
    UINT level;
};
struct fixture_swap {
    IDirect3DSwapChain9 iface;
    LONG refs;
    struct fixture_device *device;
    D3DPRESENT_PARAMETERS params;
};
#include "wine-d3d9-state.inc"
struct fixed_light {
    DWORD index;
    BOOL defined,enabled;
    D3DLIGHT9 value;
};
struct fixed_state {
    struct fixed_light lights[32];
    unsigned int rs[D3DRS_BLENDOPALPHA+1];
    uint32_t stage[8][D3DTSS_CONSTANT+1],sampler[WINED3D_MAX_COMBINED_SAMPLERS][D3DSAMP_DMAPOFFSET+1];
    D3DMATERIAL9 material;
    D3DMATRIX texture_matrix[8];
};
#define MAX_STREAMS (D3D9_RUNTIME ? 16 : 1)
/* Keep the ownership check short even with several thousand live meshes.
 * The full i386 runtime spends 16 KiB per device on the bucket heads. */
#define BUFFER_BUCKET_BITS (D3D9_RUNTIME ? 12 : 8)
struct vertex_stream {
    struct fixture_buffer *buffer;
    UINT offset,stride;
};
struct fixture_block {
    IDirect3DStateBlock9 iface;
    LONG refs;
    struct fixture_device *device;
    struct fixed_state state;
    BYTE rs[D3DRS_BLENDOPALPHA+1],stage[8][D3DTSS_CONSTANT+1],sampler[WINED3D_MAX_COMBINED_SAMPLERS][D3DSAMP_DMAPOFFSET+1];
    BOOL material,viewport,scissor,decl,indices,all_lights;
    BYTE textures[WINED3D_MAX_COMBINED_SAMPLERS],lights[32];
    UINT transforms,fvf,streams;
    UINT offset[MAX_STREAMS],stride[MAX_STREAMS];
    D3DMATRIX matrix[3];
    D3DVIEWPORT9 vp;
    RECT rect;
    IUnknown *vertex_decl,*tex[WINED3D_MAX_COMBINED_SAMPLERS],*vb[MAX_STREAMS],*ib;
};
static void block_hold(IUnknown **slot,void *resource)
{
    IUnknown *old=*slot;
    if (old==resource) return;
    *slot=resource;
    if (*slot) IUnknown_AddRef(*slot);
    if (old) IUnknown_Release(old);
}
static void block_destroy(struct fixture_block *block);
struct fixed_binding { UINT name,target; BOOL dirty; };
struct fixture_device {
    struct fixed_binding user_vertex,user_index[2];
    struct fixture_block *recording;
    IDirect3DDevice9 iface;
    IDirect3D9 *parent;
    DWORD behavior;
    BOOL software_vp;
    LONG refs;
    UINT target;
    HWND hwnd;
    BOOL fullscreen;
    RECT original_rect;
    LONG original_style,original_exstyle;
    BOOL scene,initialized,strip_attested,scissor_attested,viewport_attested;
    DWORD fvf;
    struct fixed_state state;
    struct legacy_xyz_draw xyz;
    UINT target_width,target_height;
    BOOL auto_depth;
    D3DVIEWPORT9 viewport;
    RECT scissor;
    struct fixture_swap swap;
    struct fixture_surface back[3],depth;
    BOOL depth_bound;
    struct fixture_texture *render_texture,*depth_texture,*textures[WINED3D_MAX_COMBINED_SAMPLERS];
    struct fixture_declaration *declaration;
    UINT next_name,texture_bytes,shadow_bytes,texture_use;
    struct fixture_texture *resident;
    struct vertex_stream streams[MAX_STREAMS];
    UINT external_buffers;
    UINT buffer_bytes;
    struct fixture_buffer *indices,*buffers[1u<<BUFFER_BUCKET_BITS];
};
static void retire_fixed(struct fixture_device *dev,struct fixed_binding *b)
{
    if (b->name && b->target==dev->target)
        legacy_send(dev->hwnd,(struct legacy_request){
            .command=LEGACY_FIXED_RELEASE,.resource=dev->target,.width=b->name});
}
struct fixture_buffer {
    union { IDirect3DVertexBuffer9 vertex; IDirect3DIndexBuffer9 index; } iface;
    struct fixture_device *owner;
    enum fixture_buffer_kind kind;
    LONG refs;
    struct fixture_buffer *next,**link;
    UINT size,token,fvf,bindings;
    struct fixed_binding binding;
    DWORD usage;
    D3DPOOL pool;
    BOOL readonly,dirty;
    UINT dirty_start,dirty_end;
    D3DFORMAT index_format;
    UINT locked;
    BYTE *staging;
};
static const IDirect3D9Vtbl factory_vtbl;
static const IDirect3DDevice9Vtbl device_vtbl;
static const IDirect3DVertexBuffer9Vtbl vertex_vtbl;
static const IDirect3DIndexBuffer9Vtbl index_vtbl;

static struct fixture_device *device_impl(IDirect3DDevice9 *iface)
{
    return CONTAINING_RECORD(iface,struct fixture_device,iface);
}
static BOOL equal_guid(REFIID lhs,REFIID rhs)
{
    if (!lhs) return FALSE;
    const BYTE *l=(const BYTE *)lhs,*r=(const BYTE *)rhs;
    for (UINT i=0;i<sizeof(GUID);i++) if (l[i]!=r[i]) return FALSE;
    return TRUE;
}
static ULONG WINAPI factory_AddRef(IDirect3D9 *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface,struct fixture_factory,iface)->refs);
}
static ULONG WINAPI factory_Release(IDirect3D9 *iface)
{
    struct fixture_factory *factory=CONTAINING_RECORD(iface,struct fixture_factory,iface);
    const ULONG refs=InterlockedDecrement(&factory->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,factory);
    return refs;
}
static HRESULT WINAPI factory_QueryInterface(IDirect3D9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&IID_IDirect3D9) && !equal_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    *out=iface;
    factory_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI device_AddRef(IDirect3DDevice9 *iface)
{
    return InterlockedIncrement(&device_impl(iface)->refs);
}
static void destroy_buffer(struct fixture_buffer *buffer)
{
    struct fixture_device *device=buffer->owner;
    retire_fixed(device,&buffer->binding);
    if (buffer->token) legacy_send(device->hwnd,(struct legacy_request){
        .command=buffer->kind==INDEX_BUFFER ? LEGACY_INDEX_RETIRE : LEGACY_VERTEX_RETIRE,
        .resource=device->target,.width=buffer->token});
    *buffer->link=buffer->next;
    if (buffer->next) buffer->next->link=buffer->link;
    device->buffer_bytes-=buffer->size;
    HeapFree(GetProcessHeap(),0,buffer->staging);
    HeapFree(GetProcessHeap(),0,buffer);
}
static void bind_buffer(struct fixture_buffer **binding,struct fixture_buffer *new)
{
    struct fixture_buffer *previous=*binding;
    if (previous==new) return;
    *binding=new;
    if (new) ++new->bindings;
    if (previous && !--previous->bindings && !previous->refs) destroy_buffer(previous);
}
static void release_streams(struct fixture_device *device)
{
    for (UINT i=0;i<MAX_STREAMS;++i) {
        struct vertex_stream *s=&device->streams[i];
        bind_buffer(&s->buffer,NULL);
        s->offset=s->stride=0;
    }
}
static void bind_declaration(struct fixture_device *,struct fixture_declaration *);
static void unbind_textures(struct fixture_device *);
static UINT sampler_slot(DWORD sampler);
#include "wine-d3d9-fullscreen.inc"

/* D3D9 owns the guest window during fullscreen presentation. Only the
 * virtual monitor's current mode is enumerated. Do not change the host
 * resolution, enter the browser Fullscreen API, or capture desktop input. */
static void fullscreen_window(struct fixture_device *dev,const D3DPRESENT_PARAMETERS *p)
{
    BOOL enter=p && !p->Windowed;
    if (!D3D9_RUNTIME || (!enter && !dev->fullscreen) || !IsWindow(dev->hwnd)) return;
    HWND h=dev->hwnd;
    UINT flags=SWP_FRAMECHANGED|SWP_NOACTIVATE|SWP_NOZORDER;
    LONG style=GetWindowLongW(h,GWL_STYLE),ex=GetWindowLongW(h,GWL_EXSTYLE);
    if (enter) {
        if (!dev->fullscreen) {
            if (!GetWindowRect(h,&dev->original_rect)) return;
            dev->original_style=style;
            dev->original_exstyle=ex;
            dev->fullscreen=TRUE;
        }
        if (style!=fullscreen_style(style)) SetWindowLongW(h,GWL_STYLE,fullscreen_style(style));
        if (ex!=fullscreen_exstyle(ex)) SetWindowLongW(h,GWL_EXSTYLE,fullscreen_exstyle(ex));
        SetWindowPos(h,NULL,0,0,p->BackBufferWidth,p->BackBufferHeight,flags|SWP_SHOWWINDOW);
    } else {
        /* Match wined3d's restore rule. Preserve visibility/topmost changes
         * and do not overwrite styles the application changed itself. */
        dev->fullscreen=FALSE;
        LONG old=dev->original_style,old_ex=dev->original_exstyle;
        /* NTUSER also forces WS_CLIPSIBLINGS on top-level style writes. */
        old^=(old^style)&(WS_VISIBLE|WS_CLIPSIBLINGS);
        old_ex^=(old_ex^ex)&WS_EX_TOPMOST;
        if (style!=fullscreen_style(old) || ex!=fullscreen_exstyle(old_ex)) return;
        if (style!=old) SetWindowLongW(h,GWL_STYLE,old);
        if (ex!=old_ex) SetWindowLongW(h,GWL_EXSTYLE,old_ex);
        RECT r=dev->original_rect;
        SetWindowPos(h,NULL,r.left,r.top,r.right-r.left,r.bottom-r.top,flags);
    }
}

static ULONG WINAPI device_Release(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    const ULONG refs=InterlockedDecrement(&device->refs);
    if (!refs) {
        if (device->recording) block_destroy(device->recording);
        release_streams(device);
        bind_buffer(&device->indices,NULL);
        bind_declaration(device,NULL);
        unbind_textures(device);
        legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_CLOSE,.resource=device->target});
        fullscreen_window(device,NULL);
        IDirect3D9_Release(device->parent);
        HeapFree(GetProcessHeap(),0,device);
    }
    return refs;
}
static HRESULT WINAPI device_QueryInterface(IDirect3DDevice9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&IID_IDirect3DDevice9) && !equal_guid(iid,&unknown_iid)) return E_NOINTERFACE;
    *out=iface;
    device_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI device_GetDirect3D(IDirect3DDevice9 *iface,IDirect3D9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=device_impl(iface)->parent;
    IDirect3D9_AddRef(*out);
    return D3D_OK;
}
/* Match wined3d's per-device VP selection. Both modes share the fixed
 * pipeline and the same vertex-buffer layout. */
static HRESULT WINAPI device_SetSoftwareVertexProcessing(IDirect3DDevice9 *iface,BOOL software)
{
    device_impl(iface)->software_vp=software;
    return D3D_OK;
}
static BOOL WINAPI device_GetSoftwareVertexProcessing(IDirect3DDevice9 *iface)
{
    return device_impl(iface)->software_vp;
}
#include "d3d9-adapter.h"
#include "d3d9-surface.h"
#include "d3d9-texture.h"
#include "d3d9-declaration.h"

/* DISCARD supports the desktop's X8 surface and a single D24S8
 * attachment. Compute implicit fields before contacting the renderer and
 * only publish them to the application once allocation succeeds. */
static BOOL window_parameters(HWND hwnd,D3DPRESENT_PARAMETERS *p)
{
    if ((p->hDeviceWindow && p->hDeviceWindow!=hwnd) ||
            (p->BackBufferFormat!=D3DFMT_UNKNOWN && p->BackBufferFormat!=D3DFMT_X8R8G8B8 &&
                !(D3D9_RUNTIME && p->Windowed && p->BackBufferFormat==D3DFMT_A8R8G8B8)) ||
            p->BackBufferCount>3 || p->MultiSampleType!=D3DMULTISAMPLE_NONE || p->MultiSampleQuality ||
            p->SwapEffect!=D3DSWAPEFFECT_DISCARD ||
            (p->EnableAutoDepthStencil && p->AutoDepthStencilFormat!=D3DFMT_D24S8) ||
            /* DISCARD_DEPTHSTENCIL permits undefined depth after Present. */
            (p->Flags&~D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL) || p->PresentationInterval!=D3DPRESENT_INTERVAL_IMMEDIATE)
        return FALSE;
    if (!p->Windowed) {
        D3DDISPLAYMODE mode;
        if (!D3D9_RUNTIME || FAILED(factory_GetAdapterDisplayMode(NULL,0,&mode)) ||
            mode.Width!=p->BackBufferWidth || mode.Height!=p->BackBufferHeight ||
            mode.Format!=p->BackBufferFormat ||
            (p->FullScreen_RefreshRateInHz && p->FullScreen_RefreshRateInHz!=mode.RefreshRate))
            return FALSE;
    } else if (p->FullScreen_RefreshRateInHz) return FALSE;
    if (!p->BackBufferWidth || !p->BackBufferHeight) {
        RECT client;
        if (!GetClientRect(hwnd,&client)) return FALSE;
        if (!p->BackBufferWidth) p->BackBufferWidth=client.right-client.left;
        if (!p->BackBufferHeight) p->BackBufferHeight=client.bottom-client.top;
    }
    if (!p->BackBufferWidth || !p->BackBufferHeight || p->BackBufferWidth>4096 ||
        p->BackBufferHeight>4096 || p->BackBufferWidth*p->BackBufferHeight>8388608) return FALSE;
    if (!p->BackBufferCount) p->BackBufferCount=1;
    if (p->BackBufferFormat==D3DFMT_UNKNOWN) p->BackBufferFormat=D3DFMT_X8R8G8B8;
    return TRUE;
}
static UINT swap_options(const D3DPRESENT_PARAMETERS *p)
{
    /* Pass the actual presentation mode to the desktop on CreateDevice and
     * Reset. A windowed swap chain may also cover the entire monitor. */
    return (p->BackBufferCount-1) | ((p->Flags&D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL) ? 4u : 0u) |
        (p->BackBufferFormat==D3DFMT_A8R8G8B8 ? 8u : 0u) | (p->Windowed ? 0u : 16u);
}
static void reset_transforms(struct fixture_device *device,BOOL auto_depth)
{
    device->auto_depth=!!auto_depth;
    __stosb((BYTE *)&device->state,0,sizeof(device->state));
    init_default_render_states(device->state.rs);
    device->state.rs[D3DRS_ZENABLE]=auto_depth ? D3DZB_TRUE : D3DZB_FALSE;
    init_default_sampler_states(device->state.sampler);
    for (UINT i=0;i<8;i++) init_default_texture_state(i,device->state.stage[i]);
    for (UINT i=0;i<11;i++) {
        D3DMATRIX *m=i<3 ? &device->xyz.matrix[i] : &device->state.texture_matrix[i-3];
        *m=(D3DMATRIX){0};
        m->_11=m->_22=m->_33=m->_44=1.f;
    }
}

/* Wine's test_fpu_setup records that native AMD64 leaves the x87
 * control word alone. The single-precision default applies to i386. */
#ifdef __i386__
#include "wine-d3d9-fpu.inc"
#endif
static HRESULT WINAPI factory_CreateDevice(IDirect3D9 *iface,UINT adapter,D3DDEVTYPE type,HWND focus,
        DWORD behavior,D3DPRESENT_PARAMETERS *parameters,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!parameters || !focus || !IsWindow(focus) ||
        (parameters->hDeviceWindow && parameters->hDeviceWindow!=focus)) return D3DERR_INVALIDCALL;
    D3DPRESENT_PARAMETERS p=*parameters;
    DWORD processing=behavior & ~D3DCREATE_FPU_PRESERVE;
    if (adapter!=D3DADAPTER_DEFAULT || type!=D3DDEVTYPE_HAL ||
            (processing!=D3DCREATE_SOFTWARE_VERTEXPROCESSING && processing!=D3DCREATE_HARDWARE_VERTEXPROCESSING &&
             processing!=D3DCREATE_MIXED_VERTEXPROCESSING) ||
            !window_parameters(focus,&p)) return D3DERR_NOTAVAILABLE;
    struct fixture_device *device=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*device));
    if (!device) return E_OUTOFMEMORY;
    const UINT target=legacy_send(focus,(struct legacy_request){.command=LEGACY_OPEN,
        .width=p.BackBufferWidth,.height=p.BackBufferHeight,.color=swap_options(&p)});
    if (!target || target>=LEGACY_VERTEX_TOKEN_FIRST) {
        HeapFree(GetProcessHeap(),0,device);
        return target ? legacy_status(target) : D3DERR_NOTAVAILABLE;
    }
    device->iface.lpVtbl=&device_vtbl;
    device->parent=iface;
    device->behavior=behavior;
    device->software_vp=processing==D3DCREATE_SOFTWARE_VERTEXPROCESSING;
#ifdef __i386__
    if (!(behavior & D3DCREATE_FPU_PRESERVE)) setup_fpu();
#endif
    device->refs=1;
    device->target=target;
    device->hwnd=focus;
    bind_surfaces(device,&p);
    reset_transforms(device,p.EnableAutoDepthStencil);
    *parameters=p;
    device->target_width=p.BackBufferWidth; device->target_height=p.BackBufferHeight;
    device->viewport=(D3DVIEWPORT9){0,0,p.BackBufferWidth,p.BackBufferHeight,0.0f,1.0f};
    device->scissor=(RECT){0,0,(LONG)p.BackBufferWidth,(LONG)p.BackBufferHeight};
    IDirect3D9_AddRef(iface);
    fullscreen_window(device,&p);
    *out=&device->iface;
    return D3D_OK;
}
static HRESULT WINAPI device_TestCooperativeLevel(IDirect3DDevice9 *iface)
{
    const struct fixture_device *device=device_impl(iface);
    return legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_STATUS,.resource=device->target}));
}
/* Runtime buffers are guest allocations. Lock, create and bind never use
 * the swap chain. The target is checked on upload/draw, on scene boundaries
 * and on explicit TestCooperativeLevel. The narrow fixture also checks
 * capability revocation on each state access. */
static HRESULT check_local_access(IDirect3DDevice9 *iface)
{
    return D3D9_RUNTIME ? D3D_OK : device_TestCooperativeLevel(iface);
}
static ULONG buffer_addref(struct fixture_buffer *buffer)
{
    const ULONG refs=InterlockedIncrement(&buffer->refs);
    if (refs==1) {
        if (buffer->pool==D3DPOOL_DEFAULT) ++buffer->owner->external_buffers;
        IDirect3DDevice9_AddRef(&buffer->owner->iface);
    }
    return refs;
}
static ULONG buffer_release(struct fixture_buffer *buffer)
{
    struct fixture_device *device=buffer->owner;
    const ULONG refs=InterlockedDecrement(&buffer->refs);
    if (!refs) {
        if (buffer->pool==D3DPOOL_DEFAULT) --device->external_buffers;
        buffer->locked=FALSE;
        if (!buffer->bindings) destroy_buffer(buffer);
        IDirect3DDevice9_Release(&device->iface);
    }
    return refs;
}
static HRESULT buffer_query(struct fixture_buffer *buffer,void *iface,REFIID iid,REFIID buffer_iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DResource9) &&
        !equal_guid(iid,buffer_iid)) return E_NOINTERFACE;
    *out=iface;
    buffer_addref(buffer);
    return S_OK;
}
static HRESULT buffer_get_device(struct fixture_buffer *buffer,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&buffer->owner->iface;
    IDirect3DDevice9_AddRef(*out);
    return D3D_OK;
}
static HRESULT buffer_lock(struct fixture_buffer *buffer,UINT offset,UINT size,void **data,DWORD flags)
{
    if (!data) return D3DERR_INVALIDCALL;
    *data=NULL;
    if (offset>=buffer->size || size>buffer->size-offset || buffer->locked==UINT_MAX ||
        flags&~(D3DLOCK_READONLY|D3DLOCK_NOSYSLOCK|D3DLOCK_NOOVERWRITE|D3DLOCK_DISCARD|D3DLOCK_DONOTWAIT) ||
        ((flags&D3DLOCK_READONLY) && ((flags&(D3DLOCK_NOOVERWRITE|D3DLOCK_DISCARD)) ||
                                      (buffer->usage&D3DUSAGE_WRITEONLY))) ||
        ((flags&D3DLOCK_DISCARD) && !(buffer->usage&D3DUSAGE_DYNAMIC))) return D3DERR_INVALIDCALL;
    const HRESULT status=check_local_access(&buffer->owner->iface);
    if (FAILED(status)) return status;
    /* Wine's buffer_map increments map_count for nested read access.
     * Keep the same storage until the matching final Unlock. */
    if (!buffer->locked++) buffer->readonly=TRUE;
    if (!(flags&D3DLOCK_READONLY)) {
        /* Coalesce disjoint writes until the next draw, including nested
         * locks. A zero length covers the remainder of the allocation. */
        UINT end=size ? offset+size : buffer->size;
        if (!buffer->dirty_end || offset<buffer->dirty_start) buffer->dirty_start=offset;
        if (end>buffer->dirty_end) buffer->dirty_end=end;
        buffer->readonly=FALSE;
    }
    *data=buffer->staging+offset;
    return D3D_OK;
}
static HRESULT upload_buffer(struct fixture_buffer *buffer)
{
    if (buffer->token && !buffer->dirty) return D3D_OK;
    if (buffer->size>65536 || (buffer->kind==VERTEX_BUFFER && buffer->size<60)) return D3DERR_INVALIDCALL;
    const struct fixture_device *device=buffer->owner;
    const BOOL index=buffer->kind==INDEX_BUFFER;
    const UINT token=legacy_send(device->hwnd,(struct legacy_request){
        .command=index ? (buffer->index_format==D3DFMT_INDEX32 ? LEGACY_INDEX32 : LEGACY_INDEX_UPLOAD)
            : LEGACY_VERTEX_UPLOAD,
        .resource=device->target,.width=buffer->size,.height=buffer->token,
        .bytes=buffer->size,.address=(UINT64)(UINT_PTR)buffer->staging});
    if (token>LEGACY_BUFFER_TOKEN_LAST) return legacy_status(token);
    if (index ? token<LEGACY_INDEX_TOKEN_FIRST :
            (token<LEGACY_VERTEX_TOKEN_FIRST || token>=LEGACY_INDEX_TOKEN_FIRST)) return D3DERR_INVALIDCALL;
    buffer->token=token;
    buffer->dirty=FALSE;
    return D3D_OK;
}
static HRESULT buffer_unlock(struct fixture_buffer *buffer)
{
    if (!buffer->locked) return D3DERR_INVALIDCALL;
    if (buffer->locked>1) { --buffer->locked; return D3D_OK; }
    if (!buffer->readonly) {
        buffer->binding.dirty=buffer->dirty=TRUE;
        /* Only the small native WebGL buffers need eager publication.
         * Managed and system-memory meshes can be edited repeatedly before
         * their first draw and must retain their bytes across Reset. */
        if (buffer->pool==D3DPOOL_DEFAULT && buffer->usage==D3DUSAGE_WRITEONLY &&
            buffer->size<=65536 && (buffer->kind==INDEX_BUFFER ||
            (buffer->size>=60 && (!buffer->fvf || buffer->fvf==LEGACY_FVF)))) {
            HRESULT hr=upload_buffer(buffer);
            if (FAILED(hr)) return hr;
        }
    }
    buffer->locked=FALSE;
    return D3D_OK;
}

#define IMPLEMENT_BUFFER(type,name,res_type) \
static struct fixture_buffer *name##_impl(type *iface) \
{ return CONTAINING_RECORD(iface,struct fixture_buffer,iface.name); } \
static ULONG WINAPI name##_AddRef(type *iface) \
{ return buffer_addref(name##_impl(iface)); } \
static ULONG WINAPI name##_Release(type *iface) \
{ return buffer_release(name##_impl(iface)); } \
static HRESULT WINAPI name##_QueryInterface(type *iface,REFIID iid,void **out) \
{ return buffer_query(name##_impl(iface),iface,iid,&IID_##type,out); } \
static HRESULT WINAPI name##_GetDevice(type *iface,IDirect3DDevice9 **out) \
{ return buffer_get_device(name##_impl(iface),out); } \
static D3DRESOURCETYPE WINAPI name##_GetType(type *iface) { return res_type; } \
static HRESULT WINAPI name##_Lock(type *iface,UINT offset,UINT size,void **data,DWORD flags) \
{ return buffer_lock(name##_impl(iface),offset,size,data,flags); } \
static HRESULT WINAPI name##_Unlock(type *iface) { return buffer_unlock(name##_impl(iface)); }

IMPLEMENT_BUFFER(IDirect3DVertexBuffer9,vertex,D3DRTYPE_VERTEXBUFFER)
IMPLEMENT_BUFFER(IDirect3DIndexBuffer9,index,D3DRTYPE_INDEXBUFFER)
#undef IMPLEMENT_BUFFER

static HRESULT WINAPI vertex_GetDesc(IDirect3DVertexBuffer9 *iface,D3DVERTEXBUFFER_DESC *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    const struct fixture_buffer *vertex=vertex_impl(iface);
    *out=(D3DVERTEXBUFFER_DESC){.Format=D3DFMT_VERTEXDATA,.Type=D3DRTYPE_VERTEXBUFFER,.Usage=vertex->usage,
        .Pool=vertex->pool,.Size=vertex->size,.FVF=vertex->fvf};
    return D3D_OK;
}
static HRESULT WINAPI index_GetDesc(IDirect3DIndexBuffer9 *iface,D3DINDEXBUFFER_DESC *out)
{
    if (!out) return D3DERR_INVALIDCALL;
    const struct fixture_buffer *index=index_impl(iface);
    *out=(D3DINDEXBUFFER_DESC){.Format=index->index_format,.Type=D3DRTYPE_INDEXBUFFER,.Usage=index->usage,
        .Pool=index->pool,.Size=index->size};
    return D3D_OK;
}

/* Index the device's live buffers by COM identity. A scene can bind
 * thousands of unrelated meshes between calls to Present. Never read
 * through a caller's pointer until it has matched a live object. */
static struct fixture_buffer **buffer_bucket(struct fixture_device *device,const void *iface)
{
    UINT hash=(UINT)((UINT_PTR)iface>>4)*0x9e3779b9u;
    return &device->buffers[hash>>(32-BUFFER_BUCKET_BITS)];
}

static HRESULT create_buffer(struct fixture_device *device,UINT size,DWORD usage,D3DPOOL pool,enum fixture_buffer_kind kind,
        struct fixture_buffer **out)
{
    const HRESULT status=check_local_access(&device->iface);
    if (FAILED(status)) return status;
    if (!size || (UINT)pool>D3DPOOL_SYSTEMMEM ||
        ((usage&D3DUSAGE_DYNAMIC) && pool==D3DPOOL_MANAGED) ||
        (usage&~(D3DUSAGE_WRITEONLY|D3DUSAGE_DYNAMIC|D3DUSAGE_SOFTWAREPROCESSING|D3DUSAGE_DONOTCLIP|
                 (D3D9_RUNTIME && kind==VERTEX_BUFFER ? D3DUSAGE_POINTS : 0))))
        return D3DERR_INVALIDCALL;
    if (size>BUFFER_BUDGET-device->buffer_bytes) return D3DERR_OUTOFVIDEOMEMORY;
    struct fixture_buffer *buffer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*buffer));
    if (!buffer) return E_OUTOFMEMORY;
    buffer->staging=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,size);
    if (!buffer->staging) {
        HeapFree(GetProcessHeap(),0,buffer);
        return E_OUTOFMEMORY;
    }
    if (kind==INDEX_BUFFER) buffer->iface.index.lpVtbl=&index_vtbl;
    else buffer->iface.vertex.lpVtbl=&vertex_vtbl;
    buffer->owner=device; buffer->size=size; buffer->kind=kind;
    buffer->usage=usage; buffer->pool=pool;
    buffer->link=buffer_bucket(device,&buffer->iface);
    buffer->next=*buffer->link;
    if (buffer->next) buffer->next->link=&buffer->next;
    *buffer->link=buffer;
    device->buffer_bytes+=size;
    buffer_addref(buffer);
    *out=buffer;
    return D3D_OK;
}
static HRESULT WINAPI device_CreateVertexBuffer(IDirect3DDevice9 *iface,UINT size,DWORD usage,DWORD fvf,D3DPOOL pool,
        IDirect3DVertexBuffer9 **out,HANDLE *shared)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (shared) return E_NOTIMPL;
    if (size%4) return D3DERR_INVALIDCALL;
    struct fixture_buffer *buffer;
    const HRESULT hr=create_buffer(device_impl(iface),size,usage,pool,VERTEX_BUFFER,&buffer);
    if (SUCCEEDED(hr)) {
        buffer->fvf=fvf;
        *out=&buffer->iface.vertex;
    }
    return hr;
}
static HRESULT WINAPI device_CreateIndexBuffer(IDirect3DDevice9 *iface,UINT size,DWORD usage,D3DFORMAT format,D3DPOOL pool,
        IDirect3DIndexBuffer9 **out,HANDLE *shared)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (shared) return E_NOTIMPL;
    const UINT index_width=format==D3DFMT_INDEX32 ? 4 : 2;
    if (size%index_width || (format!=D3DFMT_INDEX16 && format!=D3DFMT_INDEX32)) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    if (index_width==4) {
        const HRESULT cap=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
            .command=LEGACY_INDEX32,.resource=device->target}));
        if (FAILED(cap)) return cap;
    }
    struct fixture_buffer *buffer;
    const HRESULT hr=create_buffer(device,size,usage,pool,INDEX_BUFFER,&buffer);
    if (SUCCEEDED(hr)) {
        buffer->index_format=format;
        *out=&buffer->iface.index;
    }
    return hr;
}
static struct fixture_buffer *find_owned_buffer(struct fixture_device *device,enum fixture_buffer_kind kind,const void *iface)
{
    for (struct fixture_buffer *buffer=*buffer_bucket(device,iface);buffer;buffer=buffer->next)
        if (&buffer->iface==iface && buffer->kind==kind && buffer->refs) return buffer;
    return NULL;
}
static HRESULT WINAPI device_SetStreamSource(IDirect3DDevice9 *iface,UINT stream,IDirect3DVertexBuffer9 *buffer,
        UINT offset,UINT stride)
{
    struct fixture_device *device=device_impl(iface);
    if (stream>=MAX_STREAMS) return D3DERR_INVALIDCALL;
    const HRESULT status=check_local_access(iface);
    if (FAILED(status)) return status;
    struct fixture_buffer *candidate=buffer ? find_owned_buffer(device,VERTEX_BUFFER,buffer) : NULL;
    if (buffer && (!candidate || offset%4 || stride>256 || offset>=candidate->size)) return D3DERR_INVALIDCALL;
    if (device->recording) {
        struct fixture_block *b=device->recording;
        b->streams|=1u<<stream;
        b->offset[stream]=offset;
        b->stride[stream]=stride;
        block_hold(&b->vb[stream],buffer);
        return D3D_OK;
    }
    struct vertex_stream *s=&device->streams[stream];
    bind_buffer(&s->buffer,candidate);
    if (candidate) {
        s->offset=offset;
        s->stride=stride;
    }
    return D3D_OK;
}
static HRESULT WINAPI device_GetStreamSource(IDirect3DDevice9 *iface,UINT stream,IDirect3DVertexBuffer9 **buffer,
        UINT *offset,UINT *stride)
{
    if (stream>=MAX_STREAMS || !buffer || !stride) return D3DERR_INVALIDCALL;
    const struct vertex_stream *s=&device_impl(iface)->streams[stream];
    *buffer=s->buffer ? &s->buffer->iface.vertex : NULL;
    if (*buffer) IDirect3DVertexBuffer9_AddRef(*buffer);
    if (offset) *offset=s->offset;
    *stride=s->stride;
    return D3D_OK;
}
#include "d3d9-fixed.h"

static HRESULT WINAPI device_DrawPrimitive(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,UINT first,UINT count)
{
    struct fixture_device *device=device_impl(iface);
    const struct fixture_buffer *vertex=device->streams[0].buffer;
    if (D3D9_RUNTIME && (separate_streams(device) || draw_layout(device)!=LEGACY_FVF || device->render_texture || count!=1 || device->textures[0] || kind!=D3DPT_TRIANGLELIST))
        return draw_fixed(device,kind,0,0,0,first,count,FALSE);
    if (!device->scene || draw_layout(device)!=LEGACY_FVF || device->state.rs[D3DRS_CULLMODE]!=D3DCULL_NONE || !device->initialized ||
        kind!=D3DPT_TRIANGLELIST || count!=1 || !vertex || vertex->locked || vertex->size<60 || device->streams[0].stride!=20 ||
        device->streams[0].offset>vertex->size-60 || first>(vertex->size-device->streams[0].offset-60)/20)
        return D3DERR_INVALIDCALL;
    HRESULT hr=upload_buffer(device->streams[0].buffer);
    if (FAILED(hr)) return hr;
    return legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VERTEX_DRAW,.resource=device->target,.width=vertex->token,
        .height=device->streams[0].offset,.color=first}));
}
static HRESULT WINAPI device_SetIndices(IDirect3DDevice9 *iface,IDirect3DIndexBuffer9 *input)
{
    struct fixture_device *device=device_impl(iface);
    const HRESULT status=check_local_access(iface);
    if (FAILED(status)) return status;
    struct fixture_buffer *buffer=input ? find_owned_buffer(device,INDEX_BUFFER,input) : NULL;
    if (input && !buffer) return D3DERR_INVALIDCALL;
    if (device->recording) {
        device->recording->indices=TRUE;
        block_hold(&device->recording->ib,buffer);
        return D3D_OK;
    }
    bind_buffer(&device->indices,buffer);
    return D3D_OK;
}
static HRESULT WINAPI device_GetIndices(IDirect3DDevice9 *iface,IDirect3DIndexBuffer9 **out)
{
    const struct fixture_device *device=device_impl(iface);
    if (!out) return D3DERR_INVALIDCALL;
    *out=device->indices ? &device->indices->iface.index : NULL;
    if (*out) IDirect3DIndexBuffer9_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI device_DrawIndexedPrimitive(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,
        INT base,UINT min,UINT count,UINT start,UINT primitives)
{
    struct fixture_device *device=device_impl(iface);
    const struct fixture_buffer *vertex=device->streams[0].buffer,*indices=device->indices;
    const BOOL strip=kind==D3DPT_TRIANGLESTRIP;
    if (D3D9_RUNTIME && (separate_streams(device) || draw_layout(device)!=LEGACY_FVF || device->render_texture || device->textures[0] ||
        (strip ? primitives>16 : (primitives!=1 || kind!=D3DPT_TRIANGLELIST))))
        return draw_fixed(device,kind,base,min,count,start,primitives,TRUE);
    if (!device->scene || draw_layout(device)!=LEGACY_FVF || device->state.rs[D3DRS_CULLMODE]!=D3DCULL_NONE || !device->initialized ||
            (strip ? (!primitives || primitives>16) : (kind!=D3DPT_TRIANGLELIST || primitives!=1)) ||
            !vertex || !indices ||
            vertex->locked || indices->locked || vertex->size<60 || device->streams[0].stride!=20) return D3DERR_INVALIDCALL;
    const UINT offset=device->streams[0].offset;
    const INT64 first=(INT64)base+min;
    const UINT index_width=indices->index_format==D3DFMT_INDEX32 ? 4 : 2;
    const UINT64 index_limit=index_width==2 ? 0xffffu : 0xffffffffu;
    const UINT element_bytes=(strip ? primitives+2 : 3)*index_width;
    if (offset>vertex->size-60 || (INT64)offset+(INT64)base*20<0 || min>index_limit || !count ||
            count>index_limit+1-min || first<0 || first+count>(vertex->size-offset)/20 ||
            indices->size<element_bytes || start>(indices->size-element_bytes)/index_width) return D3DERR_INVALIDCALL;
    HRESULT hr=upload_buffer(device->streams[0].buffer);
    if (SUCCEEDED(hr)) hr=upload_buffer(device->indices);
    if (FAILED(hr)) return hr;
    if (strip && !device->strip_attested) {
        const HRESULT cap=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
            .command=LEGACY_INDEX_STRIP,.resource=device->target}));
        if (FAILED(cap)) return cap;
        device->strip_attested=TRUE;
    }
    const struct legacy_strip_draw draw={{offset,base,min,count,start},primitives};
    return legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=strip ? LEGACY_INDEX_STRIP : LEGACY_INDEX_DRAW,.resource=device->target,.width=vertex->token,
        .height=indices->token,.bytes=strip ? sizeof(draw) : sizeof(draw.range),.address=(UINT64)(UINT_PTR)&draw}));
}
static HRESULT WINAPI device_Reset(IDirect3DDevice9 *iface,D3DPRESENT_PARAMETERS *parameters)
{
    struct fixture_device *device=device_impl(iface);
    if (!parameters || device->scene || device->recording) return D3DERR_INVALIDCALL;
    D3DPRESENT_PARAMETERS p=*parameters;
    if (!window_parameters(device->hwnd,&p)) return D3DERR_INVALIDCALL;
    HRESULT hr=device_TestCooperativeLevel(iface);
    if (FAILED(hr)) return hr;
    if (device->external_buffers || device->swap.refs || device->depth.refs) return D3DERR_INVALIDCALL;
    for (UINT i=0;i<device->swap.params.BackBufferCount;++i)
        if (device->back[i].refs) return D3DERR_INVALIDCALL;
    const UINT width=p.BackBufferWidth,height=p.BackBufferHeight;
    const UINT next=legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_RESET,.resource=device->target,.width=width,.height=height,.color=swap_options(&p)});
    if (next<=device->target || next>=LEGACY_VERTEX_TOKEN_FIRST)
        return next>LEGACY_BUFFER_TOKEN_LAST ? legacy_status(next) : D3DERR_INVALIDCALL;
    unbind_textures(device);
    bind_declaration(device,NULL);
    device->target=next;
    /* The old bindings were discarded by the successful device reset. */
    device_EvictManagedResources(iface);
    bind_surfaces(device,&p);
    device->strip_attested=device->scissor_attested=device->viewport_attested=FALSE;
    device->target_width=width; device->target_height=height;
    device->viewport=(D3DVIEWPORT9){0,0,width,height,0.0f,1.0f};
    device->scissor=(RECT){0,0,(LONG)width,(LONG)height};
    /* Renderer retired the old bindings atomically when Reset committed. */
    for (UINT i=0;i<ARRAYSIZE(device->buffers);i++)
        for (struct fixture_buffer *b=device->buffers[i];b;b=b->next) b->token=0;
    release_streams(device);
    bind_buffer(&device->indices,NULL);
    device->scene=device->fvf=device->initialized=FALSE;
    reset_transforms(device,p.EnableAutoDepthStencil);
    *parameters=p;
    fullscreen_window(device,&p);
    return D3D_OK;
}
static HRESULT WINAPI device_BeginScene(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    if (device->scene) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device->scene=TRUE;
    return hr;
}
static HRESULT WINAPI device_EndScene(IDirect3DDevice9 *iface)
{
    struct fixture_device *device=device_impl(iface);
    if (!device->scene) return D3DERR_INVALIDCALL;
    const HRESULT hr=device_TestCooperativeLevel(iface);
    if (SUCCEEDED(hr)) device->scene=FALSE;
    return hr;
}
/* The fixed-function pipeline is selected by explicitly binding NULL.
 * An effect must be able to clear either programmable stage independently. */
static HRESULT WINAPI device_SetVertexShader(IDirect3DDevice9 *iface,IDirect3DVertexShader9 *shader)
{ return shader ? D3DERR_INVALIDCALL : D3D_OK; }
static HRESULT WINAPI device_SetPixelShader(IDirect3DDevice9 *iface,IDirect3DPixelShader9 *shader)
{ return shader ? D3DERR_INVALIDCALL : D3D_OK; }
static HRESULT WINAPI device_GetVertexShader(IDirect3DDevice9 *iface,IDirect3DVertexShader9 **shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    *shader=NULL;
    return D3D_OK;
}
static HRESULT WINAPI device_GetPixelShader(IDirect3DDevice9 *iface,IDirect3DPixelShader9 **shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    *shader=NULL;
    return D3D_OK;
}

static HRESULT WINAPI device_SetFVF(IDirect3DDevice9 *iface,DWORD fvf)
{
    if (D3D9_RUNTIME ? !fixed_stride(fvf) : (fvf!=LEGACY_FVF && fvf!=XYZ_FVF)) return D3DERR_INVALIDCALL;
    struct fixture_block *b=device_impl(iface)->recording;
    if (b) {
        b->decl=TRUE;
        b->fvf=fvf;
        block_hold(&b->vertex_decl,NULL);
        return D3D_OK;
    }
    if (device_impl(iface)->fvf!=fvf) bind_declaration(device_impl(iface),NULL);
    device_impl(iface)->fvf=fvf;
    return S_OK;
}
static HRESULT WINAPI device_GetFVF(IDirect3DDevice9 *iface,DWORD *fvf)
{
    if (!fvf) return D3DERR_INVALIDCALL;
    *fvf=device_impl(iface)->fvf;
    return S_OK;
}
static D3DMATRIX *transform_slot(struct fixture_device *device,D3DTRANSFORMSTATETYPE which)
{
    if (which>=D3DTS_TEXTURE0 && which<=D3DTS_TEXTURE7) return &device->state.texture_matrix[which-D3DTS_TEXTURE0];
    switch ((DWORD)which) {
    case D3DTS_WORLD: return &device->xyz.matrix[0];
    case D3DTS_VIEW: return &device->xyz.matrix[1];
    case D3DTS_PROJECTION: return &device->xyz.matrix[2];
    default: return NULL;
    }
}
static HRESULT WINAPI device_SetTransform(IDirect3DDevice9 *iface,D3DTRANSFORMSTATETYPE which,const D3DMATRIX *matrix)
{
    D3DMATRIX *dest=transform_slot(device_impl(iface),which);
    if (!dest || !matrix) return D3DERR_INVALIDCALL;
    struct fixture_block *b=device_impl(iface)->recording;
    if (b) {
        UINT n=which==D3DTS_WORLD ? 0 : which==D3DTS_VIEW ? 1 :
                which==D3DTS_PROJECTION ? 2 : 3+(which-D3DTS_TEXTURE0);
        b->transforms|=1u<<n;
        dest=n<3 ? &b->matrix[n] : &b->state.texture_matrix[n-3];
    }
    *dest=*matrix;
    return S_OK;
}
static HRESULT WINAPI device_GetTransform(IDirect3DDevice9 *iface,D3DTRANSFORMSTATETYPE which,D3DMATRIX *matrix)
{
    D3DMATRIX *source=transform_slot(device_impl(iface),which);
    if (!source || !matrix) return D3DERR_INVALIDCALL;
    *matrix=*source;
    return S_OK;
}
static HRESULT require_scissor(struct fixture_device *device)
{
    if (device->scissor_attested) return check_local_access(&device->iface);
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_SCISSOR,.resource=device->target}));
    if (SUCCEEDED(hr)) device->scissor_attested=TRUE;
    return hr;
}
static HRESULT set_scissor(struct fixture_device *device,const RECT *rect,DWORD enabled)
{
    const HRESULT admitted=require_scissor(device);
    if (FAILED(admitted)) return admitted;
    if (D3D9_RUNTIME && device->state.rs[D3DRS_SCISSORTESTENABLE]==enabled &&
        device->scissor.left==rect->left && device->scissor.top==rect->top &&
        device->scissor.right==rect->right && device->scissor.bottom==rect->bottom) return D3D_OK;
    const struct legacy_scissor state={!!enabled,*rect};
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_SCISSOR,.resource=device->target,.width=sizeof(state),.bytes=sizeof(state),
        .address=(UINT64)(UINT_PTR)&state}));
    if (SUCCEEDED(hr)) {
        device->scissor=state.rect;
        device->state.rs[D3DRS_SCISSORTESTENABLE]=enabled;
    }
    return hr;
}
static HRESULT WINAPI device_SetScissorRect(IDirect3DDevice9 *iface,const RECT *rect)
{
    if (!rect) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    if (device->recording) {
        device->recording->scissor=TRUE;
        device->recording->rect=*rect;
        return D3D_OK;
    }
    return set_scissor(device,rect,device->state.rs[D3DRS_SCISSORTESTENABLE]);
}
static HRESULT WINAPI device_GetScissorRect(IDirect3DDevice9 *iface,RECT *rect)
{
    if (!rect) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    const HRESULT hr=require_scissor(device);
    if (SUCCEEDED(hr)) *rect=device->scissor;
    return hr;
}
static HRESULT color_write(struct fixture_device *device,UINT mode,DWORD mask)
{
    const struct legacy_color_write payload={mode,device->target,mask,0};
    return legacy_status(GuiRequest(device->hwnd,0xffff0101u,4,&payload));
}
#include "d3d9-state.h"
static HRESULT require_viewport(struct fixture_device *device)
{
    if (device->viewport_attested) return check_local_access(&device->iface);
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VIEWPORT,.resource=device->target}));
    if (SUCCEEDED(hr)) device->viewport_attested=TRUE;
    return hr;
}
static HRESULT WINAPI device_SetViewport(IDirect3DDevice9 *iface,const D3DVIEWPORT9 *viewport)
{
    if (!viewport) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    const D3DVIEWPORT9 vp=*viewport;
    if (!vp.Width || !vp.Height || vp.X>=device->target_width || vp.Y>=device->target_height ||
        vp.Width>device->target_width-vp.X || vp.Height>device->target_height-vp.Y)
        return D3DERR_INVALIDCALL;
    // This exact fixture is color-only and has no programmable/depth path.
    if (vp.MinZ!=0.0f || vp.MaxZ!=1.0f) return D3DERR_NOTAVAILABLE;
    if (device->recording) {
        device->recording->viewport=TRUE;
        device->recording->vp=vp;
        return D3D_OK;
    }
    const HRESULT admitted=require_viewport(device);
    if (FAILED(admitted)) return admitted;
    if (D3D9_RUNTIME && device->viewport.X==vp.X && device->viewport.Y==vp.Y &&
        device->viewport.Width==vp.Width && device->viewport.Height==vp.Height &&
        device->viewport.MinZ==vp.MinZ && device->viewport.MaxZ==vp.MaxZ) return D3D_OK;
    const struct legacy_viewport payload={vp.X,vp.Y,vp.Width,vp.Height};
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){
        .command=LEGACY_VIEWPORT,.resource=device->target,.width=sizeof(payload),.bytes=sizeof(payload),
        .address=(UINT64)(UINT_PTR)&payload}));
    if (SUCCEEDED(hr)) device->viewport=vp;
    return hr;
}
static HRESULT WINAPI device_GetViewport(IDirect3DDevice9 *iface,D3DVIEWPORT9 *viewport)
{
    if (!viewport) return D3DERR_INVALIDCALL;
    struct fixture_device *device=device_impl(iface);
    const HRESULT hr=require_viewport(device);
    if (SUCCEEDED(hr)) *viewport=device->viewport;
    return hr;
}
static HRESULT WINAPI device_Clear(IDirect3DDevice9 *iface,DWORD count,const D3DRECT *rects,DWORD flags,
        D3DCOLOR color,float z,DWORD stencil)
{
    struct fixture_device *device=device_impl(iface);
    if (count || rects || !flags || (flags&~(D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL)))
        return D3DERR_INVALIDCALL;
    struct legacy_request q={.command=LEGACY_CLEAR,.resource=device->target,.color=color};
    if (flags&(D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL)) {
        if (!device->depth_bound) return D3DERR_INVALIDCALL;
        q.command=LEGACY_CLEAR_DEPTH;
        q.width=flags|((stencil&255)<<8);
        if (flags&D3DCLEAR_ZBUFFER) {
            if (!(z>=0.f && z<=1.f)) return D3DERR_INVALIDCALL;
            q.height=(DWORD)((double)z*16777215.0+0.5);
        }
    }
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,q));
    if (SUCCEEDED(hr) && !device->render_texture && (flags&D3DCLEAR_TARGET)) device->initialized=TRUE;
    return hr;
}
static HRESULT WINAPI device_DrawPrimitiveUP(IDirect3DDevice9 *iface,D3DPRIMITIVETYPE kind,UINT count,
        const void *vertices,UINT stride)
{
    struct fixture_device *device=device_impl(iface);
    if (D3D9_RUNTIME && (separate_streams(device) || kind!=D3DPT_TRIANGLELIST || device->textures[0] || device->render_texture ||
        device->state.rs[D3DRS_CULLMODE]!=D3DCULL_NONE ||
        (draw_layout(device)==XYZ_FVF && (device->state.rs[D3DRS_LIGHTING] || stride!=16 || count>65536/48 ||
          (device->state.rs[D3DRS_ZENABLE] && device->state.rs[D3DRS_ZFUNC]!=D3DCMP_LESSEQUAL))) ||
        (draw_layout(device)!=XYZ_FVF && (draw_layout(device)!=LEGACY_FVF || count!=1))))
        return draw_user(device,kind,0,0,count,NULL,D3DFMT_UNKNOWN,vertices,stride);
    if (!device->scene || device->state.rs[D3DRS_CULLMODE]!=D3DCULL_NONE || (!device->initialized && !device->render_texture) ||
        kind!=D3DPT_TRIANGLELIST || !count || !vertices) return D3DERR_INVALIDCALL;
    struct legacy_request q={.resource=device->target};
    if (draw_layout(device)==XYZ_FVF) {
        if (device->state.rs[D3DRS_LIGHTING] || count>65536/48 || stride!=16) return D3DERR_INVALIDCALL;
        device->xyz.vertices=(UINT_PTR)vertices;
        q.command=LEGACY_DRAW_XYZ;
        q.width=count;
        q.height=device->depth_bound && device->state.rs[D3DRS_ZENABLE] ? (device->state.rs[D3DRS_ZWRITEENABLE] ? 3 : 1) : 0;
        q.address=(UINT_PTR)&device->xyz;
        q.bytes=sizeof(device->xyz.matrix)+count*48;
    } else {
        if (draw_layout(device)!=LEGACY_FVF || count!=1 || stride!=20) return D3DERR_INVALIDCALL;
        q.command=LEGACY_DRAW;
        q.address=(UINT_PTR)vertices;
        q.bytes=60;
    }
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,q));
    device->xyz.vertices=0;
    if (SUCCEEDED(hr)) {
        bind_buffer(&device->streams[0].buffer,NULL);
        device->streams[0].offset=device->streams[0].stride=0;
    }
    return hr;
}
static HRESULT WINAPI device_Present(IDirect3DDevice9 *iface,const RECT *src,const RECT *dst,HWND override,
        const RGNDATA *dirty)
{
    struct fixture_device *device=device_impl(iface);
    if (device->scene || src || dst || (override && override!=device->hwnd) || dirty || !device->initialized)
        return D3DERR_INVALIDCALL;
    const HRESULT hr=legacy_status(legacy_send(device->hwnd,(struct legacy_request){.command=LEGACY_PRESENT,.resource=device->target}));
    if (SUCCEEDED(hr)) device->initialized=FALSE; /* private DISCARD: caller must clear before next draw */
    return hr;
}
#include "d3d9-block.h"
#include "d3d9-query.h"
#include "d3d9-vtables.inc"

#if D3D9_RUNTIME
#define TRACE(...)
#define WARN(...)
#define FIXME(...)
#include "wine-d3d9-exports.inc"
#undef FIXME
#undef WARN
#undef TRACE
#endif

IDirect3D9 *WINAPI Direct3DCreate9(UINT sdk)
{
    if (sdk!=D3D_SDK_VERSION) return NULL;
    struct fixture_factory *factory=HeapAlloc(GetProcessHeap(),0,sizeof(*factory));
    if (!factory) return NULL;
    factory->iface.lpVtbl=&factory_vtbl;
    factory->refs=1;
    return &factory->iface;
}

#if D3D9_RUNTIME && defined(__i386__)
#include "d3dx-surface.h"
#endif
