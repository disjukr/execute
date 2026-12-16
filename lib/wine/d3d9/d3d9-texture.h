/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Keep texture storage in guest-visible mip levels. The device binding is an
 * internal reference, so it cannot form a device/texture COM reference cycle.
 * Managed and system memory levels survive a device Reset. */
#define TEXTURE_BUDGET (256u*1024*1024)
#define TEXTURE_SHADOW_BUDGET (512u*1024*1024)
#define TEXTURE_LEVELS 13
struct texture_level {
    struct fixture_surface surface;
    BYTE *pixels;
    UINT pitch,size;
    BOOL locked,readonly,dirty;
};
struct fixture_texture {
    IDirect3DTexture9 iface;
    LONG refs;
    struct fixture_device *device;
    DWORD levels,lod,priority,allocation,bindings,uploaded;
    UINT resident,used;
    struct fixture_texture *next,**link;
    struct fixed_binding binding;
    struct texture_level mip[TEXTURE_LEVELS];
};
static const IDirect3DTexture9Vtbl texture_vtbl;
static struct fixture_texture *texture_impl(IDirect3DTexture9 *iface)
{ return CONTAINING_RECORD(iface,struct fixture_texture,iface); }

/* A managed mip chain lives in system memory. Only the levels starting
 * at SetLOD consume the device's texture budget once made resident. */
static void evict_texture(struct fixture_texture *t)
{
    if (!t->resident) return;
    retire_fixed(t->device,&t->binding);
    t->binding=(struct fixed_binding){0};
    t->device->texture_bytes-=t->resident;
    t->resident=0;
    if (t->next) t->next->link=t->link;
    *t->link=t->next;
    t->link=NULL;
    t->next=NULL;
}

static HRESULT WINAPI device_EvictManagedResources(IDirect3DDevice9 *iface)
{
    struct fixture_device *dev=device_impl(iface);
    while (dev->resident) evict_texture(dev->resident);
    return D3D_OK;
}

static BOOL make_texture_room(struct fixture_device *dev,struct fixture_texture *replacing,UINT bytes)
{
    if (bytes>TEXTURE_BUDGET) return FALSE;
    UINT credit=replacing ? replacing->resident : 0;
    while (bytes>TEXTURE_BUDGET-dev->texture_bytes+credit) {
        struct fixture_texture *old=NULL;
        for (struct fixture_texture *p=dev->resident;p;p=p->next) {
            /* A prior stage of the same draw can already reference this name. */
            if (replacing && (p==replacing || p->bindings)) continue;
            if (!old || p->priority<old->priority ||
                (p->priority==old->priority && dev->texture_use-p->used>dev->texture_use-old->used))
                old=p;
        }
        if (!old) return FALSE;
        evict_texture(old);
    }
    return TRUE;
}

static void commit_residency(struct fixture_texture *t,UINT bytes)
{
    struct fixture_device *dev=t->device;
    if (!t->resident) {
        t->link=&dev->resident;
        t->next=dev->resident;
        if (t->next) t->next->link=&t->next;
        dev->resident=t;
    }
    dev->texture_bytes=dev->texture_bytes-t->resident+bytes;
    t->resident=bytes;
}

