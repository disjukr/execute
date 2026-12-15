/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Use the DC's retained face, cmap and scaling just like text output. */
static BOOL character_metrics(HDC hdc,UINT first,UINT last,INT *widths,ABC *abc,BOOL indexed,const WORD *indices)
{
    if (first>last || last>0xffff || (!abc && !widths)) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    browser_device *device=(browser_device *)dc->physDev;
    BOOL ok=dc->physDev!=&dc->nulldrv && device->selected_face && dc->attr->map_mode==MM_TEXT;
    if (ok) {
        const struct gdi_face_design *face=&device->selected_face->face;
        UINT scale=device->selected_scale;
        for (UINT c=first;c<=last;++c) {
            UINT glyph=indexed ? (indices ? indices[c-first] : c) : sfnt_glyph_index(face,c);
            if (glyph>=face->glyph_count) glyph=0;
            INT width=sfnt_glyph_advance(face,scale,glyph);
            if (widths) { *widths++=width; continue; }
            const BYTE *loc=face->locations.bytes;
            ULONG begin=face->long_offsets ? sfnt_u32(loc+4*glyph) : 2*sfnt_u16(loc+2*glyph);
            ULONG end=face->long_offsets ? sfnt_u32(loc+4*glyph+4) : 2*sfnt_u16(loc+2*glyph+2);
            if (end<begin || end>face->outlines.size || (end!=begin && end-begin<10)) {
                ok=FALSE;
                break;
            }
            INT left=0,right=0;
            if (end>begin) {
                const BYTE *data=face->outlines.bytes+begin;
                left=scale_face_int(sfnt_i16(data+2),scale,65536);
                right=scale_face_int(sfnt_i16(data+6),scale,65536);
                if (right<left) { ok=FALSE; break; }
            }
            *abc++=(ABC){left,right-left,width-right};
        }
    }
    release_dc_ptr(dc);
    return ok;
}

BOOL WINAPI GetCharWidth32W(HDC dc,UINT first,UINT last,INT *widths)
{
    return character_metrics(dc,first,last,widths,NULL,FALSE,NULL);
}

BOOL WINAPI GetCharABCWidthsW(HDC dc,UINT first,UINT last,ABC *abc)
{
    return character_metrics(dc,first,last,NULL,abc,FALSE,NULL);
}

static BOOL indexed_metrics(HDC dc,UINT first,UINT count,const WORD *indices,INT *widths,ABC *abc)
{
    if (indices) first=0;
    if (!count || first>0xffff || count>0x10000-first) return FALSE;
    return character_metrics(dc,first,first+count-1,widths,abc,TRUE,indices);
}

BOOL WINAPI GetCharABCWidthsI(HDC dc,UINT first,UINT count,WORD *indices,ABC *abc)
{ return indexed_metrics(dc,first,count,indices,NULL,abc); }

BOOL WINAPI GetCharWidthI(HDC dc,UINT first,UINT count,WORD *indices,INT *out)
{ return indexed_metrics(dc,first,count,indices,out,NULL); }

/* Wine win32u/font.c and freetype.c enumerate consecutive mapped characters.
 * Our selected face has a validated Unicode cmap. WCRANGE only describes BMP
 * code points, even for a format 12 charmap with supplementary-plane groups. */
