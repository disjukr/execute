/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine wined3d/stateblock.c defines the vertex and pixel subsets. Recording
 * never changes live device state. Keep bindings alive until recapture or
 * release, even when the caller drops all of its own references. */
static const IDirect3DStateBlock9Vtbl block_vtbl;
static struct fixture_block *block_impl(IDirect3DStateBlock9 *iface)
{ return CONTAINING_RECORD(iface,struct fixture_block,iface); }
static void block_destroy(struct fixture_block *block)
{
    block_hold(&block->vertex_decl,NULL);
    for (UINT i=0;i<ARRAYSIZE(block->tex);++i) block_hold(&block->tex[i],NULL);
    for (UINT i=0;i<MAX_STREAMS;++i) block_hold(&block->vb[i],NULL);
    block_hold(&block->ib,NULL);
    HeapFree(GetProcessHeap(),0,block);
}
static ULONG WINAPI block_AddRef(IDirect3DStateBlock9 *iface)
{ return InterlockedIncrement(&block_impl(iface)->refs); }
static ULONG WINAPI block_Release(IDirect3DStateBlock9 *iface)
{
    struct fixture_block *block=block_impl(iface);
    ULONG refs=InterlockedDecrement(&block->refs);
    if (!refs) {
        struct fixture_device *dev=block->device;
        block_destroy(block);
        device_Release(&dev->iface);
    }
    return refs;
}
static HRESULT WINAPI block_QueryInterface(IDirect3DStateBlock9 *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_guid(iid,&unknown_iid) && !equal_guid(iid,&IID_IDirect3DStateBlock9)) return E_NOINTERFACE;
    block_AddRef(iface);
    *out=iface;
    return D3D_OK;
}
static HRESULT WINAPI block_GetDevice(IDirect3DStateBlock9 *iface,IDirect3DDevice9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=&block_impl(iface)->device->iface;
    device_AddRef(*out);
    return D3D_OK;
}
static HRESULT WINAPI block_Capture(IDirect3DStateBlock9 *iface)
{
    struct fixture_block *b=block_impl(iface);
    struct fixture_device *dev=b->device;
    if (dev->recording) return D3DERR_INVALIDCALL;
    if (b->all_lights) __movsb((BYTE *)&b->state,(const BYTE *)&dev->state,sizeof(b->state));
    else {
        const SIZE_T skip=sizeof(b->state.lights);
        __movsb((BYTE *)&b->state+skip,(const BYTE *)&dev->state+skip,sizeof(b->state)-skip);
        for (UINT i=0;i<ARRAYSIZE(b->lights);++i) if (b->lights[i]) {
            struct fixed_light *l=lookup_light(&dev->state,b->state.lights[i].index,FALSE);
            if (l) b->state.lights[i]=*l;
        }
    }
    __movsb((BYTE *)b->matrix,(const BYTE *)dev->xyz.matrix,sizeof(b->matrix));
    b->vp=dev->viewport;
    b->rect=dev->scissor;
    if (b->decl) {
        b->fvf=dev->fvf;
        block_hold(&b->vertex_decl,dev->declaration);
    }
    for (UINT i=0;i<ARRAYSIZE(b->tex);++i)
        if (b->textures[i]) block_hold(&b->tex[i],dev->textures[i]);
    for (UINT i=0;i<MAX_STREAMS;++i) if (b->streams&(1u<<i)) {
        b->offset[i]=dev->streams[i].offset;
        b->stride[i]=dev->streams[i].stride;
        block_hold(&b->vb[i],dev->streams[i].buffer);
    }
    if (b->indices) block_hold(&b->ib,dev->indices);
    return D3D_OK;
}
static HRESULT WINAPI block_Apply(IDirect3DStateBlock9 *iface)
{
    struct fixture_block *b=block_impl(iface);
    struct fixture_device *dev=b->device;
    if (dev->recording) return D3DERR_INVALIDCALL;
    HRESULT hr;
    for (UINT i=0;i<ARRAYSIZE(b->rs);++i)
        if (b->rs[i] && dev->state.rs[i]!=b->state.rs[i] &&
            FAILED(hr=device_SetRenderState(&dev->iface,i,b->state.rs[i]))) return hr;
    if (b->scissor && (dev->scissor.left!=b->rect.left || dev->scissor.top!=b->rect.top ||
        dev->scissor.right!=b->rect.right || dev->scissor.bottom!=b->rect.bottom) &&
        FAILED(hr=device_SetScissorRect(&dev->iface,&b->rect))) return hr;
    if (b->viewport && (dev->viewport.X!=b->vp.X || dev->viewport.Y!=b->vp.Y ||
        dev->viewport.Width!=b->vp.Width || dev->viewport.Height!=b->vp.Height ||
        dev->viewport.MinZ!=b->vp.MinZ || dev->viewport.MaxZ!=b->vp.MaxZ) &&
        FAILED(hr=device_SetViewport(&dev->iface,&b->vp))) return hr;
    for (UINT i=0;i<ARRAYSIZE(b->sampler);++i)
        for (UINT j=0;j<ARRAYSIZE(b->sampler[i]);++j)
            if (b->sampler[i][j]) dev->state.sampler[i][j]=b->state.sampler[i][j];
    for (UINT i=0;i<ARRAYSIZE(b->stage);++i) {
        for (UINT j=0;j<ARRAYSIZE(b->stage[i]);++j)
            if (b->stage[i][j]) dev->state.stage[i][j]=b->state.stage[i][j];
        if (b->transforms&(8u<<i)) dev->state.texture_matrix[i]=b->state.texture_matrix[i];
    }
    for (UINT i=0;i<3;++i)
        if (b->transforms&(1u<<i)) dev->xyz.matrix[i]=b->matrix[i];
    if (b->material) dev->state.material=b->state.material;
    for (UINT i=0;i<ARRAYSIZE(b->lights);++i) {
        const struct fixed_light *l=b->state.lights+i;
        if (!l->defined) continue;
        if ((b->all_lights || (b->lights[i]&1)) &&
            FAILED(hr=device_SetLight(&dev->iface,l->index,&l->value))) return hr;
        if ((b->all_lights || (b->lights[i]&2)) &&
            FAILED(hr=device_LightEnable(&dev->iface,l->index,l->enabled))) return hr;
    }
    if (b->decl) {
        bind_declaration(dev,(struct fixture_declaration *)b->vertex_decl);
        dev->fvf=b->fvf;
    }
    for (UINT i=0;i<ARRAYSIZE(b->tex);++i)
        if (b->textures[i]) bind_texture(dev,i,(struct fixture_texture *)b->tex[i]);
    for (UINT i=0;i<MAX_STREAMS;++i) if (b->streams&(1u<<i)) {
        bind_buffer(&dev->streams[i].buffer,(struct fixture_buffer *)b->vb[i]);
        dev->streams[i].offset=b->offset[i];
        dev->streams[i].stride=b->stride[i];
    }
    if (b->indices) bind_buffer(&dev->indices,(struct fixture_buffer *)b->ib);
    return D3D_OK;
}
static struct fixture_block *new_block(struct fixture_device *dev)
{
    struct fixture_block *b=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*b));
    if (!b) return NULL;
    b->iface.lpVtbl=&block_vtbl;
    b->refs=1;
    b->device=dev;
    return b;
}