static void destroy_texture(struct fixture_texture *texture)
{
    if (texture->mip[0].surface.desc.Pool==D3DPOOL_DEFAULT) {
        retire_fixed(texture->device,&texture->binding);
        texture->device->texture_bytes-=texture->allocation;
    } else {
        evict_texture(texture);
        texture->device->shadow_bytes-=texture->allocation;
    }
    UINT allocations=texture_block_bytes(texture->mip[0].surface.desc.Format) ? 1 : texture->levels;
    for (UINT i=0;i<allocations;i++)
        if (texture->mip[i].pixels) HeapFree(GetProcessHeap(),0,texture->mip[i].pixels);
    HeapFree(GetProcessHeap(),0,texture);
}
static void bind_texture(struct fixture_device *dev,UINT slot,struct fixture_texture *next)
{
    struct fixture_texture *old=dev->textures[slot];
    if (old==next) return;
    dev->textures[slot]=next;
    if (next) ++next->bindings;
    if (old && !--old->bindings && !old->refs) destroy_texture(old);
}
static void unbind_textures(struct fixture_device *dev)
{
    for (UINT i=0;i<ARRAYSIZE(dev->textures);++i) bind_texture(dev,i,NULL);
    struct fixture_texture *t=dev->render_texture;
    dev->render_texture=NULL;
    if (t && !--t->bindings && !t->refs) destroy_texture(t);
    t=dev->depth_texture;
    dev->depth_texture=NULL;
    if (t && !--t->bindings && !t->refs) destroy_texture(t);
}
static ULONG WINAPI texture_AddRef(IDirect3DTexture9 *iface)
{
    struct fixture_texture *t=texture_impl(iface);
    LONG refs=InterlockedIncrement(&t->refs);
    if (refs==1) {
        if (t->mip[0].surface.desc.Pool==D3DPOOL_DEFAULT) ++t->device->external_buffers;
        device_AddRef(&t->device->iface);
    }
    return refs;
}
static ULONG WINAPI texture_Release(IDirect3DTexture9 *iface)
{
    struct fixture_texture *t=texture_impl(iface);
    struct fixture_device *dev=t->device;
    LONG refs=InterlockedDecrement(&t->refs);
    if (!refs) {
        if (t->mip[0].surface.desc.Pool==D3DPOOL_DEFAULT) --dev->external_buffers;
        if (!t->bindings) destroy_texture(t);
        device_Release(&dev->iface);
    }
    return refs;
}
static HRESULT WINAPI texture_QueryInterface(IDirect3DTexture9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DResource9) &&
        !equal_guid(iid,&IID_IDirect3DBaseTexture9) && !equal_guid(iid,&IID_IDirect3DTexture9))
        return E_NOINTERFACE;
    *out=iface;
    texture_AddRef(iface);
    return S_OK;
}
static HRESULT WINAPI texture_GetDevice(IDirect3DTexture9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&texture_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static D3DRESOURCETYPE WINAPI texture_GetType(IDirect3DTexture9 *iface) { return D3DRTYPE_TEXTURE; }
static DWORD WINAPI texture_GetLevelCount(IDirect3DTexture9 *iface) { return texture_impl(iface)->levels; }
static DWORD WINAPI texture_GetLOD(IDirect3DTexture9 *iface) { return texture_impl(iface)->lod; }
static DWORD WINAPI texture_SetLOD(IDirect3DTexture9 *iface,DWORD lod)
{
    struct fixture_texture *t=texture_impl(iface);
    DWORD old=t->lod;
    if (t->mip[0].surface.desc.Pool==D3DPOOL_MANAGED) t->lod=lod<t->levels ? lod : t->levels-1;
    return old;
}
static DWORD WINAPI texture_GetPriority(IDirect3DTexture9 *iface) { return texture_impl(iface)->priority; }
static DWORD WINAPI texture_SetPriority(IDirect3DTexture9 *iface,DWORD priority)
{
    struct fixture_texture *t=texture_impl(iface);
    DWORD old=t->priority;
    t->priority=priority;
    return old;
}
static D3DTEXTUREFILTERTYPE WINAPI texture_GetAutoGenFilterType(IDirect3DTexture9 *iface)
{ return D3DTEXF_NONE; }
static HRESULT WINAPI texture_GetLevelDesc(IDirect3DTexture9 *iface,UINT index,D3DSURFACE_DESC *out)
{
    struct fixture_texture *t=texture_impl(iface);
    if (!out || index>=t->levels) return D3DERR_INVALIDCALL;
    *out=t->mip[index].surface.desc;
    return D3D_OK;
}
static HRESULT WINAPI texture_GetSurfaceLevel(IDirect3DTexture9 *iface,UINT index,IDirect3DSurface9 **out)
{
    struct fixture_texture *t=texture_impl(iface);
    if (!out || index>=t->levels) return D3DERR_INVALIDCALL;
    *out=&t->mip[index].surface.iface;
    surface_AddRef(*out);
    return D3D_OK;
}
static BOOL texture_rect(const D3DSURFACE_DESC *desc,const RECT *rect)
{
    return !rect || (rect->left>=0 && rect->top>=0 && rect->top<rect->bottom &&
        rect->left<rect->right && (UINT)rect->right<=desc->Width && (UINT)rect->bottom<=desc->Height);
}
static HRESULT WINAPI texture_AddDirtyRect(IDirect3DTexture9 *iface,const RECT *rect)
{
    struct fixture_texture *t=texture_impl(iface);
    if (!texture_rect(&t->mip[0].surface.desc,rect)) return D3DERR_INVALIDCALL;
    for (UINT i=0;i<t->levels;++i) t->mip[i].dirty=TRUE;
    return D3D_OK;
}
static BOOL allocate_level(struct texture_level *mip)
{
    if (!mip->pixels)
        mip->pixels=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,mip->size);
    return !!mip->pixels;
}
static HRESULT WINAPI texture_LockRect(IDirect3DTexture9 *iface,UINT index,D3DLOCKED_RECT *lock,
        const RECT *rect,DWORD flags)
{
    struct fixture_texture *t=texture_impl(iface);
    if (!lock || index>=t->levels) return D3DERR_INVALIDCALL;
    struct texture_level *mip=t->mip+index;
    const D3DSURFACE_DESC *desc=&mip->surface.desc;
    if (mip->locked || !texture_rect(desc,rect) ||
        (desc->Pool==D3DPOOL_DEFAULT && !(desc->Usage&D3DUSAGE_DYNAMIC) &&
         !(mip->surface.standalone && !desc->Usage)) ||
        ((flags&D3DLOCK_DISCARD) && ((flags&D3DLOCK_READONLY) || !(desc->Usage&D3DUSAGE_DYNAMIC))))
        return D3DERR_INVALIDCALL;
    UINT block=texture_block_bytes(desc->Format);
    if (block && rect && (((rect->left|rect->top)&3) ||
        ((rect->right&3) && (UINT)rect->right!=desc->Width) ||
        ((rect->bottom&3) && (UINT)rect->bottom!=desc->Height))) return D3DERR_INVALIDCALL;
    if (!allocate_level(mip)) return D3DERR_OUTOFVIDEOMEMORY;
    mip->locked=TRUE;
    mip->readonly=!!(flags&(D3DLOCK_READONLY|D3DLOCK_NO_DIRTY_UPDATE));
    lock->Pitch=mip->pitch;
    UINT offset=0;
    if (rect) offset=block ? (rect->top/4)*mip->pitch+(rect->left/4)*block :
        rect->top*mip->pitch+rect->left*texture_pixel_bytes(desc->Format);
    lock->pBits=mip->pixels+offset;
    return D3D_OK;
}
static HRESULT WINAPI texture_UnlockRect(IDirect3DTexture9 *iface,UINT index)
{
    struct fixture_texture *t=texture_impl(iface);
    if (index>=t->levels || !t->mip[index].locked) return D3DERR_INVALIDCALL;
    struct texture_level *mip=t->mip+index;
    mip->locked=FALSE;
    if (!mip->readonly) mip->dirty=TRUE;
    return D3D_OK;
}
static HRESULT WINAPI surface_LockRect(IDirect3DSurface9 *iface,D3DLOCKED_RECT *out,const RECT *rect,DWORD flags)
{
    struct fixture_surface *s=surface_impl(iface);
    if (!s->texture) return D3DERR_INVALIDCALL;
    return texture_LockRect(&s->texture->iface,s->level,out,rect,flags);
}
static HRESULT WINAPI surface_UnlockRect(IDirect3DSurface9 *iface)
{
    struct fixture_surface *s=surface_impl(iface);
    if (!s->texture) return D3DERR_INVALIDCALL;
    return texture_UnlockRect(&s->texture->iface,s->level);
}
static UINT WINAPI device_GetAvailableTextureMem(IDirect3DDevice9 *iface)
{
    const UINT mb=1024*1024;
    return (TEXTURE_BUDGET-device_impl(iface)->texture_bytes+mb/2)&~(mb-1);
}

