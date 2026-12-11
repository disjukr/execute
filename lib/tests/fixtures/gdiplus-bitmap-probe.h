#include <gdiplus.h>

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
    shutdown(token);
}
