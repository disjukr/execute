#include <gdiplus.h>
#include "gdiplus-image-probe.h"

static void check_gdiplus_outline(HMODULE graphics)
{
#define GDIP_PROC(name) __typeof__(&name) p##name = (void *)required(graphics,#name)
    GDIP_PROC(GdipCreatePath);
    GDIP_PROC(GdipAddPathRectangle);
    GDIP_PROC(GdipGetPointCount);
    GDIP_PROC(GdipGetPathFillMode);
    GDIP_PROC(GdipGetPathPoints);
    GDIP_PROC(GdipGetPathTypes);
    GDIP_PROC(GdipWindingModeOutline);
    GDIP_PROC(GdipDeletePath);
    GDIP_PROC(GdipCreateMatrix2);
    GDIP_PROC(GdipDeleteMatrix);
#undef GDIP_PROC
    GpPath *path;
    GpMatrix *matrix;
    GpFillMode fill;
    INT count;
    GpPointF points[8];
    BYTE types[8];
    /* Native GDI+ outlines the nonzero winding region and switches to
     * alternate fill. The optional transform applies to the result. */
    const GpPointF expected[8]={{12.25f,-.5f},{15.25f,-.5f},{15.25f,1},{20,1},
                              {20,8},{14,8},{14,3.5f},{12.25f,3.5f}};
    if (pGdipWindingModeOutline!=(void *)required(graphics,MAKEINTRESOURCEA(605)) ||
        pGdipWindingModeOutline(NULL,NULL,.2f)!=InvalidParameter ||
        pGdipCreatePath(FillModeWinding,&path)!=Ok ||
        pGdipWindingModeOutline(path,NULL,.2f)!=Ok ||
        pGdipGetPathFillMode(path,&fill)!=Ok || fill!=FillModeWinding ||
        pGdipAddPathRectangle(path,1.25f,2.5f,3,4)!=Ok ||
        pGdipAddPathRectangle(path,3,4,6,7)!=Ok ||
        pGdipCreateMatrix2(1,0,0,1,11,-3,&matrix)!=Ok ||
        pGdipWindingModeOutline(path,matrix,.2f)!=Ok ||
        pGdipGetPathFillMode(path,&fill)!=Ok || fill!=FillModeAlternate ||
        pGdipGetPointCount(path,&count)!=Ok || count!=8 ||
        pGdipGetPathPoints(path,points,count)!=Ok ||
        pGdipGetPathTypes(path,types,count)!=Ok) ExitProcess(906);
    for (INT i=0;i<count;i++)
        if (points[i].X!=expected[i].X || points[i].Y!=expected[i].Y ||
            types[i]!=(i==0 ? PathPointTypeStart : PathPointTypeLine |
                       (i==count-1 ? PathPointTypeCloseSubpath : 0))) ExitProcess(907);
    if (pGdipDeleteMatrix(matrix)!=Ok || pGdipDeletePath(path)!=Ok ||
        pGdipCreatePath(FillModeAlternate,&path)!=Ok ||
        pGdipAddPathRectangle(path,0,0,10,10)!=Ok ||
        pGdipAddPathRectangle(path,1,1,5,5)!=Ok ||
        pGdipAddPathRectangle(path,10,10,3,3)!=Ok ||
        pGdipWindingModeOutline(path,NULL,.2f)!=Ok ||
        pGdipGetPointCount(path,&count)!=Ok || count!=8 ||
        pGdipGetPathTypes(path,types,count)!=Ok || !(types[3]&PathPointTypeCloseSubpath) ||
        types[4]!=PathPointTypeStart || !(types[7]&PathPointTypeCloseSubpath) ||
        pGdipDeletePath(path)!=Ok) ExitProcess(908);
}

