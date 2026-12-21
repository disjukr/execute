/* SPDX-License-Identifier: GPL-2.0-or-later
 * Wine DIB regions and cosmetic outlines for closed figures. */
#include "wine-gdi-curves.inc"

static BOOL fill_interior(DC *dc,HRGN region)
{
    if (!region) return FALSE;
    BOOL ok=paint_device_region(dc,region,dc->hBrush,FALSE,dc->attr->rop_mode);
    NtGdiDeleteObjectApp(region);
    return ok;
}

BOOL WINAPI PolyPolygon(HDC hdc,const POINT *points,const INT *counts,INT groups)
{
    if (!points || !counts || groups<=0) return FALSE;
    int total=0;
    for (int i=0;i<groups;i++) {
        if (counts[i]<2 || counts[i]>INT_MAX-total) return FALSE;
        total+=counts[i];
    }

    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=TRUE;
    POINT local[32], *mapped=NULL;
    UINT flags=STROKE_CLOSED;
    if (!dc->path_open) {
        if (dc->attr->rop_mode==R2_NOP) goto done;
        if (!identity_mapping(dc)) {
            mapped=(UINT)total<=ARRAYSIZE(local) ? local : malloc(total*sizeof(*mapped));
            if (!mapped) { ok=FALSE; goto done; }
            for (int i=0;i<total;i++) {
                if (!map_point(dc,points[i],mapped+i,FALSE)) { ok=FALSE; goto done; }
            }
            points=mapped;
        }
        /* Use one region for all contours to honor alternate/winding holes. */
        if (dc->hBrush!=hollow_brush)
            ok=fill_interior(dc,create_polypolygon_region(points,counts,groups,
                                                         dc->attr->poly_fill_mode,&dc->device_rect));
        flags|=STROKE_DEVICE_POINTS;
    }
    for (int i=0;ok && i<groups;i++) {
        DWORD n=counts[i];
        ok=stroke_paths(hdc,points,&n,1,flags);
        points+=n;
    }
done:
    if (mapped && mapped!=local) free(mapped);
    release_dc_ptr(dc);
    return ok;
}

BOOL WINAPI Polygon(HDC hdc,const POINT *points,INT count)
{
    return PolyPolygon(hdc,points,&count,1);
}

static BOOL rounded_shape(HDC hdc,INT left,INT top,INT right,INT bottom,INT width,INT height,BOOL ellipse)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok;
    if (dc->path_open) {
        ok=ellipse ? pathdrv_Ellipse(dc,left,top,right,bottom) :
                     pathdrv_RoundRect(dc,left,top,right,bottom,width,height);
        goto done;
    }

    RECT box={left,top,right,bottom}, visible;
    ok=map_rectangle(dc,&box,FALSE);
    if (!ok || dc->attr->rop_mode==R2_NOP || !intersect_rect(&visible,&box,&dc->device_rect)) goto done;
    UINT w=axis_distance(box.right,box.left),h=axis_distance(box.bottom,box.top);
    if (!ellipse) {
        POINT origin,extent;
        if (!map_point(dc,(POINT){0,0},&origin,FALSE) ||
            !map_point(dc,(POINT){width,height},&extent,FALSE)) { ok=FALSE; goto done; }
        w=min(w,axis_distance(extent.x,origin.x));
        h=min(h,axis_distance(extent.y,origin.y));
    }
    if (w<=2 || h<=2) {
        release_dc_ptr(dc);
        return Rectangle(hdc,left,top,right,bottom);
    }
    /* Wine's contour count and region dimensions are signed INTs. */
    if ((UINT64)w+h>INT_MAX/2 || box.right==INT_MAX || box.bottom==INT_MAX) { ok=FALSE; goto done; }
    if (dc->hBrush!=hollow_brush)
        ok=fill_interior(dc,NtGdiCreateRoundRectRgn(box.left,box.top,box.right+1,box.bottom+1,w,h));
    if (ok && dc->hPen!=null_pen) {
        POINT *points=malloc((w+h)*2*sizeof(*points));
        if (!points) { ok=FALSE; goto done; }
        DWORD count=rounded_outline(dc,box,w,h,points);
        ok=stroke_paths(hdc,points,&count,1,STROKE_DEVICE_POINTS|STROKE_CLOSED);
        free(points);
    }
done:
    release_dc_ptr(dc);
    return ok;
}

