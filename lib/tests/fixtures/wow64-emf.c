#include <windows.h>
#include <stddef.h>

static void test_playback(void)
{
    static struct image {
        ENHMETAHEADER header;
        EMRSTRETCHDIBITS stretch;
        BITMAPINFOHEADER info;
        DWORD color;
        EMREOF end;
    } image={0};
    image.header.iType=EMR_HEADER;
    image.header.nSize=sizeof(image.header);
    image.header.dSignature=ENHMETA_SIGNATURE;
    image.header.nVersion=0x10000;
    image.header.nBytes=sizeof(image);
    image.header.nRecords=3;
    image.header.nHandles=1;
    EMRSTRETCHDIBITS *r=&image.stretch;
    r->emr.iType=EMR_STRETCHDIBITS;
    r->emr.nSize=offsetof(struct image,end)-offsetof(struct image,stretch);
    r->cxSrc=r->cySrc=r->cxDest=r->cyDest=1;
    r->offBmiSrc=sizeof(*r);
    r->cbBmiSrc=sizeof(image.info);
    r->offBitsSrc=r->offBmiSrc+r->cbBmiSrc;
    r->cbBitsSrc=4;
    r->dwRop=SRCCOPY;
    image.info=(BITMAPINFOHEADER){sizeof(image.info),1,-1,1,32,BI_RGB};
    image.color=0x00412008;
    image.end.emr.iType=EMR_EOF;
    image.end.emr.nSize=image.end.nSizeLast=sizeof(image.end);
    HDC dc=CreateCompatibleDC(NULL);
    HBITMAP bitmap=CreateBitmap(2,2,1,32,NULL);
    HGDIOBJ old=SelectObject(dc,bitmap);
    HENHMETAFILE mf=SetEnhMetaFileBits(sizeof(image),(const BYTE *)&image);
    RECT dst={0,0,1,1};
    if (!old || !mf || !PlayEnhMetaFile(dc,mf,&dst) || GetPixel(dc,0,0)!=RGB(0x41,0x20,0x08) ||
        !DeleteEnhMetaFile(mf)) ExitProcess(30);
    r->offBitsSrc=0xfffffff0;
    if (PlayEnhMetaFileRecord(dc,NULL,(const ENHMETARECORD *)r,0)) ExitProcess(31);
    SIZE old_extent;
    POINT point={4,10},prior;
    if (!SetMapMode(dc,MM_ANISOTROPIC) || !SetWindowExtEx(dc,10,8,NULL) ||
        !SetViewportExtEx(dc,20,16,NULL) || !ScaleWindowExtEx(dc,2,1,1,2,&old_extent) ||
        old_extent.cx!=10 || old_extent.cy!=8 || !ScaleViewportExtEx(dc,-2,1,1,2,&old_extent) ||
        old_extent.cx!=20 || old_extent.cy!=16 || ScaleViewportExtEx(dc,1,0,1,1,NULL) ||
        !OffsetWindowOrgEx(dc,1,2,&prior) || prior.x || prior.y ||
        !OffsetViewportOrgEx(dc,10,20,NULL) || !LPtoDP(dc,&point,1) || point.x!=4 || point.y!=36)
        ExitProcess(32);
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

struct sequence { HENHMETAFILE source; unsigned next,stop; };
static int CALLBACK enum_emf(HDC dc,HANDLETABLE *table,const ENHMETARECORD *record,int handles,LPARAM value)
{
    const DWORD types[]={EMR_HEADER,EMR_GDICOMMENT,EMR_EOF};
    struct sequence *s=(void *)value;
    if (!s || handles!=1 || !table || table->objectHandle[0]!=s->source || s->next>=3 ||
        record->iType!=types[s->next]) ExitProcess(21);
    if (!s->next && !s->stop && !DeleteEnhMetaFile(s->source)) ExitProcess(22);
    if (dc && !s->next && (!SetPolyFillMode(dc,WINDING) || !SetViewportOrgEx(dc,10,25,NULL)))
        ExitProcess(23);
    s->next++;
    return s->next!=s->stop;
}
static int CALLBACK enum_wmf(HDC dc,HANDLETABLE *table,METARECORD *record,int handles,LPARAM value)
{
    if (handles!=1 || !table || table->objectHandle[0] || record->rdFunction!=META_SETBKMODE ||
        record->rdParm[0]!=TRANSPARENT) ExitProcess(24);
    (*(INT *)value)++;
    return TRUE;
}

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
    WORD commands[]={1,9,0x300,16,0,1,4,0,0,4,0,META_SETBKMODE,TRANSPARENT,3,0,0};
    int count=0;
    mf=SetMetaFileBitsEx(sizeof(commands),(BYTE *)commands);
    if (!mf || !EnumMetaFile(NULL,mf,enum_wmf,(LPARAM)&count) || count!=1 || !DeleteMetaFile(mf)) ExitProcess(25);
    commands[9]=0;
    mf=SetMetaFileBitsEx(sizeof(commands),(BYTE *)commands);
    if (!mf || EnumMetaFile(NULL,mf,enum_wmf,(LPARAM)&count) || count!=1 || !DeleteMetaFile(mf)) ExitProcess(26);
}

