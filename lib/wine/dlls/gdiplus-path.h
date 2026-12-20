/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine owns the figures and stroke geometry. Rasterize their outlines in
 * the same ARGB format as the guest bitmap and text backends. */

static BOOL lengthen_path(GpPath *path, INT count)
{
    const INT limit = INT_MAX / sizeof(GpPointF);
    INT used = path->pathdata.Count;
    if (count < 0 || count > limit - used) return FALSE;
    if (path->datalen >= used + count) return TRUE;
    INT capacity = max(used + count, min(limit, max(8, path->datalen * 2)));
    GpPointF *points = malloc(capacity * sizeof(*points));
    BYTE *types = malloc(capacity);
    if (!points || !types)
    {
        free(points);
        free(types);
        return FALSE;
    }
    if (used)
    {
        memcpy(points, path->pathdata.Points, used * sizeof(*points));
        memcpy(types, path->pathdata.Types, used);
    }
    free(path->pathdata.Points);
    free(path->pathdata.Types);
    path->pathdata.Points = points;
    path->pathdata.Types = types;
    path->datalen = capacity;
    return TRUE;
}

static REAL path_hypot(REAL x, REAL y)
{
    return __builtin_elementwise_sqrt((double)x * x + (double)y * y);
}

__declspec(dllimport) double __cdecl cos(double);
__declspec(dllimport) double __cdecl sin(double);
#include "wine-gdiplus-path.inc"

/* The pinned Wine implementation of GdipWindingModeOutline is a stub.
 * For rectilinear figures sweep the supporting lines in both directions.
 * Keep a segment precisely where the nonzero winding test differs between
 * its two sides. This removes interior edges of overlapping rectangles
 * without rounding the coordinates to an integer GDI region. */
struct outline_edge
{
    REAL position,low,high;
    INT direction;
};

static GpStatus outline_segments(GpPath *segments, const struct outline_edge *lines, INT line_count,
                                 const struct outline_edge *cross, INT cross_count, BOOL vertical)
{
    for (INT i = 0; i < line_count; ++i)
    {
        REAL y = lines[i].position, last = 0;
        if (i && lines[i-1].position == y) continue;
        INT above = 0, below = 0;
        for (INT j = 0; j < cross_count; ++j)
        {
            const struct outline_edge *e = cross + j;
            if (y < e->low || y > e->high) continue;
            REAL x = e->position;
            if (x != last && !above != !below)
            {
                /* Direct the boundary with the interior on the right. */
                BOOL reverse = vertical ? !!below : !!above;
                GpPointF a = vertical ? (GpPointF){y,last} : (GpPointF){last,y};
                GpPointF b = vertical ? (GpPointF){y,x} : (GpPointF){x,y};
                if (!lengthen_path(segments,2)) return OutOfMemory;
                INT n = segments->pathdata.Count;
                segments->pathdata.Points[n] = reverse ? b : a;
                segments->pathdata.Points[n+1] = reverse ? a : b;
                segments->pathdata.Types[n] = vertical + 2 * reverse;
                segments->pathdata.Count += 2;
            }
            if (y > e->low) above += e->direction;
            if (y < e->high) below += e->direction;
            last = x;
        }
    }
    return Ok;
}

static BOOL outline_same_point(GpPointF a, GpPointF b)
{
    return a.X == b.X && a.Y == b.Y;
}

static GpStatus outline_figures(GpPath *result, GpPathData *segments)
{
    if (!lengthen_path(result,segments->Count / 2)) return OutOfMemory;
    for (INT i = 0; i < segments->Count; i += 2)
    {
        if (segments->Types[i] == 0xff) continue;
        for (INT j = i;;)
        {
            INT n = result->pathdata.Count++;
            result->pathdata.Points[n] = segments->Points[j];
            result->pathdata.Types[n] = j == i ? PathPointTypeStart : PathPointTypeLine;
            GpPointF end = segments->Points[j+1];
            INT direction = segments->Types[j];
            segments->Types[j] = 0xff;
            if (outline_same_point(end,segments->Points[i]))
            {
                result->pathdata.Types[n] |= PathPointTypeCloseSubpath;
                break;
            }
            /* At a touching corner turn right to keep figures separate. */
            j = -1;
            for (INT k = i + 2; k < segments->Count; k += 2)
            {
                if (segments->Types[k] == 0xff || !outline_same_point(end,segments->Points[k])) continue;
                j = k;
                if (segments->Types[k] == ((direction + 1) & 3)) break;
            }
            if (j < 0) return InvalidParameter;
        }
    }
    return Ok;
}

