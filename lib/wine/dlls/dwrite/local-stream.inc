/* A Wine file mapping faults in only the pages touched by the font parser.
 * Mapping a file into the guest, however, transfers every byte to Wasm.
 * Keep the directory and metadata reads local to the stream, and use a
 * single mapped transfer when a rasterizer needs the whole file. */
struct font_fragment
{
    struct font_fragment *next;
    UINT64 offset;
    DWORD size;
    BYTE bytes[];
};

static HRESULT read_local_fragment(struct dwrite_localfontfilestream *stream,
        UINT64 offset, UINT64 size, const void **result)
{
    struct font_fragment *fragment;
    LARGE_INTEGER position;
    DWORD count, read;
    HANDLE mapping;
    HRESULT hr = E_FAIL;

    /* Wine already checked the offset and size against stream->size.
     * The returned pointers remain valid until the last stream release. */
    *result = NULL;
    EnterCriticalSection(&stream->cs);
    if (!stream->file_ptr && (size == stream->size || size > 16 * 1024 * 1024))
    {
        if (!(mapping = CreateFileMappingW(stream->file, NULL, PAGE_READONLY, 0, 0, NULL)))
            goto done;
        stream->file_ptr = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(mapping);
        if (!stream->file_ptr) goto done;
    }
    if (stream->file_ptr)
    {
        *result = (const BYTE *)stream->file_ptr + offset;
        hr = S_OK;
        goto done;
    }
    for (fragment = stream->fragments; fragment; fragment = fragment->next)
    {
        if (offset >= fragment->offset && offset + size <= fragment->offset + fragment->size)
        {
            *result = fragment->bytes + (offset - fragment->offset);
            hr = S_OK;
            goto done;
        }
    }

    /* One inline host read per miss. Coalesce adjacent header and table
     * lookups without pulling glyph outlines into the font collection. */
    count = min(stream->size - offset, max(size, 16384));
    if (!(fragment = malloc(sizeof(*fragment) + count)))
    {
        hr = E_OUTOFMEMORY;
        goto done;
    }
    position.QuadPart = offset;
    if ((offset != stream->position && !SetFilePointerEx(stream->file, position, NULL, FILE_BEGIN))
            || !ReadFile(stream->file, fragment->bytes, count, &read, NULL) || read != count)
    {
        stream->position = ~(UINT64)0;
        free(fragment);
        goto done;
    }
    stream->position = offset + count;
    fragment->offset = offset;
    fragment->size = count;
    fragment->next = stream->fragments;
    stream->fragments = fragment;
    *result = fragment->bytes;
    hr = S_OK;
done:
    LeaveCriticalSection(&stream->cs);
    return hr;
}

static void close_local_stream(struct dwrite_localfontfilestream *stream)
{
    struct font_fragment *fragment;
    while ((fragment = stream->fragments))
    {
        stream->fragments = fragment->next;
        free(fragment);
    }
    if (stream->file_ptr) UnmapViewOfFile(stream->file_ptr);
    CloseHandle(stream->file);
    DeleteCriticalSection(&stream->cs);
}

/* Wine first analyzes the files and then opens the same keys to construct
 * the families. Keep one extra reference only across these two passes. */
static unsigned int font_discoveries;
static struct local_cached_stream *discovery_streams;

static void font_discovery(BOOL begin)
{
    struct local_cached_stream *entry;
    EnterCriticalSection(&local_fontfile_loader.cs);
    if (begin)
        ++font_discoveries;
    else if (!--font_discoveries)
    {
        while ((entry = discovery_streams))
        {
            discovery_streams = entry->discovery_next;
            IDWriteFontFileStream_Release(entry->stream);
        }
    }
    LeaveCriticalSection(&local_fontfile_loader.cs);
}

static void retain_discovery_stream(struct local_cached_stream *entry)
{
    if (!font_discoveries) return;
    IDWriteFontFileStream_AddRef(entry->stream);
    entry->discovery_next = discovery_streams;
    discovery_streams = entry;
}
