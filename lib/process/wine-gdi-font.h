/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A minimal unhinted SFNT metric driver. Reuse parser/scale functions,
 * never compact GDI pointers, handles, registry, or host font state. */
#define TRUE 1
#define FALSE 0
#define INT_MAX INT32_MAX
#define FF_ROMAN 0x10
#define FF_SWISS 0x20
#define FF_MODERN 0x30
#define FF_SCRIPT 0x40
#define FF_DECORATIVE 0x50
#define TMPF_FIXED_PITCH 0x01
#define TMPF_VECTOR 0x02
#define TMPF_TRUETYPE 0x04
#define min(a,b) ((a)<(b) ? (a) : (b))
#define max(a,b) ((a)>(b) ? (a) : (b))
#define region_memcpy __builtin_memcpy
#include "../wine/dlls/gdi-sfnt-metrics.h"
#undef region_memcpy
#undef max
#undef min
#undef TMPF_TRUETYPE
#undef TMPF_VECTOR
#undef TMPF_FIXED_PITCH
#undef FF_DECORATIVE
#undef FF_SCRIPT
#undef FF_MODERN
#undef FF_SWISS
#undef FF_ROMAN
#undef INT_MAX
#undef FALSE
#undef TRUE

#define WINE_GDI_MAX_FONT_FILE (16u*1024u*1024u)
#define WINE_GDI_FONT_BUDGET (64u*1024u*1024u)
#define WINE_GDI_FONT_TOKEN UINT64_C(0x5746000000000000)
#define FONT_CHARSET_ANSI 0
#define FONT_CHARSET_DEFAULT 1
#define FONT_CHARSET_HANGUL 129

WINE_IMPORT("RtlUpcaseUnicodeChar") uint16_t wine_gdi_upcase_font_char(uint16_t);

struct wine_gdi_font_resource {
    struct wine_gdi_font_resource *next;
    uint64_t token;
    size_t mapped;
    unsigned refs,byte_size;
#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
    unsigned fixture_catalog;
#endif
    struct gdi_face_design face;
    BYTE bytes[];
};

/* These are Wasm-private allocations, not guest VM views. Only the opted-in
 * initial thread can reach this registry. Free outside the GDI lock so a
 * mapping writer cannot wait for another reader blocked on a GDI lock. */
static void wine_gdi_reap_fonts(void)
{
    struct wine_gdi_font_resource **slot=&wine_gdi_memory.fonts;
    while (*slot) {
        struct wine_gdi_font_resource *face=*slot;
        if (face->refs) { slot=&face->next; continue; }
        *slot=face->next;
        const size_t mapped=face->mapped;
        wine_gdi_memory.font_bytes-=mapped;
        begin_mapping();
        vm_release_frames(face,mapped);
        end_mapping();
    }
}

static void wine_gdi_dispose_fonts(void)
{
#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
    begin_mapping();
    for (unsigned i=0;i<2;++i) {
        struct wine_gdi_font_resource *pending=wine_gdi_memory.catalog_pending[i];
        if (pending) vm_release_frames(pending,pending->mapped);
    }
    end_mapping();
#endif
    struct wine_gdi_font_resource *face=wine_gdi_memory.fonts;
    if (!face) return;
    begin_mapping();
    while (face) {
        struct wine_gdi_font_resource *next=face->next;
        vm_release_frames(face,face->mapped);
        face=next;
    }
    end_mapping();
    wine_gdi_memory.fonts=NULL;
    wine_gdi_memory.font_bytes=0;
}

