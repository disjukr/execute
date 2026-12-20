#include <windows.h>
#include <commctrl.h>

#define CHECK(expr,n) do { if (!(expr)) ExitProcess(n); } while (0)

static void check_bitmaps(HDC dc)
{
    HMODULE app=GetModuleHandleW(NULL);
    HBITMAP bitmap=LoadBitmapW(app,MAKEINTRESOURCEW(101));
    CHECK(bitmap,121);
    HGDIOBJ old=SelectObject(dc,bitmap);
    CHECK(old && GetPixel(dc,2,0)==RGB(255,0,0) && GetPixel(dc,0,1)==RGB(0,0,255),122);
    CHECK(SelectObject(dc,old)==bitmap && DeleteObject(bitmap),123);
    CHECK(!LoadBitmapA(app,MAKEINTRESOURCEA(102)),124);
    bitmap=LoadImageA(app,MAKEINTRESOURCEA(103),IMAGE_BITMAP,0,0,LR_CREATEDIBSECTION);
    DIBSECTION section;
    CHECK(bitmap && GetObjectW(bitmap,sizeof(section),&section)==sizeof(section) &&
        section.dsBm.bmBits && *(DWORD *)section.dsBm.bmBits==0x7f123456,125);
    CHECK(DeleteObject(bitmap),126);
}

static void check_resource_icon(HDC dc,HBITMAP bitmap)
{
    /* Two 4-bit pixels and a 1-bit AND mask, both with DWORD padding. */
    struct {
        BITMAPINFOHEADER header;
        DWORD palette[2];
        BYTE color[4],mask[4];
    } src={{sizeof(BITMAPINFOHEADER),2,2,1,4,BI_RGB,0,0,0,2},
           {0xff0000,0x0000ff},{0x01},{0x40}};
    BYTE *bits=(BYTE *)&src;
    CHECK(!CreateIconFromResourceEx(bits,sizeof(src)-1,TRUE,0x30000,0,0,0),130);
    src.color[0]=0x21;
    CHECK(!CreateIconFromResourceEx(bits,sizeof(src),TRUE,0x30000,0,0,0),131);
    src.color[0]=0x01;
    HICON standard=CreateIconFromResource(bits,sizeof(src),TRUE,0x30000);
    ICONINFO copy;
    BITMAP object;
    CHECK(standard && GetIconInfo(standard,&copy) && copy.fIcon &&
        GetObjectW(copy.hbmColor,sizeof(object),&object)==sizeof(object) &&
        object.bmWidth==32 && object.bmHeight==32 && object.bmBitsPixel==32,138);
    CHECK(DeleteObject(copy.hbmColor) && DeleteObject(copy.hbmMask) && DestroyIcon(standard),139);
    HICON icon=CreateIconFromResourceEx(bits,sizeof(src),TRUE,0x30000,4,2,0);
    src.palette[0]=src.mask[0]=0;
    CHECK(icon && GetIconInfo(icon,&copy) && copy.fIcon &&
        GetObjectW(copy.hbmColor,sizeof(object),&object)==sizeof(object) &&
        object.bmWidth==4 && object.bmHeight==2 && object.bmBitsPixel==32,132);
    HGDIOBJ old=SelectObject(dc,copy.hbmColor);
    CHECK(old && GetPixel(dc,0,0)==RGB(255,0,0) && GetPixel(dc,3,1)==RGB(0,0,255),133);
    CHECK(SelectObject(dc,bitmap)==copy.hbmColor && DeleteObject(copy.hbmColor) &&
        DeleteObject(copy.hbmMask),134);
    CHECK(PatBlt(dc,0,0,4,2,WHITENESS) && DrawIconEx(dc,0,0,icon,0,0,0,NULL,DI_NORMAL),135);
    CHECK(GetPixel(dc,1,0)==RGB(255,0,0) && GetPixel(dc,2,1)==RGB(255,255,255),136);
    CHECK(DestroyIcon(icon) && SelectObject(dc,old)==bitmap,137);
}

