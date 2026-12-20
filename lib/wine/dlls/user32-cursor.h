/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* A private cursor has a small broker ID and immutable guest-owned DDB
 * planes. As for icons, GetIconInfo returns independent GDI bitmaps. */
#define CUSTOM_CURSOR_TAG UINT64_C(0x455900000000)
struct cursor_image {
    struct cursor_image *next;
    HRSRC resource;
    UINT id,width,height,x,y;
    BOOL mono;
    BYTE planes[];
};
static struct cursor_image *cursor_list;
static RTL_CRITICAL_SECTION cursor_lock={.LockCount=-1};

static HCURSOR cursor_handle(UINT shape)
{
    if (!shape) return NULL;
    return (HCURSOR)(UINT_PTR)((shape<=0xffff ? SYSTEM_CURSOR_TAG : CUSTOM_CURSOR_TAG)|shape);
}

static UINT cursor_shape(HCURSOR handle)
{
    UINT_PTR value=(UINT_PTR)handle;
    if ((value&~(UINT_PTR)UINT_MAX)==CUSTOM_CURSOR_TAG && (UINT)value>0xffff && (UINT)value!=UINT_MAX)
        return (UINT)value;
    return system_cursor_id(handle);
}

static struct cursor_image **find_cursor(UINT id)
{
    struct cursor_image **link=&cursor_list;
    while (*link && (*link)->id!=id) link=&(*link)->next;
    return link;
}

static SIZE_T cursor_stride(UINT width) { return ((SIZE_T)width+15)/16*2; }

static struct cursor_image *alloc_cursor(UINT width,UINT height,UINT x,UINT y,BOOL mono)
{
    if (!width || width>INT_MAX || !height || height>INT_MAX/2) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (x>=width || y>=height) return NULL;
    SIZE_T stride=cursor_stride(width);
    SIZE_T bytes=(stride+(mono ? stride : (SIZE_T)width*4))*height;
    struct cursor_image *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c)+bytes);
    if (!c) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    c->width=width;c->height=height;c->x=x;c->y=y;c->mono=mono;
    return c;
}

static HCURSOR find_shared_cursor_locked(HRSRC resource)
{
    if (resource)
        for (struct cursor_image *c=cursor_list;c;c=c->next)
            if (c->resource==resource) return cursor_handle(c->id);
    return NULL;
}

static HCURSOR share_cursor(HRSRC resource)
{
    EnterCriticalSection(&cursor_lock);
    HCURSOR handle=find_shared_cursor_locked(resource);
    LeaveCriticalSection(&cursor_lock);
    return handle;
}

static HCURSOR publish_cursor(struct cursor_image *c,HRSRC resource)
{
    UINT_PTR ptr=(UINT_PTR)c->planes;
    unsigned data[]={(UINT)ptr,ptr>>32,c->width,c->height,c->x,c->y,c->mono};
    c->id=GuiRequest(NULL,GUI_CURSOR_IMAGE,0,data);
    if (!c->id) { HeapFree(GetProcessHeap(),0,c); return NULL; }
    c->resource=resource;
    EnterCriticalSection(&cursor_lock);
    HCURSOR previous=find_shared_cursor_locked(resource);
    if (!previous) {
        c->next=cursor_list;
        cursor_list=c;
    }
    LeaveCriticalSection(&cursor_lock);
    if (!previous) return cursor_handle(c->id);
    GuiRequest(NULL,GUI_CURSOR_IMAGE,c->id,NULL);
    HeapFree(GetProcessHeap(),0,c);
    return previous;
}

static BOOL cursor_info(HCURSOR handle,ICONINFO *info)
{
    EnterCriticalSection(&cursor_lock);
    struct cursor_image *c=*find_cursor(cursor_shape(handle));
    if (!c) {
        LeaveCriticalSection(&cursor_lock);
        SetLastError(ERROR_INVALID_CURSOR_HANDLE);
        return FALSE;
    }
    ICONINFO out={FALSE,c->x,c->y};
    out.hbmMask=CreateBitmap(c->width,c->mono ? c->height*2 : c->height,1,1,c->planes);
    if (out.hbmMask && !c->mono) {
        out.hbmColor=CreateBitmap(c->width,c->height,1,32,c->planes+cursor_stride(c->width)*c->height);
        if (!out.hbmColor) { DeleteObject(out.hbmMask);out.hbmMask=NULL; }
    }
    LeaveCriticalSection(&cursor_lock);
    if (!out.hbmMask) return FALSE;
    *info=out;
    return TRUE;
}