static HRESULT create_texture(IDirect3DDevice9 *iface,UINT width,UINT height,UINT levels,
        DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DTexture9 **out,HANDLE *shared,BOOL standalone)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    struct fixture_device *dev=device_impl(iface);
    if (!width || !height || width>4096 || height>4096 || (UINT)pool>D3DPOOL_SCRATCH ||
        (usage&D3DUSAGE_DYNAMIC && pool!=D3DPOOL_DEFAULT)) return D3DERR_INVALIDCALL;
    UINT bytes=texture_pixel_bytes(format),block=texture_block_bytes(format);
    BOOL depth=standalone && usage==D3DUSAGE_DEPTHSTENCIL && format==D3DFMT_D24S8;
    if (depth) bytes=4;
    if ((!bytes && !block) || shared) return D3DERR_NOTAVAILABLE;
    if (block && ((width|height)&3)) return D3DERR_INVALIDCALL;
    if (D3D9_RUNTIME && (usage==D3DUSAGE_RENDERTARGET || depth)) {
        if (pool!=D3DPOOL_DEFAULT) return D3DERR_INVALIDCALL;
        if (bytes!=4 || levels!=1) return D3DERR_NOTAVAILABLE;
    } else if (usage&~D3DUSAGE_DYNAMIC) return D3DERR_NOTAVAILABLE;
    UINT max_levels=1;
    for (UINT d=width>height ? width : height;d>1;d>>=1) ++max_levels;
    if (!levels) levels=max_levels;
    if (levels>max_levels || levels>TEXTURE_LEVELS) return D3DERR_INVALIDCALL;
    struct fixture_texture *t=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    t->iface.lpVtbl=&texture_vtbl;
    t->levels=levels;
    t->device=dev;
    for (UINT i=0;i<levels;++i) {
        struct texture_level *mip=t->mip+i;
        mip->surface.iface.lpVtbl=&surface_vtbl;
        mip->surface.texture=t;
        mip->surface.device=dev;
        mip->surface.level=i;
        mip->surface.standalone=standalone;
        mip->surface.desc=(D3DSURFACE_DESC){format,D3DRTYPE_SURFACE,usage,pool,D3DMULTISAMPLE_NONE,0,width,height};
        mip->pitch=block ? ((width+3)/4)*block : (width*bytes+3)&~3u;
        mip->size=mip->pitch*(block ? (height+3)/4 : height);
        t->allocation+=mip->size;
        if (width>1) width>>=1;
        if (height>1) height>>=1;
    }
    if (pool==D3DPOOL_DEFAULT ? !make_texture_room(dev,NULL,t->allocation)
                             : t->allocation>TEXTURE_SHADOW_BUDGET-dev->shadow_bytes) {
        HeapFree(GetProcessHeap(),0,t);
        return D3DERR_OUTOFVIDEOMEMORY;
    }
    // A compressed chain travels to the GPU as one byte span. Even a 1x1
    // mip occupies a full 4x4 block. Keep the application's own mip data.
    if (block) {
        BYTE *data=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,t->allocation);
        if (!data) {
            HeapFree(GetProcessHeap(),0,t);
            return D3DERR_OUTOFVIDEOMEMORY;
        }
        for (UINT i=0;i<levels;i++) {
            t->mip[i].pixels=data;
            data+=t->mip[i].size;
        }
    }
    if (pool==D3DPOOL_DEFAULT) dev->texture_bytes+=t->allocation;
    else dev->shadow_bytes+=t->allocation;
    texture_AddRef(&t->iface);
    *out=&t->iface;
    return D3D_OK;
}