static void check_icon_sizes(HDC dc,HICON icon)
{
    CHECK(GetSystemMetrics(SM_CXICON)==32 && GetSystemMetrics(SM_CYICON)==32 &&
          GetSystemMetrics(SM_CXSMICON)==16 && GetSystemMetrics(SM_CYSMICON)==16 &&
          GetSystemMetrics(SM_CXCURSOR)==32 && GetSystemMetrics(SM_CYCURSOR)==32,141);
    HICON small=CopyImage(icon,IMAGE_ICON,16,16,0);
    ICONINFO copy;
    BITMAP bm;
    CHECK(small && small!=icon && GetIconInfo(small,&copy) &&
          GetObjectW(copy.hbmColor,sizeof(bm),&bm)==sizeof(bm) && bm.bmWidth==16 && bm.bmHeight==16 &&
          GetObjectW(copy.hbmMask,sizeof(bm),&bm)==sizeof(bm) && bm.bmWidth==16 && bm.bmHeight==16,142);
    CHECK(DeleteObject(copy.hbmColor) && DeleteObject(copy.hbmMask) && DestroyIcon(small),143);

    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),5001,-1,1,32,BI_RGB}};
    void *pixels;
    HBITMAP wide=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
    HGDIOBJ old=SelectObject(dc,wide);
    CHECK(wide && old && DrawIconEx(dc,0,0,icon,5001,1,0,NULL,DI_NORMAL) &&
          GetPixel(dc,0,0)==RGB(255,0,0) && GetPixel(dc,5000,0)==RGB(0,0,255),144);
    CHECK(!DrawIconEx(dc,0,0,icon,MAXLONG,1,0,NULL,DI_NORMAL) &&
          !DrawIconEx(dc,0,0,icon,65536,65536,0,NULL,DI_NORMAL),145);
    CHECK(SelectObject(dc,old)==wide && DeleteObject(wide),146);
}

static void check_paletted_icon(HDC dc)
{
    HINSTANCE module=GetModuleHandleW(NULL);
    HICON shared=LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,2,2,LR_SHARED);
    HICON image=LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,2,2,0);
    ICONINFO planes;
    CHECK(shared && image && image!=shared && GetIconInfo(shared,&planes) &&
          DeleteObject(planes.hbmColor) && DeleteObject(planes.hbmMask),147);
    CHECK(PatBlt(dc,0,0,4,2,WHITENESS) && DrawIconEx(dc,0,0,image,4,2,0,NULL,DI_NORMAL) &&
          GetPixel(dc,1,0)==RGB(255,0,0) && GetPixel(dc,3,0)==RGB(0,0,255) &&
          GetPixel(dc,3,1)==RGB(255,255,255) && DestroyIcon(image),148);

    HICON large=LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,32,32,LR_SHARED);
    CHECK(large && large!=shared &&
          LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,32,32,LR_SHARED)==large &&
          LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,2,2,LR_SHARED)==shared,149);
    BITMAP bm;
    CHECK(GetIconInfo(large,&planes) && GetObjectW(planes.hbmColor,sizeof(bm),&bm) &&
          bm.bmWidth==32 && bm.bmHeight==32 &&
          DeleteObject(planes.hbmColor) && DeleteObject(planes.hbmMask),150);
    HICON scaled=LoadImageW(module,MAKEINTRESOURCEW(105),IMAGE_ICON,512,258,0);
    HICON copy=CopyImage(scaled,IMAGE_ICON,0,0,0);
    CHECK(scaled && copy && copy!=scaled && DestroyIcon(scaled) && GetIconInfo(copy,&planes),151);
    CHECK(GetObjectW(planes.hbmColor,sizeof(bm),&bm) && bm.bmWidth==512 && bm.bmHeight==258 &&
          GetObjectW(planes.hbmMask,sizeof(bm),&bm) && bm.bmWidth==512 && bm.bmHeight==258 &&
          DeleteObject(planes.hbmColor) && DeleteObject(planes.hbmMask),152);
    CHECK(PatBlt(dc,0,0,4,2,WHITENESS) && DrawIconEx(dc,0,0,copy,4,2,0,NULL,DI_NORMAL) &&
          GetPixel(dc,1,0)==RGB(255,0,0) && GetPixel(dc,3,0)==RGB(0,0,255) &&
          GetPixel(dc,3,1)==RGB(255,255,255) && DestroyIcon(copy),153);
    CHECK(!CopyImage(large,IMAGE_ICON,65536,65536,0) && !CopyImage(large,IMAGE_ICON,INT_MAX,2,0),154);
}