static uint64_t wine_gdi_add_mem_font(uintptr_t input,uint32_t size,uintptr_t count)
{
    if (!input || !size || !count) { set_last_error(87); return 0; }
    if (size>WINE_GDI_MAX_FONT_FILE || wine_gdi_memory.font_serial==UINT32_MAX) return 0;
    const size_t mapped=WINE_GDI_ROUND_PAGES(sizeof(struct wine_gdi_font_resource)+size);
    if (mapped>WINE_GDI_FONT_BUDGET-wine_gdi_memory.font_bytes) return 0;
    begin_mapping();
    struct wine_gdi_font_resource *face=NULL;
    if (guest_can_access(input,size,READ) && guest_can_access(count,4,WRITE)) {
        face=vm_frames(mapped);
        if (face) guest_read(face->bytes,input,size);
    }
    end_mapping();
    if (!face) return 0;

    if (!sfnt_read_face((struct sfnt_view){face->bytes,size},&face->face) ||
        !guest_can_access(count,4,WRITE)) {
        begin_mapping();
        vm_release_frames(face,mapped);
        end_mapping();
        return 0;
    }
    uint64_t token=WINE_GDI_FONT_TOKEN|((uint64_t)wine_gdi_memory.first<<32)|
                   ++wine_gdi_memory.font_serial;
    const uint32_t one=1;
    guest_write(count,&one,4);
    wine_gdi_lock();
    face->mapped=mapped;
    face->byte_size=size;
    face->token=token;
#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
    face->fixture_catalog=0;
#endif
    face->refs=1;
    face->next=wine_gdi_memory.fonts;
    wine_gdi_memory.fonts=face;
    wine_gdi_memory.font_bytes+=mapped;
    wine_gdi_unlock();
    return token;
}

static int wine_gdi_remove_mem_font(uint64_t token)
{
    int removed=0;
    if (!token) return 0;
    wine_gdi_lock();
    for (struct wine_gdi_font_resource *face=wine_gdi_memory.fonts;face;face=face->next) {
        if (face->token==token) {
            face->token=0; /* remove from lookup, retain already selected references */
            --face->refs;
            removed=1;
            break;
        }
    }
    wine_gdi_unlock();
    if (removed) wine_gdi_reap_fonts();
    return removed;
}

static uint32_t wine_gdi_create_font(uintptr_t input,uint32_t size)
{
    LOGFONTW request;
    if (!input) return 0;
    /* The exact Wine entry allows LOGFONTW, ENUMLOGFONTEXW or
     * ENUMLOGFONTEXDVW; only the LOGFONT prefix matters in this scope. */
    if (size!=sizeof(request) && size!=348 && size!=420) { set_last_error(87); return 0; }
    if (!guest_can_access(input,sizeof(request),READ)) return 0;
    guest_read(&request,input,sizeof(request));
    uint32_t handle=0;
    wine_gdi_lock();
    const unsigned slot=wine_gdi_free_slot();
    if (slot<WINE_GDI_OBJECT_LIMIT) {
        handle=wine_gdi_alloc_handle(slot,NTGDI_OBJ_FONT);
        struct wine_gdi_memory_object *obj=&wine_gdi_memory.objects[slot];
        obj->state.font.request=request;
        obj->state.font.selected=obj->state.font.deleted=0;
        wine_gdi_publish(handle,0);
    }
    wine_gdi_unlock();
    return handle;
}

static int wine_gdi_font_name_equal(const WCHAR *a,const WCHAR *b)
{
    for (unsigned i=0;i<LF_FACESIZE;++i) {
        if (a[i]!=b[i] && wine_gdi_upcase_font_char(a[i])!=wine_gdi_upcase_font_char(b[i]))
            return 0;
        if (!a[i] || !b[i]) return i!=0 && a[i]==b[i];
    }
    return 0; /* neither name was terminated */
}

#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
#include "wine-gdi-catalog-fixture.h"
#endif

static struct wine_gdi_font_resource *wine_gdi_resolve_font(const LOGFONTW *request,TEXTMETRICW *metrics)
{
    if (!request->lfFaceName[0] || request->lfWidth || request->lfEscapement ||
        request->lfOrientation) return NULL;
    const UINT weight=request->lfWeight ? request->lfWeight : 400;
    for (struct wine_gdi_font_resource *res=wine_gdi_memory.fonts;res;res=res->next) {
        const struct gdi_face_design *face=&res->face;
        if (!(res->token
#ifdef EXECUTE_TEST_WINE_GDI_CATALOG
              || res->fixture_catalog
#endif
              ) || face->weight!=weight || face->italic!=(request->lfItalic!=0) ||
            !wine_gdi_font_name_equal(request->lfFaceName,face->family)) continue;
        BYTE charset=request->lfCharSet;
        if (charset==FONT_CHARSET_DEFAULT) charset=(face->charsets&1) ? FONT_CHARSET_ANSI : FONT_CHARSET_HANGUL;
        if (!((charset==FONT_CHARSET_ANSI && (face->charsets&1)) ||
              (charset==FONT_CHARSET_HANGUL && (face->charsets&2)))) continue;
        UINT scale;
        if (sfnt_text_metrics(face,request,charset,metrics,&scale)) return res;
    }
    return NULL;
}

