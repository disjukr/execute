/* Compact GDI provider for an explicitly registered, unhinted TrueType face.
 * The metric calculations are adapted from Wine win32u/freetype.c
 * (calc_ppem_for_height and freetype_set_outline_text_metrics). This provider
 * never interprets outlines or font bytecode, discovers any host files, or
 * invents font substitution. Include after GDI handle and DC helpers. */
#define SFNT_TAG(a,b,c,d) ((DWORD)(a)<<24 | (DWORD)(b)<<16 | (DWORD)(c)<<8 | (DWORD)(d))
struct sfnt_view { const BYTE *bytes; DWORD size; };

struct gdi_face_design {
    WCHAR family[LF_FACESIZE];
    UINT em, ascent, descent, weight;
    INT line_gap, horizontal_height, average_width, maximum_width;
    WCHAR first, last;
    BYTE charsets, pitch_and_family;
    BOOL italic;
    UINT glyph_count, full_metrics;
    struct sfnt_view char_map, advances, locations, outlines, names, os2, vdmx;
    BOOL long_offsets;
};

static UINT sfnt_u16(const BYTE *p) { return ((UINT)p[0]<<8)|p[1]; }
static INT sfnt_i16(const BYTE *p) { return (SHORT)sfnt_u16(p); }
static DWORD sfnt_u32(const BYTE *p) { return ((DWORD)sfnt_u16(p)<<16)|sfnt_u16(p+2); }
static struct sfnt_view sfnt_table(struct sfnt_view font,UINT count,DWORD tag)
{
    struct sfnt_view result={0};
    DWORD directory_size=12+16*count;
    for (UINT i=0;i<count;i++) {
        const BYTE *row=font.bytes+12+16*i;
        if (sfnt_u32(row)!=tag) continue;
        DWORD offset=sfnt_u32(row+8),length=sfnt_u32(row+12);
        if (result.bytes || offset<directory_size || offset>font.size || length>font.size-offset)
            return (struct sfnt_view){0};
        result=(struct sfnt_view){font.bytes+offset,length};
    }
    return result;
}

static BOOL sfnt_name_with_language(struct sfnt_view name,UINT primary,UINT preferred,
                                    WCHAR *name_out,UINT capacity,unsigned short *language)
{
    if (name.size<6 || sfnt_u16(name.bytes)>1) return FALSE;
    UINT count=sfnt_u16(name.bytes+2),storage=sfnt_u16(name.bytes+4),rank=0;
    if (6+12*count>storage || storage>name.size) return FALSE;
    UINT strings=name.size-storage;
    for (UINT i=0;i<count;i++) {
        const BYTE *row=name.bytes+6+12*i;
        UINT id=sfnt_u16(row+6),platform=sfnt_u16(row),encoding=sfnt_u16(row+2);
        if ((id!=primary && (!preferred || id!=preferred)) || (platform!=0 && (platform!=3 || (encoding!=1 && encoding!=10))))
            continue;
        UINT bytes=sfnt_u16(row+8),offset=sfnt_u16(row+10);
        if (offset>strings || bytes>strings-offset) return FALSE;
        UINT score=(preferred && id==preferred ? 4 : 1) +
                   (platform==3 && sfnt_u16(row+4)==0x409 ? 2 : 0);
        if (!bytes || (bytes&1) || bytes>=2*capacity || score<=rank) continue;
        const BYTE *first=name.bytes+storage+offset;
        UINT j;
        for (j=0;j<bytes/2;j++) if (!sfnt_u16(first+2*j)) break;
        if (j!=bytes/2) continue;
        for (j=0;j<bytes/2;j++) name_out[j]=sfnt_u16(first+2*j);
        for (;j<capacity;j++) name_out[j]=0;
        if (language) *language=platform==3 ? sfnt_u16(row+4) : 0;
        rank=score;
    }
    return rank!=0;
}

static BOOL sfnt_name(struct sfnt_view name,UINT primary,UINT preferred,WCHAR *name_out,UINT capacity)
{
    return sfnt_name_with_language(name,primary,preferred,name_out,capacity,NULL);
}

/* Only Unicode cmaps 4 (segmented BMP) and 12 (Unicode groups). Validate
 * declared offsets/counts before a selected DC can consume the table. */
