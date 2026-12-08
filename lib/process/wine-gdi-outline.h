/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Bounded simple TrueType outlines over the selected full-Wine face's owned
 * SFNT bytes. The native contour packing follows Wine win32u/freetype.c
 * (get_native_glyph_outline, FTVectorToPOINTFX, Wine project contributors).
 * No font bytecode, compound/variable glyphs, bitmap/raster, synthesized
 * style, matrix transform, or other GDI namespace is substituted here. */
struct wine_glyph_metrics {
    uint32_t width,height;
    int32_t origin_x,origin_y;
    int16_t advance_x,advance_y;
};
struct wine_outline_point { int16_t x,y; BYTE flags; };
struct wine_outline_fixed { uint16_t fract; int16_t value; };
struct wine_outline_pointfx { struct wine_outline_fixed x,y; };
struct wine_outline_polygon { uint32_t size,type; struct wine_outline_pointfx start; };
struct wine_outline_curve { uint16_t type,count; };
_Static_assert(sizeof(struct wine_glyph_metrics)==20 &&
    sizeof(struct wine_outline_polygon)==16 &&
    sizeof(struct wine_outline_curve)==4 &&
    sizeof(struct wine_outline_pointfx)==8,"Wine AMD64 native outline ABI");

#define WINE_OUTLINE_TAG(a,b,c,d) ((DWORD)(a)<<24 | (DWORD)(b)<<16 | (DWORD)(c)<<8 | (DWORD)(d))
#define WINE_OUTLINE_MAX_POINTS 4096u
#define WINE_OUTLINE_NATIVE_INDEX_UNHINTED (2u|0x80u|0x100u)

struct wine_outline_directory {
    struct sfnt_view locations,shapes;
    UINT long_offsets;
};

static int wine_outline_directory(const struct wine_gdi_font_resource *face,
                                  struct wine_outline_directory *out,int require_static_advances)
{
    const struct sfnt_view font={face->bytes,face->byte_size};
    const UINT tables=sfnt_u16(font.bytes+4);
    const struct sfnt_view head=sfnt_table(font,tables,WINE_OUTLINE_TAG('h','e','a','d'));
    const struct sfnt_view loca=sfnt_table(font,tables,WINE_OUTLINE_TAG('l','o','c','a'));
    const struct sfnt_view glyf=sfnt_table(font,tables,WINE_OUTLINE_TAG('g','l','y','f'));
    for (UINT i=0;i<tables;++i) {
        const DWORD tag=sfnt_u32(font.bytes+12+16*i);
        if (tag==WINE_OUTLINE_TAG('f','v','a','r') || tag==WINE_OUTLINE_TAG('g','v','a','r') ||
            (require_static_advances &&
             (tag==WINE_OUTLINE_TAG('f','p','g','m') || tag==WINE_OUTLINE_TAG('p','r','e','p') ||
              tag==WINE_OUTLINE_TAG('c','v','t',' ') || tag==WINE_OUTLINE_TAG('H','V','A','R')))) return 0;
    }
    if (head.size<54 || !glyf.bytes || !loca.bytes || sfnt_i16(head.bytes+52) ||
        (require_static_advances && (sfnt_u16(head.bytes+16)&16))) return 0;
    const INT format=sfnt_i16(head.bytes+50);
    if (format<0 || format>1 || (face->face.glyph_count+1)*(2u<<format)!=loca.size) return 0;
    *out=(struct wine_outline_directory){loca,glyf,format};
    return 1;
}

static int wine_outline_glyph(const struct wine_outline_directory *directory,UINT index,
                             struct sfnt_view *glyph)
{
    const UINT stride=2u<<directory->long_offsets;
    if (index+1>=directory->locations.size/stride) return 0;
    const BYTE *entry=directory->locations.bytes+index*stride;
    const UINT start=directory->long_offsets ? sfnt_u32(entry) : 2*sfnt_u16(entry);
    const UINT end=directory->long_offsets ? sfnt_u32(entry+stride) : 2*sfnt_u16(entry+stride);
    if (start>end || end>directory->shapes.size) return 0;
    *glyph=(struct sfnt_view){directory->shapes.bytes+start,end-start};
    return 1;
}

static int wine_outline_decode(struct sfnt_view glyph,UINT contours,UINT count,
                               struct wine_outline_point *points)
{
    if (glyph.size<12+2*contours) return 0;
    const UINT instructions=sfnt_u16(glyph.bytes+10+2*contours);
    UINT offset=12+2*contours;
    if (instructions>glyph.size-offset) return 0;
    offset+=instructions; /* GGO_UNHINTED must not execute these instructions. */
    for (UINT i=0;i<count;) {
        if (offset>=glyph.size) return 0;
        const BYTE flags=glyph.bytes[offset++];
        if (flags&0x80) return 0;
        UINT repeat=1;
        if (flags&8) {
            if (offset>=glyph.size) return 0;
            repeat+=(UINT)glyph.bytes[offset++];
        }
        if (repeat>count-i) return 0;
        while (repeat--) points[i++].flags=flags;
    }
    for (unsigned axis=0;axis<2;++axis) {
        INT coordinate=0;
        const BYTE short_bit=2u<<axis,same_bit=16u<<axis;
        for (UINT i=0;i<count;++i) {
            BYTE flags=points[i].flags;
            if (flags&short_bit) {
                if (offset>=glyph.size) return 0;
                INT delta=glyph.bytes[offset++];
                coordinate+=(flags&same_bit) ? delta : -delta;
            } else if (!(flags&same_bit)) {
                if (glyph.size-offset<2) return 0;
                coordinate+=sfnt_i16(glyph.bytes+offset);
                offset+=2;
            }
            if (coordinate<INT16_MIN || coordinate>INT16_MAX) return 0;
            if (axis) points[i].y=coordinate;
            else points[i].x=coordinate;
        }
    }
    return 1;
}

