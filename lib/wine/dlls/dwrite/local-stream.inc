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

#define METADATA_LIMIT (24 * 1024 * 1024)
static DWORD metadata_bytes;

static HRESULT read_local_fragment(struct dwrite_localfontfilestream *stream,
        UINT64 offset, UINT64 size, const void **result, void **context)
{
    struct font_fragment *fragment;
    OVERLAPPED position = {0};
    DWORD count, read, before = 0;
    HANDLE mapping;
    HRESULT hr = E_FAIL;

    /* Wine already checked the offset and size against stream->size.
     * The returned pointers remain valid until the last stream release. */
    *result = NULL;
    EnterCriticalSection(&stream->cs);
    if (stream->file != INVALID_HANDLE_VALUE && !stream->file_ptr && (size == stream->size || size > 16 * 1024 * 1024))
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

    if (stream->file == INVALID_HANDLE_VALUE)
    {
        /* The second family model may request a different table. Keep
         * that fragment on a normal live stream until ReleaseFileFragment
         * instead of growing or mutating the saved metadata. */
        struct local_cached_stream *entry = stream->entry;
        IDWriteFontFileStream *live;
        void *unused;

        LeaveCriticalSection(&stream->cs);
        hr = IDWriteFontFileLoader_CreateStreamFromKey((IDWriteFontFileLoader *)&local_fontfile_loader,
                entry->key, entry->key_size, &live);
        if (FAILED(hr)) return hr;
        hr = IDWriteFontFileStream_ReadFileFragment(live, result, offset, size, &unused);
        if (SUCCEEDED(hr)) *context = live;
        else IDWriteFontFileStream_Release(live);
        return hr;
    }

    /* The directory and many small tables share the start of the file.
     * Elsewhere read a smaller window, including nearby metrics on either
     * side of a name table. Cap speculative reads at 16 KiB. */
    count = size;
    if (size < 16384 && !offset)
        count = 16384;
    else if (size <= 16384 - 512)
    {
        before = offset >= 256 ? 256 : 0;
        count = max(2048, size + before + 256);
        offset -= before;
    }
    count = min(stream->size - offset, count);
    if (!(fragment = malloc(sizeof(*fragment) + count)))
    {
        hr = E_OUTOFMEMORY;
        goto done;
    }
    position.Offset = (DWORD)offset;
    position.OffsetHigh = offset >> 32;
    if (!ReadFile(stream->file, fragment->bytes, count, &read, &position) || read != count)
    {
        free(fragment);
        goto done;
    }
    fragment->offset = offset;
    fragment->size = count;
    fragment->next = stream->fragments;
    stream->fragments = fragment;
    *result = fragment->bytes + before;
    hr = S_OK;
done:
    LeaveCriticalSection(&stream->cs);
    return hr;
}

static void close_local_stream(struct dwrite_localfontfilestream *stream)
{
    struct font_fragment *fragment;
    DWORD bytes = 0;
    while ((fragment = stream->fragments))
    {
        bytes += fragment->size;
        stream->fragments = fragment->next;
        free(fragment);
    }
    if (stream->file_ptr) UnmapViewOfFile(stream->file_ptr);
    if (stream->file != INVALID_HANDLE_VALUE)
        CloseHandle(stream->file);
    else
    {
        EnterCriticalSection(&local_fontfile_loader.cs);
        metadata_bytes -= bytes;
        LeaveCriticalSection(&local_fontfile_loader.cs);
    }
    DeleteCriticalSection(&stream->cs);
}

/* A factory builds WSS and typographic collections from the same system
 * font set. Only reuse metadata on that set's own font file. Explicit
 * path references and custom loaders retain their normal open semantics. */
static unsigned int font_discoveries;
static struct local_cached_stream *discovery_streams;
static const IDWriteFontFileStreamVtbl localfontfilestreamvtbl;

/* A local stream already knows its extent. Validate the entire table even
 * when only its header is needed. Custom loaders keep full-table reads. */
