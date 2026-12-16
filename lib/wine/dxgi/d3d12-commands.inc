/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Immutable graphics PSOs and reusable direct command lists. Captured
 * views hold resources until Reset, never caller-owned descriptors. */
struct pipeline {
    struct object obj;
    struct root *root;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11DepthStencilState *depth;
    ID3D11RasterizerState *raster;
    DXGI_FORMAT color_format,depth_format;
    UINT cb_bytes;
    ID3D11Buffer *constants;
};
static void destroy_pso(struct object *o)
{
    struct pipeline *p=(struct pipeline *)o;
    if (p->constants) ID3D11Buffer_Release(p->constants);
    if (p->raster) ID3D11RasterizerState_Release(p->raster);
    if (p->depth) ID3D11DepthStencilState_Release(p->depth);
    if (p->layout) ID3D11InputLayout_Release(p->layout);
    if (p->ps) ID3D11PixelShader_Release(p->ps);
    if (p->vs) ID3D11VertexShader_Release(p->vs);
    drop(p->root);
}
static HRESULT WINAPI dev_CreateGraphicsPipelineState(ID3D12Device *i,const D3D12_GRAPHICS_PIPELINE_STATE_DESC *desc,
                                                        REFIID id,void **out)
{
    struct device *d=(struct device *)i;
    if (out) *out=NULL;
    if (!desc || !valid_child(d,desc->pRootSignature,&root_vtbl) || !desc->VS.pShaderBytecode ||
        !desc->PS.pShaderBytecode || !desc->InputLayout.pInputElementDescs || !desc->InputLayout.NumElements)
        return E_INVALIDARG;
    if (desc->NumRenderTargets!=1 || desc->BlendState.RenderTarget[0].BlendEnable ||
        desc->BlendState.RenderTarget[0].LogicOpEnable || desc->DepthStencilState.StencilEnable ||
        desc->BlendState.RenderTarget[0].RenderTargetWriteMask!=D3D12_COLOR_WRITE_ENABLE_ALL ||
        desc->PrimitiveTopologyType!=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE || desc->NodeMask>1 ||
        desc->HS.BytecodeLength || desc->DS.BytecodeLength || desc->GS.BytecodeLength ||
        desc->SampleDesc.Count!=1 || desc->SampleDesc.Quality || desc->InputLayout.NumElements>16 ||
        desc->RasterizerState.ConservativeRaster) return E_NOTIMPL;
    struct pipeline *p=new_object(d,sizeof(*p),&pso_vtbl,destroy_pso);
    if (!p) return E_OUTOFMEMORY;
    p->root=(struct root *)desc->pRootSignature;
    retain(p->root);
    p->color_format=desc->RTVFormats[0];
    p->depth_format=desc->DepthStencilState.DepthEnable ? desc->DSVFormat : DXGI_FORMAT_UNKNOWN;
    HRESULT hr=ID3D11Device_CreateVertexShader(d->gfx,desc->VS.pShaderBytecode,desc->VS.BytecodeLength,NULL,&p->vs);
    if (SUCCEEDED(hr)) hr=ID3D11Device_CreatePixelShader(d->gfx,desc->PS.pShaderBytecode,desc->PS.BytecodeLength,NULL,&p->ps);
    STATIC_ASSERT(sizeof(D3D11_INPUT_ELEMENT_DESC)==sizeof(D3D12_INPUT_ELEMENT_DESC));
    if (SUCCEEDED(hr)) hr=ID3D11Device_CreateInputLayout(d->gfx,(const D3D11_INPUT_ELEMENT_DESC *)desc->InputLayout.pInputElementDescs,
        desc->InputLayout.NumElements,desc->VS.pShaderBytecode,desc->VS.BytecodeLength,&p->layout);
    D3D11_DEPTH_STENCIL_DESC ds={.DepthEnable=desc->DepthStencilState.DepthEnable,
        .DepthWriteMask=(D3D11_DEPTH_WRITE_MASK)desc->DepthStencilState.DepthWriteMask,
        .DepthFunc=(D3D11_COMPARISON_FUNC)desc->DepthStencilState.DepthFunc};
    D3D11_RASTERIZER_DESC rs={.FillMode=(D3D11_FILL_MODE)desc->RasterizerState.FillMode,
        .CullMode=(D3D11_CULL_MODE)desc->RasterizerState.CullMode,
        .FrontCounterClockwise=desc->RasterizerState.FrontCounterClockwise,
        .DepthClipEnable=desc->RasterizerState.DepthClipEnable};
    if (SUCCEEDED(hr)) hr=ID3D11Device_CreateDepthStencilState(d->gfx,&ds,&p->depth);
    if (SUCCEEDED(hr)) hr=ID3D11Device_CreateRasterizerState(d->gfx,&rs,&p->raster);
    if (FAILED(hr)) { drop(p); return hr; }
    return publish(p,id,out);
}

