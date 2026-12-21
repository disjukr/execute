/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Bitmaps and GDI+ graphics have independent lifetimes. Copy the DIB while
 * the resource is live and keep Wine's stride and pixel format conventions. */

/* The raster loaders currently decode the image eagerly. Windows reports a
 * single frame for an in-memory bitmap, even for a different dimension GUID.
 * A decoder-backed image would need a real frame switch. */
GpStatus WINGDIPAPI GdipImageGetFrameCount(GpImage *image,GDIPCONST GUID *dimension,UINT *count)
{
    if (!image || !count) return InvalidParameter;
    *count=image->frame_count;
    return Ok;
}

GpStatus WINGDIPAPI GdipImageSelectActiveFrame(GpImage *image,GDIPCONST GUID *dimension,UINT frame)
{
    if (!image || !dimension) return InvalidParameter;
    if (!image_lock(image)) return ObjectBusy;
    GpStatus status=image->current_frame==frame || (!image->decoder && image->frame_count==1) ?
        Ok : NotImplemented;
    image_unlock(image);
    return status;
}

/* Wine's cached PropertyItem array is followed by its packed values. Resize
 * it as one allocation so a failed replacement leaves all old data valid. */
static GpStatus update_property(GpImage *image,PROPID id,const PropertyItem *item)
{
    if (!image || (item && item->length && !item->value)) return InvalidParameter;
    if (image->type!=ImageTypeBitmap || ((GpBitmap *)image)->metadata_reader) return NotImplemented;
    if (!image_lock(image)) return ObjectBusy;
    GpBitmap *b=(GpBitmap *)image;
    UINT index=0;
    while (index<b->prop_count && b->prop_item[index].id!=id) index++;
    if (!item && index==b->prop_count) {
        image_unlock(image);
        return GenericError;
    }
    UINT count=b->prop_count;
    if (!item) count--;
    else if (index==count) count++;
    UINT64 bytes=(UINT64)count*sizeof(PropertyItem)+(item ? item->length : 0);
    for (UINT i=0;i<b->prop_count;i++)
        if (i!=index) bytes+=b->prop_item[i].length;
    /* GdipGetPropertySize has a UINT result on both architectures. */
    PropertyItem *next=bytes && bytes<=UINT_MAX ? malloc((SIZE_T)bytes) : NULL;
    if (bytes && !next) {
        image_unlock(image);
        return OutOfMemory;
    }
    BYTE *value=next ? (BYTE *)(next+count) : NULL;
    for (UINT i=0;i<count;i++) {
        UINT source=!item && i>=index ? i+1 : i;
        next[i]=item && i==index ? *item : b->prop_item[source];
        if (next[i].length) memcpy(value,next[i].value,next[i].length);
        next[i].value=value;
        value+=next[i].length;
    }
    free(b->prop_item);
    b->prop_item=next;
    b->prop_count=count;
    image_unlock(image);
    return Ok;
}

GpStatus WINGDIPAPI GdipSetPropertyItem(GpImage *image,GDIPCONST PropertyItem *item)
{
    return item ? update_property(image,item->id,item) : InvalidParameter;
}

GpStatus WINGDIPAPI GdipRemovePropertyItem(GpImage *image,PROPID id)
{
    return update_property(image,id,NULL);
}

