/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The source masks are already resident in guest memory. Rasterize directly
 * there so the compositor can sample them without a GPU readback. */
struct atlas_vertex { FLOAT x,y,u,v; };
static FLOAT edge(struct atlas_vertex a,struct atlas_vertex b,FLOAT x,FLOAT y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
static void sample_triangle(struct atlas_vertex *v,RECT r,struct browser_surface *src,
        struct browser_surface *dst,UINT bytes)
{
    FLOAT area=edge(v[0],v[1],v[2].x,v[2].y);
    if (!area) return;
    FLOAT left=min(v[0].x,min(v[1].x,v[2].x)),right=max(v[0].x,max(v[1].x,v[2].x));
    FLOAT top=min(v[0].y,min(v[1].y,v[2].y)),bottom=max(v[0].y,max(v[1].y,v[2].y));
    r.left=max(r.left,(LONG)left); r.right=min(r.right,(LONG)right+1);
    r.top=max(r.top,(LONG)top); r.bottom=min(r.bottom,(LONG)bottom+1);
    BYTE *input=src->atlas?src->atlas:src->scratch,*output=dst->atlas?dst->atlas:dst->scratch;
    for (LONG y=r.top;y<r.bottom;y++) for (LONG x=r.left;x<r.right;x++) {
        FLOAT a=edge(v[1],v[2],x+.5f,y+.5f)/area;
        FLOAT b=edge(v[2],v[0],x+.5f,y+.5f)/area;
        FLOAT c=edge(v[0],v[1],x+.5f,y+.5f)/area;
        if (!(a>=0 && b>=0 && c>=0)) continue;
        FLOAT u=a*v[0].u+b*v[1].u+c*v[2].u,t=a*v[0].v+b*v[1].v+c*v[2].v;
        UINT sx=min(src->desc.Width-1,(UINT)(max(0,min(u,1))*src->desc.Width));
        UINT sy=min(src->desc.Height-1,(UINT)(max(0,min(t,1))*src->desc.Height));
        for (UINT j=0;j<bytes;j++) output[(y*dst->desc.Width+x)*bytes+j]=input[(sy*src->desc.Width+sx)*bytes+j];
    }
}
static LONG viewport_edge(FLOAT x)
{
    /* Raster samples lie at half-integer pixel centres. */
    x-=.5f;
    return (LONG)x+(x>(LONG)x);
}
static BOOL draw_atlas(struct fixture_context *c,struct fixture_buffer *vertex,
        struct browser_surface *dst,UINT first,UINT count)
{
    struct browser_surface *src=c->sampled;
    if (!c->point_clamp || !src || dst==src || (!src->scratch && !src->atlas) ||
        src->desc.Format!=dst->desc.Format || !vertex->vertices || vertex->mapped ||
        !c->viewport.Width || !c->viewport.Height) return FALSE;
    UINT bytes=dst->desc.Format==DXGI_FORMAT_A8_UNORM?1:4;
    if (!dst->atlas && !dst->scratch) {
        dst->scratch=heap_alloc(dst->desc.Width*dst->desc.Height*bytes);
        if (!dst->scratch) return FALSE;
        memset(dst->scratch,0,dst->desc.Width*dst->desc.Height*bytes);
    }
    const D3D11_VIEWPORT *vp=&c->viewport;
    RECT r={max(0,viewport_edge(vp->TopLeftX)),max(0,viewport_edge(vp->TopLeftY)),
        min((LONG)dst->desc.Width,viewport_edge(vp->TopLeftX+vp->Width)),
        min((LONG)dst->desc.Height,viewport_edge(vp->TopLeftY+vp->Height))};
    if (c->scissoring) {
        r.left=max(r.left,c->scissor.left);r.top=max(r.top,c->scissor.top);
        r.right=min(r.right,c->scissor.right);r.bottom=min(r.bottom,c->scissor.bottom);
    }
    const struct atlas_program *prog=&c->bound_shaders[BIND_VS]->program;
    const FLOAT *data=(const FLOAT *)(vertex->vertices+c->vertices[0].offset)+first*4;
    for (UINT j=0;j<count;j+=3) {
        struct atlas_vertex v[3];
        for (UINT k=0;k<3;k++,data+=4) {
            v[k].x=vp->TopLeftX+(1+data[0]*prog->scale[0]+prog->bias[0])*vp->Width*.5f;
            v[k].y=vp->TopLeftY+(1-data[1]*prog->scale[1]-prog->bias[1])*vp->Height*.5f;
            v[k].u=data[2]*prog->uv[0];v[k].v=data[3]*prog->uv[1];
            if (!(v[k].x>=-65536 && v[k].x<=65536 && v[k].y>=-65536 && v[k].y<=65536)) return FALSE;
        }
        sample_triangle(v,r,src,dst,bytes);
    }
    dst->uploaded=TRUE;
    return TRUE;
}