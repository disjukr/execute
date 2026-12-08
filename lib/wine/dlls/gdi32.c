#define _GDI32_
#include <windows.h>
#include <limits.h>
#include "wine/list.h"
#include "wine-gdi-types.h"

/* Wine's Unix mutex is recursive. Use the existing guest NTDLL lock so it
 * remains recursive across GDI_GetObjPtr / GDI_inc_ref_count. */
static RTL_CRITICAL_SECTION gdi_lock={.LockCount=-1};
__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
#define pthread_mutex_lock RtlEnterCriticalSection
#define pthread_mutex_unlock RtlLeaveCriticalSection
#define TRACE(...)
#define WARN(...)
#define ERR(...)
#define TRACE_ON(channel) 0
#define dump_gdi_objects() ((void)0)
#define assert(x) ((void)0)
#define RtlSetLastWin32Error(code) __writegsdword(0x68,(code)) /* AMD64 TEB.LastErrorValue */

static GDI_SHARED_MEMORY shared_handles;
static GDI_SHARED_MEMORY *const gdi_shared=&shared_handles;
static GDI_HANDLE_ENTRY *next_free,*next_unused=shared_handles.Handles+32;
static const struct gdi_obj_funcs dc_funcs,brush_funcs;

#define malloc(n) HeapAlloc(GetProcessHeap(),0,n)
#define calloc(c,n) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(c)*(n))
#define free(p) HeapFree(GetProcessHeap(),0,p)
#define alloc_dc_attr() calloc(1,sizeof(DC_ATTR))
#define free_dc_attr free
static void free_dc_ptr(DC *);
static BOOL NtGdiDeleteObjectApp(HGDIOBJ);

struct gdi_dc_funcs {
    HBRUSH (*pSelectBrush)(PHYSDEV,HBRUSH,const struct brush_pattern *);
    BOOL (*pCreateDC)(PHYSDEV *,void *,void *,void *);
};
static HBRUSH select_solid(PHYSDEV dev,HBRUSH brush,const struct brush_pattern *pattern)
{
    return pattern ? NULL : brush;
}
static BOOL attach_display(PHYSDEV *dev,void *a,void *b,void *c) { return TRUE; }
static const struct gdi_dc_funcs null_driver={.pSelectBrush=select_solid};
static const struct gdi_dc_funcs font_driver={.pCreateDC=attach_display};
#define GET_DC_PHYSDEV(dc,fn) ((dc)->physDev)
static BOOL store_brush_pattern(const LOGBRUSH *brush,struct brush_pattern *pattern)
{
    *pattern=(struct brush_pattern){0};
    return brush->lbStyle==BS_SOLID;
}
#define free_brush_pattern(pattern) ((void)0)
static HBRUSH white_brush;
HGDIOBJ WINAPI GetStockObject(int index) { return index==WHITE_BRUSH ? white_brush : NULL; }

typedef struct { RECT rect; int stride; struct { void *ptr; } bits; } dib_info;
typedef struct browser_device {
    struct gdi_physdev dev;
    dib_info dib;
    HBITMAP bitmap;
    HWND hwnd;
    HMENU menu;
    DWORD tid;
    struct browser_device *next;
} browser_device;
static browser_device *devices;

HDC DisplayWindowDC(HWND hwnd)
{
    HDC hdc=NULL;
    pthread_mutex_lock(&gdi_lock);
    for (browser_device *p=devices;p;p=p->next)
        if (p->hwnd==hwnd && p->tid==GetCurrentThreadId()) { hdc=p->dev.hdc; break; }
    pthread_mutex_unlock(&gdi_lock);
    return hdc;
}
#include "wine-functions.inc"

/* Wine's win32u region algorithms run in the same guest heap/handle table as
 * our brushes and DCs. No Windows host region or HGDIOBJ crosses this boundary. */
static void *region_memcpy(void *dst, const void *src, SIZE_T size)
{
    __movsb(dst, src, size);
    return dst;
}
static inline INT GDI_ROUND(double value)
{
    /* Wine rounds by floor(value + 0.5). Keep the DLL freestanding. */
    value += 0.5;
    if (!(value >= INT_MIN && value < (double)INT_MAX + 1)) return INT_MIN;
    INT rounded = (INT)value;
    return rounded - (rounded > value);
}
HRGN create_polypolygon_region(const POINT *, const INT *, INT, INT, const RECT *);
BOOL WINAPI NtGdiSetRectRgn(HRGN, INT, INT, INT, INT);
INT WINAPI NtGdiCombineRgn(HRGN, HRGN, HRGN, INT);
#define abs(n) ((n) < 0 ? -(n) : (n))
#define memcpy region_memcpy
#define realloc(p,n) HeapReAlloc(GetProcessHeap(),0,p,n)
#define NtGdiExtCreateRegion wine_ext_create_region
#include "wine-region.inc"
#undef NtGdiExtCreateRegion
#undef realloc
#undef memcpy
#undef abs

