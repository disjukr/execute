/* Compact unhinted TrueType simple outlines. OpenType glyf/loca fields
 * are consumed as read-only data; never interpret hint instructions.
 * The caller is responsible for clipping and committing the paint. */
struct outline_xy { double x,y; };
struct outline_edge { struct outline_xy from,to; };
struct outline_path {
    struct outline_edge *lines;
    SIZE_T count,capacity;
#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
    SIZE_T edge_limit;
#endif
};
struct outline_point { INT x,y; BYTE flags; };

static BOOL outline_line(struct outline_path *out,struct outline_xy from,struct outline_xy to)
{
    if (from.y==to.y) return TRUE; /* Horizontal edges do not cross a scanline. */
#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
    if (out->edge_limit && out->count>=out->edge_limit) return FALSE;
#endif
    if (out->count==out->capacity) {
        SIZE_T limit=~(SIZE_T)0/sizeof(*out->lines);
        if (out->capacity>limit/2) return FALSE;
        SIZE_T next=out->capacity ? 2*out->capacity : 32;
#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
        if (out->edge_limit && next>out->edge_limit) next=out->edge_limit;
#endif
        SIZE_T bytes=next*sizeof(*out->lines);
        void *lines=out->lines ? HeapReAlloc(GetProcessHeap(),0,out->lines,bytes) : malloc(bytes);
        if (!lines) return FALSE;
        out->lines=lines;
        out->capacity=next;
    }
    out->lines[out->count++]=(struct outline_edge){from,to};
    return TRUE;
}

static struct outline_xy outline_mid(struct outline_xy a,struct outline_xy b)
{
    return (struct outline_xy){(a.x+b.x)*0.5,(a.y+b.y)*0.5};
}

static BOOL outline_quad(struct outline_path *out,struct outline_xy a,struct outline_xy b,
                         struct outline_xy c,UINT left)
{
    struct outline_xy mid=outline_mid(a,c);
    double dx=b.x-mid.x,dy=b.y-mid.y;
    /* Quadratic curvature, measured in pixel space. Stop only when the
     * error is small; extreme outline sizes that need more fail preflight. */
    if (dx*dx+dy*dy<=0.0625) return outline_line(out,a,c);
    if (!left) return FALSE;
    struct outline_xy ab=outline_mid(a,b),bc=outline_mid(b,c);
    struct outline_xy split=outline_mid(ab,bc);
    return outline_quad(out,a,ab,split,left-1) && outline_quad(out,split,bc,c,left-1);
}

static struct outline_xy outline_position(const struct outline_point *p,double scale,
                                          double x,double baseline)
{
    return (struct outline_xy){x+p->x*scale,baseline-p->y*scale};
}

static BOOL outline_contour(struct outline_path *out,const struct outline_point *points,UINT count,
                            double scale,double x,double baseline)
{
    const struct outline_point *first=points,*last=points+count-1;
    struct outline_xy begin,first_xy=outline_position(first,scale,x,baseline),
                           last_xy=outline_position(last,scale,x,baseline);
    UINT i=0,end=count;
    if (first->flags&1) { begin=first_xy; i++; }
    else if (last->flags&1) { begin=last_xy; end--; }
    else begin=outline_mid(last_xy,first_xy);
    struct outline_xy at=begin;
    while (i<end) {
        struct outline_xy p=outline_position(points+i,scale,x,baseline);
        if (points[i++].flags&1) {
            if (!outline_line(out,at,p)) return FALSE;
            at=p;
            continue;
        }
        struct outline_xy next=begin;
        if (i<end) {
            next=outline_position(points+i,scale,x,baseline);
            if (points[i].flags&1) ++i;
            else next=outline_mid(p,next);
        }
        if (!outline_quad(out,at,p,next,12)) return FALSE;
        at=next;
    }
    return outline_line(out,at,begin);
}

static BOOL outline_axis(const BYTE **source,const BYTE *end,struct outline_point *points,
                         UINT count,BOOL y)
{
    const BYTE *bytes=*source;
    BYTE short_flag=y ? 4 : 2,same_flag=y ? 32 : 16;
    INT value=0;
    for (UINT i=0;i<count;i++) {
        BYTE flags=points[i].flags;
        INT delta=0;
        if (flags&short_flag) {
            if (bytes==end) return FALSE;
            delta=*bytes++;
            if (!(flags&same_flag)) delta=-delta;
        } else if (!(flags&same_flag)) {
            if (end-bytes<2) return FALSE;
            delta=sfnt_i16(bytes);
            bytes+=2;
        }
        value+=delta;
        if (value<SHRT_MIN || value>SHRT_MAX) return FALSE;
        if (y) points[i].y=value;
        else points[i].x=value;
    }
    *source=bytes;
    return TRUE;
}

#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
static BOOL sfnt_face_outline(const struct gdi_face_design *,UINT,UINT,double,double,
                              struct outline_path *,BOOL);