static void check_shapes(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    HBITMAP bitmap=CreateBitmap(16,16,1,32,NULL);
    HGDIOBJ old=SelectObject(dc,bitmap);
    const POINT vertices[]={{1,1},{14,1},{14,14},{1,14}};
    const INT count=4;
    POINT pos;
    if (!old || !Polygon(dc,vertices,count) || !PolyPolygon(dc,vertices,&count,1) ||
        !RoundRect(dc,1,2,14,12,6,8) || !Ellipse(dc,1,2,14,12) ||
        GetPixel(dc,7,6)!=RGB(255,255,255)) ExitProcess(34);
    /* WoW64 must forward both FLOAT arguments as their original IEEE bits. */
    if (!MoveToEx(dc,3,4,NULL) || !AngleArc(dc,7,7,5,45.5f,-135.5f) ||
        !GetCurrentPositionEx(dc,&pos) || pos.x!=7 || pos.y!=12) ExitProcess(35);
    if (SelectObject(dc,old)!=bitmap || !DeleteObject(bitmap) || !DeleteDC(dc)) ExitProcess(36);
}

void start(void)
{
    check_shapes();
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
    if (!mf || GetEnhMetaFileBits(mf,0,NULL)!=h.nBytes) ExitProcess(20);
    struct sequence s={mf,0,2};
    if (EnumEnhMetaFile(NULL,mf,enum_emf,&s,NULL) || s.next!=2) ExitProcess(27);
    s.next=s.stop=0;
    dc=CreateCompatibleDC(NULL);
    POINT pt;
    if (!dc || !SetViewportOrgEx(dc,13,12,NULL) || !EnumEnhMetaFile(dc,mf,enum_emf,&s,&frame) ||
        s.next!=3 || !GetViewportOrgEx(dc,&pt) || pt.x!=13 || pt.y!=12 ||
        GetPolyFillMode(dc)!=ALTERNATE || !DeleteDC(dc)) ExitProcess(28);
    ((ENHMETAHEADER *)words)->offDescription=h.offDescription;
    comment->emr.nSize=0;
    mf=SetEnhMetaFileBits(h.nBytes,(BYTE *)words);
    s=(struct sequence){mf,0,3};
    if (!mf || EnumEnhMetaFile(NULL,mf,enum_emf,&s,NULL) || s.next!=1 || !DeleteEnhMetaFile(mf))
        ExitProcess(29);
    dc=CreateEnhMetaFileW(NULL,NULL,NULL,NULL);
    mf=CloseEnhMetaFile(dc);
    if (!dc || !mf || !DeleteEnhMetaFile(mf)) ExitProcess(11);
    test_wmf();
    test_playback();
    ExitProcess(42);
}