HCURSOR WINAPI CreateCursor(HINSTANCE instance,INT x,INT y,INT width,INT height,
                            const void *and_plane,const void *xor_plane)
{
    if (!and_plane || !xor_plane) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    struct cursor_image *c=alloc_cursor(width,height,x,y,TRUE);
    if (!c) return NULL;
    SIZE_T stride=cursor_stride(width),size=stride*height;
    for (UINT i=0;i<2;i++) {
        const BYTE *src=i ? xor_plane : and_plane;
        BYTE *dest=c->planes+i*size;
        for (UINT row=0;row<(UINT)height;row++,dest+=stride,src+=stride) {
            format_copy(dest,src,width/8);
            if (width%8) dest[width/8]=src[width/8]&(0xff<<(8-width%8));
        }
    }
    return publish_cursor(c,NULL);
}

static BOOL destroy_cursor(UINT shape)
{
    EnterCriticalSection(&cursor_lock);
    struct cursor_image **link=find_cursor(shape),*c=*link;
    BOOL ok=FALSE;
    if (c) {
        if (c->resource) ok=TRUE;
        else if (GuiRequest(NULL,GUI_CURSOR_IMAGE,c->id,NULL)) {
            *link=c->next;
            HeapFree(GetProcessHeap(),0,c);
            ok=TRUE;
        }
    } else SetLastError(ERROR_INVALID_CURSOR_HANDLE);
    LeaveCriticalSection(&cursor_lock);
    return ok;
}

/* A monochrome ICONINFO packs both masks into one double-height bitmap.
 * DIB scanlines are DWORD aligned, while CreateBitmap and CreateCursor
 * consume word-aligned rows. Request top-down scans in either case. */
static HCURSOR cursor_from_bitmaps(const ICONINFO *info)
{
    BITMAP mask,color;
    if (!info->hbmMask || !GetObjectW(info->hbmMask,sizeof(mask),&mask) ||
        mask.bmBitsPixel!=1 || mask.bmWidth<1 || mask.bmHeight<1 ||
        (!info->hbmColor && (mask.bmHeight&1)) ||
        (info->hbmColor && (!GetObjectW(info->hbmColor,sizeof(color),&color) ||
         color.bmWidth!=mask.bmWidth || color.bmHeight!=mask.bmHeight))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    INT w=mask.bmWidth,rows=mask.bmHeight,h=info->hbmColor ? rows : rows/2;
    struct cursor_image *c=alloc_cursor(w,h,info->xHotspot,info->yHotspot,!info->hbmColor);
    if (!c) return NULL;
    SIZE_T stride=cursor_stride(w),padded=(stride+3)&~(SIZE_T)3;
    struct {BITMAPINFOHEADER header;RGBQUAD colors[2];} bw={
        .header={sizeof(BITMAPINFOHEADER),w,-rows,1,1,BI_RGB}
    };
    HDC dc=CreateCompatibleDC(NULL);
    BYTE *data=HeapAlloc(GetProcessHeap(),0,padded*rows);
    BOOL ok=dc && data && GetDIBits(dc,info->hbmMask,0,rows,data,(BITMAPINFO *)&bw,DIB_RGB_COLORS)==rows;
    if (ok) {
        for (INT i=0;i<rows;i++) format_copy(c->planes+i*stride,data+i*padded,stride);
        if (info->hbmColor) {
            BITMAPINFO rgb={.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB}};
            ok=GetDIBits(dc,info->hbmColor,0,h,c->planes+rows*stride,&rgb,DIB_RGB_COLORS)==h;
        }
    }
    if (dc) DeleteDC(dc);
    if (data) HeapFree(GetProcessHeap(),0,data);
    if (ok) return publish_cursor(c,NULL);
    HeapFree(GetProcessHeap(),0,c);
    return NULL;
}
