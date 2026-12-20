/* Compact device adapter for Wine's win32u/dc.c. The live DC owns its
 * visible rectangle, backing and device. Each snapshot owns a separate
 * application clip and keeps its selected GDI objects alive. */
static BOOL dc_has_saved_bitmap(const DC *dc,HBITMAP bitmap)
{
    for (const DC *saved=dc->saved_dc;saved;saved=saved->saved_dc)
        if (saved->hBitmap==bitmap) return TRUE;
    return FALSE;
}

static void free_dc_state(DC *saved)
{
    discard_path(saved);
    if (saved->hClipRgn) NtGdiDeleteObjectApp(saved->hClipRgn);
    if (saved->hBitmap) GDI_dec_ref_count(saved->hBitmap);
    GDI_dec_ref_count(saved->hBrush);
    GDI_dec_ref_count(saved->hPen);
    GDI_dec_ref_count(saved->hFont);
    release_palette(saved->hPalette);
    free_dc_attr(saved->attr);
    free(saved);
}

static BOOL save_device_state(DC *saved,DC *dc)
{
    browser_device *device=dc->physDev==&dc->nulldrv ? NULL : (browser_device *)dc->physDev;
    saved->hBitmap=device && device->bitmap ? GDI_inc_ref_count(device->bitmap) : NULL;
    GDI_inc_ref_count(saved->hBrush);
    GDI_inc_ref_count(saved->hPen);
    GDI_inc_ref_count(saved->hFont);
    retain_palette(saved->hPalette);
    if (dc->path) {
        if (!(saved->path=copy_gdi_path(dc->path))) return FALSE;
        saved->path_open=dc->path_open;
    }
    if (!dc->hClipRgn) return TRUE;
    saved->hClipRgn=NtGdiCreateRectRgn(0,0,0,0);
    return saved->hClipRgn && NtGdiCombineRgn(saved->hClipRgn,dc->hClipRgn,NULL,RGN_COPY)!=ERROR;
}

static void restore_device_state(DC *dc,DC *saved)
{
    discard_path(dc);
    dc->path=saved->path;
    dc->path_open=saved->path_open;
    saved->path=NULL;
    dc->attr->miter_limit=saved->attr->miter_limit;
    if (dc->hClipRgn) NtGdiDeleteObjectApp(dc->hClipRgn);
    dc->hClipRgn=saved->hClipRgn;
    saved->hClipRgn=NULL;
    if (saved->hBitmap) {
        /* Transfer the retained bitmap reference to the live DC. */
        browser_device *device=(browser_device *)dc->physDev;
        if (device->bitmap) GDI_dec_ref_count(device->bitmap);
        device->bitmap=saved->hBitmap;
        saved->hBitmap=NULL;
        dc->attr->vis_rect=dc->device_rect=saved->attr->vis_rect;
    }
    if (dc->hBrush!=saved->hBrush) SelectObject(dc->hSelf,saved->hBrush);
    if (dc->hPalette!=saved->hPalette) SelectPalette(dc->hSelf,saved->hPalette,FALSE);
    if (dc->hFont!=saved->hFont) SelectObject(dc->hSelf,saved->hFont);
    if (dc->hPen!=saved->hPen) SelectObject(dc->hSelf,saved->hPen);
}

#include "wine-dc-state.inc"
