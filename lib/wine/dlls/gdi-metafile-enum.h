/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Called from GDI32 on both architectures. Copy the stream before invoking
 * guest code so callbacks can reenter GDI without holding a handle lock. */
#include "wine-metafile-enum.inc"
#undef WIDTH
#undef HEIGHT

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
