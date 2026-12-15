/*
 * Opt-in only: real non-indexed triangles, pinned SDK state and simple
 * viewport. No production D3D11 device/feature-level claims.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifdef EXECUTE_ATLAS_DRAW
#include "atlas-draw.inc"
#include "atlas-indexed.inc"
#define VIEW_LIMIT 2048
#else
#define VIEW_LIMIT 128
#endif
static void WINAPI d3d_context_RSSetViewports(ID3D11DeviceContext *iface,UINT count,
        const D3D11_VIEWPORT *viewports)
{
    if (count>1 || (count && !viewports)) return;
    UINT width=0,height=0;
    if (count)
    {
        const D3D11_VIEWPORT v=*viewports;
        if (v.TopLeftX!=0 || v.TopLeftY!=0 || v.MinDepth!=0 || v.MaxDepth!=1 ||
                !(v.Width>=1 && v.Width<=VIEW_LIMIT && v.Height>=1 && v.Height<=VIEW_LIMIT))
            return;
        width=(UINT)v.Width;
        height=(UINT)v.Height;
        if (v.Width!=width || v.Height!=height) return;
    }
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    wined3d_mutex_lock();
    context->viewport_width=width;
    context->viewport_height=height;
    wined3d_mutex_unlock();
}

static void WINAPI d3d_context_Draw(ID3D11DeviceContext *iface,UINT count,UINT first)
{
    if (!count) return;
    if (count%3) d3d_fixture_unsupported();
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    wined3d_mutex_lock();
    struct fixture_buffer *vertex=context->bound_vertex;
    struct fixture_target *view=context->bound_target;
    struct fixture_shader_child *vs=context->bound_shaders[BIND_VS],*ps=context->bound_shaders[BIND_PS],
        *layout=context->bound_shaders[BIND_LAYOUT];
    struct browser_surface *surface=view ? view->surface : NULL;
    const UINT offset=context->vertex_offset;
    const UINT stride=context->vertex_stride;
    const UINT available=vertex && stride && offset<=vertex->desc.ByteWidth ?
        (vertex->desc.ByteWidth-offset)/stride : 0;
#ifdef EXECUTE_ATLAS_DRAW
    /* A downlevel shader may be created speculatively and never drawn.
     * Compile only bound stages, never interpret them as atlas shaders. */
    for (unsigned j=0;j<2;j++) {
        struct fixture_shader_child *shader=j?ps:vs;
        if (!shader || !shader->bytecode || shader->resource) continue;
        UINT token=gfx_call((struct gfx_request){.command=GFX_CREATE_SHADER,.width=j+1,.height=1,
            .bytes=shader->bytecode_size,.address=(UINT64)(UINT_PTR)shader->bytecode});
        if (!token || token>0x7fffffff) {wined3d_mutex_unlock();d3d_fixture_unsupported();return;}
        shader->resource=token;
    }
    if (vertex && view && vs && ps && layout && (!vs->resource || !ps->resource || !layout->resource || !vertex->resource)) {
        BOOL ok=!layout->layout.count && !vs->resource && !ps->resource && !layout->resource && context->vertex_stride==16 &&
            first<=available && count<=available-first && context->topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST &&
            draw_atlas(context,vertex,surface,first,count);
        wined3d_mutex_unlock();
        if (!ok) d3d_fixture_unsupported();
        return;
    }
#endif
    if (!vertex || !view || !vs || !ps || !layout ||
#ifdef EXECUTE_ATLAS_DRAW
            !stride || (stride&3u) || context->scissoring || context->blend.BlendEnable ||
            (context->bound_depth && context->depth_state.StencilEnable) ||
#else
            stride!=16 ||
#endif
            (offset&3u) || first>available || count>available-first ||
            context->topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ||
            context->viewport_width!=surface->desc.Width || context->viewport_height!=surface->desc.Height)
    {
        wined3d_mutex_unlock();
        d3d_fixture_unsupported();
    }
    const UINT tokens[]={vs->resource,ps->resource,layout->resource,vertex->resource,offset,first,count};
    _Static_assert(sizeof(tokens)==28,"triangle fixture tokens");
    struct gfx_request request={.command=GFX_DRAW_TRIANGLE,.resource=surface->resource,
        .bytes=sizeof(tokens),.address=(UINT64)(UINT_PTR)tokens};
#ifdef EXECUTE_ATLAS_DRAW
    /* Capture constants while bindings are pinned. The queue receives one
     * immutable packet even if another thread immediately maps WRITE_DISCARD. */
    struct fixture_target *depth=context->bound_depth;
    const D3D11_DEPTH_STENCIL_DESC ds=context->depth_state;
    if (ds.DepthFunc && !ds.DepthEnable) depth=NULL;
    const D3D11_RASTERIZER_DESC raster=context->raster_state;
    UINT state=(raster.CullMode ? raster.CullMode : D3D11_CULL_BACK)<<5;
    if (raster.FrontCounterClockwise) state|=128;
    if (depth) {
        state|=ds.DepthFunc ? ds.DepthFunc : D3D11_COMPARISON_LESS;
        if (!ds.DepthFunc || ds.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL) state|=16;
    }
    const struct fixture_buffer *vc=context->constants[0][0],*pc=context->constants[1][0];
    const UINT vsize=vc ? vc->desc.ByteWidth : 0, psize=pc ? pc->desc.ByteWidth : 0;
    UINT storage[12+128];
    UINT size=48+vsize+psize;
    UINT *packet=size<=sizeof(storage) ? storage : heap_alloc(size);
    if (!packet || (vc && vc->mapped) || (pc && pc->mapped)) {
        if (packet && packet!=storage) heap_free(packet);
        wined3d_mutex_unlock();
        d3d_fixture_unsupported();
    }
    memcpy(packet,tokens,sizeof(tokens));
    packet[7]=stride;
    packet[8]=depth ? depth->surface->resource : 0;
    packet[9]=state;
    packet[10]=vsize;
    packet[11]=psize;
    if (vsize) memcpy(packet+12,vc->vertices,vsize);
    if (psize) memcpy(packet+12+vsize/4,pc->vertices,psize);
    request.command=GFX_DRAW_GEOMETRY;
    request.bytes=size;
    request.address=(UINT_PTR)packet;
    if (depth) target_retain_locked(depth);
#endif
    buffer_retain_locked(vertex);
    target_retain_locked(view);
    shader_retain_locked(vs);
    shader_retain_locked(ps);
    shader_retain_locked(layout);
    wined3d_mutex_unlock();
    UINT status=0xc000000d;
    if (!InterlockedCompareExchange(&surface->busy,2,0))
    {
        status=gfx_call(request);
        if (!status) surface->uploaded=TRUE;
        InterlockedExchange(&surface->busy,0);
    }
#ifdef EXECUTE_ATLAS_DRAW
    if (packet!=storage) heap_free(packet);
    if (depth) d3d_dsv_Release(&depth->depth);
#endif
    d3d_target_Release(&view->iface);
    d3d_buffer_Release(&vertex->iface);
    shader_release(layout);
    shader_release(ps);
    shader_release(vs);
    /* A real loss is observable via GetDeviceRemovedReason; a D3D11 void
     * Draw on such a device cannot submit. Other failures are explicit in
     * this private SDK probe rather than falsely reporting a rendered frame. */
    if (status && status!=0xc0000008) d3d_fixture_unsupported();
}
