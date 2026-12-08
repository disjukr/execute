/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Simple monotone-free scan conversion on the selected full Wine memory
 * DC. This is a monochrome static TrueType slice, not a Windows font
 * rasterizer, compact GDI surface/handle, or native call. */
#define WINE_RASTER_WIDTH 1024
#define WINE_RASTER_EDGES 8192u
#define WINE_RASTER_RUN 128u
#define WINE_RASTER_WORK 4194304u
#define WINE_RASTER_IGNORE_LANGUAGE 0x1000u
#define WINE_RASTER_OPAQUE 0x0002u
#define WINE_RASTER_CLIPPED 0x0004u

struct wine_raster_vec { int32_t x,y; };
struct wine_raster_edge { struct wine_raster_vec a,b; };
struct wine_raster_work {
    UINT edges;
    INT y_min,y_max;
    struct wine_outline_point source[WINE_OUTLINE_MAX_POINTS];
    struct wine_raster_edge line[WINE_RASTER_EDGES];
    INT crossing[WINE_RASTER_WIDTH+1];
    BYTE mask[];
};

static int wine_raster_line(struct wine_raster_work *work,
                            struct wine_raster_vec a,struct wine_raster_vec b)
{
    if (a.y==b.y) return 1; /* Horizontal edges do not change winding. */
    if (work->edges==WINE_RASTER_EDGES) return 0;
    work->line[work->edges++]=(struct wine_raster_edge){a,b};
    if (a.y<work->y_min) work->y_min=a.y;
    if (b.y<work->y_min) work->y_min=b.y;
    if (a.y>work->y_max) work->y_max=a.y;
    if (b.y>work->y_max) work->y_max=b.y;
    return 1;
}

static struct wine_raster_vec wine_raster_mid(struct wine_raster_vec a,struct wine_raster_vec b)
{
    return (struct wine_raster_vec){(a.x+b.x)/2,(a.y+b.y)/2};
}

static int wine_raster_quad(struct wine_raster_work *work,struct wine_raster_vec a,
                            struct wine_raster_vec b,struct wine_raster_vec c,unsigned depth)
{
    /* De Casteljau subdivision, at most 1/8 pixel of geometric error
     * in each 26.6 axis before turning a curve into a line segment. */
    const INT dx=a.x+c.x-2*b.x,dy=a.y+c.y-2*b.y;
    if (dx>=-32 && dx<=32 && dy>=-32 && dy<=32) return wine_raster_line(work,a,c);
    if (!depth) return 0;
    const struct wine_raster_vec ab=wine_raster_mid(a,b),bc=wine_raster_mid(b,c),
                                 middle=wine_raster_mid(ab,bc);
    return wine_raster_quad(work,a,ab,middle,depth-1) &&
           wine_raster_quad(work,middle,bc,c,depth-1);
}

static struct wine_raster_vec wine_raster_point(struct wine_outline_point point,
                                                INT pen,INT baseline,UINT scale)
{
    return (struct wine_raster_vec){pen+scale_face_int(point.x*64,scale,65536),
                                  baseline-scale_face_int(point.y*64,scale,65536)};
}

