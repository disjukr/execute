/*
 * Primitive draws on the browser device. Retain all referenced SDK objects
 * until the host has accepted the complete draw.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifdef EXECUTE_ATLAS_DRAW
#include "atlas-draw.inc"
#include "atlas-indexed.inc"
#endif
static void WINAPI d3d_context_RSSetViewports(ID3D11DeviceContext *iface,UINT count,
        const D3D11_VIEWPORT *viewports)
{
    if (count>1 || (count && !viewports)) return;
    D3D11_VIEWPORT v=count ? *viewports : (D3D11_VIEWPORT){0};
#ifdef EXECUTE_ATLAS_DRAW
    /* The viewport may extend beyond the current attachment. */
    const BOOL level11=d3d_context_impl(iface)->device->feature_level>=D3D_FEATURE_LEVEL_11_0;
    const INT edge=level11 ? 16384 : 8192, limit=edge*2;
    if (!(v.TopLeftX>=-limit && v.TopLeftY>=-limit && v.Width>=0 && v.Height>=0 &&
          v.Width<=edge && v.Height<=edge && v.TopLeftX+v.Width<=limit-1 && v.TopLeftY+v.Height<=limit-1 &&
          v.MinDepth>=0 && v.MinDepth<=v.MaxDepth && v.MaxDepth<=1)) return;
#else
    if (count && (v.TopLeftX!=0 || v.TopLeftY!=0 || v.MinDepth!=0 || v.MaxDepth!=1 ||
            !(v.Width>=1 && v.Width<=128 && v.Height>=1 && v.Height<=128) ||
            v.Width!=(UINT)v.Width || v.Height!=(UINT)v.Height)) return;
#endif
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    wined3d_mutex_lock();
    context->viewport=v;
    context->has_viewport=!!count;
    wined3d_mutex_unlock();
}

#ifdef EXECUTE_ATLAS_DRAW
/* One word describes the sampler for a sampled float texture. A null D3D11
 * sampler defaults to linear interpolation and clamped coordinates. */
static UINT pack_sampler(const struct sampler *sampler)
{
    if (!sampler) return 0x303315;
    const D3D11_SAMPLER_DESC *d=&sampler->desc;
    UINT a=d->Filter==D3D11_FILTER_ANISOTROPIC ? min(16,max(1,d->MaxAnisotropy)) : 1;
    return (d->Filter&0x15) | (d->AddressU<<8) | (d->AddressV<<12) | ((a-1)<<16) | (d->AddressW<<20);
}

static UINT pack_stencil(const D3D11_DEPTH_STENCILOP_DESC *d)
{
    return d->StencilFailOp|(d->StencilDepthFailOp<<8)|(d->StencilPassOp<<16)|(d->StencilFunc<<24);
}

static BOOL snapshot_uniforms(UINT *out,const struct shader_uniforms *layout,
                              struct fixture_buffer *const *bindings)
{
    for (UINT i=0;i<layout->count;i++) {
        const struct fixture_buffer *b=bindings[layout->range[i].slot];
        const UINT span=layout->range[i].bytes;
        if (b && b->mapped) return FALSE;
        UINT bytes=b && b->vertices ? min(span,b->desc.ByteWidth) : 0;
        if (bytes) memcpy(out,b->vertices,bytes);
        if (bytes<span) memset((BYTE *)out+bytes,0,span-bytes);
        out+=span/4;
    }
    return TRUE;
}

/* WRITE_NO_OVERWRITE commonly appends a few triangles to a large dynamic
 * vertex/index pair before each DrawIndexed. Transfer only the span those
 * indices use, in the same immutable packet as the constants. Fall back to
 * persistent snapshots for large, static, multi-stream or reused inputs. */
struct inline_geometry {
    const BYTE *vertices,*indices;
    UINT vertex_bytes,index_bytes,low;
};
/* A dynamic buffer may contain a few vertices per attribute, appended to
 * a much larger ring via WRITE_NO_OVERWRITE. Transfer one immutable span
 * for all aliases. Keep FirstVertex unchanged for SV_VertexID. */