static HRESULT WINAPI device_CreateTexture(IDirect3DDevice9 *iface,UINT width,UINT height,UINT levels,
        DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DTexture9 **out,HANDLE *shared)
{ return create_texture(iface,width,height,levels,usage,format,pool,out,shared,FALSE); }

/* Standalone surfaces share the mip allocator and binding lifetime, but
 * have no public texture container (as in Wine's d3d9_device_create_surface). */
static HRESULT create_surface(IDirect3DDevice9 *iface,UINT width,UINT height,D3DFORMAT format,
        DWORD usage,D3DPOOL pool,IDirect3DSurface9 **out,HANDLE *shared)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    if (!D3D9_RUNTIME) return D3DERR_NOTAVAILABLE;
    IDirect3DTexture9 *t;
    HRESULT hr=create_texture(iface,width,height,1,usage,format,pool,&t,shared,TRUE);
    if (FAILED(hr)) return hr;
    hr=texture_GetSurfaceLevel(t,0,out);
    texture_Release(t);
    return hr;
}
static HRESULT WINAPI device_CreateRenderTarget(IDirect3DDevice9 *iface,UINT width,UINT height,
        D3DFORMAT format,D3DMULTISAMPLE_TYPE samples,DWORD quality,BOOL lockable,
        IDirect3DSurface9 **out,HANDLE *shared)
{
    if (samples!=D3DMULTISAMPLE_NONE || quality || lockable) return D3DERR_NOTAVAILABLE;
    return create_surface(iface,width,height,format,D3DUSAGE_RENDERTARGET,D3DPOOL_DEFAULT,out,shared);
}
static HRESULT WINAPI device_CreateDepthStencilSurface(IDirect3DDevice9 *iface,UINT width,UINT height,
        D3DFORMAT format,D3DMULTISAMPLE_TYPE samples,DWORD quality,BOOL discard,
        IDirect3DSurface9 **out,HANDLE *shared)
{
    if (samples!=D3DMULTISAMPLE_NONE || quality || format!=D3DFMT_D24S8) return D3DERR_NOTAVAILABLE;
    return create_surface(iface,width,height,format,D3DUSAGE_DEPTHSTENCIL,D3DPOOL_DEFAULT,out,shared);
}
static HRESULT WINAPI device_CreateOffscreenPlainSurface(IDirect3DDevice9 *iface,UINT width,UINT height,
        D3DFORMAT format,D3DPOOL pool,IDirect3DSurface9 **out,HANDLE *shared)
{
    if (pool==D3DPOOL_MANAGED) return D3DERR_INVALIDCALL;
    if (pool!=D3DPOOL_SYSTEMMEM && pool!=D3DPOOL_SCRATCH &&
        !(D3D9_RUNTIME && pool==D3DPOOL_DEFAULT)) return D3DERR_NOTAVAILABLE;
    return create_surface(iface,width,height,format,0,pool,out,shared);
}

