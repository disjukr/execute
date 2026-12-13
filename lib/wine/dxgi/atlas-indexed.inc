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
static FLOAT mask_alpha(struct browser_surface *s,INT x,INT y)
{
    x=max(0,min(x,(INT)s->desc.Width-1));
    y=max(0,min(y,(INT)s->desc.Height-1));
    const BYTE *pixels=s->atlas?s->atlas:s->scratch;
    UINT pos=y*s->desc.Width+x;
    return pixels[s->desc.Format==DXGI_FORMAT_A8_UNORM?pos:pos*4+3]/255.f;
}
static FLOAT mask_sample(struct browser_surface *s,FLOAT u,FLOAT v,BOOL linear)
{
    FLOAT x=min(1.f,max(0.f,u))*s->desc.Width,y=min(1.f,max(0.f,v))*s->desc.Height;
    if (!linear) return mask_alpha(s,(INT)x,(INT)y);
    x-=.5f; y-=.5f;
    INT i=x<0?-1:(INT)x,j=y<0?-1:(INT)y;
    FLOAT fx=x-i,fy=y-j;
    return (1-fy)*((1-fx)*mask_alpha(s,i,j)+fx*mask_alpha(s,i+1,j))+
        fy*((1-fx)*mask_alpha(s,i,j+1)+fx*mask_alpha(s,i+1,j+1));
}
struct indexed_vertex {struct atlas_vertex p; BYTE color[4];};
static BOOL indexed_inside(FLOAT value,struct atlas_vertex a,struct atlas_vertex b)
{ return value>0 || (!value && (a.y>b.y || (a.y==b.y && a.x<b.x))); }
static void indexed_triangle(struct indexed_vertex *v,RECT clip,struct browser_surface *dst,
                             struct browser_surface *mask,BOOL linear)
{
    FLOAT area=edge(v[0].p,v[1].p,v[2].p.x,v[2].p.y);
    if (!area) return;
    if (area<0) {struct indexed_vertex tmp=v[1]; v[1]=v[2]; v[2]=tmp; area=-area;}
    struct atlas_vertex a=v[0].p,b=v[1].p,c=v[2].p;
    INT left=max(clip.left,(INT)min(a.x,min(b.x,c.x))),right=min(clip.right,(INT)max(a.x,max(b.x,c.x))+1);
    INT top=max(clip.top,(INT)min(a.y,min(b.y,c.y))),bottom=min(clip.bottom,(INT)max(a.y,max(b.y,c.y))+1);
    for (INT y=top;y<bottom;y++) for (INT x=left;x<right;x++) {
        FLOAT i=edge(b,c,x+.5f,y+.5f),j=edge(c,a,x+.5f,y+.5f),k=edge(a,b,x+.5f,y+.5f);
        if (!indexed_inside(i,b,c) || !indexed_inside(j,c,a) || !indexed_inside(k,a,b)) continue;
        i/=area;j/=area;k/=area;
        FLOAT alpha=mask?mask_sample(mask,i*a.u+j*b.u+k*c.u,i*a.v+j*b.v+k*c.v,linear):1;
        BYTE *p=dst->atlas+4*(y*dst->desc.Width+x);
        FLOAT inv=1-alpha*(i*v[0].color[3]+j*v[1].color[3]+k*v[2].color[3])/255;
        for (UINT m=0;m<4;m++) {
            UINT t=dst->desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && m<3?2-m:m;
            FLOAT color=i*v[0].color[t]+j*v[1].color[t]+k*v[2].color[t];
            p[m]=(BYTE)min(255.f,max(0.f,alpha*color+inv*p[m]+.5f));
        }
    }
}
static BOOL indexed_draw(struct fixture_context *c,UINT count,UINT first,INT base)
{
    struct browser_surface *dst=c->compositor_target;
    struct fixture_buffer *vb=c->bound_vertex,*ib=c->index,*cb=c->constants[0][0];
    BOOL masked=FALSE;
    if (!dst || !dst->atlas || (dst->desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM &&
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
    for (UINT j=0;j<count;j+=3) {
        struct indexed_vertex v[3];
        for (UINT k=0;k<3;k++,idx+=step) {
            INT64 n=(INT64)base+(step==2?*(const USHORT *)idx:*(const UINT *)idx);
            if (n<0 || n>=(vb->desc.ByteWidth-c->vertex_offset)/32) return FALSE;
            const FLOAT *p=(const FLOAT *)(vb->vertices+c->vertex_offset+n*32);
            if (!(p[2]>0)) return FALSE;
            FLOAT x=(1+p[0]*scale[0]/p[2]+scale[2])*dst->desc.Width*.5f;
            FLOAT y=(1-p[1]*scale[1]/p[2]-scale[3])*dst->desc.Height*.5f;
            if (!(x>=-65536 && x<=65536 && y>=-65536 && y<=65536)) return FALSE;
            v[k].p=(struct atlas_vertex){x,y,p[6],p[7]};
            memcpy(v[k].color,p+3,4);
        }
        indexed_triangle(v,clip,dst,mask,c->linear_mask);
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