static UINT compact_vertices(struct inline_geometry *out,const struct vertex_binding *streams,
        UINT slots,UINT first,UINT count)
{
    const struct fixture_buffer *b=streams[0].buffer;
    if (!b || !b->vertices || b->mapped || b->stream || b->desc.Usage!=D3D11_USAGE_DYNAMIC) return 0;
    UINT low=b->desc.ByteWidth,high=0;
    for (UINT i=0;i<slots;i++) {
        UINT offset=streams[i].offset,stride=streams[i].stride;
        if (streams[i].buffer!=b || !stride || offset>b->desc.ByteWidth || ((offset|stride)&3) ||
            (UINT64)first+count>(b->desc.ByteWidth-offset)/stride) return 0;
        low=min(low,offset);
        high=max(high,offset+(first+count)*stride);
    }
    /* Larger spans use the regular persistent buffer path. */
    if (high<=low || high-low>65536) return 0;
    *out=(struct inline_geometry){.vertices=b->vertices+low,.vertex_bytes=high-low,.low=low};
    return (high-low+15)&~15u;
}

static UINT compact_geometry(struct inline_geometry *out,const struct vertex_binding *binding,
        const struct fixture_buffer *indices,UINT start,UINT step,UINT first,UINT count,INT base,BOOL strip)
{
    const struct fixture_buffer *vertex=binding->buffer;
    if (count>4096 || vertex->mapped || indices->mapped || vertex->stream || indices->stream ||
        !vertex->vertices || !indices->vertices || vertex->desc.Usage!=D3D11_USAGE_DYNAMIC ||
        indices->desc.Usage!=D3D11_USAGE_DYNAMIC || vertex->desc.ByteWidth+indices->desc.ByteWidth<=65536 ||
        start%step || start>indices->desc.ByteWidth || binding->offset>vertex->desc.ByteWidth) return 0;
    const BYTE *src=indices->vertices+start+first*step;
    const UINT restart=step==2 ? 0xffff : UINT_MAX;
    UINT low=UINT_MAX,high=0;
    for (UINT i=0;i<count;i++) {
        UINT n=step==2 ? ((const WORD *)src)[i] : ((const UINT *)src)[i];
        /* Restart indices stay in the upload but never fetch a vertex. */
        if (strip && n==restart) continue;
        if (n<low) low=n;
        if (n>high) high=n;
    }
    LONGLONG begin=(LONGLONG)low+base,end=(LONGLONG)high+base;
    if (begin<0 || low>0x80000000u ||
        end>=(vertex->desc.ByteWidth-binding->offset)/binding->stride) return 0;
    UINT bytes=(high-low+1)*binding->stride;
    if (bytes+count*step>65536) return 0;
    *out=(struct inline_geometry){vertex->vertices+binding->offset+(UINT)begin*binding->stride,
        src,bytes,count*step,low};
    return (bytes+count*step+15)&~15u;
}
#endif