static HRESULT WINAPI device_GetRenderTargetData(IDirect3DDevice9 *iface,IDirect3DSurface9 *source,
        IDirect3DSurface9 *destination)
{
    struct fixture_device *dev=device_impl(iface);
    if (!source || !destination || source->lpVtbl!=&surface_vtbl || destination->lpVtbl!=&surface_vtbl)
        return D3DERR_INVALIDCALL;
    struct fixture_surface *src=surface_impl(source),*dst=surface_impl(destination);
    if (src->device!=dev || dst->device!=dev || !(src->desc.Usage&D3DUSAGE_RENDERTARGET) ||
        src->desc.MultiSampleType!=D3DMULTISAMPLE_NONE || dst->desc.Pool!=D3DPOOL_SYSTEMMEM ||
        src->desc.Format!=dst->desc.Format || src->desc.Width!=dst->desc.Width ||
        src->desc.Height!=dst->desc.Height || !dst->texture) return D3DERR_INVALIDCALL;
    if (src->desc.Format!=D3DFMT_A8R8G8B8 && src->desc.Format!=D3DFMT_X8R8G8B8)
        return D3DERR_NOTAVAILABLE;
    UINT name=0;
    if (src->texture) {
        if (src->level || src->texture->binding.target!=dev->target ||
            !(name=src->texture->binding.name)) return D3DERR_INVALIDCALL;
    } else if (src!=&dev->back[0]) return D3DERR_NOTAVAILABLE;
    struct texture_level *mip=dst->texture->mip+dst->level;
    if (mip->locked) return D3DERR_INVALIDCALL;
    if (!allocate_level(mip)) return D3DERR_OUTOFVIDEOMEMORY;
    HRESULT hr=legacy_status(legacy_send(dev->hwnd,(struct legacy_request){
        .command=LEGACY_READBACK,.resource=dev->target,.width=src->desc.Width,.height=src->desc.Height,
        .color=name|(src->desc.Format==D3DFMT_X8R8G8B8 ? 0x80000000u : 0),
        .bytes=mip->size,.address=(UINT_PTR)mip->pixels}));
    if (SUCCEEDED(hr)) mip->dirty=TRUE;
    return hr;
}

