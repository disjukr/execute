/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine enhanced metafiles use the existing GDI table for both the recording
 * DC and the independent, immutable object returned by CloseEnhMetaFile. */
typedef struct {
    struct gdi_obj_header header;
    ENHMETAHEADER *emh;
    BOOL on_disk;
} ENHMETAFILEOBJ;

static BOOL valid_emf_ranges(const ENHMETAHEADER *h,DWORD size)
{
    if (h->nBytes>size || h->nSize>h->nBytes || h->nSize<offsetof(ENHMETAHEADER,cbPixelFormat) ||
        (h->nSize & 3)) return FALSE;
    if (h->nDescription && (!h->offDescription || (h->offDescription & 1) ||
        h->offDescription>h->nSize || h->nDescription>(h->nSize-h->offDescription)/sizeof(WCHAR))) return FALSE;
    return TRUE;
}

static HDC NtGdiCreateMetafileDC(HDC reference)
{
    if (reference) {
        DC *dc=get_dc_ptr(reference);
        if (!dc) return NULL;
        release_dc_ptr(dc);
    }
    return create_display_metrics_dc(FALSE);
}

static DC_ATTR *get_dc_attr(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    DC_ATTR *attr=dc->attr;
    release_dc_ptr(dc);
    return attr;
}

/* The reader holds the GDI table lock until the last byte is copied. */
static ENHMETAHEADER *EMF_GetEnhMetaHeader(HENHMETAFILE hmf)
{
    GDI_HANDLE_ENTRY *entry=handle_entry(hmf);
    if (!entry || (entry->ExtType << NTGDI_HANDLE_TYPE_SHIFT)!=NTGDI_OBJ_ENHMETAFILE) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return ((ENHMETAFILEOBJ *)entry_obj(entry))->emh;
}

#define memset gdi_memset
#define memcpy region_memcpy
#define memmove region_memcpy
#include "wine-emf.inc"
#undef memmove
#undef memcpy
#undef memset

#define EMF_READER(name,type) \
UINT WINAPI name(HENHMETAFILE hmf,UINT size,type buffer) \
{ \
    pthread_mutex_lock(&gdi_lock); \
    UINT result=read_##name(hmf,size,buffer); \
    pthread_mutex_unlock(&gdi_lock); \
    return result; \
}
EMF_READER(GetEnhMetaFileHeader,LPENHMETAHEADER)
EMF_READER(GetEnhMetaFileBits,LPBYTE)
EMF_READER(GetEnhMetaFileDescriptionW,LPWSTR)
EMF_READER(GetEnhMetaFileDescriptionA,LPSTR)
#undef EMF_READER

BOOL WINAPI DeleteEnhMetaFile(HENHMETAFILE hmf)
{
    pthread_mutex_lock(&gdi_lock);
    ENHMETAHEADER *emh=EMF_GetEnhMetaHeader(hmf);
    ENHMETAFILEOBJ *obj=emh ? free_gdi_handle(hmf) : NULL;
    pthread_mutex_unlock(&gdi_lock);
    if (!obj) return FALSE;
    free(emh);
    free(obj);
    return TRUE;
}