HRGN WINAPI NtGdiExtCreateRegion(const XFORM *xform, DWORD size, const RGNDATA *data)
{
    if (!data || size < sizeof(RGNDATAHEADER)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (data->rdh.nCount > (size - sizeof(RGNDATAHEADER)) / sizeof(RECT)) return NULL;
    return wine_ext_create_region(xform, size, data);
}
HRGN WINAPI CreateRectRgnIndirect(const RECT *rect)
{
    return NtGdiCreateRectRgn(rect->left, rect->top, rect->right, rect->bottom);
}
HRGN WINAPI CreateEllipticRgnIndirect(const RECT *rect)
{
    return NtGdiCreateEllipticRgn(rect->left, rect->top, rect->right, rect->bottom);
}
HRGN WINAPI CreatePolyPolygonRgn(const POINT *points, const INT *counts, INT count, INT mode)
{
    INT total = 0;
    if (!points || !counts || count <= 0) return NULL;
    for (INT i = 0; i < count; ++i) {
        if (counts[i] < 0 || counts[i] > INT_MAX - total) return NULL;
        total += counts[i];
    }
    /* Same Wine path used by the NtGdiPolyPolygonRgn case of NtGdiPolyPolyDraw. */
    return create_polypolygon_region(points, counts, count, mode, NULL);
}
HRGN WINAPI CreatePolygonRgn(const POINT *points, INT count, INT mode)
{
    return CreatePolyPolygonRgn(points, &count, 1, mode);
}

/* These DCs are MM_TEXT, left-to-right software surfaces. There is no
 * separate driver-side clip cache: each raster operation reads hClipRgn. */
static BOOL clip_rect_empty(const RECT *r)
{
    return r->left>=r->right || r->top>=r->bottom;
}
static void offset_dc_rect(RECT *r, int x, int y)
{
    r->left+=x; r->right+=x; r->top+=y; r->bottom+=y;
}
static HRGN get_dc_region(DC *dc) { return dc->hClipRgn; }
#define FIXME(...)
#define update_dc(dc) ((void)0)
#define update_dc_clipping(dc) ((void)0)
#define lp_to_dp(dc,points,count) ((void)0)
#define dp_to_lp(dc,points,count) ((void)0)
#define IsRectEmpty clip_rect_empty
#define OffsetRect offset_dc_rect
#define NtGdiGetDeviceCaps GetDeviceCaps
#define NtGdiExtSelectClipRgn wine_ext_select_clip_rgn
#include "wine-clipping.inc"
#undef NtGdiExtSelectClipRgn
#undef NtGdiGetDeviceCaps
#undef OffsetRect
#undef IsRectEmpty
#undef dp_to_lp
#undef lp_to_dp
#undef update_dc_clipping
#undef update_dc
#undef FIXME

INT WINAPI NtGdiExtSelectClipRgn(HDC hdc, HRGN region, INT mode)
{
    if (mode<RGN_AND || mode>RGN_COPY) return ERROR;
    if (region) {
        if (!GDI_GetObjPtr(region,NTGDI_OBJ_REGION)) return ERROR;
        GDI_ReleaseObj(region);
    }
    return wine_ext_select_clip_rgn(hdc,region,mode);
}
INT WINAPI SelectClipRgn(HDC hdc, HRGN region)
{
    return NtGdiExtSelectClipRgn(hdc,region,RGN_COPY);
}
INT WINAPI GetClipRgn(HDC hdc, HRGN region)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return -1;
    INT result=!dc->hClipRgn ? 0 : NtGdiCombineRgn(region,dc->hClipRgn,0,RGN_COPY) ? 1 : -1;
    release_dc_ptr(dc);
    return result;
}
BOOL WINAPI RectVisible(HDC hdc, const RECT *rect)
{
    if (!rect) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    RECT visible=*rect;
    order_rect(&visible);
    BOOL result=intersect_rect(&visible,&visible,&dc->device_rect);
    if (result && dc->hClipRgn) result=NtGdiRectInRegion(dc->hClipRgn,&visible);
    release_dc_ptr(dc);
    return result;
}

