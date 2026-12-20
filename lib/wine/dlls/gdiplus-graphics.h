/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Guest HDCs and memory-backed Wine bitmaps. A null HRGN is an infinite clip. */
/* A region owns its source path or its GDI bands. Keep the path's fractional
 * coordinates until a device transform and a pixel grid are known. */
struct GpRegion { HRGN handle; GpPath *path; };

static const REAL mm_per_inch = 25.4, point_per_inch = 72.0;
static const REAL inch_per_mm = 1.0 / 25.4, inch_per_point = 1.0 / 72.0;
/* Wine's gdip_round uses floorf(x + 0.5). Avoid a CRT dependency and
 * bound conversions before accepting untrusted matrix coefficients. */
static INT matrix_round(REAL x)
{
    if (!(x==x)) return 0;
    if (x>=2147483648.0f) return INT_MAX;
    if (x<=-2147483648.0f) return INT_MIN;
    REAL y=x+0.5f;
    return (INT)y-(y<(INT)y);
}
/* Device sampling only passes coordinates within one pixel of a validated
 * ARGB bitmap. The largest row or column fits the signed byte layout. */
static INT gp_sample_floor(REAL x) { INT n=(INT)x; return n-(n>x); }
static INT gp_sample_ceil(REAL x) { return -gp_sample_floor(-x); }
#define SetRect(r,l,t,x,y) (*(r)=(RECT){l,t,x,y})
#include "wine-gdiplus-graphics.inc"

static GpMatrix gp_device_transform(const GpGraphics *g)
{
    const REAL *m=g->worldtrans.matrix;
    REAL sx=units_to_pixels(g->scale,g->unit,g->xres,g->printer_display);
    REAL sy=units_to_pixels(g->scale,g->unit,g->yres,g->printer_display);
    return (GpMatrix){{m[0]*sx,m[1]*sy,m[2]*sx,m[3]*sy,m[4]*sx,m[5]*sy}};
}

HPALETTE WINGDIPAPI GdipCreateHalftonePalette(void)
{
    return CreateHalftonePalette(NULL);
}
#undef SetRect

GpStatus WINGDIPAPI GdipCreateRegion(GpRegion **out)
{
    if (!out) return InvalidParameter;
    *out=calloc(1,sizeof(**out));
    return *out ? Ok : OutOfMemory;
}
GpStatus WINGDIPAPI GdipCreateRegionHrgn(HRGN handle,GpRegion **out)
{
    if (!handle || !out) return InvalidParameter;
    GpStatus status=GdipCreateRegion(out);
    if (status!=Ok) return status;
    HRGN copy=CreateRectRgn(0,0,0,0);
    if (!copy || CombineRgn(copy,handle,NULL,RGN_COPY)==ERROR) {
        if (copy) DeleteObject(copy);
        free(*out);
        *out=NULL;
        return InvalidParameter;
    }
    (*out)->handle=copy;
    return Ok;
}
GpStatus WINGDIPAPI GdipCreateRegionPath(GpPath *path,GpRegion **out)
{
    if (!path || !out) return InvalidParameter;
    GpStatus status=GdipCreateRegion(out);
    if (status!=Ok) return status;
    status=GdipClonePath(path,&(*out)->path);
    if (status!=Ok) { free(*out); *out=NULL; }
    return status;
}
static void clear_region(GpRegion *region)
{
    if (region->handle) DeleteObject(region->handle);
    if (region->path) GdipDeletePath(region->path);
    *region=(GpRegion){0};
}
GpStatus WINGDIPAPI GdipDeleteRegion(GpRegion *region)
{
    if (!region) return InvalidParameter;
    clear_region(region);
    free(region);
    return Ok;
}

GpStatus WINGDIPAPI GdipCloneRegion(GpRegion *region,GpRegion **out)
{
    if (!region || !out) return InvalidParameter;
    if (region->path) return GdipCreateRegionPath(region->path,out);
    return region->handle ? GdipCreateRegionHrgn(region->handle,out) : GdipCreateRegion(out);
}