static void draw_primitives(ID3D11DeviceContext *iface,UINT count,UINT first,BOOL indexed,INT base,
        UINT instances,UINT first_instance)
{
    if (!count || !instances) return;
#ifndef EXECUTE_ATLAS_DRAW
    if (count%3) d3d_fixture_unsupported();
#endif
    struct fixture_context *context=d3d_context_impl(iface);
    if (FAILED(d3d_device_GetDeviceRemovedReason(&context->device->d3d_iface))) return;
    wined3d_mutex_lock();
    struct fixture_target *view=context->bound_target;
    struct fixture_shader_child *vs=context->bound_shaders[BIND_VS],*ps=context->bound_shaders[BIND_PS],
        *layout=context->bound_shaders[BIND_LAYOUT];
    struct browser_surface *surface=view ? view->surface : NULL;
    struct vertex_binding streams[16];
    UINT stream_count=0;
#ifdef EXECUTE_ATLAS_DRAW
    /* ExecuteDxgiComposite supplies its own surface and clip. A renderer
     * can emit indexed glyphs before any ordinary D3D viewport is bound. */
    if (indexed && context->compositor_target) {
        BOOL ok=draw_composition_indexed(context,count,first,base);
        wined3d_mutex_unlock();
        if (!ok) d3d_fixture_unsupported();
        return;
    }
    /* Bits 19..21 of the state word select a WebGPU topology. Keep zero
     * for triangle lists so existing draw packets retain their meaning. */
    UINT primitive=0;
    switch (context->topology) {
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST: count-=count%3; break;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP: primitive=1; if (count<3) count=0; break;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST: primitive=2; count-=count%2; break;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP: primitive=3; if (count<2) count=0; break;
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST: primitive=4; break;
    default: wined3d_mutex_unlock(); d3d_fixture_unsupported();
    }
    const BOOL multisampled=surface && surface->desc.SampleDesc.Count==4;
    const D3D11_VIEWPORT viewport=context->viewport;
    if (!count || !viewport.Width || !viewport.Height || !(context->sample_mask&(multisampled ? 15 : 1))) {
        wined3d_mutex_unlock();
        return;
    }
    if (layout) {
        for (UINT i=0;i<VERTEX_SLOTS;i++)
            if (layout->vertex_slots&(1u<<i)) streams[stream_count++]=context->vertices[i];
    }
#endif
    /* A vertex shader using only system IDs has no input layout. Ignore
     * stale IA bindings. The host checks the shader's actual signature. */
    const BOOL generated=!layout && !indexed;
#ifdef EXECUTE_ATLAS_DRAW
    const BOOL instance_first=layout && (layout->instance_slots&(layout->vertex_slots&-layout->vertex_slots));
    const BOOL instanced=instances!=1 || first_instance;
#endif
    if (!stream_count) streams[stream_count++]=generated ? (struct vertex_binding){0} : context->vertices[0];
    struct fixture_buffer *vertex=streams[0].buffer;
    const UINT offset=streams[0].offset;
    const UINT stride=streams[0].stride;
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
    if (!indexed && vertex && view && vs && ps && layout && (!vs->resource || !ps->resource || !layout->resource)) {
        BOOL ok=view->desc.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D &&
            !layout->layout.count && !vs->resource && !ps->resource && !layout->resource && stride==16 &&
            first<=available && count<=available-first && context->topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST &&
            draw_atlas(context,vertex,surface,first,count);
        wined3d_mutex_unlock();
        if (!ok) d3d_fixture_unsupported();
        return;
    }
    struct fixture_buffer *indices=indexed ? context->index : NULL;
    const UINT step=context->index_format==DXGI_FORMAT_R16_UINT ? 2 : 4;
    const UINT capacity=indices && context->index_offset<=indices->desc.ByteWidth ?
        (indices->desc.ByteWidth-context->index_offset)/step : 0;
    const struct shader_uniforms *bindings=ps ? &ps->uniforms : NULL;
    UINT pairs=bindings ? max(bindings->texture_count,bindings->sampler_count) : 0;
    struct browser_surface *textures[16]={0};
    for (UINT j=0;bindings && j<bindings->texture_count;j++) {
        struct shader_view *srv=context->resources[STAGE_PS][bindings->textures[j]];
        if (srv) textures[j]=srv_sample_locked(srv);
        if (srv && (!textures[j] || textures[j]==surface || !textures[j]->resource)) {
            wined3d_mutex_unlock();
            d3d_fixture_unsupported();
        }
    }
    /* A texture left bound by an earlier pass has no effect on a pixel
     * shader without texture operands. This includes video plane views. */
    if (indexed && (!indices || first>capacity || count>capacity-first)) {
        wined3d_mutex_unlock();
        d3d_fixture_unsupported();
    }
#endif
    if (!view || !vs || !ps ||
#ifdef EXECUTE_ATLAS_DRAW
            !vs->resource || !ps->resource ||
            (!generated && (!vertex || !layout || !layout->resource || !stride || (stride&3u))) ||
#else
            !vertex || !layout ||
            context->topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ||
            stride!=16 || context->viewport.Width!=surface->desc.Width ||
            context->viewport.Height!=surface->desc.Height ||
#endif
            (offset&3u) || (!indexed && !generated &&
#ifdef EXECUTE_ATLAS_DRAW
            !instance_first &&
#endif
            (first>available || count>available-first)))
    {
        wined3d_mutex_unlock();
        d3d_fixture_unsupported();
    }
    const UINT tokens[]={vs->resource,ps->resource,layout ? layout->resource : 0,
        vertex ? vertex->resource : 0,offset,first,count};
    _Static_assert(sizeof(tokens)==28,"triangle fixture tokens");
    struct gfx_request request={.command=GFX_DRAW_TRIANGLE,.resource=surface->resource,
        .bytes=sizeof(tokens),.address=(UINT64)(UINT_PTR)tokens};
#ifdef EXECUTE_ATLAS_DRAW
    /* Capture constants while bindings are pinned. The queue receives one
     * immutable packet even if another thread immediately maps WRITE_DISCARD. */
    struct fixture_target *depth=context->bound_depth;
    const D3D11_DEPTH_STENCIL_DESC ds=context->depth_state;
    const BOOL stencil=depth && ds.StencilEnable && depth->surface->desc.Format!=DXGI_FORMAT_D32_FLOAT;
    if (ds.DepthFunc && !ds.DepthEnable && !stencil) depth=NULL;
    const D3D11_RASTERIZER_DESC raster=context->raster_state;
    UINT state=(primitive<<19)|((raster.CullMode ? raster.CullMode : D3D11_CULL_BACK)<<5);
    if (raster.FrontCounterClockwise) state|=128;
    if (depth) {
        state|=ds.DepthFunc ? ds.DepthFunc : D3D11_COMPARISON_LESS;
        if (!(depth->dsv_flags&D3D11_DSV_READ_ONLY_DEPTH) &&
            (!ds.DepthFunc || (ds.DepthEnable && ds.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL))) state|=16;
    }
    const UINT vsize=vs->uniforms.bytes,psize=ps->uniforms.bytes;
    UINT storage[24+128];
    /* Indexed packets already carry the clip and blend words. Append two
     * registers for Draw only when it needs non-default output state. */
    const D3D11_RENDER_TARGET_BLEND_DESC blend=context->blend;
    const BOOL output_state=!indexed && (context->scissoring || blend.BlendEnable ||
        blend.RenderTargetWriteMask!=D3D11_COLOR_WRITE_ENABLE_ALL);
    if (output_state) state|=1<<22;
    if (multisampled) state|=(context->sample_mask&15)<<23;
    const UINT fixed=indexed ? 24 : output_state ? 20 : 12;
    const UINT texture_offset=fixed+4*(stream_count-1);
    const UINT stencil_offset=texture_offset+4*pairs;
    const UINT viewport_offset=stencil_offset+(stencil ? 4 : 0);
    const D3D11_BOX extent=target_extent(view);
    set_target_slices(&request,view);
    const BOOL custom_viewport=viewport.TopLeftX || viewport.TopLeftY || viewport.MinDepth ||
        viewport.MaxDepth!=1 || viewport.Width!=extent.right || viewport.Height!=extent.bottom;
    const UINT instance_offset=viewport_offset+(custom_viewport ? 8 : 0);
    const UINT header=instance_offset+(instanced ? 4 : 0);
    if (instanced) state|=1u<<27;
    state|=((stream_count-1)<<8)|(pairs<<12)|(stencil ? 1<<17 : 0)|(custom_viewport ? 1<<18 : 0);
    UINT size=header*sizeof(UINT)+vsize+psize;
    D3D11_RECT clip={0,0,extent.right,extent.bottom};
    if (context->scissoring) {
        D3D11_RECT scissor=context->scissor;
        if (scissor.left>clip.left) clip.left=scissor.left;
        if (scissor.top>clip.top) clip.top=scissor.top;
        if (scissor.right<clip.right) clip.right=scissor.right;
        if (scissor.bottom<clip.bottom) clip.bottom=scissor.bottom;
        if (clip.left>=clip.right || clip.top>=clip.bottom) {
            wined3d_mutex_unlock();
            return;
        }
    }
    struct inline_geometry geometry;
    UINT extra_bytes=0;
    if (indexed && stream_count==1 && !instance_first)
        extra_bytes=compact_geometry(&geometry,streams,indices,context->index_offset,step,first,count,base,primitive&1);
    else if (!indexed && !generated && !layout->instance_slots) {
        extra_bytes=compact_vertices(&geometry,streams,stream_count,first,count);
        if (extra_bytes) state|=1u<<28;
    }
    UINT *packet=size+extra_bytes<=sizeof(storage) ? storage : heap_alloc(size+extra_bytes);
    if (!packet || !snapshot_uniforms(packet+header,&vs->uniforms,context->constants[STAGE_VS]) ||
        !snapshot_uniforms(packet+header+vsize/4,&ps->uniforms,context->constants[STAGE_PS])) {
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
    for (UINT j=0;!generated && !extra_bytes && j<stream_count;j++) {
        const struct vertex_binding *b=streams+j;
        UINT resource=b->buffer ? stream_snapshot_locked(b->buffer) : 0;
        if (!resource) {
            if (packet!=storage) heap_free(packet);
            wined3d_mutex_unlock();
            d3d_fixture_unsupported();
        }
        if (!j) packet[3]=resource;
        else {
            UINT *extra=packet+fixed+4*(j-1);
            extra[0]=resource;
            extra[1]=b->offset;
            extra[2]=b->stride;
            extra[3]=0;
        }
    }
    if (indexed) {
        packet[12]=extra_bytes ? geometry.index_bytes : stream_snapshot_locked(indices);
        if (!packet[12]) {
            if (packet!=storage) heap_free(packet);
            wined3d_mutex_unlock();
            d3d_fixture_unsupported();
        }
        packet[13]=context->index_offset;
        packet[14]=step;
        packet[15]=(UINT)base;
        packet[16]=0;
        packet[17]=!context->point_clamp;
        buffer_retain_locked(indices);
        ++indices->submissions;
    }
    if (indexed || output_state) {
        UINT *output=packet+(indexed ? 18 : 12);
        output[0]=clip.left; output[1]=clip.top;
        output[2]=clip.right; output[3]=clip.bottom;
        output[4]=(UINT)blend.RenderTargetWriteMask<<24;
        output[5]=0;
        if (blend.BlendEnable) {
            output[4]|=blend.SrcBlend|(blend.DestBlend<<8)|(blend.BlendOp<<16);
            output[5]=blend.SrcBlendAlpha|(blend.DestBlendAlpha<<8)|(blend.BlendOpAlpha<<16);
        }
        if (output_state) output[6]=output[7]=0;
    }
    for (UINT j=0;!generated && j<stream_count;j++) {
        if (j) buffer_retain_locked(streams[j].buffer);
        ++streams[j].buffer->submissions;
    }
    for (UINT j=0;j<pairs;j++) {
        UINT *entry=packet+texture_offset+4*j;
        entry[0]=j<bindings->texture_count ? bindings->textures[j] : UINT_MAX;
        /* Slots use at most seven bits. Pack an optional volume mip range
         * in the next two bytes, preserving ordinary and null bindings. */
        if (textures[j]) {
            const struct shader_view *srv=context->resources[STAGE_PS][entry[0]];
            if (srv->desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE3D) {
                const D3D11_TEX3D_SRV *range=&srv->desc.Texture3D;
                if (range->MipLevels!=textures[j]->volume_desc.MipLevels)
                    entry[0]|=(range->MostDetailedMip<<8)|(range->MipLevels<<16);
            }
        }
        entry[1]=textures[j] ? textures[j]->resource : 0;
        entry[2]=j<bindings->sampler_count ? bindings->samplers[j] : UINT_MAX;
        entry[3]=entry[2]!=UINT_MAX ? pack_sampler(context->samplers[STAGE_PS][entry[2]]) : 0;
        if (textures[j]) surface_retain_locked(textures[j]);
    }
    if (stencil) {
        packet[stencil_offset]=pack_stencil(&ds.FrontFace);
        packet[stencil_offset+1]=pack_stencil(&ds.BackFace);
        packet[stencil_offset+2]=ds.StencilReadMask|
            ((depth->dsv_flags&D3D11_DSV_READ_ONLY_STENCIL) ? 0 : ds.StencilWriteMask<<8);
        packet[stencil_offset+3]=context->stencil_ref&255;
    }
    if (custom_viewport) {
        /* Keep the constant buffer payload aligned to a 16-byte register. */
        _Static_assert(sizeof(viewport)==6*sizeof(UINT),"D3D11 viewport layout");
        memcpy(packet+viewport_offset,&viewport,sizeof(viewport));
        packet[viewport_offset+6]=packet[viewport_offset+7]=0;
    }
    if (instanced) {
        packet[instance_offset]=instances;
        packet[instance_offset+1]=first_instance;
        packet[instance_offset+2]=packet[instance_offset+3]=0;
    }
    request.command=indexed ? GFX_DRAW_INDEXED : GFX_DRAW_GEOMETRY;
    if (extra_bytes && !indexed) {
        BYTE *dst=(BYTE *)packet+size;
        packet[3]=geometry.vertex_bytes;
        packet[4]-=geometry.low;
        for (UINT j=1;j<stream_count;j++) {
            UINT *extra=packet+fixed+4*(j-1);
            extra[0]=extra[3]=0;
            extra[1]=streams[j].offset-geometry.low;
            extra[2]=streams[j].stride;
        }
        memcpy(dst,geometry.vertices,geometry.vertex_bytes);
        memset(dst+geometry.vertex_bytes,0,extra_bytes-geometry.vertex_bytes);
    } else if (extra_bytes) {
        /* The two stream tokens carry byte lengths for an inline draw.
         * Rebase only the binding. The index bytes remain unchanged. */
        BYTE *dst=(BYTE *)packet+size;
        packet[3]=geometry.vertex_bytes;
        packet[4]=packet[5]=packet[13]=0;
        packet[15]=0u-geometry.low;
        memcpy(dst,geometry.vertices,geometry.vertex_bytes);
        memcpy(dst+geometry.vertex_bytes,geometry.indices,geometry.index_bytes);
        UINT used=geometry.vertex_bytes+geometry.index_bytes;
        memset(dst+used,0,extra_bytes-used);
        request.command=GFX_DRAW_INLINE;
    }
    request.bytes=size+extra_bytes;
    request.address=(UINT_PTR)packet;
    if (depth) target_retain_locked(depth);
#endif
    if (vertex) buffer_retain_locked(vertex);
    target_retain_locked(view);
    shader_retain_locked(vs);
    shader_retain_locked(ps);
    if (layout) shader_retain_locked(layout);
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
    for (UINT j=0;j<pairs;j++) if (textures[j]) IDXGISurface_Release(&textures[j]->iface);
    wined3d_mutex_lock();
    if (indexed) --indices->submissions;
    for (UINT j=0;!generated && j<stream_count;j++) --streams[j].buffer->submissions;
    wined3d_mutex_unlock();
    for (UINT j=1;j<stream_count;j++) d3d_buffer_Release(&streams[j].buffer->iface);
    if (indexed) {
        d3d_buffer_Release(&indices->iface);
    }
#endif
    d3d_target_Release(&view->iface);
    if (vertex) d3d_buffer_Release(&vertex->iface);
    if (layout) shader_release(layout);
    shader_release(ps);
    shader_release(vs);
    /* A real loss is observable via GetDeviceRemovedReason; a D3D11 void
     * Draw on such a device cannot submit. Other failures are explicit in
     * this private SDK probe rather than falsely reporting a rendered frame. */
    if (status && status!=0xc0000008) d3d_fixture_unsupported();
}
static void WINAPI d3d_context_Draw(ID3D11DeviceContext *iface,UINT count,UINT first)
{
    draw_primitives(iface,count,first,FALSE,0,1,0);
}
#ifdef EXECUTE_ATLAS_DRAW
static void WINAPI d3d_context_DrawIndexed(ID3D11DeviceContext *iface,UINT count,UINT first,INT base)
{
    draw_primitives(iface,count,first,TRUE,base,1,0);
}
static void WINAPI d3d_context_DrawInstanced(ID3D11DeviceContext *iface,UINT count,UINT instances,
        UINT first,UINT first_instance)
{
    draw_primitives(iface,count,first,FALSE,0,instances,first_instance);
}
static void WINAPI d3d_context_DrawIndexedInstanced(ID3D11DeviceContext *iface,UINT count,UINT instances,
        UINT first,INT base,UINT first_instance)
{
    draw_primitives(iface,count,first,TRUE,base,instances,first_instance);
}
#endif