static BOOL sfnt_check_cmap4(struct sfnt_view map)
{
    if (map.size<16) return FALSE;
    UINT count2=sfnt_u16(map.bytes+6);
    if (!count2 || (count2&1)) return FALSE;
    UINT n=count2/2,arrays=16+8*n;
    if (arrays>map.size || sfnt_u16(map.bytes+14+2*n)) return FALSE;
    UINT previous=0;
    for (UINT i=0;i<n;i++) {
        UINT end=sfnt_u16(map.bytes+14+2*i);
        UINT start=sfnt_u16(map.bytes+16+2*n+2*i);
        UINT entry=16+6*n+2*i,offset=sfnt_u16(map.bytes+entry);
        if (start>end || (i && start<=previous)) return FALSE;
        if (offset) {
            UINT base=entry+offset;
            if ((offset&1) || base<arrays || base>map.size ||
                2*(end-start+1)>map.size-base) return FALSE;
        }
        previous=end;
    }
    return previous==0xffff;
}

static BOOL sfnt_check_cmap12(struct sfnt_view map,UINT glyphs)
{
    if (map.size<16 || sfnt_u16(map.bytes+2)) return FALSE;
    DWORD groups=sfnt_u32(map.bytes+12),previous=0;
    if (!groups || groups>(map.size-16)/12) return FALSE;
    for (DWORD i=0;i<groups;i++) {
        const BYTE *row=map.bytes+16+12*i;
        DWORD lo=sfnt_u32(row),hi=sfnt_u32(row+4),first=sfnt_u32(row+8);
        if (lo>hi || hi>0x10ffff || (i && lo<=previous) ||
            first>=glyphs || hi-lo>=glyphs-first) return FALSE;
        previous=hi;
    }
    return TRUE;
}

static BOOL sfnt_select_cmap(struct sfnt_view table,UINT glyphs,struct sfnt_view *result)
{
    *result=(struct sfnt_view){0};
    if (table.size<4 || sfnt_u16(table.bytes)!=0) return FALSE;
    UINT n=sfnt_u16(table.bytes+2),rank=0;
    if (n>(table.size-4)/8) return FALSE;
    for (UINT i=0;i<n;i++) {
        const BYTE *row=table.bytes+4+8*i;
        UINT platform=sfnt_u16(row),encoding=sfnt_u16(row+2);
        if (platform!=0 && (platform!=3 || (encoding!=1 && encoding!=10))) continue;
        DWORD offset=sfnt_u32(row+4);
        if (offset<4+8*n || offset>table.size || table.size-offset<2) return FALSE;
        const BYTE *data=table.bytes+offset;
        UINT format=sfnt_u16(data),available=table.size-offset;
        if (format!=4 && format!=12) continue;
        if (available<(format==4 ? 4 : 8)) return FALSE;
        DWORD bytes=format==4 ? sfnt_u16(data+2) : sfnt_u32(data+4);
        if (bytes>available) return FALSE;
        struct sfnt_view map={data,bytes};
        if (format==4 ? !sfnt_check_cmap4(map) : !sfnt_check_cmap12(map,glyphs))
            return FALSE;
        UINT score=(format==12 ? 3 : 1)+(platform==3);
        if (score>rank) { *result=map; rank=score; }
    }
    /* A metrics-only font may have no cmap we can measure. */
    return TRUE;
}

static UINT sfnt_cmap4_glyph(const BYTE *map,UINT n,UINT lo,UINT scalar)
{
    UINT first=sfnt_u16(map+16+2*n+2*lo),delta=sfnt_u16(map+16+4*n+2*lo);
    UINT entry=16+6*n+2*lo,offset=sfnt_u16(map+entry);
    if (scalar<first) return 0;
    if (!offset) return (WORD)(scalar+delta);
    UINT glyph=sfnt_u16(map+entry+offset+2*(scalar-first));
    return glyph ? (WORD)(glyph+delta) : 0;
}

static UINT sfnt_glyph_index(const struct gdi_face_design *face,DWORD scalar)
{
    const BYTE *map=face->char_map.bytes;
    if (!map) return 0;
    if (sfnt_u16(map)==12) {
        DWORD lo=0,hi=sfnt_u32(map+12);
        while (lo<hi) {
            DWORD mid=lo+(hi-lo)/2;
            const BYTE *row=map+16+12*mid;
            DWORD first=sfnt_u32(row),last=sfnt_u32(row+4);
            if (scalar<first) hi=mid;
            else if (scalar>last) lo=mid+1;
            else return sfnt_u32(row+8)+scalar-first;
        }
        return 0;
    }
    if (scalar>0xffff) return 0;
    UINT n=sfnt_u16(map+6)/2,lo=0,hi=n;
    while (lo<hi) {
        UINT mid=lo+(hi-lo)/2;
        if (scalar>sfnt_u16(map+14+2*mid)) lo=mid+1;
        else hi=mid;
    }
    if (lo==n) return 0;
    return sfnt_cmap4_glyph(map,n,lo,scalar);
}