BOOL WINAPI RoundRect(HDC hdc,INT left,INT top,INT right,INT bottom,INT width,INT height)
{
    return rounded_shape(hdc,left,top,right,bottom,width,height,FALSE);
}

BOOL WINAPI Ellipse(HDC hdc,INT left,INT top,INT right,INT bottom)
{
    return rounded_shape(hdc,left,top,right,bottom,0,0,TRUE);
}

/* Wine's libm objects call the CRT domain handler on non-finite inputs.
 * GDI validates the angles itself and never invokes an application's CRT. */
double __cdecl math_error(int type,const char *name,double x,double y,double result) { return result; }
double __cdecl sin(double);
double __cdecl cos(double);
double __cdecl floor(double);
double __cdecl fabs(double);
double __cdecl fmod(double,double);

struct angle_arc { DC *dc; double x,y,radius; };
static BOOL arc_point(const struct angle_arc *arc,double x,double y,POINT *point)
{
    DC *dc=arc->dc;
    return world_coordinates(dc,arc->x+arc->radius*x,arc->y+arc->radius*y,point,FALSE) &&
           (!(dc->attr->layout&LAYOUT_RTL) || mirror_point(dc,point));
}
#include "wine-gdi-arc.inc"

static const double radians_per_degree=3.14159265358979323846/180.0;

/* Each subarc starts where the preceding one ended. A partial quadrant
 * uses one cubic; longer arcs split at the quadrant boundaries, including
 * the terminal one when the end falls exactly on an axis. */
static BOOL append_arc(struct gdi_path *path,const struct angle_arc *arc,
                       double start,double sweep,BYTE first)
{
    double end=start+sweep;
    if (fabs(sweep)>=90) {
        double step=sweep>0 ? 90 : -90;
        for (double edge=(floor(start/step)+1)*step;sweep>0 ? edge<=end : edge>=end;edge+=step) {
            if (!PATH_DoArcPart(path,arc,-start*radians_per_degree,-edge*radians_per_degree,first)) return FALSE;
            first=0;
            start=edge;
        }
    }
    return PATH_DoArcPart(path,arc,-start*radians_per_degree,-end*radians_per_degree,first);
}

BOOL WINAPI AngleArc(HDC hdc,INT x,INT y,DWORD radius,FLOAT start_angle,FLOAT sweep_angle)
{
    if (radius>INT_MAX || !__builtin_isfinite(start_angle) || !__builtin_isfinite(sweep_angle)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=FALSE;
    struct gdi_path *path=dc->path_open ? dc->path : alloc_gdi_path(0);
    if (!path) goto done;
    if (!dc->path_open && !map_point(dc,dc->attr->cur_pos,&path->pos,FALSE)) goto done;
    const struct angle_arc arc={dc,x,y,radius};
    const double start=fmod(start_angle,360.0),sweep=fmod(sweep_angle,360.0);
    const double turns=floor(fabs(sweep_angle)/360.0);
    const double angle=(start+sweep)*radians_per_degree;
    POINT end;
    if (!world_round(x+radius*cos(angle),&end.x) || !world_round(y-radius*sin(angle),&end.y)) goto done;
    /* A revolution needs at least four cubic segments in the INT path. */
    if (turns>(INT_MAX-path->count)/12) { RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY); goto done; }
    INT saved=path->count;
    BOOL new_stroke=path->newStroke;
    ok=start_new_stroke(path) && append_arc(path,&arc,start,sweep,PT_LINETO);
    /* Windows records complete turns as the return to the starting angle
     * followed by the remaining partial arc, preserving repeated points. */
    for (INT i=0;ok && i<(INT)turns;i++)
        ok=append_arc(path,&arc,start+sweep,(sweep_angle<0 ? -360 : 360)-sweep,0) &&
           append_arc(path,&arc,start,sweep,0);
    if (!ok) {
        path->count=saved;
        path->newStroke=new_stroke;
        goto done;
    }
    if (dc->path_open) update_current_pos(path);
    else {
        struct gdi_path *flat=PATH_FlattenPath(path);
        ok=FALSE;
        if (flat) {
            DWORD count=flat->count;
            ok=stroke_paths(hdc,flat->points,&count,1,STROKE_DEVICE_POINTS);
            free_gdi_path(flat);
        }
    }
    if (ok) dc->attr->cur_pos=end;
done:
    if (path && !dc->path_open) free_gdi_path(path);
    release_dc_ptr(dc);
    return ok;
}
