/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Bitmaps and GDI+ graphics have independent lifetimes. Copy the DIB while
 * the resource is live and keep Wine's stride and pixel format conventions. */
static GpStatus gdip_load_dib(const void *data,SIZE_T size,SIZE_T offset,GpBitmap **out)
{
    if (!data || !out || size<sizeof(BITMAPINFOHEADER)) return InvalidParameter;
    BITMAPINFOHEADER h;
    memcpy(&h,data,sizeof(h));
    if (h.biSize<sizeof(h) || h.biSize>size || h.biWidth<=0 || h.biHeight==0 ||
        h.biHeight==INT_MIN || h.biPlanes!=1) return InvalidParameter;
    if (h.biCompression!=BI_RGB || (h.biBitCount!=24 && h.biBitCount!=32)) return NotImplemented;
    UINT width=h.biWidth,height=h.biHeight<0?-h.biHeight:h.biHeight;
    if ((UINT64)width*height>16777216 || width>16384 || height>16384) return OutOfMemory;
    UINT stride=((width*h.biBitCount+31)/32)*4;
    SIZE_T header=h.biSize+(SIZE_T)h.biClrUsed*sizeof(RGBQUAD);
    if (!offset) offset=header;
    if (offset<header || offset>size || stride*height>size-offset) return InvalidParameter;
    GpStatus status=GdipCreateBitmapFromScan0(width,height,0,
        h.biBitCount==24?PixelFormat24bppRGB:PixelFormat32bppRGB,NULL,out);
    if (status!=Ok) return status;
    const BYTE *pixels=(const BYTE *)data+offset;
    for (UINT y=0;y<height;++y)
        memcpy((*out)->bits+y*(*out)->stride,pixels+(h.biHeight<0?y:height-1-y)*stride,stride);
    return Ok;
}

GpStatus WINGDIPAPI GdipCreateBitmapFromResource(HINSTANCE module,GDIPCONST WCHAR *name,GpBitmap **out)
{
    if (!name || !out) return InvalidParameter;
    *out=NULL;
    HRSRC resource=FindResourceW(module,name,MAKEINTRESOURCEW(2));
    if (!resource) return InvalidParameter;
    return gdip_load_dib(LockResource(LoadResource(module,resource)),SizeofResource(module,resource),0,out);
}

/* The application clip belongs to GDI+, with device clipping still applied by
 * the DC. Save only during drawing and restore before returning the HDC. */
static GpStatus gp_begin(GpGraphics *g,HDC *out)
{
    GpStatus status=GdipGetDC(g,out);
    if (status!=Ok) return status;
    if (!SaveDC(*out)) {
        GdipReleaseDC(g,*out);
        return GenericError;
    }
    if (g->clip->handle && ExtSelectClipRgn(*out,g->clip->handle,RGN_AND)==ERROR) {
        RestoreDC(*out,-1);
        GdipReleaseDC(g,*out);
        return GenericError;
    }
    return Ok;
}
static GpStatus gp_end(GpGraphics *g,HDC dc,BOOL success)
{
    BOOL restored=RestoreDC(dc,-1);
    GpStatus status=GdipReleaseDC(g,dc);
    if (status!=Ok) return status;
    return restored && success ? Ok : GenericError;
}
BOOL WINAPI ExecuteDrawArgb(HDC,INT,INT,INT,INT,const BYTE *,INT,INT,INT,BOOL);
static BOOL gp_alpha_target(const GpGraphics *g)
{
    return g->image && g->image_type==ImageTypeBitmap &&
        (((GpBitmap *)g->image)->format&PixelFormatAlpha);
}
static BOOL gp_draw_opaque(HDC dc,INT x,INT y,INT w,INT h,const GpBitmap *bitmap,INT sx,INT sy,INT sw,INT sh)
{
    INT bpp=PIXELFORMATBPP(bitmap->format);
    if (bitmap->stride!=(INT)(((INT64)bitmap->width*bpp+31)/32)*4) return FALSE;
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),bitmap->width,-bitmap->height,1,bpp,BI_RGB}};
    INT source_y=(!sx && !sy && w==sw && h==sh) ? 0 : bitmap->height-sy-sh;
    /* StretchDIBits uses the bottom of the source image as the origin for
     * scaled transfers. A top-down full-image transfer has a zero origin. */
    int result=StretchDIBits(dc,x,y,w,h,sx,source_y,sw,sh,bitmap->bits,&info,DIB_RGB_COLORS,SRCCOPY);
    return result!=0 && result!=GDI_ERROR;
}