static BOOL NtGdiDeleteObjectApp(HGDIOBJ handle)
{
    pthread_mutex_lock(&gdi_lock);
    GDI_HANDLE_ENTRY *entry = handle_entry(handle);
    BOOL deleted;
    if (entry && entry_obj(entry)->funcs == &region_funcs) deleted = REGION_DeleteObject(handle);
    else {
        void *object = free_gdi_handle(handle);
        deleted = object != NULL;
        if (object) free(object);
    }
    pthread_mutex_unlock(&gdi_lock);
    return deleted;
}
static void free_dc_ptr(DC *dc)
{
    if (dc->hClipRgn) NtGdiDeleteObjectApp(dc->hClipRgn);
    GDI_dec_ref_count(dc->hBrush);
    if (dc->physDev!=&dc->nulldrv) {
        free(((browser_device *)dc->physDev)->dib.bits.ptr);
        free(dc->physDev);
    }
    free_gdi_handle(dc->hSelf);
    free_dc_attr(dc->attr);
    free(dc);
}
HDC DisplayDC(HWND hwnd,int width,int height,HMENU menu)
{
    if (width<=0 || height<=0 || width>4096 || height>4096) return NULL;
    pthread_mutex_lock(&gdi_lock);
    if (!white_brush) white_brush=CreateSolidBrush(RGB(255,255,255));
    pthread_mutex_unlock(&gdi_lock);
    DC *dc=alloc_dc_ptr(NTGDI_OBJ_DC);
    if (!dc) return NULL;
    browser_device *device=calloc(1,sizeof(*device));
    if (!device) { free_dc_ptr(dc); return NULL; }
    dc->attr->vis_rect=dc->device_rect=(RECT){0,0,width,height};
    device->dev=(struct gdi_physdev){&null_driver,dc->physDev,dc->hSelf};
    dc->physDev=&device->dev;
    device->dib.stride=width*4;
    device->dib.bits.ptr=calloc((SIZE_T)width*height,4);
    if(!device->dib.bits.ptr){free_dc_ptr(dc);return NULL;}
    device->hwnd=hwnd;
    device->menu=menu;
    device->tid=GetCurrentThreadId();
    pthread_mutex_lock(&gdi_lock);
    device->next=devices;
    devices=device;
    pthread_mutex_unlock(&gdi_lock);
    HDC handle=dc->hSelf;
    release_dc_ptr(dc);
    return handle;
}
BOOL DisplayResizeDC(HDC hdc,int width,int height)
{
    if(width<=0 || height<=0 || width>4096 || height>4096)return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if(!dc)return FALSE;
    browser_device *dev=(browser_device *)dc->physDev;
    void *pixels=calloc((SIZE_T)width*height,4);
    if(pixels) {
        free(dev->dib.bits.ptr);
        dev->dib.bits.ptr=pixels;
        dev->dib.stride=width*4;
        dc->attr->vis_rect=dc->device_rect=(RECT){0,0,width,height};
    }
    release_dc_ptr(dc);
    return pixels!=NULL;
}
HMENU DisplayFreeDC(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    HMENU menu=((browser_device *)dc->physDev)->menu;
    pthread_mutex_lock(&gdi_lock);
    browser_device **p=&devices;
    while (*p && &(*p)->dev!=dc->physDev) p=&(*p)->next;
    if (*p) *p=(*p)->next;
    pthread_mutex_unlock(&gdi_lock);
    free_dc_ptr(dc);
    return menu;
}
void *DisplayBits(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    void *bits=((browser_device *)dc->physDev)->dib.bits.ptr;
    release_dc_ptr(dc);
    return bits;
}

/* The caller owns the DC, and holds the region object while walking
 * Wine's ordered, disjoint rectangles. Null region = no application clip.
 * A real empty clip instead visits no rectangles. */
static BOOL next_clip_rect(const WINEREGION *clip, unsigned *index, const RECT *bounds, RECT *piece)
{
    if (!clip) {
        if ((*index)++ || clip_rect_empty(bounds)) return FALSE;
        *piece=*bounds;
        return TRUE;
    }
    while (*index<clip->numRects) {
        if (intersect_rect(piece,bounds,&clip->rects[(*index)++])) return TRUE;
    }
    return FALSE;
}

