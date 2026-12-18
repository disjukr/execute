/* OpenType glyf/loca. Both width queries and drawing must use the same
 * component records, including USE_MY_METRICS on unhinted glyphs. */
static BOOL sfnt_glyph_record(const struct gdi_face_design *face,UINT glyph,struct sfnt_view *record)
{
    if (glyph>=face->glyph_count) return FALSE;
    const BYTE *loc=face->locations.bytes;
    DWORD start=face->long_offsets ? sfnt_u32(loc+4*glyph) : 2*sfnt_u16(loc+2*glyph);
    DWORD stop=face->long_offsets ? sfnt_u32(loc+4*glyph+4) : 2*sfnt_u16(loc+2*glyph+2);
    if (start>stop || stop>face->outlines.size || (start!=stop && stop-start<10)) return FALSE;
    record->bytes=face->outlines.bytes+start;
    record->size=stop-start;
    return TRUE;
}

enum { SFNT_MAX_PARTS=16, SFNT_ROUND_OFFSET=4, SFNT_USE_METRICS=0x200 };
struct sfnt_component { UINT flags,glyph; INT dx,dy; };

/* Decode signed XY translations only. A point attachment or transform
 * needs a different coordinate calculation and cannot be skipped. */
static UINT sfnt_components(const struct gdi_face_design *face,struct sfnt_view record,
                            struct sfnt_component parts[SFNT_MAX_PARTS])
{
    enum { WORDS=1, XY=2, MORE=0x20, INSTRUCTIONS=0x100, OVERLAP=0x400,
           SCALED_OFFSET=0x800, UNSCALED_OFFSET=0x1000 };
    const UINT accepted=WORDS|XY|SFNT_ROUND_OFFSET|MORE|INSTRUCTIONS|SFNT_USE_METRICS|
                        OVERLAP|SCALED_OFFSET|UNSCALED_OFFSET;
    const BYTE *p=record.bytes+10,*end=record.bytes+record.size;
    UINT seen=0;
    for (UINT i=0;i<SFNT_MAX_PARTS;i++) {
        if (end-p<4) return 0;
        UINT flags=sfnt_u16(p),glyph=sfnt_u16(p+2);
        p+=4;
        if (!(flags&XY) || (flags&~accepted) || glyph>=face->glyph_count ||
            ((flags&SCALED_OFFSET) && (flags&UNSCALED_OFFSET))) return 0;
        seen|=flags;
        struct sfnt_component *part=parts+i;
        part->flags=flags;
        part->glyph=glyph;
        if (flags&WORDS) {
            if (end-p<4) return 0;
            part->dx=sfnt_i16(p);
            part->dy=sfnt_i16(p+2);
            p+=4;
        } else {
            if (end-p<2) return 0;
            part->dx=(p[0]^0x80)-0x80;
            part->dy=(p[1]^0x80)-0x80;
            p+=2;
        }
        if (!(flags&MORE)) {
            /* As for a simple glyph, validate the size but never execute
             * the optional TrueType hint program. */
            if ((seen&INSTRUCTIONS) && (end-p<2 || sfnt_u16(p)>end-p-2)) return 0;
            return i+1;
        }
    }
    return 0;
}
