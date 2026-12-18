/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine enhanced metafiles use the existing GDI table for both the recording
 * DC and the independent, immutable object returned by CloseEnhMetaFile. */
typedef struct {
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

static HENHMETAFILE EMF_Create_HENHMETAFILE(ENHMETAHEADER *,DWORD,BOOL);
static HENHMETAFILE EMF_GetEnhMetaFile(HANDLE file)
{
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file,&size) || size.HighPart || size.LowPart<sizeof(ENHMETAHEADER)) return NULL;
    ENHMETAHEADER *header=malloc(size.LowPart);
    if (!header) return NULL;
    HENHMETAFILE result=NULL;
    if (gdi_read_bytes(file,(BYTE *)header,size.LowPart))
        result=EMF_Create_HENHMETAFILE(header,size.LowPart,FALSE);
    if (!result) free(header);
    return result;
}

#define METAFILE_MEMORY 1
#define MFVERSION 0x300
#define metafile_cs gdi_lock
#define enhmetafile_cs gdi_lock
#define EnterCriticalSection RtlEnterCriticalSection
#define LeaveCriticalSection RtlLeaveCriticalSection
#define memset gdi_memset
#define memcpy region_memcpy
#define memmove region_memcpy
#include "wine-emf.inc"
#undef memmove
#undef memcpy
#undef memset
#undef LeaveCriticalSection
#undef EnterCriticalSection
#undef enhmetafile_cs
#undef metafile_cs

/* Hold the handle table lock until the last byte is copied. */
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

HENHMETAFILE WINAPI CopyEnhMetaFileW(HENHMETAFILE source,LPCWSTR path)
{
    ENHMETAHEADER *copy=NULL;
    pthread_mutex_lock(&gdi_lock);
    const ENHMETAHEADER *header=EMF_GetEnhMetaHeader(source);
    if (header && (copy=malloc(header->nBytes))) region_memcpy(copy,header,header->nBytes);
    pthread_mutex_unlock(&gdi_lock);
    if (!copy) return NULL;
    if (path) {
        DWORD written;
        HANDLE file=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
        if (file==INVALID_HANDLE_VALUE) { free(copy); return NULL; }
        BOOL ok=WriteFile(file,copy,copy->nBytes,&written,NULL) && written==copy->nBytes;
        CloseHandle(file);
        if (!ok) { free(copy); return NULL; }
    }
    HENHMETAFILE result=EMF_Create_HENHMETAFILE(copy,copy->nBytes,FALSE);
    if (!result) free(copy);
    return result;
}

static HANDLE copy_metafile_ansi(HANDLE source,LPCSTR path,BOOL enhanced)
{
    WCHAR *wide=NULL;
    if (path) {
        INT len=MultiByteToWideChar(CP_ACP,0,path,-1,NULL,0);
        if (!len || !(wide=malloc(len*sizeof(WCHAR)))) return NULL;
        if (!MultiByteToWideChar(CP_ACP,0,path,-1,wide,len)) { free(wide); return NULL; }
    }
    HANDLE result=enhanced ? (HANDLE)CopyEnhMetaFileW(source,wide) : (HANDLE)CopyMetaFileW(source,wide);
    free(wide);
    return result;
}

HMETAFILE WINAPI CopyMetaFileA(HMETAFILE src,LPCSTR path) { return copy_metafile_ansi(src,path,FALSE); }
HENHMETAFILE WINAPI CopyEnhMetaFileA(HENHMETAFILE src,LPCSTR path) { return copy_metafile_ansi(src,path,TRUE); }