static void check_gdiplus_bitmap(void)
{
    HMODULE graphics = LoadLibraryW(L"gdiplus.dll");
    if (!graphics) ExitProcess(130);
    GpStatus (WINAPI *startup)(ULONG_PTR *, const GdiplusStartupInput *, GdiplusStartupOutput *) =
        (void *)required(graphics, MAKEINTRESOURCEA(609));
    void (WINAPI *shutdown)(ULONG_PTR) = (void *)required(graphics, MAKEINTRESOURCEA(608));
    GpStatus (WINAPI *typographic)(GpStringFormat **) =
        (void *)required(graphics, "GdipStringFormatGetGenericTypographic");
    GpStatus (WINAPI *format_flags)(GpStringFormat *, INT *) =
        (void *)required(graphics, "GdipGetStringFormatFlags");
    GdiplusStartupInput input = {.GdiplusVersion = 3, .SuppressBackgroundThread = TRUE};
    GdiplusStartupOutput notifications;
    ULONG_PTR token = 0, notification_token = 0;
    if (startup(&token, &input, &notifications) != UnsupportedGdiplusVersion) ExitProcess(143);
    input.GdiplusVersion = 1;
    if (startup(&token, &input, NULL) != InvalidParameter ||
        startup(&token, &input, &notifications) != Ok || !token ||
        !notifications.NotificationHook || !notifications.NotificationUnhook ||
        notifications.NotificationHook(NULL) != InvalidParameter ||
        notifications.NotificationHook(&notification_token) != Ok)
        ExitProcess(144);
    notifications.NotificationUnhook(notification_token);
    check_gdiplus_outline(graphics);
    check_gdiplus_images(graphics);
    GpStringFormat *format;
    INT flags;
    if (typographic(&format) != Ok || !format || format_flags(format, &flags) != Ok ||
        flags != (StringFormatFlagsNoFitBlackBox | StringFormatFlagsLineLimit | StringFormatFlagsNoClip))
        ExitProcess(145);
    void *(WINAPI *alloc)(SIZE_T) = (void *)required(graphics, MAKEINTRESOURCEA(34));
    void (WINAPI *release)(void *) = (void *)required(graphics, MAKEINTRESOURCEA(225));
    void *owned = alloc(128);
    HANDLE heap = GetProcessHeap();
    if (!owned || !HeapValidate(heap, 0, owned)) ExitProcess(131);
    release(owned);
    if (HeapValidate(heap, 0, owned)) ExitProcess(132);

    GpStatus (WINAPI *create)(INT, INT, INT, PixelFormat, BYTE *, GpBitmap **) =
        (void *)required(graphics, MAKEINTRESOURCEA(73));
    GpStatus (WINAPI *lock)(GpBitmap *, const GpRect *, UINT, PixelFormat, BitmapData *) =
        (void *)required(graphics, MAKEINTRESOURCEA(39));
    GpStatus (WINAPI *unlock)(GpBitmap *, BitmapData *) =
        (void *)required(graphics, MAKEINTRESOURCEA(42));
    GpStatus (WINAPI *resolution)(GpBitmap *, REAL, REAL) =
        (void *)required(graphics, MAKEINTRESOURCEA(41));
    GpStatus (WINAPI *clone)(GpImage *, GpImage **) = (void *)required(graphics, MAKEINTRESOURCEA(50));
    GpStatus (WINAPI *dispose)(GpImage *) = (void *)required(graphics, MAKEINTRESOURCEA(143));

    DWORD source[2] = {0x80ff0000, 0xff00ff00};
    GpBitmap *bitmap;
    if (create(2, 1, sizeof(source), PixelFormat32bppARGB, (BYTE *)source, &bitmap) != Ok ||
        !bitmap || resolution(bitmap, 120, 144) != Ok || resolution(bitmap, 0, 1) != InvalidParameter)
        ExitProcess(133);
    GpImage *copied;
    if (clone((GpImage *)bitmap, &copied) != Ok || !copied) ExitProcess(134);

    BitmapData data;
    if (lock(bitmap, NULL, ImageLockModeWrite, PixelFormat32bppARGB, &data) != Ok ||
        data.Scan0 != source || data.Width != 2 || data.Height != 1)
        ExitProcess(135);
    ((DWORD *)data.Scan0)[0] = 0xffabcdef;
    if (unlock(bitmap, &data) != Ok || source[0] != 0xffabcdef || dispose((GpImage *)bitmap) != Ok)
        ExitProcess(136);

    DWORD output[2] = {0, 0};
    data.Scan0 = output;
    data.Stride = sizeof(output);
    if (lock((GpBitmap *)copied, NULL, ImageLockModeRead | ImageLockModeUserInputBuf,
             PixelFormat32bppPARGB, &data) != Ok ||
        data.Scan0 != output || output[0] != 0x80800000 || output[1] != 0xff00ff00 ||
        unlock((GpBitmap *)copied, &data) != Ok)
        ExitProcess(137);
    const GpRect first = {0, 0, 1, 1};
    if (lock((GpBitmap *)copied, &first, ImageLockModeWrite, PixelFormat24bppRGB, &data) != Ok ||
        !data.Scan0 || data.Stride != 4)
        ExitProcess(138);
    BYTE *bgr = data.Scan0;
    bgr[0] = 0x54;
    bgr[1] = 0x76;
    bgr[2] = 0x98;
    if (unlock((GpBitmap *)copied, &data) != Ok ||
        lock((GpBitmap *)copied, NULL, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok ||
        ((DWORD *)data.Scan0)[0] != 0xff987654 || ((DWORD *)data.Scan0)[1] != 0xff00ff00 ||
        unlock((GpBitmap *)copied, &data) != Ok || dispose(copied) != Ok)
        ExitProcess(139);

    GpStatus (WINAPI *encoder_sizes)(UINT *,UINT *)=(void *)required(graphics,MAKEINTRESOURCEA(273));
    GpStatus (WINAPI *encoders)(UINT,UINT,ImageCodecInfo *)=(void *)required(graphics,MAKEINTRESOURCEA(272));
    GpStatus (WINAPI *save)(GpImage *,const WCHAR *,const CLSID *,const EncoderParameters *)=
        (void *)required(graphics,MAKEINTRESOURCEA(477));
    UINT count,bytes;
    ImageCodecInfo encoder;
    if (encoder_sizes(NULL,&bytes)!=InvalidParameter || encoder_sizes(&count,&bytes)!=Ok ||
        count!=1 || bytes!=sizeof(encoder) || encoders(count,bytes,&encoder)!=Ok ||
        encoder.Clsid.Data1!=0x557cf400 || encoder.SigPattern[0]!='B' || encoder.SigPattern[1]!='M' ||
        encoders(count,bytes-1,&encoder)!=GenericError) ExitProcess(146);
    DWORD image[4]={0x80ff0000,0xff00ff00,0xff0000ff,0xa0123456};
    if (create(2,2,8,PixelFormat32bppARGB,(BYTE *)image,&bitmap)!=Ok ||
        resolution(bitmap,120,144)!=Ok) ExitProcess(147);
    static const WCHAR file_path[]=L"C:\\Apps\\execute-bitmap-probe.bmp";
    CLSID missing={0};
    if (save((GpImage *)bitmap,file_path,&missing,NULL)!=UnknownImageFormat ||
        save((GpImage *)bitmap,file_path,&encoder.Clsid,NULL)!=Ok || dispose((GpImage *)bitmap)!=Ok)
        ExitProcess(148);
    HANDLE file=CreateFileW(file_path,GENERIC_READ,0,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    struct __attribute__((packed)) { BITMAPFILEHEADER file; BITMAPV4HEADER dib; DWORD sample[4]; } bmp;
    DWORD read;
    if (file==INVALID_HANDLE_VALUE || !ReadFile(file,&bmp,sizeof(bmp),&read,NULL) ||
        !CloseHandle(file) || read!=sizeof(bmp) || bmp.file.bfType!=0x4d42 || bmp.file.bfSize!=sizeof(bmp) ||
        bmp.file.bfOffBits!=FIELD_OFFSET(typeof(bmp),sample) || bmp.dib.bV4Width!=2 || bmp.dib.bV4Height!=2 ||
        bmp.dib.bV4AlphaMask!=0xff000000 || bmp.dib.bV4XPelsPerMeter!=4724 || bmp.dib.bV4YPelsPerMeter!=5669 ||
        bmp.sample[0]!=image[2] || bmp.sample[1]!=image[3] || bmp.sample[2]!=image[0] || bmp.sample[3]!=image[1])
        ExitProcess(149);
    /* Exercise a real GDI+ graphics surface. The caller retains its pixels
     * across DC selection, clipping, image alpha blending and worker text. */
#define GDIP_PROC(name) __typeof__(&name) p##name = (void *)required(graphics,#name)
    GDIP_PROC(GdipGetImageGraphicsContext);
    GDIP_PROC(GdipGetDC);
    GDIP_PROC(GdipReleaseDC);
    GDIP_PROC(GdipDeleteGraphics);
    GDIP_PROC(GdipDrawImageRectI);
    GDIP_PROC(GdipSetClipRectI);
    GDIP_PROC(GdipResetClip);
    GDIP_PROC(GdipCreateFontFamilyFromName);
    GDIP_PROC(GdipDeleteFontFamily);
    GDIP_PROC(GdipCreateFont);
    GDIP_PROC(GdipGetFontHeight);
    GDIP_PROC(GdipDeleteFont);
    GDIP_PROC(GdipCreateSolidFill);
    GDIP_PROC(GdipDeleteBrush);
    GDIP_PROC(GdipMeasureString);
    GDIP_PROC(GdipDrawString);
#undef GDIP_PROC
    static DWORD surface[96*48];
    for (UINT i=0;i<96*48;++i) surface[i]=0xff0000ff;
    GpGraphics *g;
    GpBitmap *src;
    HDC dc;
    DWORD red=0x80ff0000;
    if (create(96,48,96*4,PixelFormat32bppARGB,(BYTE *)surface,&bitmap)!=Ok ||
        create(1,1,4,PixelFormat32bppARGB,(BYTE *)&red,&src)!=Ok ||
        pGdipGetImageGraphicsContext((GpImage *)bitmap,&g)!=Ok ||
        pGdipGetDC(g,&dc)!=Ok || !dc || pGdipDeleteGraphics(g)!=ObjectBusy ||
        pGdipReleaseDC(g,dc)!=Ok || pGdipReleaseDC(g,dc)!=InvalidParameter)
        ExitProcess(901);
    if (pGdipSetClipRectI(g,1,1,2,2,CombineModeReplace)!=Ok ||
        pGdipDrawImageRectI(g,(GpImage *)src,0,0,4,4)!=Ok ||
        surface[0]!=0xff0000ff || surface[97]!=0xff80007f ||
        surface[194]!=0xff80007f || surface[195]!=0xff0000ff ||
        pGdipResetClip(g)!=Ok || dispose((GpImage *)src)!=Ok)
        ExitProcess(902);
    GpFontFamily *family;
    GpFont *font;
    GpSolidFill *fill;
    GpRectF rect={4,5,90,40}, measured;
    INT chars,lines;
    REAL font_height;
    if (pGdipCreateFontFamilyFromName(L"Arial",NULL,&family)!=Ok ||
        pGdipCreateFont(family,16,FontStyleRegular,UnitPixel,&font)!=Ok ||
        pGdipGetFontHeight(font,g,&font_height)!=Ok || !(font_height>0 && font_height<64) ||
        pGdipDeleteFontFamily(family)!=Ok ||
        pGdipCreateSolidFill(0xff00ff00,&fill)!=Ok ||
        pGdipMeasureString(g,L"Test",-1,font,&rect,NULL,&measured,&chars,&lines)!=Ok ||
        chars!=4 || lines!=1 || measured.Width<15 || measured.Width>90 || measured.Height<10 ||
        pGdipDrawString(g,L"Test!",4,font,&rect,NULL,(GpBrush *)fill)!=Ok)
        ExitProcess(903);
    UINT ink=0;
    for (UINT y=5;y<48;++y) for (UINT x=0;x<96;++x) {
        if (!(surface[y*96+x]&0xff00)) continue;
        if (x<4 || x>=94 || y>=45) ExitProcess(904);
        ++ink;
    }
    if (!ink || pGdipDeleteBrush((GpBrush *)fill)!=Ok || pGdipDeleteFont(font)!=Ok ||
        pGdipDeleteGraphics(g)!=Ok || dispose((GpImage *)bitmap)!=Ok)
        ExitProcess(905);
    shutdown(token);
}