static int wine_raster_glyph(struct wine_raster_work *work,struct sfnt_view glyph,
                             UINT scale,INT pen,INT baseline)
{
    work->edges=0;
    work->y_min=INT32_MAX;
    work->y_max=INT32_MIN;
    if (!glyph.size) return 1; /* Space still advances. */
    if (glyph.size<12) return 0;
    const INT contours=sfnt_i16(glyph.bytes);
    if (contours<=0 || (UINT)contours>(glyph.size-12)/2 ||
        sfnt_u16(glyph.bytes+10+2*contours)) return 0;
    const UINT count=sfnt_u16(glyph.bytes+10+2*(contours-1))+1;
    if (count>WINE_OUTLINE_MAX_POINTS || count<(UINT)contours) return 0;
    for (UINT c=1;c<(UINT)contours;++c)
        if (sfnt_u16(glyph.bytes+10+2*c)<=sfnt_u16(glyph.bytes+8+2*c)) return 0;
    if (!wine_outline_decode(glyph,(UINT)contours,count,work->source)) return 0;

    INT xmin=work->source[0].x,xmax=xmin,ymin=work->source[0].y,ymax=ymin;
    for (UINT i=1;i<count;++i) {
        const struct wine_outline_point p=work->source[i];
        if (p.x<xmin) xmin=p.x;
        if (p.x>xmax) xmax=p.x;
        if (p.y<ymin) ymin=p.y;
        if (p.y>ymax) ymax=p.y;
    }
    if (xmin!=sfnt_i16(glyph.bytes+2) || xmax!=sfnt_i16(glyph.bytes+6) ||
        ymin!=sfnt_i16(glyph.bytes+4) || ymax!=sfnt_i16(glyph.bytes+8)) return 0;

    UINT i=0;
    for (UINT c=0;c<(UINT)contours;++c) {
        const UINT end=sfnt_u16(glyph.bytes+10+2*c);
        if (i==end) { ++i; continue; }
        if (!(work->source[i].flags&1)) return 0; /* Same simple on-curve start as native outline. */
        const struct wine_raster_vec start=wine_raster_point(work->source[i++],pen,baseline,scale);
        struct wine_raster_vec last=start;
        while (i<=end) {
            const struct wine_outline_point p=work->source[i++];
            const struct wine_raster_vec next=wine_raster_point(p,pen,baseline,scale);
            if (p.flags&1) {
                if (!wine_raster_line(work,last,next)) return 0;
                last=next;
            } else {
                struct wine_raster_vec finish=start;
                if (i<=end) {
                    finish=wine_raster_point(work->source[i],pen,baseline,scale);
                    if (work->source[i].flags&1) ++i;
                    else finish=wine_raster_mid(next,finish);
                }
                if (!wine_raster_quad(work,last,next,finish,10)) return 0;
                last=finish;
            }
        }
        if (!wine_raster_line(work,last,start)) return 0;
    }
    return 1;
}

static INT wine_raster_ceil(int64_t n,int64_t d)
{
    return (INT)(n/d+(n%d>0));
}

static int wine_raster_coverage(struct wine_raster_work *work,INT width,INT height,UINT *budget)
{
    if (!work->edges) return 1;
    INT first=wine_raster_ceil((int64_t)work->y_min-32,64);
    INT last=wine_raster_ceil((int64_t)work->y_max-32,64);
    if (first<0) first=0;
    if (last>height) last=height;
    if (first>=last) return 1;
    const UINT cost=(UINT)(last-first)*(work->edges+width);
    if (cost>*budget) return 0;
    *budget-=cost;
    for (INT row=first;row<last;++row) {
        const INT sample=row*64+32;
        __builtin_memset(work->crossing,0,(width+1)*sizeof(INT));
        for (UINT i=0;i<work->edges;++i) {
            struct wine_raster_vec low=work->line[i].a,high=work->line[i].b;
            int winding=1;
            if (low.y>high.y) {
                const struct wine_raster_vec saved=low;
                low=high; high=saved;
                winding=-1;
            }
            if (sample<low.y || sample>=high.y) continue;
            const int64_t dy=(int64_t)high.y-low.y;
            const int64_t n=(low.x-32)*dy+((int64_t)sample-low.y)*(high.x-low.x);
            INT column=wine_raster_ceil(n,64*dy);
            if (column<0) column=0;
            if (column<width) work->crossing[column]+=winding;
        }
        INT winding=0;
        BYTE *mask=work->mask+(UINT)row*width;
        for (INT x=0;x<width;++x) {
            winding+=work->crossing[x];
            if (winding) mask[x]=1;
        }
    }
    return 1;
}

static int wine_raster_between(INT low,INT value,INT high)
{
    return value>=low && value<high;
}

static INT wine_raster_clamp(INT n,INT extent)
{
    return n<0 ? 0 : n>extent ? extent : n;
}

static void wine_raster_order_rect(struct wine_gdi_rect *rect,INT width,INT height)
{
    if (rect->left>rect->right) {
        const INT temp=rect->left; rect->left=rect->right; rect->right=temp;
    }
    if (rect->top>rect->bottom) {
        const INT temp=rect->top; rect->top=rect->bottom; rect->bottom=temp;
    }
    rect->left=wine_raster_clamp(rect->left,width);
    rect->right=wine_raster_clamp(rect->right,width);
    rect->top=wine_raster_clamp(rect->top,height);
    rect->bottom=wine_raster_clamp(rect->bottom,height);
}

