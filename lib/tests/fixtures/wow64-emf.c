#include <windows.h>

static void test_wmf(void)
{
    /* A WMF header and META_EOF. mtHeaderSize, mtSize and rdSize count words. */
    WORD original[]={1,9,0x300,12,0,0,3,0,0,3,0,0};
    WORD data[12]={0};
    if (SetMetaFileBitsEx(2,(BYTE *)original)) ExitProcess(12);
    HMETAFILE mf=SetMetaFileBitsEx(sizeof(original),(BYTE *)original);
    if (!mf || GetObjectType(mf)!=OBJ_METAFILE || GetMetaFileBitsEx(mf,0,NULL)!=sizeof(data))
        ExitProcess(13);
    HMETAFILE copy=CopyMetaFileW(mf,NULL);
    if (!copy || !DeleteMetaFile(mf) || DeleteMetaFile(mf) ||
        GetMetaFileBitsEx(copy,6,data)!=6 || data[2]!=0x300 || data[3]) ExitProcess(14);
    mf=CopyMetaFileA(copy,"C:\\Apps\\roundtrip.wmf");
    if (!mf || !DeleteMetaFile(mf) || !DeleteMetaFile(copy)) ExitProcess(15);
    mf=GetMetaFileW(L"C:\\Apps\\roundtrip.wmf");
    if (!mf || GetMetaFileBitsEx(mf,sizeof(data),data)!=sizeof(data) || !DeleteMetaFile(mf)) ExitProcess(16);
    for (UINT i=0;i<12;i++) if (data[i]!=original[i]) ExitProcess(17);
    HANDLE file=CreateFileW(L"C:\\Apps\\truncated.wmf",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    DWORD written;
    original[3]=original[4]=0xffff;
    if (file==INVALID_HANDLE_VALUE || !WriteFile(file,original,sizeof(original),&written,NULL) ||
        written!=sizeof(original) || !CloseHandle(file) || GetMetaFileA("C:\\Apps\\truncated.wmf")) ExitProcess(18);
}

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
    if (GetEnhMetaFileDescriptionA(copy,sizeof(buf),buf)!=14 || buf[5]!='d')
        ExitProcess(10);
    mf=CopyEnhMetaFileW(copy,L"C:\\Apps\\roundtrip.emf");
    if (!mf || !DeleteEnhMetaFile(mf) || !DeleteEnhMetaFile(copy)) ExitProcess(19);
    mf=GetEnhMetaFileA("C:\\Apps\\roundtrip.emf");
    if (!mf || GetEnhMetaFileBits(mf,0,NULL)!=h.nBytes || !DeleteEnhMetaFile(mf)) ExitProcess(20);
    dc=CreateEnhMetaFileW(NULL,NULL,NULL,NULL);
    mf=CloseEnhMetaFile(dc);
    if (!dc || !mf || !DeleteEnhMetaFile(mf)) ExitProcess(11);
    test_wmf();
    ExitProcess(42);
}