GpStatus WINGDIPAPI GdipDrawImageRectRectI(GpGraphics *g,GpImage *image,
        INT x,INT y,INT w,INT h,INT sx,INT sy,INT sw,INT sh,GpUnit unit,
        GDIPCONST GpImageAttributes *attrs,DrawImageAbort callback,void *ctx)
{
    if (!g || !image) return InvalidParameter;
    if (g->busy || g->image==image) return ObjectBusy;
    if (image->type!=ImageTypeBitmap || unit!=UnitPixel) return NotImplemented;
    if (!w || !h || !sw || !sh) return Ok;
    GpBitmap *b=(GpBitmap *)image;
    if (w<0 || h<0 || sw<0 || sh<0 || sx<0 || sy<0 || sx>b->width-sw || sy>b->height-sh)
        return NotImplemented;
    if (callback && callback(ctx)) return Aborted;
    if (!image_lock(image)) return ObjectBusy;
    HDC dc;
    GpStatus status;
    BYTE *pixels=NULL;
    if (attrs && (attrs->colormatrices[ColorAdjustTypeBitmap].enabled ||
                  attrs->colormatrices[ColorAdjustTypeDefault].enabled)) {
        const INT bpp=PIXELFORMATBPP(b->format);
        if (bpp<8) { status=NotImplemented; goto done; }
        if (sw>INT_MAX/4/sh || !(pixels=malloc((SIZE_T)sw*sh*4))) {
            status=OutOfMemory;
            goto done;
        }
        status=convert_pixels(sw,sh,sw*4,pixels,PixelFormat32bppARGB,NULL,b->stride,
            b->bits+(INT_PTR)sy*b->stride+(INT_PTR)sx*(bpp/8),b->format,b->image.palette);
        if (status!=Ok) goto done;
        apply_color_matrix(attrs,pixels,sw,sh,sw*4,ColorAdjustTypeBitmap,PixelFormat32bppARGB);
    }
    status=gp_begin(g,&dc);
    if (status==Ok) {
        BOOL ok=FALSE;
        if (pixels)
            ok=ExecuteDrawArgb(dc,x,y,w,h,pixels,sw*4,sw,sh,gp_alpha_target(g));
        else if (b->format==PixelFormat24bppRGB || b->format==PixelFormat32bppRGB)
            ok=gp_draw_opaque(dc,x,y,w,h,b,sx,sy,sw,sh);
        else if (b->format==PixelFormat32bppARGB)
            ok=ExecuteDrawArgb(dc,x,y,w,h,b->bits+(INT_PTR)sy*b->stride+sx*4,b->stride,sw,sh,gp_alpha_target(g));
        status=gp_end(g,dc,ok);
    }
done:
    free(pixels);
    image_unlock(image);
    return status;
}
GpStatus WINGDIPAPI GdipDrawImagePointRectI(GpGraphics *g,GpImage *image,INT x,INT y,
        INT sx,INT sy,INT width,INT height,GpUnit unit)
{
    return GdipDrawImageRectRectI(g,image,x,y,width,height,sx,sy,width,height,unit,NULL,NULL,NULL);
}
GpStatus WINGDIPAPI GdipDrawImageRectI(GpGraphics *g,GpImage *image,INT x,INT y,INT w,INT h)
{
    if (!g || !image || image->type!=ImageTypeBitmap) return InvalidParameter;
    GpBitmap *b=(GpBitmap *)image;
    return GdipDrawImageRectRectI(g,image,x,y,w,h,0,0,b->width,b->height,UnitPixel,NULL,NULL,NULL);
}
