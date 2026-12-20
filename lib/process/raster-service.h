/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define EXECUTE_RASTER_KERNEL
#include "raster.h"
#undef EXECUTE_RASTER_KERNEL
#include <wasm_simd128.h>

/* Requests are guest data. Snapshot each descriptor once and validate the
 * full image before touching pixels. A declined operation leaves the PE
 * implementation in charge, including unaligned buffers. */
static int raster_map(struct raster_image *image,unsigned access)
{
    if (!image->width || image->width>8192 || !image->height || image->height>8192 ||
        image->mode>RASTER_ALPHA) return 0;
    size_t bytes=image->width*image->height*(image->mode==RASTER_ALPHA?1:4);
    if (image->mode!=RASTER_ALPHA && ((uintptr_t)image->pixels&3)) return 0;
    return guest_can_access((uintptr_t)image->pixels,bytes,access);
}

/* A vector stays inside both translated pages. The caller retains the
 * scalar order for forward overlaps so a forward copy can read pixels
 * it has just written. */
__attribute__((target("simd128")))
static void raster_copy_vectors(unsigned char *dst,const unsigned char *src,unsigned count,unsigned alpha)
{
    const v128_t zero=wasm_i32x4_splat(0);
    if (alpha==COPY_ALPHA_ZERO || alpha==COPY_ALPHA_OPAQUE) {
        const v128_t fill=wasm_i32x4_splat(alpha ? -1 : 0);
        for (unsigned i=0;i<count;i+=4) {
            v128_t v=wasm_v128_load(src+4*i);
            wasm_v128_store(dst+4*i,wasm_i8x16_shuffle(v,fill,2,1,0,16,6,5,4,16,10,9,8,16,14,13,12,16));
        }
        return;
    }
    const v128_t opaque=wasm_i32x4_splat(0xff000000u);
    for (unsigned i=0;i<count;i+=4) {
        v128_t v=wasm_v128_load(src+4*i);
        v=wasm_i8x16_shuffle(v,v,2,1,0,3,6,5,4,7,10,9,8,11,14,13,12,15);
        if (alpha==COPY_ALPHA_GLASS) {
            /* Match glass_pixel for explicit alpha, black erasure and GDI RGB. */
            v128_t color=wasm_i32x4_ne(v,zero);
            v128_t no_alpha=wasm_i32x4_eq(wasm_v128_and(v,opaque),zero);
            v=wasm_v128_or(v,wasm_v128_and(wasm_v128_and(color,no_alpha),opaque));
        } else if (wasm_v128_any_true(wasm_v128_andnot(opaque,v))) {
            /* Match overlay_pixel. Preserve premultiplied colors, make
             * invalid ones opaque and encode an explicit clear as white. */
            v128_t a=wasm_i8x16_shuffle(v,v,3,3,3,3,7,7,7,7,11,11,11,11,15,15,15,15);
            v128_t invalid=wasm_i32x4_ne(wasm_u8x16_gt(v,a),zero);
            v128_t clear=wasm_i32x4_eq(v,zero);
            v=wasm_v128_or(v,wasm_v128_bitselect(invalid,clear,opaque));
        }
        wasm_v128_store(dst+4*i,v);
    }
}

/* Copy validated, word-aligned scanlines. A page in one image can end
 * halfway through a page in the other, and neither mapping has to be
 * contiguous. Translate once for each span shared by both pages. */
static void raster_copy_row(uintptr_t dst,uintptr_t src,unsigned width,unsigned alpha)
{
    while (width) {
        unsigned count=(PAGE-src%PAGE)/4;
        unsigned room=(PAGE-dst%PAGE)/4;
        if (count>room) count=room;
        if (count>width) count=width;
        const unsigned char *in=translate(src,READ);
        unsigned char *out=translate(dst,WRITE);
        unsigned i=0;
        if (count>=4 && ((uintptr_t)out<=(uintptr_t)in || (uintptr_t)out-(uintptr_t)in>=count*4)) {
            i=count&~3u;
            raster_copy_vectors(out,in,i,alpha);
        }
        for (;i<count;i++) {
            unsigned bgra;
            __builtin_memcpy(&bgra,in+4*i,4);
            unsigned pixel=__builtin_bswap32(bgra)>>8;
            if (alpha==COPY_ALPHA_GLASS) pixel=glass_pixel(pixel,bgra>>24);
            else if (alpha==COPY_ALPHA_OVERLAY && (bgra>>24)!=255)
                pixel=overlay_pixel(pixel,bgra>>24);
            else if (alpha) pixel|=0xff000000u;
            __builtin_memcpy(out+4*i,&pixel,4);
        }
        src+=4*count;
        dst+=4*count;
        width-=count;
    }
}

