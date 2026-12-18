#include <windows.h>

void start(void)
{
    RECT frame={-20,30,1200,3000};
    const BYTE data[]={1,2,3,4,5};
    HDC dc=CreateEnhMetaFileA(NULL,NULL,&frame,"test\0drawing\0\0");
    if (!dc) ExitProcess(1);
    if (GetObjectType(dc)!=OBJ_ENHMETADC) ExitProcess(100+GetObjectType(dc));
    if (!GdiComment(dc,sizeof(data),data) || GdiComment(dc,0xffffffff,data)) ExitProcess(2);
    HENHMETAFILE mf=CloseEnhMetaFile(dc);
    if (!mf || GetObjectType(mf)!=OBJ_ENHMETAFILE || GetObjectType(dc)) ExitProcess(3);
    ENHMETAHEADER h;
    if (GetEnhMetaFileHeader(mf,sizeof(h),&h)!=sizeof(h) || h.nRecords!=3 ||
        h.dSignature!=ENHMETA_SIGNATURE || h.rclFrame.left!=-20 || h.rclFrame.bottom!=3000 ||
        !h.szlDevice.cx || !h.szlMillimeters.cy || h.nSize!=GetEnhMetaFileHeader(mf,0,NULL)) ExitProcess(4);
    WCHAR description[20];
    if (GetEnhMetaFileDescriptionW(mf,20,description)!=14 || description[4] ||
        description[5]!='d' || description[12] || description[13]) ExitProcess(5);
    DWORD words[128];
    if (GetEnhMetaFileBits(mf,0,NULL)!=h.nBytes || h.nBytes>sizeof(words) ||
        GetEnhMetaFileBits(mf,sizeof(words),(BYTE *)words)!=h.nBytes) ExitProcess(6);
    EMRGDICOMMENT *comment=(void *)((BYTE *)words+h.nSize);
    if (comment->emr.iType!=EMR_GDICOMMENT || comment->cbData!=5 || comment->emr.nSize!=20 ||
        comment->Data[0]!=1 || comment->Data[4]!=5 || comment->Data[7] ||
        words[(h.nSize+20)/4]!=EMR_EOF) ExitProcess(7);
    HENHMETAFILE copy=SetEnhMetaFileBits(h.nBytes,(BYTE *)words);
    if (!copy || !DeleteEnhMetaFile(mf) || DeleteEnhMetaFile(mf) ||
        SetEnhMetaFileBits(h.nBytes-1,(BYTE *)words)) ExitProcess(8);
    ((ENHMETAHEADER *)words)->offDescription=h.nSize;
    if (SetEnhMetaFileBits(h.nBytes,(BYTE *)words)) ExitProcess(9);
    char buf[20];
    if (GetEnhMetaFileDescriptionA(copy,sizeof(buf),buf)!=14 || buf[5]!='d' || !DeleteEnhMetaFile(copy))
        ExitProcess(10);
    dc=CreateEnhMetaFileW(NULL,NULL,NULL,NULL);
    mf=CloseEnhMetaFile(dc);
    if (!dc || !mf || !DeleteEnhMetaFile(mf)) ExitProcess(11);
    ExitProcess(42);
}
