/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine win32u/palette.c logical palettes. Browser DCs are true color, so
 * selection changes the DC object but never remaps a hardware color table. */
struct logical_palette {
    struct gdi_obj_header header;
    WORD count;
    PALETTEENTRY entries[];
};

static HPALETTE NtGdiCreatePaletteInternal(const LOGPALETTE *src,UINT count)
{
    if (!src || !count || count>0xffff) return NULL;
    struct logical_palette *pal=malloc(sizeof(*pal)+count*sizeof(PALETTEENTRY));
    if (!pal) return NULL;
    pal->count=count;
    region_memcpy(pal->entries,src->palPalEntry,count*sizeof(PALETTEENTRY));
    HPALETTE handle=alloc_gdi_handle(&pal->header,NTGDI_OBJ_PAL,NULL);
    if (!handle) free(pal);
    return handle;
}

#include "wine-gdi-palette.inc"

static HPALETTE get_default_palette(void)
{
    pthread_mutex_lock(&gdi_lock);
    if (!default_palette) default_palette=PALETTE_Init();
    HPALETTE handle=default_palette;
    pthread_mutex_unlock(&gdi_lock);
    return handle;
}

HPALETTE WINAPI CreatePalette(const LOGPALETTE *src)
{
    return src ? NtGdiCreatePaletteInternal(src,src->palNumEntries) : NULL;
}

HPALETTE WINAPI CreateHalftonePalette(HDC dc)
{
    return NtGdiCreateHalftonePalette(dc);
}

UINT WINAPI GetPaletteEntries(HPALETTE handle,UINT start,UINT count,PALETTEENTRY *entries)
{
    const struct logical_palette *pal=GDI_GetObjPtr(handle,NTGDI_OBJ_PAL);
    if (!pal) return 0;
    if (!count) count=pal->count;
    else if (start>=pal->count) count=0;
    else {
        count=min(count,pal->count-start);
        if (entries) region_memcpy(entries,pal->entries+start,count*sizeof(*entries));
    }
    GDI_ReleaseObj(handle);
    return count;
}

static int get_palette_object(HPALETTE handle,int bytes,void *out)
{
    const struct logical_palette *pal=GDI_GetObjPtr(handle,NTGDI_OBJ_PAL);
    if (!pal) return 0;
    bytes=out ? min(max(bytes,0),2) : sizeof(WORD);
    if (out && bytes) region_memcpy(out,&pal->count,bytes);
    GDI_ReleaseObj(handle);
    return bytes;
}

/* Wine initializes a DC with an uncounted stock palette. Only non-stock
 * selections need a reference across DeleteObject, SaveDC and RestoreDC. */
static void retain_palette(HPALETTE handle)
{
    if (handle && handle!=default_palette) GDI_inc_ref_count(handle);
}
static void release_palette(HPALETTE handle)
{
    if (handle && handle!=default_palette) GDI_dec_ref_count(handle);
}

HPALETTE WINAPI SelectPalette(HDC hdc,HPALETTE palette,BOOL background)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    HPALETTE old=NULL;
    if (GDI_GetObjPtr(palette,NTGDI_OBJ_PAL)) {
        old=dc->hPalette;
        retain_palette(palette);
        dc->hPalette=palette;
        GDI_ReleaseObj(palette);
        release_palette(old);
    }
    release_dc_ptr(dc);
    return old;
}

UINT WINAPI RealizePalette(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    /* No system entries change on the RGB display. */
    release_dc_ptr(dc);
    return 0;
}
