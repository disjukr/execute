/* Wine accepts an optional UTF-16 payload behind the nul-terminated ANSI
 * name. Preserve it for non-ASCII names even on a different guest ACP.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static HRESULT write_record_bytes(IStream *stream, const void *bytes, ULONG count)
{
    ULONG written = 0;
    HRESULT hr = IStream_Write(stream, bytes, count, &written);
    return FAILED(hr) ? hr : written == count ? S_OK : STG_E_WRITEFAULT;
}

static HRESULT write_item_record(IStream *stream, const WCHAR *s)
{
    DWORD size = 0;
    int length;
    char *ansi;
    HRESULT hr;
    const WCHAR *end;
    SIZE_T wide = 0;
    if (!s) return write_record_bytes(stream, &size, sizeof(size));
    for (end = s; *end && *end < 128; end++) {}
    if (*end) wide = wcslen(s) * sizeof(*s);
    length = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
    if (!length || wide > MAXDWORD - length) return E_FAIL;
    if (!(ansi = malloc(length))) return E_OUTOFMEMORY;
    if (WideCharToMultiByte(CP_ACP, 0, s, -1, ansi, length, NULL, NULL) != length) {
        free(ansi);
        return E_FAIL;
    }
    size = length + wide;
    hr = write_record_bytes(stream, &size, sizeof(size));
    if (SUCCEEDED(hr)) hr = write_record_bytes(stream, ansi, length);
    if (SUCCEEDED(hr) && wide) hr = write_record_bytes(stream, s, wide);
    free(ansi);
    return hr;
}

static HRESULT WINAPI ItemMonikerImpl_Save(IMoniker *iface, IStream *stream, BOOL clear_dirty)
{
    ItemMonikerImpl *self = impl_from_IMoniker(iface);
    HRESULT hr = write_item_record(stream, self->itemDelimiter);
    return FAILED(hr) ? hr : write_item_record(stream, self->itemName);
}