BOOL WINAPI PatBlt(HDC hdc,int x,int y,int w,int h,DWORD rop)
{
    if (rop!=PATCOPY || w<=0 || h<=0) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    RECT r={max(0,x),max(0,y),min((INT64)dc->device_rect.right,(INT64)x+w),
            min((INT64)dc->device_rect.bottom,(INT64)y+h)};
    BRUSHOBJ *brush=GDI_GetObjPtr(dc->hBrush,NTGDI_OBJ_BRUSH);
    if (brush) {
        DWORD color=brush->logbrush.lbColor;
        GDI_ReleaseObj(dc->hBrush);
        HRGN handle=dc->hClipRgn;
        WINEREGION *clip=handle ? GDI_GetObjPtr(handle,NTGDI_OBJ_REGION) : NULL;
        unsigned next=0;
        RECT piece;
        while ((!handle || clip) && next_clip_rect(clip,&next,&r,&piece))
            solid_rects_32(&((browser_device *)dc->physDev)->dib,1,&piece,0,0xff000000u|color);
        if (clip) GDI_ReleaseObj(handle);
    }
    release_dc_ptr(dc);
    return brush!=NULL;
}

/* Adapt Wine win32u/painting.c and dibdrv_PaintRgn to the compact MM_TEXT
 * window surface. Intersect the full region with Wine's application clip
 * before rasterizing, so holes remain holes and each pixel is visited once. */
static BOOL paint_region(DC *dc, HRGN handle, HBRUSH brush_handle, BOOL invert)
{
    if (dc->physDev==&dc->nulldrv) return FALSE;
    browser_device *device=(browser_device *)dc->physDev;
    /* This port does not redirect drawing to a selected memory-DC bitmap. */
    if (!device->hwnd || !device->dib.bits.ptr) return FALSE;

    DWORD and=0, xor=0;
    if (invert) {
        /* R2_NOT in the RGB channels; rasterized window pixels are opaque. */
        and=0x00ffffffu;
        xor=0xffffffffu;
    } else {
        BRUSHOBJ *brush=GDI_GetObjPtr(brush_handle,NTGDI_OBJ_BRUSH);
        if (!brush) return FALSE;
        BOOL solid=brush->logbrush.lbStyle==BS_SOLID;
        xor=0xff000000u|brush->logbrush.lbColor;
        GDI_ReleaseObj(brush_handle);
        if (!solid) return FALSE;
    }

    WINEREGION *region=GDI_GetObjPtr(handle,NTGDI_OBJ_REGION);
    if (!region) return FALSE;
    WINEREGION clipped;
    BOOL ok=TRUE, have_clipped=FALSE;
    HRGN clip_handle=dc->hClipRgn;
    if (clip_handle) {
        WINEREGION *clip=GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION);
        if (clip) {
            have_clipped=init_region(&clipped,1);
            ok=have_clipped && REGION_IntersectRegion(&clipped,region,clip);
            GDI_ReleaseObj(clip_handle);
        } else ok=FALSE;
    }
    if (ok) {
        const WINEREGION *visible=have_clipped ? &clipped : region;
        for (unsigned i=0;i<visible->numRects;i++) {
            RECT piece;
            if (intersect_rect(&piece,&visible->rects[i],&dc->device_rect))
                solid_rects_32(&device->dib,1,&piece,and,xor);
        }
    }
    if (have_clipped) destroy_region(&clipped);
    GDI_ReleaseObj(handle);
    return ok;
}

BOOL WINAPI NtGdiFillRgn(HDC hdc, HRGN region, HBRUSH brush)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,brush,FALSE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI PaintRgn(HDC hdc, HRGN region)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,dc->hBrush,FALSE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI NtGdiInvertRgn(HDC hdc, HRGN region)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=paint_region(dc,region,NULL,TRUE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI NtGdiFrameRgn(HDC hdc, HRGN region, HBRUSH brush, INT width, INT height)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    WINEREGION *source=GDI_GetObjPtr(region,NTGDI_OBJ_REGION);
    BOOL ok=FALSE;
    if (source) {
        /* REGION_FrameRgn shifts in both directions using signed LONGs.
         * Keep the source locked until both its extents check and the
         * original Wine operation complete. */
        INT64 x=width<0 ? -(INT64)width : width;
        INT64 y=height<0 ? -(INT64)height : height;
        RECT bounds=source->extents;
        if (x<=INT_MAX && y<=INT_MAX &&
            bounds.left-x>=LONG_MIN && bounds.right+x<=LONG_MAX &&
            bounds.top-y>=LONG_MIN && bounds.bottom+y<=LONG_MAX) {
            HRGN edge=NtGdiCreateRectRgn(0,0,0,0);
            if (edge) {
                if (REGION_FrameRgn(edge,region,width,height))
                    ok=paint_region(dc,edge,brush,FALSE);
                NtGdiDeleteObjectApp(edge);
            }
        }
        GDI_ReleaseObj(region);
    }
    release_dc_ptr(dc);
    return ok;
}

