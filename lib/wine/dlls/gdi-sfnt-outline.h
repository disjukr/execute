/* Compact unhinted TrueType outlines. OpenType glyf/loca fields
 * are consumed as read-only data; never interpret hint instructions.
 * The caller is responsible for clipping and committing the paint. */
struct outline_xy { double x,y; };
struct outline_edge { struct outline_xy from,to; };
struct outline_path {
    struct outline_edge *lines;
    SIZE_T count,capacity;
    SIZE_T edge_limit;
};
struct outline_point { INT x,y; BYTE flags; };

static BOOL outline_line(struct outline_path *out,struct outline_xy from,struct outline_xy to)
{
    if (from.y==to.y) return TRUE; /* Horizontal edges do not cross a scanline. */
    if (out->edge_limit && out->count>=out->edge_limit) return FALSE;
    if (out->count==out->capacity) {
        SIZE_T limit=~(SIZE_T)0/sizeof(*out->lines);
        if (out->capacity>limit/2) return FALSE;
        SIZE_T next=out->capacity ? 2*out->capacity : 32;
        if (out->edge_limit && next>out->edge_limit) next=out->edge_limit;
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

static struct outline_xy outline_position(const struct outline_point *p,struct sfnt_scale scale,
                                          double x,double baseline)
{
    return (struct outline_xy){x+(double)p->x*scale.x/65536,baseline-(double)p->y*scale.y/65536};
}

static BOOL outline_contour(struct outline_path *out,const struct outline_point *points,UINT count,
                            struct sfnt_scale scale,double x,double baseline)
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

static BOOL sfnt_face_outline(const struct gdi_face_design *face,UINT glyph,struct sfnt_scale em_scale,
                              double x,double baseline,struct outline_path *path,BOOL allow_composite)
{
    struct sfnt_view view;
    if (!sfnt_glyph_record(face,glyph,&view)) return FALSE;
    if (!view.size) return TRUE; /* A real glyph with no ink, e.g. space. */
    const BYTE *record=view.bytes,*end=record+view.size;
    INT contours=sfnt_i16(record);
    if (contours<0) {
        if (contours!=-1 || !allow_composite) return FALSE;
        struct sfnt_component parts[SFNT_MAX_PARTS];
        UINT count=sfnt_components(face,view,parts);
        if (!count) return FALSE;
        path->edge_limit=4096;
        for (UINT i=0;i<count;i++) {
            const struct sfnt_component *part=parts+i;
            double dx=(double)part->dx*em_scale.x/65536;
            double dy=(double)part->dy*em_scale.y/65536;
            if (part->flags&SFNT_ROUND_OFFSET) {
                dx=scale_face_int(part->dx,em_scale.x,65536);
                dy=scale_face_int(part->dy,em_scale.y,65536);
            }
            /* Coordinates are in design units with the Y axis pointing up. */
            if (!sfnt_face_outline(face,part->glyph,em_scale,x+dx,baseline-dy,path,FALSE)) return FALSE;
        }
        return TRUE;
    }
    if (!contours) return TRUE;
    if ((UINT)contours>(view.size-10)/2 || 12u+2*contours>view.size) return FALSE;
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
        if (!outline_contour(path,points+first,last-first,em_scale,x,baseline))
            goto done;
        first=last;
    }
    ok=TRUE;
done:
    free(points);
    return ok;
}

static BOOL sfnt_glyph_outline(const struct gdi_face_design *face,UINT glyph,struct sfnt_scale em_scale,
                               double x,double baseline,struct outline_path *path)
{
    return sfnt_face_outline(face,glyph,em_scale,x,baseline,path,TRUE);
}
