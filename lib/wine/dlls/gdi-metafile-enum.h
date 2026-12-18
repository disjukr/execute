/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Called from GDI32 on both architectures. Copy the stream before invoking
 * guest code so callbacks can reenter GDI without holding a handle lock. */
#include "wine-metafile-enum.inc"
#undef WIDTH
#undef HEIGHT
#include "wine-metafile-play.inc"

/* Serialized DIB offsets are relative to this record, not the whole stream. */
static BOOL emf_bitmap(const ENHMETARECORD *record,UINT base,UINT bmi,UINT bmi_size,
                      UINT bits,UINT bits_size,UINT scans)
{
    if (bmi<base || bits<base || (bmi&3) || bmi>record->nSize || bits>record->nSize ||
        bmi_size<sizeof(BITMAPINFOHEADER) || bmi_size>record->nSize-bmi || bits_size>record->nSize-bits)
        return FALSE;
    const BITMAPINFOHEADER *h=(const BITMAPINFOHEADER *)((const BYTE *)record+bmi);
    if (h->biSize<sizeof(*h) || h->biSize>bmi_size || h->biWidth<1 || h->biWidth>16384 ||
        !h->biHeight || h->biHeight < -16384 || h->biHeight>16384 || h->biPlanes!=1 ||
        !h->biBitCount || h->biBitCount>32) return FALSE;
    UINT extra=0;
    if (h->biBitCount<=8) extra=(h->biClrUsed ? h->biClrUsed : (1u<<h->biBitCount));
    if (h->biCompression==BI_BITFIELDS && h->biSize==sizeof(*h)) extra=3;
    UINT height=h->biHeight<0 ? -h->biHeight : h->biHeight;
    if (scans==MAXDWORD) scans=height;
    UINT stride=((h->biWidth*h->biBitCount+31)/32)*4;
    return extra<=(bmi_size-h->biSize)/4 && scans<=height && scans<=bits_size/stride;
}

BOOL WINAPI PlayEnhMetaFileRecord(HDC dc,HANDLETABLE *table,const ENHMETARECORD *record,UINT handles)
{
    if (!record || record->nSize<sizeof(EMR) || (record->nSize&3)) return FALSE;
    switch (record->iType) {
    case EMR_GDICOMMENT: {
        const EMRGDICOMMENT *r=(const EMRGDICOMMENT *)record;
        if (record->nSize<12 || r->cbData>record->nSize-12) return FALSE;
        /* Private comments are copied when playing into another recorder. */
        return GetObjectType(dc)!=OBJ_ENHMETADC || GdiComment(dc,r->cbData,r->Data);
    }
    case EMR_STRETCHDIBITS: {
        const EMRSTRETCHDIBITS *r=(const EMRSTRETCHDIBITS *)record;
        if (record->nSize<sizeof(*r) || !emf_bitmap(record,sizeof(*r),r->offBmiSrc,r->cbBmiSrc,
            r->offBitsSrc,r->cbBitsSrc,MAXDWORD)) return FALSE;
        break;
    }
    case EMR_SETDIBITSTODEVICE: {
        const EMRSETDIBITSTODEVICE *r=(const EMRSETDIBITSTODEVICE *)record;
        if (record->nSize<sizeof(*r) || !emf_bitmap(record,sizeof(*r),r->offBmiSrc,r->cbBmiSrc,
            r->offBitsSrc,r->cbBitsSrc,r->cScans)) return FALSE;
        break;
    }
    }
    return play_emf_operation(dc,record);
}

BOOL WINAPI EnumEnhMetaFile(HDC dc,HENHMETAFILE mf,ENHMFENUMPROC callback,void *data,const RECT *dst)
{
    if (!callback || (dc && !dst)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    const UINT size=GetEnhMetaFileBits(mf,0,NULL);
    if (size<sizeof(ENHMETAHEADER)) return FALSE;
    HANDLE heap=GetProcessHeap();
    ENHMETAHEADER *header=HeapAlloc(heap,0,size);
    if (!header) return FALSE;
    BOOL ok=FALSE;
    if (GetEnhMetaFileBits(mf,size,(BYTE *)header)!=size || !header->nHandles) goto done;
    const UINT handles=header->nHandles;
    enum_emh_data *info=HeapAlloc(heap,HEAP_ZERO_MEMORY,sizeof(*info)+handles*sizeof(HGDIOBJ));
    if (!info) goto done;
    HANDLETABLE *table=(HANDLETABLE *)(info+1);
    table->objectHandle[0]=mf;
    INT saved=dc ? SaveDC(dc) : 0;
    if (dc && !saved) { HeapFree(heap,0,info); goto done; }
    prepare_emf_dc(dc,info,header,dst);
    for (UINT offset=0;offset<size;) {
        const ENHMETARECORD *record=(const ENHMETARECORD *)((BYTE *)header+offset);
        if (size-offset<sizeof(EMR) || record->nSize<sizeof(EMR) || (record->nSize&3) ||
            record->nSize>size-offset) { SetLastError(ERROR_INVALID_DATA); ok=FALSE; break; }
        offset+=record->nSize;
        ok=callback(dc,table,record,handles,(LPARAM)data);
        if (!ok) break;
    }
    if (saved) RestoreDC(dc,saved);
    for (UINT i=1;i<handles;i++) if (table->objectHandle[i]) DeleteObject(table->objectHandle[i]);
    HeapFree(heap,0,info);
done:
    HeapFree(heap,0,header);
    return ok;
}

BOOL WINAPI EnumMetaFile(HDC dc,HMETAFILE mf,MFENUMPROC callback,LPARAM data)
{
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    const UINT size=GetMetaFileBitsEx(mf,0,NULL);
    if (size<sizeof(METAHEADER)) return FALSE;
    HANDLE heap=GetProcessHeap();
    METAHEADER *header=HeapAlloc(heap,0,size);
    if (!header) return FALSE;
    BOOL ok=FALSE;
    if (GetMetaFileBitsEx(mf,size,header)!=size) goto done;
    const UINT handles=header->mtNoObjects;
    HANDLETABLE *table=HeapAlloc(heap,HEAP_ZERO_MEMORY,max(1,handles)*sizeof(HGDIOBJ));
    if (!table) goto done;
    INT saved=dc ? SaveDC(dc) : 0;
    if (dc && !saved) { HeapFree(heap,0,table); goto done; }
    ok=TRUE;
    for (UINT offset=header->mtHeaderSize*2;offset<size;) {
        METARECORD *record=(METARECORD *)((BYTE *)header+offset);
        if (size-offset<6 || record->rdSize<3 || record->rdSize>(size-offset)/2) {
            SetLastError(ERROR_INVALID_DATA); ok=FALSE; break;
        }
        if (!record->rdFunction) break; /* META_EOF */
        offset+=record->rdSize*2;
        if (!callback(dc,table,record,handles,data)) { ok=FALSE; break; }
    }
    if (saved) RestoreDC(dc,saved);
    for (UINT i=0;i<handles;i++) if (table->objectHandle[i]) DeleteObject(table->objectHandle[i]);
    HeapFree(heap,0,table);
done:
    HeapFree(heap,0,header);
    return ok;
}
