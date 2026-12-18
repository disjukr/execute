/* GDI+ can be used without USER32. Bind only callers manipulating HICON.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static FARPROC icon_api(const char *name)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) user = LoadLibraryW(L"user32.dll");
    return user ? GetProcAddress(user, name) : NULL;
}

static BOOL get_icon_planes(HICON icon, ICONINFO *planes)
{
    BOOL (WINAPI *query)(HICON,ICONINFO *) = (void *)icon_api("GetIconInfo");
    return query && query(icon, planes);
}

/* Wine user32/cursoricon.c CreateIcon, specialized for GDI+'s 32-bit
 * color plane. CreateIconIndirect copies both DDBs before returning. */
static HICON make_color_icon(INT width, INT height, const void *mask, const void *color)
{
    HICON (WINAPI *create)(ICONINFO *) = (void *)icon_api("CreateIconIndirect");
    if (!create) return NULL;
    ICONINFO info = {TRUE, width / 2, height / 2};
    info.hbmColor = CreateBitmap(width, height, 1, 32, color);
    info.hbmMask = CreateBitmap(width, height, 1, 1, mask);
    HICON icon = info.hbmColor && info.hbmMask ? create(&info) : NULL;
    if (info.hbmMask) DeleteObject(info.hbmMask);
    if (info.hbmColor) DeleteObject(info.hbmColor);
    return icon;
}

static BOOL color_has_alpha(const BitmapData *data)
{
    for (UINT y = 0; y < data->Height; y++) {
        const BYTE *row = (const BYTE *)data->Scan0 + (INT)y * data->Stride;
        for (UINT x = 0; x < data->Width; x++)
            if (row[x * 4 + 3]) return TRUE;
    }
    return FALSE;
}