static int wine_gdi_raster_text(uint64_t handle,INT x,INT y,UINT flags,
                                uintptr_t rectangle,uintptr_t input,UINT count)
{
    const UINT rect_flags=flags&(WINE_RASTER_OPAQUE|WINE_RASTER_CLIPPED);
    if (flags&~(WINE_RASTER_IGNORE_LANGUAGE|WINE_RASTER_OPAQUE|WINE_RASTER_CLIPPED) ||
        (rect_flags && !rectangle) || count>WINE_RASTER_RUN ||
        (count && (!(flags&WINE_RASTER_IGNORE_LANGUAGE) || !input ||
                   x<-65536 || x>65536 || y<-65536 || y>65536))) return 0;
    UINT scale=0;
    TEXTMETRICW text={0};
    DC_ATTR attr={0};
    struct wine_gdi_dib target={0};
    const struct wine_gdi_font_resource *face=NULL;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    const struct wine_gdi_memory_object *font=dc ? wine_gdi_font_object(dc->state.dc.font) : NULL;
    const struct wine_gdi_memory_object *bitmap=dc ? wine_gdi_dib_object(dc->state.dc.bitmap) : NULL;
    if (bitmap && bitmap->state.dib.owner==handle && !bitmap->state.dib.deleted &&
        !bitmap->state.dib.section && !dc->state.dc.seed) {
        const uintptr_t address=wine_gdi_memory.attrs+(dc-wine_gdi_memory.objects)*sizeof(attr);
        if (guest_can_access(address,sizeof(attr),READ)) {
            guest_read(&attr,address,sizeof(attr));
            if (attr.hdc==handle && !attr.disabled && !attr.save_level &&
                attr.graphics_mode==1 && attr.map_mode==1 && !attr.text_align &&
                (attr.background_mode==1 ||
                 (attr.background_mode==2 && (!count ||
                  rect_flags==(WINE_RASTER_OPAQUE|WINE_RASTER_CLIPPED)))) &&
                !attr.char_extra && !attr.layout && !attr.emf && !attr.print &&
                (!count || !(attr.text_color&0xff000000u)) &&
                (!(flags&WINE_RASTER_OPAQUE) || !(attr.background_color&0xff000000u)) &&
                !attr.wnd_org.x && !attr.wnd_org.y && !attr.vport_org.x && !attr.vport_org.y &&
                attr.wnd_ext.x==1 && attr.wnd_ext.y==1 && attr.vport_ext.x==1 && attr.vport_ext.y==1) {
                target=bitmap->state.dib;
                if (count && font && dc->state.dc.face) {
                    const LOGFONTW *request=&font->state.font.request;
                    /* NONANTIALIASED_QUALITY only; synthesized decorations
                     * and styles are outside this renderer's contract. */
                    if (request->lfQuality==3 && !request->lfUnderline && !request->lfStrikeOut &&
                        sfnt_em_scale(&dc->state.dc.face->face,request->lfHeight,&scale)) {
                        face=dc->state.dc.face;
                        text=dc->state.dc.metrics;
                    }
                }
            }
        }
    }
    wine_gdi_unlock();
    if (!target.pixels ||
        target.info.width<=0 || target.info.width>WINE_RASTER_WIDTH ||
        target.info.height>=0 || target.info.height<-WINE_RASTER_WIDTH ||
        target.info.planes!=1 || target.info.bpp!=32 || target.info.compression ||
        (count && (!face || !face->face.char_map.bytes || scale>65536 ||
                   ((uint64_t)scale*face->face.em)>256u*65536u))) return 0;
    const INT width=target.info.width,height=-target.info.height;
    if (target.stride!=(UINT)width*4 || attr.vis_rect.left || attr.vis_rect.top ||
        attr.vis_rect.right!=width || attr.vis_rect.bottom!=height) return 0;
    struct wine_outline_directory directory;
    if (count && !wine_outline_directory(face,&directory,1)) return 0;

    WORD codes[WINE_RASTER_RUN];
    struct wine_gdi_rect rect={0,0,width,height};
    const size_t span=(size_t)count*sizeof(WORD);
    const UINT mask_size=(UINT)width*height;
    const size_t alloc=WINE_GDI_ROUND_PAGES(sizeof(struct wine_raster_work)+mask_size);
    begin_mapping();
    struct wine_raster_work *work=NULL;
    const int valid=(!rect_flags || guest_can_access(rectangle,sizeof(rect),READ)) &&
                    (!count || guest_can_access(input,span,READ));
    if (valid) {
        if (rect_flags) guest_read(&rect,rectangle,sizeof(rect));
        if (count) {
            guest_read(codes,input,span);
            work=vm_frames(alloc);
        }
    }
    end_mapping();
    if (!valid || (count && !work)) return 0;
    if (rect_flags) wine_raster_order_rect(&rect,width,height);
    if (!work && !(flags&WINE_RASTER_OPAQUE)) return 1;
    if (work) __builtin_memset(work->mask,0,mask_size);
    const INT baseline=count ? (y+text.tmAscent)*64 : 0;
    INT pen=count ? x*64 : 0,result=0;
    UINT budget=WINE_RASTER_WORK;
    for (UINT i=0;i<count;++i) {
        const WORD code=codes[i];
        if (code>=0xd800 && code<=0xdfff) goto done;
        const UINT glyph=sfnt_glyph_index(&face->face,code);
        struct sfnt_view shape;
        if (!glyph || !wine_outline_glyph(&directory,glyph,&shape)) goto done;
        if (shape.size) {
            /* Only the same physically aligned simple glyphs as native
             * outlines: never approximate phantom-point translation. */
            const struct gdi_face_design *design=&face->face;
            const UINT last=design->full_metrics-1;
            const UINT left=glyph<=last ? 4*glyph+2 : 4*(last+1)+2*(glyph-last-1);
            if (shape.size<10 || sfnt_i16(shape.bytes+2)!=sfnt_i16(design->advances.bytes+left))
                goto done;
        }
        if (!wine_raster_glyph(work,shape,scale,pen,baseline) ||
            !wine_raster_coverage(work,width,height,&budget)) goto done;
        pen+=wine_gdi_cell_advance(&face->face,glyph,scale,&text)*64;
    }

    /* For each pixel, glyph ink has precedence over the optional explicit
     * fill. The actual pixels do not change until every glyph and both
     * caller spans have passed preflight. RECT was snapped by value so a
     * caller may even place it in the selected bitmap's output memory. */
    begin_mapping();
    if (guest_can_access(target.pixels,(size_t)target.stride*height,WRITE)) {
        const BYTE ink[]={attr.text_color>>16,attr.text_color>>8,attr.text_color};
        const BYTE paper[]={attr.background_color>>16,attr.background_color>>8,attr.background_color};
        const int only_rect=!work || (flags&WINE_RASTER_CLIPPED);
        const INT top=only_rect ? rect.top : 0,bottom=only_rect ? rect.bottom : height;
        const INT left=only_rect ? rect.left : 0,right=only_rect ? rect.right : width;
        for (INT row=top;row<bottom;++row) {
            const uintptr_t pixels=target.pixels+(size_t)row*target.stride;
            const BYTE *mask=work ? work->mask+(size_t)row*width : NULL;
            const int row_in=wine_raster_between(rect.top,row,rect.bottom);
            for (INT col=left;col<right;++col) {
                const int in=row_in && wine_raster_between(rect.left,col,rect.right);
                if (mask && mask[col] && (!(flags&WINE_RASTER_CLIPPED) || in))
                    guest_write(pixels+(size_t)col*4,ink,3);
                else if (in && (flags&WINE_RASTER_OPAQUE))
                    guest_write(pixels+(size_t)col*4,paper,3);
            }
        }
        result=1;
    }
    end_mapping();
done:
    if (work) {
        begin_mapping();
        vm_release_frames(work,alloc);
        end_mapping();
    }
    return result;
}