GpStatus WINGDIPAPI GdipWindingModeOutline(GpPath *path, GpMatrix *matrix, REAL flatness)
{
    if (!path) return InvalidParameter;
    const GpPathData *data = &path->pathdata;
    if (!data->Count) return Ok;
    if (data->Count < 3) return InvalidParameter;
    if ((SIZE_T)data->Count > SIZE_MAX / (2 * sizeof(struct outline_edge))) return OutOfMemory;
    struct outline_edge *edges = malloc(2 * sizeof(*edges) * data->Count);
    if (!edges) return OutOfMemory;
    struct outline_edge *axis[] = {edges, edges + data->Count};
    INT count[2] = {0,0};
    GpPath segments = {0}, result = {.fill = FillModeAlternate, .newfigure = TRUE};
    GpStatus status = NotImplemented;
    for (INT i = 0, start = 0; i < data->Count; ++i)
    {
        BYTE type = data->Types[i] & PathPointTypePathTypeMask;
        if (type == PathPointTypeStart) start = i;
        else if (type != PathPointTypeLine) goto done;
        BOOL end = i + 1 == data->Count ||
            (data->Types[i+1] & PathPointTypePathTypeMask) == PathPointTypeStart;
        GpPointF a = data->Points[i], b = data->Points[end ? start : i + 1];
        if (!__builtin_isfinite(a.X) || !__builtin_isfinite(a.Y)) { status = InvalidParameter; goto done; }
        if (outline_same_point(a,b)) continue;
        BOOL horizontal = a.Y == b.Y;
        if (!horizontal && a.X != b.X) goto done;
        REAL position = horizontal ? a.Y : a.X, from = horizontal ? a.X : a.Y, to = horizontal ? b.X : b.Y;
        struct outline_edge *line = axis[horizontal];
        INT j = count[horizontal]++;
        while (j && line[j-1].position > position) { line[j] = line[j-1]; --j; }
        line[j] = (struct outline_edge){position,min(from,to),max(from,to),from < to ? 1 : -1};
    }
    status = outline_segments(&segments,axis[1],count[1],axis[0],count[0],FALSE);
    if (status == Ok) status = outline_segments(&segments,axis[0],count[0],axis[1],count[1],TRUE);
    if (status == Ok) status = outline_figures(&result,&segments.pathdata);
    if (status == Ok && matrix) status = GdipTransformPath(&result,matrix);
    if (status == Ok)
    {
        GpPath old = *path;
        *path = result;
        result = old;
    }
done:
    free(edges);
    free(segments.pathdata.Points);
    free(segments.pathdata.Types);
    free(result.pathdata.Points);
    free(result.pathdata.Types);
    return status;
}

/* Record signed intersections once per sample row. The crossing at the
 * left boundary includes edges outside the clip. Both fill rules then
 * need just one prefix sum, including where outlines overlap. */
static void path_row(const GpPath *path, INT *edges, INT span, REAL origin, REAL y, INT samples)
{
    const BYTE *types = path->pathdata.Types;
    const GpPointF *points = path->pathdata.Points;
    INT count = path->pathdata.Count, figure = 0;
    memset(edges,0,span * sizeof(*edges));
    for (INT i = 0; i < count; i++)
    {
        if ((types[i] & PathPointTypePathTypeMask) == PathPointTypeStart) figure = i;
        BOOL end = i + 1 == count || (types[i + 1] & PathPointTypePathTypeMask) == PathPointTypeStart;
        GpPointF a = points[i], b = points[end ? figure : i + 1];
        if ((a.Y <= y) == (b.Y <= y)) continue;
        REAL x = (a.X - origin + (b.X - a.X) * ((y - a.Y) / (b.Y - a.Y))) * samples;
        if (x >= span) continue;
        INT index = x <= 0 ? 0 : (INT)x + (x > (INT)x);
        if (index < span) edges[index] += a.Y < b.Y ? 1 : -1;
    }
}

