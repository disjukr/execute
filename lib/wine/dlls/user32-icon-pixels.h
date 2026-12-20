/* The broker retains the presentation asset. Keep the original pixel planes
 * in the owning guest for operations that make a private GDI copy of an icon. */
struct compact_icon {
    struct compact_icon *next;
    HICON handle;
    UINT size;
    BYTE ico[1];
};

static RTL_CRITICAL_SECTION compact_icons_lock={.LockCount=-1};
static struct compact_icon *compact_icons;

static struct compact_icon **find_compact_icon(HICON handle)
{
    struct compact_icon **link = &compact_icons;
    while (*link && (*link)->handle != handle) link = &(*link)->next;
    return link;
}

static UINT icon_dimension(BYTE size) { return size ? size : 256; }
static UINT icon_mask_stride(UINT width) { return ((width+31)/32)*4; }

/* The directory byte only represents 1..256. The two DIB planes may be
 * larger after loading or copying at a caller-specified size. */
static UINT icon_dib_length(UINT w,UINT h)
{
    if (!w || !h || w>INT_MAX/4 || h>INT_MAX/2) return 0;
    UINT64 bytes=40+(UINT64)(w*4+icon_mask_stride(w))*h;
    if (bytes>MAXDWORD-22 || bytes>SIZE_MAX-sizeof(struct compact_icon)-22) return 0;
    return bytes;
}

static BOOL icon_dib_dimensions(const BYTE *dib,UINT size,UINT *width,UINT *height)
{
    BITMAPINFOHEADER hdr;
    if (size<sizeof(hdr)) return FALSE;
    format_copy(&hdr,dib,sizeof(hdr));
    if (hdr.biSize!=sizeof(hdr) || hdr.biBitCount!=32 || hdr.biPlanes!=1 ||
        hdr.biCompression!=BI_RGB || (hdr.biHeight&1) ||
        size!=icon_dib_length(hdr.biWidth,hdr.biHeight/2)) return FALSE;
    *width=hdr.biWidth;
    *height=hdr.biHeight/2;
    return TRUE;
}

static void remember_compact_icon(HICON handle, const BYTE *entry, const BYTE *dib, UINT size)
{
    struct compact_icon *record = HeapAlloc(GetProcessHeap(), 0, sizeof(*record) + 22 + size);
    if (!record) return;
    record->handle = handle;
    record->size = 22 + size;
    BYTE *ico = record->ico;
    for (UINT i = 0; i < 22; ++i) ico[i] = 0;
    ico[2] = 1;
    ico[4] = 1;
    for (UINT i = 0; i < 8; ++i) ico[6+i] = entry[i];
    ico[14] = LOBYTE(size);
    ico[15] = HIBYTE(size);
    ico[16] = LOBYTE(HIWORD(size));
    ico[17] = HIBYTE(HIWORD(size));
    ico[18] = 22;
    for (UINT i = 0; i < size; ++i) ico[22+i] = dib[i];
    EnterCriticalSection(&compact_icons_lock);
    struct compact_icon **link = find_compact_icon(handle);
    struct compact_icon *old = *link;
    record->next = old ? old->next : NULL;
    *link = record;
    LeaveCriticalSection(&compact_icons_lock);
    if (old) HeapFree(GetProcessHeap(), 0, old);
}

static void forget_compact_icon(HICON handle)
{
    EnterCriticalSection(&compact_icons_lock);
    struct compact_icon **link = find_compact_icon(handle);
    struct compact_icon *old = *link;
    if (old) *link = old->next;
    LeaveCriticalSection(&compact_icons_lock);
    if (old) HeapFree(GetProcessHeap(), 0, old);
}

static BYTE *copy_compact_icon(HICON handle,UINT *size)
{
    BYTE *copy=NULL;
    *size=0;
    EnterCriticalSection(&compact_icons_lock);
    const struct compact_icon *record=*find_compact_icon(handle);
    const DWORD failure=record ? ERROR_OUTOFMEMORY : ERROR_INVALID_CURSOR_HANDLE;
    if (record && (copy=HeapAlloc(GetProcessHeap(),0,record->size))) {
        for (UINT i=0;i<record->size;++i) copy[i]=record->ico[i];
        *size=record->size;
    }
    LeaveCriticalSection(&compact_icons_lock);
    if (!copy) SetLastError(failure);
    return copy;
}

UINT WINAPI ExecuteReadImageListIcon(HICON handle, BYTE *buffer, UINT capacity)
{
    UINT size = 0;
    EnterCriticalSection(&compact_icons_lock);
    const struct compact_icon *record = *find_compact_icon(handle);
    if (record && buffer && capacity >= record->size) {
        size = record->size;
        for (UINT i = 0; i < size; ++i) buffer[i] = record->ico[i];
    }
    LeaveCriticalSection(&compact_icons_lock);
    return size;
}
