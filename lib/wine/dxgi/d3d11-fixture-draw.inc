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
    const UINT available=vertex && offset<=vertex->desc.ByteWidth ?
        (vertex->desc.ByteWidth-offset)/16u : 0;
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
    if (!vertex || !view || !vs || !ps || !layout || context->vertex_stride!=16 ||
            (offset&3u) || first>available || count>available-first ||
            context->topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ||
            context->viewport_width!=surface->desc.Width || context->viewport_height!=surface->desc.Height)
    {
        wined3d_mutex_unlock();
        d3d_fixture_unsupported();
    }
    buffer_retain_locked(vertex);
    target_retain_locked(view);
    shader_retain_locked(vs);
    shader_retain_locked(ps);
    shader_retain_locked(layout);
    const UINT tokens[]={vs->resource,ps->resource,layout->resource,vertex->resource,offset,first,count};
    _Static_assert(sizeof(tokens)==28,"triangle fixture tokens");
    wined3d_mutex_unlock();
    UINT status=0xc000000d;
    if (!InterlockedCompareExchange(&surface->busy,2,0))
    {
        status=gfx_call((struct gfx_request){.command=GFX_DRAW_TRIANGLE,.resource=surface->resource,
            .bytes=sizeof(tokens),.address=(UINT64)(UINT_PTR)tokens});
        if (!status) surface->uploaded=TRUE;
        InterlockedExchange(&surface->busy,0);
    }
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