static GpMatrix path_device_transform(const GpGraphics *g)
{
    const REAL *m=g->worldtrans.matrix;
    REAL sx=units_to_pixels(g->scale,g->unit,g->xres,g->printer_display);
    REAL sy=units_to_pixels(g->scale,g->unit,g->yres,g->printer_display);
    return (GpMatrix){{m[0]*sx,m[1]*sy,m[2]*sx,m[3]*sy,m[4]*sx,m[5]*sy}};
}

/* Integer scan lines include their lower edge. Map each edge to the
 * first covered pixel after flattening in device coordinates. Pass all
 * figures to Wine at once so holes and winding are preserved. */
static GpStatus path_region(GpPath *source,GpMatrix *device,HRGN *out)
{
    GpPath *path;
    GpStatus status=GdipClonePath(source,&path);
    if (status!=Ok) return status;
    status=GdipFlattenPath(path,device,0.25f);
    if (status==Ok) {
        const GpPathData *data=&path->pathdata;
        if (data->Count<3) *out=CreateRectRgn(0,0,0,0);
        else {
            POINT *points=calloc(data->Count,sizeof(*points));
            INT *counts=calloc(data->Count,sizeof(*counts));
            if (!points || !counts) status=OutOfMemory;
            INT figures=0;
            for (INT i=0;status==Ok && i<data->Count;i++) {
                REAL x=data->Points[i].X,y=data->Points[i].Y;
                /* GDI region coordinates are signed 27-bit values. */
                if (!(x>=-0x4000000 && x<0x4000000 && y>=-0x4000000 && y<0x4000000)) {
                    status=ValueOverflow;
                    break;
                }
                if (!i || (data->Types[i]&PathPointTypePathTypeMask)==PathPointTypeStart) figures++;
                counts[figures-1]++;
                points[i]=(POINT){(INT)x+(x>(INT)x),(INT)y+(y>(INT)y)};
            }
            if (status==Ok)
                *out=CreatePolyPolygonRgn(points,counts,figures,path->fill==FillModeAlternate ? ALTERNATE : WINDING);
            free(counts);
            free(points);
        }
        if (status==Ok && !*out) status=OutOfMemory;
    }
    GdipDeletePath(path);
    return status;
}

GpStatus WINGDIPAPI GdipGetRegionHRgn(GpRegion *region,GpGraphics *graphics,HRGN *out)
{
    if (!region || !out) return InvalidParameter;
    GpMatrix device;
    if (graphics) device=path_device_transform(graphics);
    if (region->path) return path_region(region->path,graphics ? &device : NULL,out);
    if (!region->handle) { *out=NULL; return Ok; }
    BOOL identity=TRUE;
    if (graphics) GdipIsMatrixIdentity(&device,&identity);
    if (identity) {
        *out=CreateRectRgn(0,0,0,0);
        if (!*out) return OutOfMemory;
        if (CombineRgn(*out,region->handle,NULL,RGN_COPY)!=ERROR) return Ok;
        DeleteObject(*out);
        *out=NULL;
        return GenericError;
    }
    DWORD size=GetRegionData(region->handle,0,NULL);
    if (!size) return GenericError;
    RGNDATA *bands=malloc(size);
    if (!bands) return OutOfMemory;
    const REAL *m=device.matrix;
    XFORM transform={m[0],m[1],m[2],m[3],m[4],m[5]};
    *out=GetRegionData(region->handle,size,bands) ? ExtCreateRegion(&transform,size,bands) : NULL;
    free(bands);
    return *out ? Ok : GenericError;
}