GpStatus WINGDIPAPI GdipGetClip(GpGraphics *g,GpRegion *region)
{
    if (!g || !region) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    GpRegion *copy;
    GpStatus status=GdipCloneRegion(g->clip,&copy);
    if (status!=Ok) return status;
    clear_region(region);
    *region=*copy;
    free(copy);
    return Ok;
}

GpStatus WINGDIPAPI GdipGetRegionBounds(GpRegion *region,GpGraphics *g,GpRectF *bounds)
{
    if (!region || !g || !bounds) return InvalidParameter;
    if (region->path) return GdipGetPathWorldBounds(region->path,bounds,NULL,NULL);
    if (!region->handle) {
        *bounds=(GpRectF){-(1<<22),-(1<<22),1<<23,1<<23};
        return Ok;
    }
    RECT r;
    if (GetRgnBox(region->handle,&r)==ERROR) return GenericError;
    *bounds=(GpRectF){r.left,r.top,(REAL)r.right-r.left,(REAL)r.bottom-r.top};
    return Ok;
}

#include "wine-gdiplus-state.inc"

GpStatus WINGDIPAPI GdipResetClip(GpGraphics *g)
{
    if (!g) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    clear_region(g->clip);
    return Ok;
}

static GpStatus combine_clip(GpGraphics *g,HRGN source,CombineMode mode)
{
    HRGN old=g->clip->handle;
    if (mode==CombineModeReplace && !source) return GdipResetClip(g);
    if (mode==CombineModeIntersect && !source) return Ok;
    if (mode==CombineModeUnion && (!source || !old)) return GdipResetClip(g);
    if (!old && mode==CombineModeIntersect) mode=CombineModeReplace;
    if (mode!=CombineModeReplace && (!source || !old)) return NotImplemented;
    HRGN result=CreateRectRgn(0,0,0,0);
    if (!result) return OutOfMemory;
    static const int operations[]={RGN_COPY,RGN_AND,RGN_OR,RGN_XOR,RGN_DIFF,RGN_DIFF};
    BOOL reverse=mode==CombineModeReplace || mode==CombineModeComplement;
    if (CombineRgn(result,reverse?source:old,reverse?old:source,operations[mode])==ERROR) {
        DeleteObject(result);
        return GenericError;
    }
    g->clip->handle=result;
    if (old) DeleteObject(old);
    return Ok;
}
GpStatus WINGDIPAPI GdipSetClipRegion(GpGraphics *g,GpRegion *region,CombineMode mode)
{
    if (!g || !region || (unsigned)mode>CombineModeComplement) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    HRGN source;
    GpStatus status=GdipGetRegionHRgn(region,g,&source);
    if (status!=Ok) return status;
    status=combine_clip(g,source,mode);
    if (source) DeleteObject(source);
    return status;
}
GpStatus WINGDIPAPI GdipSetClipPath(GpGraphics *g,GpPath *path,CombineMode mode)
{
    GpRegion region={.path=path};
    return path ? GdipSetClipRegion(g,&region,mode) : InvalidParameter;
}
GpStatus WINGDIPAPI GdipSetClipRectI(GpGraphics *g,INT x,INT y,INT width,INT height,CombineMode mode)
{
    INT right,bottom;
    if (!g || __builtin_add_overflow(x,width,&right) || __builtin_add_overflow(y,height,&bottom))
        return InvalidParameter;
    GpRegion rect={.handle=CreateRectRgn(x,y,right,bottom)};
    if (!rect.handle) return OutOfMemory;
    GpStatus status=GdipSetClipRegion(g,&rect,mode);
    DeleteObject(rect.handle);
    return status;
}

