/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Indexed composition triangles over the same CPU-visible atlas as D2D.
 * Positions are transformed by cb0[0]. The pixel stage emits interpolated
 * premultiplied colour, optionally modulated by the alpha of t1. */
static const UINT *indexed_code(const struct fixture_shader_child *shader)
{
    if (!shader || !shader->bytecode) return NULL;
    const UINT *p=shader->bytecode;
    /* downlevel_shader has already validated all chunk and opcode lengths. */
    for (UINT j=0;j<p[7];j++) {
        const UINT *q=p+p[8+j]/4;
        if (*q==0x52444853 || *q==0x58454853) return q+2;
    }
    return NULL;
}
static BOOL indexed_program(const UINT *p,BOOL vertex,BOOL *masked)
{
    if (!p) return FALSE;
    UINT op=0;
    for (UINT j=2;j<p[1];) {
        const UINT *q=p+j;
        UINT n=(*q>>24)&127,code=*q&2047;
        if (!n || n>p[1]-j) return FALSE;
        j+=n;
        if (code>=88 && code<=104) continue;
        if (code==62) return j==p[1] && (vertex?op==9:op==(*masked?2:1));
        if (vertex) {
            if (op==0) {
                if (code!=56 || n!=8 || q[2] || q[3]!=0x101a46 || q[4] || q[5]!=0x208e46 || q[6] || q[7]) return FALSE;
            } else if (op==1) {
                if (code || n!=7 || q[1]!=0x102032 || q[2] || q[3]!=0x100ae6 || q[4] || q[5]!=0x100046 || q[6]) return FALSE;
            } else {
                /* MOV z=0, w=position.z, colour and two padded UV pairs. */
                static const UINT masks[]={4,8,15,3,12,3,12};
                static const UINT outputs[]={0,0,1,2,2,3,3};
                if (code!=54 || n<5 || op>=9 || q[1]!=(0x102002|(masks[op-2]<<4)) ||
                    q[2]!=outputs[op-2]) return FALSE;
                if (op==2 && (q[3]!=0x4001 || q[4])) return FALSE;
                if (op==3 && (q[3]!=0x10102a || q[4])) return FALSE;
                if (op==4 && (q[3]!=0x101e46 || q[4]!=1)) return FALSE;
                if ((op==5 || op==7) && (q[3]!=0x101046 || q[4]!=outputs[op-2])) return FALSE;
                if ((op==6 || op==8) && (n!=8 || q[3]!=0x4002 || q[6] || q[7])) return FALSE;
            }
        } else if (!op && code==54 && n==5 && q[1]==0x1020f2 && !q[2] && q[3]==0x101e46 && q[4]==1) {
            *masked=FALSE;
        } else if (!op && code==69 && n==9 && q[3]==0x101046 && q[4]==3 && q[6]==1 && q[8]==1) {
            *masked=TRUE;
        } else if (!(op==1 && *masked && code==56 && n==7 && q[3]==0x100ff6 && !q[4] && q[5]==0x101e46 && q[6]==1)) return FALSE;
        op++;
    }
    return FALSE;
}
#define EXECUTE_RASTER_KERNEL
#include "../../process/raster.h"
#undef EXECUTE_RASTER_KERNEL
static BOOL indexed_draw(struct fixture_context *c,UINT count,UINT first,INT base)
{
    struct browser_surface *dst=c->compositor_target;
    struct fixture_buffer *vb=c->bound_vertex,*ib=c->index,*cb=c->constants[0][0];
    BOOL masked=FALSE;
    if (!dst || (!dst->atlas && !dst->scratch) || (dst->desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM &&
        dst->desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM) ||
        !vb || !vb->vertices || !ib || !ib->vertices || !cb || !cb->vertices ||
        vb->mapped || ib->mapped || cb->mapped || cb->desc.ByteWidth<16 ||
        c->vertex_stride!=32 || count%3 || c->topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ||
        !indexed_program(indexed_code(c->bound_shaders[BIND_VS]),TRUE,&masked) ||
        !indexed_program(indexed_code(c->bound_shaders[BIND_PS]),FALSE,&masked)) return FALSE;
    struct browser_surface *mask=masked?c->mask:NULL;
    if (masked && (!mask || mask==dst || (!mask->scratch && !mask->atlas))) return FALSE;
    UINT step=c->index_format==DXGI_FORMAT_R16_UINT?2:4;
    UINT capacity=(ib->desc.ByteWidth-c->index_offset)/step;
    if (first>capacity || count>capacity-first) return FALSE;
    const BYTE *idx=ib->vertices+c->index_offset+first*step;
    const FLOAT *scale=(const FLOAT *)cb->vertices;
    /* The compositor callback inherits D2D's clip, not the IA state left
     * by an earlier atlas copy. */
    RECT clip=c->compositor_clip;
    struct raster_triangle packet={
        .target={dst->atlas ? dst->atlas : dst->scratch,dst->desc.Width,dst->desc.Height,
                 dst->desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM?RASTER_BGRA:RASTER_RGBA},
        .clip={clip.left,clip.top,clip.right,clip.bottom},.linear=c->linear_mask,
    };
    if (mask) packet.mask=(struct raster_image){mask->atlas?mask->atlas:mask->scratch,
        mask->desc.Width,mask->desc.Height,mask->desc.Format==DXGI_FORMAT_A8_UNORM?RASTER_ALPHA:RASTER_RGBA};
    if (count>=6 && c->vertex_offset<=vb->desc.ByteWidth) {
        struct raster_mesh mesh={
            .target=packet.target,.mask=packet.mask,.clip=packet.clip,
            .vertices=vb->vertices+c->vertex_offset,
            .capacity=(vb->desc.ByteWidth-c->vertex_offset)/32,
            .index_size=step,.base=base,.linear=c->linear_mask,
            .scale={scale[0],scale[1],scale[2],scale[3]},
        };
        while (count>=6) {
            mesh.indices=idx;
            mesh.count=count>RASTER_MESH_LIMIT ? RASTER_MESH_LIMIT : count;
            if (GuiRequest(NULL,EXECUTE_RASTER_REQUEST,RASTER_MESH,&mesh)!=1) break;
            idx+=mesh.count*step;
            count-=mesh.count;
        }
    }
    for (UINT j=0;j<count;j+=3) {
        struct raster_colored *v=packet.v;
        for (UINT k=0;k<3;k++,idx+=step) {
            INT64 n=(INT64)base+(step==2?*(const USHORT *)idx:*(const UINT *)idx);
            if (n<0 || n>=(vb->desc.ByteWidth-c->vertex_offset)/32) return FALSE;
            const FLOAT *p=(const FLOAT *)(vb->vertices+c->vertex_offset+n*32);
            if (!raster_transform(&v[k],p,scale,&packet.target)) return FALSE;
        }
        if (!GuiRequest(NULL,EXECUTE_RASTER_REQUEST,RASTER_TRIANGLE,&packet)) {
            struct raster_view target={packet.target},source={packet.mask};
            indexed_triangle(v,packet.clip,&target,mask?&source:NULL,c->linear_mask);
        }
    }
    dst->uploaded=TRUE;
    return TRUE;
}
static void WINAPI d3d_context_DrawIndexed(ID3D11DeviceContext *iface,UINT count,UINT first,INT base)
{
    if (!count) return;
    wined3d_mutex_lock();
    BOOL ok=indexed_draw(d3d_context_impl(iface),count,first,base);
    wined3d_mutex_unlock();
    if (!ok) d3d_fixture_unsupported();
}