DWORD WINAPI GetFontUnicodeRanges(HDC hdc,GLYPHSET *set)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    browser_device *device=(browser_device *)dc->physDev;
    if (dc->physDev==&dc->nulldrv || !device->selected_face) {
        release_dc_ptr(dc);
        return 0;
    }
    const struct gdi_face_design *face=&device->selected_face->face;
    const BYTE *map=face->char_map.bytes;
    BOOL groups=sfnt_u16(map)==12;
    UINT count=groups ? sfnt_u32(map+12) : sfnt_u16(map+6)/2;
    UINT ranges=0,supported=0,next=0,length=0;
    for (UINT i=0;i<count;i++) {
        UINT first,last;
        if (groups) {
            const BYTE *row=map+16+12*i;
            first=sfnt_u32(row);
            last=sfnt_u32(row+4);
            if (first>0xffff) break;
            if (last>0xffff) last=0xffff;
            if (!sfnt_u32(row+8)) first++; /* .notdef */
        } else {
            first=sfnt_u16(map+16+2*count+2*i);
            last=sfnt_u16(map+14+2*i);
        }
        for (UINT c=first;c<=last;c++) {
            if (!groups) {
                UINT glyph=sfnt_cmap4_glyph(map,count,i,c);
                if (!glyph || glyph>=face->glyph_count) continue;
            }
            if (!ranges || c!=next || length==0xffff) {
                if (set) set->ranges[ranges].wcLow=c;
                ranges++;
                length=0;
            }
            length++;
            if (set) set->ranges[ranges-1].cGlyphs=length;
            next=c+1;
            supported++;
        }
    }
    release_dc_ptr(dc);
    DWORD size=FIELD_OFFSET(GLYPHSET,ranges)+ranges*sizeof(WCRANGE);
    if (set) {
        set->cbThis=size;
        set->flAccel=0;
        set->cGlyphsSupported=supported;
        set->cRanges=ranges;
    }
    return size;
}

/* The compact DC keeps its realized TrueType face across SaveDC/RestoreDC. */
int WINAPI GetTextCharsetInfo(HDC hdc,FONTSIGNATURE *signature,DWORD flags)
{
    if (signature) *signature=(FONTSIGNATURE){0};
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return DEFAULT_CHARSET;
    int charset=DEFAULT_CHARSET;
    browser_device *device=(browser_device *)dc->physDev;
    if (dc->physDev!=&dc->nulldrv && device->selected_face) {
        charset=device->selected_metrics.tmCharSet;
        if (signature) {
            const BYTE *os2=device->selected_face->face.os2.bytes;
            for (UINT i=0;i<4;i++) signature->fsUsb[i]=sfnt_u32(os2+42+4*i);
            for (UINT i=0;i<2;i++) signature->fsCsb[i]=sfnt_u32(os2+78+4*i);
        }
    }
    release_dc_ptr(dc);
    return charset;
}

int WINAPI GetTextCharset(HDC dc) { return GetTextCharsetInfo(dc,NULL,0); }

UINT WINAPI GetTextAlign(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    UINT value=dc->attr->text_align;
    release_dc_ptr(dc);
    return value;
}

UINT WINAPI SetTextAlign(HDC hdc,UINT align)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return GDI_ERROR;
    UINT previous=dc->attr->text_align;
    dc->attr->text_align=align;
    release_dc_ptr(dc);
    return previous;
}

/* Horizontal format-0 pairs in a version-0 TrueType kern table. The face
 * owner must keep the selected font alive while the caller uses this view. */
static struct sfnt_view font_kern_pairs(const struct registered_font_resource *font)
{
    struct sfnt_view file={font->bytes,font->byte_size};
    struct sfnt_view table=sfnt_table(file,sfnt_u16(file.bytes+4),0x6b65726e);
    if (table.size>=4 && !sfnt_u16(table.bytes)) {
        UINT count=sfnt_u16(table.bytes+2),off=4;
        for (UINT i=0;i<count && table.size-off>=6;i++) {
            const BYTE *sub=table.bytes+off;
            UINT length=sfnt_u16(sub+2);
            if (length<6 || length>table.size-off) break;
            if (length>=14 && sfnt_u16(sub+4)==1) {
                UINT pairs=sfnt_u16(sub+6);
                if (pairs && pairs<=(length-14)/6)
                    return (struct sfnt_view){sub+14,6*pairs};
            }
            off+=length;
        }
    }
    return (struct sfnt_view){0};
}

static BOOL font_has_kerning(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    browser_device *device=(browser_device *)dc->physDev;
    BOOL present=dc->physDev!=&dc->nulldrv && device->selected_face &&
                 font_kern_pairs(device->selected_face).size;
    release_dc_ptr(dc);
    return present;
}