/* A bound attachment holds an internal reference only. An application can
 * drop its COM reference and reacquire the same object through the device. */
static HRESULT bind_attachment(struct fixture_device *dev,struct fixture_texture *next,BOOL depth)
{
    struct fixture_texture **slot=depth ? &dev->depth_texture : &dev->render_texture;
    struct fixture_texture *old=*slot;
    struct legacy_request q={.command=LEGACY_FIXED_TARGET,.resource=dev->target,
        .height=depth ? D3DFMT_D24S8 : 0};
    if (next) {
        const D3DSURFACE_DESC *desc=&next->mip[0].surface.desc;
        if (next->binding.target!=dev->target || !next->binding.name) {
            if (dev->next_name==0x7fffffff) return D3DERR_OUTOFVIDEOMEMORY;
            next->binding=(struct fixed_binding){++dev->next_name,dev->target};
        }
        q.width=next->binding.name;
        q.height=desc->Format;
        q.color=desc->Width|(desc->Height<<16);
    }
    HRESULT hr=legacy_status(legacy_send(dev->hwnd,q));
    if (FAILED(hr)) return hr;
    if (next) ++next->bindings;
    *slot=next;
    if (old && !--old->bindings && !old->refs) destroy_texture(old);
    return D3D_OK;
}

static HRESULT WINAPI device_GetDepthStencilSurface(IDirect3DDevice9 *iface,IDirect3DSurface9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    struct fixture_device *dev=device_impl(iface);
    if (dev->depth_texture) return texture_GetSurfaceLevel(&dev->depth_texture->iface,0,out);
    *out=dev->depth_bound ? &dev->depth.iface : NULL;
    if (!*out) return D3DERR_NOTFOUND;
    surface_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI device_SetDepthStencilSurface(IDirect3DDevice9 *iface,IDirect3DSurface9 *depth)
{
    struct fixture_device *dev=device_impl(iface);
    if (depth && depth->lpVtbl!=&surface_vtbl) return D3DERR_INVALIDCALL;
    struct fixture_surface *s=depth ? surface_impl(depth) : NULL;
    if (s && (s->device!=dev || !(s->desc.Usage&D3DUSAGE_DEPTHSTENCIL) ||
        (!s->texture && (s!=&dev->depth || !dev->auto_depth)))) return D3DERR_INVALIDCALL;
    struct fixture_texture *next=s ? s->texture : NULL,*old=dev->depth_texture;
    if (old!=next) {
        HRESULT hr=bind_attachment(dev,next,TRUE);
        if (FAILED(hr)) return hr;
    }
    dev->depth_bound=!!depth;
    return D3D_OK;
}

static HRESULT WINAPI device_SetRenderTarget(IDirect3DDevice9 *iface,DWORD index,IDirect3DSurface9 *target)
{
    struct fixture_device *dev=device_impl(iface);
    if (index || !target || target->lpVtbl!=&surface_vtbl) return D3DERR_INVALIDCALL;
    struct fixture_surface *s=surface_impl(target);
    if (s->device!=dev || !(s->desc.Usage&D3DUSAGE_RENDERTARGET) ||
        (s!=&dev->back[0] && (!s->texture || s->level))) return D3DERR_INVALIDCALL;
    UINT w=s->desc.Width,h=s->desc.Height;
    D3DVIEWPORT9 viewport={0,0,w,h,0,1};
    struct fixture_texture *next=s->texture,*old=dev->render_texture;
    if (!next && !old) return IDirect3DDevice9_SetViewport(iface,&viewport);
    HRESULT hr=bind_attachment(dev,next,FALSE);
    if (FAILED(hr)) return hr;
    dev->target_width=w; dev->target_height=h;
    dev->viewport=viewport;
    dev->scissor=(RECT){0,0,(LONG)w,(LONG)h};
    return D3D_OK;
}

static struct fixture_texture *owned_texture(struct fixture_device *dev,IDirect3DBaseTexture9 *texture)
{
    if (!texture || (const void *)texture->lpVtbl!=&texture_vtbl) return NULL;
    struct fixture_texture *t=texture_impl((IDirect3DTexture9 *)texture);
    return t->device==dev ? t : NULL;
}
static HRESULT WINAPI device_SetTexture(IDirect3DDevice9 *iface,DWORD stage,IDirect3DBaseTexture9 *base)
{
    struct fixture_device *dev=device_impl(iface);
    struct fixture_texture *t=owned_texture(dev,base);
    UINT slot=sampler_slot(stage);
    if (slot>=ARRAYSIZE(dev->textures)) return D3DERR_INVALIDCALL;
    if (base && (!t || t->mip[0].surface.desc.Pool>D3DPOOL_MANAGED)) return D3DERR_INVALIDCALL;
    if (dev->recording) {
        dev->recording->textures[slot]=TRUE;
        block_hold(&dev->recording->tex[slot],base);
        return D3D_OK;
    }
    bind_texture(dev,slot,t);
    return D3D_OK;
}
static HRESULT WINAPI device_GetTexture(IDirect3DDevice9 *iface,DWORD stage,IDirect3DBaseTexture9 **out)
{
    UINT slot=sampler_slot(stage);
    if (!out || slot>=WINED3D_MAX_COMBINED_SAMPLERS) return D3DERR_INVALIDCALL;
    struct fixture_texture *t=device_impl(iface)->textures[slot];
    *out=(IDirect3DBaseTexture9 *)t;
    if (t) texture_AddRef(&t->iface);
    return D3D_OK;
}
static HRESULT WINAPI device_UpdateTexture(IDirect3DDevice9 *iface,IDirect3DBaseTexture9 *src,
        IDirect3DBaseTexture9 *dst)
{
    struct fixture_device *dev=device_impl(iface);
    struct fixture_texture *a=owned_texture(dev,src),*b=owned_texture(dev,dst);
    if (!a || !b || a->mip[0].surface.desc.Pool!=D3DPOOL_SYSTEMMEM ||
        b->mip[0].surface.desc.Pool!=D3DPOOL_DEFAULT || a->levels<b->levels) return D3DERR_INVALIDCALL;
    UINT start=a->levels-b->levels;
    for (UINT i=0;i<b->levels;++i) {
        struct texture_level *s=a->mip+start+i,*d=b->mip+i;
        if (s->locked || d->locked || s->surface.desc.Width!=d->surface.desc.Width ||
            s->surface.desc.Height!=d->surface.desc.Height || s->surface.desc.Format!=d->surface.desc.Format)
            return D3DERR_INVALIDCALL;
        if (s->pixels && !allocate_level(d)) return D3DERR_OUTOFVIDEOMEMORY;
    }
    for (UINT i=0;i<b->levels;++i) {
        struct texture_level *s=a->mip+start+i,*d=b->mip+i;
        if (!s->pixels) continue;
        __movsb(d->pixels,s->pixels,d->size);
        d->dirty=TRUE;
    }
    return D3D_OK;
}