static void wine_gdi_release_dc_font(struct wine_gdi_memory_object *dc)
{
    struct wine_gdi_font_resource *face=dc->state.dc.face;
    if (face) --face->refs;
    struct wine_gdi_memory_object *font=wine_gdi_font_object(dc->state.dc.font);
    if (font && font->state.font.selected && !--font->state.font.selected && font->state.font.deleted)
        wine_gdi_hide(font);
    dc->state.dc.face=NULL;
    dc->state.dc.font=0;
}

static int wine_gdi_plain_text_dc(const struct wine_gdi_memory_object *dc)
{
    const uintptr_t address=wine_gdi_memory.attrs+(dc-wine_gdi_memory.objects)*sizeof(DC_ATTR);
    DC_ATTR attr;
    if (!guest_can_access(address,sizeof(attr),READ)) return 0;
    guest_read(&attr,address,sizeof(attr));
    return attr.map_mode==1 && attr.graphics_mode==1; /* MM_TEXT and GM_COMPATIBLE */
}

static uint32_t wine_gdi_select_font(uint64_t dc_handle,uint64_t font_handle)
{
    uint32_t previous=0;
    wine_gdi_lock();
    struct wine_gdi_memory_object *dc=wine_gdi_dc(dc_handle);
    if (!dc || !wine_gdi_plain_text_dc(dc)) goto done;
    if (dc->state.dc.font==font_handle) { previous=(uint32_t)font_handle; goto done; }
    struct wine_gdi_memory_object *font=NULL;
    struct wine_gdi_font_resource *face=NULL;
    TEXTMETRICW metrics={0};
    if (font_handle!=wine_gdi_memory.stock_font) {
        font=wine_gdi_font_object(font_handle);
        if (!font || font->state.font.deleted) goto done;
        face=wine_gdi_resolve_font(&font->state.font.request,&metrics);
        if (!face) goto done; /* No physical face: preserve the prior selection and metrics. */
        ++font->state.font.selected;
        ++face->refs;
    }
    previous=dc->state.dc.font;
    wine_gdi_release_dc_font(dc);
    dc->state.dc.face=face;
    dc->state.dc.font=(uint32_t)font_handle;
    dc->state.dc.metrics=metrics;
done:
    wine_gdi_unlock();
    if (previous) wine_gdi_reap_fonts();
    return previous;
}

static int wine_gdi_get_text_metrics(uint64_t handle,uintptr_t output)
{
    if (!guest_can_access(output,sizeof(TEXTMETRICW),WRITE)) return 0;
    int ok=0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (dc && dc->state.dc.face && wine_gdi_plain_text_dc(dc)) {
        guest_write(output,&dc->state.dc.metrics,sizeof(TEXTMETRICW));
        ok=1;
    }
    wine_gdi_unlock();
    return ok;
}

/* The ordinary Wine font physdev returns the selected family, including
 * NUL even on a truncated GetTextFaceW copy. Our selected explicit face
 * has no substitute/alias layer. Never return the caller's LOGFONT string
 * or guess the name of a stock font without real selected face data. */
static int wine_gdi_get_text_face(uint64_t handle,int32_t count,uintptr_t output)
{
    if (output && count<=0) return 0;
    WCHAR family[LF_FACESIZE];
    unsigned used=0;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (dc && dc->state.dc.face)
        __builtin_memcpy(family,dc->state.dc.face->face.family,sizeof(family));
    const int has_face=dc && dc->state.dc.face;
    wine_gdi_unlock();
    if (!has_face) return 0;
    while (used<LF_FACESIZE && family[used]) ++used;
    if (!used || used==LF_FACESIZE) return 0;
    ++used; /* Include terminator on both queries and copies. */
    if (!output) return used;
    if ((unsigned)count<used) used=(unsigned)count;
    family[used-1]=0;
    const size_t bytes=used*sizeof(WCHAR);

    int result=0;
    begin_mapping();
    if (guest_can_access(output,bytes,WRITE)) {
        guest_write(output,family,bytes);
        result=used;
    }
    end_mapping();
    return result;
}

/* GDI takes four-character table names in little-endian DWORD spelling.
 * As in the Wine FreeType call, NULL or zero count queries the whole size.
 * Bound requested bytes to the selected table after offset validation; do
 * not expose adjacent tables through a nominal table view. */
