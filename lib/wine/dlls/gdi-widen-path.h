/* ExtCreatePen currently admits solid geometric strokes of one device
 * pixel. Use the same octant/tie convention as stroke_cosmetic_line.
 * Coalesce all major-axis steps with the same displacement into a span
 * so a long horizontal or vertical segment costs only one rectangle. */
static BOOL add_pen_coverage(WINEREGION *coverage,POINT a,POINT b)
{
    INT64 dx=(INT64)b.x-a.x,dy=(INT64)b.y-a.y;
    UINT64 ax=dx<0 ? -dx : dx,ay=dy<0 ? -dy : dy;
    if (!ax && !ay) return TRUE;
    BOOL horizontal=ax>ay;
    UINT64 major=horizontal ? ax : ay,minor=horizontal ? ay : ax;
    unsigned octant=1u<<(cosmetic_octant(dx,dy)-1);
    UINT64 phase=(major-1+!!(octant&0xb4))/2;
    INT64 sx=dx<0 ? -1 : 1,sy=dy<0 ? -1 : 1;
    WINEREGION part;
    if (minor>=INT_MAX/sizeof(RECT) || !init_region(&part,(INT)minor+1)) return FALSE;
    BOOL ok=TRUE;
    for (UINT64 first=0;first<major;) {
        UINT64 offset=(first*minor+phase)/major;
        UINT64 last=minor ? min(major-1,((offset+1)*major-phase-1)/minor) : major-1;
        LONG x0=a.x+sx*(INT64)(horizontal ? first : offset);
        LONG y0=a.y+sy*(INT64)(horizontal ? offset : first);
        LONG x1=a.x+sx*(INT64)(horizontal ? last : offset);
        LONG y1=a.y+sy*(INT64)(horizontal ? offset : last);
        if (max(x0,x1)==INT_MAX || max(y0,y1)==INT_MAX ||
            !add_rect(&part,min(x0,x1),min(y0,y1),max(x0,x1)+1,max(y0,y1)+1)) {
            ok=FALSE;
            break;
        }
        first=last+1;
    }
    if (ok) {
        /* Wine regions are ordered in bands from top to bottom. */
        if (dy<0) for (unsigned i=0,j=part.numRects-1;i<j;i++,j--) {
            RECT swap=part.rects[i];
            part.rects[i]=part.rects[j];
            part.rects[j]=swap;
        }
        REGION_SetExtents(&part);
        ok=REGION_UnionRegion(coverage,coverage,&part);
    }
    destroy_region(&part);
    return ok;
}

BOOL WINAPI WidenPath(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    struct cosmetic_pen *pen=GDI_GetObjPtr(dc->hPen,NTGDI_OBJ_PEN);
    BOOL ok=pen && pen->geometric && !pen->invisible && !pen->alternate;
    if (pen) GDI_ReleaseObj(dc->hPen);
    if (!ok || !dc->path || dc->path_open) {
        release_dc_ptr(dc);
        RtlSetLastWin32Error(ERROR_CAN_NOT_COMPLETE);
        return FALSE;
    }
    struct gdi_path *path=flatten_dc_path(dc);
    WINEREGION coverage;
    if (!path || !init_region(&coverage,1)) {
        if (path) free_gdi_path(path);
        release_dc_ptr(dc);
        return FALSE;
    }
    POINT start={0};
    for (int i=0;ok && i<path->count;i++) {
        if (path->flags[i]==PT_MOVETO) start=path->points[i];
        else {
            ok=add_pen_coverage(&coverage,path->points[i-1],path->points[i]);
            if (ok && (path->flags[i]&PT_CLOSEFIGURE)) ok=add_pen_coverage(&coverage,path->points[i],start);
        }
    }
    /* The union makes overlapping joins independent of the polygon fill
     * mode. Build the new path before releasing the caller's original. */
    path->count=0;
    for (unsigned i=0;ok && i<coverage.numRects;i++) {
        RECT r=coverage.rects[i];
        POINT box[]={{r.left,r.top},{r.right,r.top},{r.right,r.bottom},{r.left,r.bottom}};
        BYTE *types=add_points(path,box,4,PT_LINETO);
        if (!types) ok=FALSE;
        else {
            types[0]=PT_MOVETO;
            close_figure(path);
        }
    }
    destroy_region(&coverage);
    if (ok) { discard_path(dc); dc->path=path; }
    else free_gdi_path(path);
    release_dc_ptr(dc);
    return ok;
}