struct indexed_bitmap {
    struct gdi_obj_header header;
    LONG width,height;
    UINT stride;
    RGBQUAD colors[256];
    BYTE bits[];
};
static HBITMAP stock_bitmap;
HBITMAP WINAPI CreateDIBSection(HDC hdc,const BITMAPINFO *info,UINT usage,void **bits,HANDLE mapping,DWORD offset)
{
    const BITMAPINFOHEADER *h=&info->bmiHeader;
    if (!bits || mapping || offset || usage!=DIB_RGB_COLORS || h->biSize!=40 || h->biWidth<=0 ||
        h->biWidth>16384 || !h->biHeight || h->biHeight < -16384 || h->biHeight>16384 ||
        h->biPlanes!=1 || h->biBitCount!=8 || h->biCompression!=BI_RGB || h->biClrUsed>256) return NULL;
    UINT stride=(h->biWidth+3)&~3;
    struct indexed_bitmap *b=calloc(1,sizeof(*b)+stride*(h->biHeight<0?-h->biHeight:h->biHeight));
    if (!b) return NULL;
    b->width=h->biWidth;b->height=h->biHeight;b->stride=stride;
    for (unsigned i=0;i<(h->biClrUsed?h->biClrUsed:256);i++) b->colors[i]=info->bmiColors[i];
    HBITMAP obj=alloc_gdi_handle(&b->header,NTGDI_OBJ_BITMAP,NULL);
    if(!obj) {free(b);return NULL;}
    *bits=b->bits;return obj;
}
HDC WINAPI CreateCompatibleDC(HDC parent)
{
    HDC h=DisplayDC(NULL,1,1,NULL);
    if (!h) return NULL;
    if (!stock_bitmap) {
        struct indexed_bitmap *b=calloc(1,sizeof(*b)+4);
        if(b) {b->width=b->height=1;b->stride=4;stock_bitmap=alloc_gdi_handle(&b->header,NTGDI_OBJ_BITMAP,NULL);}
    }
    DC *dc=get_dc_ptr(h);
    ((browser_device *)dc->physDev)->bitmap=stock_bitmap;
    release_dc_ptr(dc);return h;
}
BOOL WINAPI DeleteDC(HDC h)
{
    DC *dc=get_dc_ptr(h); if(!dc) return FALSE;
    BOOL memory=((browser_device *)dc->physDev)->hwnd==NULL;
    release_dc_ptr(dc);
    if(memory) DisplayFreeDC(h);
    return memory;
}
BOOL WINAPI DeleteObject(HGDIOBJ obj) { return obj!=stock_bitmap && obj!=white_brush && NtGdiDeleteObjectApp(obj); }
HGDIOBJ WINAPI SelectObject(HDC h,HGDIOBJ obj)
{
    struct indexed_bitmap *bitmap=GDI_GetObjPtr(obj,NTGDI_OBJ_BITMAP);
    if(!bitmap) return NtGdiSelectBrush(h,obj);
    GDI_ReleaseObj(obj);
    DC *dc=get_dc_ptr(h);
    if(!dc)return NULL;
    browser_device *dev=(void *)dc->physDev;
    HBITMAP old=dev->bitmap;
    if (!dev->hwnd) dev->bitmap=obj;
    release_dc_ptr(dc);return old;
}
static HBITMAP selected(HDC h) {
    DC *dc=get_dc_ptr(h); if(!dc)return NULL;
    HBITMAP bmp=((browser_device *)dc->physDev)->bitmap;
    release_dc_ptr(dc);return bmp;
}
static UINT color_table(HDC h,UINT start,UINT count,RGBQUAD *colors,BOOL set) {
    HBITMAP obj=selected(h);
    struct indexed_bitmap *b=GDI_GetObjPtr(obj,NTGDI_OBJ_BITMAP);
    if(!b)return 0;
    count=start<256 ? min(count,256-start) : 0;
    for(UINT i=0;i<count;i++) if(set)b->colors[start+i]=colors[i];else colors[i]=b->colors[start+i];
    GDI_ReleaseObj(obj);return count;
}
UINT WINAPI SetDIBColorTable(HDC h,UINT start,UINT count,const RGBQUAD *colors) {return color_table(h,start,count,(RGBQUAD *)colors,TRUE);}
UINT WINAPI GetDIBColorTable(HDC h,UINT start,UINT count,RGBQUAD *colors) {return color_table(h,start,count,colors,FALSE);}
int WINAPI GetDeviceCaps(HDC h,int index) {
    switch(index){case RASTERCAPS:return RC_BITBLT|RC_DIBTODEV|RC_STRETCHBLT|RC_STRETCHDIB;
    case BITSPIXEL:return 32;case PLANES:return 1;case LOGPIXELSX:case LOGPIXELSY:return 96;default:return 0;}
}
struct indexed_copy { void *dst;const void *src;const DWORD *palette;int w,h,dst_stride,src_stride,sw,sh; };
void DisplayIndexed(const struct indexed_copy *);
BOOL WINAPI StretchBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,DWORD rop)
{
    if(rop!=SRCCOPY || w<=0 || h<=0 || sw<=0 || sh<=0) return FALSE;
    HBITMAP obj=selected(src);
    struct indexed_bitmap *b=GDI_GetObjPtr(obj,NTGDI_OBJ_BITMAP);
    if(!b) return FALSE;
    DC *dc=get_dc_ptr(dst);BOOL ok=FALSE;
    if(dc) {
        browser_device *dev=(void *)dc->physDev;
        if(dev->hwnd) {
            DWORD lut[256];
            for(UINT i=0;i<256;i++) lut[i]=0xff000000|RGB(b->colors[i].rgbRed,b->colors[i].rgbGreen,b->colors[i].rgbBlue);
            if (!dc->hClipRgn && x>=0 && y>=0 && sx>=0 && sy>=0 && sw<=16384 && sh<=16384 &&
                (INT64)x+w<=dc->device_rect.right && (INT64)y+h<=dc->device_rect.bottom &&
                (INT64)sx+sw<=b->width && (INT64)sy+sh<=(b->height<0?-b->height:b->height)) {
                int row=b->height<0?sy:b->height-1-sy;
                struct indexed_copy copy={(BYTE *)dev->dib.bits.ptr+y*dev->dib.stride+x*4,
                    b->bits+row*b->stride+sx,lut,w,h,dev->dib.stride,b->height<0?(int)b->stride:-(int)b->stride,sw,sh};
                DisplayIndexed(&copy);
            } else {
                RECT bounds={max(0,x),max(0,y),min((INT64)x+w,dc->device_rect.right),
                             min((INT64)y+h,dc->device_rect.bottom)}, piece;
                HRGN handle=dc->hClipRgn;
                WINEREGION *clip=handle ? GDI_GetObjPtr(handle,NTGDI_OBJ_REGION) : NULL;
                unsigned next=0;
                while ((!handle || clip) && next_clip_rect(clip,&next,&bounds,&piece))
                    for (int j=piece.top;j<piece.bottom;j++) {
                        INT64 row=sy+((INT64)j-y)*sh/h;
                        if (row<0 || row>=(b->height<0?-b->height:b->height)) continue;
                        BYTE *in=b->bits+(b->height<0?row:b->height-1-row)*b->stride;
                        DWORD *out=(DWORD *)((BYTE *)dev->dib.bits.ptr+j*dev->dib.stride);
                        for (int i=piece.left;i<piece.right;i++) {
                            INT64 col=sx+((INT64)i-x)*sw/w;
                            if (col>=0 && col<b->width) out[i]=lut[in[col]];
                        }
                    }
                if (clip) GDI_ReleaseObj(handle);
            }
            ok=TRUE;
        }
        release_dc_ptr(dc);
    }
    GDI_ReleaseObj(obj);return ok;
}
HMENU DisplayMenu(HDC h) {
    DC *dc=get_dc_ptr(h); if(!dc)return NULL;
    HMENU m=((browser_device *)dc->physDev)->menu; release_dc_ptr(dc);return m;
}