static uint32_t wine_gdi_get_font_data(uint64_t handle,uint32_t tag,uint32_t offset,
                                      uintptr_t output,uint32_t length)
{
    uint32_t result=UINT32_MAX; /* GDI_ERROR */
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (!dc || !dc->state.dc.face) goto done;

    const struct wine_gdi_font_resource *face=dc->state.dc.face;
    const struct sfnt_view font={face->bytes,face->byte_size};
    const struct sfnt_view table=tag ? sfnt_table(font,sfnt_u16(font.bytes+4),__builtin_bswap32(tag)) : font;
    if (!table.bytes || offset>=table.size) goto done;
    if (!output || !length) { result=table.size; goto done; }

    const uint32_t available=table.size-offset;
    const uint32_t count=length<available ? length : available;
    if (!guest_can_access(output,count,WRITE)) goto done;
    guest_write(output,table.bytes+offset,count);
    result=count;
done:
    wine_gdi_unlock();
    return result;
}

/* Font backend's default glyph for real TrueType, the OS/2 usDefaultChar
 * mapped through the same Unicode cmap (versions 0 and 1 imply .notdef). */
static int wine_gdi_default_glyph(const struct wine_gdi_font_resource *face,WORD *glyph)
{
    const struct sfnt_view font={face->bytes,face->byte_size};
    const struct sfnt_view os2=sfnt_table(font,sfnt_u16(font.bytes+4),0x4f532f32u); /* "OS/2" */
    if (!os2.bytes || os2.size<2) return 0;
    UINT index=0;
    if (sfnt_u16(os2.bytes)>=2) {
        if (os2.size<92) return 0;
        const WORD scalar=sfnt_u16(os2.bytes+90);
        if (scalar) index=sfnt_glyph_index(&face->face,scalar);
        if (index>=face->face.glyph_count) return 0;
    }
    *glyph=(WORD)index;
    return 1;
}

static uint32_t wine_gdi_glyph_indices(uint64_t handle,uintptr_t input,int32_t count,
                                      uintptr_t output,uint32_t flags)
{
    if (count<0 || (flags&~1u)) return UINT32_MAX;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    /* Only the opted-in initial TID can alter this retained DC face. */
    const struct wine_gdi_font_resource *face=dc ? dc->state.dc.face : NULL;
    wine_gdi_unlock();
    if (!face || !face->face.char_map.bytes) return UINT32_MAX;
    if (!count) return 0;

    WORD small[128],*stage=small;
    const size_t bytes=(size_t)count*sizeof(WORD);
    const size_t alloc=bytes>sizeof(small) ? WINE_GDI_ROUND_PAGES(bytes) : 0;
    if (alloc>WINE_GDI_FONT_BUDGET-wine_gdi_memory.font_bytes ||
        !guest_can_access(input,bytes,READ) || !guest_can_access(output,bytes,WRITE)) return UINT32_MAX;
    if (alloc) {
        begin_mapping();
        stage=vm_frames(alloc);
        end_mapping();
        if (!stage) return UINT32_MAX;
    }

    /* Stage both overlap and malformed-input checks without any guest output. */
    uint32_t result=UINT32_MAX;
    if (!guest_can_access(input,bytes,READ) || !guest_can_access(output,bytes,WRITE)) goto done;
    guest_read(stage,input,bytes);
    int have_default=(flags&1u)!=0;
    WORD substitute=0xffff;
    for (int32_t i=0;i<count;++i) {
        WORD scalar=stage[i];
        /* This real cmap provider handles BMP code units only, not UTF-16
         * pair shaping or isolated surrogate substitutions. */
        if (scalar>=0xd800 && scalar<=0xdfff) goto done;
        UINT glyph=sfnt_glyph_index(&face->face,scalar);
        if (glyph>=face->face.glyph_count) goto done;
        if (!glyph) {
            if (!have_default) {
                if (!wine_gdi_default_glyph(face,&substitute)) goto done;
                have_default=1;
            }
            glyph=substitute;
        }
        stage[i]=(WORD)glyph;
    }
    guest_write(output,stage,bytes);
    result=(uint32_t)count;
done:
    if (alloc) {
        begin_mapping();
        vm_release_frames(stage,alloc);
        end_mapping();
    }
    return result;
}

