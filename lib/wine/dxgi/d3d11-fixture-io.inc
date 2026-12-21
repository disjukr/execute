/*
 * Input assembler and output merger state.
 * Internal pins retain backend objects, not the parent device.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
static struct fixture_buffer *find_vertex_locked(struct fixture_context *context,
        const ID3D11Buffer *candidate,UINT offset)
{
    for (struct fixture_buffer *buffer=context->device->vertex_buffers;buffer;buffer=buffer->next)
        if (candidate==&buffer->iface && buffer->refs && (buffer->desc.BindFlags&D3D11_BIND_VERTEX_BUFFER) &&
                offset<=buffer->desc.ByteWidth && buffer->desc.ByteWidth-offset>=(VERTEX_SLOTS==1 ? 48 : 4))
            return buffer;
    return NULL;
}

static void WINAPI d3d_context_IASetVertexBuffers(ID3D11DeviceContext *iface,UINT start,UINT count,
        ID3D11Buffer *const *buffers,const UINT *strides,const UINT *offsets)
{
    if (start>=VERTEX_SLOTS || count>VERTEX_SLOTS-start || !buffers) return;
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    struct vertex_binding next[VERTEX_SLOTS]={0};
    struct fixture_buffer *retired[VERTEX_SLOTS];
    UINT n=0;
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        if (!buffers[j]) continue;
        if (!strides || !offsets || ((strides[j]|offsets[j])&3) ||
                (VERTEX_SLOTS==1 ? strides[j]!=16 : strides[j]>2048) ||
                !(next[j].buffer=find_vertex_locked(context,buffers[j],offsets[j]))) {
            wined3d_mutex_unlock();
            return;
        }
        next[j].stride=strides[j];
        next[j].offset=offsets[j];
#ifdef EXECUTE_ATLAS_DRAW
        for (UINT k=0;k<D3D11_SO_BUFFER_SLOT_COUNT;k++)
            if (context->stream_output[k]==next[j].buffer) next[j]=(struct vertex_binding){0};
#endif
    }
    /* Pin the whole new range first. A buffer can change slots or be
     * referenced from more than one slot in a single call. */
    for (UINT j=0;j<count;j++) if (next[j].buffer) ++next[j].buffer->pins;
    for (UINT j=0;j<count;j++) {
        struct fixture_buffer *old=context->vertices[start+j].buffer;
        context->vertices[start+j]=next[j];
        if (old) {
            --old->pins;
            if (buffer_can_retire_locked(old)) retired[n++]=old;
        }
    }
    wined3d_mutex_unlock();
    for (UINT j=0;j<n;j++) buffer_destroy(retired[j]);
}

static void WINAPI d3d_context_IAGetVertexBuffers(ID3D11DeviceContext *iface,UINT start,UINT count,
        ID3D11Buffer **buffers,UINT *strides,UINT *offsets)
{
    if (start>=VERTEX_SLOTS || count>VERTEX_SLOTS-start) return;
    struct fixture_context *context=d3d_context_impl(iface);
    wined3d_mutex_lock();
    for (UINT j=0;j<count;j++) {
        struct vertex_binding slot=context->vertices[start+j];
        if (buffers) {
            if (slot.buffer) buffer_retain_locked(slot.buffer);
            buffers[j]=slot.buffer ? &slot.buffer->iface : NULL;
        }
        if (strides) strides[j]=slot.stride;
        if (offsets) offsets[j]=slot.offset;
    }
    wined3d_mutex_unlock();
}

static void WINAPI d3d_context_IASetPrimitiveTopology(ID3D11DeviceContext *iface,D3D11_PRIMITIVE_TOPOLOGY value)
{
#ifdef EXECUTE_ATLAS_DRAW
    if ((UINT)value>D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return;
#else
    if (value!=D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED && value!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
#endif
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
        if (candidate==&view->iface && view->refs && target_renderable(view))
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
        if (!next_depth || (next && (next_depth->surface->desc.Width!=target_extent(next).right ||
                                    next_depth->surface->desc.Height!=target_extent(next).bottom))) {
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
    d3d_context_SOSetTargets(&context->iface,0,NULL,NULL);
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
    struct fixture_buffer *retired[VERTEX_SLOTS];
    UINT n=0;
    for (UINT j=0;j<VERTEX_SLOTS;j++) {
        struct fixture_buffer *vertex=context->vertices[j].buffer;
        context->vertices[j]=(struct vertex_binding){0};
        if (!vertex) continue;
        --vertex->pins;
        if (buffer_can_retire_locked(vertex)) retired[n++]=vertex;
    }
    struct fixture_target *view=context->bound_target;
    context->bound_target=NULL;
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
    context->viewport=(D3D11_VIEWPORT){0};
    context->has_viewport=FALSE;
#endif
    BOOL destroy_view=FALSE;
    if (view)
    {
        --view->pins;
        destroy_view=target_can_retire_locked(view);
    }
    wined3d_mutex_unlock();
#ifdef EXECUTE_ATLAS_DRAW
    if (destroy_depth) target_destroy(depth);
#endif
    for (UINT j=0;j<n;j++) buffer_destroy(retired[j]);
    if (destroy_view) target_destroy(view);
}
