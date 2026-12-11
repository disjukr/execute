/* Metadata from Wine gdiplus/image.c's BMP codec entry. The compact backend
 * exposes the encoder and writes the WIC bmpencode.c 32-bpp BGRA/V4 format. */
static const BYTE bmp_sig_pattern[]={0x42,0x4d}, bmp_sig_mask[]={0xff,0xff};
enum { BMP_LCS_DEVICE_RGB=1 }; /* Wine wingdi.h LCS_DEVICE_RGB. */
static const ImageCodecInfo bmp_encoder={
    .Clsid={0x557cf400,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}},
    .FormatID={0xb96b3cab,0x0728,0x11d3,{0x9d,0x7b,0,0,0xf8,0x1e,0xf3,0x2e}},
    .CodecName=L"Built-in BMP", .FormatDescription=L"BMP", .FilenameExtension=L"*.BMP;*.DIB;*.RLE",
    .MimeType=L"image/bmp", .Flags=ImageCodecFlagsEncoder|ImageCodecFlagsSupportBitmap|ImageCodecFlagsBuiltin,
    .Version=1, .SigCount=1, .SigSize=2, .SigPattern=bmp_sig_pattern, .SigMask=bmp_sig_mask
};

GpStatus WINGDIPAPI GdipGetImageEncodersSize(UINT *count,UINT *size)
{
    if (!count || !size) return InvalidParameter;
    *count=1;
    *size=sizeof(bmp_encoder);
    return Ok;
}

GpStatus WINGDIPAPI GdipGetImageEncoders(UINT count,UINT size,ImageCodecInfo *encoders)
{
    if (!encoders || count!=1 || size!=sizeof(bmp_encoder)) return GenericError;
    *encoders=bmp_encoder;
    return Ok;
}

static BOOL bmp_last_write(HANDLE file,const void *data,DWORD size)
{
    DWORD written;
    return WriteFile(file,data,size,&written,NULL) && written==size;
}

static LONG bmp_pixels_per_meter(REAL resolution)
{
    /* Wine's WIC rounding, with range checking before integer conversion. */
    const double scaled=(resolution+0.0127)/0.0254;
    return scaled>=0 && scaled<=LONG_MAX ? (LONG)scaled : 0;
}

GpStatus WINGDIPAPI GdipSaveImageToFile(GpImage *image,const WCHAR *filename,
    const CLSID *encoder,const EncoderParameters *params)
{
    if (!image || !filename || !encoder) return InvalidParameter;
    for (UINT i=0;i<sizeof(*encoder);i++)
        if (((const BYTE *)encoder)[i]!=((const BYTE *)&bmp_encoder.Clsid)[i]) return UnknownImageFormat;
    if (image->type!=ImageTypeBitmap || (params && params->Count)) return NotImplemented;
    GpBitmap *bitmap=(GpBitmap *)image;
    GpRect rect={0,0,bitmap->width,bitmap->height};
    const UINT64 bytes=(UINT64)bitmap->width*4*bitmap->height;
    if (bitmap->width<=0 || bitmap->height<=0 || bytes>UINT32_MAX-sizeof(BITMAPFILEHEADER)-sizeof(BITMAPV4HEADER))
        return InvalidParameter;

    BitmapData pixels;
    GpStatus status=GdipBitmapLockBits(bitmap,&rect,ImageLockModeRead,PixelFormat32bppARGB,&pixels);
    if (status!=Ok) return status;
    BITMAPV4HEADER info={.bV4Size=sizeof(info),.bV4Width=bitmap->width,.bV4Height=bitmap->height,
        .bV4Planes=1,.bV4BitCount=32,.bV4V4Compression=BI_BITFIELDS,.bV4SizeImage=(DWORD)bytes,
        .bV4XPelsPerMeter=bmp_pixels_per_meter(image->xres),.bV4YPelsPerMeter=bmp_pixels_per_meter(image->yres),
        .bV4RedMask=0x00ff0000,.bV4GreenMask=0x0000ff00,.bV4BlueMask=0x000000ff,
        .bV4AlphaMask=0xff000000,.bV4CSType=BMP_LCS_DEVICE_RGB};
    BITMAPFILEHEADER file_info={.bfType=0x4d42,.bfOffBits=sizeof(file_info)+sizeof(info),
        .bfSize=sizeof(file_info)+sizeof(info)+(DWORD)bytes};
    HANDLE file=CreateFileW(filename,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) status=Win32Error;
    else {
        if (!bmp_last_write(file,&file_info,sizeof(file_info)) || !bmp_last_write(file,&info,sizeof(info)))
            status=Win32Error;
        for (INT y=bitmap->height-1;status==Ok && y>=0;y--)
            if (!bmp_last_write(file,(const BYTE *)pixels.Scan0+(INT_PTR)y*pixels.Stride,bitmap->width*4))
                status=Win32Error;
        if (!CloseHandle(file) && status==Ok) status=Win32Error;
    }
    GpStatus unlock=GdipBitmapUnlockBits(bitmap,&pixels);
    return status==Ok ? unlock : status;
}