static GpStatus render_path(GpGraphics *g, GpBrush *brush, GpPen *pen, GpPath *source)
{
    if (!g || !brush || !source) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    if (brush->bt != BrushTypeSolidColor) return NotImplemented;
    if (source->pathdata.Count < 2) return Ok;
    GpMatrix device=path_device_transform(g);
    GpPath *path;
    GpStatus status = GdipClonePath(source,&path);
    if (status != Ok) return status;
    if (pen)
    {
        GpPen stroke = *pen;
        if (stroke.width == 0 || (stroke.unit == UnitPixel && stroke.width < 1))
        {
            stroke.width = 1;
            stroke.unit = UnitPixel;
        }
        status = GdipWidenPath(path,&stroke,&device,0.25f);
    }
    else status = GdipTransformPath(path,&device);
    if (status != Ok) goto done;
    for (INT i = 0; i < path->pathdata.Count; i++)
        if ((path->pathdata.Types[i] & PathPointTypePathTypeMask) == PathPointTypeBezier)
        {
            status = GdipFlattenPath(path,NULL,0.25f);
            if (status != Ok) goto done;
            break;
        }
    if (path->pathdata.Count < 2) goto done;
    REAL left = 0, top = 0, right = 0, bottom = 0;
    for (INT i = 0; i < path->pathdata.Count; i++)
    {
        REAL x = path->pathdata.Points[i].X, y = path->pathdata.Points[i].Y;
        /* Leave room for the two-pixel raster bounds below. */
        if (!((double)x >= INT_MIN+1 && (double)y >= INT_MIN+1 &&
              (double)x <= INT_MAX-2 && (double)y <= INT_MAX-2))
        {
            status = InvalidParameter;
            goto done;
        }
        if (!i || x < left) left = x;
        if (!i || x > right) right = x;
        if (!i || y < top) top = y;
        if (!i || y > bottom) bottom = y;
    }
    HDC dc;
    status = gp_begin(g,&dc);
    if (status != Ok) goto done;
    RECT clip;
    if (GetClipBox(dc,&clip) == ERROR)
    {
        status = gp_end(g,dc,FALSE);
        goto done;
    }
    INT x0 = max(clip.left,(INT)left - 1), x1 = min(clip.right,(INT)right + 2);
    INT y0 = max(clip.top,(INT)top - 1), y1 = min(clip.bottom,(INT)bottom + 2);
    if (x1 <= x0 || y1 <= y0)
    {
        status = gp_end(g,dc,TRUE);
        goto done;
    }
    /* A single color per covered pixel avoids double blending at shared
     * vertices. Keep staging bounded even for screen-sized figures. */
    const ARGB color = ((GpSolidFill *)brush)->color;
    const INT samples = g->smoothing == SmoothingModeAntiAlias || g->smoothing == SmoothingModeHighQuality ? 4 : 1;
    const REAL shift = g->pixeloffset == PixelOffsetModeHalf || g->pixeloffset == PixelOffsetModeHighQuality ? 0.5f : 0;
    if ((INT64)x1-x0 > INT_MAX/4)
    {
        gp_end(g,dc,FALSE);
        status = OutOfMemory;
        goto done;
    }
    const INT w = x1 - x0, rows = min(16,(INT64)y1 - y0);
    ARGB *pixels = calloc(w,rows * sizeof(*pixels));
    INT *edges = pixels ? calloc(w,samples * sizeof(*edges)) : NULL;
    if (!edges)
    {
        free(pixels);
        gp_end(g,dc,FALSE);
        status = OutOfMemory;
        goto done;
    }
    REAL offset = shift + 0.5f / samples - 0.5f;
    BOOL ok = TRUE;
    for (INT y = y0; y < y1 && ok;)
    {
        INT h = min(rows,(INT64)y1 - y);
        BOOL any = FALSE;
        memset(pixels,0,(SIZE_T)w * h * sizeof(*pixels));
        for (INT j = 0; j < h; j++)
        {
            ARGB *row = pixels + (SIZE_T)j * w;
            for (INT v = 0; v < samples; v++)
            {
                INT winding = 0;
                path_row(path,edges,w * samples,x0 + offset,y + j + offset + (REAL)v / samples,samples);
                for (INT i = 0; i < w * samples; i++)
                {
                    winding += edges[i];
                    if (path->fill == FillModeAlternate ? (winding & 1) : winding != 0) row[i / samples]++;
                }
            }
            for (INT i = 0; i < w; i++)
            {
                DWORD alpha = ((color >> 24) * row[i] + samples * samples / 2) / (samples * samples);
                row[i] = (color & 0xffffff) | (alpha << 24);
                any |= alpha != 0;
            }
        }
        if (any) ok = ExecuteDrawArgb(dc,x0,y,w,h,(const BYTE *)pixels,w * 4,w,h,gp_alpha_target(g));
        y+=h;
    }
    free(edges);
    free(pixels);
    status = gp_end(g,dc,ok);
done:
    GdipDeletePath(path);
    return status;
}

GpStatus WINGDIPAPI GdipDrawPath(GpGraphics *g, GpPen *pen, GpPath *path)
{
    return pen ? render_path(g,pen->brush,pen,path) : InvalidParameter;
}

GpStatus WINGDIPAPI GdipFillPath(GpGraphics *g, GpBrush *brush, GpPath *path)
{
    return render_path(g,brush,NULL,path);
}
