/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CPU-visible compositor atlas. Both the Wasm service and the PE fallback
 * use the same pixel-centre, top-left, interpolation and rounding rules. */
#ifndef EXECUTE_RASTER_H
#define EXECUTE_RASTER_H
#define EXECUTE_RASTER_REQUEST 0xffff0102u
enum { RASTER_TRIANGLE=1, RASTER_SOLID=2, RASTER_COPY=3, RASTER_MESH=4 };
enum { RASTER_RGBA, RASTER_BGRA, RASTER_ALPHA };
struct raster_vertex {float x,y,u,v;};
struct raster_clip {int left,top,right,bottom;};
struct raster_image {unsigned char *pixels; unsigned width,height,mode;};
struct raster_colored {struct raster_vertex p; unsigned char color[4];};
struct raster_triangle {
    struct raster_image target, mask;
    struct raster_clip clip;
    struct raster_colored v[3];
    int linear;
};
struct raster_mesh {
    struct raster_image target, mask;
    struct raster_clip clip;
    const unsigned char *vertices,*indices;
    unsigned capacity,count,index_size;
    int base,linear;
    float scale[4];
};
#define RASTER_MESH_LIMIT 192
enum { COPY_ALPHA_ZERO, COPY_ALPHA_OPAQUE, COPY_ALPHA_OVERLAY, COPY_ALPHA_GLASS };
/* GDI+ buffers carry straight alpha. Keep GDI colors without an alpha byte
 * visible while allowing a black brush to clear the extended frame. */
static inline unsigned glass_pixel(unsigned rgb,unsigned a)
{
    if (!a && rgb) a=255;
    return rgb | (a<<24);
}
/* An empty foreign DC holds zero where no one painted. Keep an explicit
 * clear distinct from those pixels, even when updating an existing shadow.
 * Transparent white cannot occur in premultiplied BGRA. */
static inline unsigned overlay_pixel(unsigned rgb, unsigned a)
{
    if (!a && !rgb) return 0x00ffffffu;
    if ((rgb&255)>a || ((rgb>>8)&255)>a || (rgb>>16)>a) a=255;
    return rgb | (a<<24);
}
struct raster_copy {
    unsigned char *dst,*src;
    int dst_stride,src_stride;
    unsigned width,height,alpha;
};
struct raster_solid {
    unsigned char *pixels;
    unsigned count;
    unsigned char color[4];
    unsigned alpha,replace,opaque;
};
#ifdef EXECUTE_RASTER_KERNEL
/* Bounds are evaluated in signed pixel coordinates. The largest float
 * below 2^31 still leaves room for the exclusive right/bottom edge. */
static int raster_position(float x,float y)
{
    return x>=-2147483648.f && x<2147483648.f && y>=-2147483648.f && y<2147483648.f;
}
static int raster_transform(struct raster_colored *v,const float *p,const float *scale,
                            const struct raster_image *target)
{
    if (!(p[2]>0)) return 0;
    float x=(1+p[0]*scale[0]/p[2]+scale[2])*target->width*.5f;
    float y=(1-p[1]*scale[1]/p[2]-scale[3])*target->height*.5f;
    if (!raster_position(x,y)) return 0;
    v->p=(struct raster_vertex){x,y,p[6],p[7]};
    __builtin_memcpy(v->color,p+3,4);
    return 1;
}
#define raster_min(a,b) ((a)<(b)?(a):(b))
#define raster_max(a,b) ((a)>(b)?(a):(b))
static float raster_edge(struct raster_vertex a,struct raster_vertex b,float x,float y)
{ return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x); }
#ifdef __wasm__
/* A guest allocation need not be physically contiguous. Cache only a page
 * within this synchronous call, under the current mapping read lease. */
