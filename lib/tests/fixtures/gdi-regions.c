#include <windows.h>

static BOOL bounds(HRGN region, int type, LONG l, LONG t, LONG r, LONG b)
{
    RECT rect;
    return GetRgnBox(region, &rect) == type && rect.left == l && rect.top == t &&
           rect.right == r && rect.bottom == b;
}

void start(void)
{
    union {
        RGNDATA data;
        BYTE bytes[sizeof(RGNDATAHEADER) + 32 * sizeof(RECT)];
    } buffer;
    RECT reversed = {6, 7, -4, -3};
    HRGN a = CreateRectRgnIndirect(&reversed), b = CreateRectRgn(2, 1, 10, 9);
    HRGN dst = CreateRectRgn(0, 0, 0, 0);
    if (!bounds(a, SIMPLEREGION, -4, -3, 6, 7) || !bounds(dst, NULLREGION, 0, 0, 0, 0))
        ExitProcess(1);
    if (!PtInRegion(a, -4, -3) || PtInRegion(a, 6, 0) || PtInRegion(a, 0, 7) ||
        !RectInRegion(a, &reversed)) ExitProcess(2);
    if (CombineRgn(dst, a, b, RGN_AND) != SIMPLEREGION ||
        !bounds(dst, SIMPLEREGION, 2, 1, 6, 7)) ExitProcess(3);
    if (CombineRgn(dst, a, b, RGN_OR) != COMPLEXREGION ||
        !bounds(dst, COMPLEXREGION, -4, -3, 10, 9)) ExitProcess(4);

    const DWORD size = sizeof(RGNDATAHEADER) + 3 * sizeof(RECT);
    if (GetRegionData(dst, 0, NULL) != size ||
        GetRegionData(dst, size - 1, &buffer.data) ||
        GetRegionData(dst, size, &buffer.data) != size ||
        buffer.data.rdh.dwSize != sizeof(RGNDATAHEADER) ||
        buffer.data.rdh.iType != RDH_RECTANGLES ||
        buffer.data.rdh.nCount != 3 || buffer.data.rdh.nRgnSize != 3 * sizeof(RECT))
        ExitProcess(5);
    const RECT *bands = (const RECT *)buffer.data.Buffer;
    if (bands[0].left != -4 || bands[0].top != -3 || bands[0].right != 6 || bands[0].bottom != 1 ||
        bands[1].left != -4 || bands[1].top != 1 || bands[1].right != 10 || bands[1].bottom != 7 ||
        bands[2].left != 2 || bands[2].top != 7 || bands[2].right != 10 || bands[2].bottom != 9)
        ExitProcess(6);
    HRGN copy = ExtCreateRegion(NULL, size, &buffer.data);
    if (!EqualRgn(copy, dst) || ExtCreateRegion(NULL, size - 1, &buffer.data) != NULL)
        ExitProcess(7);
    const XFORM xform = {1, 0, 0, 1, -8.5f, 4};
    HRGN translated = ExtCreateRegion(&xform, size, &buffer.data);
    if (OffsetRgn(copy, -8, 4) != COMPLEXREGION || !EqualRgn(copy, translated)) ExitProcess(8);
    if (CombineRgn(dst, a, b, RGN_XOR) != COMPLEXREGION ||
        PtInRegion(dst, 3, 3) || !PtInRegion(dst, 7, 8) || !PtInRegion(dst, -3, 2))
        ExitProcess(9);
    if (CombineRgn(a, a, b, RGN_DIFF) != COMPLEXREGION ||
        PtInRegion(a, 3, 3) || !PtInRegion(a, -3, 2)) ExitProcess(10);
    if (CombineRgn(dst, a, NULL, RGN_COPY) != COMPLEXREGION || !EqualRgn(dst, a) ||
        !SetRectRgn(dst, 9, 9, 9, 15) || !bounds(dst, NULLREGION, 0, 0, 0, 0))
        ExitProcess(11);

    const POINT triangle[] = {{0, 0}, {16, 16}, {0, 16}};
    HRGN polygon = CreatePolygonRgn(triangle, ARRAYSIZE(triangle), WINDING);
    HRGN rebuilt = CreatePolygonRgn(triangle, ARRAYSIZE(triangle), ALTERNATE);
    HRGN ellipse = CreateEllipticRgn(0, 0, 20, 20);
    const RECT box = {0, 0, 20, 20};
    HRGN ellipse2 = CreateEllipticRgnIndirect(&box);
    HRGN round = CreateRoundRectRgn(0, 0, 20, 20, 6, 6);
    if (!EqualRgn(polygon, rebuilt) || !PtInRegion(polygon, 2, 8) ||
        PtInRegion(polygon, 8, 2) || GetRegionData(polygon, 0, NULL) <=
        sizeof(RGNDATAHEADER) + 4 * sizeof(RECT)) ExitProcess(12);
    if (!EqualRgn(ellipse, ellipse2) || PtInRegion(ellipse, 0, 0) ||
        !PtInRegion(ellipse, 10, 10) || PtInRegion(round, 0, 0) || !PtInRegion(round, 10, 10))
        ExitProcess(13);

    /* More than four bands exercises the Wine heap-backed rectangle array.
       Its lifetime must be tied to the full Wine-generation GDI handle. */
    if (!DeleteObject(polygon) || DeleteObject(polygon) || GetRegionData(polygon, 0, NULL))
        ExitProcess(14);
    HRGN next = CreateRectRgn(0, 0, 2, 2);
    if (next == polygon || !bounds(next, SIMPLEREGION, 0, 0, 2, 2) ||
        CombineRgn(dst, polygon, next, RGN_OR) != ERROR) ExitProcess(15);
    const HRGN regions[] = {a, b, dst, copy, translated, rebuilt, ellipse, ellipse2, round, next};
    for (unsigned i = 0; i < ARRAYSIZE(regions); ++i)
        if (!DeleteObject(regions[i])) ExitProcess(16);
    ExitProcess(42);
}
