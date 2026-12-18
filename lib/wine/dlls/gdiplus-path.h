/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine owns the figure data and pen state. Rasterize straight segments in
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

#include "wine-gdiplus-path.inc"

static BOOL path_covered(const GpPath *path, const GpPointF *points, REAL x, REAL y,
                         REAL radius, BOOL stroke)
{
    const BYTE *types = path->pathdata.Types;
    INT count = path->pathdata.Count, figure = 0, winding = 0;
    for (INT i = 0; i < count; i++)
    {
        if ((types[i] & PathPointTypePathTypeMask) == PathPointTypeStart) figure = i;
        BOOL end = i + 1 == count || (types[i + 1] & PathPointTypePathTypeMask) == PathPointTypeStart;
        if (end && stroke && !(types[i] & PathPointTypeCloseSubpath)) continue;
        GpPointF a = points[i], b = points[end ? figure : i + 1];
        REAL dx = b.X - a.X, dy = b.Y - a.Y;
        REAL cross = (y - a.Y) * dx - (x - a.X) * dy;
        if (stroke)
        {
            REAL dot = (x - a.X) * dx + (y - a.Y) * dy;
            REAL length2 = dx * dx + dy * dy;
            if (dot >= 0 && dot < length2 && cross * cross <= radius * radius * length2)
                return TRUE;
        }
        else if (a.Y <= y && y < b.Y && cross > 0) winding++;
        else if (b.Y <= y && y < a.Y && cross < 0) winding--;
    }
    return path->fill == FillModeAlternate ? (winding & 1) : winding != 0;
}

static GpStatus render_path(GpGraphics *g, GpBrush *brush, GpPen *pen, GpPath *path)
{
    if (!g || !brush || !path) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    if (brush->bt != BrushTypeSolidColor) return NotImplemented;
    INT count = path->pathdata.Count;
    if (count < 2) return Ok;
    GpPointF *points = malloc(count * sizeof(*points));
    if (!points) return OutOfMemory;
    const REAL *m = g->worldtrans.matrix;
    REAL sx = units_to_pixels(g->scale,g->unit,g->xres,g->printer_display);
    REAL sy = units_to_pixels(g->scale,g->unit,g->yres,g->printer_display);
    REAL width = pen ? pen->width * (pen->unit == UnitPixel ? 1 : sx) : 0;
    REAL radius = pen ? max(1.0f,width) * 0.5f : 0;
    REAL left = 0, top = 0, right = 0, bottom = 0;
    GpStatus status = InvalidParameter;
    if (!(radius < 0x1000000)) goto done;
    for (INT i = 0; i < count; i++)
    {
        if ((path->pathdata.Types[i] & PathPointTypePathTypeMask) > PathPointTypeLine)
        {
            status = NotImplemented;
            goto done;
        }
        GpPointF p = path->pathdata.Points[i];
        REAL x = (p.X * m[0] + p.Y * m[2] + m[4]) * sx;
        REAL y = (p.X * m[1] + p.Y * m[3] + m[5]) * sy;
        if (!(x > -0x1000000 && y > -0x1000000 && x < 0x1000000 && y < 0x1000000)) goto done;
        points[i] = (GpPointF){x,y};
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
    INT x0 = max(clip.left,(INT)(left - radius) - 1), x1 = min(clip.right,(INT)(right + radius) + 2);
    INT y0 = max(clip.top,(INT)(top - radius) - 1), y1 = min(clip.bottom,(INT)(bottom + radius) + 2);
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
    if (!pixels)
    {
        gp_end(g,dc,FALSE);
        status = OutOfMemory;
        goto done;
    }
    BOOL ok = TRUE;
    for (INT y = y0; y < y1 && ok; y += rows)
    {
        INT h = min(rows,y1 - y);
        BOOL any = FALSE;
        for (INT j = 0; j < h; j++)
            for (INT i = 0; i < w; i++)
            {
                INT hits = 0;
                for (INT v = 0; v < samples; v++)
                    for (INT u = 0; u < samples; u++)
                        hits += path_covered(path,points,x0 + i + shift + (u + 0.5f) / samples - 0.5f,
                            y + j + shift + (v + 0.5f) / samples - 0.5f,radius,pen != NULL);
                DWORD alpha = ((color >> 24) * hits + samples * samples / 2) / (samples * samples);
                pixels[j * w + i] = (color & 0xffffff) | (alpha << 24);
                any |= alpha != 0;
            }
        if (any) ok = ExecuteDrawArgb(dc,x0,y,w,h,(const BYTE *)pixels,w * 4,w,h,gp_alpha_target(g));
    }
    free(pixels);
    status = gp_end(g,dc,ok);
done:
    free(points);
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