static int raster_request(unsigned kind,uintptr_t va)
{
    if (kind==RASTER_MESH) {
        struct raster_mesh q;
        if (!guest_can_access(va,sizeof(q),READ)) return 0;
        guest_read(&q,va,sizeof(q));
        if (!q.count || q.count>RASTER_MESH_LIMIT || q.count%3 ||
            (q.index_size!=2 && q.index_size!=4) || q.capacity>0x07ffffff ||
            q.target.mode==RASTER_ALPHA || q.clip.left<0 || q.clip.top<0 ||
            q.clip.right>(int)q.target.width || q.clip.bottom>(int)q.target.height ||
            !raster_map(&q.target,READ|WRITE) || (q.mask.pixels && !raster_map(&q.mask,READ))) return 0;
        const unsigned char *idx=guest_linear((uintptr_t)q.indices,q.count*q.index_size,READ);
        if (!idx) return 0;
        /* Validate and transform the entire batch before the first blend.
         * A declined batch can then be replayed by the scalar Wine path. */
        struct raster_colored vertices[RASTER_MESH_LIMIT];
        for (unsigned i=0;i<q.count;i++,idx+=q.index_size) {
            unsigned index=0;
            __builtin_memcpy(&index,idx,q.index_size);
            int64_t n=(int64_t)q.base+index;
            if (n<0 || n>=q.capacity || (uintptr_t)q.vertices>=VA_LIMIT) return 0;
            uintptr_t address=(uintptr_t)q.vertices+n*32;
            float p[8];
            if (!guest_can_access(address,sizeof(p),READ)) return 0;
            guest_read(p,address,sizeof(p));
            if (!raster_transform(&vertices[i],p,q.scale,&q.target)) return 0;
        }
        struct raster_view dst={.image=q.target},src={.image=q.mask};
        for (unsigned i=0;i<q.count;i+=3)
            indexed_triangle(vertices+i,q.clip,&dst,q.mask.pixels?&src:NULL,q.linear);
        return 1;
    }
    if (kind==RASTER_TRIANGLE) {
        struct raster_triangle q;
        if (!guest_can_access(va,sizeof(q),READ)) return 0;
        guest_read(&q,va,sizeof(q));
        if (q.target.mode==RASTER_ALPHA || q.clip.left<0 || q.clip.top<0 ||
            q.clip.right>(int)q.target.width || q.clip.bottom>(int)q.target.height) return 0;
        for (unsigned i=0;i<3;i++) {
            struct raster_vertex p=q.v[i].p;
            if (!(p.x>=-65536 && p.x<=65536 && p.y>=-65536 && p.y<=65536)) return 0;
        }
        if (!raster_map(&q.target,READ|WRITE) || (q.mask.pixels && !raster_map(&q.mask,READ))) return 0;
        struct raster_view dst={.image=q.target},src={.image=q.mask};
        indexed_triangle(q.v,q.clip,&dst,q.mask.pixels?&src:NULL,q.linear);
        return 1;
    }
    if (kind==RASTER_COPY) {
        struct raster_copy q;
        if (!guest_can_access(va,sizeof(q),READ)) return 0;
        guest_read(&q,va,sizeof(q));
        if (!q.width || !q.height || q.width>16384 || q.height>16384 ||
            q.width*q.height>16777216 || q.alpha>COPY_ALPHA_GLASS ||
            (((uintptr_t)q.src|(uintptr_t)q.dst|q.src_stride|q.dst_stride)&3)) return 0;
        /* A later row can be unmapped. Validate all rows before writing. */
        for (unsigned j=0;j<q.height;j++) {
            if (!guest_can_access((uintptr_t)q.src+(intptr_t)j*q.src_stride,q.width*4,READ) ||
                !guest_can_access((uintptr_t)q.dst+(intptr_t)j*q.dst_stride,q.width*4,WRITE)) return 0;
        }
        for (unsigned j=0;j<q.height;j++)
            raster_copy_row((uintptr_t)q.dst+(intptr_t)j*q.dst_stride,
                            (uintptr_t)q.src+(intptr_t)j*q.src_stride,q.width,q.alpha);
        return 1;
    }
    if (kind==RASTER_SOLID) {
        struct raster_solid q;
        if (!guest_can_access(va,sizeof(q),READ)) return 0;
        guest_read(&q,va,sizeof(q));
        if (!q.count || q.count>16777216 || q.alpha>255) return 0;
        if (((uintptr_t)q.pixels&3) || !guest_can_access((uintptr_t)q.pixels,4*q.count,READ|WRITE)) return 0;
        struct raster_view view={.image.pixels=q.pixels};
        unsigned inv=q.replace?0:255-q.alpha;
        for (unsigned i=0;i<q.count;i++) {
            unsigned char *dst=raster_pixel(&view,4*i,READ|WRITE);
            for (unsigned k=0;k<4;k++)
                dst[k]=(q.color[k]*q.alpha+dst[k]*inv+127)/255;
            if (q.opaque) dst[3]=255;
        }
        return 1;
    }
    return 0;
}