static GpStatus gdip_load_dib(const void *data,SIZE_T size,SIZE_T offset,GpBitmap **out)
{
    if (!data || !out || size<sizeof(BITMAPINFOHEADER)) return InvalidParameter;
    BITMAPINFOHEADER h;
    memcpy(&h,data,sizeof(h));
    if (h.biSize<sizeof(h) || h.biSize>size || h.biWidth<=0 || h.biHeight==0 ||
        h.biHeight==INT_MIN || h.biPlanes!=1) return InvalidParameter;
    if (h.biCompression!=BI_RGB || (h.biBitCount!=24 && h.biBitCount!=32)) return NotImplemented;
    UINT width=h.biWidth,height=h.biHeight<0?-h.biHeight:h.biHeight;
    UINT64 stride=(((UINT64)width*h.biBitCount+31)/32)*4;
    UINT64 header=h.biSize+(UINT64)h.biClrUsed*sizeof(RGBQUAD);
    if (header>size) return InvalidParameter;
    if (!offset) offset=header;
    if (offset<header || offset>size || stride>(size-offset)/height) return InvalidParameter;
    GpStatus status=GdipCreateBitmapFromScan0(width,height,0,
        h.biBitCount==24?PixelFormat24bppRGB:PixelFormat32bppRGB,NULL,out);
    if (status!=Ok) return status;
    const BYTE *pixels=(const BYTE *)data+offset;
    for (UINT y=0;y<height;++y)
        memcpy((*out)->bits+(SIZE_T)y*(*out)->stride,pixels+(h.biHeight<0?y:height-1-y)*stride,stride);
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

/* Map the clipped device span back to source pixels. The source is packed
 * ARGB, including any image attribute adjustments. Stage one scanline so
 * offscreen or highly magnified destinations need no full-sized bitmap. */
static INT gp_image_edge(REAL value)
{
    /* A half-open rectangle covers the pixel whose centre is on its
     * leading edge. Round exact half pixels toward the smaller integer. */
    return value<=-2147483648.0f ? INT_MIN : -matrix_round(-value);
}

static GpStatus gp_draw_transformed(GpGraphics *g,HDC dc,GpMatrix device,
        double x,double y,double w,double h,BYTE *src,INT sw,INT sh,
        GpRectF crop,const GpImageAttributes *attrs)
{
    static const GpImageAttributes defaults={.wrap=WrapModeClamp};
    GpPointF corners[]={{x,y},{(REAL)x+w,y},{x,(REAL)y+h},{(REAL)x+w,(REAL)y+h}};
    RECT clip;
    INT kind=GetClipBox(dc,&clip);
    if (kind==ERROR) return GenericError;
    if (kind==NULLREGION) return Ok;
    if (GdipTransformMatrixPoints(&device,corners,4)!=Ok) return InvalidParameter;
    RECT bounds={INT_MAX,INT_MAX,INT_MIN,INT_MIN};
    for (int i=0;i<4;++i) {
        if (!__builtin_isfinite(corners[i].X) || !__builtin_isfinite(corners[i].Y)) return InvalidParameter;
        INT dx=gp_image_edge(corners[i].X),dy=gp_image_edge(corners[i].Y);
        bounds.left=min(bounds.left,dx);
        bounds.right=max(bounds.right,dx);
        bounds.top=min(bounds.top,dy);
        bounds.bottom=max(bounds.bottom,dy);
    }
    INT left=max(clip.left,bounds.left),right=min(clip.right,bounds.right);
    INT top=max(clip.top,bounds.top),bottom=min(clip.bottom,bounds.bottom);
    if (left>=right || top>=bottom) return Ok;
    if (GdipInvertMatrix(&device)!=Ok) return InvalidParameter;
    if ((INT64)right-left>INT_MAX/4) return OutOfMemory;
    INT width=right-left;
    ARGB *row=malloc(width*sizeof(*row));
    if (!row) return OutOfMemory;
    const REAL *m=device.matrix;
    const double rx=crop.Width/w,ry=crop.Height/h;
    const GpRect source={0,0,sw,sh};
    const double center=g->interpolation==InterpolationModeNearestNeighbor &&
        (g->pixeloffset==PixelOffsetModeHalf || g->pixeloffset==PixelOffsetModeHighQuality) ? 0 : 0.5;
    GpStatus status=Ok;
    for (INT j=top;j<bottom;++j) {
        double u=((left+0.5)*m[0]+(j+0.5)*m[2]+m[4]-x)*rx;
        double v=((left+0.5)*m[1]+(j+0.5)*m[3]+m[5]-y)*ry;
        for (INT i=0;i<width;++i,u+=m[0]*rx,v+=m[1]*ry) {
            if (u>=0 && u<crop.Width && v>=0 && v<crop.Height) {
                GpPointF point={(REAL)(crop.X+u-center),(REAL)(crop.Y+v-center)};
                row[i]=resample_bitmap_pixel(&source,src,sw,sh,&point,attrs ? attrs : &defaults,
                    g->interpolation,g->pixeloffset);
            } else row[i]=0;
        }
        if (!ExecuteDrawArgb(dc,left,j,width,1,(const BYTE *)row,width*4,width,1,gp_alpha_target(g))) {
            status=GenericError;
            break;
        }
    }
    free(row);
    return status;
}

static GpStatus gp_draw_image(GpGraphics *g,GpImage *image,double x,double y,double w,double h,
        double left,double top,double width,double height,GpUnit unit,
        GDIPCONST GpImageAttributes *attrs,DrawImageAbort callback,void *ctx)
{
    if (!g || !image) return InvalidParameter;
    if (g->busy || g->image==image) return ObjectBusy;
    if (image->type!=ImageTypeBitmap) return NotImplemented;
    if (unit<UnitWorld || unit>UnitMillimeter) return InvalidParameter;
    if (unit!=UnitPixel) {
        left=units_to_pixels(left,unit,image->xres,FALSE);
        width=units_to_pixels(width,unit,image->xres,FALSE);
        top=units_to_pixels(top,unit,image->yres,FALSE);
        height=units_to_pixels(height,unit,image->yres,FALSE);
    }
    if (!__builtin_isfinite(x) || !__builtin_isfinite(y) || !__builtin_isfinite(w) ||
        !__builtin_isfinite(h) || !__builtin_isfinite(left) || !__builtin_isfinite(top) ||
        !__builtin_isfinite(width) || !__builtin_isfinite(height)) return InvalidParameter;
    if (!w || !h || !width || !height) return Ok;
    GpBitmap *b=(GpBitmap *)image;
    if (width<0 || height<0 || left<0 || top<0 || left+width>b->width || top+height>b->height)
        return NotImplemented;
    /* Convert the smallest covering set of source pixels. Keep any
     * fractional offset for the inverse transform in the sampler. */
    INT sx=(INT)left,sy=(INT)top,right=(INT)(left+width),bottom=(INT)(top+height);
    INT sw=right+(right<left+width)-sx,sh=bottom+(bottom<top+height)-sy;
    if (!sw || !sh) return Ok;
    GpRectF crop={left-sx,top-sy,width,height};
    if (callback && callback(ctx)) return Aborted;
    if (!image_lock(image)) return ObjectBusy;
    HDC dc;
    GpStatus status;
    GpMatrix device=gp_device_transform(g);
    BOOL identity;
    GdipIsMatrixIdentity(&device,&identity);
    BOOL transform=!identity || w<0 || h<0 || x!=matrix_round(x) || y!=matrix_round(y) ||
        w!=matrix_round(w) || h!=matrix_round(h) || crop.X || crop.Y || width!=sw || height!=sh ||
        ((w!=sw || h!=sh) && g->interpolation==InterpolationModeNearestNeighbor);
    BOOL color=attrs && (attrs->colormatrices[ColorAdjustTypeBitmap].enabled ||
                         attrs->colormatrices[ColorAdjustTypeDefault].enabled);
    BYTE *pixels=NULL;
    BOOL opaque=b->format==PixelFormat24bppRGB || b->format==PixelFormat32bppRGB;
    if (color || (b->format!=PixelFormat32bppARGB && (transform || !opaque)) ||
        (transform && b->stride!=(INT64)sw*4)) {
        const INT bpp=PIXELFORMATBPP(b->format);
        if (bpp<8) { status=NotImplemented; goto done; }
        if (sw>INT_MAX/4/sh || !(pixels=malloc((SIZE_T)sw*sh*4))) {
            status=OutOfMemory;
            goto done;
        }
        status=convert_pixels(sw,sh,sw*4,pixels,PixelFormat32bppARGB,NULL,b->stride,
            b->bits+(INT_PTR)sy*b->stride+(INT_PTR)sx*(bpp/8),b->format,b->image.palette);
        if (status!=Ok) goto done;
        if (color) apply_color_matrix(attrs,pixels,sw,sh,sw*4,ColorAdjustTypeBitmap,PixelFormat32bppARGB);
    }
    status=gp_begin(g,&dc);
    if (status==Ok) {
        if (transform) {
            BYTE *src=pixels ? pixels : b->bits+(INT_PTR)sy*b->stride+sx*4;
            status=gp_draw_transformed(g,dc,device,x,y,w,h,src,sw,sh,crop,attrs);
            GpStatus release=gp_end(g,dc,status==Ok);
            if (status==Ok) status=release;
            goto done;
        }
        BOOL ok=FALSE;
        if (pixels)
            ok=ExecuteDrawArgb(dc,x,y,w,h,pixels,sw*4,sw,sh,gp_alpha_target(g));
        else if (opaque)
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
GpStatus WINGDIPAPI GdipDrawImageRectRectI(GpGraphics *g,GpImage *image,
        INT x,INT y,INT w,INT h,INT sx,INT sy,INT sw,INT sh,GpUnit unit,
        GDIPCONST GpImageAttributes *attrs,DrawImageAbort callback,void *ctx)
{
    return gp_draw_image(g,image,x,y,w,h,sx,sy,sw,sh,unit,attrs,callback,ctx);
}

GpStatus WINGDIPAPI GdipDrawImageRectRect(GpGraphics *g,GpImage *image,
        REAL x,REAL y,REAL w,REAL h,REAL sx,REAL sy,REAL sw,REAL sh,GpUnit unit,
        GDIPCONST GpImageAttributes *attrs,DrawImageAbort callback,void *ctx)
{
    return gp_draw_image(g,image,x,y,w,h,sx,sy,sw,sh,unit,attrs,callback,ctx);
}

GpStatus WINGDIPAPI GdipDrawImagePointRect(GpGraphics *g,GpImage *image,REAL x,REAL y,
        REAL sx,REAL sy,REAL width,REAL height,GpUnit unit)
{
    if (!g || !image || !(image->xres>0) || !(image->yres>0)) return InvalidParameter;
    REAL w=units_to_pixels(width,unit,image->xres,FALSE)*g->xres/image->xres;
    REAL h=units_to_pixels(height,unit,image->yres,FALSE)*g->yres/image->yres;
    return gp_draw_image(g,image,x,y,pixels_to_units(w,g->unit,g->xres,g->printer_display),
        pixels_to_units(h,g->unit,g->yres,g->printer_display),sx,sy,width,height,unit,NULL,NULL,NULL);
}

GpStatus WINGDIPAPI GdipDrawImagePointRectI(GpGraphics *g,GpImage *image,INT x,INT y,
        INT sx,INT sy,INT width,INT height,GpUnit unit)
{
    return GdipDrawImagePointRect(g,image,x,y,sx,sy,width,height,unit);
}
GpStatus WINGDIPAPI GdipDrawImageRect(GpGraphics *g,GpImage *image,REAL x,REAL y,REAL w,REAL h)
{
    if (!g || !image || image->type!=ImageTypeBitmap) return InvalidParameter;
    GpBitmap *b=(GpBitmap *)image;
    return gp_draw_image(g,image,x,y,w,h,0,0,b->width,b->height,UnitPixel,NULL,NULL,NULL);
}
GpStatus WINGDIPAPI GdipDrawImageRectI(GpGraphics *g,GpImage *image,INT x,INT y,INT w,INT h)
{
    if (!g || !image || image->type!=ImageTypeBitmap) return InvalidParameter;
    GpBitmap *b=(GpBitmap *)image;
    return GdipDrawImageRectRectI(g,image,x,y,w,h,0,0,b->width,b->height,UnitPixel,NULL,NULL,NULL);
}