struct raster_view {
    struct raster_image image;
    uintptr_t page;
    unsigned char *host;
};
static unsigned char *raster_pixel(struct raster_view *view,size_t offset,unsigned access)
{
    uintptr_t va=(uintptr_t)view->image.pixels+offset;
    if (!view->host || view->page!=va/PAGE) {
        view->page=va/PAGE;
        view->host=translate(va-va%PAGE,access);
    }
    return view->host+va%PAGE;
}
#else
struct raster_view {struct raster_image image;};
#define raster_pixel(view,offset,access) ((view)->image.pixels+(offset))
#endif
static float mask_alpha(struct raster_view *s,long long x,long long y)
{
    x=raster_max(0,raster_min(x,(int)s->image.width-1));
    y=raster_max(0,raster_min(y,(int)s->image.height-1));
    size_t pos=(size_t)y*s->image.width+x;
    return *raster_pixel(s,s->image.mode==RASTER_ALPHA?pos:pos*4+3,READ)/255.f;
}
static float mask_sample(struct raster_view *s,float u,float v,int linear)
{
    float x=raster_min(raster_max(u,0.f),1.f)*s->image.width;
    float y=raster_min(raster_max(v,0.f),1.f)*s->image.height;
    /* Rounding the last column to float may yield 2^31 before clamping. */
    if (!linear) return mask_alpha(s,(long long)x,(long long)y);
    x-=.5f; y-=.5f;
    long long i=x<0?-1:(long long)x,j=y<0?-1:(long long)y;
    float fx=x-i,fy=y-j;
    return (1-fy)*((1-fx)*mask_alpha(s,i,j)+fx*mask_alpha(s,i+1,j))+
        fy*((1-fx)*mask_alpha(s,i,j+1)+fx*mask_alpha(s,i+1,j+1));
}
static int indexed_inside(float value,struct raster_vertex a,struct raster_vertex b)
{ return value>0 || (!value && (a.y>b.y || (a.y==b.y && a.x<b.x))); }
static void indexed_triangle(struct raster_colored *v,struct raster_clip clip,struct raster_view *dst,
                             struct raster_view *mask,int linear)
{
    float area=raster_edge(v[0].p,v[1].p,v[2].p.x,v[2].p.y);
    if (!area) return;
    if (area<0) {struct raster_colored tmp=v[1]; v[1]=v[2]; v[2]=tmp; area=-area;}
    struct raster_vertex a=v[0].p,b=v[1].p,c=v[2].p;
    int left=raster_max(clip.left,(int)raster_min(a.x,raster_min(b.x,c.x))),right=raster_min(clip.right,(int)raster_max(a.x,raster_max(b.x,c.x))+1);
    int top=raster_max(clip.top,(int)raster_min(a.y,raster_min(b.y,c.y))),bottom=raster_min(clip.bottom,(int)raster_max(a.y,raster_max(b.y,c.y))+1);
    for (int y=top;y<bottom;y++) for (int x=left;x<right;x++) {
        float i=raster_edge(b,c,x+.5f,y+.5f),j=raster_edge(c,a,x+.5f,y+.5f),k=raster_edge(a,b,x+.5f,y+.5f);
        if (!indexed_inside(i,b,c) || !indexed_inside(j,c,a) || !indexed_inside(k,a,b)) continue;
        i/=area;j/=area;k/=area;
        float alpha=mask?mask_sample(mask,i*a.u+j*b.u+k*c.u,i*a.v+j*b.v+k*c.v,linear):1;
        unsigned char *p=raster_pixel(dst,4*((size_t)y*dst->image.width+x),READ|WRITE);
        float inv=1-alpha*(i*v[0].color[3]+j*v[1].color[3]+k*v[2].color[3])/255;
        for (unsigned m=0;m<4;m++) {
            unsigned t=dst->image.mode==RASTER_BGRA && m<3?2-m:m;
            float color=i*v[0].color[t]+j*v[1].color[t]+k*v[2].color[t];
            p[m]=(unsigned char)raster_min(255.f,raster_max(0.f,alpha*color+inv*p[m]+.5f));
        }
    }
}
#ifndef __wasm__
#undef raster_pixel
#endif
#undef raster_min
#undef raster_max
#endif
#endif
