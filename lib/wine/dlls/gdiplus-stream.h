/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Keep IStream calls in the caller's ABI. Decode into the same owned GDI+
 * bitmap as Scan0 and release the encoded bytes before returning. */
static void gdip_png_properties(GpBitmap *bitmap,png_controlp png)
{
    /* libpng has already validated these chunks. Wine stores the resulting
     * rational values with the bitmap after the decoder goes away. */
    png_fixed_point gamma,c[8];
    if (png_get_gAMA_fixed(png->png_ptr,png->info_ptr,&gamma))
        png_read_gamma(&gamma,bitmap);
    if (png_get_cHRM_fixed(png->png_ptr,png->info_ptr,&c[0],&c[1],&c[2],&c[3],&c[4],&c[5],&c[6],&c[7])) {
        png_read_whitepoint(c,bitmap);
        png_read_chromaticity(c,bitmap);
    }
}

static GpStatus gdip_decode_image(const BYTE *bytes,SIZE_T size,GpImage **out)
{
    if (size>=sizeof(BITMAPFILEHEADER) && bytes[0]=='B' && bytes[1]=='M') {
        BITMAPFILEHEADER file;
        memcpy(&file,bytes,sizeof(file));
        if (file.bfOffBits<sizeof(file)) return InvalidParameter;
        GpStatus status=gdip_load_dib(bytes+sizeof(file),size-sizeof(file),
            file.bfOffBits-sizeof(file),(GpBitmap **)out);
        if (status==Ok) (*out)->format=ImageFormatBMP;
        return status;
    }
    if (size<8 || png_sig_cmp(bytes,0,8)) return UnknownImageFormat;
    png_image image={.version=PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_memory(&image,bytes,size)) return InvalidParameter;
    image.format=PNG_FORMAT_BGRA;
    GpBitmap *bitmap=NULL;
    GpStatus status=OutOfMemory;
    if (image.width<=INT_MAX && image.height<=INT_MAX)
        status=GdipCreateBitmapFromScan0(image.width,image.height,0,PixelFormat32bppARGB,NULL,&bitmap);
    if (status==Ok) {
        gdip_png_properties(bitmap,image.opaque);
        if (png_image_finish_read(&image,NULL,bitmap->bits,bitmap->stride,NULL)) {
            bitmap->image.format=ImageFormatPNG;
            *out=&bitmap->image;
        } else {
            GdipDisposeImage(&bitmap->image);
            status=InvalidParameter;
        }
    }
    png_image_free(&image);
    return status;
}

static GpStatus gdip_read_image(IStream *stream,HANDLE file,ULONGLONG length,GpImage **out)
{
    if (!length) return UnknownImageFormat;
    if (length>SIZE_MAX) return OutOfMemory;
    BYTE *buffer=gdip_alloc((SIZE_T)length);
    if (!buffer) return OutOfMemory;
    SIZE_T pos=0;
    while (pos<length) {
        /* ReadFile and IStream::Read use a per-call ULONG even on Win64. */
        ULONG read=0,request=length-pos>MAXDWORD ? MAXDWORD : (ULONG)(length-pos);
        if (stream) {
            if (FAILED(stream->lpVtbl->Read(stream,buffer+pos,request,&read))) break;
        } else if (!ReadFile(file,buffer+pos,request,&read,NULL)) break;
        if (!read || read>request) break;
        pos+=read;
    }
    GpStatus status=pos==length ? gdip_decode_image(buffer,pos,out) : GenericError;
    gdip_free(buffer);
    return status;
}

GpStatus WINGDIPAPI GdipLoadImageFromStream(IStream *stream,GpImage **out)
{
    if (!out || !stream) return InvalidParameter;
    *out=NULL;
    LARGE_INTEGER zero={0};
    ULARGE_INTEGER length;
    if (FAILED(stream->lpVtbl->Seek(stream,zero,STREAM_SEEK_END,&length))) {
        STATSTG stat;
        if (FAILED(stream->lpVtbl->Stat(stream,&stat,STATFLAG_NONAME))) return GenericError;
        length=stat.cbSize;
    }
    if (FAILED(stream->lpVtbl->Seek(stream,zero,STREAM_SEEK_SET,NULL))) return GenericError;
    return gdip_read_image(stream,NULL,length.QuadPart,out);
}

GpStatus WINGDIPAPI GdipLoadImageFromFile(GDIPCONST WCHAR *filename,GpImage **out)
{
    if (!filename || !out) return InvalidParameter;
    *out=NULL;
    HANDLE file=CreateFileW(filename,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return GetLastError()==ERROR_ACCESS_DENIED ? AccessDenied : FileNotFound;
    LARGE_INTEGER length;
    GpStatus status=GetFileSizeEx(file,&length) ? gdip_read_image(NULL,file,length.QuadPart,out) : GenericError;
    CloseHandle(file);
    return status;
}

GpStatus WINGDIPAPI GdipCreateBitmapFromFile(GDIPCONST WCHAR *filename,GpBitmap **out)
{
    return GdipLoadImageFromFile(filename,(GpImage **)out);
}
#include "wine-gdiplus-decode.inc"