GpStatus WINGDIPAPI GdipDeleteGraphics(GpGraphics *g)
{
    if (!g) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    GraphicsContainerItem *state,*next;
    LIST_FOR_EACH_ENTRY_SAFE(state,next,&g->containers,GraphicsContainerItem,entry) {
        list_remove(&state->entry);
        delete_container(state);
    }
    if (g->gdi_clip) DeleteObject(g->gdi_clip);
    if (g->temp_hdc) DeleteDC(g->temp_hdc);
    if (g->temp_hbitmap) DeleteObject(g->temp_hbitmap);
    GdipDeleteRegion(g->clip);
    free(g);
    return Ok;
}

static GpStatus bitmap_dc(GpGraphics *g,HDC *out)
{
    if (!g->image || g->image_type!=ImageTypeBitmap) return InvalidParameter;
    GpBitmap *b=(GpBitmap *)g->image;
    if (b->lockmode) return ObjectBusy;
    /* The temporary ARGB DIB needs a signed byte stride and a DWORD image
     * size, independently of the source bitmap's native pixel format. */
    if (b->width>INT_MAX/4 || (UINT64)b->width*b->height>MAXDWORD/4) return OutOfMemory;
    if (!g->temp_hdc) {
        BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),b->width,-b->height,1,32,BI_RGB}};
        HDC dc=CreateCompatibleDC(NULL);
        if (!dc) return OutOfMemory;
        void *pixels=NULL;
        HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,NULL,0);
        if (!dib || !pixels || !SelectObject(dc,dib)) {
            DeleteDC(dc);
            if (dib) DeleteObject(dib);
            return GenericError;
        }
        g->temp_hdc=dc;
        g->temp_hbitmap=dib;
        g->temp_hbitmap_width=b->width;
        g->temp_hbitmap_height=b->height;
        g->temp_bits=pixels;
    }
    if (b->width!=g->temp_hbitmap_width || b->height!=g->temp_hbitmap_height) return WrongState;
    GpStatus status=convert_pixels(b->width,b->height,b->width*4,g->temp_bits,PixelFormat32bppARGB,
        NULL,b->stride,b->bits,b->format,b->image.palette);
    if (status==Ok) *out=g->temp_hdc;
    return status;
}
GpStatus WINGDIPAPI GdipGetDC(GpGraphics *g,HDC *out)
{
    if (!g || !out) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    HDC dc=g->hdc;
    if (g->owndc) {
        dc=GetDC(g->hwnd);
        if (!dc) return OutOfMemory;
        g->temp_hdc=dc;
    } else if (!dc) {
        GpStatus status=bitmap_dc(g,&dc);
        if (status!=Ok) return status;
    }
    *out=dc;
    g->busy=TRUE;
    return Ok;
}
GpStatus WINGDIPAPI GdipReleaseDC(GpGraphics *g,HDC dc)
{
    if (!g || !dc || !g->busy || dc!=(g->hdc ? g->hdc : g->temp_hdc)) return InvalidParameter;
    g->busy=FALSE;
    if (g->owndc) {
        ReleaseDC(g->hwnd,dc);
        g->temp_hdc=NULL;
        return Ok;
    }
    if (g->hdc) return Ok;
    GpBitmap *b=(GpBitmap *)g->image;
    if (b->width!=g->temp_hbitmap_width || b->height!=g->temp_hbitmap_height) return WrongState;
    GdiFlush();
    return convert_pixels(b->width,b->height,b->stride,b->bits,b->format,b->image.palette,
        b->width*4,g->temp_bits,PixelFormat32bppARGB,NULL);
}

GpStatus WINGDIPAPI GdipCloneBrush(GpBrush *brush,GpBrush **out)
{
    if (!brush || !out) return InvalidParameter;
    *out=NULL;
    if (brush->bt==BrushTypeSolidColor)
        return GdipCreateSolidFill(((GpSolidFill *)brush)->color,(GpSolidFill **)out);
    return NotImplemented;
}
GpStatus WINGDIPAPI GdipDeleteBrush(GpBrush *brush)
{
    if (!brush) return InvalidParameter;
    if (brush->bt!=BrushTypeSolidColor) return NotImplemented;
    free(brush);
    return Ok;
}