static struct wine_outline_fixed wine_outline_fixed(INT value,UINT scale)
{
    /* Match the 26.6 FT_Vector-to-POINTFX mapping of the pinned Wine driver. */
    const INT v=scale_face_int(value*64,scale,65536);
    const UINT low=(v&63)<<10;
    return (struct wine_outline_fixed){low | (low>>6) | (low>>12),v>>6};
}

static struct wine_outline_pointfx wine_outline_fx(struct wine_outline_point point,UINT scale)
{
    return (struct wine_outline_pointfx){wine_outline_fixed(point.x,scale),
                                        wine_outline_fixed(point.y,scale)};
}

static UINT wine_outline_pack(struct sfnt_view glyph,UINT contours,
                              const struct wine_outline_point *points,UINT scale,BYTE *encoded)
{
    UINT i=0,size=0;
    for (UINT c=0;c<contours;++c) {
        const UINT end=sfnt_u16(glyph.bytes+10+2*c);
        if (i==end) { ++i; continue; } /* Pinned Wine ignores one-point contours. */
        const UINT start=i++,header=size;
        if (!(points[start].flags&1)) return 0; /* No invented implied start. */
        size+=sizeof(struct wine_outline_polygon);
        while (i<=end) {
            const UINT first=i;
            const int line=(points[i].flags&1)!=0;
            do { ++i; } while (i<=end && !!(points[i].flags&1)==line);
            const UINT n=i-first+(!line);
            const struct wine_outline_curve curve={line ? 1 : 2,n};
            __builtin_memcpy(encoded+size,&curve,sizeof(curve)); size+=sizeof(curve);
            for (UINT p=0;p<n;++p) {
                const struct wine_outline_pointfx fx=wine_outline_fx(
                    points[first+p<=end ? first+p : start],scale);
                __builtin_memcpy(encoded+size,&fx,sizeof(fx)); size+=sizeof(fx);
            }
            if (!line && i<=end) ++i; /* QSPLINE ends at the following on-curve point. */
        }
        const struct wine_outline_polygon polygon={size-header,24,wine_outline_fx(points[start],scale)};
        __builtin_memcpy(encoded+header,&polygon,sizeof(polygon));
    }
    return size;
}

static int wine_outline_metrics(const struct wine_gdi_font_resource *face,UINT index,UINT scale,
                                const TEXTMETRICW *text,struct sfnt_view glyph,
                                struct wine_glyph_metrics *result)
{
    const struct gdi_face_design *design=&face->face;
    const UINT last=design->full_metrics-1;
    const INT left_bearing=sfnt_i16(design->advances.bytes+
                                  (index<=last ? 4*index+2 : 4*(last+1)+2*(index-last-1)));
    INT x0=0,x1=0,y0=0,y1=0;
    if (glyph.size) {
        const INT gx0=sfnt_i16(glyph.bytes+2),gx1=sfnt_i16(glyph.bytes+6),
                  gy0=sfnt_i16(glyph.bytes+4),gy1=sfnt_i16(glyph.bytes+8);
        /* Avoid approximating the TrueType phantom-point translation until
         * outline and origin share that policy. */
        if (gx0!=left_bearing || gx1<gx0 || gy1<gy0) return 0;
        x0=scale_face_int(gx0*64,scale,65536)>>6;
        x1=(scale_face_int(gx1*64,scale,65536)+63)>>6;
        y0=scale_face_int(gy0*64,scale,65536)>>6;
        y1=(scale_face_int(gy1*64,scale,65536)+63)>>6;
        if (y1>text->tmAscent) y1=text->tmAscent;
        if (y0 < -text->tmDescent) y0=-text->tmDescent;
        if (y1<y0) y1=y0;
    }
    const INT cell=wine_gdi_cell_advance(design,index,scale,text);
    if (cell>INT16_MAX) return 0;
    *result=(struct wine_glyph_metrics){x1>x0 ? x1-x0 : 1,y1>y0 ? y1-y0 : 1,x0,y1,cell,0};
    return 1;
}