/* Only plain single-face TrueType outline metrics, not variable,
 * bitmap strike, CFF, collections or symbol fonts. A malformed required
 * table fails the load before publication. No glyph claims are inferred. */
/* Enumeration needs design metrics and names, not the glyph data. */
static BOOL sfnt_read_design(struct gdi_face_design *face,struct sfnt_view head,struct sfnt_view hhea,
                             struct sfnt_view os2,struct sfnt_view post,struct sfnt_view names)
{
    if (head.size<54 || hhea.size<36 || os2.size<86 || post.size<32 ||
        sfnt_u32(head.bytes+12)!=0x5f0f3cf5 || !sfnt_u16(os2.bytes) ||
        sfnt_u16(os2.bytes)==0xffff || !sfnt_name(names,1,16,face->family,LF_FACESIZE))
        return FALSE;
    face->names=names;
    face->os2=os2;
    face->em=sfnt_u16(head.bytes+18);
    INT hhea_ascent=sfnt_i16(hhea.bytes+4),hhea_descent=sfnt_i16(hhea.bytes+6);
    face->horizontal_height=hhea_ascent-hhea_descent;
    face->line_gap=sfnt_i16(hhea.bytes+8);
    face->ascent=sfnt_u16(os2.bytes+74);
    INT descent=sfnt_i16(os2.bytes+76); /* Wine handles incorrectly signed WinDescent. */
    face->descent=descent<0 ? -descent : descent;
    if (!face->ascent && !face->descent) {
        if (hhea_ascent<=0 || hhea_descent>0) return FALSE;
        face->ascent=hhea_ascent;
        face->descent=-hhea_descent;
    }
    face->weight=sfnt_u16(os2.bytes+4);
    face->italic=(sfnt_u16(head.bytes+44)&2)!=0;
    face->average_width=sfnt_i16(os2.bytes+2);
    face->maximum_width=sfnt_i16(head.bytes+40)-sfnt_i16(head.bytes+36);
    face->first=sfnt_u16(os2.bytes+64);
    face->last=sfnt_u16(os2.bytes+66);
    DWORD cp=sfnt_u32(os2.bytes+78);
    face->charsets=(cp&1 ? 1 : 0) | (cp&(1u<<19) ? 2 : 0);
    if (face->em<16 || face->em>16384 || !face->ascent || face->horizontal_height<=0 ||
        !face->weight || face->weight>1000 || face->average_width<=0 || face->maximum_width<=0 ||
        face->first>face->last || (cp&(1u<<31)) || !face->charsets) return FALSE;

    UINT serif=os2.bytes[33],proportion=os2.bytes[35];
    BOOL fixed=sfnt_u32(post.bytes+12)!=0 || proportion==9;
    face->pitch_and_family=TMPF_VECTOR|TMPF_TRUETYPE|(fixed ? 0 : TMPF_FIXED_PITCH);
    if (os2.bytes[32]==3) face->pitch_and_family|=FF_SCRIPT;
    else if (os2.bytes[32]==4) face->pitch_and_family|=FF_DECORATIVE;
    else if (fixed) face->pitch_and_family|=FF_MODERN;
    else if (serif>=2 && serif<=10) face->pitch_and_family|=FF_ROMAN;
    else if (serif>=11 && serif<=15) face->pitch_and_family|=FF_SWISS;
    return TRUE;
}

