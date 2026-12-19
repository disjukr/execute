/* Wine's win32u/path.c holds device points and flattens Beziers. The compact
 * raster DC keeps the open path in DC.path instead of pushing a PHYSDEV
 * (the browser device is also the owner of the selected bitmap and face). */
POINT *GDI_Bezier(const POINT *, INT, INT *);
static void move_path_flags(BYTE *to, const BYTE *from, SIZE_T n)
{
    /* A grown array moves the flag bytes towards higher addresses. */
    while (n) { --n; to[n]=from[n]; }
}
#define memmove(dst,src,n) move_path_flags((BYTE *)(dst),(const BYTE *)(src),n)
#define memcpy region_memcpy
#define memset gdi_memset
#define realloc(p,n) HeapReAlloc(GetProcessHeap(),0,p,n)
#include "wine-gdi-path.inc"
#undef realloc
#undef memset
#undef memcpy
#undef memmove

static void discard_path(DC *dc)
{
    if (dc->path) free_gdi_path(dc->path);
    dc->path=NULL;
    dc->path_open=FALSE;
}

BOOL WINAPI BeginPath(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    if (!dc->path_open) {
        discard_path(dc);
        dc->path=alloc_gdi_path(0);
        if (dc->path && map_point(dc,dc->attr->cur_pos,&dc->path->pos,FALSE)) dc->path_open=TRUE;
        else discard_path(dc);
    }
    BOOL ok=dc->path_open;
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI EndPath(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=dc->path_open;
    dc->path_open=FALSE;
    if (!ok) RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
    release_dc_ptr(dc);
    return ok;
}
BOOL WINAPI AbortPath(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    discard_path(dc);
    release_dc_ptr(dc);
    return TRUE;
}
BOOL WINAPI CloseFigure(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=dc->path_open;
    if (!ok) RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
    else if (dc->path->count) close_figure(dc->path);
    release_dc_ptr(dc);
    return ok;
}

static BOOL record_path(DC *dc,const POINT *pts,DWORD count,BYTE type,BOOL from_position)
{
    struct gdi_path *path=dc->path;
    int old=path->count;
    BOOL new_stroke=path->newStroke;
    if (count>INT_MAX-old-1 || !PATH_ReserveEntries(path,old+count+1)) return FALSE;
    if (from_position && !start_new_stroke(path)) return FALSE;
    int start=path->count;
    for (DWORD i=0;i<count;i++) {
        POINT p;
        if (!map_point(dc,pts[i],&p,FALSE) || !PATH_AddEntry(path,&p,type)) {
            path->count=old;
            path->newStroke=new_stroke;
            return FALSE;
        }
    }
    if (from_position) {
        update_current_pos(path);
        dc->attr->cur_pos=pts[count-1];
    } else path->flags[start]=PT_MOVETO;
    return TRUE;
}

INT WINAPI GetPath(HDC hdc,POINT *points,BYTE *types,INT capacity)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return -1;
    struct gdi_path *path=dc->path;
    INT count=-1;
    if (!path || dc->path_open) RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
    else if (!capacity) count=path->count;
    else if (capacity<path->count || !points || !types) RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
    else {
        count=path->count;
        for (INT i=0;i<count;i++) {
            if (!map_point(dc,path->points[i],points+i,TRUE)) {
                RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
                count=-1;
                break;
            }
            types[i]=path->flags[i];
        }
    }
    release_dc_ptr(dc);
    return count;
}

static struct gdi_path *flatten_dc_path(DC *dc)
{
    if (dc->path && !dc->path_open) return PATH_FlattenPath(dc->path);
    RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
    return NULL;
}
BOOL WINAPI FlattenPath(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    struct gdi_path *path=flatten_dc_path(dc);
    if (path) { discard_path(dc); dc->path=path; }
    release_dc_ptr(dc);
    return path!=NULL;
}
HRGN WINAPI PathToRegion(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    struct gdi_path *path=flatten_dc_path(dc);
    HRGN region=NULL;
    if (path) {
        region=path_to_region(path,dc->attr->poly_fill_mode);
        free_gdi_path(path);
        discard_path(dc);
    }
    release_dc_ptr(dc);
    return region;
}
BOOL WINAPI SelectClipPath(HDC hdc,INT mode)
{
    HRGN region=PathToRegion(hdc);
    if (!region) return FALSE;
    INT result=NtGdiExtSelectClipRgn(hdc,region,mode);
    NtGdiDeleteObjectApp(region);
    return result!=ERROR;
}
INT WINAPI SetArcDirection(HDC hdc,INT dir)
{
    if (dir!=AD_CLOCKWISE && dir!=AD_COUNTERCLOCKWISE) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT previous=dc->attr->arc_direction;
    dc->attr->arc_direction=dir;
    release_dc_ptr(dc);
    return previous;
}
INT WINAPI GetArcDirection(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    INT result=dc->attr->arc_direction;
    release_dc_ptr(dc);
    return result;
}
BOOL WINAPI SetMiterLimit(HDC hdc,FLOAT limit,FLOAT *old_limit)
{
    union { FLOAT number; DWORD bits; } value={limit};
    return NtGdiSetMiterLimit(hdc,value.bits,old_limit);
}
COLORREF WINAPI SetDCPenColor(HDC hdc,COLORREF color)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF previous=dc->attr->pen_color;
    if (color!=CLR_INVALID) dc->attr->pen_color=color;
    release_dc_ptr(dc);
    return previous;
}
COLORREF WINAPI GetDCPenColor(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return CLR_INVALID;
    COLORREF result=dc->attr->pen_color;
    release_dc_ptr(dc);
    return result;
}