static uint32_t wine_gdi_glyph_outline(uint64_t handle,UINT index,UINT format,uintptr_t metrics,
                                      UINT length,uintptr_t output,uintptr_t matrix)
{
    static const uint32_t identity[4]={0x00010000,0,0,0x00010000};
    uint32_t mat[4];
    if (format!=WINE_OUTLINE_NATIVE_INDEX_UNHINTED || !metrics || !matrix ||
        !guest_can_access(matrix,sizeof(mat),READ)) return UINT32_MAX;
    guest_read(mat,matrix,sizeof(mat));
    for (unsigned i=0;i<4;++i) if (mat[i]!=identity[i]) return UINT32_MAX;
    index&=0xffffu; /* Pinned NtGdiGetGlyphOutline truncates its UINT here. */

    UINT scale=0;
    TEXTMETRICW text={0};
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    const struct wine_gdi_memory_object *font=dc ? wine_gdi_font_object(dc->state.dc.font) : NULL;
    const struct wine_gdi_font_resource *face=NULL;
    if (font && dc->state.dc.face && wine_gdi_plain_text_dc(dc) &&
        sfnt_em_scale(&dc->state.dc.face->face,font->state.font.request.lfHeight,&scale)) {
        face=dc->state.dc.face;
        text=dc->state.dc.metrics;
    }
    wine_gdi_unlock();
    /* Only the opted-in initial thread can drop this same-plane face. */
    struct sfnt_view glyph;
    struct wine_outline_directory directory;
    /* Bound scale before multiplying design coordinates into signed 26.6. */
    if (!face || scale>32u*65536 || !wine_outline_directory(face,&directory,0) ||
        !wine_outline_glyph(&directory,index,&glyph)) return UINT32_MAX;
    UINT contours=0,count=0,needed=0;
    if (glyph.size) {
        if (glyph.size<12) return UINT32_MAX;
        const INT n=sfnt_i16(glyph.bytes);
        if (n<=0 || (UINT)n>(glyph.size-12)/2) return UINT32_MAX; /* compound/empty header */
        contours=n;
        count=sfnt_u16(glyph.bytes+10+2*(contours-1))+1;
        if (count>WINE_OUTLINE_MAX_POINTS || count<contours) return UINT32_MAX;
        for (UINT c=1;c<contours;++c)
            if (sfnt_u16(glyph.bytes+10+2*c)<=sfnt_u16(glyph.bytes+8+2*c)) return UINT32_MAX;
    }
    struct wine_glyph_metrics actual;
    if (!wine_outline_metrics(face,index,scale,&text,glyph,&actual)) return UINT32_MAX;

    /* One worst-case bounded scratch block owns both parsed points and the
     * finished buffer (at most n poly headers + n curve headers + 2n points).
     * No guest writes until the whole descriptor and writable spans pass. */
    const size_t alloc=count ? WINE_GDI_ROUND_PAGES(count*(sizeof(struct wine_outline_point)+36)) : 0;
    struct wine_outline_point *points=NULL;
    BYTE *encoded=NULL;
    if (alloc) {
        if (alloc>WINE_GDI_FONT_BUDGET-wine_gdi_memory.font_bytes) return UINT32_MAX;
        begin_mapping();
        points=vm_frames(alloc);
        end_mapping();
        if (!points) return UINT32_MAX;
        encoded=(BYTE *)(points+count);
    }
    uint32_t result=UINT32_MAX;
    if (count) {
        if (!wine_outline_decode(glyph,contours,count,points)) goto done;
        INT x0=points[0].x,x1=x0,y0=points[0].y,y1=y0;
        for (UINT i=0;i<count;++i) {
            if (points[i].x<x0) x0=points[i].x;
            if (points[i].x>x1) x1=points[i].x;
            if (points[i].y<y0) y0=points[i].y;
            if (points[i].y>y1) y1=points[i].y;
            /* POINTFX contains signed 16-bit integer components. */
            const INT x=scale_face_int(points[i].x*64,scale,65536)>>6;
            const INT y=scale_face_int(points[i].y*64,scale,65536)>>6;
            if (x<INT16_MIN || x>INT16_MAX || y<INT16_MIN || y>INT16_MAX) goto done;
        }
        if (x0!=sfnt_i16(glyph.bytes+2) || x1!=sfnt_i16(glyph.bytes+6) ||
            y0!=sfnt_i16(glyph.bytes+4) || y1!=sfnt_i16(glyph.bytes+8)) goto done;
        needed=wine_outline_pack(glyph,contours,points,scale,encoded);
        if (!needed) {
            /* Distinguish malformed/unsupported from all single points. */
            if (contours!=count) goto done;
        }
    }
    begin_mapping();
    const int transfer=length && output && needed;
    if (guest_can_access(metrics,sizeof(actual),WRITE) &&
        (!transfer || (length>=needed && guest_can_access(output,needed,WRITE) &&
          (metrics+sizeof(actual)<=output || output+needed<=metrics)))) {
        if (transfer) guest_write(output,encoded,needed);
        guest_write(metrics,&actual,sizeof(actual));
        result=needed;
    }
    end_mapping();
done:
    if (alloc) {
        begin_mapping();
        vm_release_frames(points,alloc);
        end_mapping();
    }
    return result;
}