/* OpenType glyf: accept simple components with signed XY offsets only.
 * Point attachments, transforms (including scaling), grid fitting, hint
 * programs, and nested components belong to a different scope. */
static BOOL sfnt_translated_composite(const struct gdi_face_design *face,UINT em_scale,
                                      double x,double baseline,struct outline_path *path,
                                      const BYTE *source,const BYTE *end)
{
    enum { ARGS_WORDS=1, ARGS_XY=2, MORE=0x20, UNSCALED_OFFSET=0x1000 };
    const unsigned accepted=ARGS_WORDS|ARGS_XY|MORE|UNSCALED_OFFSET;
    double scale=(double)em_scale/65536;
    path->edge_limit=4096;
    for (UINT part=0;part<16;part++) {
        if (end-source<4) return FALSE;
        unsigned flags=sfnt_u16(source),glyph=sfnt_u16(source+2);
        source+=4;
        if (!(flags&ARGS_XY) || (flags&~accepted) || glyph>=face->glyph_count) return FALSE;
        INT dx,dy;
        if (flags&ARGS_WORDS) {
            if (end-source<4) return FALSE;
            dx=sfnt_i16(source);
            dy=sfnt_i16(source+2);
            source+=4;
        } else {
            if (end-source<2) return FALSE;
            dx=(source[0]^0x80)-0x80;
            dy=(source[1]^0x80)-0x80;
            source+=2;
        }
        /* Both axes are in design units. Windows coordinates point down. */
        if (!sfnt_face_outline(face,glyph,em_scale,x+dx*scale,baseline-dy*scale,path,FALSE))
            return FALSE;
        if (!(flags&MORE)) return TRUE;
    }
    return FALSE;
}

static BOOL sfnt_face_outline(const struct gdi_face_design *face,UINT glyph,UINT em_scale,
                              double x,double baseline,struct outline_path *path,BOOL allow_composite)
#else
static BOOL sfnt_glyph_outline(const struct gdi_face_design *face,UINT glyph,UINT em_scale,
                               double x,double baseline,struct outline_path *path)
#endif
{
    const BYTE *loc=face->locations.bytes;
    DWORD start,stop;
    if (face->long_offsets) {
        start=sfnt_u32(loc+4*glyph);stop=sfnt_u32(loc+4*(glyph+1));
    } else {
        start=2*sfnt_u16(loc+2*glyph);stop=2*sfnt_u16(loc+2*(glyph+1));
    }
    if (start>stop || stop>face->outlines.size) return FALSE;
    if (start==stop) return TRUE; /* A real glyph with no ink, e.g. space. */
    const BYTE *record=face->outlines.bytes+start,*end=face->outlines.bytes+stop;
    if (stop-start<10) return FALSE;
    INT contours=sfnt_i16(record);
#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
    if (contours<0)
        return contours==-1 && allow_composite &&
            sfnt_translated_composite(face,em_scale,x,baseline,path,record+10,end);
#else
    if (contours<0) return FALSE;
#endif
    if (!contours) return TRUE;
    if ((UINT)contours>(stop-start-10)/2 || 12u+2*contours>stop-start) return FALSE;
    const BYTE *ends=record+10,*source=ends+2*contours;
    UINT instructions=sfnt_u16(source);
    source+=2;
    if (instructions>(SIZE_T)(end-source)) return FALSE;
    source+=instructions;
    UINT count=0;
    for (INT i=0;i<contours;i++) {
        UINT next=1+sfnt_u16(ends+2*i);
        if (next<=count) return FALSE;
        count=next;
    }
    struct outline_point *points=malloc((SIZE_T)count*sizeof(*points));
    if (!points) return FALSE;
    BOOL ok=FALSE;
    for (UINT i=0;i<count;) {
        if (source==end) goto done;
        BYTE flag=*source++;
        if (flag&0x80) goto done;
        UINT repeats=1;
        if (flag&8) {
            if (source==end) goto done;
            repeats+=*source++;
        }
        if (repeats>count-i) goto done;
        while (repeats--) points[i++].flags=flag;
    }
    if (!outline_axis(&source,end,points,count,FALSE) || !outline_axis(&source,end,points,count,TRUE))
        goto done;
    UINT first=0;
    for (INT c=0;c<contours;c++) {
        UINT last=1+sfnt_u16(ends+2*c);
        if (!outline_contour(path,points+first,last-first,(double)em_scale/65536,x,baseline))
            goto done;
        first=last;
    }
    ok=TRUE;
done:
    free(points);
    return ok;
}

#ifdef EXECUTE_TEST_GDI_TRANSLATED_COMPOSITES
static BOOL sfnt_glyph_outline(const struct gdi_face_design *face,UINT glyph,UINT em_scale,
                               double x,double baseline,struct outline_path *path)
{
    return sfnt_face_outline(face,glyph,em_scale,x,baseline,path,TRUE);
}
#endif