void start(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),6,-2,1,32,BI_RGB}};
    DWORD *pixels;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    CHECK(dc && bitmap,101);
    check_bitmaps(dc);
    check_resource_icon(dc,bitmap);
    for (int i=0;i<12;i++) pixels[i]=(i%6<3) ? 0xffff0000 : 0xff0000ff;
    HBITMAP mask=CreateBitmap(6,2,1,1,NULL);
    ICONINFO src={TRUE,0,0,mask,bitmap},copy;
    HICON icon=CreateIconIndirect(&src);
    CHECK(icon && GetIconInfo(icon,&copy),102);
    BITMAP object;
    CHECK(GetObjectW(copy.hbmColor,sizeof(object),&object)==sizeof(object) &&
        object.bmWidth==6 && object.bmHeight==2 && copy.hbmColor!=bitmap &&
        copy.hbmMask!=mask && copy.xHotspot==3 && copy.yHotspot==1,103);
    CHECK(DeleteObject(copy.hbmColor) && DeleteObject(copy.hbmMask) && DeleteObject(mask),104);
    check_icon_sizes(dc,icon);
    HGDIOBJ old=SelectObject(dc,bitmap);
    CHECK(old && GetNearestColor(dc,RGB(10,20,30))==RGB(10,20,30),105);
    check_paletted_icon(dc);
    CHECK(PatBlt(dc,0,0,6,2,BLACKNESS) && DrawIconEx(dc,0,0,icon,6,2,0,NULL,DI_NORMAL),106);
    CHECK(GetPixel(dc,0,0)==RGB(255,0,0) && GetPixel(dc,5,1)==RGB(0,0,255),107);
    CHECK(DestroyIcon(icon) && SelectObject(dc,old)==bitmap,108);
#ifndef _WIN64
    INITCOMMONCONTROLSEX init={sizeof(init)-1,ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControls();
    CHECK(!InitCommonControlsEx(NULL) && !InitCommonControlsEx(&init),127);
    init.dwSize=sizeof(init);
    CHECK(InitCommonControlsEx(&init) && InitCommonControlsEx(&init),128);
    TRACKMOUSEEVENT query={sizeof(query),TME_QUERY};
    CHECK(!_TrackMouseEvent(NULL) && GetLastError()==ERROR_INVALID_PARAMETER &&
        _TrackMouseEvent(&query) && !query.hwndTrack && !query.dwFlags,129);
    HIMAGELIST list=ImageList_Create(3,2,ILC_COLOR32,1,2);
    CHECK(list && ImageList_GetImageCount(list)==0,109);
    int cx,cy;
    CHECK(ImageList_GetIconSize(list,&cx,&cy) && cx==3 && cy==2,110);
    CHECK(ImageList_Add(list,bitmap,NULL)==0 && ImageList_GetImageCount(list)==2,111);
    IMAGEINFO img;
    CHECK(ImageList_GetImageInfo(list,1,&img) && img.rcImage.right-img.rcImage.left==3 &&
        img.rcImage.bottom-img.rcImage.top==2,112);
    CHECK(SelectObject(dc,bitmap)==old && PatBlt(dc,0,0,6,2,BLACKNESS),113);
    CHECK(ImageList_Draw(list,1,dc,0,0,ILD_NORMAL) && GetPixel(dc,1,0)==RGB(0,0,255),114);
    CHECK(ImageList_Draw(list,0,dc,3,0,ILD_NORMAL) && GetPixel(dc,4,0)==RGB(255,0,0),115);
    CHECK(SelectObject(dc,old)==bitmap,116);
    CHECK(ImageList_Remove(list,0) && ImageList_GetImageCount(list)==1,117);
    CHECK(ImageList_Destroy(list) && !ImageList_Destroy(list),118);
#endif
    CHECK(DeleteObject(bitmap) && DeleteDC(dc),119);
    ExitProcess(42);
}