UINT WINAPI GetOutlineTextMetricsW(HDC hdc,UINT capacity,OUTLINETEXTMETRICW *out)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    browser_device *device=(browser_device *)dc->physDev;
    if (dc->physDev==&dc->nulldrv || !device->selected_face || dc->attr->map_mode!=MM_TEXT) {
        release_dc_ptr(dc);
        return 0;
    }
    const struct registered_font_resource *resource=device->selected_face;
    const struct gdi_face_design *face=&resource->face;
    struct sfnt_view file={resource->bytes,resource->byte_size};
    UINT count=sfnt_u16(file.bytes+4),scale=device->selected_scale;
    const BYTE *head=sfnt_table(file,count,0x68656164).bytes;
    const BYTE *hhea=sfnt_table(file,count,0x68686561).bytes;
    const BYTE *post=sfnt_table(file,count,0x706f7374).bytes;
    const BYTE *os=face->os2.bytes;
    /* OUTLINETEXTMETRICW contains byte offsets relative to the structure. */
    struct { OUTLINETEXTMETRICW info; WCHAR strings[4*128]; } data={0};
    OUTLINETEXTMETRICW *m=&data.info;
    UINT size=sizeof(*m);
    PSTR *fields[]={&m->otmpFamilyName,&m->otmpFaceName,&m->otmpStyleName,&m->otmpFullName};
    const UINT ids[]={1,4,2,4};
    for (UINT i=0;i<4;i++) {
        WCHAR *name=(WCHAR *)((BYTE *)m+size);
        if (!sfnt_name(face->names,ids[i],ids[i],name,128)) {
            if (i==2) name[0]=0;
            else region_memcpy(name,face->family,sizeof(face->family));
        }
        *fields[i]=(PSTR)(ULONG_PTR)size;
        do { size+=sizeof(WCHAR); } while (*name++);
    }
    m->otmSize=size;
    m->otmTextMetrics=device->selected_metrics;
    region_memcpy(&m->otmPanoseNumber,os+32,sizeof(PANOSE));
    m->otmfsSelection=sfnt_u16(os+62);
    m->otmfsType=sfnt_u16(os+8);
    m->otmsCharSlopeRise=sfnt_i16(hhea+18);
    m->otmsCharSlopeRun=sfnt_i16(hhea+20);
    m->otmItalicAngle=(LONG)sfnt_u32(post+4)/65536*10;
    m->otmEMSquare=face->em;
#define OTM_SCALE(p) scale_face_int(sfnt_i16(p),scale,65536)
    m->otmAscent=OTM_SCALE(os+68);
    m->otmDescent=OTM_SCALE(os+70);
    m->otmLineGap=OTM_SCALE(os+72);
    if (face->os2.size>=90) {
        m->otmsXHeight=OTM_SCALE(os+86);
        m->otmsCapEmHeight=OTM_SCALE(os+88);
    }
    m->otmrcFontBox=(RECT){OTM_SCALE(head+36),OTM_SCALE(head+42),OTM_SCALE(head+40),OTM_SCALE(head+38)};
    m->otmMacAscent=OTM_SCALE(hhea+4);
    m->otmMacDescent=OTM_SCALE(hhea+6);
    m->otmMacLineGap=OTM_SCALE(hhea+8);
    m->otmusMinimumPPEM=sfnt_u16(head+46);
    m->otmptSubscriptSize=(POINT){OTM_SCALE(os+10),OTM_SCALE(os+12)};
    m->otmptSubscriptOffset=(POINT){OTM_SCALE(os+14),OTM_SCALE(os+16)};
    m->otmptSuperscriptSize=(POINT){OTM_SCALE(os+18),OTM_SCALE(os+20)};
    m->otmptSuperscriptOffset=(POINT){OTM_SCALE(os+22),OTM_SCALE(os+24)};
    m->otmsStrikeoutSize=OTM_SCALE(os+26);
    m->otmsStrikeoutPosition=OTM_SCALE(os+28);
    m->otmsUnderscorePosition=OTM_SCALE(post+8);
    m->otmsUnderscoreSize=OTM_SCALE(post+10);
#undef OTM_SCALE
    release_dc_ptr(dc);
    if (out) {
        size=min(capacity,size);
        m->otmSize=size;
        region_memcpy(out,m,size);
    }
    return size;
}
