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