/* Measured untransformed hmtx cell width using Wine's 26.6 upward
 * rounding and fixed-pitch full-width correction. Both same-plane glyph
 * metrics and the bounded static advance service use the same rule. */
static INT wine_gdi_cell_advance(const struct gdi_face_design *design,UINT index,UINT scale,
                                 const TEXTMETRICW *text)
{
    const UINT last=design->full_metrics-1, metric=index<last ? index : last;
    const UINT advance=sfnt_u16(design->advances.bytes+4*metric);
    INT width=(scale_face_int(advance*64,scale,65536)+63)>>6;
    if (!(text->tmPitchAndFamily&1)) {
        const INT avg=scale_face_int(design->average_width,scale,65536);
        if (avg>0 && width==scale_face_int(design->average_width*2,scale,65536)) width=avg*2;
    }
    return width;
}

#include "wine-gdi-outline.h"

/* Pinned NtGdiGetTextExtentExW subset for ordinary extent-only callers. The
 * Wine PE owns bidi/cluster processing, not this DC backend. We use checked
 * hmtx on the retained, static, untransformed face; no external shaping,
 * substitute, instructions that could modify advance, or fabricated metrics. */
static int wine_gdi_get_text_extent(uint64_t handle,uintptr_t input,int32_t count,
                                     uintptr_t output,uint32_t flags)
{
    if (count<0 || count>65536 || flags>1 || !output) return 0;
    UINT scale=0;
    TEXTMETRICW text={0};
    DC_ATTR attr;
    const struct wine_gdi_font_resource *face=NULL;
    wine_gdi_lock();
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    const struct wine_gdi_memory_object *font=dc ? wine_gdi_font_object(dc->state.dc.font) : NULL;
    if (font && dc->state.dc.face) {
        const uintptr_t address=wine_gdi_memory.attrs+(dc-wine_gdi_memory.objects)*sizeof(attr);
        if (guest_can_access(address,sizeof(attr),READ)) {
            guest_read(&attr,address,sizeof(attr));
            if (attr.map_mode==1 && attr.graphics_mode==1 && !attr.char_extra && !attr.layout &&
                !(attr.text_align&0x100u) &&
                sfnt_em_scale(&dc->state.dc.face->face,font->state.font.request.lfHeight,&scale)) {
                face=dc->state.dc.face;
                text=dc->state.dc.metrics;
            }
        }
    }
    wine_gdi_unlock();
    struct wine_outline_directory directory;
    if (!face || scale>32u*65536 || (count && !wine_outline_directory(face,&directory,1))) return 0;
    if (count && !flags && !face->face.char_map.bytes) return 0;

    int result=0;
    struct { int32_t width,height; } size={0,count ? text.tmHeight : 0};
    const size_t bytes=(size_t)count*sizeof(WORD);
    begin_mapping();
    if (!guest_can_access(output,sizeof(size),WRITE) ||
        (count && (!input || !guest_can_access(input,bytes,READ)))) goto done;
    for (unsigned base=0;base<(unsigned)count;) {
        WORD codes[128];
        const unsigned remaining=(unsigned)count-base;
        const unsigned chunk=remaining<128 ? remaining : 128;
        guest_read(codes,input+base*sizeof(WORD),chunk*sizeof(WORD));
        base+=chunk;
        for (unsigned i=0;i<chunk;++i) {
            UINT index=codes[i];
            if (!flags) {
                if ((index>=0xd800 && index<=0xdfff) || !(index=sfnt_glyph_index(&face->face,index)))
                    goto done;
            }
            struct sfnt_view glyph;
            if (!wine_outline_glyph(&directory,index,&glyph)) goto done;
            if (glyph.size) {
                /* No composite USE_MY_METRICS and no bytecode-bearing simple glyphs. */
                if (glyph.size<12) goto done;
                const INT n=sfnt_i16(glyph.bytes);
                if (n<=0 || (UINT)n>(glyph.size-12)/2 || sfnt_u16(glyph.bytes+10+(UINT)n*2)) goto done;
            }
            const INT advance=wine_gdi_cell_advance(&face->face,index,scale,&text);
            if (advance>INT32_MAX-size.width) goto done;
            size.width+=advance;
        }
    }
    guest_write(output,&size,sizeof(size));
    result=1;
done:
    end_mapping();
    return result;
}

#include "wine-gdi-raster.h"