static BOOL sfnt_read_face(struct sfnt_view font,struct gdi_face_design *face)
{
    if (font.size<12 || sfnt_u32(font.bytes)!=0x00010000) return FALSE;
    UINT count=sfnt_u16(font.bytes+4);
    if (!count || count>(font.size-12)/16) return FALSE;
    /* Validate every record's extent, even records this provider ignores. */
    for (UINT i=0;i<count;i++) {
        const BYTE *row=font.bytes+12+16*i;
        DWORD offset=sfnt_u32(row+8),length=sfnt_u32(row+12);
        if (offset<12+16*count || offset>font.size || length>font.size-offset) return FALSE;
        DWORD tag=sfnt_u32(row);
        if (tag==SFNT_TAG('f','v','a','r') ||
            tag==SFNT_TAG('E','B','L','C') || tag==SFNT_TAG('C','B','L','C') ||
            tag==SFNT_TAG('s','b','i','x')) return FALSE;
    }
#define TABLE(a,b,c,d) sfnt_table(font,count,SFNT_TAG(a,b,c,d))
    struct sfnt_view head=TABLE('h','e','a','d'),hhea=TABLE('h','h','e','a'),
                     os2=TABLE('O','S','/','2'),post=TABLE('p','o','s','t'),
                     cmap=TABLE('c','m','a','p'),glyf=TABLE('g','l','y','f'),
                     maxp=TABLE('m','a','x','p'),loca=TABLE('l','o','c','a'),
                     hmtx=TABLE('h','m','t','x'),names=TABLE('n','a','m','e');
    if (cmap.size<4 || !glyf.size || maxp.size<6 || !sfnt_read_design(face,head,hhea,os2,post,names))
        return FALSE;
    face->vdmx=TABLE('V','D','M','X');
#undef TABLE
    UINT glyphs=sfnt_u16(maxp.bytes+4),horizontal=sfnt_u16(hhea.bytes+34);
    INT location_format=sfnt_i16(head.bytes+50);
    if (!glyphs || !horizontal || horizontal>glyphs ||
        (location_format!=0 && location_format!=1) ||
        loca.size<(glyphs+1)*(location_format ? 4u : 2u) ||
        hmtx.size<4*horizontal+2*(glyphs-horizontal) ||
        !sfnt_select_cmap(cmap,glyphs,&face->char_map)) return FALSE;
    face->glyph_count=glyphs;
    face->full_metrics=horizontal;
    face->advances=hmtx;
    face->locations=loca;
    face->outlines=glyf;
    face->long_offsets=location_format!=0;
    return TRUE;
}

static INT scale_face_int(INT value,UINT num,UINT den)
{
    LONGLONG magnitude=value<0 ? -(LONGLONG)value : value;
    INT scaled=(INT)((magnitude*num+den/2)/den);
    return value<0 ? -scaled : scaled;
}

/* Wine win32u/freetype.c load_VDMX. MM_TEXT uses a 1:1 pixel aspect
 * ratio. A positive height selects the largest strike that fits before
 * the first taller row. A negative height requests an exact ppem. */
static UINT sfnt_vdmx(struct sfnt_view table,INT height,INT *ascent,INT *descent)
{
    if (table.size<6 || sfnt_u16(table.bytes)>1) return 0;
    UINT ratios=sfnt_u16(table.bytes+4);
    if (ratios>(table.size-6)/6) return 0;
    for (UINT i=0;i<ratios;++i) {
        const BYTE *ratio=table.bytes+6+4*i;
        if (!ratio[0] || !((!ratio[1] && !ratio[2] && !ratio[3]) ||
            (ratio[1]==1 && ratio[2]<=1 && ratio[3]>=1))) continue;
        UINT offset=sfnt_u16(table.bytes+6+4*ratios+2*i);
        if (offset<6+6*ratios || offset>table.size-4) return 0;
        const BYTE *group=table.bytes+offset;
        UINT rows=sfnt_u16(group);
        if (rows>(table.size-offset-4)/6 || !rows ||
            (height<0 && (-height<group[2] || -height>group[3]))) return 0;
        for (UINT j=0;j<rows;++j) {
            const BYTE *row=group+4+6*j;
            INT ppem=sfnt_u16(row),top=sfnt_i16(row+2),bottom=sfnt_i16(row+4);
            if (height>0) {
                if (top-bottom<height) continue;
                if (top-bottom>height) {
                    if (!j) return 0;
                    row-=6;
                    ppem=sfnt_u16(row);
                    top=sfnt_i16(row+2);
                    bottom=sfnt_i16(row+4);
                }
            } else if (ppem!=-height) continue;
            if (!ppem || top<=0 || bottom>0) return 0;
            if (ascent) *ascent=top;
            if (descent) *descent=-bottom;
            return ppem;
        }
        return 0;
    }
    return 0;
}

static BOOL sfnt_scale_metrics(const struct gdi_face_design *face,INT request_height,UINT *result,
                               INT *ascent,INT *descent,UINT *strike)
{
    INT height=request_height ? request_height : 16;
    UINT total=face->ascent+face->descent;
    if (height < -65535 || height > 65535) return FALSE;
    UINT exact=sfnt_vdmx(face->vdmx,height,ascent,descent);
    if (strike) *strike=exact;
    if (exact) {
        *result=scale_face_int(exact,65536,face->em);
        return TRUE;
    }
    INT ppem=height<0 ? -height : scale_face_int(height,face->em,total);
    if (height>0 && ppem>1 && scale_face_int(total,ppem,face->em)>height) --ppem;
    if (ppem<=0 || ppem>65535) return FALSE;
    *result=scale_face_int(ppem,65536,face->em);
    return TRUE;
}

