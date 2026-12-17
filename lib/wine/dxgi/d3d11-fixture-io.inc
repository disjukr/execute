/*
 * Private input assembler and output merger state for the immutable
 * POSITION0 float4 + single BGRA8 render-target profile.
 * Internal pins retain backend objects, not the parent device.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
static struct fixture_buffer *find_vertex_locked(struct fixture_context *context,
        const ID3D11Buffer *candidate,UINT offset)
{
    for (struct fixture_buffer *buffer=context->device->vertex_buffers;buffer;buffer=buffer->next)
        if (candidate==&buffer->iface && buffer->refs && buffer->desc.BindFlags==D3D11_BIND_VERTEX_BUFFER && offset<=buffer->desc.ByteWidth
                && buffer->desc.ByteWidth-offset>=3u*16u)
            return buffer;
    return NULL;
}

static void WINAPI d3d_context_IASetVertexBuffers(ID3D11DeviceContext *iface,UINT start,UINT count,
        ID3D11Buffer *const *buffers,const UINT *strides,const UINT *offsets)
{
    if (start || count!=1 || !buffers) return;
    struct fixture_context *context=d3d_context_impl(iface);
    const ID3D11Buffer *candidate=*buffers;
    UINT admitted=0,offset=0;
    if (candidate)
    {
        if (!strides || !offsets || (*offsets&3u)) return;
#ifdef EXECUTE_ATLAS_DRAW
        if (!*strides || *strides>2048) return;
#else
        if (*strides!=16) return;
#endif
        offset=*offsets;
        wined3d_mutex_lock();
        struct fixture_buffer *buffer=find_vertex_locked(context,candidate,offset);
        if (buffer) admitted=buffer->resource?buffer->resource:UINT_MAX;
        wined3d_mutex_unlock();
        if (!admitted) return;
    }
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;

    struct fixture_buffer *next=NULL;
    BOOL destroy=FALSE;
    wined3d_mutex_lock();
    if (candidate && (!(next=find_vertex_locked(context,candidate,offset)) || (next->resource?next->resource:UINT_MAX)!=admitted))
    {
        wined3d_mutex_unlock();
        return;
    }
    struct fixture_buffer *old=context->bound_vertex;
    if (next!=old)
    {
        if (next) ++next->pins;
        context->bound_vertex=next;
        if (old)
        {
            --old->pins;
            destroy=buffer_can_retire_locked(old);
        }
    }
    context->vertex_stride=next ? *strides : 0;
    context->vertex_offset=offset;
    wined3d_mutex_unlock();
    if (destroy) buffer_destroy(old);
}

static void WINAPI d3d_context_IAGetVertexBuffers(ID3D11DeviceContext *iface,UINT start,UINT count,
        ID3D11Buffer **buffers,UINT *strides,UINT *offsets)
{
    if (start || count!=1) return;
    struct fixture_context *context=d3d_context_impl(iface);
    wined3d_mutex_lock();
    struct fixture_buffer *buffer=context->bound_vertex;
    if (buffers)
    {
        if (buffer) buffer_retain_locked(buffer);
        *buffers=buffer ? &buffer->iface : NULL;
    }
    if (strides) *strides=context->vertex_stride;
    if (offsets) *offsets=context->vertex_offset;
    wined3d_mutex_unlock();
}

static void WINAPI d3d_context_IASetPrimitiveTopology(ID3D11DeviceContext *iface,D3D11_PRIMITIVE_TOPOLOGY value)
{
    if (value!=D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED && value!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    wined3d_mutex_lock();
    context->topology=value;
    wined3d_mutex_unlock();
}
static void WINAPI d3d_context_IAGetPrimitiveTopology(ID3D11DeviceContext *iface,D3D11_PRIMITIVE_TOPOLOGY *out)
{
    if (!out) return;
    wined3d_mutex_lock();
    *out=d3d_context_impl(iface)->topology;
    wined3d_mutex_unlock();
}

static struct fixture_target *find_target_locked(struct fixture_context *context,const ID3D11RenderTargetView *candidate)
{
    for (struct fixture_target *view=context->device->target_views;view;view=view->next)
        if (candidate==&view->iface && view->refs && (view->surface->texture_desc.BindFlags&D3D11_BIND_RENDER_TARGET))
            return view;
    return NULL;
}

static void WINAPI d3d_context_OMSetRenderTargets(ID3D11DeviceContext *iface,UINT count,
        ID3D11RenderTargetView *const *targets,ID3D11DepthStencilView *depth)
{
    if (count>1 || (count && !targets)) return;
#ifndef EXECUTE_ATLAS_DRAW
    if (depth) return;
#endif
    struct fixture_context *context=d3d_context_impl(iface);
    const ID3D11RenderTargetView *candidate=count ? *targets : NULL;
    UINT64 admitted=0;
    if (candidate)
    {
        wined3d_mutex_lock();
        struct fixture_target *view=find_target_locked(context,candidate);
        if (view) admitted=view->generation;
        wined3d_mutex_unlock();
        if (!admitted) return;
    }
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;

    struct fixture_target *next=NULL;
    BOOL destroy=FALSE;
    wined3d_mutex_lock();
    if (candidate && (!(next=find_target_locked(context,candidate)) || next->generation!=admitted))
    {
        wined3d_mutex_unlock();
        return;
    }
#ifdef EXECUTE_ATLAS_DRAW
    struct fixture_target *next_depth=NULL,*old_depth=context->bound_depth;
    BOOL destroy_depth=FALSE;
    if (depth) {
        for (struct fixture_target *v=context->device->target_views;v;v=v->next)
            if (&v->depth==depth && v->refs && v->depth.lpVtbl==&d3d_dsv_vtbl) { next_depth=v; break; }
        if (!next_depth || (next && (next_depth->surface->desc.Width!=next->surface->desc.Width ||
                                    next_depth->surface->desc.Height!=next->surface->desc.Height))) {
            wined3d_mutex_unlock();
            return;
        }
    }
    if (next_depth!=old_depth) {
        if (next_depth) ++next_depth->pins;
        context->bound_depth=next_depth;
        if (old_depth) {
            --old_depth->pins;
            destroy_depth=target_can_retire_locked(old_depth);
        }
    }
#endif
    struct fixture_target *old=context->bound_target;
    if (old!=next)
    {
        if (next) ++next->pins;
        context->bound_target=next;
        if (old)
        {
            --old->pins;
            destroy=target_can_retire_locked(old);
        }
    }
    wined3d_mutex_unlock();
    if (destroy) target_destroy(old);
#ifdef EXECUTE_ATLAS_DRAW
    if (destroy_depth) target_destroy(old_depth);
#endif
}

static void WINAPI d3d_context_OMGetRenderTargets(ID3D11DeviceContext *iface,UINT count,
        ID3D11RenderTargetView **targets,ID3D11DepthStencilView **depth)
{
    if (count>1) return;
    struct fixture_context *context=d3d_context_impl(iface);
    wined3d_mutex_lock();
    if (depth) {
        *depth=NULL;
#ifdef EXECUTE_ATLAS_DRAW
        if (context->bound_depth) {
            target_retain_locked(context->bound_depth);
            *depth=&context->bound_depth->depth;
        }
#endif
    }
    if (count && targets) {
        struct fixture_target *view=context->bound_target;
        if (view) target_retain_locked(view);
        *targets=view ? &view->iface : NULL;
    }
    wined3d_mutex_unlock();
}

#ifdef EXECUTE_ATLAS_DRAW
#include "atlas-bindings.inc"
#endif
static void clear_bound_io(struct fixture_context *context)
{
#ifdef EXECUTE_ATLAS_DRAW
    ID3D11Buffer *empty[CONSTANT_SLOTS]={0};
    d3d_context_IASetIndexBuffer(&context->iface,NULL,DXGI_FORMAT_UNKNOWN,0);
    d3d_context_OMSetBlendState(&context->iface,NULL,NULL,UINT_MAX);
    d3d_context_OMSetDepthStencilState(&context->iface,NULL,0);
    d3d_context_RSSetState(&context->iface,NULL);
    d3d_context_RSSetScissorRects(&context->iface,0,NULL);
    ID3D11ShaderResourceView *resources[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT]={0};
    ID3D11SamplerState *samplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT]={0};
    for (UINT stage=0;stage<STAGE_COUNT;stage++) {
        set_constants(context,stage,0,CONSTANT_SLOTS,empty);
        set_resources(context,stage,0,D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT,resources);
        set_samplers(context,stage,0,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,samplers);
    }
#endif
    wined3d_mutex_lock();
    struct fixture_buffer *vertex=context->bound_vertex;
    struct fixture_target *view=context->bound_target;
    context->bound_vertex=NULL;
    context->bound_target=NULL;
    context->vertex_stride=0;
    context->vertex_offset=0;
    context->topology=D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
#ifdef EXECUTE_D3D11_DRAW_FIXTURE
#ifdef EXECUTE_ATLAS_DRAW
    struct fixture_target *depth=context->bound_depth;
    context->bound_depth=NULL;
    BOOL destroy_depth=FALSE;
    if (depth) {
        --depth->pins;
        destroy_depth=target_can_retire_locked(depth);
    }
#endif
    context->viewport_width=0;
    context->viewport_height=0;
#endif
    BOOL destroy_vertex=FALSE,destroy_view=FALSE;
    if (vertex)
    {
        --vertex->pins;
        destroy_vertex=buffer_can_retire_locked(vertex);
    }
    if (view)
    {
        --view->pins;
        destroy_view=target_can_retire_locked(view);
    }
    wined3d_mutex_unlock();
#ifdef EXECUTE_ATLAS_DRAW
    if (destroy_depth) target_destroy(depth);
#endif
    if (destroy_vertex) buffer_destroy(vertex);
    if (destroy_view) target_destroy(view);
}
