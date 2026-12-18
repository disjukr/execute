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

#include "wine-gdiplus-path.inc"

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

static GpStatus render_path(GpGraphics *g, GpBrush *brush, GpPen *pen, GpPath *source)
{
    if (!g || !brush || !source) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    if (brush->bt != BrushTypeSolidColor) return NotImplemented;
    if (source->pathdata.Count < 2) return Ok;
    const REAL *m = g->worldtrans.matrix;
    REAL sx = units_to_pixels(g->scale,g->unit,g->xres,g->printer_display);
    REAL sy = units_to_pixels(g->scale,g->unit,g->yres,g->printer_display);
    GpMatrix device = {{m[0]*sx,m[1]*sy,m[2]*sx,m[3]*sy,m[4]*sx,m[5]*sy}};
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
        if (!(x > -0x1000000 && y > -0x1000000 && x < 0x1000000 && y < 0x1000000))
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
    const INT w = x1 - x0, rows = min(16,y1 - y0);
    ARGB *pixels = w <= 16384 ? malloc(w * rows * sizeof(*pixels)) : NULL;
    INT *edges = pixels ? malloc(w * samples * sizeof(*edges)) : NULL;
    if (!edges)
    {
        free(pixels);
        gp_end(g,dc,FALSE);
        status = OutOfMemory;
        goto done;
    }
    REAL offset = shift + 0.5f / samples - 0.5f;
    BOOL ok = TRUE;
    for (INT y = y0; y < y1 && ok; y += rows)
    {
        INT h = min(rows,y1 - y);
        BOOL any = FALSE;
        memset(pixels,0,w * h * sizeof(*pixels));
        for (INT j = 0; j < h; j++)
        {
            ARGB *row = pixels + j * w;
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