static HRESULT WINAPI device_CreateStateBlock(IDirect3DDevice9 *iface,D3DSTATEBLOCKTYPE type,IDirect3DStateBlock9 **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out=NULL;
    struct fixture_device *dev=device_impl(iface);
    if (dev->recording || type<D3DSBT_ALL || type>D3DSBT_VERTEXSTATE) return D3DERR_INVALIDCALL;
    struct fixture_block *b=new_block(dev);
    if (!b) return E_OUTOFMEMORY;
    b->all_lights=type!=D3DSBT_PIXELSTATE;
    if (type==D3DSBT_ALL) {
        __stosb(b->rs,1,sizeof(b->rs));
        __stosb((BYTE *)b->stage,1,sizeof(b->stage));
        __stosb((BYTE *)b->sampler,1,sizeof(b->sampler));
        b->material=b->viewport=b->scissor=b->decl=b->indices=TRUE;
        b->streams=(1u<<MAX_STREAMS)-1;
        __stosb(b->textures,1,sizeof(b->textures));
        b->transforms=0x7ff;
    } else {
        BOOL vertex=type==D3DSBT_VERTEXSTATE;
        b->decl=vertex;
#define RECORD_SUBSET(kind,mask) do { \
        const DWORD *list=vertex ? vertex_states_##kind : pixel_states_##kind; \
        UINT n=vertex ? ARRAYSIZE(vertex_states_##kind) : ARRAYSIZE(pixel_states_##kind); \
        for (UINT j=0;j<n;++j) (mask)[list[j]]=1; \
    } while (0)
        RECORD_SUBSET(render,b->rs);
        for (UINT i=0;i<ARRAYSIZE(b->stage);++i) RECORD_SUBSET(texture,b->stage[i]);
        for (UINT i=0;i<ARRAYSIZE(b->sampler);++i) RECORD_SUBSET(sampler,b->sampler[i]);
#undef RECORD_SUBSET
    }
    device_AddRef(iface);
    *out=&b->iface;
    return block_Capture(*out);
}
static HRESULT WINAPI device_BeginStateBlock(IDirect3DDevice9 *iface)
{
    struct fixture_device *dev=device_impl(iface);
    if (dev->recording) return D3DERR_INVALIDCALL;
    dev->recording=new_block(dev);
    return dev->recording ? D3D_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI device_EndStateBlock(IDirect3DDevice9 *iface,IDirect3DStateBlock9 **out)
{
    struct fixture_device *dev=device_impl(iface);
    if (!out || !dev->recording) return D3DERR_INVALIDCALL;
    *out=&dev->recording->iface;
    dev->recording=NULL;
    device_AddRef(iface);
    return D3D_OK;
}