struct bindings {
    struct pipeline *pso;
    struct root *root;
    struct resource *target,*depth;
    D3D12_GPU_VIRTUAL_ADDRESS cb;
    D3D12_VERTEX_BUFFER_VIEW vb;
    D3D12_INDEX_BUFFER_VIEW ib;
    D3D12_PRIMITIVE_TOPOLOGY topology;
    D3D12_VIEWPORT viewport;
    D3D12_RECT scissor;
};
enum operation { BARRIER,CLEAR_RT,CLEAR_DS,DRAW,COPY_TEXTURE };
struct command {
    enum operation op;
    struct resource *resource;
    union {
        struct { D3D12_RESOURCE_STATES before,after; } transition;
        struct { struct resource *dst; UINT64 offset; UINT pitch; D3D12_BOX box; } copy;
        FLOAT color[4];
        struct { UINT flags; FLOAT depth; UINT8 stencil; } clear;
        struct {
            struct bindings state;
            struct resource *vertices,*indices,*constants;
            UINT count,first;
            INT base;
        } draw;
    };
};
struct command_list {
    struct object obj;
    struct allocator *allocator;
    BOOL recording;
    HRESULT error;
    struct bindings now;
    struct command *commands;
    UINT count,capacity;
};
static void clear_bindings(struct bindings *b)
{
    drop(b->pso); drop(b->root); drop(b->target); drop(b->depth);
    memset(b,0,sizeof(*b));
}
static void clear_commands(struct command_list *list)
{
    if (list->recording) InterlockedExchange(&list->allocator->recording,0);
    list->recording=FALSE;
    drop(list->allocator);
    list->allocator=NULL;
    clear_bindings(&list->now);
    for (UINT n=0;n<list->count;n++) {
        struct command *cmd=list->commands+n;
        if (cmd->op==DRAW) {
            clear_bindings(&cmd->draw.state);
            drop(cmd->draw.vertices); drop(cmd->draw.indices); drop(cmd->draw.constants);
        }
        if (cmd->op==COPY_TEXTURE) drop(cmd->copy.dst);
        drop(cmd->resource);
    }
    list->count=0;
}
static void destroy_list(struct object *o)
{
    struct command_list *list=(struct command_list *)o;
    clear_commands(list);
    release_mem(list->commands);
}
static void list_error(ID3D12GraphicsCommandList *i,HRESULT error)
{
    struct command_list *list=(struct command_list *)i;
    if (!list->error) list->error=error;
}
static struct command *record(ID3D12GraphicsCommandList *i,enum operation op)
{
    struct command_list *l=(struct command_list *)i;
    if (!l->recording) { list_error(i,E_FAIL); return NULL; }
    if (l->error) return NULL;
    if (l->count==l->capacity) {
        UINT cap=l->count ? 2*l->count : 16;
        if (cap>262144) { list_error(i,E_OUTOFMEMORY); return NULL; }
        SIZE_T size=cap*sizeof(*l->commands);
        struct command *p=l->commands ? HeapReAlloc(GetProcessHeap(),0,l->commands,size) : allocate(size);
        if (!p) { list_error(i,E_OUTOFMEMORY); return NULL; }
        l->commands=p;
        l->capacity=cap;
    }
    struct command *cmd=l->commands+l->count++;
    memset(cmd,0,sizeof(*cmd));
    cmd->op=op;
    return cmd;
}
static D3D12_COMMAND_LIST_TYPE WINAPI list_GetType(ID3D12GraphicsCommandList *i)
{ return D3D12_COMMAND_LIST_TYPE_DIRECT; }
static HRESULT WINAPI list_Close(ID3D12GraphicsCommandList *i)
{
    struct command_list *l=(struct command_list *)i;
    if (!l->recording) return E_FAIL;
    l->recording=FALSE;
    InterlockedExchange(&l->allocator->recording,0);
    clear_bindings(&l->now);
    return l->error;
}
static HRESULT WINAPI list_Reset(ID3D12GraphicsCommandList *i,ID3D12CommandAllocator *allocator,ID3D12PipelineState *initial)
{
    struct command_list *l=(struct command_list *)i;
    if (l->recording) return E_FAIL;
    if (!valid_child(l->obj.device,allocator,&alloc_vtbl) ||
        (initial && !valid_child(l->obj.device,initial,&pso_vtbl))) return E_INVALIDARG;
    if (InterlockedCompareExchange(&((struct allocator *)allocator)->recording,1,0)) return E_INVALIDARG;
    retain(allocator);
    if (initial) retain(initial);
    clear_commands(l);
    l->allocator=(struct allocator *)allocator;
    l->now.pso=(struct pipeline *)initial;
    l->recording=TRUE;
    l->error=S_OK;
    return S_OK;
}
static HRESULT WINAPI dev_CreateCommandList(ID3D12Device *i,UINT mask,D3D12_COMMAND_LIST_TYPE type,
        ID3D12CommandAllocator *allocator,ID3D12PipelineState *initial,REFIID id,void **out)
{
    if (out) *out=NULL;
    if (mask>1 || type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_NOTIMPL;
    struct command_list *l=new_object((struct device *)i,sizeof(*l),&list_vtbl,destroy_list);
    if (!l) return E_OUTOFMEMORY;
    HRESULT hr=list_Reset((ID3D12GraphicsCommandList *)l,allocator,initial);
    if (FAILED(hr)) { drop(l); return hr; }
    return publish(l,id,out);
}
static void WINAPI list_SetPipelineState(ID3D12GraphicsCommandList *i,ID3D12PipelineState *p)
{
    struct command_list *l=(struct command_list *)i;
    if (!valid_child(l->obj.device,p,&pso_vtbl)) return list_error(i,E_INVALIDARG);
    retain(p); drop(l->now.pso); l->now.pso=(struct pipeline *)p;
}
static void WINAPI list_SetGraphicsRootSignature(ID3D12GraphicsCommandList *i,ID3D12RootSignature *root)
{
    struct command_list *l=(struct command_list *)i;
    if (!valid_child(l->obj.device,root,&root_vtbl)) return list_error(i,E_INVALIDARG);
    if (root==(ID3D12RootSignature *)l->now.root) return;
    retain(root); drop(l->now.root); l->now.root=(struct root *)root;
    l->now.cb=0;
}
static void WINAPI list_SetGraphicsRootConstantBufferView(ID3D12GraphicsCommandList *i,UINT index,UINT64 address)
{
    struct bindings *b=&((struct command_list *)i)->now;
    if (!b->root || b->root->cbv!=index || index || (address&255)) return list_error(i,E_INVALIDARG);
    b->cb=address;
}
static void WINAPI list_RSSetViewports(ID3D12GraphicsCommandList *i,UINT n,const D3D12_VIEWPORT *v)
{
    if (n!=1 || !v) return list_error(i,E_INVALIDARG);
    ((struct command_list *)i)->now.viewport=*v;
}
static void WINAPI list_RSSetScissorRects(ID3D12GraphicsCommandList *i,UINT n,const D3D12_RECT *r)
{
    if (n!=1 || !r) return list_error(i,E_INVALIDARG);
    ((struct command_list *)i)->now.scissor=*r;
}
static void WINAPI list_IASetPrimitiveTopology(ID3D12GraphicsCommandList *i,D3D12_PRIMITIVE_TOPOLOGY topology)
{ ((struct command_list *)i)->now.topology=topology; }
static void WINAPI list_IASetVertexBuffers(ID3D12GraphicsCommandList *i,UINT first,UINT n,const D3D12_VERTEX_BUFFER_VIEW *v)
{
    if (!n) return;
    if (first || n!=1 || !v) return list_error(i,E_INVALIDARG);
    ((struct command_list *)i)->now.vb=*v;
}
static void WINAPI list_IASetIndexBuffer(ID3D12GraphicsCommandList *i,const D3D12_INDEX_BUFFER_VIEW *v)
{ ((struct command_list *)i)->now.ib=v ? *v : (D3D12_INDEX_BUFFER_VIEW){0}; }
static void WINAPI list_OMSetRenderTargets(ID3D12GraphicsCommandList *i,UINT count,
        const D3D12_CPU_DESCRIPTOR_HANDLE *targets,BOOL contiguous,const D3D12_CPU_DESCRIPTOR_HANDLE *depth)
{
    struct command_list *l=(struct command_list *)i;
    if (count>1 || (count && !targets)) return list_error(i,E_INVALIDARG);
    drop(l->now.target);
    drop(l->now.depth);
    l->now.target=count ? read_view(l->obj.device,*targets,FALSE) : NULL;
    l->now.depth=depth ? read_view(l->obj.device,*depth,TRUE) : NULL;
    if ((count && !l->now.target) || (depth && !l->now.depth)) list_error(i,E_INVALIDARG);
}
static void WINAPI list_ResourceBarrier(ID3D12GraphicsCommandList *i,UINT n,const D3D12_RESOURCE_BARRIER *barriers)
{
    struct command_list *l=(struct command_list *)i;
    if (n && !barriers) return list_error(i,E_INVALIDARG);
    for (UINT j=0;j<n;j++) {
        const D3D12_RESOURCE_BARRIER *b=barriers+j;
        if (b->Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || b->Flags ||
            (b->Transition.Subresource && b->Transition.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))
            return list_error(i,E_NOTIMPL);
        if (!valid_child(l->obj.device,b->Transition.pResource,&res_vtbl)) return list_error(i,E_INVALIDARG);
        struct command *cmd=record(i,BARRIER);
        if (!cmd) return;
        cmd->resource=(struct resource *)b->Transition.pResource;
        retain(cmd->resource);
        cmd->transition.before=b->Transition.StateBefore;
        cmd->transition.after=b->Transition.StateAfter;
    }
}
/* Record a texture-to-buffer transfer. The source box and placed footprint
 * are value types and need not survive the caller's stack frame. */
static void WINAPI list_CopyTextureRegion(ID3D12GraphicsCommandList *i,const D3D12_TEXTURE_COPY_LOCATION *dst,
        UINT x,UINT y,UINT z,const D3D12_TEXTURE_COPY_LOCATION *src,const D3D12_BOX *box)
{
    struct device *d=((struct command_list *)i)->obj.device;
    if (!dst || !src || !valid_child(d,src->pResource,&res_vtbl) ||
        !valid_child(d,dst->pResource,&res_vtbl)) return list_error(i,E_INVALIDARG);
    struct resource *from=(struct resource *)src->pResource,*to=(struct resource *)dst->pResource;
    if (src->Type!=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX ||
        dst->Type!=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT ||
        to->props.Type!=D3D12_HEAP_TYPE_READBACK || !from->texture ||
        (from->desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && from->desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM))
        return list_error(i,E_NOTIMPL);
    const D3D12_BOX b=box ? *box : (D3D12_BOX){0,0,0,(UINT)from->desc.Width,from->desc.Height,1};
    const D3D12_SUBRESOURCE_FOOTPRINT *fp=&dst->PlacedFootprint.Footprint;
    UINT64 offset=dst->PlacedFootprint.Offset;
    if (src->SubresourceIndex || z || b.front || b.back!=1 ||
        b.left>b.right || b.right>from->desc.Width || b.top>b.bottom || b.bottom>from->desc.Height ||
        fp->Format!=from->desc.Format || fp->Depth!=1 || !fp->Width || !fp->Height ||
        x>fp->Width || y>fp->Height || b.right-b.left>fp->Width-x || b.bottom-b.top>fp->Height-y ||
        offset%D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT || fp->RowPitch%D3D12_TEXTURE_DATA_PITCH_ALIGNMENT ||
        fp->RowPitch<4ull*fp->Width || !vkd3d_bound_range(offset,
            (UINT64)(fp->Height-1)*fp->RowPitch+4ull*fp->Width,to->desc.Width))
        return list_error(i,E_INVALIDARG);
    if (b.left==b.right || b.top==b.bottom) return;
    struct command *cmd=record(i,COPY_TEXTURE);
    if (!cmd) return;
    retain(from);
    retain(to);
    cmd->resource=from;
    cmd->copy.dst=to;
    cmd->copy.offset=offset+(UINT64)y*fp->RowPitch+4*x;
    cmd->copy.pitch=fp->RowPitch;
    cmd->copy.box=b;
}

static HRESULT copy_texture(struct device *d,struct command *cmd)
{
    struct resource *r=cmd->resource,*dst=cmd->copy.dst;
    if (!(r->state&D3D12_RESOURCE_STATE_COPY_SOURCE) || dst->state!=D3D12_RESOURCE_STATE_COPY_DEST)
        return E_INVALIDARG;
    /* Reuse the source's staging texture. Copy and map here, in queue order,
     * so even a persistently mapped destination is ready at the next fence. */
    if (!r->staging) {
        D3D11_TEXTURE2D_DESC desc={.Width=r->desc.Width,.Height=r->desc.Height,.MipLevels=1,.ArraySize=1,
            .Format=r->desc.Format,.SampleDesc={1,0},.Usage=D3D11_USAGE_STAGING,.CPUAccessFlags=D3D11_CPU_ACCESS_READ};
        HRESULT hr=ID3D11Device_CreateTexture2D(d->gfx,&desc,NULL,&r->staging);
        if (FAILED(hr)) return hr;
    }
    ID3D11Resource *stage=(ID3D11Resource *)r->staging;
    ID3D11DeviceContext_CopyResource(d->context,stage,(ID3D11Resource *)r->texture);
    D3D11_MAPPED_SUBRESOURCE mapped;
    HRESULT hr=ID3D11DeviceContext_Map(d->context,stage,0,D3D11_MAP_READ,0,&mapped);
    if (FAILED(hr)) return hr;
    const D3D12_BOX *b=&cmd->copy.box;
    UINT pitch=cmd->copy.pitch,size=4*(b->right-b->left),rows=b->bottom-b->top;
    BYTE *out=dst->bytes+cmd->copy.offset;
    const BYTE *in=(BYTE *)mapped.pData+mapped.RowPitch*b->top+4*b->left;
    if (pitch==size && mapped.RowPitch==size) memcpy(out,in,size*rows);
    else for (UINT j=0;j<rows;j++) memcpy(out+j*pitch,in+j*mapped.RowPitch,size);
    ID3D11DeviceContext_Unmap(d->context,stage,0);
    return S_OK;
}

static void WINAPI list_ClearRenderTargetView(ID3D12GraphicsCommandList *i,D3D12_CPU_DESCRIPTOR_HANDLE h,
        const FLOAT color[4],UINT n,const D3D12_RECT *rects)
{
    if (n || !color) return list_error(i,E_INVALIDARG);
    struct command *cmd=record(i,CLEAR_RT);
    if (!cmd) return;
    cmd->resource=read_view(((struct object *)i)->device,h,FALSE);
    if (!cmd->resource) return list_error(i,E_INVALIDARG);
    memcpy(cmd->color,color,sizeof(cmd->color));
}
static void WINAPI list_ClearDepthStencilView(ID3D12GraphicsCommandList *i,D3D12_CPU_DESCRIPTOR_HANDLE h,
        D3D12_CLEAR_FLAGS flags,FLOAT z,UINT8 stencil,UINT n,const D3D12_RECT *rects)
{
    if (n || !flags || (flags&~3)) return list_error(i,E_INVALIDARG);
    struct command *cmd=record(i,CLEAR_DS);
    if (!cmd) return;
    cmd->resource=read_view(((struct object *)i)->device,h,TRUE);
    if (!cmd->resource) return list_error(i,E_INVALIDARG);
    cmd->clear.flags=flags; cmd->clear.depth=z; cmd->clear.stencil=stencil;
}

static void record_draw(ID3D12GraphicsCommandList *i,BOOL indexed,UINT count,UINT instances,UINT first,INT base,UINT start)
{
    struct command_list *l=(struct command_list *)i;
    struct device *d=l->obj.device;
    const struct bindings *b=&l->now;
    if (!instances || !count) return;
    if (!b->pso || !b->root || b->pso->root->cbv!=b->root->cbv || !b->target ||
        b->target->desc.Format!=b->pso->color_format || !b->vb.StrideInBytes ||
        (b->pso->depth_format && (!b->depth || b->depth->desc.Format!=b->pso->depth_format)))
        return list_error(i,E_INVALIDARG);
    UINT w=b->target->desc.Width,h=b->target->desc.Height;
    if (instances!=1 || start || count%3 || b->topology!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST ||
        b->viewport.Width!=w || b->viewport.Height!=h || b->viewport.TopLeftX || b->viewport.TopLeftY ||
        b->viewport.MinDepth || b->viewport.MaxDepth!=1 || b->scissor.left>0 || b->scissor.top>0 ||
        b->scissor.right<(INT)w || b->scissor.bottom<(INT)h) return list_error(i,E_NOTIMPL);
    if (b->depth && (b->depth->desc.Width!=w || b->depth->desc.Height!=h)) return list_error(i,E_INVALIDARG);
    if (b->vb.StrideInBytes>2048 || (b->vb.StrideInBytes&3) || (UINT64)count*b->vb.StrideInBytes>65536)
        return list_error(i,E_NOTIMPL);
    UINT step=indexed ? (b->ib.Format==DXGI_FORMAT_R16_UINT ? 2 : b->ib.Format==DXGI_FORMAT_R32_UINT ? 4 : 0)
                      : b->vb.StrideInBytes;
    if (!step || (UINT64)first+count>(indexed ? b->ib.SizeInBytes : b->vb.SizeInBytes)/step)
        return list_error(i,E_INVALIDARG);
    struct command *cmd=record(i,DRAW);
    if (!cmd) return;
    cmd->draw.state=*b;
    retain(b->pso); retain(b->root); retain(b->target); if (b->depth) retain(b->depth);
    cmd->draw.count=count;
    cmd->draw.first=first;
    cmd->draw.base=base;
    cmd->draw.vertices=find_buffer(d,b->vb.BufferLocation,b->vb.SizeInBytes);
    if (indexed) cmd->draw.indices=find_buffer(d,b->ib.BufferLocation,b->ib.SizeInBytes);
    if (b->cb) cmd->draw.constants=find_buffer(d,b->cb,16);
    if (!cmd->draw.vertices || (indexed && !cmd->draw.indices) || (b->root->cbv==0 && !cmd->draw.constants))
        list_error(i,E_INVALIDARG);
}
static void WINAPI list_DrawInstanced(ID3D12GraphicsCommandList *i,UINT count,UINT instances,UINT first,UINT start)
{ record_draw(i,FALSE,count,instances,first,0,start); }
static void WINAPI list_DrawIndexedInstanced(ID3D12GraphicsCommandList *i,UINT count,UINT instances,UINT first,INT base,UINT start)
{ record_draw(i,TRUE,count,instances,first,base,start); }

static HRESULT prepare_constants(struct pipeline *p,struct resource *r,UINT offset)
{
    struct device *d=p->obj.device;
    UINT bytes=min(65536,r->desc.Width-offset)&~15u;
    if (p->constants && p->cb_bytes!=bytes) {
        ID3D11Buffer_Release(p->constants);
        p->constants=NULL;
    }
    if (!p->constants) {
        D3D11_BUFFER_DESC desc={.ByteWidth=bytes,.Usage=D3D11_USAGE_DEFAULT,.BindFlags=D3D11_BIND_CONSTANT_BUFFER};
        HRESULT hr=ID3D11Device_CreateBuffer(d->gfx,&desc,NULL,&p->constants);
        if (FAILED(hr)) return hr;
        p->cb_bytes=bytes;
    }
    ID3D11DeviceContext_UpdateSubresource(d->context,(ID3D11Resource *)p->constants,0,NULL,r->bytes+offset,0,0);
    return S_OK;
}
/* The preview has a non-indexed WebGPU draw operation. Expand only the
 * referenced vertices for indexed lists, after validating every index. */
static HRESULT indexed_stream(struct command *cmd,ID3D11Buffer **out)
{
    const struct bindings *b=&cmd->draw.state;
    struct resource *ib=cmd->draw.indices,*vb=cmd->draw.vertices;
    const BYTE *indices=ib->bytes+(b->ib.BufferLocation-ib->address);
    const BYTE *vertices=vb->bytes+(b->vb.BufferLocation-vb->address);
    UINT stride=b->vb.StrideInBytes,n=cmd->draw.count;
    BYTE *expanded=allocate(n*stride);
    if (!expanded) return E_OUTOFMEMORY;
    for (UINT k=0;k<n;k++) {
        UINT j=k+cmd->draw.first;
        INT64 index=(INT64)cmd->draw.base+(b->ib.Format==DXGI_FORMAT_R16_UINT ?
            ((const UINT16 *)indices)[j] : ((const UINT32 *)indices)[j]);
        if (index<0 || index>=b->vb.SizeInBytes/stride) { release_mem(expanded); return E_INVALIDARG; }
        memcpy(expanded+k*stride,vertices+index*stride,stride);
    }
    D3D11_BUFFER_DESC desc={.ByteWidth=n*stride,.Usage=D3D11_USAGE_IMMUTABLE,.BindFlags=D3D11_BIND_VERTEX_BUFFER};
    D3D11_SUBRESOURCE_DATA data={.pSysMem=expanded};
    HRESULT hr=ID3D11Device_CreateBuffer(vb->obj.device->gfx,&desc,&data,out);
    release_mem(expanded);
    return hr;
}
static HRESULT draw_command(struct device *d,struct command *cmd)
{
    struct bindings *b=&cmd->draw.state;
    struct resource *vb=cmd->draw.vertices,*cb=cmd->draw.constants;
    struct pipeline *p=b->pso;
    ID3D11DeviceContext *c=d->context;
    if (b->target->state!=D3D12_RESOURCE_STATE_RENDER_TARGET ||
        (b->depth && b->depth->state!=D3D12_RESOURCE_STATE_DEPTH_WRITE)) return E_INVALIDARG;
    HRESULT hr;
    if (cb && FAILED(hr=prepare_constants(p,cb,b->cb-cb->address))) return hr;
    ID3D11Buffer *vertex=NULL;
    UINT offset=0,stride=b->vb.StrideInBytes;
    if (cmd->draw.indices) hr=indexed_stream(cmd,&vertex);
    else hr=stream_buffer(vb,b->vb.BufferLocation-vb->address+cmd->draw.first*stride,
        cmd->draw.count*stride,&vertex);
    if (FAILED(hr)) return hr;
    ID3D11DeviceContext_IASetInputLayout(c,p->layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(c,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(c,0,1,&vertex,&stride,&offset);
    ID3D11DeviceContext_VSSetShader(c,p->vs,NULL,0);
    ID3D11DeviceContext_PSSetShader(c,p->ps,NULL,0);
    ID3D11DeviceContext_VSSetConstantBuffers(c,0,1,&p->constants);
    ID3D11DeviceContext_PSSetConstantBuffers(c,0,1,&p->constants);
    ID3D11DeviceContext_OMSetRenderTargets(c,1,&b->target->rtv,b->depth ? b->depth->dsv : NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c,p->depth,0);
    ID3D11DeviceContext_RSSetState(c,p->raster);
    ID3D11DeviceContext_RSSetViewports(c,1,(const D3D11_VIEWPORT *)&b->viewport);
    ID3D11DeviceContext_Draw(c,cmd->draw.count,0);
    if (cmd->draw.indices) ID3D11Buffer_Release(vertex);
    return ID3D11Device_GetDeviceRemovedReason(d->gfx);
}
static HRESULT execute(struct device *d,struct command *cmd)
{
    struct resource *r=cmd->resource;
    switch (cmd->op) {
    case BARRIER:
        if (r->state!=cmd->transition.before) return E_INVALIDARG;
        r->state=cmd->transition.after;
        break;
    case CLEAR_RT:
        if (r->state!=D3D12_RESOURCE_STATE_RENDER_TARGET) return E_INVALIDARG;
        ID3D11DeviceContext_ClearRenderTargetView(d->context,r->rtv,cmd->color);
        break;
    case CLEAR_DS:
        if (r->state!=D3D12_RESOURCE_STATE_DEPTH_WRITE) return E_INVALIDARG;
        ID3D11DeviceContext_ClearDepthStencilView(d->context,r->dsv,cmd->clear.flags,cmd->clear.depth,cmd->clear.stencil);
        break;
    case DRAW: return draw_command(d,cmd);
    case COPY_TEXTURE: return copy_texture(d,cmd);
    }
    return S_OK;
}
static void WINAPI queue_ExecuteCommandLists(ID3D12CommandQueue *i,UINT n,ID3D12CommandList *const *lists)
{
    struct device *d=((struct object *)i)->device;
    AcquireSRWLockExclusive(&d->submit_lock);
    for (UINT j=0;j<n && !d->removed;j++) {
        struct command_list *l=lists ? (struct command_list *)lists[j] : NULL;
        if (!valid_child(d,l,&list_vtbl) || l->recording || l->error) { fail_device(d,E_INVALIDARG); break; }
        for (UINT k=0;k<l->count;k++) {
            HRESULT hr=execute(d,l->commands+k);
            if (FAILED(hr)) { fail_device(d,hr); break; }
        }
    }
    ReleaseSRWLockExclusive(&d->submit_lock);
}