BOOL local_table_fits(IDWriteFontFileStream *iface, UINT32 offset, UINT32 length)
{
    if (iface->lpVtbl != &localfontfilestreamvtbl) return FALSE;
    const struct dwrite_localfontfilestream *stream = CONTAINING_RECORD(iface,
            struct dwrite_localfontfilestream, IDWriteFontFileStream_iface);
    return (UINT64)offset + length <= stream->size;
}

static HRESULT face_stream(IDWriteFontFile *iface, IDWriteFontFileStream **ret)
{
    if (iface->lpVtbl == &dwritefontfilevtbl)
    {
        struct dwrite_fontfile *file = impl_from_IDWriteFontFile(iface);
        EnterCriticalSection(&local_fontfile_loader.cs);
        if ((*ret = file->stream)) IDWriteFontFileStream_AddRef(*ret);
        LeaveCriticalSection(&local_fontfile_loader.cs);
        if (*ret) return S_OK;
    }
    return get_filestream_from_file(iface, ret);
}

static HRESULT collection_stream(IDWriteFontFile *iface, BOOL system, IDWriteFontFileStream **ret)
{
    struct local_cached_stream *entry;
    HRESULT hr;

    if (!system || iface->lpVtbl != &dwritefontfilevtbl)
        return get_filestream_from_file(iface, ret);
    if (FAILED(hr = face_stream(iface, ret))) return hr;
    if ((*ret)->lpVtbl != &localfontfilestreamvtbl) return hr;

    entry = CONTAINING_RECORD(*ret, struct dwrite_localfontfilestream, IDWriteFontFileStream_iface)->entry;
    EnterCriticalSection(&local_fontfile_loader.cs);
    if (entry->discovering && !entry->discovery_file)
    {
        IDWriteFontFile_AddRef(iface);
        entry->discovery_file = iface;
    }
    LeaveCriticalSection(&local_fontfile_loader.cs);
    return hr;
}

static void end_discovery(struct local_cached_stream *entry)
{
    struct dwrite_localfontfilestream *stream = CONTAINING_RECORD(entry->stream,
            struct dwrite_localfontfilestream, IDWriteFontFileStream_iface);
    IDWriteFontFile *iface = entry->discovery_file;
    struct font_fragment *fragment;
    DWORD bytes = 0;

    entry->discovering = FALSE;
    entry->discovery_file = NULL;
    if (iface)
    {
        struct dwrite_fontfile *file = impl_from_IDWriteFontFile(iface);

        /* Only transfer the discovery reference if no other reader uses
         * the stream. Unlink it before closing the handle, so the cache
         * cannot block font deletion or serve old data to the loader. */
        if (!file->stream && InterlockedCompareExchange(&stream->refcount, 1, 1) == 1 && !stream->file_ptr)
        {
            for (fragment = stream->fragments; fragment; fragment = fragment->next)
                if ((bytes += fragment->size) > 512 * 1024) break;
            if (!fragment && bytes && bytes <= METADATA_LIMIT - metadata_bytes)
            {
                list_remove(&entry->entry);
                list_init(&entry->entry);
                CloseHandle(stream->file);
                stream->file = INVALID_HANDLE_VALUE;
                metadata_bytes += bytes;
                file->stream = entry->stream;
                IDWriteFontFile_Release(iface);
                return;
            }
        }
        IDWriteFontFile_Release(iface);
    }
    IDWriteFontFileStream_Release(entry->stream);
}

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
            end_discovery(entry);
        }
    }
    LeaveCriticalSection(&local_fontfile_loader.cs);
}

static void retain_discovery_stream(struct local_cached_stream *entry)
{
    entry->discovery_file = NULL;
    if (!(entry->discovering = !!font_discoveries)) return;
    IDWriteFontFileStream_AddRef(entry->stream);
    entry->discovery_next = discovery_streams;
    discovery_streams = entry;
}