static BOOL sfnt_em_scale(const struct gdi_face_design *face,INT request_height,UINT *result)
{
    return sfnt_scale_metrics(face,request_height,result,NULL,NULL,NULL);
}

static BOOL sfnt_text_metrics(const struct gdi_face_design *face,const LOGFONTW *request,
                              BYTE charset,TEXTMETRICW *result,UINT *scale)
{
    UINT total=face->ascent+face->descent;
    INT ascent=0,descent=0;
    UINT strike;
    if (!sfnt_scale_metrics(face,request->lfHeight,scale,&ascent,&descent,&strike)) return FALSE;
#define SCALE(units) scale_face_int((units),*scale,65536)
    TEXTMETRICW tm={0};
    tm.tmAscent=strike ? ascent : SCALE((INT)face->ascent);
    tm.tmDescent=strike ? descent : SCALE((INT)face->descent);
    tm.tmHeight=tm.tmAscent+tm.tmDescent;
    tm.tmInternalLeading=strike ? tm.tmHeight-(INT)strike : SCALE((INT)total-(INT)face->em);
    INT ext=SCALE(face->line_gap-((INT)total-face->horizontal_height));
    tm.tmExternalLeading=max(0,ext);
    INT average=SCALE(face->average_width);
    tm.tmAveCharWidth=max(1,average);
    tm.tmMaxCharWidth=SCALE(face->maximum_width);
#undef SCALE
    tm.tmWeight=face->weight;
    tm.tmDigitizedAspectX=tm.tmDigitizedAspectY=96; /* Compact MM_TEXT DC. */
    tm.tmFirstChar=face->first;
    tm.tmLastChar=face->last;
    tm.tmBreakChar=face->first<=1 ? face->first+2 : (face->first>0xff ? 0x20 : face->first);
    tm.tmDefaultChar=tm.tmBreakChar-1;
    tm.tmItalic=face->italic ? 255 : 0;
    tm.tmUnderlined=request->lfUnderline ? 255 : 0;
    tm.tmStruckOut=request->lfStrikeOut ? 255 : 0;
    tm.tmPitchAndFamily=face->pitch_and_family;
    tm.tmCharSet=charset;
    region_memcpy(result,&tm,sizeof(tm));
    return TRUE;
}
static UINT sfnt_next_glyph(const struct gdi_face_design *face,const WCHAR *text,
                            INT count,INT *index)
{
    DWORD scalar=text[*index];
    if (scalar>=0xd800 && scalar<=0xdbff) {
        if (*index+1>=count) return 0;
        DWORD low=text[++*index];
        if (low<0xdc00 || low>0xdfff) return 0;
        scalar=0x10000+((scalar-0xd800)<<10)+(low-0xdc00);
    } else if (scalar>=0xdc00 && scalar<=0xdfff) return 0;
    UINT glyph=sfnt_glyph_index(face,scalar);
    return glyph<face->glyph_count ? glyph : 0;
}

#include "gdi-sfnt-composite.h"

static INT sfnt_glyph_advance(const struct gdi_face_design *face,UINT scale,UINT glyph)
{
    struct sfnt_view record;
    if (sfnt_glyph_record(face,glyph,&record) && record.size && sfnt_i16(record.bytes)==-1) {
        struct sfnt_component parts[SFNT_MAX_PARTS];
        UINT count=sfnt_components(face,record,parts);
        for (UINT i=0;i<count;i++)
            if (parts[i].flags&SFNT_USE_METRICS) glyph=parts[i].glyph;
    }
    UINT index=min(glyph,face->full_metrics-1);
    return scale_face_int(sfnt_u16(face->advances.bytes+4*index),scale,65536);
}

/* GDI measures rounded advances per mapped glyph. Missing glyphs are
 * deliberately unsupported here until a guest fallback driver exists. */
static BOOL sfnt_text_advance(const struct gdi_face_design *face,UINT scale,
                              const WCHAR *text,INT count,LONG *result)
{
    INT width=0;
    for (INT i=0;i<count;i++) {
        UINT glyph=sfnt_next_glyph(face,text,count,&i);
        if (!glyph) return FALSE;
        INT advance=sfnt_glyph_advance(face,scale,glyph);
        if (advance>INT_MAX-width) return FALSE;
        width+=advance;
    }
    *result=width;
    return TRUE;
}
#undef SFNT_TAG
