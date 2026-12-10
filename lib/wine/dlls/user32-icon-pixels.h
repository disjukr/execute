/* The broker retains the presentation asset. Keep the bounded resource payload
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

static void remember_compact_icon(HICON handle, const BYTE *entry, const BYTE *dib, UINT size)
{
    UINT edge = entry[0];
    if ((edge != 16 && edge != 32) || entry[1] != edge ||
        size != 40 + edge * edge * 4 + edge * 4) return;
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
